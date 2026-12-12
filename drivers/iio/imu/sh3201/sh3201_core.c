// SPDX-License-Identifier: GPL-2.0
/*
 * SH3201 - Senodia IMU, (accel, gyro)
 *
 * Copyright (c) 2024 Rockchip Electronics Co. Ltd.
 * Author: Jason Zhang <jason.zhang@rock-chips.com>
 * Copyright (C) 2024-2025 Anhui Yunshu Zhihui Technology Co., Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * IIO core driver for SH3201, with support for I2C/SPI busses
 */
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/init.h>
#include <linux/bitops.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/i2c.h>
#include <linux/gpio.h>
#include <linux/regmap.h>
#include <linux/delay.h>
#include <linux/acpi.h>
#include <linux/of_gpio.h>
#include <linux/of_irq.h>
#include <linux/iio/iio.h>
#include <linux/iio/buffer.h>
#include <linux/iio/trigger.h>
#include <linux/iio/trigger_consumer.h>
#include <linux/iio/triggered_buffer.h>
#include <linux/iio/kfifo_buf.h>
#include <linux/iio/sysfs.h>
#include <linux/iio/events.h>
#include <linux/pm_runtime.h>
#include "sh3201.h"
#include "sh3201_calib.h"

#define SH3201_CHANNEL(_type, _address, _channel2, _scan_index)	\
{									\
	.type = _type,							\
	.address = _address,						\
	.modified = 1,							\
	.channel2 = _channel2,						\
	.info_mask_separate = BIT(IIO_CHAN_INFO_RAW) |			\
			      BIT(IIO_CHAN_INFO_OFFSET) |		\
			      BIT(IIO_CHAN_INFO_SCALE),			\
	.info_mask_shared_by_all = BIT(IIO_CHAN_INFO_SAMP_FREQ),	\
	.info_mask_shared_by_all_available = BIT(IIO_CHAN_INFO_SAMP_FREQ),\
	.scan_index = _scan_index,					\
	.scan_type = {							\
		.sign = 's',						\
		.realbits = 16,						\
		.storagebits = 16,					\
		.endianness = IIO_LE,					\
	},								\
}

static const struct iio_event_spec sh3201_event = {
	.type = IIO_EV_TYPE_CALIB,
	.dir = IIO_EV_DIR_NONE,
};

#define SH3201_ACC_EVENT		\
{					\
	.type = IIO_ACCEL,		\
	.modified = 0,			\
	.scan_index = -1,		\
	.indexed = -1,			\
	.event_spec = &sh3201_event,	\
	.num_event_specs = 1,		\
}

#define SH3201_GYRO_EVENT		\
{					\
	.type = IIO_ANGL_VEL,		\
	.modified = 0,			\
	.scan_index = -1,		\
	.indexed = -1,			\
	.event_spec = &sh3201_event,	\
	.num_event_specs = 1,		\
}

struct sh3201_power_table {
	unsigned int reg;
	unsigned int val;
};

static struct sh3201_power_table sh3201_power_normal[] = {
	{ SH3201_REG_ACC_CONF0, 0x29 },
	{ SH3201_REG_RESV_6A, 0x04 },
	{ SH3201_REG_RESV_75, 0x04 },
	{ SH3201_REG_RESV_80, 0x04 },
	{ SH3201_REG_RESV_CE, 0x98 },
	{ SH3201_REG_RESV_D5, 0x00 },
	{ SH3201_REG_RESV_D6, 0x00 },
	{ SH3201_REG_RESV_D7, 0x00 },
	{ SH3201_REG_RESV_DD, 0x20 },
};

static struct sh3201_power_table sh3201_power_acc_hp[] = {
	{ SH3201_REG_ACC_CONF0, 0x29 },
	{ SH3201_REG_RESV_6A, 0x04 },
	{ SH3201_REG_RESV_75, 0x04 },
	{ SH3201_REG_RESV_80, 0x04 },
	{ SH3201_REG_RESV_CE, 0x99 },
	{ SH3201_REG_RESV_D5, 0x7a },
	{ SH3201_REG_RESV_D6, 0xff },
	{ SH3201_REG_RESV_D7, 0xfc },
	{ SH3201_REG_RESV_DD, 0x20 },
};

static struct sh3201_power_table sh3201_power_down[] = {
	{ SH3201_REG_ACC_CONF0, 0x29 },
	{ SH3201_REG_RESV_6A, 0x04 },
	{ SH3201_REG_RESV_75, 0x04 },
	{ SH3201_REG_RESV_80, 0x04 },
	{ SH3201_REG_RESV_CE, 0x98 },
	{ SH3201_REG_RESV_D5, 0x00 },
	{ SH3201_REG_RESV_D6, 0x00 },
	{ SH3201_REG_RESV_D7, 0x00 },
	{ SH3201_REG_RESV_DD, 0xe0 },
};

