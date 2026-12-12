// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Rockchip RK805 PMIC Power Key driver
 *
 * Copyright (c) 2017, Fuzhou Rockchip Electronics Co., Ltd
 * Copyright (C) 2023-2024, Anhui Yunshu Zhihui Technology Co., Ltd.
 *
 * Author: Joseph Chen <chenjh@rock-chips.com>
 */

#include <linux/errno.h>
#include <linux/init.h>
#include <linux/input.h>
#include <linux/interrupt.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#ifndef CONFIG_RK805_PWRKEY_NO_PANIC
#include <linux/kfifo.h>
#include <linux/workqueue.h>
#endif

#ifndef CONFIG_RK805_PWRKEY_NO_PANIC
struct pwrkey_pattern {
	u64 time_ns;
};
struct pattern_duration {
	u64 min;
	u64 max;
};

/*
 * If user press the power key by a certain pattern then trigger a panic.
 */
#define SHORT_PRESS_MIN 0UL
#define SHORT_PRESS_MAX 1000000000UL
#define LONG_PRESS_MIN 1000000000UL
#define LONG_PRESS_MAX 3000000000UL
#define PRESS_MAX_INTERVAL 1500000000UL
const struct pattern_duration crash_pattern[] = {
	{SHORT_PRESS_MIN, SHORT_PRESS_MAX},
	{LONG_PRESS_MIN, LONG_PRESS_MAX},
	{LONG_PRESS_MIN, LONG_PRESS_MAX},
	{SHORT_PRESS_MIN, SHORT_PRESS_MAX},
};
static struct delayed_work pwrkey_pattern_work;
static spinlock_t fifo_lock;
static struct kfifo pwrkey_fifo;

static bool is_pattern_stage_match(int cur_stage, u64 diff)
{
	if ((diff < crash_pattern[cur_stage].min) || (diff > crash_pattern[cur_stage].max))
		return false;

	return true;
}

static bool is_pattern_match(int ele_num)
{
	int i;
	static int stage;
	static u64 last_up_time;
	int arr_size = sizeof(crash_pattern) / sizeof(struct pattern_duration);

	for (i = 0; i < ele_num / 2; i++) {
		struct pwrkey_pattern pt_down;
		struct pwrkey_pattern pt_up;
		u64 diff;
		int len;

		len = kfifo_out_spinlocked(&pwrkey_fifo, &pt_down,
					   sizeof(struct pwrkey_pattern),
					   &fifo_lock);
		if (len != sizeof(struct pwrkey_pattern))
			pr_err("Get power key down from kfifo failed!\n");
		len = kfifo_out_spinlocked(&pwrkey_fifo, &pt_up,
					   sizeof(struct pwrkey_pattern),
					   &fifo_lock);
		if (len != sizeof(struct pwrkey_pattern))
			pr_err("Get power key up from kfifo failed!\n");
		/*
		 * If the duration between two key press is larger than
		 * PRESS_MAX_INTERVAL then reset the match stage
		 */
		if (pt_down.time_ns - last_up_time > PRESS_MAX_INTERVAL)
			stage = 0;

		last_up_time = pt_up.time_ns;
		if (pt_up.time_ns < pt_down.time_ns) {
			pr_err("Strange, down time is latter than up time,down=%llu,up=%llu\n",
				   pt_down.time_ns, pt_up.time_ns);
			stage = 0;
			continue;
		}

		diff = pt_up.time_ns - pt_down.time_ns;
		if (is_pattern_stage_match(stage, diff)) {
			if (stage == (arr_size - 1)) {
				stage = 0;
				return true;
			}
			stage++;
		} else {
			stage = 0;
		}
	}

	return false;
}

static void pwrkey_pattern_work_func(struct work_struct *work)
{
	unsigned long flags;
	bool is_pattern_trig = false;
	int ele_num;

	spin_lock_irqsave(&fifo_lock, flags);
	ele_num = kfifo_len(&pwrkey_fifo) / sizeof(struct pwrkey_pattern);
	spin_unlock_irqrestore(&fifo_lock, flags);

	is_pattern_trig = is_pattern_match(ele_num);

	if (is_pattern_trig)
		panic("User trigger panic by power key");
}

