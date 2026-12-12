// SPDX-License-Identifier: GPL-2.0
/*
 * lsm6 - QST IMU, (accel, gyro calibration)
 *
 * Copyright (c) 2024 Rockchip Electronics Co. Ltd.
 * Author: Jason Zhang <jason.zhang@rock-chips.com>
 * Copyright (C) 2025 Anhui Yunshu Zhihui Technology Co., Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * lsm6 calibration for accel and gyro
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
#include <linux/pm_runtime.h>
#include <linux/sensor-dev.h>
#include "imu_calibdata_file.h"

#define ACCE_CALIB_RANGE 731 //35mg~3.5m/s2
#define GYRO_CALIB_RANGE 1440//87dps

enum imu_calibdata_type {
	IMU_CALIBDATA_TYPE_ACCE = 0,
	IMU_CALIBDATA_TYPE_GYRO = 1,
};

static int imu_calibdata_read(struct device *dev, int type, int *calibrated, int *x, int *y, int *z)
{
	int ret, xt, yt, zt, st;
	struct sensor_calibration_data cdata = { 0 };

	if (dev == NULL || calibrated == NULL || x == NULL || y == NULL || z == NULL)
		return -1;

	/* high priority to read data from vendor_storage */
	ret = sensor_calibration_data_read(&cdata);
	if (ret < 0) {
		dev_err(dev, "vendor storage read err\n");
		return ret;
	}

	switch (type) {
	case IMU_CALIBDATA_TYPE_ACCE:
		st = cdata.is_accel_calibrated;
		xt = cdata.accel_offset[0];
		yt = cdata.accel_offset[1];
		zt = cdata.accel_offset[2];
		if (imu_calibdata_is_in_range(xt, yt, zt, ACCE_CALIB_RANGE) == 0) {
			dev_info(dev, "vendor get acdata ok: %d,%d,%d\n", xt, yt, zt);
			goto IMU_CALIBDATA_READ_SET;
		} else {
			ret = imu_read_calibration_file(&xt, &yt, &zt, IMU_TYPE_ACCE);
			if (ret == 0 && imu_calibdata_is_in_range(xt, yt, zt, ACCE_CALIB_RANGE) == 0) {
				dev_info(dev, "file get acdata ok: %d,%d,%d\n", xt, yt, zt);
				goto IMU_CALIBDATA_READ_SET;
			} else {
				dev_err(dev, "file get acdata err[%d]: %d,%d,%d\n", ret, xt, yt, zt);
				goto IMU_CALIBDATA_READ_SET_DEFAULT;
			}
		}
		break;
	case IMU_CALIBDATA_TYPE_GYRO:
		st = cdata.is_gyro_calibrated;
		xt = cdata.gyro_offset[0];
		yt = cdata.gyro_offset[1];
		zt = cdata.gyro_offset[2];
		if (imu_calibdata_is_in_range(xt, yt, zt, GYRO_CALIB_RANGE) == 0) {
			dev_info(dev, "vendor get ycdata ok: %d,%d,%d\n", xt, yt, zt);
			goto IMU_CALIBDATA_READ_SET;
		} else {
			ret = imu_read_calibration_file(&xt, &yt, &zt, IMU_TYPE_GYRO);
			if (ret == 0 && imu_calibdata_is_in_range(xt, yt, zt, GYRO_CALIB_RANGE) == 0) {
				dev_info(dev, "file get ycdata ok: %d,%d,%d\n", xt, yt, zt);
				goto IMU_CALIBDATA_READ_SET;
			} else {
				dev_err(dev, "file get ycdata err[%d]: %d,%d,%d\n", ret, xt, yt, zt);
				goto IMU_CALIBDATA_READ_SET_DEFAULT;
			}
		}
		break;
	default:
		return -EINVAL;
	}

IMU_CALIBDATA_READ_SET:
	(*calibrated) = st;
	(*x) = xt;
	(*y) = yt;
	(*z) = zt;
	return 0;

IMU_CALIBDATA_READ_SET_DEFAULT:
	(*calibrated) = 0;
	(*x) = 0;
	(*y) = 0;
	(*z) = 0;
	return -1;
}

static int imu_calibdata_write(struct device *dev, int type, int calibrated, int x, int y, int z)
{
	int ret, ret2;
	struct sensor_calibration_data cdata = { 0 };

	sensor_calibration_data_read(&cdata);

	switch (type) {
	case IMU_CALIBDATA_TYPE_ACCE:
		cdata.is_accel_calibrated = calibrated;
		cdata.accel_offset[0] = x;
		cdata.accel_offset[1] = y;
		cdata.accel_offset[2] = z;
		break;
	case IMU_CALIBDATA_TYPE_GYRO:
		cdata.is_gyro_calibrated = calibrated;
		cdata.gyro_offset[0] = x;
		cdata.gyro_offset[1] = y;
		cdata.gyro_offset[2] = z;
		break;
	default:
		return -EINVAL;
	}

	ret = sensor_calibration_data_write(&cdata);

	if (ret == 0) {
		switch (type) {
		case 0:
			ret2 = imu_write_calibration_file(x, y, z, IMU_TYPE_ACCE);
			dev_info(dev, "acdata write file, ret=%d\n", ret2);
			break;
		case 1:
			ret2 = imu_write_calibration_file(x, y, z, IMU_TYPE_GYRO);
			dev_info(dev, "ycdata write file, ret=%d\n", ret2);
			break;
		default:
		return -EINVAL;
		}
	}
	return ret;
}

int imu_acce_calibdata_read(struct device *dev, int *calibrated, int *x, int *y, int *z)
{
	return imu_calibdata_read(dev, IMU_CALIBDATA_TYPE_ACCE, calibrated, x, y, z);
}

int imu_gyro_calibdata_read(struct device *dev, int *calibrated, int *x, int *y, int *z)
{
	return imu_calibdata_read(dev, IMU_CALIBDATA_TYPE_GYRO, calibrated, x, y, z);
}

int imu_acce_calibdata_write(struct device *dev, int calibrated, int x, int y, int z)
{
	return imu_calibdata_write(dev, IMU_CALIBDATA_TYPE_ACCE, calibrated, x, y, z);
}

int imu_gyro_calibdata_write(struct device *dev, int calibrated, int x, int y, int z)
{
	return imu_calibdata_write(dev, IMU_CALIBDATA_TYPE_GYRO, calibrated, x, y, z);
}
