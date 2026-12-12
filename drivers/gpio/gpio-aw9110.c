// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Driver for aw9110 I2C GPIO expanders
 *
 * Copyright (c) 2021 Rockchip Electronics Co. Ltd.
 * Copyright (C) 2022-2025 Anhui Yunshu Zhihui Technology Co., Ltd.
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

#define REG_INPUT_P0        0x00
#define REG_INPUT_P1        0x01
#define REG_OUTPUT_P0       0x02
#define REG_OUTPUT_P1       0x03
#define REG_CONFIG_P0       0x04
#define REG_CONFIG_P1       0x05
#define REG_INT_P0          0x06
#define REG_INT_P1          0x07
#define REG_ID              0x10
#define REG_CTRL            0x11
#define REG_WORK_MODE_P0    0x12
#define REG_WORK_MODE_P1    0x13
#define REG_EN_BREATH       0x14
#define REG_FADE_TIME       0x15
#define REG_FULL_TIME       0x16
#define REG_DLY0_BREATH     0x17
#define REG_DLY1_BREATH     0x18
#define REG_DLY2_BREATH     0x19
#define REG_DLY3_BREATH     0x1a
#define REG_DLY4_BREATH     0x1b
#define REG_DLY5_BREATH     0x1c
#define REG_DIM00           0x20
#define REG_DIM01           0x21
#define REG_DIM02           0x22
#define REG_DIM03           0x23
#define REG_DIM04           0x24
#define REG_DIM05           0x25
#define REG_DIM06           0x26
#define REG_DIM07           0x27
#define REG_DIM08           0x28
#define REG_DIM09           0x29
#define REG_SWRST           0x7F
#define REG_81H             0x81


