// SPDX-License-Identifier: GPL-2.0+
/*
 * STMicroelectronics st_lsm6dsr sensor driver
 *
 * Copyright 2020 STMicroelectronics Inc.
 * Copyright 2022-2025 Anhui Yunshu Zhihui Technology Co., Ltd.
 *
 * Lorenzo Bianconi <lorenzo.bianconi@st.com>
 */

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/iio/iio.h>
#include <linux/iio/sysfs.h>
#include <linux/iio/events.h>
#include <linux/interrupt.h>
#include <linux/pm.h>
#include<linux/input.h>
#include<linux/i2c.h>

#include <linux/platform_data/st_sensors_pdata.h>
#include <linux/sensor-dev.h>

#include "st_lsm6dsr.h"
#include "../imu_calibdata_file.h"

#define ST_LSM6DSR_PM_IMPLEMENTED 1
#define ST_LSM6DSR_PM_REGULATOR_CTL 1

#define LSM6DSR_ACCE_CALIB_RANGE 1000 //0.5m/s2
#define LSM6DSR_GYRO_CALIB_RANGE 1400 //raw < 1400

struct st_lsm6dsr_hw *hw_input;
struct delayed_work data_work;
struct input_dev *acc_input;
struct input_dev *gyro_input;
struct st_lsm6dsr_sensor *sensor[16];
static int lsm6dsr_enable;
static int debug_on = 0;

static struct st_lsm6dsr_suspend_resume_entry
	st_lsm6dsr_suspend_resume[ST_LSM6DSR_SUSPEND_RESUME_REGS] = {
		[ST_LSM6DSR_CTRL1_XL_REG] = {
			.addr = ST_LSM6DSR_CTRL1_XL_ADDR,
			.mask = GENMASK(3, 2),
		},
		[ST_LSM6DSR_CTRL2_G_REG] = {
			.addr = ST_LSM6DSR_CTRL2_G_ADDR,
			.mask = GENMASK(3, 2),
		},
		[ST_LSM6DSR_REG_CTRL3_C_REG] = {
			.addr = ST_LSM6DSR_REG_CTRL3_C_ADDR,
			.mask = ST_LSM6DSR_REG_BDU_MASK       |
				ST_LSM6DSR_REG_PP_OD_MASK     |
				ST_LSM6DSR_REG_H_LACTIVE_MASK,
		},
		[ST_LSM6DSR_REG_CTRL4_C_REG] = {
			.addr = ST_LSM6DSR_REG_CTRL4_C_ADDR,
			.mask = ST_LSM6DSR_REG_DRDY_MASK,
		},
		[ST_LSM6DSR_REG_CTRL5_C_REG] = {
			.addr = ST_LSM6DSR_REG_CTRL5_C_ADDR,
			.mask = ST_LSM6DSR_REG_ROUNDING_MASK,
		},
		[ST_LSM6DSR_REG_CTRL10_C_REG] = {
			.addr = ST_LSM6DSR_REG_CTRL10_C_ADDR,
			.mask = ST_LSM6DSR_REG_TIMESTAMP_EN_MASK,
		},
		[ST_LSM6DSR_REG_TAP_CFG0_REG] = {
			.addr = ST_LSM6DSR_REG_TAP_CFG0_ADDR,
			.mask = ST_LSM6DSR_REG_LIR_MASK,
		},
		[ST_LSM6DSR_REG_INT1_CTRL_REG] = {
			.addr = ST_LSM6DSR_REG_INT1_CTRL_ADDR,
			.mask = ST_LSM6DSR_REG_INT_FIFO_TH_MASK,
		},
		[ST_LSM6DSR_REG_INT2_CTRL_REG] = {
			.addr = ST_LSM6DSR_REG_INT2_CTRL_ADDR,
			.mask = ST_LSM6DSR_REG_INT_FIFO_TH_MASK,
		},
		[ST_LSM6DSR_REG_FIFO_CTRL1_REG] = {
			.addr = ST_LSM6DSR_REG_FIFO_CTRL1_ADDR,
			.mask = GENMASK(7, 0),
		},
		[ST_LSM6DSR_REG_FIFO_CTRL2_REG] = {
			.addr = ST_LSM6DSR_REG_FIFO_CTRL2_ADDR,
			.mask = ST_LSM6DSR_REG_FIFO_WTM8_MASK,
		},
		[ST_LSM6DSR_REG_FIFO_CTRL3_REG] = {
			.addr = ST_LSM6DSR_REG_FIFO_CTRL3_ADDR,
			.mask = ST_LSM6DSR_REG_BDR_XL_MASK |
				ST_LSM6DSR_REG_BDR_GY_MASK,
		},
		[ST_LSM6DSR_REG_FIFO_CTRL4_REG] = {
			.addr = ST_LSM6DSR_REG_FIFO_CTRL4_ADDR,
			.mask = ST_LSM6DSR_REG_DEC_TS_MASK |
				ST_LSM6DSR_REG_ODR_T_BATCH_MASK,
		},
	};

/**
 * List of supported ODR
 *
 * The following table is complete list of supported ODR by Acc, Gyro and Temp
 * sensors. ODR value can be also decimal (i.e 12.5 Hz)
 */
static const struct st_lsm6dsr_odr_table_entry st_lsm6dsr_odr_table[] = {
	[ST_LSM6DSR_ID_ACC] = {
		.odr_size = 8,
		.reg = {
			.addr = ST_LSM6DSR_CTRL1_XL_ADDR,
			.mask = GENMASK(7, 4),
		},
		.odr_avl[0] = {   0, 0,       0x00 },
		.odr_avl[1] = {  12, 500000,  0x01 },
		.odr_avl[2] = {  26, 0,       0x02 },
		.odr_avl[3] = {  52, 0,       0x03 },
		.odr_avl[4] = { 104, 0,       0x04 },
		.odr_avl[5] = { 208, 0,       0x05 },
		.odr_avl[6] = { 416, 0,       0x06 },
		.odr_avl[7] = { 833, 0,       0x07 }
	},
	[ST_LSM6DSR_ID_GYRO] = {
		.odr_size = 8,
		.reg = {
			.addr = ST_LSM6DSR_CTRL2_G_ADDR,
			.mask = GENMASK(7, 4),
		},
		.odr_avl[0] = {   0, 0,       0x00 },
		.odr_avl[1] = {  12, 500000,  0x01 },
		.odr_avl[2] = {  26, 0,       0x02 },
		.odr_avl[3] = {  52, 0,       0x03 },
		.odr_avl[4] = { 104, 0,       0x04 },
		.odr_avl[5] = { 208, 0,       0x05 },
		.odr_avl[6] = { 416, 0,       0x06 },
		.odr_avl[7] = { 833, 0,       0x07 }
	},
	[ST_LSM6DSR_ID_TEMP] = {
		.odr_size = 2,
		.odr_avl[0] = {  0, 0,        0x00 },
		.odr_avl[1] = { 12, 500000,   0x02 },
	},
};

/**
 * List of supported Full Scale Value
 *
 * The following table is complete list of supported Full Scale by Acc, Gyro
 * and Temp sensors.
 */
static const struct st_lsm6dsr_fs_table_entry st_lsm6dsr_fs_table[] = {
	[ST_LSM6DSR_ID_ACC] = {
		.size = ST_LSM6DSR_FS_ACC_LIST_SIZE,
		.fs_avl[0] = {
			.reg = {
				.addr = ST_LSM6DSR_CTRL1_XL_ADDR,
				.mask = GENMASK(3, 2),
			},
			.gain = ST_LSM6DSR_ACC_FS_2G_GAIN,
			.val = 0x0,
		},
		.fs_avl[1] = {
			.reg = {
				.addr = ST_LSM6DSR_CTRL1_XL_ADDR,
				.mask = GENMASK(3, 2),
			},
			.gain = ST_LSM6DSR_ACC_FS_4G_GAIN,
			.val = 0x2,
		},
		.fs_avl[2] = {
			.reg = {
				.addr = ST_LSM6DSR_CTRL1_XL_ADDR,
				.mask = GENMASK(3, 2),
			},
			.gain = ST_LSM6DSR_ACC_FS_8G_GAIN,
			.val = 0x3,
		},
		.fs_avl[3] = {
			.reg = {
				.addr = ST_LSM6DSR_CTRL1_XL_ADDR,
				.mask = GENMASK(3, 2),
			},
			.gain = ST_LSM6DSR_ACC_FS_16G_GAIN,
			.val = 0x1,
		},
	},
	[ST_LSM6DSR_ID_GYRO] = {
		.size = ST_LSM6DSR_FS_GYRO_LIST_SIZE,
		.fs_avl[0] = {
			.reg = {
				.addr = ST_LSM6DSR_CTRL2_G_ADDR,
				.mask = GENMASK(3, 0),
			},
			.gain = ST_LSM6DSR_GYRO_FS_250_GAIN,
			.val = 0x0,
		},
		.fs_avl[1] = {
			.reg = {
				.addr = ST_LSM6DSR_CTRL2_G_ADDR,
				.mask = GENMASK(3, 0),
			},
			.gain = ST_LSM6DSR_GYRO_FS_500_GAIN,
			.val = 0x4,
		},
		.fs_avl[2] = {
			.reg = {
				.addr = ST_LSM6DSR_CTRL2_G_ADDR,
				.mask = GENMASK(3, 0),
			},
			.gain = ST_LSM6DSR_GYRO_FS_1000_GAIN,
			.val = 0x8,
		},
		.fs_avl[3] = {
			.reg = {
				.addr = ST_LSM6DSR_CTRL2_G_ADDR,
				.mask = GENMASK(3, 0),
			},
			.gain = ST_LSM6DSR_GYRO_FS_2000_GAIN,
			.val = 0x0C,
		},
		.fs_avl[4] = {
			.reg = {
				.addr = ST_LSM6DSR_CTRL2_G_ADDR,
				.mask = GENMASK(3, 0),
			},
			.gain = ST_LSM6DSR_GYRO_FS_4000_GAIN,
			.val = 0x1,
		},
	},
	[ST_LSM6DSR_ID_TEMP] = {
		.size = ST_LSM6DSR_FS_TEMP_LIST_SIZE,
		.fs_avl[0] = {
			.reg = { 0 },
			.gain = ST_LSM6DSR_TEMP_FS_GAIN,
			.val = 0x0
		},
	},
};

/**
 * Accelerometer IIO channels description
 *
 * Accelerometer exports to IIO framework the following data channels:
 * X Axis (16 bit signed in little endian)
 * Y Axis (16 bit signed in little endian)
 * Z Axis (16 bit signed in little endian)
 * Timestamp (64 bit signed in little endian)
 * Accelerometer exports to IIO framework the following event channels:
 * Flush event done
 */
static const struct iio_chan_spec st_lsm6dsr_acc_channels[] = {
	ST_LSM6DSR_DATA_CHANNEL2(IIO_ACCEL, ST_LSM6DSR_REG_OUTX_L_A_ADDR,
				 1, IIO_MOD_X, 0, 16, 16, 's'),
	ST_LSM6DSR_DATA_CHANNEL2(IIO_ACCEL, ST_LSM6DSR_REG_OUTY_L_A_ADDR,
				 1, IIO_MOD_Y, 1, 16, 16, 's'),
	ST_LSM6DSR_DATA_CHANNEL2(IIO_ACCEL, ST_LSM6DSR_REG_OUTZ_L_A_ADDR,
				 1, IIO_MOD_Z, 2, 16, 16, 's'),
	ST_LSM6DSR_EVENT_CHANNEL(IIO_ACCEL, flush),
	IIO_CHAN_SOFT_TIMESTAMP(3),
};

/**
 * Gyro IIO channels description
 *
 * Gyro exports to IIO framework the following data channels:
 * X Axis (16 bit signed in little endian)
 * Y Axis (16 bit signed in little endian)
 * Z Axis (16 bit signed in little endian)
 * Timestamp (64 bit signed in little endian)
 * Gyro exports to IIO framework the following event channels:
 * Flush event done
 */
