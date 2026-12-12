#include <linux/module.h>
#include <linux/mod_devicetable.h>
#include <linux/i2c.h>
#include <linux/mutex.h>
#include <linux/err.h>
#include <linux/of.h>
#include <linux/delay.h>
#include <linux/input.h>
#include <linux/util_macros.h>
#include <linux/iio/iio.h>
#include <linux/iio/sysfs.h>
#include <linux/gpio.h>
#include <linux/of_gpio.h>
#include <linux/interrupt.h>
#include <linux/workqueue.h>
#include <linux/soc/rockchip/rk_vendor_storage.h>

#include <linux/jiffies.h>
#include <linux/timer.h>

#include "cps8601_fw_code.h"

#define AUTO_Q_CALIBRATE_SUPPORT 0
#define DELTA_WIDTH_THRESHOLD    90
#define LOWEST_WIDTH_THRESHOLD   1850

typedef enum {
	RECV_PKT_MAC,
	RECV_PKT_BAT_FUL,
	RECV_PKT_ERR,
	RECV_PKT_UNKNOWN,
} recv_pkt_t;

typedef enum {
	CHIP_ID_L_REG   = 0x0000,
	CHIP_ID_H_REG,
	FW_VER_L_REG,
	FW_VER_H_REG,
	INT_FLAG_L_REG  = 0x0007,
	INT_FLAG_H_REG,
	INT_CLR_L_REG,
	INT_CLR_H_REG,
	CMD1_REG,
	CMD2_REG,
	CALI_CNT,
	CALI_WIDTH_L,
	CALI_WIDTH_H,
	RX_CNT,
	RX_WIDTH_L,
	RX_WIDTH_H,
	SAVE_Q_CNT      = 0x0016,
	SAVE_Q_WIDTH_L,
	SAVE_Q_WIDTH_H,
	CRC_VAL_L_REG   = 0x003C,
	CRC_VAL_H_REG,
	PPP_HEADER      = 0x0040,
	PPP_COMMAND,
	PPP_DATA0,
	PPP_DATA1,
	PPP_DATA2,
	PPP_DATA3,
	PPP_DATA4,
	PPP_DATA5,
	PPP_DATA6,
	BC_HEADER       = 0x0049,
	BC_COMMAND,
	BC_DATA0,
	BC_DATA1,
	BC_DATA2,
	BC_DATA3,
	BC_DATA4,
	BC_DATA5,
	BC_DATA6,
} reg_t;

enum stat_t {
	STAT_POWER_OFF,
	STAT_POWER_IDLE,
	STAT_LOW_POWER,
	STAT_TX_MODE,
	STAT_CALIBRATING,
	STAT_CALIBRATE_FINISH,
} cps8601_stat;

#define MAX_NUM_REG PPP_DATA6
#define UEVENT_STR_LEN 22
#define SL_MAC_ID 32

bool irq_wake_flag = false;
u8 host_sl_mac[6];
char uevent_str[3][UEVENT_STR_LEN];
struct workqueue_struct *download_wq = NULL;
static DEFINE_MUTEX(i2c_mutex);

/* bits of the CMD1 register */
#define CMD1_LP_EN  			BIT(0)	/* Enables low power mode */
#define CMD1_TX_EN  			BIT(1)	/* Start do digital ping */
#define CMD1_CRC_CHECK			BIT(2)	/* CRC check */
#define CMD1_SEND_FSK			BIT(4)	/* Send FSK PKT */
#define CMD1_ST_Q_CALI			BIT(6)	/* Start Q calibration */

/* bits of the INT_FLAG register */
#define INT_TX_INIT  			BIT(0)	/* Rx detect interrupt */
#define INT_PING     			BIT(1)	/* Ping event interrupt */
#define INT_SSP     			BIT(2)	/* Signal strength PKT interrupt */
#define INT_IDP     			BIT(3)	/* ID PKT interrupt */
#define INT_CFGP     			BIT(4)	/* Config PKT interrupt */
#define INT_ASK      			BIT(5)	/* ASK PKT interrupt */
#define INT_EPT      			BIT(6)	/* EPT PKT interrupt */
#define INT_RPP_TO  			BIT(7)	/* RPP timeout interrupt */
#define INT_CEP_TO  			BIT(8)	/* CEP timeout interrupt */
#define INT_RX_ATTACH 			BIT(9)	/* Rx attach interrupt */
#define INT_RX_REMOVE 			BIT(10)	/* Rx remove interrupt */
#define INT_ERR_OTHER			BIT(11)	/* Error other interrupt */
#define INT_Q_CALI  			BIT(12)	/* Q calibration finish interrupt */

struct rx_pen_info {
	bool attach;	/* Is rx attaching */
	u8 bt_mac[6];	/* Bluetooth MAC address */
	u8 sl_mac[6];	/* SparkLink MAC address */
	u8 capacity;	/* Rx battery capacity */
	u8 crc;
} rx_info;