static const struct i2c_device_id aw9110_id[] = {
	{ "aw9110", 10 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, aw9110_id);

#ifdef CONFIG_OF
static const struct of_device_id aw9110_of_table[] = {
	{ .compatible = "awinic,aw9110" },
	{ }
};
MODULE_DEVICE_TABLE(of, aw9110_of_table);
#endif


struct aw9110 {
	struct gpio_chip	chip;
	struct irq_chip		irqchip;
	struct i2c_client	*client;
	struct mutex		lock;		/* protect 'out' */
	unsigned int		out;		/* software latch */
	unsigned int		direct;		/* gpio direct */
	unsigned int		status;		/* current status */
	unsigned int		irq_enabled;	/* enabled irqs */

	struct device		*dev;
	int			shdn_en;	/* shudown ctrl */

	int (*write)(struct i2c_client *client, u8 reg, u8 data);
	int (*read)(struct i2c_client *client, u8 reg);
};

typedef enum
{
	AW9110_RED_LED,
	AW9110_GREEN_LED,
	AW9110_BLUE_LED,
	AW9110_FLASH_RED_LED,
	AW9110_FLASH_GREEN_LED,
	AW9110_FLASH_BLUE_LED,
	AW9110_OPEN_ALL_COLOR_LED = 0x8,
	AW9110_NONE_COLOR_LED = 0x9,
}AW9110_LED_STATUS;


struct aw9110 *aw9110_led_gpio = NULL;
static AW9110_LED_STATUS aw9110_led_color_value = AW9110_NONE_COLOR_LED;
static int aw9110_led_brightness = 0;
static struct kobject *aw9110_led_kobj = NULL;


static void aw9110_led_init(struct aw9110 *gpio);

static void aw9110_led_set(struct aw9110 *gpio, AW9110_LED_STATUS led_color_val);
static void aw9110_led_set_brightness(struct aw9110 *gpio, AW9110_LED_STATUS red_led_val, AW9110_LED_STATUS green_led_val, AW9110_LED_STATUS blue_led_val);
static void aw9110_led_set_normal_mode(struct aw9110 *gpio, AW9110_LED_STATUS led_color_val);
static void aw9110_led_set_flash_mode(struct aw9110 *gpio, AW9110_LED_STATUS led_color_val);
static void aw9110_led_set_all_led_mode(struct aw9110 *gpio, AW9110_LED_STATUS led_color_val);

static ssize_t aw9110_led_color_show(struct device *dev, struct device_attribute *attr, char *buf);
static ssize_t aw9110_led_color_store(struct device *dev, 	      struct device_attribute *attr, const char *buf, size_t size);

static void aw9110_led_node_init(void);
static void aw9110_led_node_uninit(void);


static void aw9110_led_init(struct aw9110 *gpio)
{
	int val = 0;

	val = gpio->read(gpio->client, REG_WORK_MODE_P1);//0x13: set out0-out2 led mode
	//printk("%s: 0 read led mode(0x13): 0x%02x\n", __func__, val);
	gpio->write(gpio->client, REG_WORK_MODE_P1, val&(~0x07));// out0-out2: bit[0-2]
	val = gpio->read(gpio->client, REG_WORK_MODE_P1);//0x13: set out0-out2 led mode
	//printk("%s: 1 read led mode(0x13): 0x%02x\n", __func__, val);

	val = gpio->read(gpio->client, REG_CTRL);//0x11: set dim range
	//printk("%s: read dim range(0x11): 0x%02x\n", __func__, val);

	val = gpio->read(gpio->client, REG_EN_BREATH);//0x14: read breath mode
	//printk("%s: 0 breath mode(0x14): 0x%02x\n", __func__, val);
	gpio->write(gpio->client, REG_EN_BREATH, (val&0x07<<3));//0x14 disable out0-2 breath mode
	val = gpio->read(gpio->client, REG_EN_BREATH);//0x14: read breath mode
	//printk("%s: 1 breath mode(0x14): 0x%02x\n", __func__, val);

	val = gpio->read(gpio->client, REG_CONFIG_P1);//0x05: read blink mode
	//printk("%s: 0 blink mode(0x05): 0x%02x\n", __func__, val);
	gpio->write(gpio->client, REG_CONFIG_P1, (val|0x07));//0x05 enable out0-2 blink mode
	val = gpio->read(gpio->client, REG_CONFIG_P1);//0x05: read blink mode
	//printk("%s: 1 blink mode(0x05): 0x%02x\n", __func__, val);

	gpio->write(gpio->client, REG_FADE_TIME, 0x09);//0x15 fade time, 315ms
	val = gpio->read(gpio->client, REG_FADE_TIME);//0x15: fade time
	//printk("%s: fade time(0x15): 0x%02x\n", __func__, val);
	gpio->write(gpio->client, REG_FULL_TIME, 0x12);//0x16 full time, 630ms
	val = gpio->read(gpio->client, REG_FULL_TIME);//0x16: read full time
	//printk("%s: full time(0x16): 0x%02x\n", __func__, val);
}

static void aw9110_led_set_brightness(struct aw9110 *gpio, AW9110_LED_STATUS red_led_val, AW9110_LED_STATUS green_led_val, AW9110_LED_STATUS blue_led_val)
{
	gpio->write(gpio->client, REG_DIM00, red_led_val);
	gpio->write(gpio->client, REG_DIM01, green_led_val);
	gpio->write(gpio->client, REG_DIM02, blue_led_val);
}

static void aw9110_led_set_normal_mode(struct aw9110 *gpio, AW9110_LED_STATUS led_color_val)
{
	int val = 0;

	gpio->write(gpio->client, REG_EN_BREATH, 0x00);//0x14 disable breath mode
	val = gpio->read(gpio->client, REG_EN_BREATH);//0x14: read breath mode
	//printk("%s: breath mode(0x14): 0x%02x\n", __func__, val);
	gpio->write(gpio->client, REG_CONFIG_P1, (val&(~0x07)));//0x05 enable out0-2 blink mode
	val = gpio->read(gpio->client, REG_CONFIG_P1);//0x05: read blink mode
	//printk("%s: blink mode(0x05): 0x%02x\n", __func__, val);

	switch (led_color_val)
	{
		case AW9110_RED_LED:	//red
			printk("%s: aw9110_led_set AW9110_RED_LED \n", __func__);
			aw9110_led_set_brightness(gpio, aw9110_led_brightness, 0x00, 0x00);//red, gree, blue
			break;

		case AW9110_GREEN_LED:	//green
			printk("%s: aw9110_led_set AW9110_RED_GREEN \n", __func__);
			aw9110_led_set_brightness(gpio, 0x00, aw9110_led_brightness, 0x00);//red, gree, blue
			break;

		case AW9110_BLUE_LED:	//blue
			printk("%s: aw9110_led_set AW9110_RED_BLUE \n", __func__);
			aw9110_led_set_brightness(gpio, 0x00, 0x00, aw9110_led_brightness);//red, gree, blue
			break;

		default:
			break;
	}
}

static void aw9110_led_set_flash_mode(struct aw9110 *gpio, AW9110_LED_STATUS led_color_val)
{
	int val = 0;
	int flash_val = 0;

	switch (led_color_val)
	{
		case AW9110_FLASH_RED_LED:	//flash red
			printk("%s: aw9110_led_set AW9110_FLASH_RED_LED \n", __func__);

			gpio->write(gpio->client, REG_EN_BREATH, 0x01);//0x14 disable breath mode

			val = gpio->read(gpio->client, REG_CONFIG_P1);//0x15: fade time
			gpio->write(gpio->client, REG_CONFIG_P1, (val|0x07));//0x05 enable out0-2 blink mode
			val = gpio->read(gpio->client, REG_CONFIG_P1);//0x05: read blink mode
			//printk("%s: blink mode(0x05): 0x%02x\n", __func__, val);

			gpio->write(gpio->client, REG_FADE_TIME, 0x00);//0x15 fade time, 315ms
			val = gpio->read(gpio->client, REG_FADE_TIME);//0x15: fade time
			//printk("%s: fade time(0x15): 0x%02x\n", __func__, val);

			gpio->write(gpio->client, REG_FULL_TIME, 0x13);//0x16 full time, 1260ms
			val = gpio->read(gpio->client, REG_FULL_TIME);//0x16: read full time
			//printk("%s: full time(0x16): 0x%02x\n", __func__, val);

			aw9110_led_set_brightness(gpio, 0x00, 0x00, 0x00);//red, gree, blue
			break;

		case AW9110_FLASH_GREEN_LED://flash green
			printk("%s: aw9110_led_set AW9110_FLASH_GREEN_LED \n", __func__);
			gpio->write(gpio->client, REG_EN_BREATH, 0x02);//0x14 disable breath mode
			aw9110_led_set_brightness(gpio, 0x00, 0x00, 0x00);//red, gree, blue
			break;

		case AW9110_FLASH_BLUE_LED:	//flash blue
			printk("%s: aw9110_led_set AW9110_FLASH_BLUE_LED \n", __func__);
			gpio->write(gpio->client, REG_EN_BREATH, 0x04);//0x14 disable breath mode
			aw9110_led_set_brightness(gpio, 0x00, 0x00, 0x00);//red, gree, blue
			break;

		default:
			break;
	}

	val = gpio->read(gpio->client, REG_EN_BREATH);//0x14: read breath mode
	//printk("%s: breath mode(0x14): 0x%02x\n", __func__, val);

	gpio->write(gpio->client, REG_CONFIG_P1, (val|0x07));//0x05 enable out0-2 blink mode
	val = gpio->read(gpio->client, REG_CONFIG_P1);//0x05: read blink mode
	//printk("%s: blink mode(0x05): 0x%02x\n", __func__, val);

	val = gpio->read(gpio->client, REG_CTRL);
	//printk("%s: read REG_CTRL(0x11): 0x%02x\n", __func__, val);

	flash_val = aw9110_led_brightness / 64;//根据亮度值，blink和smart fade模式亮度分为四档
	if (0 == flash_val)//11: 0-10mA
		val |= 0x3;
	else if (1 == flash_val)//10: 0-20mA
		val |= 0x2;
	else if (2 == flash_val)//01: 0-30mA
		val |= 0x1;
	else//00: 0-40mA
		val &= 0xFC;
	printk("%s: flash_val REG_CTRL: %d, 0x%02x\n", __func__, flash_val, val);

	gpio->write(gpio->client, REG_CTRL, (val|0x80));//0x90, start blink
	val = gpio->read(gpio->client, REG_CTRL);
	//printk("%s: read REG_CTRL(0x11): 0x%02x\n", __func__, val);
}

static void aw9110_led_set_all_led_mode(struct aw9110 *gpio, AW9110_LED_STATUS led_color_val)
{
	int val = 0;

	switch (led_color_val)
	{
		case AW9110_OPEN_ALL_COLOR_LED:
			printk("%s: aw9110_led_set AW9110_OPEN_ALL_COLOR_LED \n", __func__);

			gpio->write(gpio->client, REG_EN_BREATH, 0x00);//0x14 disable breath mode
			val = gpio->read(gpio->client, REG_EN_BREATH);//0x14: read breath mode
			//printk("%s: breath mode(0x14): 0x%02x\n", __func__, val);
			gpio->write(gpio->client, REG_CONFIG_P1, (val&(~0x07)));//0x05 enable out0-2 blink mode
			val = gpio->read(gpio->client, REG_CONFIG_P1);//0x05: read blink mode
			//printk("%s: blink mode(0x05): 0x%02x\n", __func__, val);

			aw9110_led_set_brightness(gpio, aw9110_led_brightness, aw9110_led_brightness, aw9110_led_brightness);//red, gree, blue
			break;

		case AW9110_NONE_COLOR_LED:
			printk("%s: aw9110_led_set AW9110_NONE_COLOR_LED \n", __func__);
			aw9110_led_brightness = 0x00;

			gpio->write(gpio->client, REG_EN_BREATH, 0x00);//0x14 disable breath mode
			val = gpio->read(gpio->client, REG_EN_BREATH);//0x14: read breath mode
			//printk("%s: breath mode(0x14): 0x%02x\n", __func__, val);

			aw9110_led_set_brightness(gpio, aw9110_led_brightness, aw9110_led_brightness, aw9110_led_brightness);//red, gree, blue
			break;

		default:
			printk("%s: default = %d !!! \n", __func__, led_color_val);
			break;
	}
}

static void aw9110_led_set(struct aw9110 *gpio, AW9110_LED_STATUS led_color_val)
{
	aw9110_led_init(gpio);

	switch (led_color_val)
	{
		case AW9110_RED_LED:	//red
			//printk("%s: AW9110_RED_LED \n", __func__);
			aw9110_led_set_normal_mode(gpio, AW9110_RED_LED);
			break;

		case AW9110_GREEN_LED:	//green
			//printk("%s: AW9110_RED_GREEN \n", __func__);
			aw9110_led_set_normal_mode(gpio, AW9110_GREEN_LED);
			break;

		case AW9110_BLUE_LED:	//blue
			//printk("%s: AW9110_RED_BLUE \n", __func__);
			aw9110_led_set_normal_mode(gpio, AW9110_BLUE_LED);
			break;

		case AW9110_FLASH_RED_LED:	//flash red
			//printk("%s: AW9110_FLASH_RED_LED \n", __func__);
			aw9110_led_set_flash_mode(gpio, AW9110_FLASH_RED_LED);
			break;

		case AW9110_FLASH_GREEN_LED://flash green
			//printk("%s: AW9110_FLASH_GREEN_LED \n", __func__);
			aw9110_led_set_flash_mode(gpio, AW9110_FLASH_GREEN_LED);
			break;

		case AW9110_FLASH_BLUE_LED:	//flash blue
			//printk("%s: AW9110_FLASH_BLUE_LED \n", __func__);
			aw9110_led_set_flash_mode(gpio, AW9110_FLASH_BLUE_LED);
			break;

		case AW9110_OPEN_ALL_COLOR_LED:
			//printk("%s: AW9110_OPEN_ALL_COLOR_LED \n", __func__);
			aw9110_led_set_all_led_mode(gpio, AW9110_OPEN_ALL_COLOR_LED);
			break;

		case AW9110_NONE_COLOR_LED:
			//printk("%s: AW9110_NONE_COLOR_LED \n", __func__);
			aw9110_led_set_all_led_mode(gpio, AW9110_NONE_COLOR_LED);
			break;

		default:
			printk("%s: default = %d !!! \n", __func__, led_color_val);
			break;
	}
}

static ssize_t aw9110_led_color_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	printk("%s: aw9110 rgb led info: %d, %d\n", __func__, aw9110_led_color_value, aw9110_led_brightness);
	return sprintf(buf, "%d %d\n", aw9110_led_color_value, aw9110_led_brightness);
}