static const struct iio_chan_spec st_lsm6dsr_gyro_channels[] = {
	ST_LSM6DSR_DATA_CHANNEL2(IIO_ANGL_VEL, ST_LSM6DSR_REG_OUTX_L_G_ADDR,
				 1, IIO_MOD_X, 0, 16, 16, 's'),
	ST_LSM6DSR_DATA_CHANNEL2(IIO_ANGL_VEL, ST_LSM6DSR_REG_OUTY_L_G_ADDR,
				 1, IIO_MOD_Y, 1, 16, 16, 's'),
	ST_LSM6DSR_DATA_CHANNEL2(IIO_ANGL_VEL, ST_LSM6DSR_REG_OUTZ_L_G_ADDR,
				 1, IIO_MOD_Z, 2, 16, 16, 's'),
	ST_LSM6DSR_EVENT_CHANNEL(IIO_ANGL_VEL, flush),
	IIO_CHAN_SOFT_TIMESTAMP(3),
};

/**
 * Step Counter IIO channels description
 *
 * Step Counter exports to IIO framework the following data channels:
 * Step Counters (16 bit unsigned in little endian)
 * Timestamp (64 bit signed in little endian)
 * Step Counter exports to IIO framework the following event channels:
 * Flush event done
 */
static const struct iio_chan_spec st_lsm6dsr_step_counter_channels[] = {
	{
		.type = IIO_STEP_COUNTER,
		.scan_index = 0,
		.scan_type = {
			.sign = 'u',
			.realbits = 16,
			.storagebits = 16,
			.endianness = IIO_LE,
		},
	},
	ST_LSM6DSR_EVENT_CHANNEL(IIO_STEP_COUNTER, flush),
	IIO_CHAN_SOFT_TIMESTAMP(1),
};

/**
 * @brief  Step Detector IIO channels description
 *
 * Step Detector exports to IIO framework the following event channels:
 * Step detection event detection
 */
static const struct iio_chan_spec st_lsm6dsr_step_detector_channels[] = {
	ST_LSM6DSR_EVENT_CHANNEL(IIO_STEP_DETECTOR, thr),
};

/**
 * Significant Motion IIO channels description
 *
 * Significant Motion exports to IIO framework the following event channels:
 * Significant Motion event detection
 */
static const struct iio_chan_spec st_lsm6dsr_sign_motion_channels[] = {
	ST_LSM6DSR_EVENT_CHANNEL(IIO_SIGN_MOTION, thr),
};

/**
 * Tilt IIO channels description
 *
 * Tilt exports to IIO framework the following event channels:
 * Tilt event detection
 */
static const struct iio_chan_spec st_lsm6dsr_tilt_channels[] = {
	ST_LSM6DSR_EVENT_CHANNEL(IIO_TILT, thr),
};

/**
 * Temperature IIO channels description
 *
 * Temperature exports to IIO framework the following data channels:
 * Temperature (16 bit signed in little endian)
 * Temperature exports to IIO framework the following event channels:
 * Temperature event threshold
 */
static const struct iio_chan_spec st_lsm6dsr_temp_channels[] = {
	{
		.type = IIO_TEMP,
		.address = ST_LSM6DSR_REG_OUT_TEMP_L_ADDR,
		.info_mask_separate = BIT(IIO_CHAN_INFO_RAW) |
				      BIT(IIO_CHAN_INFO_OFFSET) |
				      BIT(IIO_CHAN_INFO_SCALE),
		.info_mask_shared_by_all = BIT(IIO_CHAN_INFO_SAMP_FREQ),
		.scan_index = 0,
		.scan_type = {
			.sign = 's',
			.realbits = 16,
			.storagebits = 16,
			.endianness = IIO_LE,
		}
	},
	ST_LSM6DSR_EVENT_CHANNEL(IIO_TEMP, flush),
	IIO_CHAN_SOFT_TIMESTAMP(1),
};

/**
 * Glance IIO channels description
 *
 * Glance exports to IIO framework the following event channels:
 * Glance event detection
 */
static const struct iio_chan_spec st_lsm6dsr_glance_channels[] = {
	ST_LSM6DSR_EVENT_CHANNEL(IIO_GESTURE, thr),
};

/**
 * Motion IIO channels description
 *
 * Motion exports to IIO framework the following event channels:
 * Motion event detection
 */
static const struct iio_chan_spec st_lsm6dsr_motion_channels[] = {
	ST_LSM6DSR_EVENT_CHANNEL(IIO_GESTURE, thr),
};

/**
 * No Motion IIO channels description
 *
 * No Motion exports to IIO framework the following event channels:
 * No Motion event detection
 */
static const struct iio_chan_spec st_lsm6dsr_no_motion_channels[] = {
	ST_LSM6DSR_EVENT_CHANNEL(IIO_GESTURE, thr),
};

/**
 * Wakeup IIO channels description
 *
 * Wakeup exports to IIO framework the following event channels:
 * Wakeup event detection
 */
static const struct iio_chan_spec st_lsm6dsr_wakeup_channels[] = {
	ST_LSM6DSR_EVENT_CHANNEL(IIO_GESTURE, thr),
};

/**
 * Pickup IIO channels description
 *
 * Pickup exports to IIO framework the following event channels:
 * Pickup event detection
 */
static const struct iio_chan_spec st_lsm6dsr_pickup_channels[] = {
	ST_LSM6DSR_EVENT_CHANNEL(IIO_GESTURE, thr),
};

/**
 * Orientation IIO channels description
 *
 * Orientation exports to IIO framework the following data channels:
 * Orientation (8 bit unsigned in little endian)
 * Timestamp (64 bit signed in little endian)
 */
static const struct iio_chan_spec st_lsm6dsr_orientation_channels[] = {
	{
		.type = IIO_GESTURE,
		.scan_index = 0,
		.scan_type = {
			.sign = 'u',
			.realbits = 8,
			.storagebits = 8,
		},
	},
	IIO_CHAN_SOFT_TIMESTAMP(1),
};

/**
 * Wrist IIO channels description
 *
 * Wrist exports to IIO framework the following event channels:
 * Wrist event detection
 */
static const struct iio_chan_spec st_lsm6dsr_wrist_channels[] = {
	ST_LSM6DSR_EVENT_CHANNEL(IIO_GESTURE, thr),
};

int __st_lsm6dsr_write_with_mask(struct st_lsm6dsr_hw *hw, u8 addr, u8 mask,
				 u8 val)
{
	u8 data;
	int err;

	mutex_lock(&hw->lock);

	err = hw->tf->read(hw->dev, addr, sizeof(data), &data);
	if (err < 0) {
		dev_err(hw->dev, "failed to read %02x register\n", addr);
		goto out;
	}

	data = (data & ~mask) | ((val << __ffs(mask)) & mask);

	err = hw->tf->write(hw->dev, addr, sizeof(data), &data);
	if (err < 0)
		dev_err(hw->dev, "failed to write %02x register\n", addr);

out:
	mutex_unlock(&hw->lock);

	return err;
}

/**
 * Detect device ID
 *
 * Check the value of the Device ID if valid
 *
 * @param  hw: ST IMU MEMS hw instance
 * @return  0 if OK, negative value for ERROR
 */
static int st_lsm6dsr_check_whoami(struct st_lsm6dsr_hw *hw)
{
	int err;
	u8 data;

	err = hw->tf->read(hw->dev, ST_LSM6DSR_REG_WHOAMI_ADDR, sizeof(data),
			   &data);
	if (err < 0) {
		dev_err(hw->dev, "failed to read whoami register\n");
		return err;
	}

	if (data != ST_LSM6DSR_WHOAMI_VAL) {
		dev_err(hw->dev, "unsupported whoami [%02x]\n", data);
		return -ENODEV;
	}
	dev_info(hw->dev, "supported whoami [%02x]\n", data);
	return 0;
}

/**
 * Get timestamp calibration
 *
 * Read timestamp calibration data and trim delta time
 *
 * @param  hw: ST IMU MEMS hw instance
 * @return  0 if OK, negative value for ERROR
 */
static int st_lsm6dsr_get_odr_calibration(struct st_lsm6dsr_hw *hw)
{
	int err;
	s8 data;
	s64 odr_calib;

	err = hw->tf->read(hw->dev, ST_LSM6DSR_INTERNAL_FREQ_FINE, sizeof(data),
			   (u8 *)&data);
	if (err < 0) {
		dev_err(hw->dev, "failed to read %d register\n",
				ST_LSM6DSR_INTERNAL_FREQ_FINE);
		return err;
	}

	odr_calib = (data * 37500) / 1000;
	hw->ts_delta_ns = ST_LSM6DSR_TS_DELTA_NS - odr_calib;

	dev_info(hw->dev, "Freq Fine %lld (ts %lld)\n",
		 odr_calib, hw->ts_delta_ns);

	return 0;
}

/**
 * Set sensor Full Scale
 *
 * Set new Full Scale value for a specific sensor
 *
 * @param  sensor: ST IMU sensor instance
 * @param  gain: New gain value
 * @return  0 if OK, negative value for ERROR
 */
static int st_lsm6dsr_set_full_scale(struct st_lsm6dsr_sensor *sensor, u32 gain)
{
	enum st_lsm6dsr_sensor_id id = sensor->id;
	int i, err;
	u8 val;

	for (i = 0; i < st_lsm6dsr_fs_table[id].size; i++)
		if (st_lsm6dsr_fs_table[id].fs_avl[i].gain == gain)
			break;

	if (i == st_lsm6dsr_fs_table[id].size)
		return -EINVAL;

	val = st_lsm6dsr_fs_table[id].fs_avl[i].val;
	err = st_lsm6dsr_write_with_mask(sensor->hw,
				st_lsm6dsr_fs_table[id].fs_avl[i].reg.addr,
				st_lsm6dsr_fs_table[id].fs_avl[i].reg.mask,
				val);
	if (err < 0)
		return err;

	sensor->gain = gain;
	return 0;
}

/**
 * Get a valid ODR
 *
 * Check a valid ODR closest to the passed value
 *
 * @param  id: Sensor Identifier
 * @param  odr: Most significant part of ODR value (in Hz).
 * @param  uodr: Least significant part of ODR value (in micro Hz).
 * @param  podr: User data pointer.
 * @param  puodr: User data pointer.
 * @param  val: ODR register value data pointer.
 * @return  0 if OK, negative value for ERROR
 */
int st_lsm6dsr_get_odr_val(enum st_lsm6dsr_sensor_id id, int odr, int uodr,
			   int *podr, int *puodr, u8 *val)
{
	int i;
	int sensor_odr;
	int all_odr = ST_LSM6DSR_ODR_EXPAND(odr, uodr);

	for (i = 0; i < st_lsm6dsr_odr_table[id].odr_size; i++) {
		sensor_odr =
		   ST_LSM6DSR_ODR_EXPAND(st_lsm6dsr_odr_table[id].odr_avl[i].hz,
		   st_lsm6dsr_odr_table[id].odr_avl[i].uhz);
		if (sensor_odr >= all_odr)
			break;
	}

	if (i == st_lsm6dsr_odr_table[id].odr_size)
		return -EINVAL;

	*val = st_lsm6dsr_odr_table[id].odr_avl[i].val;
	*podr = st_lsm6dsr_odr_table[id].odr_avl[i].hz;
	*puodr = st_lsm6dsr_odr_table[id].odr_avl[i].uhz;

	return 0;
}

static u16 st_lsm6dsr_check_odr_dependency(struct st_lsm6dsr_hw *hw,
					   int odr, int uodr,
					   enum st_lsm6dsr_sensor_id ref_id)
{
	struct st_lsm6dsr_sensor *ref = iio_priv(hw->iio_devs[ref_id]);
	bool enable = odr > 0;
	u16 ret;

	if (enable) {
		/* uodr not used */
		if (hw->enable_mask & BIT(ref_id))
			ret = max_t(int, ref->odr, odr);
		else
			ret = odr;
	} else {
		ret = (hw->enable_mask & BIT(ref_id)) ? ref->odr : 0;
	}

	return ret;
}

