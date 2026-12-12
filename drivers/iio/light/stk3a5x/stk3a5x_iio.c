/* Copyright Statement:
 *
 * This software/firmware and related documentation ("MediaTek Software") are
 * protected under relevant copyright laws. The information contained herein
 * is confidential and proprietary to MediaTek Inc. and/or its licensors.
 * Without the prior written permission of MediaTek inc. and/or its licensors,
 * any reproduction, modification, use or disclosure of MediaTek Software,
 * and information contained herein, in whole or in part, shall be strictly prohibited.
 */
/* MediaTek Inc. (C) 2010. All rights reserved.
 *
 * BY OPENING THIS FILE, RECEIVER HEREBY UNEQUIVOCALLY ACKNOWLEDGES AND AGREES
 * THAT THE SOFTWARE/FIRMWARE AND ITS DOCUMENTATIONS ("MEDIATEK SOFTWARE")
 * RECEIVED FROM MEDIATEK AND/OR ITS REPRESENTATIVES ARE PROVIDED TO RECEIVER ON
 * AN "AS-IS" BASIS ONLY. MEDIATEK EXPRESSLY DISCLAIMS ANY AND ALL WARRANTIES,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE IMPLIED WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE OR NONINFRINGEMENT.
 * NEITHER DOES MEDIATEK PROVIDE ANY WARRANTY WHATSOEVER WITH RESPECT TO THE
 * SOFTWARE OF ANY THIRD PARTY WHICH MAY BE USED BY, INCORPORATED IN, OR
 * SUPPLIED WITH THE MEDIATEK SOFTWARE, AND RECEIVER AGREES TO LOOK ONLY TO SUCH
 * THIRD PARTY FOR ANY WARRANTY CLAIM RELATING THERETO. RECEIVER EXPRESSLY ACKNOWLEDGES
 * THAT IT IS RECEIVER'S SOLE RESPONSIBILITY TO OBTAIN FROM ANY THIRD PARTY ALL PROPER LICENSES
 * CONTAINED IN MEDIATEK SOFTWARE. MEDIATEK SHALL ALSO NOT BE RESPONSIBLE FOR ANY MEDIATEK
 * SOFTWARE RELEASES MADE TO RECEIVER'S SPECIFICATION OR TO CONFORM TO A PARTICULAR
 * STANDARD OR OPEN FORUM. RECEIVER'S SOLE AND EXCLUSIVE REMEDY AND MEDIATEK'S ENTIRE AND
 * CUMULATIVE LIABILITY WITH RESPECT TO THE MEDIATEK SOFTWARE RELEASED HEREUNDER WILL BE,
 * AT MEDIATEK'S OPTION, TO REVISE OR REPLACE THE MEDIATEK SOFTWARE AT ISSUE,
 * OR REFUND ANY SOFTWARE LICENSE FEES OR SERVICE CHARGE PAID BY RECEIVER TO
 * MEDIATEK FOR SUCH MEDIATEK SOFTWARE AT ISSUE.
 *
 * The following software/firmware and/or related documentation ("MediaTek Software")
 * have been modified by MediaTek Inc. All revisions are subject to any receiver's
 * applicable license agreements with MediaTek Inc.
 */

/* stk3a5x_iio.c - stk3a5x proximity/ambient light (driver)
 *
 * Author: Bokai Wang
 *
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 */
#include <linux/acpi.h>
#include <linux/i2c.h>
#include <linux/interrupt.h>
#include <linux/gpio.h>
#include <linux/of_irq.h>
#include <linux/kernel.h>
#include <linux/delay.h>
#include <linux/module.h>
#include <linux/regmap.h>
#include <linux/platform_device.h>
#include <linux/iio/kfifo_buf.h>
#ifdef CONFIG_OF
#include <linux/of_gpio.h>
#endif

#include "stk3a5x_iio.h"

#define STK3A5X_STATE_EN_PS BIT(0)
#define STK3A5X_STATE_EN_ALS BIT(1)
#define STK3A5X_STATE_STANDBY 0x00

static const struct iio_event_spec stk3a5x_events[] = {
	/* Proximity event */
	{
		.type = IIO_EV_TYPE_THRESH,
		.dir = IIO_EV_DIR_RISING,
		.mask_separate = BIT(IIO_EV_INFO_VALUE),
	},
	/* Out-of-proximity event */
	{
		.type = IIO_EV_TYPE_THRESH,
		.dir = IIO_EV_DIR_FALLING,
		.mask_separate = BIT(IIO_EV_INFO_VALUE),
	},
};

#define STK3A5X_LIGHT_CHANNEL \
{ \
	.type = IIO_LIGHT, \
	.scan_index = 0, \
	.scan_type = { \
		.sign = 'u', \
		.realbits = 32, \
		.storagebits = 32, \
		.endianness = IIO_LE, \
	}, \
	.info_mask_separate = BIT(IIO_CHAN_INFO_RAW) | \
			      BIT(IIO_CHAN_INFO_SCALE) | \
			      BIT(IIO_CHAN_INFO_ENABLE), \
	.info_mask_separate_available = BIT(IIO_CHAN_INFO_SCALE), \
}

