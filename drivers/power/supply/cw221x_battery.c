// SPDX-License-Identifier: GPL-2.0
/*
 * Chrager driver for cw221x
 *
 * Copyright (c) 2022 Rockchip Electronics Co., Ltd.
 * Copyright (C) 2022-2026 Anhui Yunshu Zhihui Technology Co., Ltd.
 *
 * Author: Xu Shengfei <xsf@rock-chips.com>
 */
#include <linux/delay.h>
#include <linux/init.h>
#include <linux/i2c.h>
#include <linux/iio/consumer.h>
#include <linux/iio/iio.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/sizes.h>
#include <linux/time.h>
#include <linux/workqueue.h>

#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/vfs.h>
#include <linux/mount.h>
#include <linux/namei.h>
#include <linux/fs_struct.h>

/* Module parameters. */
static int debug;
module_param_named(debug, debug, int, 0644);
MODULE_PARM_DESC(debug, "Set to one to enable debugging messages.");

#define cw_printk(fmt, arg...)	\
	{	\
		if (debug)	\
			pr_info("FG_CW221X: %s-%d:" fmt, __func__, __LINE__, ##arg);	\
	}

#define CW_PROPERTIES "cw221X-bat"

#define REG_CHIP_ID		0x00
#define REG_VCELL_H		0x02
#define REG_VCELL_L		0x03
#define REG_SOC_INT		0x04
#define REG_SOC_DECIMAL		0x05
#define REG_TEMP		0x06
#define REG_MODE_CONFIG		0x08
#define REG_GPIO_CONFIG		0x0A
#define REG_SOC_ALERT		0x0B
#define REG_TEMP_MAX		0x0C
#define REG_TEMP_MIN		0x0D
#define REG_CURRENT_H		0x0E
#define REG_CURRENT_L		0x0F
#define REG_T_HOST_H		0xA0
#define REG_T_HOST_L		0xA1
#define REG_USER_CONF		0xA2
#define REG_CYCLE_H		0xA4
#define REG_CYCLE_L		0xA5
#define REG_SOH			0xA6
#define REG_IC_STATE		0xA7
#define REG_FW_VERSION		0xAB
#define REG_BAT_PROFILE		0x10

#define CONFIG_MODE_RESTART	0x30
#define CONFIG_MODE_ACTIVE	0x00
#define CONFIG_MODE_SLEEP	0xF0
#define CONFIG_UPDATE_FLG	0x80
#define IC_VCHIP_ID		0xA0
#define IC_READY_MARK		0x0C

#define GPIO_ENABLE_MIN_TEMP	0
#define GPIO_ENABLE_MAX_TEMP	0
#define GPIO_ENABLE_SOC_CHANGE		0
#define GPIO_SOC_IRQ_VALUE		0x0 /* 0x7F */
#define DEFINED_MAX_TEMP		45
#define DEFINED_MIN_TEMP		0

#define CWFG_NAME			"cw221X"
#define SIZE_OF_PROFILE			80

/* mhom rsense * 1000 for convenience calculation */
#define USER_RSENSE			1500

#define queue_delayed_work_time		5000
#define queue_start_work_time		50

#define CW_SLEEP_20MS			20
#define CW_SLEEP_10MS			10
#define CW_UI_FULL			100
#define COMPLEMENT_CODE_U16		0x8000
#define CW_SLEEP_100MS			100
#define CW_SLEEP_200MS			200
#define CW_SLEEP_COUNTS			50
#define CW_TRUE				1
#define CW_RETRY_COUNT			3
#define CW_VOL_UNIT			1000
#define CW_LOW_VOLTAGE_REF		2500
#define CW_LOW_VOLTAGE			3000
#define CW_LOW_VOLTAGE_STEP		10

#define CW221X_NOT_ACTIVE		1
#define CW221X_PROFILE_NOT_READY	2
#define CW221X_PROFILE_NEED_UPDATE	3

#define CW2215_MARK			0x80
#define CW2217_MARK			0x40
#define CW2218_MARK			0x00

#define CW_DEFAULT_BAT_CAP		(u32)(10 * 1000 * 1000)         //default battery full capacity on uAh

static unsigned char lf_config_profile_info[SIZE_OF_PROFILE] = {
	0x5A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xA0, 0xB2,
	0xC2, 0xCA, 0xC2, 0xBD, 0x9C, 0x5C, 0x38, 0xFF, 0xFF, 0xC4,
	0x86, 0x74, 0x60, 0x55, 0x4F, 0x4D, 0x4B, 0x80, 0xC0, 0xDB,
	0xCD, 0xD0, 0xCE, 0xD2, 0xD3, 0xD2, 0xD0, 0xCE, 0xC3, 0xD5,
	0xB9, 0xC9, 0xC5, 0xA3, 0x92, 0x8A, 0x80, 0x72, 0x63, 0x62,
	0x74, 0x90, 0xA6, 0x7E, 0x5F, 0x48, 0x80, 0x00, 0xAB, 0x10,
	0x00, 0xA1, 0xFB, 0x00, 0x00, 0x00, 0x64, 0x1E, 0xB1, 0x04,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4D,
};

static unsigned char gf_config_profile_info[SIZE_OF_PROFILE] = {
	0x5A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xBD, 0xA8,
	0xA7, 0xC2, 0xA6, 0xA0, 0xDE, 0xC9, 0xB8, 0xFF, 0xFF, 0xD3,
	0x8B, 0x76, 0x60, 0x52, 0x4C, 0x4A, 0x48, 0xC1, 0x9F, 0xDC,
	0x49, 0xE1, 0xD4, 0xD1, 0xD1, 0xCF, 0xCE, 0xCA, 0xC6, 0xC2,
	0xBD, 0xC2, 0xCA, 0xA7, 0x91, 0x88, 0x7D, 0x72, 0x65, 0x67,
	0x7C, 0x91, 0xA4, 0x85, 0x7C, 0x46, 0x20, 0x00, 0xAB, 0x10,
	0x00, 0xA2, 0x19, 0x00, 0x00, 0x00, 0x64, 0x21, 0xB1, 0x1E,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x97
};

struct cw_battery {
	struct i2c_client *client;
	struct device *dev;
	struct workqueue_struct *cwfg_workqueue;
	struct delayed_work battery_delay_work;

	struct power_supply *cw_bat;
	u8 *bat_profile;
	int chip_id;
	int voltage;
	int ic_soc_h;
	int ic_soc_l;
	int ui_soc;
	int temp;
	long cw_current;
	int cycle;
	int soh;
	int fw_version;
	int online_discharge_count;
	int batid_value;
	struct iio_channel *channel;
	/** battery full capacity uAh*/
	u32 max_cap;
	/* terminal current */
	u32 iterm;

	/** debug temp, valid range is -100~100*/
	int debug_temp;
	/** record log flag */
	int log_rec_flag;

	/** charger IC name, use to query charge status*/
	const char *charger_psy;
	const char *pump_psy;

	/** record cycle_count and calculate battery health state */
	int cycle_last_read;
	int record_cycle_flag;
	s64 cycle_curve_k;
	s64 cycle_curve_b;
	s64 bat_health;
	struct mutex cycle_lock;
};

/* CW221X iic read function */
static int cw_read(struct i2c_client *client,
		   unsigned char reg,
		   unsigned char buf[])
{
	int ret;

	ret = i2c_smbus_read_i2c_block_data(client, reg, 1, buf);
	if (ret < 0)
		dev_err(&client->dev, "IIC error %d\n", ret);

	return ret;
}

/* CW221X iic write function */
static int cw_write(struct i2c_client *client,
		    unsigned char reg,
		    unsigned char const buf[])
{
	int ret;

	ret = i2c_smbus_write_i2c_block_data(client, reg, 1, &buf[0]);
	if (ret < 0)
		dev_err(&client->dev, "IIC error %d\n", ret);

	return ret;
}

/* CW221X iic read word function */
static int cw_read_word(struct i2c_client *client,
			unsigned char reg,
			unsigned char buf[])
{
	unsigned char reg_val[2] = {0, 0};
	unsigned int temp_val_buff;
	unsigned int temp_val_second;
	int ret;

	ret = i2c_smbus_read_i2c_block_data(client, reg, 2, reg_val);
	if (ret < 0)
		dev_err(&client->dev, "IIC error %d\n", ret);
	temp_val_buff = (reg_val[0] << 8) + reg_val[1];

	msleep(CW_SLEEP_10MS);
	ret = i2c_smbus_read_i2c_block_data(client, reg, 2, reg_val);
	if (ret < 0)
		dev_err(&client->dev, "IIC error %d\n", ret);
	temp_val_second = (reg_val[0] << 8) + reg_val[1];

	if (temp_val_buff != temp_val_second) {
		msleep(CW_SLEEP_10MS);
		ret = i2c_smbus_read_i2c_block_data(client, reg, 2, reg_val);
		if (ret < 0) {
			dev_err(&client->dev, "IIC error %d\n", ret);
			return ret;
		}
	}

	buf[0] = reg_val[0];
	buf[1] = reg_val[1];

	return ret;
}

/* CW221X iic write profile function */
static int cw_write_profile(struct i2c_client *client, unsigned char const buf[])
{
	int ret;
	int i;

	for (i = 0; i < SIZE_OF_PROFILE; i++) {
		ret = cw_write(client, REG_BAT_PROFILE + i, &buf[i]);
		if (ret < 0) {
			dev_err(&client->dev, "IIC error %d\n", ret);
			return ret;
		}
	}

	return ret;
}

/*
 * CW221X Active function
 * The CONFIG register is used for the host MCU to configure the fuel gauge IC.
 * The default value is 0xF0, SLEEP and RESTART bits are set. To power up the IC,
 * the host MCU needs to write 0x30 to exit shutdown mode, and then write 0x00 to
 * restart the gauge to enter active mode. To reset the IC, the host MCU needs
 * to write 0xF0, 0x30 and 0x00 in sequence to this register to complete the
 * restart procedure. The CW221X will reload relevant parameters and settings and
 * restart SOC calculation. Note that the SOC may be a different value after reset
 * operation since it is a brand-new calculation based on the latest battery status.
 * CONFIG [3:0] is reserved. Don't do any operation with it.
 */
static int cw221X_active(struct cw_battery *cw_bat)
{
	unsigned char reg_val = CONFIG_MODE_RESTART;
	int ret;

	ret = cw_write(cw_bat->client, REG_MODE_CONFIG, &reg_val);
	if (ret < 0)
		return ret;
	msleep(CW_SLEEP_20MS); /* Here delay must >= 20 ms */

	reg_val = CONFIG_MODE_ACTIVE;
	ret = cw_write(cw_bat->client, REG_MODE_CONFIG, &reg_val);
	if (ret < 0)
		return ret;
	msleep(CW_SLEEP_10MS);

	return 0;
}

/*
 * CW221X Sleep function
 * The CONFIG register is used for the host MCU to configure the fuel gauge IC.
 * The default value is 0xF0,SLEEP and RESTART bits are set. To power up the IC,
 * the host MCU needs to write 0x30 to exit shutdown mode, and then write 0x00
 * to restart the gauge to enter active mode. To reset the IC, the host MCU needs
 * to write 0xF0, 0x30 and 0x00 in sequence to this register to complete the restart
 * procedure. The CW221X will reload relevant parameters and settings and restart SOC
 * calculation. Note that the SOC may be a different value after reset operation since
 * it is a brand-new calculation based on the latest battery status.
 * CONFIG [3:0] is reserved. Don't do any operation with it.
 */
static int cw221X_sleep(struct cw_battery *cw_bat)
{
	unsigned char reg_val = CONFIG_MODE_RESTART;
	int ret;

	ret = cw_write(cw_bat->client, REG_MODE_CONFIG, &reg_val);
	if (ret < 0)
		return ret;
	msleep(CW_SLEEP_20MS); /* Here delay must >= 20 ms */

	reg_val = CONFIG_MODE_SLEEP;
	ret = cw_write(cw_bat->client, REG_MODE_CONFIG, &reg_val);
	if (ret < 0)
		return ret;
	msleep(CW_SLEEP_10MS);

	return 0;
}

/*
 * The 0x00 register is an UNSIGNED 8bit read-only register. Its value is
 * fixed to 0xA0 in shutdown mode and active mode.
 */
static int cw_get_chip_id(struct cw_battery *cw_bat)
{
	unsigned char reg_val;
	int chip_id;
	int ret;

	ret = cw_read(cw_bat->client, REG_CHIP_ID, &reg_val);
	if (ret < 0)
		return ret;

	chip_id = reg_val; /* This value must be 0xA0! */
	pr_info("CW: chip_id = 0x%x\n", chip_id);
	cw_bat->chip_id = chip_id;

	return 0;
}

/*
 * The VCELL register(0x02 0x03) is an UNSIGNED 14bit read-only register that
 * updates the battery voltage continuously. Battery voltage is measured between
 * the VCELL pin and VSS pin, which is the ground reference. A 14bit
 * sigma-delta A/D converter is used and the voltage resolution is 312.5uV. (0.3125mV is *5/16)
 */
static int cw_get_voltage(struct cw_battery *cw_bat)
{
	unsigned char reg_val[2] = {0, 0};
	unsigned int voltage;
	int ret;

	ret = cw_read_word(cw_bat->client, REG_VCELL_H, reg_val);
	if (ret < 0)
		return ret;

	voltage = (reg_val[0] << 8) + reg_val[1];
	voltage = voltage * 5 / 16;
	cw_bat->voltage = voltage;

	return 0;
}

/*
 * The SOC register(0x04 0x05) is an UNSIGNED 16bit read-only register that indicates
 * the SOC of the battery. The SOC shows in % format, which means how much percent of
 * the battery's total available capacity is remaining in the battery now. The SOC can
 * intrinsically adjust itself to cater to the change of battery status,
 * including load, temperature and aging etc.
 * The high byte(0x04) contains the SOC in 1% unit which can be directly used if
 * this resolution is good enough for the application. The low byte(0x05) provides
 * more accurate fractional part of the SOC and its
 * LSB is (1/256) %.
 */
static int cw_get_capacity(struct cw_battery *cw_bat)
{
	unsigned char reg_val[2] = {0, 0};
	int ui_100 = CW_UI_FULL;
	int ui_soc;
	int soc_h;
	int soc_l;
	int ret;

	ret = cw_read_word(cw_bat->client, REG_SOC_INT, reg_val);

	if (ret < 0)
		return ret;
	soc_h = reg_val[0];
	soc_l = reg_val[1];
	ui_soc = ((soc_h * 256 + soc_l) * 100) / (ui_100 * 256);

	/* remainder = (((soc_h * 256 + soc_l) * 100 * 100) / (ui_100 * 256)) % 100; */
	if (ui_soc >= 100) {
		cw_printk("CW221x[%d]: UI_SOC = %d larger 100!\n", __LINE__, ui_soc);
		ui_soc = 100;
	}
	cw_bat->ic_soc_h = soc_h;
	cw_bat->ic_soc_l = soc_l;
	cw_bat->ui_soc = ui_soc;

	return 0;
}

/*
 * The TEMP register is an UNSIGNED 8bit read only register.
 * It reports the real-time battery temperature
 * measured at TS pin. The scope is from -40 to 87.5 degrees Celsius,
 * LSB is 0.5 degree Celsius. TEMP(C) = - 40 + Value(0x06 Reg) / 2
 */
static int cw_get_temp(struct cw_battery *cw_bat)
{
	unsigned char reg_val;
	int temp;
	int ret;

	ret = cw_read(cw_bat->client, REG_TEMP, &reg_val);
	if (ret < 0)
		return ret;

	temp = (int)reg_val * 10 / 2 - 400;
	cw_bat->temp = temp;

	//cw_bat->temp = 520;
	return 0;
}

/* get complement code function, unsigned short must be U16 */
static long get_complement_code(unsigned short raw_code)
{
	long complement_code;
	int dir;

	if (0 != (raw_code & COMPLEMENT_CODE_U16)) {
		dir = -1;
		raw_code =  (0xFFFF - raw_code) + 1;
	} else {
		dir = 1;
	}
	complement_code = (long)raw_code * dir;

	return complement_code;
}

/*
 * CURRENT is a SIGNED 16bit register(0x0E 0x0F) that reports current A/D converter
 * result of the voltage across the current sense resistor, 10mohm typical.
 * The result is stored as a two's complement value to show positive and negative current.
 * Voltages outside the minimum and maximum register values are reported as the
 * minimum or maximum value. The register value should be divided by the sense
 * resistance to convert to amperes. The value of the sense resistor determines
 * the resolution and the full-scale range of the current readings. The LSB of 0x0F
 * is (52.4/32768)uV for CW2215 and CW2217. The LSB of 0x0F is (125/32768)uV for CW2218.
 * The default value is 0x0000, stands for 0mA. 0x7FFF stands for the maximum charging
 * current and 0x8001 stands for the maximum discharging current.
 */
static int cw_get_current(struct cw_battery *cw_bat)
{
	unsigned char reg_val[2] = {0, 0};
	unsigned short current_reg; /* unsigned short must u16 */
	long long cw_current; /* use long long type to guarantee 8 bytes space */
	int ret;

	ret = cw_read_word(cw_bat->client, REG_CURRENT_H, reg_val);
	if (ret < 0)
		return ret;

	current_reg = (reg_val[0] << 8) + reg_val[1];
	cw_current = get_complement_code(current_reg);

	if (((cw_bat->fw_version & CW2215_MARK) != 0) || ((cw_bat->fw_version & CW2217_MARK) != 0))
		cw_current = cw_current * 1600 / USER_RSENSE;
	else if ((cw_bat->fw_version != 0) && ((cw_bat->fw_version & 0xC0) == CW2218_MARK))
		cw_current = cw_current * 3815 / USER_RSENSE;
	else {
		cw_bat->cw_current = 0;
		dev_err(cw_bat->dev, "error! cw221x firmware read error!\n");
	}

	cw_bat->cw_current = cw_current;

	return 0;
}

#define BATTERY_CYCLE_SAVE_DATA_LEN	2
#define BATTERY_CYCLE_TOTAL_INDEX	0
#define BATTERY_CYCLE_LAST_READ_INDEX	1
#define BATTERY_CYCLE_SUM_INDEX		BATTERY_CYCLE_SAVE_DATA_LEN

#define FULL_BATTERY_HEALTH		(100 * 1000)
#define MIN_ALLOW_BATTERY_HEALTH	(10 * 1000)

#define BATTERY_HEALTH_CLR_VAL		0x434c52	//ascII to CLR
#define VENDOR_DATA_PATH		"/mnt/vendor"
#define VENDOR_DRV_DATA_PATH		VENDOR_DATA_PATH "/drv_data"
#define BATTERY_CYCLE_FILE_PATH		VENDOR_DRV_DATA_PATH "/bat_cycle"

static int is_cycle_sys_file_ready(const char* sys_path)
{
	struct path path;
	struct path drv_data_path;
	struct file *file;
	struct dentry *dentry;
	int ret = 0;

	/**check mount dir*/
	ret = kern_path(VENDOR_DATA_PATH, LOOKUP_FOLLOW, &path);
	if (ret) {
		pr_warn("%s dir not found, maybe have not mounted\n", VENDOR_DATA_PATH);
		return 0;
	}
	path_put(&path);

	/** check file whether exist*/
	ret = kern_path(sys_path, LOOKUP_FOLLOW, &path);
	if (ret) {
		pr_info("File does not exist. Creating directory and file %s...\n", sys_path);

		/** check file dir*/
		ret = kern_path(VENDOR_DRV_DATA_PATH, LOOKUP_FOLLOW, &drv_data_path);
		if (ret) {
			pr_info("Create dir %s\n", VENDOR_DRV_DATA_PATH);
			dentry = kern_path_create(AT_FDCWD, VENDOR_DRV_DATA_PATH, &drv_data_path, 1);
			if (IS_ERR(dentry)) {
				pr_err("Cannot create dir %s\n", VENDOR_DRV_DATA_PATH);
				return 0;
			}

			ret = vfs_mkdir(path.dentry->d_inode, dentry, 0755);
			if (ret) {
				pr_err("Failed to create directory %s: %d\n", path.dentry->d_iname, ret);
				done_path_create(&drv_data_path, dentry);
				return 0;
			}

			done_path_create(&drv_data_path, dentry);
		} else
			path_put(&drv_data_path);

		/** open/create file */
		file = filp_open(sys_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (IS_ERR(file)) {
			pr_err("Failed to create/open file %s\n", sys_path);
			return 0;
		}
		filp_close(file, NULL);
	} else
		path_put(&path);

	pr_info("File %s already ready\n", sys_path);

	return 1;
}

static int read_data_from_sys(const char* path, u16 *read_buf)
{
	struct file *file;
	mm_segment_t old_fs;
	u16 buf[BATTERY_CYCLE_SAVE_DATA_LEN + 1] = {0};
	int ret;
	u16 sum = 0;

	old_fs = get_fs();
	set_fs(KERNEL_DS);

	file = filp_open(path, O_RDONLY, 0);
	if (IS_ERR(file)) {
		pr_err("Failed to open file for reading\n");
		set_fs(old_fs);
		return PTR_ERR(file);
	}

	ret = kernel_read(file, buf, sizeof(buf), 0);
	if (ret < 0) {
		pr_err("Failed to read from file\n");
		filp_close(file, NULL);
		set_fs(old_fs);
		return ret;
	}
	filp_close(file, NULL);
	set_fs(old_fs);

	/** check sum */
	sum = buf[BATTERY_CYCLE_TOTAL_INDEX] + buf[BATTERY_CYCLE_LAST_READ_INDEX];
	if (sum != buf[BATTERY_CYCLE_SUM_INDEX]) {
		pr_warn("Battery cycle data check failed, total %d, last read %d\n",
			buf[BATTERY_CYCLE_TOTAL_INDEX], buf[BATTERY_CYCLE_LAST_READ_INDEX]);
		return -EINVAL;
	}

	read_buf[0] = (u16)buf[BATTERY_CYCLE_TOTAL_INDEX];
	read_buf[1] = (u16)buf[BATTERY_CYCLE_LAST_READ_INDEX];

	return 0;
}

static int write_date_to_sys(const char* path, u16 *write_buf)
{
	struct file *file;
        mm_segment_t old_fs;
        u16 buf[BATTERY_CYCLE_SAVE_DATA_LEN + 1] = {0};
        int ret;
	u16 sum = 0;

	if(NULL == write_buf) {
		pr_err("Write buffer is NULL!\n");
		return -EINVAL;
	}

	buf[BATTERY_CYCLE_TOTAL_INDEX] = write_buf[0];
	buf[BATTERY_CYCLE_LAST_READ_INDEX] = write_buf[1];
	sum = buf[BATTERY_CYCLE_TOTAL_INDEX] + buf[BATTERY_CYCLE_LAST_READ_INDEX];
	buf[BATTERY_CYCLE_SUM_INDEX] = sum;

	old_fs = get_fs();
	set_fs(KERNEL_DS);

	file = filp_open(path, O_WRONLY | O_TRUNC, 0);
	if (IS_ERR(file)) {
		pr_err("Failed to open file for writing\n");
		set_fs(old_fs);
		return PTR_ERR(file);
	}

	ret = kernel_write(file, buf, sizeof(buf), 0);
	if (ret < 0) {
		pr_err("Failed to write to file\n");
		filp_close(file, NULL);
		set_fs(old_fs);
		return ret;
	}

	filp_close(file, NULL);
	set_fs(old_fs);

	pr_info("Data written to file successfully\n");

	return 0;
}


static int calculate_total_cycle_count(struct cw_battery *cw_bat, int read_cycle)
{
	int ret = 0;
	u16 data[BATTERY_CYCLE_SAVE_DATA_LEN] = {0};

	/** first enter after reboot, check sys if ready*/
	if (cw_bat->cycle_last_read < 0 &&
	    !is_cycle_sys_file_ready(BATTERY_CYCLE_FILE_PATH)) {
		dev_err(cw_bat->dev, "sys have not ready!\n");
		cw_bat->cycle = read_cycle;	//sys cnnot get, use read cycle directly
		return -1;
	}

	if (cw_bat->cycle_last_read < 0) {
		ret = read_data_from_sys(BATTERY_CYCLE_FILE_PATH, data);
		if (ret < 0) {
			dev_info(cw_bat->dev, "sys can not read cycle info, maybe first boot?"
				 " write cycle data to %d...\n", read_cycle);

			data[BATTERY_CYCLE_TOTAL_INDEX] = read_cycle;
			data[BATTERY_CYCLE_LAST_READ_INDEX] = read_cycle;
			ret = write_date_to_sys(BATTERY_CYCLE_FILE_PATH, data);
			if (ret < 0) {
				dev_err(cw_bat->dev, "sys write error\n");
				return ret;
			}

			cw_bat->cycle = data[BATTERY_CYCLE_TOTAL_INDEX];
			cw_bat->cycle_last_read = data[BATTERY_CYCLE_LAST_READ_INDEX];

			return ret;
		}

		dev_info(cw_bat->dev, "The sys cycle data: total %d, last_read %d\n",
			 data[BATTERY_CYCLE_TOTAL_INDEX], data[BATTERY_CYCLE_LAST_READ_INDEX]);
		cw_bat->cycle = data[BATTERY_CYCLE_TOTAL_INDEX];
		cw_bat->cycle_last_read = data[BATTERY_CYCLE_LAST_READ_INDEX];
	}

	if (read_cycle != cw_bat->cycle_last_read) {
		if (read_cycle < cw_bat->cycle_last_read) {
			dev_info(cw_bat->dev, "read cycle(%d) less than last read(%d), maybe fgu reset?\n",
				 read_cycle, cw_bat->cycle_last_read);
			cw_bat->cycle += read_cycle;
			cw_bat->cycle_last_read = read_cycle;
		} else {
			dev_info(cw_bat->dev, "read cycle increased(%d-%d), update to sys storage...\n",
				 cw_bat->cycle_last_read, read_cycle);
			cw_bat->cycle += read_cycle - cw_bat->cycle_last_read;
			cw_bat->cycle_last_read = read_cycle;
		}

		data[BATTERY_CYCLE_TOTAL_INDEX] = cw_bat->cycle;
		data[BATTERY_CYCLE_LAST_READ_INDEX] = cw_bat->cycle_last_read;
		dev_info(cw_bat->dev, "update sys storage cycle data: total %d, last %d\n",
			 data[BATTERY_CYCLE_TOTAL_INDEX], data[BATTERY_CYCLE_LAST_READ_INDEX]);

		ret = write_date_to_sys(BATTERY_CYCLE_FILE_PATH, data);
		if (ret < 0) {
			dev_err(cw_bat->dev, "sys write error\n");
			return ret;
		}

		/** cw_bat->cw_bat may have not initialed when boot*/
		if (cw_bat->cw_bat != NULL)
			power_supply_changed(cw_bat->cw_bat);
	}

	return ret;
}

static int calculate_battery_health(struct cw_battery *cw_bat)
{
	s64 health = 0;

	if (cw_bat->record_cycle_flag <= 0 || cw_bat->cycle_last_read < 0 ||
	    cw_bat->cycle_curve_k >= 0 || cw_bat->cycle_curve_b < FULL_BATTERY_HEALTH) {
		dev_err(cw_bat->dev, "Invalid cycle curve data: flag %d, last_read %d,"
			" k %lld, b %lld\n", cw_bat->record_cycle_flag, cw_bat->cycle_last_read,
			cw_bat->cycle_curve_k, cw_bat->cycle_curve_b);
		/** cycle-health curve is bad, default to full health*/
		if (cw_bat->bat_health <= 0)
			cw_bat->bat_health = FULL_BATTERY_HEALTH;
		return -EINVAL;
	}

	/**
	 * note: cw_bat->cycle_curve_k was multiplied by 1000, so need to divide by
	 * 1000 to recover, but cw_bat->cycle is original data, need multiplied by
	 * 1000 to match unit, so nothing is done here for
	 * "cw_bat->cycle * cw_bat->cycle_curve_k".
	 **/
	health = cw_bat->cycle * cw_bat->cycle_curve_k + cw_bat->cycle_curve_b;
	dev_info(cw_bat->dev, "Calculated health: %lld\n", health);

	if (health > FULL_BATTERY_HEALTH)
		health = FULL_BATTERY_HEALTH;
	else if (health < MIN_ALLOW_BATTERY_HEALTH)
		health = MIN_ALLOW_BATTERY_HEALTH;
	dev_info(cw_bat->dev, "Final health: %lld\n", health);

	cw_bat->bat_health = health;

	return 0;
}


/*
 * CYCLECNT is an UNSIGNED 16bit register(0xA4 0xA5) that counts cycle life of the battery.
 * The LSB of 0xA5 stands for 1/16 cycle. This register will be clear after enters shutdown mode
 */
static int cw_get_cycle_count(struct cw_battery *cw_bat)
{
	unsigned char reg_val[2] = {0, 0};
	int cycle;
	int ret;

	ret = cw_read_word(cw_bat->client, REG_CYCLE_H, reg_val);
	if (ret < 0)
		return ret;

	cycle = (reg_val[0] << 8) + reg_val[1];

	if (cw_bat->record_cycle_flag) {
		cycle /= 16;

		/**
		 * cycle != cycle_last_read: need update
		 * cw_bat->cycle < cycle: may have not read data from last boot
		 **/
		if (cycle != cw_bat->cycle_last_read || cw_bat->cycle < cycle) {
			mutex_lock(&cw_bat->cycle_lock);
			calculate_total_cycle_count(cw_bat, cycle);
			calculate_battery_health(cw_bat);
			mutex_unlock(&cw_bat->cycle_lock);
		}
	} else
		cw_bat->cycle = cycle / 16;

	return 0;
}

/*
 * SOH (State of Health) is an UNSIGNED 8bit register(0xA6) that represents the level of
 * battery aging by tracking battery internal impedance increment. When the device enters
 * active mode, this register refresh to 0x64 by default. Its range is 0x00 to 0x64,
 * indicating 0 to 100%. This register will be clear after enters shutdown mode.
 */
static int cw_get_soh(struct cw_battery *cw_bat)
{
	int ret;
	unsigned char reg_val;
	int soh;

	ret = cw_read(cw_bat->client, REG_SOH, &reg_val);
	if (ret < 0)
		return ret;

	soh = reg_val;
	cw_bat->soh = soh;

	return 0;
}

/*
 * FW_VERSION register reports the firmware (FW) running in the chip. It is fixed to
 * 0x00 when the chip is in shutdown mode. When in active mode, Bit [7:6] = '01' stand
 * for the CW2217, Bit [7:6] = '00' stand for the CW2218 and Bit [7:6] = '10' stand for CW2215.
 * Bit[5:0] stand for the FW version running in the chip. Note that the FW version is
 * subject to update and contact sales office for confirmation when necessary.
 */
static int cw_get_fw_version(struct cw_battery *cw_bat)
{
	int ret;
	unsigned char reg_val;
	int fw_version;

	ret = cw_read(cw_bat->client, REG_FW_VERSION, &reg_val);
	if (ret < 0)
		return ret;

	fw_version = reg_val;
	cw_bat->fw_version = fw_version;

	return 0;
}

__maybe_unused static void cw_dump_regs(struct cw_battery *cw_bat) {
	int ret, i;
        unsigned char reg_val;

	cw_printk("%s, dump reg:\n", __func__);
        for (i = 0; i <= 0xff; i++) {
                ret  = cw_read(cw_bat->client, i, &reg_val);
                if (ret < 0) {
                        dev_err(cw_bat->dev, "%s, read reg 0x%02x failed\n", __func__, i);
                }
                cw_printk("[%02x]: %02x\n", i, reg_val);
        }
}

static int cw_update_data(struct cw_battery *cw_bat)
{
	int ret = 0;

	ret += cw_get_voltage(cw_bat);
	ret += cw_get_capacity(cw_bat);
	ret += cw_get_temp(cw_bat);
	ret += cw_get_current(cw_bat);
	ret += cw_get_cycle_count(cw_bat);
	ret += cw_get_soh(cw_bat);
	cw_printk("vol = %d  current = %ld cap = %d temp = %d\n",
		  cw_bat->voltage, cw_bat->cw_current, cw_bat->ui_soc, cw_bat->temp);

	return ret;
}

static int cw_init_data(struct cw_battery *cw_bat)
{
	int ret = 0;

	ret = cw_get_fw_version(cw_bat);
	if (ret != 0)
		return ret;

	ret += cw_get_chip_id(cw_bat);
	ret += cw_get_voltage(cw_bat);
	ret += cw_get_capacity(cw_bat);
	ret += cw_get_temp(cw_bat);
	ret += cw_get_current(cw_bat);
	ret += cw_get_cycle_count(cw_bat);
	ret += cw_get_soh(cw_bat);

	cw_printk("chip_id = %d vol = %d  cur = %ld cap = %d temp = %d  fw_version = %d\n",
		  cw_bat->chip_id, cw_bat->voltage, cw_bat->cw_current,
		  cw_bat->ui_soc, cw_bat->temp, cw_bat->fw_version);

	return ret;
}

static int cw221x_parse_properties(struct cw_battery *cw_bat)
{
	struct device *dev = cw_bat->dev;
	int length;
	int ret;

	length = device_property_count_u8(dev, "cellwise,battery-profile");
	if (length < 0) {
		dev_warn(cw_bat->dev,
			 "No battery-profile found, using current flash contents\n");
	} else if (length != SIZE_OF_PROFILE) {
		dev_err(cw_bat->dev, "battery-profile must be %d bytes\n",
			SIZE_OF_PROFILE);
		return -EINVAL;
	}

	cw_bat->bat_profile = devm_kzalloc(dev, length, GFP_KERNEL);
	if (!cw_bat->bat_profile)
		return -ENOMEM;

	ret = device_property_read_u8_array(dev,
					    "cellwise,battery-profile",
					    cw_bat->bat_profile,
					    length);

	return ret;
}

#define GF_BAT_ID      1308 /* 575 * 4096 / 1800 */
#define ADC_DIFF       200

static void cw_config_profile_init(struct cw_battery *cw_bat)
{
	int i, ret;

	ret = cw221x_parse_properties(cw_bat);
	if (ret) {
		/* update new battery info */
		printk("%s, read adc info: %d, %d, %d\n", __func__, cw_bat->batid_value, abs(GF_BAT_ID - cw_bat->batid_value), ADC_DIFF);
		if (abs(GF_BAT_ID - cw_bat->batid_value) < ADC_DIFF) {
			cw_bat->bat_profile = gf_config_profile_info;
			printk("%s, the driver gf profile:\n", __func__);
		}else {
			cw_bat->bat_profile = lf_config_profile_info;
			printk("%s, the driver lf profile:\n", __func__);
		}
	}

	for (i = 0; i < SIZE_OF_PROFILE; i++) {
		cw_printk("[%d]: 0x%x\n", i, cw_bat->bat_profile[i]);
	}

	return;

	ret = cw221x_parse_properties(cw_bat);
	if (ret) {
		/* update new battery info */
		cw_bat->bat_profile = lf_config_profile_info;
		cw_printk("the driver profile:\n");
	}

	for (i = 0; i < SIZE_OF_PROFILE; i++)
		cw_printk("[%d]: 0x%x\n", i, cw_bat->bat_profile[i]);
}

/*CW221X update profile function, Often called during initialization*/
static int cw_config_start_ic(struct cw_battery *cw_bat)
{
	unsigned char reg_val;
	int count = 0;
	int i, ret;

	ret = cw221X_sleep(cw_bat);
	if (ret < 0)
		return ret;

	/* update new battery info */
	ret = cw_write_profile(cw_bat->client, cw_bat->bat_profile);
	cw_printk("the driver profile:\n");
	for (i = 0; i < SIZE_OF_PROFILE; i++)
		cw_printk("[%d]: 0x%x\n", i, cw_bat->bat_profile[i]);
	if (ret < 0)
		return ret;

	/* set UPDATE_FLAG AND SOC INTTERRUP VALUE */
	reg_val = CONFIG_UPDATE_FLG | GPIO_SOC_IRQ_VALUE;
	ret = cw_write(cw_bat->client, REG_SOC_ALERT, &reg_val);
	if (ret < 0)
		return ret;

	/* close all interruptes */
	reg_val = 0;
	ret = cw_write(cw_bat->client, REG_GPIO_CONFIG, &reg_val);
	if (ret < 0)
		return ret;

	ret = cw221X_active(cw_bat);
	if (ret < 0)
		return ret;

	while (CW_TRUE) {
		msleep(CW_SLEEP_100MS);
		cw_read(cw_bat->client, REG_IC_STATE, &reg_val);
		if (IC_READY_MARK == (reg_val & IC_READY_MARK))
			break;
		count++;
		if (count >= CW_SLEEP_COUNTS) {
			cw221X_sleep(cw_bat);
			return -1;
		}
	}

	return 0;
}

/*
 * Get the cw221X running state
 * Determine whether the profile needs to be updated
 */
static int cw221X_get_state(struct cw_battery *cw_bat)
{
	int ret;
	unsigned char reg_val;
	int i;
	int reg_profile;

	ret = cw_read(cw_bat->client, REG_MODE_CONFIG, &reg_val);
	if (ret < 0)
		return ret;
	if (reg_val != CONFIG_MODE_ACTIVE)
		return CW221X_NOT_ACTIVE;

	ret = cw_read(cw_bat->client, REG_SOC_ALERT, &reg_val);
	if (ret < 0)
		return ret;
	if (0x00 == (reg_val & CONFIG_UPDATE_FLG))
		return CW221X_PROFILE_NOT_READY;

	for (i = 0; i < SIZE_OF_PROFILE; i++) {
		ret = cw_read(cw_bat->client, (REG_BAT_PROFILE + i), &reg_val);
		if (ret < 0)
			return ret;
		reg_profile = REG_BAT_PROFILE + i;
		cw_printk("fuelgauge: 0x%2x = 0x%2x\n", reg_profile, reg_val);
		if (cw_bat->bat_profile[i] != reg_val)
			break;
	}
	if (i != SIZE_OF_PROFILE)
		return CW221X_PROFILE_NEED_UPDATE;

	return 0;
}

/* CW221X init function, Often called during initialization */
static int cw_init(struct cw_battery *cw_bat)
{
	int ret;

	ret = cw_get_chip_id(cw_bat);
	if (ret < 0) {
		dev_err(cw_bat->dev, "iic read write error");
		return ret;
	}
	if (cw_bat->chip_id != IC_VCHIP_ID) {
		dev_err(cw_bat->dev, "not cw221X\n");
		return -1;
	}

	ret = cw221X_get_state(cw_bat);
	if (ret < 0) {
		dev_err(cw_bat->dev, "iic read write error");
		return ret;
	}

	if (ret != 0) {
		cw_printk("need update profile\n");

		ret = cw_config_start_ic(cw_bat);
		if (ret < 0)
			return ret;
	} else
		cw_printk("not need update profile\n");
	cw_printk("cw221X init success!\n");

	return 0;
}

static void cw_bat_work(struct work_struct *work)
{
	struct delayed_work *delay_work;
	struct cw_battery *cw_bat;
	static int soc;
	int ret;

	delay_work = container_of(work,
				  struct delayed_work,
				  work);
	cw_bat = container_of(delay_work,
			      struct cw_battery,
			      battery_delay_work);

	ret = cw_update_data(cw_bat);
	if (ret < 0)
		dev_err(cw_bat->dev, "i2c read error when update data");
	if (cw_bat->ui_soc != soc) {
		soc = cw_bat->ui_soc;
		power_supply_changed(cw_bat->cw_bat);
	}

	if  ((cw_bat->ui_soc < 1) && power_supply_is_system_supplied() && (cw_bat->cw_current < 0))
		cw_bat->online_discharge_count ++;
	else
		cw_bat->online_discharge_count = 0;

	if (cw_bat->online_discharge_count >= 3)
		power_supply_changed(cw_bat->cw_bat);

	if (debug == 2) {
		if (cw_bat->log_rec_flag != 1) {
			dev_info(cw_bat->dev, "Enable log record, will print bat info per second\n");
			cw_dump_regs(cw_bat);
			cw_bat->log_rec_flag = 1;
		}

		queue_delayed_work(cw_bat->cwfg_workqueue,
				   &cw_bat->battery_delay_work,
				   msecs_to_jiffies(1000));
	} else {
		if (cw_bat->log_rec_flag == 1) {
			dev_info(cw_bat->dev, "Disable log record\n");
			cw_bat->log_rec_flag = 0;
		}

		queue_delayed_work(cw_bat->cwfg_workqueue,
			   &cw_bat->battery_delay_work,
			   msecs_to_jiffies(queue_delayed_work_time));
	}
}

static int cw_get_psy_int_property(struct cw_battery *cw_bat,
				   const char *psy_name,
				   enum power_supply_property psp,
				   int default_val)
{
	union power_supply_propval val;
	struct power_supply *psy;
	int ret;

	psy = power_supply_get_by_name(psy_name);
	if (!psy) {
		dev_err(cw_bat->dev, "Cannot find power supply \"%s\"\n",
			psy_name);
		return default_val;
	}

	ret = power_supply_get_property(psy, psp, &val);
	power_supply_put(psy);
	if (ret) {
		dev_err(cw_bat->dev, "Cannot get power supply property %d\n", psp);
		return default_val;
	}

	return val.intval;
}

static int get_charger_status(struct cw_battery *cw_bat)
{
	return cw_get_psy_int_property(cw_bat, cw_bat->charger_psy,
				       POWER_SUPPLY_PROP_STATUS,
				       POWER_SUPPLY_STATUS_DISCHARGING);
}

static int get_charge_pump_status(struct cw_battery *cw_bat)
{
	return cw_get_psy_int_property(cw_bat, cw_bat->pump_psy,
				       POWER_SUPPLY_PROP_CP_CHARGING_ENABLED,
				       0);
}

static int cw_battery_set_property(struct power_supply *psy,
				   enum power_supply_property psp,
				   const union power_supply_propval *val)
{
	/* struct cw_battery *cw_bat = power_supply_get_drvdata(psy); */
	int ret = 0;

	switch (psp) {
	default:
		ret = -EINVAL;
		break;
	}

	return ret;
}

static int cw_battery_get_property(struct power_supply *psy,
				   enum power_supply_property psp,
				   union power_supply_propval *val)
{
	struct cw_battery *cw_bat = power_supply_get_drvdata(psy);
	int ret = 0;

	switch (psp) {
	case POWER_SUPPLY_PROP_CYCLE_COUNT:
		val->intval = cw_bat->cycle;
		break;
	case POWER_SUPPLY_PROP_CAPACITY:
		val->intval = cw_bat->ui_soc;
		break;
	case POWER_SUPPLY_PROP_CAPACITY_LEVEL:
		if (((cw_bat->ui_soc < 1) && (!power_supply_is_system_supplied())) || (cw_bat->online_discharge_count >= 3)) {
			val->intval = POWER_SUPPLY_CAPACITY_LEVEL_CRITICAL;
		} else if (cw_bat->ui_soc <= 20)
			val->intval = POWER_SUPPLY_CAPACITY_LEVEL_LOW;
		else if (cw_bat->ui_soc <= 70)
			val->intval = POWER_SUPPLY_CAPACITY_LEVEL_NORMAL;
		else if (cw_bat->ui_soc <= 90)
			val->intval = POWER_SUPPLY_CAPACITY_LEVEL_HIGH;
		else
			val->intval = POWER_SUPPLY_CAPACITY_LEVEL_FULL;
		break;
	case POWER_SUPPLY_PROP_STATUS:
		if (cw_bat->charger_psy != NULL) {
			ret = get_charger_status(cw_bat);
			if (ret != POWER_SUPPLY_STATUS_CHARGING &&
			    cw_bat->pump_psy != NULL && get_charge_pump_status(cw_bat))
				ret = POWER_SUPPLY_STATUS_CHARGING;

			if (ret == POWER_SUPPLY_STATUS_NOT_CHARGING ||
				 (cw_bat->ui_soc < CW_UI_FULL &&
				  ret == POWER_SUPPLY_STATUS_FULL))
				val->intval = POWER_SUPPLY_STATUS_NOT_CHARGING;
			else
				val->intval = ret;

			ret = 0;
		} else if (cw_bat->ui_soc == CW_UI_FULL) {
			val->intval = POWER_SUPPLY_STATUS_FULL;
		} else {
			if (power_supply_is_system_supplied())
				val->intval = POWER_SUPPLY_STATUS_CHARGING;
			else
				val->intval = POWER_SUPPLY_STATUS_DISCHARGING;
		}
		cw_printk("CW: POWER_SUPPLY_PROP_STATUS++++++++++: %d\n", val->intval);
		break;
	case POWER_SUPPLY_PROP_CHARGE_FULL:
	case POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN:
		val->intval = cw_bat->max_cap; /* uAh */
		break;
	case POWER_SUPPLY_PROP_HEALTH:
		val->intval = POWER_SUPPLY_HEALTH_GOOD;
		break;
	case POWER_SUPPLY_PROP_PRESENT:
		val->intval = (cw_bat->voltage <= 0) ? 0 : 1;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		cw_get_voltage(cw_bat);
		val->intval = cw_bat->voltage * CW_VOL_UNIT;
		break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		cw_get_current(cw_bat);
		val->intval = cw_bat->cw_current * 1000; /* uA */
		break;
	case POWER_SUPPLY_PROP_TECHNOLOGY:
		val->intval = POWER_SUPPLY_TECHNOLOGY_LION;
		break;
	case POWER_SUPPLY_PROP_TEMP:
		if (cw_bat->debug_temp >= -100 && cw_bat->debug_temp <= 100) {
			dev_info(cw_bat->dev, "get valid debug_temp: %d\n", cw_bat->debug_temp);
			val->intval = cw_bat->debug_temp * 10;
		} else
		val->intval = cw_bat->temp;
		break;
	case POWER_SUPPLY_PROP_SOH:
		cw_get_soh(cw_bat);
		val->intval = cw_bat->soh;
		break;
	default:
		ret = -EINVAL;
		break;
	}

	return ret;
}

static enum power_supply_property cw_battery_properties[] = {
	POWER_SUPPLY_PROP_CYCLE_COUNT,
	POWER_SUPPLY_PROP_CAPACITY,
	POWER_SUPPLY_PROP_CAPACITY_LEVEL,
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_CHARGE_FULL,
	POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_TECHNOLOGY,
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_TEMP,
	POWER_SUPPLY_PROP_SOH,
};

static ssize_t battery_health_show(struct device *dev,
			    struct device_attribute *attr,
			    char *buf) {
	struct power_supply *cw_ps = container_of(dev, struct power_supply, dev);
	struct cw_battery *cw_bat = power_supply_get_drvdata(cw_ps);

	dev_info(cw_bat->dev, "%s, get battery health: %lld on percent * 1000\n", __func__, cw_bat->bat_health);

	return snprintf(buf, PAGE_SIZE, "%d", cw_bat->bat_health);
}

static ssize_t battery_health_store(struct device *dev,
			       struct device_attribute *attr,
			       const char *buf, size_t count) {

	int ret = 0;
	int temp = 0xff;
	struct power_supply *cw_ps = container_of(dev, struct power_supply, dev);
	struct cw_battery *cw_bat = power_supply_get_drvdata(cw_ps);

	ret = sscanf(buf, "%d", &temp);
	if (ret != 1) {
		dev_err(cw_bat->dev, "Fail to convert battery health cmd val:%s\n", buf);
		return -EINVAL;
	}

	if (BATTERY_HEALTH_CLR_VAL == temp) {
		u16 data[BATTERY_CYCLE_SAVE_DATA_LEN] = {0};

		dev_info(cw_bat->dev, "Receive clear battery health cmd, will clear recorded battery cycle and health.\n");
		mutex_lock(&cw_bat->cycle_lock);
		ret = write_date_to_sys(BATTERY_CYCLE_FILE_PATH, data);
		if (ret < 0) {
			dev_err(cw_bat->dev, "sys write error\n");
			return ret;
		}

		cw_bat->bat_health = FULL_BATTERY_HEALTH;
		cw_bat->cycle = 0;
		cw_bat->cycle_last_read = 0;
		mutex_unlock(&cw_bat->cycle_lock);

		//update cycle directly
		cw_get_cycle_count(cw_bat);
	} else {
		dev_info(cw_bat->dev, "%s, invalid health reset code: %d, just ignore!\n", __func__, temp);
	}

	return count;
}
static DEVICE_ATTR_RW(battery_health);

/**
 * get temp of debug
 **/
static ssize_t debug_temp_show(struct device *dev,
			    struct device_attribute *attr,
			    char *buf) {
	struct power_supply *cw_ps = container_of(dev, struct power_supply, dev);
	struct cw_battery *cw_bat = power_supply_get_drvdata(cw_ps);

	dev_info(cw_bat->dev, "%s, get debug temp: %d\n", __func__, cw_bat->debug_temp);

	return snprintf(buf, PAGE_SIZE, "%d", cw_bat->debug_temp);
}

/**
 * set temp of debug
 **/
static ssize_t debug_temp_store(struct device *dev,
			       struct device_attribute *attr,
			       const char *buf, size_t count) {

	int ret = 0;
	int temp = 0xff;
	struct power_supply *cw_ps = container_of(dev, struct power_supply, dev);
	struct cw_battery *cw_bat = power_supply_get_drvdata(cw_ps);

	ret = sscanf(buf, "%d", &temp);
	if (ret != 1) {
		dev_err(cw_bat->dev, "%s, fail to convert debug temp val:%s\n", __func__, buf);
		return -EINVAL;
	}

	if (temp < -100 || temp > 100) {
		dev_info(cw_bat->dev, "%s, invalid temperature: %d, disable debug_temp!\n", __func__, temp);
		temp = 0x455252;
	}

	cw_bat->debug_temp = temp;

	return count;
}

static DEVICE_ATTR_RW(debug_temp);

/**
 * add register node for set or dump registers.
 **/
static ssize_t registers_show(struct device *dev,
                              struct device_attribute *attr,
                              char *buf) {
	struct cw_battery *cw_bat = dev_get_drvdata(dev);
	unsigned char tmpbuf[30];
	unsigned char addr = 0, val = 0;
	int idx = 0;
	int len = 0;
	int ret = 0;

	for (addr = REG_CHIP_ID; addr <= REG_FW_VERSION; addr++) {
		ret = cw_read(cw_bat->client, addr, &val);
		if (ret >= 0) {
			len = snprintf(tmpbuf, 30, "Reg[%.2X] = 0x%.2x\n",
				       addr, val);
			memcpy(&buf[idx], tmpbuf, len);
			idx += len;
		}
	}

	return idx;
}

static ssize_t registers_store(struct device *dev,
                               struct device_attribute *attr,
                               const char *buf,
                               size_t count) {
        struct cw_battery *cw_bat = dev_get_drvdata(dev);
        unsigned char reg;
        unsigned char val;
        int ret;

	ret = sscanf(buf, "%x %x", &reg, &val);
	if ((ret == 2) && (reg >= REG_CHIP_ID) && (reg <= REG_FW_VERSION))
		ret = cw_write(cw_bat->client, reg, &val);
	else {
		dev_err(cw_bat->dev, "invalid parameter written\n");
		return -EINVAL;
	}

	return count;
}

static DEVICE_ATTR_RW(registers);

static void cw221x_create_register_node(struct device *dev)
{
	int ret = 0;

	ret = device_create_file(dev, &dev_attr_registers);
	if (ret) {
		dev_err(dev, "fail to create resigters sysfs\n");
	}
}


static int cw221X_probe(struct i2c_client *client, const struct i2c_device_id *id)
{
	struct power_supply_config psy_cfg = {0};
	struct power_supply_desc *psy_desc;
	struct cw_battery *cw_bat;
	struct power_supply_battery_info info = {0};
	int loop = 0;
	int ret;
	struct device_node *np = client->dev.of_node;
	const __be32 *list;
	int size = 0;

	cw_bat = devm_kzalloc(&client->dev, sizeof(*cw_bat), GFP_KERNEL);
	if (!cw_bat)
		return -ENOMEM;

	i2c_set_clientdata(client, cw_bat);
	cw_bat->client = client;
	cw_bat->dev = &client->dev;
	cw_bat->batid_value = -1;
	dev_dbg(cw_bat->dev, "cw221X driver versions-%d\n", 20220830);
	cw_bat->channel = iio_channel_get(cw_bat->dev, NULL);
	if (IS_ERR(cw_bat->channel)) {
		cw_printk("%s() not set io-channels property \n", __func__);
		cw_bat->channel = NULL;
	}

	if (cw_bat->channel != NULL) {
		ret = iio_read_channel_raw(cw_bat->channel, &cw_bat->batid_value);
		if (ret < 0)
			dev_err(cw_bat->dev, "Failed to read adc channel: %d\n", ret);
	}

	cw_bat->cycle_last_read = -1;
	/** poweroff charge mode donot record cause of /mnt/vendor dir do not mounted*/
	if (!strstr(saved_command_line, "androidboot.mode=charger") &&
	    of_find_property(np, "bat-cycle-health-table", &size)) {
		list = of_get_property(np, "bat-cycle-health-table", &size);
		size /= sizeof(u32);
		if (!size || (size % 2)) {
			dev_err(cw_bat->dev, "Invalid cycle_point data: size=%d\n", size);
			//return ERR_PTR(-ENOMEM);
			cw_bat->record_cycle_flag = 0;
		} else {
			s64 p1 = 0, v1 = 0, p2 = 0, v2 = 0;

			p1 = be32_to_cpu(*list++);
			v1 = be32_to_cpu(*list++);

			p2 = be32_to_cpu(*list++);
			v2 = be32_to_cpu(*list++);
			dev_info(cw_bat->dev, "Get battery cycle-health point:(%d, %d),(%d, %d)\n",
				 p1, v1, p2, v2);

			/**
			 * According to the obtained two points p1, p2, the approximate curve of
			 * cycle-health is calculated, with the shape of Y = kX+b, the k and b as
			 * below.
			 * note: k may be a decimal, multiplied by 1000 to retain significant digits.
			 *   The v1,v2 is less than 200000, so it will not overflow.
			 **/
			cw_bat->cycle_curve_k = 1000 * (v2 - v1) / (p2 - p1);
			cw_bat->cycle_curve_b = v1 - p1 * cw_bat->cycle_curve_k / 1000;
			dev_info(cw_bat->dev, "Calculated cycle-health curve: k %lld, b %lld\n",
				cw_bat->cycle_curve_k, cw_bat->cycle_curve_b);

			cw_bat->record_cycle_flag = 1;
			cw_bat->cycle = -1;	//means cycle need to initialize
		}
	} else {
		cw_bat->record_cycle_flag = 0;
	}

	cw_config_profile_init(cw_bat);
	ret = cw_init(cw_bat);
	while ((loop++ < CW_RETRY_COUNT) && (ret != 0)) {
		msleep(CW_SLEEP_200MS);
		ret = cw_init(cw_bat);
	}
	if (ret) {
		dev_err(cw_bat->dev, "cw221X init fail!\n");
		return ret;
	}

	ret = cw_init_data(cw_bat);
	if (ret) {
		dev_err(cw_bat->dev, "cw221X init data fail!\n");
		return ret;
	}

	psy_desc = devm_kzalloc(&client->dev, sizeof(*psy_desc), GFP_KERNEL);
	if (!psy_desc)
		return -ENOMEM;
	psy_cfg.drv_data = cw_bat;
	psy_desc->name = CW_PROPERTIES;
	psy_desc->type = POWER_SUPPLY_TYPE_BATTERY;
	psy_desc->properties = cw_battery_properties;
	psy_desc->num_properties = ARRAY_SIZE(cw_battery_properties);
	psy_desc->get_property = cw_battery_get_property;
	psy_desc->set_property = cw_battery_set_property;
	cw_bat->cw_bat = devm_power_supply_register(&client->dev, psy_desc, &psy_cfg);
	if (IS_ERR(cw_bat->cw_bat)) {
		ret = PTR_ERR(cw_bat->cw_bat);
		dev_err(cw_bat->dev, "failed to register battery: %d\n", ret);
		return ret;
	}

	cw_bat->cwfg_workqueue = create_singlethread_workqueue("cwfg_gauge");
	INIT_DELAYED_WORK(&cw_bat->battery_delay_work, cw_bat_work);
	queue_delayed_work(cw_bat->cwfg_workqueue,
			   &cw_bat->battery_delay_work,
			   msecs_to_jiffies(queue_start_work_time));

	cw_bat->cw_bat->of_node = client->dev.of_node;
	ret  = power_supply_get_battery_info(cw_bat->cw_bat, &info);
	if (ret) {
		cw_bat->max_cap = CW_DEFAULT_BAT_CAP;
		dev_err(cw_bat->dev, "Cannot get valid battery max capacity on uAh, set to default: %d\n",
			cw_bat->max_cap);
	} else {
		cw_bat->max_cap = info.charge_full_design_uah;
		cw_bat->iterm  = info.charge_term_current_ua / 1000;
		dev_info(cw_bat->dev, "Get battery full design %d uAh, iterm:%d mA\n",
			 cw_bat->max_cap, cw_bat->iterm);
	}

	cw_bat->debug_temp = 0x455252;		//ASCII to ERR
	ret = device_create_file(&cw_bat->cw_bat->dev, &dev_attr_debug_temp);
	if (ret) {
		dev_err(cw_bat->dev, "fail to create debug_temp sysfs\n");
	}

	if (cw_bat->record_cycle_flag) {
		ret = device_create_file(&cw_bat->cw_bat->dev, &dev_attr_battery_health);
		if (ret) {
			dev_err(cw_bat->dev, "fail to create battery_health sysfs\n");
		}

		mutex_init(&cw_bat->cycle_lock);
	}

	of_property_read_string(np, "cm-chargers", &cw_bat->charger_psy);
	if (cw_bat->charger_psy != NULL) {
		dev_info(cw_bat->dev, "Get charger name: %s\n", cw_bat->charger_psy);
	}

	of_property_read_string(np, "cm-charge-pump", &cw_bat->pump_psy);
	if (cw_bat->pump_psy != NULL) {
		dev_info(cw_bat->dev, "Get charge pump name: %s\n", cw_bat->pump_psy);
	}

	//create device/registers to set or dump resgister
	cw221x_create_register_node(cw_bat->dev);

	//init log_rec_flag
	if (debug != 2)
		cw_bat->log_rec_flag = 0;

	cw_printk("cw221X driver probe success!\n");

	return 0;
}

static int cw221X_remove(struct i2c_client *client)
{
	struct cw_battery *cw_bat = i2c_get_clientdata(client);

	cancel_delayed_work_sync(&cw_bat->battery_delay_work);
	destroy_workqueue(cw_bat->cwfg_workqueue);
	return 0;
}

#ifdef CONFIG_PM
static int cw_bat_suspend(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct cw_battery *cw_bat = i2c_get_clientdata(client);

	cancel_delayed_work(&cw_bat->battery_delay_work);
	return 0;
}

static int cw_bat_resume(struct device *dev)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct cw_battery *cw_bat = i2c_get_clientdata(client);

	queue_delayed_work(cw_bat->cwfg_workqueue,
			   &cw_bat->battery_delay_work,
			   msecs_to_jiffies(20));
	return 0;
}

static const struct dev_pm_ops cw_bat_pm_ops = {
	.suspend = cw_bat_suspend,
	.resume = cw_bat_resume,
};
#endif

static const struct i2c_device_id cw221X_id_table[] = {
	{ CWFG_NAME, 0 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, cw221X_id_table);

#ifdef CONFIG_OF
static const struct of_device_id cw221X_match_table[] = {
	{ .compatible = "cellwise,cw221X", },
	{ },
};
MODULE_DEVICE_TABLE(of, cw221X_match_table);
#endif

static struct i2c_driver cw221X_driver = {
	.driver   = {
		.name = CWFG_NAME,
#ifdef CONFIG_PM
		.pm = &cw_bat_pm_ops,
#endif
		.owner = THIS_MODULE,
		.of_match_table = of_match_ptr(cw221X_match_table),
	},
	.probe = cw221X_probe,
	.remove = cw221X_remove,
	.id_table = cw221X_id_table,
};

static int __init cw221X_i2c_init(void)
{
	int ret = -1;
	ret = i2c_add_driver(&cw221X_driver);
	if (ret)
		cw_printk("fail to add cw221X device into i2c");

	return ret;
}
late_initcall(cw221X_i2c_init);

static void __exit cw221X_i2c_exit(void)
{
	i2c_del_driver(&cw221X_driver);
}
module_exit(cw221X_i2c_exit);

MODULE_AUTHOR("Xu Shengfei <xsf@rock-chips.com>");
MODULE_DESCRIPTION("CW221X FGADC Device Driver V0.1");
MODULE_LICENSE("GPL");
