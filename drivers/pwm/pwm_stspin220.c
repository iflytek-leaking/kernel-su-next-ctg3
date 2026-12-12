#include <linux/gpio/consumer.h>
#include <linux/gpio.h>
#include <linux/of_gpio.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/platform_device.h>
#include <linux/fb.h>
#include <linux/backlight.h>
#include <linux/err.h>
#include <linux/pwm.h>
#include <linux/backlight.h>
#include <linux/regulator/consumer.h>
#include <linux/slab.h>
#include <linux/delay.h>
#include <linux/kthread.h>
#include <linux/hrtimer.h>
#include <linux/wakelock.h>

enum motor_pwm_mode {
	MOTOR_PWM_STOP,
	MOTOR_PWM_FAST
};

struct pwm_bl_data {
	struct pwm_device	*pwm;
	struct regulator *avdd;
	struct regulator *avddsdio;
	unsigned int reset_gpio;
	unsigned int motoen_gpio;
	unsigned int mode1_gpio;
	unsigned int mode2_gpio;
	unsigned int dir_gpio;
	unsigned int pwmen_gpio;
	unsigned int fault_gpio;
	unsigned int pwm_gpio;
	unsigned int other_gpio;
};

#define PWM_STEP 2656 //(265/0.096)

struct pwm_bl_data *ddata;
struct kobject *pwm_stspin220_node_obj = NULL;
static struct hrtimer task_pwm_timer;

struct wake_lock wakelock;

static void motor_resume(struct pwm_bl_data *data);
static void motor_suspend(struct pwm_bl_data *data);

static int motor_mode=0;
static int motor_ison=0;
static int front_camera_ison=0;
static enum motor_pwm_mode pwmmode;

static unsigned long UP_TO_TOP_TIME = 0;
#ifdef CONFIG_MOTOR_STSPIN220_CYCLE_NS_100000
static u64 pwm_cycle_ns = 100000;
#else
static u64 pwm_cycle_ns = 125000;
#endif


enum motor_control_type {
	MOTOR_CONTROL_STOP = 0,
	MOTOR_CONTROL_UP_TO_TOP,
	MOTOR_CONTROL_BACK_TOP_TO_HOME,
	MOTOR_CONTROL_END_STOP
};
static enum motor_control_type motor_control_mode;

static int trip_mode = 0;

static void init_time(void)
{
	unsigned long fast_cycle_ns;
	//	unsigned long slow_cycle_ns;
	fast_cycle_ns = pwm_cycle_ns;
	UP_TO_TOP_TIME = PWM_STEP*4*fast_cycle_ns;
}

static void pwm_start_fast(struct pwm_bl_data *data)
{
	struct pwm_state state;
	int ret;

	pwmmode = MOTOR_PWM_FAST;
	pwm_get_state(data->pwm, &state);
	state.polarity = PWM_POLARITY_NORMAL;
	state.period = pwm_cycle_ns;
	state.duty_cycle = state.period/2; //50%pwm
	state.enabled = true;

	ret = pwm_apply_state(data->pwm, &state);

	return ;
}

static int pwm_stspin220_init_step(void *sdata)
{

	struct pwm_bl_data *data = sdata;

	int pwm_time = 0;
	pwm_time = 11;
	motor_ison = 1;
	gpio_direction_output(data->motoen_gpio,1);
	mdelay(pwm_time);
	gpio_direction_output(data->motoen_gpio,0);
	motor_ison = 0;
	return 0;
}

static void pwm_stspin220_power_off(struct pwm_bl_data *data)
{

	struct pwm_state state;
	int ret;

	motor_ison = 0;
	gpio_direction_output(data->motoen_gpio,0);

}

static int pwm_stspin220_power_on(void *sdata)
{
	struct pwm_bl_data *data = sdata;
	u64 delay_time = 0;

	while(1)
	{
		if(pwmmode == MOTOR_PWM_STOP)
		{
			gpio_direction_output(ddata->motoen_gpio,0);
			motor_ison = 0;
			break;
		}

		if(motor_control_mode == MOTOR_CONTROL_STOP)
		{
			pwmmode = MOTOR_PWM_STOP;
			gpio_direction_output(data->motoen_gpio,0);
			break;
		}

		if(delay_time>3000000)
		{
			pr_err(" pwm_stspin220_power_on timer out");
			pwmmode = MOTOR_PWM_STOP;
			gpio_direction_output(data->motoen_gpio,0);

			break;

		}
		udelay(1);
		delay_time++;
	}

	delay_time = 0;
	while(1)
	{

		if(pwmmode == MOTOR_PWM_STOP)
		{
			gpio_direction_output(ddata->motoen_gpio,0);
			motor_ison = 0;
			break;
		}

		udelay(1);
		delay_time++;
		if(delay_time>3000000)
		{
			pwmmode = MOTOR_PWM_STOP;
			gpio_direction_output(data->motoen_gpio,0);
			break;
		}

	}

	return 0;
}