static void queue_pwrkey_pattern(int down_up)
{
	struct pwrkey_pattern pt;
	unsigned long flags;

	pt.time_ns = ktime_get_boottime_ns();
	spin_lock_irqsave(&fifo_lock, flags);

	if (!kfifo_is_full(&pwrkey_fifo))
		kfifo_in(&pwrkey_fifo, &pt, sizeof(struct pwrkey_pattern));
	spin_unlock_irqrestore(&fifo_lock, flags);
	if (down_up)
		schedule_delayed_work(&pwrkey_pattern_work, 0);
}
#endif

static irqreturn_t pwrkey_fall_irq(int irq, void *_pwr)
{
	struct input_dev *pwr = _pwr;

#ifndef CONFIG_RK805_PWRKEY_NO_PANIC
	queue_pwrkey_pattern(0);
#endif
	input_report_key(pwr, KEY_POWER, 1);
	input_sync(pwr);

	printk("rk806 power key pressed\n");
	return IRQ_HANDLED;
}

static irqreturn_t pwrkey_rise_irq(int irq, void *_pwr)
{
	struct input_dev *pwr = _pwr;

#ifndef CONFIG_RK805_PWRKEY_NO_PANIC
	queue_pwrkey_pattern(1);
#endif
	input_report_key(pwr, KEY_POWER, 0);
	input_sync(pwr);

	printk("rk806 power key released\n");
	return IRQ_HANDLED;
}

static int rk805_pwrkey_probe(struct platform_device *pdev)
{
	struct input_dev *pwr;
	int fall_irq, rise_irq;
	struct device_node *np;
	int err;

	np = of_get_child_by_name(pdev->dev.parent->of_node, "pwrkey");
	if (np && !of_device_is_available(np)) {
		dev_info(&pdev->dev, "device is disabled\n");
		return -EINVAL;
	}

	pwr = devm_input_allocate_device(&pdev->dev);
	if (!pwr) {
		dev_err(&pdev->dev, "Can't allocate power button\n");
		return -ENOMEM;
	}

	pwr->name = "rk805 pwrkey";
	pwr->phys = "rk805_pwrkey/input0";
	pwr->id.bustype = BUS_HOST;
	input_set_capability(pwr, EV_KEY, KEY_POWER);

	fall_irq = platform_get_irq(pdev, 0);
	if (fall_irq < 0)
		return fall_irq;

	rise_irq = platform_get_irq(pdev, 1);
	if (rise_irq < 0)
		return rise_irq;

	err = devm_request_any_context_irq(&pwr->dev, fall_irq,
					   pwrkey_fall_irq,
					   IRQF_TRIGGER_FALLING | IRQF_ONESHOT,
					   "rk805_pwrkey_fall", pwr);
	if (err < 0) {
		dev_err(&pdev->dev, "Can't register fall irq: %d\n", err);
		return err;
	}

	err = devm_request_any_context_irq(&pwr->dev, rise_irq,
					   pwrkey_rise_irq,
					   IRQF_TRIGGER_RISING | IRQF_ONESHOT,
					   "rk805_pwrkey_rise", pwr);
	if (err < 0) {
		dev_err(&pdev->dev, "Can't register rise irq: %d\n", err);
		return err;
	}

	err = input_register_device(pwr);
	if (err) {
		dev_err(&pdev->dev, "Can't register power button: %d\n", err);
		return err;
	}

	platform_set_drvdata(pdev, pwr);
	device_init_wakeup(&pdev->dev, true);

#ifndef CONFIG_RK805_PWRKEY_NO_PANIC
	INIT_DELAYED_WORK(&pwrkey_pattern_work, pwrkey_pattern_work_func);
	spin_lock_init(&fifo_lock);
	err = kfifo_alloc(&pwrkey_fifo, 32 * sizeof(struct pwrkey_pattern), GFP_KERNEL);
	if (err)
		dev_err(&pdev->dev, "Alloc kfifo failed\n");
#endif
	return 0;
}

static struct platform_driver rk805_pwrkey_driver = {
	.probe	= rk805_pwrkey_probe,
	.driver	= {
		.name = "rk805-pwrkey",
	},
};
module_platform_driver(rk805_pwrkey_driver);

MODULE_AUTHOR("Joseph Chen <chenjh@rock-chips.com>");
MODULE_DESCRIPTION("RK805 PMIC Power Key driver");
MODULE_LICENSE("GPL");
