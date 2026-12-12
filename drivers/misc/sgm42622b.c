#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/regulator/consumer.h>
#include <linux/gpio/consumer.h>
#include <linux/pinctrl/consumer.h>
#include <linux/of_gpio.h>
#include <linux/hrtimer.h>
#include <linux/pwm.h>
#include <linux/err.h>
#include <linux/delay.h>
#include <linux/ktime.h>
#include <linux/types.h>
#include <linux/bitmap.h>
#include <linux/mutex.h>
#include <linux/wakelock.h>

struct sgm42622b_data {
	struct regulator *vbst_moto;
	struct gpio_descs *mode_gpios;
	struct gpio_desc *reset_gpio;
	struct gpio_desc *enable_gpio, *fault_gpio;
	struct pinctrl *pinctrl;
	struct pinctrl_state *pinctrl_gpio, *pinctrl_pwm;
	struct pwm_device *stck_pwm;

	int pps, step_mode;
	bool enabled;
	// The pwm_mutex protects the stck_pwm_state.
	// And since we may not aquire mutex in IRQs, make sure cancel the hrtimer
	// after mutex_lock and before manipulating stck_pwm_state.
	struct pwm_state stck_pwm_state;
	struct mutex pwm_mutex;
	struct hrtimer timer;
	struct wake_lock wake_lock;
};

static enum hrtimer_restart hrtimer_function(struct hrtimer *timer) {
	int ret;
	struct sgm42622b_data *data = container_of(timer, struct sgm42622b_data, timer);
	// mutex_lock(&data->pwm_mutex);
	if (data->stck_pwm_state.enabled) {
		data->stck_pwm_state.enabled = false;
		ret = pwm_apply_state(data->stck_pwm, &data->stck_pwm_state);
		if (ret != 0) {
			pr_err("failed to stop stck pwm: %pe", ERR_PTR(ret));
		}
		wake_unlock(&data->wake_lock);
	} else {
		pr_err("pwm is already disabled somehow, user cancel manully?");
	}
	// mutex_unlock(&data->pwm_mutex);
	return HRTIMER_NORESTART;
}

// This function set MODE GPIOs to proper values and pull up the RESET pin.
// And then switch the MODE3 to PWM mode.
static ssize_t config_step_mode_locked(struct device *dev, int mode) {
	struct sgm42622b_data *data = dev_get_drvdata(dev);
	int dir, ret;
	const static u8 selections[9] = { 0x0, 0x5, 0xA, 0x7, 0xF, 0x2, 0xB, 0x1, 0x9 };
	u8 selection = selections[ilog2(mode)];
	DECLARE_BITMAP(value_bitmap, 4);
	bitmap_set_value8(value_bitmap, selection, 0);

	// Read current DIR config
	dir = gpiod_get_value_cansleep(data->mode_gpios->desc[3]);

	// Pull down RESET
	gpiod_set_value_cansleep(data->reset_gpio, 0);
	dev_info(dev, "reset pull down");

	// Switch MODE3 to GPIO mode
	ret = pinctrl_select_state(data->pinctrl, data->pinctrl_gpio);
	if (ret < 0) {
		dev_err(dev, "failed to select pinctrl to gpio: %pe", ERR_PTR(ret));
		return ret;
	}
	dev_info(dev, "selected mode3 to be gpio");

	// Set modes
	ret = gpiod_set_array_value_cansleep(4, data->mode_gpios->desc, data->mode_gpios->info, value_bitmap);
	if (ret < 0) {
		dev_err(dev, "failed to set mode gpios: %pe", ERR_PTR(ret));
		return ret;
	}

	// Pull up RESET
	udelay(2); // t_MODEsu
	gpiod_set_value_cansleep(data->reset_gpio, 1);
	udelay(200); // t_MODEho
	dev_info(dev, "reset pull up");

	// MODE1 and MODE2 cannot be both 0
	// (except in full-step-mode)
	if (mode != 1 && (selection & 0b11) == 0) {
		// Set MODE1 to 1
		gpiod_set_value_cansleep(data->mode_gpios->desc[0], 1);
	}

	data->step_mode = mode;

	// Select MODE3 to PWM mode
	ret = pinctrl_select_state(data->pinctrl, data->pinctrl_pwm);
	if (ret < 0) {
		dev_err(dev, "failed to select mode3 to pwm: %pe", ERR_PTR(ret));
		return ret;
	}
	dev_info(dev, "selected mode3 to be pwm");

	// Restore DIR config
	ndelay(200); // t_DIRsu
	gpiod_set_value_cansleep(data->mode_gpios->desc[3], dir);
	ndelay(200); // t_DIRho
	return 0;
}