/**
 * Set new ODR to sensor
 * Set a valid ODR closest to the passed value
 *
 * @param  sensor: ST IMU sensor instance
 * @param  req_odr: Most significant part of ODR value (in Hz).
 * @param  req_uodr: Least significant part of ODR value (in micro Hz).
 * @return  0 if OK, negative value for ERROR
 */
static int st_lsm6dsr_set_odr(struct st_lsm6dsr_sensor *sensor, int req_odr,
			      int req_uodr)
{
	struct st_lsm6dsr_hw *hw = sensor->hw;
	enum st_lsm6dsr_sensor_id id = sensor->id;
	int err;
	u8 val;

	switch (id) {
	case ST_LSM6DSR_ID_STEP_COUNTER:
	case ST_LSM6DSR_ID_STEP_DETECTOR:
	case ST_LSM6DSR_ID_SIGN_MOTION:
	case ST_LSM6DSR_ID_TILT:
	case ST_LSM6DSR_ID_NO_MOTION:
	case ST_LSM6DSR_ID_MOTION:
	case ST_LSM6DSR_ID_GLANCE:
	case ST_LSM6DSR_ID_WAKEUP:
	case ST_LSM6DSR_ID_PICKUP:
	case ST_LSM6DSR_ID_ORIENTATION:
	case ST_LSM6DSR_ID_WRIST_TILT:
	case ST_LSM6DSR_ID_TEMP:
	case ST_LSM6DSR_ID_EXT0:
	case ST_LSM6DSR_ID_EXT1:
	case ST_LSM6DSR_ID_ACC: {
		int odr;
		int i;

		id = ST_LSM6DSR_ID_ACC;
		for (i = ST_LSM6DSR_ID_ACC; i <= ST_LSM6DSR_ID_TILT; i++) {
			if (!hw->iio_devs[i])
				continue;

			if (i == sensor->id)
				continue;

			/* req_uodr not used */
			odr = st_lsm6dsr_check_odr_dependency(hw, req_odr,
							      req_uodr, i);
			if (odr != req_odr)
				/* device already configured */
				return 0;
		}
		break;
	}
	default:
		break;
	}

	err = st_lsm6dsr_get_odr_val(id, req_odr, req_uodr, &req_odr,
				       &req_uodr, &val);
	if (err < 0)
		return err;

	return st_lsm6dsr_write_with_mask(hw, st_lsm6dsr_odr_table[id].reg.addr,
					  st_lsm6dsr_odr_table[id].reg.mask,
					  val);
}

/**
 * Enable or Disable sensor
 *
 * @param  sensor: ST IMU sensor instance
 * @param  enable: Enable or disable the sensor [true,false].
 * @return  0 if OK, negative value for ERROR
 */
int st_lsm6dsr_sensor_set_enable(struct st_lsm6dsr_sensor *sensor,
				 bool enable)
{
	int uodr = 0;
	int odr = 0;
	int err;

	if (enable) {
		odr = sensor->odr;
		uodr = sensor->uodr;
	}

	err = st_lsm6dsr_set_odr(sensor, odr, uodr);
	if (err < 0)
		return err;

	if (enable)
		sensor->hw->enable_mask |= BIT(sensor->id);
	else
		sensor->hw->enable_mask &= ~BIT(sensor->id);

	dev_info(sensor->hw->dev, "set enable[%d]\n", enable);
	return 0;
}

/**
 * Single sensor read operation
 *
 * @param  sensor: ST IMU sensor instance
 * @param  addr: Output data register value.
 * @param  val: Output data buffer.
 * @return  IIO_VAL_INT if OK, negative value for ERROR
 */
static int st_lsm6dsr_read_oneshot(struct st_lsm6dsr_sensor *sensor,
				   u8 addr, int *val)
{
	int err, delay;
	__le16 data;

	err = st_lsm6dsr_sensor_set_enable(sensor, true);
	if (err < 0)
		return err;

	delay = 1000000 / sensor->odr;
	usleep_range(delay, 2 * delay);

	err = st_lsm6dsr_read_atomic(sensor->hw, addr, sizeof(data),
				     (u8 *)&data);
	if (err < 0)
		return err;

	//st_lsm6dsr_sensor_set_enable(sensor, false);

	*val = (s16)le16_to_cpu(data);

	return IIO_VAL_INT;
}

/**
 * Single sensor read operation
 *
 * @param  sensor: ST IMU sensor instance
 * @param  addr: Output data register value.
 * @param  average: Output data average.
 * @return  IIO_VAL_INT if OK, negative value for ERROR
 */
static int st_lsm6dsr_read_average(struct st_lsm6dsr_sensor *sensor,
				   u8 addr, int *average)
{
	int i;
	int sum = 0;
	int val;
	int ret;

	*average = 0;

	for (i = 0; i < 20; ++i) {
		ret = st_lsm6dsr_read_oneshot(sensor, addr, &val);
		if (ret < 0)
			goto out;

		sum += val;
	}

	*average = sum / 20;

out:
	return ret;
}

static int st_lsm6dsr_read_cdata(struct st_lsm6dsr_sensor *sensor)
{
	struct sensor_calibration_data cdata;
	int ret, x, y, z, s;

	ret = sensor_calibration_data_read(&cdata);
	if (ret < 0)
		goto out;

	switch (sensor->id) {
	case ST_LSM6DSR_ID_GYRO:
		s = cdata.is_gyro_calibrated;
		x = cdata.gyro_offset[0];
		y = cdata.gyro_offset[1];
		z = cdata.gyro_offset[2];
		if (imu_calibdata_is_in_range(x, y, z, LSM6DSR_GYRO_CALIB_RANGE) == 0) {
			sensor->calibrated = s;
			sensor->anglvel_offset.x = x;
			sensor->anglvel_offset.y = y;
			sensor->anglvel_offset.z = z;
			dev_info(sensor->hw->dev, "vendor get ycdata ok: %d,%d,%d\n", x, y, z);
		} else {
			ret = imu_read_calibration_file(&x, &y, &z, IMU_TYPE_GYRO);
			if (ret == 0 && imu_calibdata_is_in_range(x, y, z, LSM6DSR_GYRO_CALIB_RANGE) == 0) {
				sensor->calibrated = 1;
				sensor->anglvel_offset.x = x;
				sensor->anglvel_offset.y = y;
				sensor->anglvel_offset.z = z;
				dev_info(sensor->hw->dev, "file get ycdata ok: %d,%d,%d\n", x, y, z);
			} else {
				sensor->calibrated = 0;
				sensor->anglvel_offset.x = 0;
				sensor->anglvel_offset.y = 0;
				sensor->anglvel_offset.z = 0;
				dev_err(sensor->hw->dev, "file get ycdata err[%d]: %d,%d,%d\n", ret, x, y, z);
			}
		}
		break;
	case ST_LSM6DSR_ID_ACC:
		s = cdata.is_accel_calibrated;
		x = cdata.accel_offset[0];
		y = cdata.accel_offset[1];
		z = cdata.accel_offset[2];
		if (imu_calibdata_is_in_range(x, y, z, LSM6DSR_ACCE_CALIB_RANGE) == 0) {
			sensor->calibrated = s;
			sensor->accel_offset.x = x;
			sensor->accel_offset.y = y;
			sensor->accel_offset.z = z;
			dev_info(sensor->hw->dev, "vendor get acdata ok: %d,%d,%d\n", x, y, z);
		} else {
			ret = imu_read_calibration_file(&x, &y, &z, IMU_TYPE_ACCE);
			if (ret == 0 && imu_calibdata_is_in_range(x, y, z, LSM6DSR_ACCE_CALIB_RANGE) == 0) {
				sensor->calibrated = 1;
				sensor->accel_offset.x = x;
				sensor->accel_offset.y = y;
				sensor->accel_offset.z = z;
				dev_info(sensor->hw->dev, "file get acdata ok: %d,%d,%d\n", x, y, z);
			} else {
				sensor->calibrated = 0;
				sensor->accel_offset.x = 0;
				sensor->accel_offset.y = 0;
				sensor->accel_offset.z = 0;
				dev_err(sensor->hw->dev, "file get acdata err[%d]: %d,%d,%d\n", ret, x, y, z);
			}
		}
		break;
	default:
		return -EINVAL;
	}

out:
	return ret;
}

static int st_lsm6dsr_write_cdata(struct st_lsm6dsr_sensor *sensor)
{
	int ret, ret2, x, y, z;
	struct sensor_calibration_data cdata;

	/*
	 * NOTE: It also return -1 if the id of sensor calibration data is
	 * not exist. To emulate this situation, do not check the return
	 * value.
	 */
	sensor_calibration_data_read(&cdata);

	switch (sensor->id) {
	case ST_LSM6DSR_ID_GYRO:
		cdata.is_gyro_calibrated = sensor->calibrated;
		cdata.gyro_offset[0] = x = sensor->anglvel_offset.x;
		cdata.gyro_offset[1] = y = sensor->anglvel_offset.y;
		cdata.gyro_offset[2] = z = sensor->anglvel_offset.z;
		break;
	case ST_LSM6DSR_ID_ACC:
		cdata.is_accel_calibrated = sensor->calibrated;
		cdata.accel_offset[0] = x = sensor->accel_offset.x;
		cdata.accel_offset[1] = y = sensor->accel_offset.y;
		cdata.accel_offset[2] = z = sensor->accel_offset.z;
		break;
	default:
		return -EINVAL;
	}

	ret = sensor_calibration_data_write(&cdata);
	if (ret == 0) {
		switch (sensor->id) {
		case ST_LSM6DSR_ID_GYRO:
			ret2 = imu_write_calibration_file(x, y, z, IMU_TYPE_GYRO);
			dev_info(sensor->hw->dev, "ycdata write file, ret=%d\n", ret2);
			break;
		case ST_LSM6DSR_ID_ACC:
			ret2 = imu_write_calibration_file(x, y, z, IMU_TYPE_ACCE);
			dev_info(sensor->hw->dev, "acdata write file, ret=%d\n", ret2);
			break;
		default:
		return -EINVAL;
		}
	}

	return ret;
}

/**
 * Read Sensor data configuration
 *
 * @param  iio_dev: IIO Device.
 * @param  ch: IIO Channel.
 * @param  val: Data Buffer (MSB).
 * @param  val2: Data Buffer (LSB).
 * @param  mask: Data Mask.
 * @return  0 if OK, -EINVAL value for ERROR
 */
static int st_lsm6dsr_read_raw(struct iio_dev *iio_dev,
			       struct iio_chan_spec const *ch,
			       int *val, int *val2, long mask)
{
	struct st_lsm6dsr_sensor *sensor = iio_priv(iio_dev);
	int ret;

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		mutex_lock(&iio_dev->mlock);
		if (iio_buffer_enabled(iio_dev)) {
			ret = -EBUSY;
			mutex_unlock(&iio_dev->mlock);
			break;
		}
		ret = st_lsm6dsr_read_oneshot(sensor, ch->address, val);
		mutex_unlock(&iio_dev->mlock);
		break;
	case IIO_CHAN_INFO_OFFSET:
		switch (ch->type) {
		case IIO_ACCEL:
			ret = st_lsm6dsr_read_cdata(sensor);
			if (ret < 0 || !sensor->calibrated) {
				*val = 0;
				break;
			}

			switch (ch->channel2) {
			case IIO_MOD_X:
				*val = sensor->accel_offset.x;
				break;
			case IIO_MOD_Y:
				*val = sensor->accel_offset.y;
				break;
			case IIO_MOD_Z:
				*val = sensor->accel_offset.z;
				break;
			default:
				return -EINVAL;
			}
			break;
		case IIO_ANGL_VEL:
			ret = st_lsm6dsr_read_cdata(sensor);
			if (ret < 0 || !sensor->calibrated) {
				*val = 0;
				break;
			}

			switch (ch->channel2) {
			case IIO_MOD_X:
				*val = sensor->anglvel_offset.x;
				break;
			case IIO_MOD_Y:
				*val = sensor->anglvel_offset.y;
				break;
			case IIO_MOD_Z:
				*val = sensor->anglvel_offset.z;
				break;
			default:
				return -EINVAL;
			}
			break;
		case IIO_TEMP:
			*val = sensor->offset;
			break;
		default:
			return -EINVAL;
		}

		ret = IIO_VAL_INT;
		break;
	case IIO_CHAN_INFO_SAMP_FREQ:
		*val = (int)sensor->odr;
		*val2 = (int)sensor->uodr;
		ret = IIO_VAL_INT_PLUS_MICRO;
		break;
	case IIO_CHAN_INFO_SCALE:
		switch (ch->type) {
		case IIO_TEMP:
			*val = 1;
			*val2 = ST_LSM6DSR_TEMP_GAIN;
			ret = IIO_VAL_FRACTIONAL;
			break;
		case IIO_ACCEL:
		case IIO_ANGL_VEL: {
			*val = 0;
			*val2 = sensor->gain;
			ret = IIO_VAL_INT_PLUS_MICRO;
			}
			break;
		default:
			return -EINVAL;
		}
		break;
	default:
		ret = -EINVAL;
		break;
	}

	return ret;
}

