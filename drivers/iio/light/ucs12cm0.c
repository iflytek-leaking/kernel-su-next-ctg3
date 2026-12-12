// SPDX-License-Identifier: GPL-2.0
/*
 * UCS12CM0 illuminance and correlated color temperature sensor
 *
 * Copyright (C) 2022-2025 ROCKCHIP.
 * Author: Jason Zhang <jason.zhang@rock-chips.com>
 * Copyright (C) 2022-2025 Anhui Yunshu Zhihui Technology Co., Ltd.
 *
 * IIO driver for UCS12CM0 (7-bit I2C slave address 0x38)
 */
#include <linux/module.h>
#include <linux/mod_devicetable.h>
#include <linux/i2c.h>
#include <linux/mutex.h>
#include <linux/err.h>
#include <linux/of.h>
#include <linux/delay.h>
#include <linux/util_macros.h>
#include <linux/iio/iio.h>
#include <linux/iio/sysfs.h>
#include <linux/gpio.h>
#include <linux/of_gpio.h>
#include <linux/interrupt.h>
#include <linux/iio/triggered_buffer.h>
#include <linux/iio/kfifo_buf.h>
#include <linux/iio/buffer.h>
#include <linux/iio/events.h>
#include <linux/sensor-dev.h>

#define UCS12CM0_SYS_CTRL 0x00
#define UCS12CM0_INT_CTRL 0x01
#define UCS12CM0_INT_FLAG 0x02
#define UCS12CM0_WAIT 0x03
#define UCS12CM0_ALS_GAIN 0x04
#define UCS12CM0_ALS_TIME 0x05
#define UCS12CM0_PS_LED 0x06
#define UCS12CM0_PS_GAIN 0x07
#define UCS12CM0_PS_PULSE 0x08
#define UCS12CM0_PS_TIME 0x09
#define UCS12CM0_PS_AVERAGE 0x0a
#define UCS12CM0_PS_PERSIST 0x0b
#define UCS12CM0_ALS_THDLL 0x0c
#define UCS12CM0_ALS_THDLH 0x0d
#define UCS12CM0_ALS_THDHL 0x0e
#define UCS12CM0_ALS_THDHH 0x0f
#define UCS12CM0_PS_THDLL 0x10
#define UCS12CM0_PS_THDLH 0x11
#define UCS12CM0_PS_THDHL 0x12
#define UCS12CM0_PS_THDHH 0x13
#define UCS12CM0_PS_OFFSET_L 0x14
#define UCS12CM0_PS_OFFSET_H 0x15
#define UCS12CM0_PS_DATA_L 0x18
#define UCS12CM0_PS_DATA_H 0x19
#define UCS12CM0_CLS_R_DATA_L 0x1c
#define UCS12CM0_CLS_R_DATA_H 0x1d
#define UCS12CM0_CLS_G_DATA_L 0x1e
#define UCS12CM0_CLS_G_DATA_H 0x1f
#define UCS12CM0_CLS_B_DATA_L 0x20
#define UCS12CM0_CLS_B_DATA_H 0x21
#define UCS12CM0_CLS_W_DATA_L 0x22
#define UCS12CM0_CLS_W_DATA_H 0x23
#define UCS12CM0_IR_DATA_L 0x24
#define UCS12CM0_IR_DATA_H 0x25
#define UCS12CM0_ID 0xbc

/* bis of the SYS_CTRL register */
#define UCS12CM0_EN_CLS BIT(0)	/* Enables CLS function */
#define UCS12CM0_EN_IR BIT(1)	/* Enables IR function */
#define UCS12CM0_EN_FRST BIT(5)	/* Enables Brown Out Reset circuit */
#define UCS12CM0_EN_WAIT BIT(6)	/* Waiting time will be inserted between two
				 * measurements
				 */
#define UCS12CM0_SWRST BIT(7)	/* Software reset. Reset all register to
				 * default value
				 */

/* bis of the INT_FLAG register */
#define UCS12CM0_INT_CLS BIT(0)	/* CLS Interrupt flag. It correlation with
				 * sensor data and CLS high/low threshold.
				 * Write zero to clear the flag.
				 */
#define UCS12CM0_INT_DATA BIT(6)/* It shows if any data is invalid after
				 * completion of each conversion cycle. This
				 * bit is read-only.
				 */
#define UCS12CM0_INT_POR BIT(7)	/* Power-On-Reset Interrupt flag trigger the
				 * INT pin when the flag sets to one. Write
				 * zero to clear the flag.
				 */

#define UCS12CM0_CCT_CHANNEL(_si, _mod) { \
		.type = IIO_CCT, \
		.address = _si, \
		.channel2 = _mod, \
		.info_mask_separate = BIT(IIO_CHAN_INFO_RAW) | \
				      BIT(IIO_CHAN_INFO_SCALE) | \
				      BIT(IIO_CHAN_INFO_AVERAGE_RAW), \
		.info_mask_shared_by_all = BIT(IIO_CHAN_INFO_SAMP_FREQ), \
		.info_mask_shared_by_all_available = BIT(IIO_CHAN_INFO_SAMP_FREQ), \
		.modified = 1, \
		.scan_index = _si, \
		.scan_type = { \
			.sign = 'u', \
			.realbits = 16, \
			.storagebits = 16, \
		}, \
	}