#define STK3A5X_PROXIMITY_CHANNEL \
{ \
	.type = IIO_PROXIMITY, \
	.scan_index = 0, \
	.scan_type = { \
		.sign = 'u', \
		.realbits = 32, \
		.storagebits = 32, \
		.endianness = IIO_LE, \
	}, \
	.info_mask_separate = BIT(IIO_CHAN_INFO_RAW) | \
			      BIT(IIO_CHAN_INFO_ENABLE), \
	.event_spec = stk3a5x_events, \
	.num_event_specs = ARRAY_SIZE(stk3a5x_events), \
}

static ssize_t stk_cali_store(struct device *dev, struct device_attribute *attr,
			      const char *buf, size_t size)
{
	struct stk3a5x_sensor *sensor = iio_priv(dev_to_iio_dev(dev));
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;
	unsigned int data;
	int ret;

	ret = kstrtouint(buf, 10, &data);
	if (ret) {
		STK_ERR("kstrtoul failed, error=%d", ret);
		return ret;
	}

	STK_ERR("Enable ALS calibration: %d", data);

	if ((0x1 == data) || (0x2 == data)) {
		priv->cali_info.cali_sensor = (data - 1);

		if (priv->cali_info.cali_sensor == STK3A5X_CALI_TIMER_ALS) {
			stk3a5x_cali_als(priv);
		} else if (priv->cali_info.cali_sensor == STK3A5X_CALI_TIMER_PS) {
			stk3a5x_cali_ps(priv);
		}
	}

	return size;
}

static ssize_t stk_all_reg_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct stk3a5x_sensor *sensor = iio_priv(dev_to_iio_dev(dev));
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;

	stk3a5x_dump_reg(priv);

	return 0;
}

static ssize_t stk_als_raw_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct stk3a5x_sensor *sensor = iio_priv(dev_to_iio_dev(dev));
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;

	return scnprintf(buf, PAGE_SIZE, "%u %u %u %u %u\n",
			 priv->als_info.origine_data[0],
			 priv->als_info.origine_data[1],
			 priv->als_info.origine_data[2],
			 priv->als_info.origine_data[3],
			 priv->als_info.origine_data[4]);
}

static ssize_t stk_als_code_show(struct device *dev,
				 struct device_attribute *attr, char *buf)
{
	struct stk3a5x_sensor *sensor = iio_priv(dev_to_iio_dev(dev));
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;

	return scnprintf(buf, PAGE_SIZE, "%u\n",
			 (uint32_t)priv->als_info.last_raw_data[0]);
}

static ssize_t stk_als_registry_show(struct device *dev,
				     struct device_attribute *attr, char *buf)
{
	struct stk3a5x_sensor *sensor = iio_priv(dev_to_iio_dev(dev));
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;

	stk3a5x_request_registry(priv);

	return scnprintf(buf, PAGE_SIZE, "als scale = %d (Ver. %d)\n",
			 priv->cali_info.cali_para.als_scale,
			 priv->cali_info.cali_para.als_version);
}

static ssize_t stk_registry_store(struct device *dev,
				  struct device_attribute *attr,
				  const char *buf, size_t size)
{
	struct stk3a5x_sensor *sensor = iio_priv(dev_to_iio_dev(dev));
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;
	unsigned long value = 0;
	int ret;

	ret = kstrtoul(buf, 10, &value);
	if (ret < 0) {
		STK_ERR("kstrtoul failed, ret=0x%x", ret);
		return ret;
	}

	ret = stk3a5x_update_registry(priv);
	if (ret < 0)
		STK_ERR("update registry fail!");
	else
		STK_ERR("update registry success!");

	return size;
}

static ssize_t stk_als_cali_show(struct device *dev,
				 struct device_attribute *attr, char *buf)
{
	struct stk3a5x_sensor *sensor = iio_priv(dev_to_iio_dev(dev));
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;

	stk3a5x_request_registry(priv);

	return scnprintf(buf, PAGE_SIZE, "als scale = %d (Ver. %d)\n",
			 priv->cali_info.cali_para.als_scale,
			 priv->cali_info.cali_para.als_version);
}

static ssize_t stk_ps_distance_show(struct device *dev,
				    struct device_attribute *attr, char *buf)
{
	struct stk3a5x_sensor *sensor = iio_priv(dev_to_iio_dev(dev));
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;
	uint8_t dist = 1;
	int ret;

	ret = STK_REG_READ(priv, STK3A5X_REG_FLAG, &dist);
	if (ret < 0)
		return ret;

	dist = (dist & STK3A5X_FLG_NF_MASK) ? 1 : 0;
	STK_LOG("ps input event=%d", dist);

