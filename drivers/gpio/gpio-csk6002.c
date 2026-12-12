#include <linux/gpio/consumer.h>
#include <linux/gpio.h>
#include <linux/of_gpio.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/platform_device.h>
#include <linux/err.h>
#include <linux/slab.h>
#include <linux/delay.h>
#include <linux/kthread.h>

struct gpio_data {
	unsigned int reset_gpio;
	unsigned int boot_gpio;
};

struct gpio_data *ddata;
struct kobject *gpio_csk6002_node_obj = NULL;

static void csk6002_power_off(void)
{

	gpio_direction_output(ddata->reset_gpio, 0);
}

void csk6002_reset(void)
{
	gpio_direction_output(ddata->reset_gpio, 0);
	msleep(500);
	gpio_direction_output(ddata->reset_gpio, 1);
}

#ifdef CONFIG_OF
static int gpio_csk6002_parse_dt(struct device *dev, struct gpio_data *data)
{
	struct device_node *node = dev->of_node;
	int r;

	if (!node)
		return -ENODEV;

	memset(data, 0, sizeof(*data));
	r = of_get_named_gpio(node, "reset-gpio", 0);
	if (r < 0) {
		return -EINVAL;
	}
	data->reset_gpio = r;

	r = of_get_named_gpio(node, "boot-gpio", 0);
	if (r < 0) {
		return -EINVAL;
	}
	data->boot_gpio = r;

	return 0;
}

static const struct of_device_id gpio_csk6002_of_match[] = {
	{ .compatible = "gpio-csk6002" },
	{ }
};

MODULE_DEVICE_TABLE(of, gpio_csk6002_of_match);
#else
static int gpio_csk6002_parse_dt(struct device *dev, struct gpio_data *data)
{
	return -ENODEV;
}
#endif

static s32 csk6002_request_io_port(struct gpio_data *data)
{
	s32 ret = 0;

	ret = gpio_request(data->reset_gpio, "CSK_RST");
	if (ret < 0) {
		ret = -ENODEV;
	}

	ret = gpio_request(data->boot_gpio, "CSK_BOOT");
	if (ret < 0) {
		ret = -ENODEV;
	}

	gpio_direction_output(data->reset_gpio, 1);
	gpio_direction_output(data->boot_gpio, 1);

	return ret;
}

static ssize_t csk_reset_show(struct kobject *kobj,
		struct kobj_attribute *attr, char *buf)
{

	return sprintf(buf, "%d\n", 0);
}

static ssize_t csk_reset_store(struct kobject *kobj,
		struct kobj_attribute *attr, const char *buf, size_t count)
{
	int value;
	sscanf(buf, "%d", &value);
	gpio_direction_output(ddata->reset_gpio, !!value);

	return count;
}

static ssize_t csk_boot_show(struct kobject *kobj,
		struct kobj_attribute *attr, char *buf)
{

	return sprintf(buf, "%d\n", 0);
}


static ssize_t csk_boot_store(struct kobject *kobj,
		struct kobj_attribute *attr, const char *buf, size_t count)
{
	int value;
	sscanf(buf, "%d", &value);
	gpio_direction_output(ddata->boot_gpio, !!value);

	return count;
}

static struct kobj_attribute dev_attr_csk_reset =
__ATTR(csk_reset, 0664, csk_reset_show, csk_reset_store);
static struct kobj_attribute dev_attr_csk_boot =
__ATTR(csk_boot, 0664, csk_boot_show, csk_boot_store);

static struct attribute *csk6002_node_attrs[] = {
	&dev_attr_csk_reset.attr,
	&dev_attr_csk_boot.attr,
	NULL,
};

static struct attribute_group csk6002_node_attr_group = {
	.attrs = csk6002_node_attrs,
};

static int csk6002_node(void)
{
	int err;
	struct kobject *sys_kobj=NULL;

	gpio_csk6002_node_obj = kobject_create_and_add("csk6002", sys_kobj);
	err = sysfs_create_group(gpio_csk6002_node_obj, &csk6002_node_attr_group);
	return err;
}

static void gpio_csk6002_gpio_free(struct gpio_data *data)
{
	gpio_free(data->reset_gpio);
	gpio_free(data->boot_gpio);
}

static int gpio_csk6002_probe(struct platform_device *pdev)
{
	struct gpio_data *data;
	int ret;

	data = devm_kzalloc(&pdev->dev, sizeof(*data), GFP_KERNEL);
	if (!data) {
		ret = -ENOMEM;
		goto err_alloc;
	}

	ret = gpio_csk6002_parse_dt(&pdev->dev, data);
	if (ret < 0) {
		return ret;
	}

	ret = csk6002_request_io_port(data);
	if (ret < 0) {
		return ret;
	}

	ddata = data;

	ret = csk6002_node();

	return 0;

err_alloc:
	gpio_csk6002_gpio_free(data);
	return ret;
}

#if 0
static int gpio_csk6002_suspend(struct device *dev)
{
	printk(" %s %d ",__func__,__LINE__);

	motor_suspend(ddata);

	return 0;
}

static int gpio_csk6002_resume(struct device *dev)
{
	printk(" %s %d ",__func__,__LINE__);

	motor_resume(ddata);
	return 0;
}


const struct dev_pm_ops gpio_csk6002_pm_ops = {
	.suspend = gpio_csk6002_suspend,
	.resume  = gpio_csk6002_resume,
};
#endif

static struct platform_driver gpio_csk6002_driver = {
	.driver		= {
		.name		= "gpio-csk6002",
		.of_match_table	= of_match_ptr(gpio_csk6002_of_match),
		//.pm = &gpio_csk6002_pm_ops,
	},
	.probe		= gpio_csk6002_probe,

};

module_platform_driver(gpio_csk6002_driver);

MODULE_DESCRIPTION("CSK6002 gpio platform Driver");
MODULE_LICENSE("GPL");
MODULE_ALIAS("platform:gpio-csk6002");