static ssize_t aw9110_led_color_store(struct device *dev,
		struct device_attribute *attr,
		const char *buf, size_t size)
{
	sscanf(buf, "%d %d\n", &aw9110_led_color_value, &aw9110_led_brightness);
	printk("%s: aw9110 rgb led info: %d, %d\n", __func__, aw9110_led_color_value, aw9110_led_brightness);

	if ((aw9110_led_color_value >= AW9110_RED_LED && aw9110_led_color_value <= AW9110_NONE_COLOR_LED)
		&& (aw9110_led_brightness >= 0 && aw9110_led_brightness <= 255)) {
		if ((aw9110_led_color_value != AW9110_NONE_COLOR_LED) && (0 == aw9110_led_brightness))
			aw9110_led_brightness = 0xFF;
		aw9110_led_set(aw9110_led_gpio, aw9110_led_color_value);
	} else {
		printk("%s: invalid input value\n", __func__);
	}

	return size;
}

static DEVICE_ATTR(aw9110_led_color, 0664, aw9110_led_color_show, aw9110_led_color_store);
static struct attribute *sysfs_attrs_ctrl[] = {
	&dev_attr_aw9110_led_color.attr,
	NULL,
};
static struct attribute_group aw9110_led_attribute_group[] = {
	{.attrs = sysfs_attrs_ctrl },
};