static ssize_t enable_show(struct device *dev, struct device_attribute *attr, char *buf) {
	struct sgm42622b_data *data = dev_get_drvdata(dev);
	int val;
	device_lock(dev);
	val = data->enabled;
	device_unlock(dev);
	return snprintf(buf, PAGE_SIZE-1, "%d\n", val);
}

static ssize_t enable_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count) {
	struct sgm42622b_data *data = dev_get_drvdata(dev);
	int ret;
	bool val;
	ret = kstrtobool(buf, &val);
	if (ret != 0) {
		return ret;
	}

	device_lock(dev);
	if (data->enabled == val) {
		dev_info(dev, "already %s, no work to do", data->enabled ? "enabled" : "disabled");
		goto unlock;
	}

	if (val) {
		// power on
		ret = regulator_enable(data->vbst_moto);
		if (ret < 0) {
			dev_err(dev, "failed to enable regulator: %pe", ERR_PTR(ret));
			goto unlock;
		}
		// config step mode
		ret = config_step_mode_locked(dev, data->step_mode);
		if (ret < 0) {
			dev_err(dev, "failed to set step mode: %pe", ERR_PTR(ret));
			goto unlock;
		}
		// enable
		gpiod_set_value_cansleep(data->enable_gpio, 1);
	} else {
		// disable
		gpiod_set_value_cansleep(data->enable_gpio, 0);
		// stand by
		gpiod_set_value_cansleep(data->reset_gpio, 0);
		// power off
		int ret = regulator_disable(data->vbst_moto);
		if (ret < 0) {
			dev_err(dev, "remove: failed to disable regulator: %pe", ERR_PTR(ret));
			goto unlock;
		}
	}
	dev_info(dev, "set enable: %d", val);
	data->enabled = val;
unlock:
	device_unlock(dev);
	return ret < 0 ? ret : count;
}

static ssize_t pps_show(struct device *dev, struct device_attribute *attr, char *buf) {
	struct sgm42622b_data *data = dev_get_drvdata(dev);
	int pps;
	device_lock(dev);
	pps = data->pps;
	device_unlock(dev);
	return snprintf(buf, PAGE_SIZE-1, "%d\n", pps);
}

static ssize_t pps_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count) {
	struct sgm42622b_data *data = dev_get_drvdata(dev);
	int pps, ret;
	ret = kstrtoint(buf, 10, &pps);
	if (ret != 0) {
		return ret;
	}
	device_lock(dev);
	data->pps = pps;
	dev_info(dev, "set pps to %d", pps);
	device_unlock(dev);
	return count;
}

static ssize_t step_mode_show(struct device *dev, struct device_attribute *attr, char *buf) {
	struct sgm42622b_data *data = dev_get_drvdata(dev);
	int step_mode;
	device_lock(dev);
	step_mode = data->step_mode;
	device_unlock(dev);
	return snprintf(buf, PAGE_SIZE-1, "%d\n", step_mode);
}

static ssize_t step_mode_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count) {
	struct sgm42622b_data *data = dev_get_drvdata(dev);
	// Step mode selection table
	int val, ret;

	ret = kstrtoint(buf, 10, &val);
	if (ret != 0) {
		return ret;
	}

	// Check if step mode value supported
	if (val < 1 || val > 256 || !is_power_of_2(val)) {
		dev_err(dev, "unsupported step mode: 1/%d", val);
		gpiod_set_value(data->reset_gpio, 1);
		return -EINVAL;
	}
	dev_info(dev, "setting step mode to %d", val);

	device_lock(dev);
	mutex_lock(&data->pwm_mutex);

	// Make sure the timer is not running
	if (hrtimer_cancel(&data->timer)) {
		dev_warn(dev, "stopping STCK because step mode is going to be reset");
		wake_unlock(&data->wake_lock);
	}

	// Check is pwm running
	if (data->stck_pwm_state.enabled) {
		data->stck_pwm_state.enabled = false;
		ret = pwm_apply_state(data->stck_pwm, &data->stck_pwm_state);
		if (ret != 0) {
			dev_err(dev, "failed to apply pwm state: %pe", ERR_PTR(ret));
			goto unlock; // TODO: Should we revert data->stck_pwm_state.enabled?
		}
	}

	ret = config_step_mode_locked(dev, val);

unlock:
	mutex_unlock(&data->pwm_mutex);
	device_unlock(dev);
	return ret < 0 ? ret : count;
}