struct cps8601_data {
	bool fw_crc_result;
	int boost_gpio;
	int wake_gpio;
	u8 chip_id[2];
	u8 ver_num[2];
	struct i2c_client *client;
	struct input_dev *hall_input;
	struct work_struct download_work;
	struct delayed_work ask_pkt_work;	/* ASK pkt double check work */
};

u16 get_crc(u8 *start, u16 len);
int download_fw(struct i2c_client *client);
int reset_cps8601(struct i2c_client *client);
int enable_32bit_register(struct i2c_client *client, bool enable);
int read_calibrate_data(struct i2c_client *client, u32 *data);
static int cps8601_init(struct cps8601_data *data);
static void cps8601_send_pkt(struct i2c_client* client, recv_pkt_t pkt_type);

static int cps8601_read(struct i2c_client *client, u16 cmd, void *databuf,
		       u8 len)
{
	int ret = 0;
	u8 regaddr[] = {cmd >> 8, cmd & 0xFF};

	struct i2c_msg msgs[2] = {
		{
			.addr = client->addr,
			.len = sizeof(cmd),
			.buf = regaddr,
		}, {
			.addr = client->addr,
			.len = len,
			.buf = databuf,
			.flags = I2C_M_RD
		}
	};

	ret = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));
	if (ret < 0)
		dev_err(&client->dev, "failed reading register 0x%04x\n", cmd);

	return ret;
}

static int cps8601_read_byte(struct i2c_client *client, u16 cmd, u8 *value)
{
	int ret;

	ret = cps8601_read(client, cmd, value, 1);
	return ret;
}

static int cps8601_write_byte(struct i2c_client *client, u16 cmd, u8 val)
{
	int ret;
	u8 buf[3];

	struct i2c_msg msgs[1] = {
		{
			.addr = client->addr,
			.len = sizeof(buf),
			.buf = buf
		}
	};

	buf[0] = cmd >> 8;
	buf[1] = cmd & 0xff;
	buf[2] = val;

	ret = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));
	if (ret < 0) {
		dev_err(&client->dev, "failed writing register 0x%04x\n", cmd);
		return ret;
	}

	return 0;
}

static void cps8601_hw_reset(struct cps8601_data *data)
{
	gpio_direction_output(data->boost_gpio, 0);
	msleep(300); //后端电容的放电时间需要200ms+/-50ms, 确保无线充能正常掉电复位
	gpio_direction_output(data->boost_gpio, 1);
	msleep(100);
}

static int cps8601_send_fsk(struct i2c_client *client)
{
	u8 value;
	cps8601_read_byte(client, CMD1_REG, &value);
	return cps8601_write_byte(client, CMD1_REG, value | CMD1_SEND_FSK);
}

static int cps8601_crc_check(struct i2c_client *client)
{
	u8 value;
	cps8601_read_byte(client, CMD1_REG, &value);
	return cps8601_write_byte(client, CMD1_REG, value | CMD1_CRC_CHECK);
}

static int cps8601_enter_tx(struct i2c_client *client)
{
	int ret;
	u8 value;
	struct cps8601_data *data = i2c_get_clientdata(client);

	ret = cps8601_read_byte(client, CMD1_REG, &value);
	if (ret < 0) {
		dev_err(&client->dev, "read CMD1_REG failed! Probably in lp mode.");
		//从lpm模式进入tx模式，需要把此IO口拉低
		gpio_direction_output(data->wake_gpio, 0);
		return ret;
	}

	/*
	 *已经在tx模式，直接返回，避免重新写入，导致Qi协议重新建立
	 *注意，无法从CMD1_REG寄存器值获取到TX状态
	 */
	if (cps8601_stat == STAT_TX_MODE)
		return 1;

	ret = cps8601_write_byte(client, CMD1_REG, value | CMD1_TX_EN);

	return ret;
}

static int cps8601_qvalue_verify(struct i2c_client *client)
{
	u8 value;
	cps8601_stat = STAT_CALIBRATING;
	cps8601_read_byte(client, CMD1_REG, &value);
	return cps8601_write_byte(client, CMD1_REG, value | CMD1_ST_Q_CALI);
}

static int cps8601_enter_lpm(struct i2c_client *client)
{
	u8 value;

	dev_info(&client->dev, "enter lpm.");
	cps8601_stat = STAT_LOW_POWER;
	cps8601_read_byte(client, CMD1_REG, &value);
	return cps8601_write_byte(client, CMD1_REG, value | CMD1_LP_EN);
}

static ssize_t cps8601_show_id(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	ssize_t sz = 0;
	struct i2c_client *client = to_i2c_client(dev);
	struct cps8601_data *data = i2c_get_clientdata(client);

	sz += snprintf(buf+sz, PAGE_SIZE-sz, "0x%02x%02x\n", data->chip_id[1], data->chip_id[0]);

	return sz;
}