/**
 * Write Sensor data configuration
 *
 * @param  iio_dev: IIO Device.
 * @param  chan: IIO Channel.
 * @param  val: Data Buffer (MSB).
 * @param  val2: Data Buffer (LSB).
 * @param  mask: Data Mask.
 * @return  0 if OK, -EINVAL value for ERROR
 */
static int st_lsm6dsr_write_raw(struct iio_dev *iio_dev,
				struct iio_chan_spec const *chan,
				int val, int val2, long mask)
{
	struct st_lsm6dsr_sensor *sensor = iio_priv(iio_dev);
	int err;

	mutex_lock(&iio_dev->mlock);

	switch (mask) {
	case IIO_CHAN_INFO_SCALE:
		err = st_lsm6dsr_set_full_scale(sensor, val2);
		break;
	case IIO_CHAN_INFO_SAMP_FREQ: {
		u8 data;
		int todr, tuodr;

		err = st_lsm6dsr_get_odr_val(sensor->id, val, val2, &todr,
					     &tuodr, &data);
		if (!err) {
			sensor->odr = todr;
			sensor->uodr = tuodr;
		}

		/*
		 * VTS test testSamplingRateHotSwitchOperation not toggle the
		 * enable status of sensor after changing the ODR -> force it
		 */
		if (sensor->hw->enable_mask & BIT(sensor->id)) {
			switch (sensor->id) {
			case ST_LSM6DSR_ID_GYRO:
			case ST_LSM6DSR_ID_ACC:
				err = st_lsm6dsr_set_odr(sensor, sensor->odr,
							 sensor->uodr);
				/* I2C interface err can be positive */
				if (err < 0)
					break;

				err = st_lsm6dsr_update_batching(iio_dev, 1);
			default:
				break;
			}
		}
		break;
	}
	default:
		err = -EINVAL;
		break;
	}

	mutex_unlock(&iio_dev->mlock);

	return err;
}

#ifdef CONFIG_DEBUG_FS
static int st_lsm6dsr_reg_access(struct iio_dev *iio_dev, unsigned int reg,
				 unsigned int writeval, unsigned int *readval)
{
	struct st_lsm6dsr_sensor *sensor = iio_priv(iio_dev);
	int ret;

	mutex_lock(&iio_dev->mlock);
	if (readval == NULL) {
		ret = sensor->hw->tf->write(sensor->hw->dev, reg, 1,
					    (u8 *)&writeval);
	} else {
		sensor->hw->tf->read(sensor->hw->dev, reg, 1,
				     (u8 *)readval);
		ret = 0;
	}
	mutex_unlock(&iio_dev->mlock);

	return ret;
}
#endif

/**
 * Read sensor event configuration
 *
 * @param  iio_dev: IIO Device.
 * @param  chan: IIO Channel.
 * @param  type: Event Type.
 * @param  dir: Event Direction.
 * @return  1 if Enabled, 0 Disabled
 */
static int st_lsm6dsr_read_event_config(struct iio_dev *iio_dev,
					const struct iio_chan_spec *chan,
					enum iio_event_type type,
					enum iio_event_direction dir)
{
	struct st_lsm6dsr_sensor *sensor = iio_priv(iio_dev);
	struct st_lsm6dsr_hw *hw = sensor->hw;

	return !!(hw->enable_mask & BIT(sensor->id));
}

/**
 * Write sensor event configuration
 *
 * @param  iio_dev: IIO Device.
 * @param  chan: IIO Channel.
 * @param  type: Event Type.
 * @param  dir: Event Direction.
 * @param  state: New event state.
 * @return  0 if OK, negative for ERROR
 */
static int st_lsm6dsr_write_event_config(struct iio_dev *iio_dev,
					 const struct iio_chan_spec *chan,
					 enum iio_event_type type,
					 enum iio_event_direction dir,
					 int state)
{
	struct st_lsm6dsr_sensor *sensor = iio_priv(iio_dev);
	int err;

	mutex_lock(&iio_dev->mlock);
	err = st_lsm6dsr_embfunc_sensor_set_enable(sensor, state);
	mutex_unlock(&iio_dev->mlock);

	return err;
}

/**
 * Get a list of available sensor ODR
 *
 * List of available ODR returned separated by commas
 *
 * @param  dev: IIO Device.
 * @param  attr: IIO Channel attribute.
 * @param  buf: User buffer.
 * @return  buffer len
 */
static ssize_t
st_lsm6dsr_sysfs_sampling_frequency_avail(struct device *dev,
					  struct device_attribute *attr,
					  char *buf)
{
	struct st_lsm6dsr_sensor *sensor = iio_priv(dev_get_drvdata(dev));
	enum st_lsm6dsr_sensor_id id = sensor->id;
	int i, len = 0;

	for (i = 0; i < ST_LSM6DSR_ODR_LIST_SIZE; i++) {
		if (!st_lsm6dsr_odr_table[id].odr_avl[i].hz)
			continue;

		if (st_lsm6dsr_odr_table[id].odr_avl[i].uhz == 0)
			len += scnprintf(buf + len, PAGE_SIZE - len, "%d ",
				st_lsm6dsr_odr_table[id].odr_avl[i].hz);
		else
			len += scnprintf(buf + len, PAGE_SIZE - len, "%d.%d ",
				st_lsm6dsr_odr_table[id].odr_avl[i].hz,
				st_lsm6dsr_odr_table[id].odr_avl[i].uhz);
	}

	buf[len - 1] = '\n';

	return len;
}

/**
 * Get a list of available sensor Full Scale
 *
 * List of available Full Scale returned separated by commas
 *
 * @param  dev: IIO Device.
 * @param  attr: IIO Channel attribute.
 * @param  buf: User buffer.
 * @return  buffer len
 */
static ssize_t st_lsm6dsr_sysfs_scale_avail(struct device *dev,
					    struct device_attribute *attr,
					    char *buf)
{
	struct st_lsm6dsr_sensor *sensor = iio_priv(dev_get_drvdata(dev));
	enum st_lsm6dsr_sensor_id id = sensor->id;
	int i, len = 0;

	for (i = 0; i < st_lsm6dsr_fs_table[id].size; i++)
		len += scnprintf(buf + len, PAGE_SIZE - len, "0.%06u ",
				 st_lsm6dsr_fs_table[id].fs_avl[i].gain);
	buf[len - 1] = '\n';

	return len;
}

/**
 * Reset step counter value
 *
 * @param  dev: IIO Device.
 * @param  attr: IIO Channel attribute.
 * @param  buf: User buffer.
 * @param  size: User buffer size.
 * @return  buffer len, negative for ERROR
 */
static ssize_t
st_lsm6dsr_sysfs_reset_step_counter(struct device *dev,
				    struct device_attribute *attr,
				    const char *buf, size_t size)
{
	struct iio_dev *iio_dev = dev_get_drvdata(dev);
	int err;

	err = st_lsm6dsr_reset_step_counter(iio_dev);

	return err < 0 ? err : size;
}

/**
 * Do accelerometer calibration
 *
 * @param  dev: IIO Device.
 * @param  attr: IIO Channel attribute.
 * @param  buf: User buffer.
 * @param  size: User buffer size.
 * @return  buffer len, negative for ERROR
 */
static ssize_t
st_lsm6dsr_sysfs_in_accel_calibrate_store(struct device *dev,
					  struct device_attribute *attr,
					  const char *buf, size_t size)
{
	struct iio_dev *iio_dev = dev_get_drvdata(dev);
	struct st_lsm6dsr_sensor *sensor = iio_priv(iio_dev);
	s32 x_offset, y_offset, z_offset;
	bool value;
	int average;
	int ret;

	if (kstrtobool(buf, &value) || !value)
		return -EINVAL;

	ret = st_lsm6dsr_read_average(sensor, ST_LSM6DSR_REG_OUTX_L_A_ADDR,
				      &average);
	if (ret < 0)
		return ret;
	x_offset = ST_LSM6DSR_ACCEL_X_HORIZON_VAL - average;

	ret = st_lsm6dsr_read_average(sensor, ST_LSM6DSR_REG_OUTY_L_A_ADDR,
				      &average);
	if (ret < 0)
		return ret;
	y_offset = ST_LSM6DSR_ACCEL_Y_HORIZON_VAL - average;

	ret = st_lsm6dsr_read_average(sensor, ST_LSM6DSR_REG_OUTZ_L_A_ADDR,
				      &average);
	if (ret < 0)
		return ret;
	/*
	 * NOTE: The z axis is always on the vertical direction, minus the
	 * overflow value of the z axis to calculate the offset.
	 */
	z_offset = ST_LSM6DSR_ACCEL_Z_HORIZON_VAL - average;

/* remap axis */
	if (hw_input->position == IMU_P_D_0) {
		sensor->accel_offset.x = x_offset;
		sensor->accel_offset.y = y_offset;
		sensor->accel_offset.z = z_offset;
	} else if (hw_input->position == IMU_P_D_90) {
		sensor->accel_offset.x = y_offset;
		sensor->accel_offset.y = 0 - x_offset;
		sensor->accel_offset.z = z_offset;
	} else {
	}

	sensor->calibrated = 1;
	ret = st_lsm6dsr_write_cdata(sensor);
	if (ret < 0)
		return ret;

	iio_push_event(iio_dev,
		       IIO_UNMOD_EVENT_CODE(IIO_ACCEL,
					    0,
					    IIO_EV_TYPE_CALIB,
					    IIO_EV_DIR_NONE),
		       ktime_get_boottime_ns());

	return size;
}

/**
 * Do gyroscope calibration
 *
 * @param  dev: IIO Device.
 * @param  attr: IIO Channel attribute.
 * @param  buf: User buffer.
 * @param  size: User buffer size.
 * @return  buffer len, negative for ERROR
 */
static ssize_t
st_lsm6dsr_sysfs_in_anglvel_calibrate_store(struct device *dev,
					    struct device_attribute *attr,
					    const char *buf, size_t size)
{
	struct iio_dev *iio_dev = dev_get_drvdata(dev);
	struct st_lsm6dsr_sensor *sensor = iio_priv(iio_dev);
	s32 x_offset, y_offset, z_offset;
	int average;
	bool value;
	int ret;

	if (kstrtobool(buf, &value) || !value)
		return -EINVAL;

	ret = st_lsm6dsr_read_average(sensor, ST_LSM6DSR_REG_OUTX_L_G_ADDR,
				      &average);
	if (ret < 0)
		return ret;
	x_offset = ST_LSM6DSR_GYRO_X_STATIC_VAL - average;

	ret = st_lsm6dsr_read_average(sensor, ST_LSM6DSR_REG_OUTY_L_G_ADDR,
				      &average);
	if (ret < 0)
		return ret;
	y_offset = ST_LSM6DSR_GYRO_Y_STATIC_VAL - average;

	ret = st_lsm6dsr_read_average(sensor, ST_LSM6DSR_REG_OUTZ_L_G_ADDR,
				      &average);
	if (ret < 0)
		return ret;
	z_offset = ST_LSM6DSR_GYRO_Z_STATIC_VAL - average;

/* remap axis */
	if (hw_input->position == IMU_P_D_0) {
		sensor->anglvel_offset.x = x_offset;
		sensor->anglvel_offset.y = y_offset;
		sensor->anglvel_offset.z = z_offset;
	} else if (hw_input->position == IMU_P_D_90) {
		sensor->anglvel_offset.x = y_offset;
		sensor->anglvel_offset.y = 0 - x_offset;
		sensor->anglvel_offset.z = z_offset;
	} else {
	}

	sensor->calibrated = 1;
	ret = st_lsm6dsr_write_cdata(sensor);
	if (ret < 0)
		return ret;

	iio_push_event(iio_dev,
		       IIO_UNMOD_EVENT_CODE(IIO_ANGL_VEL,
					    0,
					    IIO_EV_TYPE_CALIB,
					    IIO_EV_DIR_NONE),
		       ktime_get_boottime_ns());

	return size;
}