static const struct iio_event_spec ucs12cm0_event = {
	.type = IIO_EV_TYPE_CALIB,
	.dir = IIO_EV_DIR_NONE,
};

#define UCS12CM0_CCT_EVENT { \
		.type = IIO_CCT, \
		.modified = 0, \
		.scan_index = -1, \
		.indexed = -1, \
		.event_spec = &ucs12cm0_event, \
		.num_event_specs = 1, \
	}

enum {
	UCS12CM0_CCT_READ,
	UCS12CM0_CCT_GREEN,
	UCS12CM0_CCT_BLUE,
	UCS12CM0_CCT_WHITE,
	UCS12CM0_CCT_ALL
};

struct ucs12cm0_scan {
	u16 chans[4];
	/* Ensure natural alignment of timestamp */
	s64 timestamp;
};

struct ucs12cm0_data_summation {
	u16 count;
	u32 r_sum;
	u32 g_sum;
	u32 b_sum;
	u32 w_sum;
};

struct ucs12cm0_data {
	struct i2c_client *client;
	struct mutex active_lock;
	int active_flag;
	int result_ready;
	int irq;
	wait_queue_head_t result_ready_queue;
	u8 calibrated[UCS12CM0_CCT_ALL];
	u16 chans[4];
	u32 raw[UCS12CM0_CCT_ALL];
	u32 average[UCS12CM0_CCT_ALL];
	u32 hz;
	u32 uhz;
	u8 cgadv;/* current dev  factory */
	u8 cgafa;/* current gain factory */
	u8 csfrqo;/* current soft freq offset  */
};

struct ucs12cm0_cls_config {
	u32 hz;
	u32 uhz;
	u8 gain;
	u8 time;
	u8 wait;
	u8 gadv;/* dev  factory */
	u8 gafa;/* gain factory */
	u8 sfrqo;/* soft freq offset  */
};

static const u8 ucs12cm0_chan_regs[UCS12CM0_CCT_ALL] = {
	UCS12CM0_CLS_R_DATA_L,
	UCS12CM0_CLS_G_DATA_L,
	UCS12CM0_CLS_B_DATA_L,
	UCS12CM0_CLS_W_DATA_L
};

static const struct iio_chan_spec ucs12cm0_channels[] = {
	UCS12CM0_CCT_CHANNEL(UCS12CM0_CCT_READ, IIO_MOD_LIGHT_RED),
	UCS12CM0_CCT_CHANNEL(UCS12CM0_CCT_GREEN, IIO_MOD_LIGHT_GREEN),
	UCS12CM0_CCT_CHANNEL(UCS12CM0_CCT_BLUE, IIO_MOD_LIGHT_BLUE),
	UCS12CM0_CCT_CHANNEL(UCS12CM0_CCT_WHITE, IIO_MOD_LIGHT_CLEAR),
	UCS12CM0_CCT_EVENT,
	IIO_CHAN_SOFT_TIMESTAMP(4),
};

static const int ucs12cm0_sample_freqs[] = {1, 0, 4, 0, 10, 0};

static const struct ucs12cm0_cls_config ucs12cm0_cls_configs[] = {
	{//此1Hz属于业务1Hz，为防止误差超标，寄存器仍4Hz采样
		.hz = 1,
		.gain = 0x88,//x32
		.time = 0xf1,//16INT_TIME x 8.2668 = 132.2668
		.gadv = 4,
		.gafa = 0x3,
		.sfrqo = 7,//7 * 136.10ms = 952.7ms
	}, {
		.hz = 4,//136.10ms
		.gain = 0x88,//x32
		.time = 0xf1,//16INT_TIME x 8.2668 = 132.2668
		.gadv = 4,
		.gafa = 0x3,
		.sfrqo = 2,//2 * 136.10ms = 272ms
	}, {
		.hz = 10,//36.89ms
		.gain = 0x88,//x32
		.time = 0xf0,//16INT_TIME x 2.0667ms = 33.0672
		.gadv = 1,
		.gafa = 0x3,
		.sfrqo = 3,//3 * 36.89ms = 110.67ms
	},
};

static int ucs12cm0_irqcount = 0;
static int ucs12cm0_debug = 0;
static struct ucs12cm0_data_summation g_1hz_data_summation = { 0 };

/* function declares */
int ucs12cm0_active(struct ucs12cm0_data *data, int enable);
int ucs12cm0_init(struct ucs12cm0_data *data);

static int ucs12cm0_read(struct i2c_client *client, u8 cmd, void *databuf,
		       u8 len)
{
	struct i2c_msg msgs[2] = {
		{
			.addr = client->addr,
			.len = sizeof(cmd),
			.buf = (u8 *) &cmd
		}, {
			.addr = client->addr,
			.len = len,
			.buf = databuf,
			.flags = I2C_M_RD
		}
	};
	int ret;

	ret = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));
	if (ret < 0)
		dev_err(&client->dev, "failed reading register 0x%04x\n", cmd);

	return ret;
}