static ssize_t cps8601_store_reg(struct device *dev,
		struct device_attribute *attr,const char *buf, size_t size)
{
	u8 value;
	u16 reg;
	struct i2c_client *client = to_i2c_client(dev);
	//struct cps8601_data *data = i2c_get_clientdata(client);

	sscanf(buf, "%x %x", &reg, &value);

	cps8601_write_byte(client, reg, value);

	return size;
}

static ssize_t cps8601_show_reg(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	u8 value;
	u16 reg;
	ssize_t sz = 0;
	struct i2c_client *client = to_i2c_client(dev);

	for (reg=CHIP_ID_L_REG; reg<=MAX_NUM_REG; reg++) {
		cps8601_read_byte(client, reg, &value);
		sz += snprintf(buf+sz, PAGE_SIZE-sz, "0x%04x=0x%02x\n", reg, value);
	}

	return sz;
}

static ssize_t cps8601_store_cmd(struct device *dev,
		struct device_attribute *attr,const char *buf, size_t size)
{
	u8 cps8601_fw_crc[2];
	u16 cal_fw_crc;
	int cmd;
	struct i2c_client *client = to_i2c_client(dev);
	struct cps8601_data *data = i2c_get_clientdata(client);

	sscanf(buf, "%d", &cmd);

	switch(cmd) {
		case 0:
			cps8601_hw_reset(data);
			cps8601_crc_check(client);
			mdelay(600);

			cal_fw_crc = get_crc((u8 *)CPS8601_MTP, sizeof(CPS8601_MTP));
			cps8601_read_byte(client, CRC_VAL_L_REG, cps8601_fw_crc);
			cps8601_read_byte(client, CRC_VAL_H_REG, cps8601_fw_crc+1);
			dev_info(&client->dev, "fw crc 0x%02x%02x. and cal crc 0x%04x", cps8601_fw_crc[1], cps8601_fw_crc[0], cal_fw_crc);
			if (cal_fw_crc == cps8601_fw_crc[1] << 8 | cps8601_fw_crc[0])
				data->fw_crc_result = true;
			else
				data->fw_crc_result = false;
			break;
		case 1:
			cps8601_enter_tx(client);
			break;
		case 2:
			gpio_direction_output(data->boost_gpio, 0);
			mdelay(500);
			gpio_direction_output(data->boost_gpio, 1);
			mdelay(500);

			cps8601_qvalue_verify(client);
			break;
		case 3:
			cps8601_enter_lpm(client);
			break;
		default:
			dev_err(&client->dev, "command invalid!");
	}

	return size;
}

static ssize_t cps8601_show_cmd(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	ssize_t sz = 0;

	sz += snprintf(buf+sz, PAGE_SIZE-sz, "valid command is:\n");
	sz += snprintf(buf+sz, PAGE_SIZE-sz, "0:crc\n");
	sz += snprintf(buf+sz, PAGE_SIZE-sz, "1:tx\n");
	sz += snprintf(buf+sz, PAGE_SIZE-sz, "2:q-verify\n");
	sz += snprintf(buf+sz, PAGE_SIZE-sz, "3:lpm\n");

	return sz;
}

static ssize_t cps8601_store_reset(struct device *dev,
		struct device_attribute *attr,const char *buf, size_t size)
{
	int reset;
	struct i2c_client *client = to_i2c_client(dev);
	struct cps8601_data *data = i2c_get_clientdata(client);

	sscanf(buf, "%d", &reset);

	if (reset) {
		gpio_direction_output(data->boost_gpio, 1);
	} else {
		gpio_direction_output(data->boost_gpio, 0);
	}

	return size;
}

static ssize_t cps8601_show_reset(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	ssize_t sz = 0;

	sz += snprintf(buf+sz, PAGE_SIZE-sz, "0: power off\n");
	sz += snprintf(buf+sz, PAGE_SIZE-sz, "1: power on\n");

	return sz;
}

static ssize_t cps8601_show_stat(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	ssize_t sz = 0;

	switch(cps8601_stat) {
		case STAT_LOW_POWER:
			sz += snprintf(buf+sz, PAGE_SIZE-sz, "low power mode\n");
			break;
		case STAT_TX_MODE:
			sz += snprintf(buf+sz, PAGE_SIZE-sz, "tx mode\n");
			break;
		case STAT_CALIBRATING:
			sz += snprintf(buf+sz, PAGE_SIZE-sz, "calibrating mode\n");
			break;
		case STAT_CALIBRATE_FINISH:
			sz += snprintf(buf+sz, PAGE_SIZE-sz, "calibrate finish\n");
			break;
		default:
			sz += snprintf(buf+sz, PAGE_SIZE-sz, "unknown mode\n");
	}

	return sz;
}

static ssize_t cps8601_show_update(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	ssize_t sz = 0;

	sz += snprintf(buf+sz, PAGE_SIZE-sz, "echo 1 to trigger fw update.\n");

	return sz;
}