	return scnprintf(buf, PAGE_SIZE, "%d\n", dist);
}

static ssize_t stk_ps_distance_store(struct device *dev,
				     struct device_attribute *attr,
				     const char *buf, size_t size)
{
//	struct stk3a5x_sensor *sensor = iio_priv(dev_to_iio_dev(dev));
	unsigned long value = 0;
	int ret;

	ret = kstrtoul(buf, 10, &value);
	if (ret < 0) {
		STK_ERR("kstrtoul failed, ret=0x%x", ret);
		return ret;
	}

	STK_LOG("ps input event=%d", (int)value);
	return size;
}

static ssize_t stk_ps_registry_show(struct device *dev,
				    struct device_attribute *attr, char *buf)
{
	struct stk3a5x_sensor *sensor = iio_priv(dev_to_iio_dev(dev));
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;

	stk3a5x_request_registry(priv);

	return scnprintf(buf, PAGE_SIZE,
			 "near_thd = %d, far_thd = %d (Ver. %d)\n",
			 priv->cali_info.cali_para.ps_near_thd,
			 priv->cali_info.cali_para.ps_far_thd,
			 priv->cali_info.cali_para.ps_version);
}

static ssize_t stk_ps_cali_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct stk3a5x_sensor *sensor = iio_priv(dev_to_iio_dev(dev));
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;

	stk3a5x_request_registry(priv);
	return scnprintf(buf, PAGE_SIZE,
			 "near_thd = %d, far_thd = %d, ctir = %d (Ver. %d)\n",
			 priv->cali_info.cali_para.ps_near_thd,
			 priv->cali_info.cali_para.ps_far_thd,
			 priv->cali_info.cali_para.ps_ctir,
			 priv->cali_info.cali_para.ps_version);
}

static ssize_t stk_recv_show(struct device *dev, struct device_attribute *attr,
			     char *buf)
{
	struct stk3a5x_sensor *sensor = iio_priv(dev_to_iio_dev(dev));
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;

	return scnprintf(buf, PAGE_SIZE, "0x%04X\n", atomic_read(&wrapper->recv_reg));
}

static ssize_t stk_recv_store(struct device *dev, struct device_attribute *attr,
			      const char *buf, size_t size)
{
	struct stk3a5x_sensor *sensor = iio_priv(dev_to_iio_dev(dev));
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;
	unsigned long value = 0;
	uint8_t recv_data;
	int ret;

	ret = kstrtoul(buf, 16, &value);
	if (ret < 0) {
		STK_ERR("kstrtoul failed, ret=0x%x", ret);
		return ret;
	}

	atomic_set(&wrapper->recv_reg, 0);
	STK_REG_READ(priv, value, &recv_data);
	atomic_set(&wrapper->recv_reg, recv_data);

	return size;
}

static ssize_t stk_send_show(struct device *dev, struct device_attribute *attr,
			     char *buf)
{
	return 0;
}

static ssize_t stk_send_store(struct device *dev, struct device_attribute *attr,
			      const char *buf, size_t size)
{
	struct stk3a5x_sensor *sensor = iio_priv(dev_to_iio_dev(dev));
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;
	unsigned char addr, cmd;
	unsigned long temp_addr, temp_cmd;
	char *token[10];
	int i;
	int ret;

	for (i = 0; i < 2; i++)
		token[i] = strsep((char **)&buf, " ");

	ret = kstrtoul(token[0], 16, &temp_addr);
	if (ret < 0) {
		STK_ERR("kstrtoul failed, ret=0x%x", ret);
		return ret;
	}

	ret = kstrtoul(token[1], 16, &temp_cmd);
	if (ret < 0) {
		STK_ERR("kstrtoul failed, ret=0x%x", ret);
		return ret;
	}

	addr = temp_addr & 0xFF;
	cmd = temp_cmd & 0xFF;
	STK_LOG("write reg 0x%x=0x%x", addr, cmd);
	ret = STK_REG_WRITE(priv, addr, cmd);
	if (ret) {
		STK_ERR("stk3a5x_i2c_smbus_write_byte_data fail");
		return ret;
	}

	return size;
}

static ssize_t stk_ps_ltnct_store(struct device *dev,
				  struct device_attribute *attr,
				  const char *buf, size_t size)
{
	struct stk3a5x_sensor *sensor = iio_priv(dev_to_iio_dev(dev));
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;
	unsigned long value = 0;
	int ret;

	ret = kstrtoul(buf, 10, &value);
	if (ret < 0) {
		STK_ERR("kstrtoul failed, ret=0x%x", ret);
		return ret;
	}

	priv->ps_info.tune0_info.lt_n_ct = (int)value;
	return size;
}

static ssize_t stk_ps_ltnct_show(struct device *dev,
				 struct device_attribute *attr, char *buf)
{
	struct stk3a5x_sensor *sensor = iio_priv(dev_to_iio_dev(dev));
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;

