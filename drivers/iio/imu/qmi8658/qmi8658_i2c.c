// SPDX-License-Identifier: GPL-2.0
/*
 * QMI8658 - QST IMU, I2C bits
 *
 * Copyright (c) 2023 Rockchip Electronics Co. Ltd.
 * Author: Jason Zhang <jason.zhang@rock-chips.com>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * 7-bit I2C slave address is:
 *      - 0x6b if SDO is pulled to GND
 *      - 0x6a if SDO is pulled to VDDIO
 */

#include <linux/module.h>
#include <linux/init.h>
#include <linux/i2c.h>
#include <linux/regmap.h>
#include <linux/delay.h>
#include <linux/acpi.h>
#include <linux/iio/iio.h>
#include <linux/iio/buffer.h>
#include <linux/iio/trigger.h>
#include <linux/iio/trigger_consumer.h>
#include <linux/iio/triggered_buffer.h>
#include <linux/iio/sysfs.h>
#include <linux/pm_runtime.h>
#include "qmi8658.h"

static bool qmi8658_writeable_reg(struct device *dev, unsigned int reg)
{
	switch (reg) {
	case QMI8658_REG_CTRL1:
	case QMI8658_REG_CTRL2:
	case QMI8658_REG_CTRL3:
	case QMI8658_REG_CTRL7:
	case QMI8658_REG_CTRL8:
	case QMI8658_REG_CTRL9:
	case QMI8658_REG_FIFO_WM:
	case QMI8658_REG_FIFO_CTRL:
	case QMI8658_REG_RESET:
		return true;
	default:
		return false;
	};
}

static bool qmi8658_volatile_reg(struct device *dev, unsigned int reg)
{
	switch (reg) {
	case QMI8658_REG_WHO_AM_I:
	case QMI8658_REG_CTRL2:
	case QMI8658_REG_CTRL3:
	case QMI8658_REG_CTRL7:
	case QMI8658_REG_CTRL8:
	case QMI8658_REG_CTRL9:
	case QMI8658_REG_FIFO_CTRL:
	case QMI8658_REG_FIFO_COUNT:
	case QMI8658_REG_FIFO_STATUS:
	case QMI8658_REG_FIFO_DATA:
	case QMI8658_REG_STATUSINT:
	case QMI8658_REG_STATUS1:
	case QMI8658_REG_ACC_XOUT_LSB ... QMI8658_REG_GYR_ZOUT_MSB:
		return true;
	default:
		return false;
	}
}

const struct regmap_config qmi8658_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = QMI8658_REG_RESET,
	.cache_type = REGCACHE_RBTREE,
	.writeable_reg = qmi8658_writeable_reg,
	.volatile_reg = qmi8658_volatile_reg,
};

static int qmi8658_i2c_probe(struct i2c_client *client,
			     const struct i2c_device_id *id)
{
	struct regmap *regmap;

	regmap = devm_regmap_init_i2c(client, &qmi8658_regmap_config);
	if (IS_ERR(regmap)) {
		dev_err(&client->dev, "Failed to register i2c regmap: %pe\n",
			regmap);
		return PTR_ERR(regmap);
	}

	return qmi8658_core_probe(&client->dev, regmap, client->irq, false);
}

static int qmi8658_suspend(struct device *dev)
{
	struct qmi8658_data *data = dev_get_drvdata(dev);

	if (data->irq > 0)
		disable_irq(data->irq);

	return 0;
}

static int qmi8658_resume(struct device *dev)
{
	struct qmi8658_data *data = dev_get_drvdata(dev);
	int ret;

	ret = qmi8658_chip_init(data, false);
	if (ret < 0)
		return ret;

	ret = qmi8658_fifo_pre_setup(data, data->odr);
	if (ret < 0)
		return ret;

	ret = qmi8658_fifo_post_setup(data);

	if (data->irq > 0)
		enable_irq(data->irq);

	return ret;
}

static const struct dev_pm_ops qmi8658_pm_ops = {
	.suspend = qmi8658_suspend,
	.resume  = qmi8658_resume,
};

static const struct i2c_device_id qmi8658_i2c_id[] = {
	{"qmi8658", 0},
	{}
};
MODULE_DEVICE_TABLE(i2c, qmi8658_i2c_id);

static const struct acpi_device_id qmi8658_acpi_match[] = {
	{"QMI8658", 0},
	{ },
};
MODULE_DEVICE_TABLE(acpi, qmi8658_acpi_match);

#ifdef CONFIG_OF
static const struct of_device_id qmi8658_of_match[] = {
	{ .compatible = "qst,qmi8658" },
	{ },
};
MODULE_DEVICE_TABLE(of, qmi8658_of_match);
#endif

static struct i2c_driver qmi8658_i2c_driver = {
	.driver = {
		.name = "qmi8658_i2c",
		.pm = &qmi8658_pm_ops,
		.acpi_match_table = ACPI_PTR(qmi8658_acpi_match),
		.of_match_table = of_match_ptr(qmi8658_of_match),
	},
	.probe = qmi8658_i2c_probe,
	.id_table = qmi8658_i2c_id,
};

module_i2c_driver(qmi8658_i2c_driver);

MODULE_AUTHOR("Jason Zhang <jason.zhang@rock-chips.com");
MODULE_DESCRIPTION("QST QMI8658 I2C driver");
MODULE_LICENSE("GPL v2");