static ssize_t cps8601_store_update(struct device *dev,
		struct device_attribute *attr,const char *buf, size_t size)
{
	int update;
	struct i2c_client *client = to_i2c_client(dev);

	sscanf(buf, "%d", &update);

	if (update) {
		reset_cps8601(client);
		download_fw(client);
	}

	return size;
}

static ssize_t cps8601_store_enable32bit(struct device *dev,
		struct device_attribute *attr,const char *buf, size_t size)
{
	int enable;
	struct i2c_client *client = to_i2c_client(dev);

	sscanf(buf, "%d", &enable);

	enable_32bit_register(client, !!enable);

	return size;
}

static ssize_t cps8601_show_cali_data(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	u32 cali_data;
	ssize_t sz = 0;
	struct i2c_client *client = to_i2c_client(dev);
	struct cps8601_data *data = i2c_get_clientdata(client);

	if (cps8601_stat == STAT_LOW_POWER) {
		cps8601_hw_reset(data);
	}

	if (cps8601_stat == STAT_CALIBRATING)
		sz += snprintf(buf+sz, PAGE_SIZE-sz, "In calibrating mode. pls read later.\n");
	else if (read_calibrate_data(client, &cali_data) < 0)
		sz += snprintf(buf+sz, PAGE_SIZE-sz, "unknown calibrate data. maybe in low power mode.\n");
	else {
		if (0xFF == (cali_data&0xFF)) //Probably no calibration
			sz += snprintf(buf+sz, PAGE_SIZE-sz, "calibrate data <cnt:%d width:%d>.\n", 0, 0);
		else
			sz += snprintf(buf+sz, PAGE_SIZE-sz, "calibrate data <cnt:%d width:%d>.\n", cali_data&0xFF, (cali_data>>8)&0xFFFF);
	}

	return sz;
}

static ssize_t cps8601_show_rx_info(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	ssize_t sz = 0;

	sz += snprintf(buf+sz, PAGE_SIZE-sz, "ATTACH=%d\n", rx_info.attach ? 1 : 0);
	sz += snprintf(buf+sz, PAGE_SIZE-sz, "CAPACITY=%d\n", rx_info.capacity);
	sz += snprintf(buf+sz, PAGE_SIZE-sz, "MAC=%02x:%02x:%02x:%02x:%02x:%02x\n",
			rx_info.sl_mac[0], rx_info.sl_mac[1], rx_info.sl_mac[2],
			rx_info.sl_mac[3], rx_info.sl_mac[4], rx_info.sl_mac[5]);

	return sz;
}

static ssize_t cps8601_show_fw_crc_result(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	ssize_t sz = 0;
	struct i2c_client *client = to_i2c_client(dev);
	struct cps8601_data *data = i2c_get_clientdata(client);

	if (data->fw_crc_result)
		sz += snprintf(buf+sz, PAGE_SIZE-sz, "FW CRC result OK.\n");
	else
		sz += snprintf(buf+sz, PAGE_SIZE-sz, "FW CRC result FAIL.\n");

	return sz;
}

static DEVICE_ATTR(id, 0444, cps8601_show_id, NULL);
static DEVICE_ATTR(reg, 0664, cps8601_show_reg, cps8601_store_reg);
static DEVICE_ATTR(cmd, 0664, cps8601_show_cmd, cps8601_store_cmd);
static DEVICE_ATTR(reset, 0664, cps8601_show_reset, cps8601_store_reset);
static DEVICE_ATTR(stat, 0444, cps8601_show_stat, NULL);
static DEVICE_ATTR(update, 0664, cps8601_show_update, cps8601_store_update);
static DEVICE_ATTR(enable32bit, 0220, NULL, cps8601_store_enable32bit);
static DEVICE_ATTR(cali_data, 0444, cps8601_show_cali_data, NULL);
static DEVICE_ATTR(rx_info, 0444, cps8601_show_rx_info, NULL);
static DEVICE_ATTR(fw_crc_result, 0444, cps8601_show_fw_crc_result, NULL);

static struct attribute *cps8601_attributes[] = {
	&dev_attr_id.attr,
	&dev_attr_reg.attr,
	&dev_attr_cmd.attr,
	&dev_attr_reset.attr,
	&dev_attr_stat.attr,
	&dev_attr_update.attr,
	&dev_attr_enable32bit.attr,
	&dev_attr_cali_data.attr,
	&dev_attr_rx_info.attr,
	&dev_attr_fw_crc_result.attr,
	NULL
};

static const struct attribute_group cps8601_attr_group = {
	.attrs = cps8601_attributes,
};

static int cps8601_create_attr(struct i2c_client *client)
{
	int err = 0;
	err = sysfs_create_group(&client->dev.kobj, &cps8601_attr_group);
	return err;
}