static int debug_on = 0;

static void sh3201_irq_switch(struct sh3201_data *data, bool onoff)
{
	struct irq_desc *desc;
	struct sh3201_int_status int_status;

	if (data->irq > 0) {
		desc = irq_to_desc(data->irq);
		if (data->irq_enable == false && onoff == true) {
			/* first enables sensor irq regs */
			regmap_write(data->regmap, SH3201_REG_INT_ENABLE1,
					SH3201_INT_GYRO_READY | SH3201_INT_ACC_READY);
			/* clear interrupt all flag */
			regmap_bulk_read(data->regmap, SH3201_REG_INT_STATUS0,
					&int_status.status0, sizeof(int_status));
			enable_irq(data->irq);
			data->irq_enable = true;
			dev_info(data->dev, "enable_irq, depth=%d\n", desc->depth);
		} else if (data->irq_enable == true && onoff == false) {
			/* first disable soc irq */
			disable_irq(data->irq);
			/* scendly disable sensor irq regs */
			regmap_write(data->regmap, SH3201_REG_INT_ENABLE1, 0x00);
			data->irq_enable = false;
			dev_info(data->dev, "disable_irq, depth=%d\n", desc->depth);
		} else if (data->irq_enable == true && onoff == true) {
			/* clear interrupt all flag */
			regmap_bulk_read(data->regmap, SH3201_REG_INT_STATUS0,
					&int_status.status0, sizeof(int_status));
			dev_info(data->dev, "irq already enable, depth=%d\n", desc->depth);
		} else if (data->irq_enable == false && onoff == false) {
			dev_info(data->dev, "irq already disable, depth=%d\n", desc->depth);
		} else {
			/* impossible */
		}
	}
}

static int sh3201_get_data(struct sh3201_data *data, unsigned long address,
			   int *val)
{
	int ret;
	__le16 sample;

	ret = regmap_bulk_read(data->regmap, address, &sample, sizeof(sample));
	if (ret)
		return ret;

	*val = sign_extend32(le16_to_cpu(sample), 15);

	return 0;
}

static int sh3201_read_average(struct sh3201_sensor *sensor,
			       unsigned int reg, int *average)
{
	struct sh3201_data *data = sensor->data;
	__le16 sample[3];
	int i;
	int axis;
	int sum[3] = { 0 };

	for (axis = 0; axis < 3; axis++)
		average[axis] = 0;

	for (i = 0; i < 20; i++) {
		usleep_range(2000, 2100);
		regmap_bulk_read(data->regmap, reg, sample, sizeof(sample));

		for (axis = 0; axis < 3; axis++)
			sum[axis] += sign_extend32(le16_to_cpu(sample[axis]),
						   15);
	}

	for (axis = 0; axis < 3; axis++)
		average[axis] = sum[axis] / 20;

	return 0;
}

static void sh3201_special_regs_reset(struct sh3201_data *data)
{
	/* Start gyro drive. */
	regmap_write(data->regmap, SH3201_REG_RESV_2B, 0x01);
	msleep(2);
	regmap_write(data->regmap, SH3201_REG_RESV_2B, 0x00);

	/* Reset gyro ADC. */
	regmap_write(data->regmap, SH3201_REG_RESV_DD, 0x00);
	regmap_write(data->regmap, SH3201_REG_RESV_D3, 0x40);
	regmap_write(data->regmap, SH3201_REG_RESV_D5, 0x02);
	msleep(3);
	regmap_write(data->regmap, SH3201_REG_RESV_D3, 0x42);
	regmap_write(data->regmap, SH3201_REG_RESV_D5, 0x00);

	/* Reset gyro CVA. */
	regmap_write(data->regmap, SH3201_REG_RESV_B9, 0x0c);
	regmap_write(data->regmap, SH3201_REG_RESV_BA, 0x88);
	regmap_write(data->regmap, SH3201_REG_RESV_BB, 0x0c);
	msleep(1);
	regmap_write(data->regmap, SH3201_REG_RESV_B9, 0x04);
	regmap_write(data->regmap, SH3201_REG_RESV_BA, 0x80);
	regmap_write(data->regmap, SH3201_REG_RESV_BB, 0x04);
}

