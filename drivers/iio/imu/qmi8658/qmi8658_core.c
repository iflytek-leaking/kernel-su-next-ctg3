// SPDX-License-Identifier: GPL-2.0
/*
 * QMI8658 - QST IMU, (accel, gyro)
 *
 * Copyright (c) 2023 Rockchip Electronics Co. Ltd.
 * Author: Jason Zhang <jason.zhang@rock-chips.com>
 * Copyright (C) 2023-2025 Anhui Yunshu Zhihui Technology Co., Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * IIO core driver for QMI8658, with support for I2C/SPI busses
 */

#include <linux/module.h>
#include <linux/init.h>
#include <linux/bitops.h>
#include <linux/i2c.h>
#include <linux/regmap.h>
#include <linux/delay.h>
#include <linux/acpi.h>
#include <linux/iio/iio.h>
#include <linux/iio/buffer.h>
#include <linux/iio/trigger.h>
#include <linux/iio/trigger_consumer.h>
#include <linux/iio/triggered_buffer.h>
#include <linux/iio/kfifo_buf.h>
#include <linux/iio/sysfs.h>
#include <linux/iio/events.h>
#include <linux/pm_runtime.h>
#include "qmi8658.h"
#include "qmi8658_calib.h"

#define QMI8658_CHANNEL(_type, _address, _channel2, _scan_index)	\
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

static const struct iio_event_spec qmi8658_event = {
	.type = IIO_EV_TYPE_CALIB,
	.dir = IIO_EV_DIR_NONE,
};

#define QMI8658_ACC_EVENT		\
{					\
	.type = IIO_ACCEL,		\
	.modified = 0,			\
	.scan_index = -1,		\
	.indexed = -1,			\
	.event_spec = &qmi8658_event,	\
	.num_event_specs = 1,		\
}

#define QMI8658_GYRO_EVENT		\
{					\
	.type = IIO_ANGL_VEL,		\
	.modified = 0,			\
	.scan_index = -1,		\
	.indexed = -1,			\
	.event_spec = &qmi8658_event,	\
	.num_event_specs = 1,		\
}

struct qmi8658_sample_config {
	unsigned int odr;
	unsigned int val;
	unsigned int watermark;
};

static const struct iio_chan_spec qmi8658_acc_channels[] = {
	QMI8658_CHANNEL(IIO_ACCEL, QMI8658_REG_ACC_XOUT_LSB, IIO_MOD_X, 0),
	QMI8658_CHANNEL(IIO_ACCEL, QMI8658_REG_ACC_YOUT_LSB, IIO_MOD_Y, 1),
	QMI8658_CHANNEL(IIO_ACCEL, QMI8658_REG_ACC_ZOUT_LSB, IIO_MOD_Z, 2),
	IIO_CHAN_SOFT_TIMESTAMP(3),
	QMI8658_ACC_EVENT,
};

static const struct iio_chan_spec qmi8658_gyro_channels[] = {
	QMI8658_CHANNEL(IIO_ANGL_VEL, QMI8658_REG_GYR_XOUT_LSB, IIO_MOD_X, 0),
	QMI8658_CHANNEL(IIO_ANGL_VEL, QMI8658_REG_GYR_YOUT_LSB, IIO_MOD_Y, 1),
	QMI8658_CHANNEL(IIO_ANGL_VEL, QMI8658_REG_GYR_ZOUT_LSB, IIO_MOD_Z, 2),
	IIO_CHAN_SOFT_TIMESTAMP(3),
	QMI8658_GYRO_EVENT,
};

static int debug_on = 0;
static const int qmi8658_avail_sample_freqs[] = { 28, 56, 448 };

struct qmi8658_sample_config qmi8658_sample_configs[] = {
	{
		.odr = 28,
		.val = QMI8658_ODR_30HZ_REG_VALUE,
		.watermark = 0x2a,
	}, {
		.odr = 56,
		.val = QMI8658_ODR_59HZ_REG_VALUE,
		.watermark = 0x04,
	}, {
		.odr = 448,
		.val = QMI8658_ODR_470HZ_REG_VALUE,
		.watermark = 0x01,
	},
};