static ssize_t st_lsm6dsr_sysfs_in_accel_calibclear_store(struct device *dev,
	struct device_attribute *attr, const char *buf, size_t size)
{
	int ret;
	struct iio_dev *iio_dev = dev_get_drvdata(dev);
	struct st_lsm6dsr_sensor *sensor = iio_priv(iio_dev);

	sensor->accel_offset.x = 0;
	sensor->accel_offset.y = 0;
	sensor->accel_offset.z = 0;
	sensor->calibrated = 0;
	ret = st_lsm6dsr_write_cdata(sensor);
	if (ret < 0) {
		dev_err(sensor->hw->dev, "accel calib clear fail\n");
		return ret;
	}

	iio_push_event(iio_dev, IIO_UNMOD_EVENT_CODE(IIO_ACCEL,
		0, IIO_EV_TYPE_CALIB, IIO_EV_DIR_NONE), ktime_get_boottime_ns());
	dev_info(sensor->hw->dev, "accel calib clear success\n");
	return size;
}

static ssize_t st_lsm6dsr_sysfs_in_anglvel_calibclear_store(struct device *dev,
	struct device_attribute *attr, const char *buf, size_t size)
{
	int ret;
	struct iio_dev *iio_dev = dev_get_drvdata(dev);
	struct st_lsm6dsr_sensor *sensor = iio_priv(iio_dev);

	sensor->anglvel_offset.x = 0;
	sensor->anglvel_offset.y = 0;
	sensor->anglvel_offset.z = 0;
	sensor->calibrated = 0;
	ret = st_lsm6dsr_write_cdata(sensor);
	if (ret < 0) {
		dev_err(sensor->hw->dev, "gyro calib clear fail\n");
		return ret;
	}

	iio_push_event(iio_dev, IIO_UNMOD_EVENT_CODE(IIO_ANGL_VEL,
		0, IIO_EV_TYPE_CALIB, IIO_EV_DIR_NONE), ktime_get_boottime_ns());
	dev_info(sensor->hw->dev, "gyro calib clear success\n");
	return size;
}

static ssize_t st_lsm6dsr_sysfs_in_imu_debug_store(struct device *dev,
	struct device_attribute *attr, const char *buf, size_t size)
{
	debug_on = 1;
	return size;
}

static IIO_DEV_ATTR_SAMP_FREQ_AVAIL(
	st_lsm6dsr_sysfs_sampling_frequency_avail);
static IIO_DEVICE_ATTR(in_accel_scale_available, 0444,
	st_lsm6dsr_sysfs_scale_avail, NULL, 0);
static IIO_DEVICE_ATTR(in_anglvel_scale_available, 0444,
	st_lsm6dsr_sysfs_scale_avail, NULL, 0);
static IIO_DEVICE_ATTR(in_temp_scale_available, 0444,
	st_lsm6dsr_sysfs_scale_avail, NULL, 0);
static IIO_DEVICE_ATTR(hwfifo_watermark_max, 0444,
	st_lsm6dsr_get_max_watermark, NULL, 0);
static IIO_DEVICE_ATTR(hwfifo_flush, 0200, NULL, st_lsm6dsr_flush_fifo, 0);
static IIO_DEVICE_ATTR(hwfifo_watermark, 0644, st_lsm6dsr_get_watermark,
	st_lsm6dsr_set_watermark, 0);
static IIO_DEVICE_ATTR(reset_counter, 0200, NULL,
	st_lsm6dsr_sysfs_reset_step_counter, 0);
static IIO_DEVICE_ATTR(in_accel_calibrate, 0200, NULL,
	st_lsm6dsr_sysfs_in_accel_calibrate_store, 0);
static IIO_DEVICE_ATTR(in_anglvel_calibrate, 0200, NULL,
	st_lsm6dsr_sysfs_in_anglvel_calibrate_store, 0);
static IIO_DEVICE_ATTR(in_accel_calibclear, 0200, NULL,
	st_lsm6dsr_sysfs_in_accel_calibclear_store, 0);
static IIO_DEVICE_ATTR(in_anglvel_calibclear, 0200, NULL,
	st_lsm6dsr_sysfs_in_anglvel_calibclear_store, 0);
static IIO_DEVICE_ATTR(in_imu_debug, 0200, NULL,
	st_lsm6dsr_sysfs_in_imu_debug_store, 0);

static struct attribute *st_lsm6dsr_acc_attributes[] = {
	&iio_dev_attr_sampling_frequency_available.dev_attr.attr,
	&iio_dev_attr_in_accel_scale_available.dev_attr.attr,
	&iio_dev_attr_hwfifo_watermark_max.dev_attr.attr,
	&iio_dev_attr_hwfifo_watermark.dev_attr.attr,
	&iio_dev_attr_hwfifo_flush.dev_attr.attr,
	&iio_dev_attr_in_accel_calibrate.dev_attr.attr,
	&iio_dev_attr_in_accel_calibclear.dev_attr.attr,
	&iio_dev_attr_in_imu_debug.dev_attr.attr,
	NULL,
};

static const struct attribute_group st_lsm6dsr_acc_attribute_group = {
	.attrs = st_lsm6dsr_acc_attributes,
};

static const struct iio_info st_lsm6dsr_acc_info = {
	.attrs = &st_lsm6dsr_acc_attribute_group,
	.read_raw = st_lsm6dsr_read_raw,
	.write_raw = st_lsm6dsr_write_raw,
#ifdef CONFIG_DEBUG_FS
	/* connect debug info to first device */
	.debugfs_reg_access = st_lsm6dsr_reg_access,
#endif /* CONFIG_DEBUG_FS */
};

static struct attribute *st_lsm6dsr_gyro_attributes[] = {
	&iio_dev_attr_sampling_frequency_available.dev_attr.attr,
	&iio_dev_attr_in_anglvel_scale_available.dev_attr.attr,
	&iio_dev_attr_hwfifo_watermark_max.dev_attr.attr,
	&iio_dev_attr_hwfifo_watermark.dev_attr.attr,
	&iio_dev_attr_hwfifo_flush.dev_attr.attr,
	&iio_dev_attr_in_anglvel_calibrate.dev_attr.attr,
	&iio_dev_attr_in_anglvel_calibclear.dev_attr.attr,
	NULL,
};

static const struct attribute_group st_lsm6dsr_gyro_attribute_group = {
	.attrs = st_lsm6dsr_gyro_attributes,
};

static const struct iio_info st_lsm6dsr_gyro_info = {
	.attrs = &st_lsm6dsr_gyro_attribute_group,
	.read_raw = st_lsm6dsr_read_raw,
	.write_raw = st_lsm6dsr_write_raw,
};

static struct attribute *st_lsm6dsr_temp_attributes[] = {
	&iio_dev_attr_sampling_frequency_available.dev_attr.attr,
	&iio_dev_attr_in_temp_scale_available.dev_attr.attr,
	&iio_dev_attr_hwfifo_watermark_max.dev_attr.attr,
	&iio_dev_attr_hwfifo_watermark.dev_attr.attr,
	&iio_dev_attr_hwfifo_flush.dev_attr.attr,
	NULL,
};

static const struct attribute_group st_lsm6dsr_temp_attribute_group = {
	.attrs = st_lsm6dsr_temp_attributes,
};

static const struct iio_info st_lsm6dsr_temp_info = {
	.attrs = &st_lsm6dsr_temp_attribute_group,
	.read_raw = st_lsm6dsr_read_raw,
	.write_raw = st_lsm6dsr_write_raw,
};

static struct attribute *st_lsm6dsr_step_counter_attributes[] = {
	&iio_dev_attr_hwfifo_watermark_max.dev_attr.attr,
	&iio_dev_attr_hwfifo_watermark.dev_attr.attr,
	&iio_dev_attr_reset_counter.dev_attr.attr,
	&iio_dev_attr_hwfifo_flush.dev_attr.attr,
	NULL,
};

static const struct attribute_group st_lsm6dsr_step_counter_attribute_group = {
	.attrs = st_lsm6dsr_step_counter_attributes,
};

static const struct iio_info st_lsm6dsr_step_counter_info = {
	.attrs = &st_lsm6dsr_step_counter_attribute_group,
};

static struct attribute *st_lsm6dsr_step_detector_attributes[] = {
	NULL,
};

static const struct attribute_group st_lsm6dsr_step_detector_attribute_group = {
	.attrs = st_lsm6dsr_step_detector_attributes,
};

static const struct iio_info st_lsm6dsr_step_detector_info = {
	.attrs = &st_lsm6dsr_step_detector_attribute_group,
	.read_event_config = st_lsm6dsr_read_event_config,
	.write_event_config = st_lsm6dsr_write_event_config,
};

static struct attribute *st_lsm6dsr_sign_motion_attributes[] = {
	NULL,
};

static const struct attribute_group st_lsm6dsr_sign_motion_attribute_group = {
	.attrs = st_lsm6dsr_sign_motion_attributes,
};

static const struct iio_info st_lsm6dsr_sign_motion_info = {
	.attrs = &st_lsm6dsr_sign_motion_attribute_group,
	.read_event_config = st_lsm6dsr_read_event_config,
	.write_event_config = st_lsm6dsr_write_event_config,
};

static struct attribute *st_lsm6dsr_tilt_attributes[] = {
	NULL,
};

static const struct attribute_group st_lsm6dsr_tilt_attribute_group = {
	.attrs = st_lsm6dsr_tilt_attributes,
};

static const struct iio_info st_lsm6dsr_tilt_info = {
	.attrs = &st_lsm6dsr_tilt_attribute_group,
	.read_event_config = st_lsm6dsr_read_event_config,
	.write_event_config = st_lsm6dsr_write_event_config,
};

static struct attribute *st_lsm6dsr_glance_attributes[] = {
	NULL,
};

static const struct attribute_group st_lsm6dsr_glance_attribute_group = {
	.attrs = st_lsm6dsr_glance_attributes,
};

static const struct iio_info st_lsm6dsr_glance_info = {
	.attrs = &st_lsm6dsr_glance_attribute_group,
	.read_event_config = st_lsm6dsr_read_event_config,
	.write_event_config = st_lsm6dsr_write_event_config,
};

static struct attribute *st_lsm6dsr_motion_attributes[] = {
	NULL,
};

static const struct attribute_group st_lsm6dsr_motion_attribute_group = {
	.attrs = st_lsm6dsr_motion_attributes,
};

static const struct iio_info st_lsm6dsr_motion_info = {
	.attrs = &st_lsm6dsr_motion_attribute_group,
	.read_event_config = st_lsm6dsr_read_event_config,
	.write_event_config = st_lsm6dsr_write_event_config,
};

static struct attribute *st_lsm6dsr_no_motion_attributes[] = {
	NULL,
};

static const struct attribute_group st_lsm6dsr_no_motion_attribute_group = {
	.attrs = st_lsm6dsr_no_motion_attributes,
};

static const struct iio_info st_lsm6dsr_no_motion_info = {
	.attrs = &st_lsm6dsr_no_motion_attribute_group,
	.read_event_config = st_lsm6dsr_read_event_config,
	.write_event_config = st_lsm6dsr_write_event_config,
};

static struct attribute *st_lsm6dsr_wakeup_attributes[] = {
	NULL,
};