static int start_pwm_init(struct pwm_bl_data *data)
{
	struct task_struct *init_thrd;
	/* create and run update thread */
	init_thrd = kthread_run(pwm_stspin220_power_on,
			data, "stspin220_pwm_init_thread");
	if (IS_ERR_OR_NULL(init_thrd)) {
		pr_err("Failed to create update thread:%ld",PTR_ERR(init_thrd));
		return -EFAULT;
	}
	return 0;
}


static void stspin220_io_direction_set(struct pwm_bl_data *data)
{
	//set 1/4 th step

	struct pwm_state state;

	pwm_get_state(data->pwm, &state);
	state.polarity = PWM_POLARITY_NORMAL;
	state.enabled = true;
	state.period = pwm_cycle_ns;
	state.duty_cycle = 0;
	pwm_apply_state(data->pwm, &state);

	mdelay(1);
	pwm_get_state(data->pwm, &state);
	state.polarity = PWM_POLARITY_NORMAL;
	state.period = pwm_cycle_ns;
	state.enabled = false;
	state.duty_cycle = 0;
	pwm_apply_state(data->pwm, &state);
	mdelay(1);

	gpio_direction_output(data->pwmen_gpio,0);
	gpio_direction_output(data->dir_gpio,0);
	gpio_direction_output(data->reset_gpio,0);
	gpio_direction_output(data->pwmen_gpio,1);
	udelay(2000);
	gpio_direction_output(data->motoen_gpio,0);
	gpio_direction_output(data->reset_gpio,0);
	gpio_direction_output(data->mode1_gpio,0);
	gpio_direction_output(data->mode2_gpio,1);
	gpio_direction_output(data->dir_gpio,1);
	udelay(1000);
	gpio_direction_output(data->reset_gpio,1);
	udelay(1000);

}

#ifdef CONFIG_OF
static int pwm_stspin220_parse_dt(struct device *dev,
		struct pwm_bl_data *data)
{
	struct device_node *node = dev->of_node;
	int r;

	if (!node)
		return -ENODEV;

	memset(data, 0, sizeof(*data));
	r = of_get_named_gpio(node, "reset-gpios", 0);
	if (r < 0) {
		return -EINVAL;
	}
	data->reset_gpio = r;

	r = of_get_named_gpio(node, "motoen-gpios", 0);
	if (r < 0) {
		return -EINVAL;
	}
	data->motoen_gpio = r;

	r = of_get_named_gpio(node, "mode1-gpios", 0);
	if (r < 0) {
		return -EINVAL;
	}
	data->mode1_gpio = r;

	r = of_get_named_gpio(node, "mode2-gpios", 0);
	if (r < 0) {
		return -EINVAL;
	}
	data->mode2_gpio = r;

	r = of_get_named_gpio(node, "dir-gpios", 0);
	if (r < 0) {
		return -EINVAL;
	}
	data->dir_gpio = r;

	r = of_get_named_gpio(node, "pwmen-gpios", 0);
	if (r < 0) {
		return -EINVAL;
	}
	data->pwmen_gpio = r;

	r = of_get_named_gpio(node, "fault-gpios", 0);
	if (r < 0) {
		return -EINVAL;
	}

	data->fault_gpio = r;

	r = of_get_named_gpio(node, "other-gpios", 0);
	if (r < 0) {
		printk("of_get_named_gpio other-gpios fail \n");
		return -EINVAL;
	}

	data->other_gpio = r;

	return 0;
}

static const struct of_device_id pwm_stspin220_of_match[] = {
	{ .compatible = "pwm-stspin220" },
	{ }
};

MODULE_DEVICE_TABLE(of, pwm_stspin220_of_match);
#else
static int pwm_stspin220_parse_dt(struct device *dev,
		struct pwm_bl_data *data)
{
	return -ENODEV;
}
#endif