static int cps8601_init(struct cps8601_data *data)
{
	int ret;
	struct i2c_client *client = data->client;

	cps8601_read_byte(client, CHIP_ID_L_REG, data->chip_id);
	ret = cps8601_read_byte(client, CHIP_ID_H_REG, data->chip_id+1);
	if (ret <= 0)
		dev_err(&client->dev, "read chip id error.");
	else
		dev_info(&client->dev, "read chip id 0x%02x%02x.", data->chip_id[1], data->chip_id[0]);

	if (data->chip_id[1] != 0x86 && data->chip_id[0] != 0x01) {
		dev_err(&client->dev, "error chip id. maybe not in valid status, force upgrade fw.");
		data->ver_num[0] = 0;
		data->ver_num[1] = 0;
		return -1;
	}

	cps8601_read_byte(client, FW_VER_L_REG, data->ver_num);
	ret = cps8601_read_byte(client, FW_VER_H_REG, data->ver_num+1);
	if (ret <= 0) {
		dev_err(&client->dev, "read version number error.");
		data->ver_num[0] = 0;
		data->ver_num[1] = 0;
		return ret;
	}

	return  ret;
}

void download_work_func(struct work_struct *work)
{
	struct cps8601_data *data = container_of(work, struct cps8601_data, download_work);

	/* STEP 1. Public fw version require below action */
	reset_cps8601(data->client);

	/* STEP 2. download the firmware */
	download_fw(data->client);
}

static bool download_fw_if_need(struct cps8601_data *data)
{
	dev_info(&(data->client->dev), "fw version check. current version: 0x%02x%02x, new version: 0x%02x%02x.",
					data->ver_num[1], data->ver_num[0], CPS8601_MTP[0xC4], CPS8601_MTP[0xC5]);

	if (CPS8601_MTP[0xC4] < data->ver_num[1]) //Major version
		return false;

	if ((CPS8601_MTP[0xC4] == data->ver_num[1]) && (CPS8601_MTP[0xC5] <= data->ver_num[0])) //Minor version
		return false;

	INIT_WORK(&(data->download_work), download_work_func);
	download_wq = create_workqueue("download wq");

	queue_work(download_wq, &(data->download_work));

	return true;
}

static void read_mac_addr(struct i2c_client* client, u16 reg, u8 *mac)
{
	for (int i=0; i<6; i++)
		cps8601_read_byte(client, reg+i, mac+i);
}

static u8 pkt_check_sum(u8 *data, u16 data_len)
{
	u8 sum = 0;
	u16 i = 0;

	if (NULL == data || 0 == data_len)
		return 0;

	for (i=0; i<data_len; i++)
		sum += data[i];

	return sum;
}

static recv_pkt_t cps8601_recv_pkt(struct i2c_client* client)
{
	u8 header;
	u8 val;
	u8 check_sum;

	cps8601_read_byte(client, PPP_HEADER, &header);

	if (0x84 == header) { //New Rx FW use 0x84
		cps8601_read_byte(client, PPP_COMMAND, &(rx_info.crc));
		cps8601_read_byte(client, PPP_DATA0, &(rx_info.capacity));
		read_mac_addr(client, PPP_DATA1, rx_info.sl_mac);

		check_sum = pkt_check_sum(rx_info.sl_mac, sizeof(rx_info.sl_mac));
		dev_info(&client->dev, " cs: 0x%02x, crc: 0x%02x", check_sum, rx_info.crc);
		if (check_sum == rx_info.crc)
			return RECV_PKT_MAC;
		else {
			dev_err(&client->dev, "ASK_PKT CRC error, MAC=%02x:%02x:%02x:%02x:%02x:%02x",
					rx_info.sl_mac[0], rx_info.sl_mac[1], rx_info.sl_mac[2],
					rx_info.sl_mac[3], rx_info.sl_mac[4], rx_info.sl_mac[5]);
			return RECV_PKT_ERR;
		}
	} else if (0x78 == header) { //Old Rx FW use 0x78
		cps8601_read_byte(client, PPP_COMMAND, &(rx_info.capacity));
		read_mac_addr(client, PPP_DATA0, rx_info.sl_mac);
		return RECV_PKT_MAC;
	} else if (0x28 == header) {
		cps8601_read_byte(client, PPP_COMMAND, &val);
		if (0x1 == val)
			return RECV_PKT_BAT_FUL;
	} else if (0x18 == header) {
		cps8601_read_byte(client, PPP_COMMAND, &val);
		if (0x1 == val) //Rx receive FSK error, re-send FSK
			cps8601_send_pkt(client, RECV_PKT_MAC);
	}

	return RECV_PKT_UNKNOWN;
}

