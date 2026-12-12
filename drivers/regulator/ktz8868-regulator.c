// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2024 Rockchip Electronics Co. Ltd.
 * Copyright (C) 2024-2026 Anhui Yunshu Zhihui Technology Co., Ltd.
 *
 * Author: Guochun Huang <hero.huang@rock-chips.com>
 */

#include <linux/delay.h>
#include <linux/err.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/regmap.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/machine.h>

#define DEVICE_ID			0x00
#define BACKLIGHT_ENABLE		0x01
#define BL_CFG1				0x02
#define BL_CFG2				0x03
#define BL_BRT_LSB			0x04
#define BL_BRT_MSB			0x05
#define BL_EN				0x08
#define LCD_BIAS_CFG1			0x09
#define LCD_BIAS_CFG2			0x0a
#define LCD_BIAS_CFG3			0x0b
#define LCD_BOOST_CFG			0x0c
#define OUT_CFG_VPOS			0x0d
#define OUT_CFG_VNEG			0x0e
#define FLAG				0x0f
#define BL_OPTION1			0x10
#define BL_OPTION2			0x11
#define PWM2DIG_LSBS			0x12
#define PWM2DIG_MSBS			0x13
#define TURN_ON_OFF_RAMP		0x14
#define PWM_UP_DOWN_RAMP_AND_IFS	0x15

#define KTZ8868_VOUT_MASK		0x3f
#define KTZ8868_VOUT_N_VOLTAGE		46
#define KTZ8868_VOUT_VMIN		4000000
#define KTZ8868_VOUT_STEP		50000

#define KTZ8868_REGULATOR_ID_VPOS       0
#define KTZ8868_REGULATOR_ID_VNEG       1
#define KTZ8868_MAX_REGULATORS          2

struct ktz8868_reg_pdata {
	struct gpio_desc *en_gpiod;
	int ena_gpio_state;
};

struct ktz8868_regulator {
	struct device *dev;
	struct gpio_desc *hw_en_gpio;
	struct regulator *supply;
	struct ktz8868_reg_pdata reg_pdata[KTZ8868_MAX_REGULATORS];
};

static const struct reg_sequence ktz8868_en_default_reg[] = {
	{ LCD_BOOST_CFG,		0x32 },
	{ OUT_CFG_VPOS,			0x28 },
	{ OUT_CFG_VNEG,			0x28 },
	{ LCD_BIAS_CFG1,		0x99 },
	{ BL_CFG1,			0xbb },
	{ BL_CFG2,			0x8d },
	{ BL_EN,			0x3f },
	{ BL_OPTION2,			0x77 },
	{ PWM_UP_DOWN_RAMP_AND_IFS,	0x58 },
	{ BACKLIGHT_ENABLE,		0x01 },
};

#ifdef CONFIG_LCM_NT36532E_SU30PRO
struct regulator *g_ktz8868_supply = NULL;
#endif

static int ktz8868_regulator_enable(struct regulator_dev *rdev)
{
	struct ktz8868_regulator *ktz8868 = rdev_get_drvdata(rdev);
	int id = rdev_get_id(rdev);
	struct ktz8868_reg_pdata *rpdata = &ktz8868->reg_pdata[id];
	int ret;
	u32 is_enabled;

	regmap_read(rdev->regmap, BACKLIGHT_ENABLE, &is_enabled);
	if (!(is_enabled & BACKLIGHT_ENABLE)) {
		ret = regmap_multi_reg_write(rdev->regmap, ktz8868_en_default_reg,
				       ARRAY_SIZE(ktz8868_en_default_reg));
		if (ret)
			dev_err(ktz8868->dev, "regmap multi reg write failed\n");

		//msleep(10);
	}

	if (!IS_ERR(rpdata->en_gpiod)) {
		gpiod_set_value_cansleep(rpdata->en_gpiod, 1);
		rpdata->ena_gpio_state = 1;
	}

	return 0;
}

static int ktz8868_regulator_disable(struct regulator_dev *rdev)
{
	struct ktz8868_regulator *ktz8868 = rdev_get_drvdata(rdev);
	int id = rdev_get_id(rdev);
	struct ktz8868_reg_pdata *rpdata = &ktz8868->reg_pdata[id];
	u32 is_enabled;

	regmap_read(rdev->regmap, BACKLIGHT_ENABLE, &is_enabled);
	if (is_enabled & BACKLIGHT_ENABLE)
	       regmap_write(rdev->regmap, BACKLIGHT_ENABLE, 0);	

	if (!IS_ERR(rpdata->en_gpiod)) {
		gpiod_set_value_cansleep(rpdata->en_gpiod, 0);
		rpdata->ena_gpio_state = 0;
	}

	return 0;
}

static int ktz8868_regulator_is_enabled(struct regulator_dev *rdev)
{
	struct ktz8868_regulator *ktz8868 = rdev_get_drvdata(rdev);
	int id = rdev_get_id(rdev);
	struct ktz8868_reg_pdata *rpdata = &ktz8868->reg_pdata[id];

	if (!IS_ERR(rpdata->en_gpiod))
		return rpdata->ena_gpio_state;

	return 0;
}

