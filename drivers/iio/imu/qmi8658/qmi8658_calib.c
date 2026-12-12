// SPDX-License-Identifier: GPL-2.0
/*
 * QMI8658 - QST IMU, (accel, gyro calibration)
 *
 * Copyright (c) 2023 Rockchip Electronics Co. Ltd.
 * Author: Jason Zhang <jason.zhang@rock-chips.com>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * QMI8658 calibration for accel and gyro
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
#include "qmi8658.h"

int qmi8658_read_cdata(struct qmi8658_sensor *sensor)
{
	struct sensor_calibration_data cdata;
	int ret;

	ret = sensor_calibration_data_read(&cdata);
	if (ret < 0)
		return ret;

	switch (sensor->id) {
	case QMI8658_ACC:
		sensor->calibrated = cdata.is_accel_calibrated;
		sensor->offset.x = cdata.accel_offset[0];
		sensor->offset.y = cdata.accel_offset[1];
		sensor->offset.z = cdata.accel_offset[2];
		break;
	case QMI8658_GYRO:
		sensor->calibrated = cdata.is_gyro_calibrated;
		sensor->offset.x = cdata.gyro_offset[0];
		sensor->offset.y = cdata.gyro_offset[1];
		sensor->offset.z = cdata.gyro_offset[2];
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

int qmi8658_write_cdata(struct qmi8658_sensor *sensor)
{
	struct sensor_calibration_data cdata;

	sensor_calibration_data_read(&cdata);

	switch (sensor->id) {
	case QMI8658_ACC:
		cdata.is_accel_calibrated = sensor->calibrated;
		cdata.accel_offset[0] = sensor->offset.x;
		cdata.accel_offset[1] = sensor->offset.y;
		cdata.accel_offset[2] = sensor->offset.z;
		break;
	case QMI8658_GYRO:
		cdata.is_gyro_calibrated = sensor->calibrated;
		cdata.gyro_offset[0] = sensor->offset.x;
		cdata.gyro_offset[1] = sensor->offset.y;
		cdata.gyro_offset[2] = sensor->offset.z;
		break;
	default:
		return -EINVAL;
	}

	return sensor_calibration_data_write(&cdata);
}