static s32 stspin220_request_io_port(struct pwm_bl_data *data)
{
	s32 ret = 0;

	ret = gpio_request(data->reset_gpio, "PWM_RST");
	if (ret < 0) {
		ret = -ENODEV;
	}

	ret = gpio_request(data->motoen_gpio, "MOTO_EN");
	if (ret < 0) {
		ret = -ENODEV;
	}
	ret = gpio_request(data->mode1_gpio, "PWM_MODE1");
	if (ret < 0) {
		ret = -ENODEV;
		return ret;
	}

	ret = gpio_request(data->mode2_gpio, "PWM_MODE2");
	if (ret < 0) {
		ret = -ENODEV;
		return ret;
	}

	ret = gpio_request(data->dir_gpio, "PWM_DIR");
	if (ret < 0) {
		ret = -ENODEV;
		return ret;
	}

	ret = gpio_request(data->pwmen_gpio, "PWM_POWEREN");
	if (ret < 0) {
		ret = -ENODEV;
		return ret;
	}

	ret = gpio_request(data->fault_gpio, "PWM_FAULT");
	if (ret < 0) {
		ret = -ENODEV;
		return ret;
	}

	ret = gpio_request(data->other_gpio, "OTHER_GPIO");
	if (ret < 0) {

		printk("gpio_request other_gpio fail \n");
		ret = -ENODEV;
		return ret;
	}
	gpio_direction_input(data->other_gpio);
	gpio_direction_output(data->mode1_gpio,0);
	gpio_direction_output(data->mode2_gpio,1);

	return ret;
}

static enum hrtimer_restart task_pwm_timer_func(struct hrtimer *timer)
{

	switch (motor_control_mode) {

		case MOTOR_CONTROL_UP_TO_TOP:
			pwmmode = MOTOR_PWM_STOP;
			break;
		case MOTOR_CONTROL_BACK_TOP_TO_HOME:
			pwmmode = MOTOR_PWM_STOP;
			break;
		case MOTOR_CONTROL_END_STOP:
			gpio_direction_output(ddata->motoen_gpio,0);
			pwmmode = MOTOR_PWM_STOP;
			break;
		default:
			pwmmode = MOTOR_PWM_STOP;
			break;
	}

	return HRTIMER_NORESTART;
}


static ssize_t stspin220_node_show(struct kobject *kobj,
		struct kobj_attribute *attr, char *buf)
{
	return 0;
}

/*
   0  stop
   1  up to top
   2  top back to home
   5  up 0.1mm
   6  resume
   7  suspend
   */
static ssize_t stspin220_node_store(struct kobject *kobj,
		struct kobj_attribute *attr, const char *buf, size_t count)
{
	struct pwm_bl_data *data = ddata;

	pr_err(" wbwmotor wbw  stspin220_node_store:%d",buf[0]);

	if (buf[0] == '0') {
		motor_control_mode = MOTOR_CONTROL_STOP;
		if (hrtimer_active(&task_pwm_timer))
		{
			hrtimer_cancel(&task_pwm_timer);
		}

		pwm_stspin220_power_off(data);

	} else if (buf[0] == '1') {
		motor_control_mode = MOTOR_CONTROL_UP_TO_TOP;
		gpio_direction_output(data->dir_gpio,0);
		hrtimer_cancel(&task_pwm_timer);
		motor_ison = 1;
		gpio_direction_output(data->motoen_gpio,1);
		pwm_start_fast(data);
		start_pwm_init(data);

		hrtimer_start(&task_pwm_timer, ktime_set(UP_TO_TOP_TIME/1000000000, (UP_TO_TOP_TIME)%1000000000), HRTIMER_MODE_REL);

	} else if (buf[0] == '2') {
		motor_control_mode = MOTOR_CONTROL_BACK_TOP_TO_HOME;
		gpio_direction_output(data->dir_gpio, 1);
		hrtimer_cancel(&task_pwm_timer);
		motor_ison = 1;
		gpio_direction_output(data->motoen_gpio,1);
		pwm_start_fast(data);
		start_pwm_init(data);
		hrtimer_start(&task_pwm_timer, ktime_set(UP_TO_TOP_TIME/1000000000, UP_TO_TOP_TIME%1000000000), HRTIMER_MODE_REL);

	}else if (buf[0] == '5') {
		int cmd, steps;
#ifdef CONFIG_MOTOR_STSPIN220_CYCLE_NS_100000
		u64 period = 100000;
#else
		u64 period = 125000;
#endif
		int n = sscanf(buf, "%d %d %d", &cmd, &steps, &period);
		if (n == 3) {
			pwm_cycle_ns = period;
		}
		gpio_direction_output(data->dir_gpio, steps > 0 ? 0 : 1);
		motor_control_mode = MOTOR_CONTROL_BACK_TOP_TO_HOME;
		if (steps < 0)
			steps = -steps;
		long long t = steps * pwm_cycle_ns * 4;
		hrtimer_cancel(&task_pwm_timer);
		motor_ison = 1;
		gpio_direction_output(data->motoen_gpio,1);
		pwm_start_fast(data);
		start_pwm_init(data);
		hrtimer_start(&task_pwm_timer, ktime_set(t/1000000000, t%1000000000), HRTIMER_MODE_REL);
	}else if (buf[0] == '6') {
		motor_resume(data);
	}else if (buf[0] == '7') {
		motor_suspend(data);
	}
	return count;
}