static void aw9110_led_node_init(void)
{
	int ret ;

	printk("-------------- %s -------------- \n", __func__);

	aw9110_led_kobj = kobject_create_and_add("aw9110_led", kernel_kobj) ;
	if (aw9110_led_kobj == NULL) {
		printk(KERN_ERR "%s: kobject_create_and_add failed\n", __func__);
		return;
	}

	ret = sysfs_create_group(aw9110_led_kobj, aw9110_led_attribute_group);
	if (ret < 0) {
		printk(KERN_ERR "%s: sysfs_create_group failed\n", __func__);
	}
	return;
}

static void aw9110_led_node_uninit(void)
{
	if(aw9110_led_kobj){
		sysfs_remove_group(aw9110_led_kobj, aw9110_led_attribute_group);
		kobject_put(aw9110_led_kobj);
	}
}

static int aw9110_i2c_write_le8(struct i2c_client *client, u8 reg, u8 data)
{
	return i2c_smbus_write_byte_data(client, reg, data);
}

static int aw9110_i2c_read_le8(struct i2c_client *client, u8 reg)
{
	return (int)i2c_smbus_read_byte_data(client, reg);
}

static int aw9110_get(struct gpio_chip *chip, unsigned int offset)
{
	struct aw9110	*gpio = gpiochip_get_data(chip);
	int value = 0;

	mutex_lock(&gpio->lock);

	if (offset < 4) {
		value = gpio->read(gpio->client, REG_INPUT_P1);
		mutex_unlock(&gpio->lock);

		value = (value < 0) ? value : !!(value & (1 << offset));
	} else {
		value = gpio->read(gpio->client, REG_INPUT_P0);
		mutex_unlock(&gpio->lock);

		value = (value < 0) ? value : !!((value<<4) & (1 << offset));
	}

	return value;
}