static void cps8601_send_pkt(struct i2c_client* client, recv_pkt_t pkt_type)
{
	u8 check_sum;

	if (RECV_PKT_MAC == pkt_type) {
		check_sum = pkt_check_sum(host_sl_mac, sizeof(host_sl_mac));

		/* 注意包头字节会影响包的长度，具体参考Qi协议 */
		cps8601_write_byte(client, BC_HEADER, 0x7F);
		cps8601_write_byte(client, BC_COMMAND, check_sum);
		cps8601_write_byte(client, BC_DATA0, host_sl_mac[0]);
		cps8601_write_byte(client, BC_DATA1, host_sl_mac[1]);
		cps8601_write_byte(client, BC_DATA2, host_sl_mac[2]);
		cps8601_write_byte(client, BC_DATA3, host_sl_mac[3]);
		cps8601_write_byte(client, BC_DATA4, host_sl_mac[4]);
		cps8601_write_byte(client, BC_DATA5, host_sl_mac[5]);

		cps8601_send_fsk(client);
		dev_info(&client->dev, "FSK_PKT MAC=%02x:%02x:%02x:%02x:%02x:%02x",
				host_sl_mac[0], host_sl_mac[1], host_sl_mac[2],
				host_sl_mac[3], host_sl_mac[4], host_sl_mac[5]);
	} else if (RECV_PKT_BAT_FUL == pkt_type) {
		cps8601_write_byte(client, BC_HEADER, 0x2F);
		cps8601_write_byte(client, BC_COMMAND, 0x01);
		cps8601_write_byte(client, BC_DATA0, 0x00);

		cps8601_send_fsk(client);
		dev_info(&client->dev, "FSK_PKT BAT_FULL reply");
	}
}

#if IS_ENABLED(AUTO_Q_CALIBRATE_SUPPORT)
void auto_update_q_value(struct i2c_client* client)
{
	u8 cnt;
	u16 rx_width = 0;
	u16 cali_width = 0;

	cps8601_read_byte(client, RX_WIDTH_L, (u8*)&rx_width);
	cps8601_read_byte(client, RX_WIDTH_H, (u8*)&rx_width+1);
	cps8601_read_byte(client, CALI_WIDTH_L, (u8*)&cali_width);
	cps8601_read_byte(client, CALI_WIDTH_H, (u8*)&cali_width+1);

	dev_info(&client->dev, "%s rx_width:0x%04x, cali_width:0x%04x", __func__, rx_width, cali_width);

	if ((rx_width - cali_width < DELTA_WIDTH_THRESHOLD) && (rx_width > LOWEST_WIDTH_THRESHOLD)) {
		cps8601_read_byte(client, CALI_CNT, &cnt);
		cps8601_write_byte(client, SAVE_Q_CNT, cnt);
		cps8601_write_byte(client, SAVE_Q_WIDTH_L, (cali_width-20)&0xFF);
		cps8601_write_byte(client, SAVE_Q_WIDTH_H, (cali_width-20)>>8);
		cps8601_write_byte(client, CMD2_REG, 0x01);
	}
}
#endif

void cps8601_handle_int_l8(struct cps8601_data *data)
{
	u8 value = 0;
	recv_pkt_t pkt_type;
	struct i2c_client *client = data->client;
	char *envp[4] = {uevent_str[0], NULL, NULL, NULL};

	mutex_lock(&i2c_mutex);
	cps8601_read_byte(client, INT_FLAG_L_REG, &value);
	cps8601_write_byte(client, INT_CLR_L_REG, value);
	mutex_unlock(&i2c_mutex);

	if (value & INT_CFGP) { //We use INT_CFGP instead of INT_RX_ATTACH, cause latter may come from foreign object
		cps8601_stat = STAT_TX_MODE;
		gpio_direction_output(data->wake_gpio, 1);
		dev_info(&client->dev, "chimay pen exist, start charging");

		rx_info.attach = true;
		memset(uevent_str[0], '\0', UEVENT_STR_LEN);
		sprintf(uevent_str[0], "ATTACH=1");
		kobject_uevent_env(&client->dev.kobj, KOBJ_ADD, envp);

		input_report_switch(data->hall_input, SW_PEN_INSERTED, 1);
		input_sync(data->hall_input);
	}

	if (value & INT_ASK) {
		pkt_type = cps8601_recv_pkt(client);
		if (RECV_PKT_BAT_FUL == pkt_type) {
			dev_info(&client->dev, "ASK_PKT BAT_FULL");
			cps8601_send_pkt(client, pkt_type);

			cps8601_enter_lpm(client);
			memset(uevent_str[0], '\0', UEVENT_STR_LEN);
			sprintf(uevent_str[0], "BAT_FULL=true");
			kobject_uevent_env(&client->dev.kobj, KOBJ_CHANGE, envp);
		} else if (RECV_PKT_MAC == pkt_type) {
			dev_info(&client->dev, "ASK_PKT MAC");
			cps8601_send_pkt(client, pkt_type);

			envp[1] = uevent_str[1];
			memset(uevent_str[0], '\0', UEVENT_STR_LEN);
			memset(uevent_str[1], '\0', UEVENT_STR_LEN);
			sprintf(uevent_str[0], "CAPACITY=%d", rx_info.capacity);
			sprintf(uevent_str[1], "MAC=%02x:%02x:%02x:%02x:%02x:%02x",
					rx_info.sl_mac[0], rx_info.sl_mac[1], rx_info.sl_mac[2],
					rx_info.sl_mac[3], rx_info.sl_mac[4], rx_info.sl_mac[5]);
			kobject_uevent_env(&client->dev.kobj, KOBJ_CHANGE, envp);

			cancel_delayed_work(&(data->ask_pkt_work));
#if IS_ENABLED(AUTO_Q_CALIBRATE_SUPPORT)
			auto_update_q_value(client);
#endif
		}
	}

	if (value & INT_EPT) {
		dev_info(&client->dev, "Exception1 value=0x%02x", value);
		cps8601_enter_lpm(client);
	}
}