static int ucs12cm0_read_byte(struct i2c_client *client, u8 cmd)
{
	int ret;
	u8 data = 0;

	ret = ucs12cm0_read(client, cmd, &data, sizeof(data));
	if (ret < 0)
		return ret;

	return data;
}

static int ucs12cm0_read_word(struct i2c_client *client, u8 cmd)
{
	__le16 data;
	int ret;

	ret = ucs12cm0_read(client, cmd, &data, sizeof(data));
	if (ret < 0)
		return ret;

	return le16_to_cpu(data);
}

static int ucs12cm0_read_average(struct ucs12cm0_data *data, long chans)
{
	int sum[UCS12CM0_CCT_ALL] = {0};
	int i;
	int ret;

	for (i = 0; i < 5; ++i) {
		data->result_ready = 0;
		/* Wait for the IRQ to indicate the conversion is complete */
		ret = wait_event_timeout(data->result_ready_queue,
					 data->result_ready,
					 msecs_to_jiffies(800));
		if (ret == 0) {
			dev_err(&data->client->dev, "wait_event_timeout err\n");
			return -ETIMEDOUT;
		}

		sum[UCS12CM0_CCT_READ] += data->chans[UCS12CM0_CCT_READ];
		sum[UCS12CM0_CCT_GREEN] += data->chans[UCS12CM0_CCT_GREEN];
		sum[UCS12CM0_CCT_BLUE] += data->chans[UCS12CM0_CCT_BLUE];
		sum[UCS12CM0_CCT_WHITE] += data->chans[UCS12CM0_CCT_WHITE];
	}

	for_each_set_bit(i, &chans, UCS12CM0_CCT_ALL) {
		if (!sum[i]) {
			dev_err(&data->client->dev,
				"invalid channel output data\n");
			return -EINVAL;
		}

		data->average[i] = sum[i] / 5;

		dev_info(&data->client->dev, "average = %d\n",
			 data->average[i]);
	}

	return 0;
}

static int ucs12cm0_read_cdata(struct ucs12cm0_data *data)
{
	struct sensor_calibration_data cdata;
	int ret;

	ret = sensor_calibration_data_read(&cdata);
	if (ret < 0) {
		dev_err(&data->client->dev, "read err\n");
		goto out;
	}

	memcpy(data->calibrated, cdata.is_color_calibrated, sizeof(data->calibrated));
	memcpy(data->raw, cdata.color_raw, sizeof(data->raw));
	memcpy(data->average, cdata.color_average, sizeof(data->average));

	dev_info(&data->client->dev, "read raw:%d,%d,%d,%d\n",
		data->raw[0], data->raw[1], data->raw[2], data->raw[3]);
	dev_info(&data->client->dev, "read average:%d,%d,%d,%d\n",
		data->average[0], data->average[1], data->average[2], data->average[3]);
	dev_info(&data->client->dev, "read calibrated:%d,%d,%d,%d\n",
		data->calibrated[0], data->calibrated[1], data->calibrated[2], data->calibrated[3]);

out:
	return ret;
}

static int ucs12cm0_write_byte(struct i2c_client *client, u8 cmd, u8 val)
{
	u8 buf[2];
	struct i2c_msg msgs[1] = {
		{
			.addr = client->addr,
			.len = sizeof(buf),
			.buf = (u8 *) &buf
		}
	};
	int ret;

	buf[0] = cmd;
	buf[1] = val;

	ret = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));
	if (ret < 0) {
		dev_err(&client->dev, "failed writing register 0x%04x\n", cmd);
		return ret;
	}

	return 0;
}

static int ucs12cm0_write_cdata(struct ucs12cm0_data *data)
{
	struct sensor_calibration_data cdata;

	/*
	 * NOTE: It also return -1 if the id of sensor calibration data is
	 * not exist. To emulate this situation, do not check the return
	 * value.
	 */
	sensor_calibration_data_read(&cdata);

	memcpy(cdata.is_color_calibrated, data->calibrated,
	       sizeof(data->calibrated));
	memcpy(cdata.color_raw, data->raw, sizeof(data->raw));
	memcpy(cdata.color_average, data->average, sizeof(data->average));

	dev_info(&data->client->dev, "write raw:%d,%d,%d,%d\n",
		data->raw[0], data->raw[1], data->raw[2], data->raw[3]);
	dev_info(&data->client->dev, "write average:%d,%d,%d,%d\n",
		data->average[0], data->average[1], data->average[2], data->average[3]);
	dev_info(&data->client->dev, "write calibrated:%d,%d,%d,%d\n",
		data->calibrated[0], data->calibrated[1], data->calibrated[2], data->calibrated[3]);

	return sensor_calibration_data_write(&cdata);
}