static int aw9110_get_direction(struct gpio_chip *chip, unsigned int offset)
{
	struct aw9110	*gpio = gpiochip_get_data(chip);
	unsigned int reg_val;

	reg_val = gpio->direct;

	dev_dbg(gpio->dev, "direct get: %04X, pin:%d\n", reg_val, offset);

	if (reg_val & (1<<offset))
		return GPIO_LINE_DIRECTION_IN;

	return GPIO_LINE_DIRECTION_OUT;
}

static int aw9110_direction_input(struct gpio_chip *chip, unsigned int offset)
{
	struct aw9110	*gpio = gpiochip_get_data(chip);

	mutex_lock(&gpio->lock);

	/* set direct */
	gpio->direct |= (1<<offset);

	if (offset < 4)
		gpio->write(gpio->client, REG_CONFIG_P1, gpio->direct&0x0F);
	else
		gpio->write(gpio->client, REG_CONFIG_P0, (gpio->direct >> 4)&0x3F);

	mutex_unlock(&gpio->lock);

	dev_dbg(gpio->dev, "direct in: %04X, pin:%d\n", gpio->direct, offset);

	return 0;
}

static int aw9110_direction_output(struct gpio_chip *chip, unsigned int offset, int value)
{
	struct aw9110	*gpio = gpiochip_get_data(chip);

	/* set level */
	chip->set(chip, offset, value);

	mutex_lock(&gpio->lock);

	/* set direct */
	gpio->direct &= ~(1<<offset);

	if (offset < 4)
		gpio->write(gpio->client, REG_CONFIG_P1, gpio->direct&0x0F);
	else
		gpio->write(gpio->client, REG_CONFIG_P0, (gpio->direct >> 4)&0x3F);

	mutex_unlock(&gpio->lock);

	dev_dbg(gpio->dev, "direct out: %04X, pin:%d\n", gpio->direct, offset);
	return 0;
}