static int qmi8658_get_data(struct qmi8658_data *data, unsigned long address,
			    int *val)
{
	int ret;
	__le16 sample;

	mutex_lock(&data->lock);

	ret = regmap_bulk_read(data->regmap, address, &sample, sizeof(sample));
	if (ret)
		goto out;

	*val = sign_extend32(le16_to_cpu(sample), 15);

out:
	mutex_unlock(&data->lock);

	return ret;
}

static int qmi8658_read_average(struct qmi8658_sensor *sensor,
				unsigned int reg, int *average)
{
	struct qmi8658_data *data = sensor->data;
	__le16 sample[3];
	int i;
	int axis;
	int sum[3] = { 0 };
	int ret;

	if (data->fifo_enabled) {
		ret = regmap_update_bits(data->regmap, QMI8658_REG_FIFO_CTRL,
					 QMI8658_FIFO_MODE_MASK,
					 QMI8658_FIFO_MODE_BYPASS);
		if (ret)
			goto out;
	}

	for (axis = 0; axis < 3; ++axis)
		average[axis] = 0;

	for (i = 0; i < 20; ++i) {
		usleep_range(2000, 2100);
		ret = regmap_noinc_read(data->regmap, reg, sample,
					sizeof(sample));
		if (ret < 0)
			goto out;

		for (axis = 0; axis < 3; ++axis)
			sum[axis] += sign_extend32(le16_to_cpu(sample[axis]),
						   15);
	}

	for (axis = 0; axis < 3; ++axis)
		average[axis] = sum[axis] / 20;

out:
	if (data->fifo_enabled)
		regmap_update_bits(data->regmap, QMI8658_REG_FIFO_CTRL,
				   QMI8658_FIFO_MODE_MASK,
				   QMI8658_FIFO_MODE_FIFO);

	return ret;
}

static unsigned int qmi8658_get_enable_val(struct iio_dev *indio_dev,
					   bool enabled)
{
	struct qmi8658_sensor *sensor = iio_priv(indio_dev);
	unsigned int val = 0;

	switch (sensor->id) {
	case QMI8658_ACC:
		val = enabled ? QMI8658_ACC_ENABLE : QMI8658_ACC_DISABLE;
		break;
	case QMI8658_GYRO:
		val = enabled ? QMI8658_GYRO_ENABLE : QMI8658_GYRO_DISABLE;
		break;
	default:
		return -EINVAL;
	}

	return val;
}

static unsigned int qmi8658_get_enable_mask(struct iio_dev *indio_dev)
{
	struct qmi8658_sensor *sensor = iio_priv(indio_dev);
	unsigned int mask = 0;

	switch (sensor->id) {
	case QMI8658_ACC:
		mask = QMI8658_ACC_ENABLE_MASK;
		break;
	case QMI8658_GYRO:
		mask = QMI8658_GYRO_ENABLE_MASK;
		break;
	default:
		return -EINVAL;
	}

	return mask;
}

static int qmi8658_onoff_sensor(struct qmi8658_data *data,
				unsigned long active)
{
	int i;
	int ret;
	unsigned int val = 0;
	unsigned int mask = 0;

	for_each_set_bit(i, &active, QMI8658_NUM_SENSORS) {
		ret = qmi8658_get_enable_val(data->iio_devs[i], true);
		if (ret < 0)
			return ret;

		val |= ret;

		ret = qmi8658_get_enable_mask(data->iio_devs[i]);
		if (ret < 0)
			return ret;

		mask |= ret;
	}

	for_each_clear_bit(i, &active, QMI8658_NUM_SENSORS) {
		ret = qmi8658_get_enable_val(data->iio_devs[i], false);
		if (ret < 0)
			return ret;

		val |= ret;

		ret = qmi8658_get_enable_mask(data->iio_devs[i]);
		if (ret < 0)
			return ret;

		mask |= ret;
	}

	return regmap_update_bits(data->regmap, QMI8658_REG_CTRL7, mask, val);
}

static void qmi8658_update_status(struct qmi8658_data *data)
{
	int i = 0;
	int id;

	data->active_num = 0;
	for_each_set_bit(id, &data->active_sensors, QMI8658_NUM_SENSORS) {
		data->active_num++;
		data->active_ids[i] = id;
		i++;
	}
}