static int ucs12cm0_set_samp_freq(struct ucs12cm0_data *data, u32 hz, u32 uhz)
{
	int i, ret, config_index = -1;
	const struct ucs12cm0_cls_config *config;

	for (i = 0; i < ARRAY_SIZE(ucs12cm0_cls_configs); i++) {
		if (ucs12cm0_cls_configs[i].hz == hz) {
			config_index = i;
			break;
		}
	}
	if (config_index < 0) {
		dev_err(&data->client->dev, "err freq: hz=%d,uhz=%d\n", hz, uhz);
		return -1;
	}
	config = &ucs12cm0_cls_configs[config_index];

	ret = ucs12cm0_write_byte(data->client, UCS12CM0_ALS_GAIN, config->gain);
	if (ret < 0) {
		dev_err(&data->client->dev, "set gain err\n");
		return ret;
	}

	ret = ucs12cm0_write_byte(data->client, UCS12CM0_ALS_TIME, config->time);
	if (ret < 0) {
		dev_err(&data->client->dev, "set time err\n");
		return ret;
	}

	// ret = ucs12cm0_write_byte(data->client, UCS12CM0_WAIT, config->wait);
	// if (ret < 0) {
	// 	dev_err(&data->client->dev, "set wait err\n");
	// 	return ret;
	// }
	data->hz = config->hz;
	data->uhz = config->uhz;
	data->cgadv = config->gadv;
	data->cgafa = config->gafa;
	data->csfrqo = config->sfrqo;
	dev_info(&data->client->dev, "set freq success: hz=%d, uhz=%d, inedx=%d\n", hz, uhz, config_index);
	return 0;
}

static int ucs12cm0_set_para_test(struct ucs12cm0_data *data, u8 gain, u8 time, u8 gadv, u8 gafa)
{
	int i, ret;
	const struct ucs12cm0_cls_config *config;

	if (gain == 0 || time == 0 || gadv == 0 || gafa == 0) {
		dev_err(&data->client->dev, "err para\n");
		return -1;
	}

	ret = ucs12cm0_write_byte(data->client, UCS12CM0_ALS_GAIN, gain);
	if (ret < 0) {
		dev_err(&data->client->dev, "set gain err\n");
		return ret;
	}

	ret = ucs12cm0_write_byte(data->client, UCS12CM0_ALS_TIME, time);
	if (ret < 0) {
		dev_err(&data->client->dev, "set time err\n");
		return ret;
	}

	data->cgadv = gadv;
	data->cgafa = gafa;
	dev_info(&data->client->dev, "set para success: gain=0x%02X, time=0x%02X, gadv=0x%02X, gafa=0x%02X\n", gain, time, gadv, gafa);
	return 0;
}

static int ucs12cm0_read_raw(struct iio_dev *indio_dev,
			     struct iio_chan_spec const *chan,
			     int *val, int *val2, long mask)
{
	struct ucs12cm0_data *data = iio_priv(indio_dev);
	u8 cmd;
	int ret;

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		cmd = ucs12cm0_chan_regs[chan->address];
		ret = ucs12cm0_read_word(data->client, cmd);
		if (ret < 0)
			return ret;
		ret = (data->cgadv) ? (ret / data->cgadv) : (ret);
		ret = (data->cgafa) ? (ret * data->cgafa) : (ret);
		*val = ret;

		return IIO_VAL_INT;

	case IIO_CHAN_INFO_SCALE:
		ret = ucs12cm0_read_cdata(data);

		if (data->calibrated[chan->address] == 1) {
			*val = data->raw[chan->address];
			*val2 = data->average[chan->address];
		} else {
			*val = 1;
			*val2 = 1;
		}

		return IIO_VAL_FRACTIONAL;

	case IIO_CHAN_INFO_AVERAGE_RAW:
		*val = data->average[chan->address];

		return IIO_VAL_INT;

	case IIO_CHAN_INFO_SAMP_FREQ:
		*val = data->hz;
		*val2 = data->uhz;

		return IIO_VAL_INT_PLUS_MICRO;

	default:
		return -EINVAL;
	}
}

static int ucs12cm0_read_avail(struct iio_dev *indio_dev,
			       struct iio_chan_spec const *chan,
			       const int **vals, int *type, int *length,
			       long mask)
{
	switch (mask) {
	case IIO_CHAN_INFO_SAMP_FREQ:
		*type = IIO_VAL_INT_PLUS_MICRO;
		*vals = ucs12cm0_sample_freqs;
		*length = ARRAY_SIZE(ucs12cm0_sample_freqs);
		return IIO_AVAIL_LIST;
	default:
		return -EINVAL;
	}
}

static int ucs12cm0_write_raw(struct iio_dev *indio_dev,
			      struct iio_chan_spec const *chan,
			      int val, int val2, long mask)
{
	int ret, temp;
	struct ucs12cm0_data *data = iio_priv(indio_dev);

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		data->raw[chan->address] = val;
		return 0;

	case IIO_CHAN_INFO_SCALE:
		return -EPERM;

	case IIO_CHAN_INFO_AVERAGE_RAW:
		return -EPERM;

	case IIO_CHAN_INFO_SAMP_FREQ:
		/* disactive before set freq, active after */
		temp = data->active_flag;
		if (temp) {
			ucs12cm0_active(data, 0);
		}
		ret = ucs12cm0_set_samp_freq(data, val, val2);
		if (ret < 0) {
			dev_err(&data->client->dev, "set freq err in raw\n");
			return ret;
		}
		if (temp) {
			ucs12cm0_active(data, 1);
		}
		return 0;

	default:
		return -EINVAL;
	}
	return 0;
}