static void aw9110_set(struct gpio_chip *chip, unsigned int offset, int value)
{
	struct aw9110 *gpio = gpiochip_get_data(chip);
	unsigned int bit = 1 << offset;

	mutex_lock(&gpio->lock);

	if (value)
		gpio->out |= bit;
	else
		gpio->out &= ~bit;

	if (offset < 4)
		gpio->write(gpio->client, REG_OUTPUT_P1, gpio->out >> 0);
	else
		gpio->write(gpio->client, REG_OUTPUT_P0, gpio->out >> 4);

	mutex_unlock(&gpio->lock);
}

/*-------------------------------------------------------------------------*/

static irqreturn_t aw9110_irq(int irq, void *data)
{
	struct aw9110  *gpio = data;
	unsigned long change, i, status = 0;

	int value = 0;
	int nirq;

	value = gpio->read(gpio->client, REG_INPUT_P1);
	status |= (value < 0) ? 0 : value;

	value = gpio->read(gpio->client, REG_INPUT_P0);
	status |= (value < 0) ? 0 : (value<<4);


	/*
	 * call the interrupt handler iff gpio is used as
	 * interrupt source, just to avoid bad irqs
	 */
	mutex_lock(&gpio->lock);
	change = (gpio->status ^ status) & gpio->irq_enabled;
	gpio->status = status;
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

/*
 * NOP functions
 */
static void aw9110_noop(struct irq_data *data) { }

static int aw9110_irq_set_wake(struct irq_data *data, unsigned int on)
{
	struct aw9110 *gpio = irq_data_get_irq_chip_data(data);

	return irq_set_irq_wake(gpio->client->irq, on);
}

static void aw9110_irq_enable(struct irq_data *data)
{
	struct aw9110 *gpio = irq_data_get_irq_chip_data(data);

	gpio->irq_enabled |= (1 << data->hwirq);
}

static void aw9110_irq_disable(struct irq_data *data)
{
	struct aw9110 *gpio = irq_data_get_irq_chip_data(data);

	gpio->irq_enabled &= ~(1 << data->hwirq);
}

static void aw9110_irq_bus_lock(struct irq_data *data)
{
	struct aw9110 *gpio = irq_data_get_irq_chip_data(data);

	mutex_lock(&gpio->lock);
}

static void aw9110_irq_bus_sync_unlock(struct irq_data *data)
{
	struct aw9110 *gpio = irq_data_get_irq_chip_data(data);

	mutex_unlock(&gpio->lock);
}

static void aw9110_state_init(struct aw9110	*gpio)
{
	/* out4-9 push-pull */
	gpio->write(gpio->client, REG_CTRL, (1<<4));

	/* work mode : gpio */
	gpio->write(gpio->client, REG_WORK_MODE_P1, 0x0F);
	gpio->write(gpio->client, REG_WORK_MODE_P0, 0x3F);

	/* default direct */
	gpio->direct = 0x03FF;	/* 0: output, 1:input */
	gpio->write(gpio->client, REG_CONFIG_P1, gpio->direct & 0x0F);
	gpio->write(gpio->client, REG_CONFIG_P0, (gpio->direct>>4) & 0x3F);

	/* interrupt enable */
	gpio->irq_enabled = 0x03FF;	/* 0: disable 1:enable, chip: 0:enable,  1: disable */
	gpio->write(gpio->client, REG_INT_P1, ((~gpio->irq_enabled) >> 0)&0x0F);
	gpio->write(gpio->client, REG_INT_P0, ((~gpio->irq_enabled) >> 4)&0x3F);

	/* clear interrupt */
	gpio->read(gpio->client, REG_INPUT_P1);
	gpio->read(gpio->client, REG_INPUT_P1);
}

static int aw9110_parse_dt(struct aw9110 *chip, struct i2c_client *client)
{
	struct device_node *np = client->dev.of_node;
	int ret = 0;

	/* shdn_en */
	ret = of_get_named_gpio(np, "shdn_en", 0);
	if (ret < 0) {
		dev_err(chip->dev, "of get shdn_en failed\n");
		chip->shdn_en = -1;
	} else {
		chip->shdn_en = ret;

		ret = devm_gpio_request_one(chip->dev, chip->shdn_en,
					    GPIOF_OUT_INIT_LOW, "AW9110_SHDN_EN");
		if (ret) {
			dev_err(chip->dev,
				"devm_gpio_request_one shdn_en failed\n");
			return ret;
		}

		/* enable chip */
		gpio_set_value(chip->shdn_en, 1);
	}

	return 0;
}

static int aw9110_check_dev_id(struct i2c_client *client)
{
	int ret;

	ret = aw9110_i2c_read_le8(client, REG_ID);

	if (ret < 0) {
		dev_err(&client->dev, "fail to read dev id(%d)\n", ret);
		return ret;
	}

	dev_info(&client->dev, "dev id(0x10) : 0x%02x\n", ret);

	return 0;
}

/*-------------------------------------------------------------------------*/

static int aw9110_probe(struct i2c_client *client,
			 const struct i2c_device_id *id)
{
	struct aw9110			*gpio;
	int				status;

	dev_err(&client->dev, "===aw9110 probe===\n");

	/* Allocate, initialize, and register this gpio_chip. */
	gpio = devm_kzalloc(&client->dev, sizeof(*gpio), GFP_KERNEL);
	if (!gpio)
		return -ENOMEM;

	gpio->dev = &client->dev;

	aw9110_parse_dt(gpio, client);

	mutex_init(&gpio->lock);

	gpio->chip.base			= -1;
	gpio->chip.can_sleep		= true;
	gpio->chip.parent		= &client->dev;
	gpio->chip.owner		= THIS_MODULE;
	gpio->chip.get			= aw9110_get;
	gpio->chip.set			= aw9110_set;
	gpio->chip.get_direction	= aw9110_get_direction;
	gpio->chip.direction_input	= aw9110_direction_input;
	gpio->chip.direction_output	= aw9110_direction_output;
	gpio->chip.ngpio		= id->driver_data;

	gpio->write	= aw9110_i2c_write_le8;
	gpio->read	= aw9110_i2c_read_le8;

	gpio->chip.label = client->name;

	gpio->client = client;
	i2c_set_clientdata(client, gpio);

	status = aw9110_check_dev_id(client);
	if (status < 0) {
		dev_err(&client->dev, "check device id fail(%d)\n", status);
		goto fail;
	}

	aw9110_state_init(gpio);

	/* Enable irqchip if we have an interrupt */
	if (client->irq) {
		struct gpio_irq_chip *girq;

		gpio->irqchip.name = "aw9110";
		gpio->irqchip.irq_enable = aw9110_irq_enable;
		gpio->irqchip.irq_disable = aw9110_irq_disable;
		gpio->irqchip.irq_ack = aw9110_noop;
		gpio->irqchip.irq_mask = aw9110_noop;
		gpio->irqchip.irq_unmask = aw9110_noop;
		gpio->irqchip.irq_set_wake = aw9110_irq_set_wake;
		gpio->irqchip.irq_bus_lock = aw9110_irq_bus_lock;
		gpio->irqchip.irq_bus_sync_unlock = aw9110_irq_bus_sync_unlock;

		status = devm_request_threaded_irq(&client->dev, client->irq,
					NULL, aw9110_irq, IRQF_ONESHOT |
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

	aw9110_led_gpio = gpio;
	aw9110_led_node_init();

	dev_err(&client->dev, "probed\n");

	return 0;

fail:
	dev_err(&client->dev, "probe error %d for '%s'\n", status,
		client->name);

	return status;
}

static int aw9110_remove(struct i2c_client *client)
{
	int status = 0;

	aw9110_led_node_uninit();

	dev_dbg(&client->dev, "remove\n");

	return status;
}

static int aw9110_pm_suspend(struct device *dev)
{
	return 0;
}

static int aw9110_pm_resume(struct device *dev)
{
	struct aw9110 *gpio = dev->driver_data;

	/* out4-9 push-pull */
	gpio->write(gpio->client, REG_CTRL, (1<<4));

	/* work mode : gpio */
	gpio->write(gpio->client, REG_WORK_MODE_P1, 0x0F);
	gpio->write(gpio->client, REG_WORK_MODE_P0, 0x3F);

	/* direct */
	//gpio->direct = 0x03FF;	/* 0: output, 1:input */
	gpio->write(gpio->client, REG_CONFIG_P1, gpio->direct & 0x0F);
	gpio->write(gpio->client, REG_CONFIG_P0, (gpio->direct>>4) & 0x3F);

	/* out */
	gpio->write(gpio->client, REG_OUTPUT_P1, gpio->out >> 0);
	gpio->write(gpio->client, REG_OUTPUT_P0, gpio->out >> 4);

	/* interrupt enable */
	//gpio->irq_enabled = 0x03FF;	/* 0: disable 1:enable, chip: 0:enable,  1: disable */
	gpio->write(gpio->client, REG_INT_P1, ((~gpio->irq_enabled) >> 0)&0x0F);
	gpio->write(gpio->client, REG_INT_P0, ((~gpio->irq_enabled) >> 4)&0x3F);

	aw9110_led_set(aw9110_led_gpio, aw9110_led_color_value);

	return 0;
}

static const struct dev_pm_ops aw9110_pm_ops = {
	.suspend = aw9110_pm_suspend,
	.resume = aw9110_pm_resume,
};

static struct i2c_driver aw9110_driver = {
	.driver = {
		.name	= "aw9110",
		.pm = &aw9110_pm_ops,
		.of_match_table = of_match_ptr(aw9110_of_table),
	},
	.probe	= aw9110_probe,
	.remove	= aw9110_remove,
	.id_table = aw9110_id,
};

static int __init aw9110_init(void)
{
	return i2c_add_driver(&aw9110_driver);
}
/* register after i2c postcore initcall and before
 * subsys initcalls that may rely on these GPIOs
 */
subsys_initcall(aw9110_init);

static void __exit aw9110_exit(void)
{
	i2c_del_driver(&aw9110_driver);
}
module_exit(aw9110_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Jake Wu <jake.wu@rock-chips.com>");
MODULE_DESCRIPTION("AW9110 i2c expander gpio driver");