static void qmi8658_update_odr(struct qmi8658_data *data)
{
	struct qmi8658_sensor *sensor;
	int id;
	unsigned int max_odr = 0;

	for_each_set_bit(id, &data->active_sensors, QMI8658_NUM_SENSORS) {
		sensor = iio_priv(data->iio_devs[id]);
		max_odr = max_t(unsigned int, max_odr, sensor->odr);
	}

	if (max_odr)
		data->odr = max_odr;
}

static int qmi8658_wait_cmd_done(struct qmi8658_data *data, bool ack)
{
	int i;
	int ret;
	unsigned int val;
	unsigned int reg;
	unsigned int status;

	if (data->ss_enabled) {
		reg = QMI8658_REG_STATUS1;
		status = 0x01;
	} else {
		reg = QMI8658_REG_STATUSINT;
		status = QMI8658_CTRL9_CMD_DONE;
	}

	for (i = 0; i < 100; ++i) {
		usleep_range(1000, 2000);
		ret = regmap_read(data->regmap, reg, &val);
		if (ret)
			continue;

		/* Wait until the bit is cleared. */
		if (ack && !(val & status))
			return 0;

		/* Wait until the bit is set. */
		if (!ack && (val & status))
			return 0;
	}

	return -EAGAIN;
}

static int qmi8658_write_ctl9_cmd(struct qmi8658_data *data, unsigned int cmd)
{
	int i;
	int ret;

	for (i = 0; i < 3; ++i) {
		ret = regmap_write(data->regmap, QMI8658_REG_CTRL9, cmd);
		if (ret) {
			usleep_range(1000, 2000);
			continue;
		}

		ret = qmi8658_wait_cmd_done(data, false);
		if (ret)
			continue;

		ret = regmap_write(data->regmap, QMI8658_REG_CTRL9,
				   QMI8658_CRTL9_ACK);
		if (ret) {
			usleep_range(1000, 2000);
			continue;
		}

		ret = qmi8658_wait_cmd_done(data, true);
		if (!ret)
			break;
	}

	return ret;
}

static int qmi8658_set_odr(struct qmi8658_data *data, u32 odr)
{
	struct qmi8658_sensor *sensor;
	struct qmi8658_sample_config *config;
	int i;
	int ret;
	unsigned int reg;

	for (i = 0; i < ARRAY_SIZE(qmi8658_sample_configs); ++i)
		if (qmi8658_sample_configs[i].odr == odr)
			break;

	if (i == ARRAY_SIZE(qmi8658_sample_configs))
		return -EINVAL;

	config = &qmi8658_sample_configs[i];
	for (i = 0; i < QMI8658_NUM_SENSORS; ++i) {
		sensor = iio_priv(data->iio_devs[i]);

		switch (sensor->id) {
		case QMI8658_ACC:
			reg = QMI8658_REG_CTRL2;
			break;
		case QMI8658_GYRO:
			reg = QMI8658_REG_CTRL3;
			break;
		default:
			return -EINVAL;
		}

		ret = regmap_update_bits(data->regmap, reg, QMI8658_ODR_MASK,
					 config->val);
		if (ret)
			return ret;
	}

	ret = regmap_write(data->regmap, QMI8658_REG_FIFO_WM,
			   config->watermark);

	data->odr = odr;
	dev_info(data->dev, "set odr[%d] success\n", odr);
	return 0;
}

