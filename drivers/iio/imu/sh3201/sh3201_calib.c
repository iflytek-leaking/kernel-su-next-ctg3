// SPDX-License-Identifier: GPL-2.0
/*
 * SH3201 - QST IMU, (accel, gyro calibration)
 *
 * Copyright (c) 2024 Rockchip Electronics Co. Ltd.
 * Author: Jason Zhang <jason.zhang@rock-chips.com>
 * Copyright (C) 2024-2025 Anhui Yunshu Zhihui Technology Co., Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * SH3201 calibration for accel and gyro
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
#include "sh3201.h"
#include "../imu_calibdata_file.h"

#define SH3201_ACCE_CALIB_RANGE 731 //35mg~3.5m/s2
#define SH3201_GYRO_CALIB_RANGE 1440//87dps

static void sh3201_sensor_offset_set(struct sh3201_sensor *sensor, int s, int x, int y, int z)
{
	if (sensor == NULL) {
		return;
	}
	sensor->calibrated = s;
	sensor->offset.x = x;
	sensor->offset.y = y;
	sensor->offset.z = z;
}

int sh3201_read_cdata(struct sh3201_sensor *sensor)
{
	struct sensor_calibration_data cdata = { 0 };
	int ret, x, y, z, s;

	/* high priority to read data from vendor_storage */
	ret = sensor_calibration_data_read(&cdata);
	if (ret < 0) {
		dev_err(sensor->data->dev, "vendor storage read err\n");
		return ret;
	}

	switch (sensor->id) {
	case SH3201_ACC:
		s = cdata.is_accel_calibrated;
		x = cdata.accel_offset[0];
		y = cdata.accel_offset[1];
		z = cdata.accel_offset[2];
		if (imu_calibdata_is_in_range(x, y, z, SH3201_ACCE_CALIB_RANGE) == 0) {
			sh3201_sensor_offset_set(sensor, s, x, y, z);
			dev_info(sensor->data->dev, "vendor get acdata ok: %d,%d,%d\n", x, y, z);

		} else {
			ret = imu_read_calibration_file(&x, &y, &z, IMU_TYPE_ACCE);
			if (ret == 0 && imu_calibdata_is_in_range(x, y, z, SH3201_ACCE_CALIB_RANGE) == 0) {
				sh3201_sensor_offset_set(sensor, 1, x, y, z);
				dev_info(sensor->data->dev, "file get acdata ok: %d,%d,%d\n", x, y, z);
			} else {
				sh3201_sensor_offset_set(sensor, 0, 0, 0, 0);
				dev_err(sensor->data->dev, "file get acdata err[%d]: %d,%d,%d\n", ret, x, y, z);
			}
		}
		break;
	case SH3201_GYRO:
		s = cdata.is_gyro_calibrated;
		x = cdata.gyro_offset[0];
		y = cdata.gyro_offset[1];
		z = cdata.gyro_offset[2];
		if (imu_calibdata_is_in_range(x, y, z, SH3201_GYRO_CALIB_RANGE) == 0) {
			sh3201_sensor_offset_set(sensor, s, x, y, z);
			dev_info(sensor->data->dev, "vendor get ycdata ok: %d,%d,%d\n", x, y, z);

		} else {
			ret = imu_read_calibration_file(&x, &y, &z, IMU_TYPE_GYRO);
			if (ret == 0 && imu_calibdata_is_in_range(x, y, z, SH3201_GYRO_CALIB_RANGE) == 0) {
				sh3201_sensor_offset_set(sensor, 1, x, y, z);
				dev_info(sensor->data->dev, "file get ycdata ok: %d,%d,%d\n", x, y, z);
			} else {
				sh3201_sensor_offset_set(sensor, 0, 0, 0, 0);
				dev_err(sensor->data->dev, "file get ycdata err[%d]: %d,%d,%d\n", ret, x, y, z);
			}
		}
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

int sh3201_write_cdata(struct sh3201_sensor *sensor)
{
	int ret, ret2, x, y, z;
	struct sensor_calibration_data cdata;

	sensor_calibration_data_read(&cdata);

	switch (sensor->id) {
	case SH3201_ACC:
		cdata.is_accel_calibrated = sensor->calibrated;
		cdata.accel_offset[0] = x = sensor->offset.x;
		cdata.accel_offset[1] = y = sensor->offset.y;
		cdata.accel_offset[2] = z = sensor->offset.z;
		break;
	case SH3201_GYRO:
		cdata.is_gyro_calibrated = sensor->calibrated;
		cdata.gyro_offset[0] = x = sensor->offset.x;
		cdata.gyro_offset[1] = y = sensor->offset.y;
		cdata.gyro_offset[2] = z = sensor->offset.z;
		break;
	default:
		return -EINVAL;
	}

	ret = sensor_calibration_data_write(&cdata);

	if (ret == 0) {
		switch (sensor->id) {
		case SH3201_ACC:
			ret2 = imu_write_calibration_file(x, y, z, IMU_TYPE_ACCE);
			dev_info(sensor->data->dev, "acdata write file, ret=%d\n", ret2);
			break;
		case SH3201_GYRO:
			ret2 = imu_write_calibration_file(x, y, z, IMU_TYPE_GYRO);
			dev_info(sensor->data->dev, "ycdata write file, ret=%d\n", ret2);
			break;
		default:
		return -EINVAL;
		}
	}
	return ret;
}