static const struct attribute_group st_lsm6dsr_wakeup_attribute_group = {
	.attrs = st_lsm6dsr_wakeup_attributes,
};

static const struct iio_info st_lsm6dsr_wakeup_info = {
	.attrs = &st_lsm6dsr_wakeup_attribute_group,
	.read_event_config = st_lsm6dsr_read_event_config,
	.write_event_config = st_lsm6dsr_write_event_config,
};

static struct attribute *st_lsm6dsr_pickup_attributes[] = {
	NULL,
};

static const struct attribute_group st_lsm6dsr_pickup_attribute_group = {
	.attrs = st_lsm6dsr_pickup_attributes,
};

static const struct iio_info st_lsm6dsr_pickup_info = {
	.attrs = &st_lsm6dsr_pickup_attribute_group,
	.read_event_config = st_lsm6dsr_read_event_config,
	.write_event_config = st_lsm6dsr_write_event_config,
};

static struct attribute *st_lsm6dsr_orientation_attributes[] = {
	NULL,
};

static const struct attribute_group st_lsm6dsr_orientation_attribute_group = {
	.attrs = st_lsm6dsr_orientation_attributes,
};

static const struct iio_info st_lsm6dsr_orientation_info = {
	.attrs = &st_lsm6dsr_orientation_attribute_group,
};

static struct attribute *st_lsm6dsr_wrist_attributes[] = {
	NULL,
};

static const struct attribute_group st_lsm6dsr_wrist_attribute_group = {
	.attrs = st_lsm6dsr_wrist_attributes,
};

static const struct iio_info st_lsm6dsr_wrist_info = {
	.attrs = &st_lsm6dsr_wrist_attribute_group,
	.read_event_config = st_lsm6dsr_read_event_config,
	.write_event_config = st_lsm6dsr_write_event_config,
};

static const unsigned long st_lsm6dsr_available_scan_masks[] = { 0x7, 0x0 };
static const unsigned long st_lsm6dsr_sc_available_scan_masks[] = { 0x1, 0x0 };

static int st_lsm6dsr_of_get_pin(struct st_lsm6dsr_hw *hw, int *pin)
{
	struct device_node *np = hw->dev->of_node;

	if (!np)
		return -EINVAL;

	return of_property_read_u32(np, "st,int-pin", pin);
}

static int st_lsm6dsr_get_int_reg(struct st_lsm6dsr_hw *hw, u8 *drdy_reg,
				  u8 *ef_irq_reg)
{
	int err = 0, int_pin;

	if (st_lsm6dsr_of_get_pin(hw, &int_pin) < 0) {
		struct st_sensors_platform_data *pdata;
		struct device *dev = hw->dev;

		pdata = (struct st_sensors_platform_data *)dev->platform_data;
		int_pin = pdata ? pdata->drdy_int_pin : 1;
	}

	switch (int_pin) {
	case 1:
		hw->embfunc_pg0_irq_reg = ST_LSM6DSR_REG_MD1_CFG_ADDR;
		hw->embfunc_irq_reg = ST_LSM6DSR_REG_EMB_FUNC_INT1_ADDR;
		*ef_irq_reg = ST_LSM6DSR_REG_MD1_CFG_ADDR;
		*drdy_reg = ST_LSM6DSR_REG_INT1_CTRL_ADDR;
		break;
	case 2:
		hw->embfunc_pg0_irq_reg = ST_LSM6DSR_REG_MD2_CFG_ADDR;
		hw->embfunc_irq_reg = ST_LSM6DSR_REG_EMB_FUNC_INT2_ADDR;
		*ef_irq_reg = ST_LSM6DSR_REG_MD2_CFG_ADDR;
		*drdy_reg = ST_LSM6DSR_REG_INT2_CTRL_ADDR;
		break;
	default:
		dev_err(hw->dev, "unsupported interrupt pin\n");
		err = -EINVAL;
		break;
	}

	return err;
}

static int st_lsm6dsr_reset_device(struct st_lsm6dsr_hw *hw)
{
	int err;

	/* disable I3C */
	err = st_lsm6dsr_write_with_mask(hw, ST_LSM6DSR_REG_CTRL9_XL_ADDR,
					 ST_LSM6DSR_REG_I3C_DISABLE_MASK, 1);
	if (err < 0)
		return err;

	/* sw reset */
	err = st_lsm6dsr_write_with_mask(hw,
					 ST_LSM6DSR_REG_CTRL3_C_ADDR,
					 ST_LSM6DSR_REG_SW_RESET_MASK, 1);
	if (err < 0)
		return err;

	usleep_range(15, 20);

	/* boot */
	err = st_lsm6dsr_write_with_mask(hw,
					 ST_LSM6DSR_REG_CTRL3_C_ADDR,
					 ST_LSM6DSR_REG_BOOT_MASK, 1);
	/* init L_LACTIVE */
	err = st_lsm6dsr_write_with_mask(hw,
					 ST_LSM6DSR_REG_CTRL3_C_ADDR,
					 ST_LSM6DSR_REG_H_LACTIVE_MASK, 1);

	msleep(20);

	return err;
}

static int st_lsm6dsr_init_device(struct st_lsm6dsr_hw *hw)
{
	u8 drdy_reg, ef_irq_reg;
	int err;

	/* configure latch interrupts enabled */
	err = st_lsm6dsr_write_with_mask(hw,
					 ST_LSM6DSR_REG_TAP_CFG0_ADDR,
					 ST_LSM6DSR_REG_LIR_MASK, 1);
	if (err < 0)
		return err;

	/* enable Block Data Update */
	err = st_lsm6dsr_write_with_mask(hw,
					 ST_LSM6DSR_REG_CTRL3_C_ADDR,
					 ST_LSM6DSR_REG_BDU_MASK, 1);
	if (err < 0)
		return err;

	/* enable rounding for fast FIFO reading */
	err = st_lsm6dsr_write_with_mask(hw,
					 ST_LSM6DSR_REG_CTRL5_C_ADDR,
					 ST_LSM6DSR_REG_ROUNDING_MASK, 3);
	if (err < 0)
		return err;

	/* init timestamp engine */
	err = st_lsm6dsr_write_with_mask(hw,
					 ST_LSM6DSR_REG_CTRL10_C_ADDR,
					 ST_LSM6DSR_REG_TIMESTAMP_EN_MASK, 1);
	if (err < 0)
		return err;

	/* configure interrupt registers */
	err = st_lsm6dsr_get_int_reg(hw, &drdy_reg, &ef_irq_reg);
	if (err < 0)
		return err;

	/* Enable DRDY MASK for filters settling time */
	err = st_lsm6dsr_write_with_mask(hw, ST_LSM6DSR_REG_CTRL4_C_ADDR,
					 ST_LSM6DSR_REG_DRDY_MASK, 1);
	if (err < 0)
		return err;

	/* enable FIFO watermak interrupt */
	err = st_lsm6dsr_write_with_mask(hw, drdy_reg,
					 ST_LSM6DSR_REG_INT_FIFO_TH_MASK, 1);
	if (err < 0)
		return err;

	/* enable enbedded function interrupts */
	err = st_lsm6dsr_write_with_mask(hw, ef_irq_reg,
					 ST_LSM6DSR_REG_INT_EMB_FUNC_MASK, 1);
	if (err < 0)
		return err;

	/* init finite state machine */
	return st_lsm6dsr_fsm_init(hw);
}

/**
 * Allocate IIO device
 *
 * @param  hw: ST IMU MEMS hw instance.
 * @param  id: Sensor Identifier.
 * @retval  struct iio_dev *, NULL if ERROR
 */
static struct iio_dev *st_lsm6dsr_alloc_iiodev(struct st_lsm6dsr_hw *hw,
					       enum st_lsm6dsr_sensor_id id)
{
	struct st_lsm6dsr_sensor *sensor;
	struct iio_dev *iio_dev;

	iio_dev = devm_iio_device_alloc(hw->dev, sizeof(*sensor));
	if (!iio_dev)
		return NULL;

	iio_dev->modes = INDIO_DIRECT_MODE;
	iio_dev->dev.parent = hw->dev;

	sensor = iio_priv(iio_dev);
	sensor->id = id;
	sensor->hw = hw;
	sensor->watermark = 1;

	sensor->decimator = 0;
	sensor->dec_counter = 0;