static int qmi8658_read_raw(struct iio_dev *indio_dev,
			    struct iio_chan_spec const *chan,
			    int *val, int *val2, long mask)
{
	struct qmi8658_sensor *sensor = iio_priv(indio_dev);
	struct qmi8658_data *data = sensor->data;
	int ret;

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		ret = qmi8658_get_data(data, chan->address, val);
		if (ret)
			return ret;
		return IIO_VAL_INT;
	case IIO_CHAN_INFO_SCALE:
		switch (sensor->id) {
		case QMI8658_ACC:
			*val = 980665ULL;
			*val2 = 100000ULL * 4096;
			return IIO_VAL_FRACTIONAL;
		case QMI8658_GYRO:
			*val = 314159ULL;
			*val2 = 18000000ULL * 32;
			return IIO_VAL_FRACTIONAL;
		default:
			return -EINVAL;
		}
	case IIO_CHAN_INFO_OFFSET:
		ret = qmi8658_read_cdata(sensor);
		if ((ret < 0) || (sensor->calibrated != 1)) {
			*val = 0;
			return IIO_VAL_INT;
		}
		dev_info(data->dev, "read offset x=%d, y=%d, z=%d\n",
			sensor->offset.x, sensor->offset.y, sensor->offset.z);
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

static int qmi8658_read_avail(struct iio_dev *indio_dev,
			      struct iio_chan_spec const *chan,
			      const int **vals, int *type, int *length,
			      long mask)
{
	switch (mask) {
	case IIO_CHAN_INFO_SAMP_FREQ:
		*type = IIO_VAL_INT;
		*vals = qmi8658_avail_sample_freqs;
		*length = ARRAY_SIZE(qmi8658_avail_sample_freqs);
		return IIO_AVAIL_LIST;
	default:
		return -EINVAL;
	}
}

int qmi8658_fifo_pre_setup(struct qmi8658_data *data, unsigned int odr)
{
	int ret;

	ret = qmi8658_onoff_sensor(data, 0x00);
	if (ret < 0) {
		dev_err(data->dev, "Failed to disable all sensor\n");
		return ret;
	}

	ret = qmi8658_set_odr(data, odr);
	if (ret) {
		dev_err(data->dev, "Failed to restore ODR\n");
		return ret;
	}

	return 0;
}
EXPORT_SYMBOL_GPL(qmi8658_fifo_pre_setup);

int qmi8658_fifo_post_setup(struct qmi8658_data *data)
{
	int ret;

	usleep_range(2000, 3000);

	ret = qmi8658_write_ctl9_cmd(data, QMI8658_CRTL9_RST_FIFO);
	if (ret) {
		dev_err(data->dev, "Failed to reset FIFO\n");
		return ret;
	}

	usleep_range(2000, 3000);

	ret = qmi8658_onoff_sensor(data, data->active_sensors);
	if (ret) {
		dev_err(data->dev, "Failed to enable sensor\n");
		return ret;
	}

	data->fifo_reset = true;
	ktime_get_ts64(&data->fifo_reset_ts);

	return 0;
}
EXPORT_SYMBOL_GPL(qmi8658_fifo_post_setup);

static int qmi8658_set_smpl_freq(struct qmi8658_data *data,
				 struct iio_dev *indio_dev, u32 odr)
{
	struct qmi8658_sensor *sensor = iio_priv(indio_dev);
	int ret;

	ret = qmi8658_fifo_pre_setup(data, odr);
	if (ret)
		return ret;

	ret = qmi8658_fifo_post_setup(data);
	if (ret)
		return ret;

	sensor->odr = odr;

	return 0;
}

static int qmi8658_write_raw(struct iio_dev *indio_dev,
			    struct iio_chan_spec const *chan,
			    int val, int val2, long mask)
{
	struct qmi8658_sensor *sensor = iio_priv(indio_dev);
	struct qmi8658_data *data = sensor->data;
	int ret;

	switch (mask) {
	case IIO_CHAN_INFO_SCALE:
		/* TODO */
		break;
	case IIO_CHAN_INFO_SAMP_FREQ:
		mutex_lock(&data->lock);
		ret = qmi8658_set_smpl_freq(data, indio_dev, val);
		mutex_unlock(&data->lock);

		if (ret)
			return ret;

		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static int qmi8658_write_raw_get_fmt(struct iio_dev *indio_dev,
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

static ssize_t qmi8658_calibrate_store(struct device *dev,
				       struct device_attribute *attr,
				       const char *buf, size_t size)
{
	struct iio_dev *indio_dev = dev_to_iio_dev(dev);
	struct qmi8658_sensor *sensor = iio_priv(indio_dev);
	struct qmi8658_data *data = sensor->data;
	unsigned int base;
	bool enabled;
	u64 ev;
	s32 *offset;
	int average[3];
	int max_output;
	int axis;
	int ret;

	if (kstrtobool(buf, &enabled) || !enabled)
		return -EINVAL;

	switch (sensor->id) {
	case QMI8658_ACC:
		base = QMI8658_REG_ACC_XOUT_LSB;
		break;
	case QMI8658_GYRO:
		base = QMI8658_REG_GYR_XOUT_LSB;
		break;
	default:
		return -EINVAL;
	}

	mutex_lock(&data->lock);
	ret = qmi8658_read_average(sensor, base, average);
	mutex_unlock(&data->lock);
	if (ret < 0)
		return ret;

	offset = &sensor->offset.x;
	for (axis = 0; axis < 3; ++axis) {
		switch (sensor->id) {
		case QMI8658_ACC:
			switch (axis) {
			case 0:
				max_output = 0;
				break;
			case 1:
				max_output = 0;
				break;
			case 2:
				max_output = 4096;
				break;
			default:
				break;
			}
			break;
		case QMI8658_GYRO:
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
	ret = qmi8658_write_cdata(sensor);
	if (ret < 0)
		return ret;

	switch (sensor->id) {
	case QMI8658_ACC:
		ev = IIO_UNMOD_EVENT_CODE(IIO_ACCEL, 0, IIO_EV_TYPE_CALIB,
					  IIO_EV_DIR_NONE);
		break;
	case QMI8658_GYRO:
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
		       qmi8658_calibrate_store, 0);

static ssize_t qmi8658_calibclear_store(struct device *dev,
	struct device_attribute *attr, const char *buf, size_t size)
{
	int ret;
	struct iio_dev *indio_dev = dev_to_iio_dev(dev);
	struct qmi8658_sensor *sensor = iio_priv(indio_dev);
	struct qmi8658_data *data = sensor->data;

	sensor->offset.x = 0;
	sensor->offset.y = 0;
	sensor->offset.z = 0;
	sensor->calibrated = 0;
	ret = qmi8658_write_cdata(sensor);
	if (ret < 0)
		return ret;
	iio_push_event(indio_dev, 0, ktime_get_boottime_ns());
	dev_info(data->dev, "calib data clear success\n");
	return size;
}

static IIO_DEVICE_ATTR(in_accel_calibclear, 0200, NULL,
	qmi8658_calibclear_store, 0);

static ssize_t qmi8658_debug_store(struct device *dev,
	struct device_attribute *attr, const char *buf, size_t size)
{
	debug_on = 1;
	return size;
}

static IIO_DEVICE_ATTR(in_imu_debug, 0200, NULL,
	qmi8658_debug_store, 0);

static struct attribute *qmi8658_accel_attributes[] = {
	&iio_dev_attr_in_accel_calibrate.dev_attr.attr,
	&iio_dev_attr_in_accel_calibclear.dev_attr.attr,
	&iio_dev_attr_in_imu_debug.dev_attr.attr,
	NULL,
};

static const struct attribute_group qmi8658_accel_attribute_group = {
	.attrs = qmi8658_accel_attributes,
};

static const struct iio_info qmi8658_acc_info = {
	.attrs = &qmi8658_accel_attribute_group,
	.read_raw = qmi8658_read_raw,
	.read_avail = qmi8658_read_avail,
	.write_raw = qmi8658_write_raw,
	.write_raw_get_fmt = qmi8658_write_raw_get_fmt,
};

static IIO_DEVICE_ATTR(in_anglvel_calibrate, 0200, NULL,
		       qmi8658_calibrate_store, 0);

static IIO_DEVICE_ATTR(in_anglvel_calibclear, 0200, NULL,
	qmi8658_calibclear_store, 0);

static struct attribute *qmi8658_anglvel_attributes[] = {
	&iio_dev_attr_in_anglvel_calibrate.dev_attr.attr,
	&iio_dev_attr_in_anglvel_calibclear.dev_attr.attr,
	NULL,
};

static const struct attribute_group qmi8658_anglvel_attribute_group = {
	.attrs = qmi8658_anglvel_attributes,
};

static const struct iio_info qmi8658_gryo_info = {
	.attrs = &qmi8658_anglvel_attribute_group,
	.read_raw = qmi8658_read_raw,
	.read_avail = qmi8658_read_avail,
	.write_raw = qmi8658_write_raw,
	.write_raw_get_fmt = qmi8658_write_raw_get_fmt,
};

static int qmi8658_buffer_preenable(struct iio_dev *indio_dev)
{
	struct qmi8658_sensor *sensor = iio_priv(indio_dev);
	struct qmi8658_data *data = sensor->data;
	int ret;

	mutex_lock(&data->lock);

	set_bit(sensor->id, &data->active_sensors);
	qmi8658_update_status(data);
	qmi8658_update_odr(data);

	ret = qmi8658_fifo_pre_setup(data, data->odr);
	if (ret)
		goto out;

	ret = qmi8658_fifo_post_setup(data);

out:
	mutex_unlock(&data->lock);

	return ret;
}

static int qmi8658_buffer_postdisable(struct iio_dev *indio_dev)
{
	struct qmi8658_sensor *sensor = iio_priv(indio_dev);
	struct qmi8658_data *data = sensor->data;
	int ret;

	mutex_lock(&data->lock);

	clear_bit(sensor->id, &data->active_sensors);
	qmi8658_update_status(data);
	qmi8658_update_odr(data);

	ret = qmi8658_fifo_pre_setup(data, data->odr);
	if (ret)
		goto out;

	ret = qmi8658_fifo_post_setup(data);

out:
	mutex_unlock(&data->lock);

	return ret;
}

static const struct iio_buffer_setup_ops qmi8658_buffer_ops = {
	.preenable = qmi8658_buffer_preenable,
	.postdisable = qmi8658_buffer_postdisable,
};

static struct iio_dev *qmi8658_alloc_iiodev(struct qmi8658_data *data,
					    enum qmi8658_sensor_id id,
					    const char *name)
{
	struct qmi8658_sensor *sensor;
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
	indio_dev->setup_ops = &qmi8658_buffer_ops;

	sensor = iio_priv(indio_dev);
	sensor->id = id;
	sensor->data = data;
	sensor->odr = QMI8658_ODR_470HZ_REG_VALUE;

	switch (id) {
	case QMI8658_ACC:
		indio_dev->info = &qmi8658_acc_info;
		indio_dev->channels = qmi8658_acc_channels;
		indio_dev->num_channels = ARRAY_SIZE(qmi8658_acc_channels);
		scnprintf(sensor->name, sizeof(sensor->name), "%s_accel",
			  name);
		break;
	case QMI8658_GYRO:
		indio_dev->info = &qmi8658_gryo_info;
		indio_dev->channels = qmi8658_gyro_channels;
		indio_dev->num_channels = ARRAY_SIZE(qmi8658_gyro_channels);
		scnprintf(sensor->name, sizeof(sensor->name), "%s_gyro",
			  name);
		break;
	default:
		return NULL;
	}

	indio_dev->name = sensor->name;

	return indio_dev;
}

static int qmi8658_config_fifo(struct qmi8658_data *data)
{
	int ret;

	ret = regmap_write(data->regmap, QMI8658_REG_FIFO_CTRL,
			   QMI8658_FIFO_SIZE_16_SMPL |
			   QMI8658_FIFO_MODE_FIFO);
	if (ret)
		return ret;

	ret = regmap_write(data->regmap, QMI8658_REG_FIFO_WM, QMI8658_WM_DEF);
	if (ret)
		return ret;

	ret = qmi8658_write_ctl9_cmd(data, QMI8658_CRTL9_RST_FIFO);
	if (ret)
		return ret;

	return 0;
}

static int qmi8658_read_fifo(struct qmi8658_data *data)
{
	struct qmi8658_sample sample;
	struct iio_dev *indio_dev;
	struct timespec64 now, delta;
	int i;
	int id;
	int ret;
	unsigned int val;
	unsigned int count;
	unsigned int level;
	unsigned int len;
	unsigned int step;
	unsigned int offset;
	u8 buf[QMI8658_FIFO_MAX_SMPL_LENGTH];

	ret = regmap_bulk_read(data->regmap, QMI8658_REG_FIFO_COUNT, &val, 2);
	if (ret < 0)
		goto out;

	if (!data->active_num)
		goto clear;

	step = data->active_num * QMI8658_FIFO_MIN_SMPL_LENGTH;

	level = val & ((QMI8658_FIFO_SMPL_CNT_MSB_MSK << 8) |
		       QMI8658_FIFO_SMPL_CNT_LSB_MSK);
	len = level / (3 * data->active_num) * (6 * data->active_num);
	len = min_t(unsigned int, len, QMI8658_FIFO_MAX_SMPL_LENGTH);

	if (!len) {
		dev_err(data->dev, "Invalid sample count %d\n", len);
		goto clear;
	}

	ret = qmi8658_write_ctl9_cmd(data, QMI8658_CRTL9_REQ_FIFO);
	if (ret < 0)
		goto clear;

	ret = regmap_noinc_read(data->regmap, QMI8658_REG_FIFO_DATA, buf, len);
	if (ret)
		goto clear;

	/* NOTE: Flush FIFO data. */
	if (data->fifo_reset) {
		ktime_get_ts64(&now);
		delta = timespec64_sub(now, data->fifo_reset_ts);
		if (timespec64_to_ns(&delta) < 1000000000)
			goto clear;

		data->fifo_reset = false;
	}

	for (count = 0; count < len; count += step) {
		for (i = 0; i < data->active_num; ++i) {
			id = data->active_ids[i];
			indio_dev = data->iio_devs[id];
			offset = i * QMI8658_FIFO_MIN_SMPL_LENGTH + count;

			memcpy(sample.channels, &buf[offset],
			       QMI8658_FIFO_MIN_SMPL_LENGTH);

			iio_push_to_buffers_with_timestamp(indio_dev, &sample,
						ktime_get_boottime_ns());
		}
	}

clear:
	/* Clear FIFO status */
	ret = regmap_update_bits(data->regmap, QMI8658_REG_FIFO_CTRL,
				 QMI8658_FIFO_RD_MODE_MASK,
				 QMI8658_FIFO_WRITE_MODE);

out:
	return ret;
}

static int qmi8658_read_data(struct qmi8658_data *data)
{
	struct qmi8658_sensor *sensor;
	struct qmi8658_sample sample;
	struct iio_dev *indio_dev;
	int i;
	int ret;
	unsigned int val;
	unsigned int reg;
	static unsigned int acce_read_cnt = 1, gyro_read_cnt = 1;

	ret = regmap_read(data->regmap, QMI8658_REG_STATUSINT, &val);
	if (ret)
		return ret;

	if (!(val & QMI8658_DATA_AVAIL) || !(val & QMI8658_DATA_LOCKED))
		return -EAGAIN;

	for (i = 0; i < QMI8658_NUM_SENSORS; ++i) {
		indio_dev = data->iio_devs[i];
		sensor = iio_priv(indio_dev);

		if (!iio_buffer_enabled(indio_dev))
			continue;

		switch (sensor->id) {
		case QMI8658_ACC:
			reg = QMI8658_REG_ACC_XOUT_LSB;
			acce_read_cnt++;
			break;
		case QMI8658_GYRO:
			reg = QMI8658_REG_GYR_XOUT_LSB;
			gyro_read_cnt++;
			break;
		default:
			return -EINVAL;
		}

		ret = regmap_bulk_read(data->regmap, reg, sample.channels,
			sizeof(sample.channels));
		if (ret) {
			dev_err(data->dev, "irq read err\n");
			return ret;
		}
		/* prints one set of raw data per min */
		if ((acce_read_cnt % 3000 == 0) || (debug_on != 0)) {
			dev_info(data->dev, "acce cnt=%d, raw=%d,%d,%d\n", acce_read_cnt,
				sample.channels[0], sample.channels[1], sample.channels[2]);
			dev_info(data->dev, "acce calib=%d,%d,%d\n",
				sensor->offset.x, sensor->offset.y, sensor->offset.z);
		}
		if ((gyro_read_cnt % 3000 == 0) || (debug_on != 0)) {
			dev_info(data->dev, "gyro cnt=%d, raw=%d,%d,%d\n", gyro_read_cnt,
				sample.channels[0], sample.channels[1], sample.channels[2]);
			dev_info(data->dev, "gyro calib=%d,%d,%d\n",
				sensor->offset.x, sensor->offset.y, sensor->offset.z);
		}
		iio_push_to_buffers_with_timestamp(indio_dev, &sample, ktime_get_boottime_ns());
	}
	return 0;
}

int qmi8658_chip_init(struct qmi8658_data *data, bool use_spi)
{
	int ret;
	unsigned int val;

	ret = regmap_read(data->regmap, QMI8658_REG_WHO_AM_I, &val);
	if (ret) {
		dev_err(data->dev, "Error reading who am I\n");
		return ret;
	}

	if (val != QMI8658_CHIP_ID) {
		dev_err(data->dev,
			"Failed to check who am I, got %x expected %x\n",
			val, QMI8658_CHIP_ID);
		return -ENODEV;
	}

	ret = regmap_write(data->regmap, QMI8658_REG_RESET, QMI8658_SW_RESET);
	if (ret)
		return ret;

	ret = regmap_write(data->regmap, QMI8658_REG_CTRL1, QMI8658_ADDR_AI_BE);
	if (ret)
		return ret;

	/* ±8g, odr = 479hz */
	ret = regmap_write(data->regmap, QMI8658_REG_CTRL2,
			   QMI8658_ACC_RANGE_DEF |
			   QMI8658_ODR_470HZ_REG_VALUE);
	if (ret)
		return ret;

	/* 1024dps, odr = 479hz */
	ret = regmap_write(data->regmap, QMI8658_REG_CTRL3,
			   QMI8658_GYR_RANGE_1024DPS |
			   QMI8658_ODR_470HZ_REG_VALUE);
	if (ret)
		return ret;

	val = data->ss_enabled ? QMI8658_SYNC_SAMPLE_ENABLE :
				 QMI8658_SYNC_SAMPLE_DISABLE;
	ret = regmap_update_bits(data->regmap, QMI8658_REG_CTRL7,
				 QMI8658_SYNC_SAMPLE_MASK, val);
	if (ret)
		return ret;

	if (data->fifo_enabled) {
		ret = regmap_write(data->regmap, QMI8658_REG_CTRL8,
				   QMI8658_CTRL9_HS_STATUSINT);
		if (ret)
			return ret;

		ret = qmi8658_config_fifo(data);
		if (ret)
			return ret;
	}

	return 0;
}
EXPORT_SYMBOL_GPL(qmi8658_chip_init);

static irqreturn_t qmi8658_interrupt_handler(int irq, void *priv)
{
	struct qmi8658_data *data = priv;

	mutex_lock(&data->lock);

	if (data->fifo_enabled)
		qmi8658_read_fifo(data);
	else
		qmi8658_read_data(data);

	mutex_unlock(&data->lock);

	return IRQ_HANDLED;
}

static int qmi8658_setup_irq(struct qmi8658_data *data, int irq)
{
	struct irq_data *desc;
	u32 irq_type;
	int ret;

	desc = irq_get_irq_data(irq);
	if (!desc) {
		dev_err(data->dev, "Could not find IRQ %d\n", irq);
		return -EINVAL;
	}

	irq_type = irqd_get_trigger_type(desc);

	ret = devm_request_threaded_irq(data->dev, irq, NULL,
					qmi8658_interrupt_handler,
					irq_type | IRQF_ONESHOT,
					"qmi8658_irq", data);

	return ret;
}

int qmi8658_core_probe(struct device *dev, struct regmap *regmap, int irq,
		       bool use_spi)
{
	struct qmi8658_data *data;
	struct device_node *node = dev->of_node;
	int i;
	int ret;

	data = devm_kzalloc(dev, sizeof(*data), GFP_KERNEL);
	if (!data)
		return -ENOMEM;

	dev_set_drvdata(dev, (void *)data);
	mutex_init(&data->lock);
	data->dev = dev;
	data->regmap = regmap;
	data->irq = irq;
	data->odr = QMI8658_ODR_470HZ_REG_VALUE;
	data->watermark = QMI8658_WM_DEF;
	data->max_watermark = QMI8658_FIFO_MAX_WTM;
	data->fifo_enabled = of_property_read_bool(node, "qst,fifo-enabled");
	data->ss_enabled = of_property_read_bool(node, "qst,ss-enabled");

	ret = qmi8658_chip_init(data, use_spi);
	if (ret) {
		dev_err(data->dev, "chip init fail\n");
		return ret;
	}
	for (i = 0; i < QMI8658_NUM_SENSORS; ++i) {
		data->iio_devs[i] = qmi8658_alloc_iiodev(data, i, "qmi8658");
		if (!data->iio_devs[i])
			return -ENOMEM;

		ret = devm_iio_device_register(data->dev, data->iio_devs[i]);
		if (ret)
			return ret;
	}

	if (irq > 0) {
		ret = qmi8658_setup_irq(data, irq);
		if (ret)
			dev_err(data->dev, "Failed to setup IRQ %d\n", irq);
	} else {
		dev_info(data->dev, "Not setting up IRQ trigger\n");
	}

	return 0;
}
EXPORT_SYMBOL_GPL(qmi8658_core_probe);

MODULE_AUTHOR("Jason Zhang <jason.zhang@rock-chips.com>");
MODULE_DESCRIPTION("QST QMI8658 driver");
MODULE_LICENSE("GPL v2");