	return scnprintf(buf, PAGE_SIZE, "%d\n", priv->ps_info.tune0_info.lt_n_ct);
}

static ssize_t stk_ps_htnct_store(struct device *dev,
				  struct device_attribute *attr,
				  const char *buf, size_t size)
{
	struct stk3a5x_sensor *sensor = iio_priv(dev_to_iio_dev(dev));
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;
	unsigned long value = 0;
	int ret;

	if ((ret = kstrtoul(buf, 10, &value)) < 0) {
		STK_ERR("kstrtoul failed, ret=0x%x", ret);
		return ret;
	}

	priv->ps_info.tune0_info.ht_n_ct = (int)value;

	return size;
}

static ssize_t stk_ps_htnct_show(struct device *dev,
				 struct device_attribute *attr, char *buf)
{
	struct stk3a5x_sensor *sensor = iio_priv(dev_to_iio_dev(dev));
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;

	return scnprintf(buf, PAGE_SIZE, "%d\n",
			 priv->ps_info.tune0_info.ht_n_ct);
}

static int stk3a5x_read_event(struct iio_dev *indio_dev,
			      const struct iio_chan_spec *chan,
			      enum iio_event_type type,
			      enum iio_event_direction dir,
			      enum iio_event_info info,
			      int *val, int *val2)
{
	struct stk3a5x_sensor *sensor = iio_priv(indio_dev);
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;
	uint8_t ps_thd[2] = {0};
	int ret;

	if (info != IIO_EV_INFO_VALUE)
		return -EINVAL;

	/* Only proximity interrupts are implemented at the moment. */
	switch (dir) {
	case IIO_EV_DIR_RISING:
		ret = STK_REG_READ_BLOCK(priv, STK3A5X_REG_THDH1_PS, 2, ps_thd);
		if (ret < 0) {
			STK_ERR("fail, err=0x%x", ret);
			return -EINVAL;
		}

		*val = (int16_t)((ps_thd[0] << 8) | ps_thd[1]);
		return IIO_VAL_INT;
	case IIO_EV_DIR_FALLING:
		ret = STK_REG_READ_BLOCK(priv, STK3A5X_REG_THDL1_PS, 2, ps_thd);
		if (ret < 0) {
			STK_ERR("fail, err=0x%x", ret);
			return -EINVAL;
		}

		*val = (int16_t)((ps_thd[0] << 8) | ps_thd[1]);
		return IIO_VAL_INT;
	default:
		return -EINVAL;
	}
}

static int stk3a5x_write_event(struct iio_dev *indio_dev,
			       const struct iio_chan_spec *chan,
			       enum iio_event_type type,
			       enum iio_event_direction dir,
			       enum iio_event_info info,
			       int val, int val2)
{
	struct stk3a5x_sensor *sensor = iio_priv(indio_dev);
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;
	uint8_t ps_thd[2] = {0};
	int ret;

	if (val < 0)
		return -EINVAL;

	switch (dir) {
	case IIO_EV_DIR_RISING:
		ret = STK_REG_READ_BLOCK(priv, STK3A5X_REG_THDL1_PS, 2, ps_thd);
		if (ret < 0) {
			STK_ERR("Read PS THD failed, ret=0x%x", ret);
			return ret;
		}

		stk3a5x_ps_set_thd(priv, val,
				   (uint16_t)((ps_thd[0] << 8) | ps_thd[1]));
		return 0;
	case IIO_EV_DIR_FALLING:
		ret = STK_REG_READ_BLOCK(priv, STK3A5X_REG_THDH1_PS, 2, ps_thd);
		if (ret < 0) {
			STK_ERR("Read PS THD failed, ret=0x%x", ret);
			return ret;
		}

		stk3a5x_ps_set_thd(priv, ((ps_thd[0] << 8) | ps_thd[1]), val);
		return 0;
	default:
		return -EINVAL;
	}
}

static int stk3a5x_read_raw(struct iio_dev *indio_dev,
			    struct iio_chan_spec const *chan,
			    int *val, int *val2, long mask)
{
	struct stk3a5x_sensor *sensor = iio_priv(indio_dev);
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;
	uint8_t data = 0;
#ifdef STK_PS_ENABLE
	uint16_t reading;
#endif
	int ret;

	if (chan->type != IIO_LIGHT && chan->type != IIO_PROXIMITY)
		return -EINVAL;

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		if (chan->type == IIO_LIGHT) {
			*val = priv->als_info.last_raw_data[0] *
			       priv->als_info.scale / 1000;
		} else if (chan->type == IIO_PROXIMITY) {
#ifdef STK_PS_ENABLE
			stk3a5x_ps_get_data_without_notify(priv, &reading);
			*val = (uint32_t)reading;
#endif
		}

		return IIO_VAL_INT;

	case IIO_CHAN_INFO_SCALE:
		if (chan->type == IIO_LIGHT)
			*val = priv->als_info.scale / 1000;
		else
			return -EINVAL;

		return IIO_VAL_INT;

	case IIO_CHAN_INFO_ENABLE:
		ret = STK_REG_READ(priv, STK3A5X_REG_STATE, &data);
		if (ret < 0)
			return ret;

		if (chan->type == IIO_LIGHT)
			*val = (data & STK3A5X_STATE_EN_ALS_MASK) ? 1 : 0;
		else if (chan->type == IIO_PROXIMITY)
			*val = (data & STK3A5X_STATE_EN_PS_MASK) ? 1 : 0;

		return IIO_VAL_INT;

	default:
		return -EINVAL;
	}
}