static const struct regulator_ops ktz8868_regulator_ops = {
	.enable = ktz8868_regulator_enable,
	.disable = ktz8868_regulator_disable,
	.is_enabled = ktz8868_regulator_is_enabled,
	.list_voltage = regulator_list_voltage_linear,
	.map_voltage = regulator_map_voltage_linear,
	.get_voltage_sel = regulator_get_voltage_sel_regmap,
	.set_voltage_sel = regulator_set_voltage_sel_regmap,
	.set_active_discharge = regulator_set_active_discharge_regmap,
};

static int ktz8868_of_parse_cb(struct device_node *np,
				const struct regulator_desc *desc,
				struct regulator_config *config)
{
	struct ktz8868_regulator *ktz8868 = config->driver_data;
	struct ktz8868_reg_pdata *rpdata = &ktz8868->reg_pdata[desc->id];
	int ret;

	rpdata->en_gpiod = devm_fwnode_get_index_gpiod_from_child(ktz8868->dev,
					"enable", 0, &np->fwnode,
					GPIOD_OUT_HIGH, "enable");
	if (IS_ERR_OR_NULL(rpdata->en_gpiod)) {
		ret = PTR_ERR(rpdata->en_gpiod);

		/* Ignore the error other than probe defer */
		if (ret == -EPROBE_DEFER)
			return ret;
		return 0;
	}

	return 0;
}

#define KTZ8868_REGULATOR_DESC(_id, _name)		\
	[KTZ8868_REGULATOR_ID_##_id] = {		\
		.name = "KTZ8868-"#_name,		\
		.supply_name = "vin",			\
		.id = KTZ8868_REGULATOR_ID_##_id,	\
		.of_match = of_match_ptr(#_name),	\
		.of_parse_cb	= ktz8868_of_parse_cb,	\
		.ops = &ktz8868_regulator_ops,		\
		.n_voltages = KTZ8868_VOUT_N_VOLTAGE,	\
		.min_uV = KTZ8868_VOUT_VMIN,		\
		.uV_step = KTZ8868_VOUT_STEP,		\
		.enable_time = 1000,			\
		.vsel_mask = KTZ8868_VOUT_MASK,	\
		.vsel_reg = OUT_CFG_##_id,		\
		.type = REGULATOR_VOLTAGE,		\
		.owner = THIS_MODULE,			\
	}

static const struct regulator_desc ktz8868_regs_desc[KTZ8868_MAX_REGULATORS] = {
	KTZ8868_REGULATOR_DESC(VPOS, outp),
	KTZ8868_REGULATOR_DESC(VNEG, outn),
};

static const struct regmap_config ktz8868_regmap_config = {
	.reg_bits	= 8,
	.val_bits	= 8,
	.max_register	= PWM_UP_DOWN_RAMP_AND_IFS,
	.cache_type	= REGCACHE_NONE,
};

#ifdef CONFIG_LCM_NT36532E_SU30PRO
bool __maybe_unused shutdown_ktz8868(void)
{
	if(!g_ktz8868_supply) return false;
	regulator_force_disable(g_ktz8868_supply);
	return true;
}
EXPORT_SYMBOL(shutdown_ktz8868);
#endif

static int ktz8868_probe(struct i2c_client *client,
			 const struct i2c_device_id *client_id)
{
	struct device *dev = &client->dev;
	struct ktz8868_regulator *ktz8868;
	struct regulator_dev *rdev;
	struct regmap *rmap;
	struct regulator_config config = { };
	int id;
	int ret;

	ktz8868 = devm_kzalloc(dev, sizeof(*ktz8868), GFP_KERNEL);
	if (!ktz8868)
		return -ENOMEM;

	rmap = devm_regmap_init_i2c(client, &ktz8868_regmap_config);
	if (IS_ERR(rmap)) {
		ret = PTR_ERR(rmap);
		dev_err(dev, "regmap init failed: %d\n", ret);
		return ret;
	}

	ktz8868->supply = devm_regulator_get(dev, "power");
	if (IS_ERR(ktz8868->supply)) {
		ret = PTR_ERR(ktz8868->supply);
		dev_err(dev, "failed to get power regulator: %d\n", ret);
		return ret;
	}

	regulator_is_enabled(ktz8868->supply);

#ifdef CONFIG_LCM_NT36532E_SU30PRO
	g_ktz8868_supply = ktz8868->supply;
#endif

	i2c_set_clientdata(client, ktz8868);
	ktz8868->dev = dev;

	for (id = 0; id < KTZ8868_MAX_REGULATORS; ++id) {
		config.regmap = rmap;
		config.dev = dev;
		config.driver_data = ktz8868;

		rdev = devm_regulator_register(dev, &ktz8868_regs_desc[id],
					       &config);
		if (IS_ERR(rdev)) {
			ret = PTR_ERR(rdev);
			dev_err(dev, "regulator %s register failed: %d\n",
				ktz8868_regs_desc[id].name, ret);
			return ret;
		}
	}

	return 0;
}

static const struct i2c_device_id ktz8868_id[] = {
	{.name = "ktz8868",},
	{},
};
MODULE_DEVICE_TABLE(i2c, ktz8868_id);

static struct i2c_driver ktz8868_i2c_driver = {
	.driver = {
		.name = "ktz8868",
	},
	.probe = ktz8868_probe,
	.id_table = ktz8868_id,
};

module_i2c_driver(ktz8868_i2c_driver);

MODULE_DESCRIPTION("ktz8868 regulator driver");
MODULE_AUTHOR("Guochun Huang <hero.huang@rockchips.com>");
MODULE_LICENSE("GPL v2");