static int ucs12cm0_write_raw_get_fmt(struct iio_dev *indio_dev,
				      struct iio_chan_spec const *chan,
				      long mask)
{
	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		return IIO_VAL_INT;
	case IIO_CHAN_INFO_SCALE:
		return IIO_VAL_FRACTIONAL;
	case IIO_CHAN_INFO_AVERAGE_RAW:
		return IIO_VAL_INT;
	case IIO_CHAN_INFO_SAMP_FREQ:
		return IIO_VAL_INT_PLUS_MICRO;
	default:
		return -EINVAL;
	}
}

static ssize_t in_cct_calibrate_store(struct device *dev,
				      struct device_attribute *attr,
				      const char *buf, size_t len)
{
	struct iio_dev *indio_dev = dev_to_iio_dev(dev);
	struct ucs12cm0_data *data = iio_priv(indio_dev);
	int i;
	long chans = 0;
	int ret;

	if (!strncmp(buf, "red", 3)) {
		set_bit(UCS12CM0_CCT_READ, &chans);
	} else if (!strncmp(buf, "green", 5)) {
		set_bit(UCS12CM0_CCT_GREEN, &chans);
	} else if (!strncmp(buf, "blue", 4)) {
		set_bit(UCS12CM0_CCT_BLUE, &chans);
	} else if (!strncmp(buf, "white", 5)) {
		set_bit(UCS12CM0_CCT_WHITE, &chans);
	} else if (!strncmp(buf, "all", 3)) {
		set_bit(UCS12CM0_CCT_READ, &chans);
		set_bit(UCS12CM0_CCT_GREEN, &chans);
		set_bit(UCS12CM0_CCT_BLUE, &chans);
		set_bit(UCS12CM0_CCT_WHITE, &chans);
	} else {
		dev_err(&data->client->dev, "cmd err\n");
		return -EINVAL;
	}

	for_each_set_bit(i, &chans, UCS12CM0_CCT_ALL) {
		if (!data->raw[i])
			return -EPERM;

		dev_info(&data->client->dev, "raw = %d\n",
			 data->raw[i]);
	}

	ret = ucs12cm0_read_average(data, chans);
	if (ret < 0) {
		dev_err(&data->client->dev, "read average err\n");
		return ret;
	}

	for_each_set_bit(i, &chans, UCS12CM0_CCT_ALL) {
		data->calibrated[i] = 1;
	}

	/*
	 * NOTE: store the calibration data in the ROM because UCS12CM0
	 * doesn't have any rom-related register.
	 */
	ret = ucs12cm0_write_cdata(data);
	if (ret < 0) {
		dev_err(&data->client->dev, "calibrate faile\n");
		return ret;
	}
	dev_info(&data->client->dev, "calibrate success\n");

	iio_push_event(indio_dev,
		       IIO_UNMOD_EVENT_CODE(IIO_CCT,
					    0,
					    IIO_EV_TYPE_CALIB,
					    IIO_EV_DIR_NONE),
		       ktime_get_boottime_ns());

	return len;
}

static ssize_t in_cct_gain_test_store(struct device *dev,
				      struct device_attribute *attr,
				      const char *buf, size_t len)
{
	int i, ret, temp = 0;
	u8 gain = 0, time = 0, gadv = 0, gafa = 0;
	struct iio_dev *indio_dev = dev_to_iio_dev(dev);
	struct ucs12cm0_data *data = iio_priv(indio_dev);

	dev_err(&data->client->dev, "in_cct_gain_test recv:%s\n", buf);
	ret = sscanf(buf, "%u,%u,%u,%u", &gain, &time, &gadv, &gafa);
	dev_info(&data->client->dev, "in_cct_gain_test para:0x%02X,0x%02X,0x%02X,0x%02X,%d\n",
		gain, time, gadv, gafa, ret);

	if (gain == 0 || time == 0 || gadv == 0 || gafa == 0) {
		dev_err(&data->client->dev, "in_cct_gain_test recv: err para\n");
		return len;
	}

	temp = data->active_flag;
	if (temp) {
		ucs12cm0_active(data, 0);
	}
	ucs12cm0_set_para_test(data, gain, time, gadv, gafa);
	if (temp) {
		ucs12cm0_active(data, 1);
	}
	return len;
}

static ssize_t in_calibdata_clear_store(struct device *dev,
	struct device_attribute *attr, const char *buf, size_t len)
{
	int ret;
	struct iio_dev *indio_dev = dev_to_iio_dev(dev);
	struct ucs12cm0_data *data = iio_priv(indio_dev);

	memset(data->raw, 0, sizeof(data->raw));
	memset(data->average, 0, sizeof(data->average));
	memset(data->calibrated, 0, sizeof(data->calibrated));

	ret = ucs12cm0_write_cdata(data);
	if (ret < 0) {
		dev_err(&data->client->dev, "clear fail\n");
		return ret;
	}
	dev_info(&data->client->dev, "clear success\n");

	ucs12cm0_read_cdata(data);
	return len;
}

static ssize_t in_debug_on_store(struct device *dev,
	struct device_attribute *attr, const char *buf, size_t len)
{
	struct iio_dev *indio_dev = dev_to_iio_dev(dev);
	struct ucs12cm0_data *data = iio_priv(indio_dev);

	ucs12cm0_debug = 1;
	ucs12cm0_read_cdata(data);
	return len;
}