static ssize_t motor_node_show(struct kobject *kobj,
		struct kobj_attribute *attr, char *buf)
{

	return sprintf(buf, "%d\n",motor_mode);
}

static ssize_t motor_node_store(struct kobject *kobj,
		struct kobj_attribute *attr, const char *buf, size_t count)
{

	if (buf[0] == '0')
		motor_mode = 0;
	if (buf[0] == '1')
		motor_mode = 1;
	if (buf[0] == '2')
		motor_mode = 2;
	if (buf[0] == '3')
		motor_mode = 3;
	if (buf[0] == '4')
		motor_mode = 4;
	pr_err(" wbwmotor wbw  motor_node_store:=%d  buf[0]=%d",motor_mode,buf[0]);
	return count;
}


static ssize_t motor_status_show(struct kobject *kobj,
		struct kobj_attribute *attr, char *buf)
{

	return sprintf(buf, "%d\n",motor_ison);
}


static ssize_t motor_status_store(struct kobject *kobj,
		struct kobj_attribute *attr, const char *buf, size_t count)
{

	return count;
}

static ssize_t front_camera_show(struct kobject *kobj,
		struct kobj_attribute *attr, char *buf)
{

	return sprintf(buf, "%d\n",front_camera_ison);
}


static ssize_t front_camera_store(struct kobject *kobj,
		struct kobj_attribute *attr, const char *buf, size_t count)
{

	if (buf[0] == '0')
		front_camera_ison = 0;
	else
		front_camera_ison = 1;

	return count;
}

static ssize_t trip_show(struct kobject *kobj,
		struct kobj_attribute *attr, char *buf)
{

	return sprintf(buf, "%d\n",trip_mode);
}

static ssize_t trip_store(struct kobject *kobj,
		struct kobj_attribute *attr, const char *buf, size_t count)
{

	switch (buf[0])
	{
		case '0':
			trip_mode = 0;
			break;
		case '1':
			trip_mode = 1;
			break;
		case '2':
			trip_mode = 2;
			break;
		case '3':
			trip_mode = 3;
			break;
		case '4':
			trip_mode = 4;
			break;
		case '5':
			trip_mode = 5;
			break;
		default:
			trip_mode = 0;
			break;
	}

	return count;
}

static ssize_t motor_lock_show(struct kobject *kobj,
		struct kobj_attribute *attr, char *buf)
{
	return 0;
}

static ssize_t motor_lock_store(struct kobject *kobj,
		struct kobj_attribute *attr, const char *buf, size_t count)
{

	switch (buf[0])
	{
		case '0':
			wake_unlock(&wakelock);
			break;

		case '1':
			wake_lock(&wakelock);
			break;
		default:
			break;
	}
	return count;
}

static struct kobj_attribute dev_attr_stspin220_node =
__ATTR(pwm_stspin220_node, 0644, stspin220_node_show, stspin220_node_store);
static struct kobj_attribute dev_attr_motor_node =
__ATTR(motor_node, 0664, motor_node_show, motor_node_store);
static struct kobj_attribute dev_attr_motor_status =
__ATTR(motor_status, 0664, motor_status_show, motor_status_store);
static struct kobj_attribute dev_attr_front_camera_status =
__ATTR(front_camera_status, 0664, front_camera_show, front_camera_store);
static struct kobj_attribute dev_attr_trip =
__ATTR(trip, 0664, trip_show, trip_store);
static struct kobj_attribute dev_attr_motor_lock =
__ATTR(motor_lock, 0664, motor_lock_show, motor_lock_store);