	switch (id) {
	case ST_LSM6DSR_ID_ACC:
		iio_dev->channels = st_lsm6dsr_acc_channels;
		iio_dev->num_channels = ARRAY_SIZE(st_lsm6dsr_acc_channels);
		iio_dev->name = "lsm6dsr_accel";
		iio_dev->info = &st_lsm6dsr_acc_info;
		iio_dev->available_scan_masks = st_lsm6dsr_available_scan_masks;

		sensor->batch_reg.addr = ST_LSM6DSR_REG_FIFO_CTRL3_ADDR;
		sensor->batch_reg.mask = ST_LSM6DSR_REG_BDR_XL_MASK;
		sensor->max_watermark = ST_LSM6DSR_MAX_FIFO_DEPTH;
		sensor->odr = st_lsm6dsr_odr_table[id].odr_avl[1].hz;
		sensor->uodr = st_lsm6dsr_odr_table[id].odr_avl[1].uhz;
		st_lsm6dsr_set_full_scale(sensor,
				st_lsm6dsr_fs_table[id].fs_avl[1].gain);
		break;
	case ST_LSM6DSR_ID_GYRO:
		iio_dev->channels = st_lsm6dsr_gyro_channels;
		iio_dev->num_channels = ARRAY_SIZE(st_lsm6dsr_gyro_channels);
		iio_dev->name = "lsm6dsr_gyro";
		iio_dev->info = &st_lsm6dsr_gyro_info;
		iio_dev->available_scan_masks = st_lsm6dsr_available_scan_masks;

		sensor->batch_reg.addr = ST_LSM6DSR_REG_FIFO_CTRL3_ADDR;
		sensor->batch_reg.mask = ST_LSM6DSR_REG_BDR_GY_MASK;
		sensor->max_watermark = ST_LSM6DSR_MAX_FIFO_DEPTH;
		sensor->odr = st_lsm6dsr_odr_table[id].odr_avl[1].hz;
		sensor->uodr = st_lsm6dsr_odr_table[id].odr_avl[1].uhz;
		st_lsm6dsr_set_full_scale(sensor,
				st_lsm6dsr_fs_table[id].fs_avl[2].gain);
		break;
	case ST_LSM6DSR_ID_TEMP:
		iio_dev->channels = st_lsm6dsr_temp_channels;
		iio_dev->num_channels = ARRAY_SIZE(st_lsm6dsr_temp_channels);
		iio_dev->name = "lsm6dsr_temp";
		iio_dev->info = &st_lsm6dsr_temp_info;

		sensor->batch_reg.addr = ST_LSM6DSR_REG_FIFO_CTRL4_ADDR;
		sensor->batch_reg.mask = ST_LSM6DSR_REG_ODR_T_BATCH_MASK;
		sensor->max_watermark = ST_LSM6DSR_MAX_FIFO_DEPTH;
		sensor->odr = st_lsm6dsr_odr_table[id].odr_avl[1].hz;
		sensor->uodr = st_lsm6dsr_odr_table[id].odr_avl[1].uhz;
		sensor->gain = st_lsm6dsr_fs_table[id].fs_avl[0].gain;
		sensor->offset = ST_LSM6DSR_TEMP_OFFSET;
		break;
	case ST_LSM6DSR_ID_STEP_COUNTER:
		iio_dev->channels = st_lsm6dsr_step_counter_channels;
		iio_dev->num_channels =
			ARRAY_SIZE(st_lsm6dsr_step_counter_channels);
		iio_dev->name = "lsm6dsr_step_c";
		iio_dev->info = &st_lsm6dsr_step_counter_info;
		iio_dev->available_scan_masks =
					st_lsm6dsr_sc_available_scan_masks;

		sensor->max_watermark = 1;
		sensor->odr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].hz;
		sensor->uodr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].uhz;
		break;
	case ST_LSM6DSR_ID_STEP_DETECTOR:
		iio_dev->channels = st_lsm6dsr_step_detector_channels;
		iio_dev->num_channels =
			ARRAY_SIZE(st_lsm6dsr_step_detector_channels);
		iio_dev->name = "lsm6dsr_step_d";
		iio_dev->info = &st_lsm6dsr_step_detector_info;
		iio_dev->available_scan_masks =
					st_lsm6dsr_sc_available_scan_masks;

		sensor->odr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].hz;
		sensor->uodr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].uhz;
		break;
	case ST_LSM6DSR_ID_SIGN_MOTION:
		iio_dev->channels = st_lsm6dsr_sign_motion_channels;
		iio_dev->num_channels =
			ARRAY_SIZE(st_lsm6dsr_sign_motion_channels);
		iio_dev->name = "lsm6dsr_sign_motion";
		iio_dev->info = &st_lsm6dsr_sign_motion_info;
		iio_dev->available_scan_masks =
					st_lsm6dsr_sc_available_scan_masks;

		sensor->odr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].hz;
		sensor->uodr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].uhz;
		break;
	case ST_LSM6DSR_ID_TILT:
		iio_dev->channels = st_lsm6dsr_tilt_channels;
		iio_dev->num_channels = ARRAY_SIZE(st_lsm6dsr_tilt_channels);
		iio_dev->name = "lsm6dsr_tilt";
		iio_dev->info = &st_lsm6dsr_tilt_info;
		iio_dev->available_scan_masks =
					st_lsm6dsr_sc_available_scan_masks;

		sensor->odr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].hz;
		sensor->uodr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].uhz;
		break;
	case ST_LSM6DSR_ID_GLANCE:
		iio_dev->channels = st_lsm6dsr_glance_channels;
		iio_dev->num_channels = ARRAY_SIZE(st_lsm6dsr_glance_channels);
		iio_dev->name = "lsm6dsr_glance";
		iio_dev->info = &st_lsm6dsr_glance_info;
		iio_dev->available_scan_masks =
					st_lsm6dsr_sc_available_scan_masks;

		sensor->odr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].hz;
		sensor->uodr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].uhz;
		break;
	case ST_LSM6DSR_ID_MOTION:
		iio_dev->channels = st_lsm6dsr_motion_channels;
		iio_dev->num_channels = ARRAY_SIZE(st_lsm6dsr_motion_channels);
		iio_dev->name = "lsm6dsr_motion";
		iio_dev->info = &st_lsm6dsr_motion_info;
		iio_dev->available_scan_masks =
					st_lsm6dsr_sc_available_scan_masks;

		sensor->odr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].hz;
		sensor->uodr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].uhz;
		break;
	case ST_LSM6DSR_ID_NO_MOTION:
		iio_dev->channels = st_lsm6dsr_no_motion_channels;
		iio_dev->num_channels =
				ARRAY_SIZE(st_lsm6dsr_no_motion_channels);
		iio_dev->name = "lsm6dsr_no_motion";
		iio_dev->info = &st_lsm6dsr_no_motion_info;
		iio_dev->available_scan_masks =
					st_lsm6dsr_sc_available_scan_masks;

		sensor->odr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].hz;
		sensor->uodr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].uhz;
		break;
	case ST_LSM6DSR_ID_WAKEUP:
		iio_dev->channels = st_lsm6dsr_wakeup_channels;
		iio_dev->num_channels = ARRAY_SIZE(st_lsm6dsr_wakeup_channels);
		iio_dev->name = "lsm6dsr_wk";
		iio_dev->info = &st_lsm6dsr_wakeup_info;
		iio_dev->available_scan_masks =
					st_lsm6dsr_sc_available_scan_masks;

		sensor->odr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].hz;
		sensor->uodr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].uhz;
		break;
	case ST_LSM6DSR_ID_PICKUP:
		iio_dev->channels = st_lsm6dsr_pickup_channels;
		iio_dev->num_channels = ARRAY_SIZE(st_lsm6dsr_pickup_channels);
		iio_dev->name = "lsm6dsr_pickup";
		iio_dev->info = &st_lsm6dsr_pickup_info;
		iio_dev->available_scan_masks =
					st_lsm6dsr_sc_available_scan_masks;

		sensor->odr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].hz;
		sensor->uodr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].uhz;
		break;
	case ST_LSM6DSR_ID_ORIENTATION:
		iio_dev->channels = st_lsm6dsr_orientation_channels;
		iio_dev->num_channels =
				ARRAY_SIZE(st_lsm6dsr_orientation_channels);
		iio_dev->name = "lsm6dsr_dev_orientation";
		iio_dev->info = &st_lsm6dsr_orientation_info;
		iio_dev->available_scan_masks =
					st_lsm6dsr_sc_available_scan_masks;

		sensor->odr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].hz;
		sensor->uodr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].uhz;
		break;
	case ST_LSM6DSR_ID_WRIST_TILT:
		iio_dev->channels = st_lsm6dsr_wrist_channels;
		iio_dev->num_channels = ARRAY_SIZE(st_lsm6dsr_wrist_channels);
		iio_dev->name = "lsm6dsr_wrist";
		iio_dev->info = &st_lsm6dsr_wrist_info;
		iio_dev->available_scan_masks =
					st_lsm6dsr_sc_available_scan_masks;

		sensor->odr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].hz;
		sensor->uodr =
			st_lsm6dsr_odr_table[ST_LSM6DSR_ID_ACC].odr_avl[2].uhz;
		break;
	default:
		return NULL;
	}

	return iio_dev;
}

#ifdef ST_LSM6DSR_INPUT_TS
static inline s64 st_lsm6dsr_get_time_ns(void)
{
	struct timespec ts;

	get_monotonic_boottime(&ts);
	return timespec_to_ns(&ts);
}
#endif

static int st_lsm6dsr_input_init(struct st_lsm6dsr_hw *hw)
{
	struct input_dev *dev = NULL;
	int err = 0;

	// acc
	dev = input_allocate_device();
	if (!dev) {
		dev_err(hw->dev, "can't allocate device!\n");
		return -ENOMEM;
	}
	dev->name = "st_lsm6dsr_acc";
	dev->id.bustype = BUS_I2C;
	input_set_capability(dev, EV_ABS, ABS_X);
	input_set_capability(dev, EV_ABS, ABS_Y);
	input_set_capability(dev, EV_ABS, ABS_Z);
#ifdef ST_LSM6DSR_INPUT_TS
	input_set_capability(dev, EV_ABS, MSC_TIMESTAMP);
#endif
	input_set_capability(dev, EV_ABS, ABS_THROTTLE);
	input_set_abs_params(dev, ABS_X, (-32*1000), (32*1000), 0, 0);
	input_set_abs_params(dev, ABS_Y, (-32*1000), (32*1000), 0, 0);
	input_set_abs_params(dev, ABS_Z, (-32*1000), (32*1000), 0, 0);
	input_set_abs_params(dev, ABS_THROTTLE, 0, 1, 0, 0);
	err = input_register_device(dev);
	if (err < 0) {
		dev_err(hw->dev, "can't register device!\n");
		input_free_device(dev);
		return err;
	}
	acc_input = dev;

	// gyro
	dev = input_allocate_device();
	if (!dev) {
		dev_err(hw->dev, "can't allocate device!\n");
		return -ENOMEM;
	}
	dev->name = "st_lsm6dsr_gyro";
	dev->id.bustype = BUS_I2C;
	input_set_capability(dev, EV_ABS, ABS_RX);
	input_set_capability(dev, EV_ABS, ABS_RY);
	input_set_capability(dev, EV_ABS, ABS_RZ);
#ifdef ST_LSM6DSR_INPUT_TS
	input_set_capability(dev, EV_ABS, MSC_TIMESTAMP);
#endif
	input_set_capability(dev, EV_ABS, ABS_THROTTLE);
	input_set_abs_params(dev, ABS_RX, (-32*1000), (32*1000), 0, 0);
	input_set_abs_params(dev, ABS_RY, (-32*1000), (32*1000), 0, 0);
	input_set_abs_params(dev, ABS_RZ, (-32*1000), (32*1000), 0, 0);
	input_set_abs_params(dev, ABS_THROTTLE, 0, 1, 0, 0);
	err = input_register_device(dev);
	if (err < 0) {
		dev_err(hw->dev, "can't register device!\n");
		input_free_device(dev);
		return err;
	}
	gyro_input = dev;

	return 0;
}

static void st_lsm6dsr_resume_work(struct work_struct *work)
{
#ifdef ST_LSM6DSR_PM_IMPLEMENTED
	struct st_lsm6dsr_hw *hw = container_of(work, struct st_lsm6dsr_hw,
						wakeup_work);
	struct st_lsm6dsr_sensor *sensor;
	int i, err = 0;

	dev_info(hw->dev, "Resuming device\n");

#ifdef CONFIG_IIO_ST_LSM6DSR_MAY_WAKEUP
	if (device_may_wakeup(dev))
		disable_irq_wake(hw->irq);
#endif

#ifdef ST_LSM6DSR_PM_REGULATOR_CTL
	err = st_lsm6dsr_reset_device(hw);
	if (err < 0)
		return;

	err = st_lsm6dsr_init_device(hw);
	if (err < 0)
		return;

	err = st_lsm6dsr_fifo_init(hw);
	if (err < 0)
		return;

	err = st_lsm6dsr_irq_setup(hw);
	if (err < 0)
		return;
#else
	err = st_lsm6dsr_restore_regs(hw);
	if (err < 0)
		return;
#endif

	for (i = 0; i < ST_LSM6DSR_ID_MAX; i++) {
		if (!hw->iio_devs[i])
			continue;

		sensor = iio_priv(hw->iio_devs[i]);

		err = st_lsm6dsr_set_full_scale(sensor, sensor->gain);
		if (err < 0)
			return;

		err = st_lsm6dsr_update_watermark(sensor, sensor->watermark);
		if (err < 0)
			return;

		if (sensor->id == ST_LSM6DSR_ID_GYRO ||
		    sensor->id == ST_LSM6DSR_ID_ACC) {
			err = st_lsm6dsr_set_odr(sensor, sensor->odr,
						 sensor->uodr);
			if (err < 0)
				return;

			err = st_lsm6dsr_update_batching(hw->iio_devs[i], 1);
			if (err < 0)
				return;
		}

		if (!iio_buffer_enabled(hw->iio_devs[i]))
			continue;

		// power on suspened sensors
		if (sensor->id == ST_LSM6DSR_ID_ORIENTATION)
			err = st_lsm6dsr_embfunc_sensor_set_enable(sensor, true);
		else
			err = st_lsm6dsr_update_fifo(hw->iio_devs[i], true);
		if (err < 0)
			return;
	}

	st_lsm6dsr_reset_hwts(hw);
#endif
}