static IIO_DEVICE_ATTR_WO(in_cct_calibrate, 0);
static IIO_DEVICE_ATTR_WO(in_cct_gain_test, 0);
static IIO_DEVICE_ATTR_WO(in_calibdata_clear, 0);
static IIO_DEVICE_ATTR_WO(in_debug_on, 0);

static struct attribute *ucs12cm0_attributes[] = {
	&iio_dev_attr_in_cct_calibrate.dev_attr.attr,
	&iio_dev_attr_in_cct_gain_test.dev_attr.attr,
	&iio_dev_attr_in_calibdata_clear.dev_attr.attr,
	&iio_dev_attr_in_debug_on.dev_attr.attr,
	NULL
};

static const struct attribute_group ucs12cm0_attribute_group = {
	.attrs = ucs12cm0_attributes,
};

static const struct iio_info ucs12cm0_info = {
	.read_raw = ucs12cm0_read_raw,
	.read_avail = ucs12cm0_read_avail,
	.write_raw = ucs12cm0_write_raw,
	.write_raw_get_fmt = ucs12cm0_write_raw_get_fmt,
	.attrs = &ucs12cm0_attribute_group,
};

int ucs12cm0_if_regs_reset_init(struct ucs12cm0_data *data)
{
	u8 val;
	int ret = 0;

	ret = ucs12cm0_read_byte(data->client, UCS12CM0_INT_CTRL);
	if (ret < 0) {
		dev_err(&data->client->dev, "active reads CTRL err\n");
		return ret;
	}
	val = ret;
	dev_info(&data->client->dev, "INT_CTRL = 0x%02X\n", val);
	if (val != 0x13) {
		ret = ucs12cm0_init(data);
		dev_err(&data->client->dev, "init again:%d\n", ret);
	}
	return 0;
}

/**
 * ucs12cm0_active - enable or disable the CLS
 * @client: the i2c client used by the driver.
 * @enable: enable/disable the CLS of ucs12cm0.
 *
 * Returns negative errno, else the number of messages executed.
 */
int ucs12cm0_active(struct ucs12cm0_data *data, int enable)
{
	u8 val;
	int ret = 0;

	mutex_lock(&data->active_lock);

	if (enable == data->active_flag) {
		dev_err(&data->client->dev, "alread enable:%d\n", enable);
		goto ucs12cm0_active_out;
	}

	ret = ucs12cm0_read_byte(data->client, UCS12CM0_SYS_CTRL);
	if (ret < 0) {
		dev_err(&data->client->dev, "active reads CTRL err\n");
		goto ucs12cm0_active_out;
	}
	val = ret;

	if (enable) {
		val |= UCS12CM0_EN_CLS;
	} else {
		val &= ~(UCS12CM0_EN_CLS);
	}

	ret = ucs12cm0_write_byte(data->client, UCS12CM0_SYS_CTRL, val);
	if (ret < 0) {
		dev_err(&data->client->dev, "active writes CTRL err\n");
		goto ucs12cm0_active_out;
	}

	/* it must be insures no repeat enable_irq or disable_irq */
	if (enable) {
		enable_irq(data->irq);
	} else {
		disable_irq(data->irq);
	}

	/* clear irq flag */
	ucs12cm0_write_byte(data->client, UCS12CM0_INT_FLAG, 0x00);
	/* record active flag */
	data->active_flag = enable;
	ret = 0;
	dev_info(&data->client->dev, "active=%d success\n", enable);

ucs12cm0_active_out:
	mutex_unlock(&data->active_lock);
	return ret;
}

static int ucs12cm0_buffer_postenable(struct iio_dev *indio_dev)
{
	struct ucs12cm0_data *data = iio_priv(indio_dev);

	ucs12cm0_if_regs_reset_init(data);

	dev_info(&data->client->dev, "irq=%d\n", ucs12cm0_irqcount);

	return ucs12cm0_active(data, 1);
}

static int ucs12cm0_buffer_predisable(struct iio_dev *indio_dev)
{
	struct ucs12cm0_data *data = iio_priv(indio_dev);

	return ucs12cm0_active(data, 0);
}

static const struct iio_buffer_setup_ops ucs12cm0_buffer_setup_ops = {
	.postenable = ucs12cm0_buffer_postenable,
	.predisable = ucs12cm0_buffer_predisable,
};