/* NOTE: "scales" and "als_info.scale" are in the ratio of 1:1000 */
static const int stk3a5x_light_scales[] = { 1 };

static int stk3a5x_read_avail(struct iio_dev *indio_dev,
			      struct iio_chan_spec const *chan,
			      const int **vals, int *type, int *length,
			      long mask)
{
	switch (mask) {
	case IIO_CHAN_INFO_SCALE:
		if (chan->type == IIO_LIGHT) {
			*type = IIO_VAL_INT;
			*vals = stk3a5x_light_scales;
			*length = ARRAY_SIZE(stk3a5x_light_scales);
			return IIO_AVAIL_LIST;
		}

		return -EINVAL;
	default:
		return -EINVAL;
	}
}

static int stk3a5x_write_raw(struct iio_dev *indio_dev,
			     struct iio_chan_spec const *chan,
			     int val, int val2, long mask)
{
	struct stk3a5x_sensor *sensor = iio_priv(indio_dev);
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;

	if (chan->type != IIO_LIGHT && chan->type != IIO_PROXIMITY)
		return -EINVAL;

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		return -EINVAL;

	case IIO_CHAN_INFO_SCALE:
		if (chan->type == IIO_LIGHT) {
			if (val < 0)
				return -EINVAL;

			priv->als_info.scale = val * 1000;
			return 0;
		}

		return -EINVAL;

	case IIO_CHAN_INFO_ENABLE:
		if (chan->type == IIO_LIGHT)
			return stk3a5x_alps_set_config(priv, STK3A5X_ALS, !!val);
		else if (chan->type == IIO_PROXIMITY)
			return stk3a5x_alps_set_config(priv, STK3A5X_PS, !!val);
		else
			return -EINVAL;

	default:
		return -EINVAL;
	}
}

static IIO_DEVICE_ATTR(raw, 0444, stk_als_raw_show, NULL, 0);
static IIO_DEVICE_ATTR(code, 0444, stk_als_code_show, NULL, 0);
static IIO_DEVICE_ATTR(registry, 0644, stk_als_registry_show, stk_registry_store, 0);
static IIO_DEVICE_ATTR(allreg, 0444, stk_all_reg_show, NULL, 0);
static IIO_DEVICE_ATTR(cali, 0644, stk_als_cali_show, stk_cali_store, 0);

static IIO_DEVICE_ATTR(psdistance, 0664, stk_ps_distance_show, stk_ps_distance_store, 0);
static IIO_DEVICE_ATTR(psrecv, 0664, stk_recv_show, stk_recv_store, 0);
static IIO_DEVICE_ATTR(pssend, 0664, stk_send_show, stk_send_store, 0);
static IIO_DEVICE_ATTR(psallreg, 0444, stk_all_reg_show, NULL, 0);
static IIO_DEVICE_ATTR(psregistry, 0644, stk_ps_registry_show, stk_registry_store, 0);
static IIO_DEVICE_ATTR(psltnct, 0664, stk_ps_ltnct_show, stk_ps_ltnct_store, 0);
static IIO_DEVICE_ATTR(pshtnct, 0664, stk_ps_htnct_show, stk_ps_htnct_store, 0);
static IIO_DEVICE_ATTR(pscali, 0644, stk_ps_cali_show, stk_cali_store, 0);

static struct attribute *stk3a5x_light_attributes[] = {
	&iio_dev_attr_raw.dev_attr.attr,
	&iio_dev_attr_code.dev_attr.attr,
	&iio_dev_attr_registry.dev_attr.attr,
	&iio_dev_attr_allreg.dev_attr.attr,
	&iio_dev_attr_cali.dev_attr.attr,
	NULL,
};

static const struct attribute_group stk3a5x_light_attribute_group = {
	.attrs = stk3a5x_light_attributes
};

static const struct iio_info stk3a5x_light_info = {
	.attrs = &stk3a5x_light_attribute_group,
	.read_raw = stk3a5x_read_raw,
	.read_avail = stk3a5x_read_avail,
	.write_raw = stk3a5x_write_raw,
};

