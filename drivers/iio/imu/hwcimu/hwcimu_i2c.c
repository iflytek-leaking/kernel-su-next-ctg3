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

#include "../imu.h"
#include "hwcimu_core.h"

static bool hwcimu_writeable_reg(struct device *dev, unsigned int reg);
static bool hwcimu_volatile_reg(struct device *dev, unsigned int reg);

const struct regmap_config hwcimu_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = 0xff,
	.cache_type = REGCACHE_RBTREE,
	.writeable_reg = hwcimu_writeable_reg,
	.volatile_reg = hwcimu_volatile_reg,
};

static bool hwcimu_writeable_reg(struct device *dev, unsigned int reg)
{
	return true;
}

static bool hwcimu_volatile_reg(struct device *dev, unsigned int reg)
{
	return true;
}

static int hwcimu_i2c_probe(struct i2c_client *client, const struct i2c_device_id *id)
{
	struct regmap *regmap;

	regmap = devm_regmap_init_i2c(client, &hwcimu_regmap_config);
	if (IS_ERR(regmap)) {
		dev_err(&client->dev, "Failed to register i2c regmap: %p\n", regmap);
		return PTR_ERR(regmap);
	}
	return hwcimu_core_probe(&client->dev, regmap, client->irq, false);
}

static int hwcimu_suspend(struct device *dev)
{
	int ret;
	struct imu_ctrb *ctrb = dev_get_drvdata(dev);

	dev_info(dev, "hwc suspend\n");
	return 0;
}

static int hwcimu_resume(struct device *dev)
{
	int ret;
	struct imu_ctrb *ctrb = dev_get_drvdata(dev);

	ret = hwcimu_chip_init(ctrb, false);
	dev_info(dev, "hwc resume:%d\n", ret);
	return ret;
}

static const struct dev_pm_ops hwcimu_pm_ops = {
	.suspend = hwcimu_suspend,
	.resume  = hwcimu_resume,
};

#ifdef CONFIG_OF
static const struct of_device_id hwcimu_of_match[] = {
	{ .compatible = "ifk,hwcimu"},
	{ },
};
MODULE_DEVICE_TABLE(of, hwcimu_of_match);
#endif

static struct i2c_driver hwcimu_i2c_driver = {
	.driver = {
		.owner = THIS_MODULE,
		.name = "hwcimu_i2c",
		.pm = &hwcimu_pm_ops,
		.of_match_table = of_match_ptr(hwcimu_of_match),
	},
	.probe = hwcimu_i2c_probe,
};

static int32_t __init hwcimu_driver_init(void)
{
	return i2c_add_driver(&hwcimu_i2c_driver);
}

static void __exit hwcimu_driver_exit(void)
{
	i2c_del_driver(&hwcimu_i2c_driver);
}

late_initcall(hwcimu_driver_init);
module_exit(hwcimu_driver_exit);

MODULE_AUTHOR("Wang Wenying");
MODULE_DESCRIPTION("HWC IMU I2C driver");
MODULE_LICENSE("GPL v2");
