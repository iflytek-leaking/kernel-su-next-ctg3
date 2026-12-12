// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Driver for aw9110 I2C GPIO expanders
 *
 * Copyright (c) 2021 Rockchip Electronics Co. Ltd.
 */
#include <linux/gpio/driver.h>
#include <linux/i2c.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/irqdomain.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/of_gpio.h>
#include <linux/delay.h>

/*register list old*/
#define P0_INPUT		0x00
#define P1_INPUT		0x01
#define P0_OUTPUT		0x02
#define P1_OUTPUT		0x03

#define P0_DIR			0x06
#define P1_DIR			0x07
#define P0_MAK			0x12
#define P1_MAK			0x13
#define P0_DOMD			0x16
#define P1_DOMD			0x17

#define RESET			0x70

#define AW95016_ID 0x80

static const struct i2c_device_id aw95xxx_id[] = {
	{ "aw95016", 16 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, aw9110_id);

#ifdef CONFIG_OF
static const struct of_device_id aw95xxx_of_table[] = {
	{ .compatible = "awinic,aw95016" },
	{ }
};
MODULE_DEVICE_TABLE(of, aw95xxx_of_table);
#endif

struct gpio_stat {
	u32		out_value;		/* software latch output value */
	u32		direct;		/* gpio direct, 0 for input; 1 for output*/
	u32		input_value;		/* current input value */
	u32		irq_enabled;	/* enabled irqs */
};

struct aw95xxx {
	struct gpio_chip	chip;
	struct irq_chip		irqchip;
	struct i2c_client	*client;
	struct mutex		lock;		/* protect 'out' */

	struct gpio_stat	stat;
	struct device		*dev;
	int			rst_gpio;	/* reset ctrl */
};

/*********************************************************
 *
 * awxxxx i2c write/read byte
 *
 ********************************************************/
static s32 aw95xxx_i2c_write_le16(struct i2c_client *client, u8 reg, u16 data)
{
	int ret = 0;

	ret = i2c_smbus_write_word_data(client, reg, data);

	if (ret < 0) {
		pr_err("aw95xxx i2c write word [reg:0x%x,data:0x%x] failed[ret = %d]!\n", reg, data, ret);
		return ret;
	}

	return 0;
}

static s32 aw95xxx_i2c_read_le16(struct i2c_client *client, u8 reg)
{
	int ret = 0;

	ret = i2c_smbus_read_word_data(client, reg);

	if (ret < 0) {
		pr_err("aw95xxx i2c read word [reg:0x%x] failed[ret = %d]!\n", reg, ret);
		return ret;
	}

	return 0;
}

static int aw95xxx_get_value(struct gpio_chip *chip, unsigned int offset)
{
	struct aw95xxx	*gpio = gpiochip_get_data(chip);
	int value = 0;

	mutex_lock(&gpio->lock);
	value = aw95xxx_i2c_read_le16(gpio->client, P0_INPUT);
	mutex_unlock(&gpio->lock);

	if (value < 0) {
		dev_err(gpio->dev, "aw95xxx_get_value failed!\n");
	} else {
		value = (value & (1 << offset)) ? 1 : 0;
	}

	return value;
}

static void aw95xxx_set_value(struct gpio_chip *chip, unsigned int offset, int value)
{
	struct aw95xxx *gpio = gpiochip_get_data(chip);
	u16 bit = 1 << offset;
	s32 ret;

	mutex_lock(&gpio->lock);

	if (value)
		gpio->stat.out_value |= bit;
	else
		gpio->stat.out_value &= ~bit;

	ret = aw95xxx_i2c_write_le16(gpio->client, P0_OUTPUT, gpio->stat.out_value);

	if (ret < 0)
		dev_err(gpio->dev, "aw95xxx_set_value failed!\n");
	else
		dev_dbg(gpio->dev, "aw95xxx_set_value offset:%d value %d success!\n", offset, value);
	mutex_unlock(&gpio->lock);
}

static int aw95xxx_get_direction(struct gpio_chip *chip, unsigned int offset)
{
	struct aw95xxx	*gpio = gpiochip_get_data(chip);
	u16 reg_val;

	reg_val = gpio->stat.direct;

	dev_info(gpio->dev, "direct get: %04X, pin:%d\n", reg_val, offset);

	if (reg_val & (1 << offset))
		return GPIO_LINE_DIRECTION_OUT;

	return GPIO_LINE_DIRECTION_IN;
}


static int aw95xxx_direction_input(struct gpio_chip *chip, unsigned int offset)
{
	struct aw95xxx	*gpio = gpiochip_get_data(chip);
	int ret = 0;

	mutex_lock(&gpio->lock);

	/* set direct */
	gpio->stat.direct &= ~(1 << offset);

	ret = aw95xxx_i2c_write_le16(gpio->client, P0_DIR, gpio->stat.direct);

	mutex_unlock(&gpio->lock);

	if (ret < 0)
		dev_err(gpio->dev, "aw95xxx_direction_input failed!\n");
	else
		dev_info(gpio->dev, "aw95xxx_direction_input success, direct now: 0x%x, pin:%d\n", gpio->stat.direct, offset);

	return ret;
}

static int aw95xxx_direction_output(struct gpio_chip *chip, unsigned int offset, int value)
{
	struct aw95xxx	*gpio = gpiochip_get_data(chip);
	int ret = 0;

	mutex_lock(&gpio->lock);

	/* set direct */
	gpio->stat.direct |= (1 << offset);

	ret = aw95xxx_i2c_write_le16(gpio->client, P0_DIR, gpio->stat.direct);

	mutex_unlock(&gpio->lock);

	/* set level */
	aw95xxx_set_value(chip, offset, value);
	if (ret < 0)
		dev_err(gpio->dev, "aw95xxx_direction_output failed!\n");
	else
		dev_info(gpio->dev, "aw95xxx_direction_output success, direct now: 0x%x, pin:%d, val 0x%x\n",
				gpio->stat.direct, offset, gpio->stat.out_value);

	return 0;
}

/* Must be read single-byte */
static void aw95xxx_clear_interrupt(struct aw95xxx *gpio)
{
	int value = 0;

	mutex_lock(&gpio->lock);
	value = i2c_smbus_read_byte_data(gpio->client, P0_INPUT);
	dev_dbg(gpio->dev, "clear interrupt: P0_INPUT value 0x%x\n", value);

	value = i2c_smbus_read_byte_data(gpio->client, P1_INPUT);
	dev_dbg(gpio->dev, "clear interrupt: P1_INPUT value 0x%x\n", value);
	mutex_unlock(&gpio->lock);
}

/*
 * NOP functions
 */
static void aw95xxx_noop(struct irq_data *data) { }

static int aw95xxx_irq_set_wake(struct irq_data *data, unsigned int on)
{
	struct aw95xxx *gpio = irq_data_get_irq_chip_data(data);

	return irq_set_irq_wake(gpio->client->irq, on);
}

static void aw95xxx_irq_enable(struct irq_data *data)
{
	struct aw95xxx *gpio = irq_data_get_irq_chip_data(data);

	gpio->stat.irq_enabled |= (1 << data->hwirq);
}

static void aw95xxx_irq_disable(struct irq_data *data)
{
	struct aw95xxx *gpio = irq_data_get_irq_chip_data(data);

	gpio->stat.irq_enabled &= ~(1 << data->hwirq);
}

static void aw95xxx_irq_bus_lock(struct irq_data *data)
{
	struct aw95xxx *gpio = irq_data_get_irq_chip_data(data);

	mutex_lock(&gpio->lock);
}

static void aw95xxx_irq_bus_sync_unlock(struct irq_data *data)
{
	struct aw95xxx *gpio = irq_data_get_irq_chip_data(data);

	mutex_unlock(&gpio->lock);
}

static irqreturn_t aw95xxx_irq(int irq, void *data)
{
	struct aw95xxx  *gpio = data;
	unsigned long change, i, status = 0;

	s32 value = 0;
	int nirq;

	mutex_lock(&gpio->lock);
	value = aw95xxx_i2c_read_le16(gpio->client, P0_INPUT);
	if (value < 0) {
		dev_err(gpio->dev, "%s: read P0_INPUT failed!\n", __func__);
		value = 0;
		mutex_unlock(&gpio->lock);
		return IRQ_HANDLED;
	}

	/*
	 * call the interrupt handler iff gpio is used as
	 * interrupt source, just to avoid bad irqs
	 */
	change = (gpio->stat.input_value ^ value) & gpio->stat.irq_enabled;
	gpio->stat.input_value = value;
	mutex_unlock(&gpio->lock);

	for_each_set_bit(i, &change, gpio->chip.ngpio) {
		nirq = irq_find_mapping(gpio->chip.irq.domain, i);
		if (nirq) {
			dev_dbg(gpio->dev, "status:%04lx,change:%04lx,index:%ld,nirq:%d\n",
					status, change, i, nirq);
			handle_nested_irq(nirq);
		}
	}

	return IRQ_HANDLED;
}

static int aw95xxx_reset(struct aw95xxx *gpio)
{
	int ret = 0;

	ret = gpio_direction_output(gpio->rst_gpio, 1);
	if (ret) {
		gpio_free(gpio->rst_gpio);
		dev_err(gpio->dev, "%s: unable to set direction of gpio\n", __func__);
		return ret;
	}
	gpio_set_value(gpio->rst_gpio, 1);
	usleep_range(1000, 2000);
	gpio_set_value(gpio->rst_gpio, 0);
	usleep_range(1000, 2000);
	gpio_set_value(gpio->rst_gpio, 1);
	usleep_range(6000, 6500);
	return ret;
}

/*********************************************************
 *
 * aw95xxx check chipid
 *
 ********************************************************/
static int aw95xxx_read_chipid(struct aw95xxx *gpio)
{
	s32 val;
	unsigned char cnt;

	for (cnt = 5; cnt > 0; cnt--) {
		val = i2c_smbus_read_byte_data(gpio->client, RESET);
		dev_err(gpio->dev, "%s: val = %d\n", __func__, val);

		if (val == AW95016_ID)
			return 0;
		msleep(5);
	}
	return -EINVAL;
}

static int aw95xxx_parse_dt(struct aw95xxx *gpio, struct i2c_client *client)
{
	struct device_node *np = client->dev.of_node;
	int ret = 0;

	gpio->rst_gpio = of_get_named_gpio(np, "reset-gpio", 0);

	if ((!gpio_is_valid(gpio->rst_gpio))) {
		dev_err(gpio->dev, "%s: dts don't provide reset-gpio\n", __func__);
		return -EINVAL;
	}

	ret = gpio_request(gpio->rst_gpio, "aw95xxx-reset");
	if (ret) {
		dev_err(gpio->dev, "%s: unable to request gpio [%d]\n", __func__,
			gpio->rst_gpio);
		return ret;
	}

	return 0;
}

static void aw95xxx_chip_setup(struct aw95xxx *gpio, struct gpio_stat *stat)
{
	int ret;

	mutex_lock(&gpio->lock);
	/* set input/output mode */
	ret = aw95xxx_i2c_write_le16(gpio->client, P0_DIR, stat->direct);
	if (ret < 0)
		dev_err(gpio->dev, "%s: set all pin direction failed!\n", __func__);

	//if all pin are input direction, don't need to set ouput value
	if (stat->direct != 0) {
		ret = aw95xxx_i2c_write_le16(gpio->client, P0_OUTPUT, stat->out_value);

		if (ret < 0)
			dev_err(gpio->dev, "%s set output value failed failed!\n", __func__);
	}

	/* disale p0 p1 interrupt */
	ret = aw95xxx_i2c_write_le16(gpio->client, P0_MAK, stat->irq_enabled);
	if (ret < 0)
		dev_err(gpio->dev, "%s: disable interrupt failed!\n", __func__);

	/* clear interrupt, must be read in single byte*/
	ret = i2c_smbus_read_byte_data(gpio->client, P0_INPUT);
	if (ret < 0)
		dev_err(gpio->dev, "%s: clear interrupt P0 failed!\n", __func__);
	ret = i2c_smbus_read_byte_data(gpio->client, P1_INPUT);
	if (ret < 0)
		dev_err(gpio->dev, "%s: clear interrupt P1 failed!\n", __func__);

	mutex_unlock(&gpio->lock);
}

static int aw95xxx_probe(struct i2c_client *client,
			 const struct i2c_device_id *id)
{
	struct aw95xxx			*gpio;
	int				status;

	dev_info(&client->dev, "===aw95xxx probe===\n");

	/* Allocate, initialize, and register this gpio_chip. */
	gpio = devm_kzalloc(&client->dev, sizeof(*gpio), GFP_KERNEL);
	if (!gpio)
		return -ENOMEM;

	gpio->dev = &client->dev;

	aw95xxx_parse_dt(gpio, client);
	aw95xxx_reset(gpio);
	mutex_init(&gpio->lock);

	gpio->chip.base			= -1;
	gpio->chip.can_sleep		= true;
	gpio->chip.parent		= &client->dev;
	gpio->chip.owner		= THIS_MODULE;
	gpio->chip.get			= aw95xxx_get_value;
	gpio->chip.set			= aw95xxx_set_value;
	gpio->chip.get_direction	= aw95xxx_get_direction;
	gpio->chip.direction_input	= aw95xxx_direction_input;
	gpio->chip.direction_output	= aw95xxx_direction_output;
	gpio->chip.ngpio		= id->driver_data;

	gpio->chip.label = client->name;

	gpio->client = client;
	i2c_set_clientdata(client, gpio);

	status = aw95xxx_read_chipid(gpio);
	if (status < 0) {
		dev_err(&client->dev, "read device id fail(%d)\n", status);
		goto fail;
	}

	gpio->stat.direct = 0;
	gpio->stat.irq_enabled = 0;
	gpio->stat.input_value = 0;
	gpio->stat.out_value = 0;
	aw95xxx_chip_setup(gpio, &gpio->stat);
	aw95xxx_clear_interrupt(gpio);

	/* Enable irqchip if we have an interrupt */
	if (client->irq) {
		struct gpio_irq_chip *girq;

		gpio->irqchip.name = "aw95xxx";
		gpio->irqchip.irq_enable = aw95xxx_irq_enable;
		gpio->irqchip.irq_disable = aw95xxx_irq_disable;
		gpio->irqchip.irq_ack = aw95xxx_noop;
		gpio->irqchip.irq_mask = aw95xxx_noop;
		gpio->irqchip.irq_unmask = aw95xxx_noop;
		gpio->irqchip.irq_set_wake = aw95xxx_irq_set_wake;
		gpio->irqchip.irq_bus_lock = aw95xxx_irq_bus_lock;
		gpio->irqchip.irq_bus_sync_unlock = aw95xxx_irq_bus_sync_unlock;

		status = devm_request_threaded_irq(&client->dev, client->irq,
					NULL, aw95xxx_irq, IRQF_ONESHOT |
					IRQF_TRIGGER_FALLING | IRQF_SHARED,
					dev_name(&client->dev), gpio);
		if (status)
			goto fail;

		girq = &gpio->chip.irq;
		girq->chip = &gpio->irqchip;
		/* This will let us handle the parent IRQ in the driver */
		girq->parent_handler = NULL;
		girq->num_parents = 0;
		girq->parents = NULL;
		girq->default_type = IRQ_TYPE_NONE;
		girq->handler = handle_level_irq;
		girq->threaded = true;
	}

	status = devm_gpiochip_add_data(&client->dev, &gpio->chip, gpio);
	if (status < 0)
		goto fail;

	dev_info(&client->dev, "probed end\n");

	return 0;

fail:
	dev_err(&client->dev, "probe error %d for '%s'\n", status,
		client->name);

	return status;
}

static int aw95xxx_pm_suspend(struct device *dev)
{
	struct aw95xxx *gpio = dev->driver_data;
	struct gpio_stat stat = {0};

	aw95xxx_chip_setup(gpio, &stat);

	return 0;
}

static int aw95xxx_pm_resume(struct device *dev)
{
	struct aw95xxx *gpio = dev->driver_data;

	aw95xxx_chip_setup(gpio, &gpio->stat);

	return 0;
}

static const struct dev_pm_ops aw95xxx_pm_ops = {
	.resume = aw95xxx_pm_resume,
	.suspend = aw95xxx_pm_suspend,
};

static struct i2c_driver aw95xxx_driver = {
	.driver = {
		.name	= "aw95xxx",
		.pm = &aw95xxx_pm_ops,
		.of_match_table = of_match_ptr(aw95xxx_of_table),
	},
	.probe	= aw95xxx_probe,
	.id_table = aw95xxx_id,
};

static int __init aw95xxx_init(void)
{
	return i2c_add_driver(&aw95xxx_driver);
}
/* register after i2c postcore initcall and before
 * subsys initcalls that may rely on these GPIOs
 */
subsys_initcall(aw95xxx_init);

static void __exit aw95xxx_exit(void)
{
	i2c_del_driver(&aw95xxx_driver);
}
module_exit(aw95xxx_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Wenping Zhang <weping.zhang@rock-chips.com>");
MODULE_DESCRIPTION("AW95xxx i2c expander gpio driver");