static struct attribute *stk3a5x_proximity_attributes[] = {
	&iio_dev_attr_psdistance.dev_attr.attr,
	&iio_dev_attr_psrecv.dev_attr.attr,
	&iio_dev_attr_pssend.dev_attr.attr,
	&iio_dev_attr_psallreg.dev_attr.attr,
	&iio_dev_attr_psregistry.dev_attr.attr,
	&iio_dev_attr_psltnct.dev_attr.attr,
	&iio_dev_attr_pshtnct.dev_attr.attr,
	&iio_dev_attr_pscali.dev_attr.attr,
	NULL,
};

static const struct attribute_group stk3a5x_proximity_attribute_group = {
	.attrs = stk3a5x_proximity_attributes
};

static const struct iio_info stk3a5x_proximity_info = {
	.attrs = &stk3a5x_proximity_attribute_group,
	.read_raw = stk3a5x_read_raw,
	.write_raw = stk3a5x_write_raw,
	.read_event_value = stk3a5x_read_event,
	.write_event_value = stk3a5x_write_event,
};

static const struct iio_chan_spec stk3a5x_light_channels[] = {
	STK3A5X_LIGHT_CHANNEL,
	IIO_CHAN_SOFT_TIMESTAMP(1),
};

static const struct iio_chan_spec stk3a5x_proximity_channels[] = {
	STK3A5X_PROXIMITY_CHANNEL,
	IIO_CHAN_SOFT_TIMESTAMP(1),
};

static struct iio_dev *stk3a5x_alloc_iiodev(struct stk3a5x_wrapper *wrapper,
					    int id)
{
	struct iio_dev *indio_dev;
	struct stk3a5x_sensor *sensor;

	indio_dev = devm_iio_device_alloc(wrapper->dev, sizeof(*sensor));
	if (!indio_dev)
		return NULL;

	indio_dev->modes = INDIO_DIRECT_MODE;

	sensor = iio_priv(indio_dev);
	sensor->id = id;
	sensor->wrapper = wrapper;

	switch (id) {
	case STK3A5X_LIGHT:
		indio_dev->info = &stk3a5x_light_info;
		indio_dev->channels = stk3a5x_light_channels;
		indio_dev->num_channels = ARRAY_SIZE(stk3a5x_light_channels);
		strscpy(sensor->name, "stk3a5x_light", sizeof(sensor->name));
		break;
	case STK3A5X_PROXIMITY:
		indio_dev->info = &stk3a5x_proximity_info;
		indio_dev->channels = stk3a5x_proximity_channels;
		indio_dev->num_channels = ARRAY_SIZE(stk3a5x_proximity_channels);
		strscpy(sensor->name, "stk3a5x_proximity", sizeof(sensor->name));
		break;
	default:
		return NULL;
	}

	indio_dev->name = sensor->name;

	return indio_dev;
}

static int stk3a5x_set_trigger_state(struct iio_trigger *trig, bool state)
{
	struct iio_dev *indio_dev = iio_trigger_get_drvdata(trig);
	struct stk3a5x_sensor *sensor = iio_priv(indio_dev);
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;

	switch (sensor->id) {
	case STK3A5X_LIGHT:
		stk3a5x_alps_set_config(priv, STK3A5X_ALS, state);
		break;
	case STK3A5X_PROXIMITY:
		stk3a5x_alps_set_config(priv, STK3A5X_PS, state);
		break;
	default:
		break;
	}

	return 0;
}

static const struct iio_trigger_ops stk3a5x_light_trigger_ops = {
	.set_trigger_state = stk3a5x_set_trigger_state,
};

static const struct iio_trigger_ops stk3a5x_proximity_trigger_ops = {
	.set_trigger_state = stk3a5x_set_trigger_state,
};

static irqreturn_t stk3a5x_trigger_handler(int irq, void *private)
{
	struct iio_poll_func *pf = private;
	struct iio_dev *indio_dev = pf->indio_dev;
	struct stk3a5x_sensor *sensor = iio_priv(indio_dev);
	struct stk3a5x_wrapper *wrapper = sensor->wrapper;
	struct stk3a5x_data *priv = &wrapper->alps_data;
	/* Ensure timestamp is naturally aligned */
	struct {
		__le32 chan;
		s64 timestamp __aligned(8);
	} scan;

	switch (sensor->id) {
	case STK3A5X_LIGHT:
		scan.chan = priv->als_info.last_lux;
		iio_push_to_buffers_with_timestamp(indio_dev, &scan,
						   pf->timestamp);
		break;
	case STK3A5X_PROXIMITY:
		scan.chan = priv->ps_info.last_raw_data;
		iio_push_to_buffers_with_timestamp(indio_dev, &scan,
						   pf->timestamp);
		break;
	default:
		break;
	}

	iio_trigger_notify_done(indio_dev->trig);

	return IRQ_HANDLED;
}

static int stk3a5x_setup_iiodev(struct stk3a5x_wrapper *wrapper, int id,
				struct iio_dev *indio_dev)
{
	struct iio_trigger *trig;
	int ret;