void cps8601_handle_int_h8(struct cps8601_data *data)
{
	u8 value = 0;
	struct i2c_client *client = data->client;
	char *envp[2] = {uevent_str[0], NULL};

	cps8601_read_byte(client, INT_FLAG_H_REG, &value);
	cps8601_write_byte(client, INT_CLR_H_REG, value);

	if (value & (INT_RX_ATTACH >> 8)) {
		dev_info(&client->dev, "Rx event coming.");
		schedule_delayed_work(&(data->ask_pkt_work), msecs_to_jiffies(700));
	}

	if (value & (INT_RX_REMOVE >> 8)) {
		dev_info(&client->dev, "chimay pen no exist, stop charging.");
		gpio_direction_output(data->wake_gpio, 0);
		cps8601_enter_lpm(client);

		rx_info.attach = false;
		memset(uevent_str[0], '\0', UEVENT_STR_LEN);
		sprintf(uevent_str[0], "ATTACH=0");
		kobject_uevent_env(&client->dev.kobj, KOBJ_REMOVE, envp);
		input_report_switch(data->hall_input, SW_PEN_INSERTED, 0);
		input_sync(data->hall_input);
	}

	if (value & (INT_Q_CALI >> 8)) {//Q_CALI finish
		cps8601_stat = STAT_CALIBRATE_FINISH;
		dev_info(&client->dev, "calibrating finish.");
		cps8601_enter_lpm(client);
	}

	if (value & (INT_ERR_OTHER >> 8)) {
		dev_info(&client->dev, "Exception2 value=0x%02x", value);
		cps8601_enter_lpm(client);
	}
}

static irqreturn_t cps8601_interrupt_handler(int irq, void *priv)
{
	struct cps8601_data *data = priv;

	pm_wakeup_event(&(data->client->dev), 1500); //wake up about 1500ms

	return IRQ_WAKE_THREAD;
}

static irqreturn_t cps8601_thread_handler(int irq, void *priv)
{
	struct cps8601_data *data = priv;
	struct i2c_client *client = data->client;

	cps8601_handle_int_l8(data);
	cps8601_handle_int_h8(data);

	msleep(10); //wait at least 5ms for 8601 pull up INT pin

	return IRQ_HANDLED;
}

/*
 * 由于平台有中断漏处理问题，当笔吸入进来，首个中断正常接收，
 * 但是后面的 CFG和ASK 包中断丢失，由于后面的包时间点比较固定，
 * 所以单独起一个delay work，超时到二次检查中断标志，进行处理。
 */
static void ask_pkt_work_func(struct work_struct *work)
{
	struct cps8601_data *data = container_of(work, struct cps8601_data, ask_pkt_work.work);
	dev_info(&(data->client->dev), "%s double check ASK\n", __func__);
	cps8601_handle_int_l8(data);
}

static int cps8601_request_io_port(struct cps8601_data *data)
{
	int ret = 0;

	ret = gpio_request(data->wake_gpio, "wake_cps8601");
	if (ret < 0) {
		ret = -ENODEV;
		return ret;
	}

	gpio_direction_output(data->wake_gpio, 0);

	ret = gpio_request(data->boost_gpio, "boost_chg_en");
	if (ret < 0) {
		ret = -ENODEV;
		return ret;
	}

	cps8601_hw_reset(data);

	return ret;
}

#ifdef CONFIG_OF
static int cps8601_parse_dt(struct device *dev, struct cps8601_data *data)
{
	struct device_node *node = dev->of_node;
	int r;

	if (!node)
		return -ENODEV;

	r = of_get_named_gpio(node, "boost-gpios", 0);
	if (r < 0) {
		return -EINVAL;
	}

	data->boost_gpio = r;

	r = of_get_named_gpio(node, "wake-gpios", 0);
	if (r < 0) {
		return -EINVAL;
	}

	data->wake_gpio = r;

	if (of_property_read_bool(node, "support-irq-wake"))
		irq_wake_flag = true;

	return 0;
}

static const struct of_device_id cps8601_of_match[] = {
	{ .compatible = "cps8601" },
	{}
};
MODULE_DEVICE_TABLE(of, cps8601_of_match);