static struct attribute *stspin220_node_attrs[] = {
	&dev_attr_stspin220_node.attr,
	&dev_attr_motor_node.attr,
	&dev_attr_motor_status.attr,
	&dev_attr_front_camera_status.attr,
	&dev_attr_trip.attr,
	&dev_attr_motor_lock.attr,
	NULL,
};

static struct attribute_group stspin220_node_attr_group = {
	.attrs = stspin220_node_attrs,
};

static int stspin220_node(void)
{
	int err;
	struct kobject *sys_kobj=NULL;

	pwm_stspin220_node_obj = kobject_create_and_add("stspin220", sys_kobj);
	err = sysfs_create_group(pwm_stspin220_node_obj, &stspin220_node_attr_group);
	return err;
}

static void pwm_stspin220_gpio_free(struct pwm_bl_data *data)
{
	gpio_free(data->reset_gpio);
	gpio_free(data->motoen_gpio);
	gpio_free(data->mode1_gpio);
	gpio_free(data->mode2_gpio);
	gpio_free(data->dir_gpio);
	gpio_free(data->fault_gpio);
	gpio_free(data->pwmen_gpio);
}

static void motor_suspend(struct pwm_bl_data *data)
{
	struct pwm_state state;
	int ret;

	pwm_get_state(data->pwm, &state);
	state.polarity = PWM_POLARITY_NORMAL;
	state.period = pwm_cycle_ns;
	state.enabled = false;
	state.duty_cycle = 0;
	ret = pwm_apply_state(data->pwm, &state);
	if (ret) {
		return ;
	}

	gpio_direction_output(data->pwmen_gpio,0);
	gpio_direction_output(data->dir_gpio,0);
	gpio_direction_output(data->reset_gpio,0);

	return ;
}

static void motor_resume(struct pwm_bl_data *data)
{
	struct pwm_state state;
	int ret;

	stspin220_io_direction_set(data);

	return ;
}

static int pwm_stspin220_probe(struct platform_device *pdev)
{
	struct pwm_bl_data *data;
	struct pwm_state state;
	int ret;

	data = devm_kzalloc(&pdev->dev, sizeof(*data), GFP_KERNEL);
	if (!data) {
		ret = -ENOMEM;
		goto err_alloc;
	}

	ret = pwm_stspin220_parse_dt(&pdev->dev, data);
	if (ret < 0) {
		return ret;
	}
	data->pwm = devm_pwm_get(&pdev->dev, NULL);

	if (IS_ERR(data->pwm)) {
		ret = PTR_ERR(data->pwm);
		if (ret != -EPROBE_DEFER)
			goto err_alloc;
	}

	pwm_init_state(data->pwm, &state);

	ret = stspin220_request_io_port(data);
	if (ret < 0) {
		return ret;
	}
	init_time();

	ddata = data;

	hrtimer_init(&task_pwm_timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	task_pwm_timer.function = task_pwm_timer_func;

	ret = stspin220_node();

	motor_suspend(data);
	mdelay(1);
	motor_resume(data);
	wake_lock_init(&wakelock,WAKE_LOCK_SUSPEND,"motorlock");

	return 0;

err_alloc:
	pwm_stspin220_gpio_free(data);
	return ret;
}

static int pwm_stspin220_suspend(struct device *dev)
{
	printk(" %s %d ",__func__,__LINE__);

	motor_suspend(ddata);

	return 0;
}

static int pwm_stspin220_resume(struct device *dev)
{
	printk(" %s %d ",__func__,__LINE__);

	motor_resume(ddata);
	return 0;
}


const struct dev_pm_ops pwm_stspin220_pm_ops = {
	.suspend = pwm_stspin220_suspend,
	.resume  = pwm_stspin220_resume,
};


static struct platform_driver pwm_stspin220_driver = {
	.driver		= {
		.name		= "pwm-stspin220",
		.of_match_table	= of_match_ptr(pwm_stspin220_of_match),
		.pm = &pwm_stspin220_pm_ops,
	},
	.probe		= pwm_stspin220_probe,

};

module_platform_driver(pwm_stspin220_driver);

MODULE_DESCRIPTION("PWM based stspin220 Driver");
MODULE_LICENSE("GPL");
MODULE_ALIAS("platform:pwm-stspin220");