	trig = devm_iio_trigger_alloc(wrapper->dev, "%s-trigger",
				      indio_dev->name);
	if (!trig)
		return -ENOMEM;

	switch (id) {
	case STK3A5X_LIGHT:
		trig->ops = &stk3a5x_light_trigger_ops;
		break;
	case STK3A5X_PROXIMITY:
		trig->ops = &stk3a5x_proximity_trigger_ops;
		break;
	default:
		return -EINVAL;
	}

	trig->dev.parent = wrapper->dev;
	iio_trigger_set_drvdata(trig, indio_dev);
	ret = devm_iio_trigger_register(wrapper->dev, trig);
	if (ret < 0) {
		STK_ERR("Failed to register iio trigger.");
		return ret;
	}

	ret = devm_iio_triggered_buffer_setup(wrapper->dev,
					      indio_dev,
					      iio_pollfunc_store_time,
					      stk3a5x_trigger_handler,
					      NULL);
	if (ret) {
		STK_ERR("Failed to setup iio trigger.");
		return ret;
	}

	indio_dev->trig = iio_trigger_get(trig);

	return 0;
}

irqreturn_t stk3a5x_irq(int irq, void *data)
{
	struct stk3a5x_wrapper *wrapper = data;
	struct stk3a5x_data *priv = &wrapper->alps_data;
	uint8_t mask = STK3A5X_FLG_ALSINT_MASK | STK3A5X_FLG_PSINT_MASK;
	uint8_t val;
	int ret;

	STK_TIMER_BUSY_WAIT(priv, 2, MS_DELAY);

	ret = STK_REG_READ(priv, STK3A5X_REG_FLAG, &val);
	if (ret < 0) {
		STK_ERR("Read flag failed");
		goto out;
	}

	ret = stk3a5x_clr_flag(priv, val, (val & mask));
	if (ret < 0)
		goto out;

	if (val & STK3A5X_FLG_ALSINT_MASK) {
		stk3a5x_als_get_data(priv);
		iio_trigger_poll(wrapper->iio_devs[STK3A5X_LIGHT]->trig);
	}

	if (val & STK3A5X_FLG_PSINT_MASK) {
		stk3a5x_ps_get_data(priv, val);
		iio_trigger_poll(wrapper->iio_devs[STK3A5X_PROXIMITY]->trig);
	}

out:
	return IRQ_HANDLED;
}

static int stk3a5x_parse_dt(struct device *dev, struct stk3a5x_wrapper *wrapper)
{
	struct stk3a5x_data *priv = &wrapper->alps_data;
	struct stk3a5x_platform_data *pdata = priv->pdata;
	struct device_node *np = dev->of_node;
	u32 ints[2] = {0, 0};
	u32 ps_threshold_high = 0;
	u32 ps_threshold_low = 0;
	u32 als_scale = 0;
	int ret;

	ret = of_property_read_u32_array(dev->of_node, "interrupts", ints,
					 ARRAY_SIZE(ints));
	if (ret) {
		STK_ERR("Unable to read int_pin");
		return ret;
	}

	pdata->int_pin = ints[0];
	priv->gpio_info.int_pin = pdata->int_pin;
	priv->gpio_info.irq = irq_of_parse_and_map(np, 0);
	STK_ERR("irq = %d", priv->gpio_info.irq);
	ret = of_property_read_u32(np, "ps_thd_h", &ps_threshold_high);
	if (ret) {
		STK_ERR("Unable to read ps_thd_h");
		return ret;
	}

	pdata->ps_thd_near = ps_threshold_high;

	ret = of_property_read_u32(np, "ps_thd_l", &ps_threshold_low);
	if (ret) {
		STK_ERR("Unable to read ps_thd_l");
		return ret;
	}

	pdata->ps_thd_far = ps_threshold_low;

	ret = of_property_read_u32(np, "als_scale", &als_scale);
	if (ret) {
		STK_ERR("Unable to read als_scale");
		return ret;
	}

	pdata->als_scale = als_scale;

	pdata->als_is_dri = of_property_read_bool(np, "als_is_dri");
	pdata->ps_is_dri = of_property_read_bool(np, "ps_is_dri");

	return 0;
}