static void data_work_func(struct work_struct *work)
{
	int err;
	unsigned char data[12];
	int temp_out[3];
	int acc_out[3];
	int gyro_out[3];
#ifdef ST_LSM6DSR_INPUT_TS
	s64 ts;
#endif
	static unsigned int read_cnt = 1;

	if (lsm6dsr_enable == 1) {
		err = hw_input->tf->read(hw_input->dev,
					 ST_LSM6DSR_REG_OUTX_L_G_ADDR,
					 sizeof(data), data);
#ifdef ST_LSM6DSR_INPUT_TS
		ts = st_lsm6dsr_get_time_ns();
#endif

/* remap acce axis */
		temp_out[0] = (short)((data[1]<<8) | (data[0]));
		temp_out[1] = (short)((data[3]<<8) | (data[2]));
		temp_out[2] = (short)((data[5]<<8) | (data[4]));

		if (hw_input->position == IMU_P_D_0) {
			memcpy(gyro_out, temp_out, sizeof(gyro_out));
		} else if (hw_input->position == IMU_P_D_90) {
			gyro_out[0] = temp_out[1];
			gyro_out[1] = 0 - temp_out[0];
			gyro_out[2] = temp_out[2];
		} else {
		}
/* remap gyro axis */
		temp_out[0] = (short)((data[7]<<8) | (data[6]));
		temp_out[1] = (short)((data[9]<<8) | (data[8]));
		temp_out[2] = (short)((data[11]<<8) | (data[10]));

		if (hw_input->position == IMU_P_D_0) {
			memcpy(acc_out, temp_out, sizeof(acc_out));
		} else if (hw_input->position == IMU_P_D_90) {
			acc_out[0] = temp_out[1];
			acc_out[1] = 0 - temp_out[0];
			acc_out[2] = temp_out[2];
		} else {
		}

		input_report_abs(acc_input, ABS_X, acc_out[0]);
		input_report_abs(acc_input, ABS_Y, acc_out[1]);
		input_report_abs(acc_input, ABS_Z, acc_out[2]);
#ifdef ST_LSM6DSR_INPUT_TS
		input_report_abs(acc_input, MSC_TIMESTAMP, ts);
#endif
		input_report_abs(acc_input, ABS_THROTTLE, 1); // acc
		input_sync(acc_input);

		input_report_abs(gyro_input, ABS_RX, gyro_out[0]);
		input_report_abs(gyro_input, ABS_RY, gyro_out[1]);
		input_report_abs(gyro_input, ABS_RZ, gyro_out[2]);
#ifdef ST_LSM6DSR_INPUT_TS
		input_report_abs(gyro_input, MSC_TIMESTAMP, ts);
#endif
		input_report_abs(gyro_input, ABS_THROTTLE, 2); // gyro
		input_sync(gyro_input);

		read_cnt++;
		if ((read_cnt % 6000 == 0) || (debug_on != 0)) {
			dev_info(hw_input->dev,
				"cnt=%d, raw=%d,%d,%d,%d,%d,%d\n", read_cnt,
				acc_out[0], acc_out[1], acc_out[2],
				gyro_out[0], gyro_out[1], gyro_out[2]);
		}
	}
	schedule_delayed_work(&data_work, 10); // ms
}

static ssize_t imuenable_store(struct device *dev,
			       struct device_attribute *attr, const char *buf,
			       size_t count)
{
	int i, err = 0;
	uint32_t databuf[1] = { 0 };

	err = kstrtou32(buf, 16, &databuf[0]);
	if (!err) {
		if (databuf[0] == 0) {
			lsm6dsr_enable = 0;
			for (i = 0; i < 2; i++) {
				// power off enabled sensors
				if (i == 1)
					st_lsm6dsr_set_odr(sensor[i], 26, 0);
				else
					st_lsm6dsr_sensor_set_enable(sensor[i], false);
			}
		} else if (databuf[0] == 1) {
			lsm6dsr_enable = 1;
			for (i = 0; i < 2; i++) {
				// power off enabled sensors
				st_lsm6dsr_sensor_set_enable(sensor[i], true);
			}
		}
	}

	return count;
}

static ssize_t imuenable_show(struct device *dev,
			      struct device_attribute *attr, char *buf)
{
	int err;
	unsigned char data[1];

	err = hw_input->tf->read(hw_input->dev, 0x10, sizeof(data), data);

	err = hw_input->tf->read(hw_input->dev, 0x11, sizeof(data), data);

	err = hw_input->tf->read(hw_input->dev, 0x12, sizeof(data), data);

	err = hw_input->tf->read(hw_input->dev, 0x13, sizeof(data), data);

	err = hw_input->tf->read(hw_input->dev, 0x15, sizeof(data), data);

	err = hw_input->tf->read(hw_input->dev, 0x17, sizeof(data), data);

	return 0;
}

static DEVICE_ATTR_RW(imuenable);

static struct attribute *lsm6dsr_attributes[] = {
	&dev_attr_imuenable.attr,
	NULL
};

static struct attribute_group lsm6dsr_attribute_group = {
	.attrs = lsm6dsr_attributes
};

static int lsm6dsr_parse_dt(struct device *dev, struct st_lsm6dsr_hw *hw)
{
	int position = 0;
	struct device_node *np = dev->of_node;

	hw->position = 0;
	if (np != NULL) {
		if (of_property_read_s32(np, "position", &position) == 0) {
			hw->position = position;
		} else {
			goto LSM6DSR_PARSE_DT_ERR;
		}
	} else {
		goto LSM6DSR_PARSE_DT_ERR;
	}
	dev_info(hw->dev, "imu position sets %d\n", hw->position);
	return 0;

LSM6DSR_PARSE_DT_ERR:
	dev_err(hw->dev, "imu position sets default %d\n", hw->position);
	return -ENODEV;
}

/**
 * Probe device function
 * Implements [MODULE] feature for Power Management
 *
 * @param  dev: Device pointer.
 * @param  irq: I2C/SPI client irq.
 * @param  tf_ops: Bus Transfer Function pointer.
 * @retval  struct iio_dev *, NULL if ERROR
 */
int st_lsm6dsr_probe(struct device *dev, int irq,
		     const struct st_lsm6dsr_transfer_function *tf_ops)
{
	struct st_lsm6dsr_hw *hw;
	int i, err;

	hw = devm_kzalloc(dev, sizeof(*hw), GFP_KERNEL);
	if (!hw)
		return -ENOMEM;

	dev_set_drvdata(dev, (void *)hw);

	mutex_init(&hw->lock);
	mutex_init(&hw->fifo_lock);
	mutex_init(&hw->page_lock);

	hw->dev = dev;
	hw->irq = irq;
	hw->tf = tf_ops;

	lsm6dsr_parse_dt(dev, hw);

	 /* attribute */
	err = sysfs_create_group(&hw->dev->kobj, &lsm6dsr_attribute_group);
	if (err < 0)
		return err;

	err = st_lsm6dsr_check_whoami(hw);
	if (err < 0)
		return err;

	err = st_lsm6dsr_get_odr_calibration(hw);
	if (err < 0)
		return err;

	err = st_lsm6dsr_reset_device(hw);
	if (err < 0)
		return err;

	err = st_lsm6dsr_init_device(hw);
	if (err < 0)
		return err;

	for (i = 0; i < ARRAY_SIZE(st_lsm6dsr_main_sensor_list); i++) {
		enum st_lsm6dsr_sensor_id id = st_lsm6dsr_main_sensor_list[i];

		hw->iio_devs[id] = st_lsm6dsr_alloc_iiodev(hw, id);
		if (!hw->iio_devs[id])
			return -ENOMEM;
	}

	err = st_lsm6dsr_shub_probe(hw);
	if (err < 0)
		return err;

	if (hw->irq > 0) {
		err = st_lsm6dsr_buffers_setup(hw);
		if (err < 0)
			return err;
	}

	for (i = 0; i < ST_LSM6DSR_ID_MAX; i++) {
		if (!hw->iio_devs[i])
			continue;

		sensor[i] = iio_priv(hw->iio_devs[i]);

		err = devm_iio_device_register(hw->dev, hw->iio_devs[i]);
		if (err)
			return err;
	}

#if defined(CONFIG_PM) && defined(CONFIG_IIO_ST_LSM6DSR_MAY_WAKEUP)
	err = device_init_wakeup(dev, 1);
	if (err)
		return err;
#endif /* CONFIG_PM && CONFIG_IIO_ST_LSM6DSR_MAY_WAKEUP */

	err = st_lsm6dsr_input_init(hw);
	if (err < 0)
		return err;

	INIT_WORK(&hw->wakeup_work, st_lsm6dsr_resume_work);
	INIT_DELAYED_WORK(&data_work, data_work_func);
	schedule_delayed_work(&data_work, 10);

	hw_input = hw;

	return 0;
}
EXPORT_SYMBOL(st_lsm6dsr_probe);


int st_lsm6dsr_remove(struct device *dev)
{
	struct st_lsm6dsr_hw *hw = dev_get_drvdata(dev);

	sysfs_remove_group(&hw->dev->kobj, &lsm6dsr_attribute_group);

	return st_lsm6dsr_deallocate_buffers(hw);
}
EXPORT_SYMBOL(st_lsm6dsr_remove);

static int __maybe_unused st_lsm6dsr_bk_regs(struct st_lsm6dsr_hw *hw)
{
	int i, err = 0;
	u8 data, addr;

	mutex_lock(&hw->page_lock);
	for (i = 0; i < ST_LSM6DSR_SUSPEND_RESUME_REGS; i++) {
		addr = st_lsm6dsr_suspend_resume[i].addr;
		err = hw->tf->read(hw->dev, addr, sizeof(data), &data);
		if (err < 0) {
			dev_err(hw->dev, "failed to read whoami register\n");
			goto out_lock;
		}

		st_lsm6dsr_suspend_resume[i].val = data;
	}

out_lock:
	mutex_unlock(&hw->page_lock);

	return err;
}

static int __maybe_unused st_lsm6dsr_restore_regs(struct st_lsm6dsr_hw *hw)
{
	int i, err = 0;
	u8 data, addr;

	mutex_lock(&hw->page_lock);
	for (i = 0; i < ST_LSM6DSR_SUSPEND_RESUME_REGS; i++) {
		addr = st_lsm6dsr_suspend_resume[i].addr;
		err = hw->tf->read(hw->dev, addr, sizeof(data), &data);
		if (err < 0) {
			dev_err(hw->dev, "failed to read %02x reg\n", addr);
			goto out_lock;
		}

		data &= ~st_lsm6dsr_suspend_resume[i].mask;
		data |= (st_lsm6dsr_suspend_resume[i].val &
			 st_lsm6dsr_suspend_resume[i].mask);

		err = hw->tf->write(hw->dev, addr, sizeof(data), &data);
		if (err < 0) {
			dev_err(hw->dev, "failed to write %02x reg\n", addr);
			goto out_lock;
		}
	}

out_lock:
	mutex_unlock(&hw->page_lock);

	return err;
}

/**
 * Power Management suspend callback [MODULE]
 * Implements [MODULE] feature for Power Management
 *
 * @param  dev: Device pointer.
 * @retval  0 is OK, negative value if ERROR
 */
static int __maybe_unused st_lsm6dsr_suspend(struct device *dev)
{
#ifdef ST_LSM6DSR_PM_IMPLEMENTED
	struct st_lsm6dsr_hw *hw = dev_get_drvdata(dev);
	struct st_lsm6dsr_sensor *sensor;
	int i, err = 0;

	dev_info(dev, "Suspending device\n");

	for (i = 0; i < ST_LSM6DSR_ID_MAX; i++) {
		if (!hw->iio_devs[i])
			continue;

		sensor = iio_priv(hw->iio_devs[i]);

		if (!iio_buffer_enabled(hw->iio_devs[i]))
			continue;

		// power off enabled sensors
		if (sensor->id == ST_LSM6DSR_ID_ORIENTATION)
			err = st_lsm6dsr_embfunc_sensor_set_enable(sensor, false);
		else
			err = st_lsm6dsr_update_fifo(hw->iio_devs[i], false);
		if (err < 0)
			goto out;
	}

#ifndef ST_LSM6DSR_PM_REGULATOR_CTL
	err = st_lsm6dsr_bk_regs(hw);
#endif

#ifdef CONFIG_IIO_ST_LSM6DSR_MAY_WAKEUP
	if (device_may_wakeup(dev))
		enable_irq_wake(hw->irq);
#endif

out:
	return err < 0 ? err : 0;
#endif

	return 0;
}

/**
 * Power Management resume callback [MODULE]
 * Implements [MODULE] feature for Power Management
 *
 * @param  dev: Device pointer.
 * @retval  0 is OK, negative value if ERROR
 */
static int __maybe_unused st_lsm6dsr_resume(struct device *dev)
{
	struct st_lsm6dsr_hw *hw = dev_get_drvdata(dev);

	schedule_work(&hw->wakeup_work);

	return 0;
}

const struct dev_pm_ops st_lsm6dsr_pm_ops = {
	SET_SYSTEM_SLEEP_PM_OPS(st_lsm6dsr_suspend, st_lsm6dsr_resume)
};
EXPORT_SYMBOL(st_lsm6dsr_pm_ops);

MODULE_AUTHOR("Lorenzo Bianconi <lorenzo.bianconi@st.com>");
MODULE_DESCRIPTION("STMicroelectronics st_lsm6dsr driver");
MODULE_LICENSE("GPL");