int ucs12cm0_init(struct ucs12cm0_data *data)
{
	int ret;
	struct i2c_client *client = data->client;

	ret = ucs12cm0_write_byte(client, UCS12CM0_SYS_CTRL, 0x00);
	if (ret < 0)
		goto err;

	ret = ucs12cm0_write_byte(client, UCS12CM0_INT_CTRL, 0x13);
	if (ret < 0)
		goto err;

	ret = ucs12cm0_write_byte(client, UCS12CM0_INT_FLAG, 0x00);
	if (ret < 0)
		goto err;

	ret = ucs12cm0_write_byte(client, UCS12CM0_WAIT, 0x00);
	if (ret < 0)
		goto err;

	ret = ucs12cm0_write_byte(client, UCS12CM0_ALS_GAIN, 0x88);
	if (ret < 0)
		goto err;

	ret = ucs12cm0_write_byte(client, UCS12CM0_ALS_TIME, 0xF1);
	if (ret < 0)
		goto err;

	ret = ucs12cm0_write_byte(client, UCS12CM0_PS_LED, 0x00);
	if (ret < 0)
		goto err;

	ret = ucs12cm0_write_byte(client, UCS12CM0_PS_GAIN, 0x00);
	if (ret < 0)
		goto err;

	ret = ucs12cm0_write_byte(client, UCS12CM0_PS_PULSE, 0x00);
	if (ret < 0)
		goto err;

	ret = ucs12cm0_write_byte(client, UCS12CM0_PS_TIME, 0x0f);
	if (ret < 0)
		goto err;

	ret = ucs12cm0_write_byte(client, UCS12CM0_PS_AVERAGE, 0x0f);
	if (ret < 0)
		goto err;

	ret = ucs12cm0_write_byte(client, UCS12CM0_PS_PERSIST, 0x00);
	if (ret < 0)
		goto err;

	ret = ucs12cm0_write_byte(client, UCS12CM0_PS_OFFSET_L, 0x0000);
	if (ret < 0)
		goto err;

	ret = ucs12cm0_write_byte(client, UCS12CM0_ALS_THDHL, 0xff);
	if (ret < 0)
		goto err;

	ret = ucs12cm0_write_byte(client, UCS12CM0_ALS_THDHH, 0xff);
	if (ret < 0)
		goto err;

	ret = ucs12cm0_write_byte(client, UCS12CM0_ALS_THDLL, 0x00);
	if (ret < 0)
		goto err;

	ret = ucs12cm0_write_byte(client, UCS12CM0_ALS_THDLH, 0x00);
	if (ret < 0)
		goto err;
	return 0;

err:
	return ret;
}

static irqreturn_t ucs12cm0_interrupt_handler(int irq, void *priv)
{
	struct iio_dev *indio_dev = priv;
	struct ucs12cm0_data *data = iio_priv(indio_dev);
	struct i2c_client *client = data->client;
	struct ucs12cm0_scan scan = { 0 };
	int i, ret = 0;

	ret = ucs12cm0_read_byte(client, UCS12CM0_INT_FLAG);
	if (ret < 0) {
		/* try again */
		ret = ucs12cm0_read_byte(client, UCS12CM0_INT_FLAG);
		/* if i2c err, discards this data and clear int flag */
		if (ret < 0) {
			goto clear_irq;
		}
	}

	if (ret & UCS12CM0_INT_CLS) {
		if (ucs12cm0_read(client, UCS12CM0_CLS_R_DATA_L, scan.chans,
				  sizeof(scan.chans)) < 0)
			goto clear_irq;

		// dev_err(&client->dev, "raw r=%d,g=%d,b=%d,w=%d\n",
		// 		scan.chans[0], scan.chans[1], scan.chans[2], scan.chans[3]);

		if (data->cgadv) {
			for (i = 0; i < 4; i++) {
				scan.chans[i] = scan.chans[i] / data->cgadv;
			}
		}
		if (data->cgafa) {
			for (i = 0; i < 4; i++) {
				scan.chans[i] = scan.chans[i] * data->cgafa;
			}
		}

		g_1hz_data_summation.r_sum += scan.chans[0];
		g_1hz_data_summation.g_sum += scan.chans[1];
		g_1hz_data_summation.b_sum += scan.chans[2];
		g_1hz_data_summation.w_sum += scan.chans[3];
		g_1hz_data_summation.count++;
		if (g_1hz_data_summation.count >= data->csfrqo) {
			scan.chans[0] = g_1hz_data_summation.r_sum / g_1hz_data_summation.count;
			scan.chans[1] = g_1hz_data_summation.g_sum / g_1hz_data_summation.count;
			scan.chans[2] = g_1hz_data_summation.b_sum / g_1hz_data_summation.count;
			scan.chans[3] = g_1hz_data_summation.w_sum / g_1hz_data_summation.count;
			memset(&g_1hz_data_summation, 0, sizeof(g_1hz_data_summation));
		} else {
			goto clear_irq;
		}

		if (ucs12cm0_debug) {
			dev_info(&client->dev, "fix r=%d,g=%d,b=%d,w=%d\n",
				scan.chans[0], scan.chans[1], scan.chans[2], scan.chans[3]);
		}

		if (iio_buffer_enabled(indio_dev))
			iio_push_to_buffers_with_timestamp(indio_dev, &scan,
						   ktime_get_boottime_ns());

		if (!data->result_ready) {
			data->result_ready = 1;
			memcpy(data->chans, scan.chans, sizeof(data->chans));
			wake_up(&data->result_ready_queue);
		}
		ucs12cm0_irqcount++;
	}

clear_irq:
	if (ret & UCS12CM0_INT_CLS) {
		ret &= ~UCS12CM0_INT_CLS;
		ucs12cm0_write_byte(client, UCS12CM0_INT_FLAG, ret);
	}

	if (ret & UCS12CM0_INT_POR) {
		ret &= ~UCS12CM0_INT_POR;
		ucs12cm0_write_byte(client, UCS12CM0_INT_FLAG, ret);
	}

	return IRQ_HANDLED;
}