static int stk3a5x_probe(struct i2c_client *client,
			 const struct i2c_device_id *id)
{
	struct stk3a5x_wrapper *wrapper;
	struct stk3a5x_data *priv;
	struct stk3a5x_platform_data *pdata;
	int i;
	int ret;

	STK_LOG("STK3A5X_VERSION : %d.%d.%d - AutoK mode1", STK3A5X_MAJOR,
		STK3A5X_MINOR,
		STK3A5X_REV);

	wrapper = devm_kzalloc(&client->dev, sizeof(*wrapper), GFP_KERNEL);
	if (!wrapper)
		return -ENOMEM;

	wrapper->i2c_mgr.client = client;
	wrapper->i2c_mgr.addr_type = ADDR_8BIT;
	wrapper->dev = &client->dev;
	i2c_set_clientdata(client, wrapper);
	mutex_init(&wrapper->i2c_mgr.lock);

	priv = &wrapper->alps_data;
	priv->bops = &stk_i2c_bops;
	priv->tops = &stk_t_ops;
	priv->gops = &stk_g_ops;
	/* NOTE: Trigger report on the trigger handler. */
	priv->als_report_cb = NULL;
	priv->ps_report_cb = NULL;
	priv->bus_idx = priv->bops->init(&wrapper->i2c_mgr);

	if (priv->bus_idx < 0)
		return -ENODEV;

	if (client->dev.of_node) {
		pdata = devm_kzalloc(&client->dev,
				     sizeof(struct stk3a5x_platform_data),
				     GFP_KERNEL);
		if (!pdata)
			return -ENOMEM;

		priv->pdata = pdata;
		ret = stk3a5x_parse_dt(&client->dev, wrapper);
		if (ret) {
			STK_ERR("stk3a5x_parse_dt ret=%d", ret);
			return ret;
		}
	}

	ret = stk3a5x_init_client(priv);
	if (ret < 0)
		return ret;

	for (i = 0; i < STK3A5X_NUM_SENSOR; i++) {
		wrapper->iio_devs[i] = stk3a5x_alloc_iiodev(wrapper, i);
		if (!wrapper->iio_devs[i])
			return -ENOMEM;

		ret = stk3a5x_setup_iiodev(wrapper, i, wrapper->iio_devs[i]);
		if (ret)
			return ret;

		ret = devm_iio_device_register(wrapper->dev,
					       wrapper->iio_devs[i]);
		if (ret)
			return ret;
	}

	if (client->irq > 0) {
		ret = devm_request_threaded_irq(&client->dev, client->irq,
						NULL, stk3a5x_irq,
						IRQF_TRIGGER_LOW | IRQF_ONESHOT,
						"stk3a5x",
						wrapper);
		if (ret < 0) {
			STK_ERR("platform_device_register failed %d", ret);
			return ret;
		}
	}

	return 0;
}

#ifdef CONFIG_PM_SLEEP
static int stk3a5x_suspend(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct stk3a5x_wrapper *wrapper = i2c_get_clientdata(client);
	struct stk3a5x_data *priv = &wrapper->alps_data;
	STK_FUN();

	if (priv->als_info.enable) {
		STK_LOG("Disable ALS : 0");
		stk3a5x_alps_set_config(priv, STK3A5X_ALS, 0);
	}

	if (priv->ps_info.enable) {
		STK_LOG("Disable PS : 0");
		stk3a5x_alps_set_config(priv, STK3A5X_PS, 0);
	}

	return 0;
}

static int stk3a5x_resume(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct stk3a5x_wrapper *wrapper = i2c_get_clientdata(client);
	struct stk3a5x_data *priv = &wrapper->alps_data;
	STK_FUN();

	if (priv->als_info.enable) {
		STK_LOG("Enable ALS : 1");
		stk3a5x_alps_set_config(priv, STK3A5X_ALS, 1);
	}

	if (priv->ps_info.enable) {
		STK_LOG("Enable PS : 1");
		stk3a5x_alps_set_config(priv, STK3A5X_PS, 1);
	}

	return 0;
}

static SIMPLE_DEV_PM_OPS(stk3a5x_pm_ops, stk3a5x_suspend, stk3a5x_resume);
#endif

static const struct i2c_device_id stk3a5x_i2c_id[] = {
	{ STK3A5X_DEV_NAME, 0 },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(i2c, stk3a5x_i2c_id);

static const struct acpi_device_id stk3a5x_acpi_id[] = {
	{ STK3A5X_DEV_NAME, 0 },
	{ /* sentinel */ }
};

MODULE_DEVICE_TABLE(acpi, stk3a5x_acpi_id);

static const struct of_device_id stk3a5x_of_match[] = {
	{ .compatible = "mediatek,stk3a5x" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, stk3a5x_of_match);

static struct i2c_driver stk3a5x_driver = {
	.driver = {
		.name = STK3A5X_DEV_NAME,
		.of_match_table = stk3a5x_of_match,
#ifdef CONFIG_PM_SLEEP
		.pm = &stk3a5x_pm_ops,
#endif
		.acpi_match_table = ACPI_PTR(stk3a5x_acpi_id),
	},
	.probe = stk3a5x_probe,
	.id_table = stk3a5x_i2c_id,
};

module_i2c_driver(stk3a5x_driver);

MODULE_AUTHOR("Tiberiu Breana <tiberiu.a.breana@intel.com>");
MODULE_DESCRIPTION("STK3A5X Ambient Light and Proximity Sensor driver");
MODULE_LICENSE("GPL v2");