static ssize_t steps_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count) {
	struct sgm42622b_data *data = dev_get_drvdata(dev);
	ktime_t duration;
	u64 val = 0;
	int ret;

	ret = kstrtou64(buf, 10, &val);
	if (ret != 0) {
		return ret;
	}
	dev_info(dev, "set steps to %llu", val);
	// TODO: check val upper bound

	device_lock(dev);
	mutex_lock(&data->pwm_mutex);

	if (hrtimer_cancel(&data->timer)) {
		dev_warn(dev, "previous timer is cancelled");
		wake_unlock(&data->wake_lock);
	}

	if (val > 0) {
		val *= data->step_mode;
		data->stck_pwm_state.period = 1000000000 / (data->pps * data->step_mode);
		data->stck_pwm_state.duty_cycle = data->stck_pwm_state.period / 2;
#ifdef CONFIG_PWM_ROCKCHIP_ONESHOT
		data->stck_pwm_state.oneshot_count = val <= 256 ? val : 0;
#endif
		data->stck_pwm_state.enabled = true;
	} else {
		data->stck_pwm_state.enabled = false;
	}

	dev_info(dev, "pluse %llu, period: %llu", val, data->stck_pwm_state.period);
	duration = ns_to_ktime(val * data->stck_pwm_state.period);

	ret = pwm_apply_state(data->stck_pwm, &data->stck_pwm_state);
	if (ret != 0) {
		dev_err(dev, "failed to apply pwm state: %pe", ERR_PTR(ret));
		goto unlock; // TODO: maintains data->stck_pwm_state.enabled values
	}

	if (val > 0) {
		hrtimer_start(&data->timer, duration, HRTIMER_MODE_REL);
		wake_lock(&data->wake_lock);
	}

unlock:
	mutex_unlock(&data->pwm_mutex);
	device_unlock(dev);
	return ret < 0 ? ret : count;
}

static ssize_t dir_show(struct device *dev, struct device_attribute *attr, char *buf) {
	struct sgm42622b_data *data = dev_get_drvdata(dev);
	int val;
	// Read MODE4
	device_lock(dev);
	val = gpiod_get_value_cansleep(data->mode_gpios->desc[3]);
	device_unlock(dev);

	dev_info(dev, "get dir: %d", val);
	return snprintf(buf, PAGE_SIZE-1, "%d\n", val);
}

static ssize_t dir_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count) {
	struct sgm42622b_data *data = dev_get_drvdata(dev);
	int ret;
	bool val;
	ret = kstrtobool(buf, &val);
	if (ret != 0) {
		return ret;
	}
	dev_info(dev, "set dir: %d", val);

	// Set MODE4
	device_lock(dev);
	ndelay(200); // t_DIRsu
	gpiod_set_value_cansleep(data->mode_gpios->desc[3], val);
	ndelay(200); // t_DIRho
	device_unlock(dev);

	return count;
}

static DEVICE_ATTR_RW(enable);
static DEVICE_ATTR_RW(pps);
static DEVICE_ATTR_RW(step_mode);
static DEVICE_ATTR_WO(steps);
static DEVICE_ATTR_RW(dir);

static struct attribute *sgm42622b_attrs[] = {
	&dev_attr_enable.attr,
	&dev_attr_pps.attr,
	&dev_attr_step_mode.attr,
	&dev_attr_steps.attr,
	&dev_attr_dir.attr,
	NULL,
};

static struct attribute_group sgm42622b_attr_group = {
	.attrs = sgm42622b_attrs,
};