static int ucs12cm0_probe(struct i2c_client *client,
			  const struct i2c_device_id *id)
{
	struct ucs12cm0_data *data;
	struct iio_dev *indio_dev;
	struct iio_buffer *buffer;
	u32 type;
	int ret;

	indio_dev = devm_iio_device_alloc(&client->dev, sizeof(*data));
	if (!indio_dev)
		return -ENOMEM;

	buffer = devm_iio_kfifo_allocate(&client->dev);
	if (!buffer)
		return -ENOMEM;

	iio_device_attach_buffer(indio_dev, buffer);

	data = iio_priv(indio_dev);
	i2c_set_clientdata(client, indio_dev);
	data->client = client;
	mutex_init(&data->active_lock);
	data->irq = 0;
	init_waitqueue_head(&data->result_ready_queue);

	indio_dev->info = &ucs12cm0_info;
	indio_dev->channels = ucs12cm0_channels;
	indio_dev->num_channels = ARRAY_SIZE(ucs12cm0_channels);
	indio_dev->name = "ucs12cm0";
	indio_dev->modes = (INDIO_DIRECT_MODE | INDIO_BUFFER_SOFTWARE);
	indio_dev->setup_ops = &ucs12cm0_buffer_setup_ops;

	/* reset calibration data to default zero */
	memset(data->raw, 0, sizeof(data->raw));
	memset(data->average, 0, sizeof(data->average));
	memset(data->calibrated, 0, sizeof(data->calibrated));

	ret = ucs12cm0_init(data);
	if (ret < 0)
		return ret;

	if (client->irq <= 0) {
		dev_err(&client->dev, "no valid irq defined\n");
		return -EINVAL;
	}

	type = irqd_get_trigger_type(irq_get_irq_data(client->irq));
	if (type != IRQF_TRIGGER_LOW && type != IRQF_TRIGGER_FALLING) {
		dev_err(&client->dev,
			"unsupported IRQ trigger specified (%x)\n", type);
		return -EINVAL;
	}

	ret = devm_request_threaded_irq(&client->dev, client->irq,
					NULL, ucs12cm0_interrupt_handler,
					type | IRQF_ONESHOT, "ucs12cm0_irq",
					indio_dev);
	if (ret) {
		dev_err(&client->dev, "request irq (%d) failed\n",
			client->irq);
		return ret;
	}
	data->irq = client->irq;
	/* befor active,it must be disable irq */
	disable_irq(data->irq);
	data->active_flag = 0;
	/* used 1hz as default setting */
	data->hz = ucs12cm0_cls_configs[0].hz;
	data->cgadv = ucs12cm0_cls_configs[0].gadv;
	data->cgafa = ucs12cm0_cls_configs[0].gafa;
	data->csfrqo = ucs12cm0_cls_configs[0].sfrqo;
	dev_info(&client->dev, "porbe success\n");

	return devm_iio_device_register(&client->dev, indio_dev);
}

static const struct of_device_id ucs12cm0_of_match[] = {
	{ .compatible = "ultracapteur,ucs12cm0", },
	{ },
};
MODULE_DEVICE_TABLE(of, ucs12cm0_of_match);

static const struct i2c_device_id ucs12cm0_id[] = {
	{ "ucs12cm0", 0 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, ucs12cm0_id);

static int ucs12cm0_suspend(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct iio_dev *indio_dev = i2c_get_clientdata(client);
	struct ucs12cm0_data *data = iio_priv(indio_dev);
	int ret;

	ret = ucs12cm0_active(data, 0);
	if (ret < 0) {
		dev_err(&data->client->dev, "disactive err in resume\n");
	}
	return ret;
}

static int ucs12cm0_resume(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct iio_dev *indio_dev = i2c_get_clientdata(client);
	struct ucs12cm0_data *data = iio_priv(indio_dev);
	int ret;

	ret = ucs12cm0_init(data);
	if (ret < 0) {
		dev_err(&client->dev, "init err in resume\n");
		return ret;
	}

	if (iio_buffer_enabled(indio_dev)) {
		ret = ucs12cm0_set_samp_freq(data, data->hz, data->uhz);
		if (ret < 0) {
			dev_err(&client->dev, "set freq err in resume\n");
			return ret;
		}

		ret = ucs12cm0_active(data, 1);
		if (ret < 0) {
			dev_err(&client->dev, "active err in resume\n");
			return ret;
		}
	}
	dev_info(&client->dev, "resume success\n");
	return 0;
}

const struct dev_pm_ops ucs12cm0_pm_ops = {
	.suspend = ucs12cm0_suspend,
	.resume  = ucs12cm0_resume,
};

static struct i2c_driver ucs12cm0_driver = {
	.driver = {
		.name = "ucs12cm0",
		.of_match_table = ucs12cm0_of_match,
		.pm = &ucs12cm0_pm_ops,
	},
	.probe  = ucs12cm0_probe,
	.id_table = ucs12cm0_id,
};

module_i2c_driver(ucs12cm0_driver);

MODULE_AUTHOR("Jason Zhang <jason.zhang@rock-chips.com>");
MODULE_DESCRIPTION("UCS12CM0 illuminance and correlated color temperature sensor driver");
MODULE_LICENSE("GPL");