#else
static int cps8601_parse_dt(struct device *dev, struct cps8601_data *data)
{
	return -ENODEV;
}
#endif


static int cps8601_probe(struct i2c_client *client,
			  const struct i2c_device_id *id)
{
	struct cps8601_data *data;
	u32 type;
	int ret;

	dev_info(&client->dev, "enter %s", __func__);
	if (!i2c_check_functionality(client->adapter, I2C_FUNC_SMBUS_BYTE_DATA)) {
		dev_err(&client->dev, "Failed check I2C functionality\n");
		return -ENODEV;
	}

	memset(&rx_info, 0, sizeof(rx_info));
	data = kzalloc(sizeof(struct cps8601_data), GFP_KERNEL);
	if (!data)
		return -ENOMEM;

	i2c_set_clientdata(client, data);
	data->client = client;

	ret = cps8601_parse_dt(&client->dev, data);
	if (ret < 0) {
		pr_err("%s: failed to parse devicetree", __func__, ret);
		goto err;
	}

	cps8601_request_io_port(data);
	ret = cps8601_init(data);

	if (!download_fw_if_need(data))
		cps8601_enter_lpm(client); //enter lpm only when no need download fw

	rk_vendor_read(SL_MAC_ID, host_sl_mac, 6);
	dev_info(&client->dev, "rk_vendor_read, %02x:%02x:%02x:%02x:%02x:%02x",
					host_sl_mac[0], host_sl_mac[1], host_sl_mac[2],
					host_sl_mac[3], host_sl_mac[4], host_sl_mac[5]);

	data->hall_input = devm_input_allocate_device(&client->dev);
	if (!data->hall_input) {
		dev_err(&client->dev, "Can't allocate hall input dev\n");
		goto err;
	}
	data->hall_input->name = "pen insert event";
	input_set_capability(data->hall_input, EV_SW, SW_PEN_INSERTED);

	ret = input_register_device(data->hall_input);
	if (ret) {
		dev_err(&client->dev, "Unable to register input device, error: %d\n", ret);
		goto err;
	}

	INIT_DELAYED_WORK(&(data->ask_pkt_work), ask_pkt_work_func);

	if (client->irq <= 0) {
		dev_err(&client->dev, "no valid irq defined\n");
		goto err;
	}

	type = irqd_get_trigger_type(irq_get_irq_data(client->irq));
	if (type != IRQF_TRIGGER_LOW && type != IRQF_TRIGGER_FALLING) {
		dev_err(&client->dev,
			"unsupported IRQ trigger specified (%x)\n", type);
		goto err;
	}

	ret = devm_request_threaded_irq(&client->dev, client->irq,
			cps8601_interrupt_handler, cps8601_thread_handler,
			type, "cps8601_irq", data);
	if (ret) {
		dev_err(&client->dev, "request irq (%d) failed\n", client->irq);
		goto err;
	}

	if (irq_wake_flag) {
		if (irq_set_irq_wake(client->irq, 1))
			dev_err(&client->dev, "set irq (%d) wake failed\n", client->irq);
		else
			dev_info(&client->dev, "set irq (%d) wake\n", client->irq);
	}

	ret = cps8601_create_attr(client);
	if (ret) {
		goto err;
	}

	return 0;

err:
	kfree(data);
	return ret;
}

static int cps8601_remove(struct i2c_client *client)
{
	struct cps8601_data *data = i2c_get_clientdata(client);

	sysfs_remove_group(&client->dev.kobj, &cps8601_attr_group);

	if (download_wq)
		destroy_workqueue(download_wq);

	if (data)
		kfree(data);

	return 0;
}

static const struct i2c_device_id cps8601_id[] = {
	{ "cps8601", 0 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, cps8601_id);

static int cps8601_suspend(struct device *dev)
{
	return 0;
}

static int cps8601_resume(struct device *dev)
{
	return 0;
}

const struct dev_pm_ops cps8601_pm_ops = {
	.suspend = cps8601_suspend,
	.resume  = cps8601_resume,
};

static struct i2c_driver cps8601_driver = {
	.driver = {
		.owner = THIS_MODULE,
		.name = "cps8601",
#ifdef CONFIG_OF
		.of_match_table = cps8601_of_match,
#endif
		.pm = &cps8601_pm_ops,
	},
	.probe  = cps8601_probe,
	.remove = cps8601_remove,
	.id_table = cps8601_id,
};

static int32_t __init cps8601_driver_init(void)
{
	return i2c_add_driver(&cps8601_driver);
}

static void __exit cps8601_driver_exit(void)
{
	i2c_del_driver(&cps8601_driver);
}

late_initcall(cps8601_driver_init);
module_exit(cps8601_driver_exit);
//module_i2c_driver(cps8601_driver);

MODULE_AUTHOR("Lin Zhiqiang");
MODULE_DESCRIPTION("CPS8601 wireless charger driver");
MODULE_LICENSE("GPL");