static int sgm42622b_probe(struct platform_device *pdev) {
	struct sgm42622b_data *data;
	int ret;

	dev_info(&pdev->dev, "sgm42622b probe");

	// Init data struct
	data = devm_kzalloc(&pdev->dev, sizeof(struct sgm42622b_data), GFP_KERNEL);
	if (!data) {
		dev_err(&pdev->dev, "probe: failed to allocate");
		return -ENOMEM;
	}
	data->step_mode = 1;
	data->pps = 2000;
	hrtimer_init(&data->timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	data->timer.function = hrtimer_function;
	data->enabled = false;
	mutex_init(&data->pwm_mutex);

	// Request boost regulator
	data->vbst_moto = devm_regulator_get(&pdev->dev, "vbstmoto");
	if (IS_ERR(data->vbst_moto)) {
		dev_err(&pdev->dev, "probe: failed to get regulator: %pe", data->vbst_moto);
		return PTR_ERR(data->vbst_moto);
	}
	dev_info(&pdev->dev, "probe: requested regulator");

	// Request pinctrl
	data->pinctrl = devm_pinctrl_get(&pdev->dev);
	if (IS_ERR(data->pinctrl)) {
		dev_err(&pdev->dev, "probe: failed to get pinctrl: %pe", data->pinctrl);
		return PTR_ERR(data->pinctrl);
	}
	data->pinctrl_gpio = pinctrl_lookup_state(data->pinctrl, "setup");
	if (IS_ERR(data->pinctrl_gpio)) {
		dev_err(&pdev->dev, "probe: failed to get pinctrl-default: %pe", data->pinctrl_gpio);
		return PTR_ERR(data->pinctrl_gpio);
	}
	data->pinctrl_pwm = pinctrl_lookup_state(data->pinctrl, "default");
	if (IS_ERR(data->pinctrl_pwm)) {
		dev_err(&pdev->dev, "probe: failed to get pinctrl-active: %pe", data->pinctrl_pwm);
		return PTR_ERR(data->pinctrl_pwm);
	}
	dev_info(&pdev->dev, "probe: requested pinctrl");

	// Request PWM
	ret = pinctrl_select_state(data->pinctrl, data->pinctrl_pwm);
	if (ret < 0) {
		dev_err(&pdev->dev, "failed to select pinctrl to pwm: %d", ret);
		return ret;
	}
	data->stck_pwm = devm_pwm_get(&pdev->dev, "stck");
	if (IS_ERR(data->stck_pwm)) {
		dev_err(&pdev->dev, "probe: failed to get pwm: %pe", data->stck_pwm);
		return PTR_ERR(data->stck_pwm);
	}
	pwm_init_state(data->stck_pwm, &data->stck_pwm_state);
	data->stck_pwm_state.enabled = false;
	dev_info(&pdev->dev, "probe: requested stck-pwm");

	// Request GPIOs
	data->mode_gpios = devm_gpiod_get_array(&pdev->dev, "mode", GPIOD_OUT_LOW);
	if (IS_ERR(data->mode_gpios)) {
		dev_err(&pdev->dev, "probe: failed to get mode gpios: %pe", data->mode_gpios);
		return PTR_ERR(data->mode_gpios);
	}
	data->reset_gpio = devm_gpiod_get(&pdev->dev, "reset", GPIOD_OUT_LOW);
	if (IS_ERR(data->reset_gpio)) {
		dev_err(&pdev->dev, "probe: failed to get reset gpio: %pe", data->reset_gpio);
		return PTR_ERR(data->reset_gpio);
	}
	data->enable_gpio = devm_gpiod_get(&pdev->dev, "enable", GPIOD_OUT_LOW);
	if (IS_ERR(data->enable_gpio)) {
		dev_err(&pdev->dev, "probe: failed to get enable gpio: %pe", data->enable_gpio);
		return PTR_ERR(data->enable_gpio);
	}
	data->fault_gpio = devm_gpiod_get(&pdev->dev, "fault", GPIOD_IN);
	if (IS_ERR(data->fault_gpio)) {
		dev_err(&pdev->dev, "probe: failed to get falut gpio: %pe", data->fault_gpio);
		return PTR_ERR(data->fault_gpio);
	}
	dev_info(&pdev->dev, "probe: requested GPIOs");

	// Finish probe
	platform_set_drvdata(pdev, data);

	ret = sysfs_create_group(&pdev->dev.kobj, &sgm42622b_attr_group);
	if (ret < 0) {
		dev_err(&pdev->dev, "probe: failed to create sysfs group: %pe", ERR_PTR(ret));
		return ret;
	}
	dev_info(&pdev->dev, "probe: created sysfs attributes");

	// Init wake_lock
	wake_lock_init(&data->wake_lock, WAKE_LOCK_SUSPEND, "sgm42622b-wakelock");

	return 0;
}

static int sgm42622b_remove(struct platform_device *pdev) {
	struct sgm42622b_data *data = platform_get_drvdata(pdev);
	int ret = regulator_disable(data->vbst_moto);
	if (ret < 0) {
		dev_err(&pdev->dev, "remove: failed to disable regulator: %pe", ERR_PTR(ret));
	}
	hrtimer_cancel(&data->timer);
	sysfs_remove_group(&pdev->dev.kobj, &sgm42622b_attr_group);
	wake_lock_destroy(&data->wake_lock);
	return ret;
}

static const struct of_device_id sgm42622b_of_match[] = {
	{ .compatible = "sgmicro,sgm42622b" },
	{ }
};

MODULE_DEVICE_TABLE(of, sgm42622b_of_match);

static struct platform_driver sgm42622b_driver = {
	.probe		= sgm42622b_probe,
	.remove     = sgm42622b_remove,
	.driver		= {
		.name		= "sgm42622b",
		.of_match_table	= of_match_ptr(sgm42622b_of_match),
	},
};

module_platform_driver(sgm42622b_driver);

MODULE_AUTHOR("JunDao Chen");
MODULE_DESCRIPTION("SGM42622B Low Voltage Stepper Motor Driver Driver");
MODULE_LICENSE("GPL");
MODULE_ALIAS("platform:sgm42622");
