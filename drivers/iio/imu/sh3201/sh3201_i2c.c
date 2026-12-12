// SPDX-License-Identifier: GPL-2.0
/*
 * SH3201 - Senodia IMU, I2C bits
 *
 * Copyright (c) 2024 Rockchip Electronics Co. Ltd.
 * Author: Jason Zhang <jason.zhang@rock-chips.com>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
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
#include "sh3201.h"

static bool sh3201_writeable_reg(struct device *dev, unsigned int reg)
{
	return true;
}

static bool sh3201_volatile_reg(struct device *dev, unsigned int reg)
{
	return true;
}

const struct regmap_config sh3201_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = 0xff,
	.cache_type = REGCACHE_RBTREE,
	.writeable_reg = sh3201_writeable_reg,
	.volatile_reg = sh3201_volatile_reg,
};

static int sh3201_i2c_probe(struct i2c_client *client,
			    const struct i2c_device_id *id)
{
	struct regmap *regmap;

	regmap = devm_regmap_init_i2c(client, &sh3201_regmap_config);
	if (IS_ERR(regmap)) {
		dev_err(&client->dev, "Failed to register i2c regmap: %p\n",
			regmap);
		return PTR_ERR(regmap);
	}

	return sh3201_core_probe(&client->dev, regmap, client->irq, false);
}

static int sh3201_suspend(struct device *dev)
{
	int ret;
	struct sh3201_data *data = dev_get_drvdata(dev);

	dev_info(dev, "sh3201 suspend\n");
	return 0;
}

static int sh3201_resume(struct device *dev)
{
	int ret;
	struct sh3201_data *data = dev_get_drvdata(dev);

	ret = sh3201_chip_init(data, false);
	if (!ret) {
		sh3201_irq_regs_cfg(data, IRQ_TYPE_EDGE_FALLING);
	}
	dev_info(dev, "sh3201 resume\n");
	return ret;
}

static const struct dev_pm_ops sh3201_pm_ops = {
	.suspend = sh3201_suspend,
	.resume  = sh3201_resume,
};

static const struct i2c_device_id sh3201_i2c_id[] = {
	{"sh3201", 0},
	{ }
};
MODULE_DEVICE_TABLE(i2c, sh3201_i2c_id);

static const struct acpi_device_id sh3201_acpi_match[] = {
	{"SH3201", 0},
	{ },
};
MODULE_DEVICE_TABLE(acpi, sh3201_acpi_match);

#ifdef CONFIG_OF
static const struct of_device_id sh3201_of_match[] = {
	{ .compatible = "senodia,sh3201" },
	{ },
};
MODULE_DEVICE_TABLE(of, sh3201_of_match);
#endif

static struct i2c_driver sh3201_i2c_driver = {
	.driver = {
		.owner = THIS_MODULE,
		.name = "sh3201_i2c",
		.pm = &sh3201_pm_ops,
		.acpi_match_table = ACPI_PTR(sh3201_acpi_match),
		.of_match_table = of_match_ptr(sh3201_of_match),
	},
	.probe = sh3201_i2c_probe,
	.id_table = sh3201_i2c_id,
};

static int32_t __init sh3201_driver_init(void)
{
	return i2c_add_driver(&sh3201_i2c_driver);
}

static void __exit sh3201_driver_exit(void)
{
	i2c_del_driver(&sh3201_i2c_driver);
}

late_initcall(sh3201_driver_init);
//module_init(sh3201_driver_init);
module_exit(sh3201_driver_exit);
//module_i2c_driver(sh3201_i2c_driver);

MODULE_AUTHOR("Jason Zhang <jason.zhang@rock-chips.com");
MODULE_DESCRIPTION("Senodia SH3201 I2C driver");
MODULE_LICENSE("GPL v2");