int sh3201_set_power_mode(struct sh3201_data *data, int mode)
{
	struct sh3201_power_table *table;
	size_t size;
	int i;

	if (mode == data->mode) {
		dev_err(data->dev, "re set mode\n");
		return 0;
	}
	/* if current mode is running, disable irq first before configures new mode */
	if (data->mode == SH3201_POWER_ACC_HP ||
		data->mode == SH3201_POWER_NORMAL ||
		data->mode == SH3201_POWER_INIT) {
		sh3201_irq_switch(data, false);
	}

	/* if ACC_HP and NORMAL switchs to each other, powers down first*/
	if ((data->mode == SH3201_POWER_ACC_HP && mode == SH3201_POWER_NORMAL) ||
		(data->mode == SH3201_POWER_NORMAL && mode == SH3201_POWER_ACC_HP)) {
		table = sh3201_power_down;
		size = ARRAY_SIZE(sh3201_power_down);
		for (i = 0; i < size; i++) {
			regmap_write(data->regmap, table[i].reg, table[i].val);
		}
		data->mode = SH3201_POWER_DOWN;
		// dev_info(data->dev, "ACCHP<->NORMA, power off first\n");
		msleep(20);
	}

	switch (mode) {
	case SH3201_POWER_NORMAL:
		table = sh3201_power_normal;
		size = ARRAY_SIZE(sh3201_power_normal);
		break;
	case SH3201_POWER_ACC_HP:
		table = sh3201_power_acc_hp;
		size = ARRAY_SIZE(sh3201_power_acc_hp);
		break;
	case SH3201_POWER_DOWN:
		table = sh3201_power_down;
		size = ARRAY_SIZE(sh3201_power_down);
		break;
	default:
		table = NULL;
		size = 0;
		break;
	}

	if (!table) {
		dev_err(data->dev, "table had been modified\n");
		return -EINVAL;
	}
	if (mode == SH3201_POWER_NORMAL) {
		sh3201_special_regs_reset(data);
	}
	for (i = 0; i < size; i++) {
		regmap_write(data->regmap, table[i].reg, table[i].val);
	}
	if (mode == SH3201_POWER_ACC_HP || mode == SH3201_POWER_NORMAL) {
		sh3201_irq_switch(data, true);
	}
	data->mode = mode;
	dev_info(data->dev, "set mode=%d\n", mode);
	return 0;
}

static int sh3201_read_raw(struct iio_dev *indio_dev,
			   struct iio_chan_spec const *chan,
			   int *val, int *val2, long mask)
{
	struct sh3201_sensor *sensor = iio_priv(indio_dev);
	struct sh3201_data *data = sensor->data;
	int ret;

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		ret = sh3201_get_data(data, chan->address, val);
		if (ret)
			return ret;
		return IIO_VAL_INT;
	case IIO_CHAN_INFO_SCALE:
		switch (sensor->id) {
		case SH3201_ACC:
			/* scale = 9.8 / 2048 */
			*val = 980665ULL;
			*val2 = 100000ULL * 2048;
			return IIO_VAL_FRACTIONAL;
		case SH3201_GYRO:
			/* scale = pi / (180 * 16.4) */
			*val = 314159ULL;
			*val2 = 1800000ULL * 164;
			return IIO_VAL_FRACTIONAL;
		default:
			return -EINVAL;
		}
	case IIO_CHAN_INFO_OFFSET:
		ret = sh3201_read_cdata(sensor);
		if ((ret < 0) || (sensor->calibrated != 1)) {
			*val = 0;
			return IIO_VAL_INT;
		}

		switch (chan->channel2) {
		case IIO_MOD_X:
			*val = sensor->offset.x;
			return IIO_VAL_INT;
		case IIO_MOD_Y:
			*val = sensor->offset.y;
			return IIO_VAL_INT;
		case IIO_MOD_Z:
			*val = sensor->offset.z;
			return IIO_VAL_INT;
		default:
			return -EINVAL;
		}
	case IIO_CHAN_INFO_SAMP_FREQ:
		*val = sensor->odr;
		return IIO_VAL_INT;
	default:
		return -EINVAL;
	}

	return 0;
}

static const int sh3201_avail_acc_sample_freqs[] = { 125 };

static const int sh3201_avail_gyro_sample_freqs[] = { 100 };

static int sh3201_read_avail(struct iio_dev *indio_dev,
			     struct iio_chan_spec const *chan,
			     const int **vals, int *type, int *length,
			     long mask)
{
	struct sh3201_sensor *sensor = iio_priv(indio_dev);

	switch (mask) {
	case IIO_CHAN_INFO_SAMP_FREQ:
		*type = IIO_VAL_INT;
		switch (sensor->id) {
		case SH3201_ACC:
			*vals = sh3201_avail_acc_sample_freqs;
			*length = ARRAY_SIZE(sh3201_avail_acc_sample_freqs);
			return IIO_AVAIL_LIST;
		case SH3201_GYRO:
			*vals = sh3201_avail_gyro_sample_freqs;
			*length = ARRAY_SIZE(sh3201_avail_gyro_sample_freqs);
			return IIO_AVAIL_LIST;
		default:
			return -EINVAL;
		}
	default:
		return -EINVAL;
	}
}

static int sh3201_write_raw(struct iio_dev *indio_dev,
			    struct iio_chan_spec const *chan,
			    int val, int val2, long mask)
{
	struct sh3201_sensor *sensor = iio_priv(indio_dev);

	switch (mask) {
	case IIO_CHAN_INFO_SCALE:
		/* TODO */
		break;
	case IIO_CHAN_INFO_SAMP_FREQ:
		sensor->odr = val;
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static int sh3201_write_raw_get_fmt(struct iio_dev *indio_dev,
				    struct iio_chan_spec const *chan,
				    long mask)
{
	switch (mask) {
	case IIO_CHAN_INFO_SCALE:
		return IIO_VAL_INT;
	case IIO_CHAN_INFO_SAMP_FREQ:
		return IIO_VAL_INT;
	default:
		return -EINVAL;
	}
}

static ssize_t sh3201_calibrate_store(struct device *dev,
				      struct device_attribute *attr,
				      const char *buf, size_t size)
{
	struct iio_dev *indio_dev = dev_to_iio_dev(dev);
	struct sh3201_sensor *sensor = iio_priv(indio_dev);
	struct sh3201_data *data = sensor->data;
	unsigned int base;
	bool enabled;
	u64 ev;
	s32 *offset;
	int max_output, axis, ret;
	int average[3], temp_average[3];

	if (kstrtobool(buf, &enabled) || !enabled) {
		return -EINVAL;
	}

	switch (sensor->id) {
	case SH3201_ACC:
		base = SH3201_REG_ACC_DATA_XL;
		break;
	case SH3201_GYRO:
		base = SH3201_REG_GYRO_DATA_XL;
		break;
	default:
		return -EINVAL;
	}

	ret = sh3201_read_average(sensor, base, temp_average);
	if (ret < 0) {
		return ret;
	}

	if (data->position == IMU_P_D_0) {
		memcpy(average, temp_average, sizeof(temp_average));
	} else if (data->position == IMU_P_D_90) {
		average[0] = temp_average[1];
		average[1] = 0 - temp_average[0];
		average[2] = temp_average[2];
	} else {
	}

	offset = &sensor->offset.x;
	for (axis = 0; axis < 3; axis++) {
		switch (sensor->id) {
		case SH3201_ACC:
			switch (axis) {
			case 0:
				max_output = 0;
				break;
			case 1:
				max_output = 0;
				break;
			case 2:
				max_output = 2048;
				break;
			default:
				break;
			}
			break;
		case SH3201_GYRO:
			max_output = 0;
			break;
		default:
			return -EINVAL;
		}

		offset[axis] = max_output - average[axis];
		dev_info(data->dev, "output = %d, average = %d, offset = %d\n",
			 max_output, average[axis], offset[axis]);
	}

	sensor->calibrated = 1;
	ret = sh3201_write_cdata(sensor);
	if (ret < 0) {
		dev_err(data->dev, "sh3201_write_cdata err\n");
		return ret;
	}

	switch (sensor->id) {
	case SH3201_ACC:
		ev = IIO_UNMOD_EVENT_CODE(IIO_ACCEL, 0, IIO_EV_TYPE_CALIB,
					  IIO_EV_DIR_NONE);
		break;
	case SH3201_GYRO:
		ev = IIO_UNMOD_EVENT_CODE(IIO_ANGL_VEL, 0, IIO_EV_TYPE_CALIB,
					  IIO_EV_DIR_NONE);
		break;
	default:
		return -EINVAL;
	}

	iio_push_event(indio_dev, ev, ktime_get_boottime_ns());

	return size;
}

static IIO_DEVICE_ATTR(in_accel_calibrate, 0200, NULL,
	sh3201_calibrate_store, 0);

static ssize_t sh3201_calibclear_store(struct device *dev,
	struct device_attribute *attr, const char *buf, size_t size)
{
	int ret;
	struct iio_dev *indio_dev = dev_to_iio_dev(dev);
	struct sh3201_sensor *sensor = iio_priv(indio_dev);
	struct sh3201_data *data = sensor->data;

	sensor->calibrated = 0;
	sensor->offset.x = 0;
	sensor->offset.y = 0;
	sensor->offset.z = 0;

	ret = sh3201_write_cdata(sensor);
	if (ret < 0) {
		dev_err(data->dev, "sh3201_write_cdata err\n");
		return ret;
	}
	switch (sensor->id) {
	case SH3201_ACC:
		IIO_UNMOD_EVENT_CODE(IIO_ACCEL, 0, IIO_EV_TYPE_CALIB,
			IIO_EV_DIR_NONE);
		break;
	case SH3201_GYRO:
		IIO_UNMOD_EVENT_CODE(IIO_ANGL_VEL, 0, IIO_EV_TYPE_CALIB,
			IIO_EV_DIR_NONE);
		break;
	default:
		return -EINVAL;
	}
	iio_push_event(indio_dev, 0, ktime_get_boottime_ns());
	dev_info(data->dev, "sh3201_write_cdata success\n");
	return size;
}

static IIO_DEVICE_ATTR(in_accel_calibclear, 0200, NULL,
	sh3201_calibclear_store, 0);

static ssize_t sh3201_debug_store(struct device *dev,
	struct device_attribute *attr, const char *buf, size_t size)
{
	debug_on = 1;
	return size;
}

static IIO_DEVICE_ATTR(in_imu_debug, 0200, NULL, sh3201_debug_store, 0);

static struct attribute *sh3201_accel_attributes[] = {
	&iio_dev_attr_in_accel_calibrate.dev_attr.attr,
	&iio_dev_attr_in_accel_calibclear.dev_attr.attr,
	&iio_dev_attr_in_imu_debug.dev_attr.attr,
	NULL,
};

static const struct attribute_group sh3201_accel_attribute_group = {
	.attrs = sh3201_accel_attributes,
};

static const struct iio_info sh3201_acc_info = {
	.attrs = &sh3201_accel_attribute_group,
	.read_raw = sh3201_read_raw,
	.read_avail = sh3201_read_avail,
	.write_raw = sh3201_write_raw,
	.write_raw_get_fmt = sh3201_write_raw_get_fmt,
};

static IIO_DEVICE_ATTR(in_anglvel_calibrate, 0200, NULL,
	sh3201_calibrate_store, 0);
static IIO_DEVICE_ATTR(in_anglvel_calibclear, 0200, NULL,
	sh3201_calibclear_store, 0);

static struct attribute *sh3201_anglvel_attributes[] = {
	&iio_dev_attr_in_anglvel_calibrate.dev_attr.attr,
	&iio_dev_attr_in_anglvel_calibclear.dev_attr.attr,
	NULL,
};

static const struct attribute_group sh3201_anglvel_attribute_group = {
	.attrs = sh3201_anglvel_attributes,
};

static const struct iio_info sh3201_gryo_info = {
	.attrs = &sh3201_anglvel_attribute_group,
	.read_raw = sh3201_read_raw,
	.read_avail = sh3201_read_avail,
	.write_raw = sh3201_write_raw,
	.write_raw_get_fmt = sh3201_write_raw_get_fmt,
};

static const struct iio_chan_spec sh3201_acc_channels[] = {
	SH3201_CHANNEL(IIO_ACCEL, SH3201_REG_ACC_DATA_XL, IIO_MOD_X, 0),
	SH3201_CHANNEL(IIO_ACCEL, SH3201_REG_ACC_DATA_YL, IIO_MOD_Y, 1),
	SH3201_CHANNEL(IIO_ACCEL, SH3201_REG_ACC_DATA_ZL, IIO_MOD_Z, 2),
	IIO_CHAN_SOFT_TIMESTAMP(3),
	SH3201_ACC_EVENT,
};

static const struct iio_chan_spec sh3201_gyro_channels[] = {
	SH3201_CHANNEL(IIO_ANGL_VEL, SH3201_REG_GYRO_DATA_XL, IIO_MOD_X, 0),
	SH3201_CHANNEL(IIO_ANGL_VEL, SH3201_REG_GYRO_DATA_YL, IIO_MOD_Y, 1),
	SH3201_CHANNEL(IIO_ANGL_VEL, SH3201_REG_GYRO_DATA_ZL, IIO_MOD_Z, 2),
	IIO_CHAN_SOFT_TIMESTAMP(3),
	SH3201_GYRO_EVENT,
};

static int sh3201_if_regs_reset_init(struct sh3201_data *data)
{
	int ret;
	unsigned int val = 1;

	ret = regmap_read(data->regmap, SH3201_REG_INT_LIMIT, &val);
	if (ret) {
		dev_err(data->dev, "read REG_INT_CONF err\n");
		return ret;
	}

	if (val == 0) {
		ret = sh3201_chip_init(data, false);
		if (ret == 0) {
			sh3201_irq_regs_cfg(data, IRQ_TYPE_EDGE_FALLING);
			dev_info(data->dev, "init again success\n");
		} else {
			dev_err(data->dev, "init again fail\n");
		}
	}
	return 0;
}

static int sh3201_buffer_preenable(struct iio_dev *indio_dev)
{
	struct sh3201_sensor *sensor = iio_priv(indio_dev);
	struct sh3201_data *data = sensor->data;
	int mode;
	int ret;

	mutex_lock(&data->power_lock);

	/* if power happened err before, it will init again */
	sh3201_if_regs_reset_init(data);

	switch (sensor->id) {
	case SH3201_ACC:
		if (iio_buffer_enabled(data->iio_devs[SH3201_GYRO]))
			mode = SH3201_POWER_NORMAL;
		else
			mode = SH3201_POWER_ACC_HP;
		break;
	case SH3201_GYRO:
		mode = SH3201_POWER_NORMAL;
		break;
	default:
		mode = SH3201_POWER_INIT;
		break;
	}

	ret = sh3201_set_power_mode(data, mode);

	mutex_unlock(&data->power_lock);
	return ret;
}

static int sh3201_buffer_postdisable(struct iio_dev *indio_dev)
{
	struct sh3201_sensor *sensor = iio_priv(indio_dev);
	struct sh3201_data *data = sensor->data;
	int mode;
	int ret;

	mutex_lock(&data->power_lock);

	switch (sensor->id) {
	case SH3201_ACC:
		if (iio_buffer_enabled(data->iio_devs[SH3201_GYRO]))
			mode = SH3201_POWER_NORMAL;
		else
			mode = SH3201_POWER_DOWN;
		break;
	case SH3201_GYRO:
		if (iio_buffer_enabled(data->iio_devs[SH3201_ACC]))
			mode = SH3201_POWER_ACC_HP;
		else
			mode = SH3201_POWER_DOWN;
		break;
	default:
		mode = SH3201_POWER_INIT;
		break;
	}

	ret = sh3201_set_power_mode(data, mode);
	mutex_unlock(&data->power_lock);
	return ret;
}

static const struct iio_buffer_setup_ops sh3201_buffer_ops = {
	.preenable = sh3201_buffer_preenable,
	.postdisable = sh3201_buffer_postdisable,
};

static struct iio_dev *sh3201_alloc_iiodev(struct sh3201_data *data,
					    enum sh3201_sensor_id id,
					    const char *name)
{
	struct sh3201_sensor *sensor;
	struct iio_dev *indio_dev;
	struct iio_buffer *buffer;

	indio_dev = devm_iio_device_alloc(data->dev, sizeof(*sensor));
	if (!indio_dev)
		return NULL;

	buffer = devm_iio_kfifo_allocate(data->dev);
	if (!buffer)
		return NULL;

	iio_device_attach_buffer(indio_dev, buffer);

	indio_dev->modes = INDIO_DIRECT_MODE | INDIO_BUFFER_SOFTWARE;
	indio_dev->setup_ops = &sh3201_buffer_ops;

	sensor = iio_priv(indio_dev);
	sensor->id = id;
	sensor->data = data;

	switch (id) {
	case SH3201_ACC:
		sensor->odr = sh3201_avail_acc_sample_freqs[0];
		indio_dev->info = &sh3201_acc_info;
		indio_dev->channels = sh3201_acc_channels;
		indio_dev->num_channels = ARRAY_SIZE(sh3201_acc_channels);
		scnprintf(sensor->name, sizeof(sensor->name), "%s_accel",
			  name);
		break;
	case SH3201_GYRO:
		sensor->odr = sh3201_avail_gyro_sample_freqs[0];
		indio_dev->info = &sh3201_gryo_info;
		indio_dev->channels = sh3201_gyro_channels;
		indio_dev->num_channels = ARRAY_SIZE(sh3201_gyro_channels);
		scnprintf(sensor->name, sizeof(sensor->name), "%s_gyro",
			  name);
		break;
	default:
		return NULL;
	}

	indio_dev->name = sensor->name;

	return indio_dev;
}

static irqreturn_t sh3201_interrupt_handler(int irq, void *priv)
{
	int i, ret = 0;
	struct sh3201_data *data = priv;
	struct iio_dev *indio_dev;
	struct sh3201_sensor *sensor;
	struct sh3201_sample sample;
	struct sh3201_sample temp_sample;
	struct sh3201_int_status int_status;
	static unsigned int acce_read_cnt = 1, gyro_read_cnt = 1;

	for (i = 0; i < SH3201_NUM_SENSORS; i++) {
		indio_dev = data->iio_devs[i];
		sensor = iio_priv(indio_dev);

		if (iio_buffer_enabled(indio_dev)) {
			switch (sensor->id) {
			case SH3201_ACC:
				regmap_bulk_read(data->regmap,
					SH3201_REG_ACC_DATA_XL,
					&temp_sample.channels[0],
					sizeof(temp_sample.channels));
				acce_read_cnt++;
				break;
			case SH3201_GYRO:
				regmap_bulk_read(data->regmap,
					SH3201_REG_GYRO_DATA_XL,
					&temp_sample.channels[0],
					sizeof(temp_sample.channels));
				gyro_read_cnt++;
				break;
			default:
				break;
			}
			if (data->position == IMU_P_D_0) {
				memcpy(&sample, &temp_sample, sizeof(struct sh3201_sample));
			} else if (data->position == IMU_P_D_90) {
				sample.channels[0] = temp_sample.channels[1];
				sample.channels[1] = 0 - temp_sample.channels[0];
				sample.channels[2] = temp_sample.channels[2];
			} else {
			}

			iio_push_to_buffers_with_timestamp(indio_dev, &sample,
				ktime_get_boottime_ns());

			if ((acce_read_cnt < 10 || (acce_read_cnt % 6000) == 0) || (debug_on != 0)) {
				dev_info(data->dev, "acce read cnt=%d, raw=%d,%d,%d\n", acce_read_cnt,
					sample.channels[0], sample.channels[1], sample.channels[2]);
				dev_info(data->dev, "acce calib=%d,%d,%d\n",
					sensor->offset.x, sensor->offset.y, sensor->offset.z);
			}
			if (((gyro_read_cnt % 6000) == 0) || (debug_on != 0)) {
				dev_info(data->dev, "gyro read cnt=%d, raw=%d,%d,%d\n", gyro_read_cnt,
					sample.channels[0], sample.channels[1], sample.channels[2]);
				dev_info(data->dev, "gyro calib=%d,%d,%d\n",
					sensor->offset.x, sensor->offset.y, sensor->offset.z);
			}
		}
	}
	/* clear interrupt all flag */
	regmap_bulk_read(data->regmap, SH3201_REG_INT_STATUS0,
			&int_status.status0, sizeof(int_status));
	return IRQ_HANDLED;
}

int sh3201_irq_regs_cfg(struct sh3201_data *data, int irq_type)
{
	unsigned int val;

	if (irq_type == IRQ_TYPE_EDGE_FALLING) {
		val = SH3201_INT0_LEVEL_LOW | SH3201_INT1_LEVEL_LOW;
	} else if (irq_type == IRQ_TYPE_LEVEL_HIGH) {
		val = SH3201_INT0_LEVEL_HIGH | SH3201_INT1_LEVEL_HIGH;
	} else {
		dev_err(data->dev, "unknow irq type\n");
		return -EINVAL;
	}

	val |= SH3201_INT_NO_LATCH | SH3201_INT_CLEAR_STATUS |
	       SH3201_INT1_NORMAL | SH3201_INT0_NORMAL;

	regmap_write(data->regmap, SH3201_REG_INT_CONF, val);
	regmap_write(data->regmap, SH3201_REG_INT_LIMIT, 3);
	regmap_write(data->regmap, SH3201_REG_INT_ENABLE1,
		     SH3201_INT_GYRO_READY | SH3201_INT_ACC_READY);

	return 0;
}

static int sh3201_setup_irq(struct sh3201_data *data, int irq)
{
	struct irq_data *desc;
	u32 irq_type;
	int ret;

	desc = irq_get_irq_data(irq);
	if (!desc) {
		dev_err(data->dev, "Could not find IRQ %d\n", irq);
		return -EINVAL;
	}
	/* it must be IRQ_TYPE_EDGE_FALLING for enhancing signals */
	irq_type = IRQ_TYPE_EDGE_FALLING;

	ret = sh3201_irq_regs_cfg(data, irq_type);
	if (ret) {
		dev_err(data->dev, "cfg chip irq err\n");
		return -EINVAL;
	}

	ret = devm_request_threaded_irq(data->dev, irq, NULL,
					sh3201_interrupt_handler,
					irq_type | IRQF_ONESHOT,
					"sh3201_irq", data);
	dev_info(data->dev, "irq setup success, irq=%d, type=%d\n", irq, irq_type);
	return ret;
}

int sh3201_chip_init(struct sh3201_data *data, bool use_spi)
{
	int ret;
	unsigned int val;

	data->mode = SH3201_POWER_INIT;

	ret = regmap_read(data->regmap, SH3201_REG_DEVICE_ID, &val);
	if (ret) {
		dev_err(data->dev, "Error reading device id\n");
		return ret;
	}

	if (val != SH3201_DEVICE_ID) {
		dev_err(data->dev,
			"Failed to check device id, got %x expected %x\n",
			val, SH3201_DEVICE_ID);
		return -ENODEV;
	}

	sh3201_special_regs_reset(data);
	msleep(10);

	regmap_write(data->regmap, SH3201_REG_GYRO_CONF0,
		     SH3201_GYRO_FILTER_EN | SH3201_GYRO_BYPASS_DIS |
		     SH3201_GYRO_ON_INACT);
	regmap_write(data->regmap, SH3201_REG_GYRO_CONF1,
		     SH3201_GYRO_ODR_100HZ);
	regmap_write(data->regmap, SH3201_REG_GYRO_CONF2, SH3201_GYRO_ODRX00);
	regmap_write(data->regmap, SH3201_REG_GYRO_CONF3,
		     SH3201_GYRO_RANGE_2000);

	regmap_write(data->regmap, SH3201_REG_ACC_CONF0,
		     SH3201_ACC_CLOCK_INVERTOR_EN | SH3201_ACC_CONF0_BIT3 |
		     SH3201_ACC_FILTER_EN);
	regmap_write(data->regmap, SH3201_REG_ACC_CONF1, SH3201_ACC_ODR_125HZ);
	regmap_write(data->regmap, SH3201_REG_ACC_CONF2,
		     SH3201_ACC_CONF2_BIT7 | SH3201_ACC_ODRX025);
	regmap_write(data->regmap, SH3201_REG_ACC_CONF3, SH3201_ACC_RANGE_16G);

	dev_info(data->dev, "chip init success\n");
	return 0;
}
EXPORT_SYMBOL_GPL(sh3201_chip_init);

static int sh3201_parse_dt(struct device *dev, struct sh3201_data *data)
{
	int position = 0;
	struct device_node *np = dev->of_node;

	data->position = 0;
	if (np != NULL) {
		if (of_property_read_s32(np, "position", &position) == 0) {
			if (position < IMU_P_D_0 || position >= IMU_D_MAX) {
				goto SH3201_PARSE_DT_ERR;
			} else {
				data->position = position;
			}
		} else {
			goto SH3201_PARSE_DT_ERR;
		}
	} else {
		goto SH3201_PARSE_DT_ERR;
	}
	dev_info(data->dev, "imu position sets %d\n", data->position);
	return 0;

SH3201_PARSE_DT_ERR:
	dev_err(data->dev, "imu position sets default %d\n", data->position);
	return -ENODEV;
}

int sh3201_core_probe(struct device *dev, struct regmap *regmap, int irq,
		      bool use_spi)
{
	struct sh3201_data *data;
	int i;
	int ret;

	data = devm_kzalloc(dev, sizeof(*data), GFP_KERNEL);
	if (!data)
		return -ENOMEM;

	dev_set_drvdata(dev, (void *)data);
	mutex_init(&data->power_lock);
	data->dev = dev;
	data->regmap = regmap;
	data->irq = irq;
	dev_info(data->dev, "probe start\n");

	ret = sh3201_chip_init(data, use_spi);
	if (ret) {
		dev_err(data->dev, "chip err\n");
		return ret;
	}

	for (i = 0; i < SH3201_NUM_SENSORS; i++) {
		data->iio_devs[i] = sh3201_alloc_iiodev(data, i, "sh3201");
		if (!data->iio_devs[i]) {
			dev_err(data->dev, "iio alloc err\n");
			return -ENOMEM;
		}

		ret = devm_iio_device_register(data->dev, data->iio_devs[i]);
		if (ret) {
			dev_err(data->dev, "iio init err\n");
			return ret;
		}
	}
	sh3201_parse_dt(dev, data);

	if (irq > 0) {
		ret = sh3201_setup_irq(data, irq);
		if (ret) {
			dev_err(data->dev, "Failed to setup IRQ %d\n", irq);
			return ret;
		}
		/* default irq enabled，ajusts irq status */
		data->irq_enable = true;
	} else {
		dev_err(data->dev, "no irq pin\n");
	}
	sh3201_set_power_mode(data, SH3201_POWER_DOWN);
	dev_info(data->dev, "probe end\n");
	return 0;
}
EXPORT_SYMBOL_GPL(sh3201_core_probe);

MODULE_AUTHOR("Jason Zhang <jason.zhang@rock-chips.com>");
MODULE_DESCRIPTION("Senodia SH3201 driver");
MODULE_LICENSE("GPL v2");
