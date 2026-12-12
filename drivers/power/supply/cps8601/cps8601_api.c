#include <linux/module.h>
#include <linux/mod_devicetable.h>
#include <linux/i2c.h>
#include <linux/mutex.h>
#include <linux/err.h>
#include <linux/of.h>
#include <linux/delay.h>
#include "cps8601_api.h"
#include "cps8601_fw_code.h"

struct i2c_client *i2c_client;
static int cps8601_read_dword(struct i2c_client *client, u32 cmd, u32 *databuf,
		       u8 len)
{
	int ret = 0;
	u8 regaddr[] = {cmd >> 24, cmd >> 16 & 0xff, cmd >> 8 & 0xff, cmd & 0xff};

	struct i2c_msg msgs[2] = {
		{
			.addr = client->addr,
			.len = sizeof(cmd),
			.buf = regaddr,
		}, {
			.addr = client->addr,
			.len = len,
			.buf = (u8 *)databuf,
			.flags = I2C_M_RD
		}
	};

	ret = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));
	if (ret < 0)
		dev_err(&client->dev, "failed reading register 0x%08x", cmd);
	else
		DBG("success reading register 0x%08x data 0x%08x", cmd, *databuf);

	return ret;
}

static int cps8601_write_dword(struct i2c_client *client, u32 cmd, u32 val)
{
	int ret;
	u8 buf[8];

	struct i2c_msg msgs[1] = {
		{
			.addr = client->addr,
			.len = sizeof(buf),
			.buf = buf
		}
	};

	buf[0] = cmd >> 24;
	buf[1] = (cmd >> 16) & 0xff;
	buf[2] = (cmd >> 8) & 0xff;
	buf[3] = cmd & 0xff;

	buf[7] = val >> 24; //Data is little endian
	buf[6] = (val >> 16) & 0xff;
	buf[5] = (val >> 8) & 0xff;
	buf[4] = val & 0xff;

	ret = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));
	if (ret < 0) {
		dev_err(&client->dev, "failed writing register 0x%08x", cmd);
		return ret;
	} else
		DBG("success writing register 0x%08x, val: 0x%08x, ret:%d", cmd, val, ret);

	return 0;
}

static int cps8601_write_block(struct i2c_client *client, u32 cmd, u8 *byte, u16 num)
{
	int i;
	int ret;
	u8 buf[num+4];

	struct i2c_msg msgs[1] = {
		{
			.addr = client->addr,
			.len = sizeof(buf),
			.buf = buf
		}
	};

	buf[0] = cmd >> 24;
	buf[1] = (cmd >> 16) & 0xff;
	buf[2] = (cmd >> 8) & 0xff;
	buf[3] = cmd & 0xff;

	DBG("write block data, register:0x%08x, num bytes:%d", cmd, num);
	for (i=0; i<num; i++) {
		buf[i+4] = *(byte+i);
		if (i%4 == 3)
			DBG("0x%02x%02x%02x%02x", buf[i+1], buf[i+2], buf[i+3], buf[i+4]);
	}

	ret = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));
	if (ret < 0) {
		dev_err(&client->dev, "failed writing block data.");
		return ret;
	}

	return 0;
}

/**
 * @brief Get the crc
 * @note
 * @param  start : data start address
 * @param  len : data len
 * @return u16 CRC_value;
 */
u16 get_crc(u8 *start, u16 len)
{
	u16 i, j;
	u8 *addr;
	u16 crc_in = 0x0000;
	u16 crc_poly = 0x1021;

	addr = start;
	for (i = 0; i < len; i++)
	{
		crc_in ^= (*(addr + i) << 8);
		for (j = 0; j < 8; j++)
		{
			if (crc_in & 0x8000)
				crc_in = (crc_in << 1) ^ crc_poly;
			else
				crc_in = crc_in << 1;
		}
	}

	return crc_in;
}

static int write_register(u32 reg, u32 data)
{
	return cps8601_write_dword(i2c_client, reg, data);
}

static int read_register(u32 reg, u32 *data)
{
	return cps8601_read_dword(i2c_client, reg, data, 4);
}

static int write_program_data(u32 start_address, u8 *data, u16 num)
{
	return cps8601_write_block(i2c_client, start_address, data, num);
}

static int send_bootloader_cmd(u8 cmd)
{
	//static u8 local_id = 0;
	//u8 send_data = 0;
	//send_data = cmd;// | local_id;

	//return write_register(BOOTLOADER_CMD_ADD, (u32)send_data);
	return write_register(BOOTLOADER_CMD_ADD, (u32)cmd);
}

/**
 * @brief get bootloader current state
 * @note
 * @return u8 state can be:
 * RUNNING  0x10
 * PASS     0x20
 * FAIL     0x30
 * ILLEGAL  0x40
 */
static u8 get_bootloader_flag()
{
	u32 register_data = 0;
	read_register(BOOTLOADER_FLAG_ADD, &register_data);
	return (u8)(register_data & 0xFF);
}

static operate_state check_bootloader_flag_pass()
{
	u8 bootloader_flag = 0;
	u8 try_cnt = 0;
	do
	{
		bootloader_flag = get_bootloader_flag();
		bootloader_flag &= 0xF0;
		if (bootloader_flag == FAIL || bootloader_flag == ILLEGAL)
		{
			return GET_FLAG_FAIL;
		}
		if ((++try_cnt) > GET_PASS_RETRY_MAX_CNT)
		{
			return GET_FLAG_TIMEOUT;
		}
		mdelay(2);
	} while (bootloader_flag != PASS);
	return CPS_SUCCESS;
}

static operate_state sendcmd_with_check_bootloader_pass(u8 cmd)
{
	u8 bootloader_flag = 0;
	u8 try_cnt = 0;
	send_bootloader_cmd(cmd);
	mdelay(2);
	do
	{
		bootloader_flag = get_bootloader_flag();
		bootloader_flag &= 0xF0;
		if (bootloader_flag == FAIL || bootloader_flag == ILLEGAL)
		{
			return GET_FLAG_FAIL;
		}
		if ((++try_cnt) > GET_PASS_RETRY_MAX_CNT)
		{
			return GET_FLAG_TIMEOUT;
		}
		mdelay(4);
		printk("Bootloader_flag:0x%x", bootloader_flag);
	} while (bootloader_flag != PASS);
	return CPS_SUCCESS;
}

static operate_state bootloader_test_crc()
{
	operate_state state;
	u32 register_data = 0;
	u16 crc_cal = 0;

	write_register(BOOTLOADER_WRITE_CODE_LENGTH_ADD, (u32)BOOT_HEX_SIZE);
	mdelay(2);
	crc_cal = get_crc((u8 *)BootLoader_HEX, BOOT_HEX_SIZE);
	read_register(BOOTLOADER_WRITE_CODE_LENGTH_ADD, &register_data);
	if (register_data != BOOT_HEX_SIZE)
	{
		printk("CPS8601 Bootload verfiy Fail! reg:0x%x,r:0x%x", BOOTLOADER_WRITE_CODE_LENGTH_ADD, register_data);
		return READ_DATA_FAIL | HEX_FAIL;
	}
	mdelay(25);
	state = sendcmd_with_check_bootloader_pass(CACL_CRC_TEST);
	if (state != CPS_SUCCESS)
	{
		printk("CPS8601 sendcmd_with_check_bootloader_pass return error.");
		return state;
	}

	read_register(BOOTLOADER_GET_CRC_ADD, &register_data);
	if (register_data == crc_cal)
	{
		return CPS_SUCCESS;
	}
	else
	{
		printk("CPS8601 Bootloader_CRC_Fail! read:0x%x,expect:0x%x", register_data, crc_cal);
		return GET_CRC_ERROR;
	}
}

static operate_state bootloader_cacl_app_crc(u32 lenth)
{
	operate_state state;
	u32 register_data = 0;
	u16 hex_crc = 0;

	write_register(BOOTLOADER_ADDR_BUFFER0, lenth);
	mdelay(2);

	read_register(BOOTLOADER_ADDR_BUFFER0, &register_data);
	if (lenth != register_data)
	{
		return GET_CRC_ERROR;
	}
	mdelay(2);

	state = sendcmd_with_check_bootloader_pass(CACL_CRC_APP);
	if (state != CPS_SUCCESS)
	{
		return state;
	}
	hex_crc = cur_hex.crc;

	read_register(BOOTLOADER_GET_CRC_ADD, &register_data);
	mdelay(2);
	if (register_data == hex_crc)
	{
		return CPS_SUCCESS;
	}
	else
	{
		printk("CPS8601 APP_CRC_Fail! read:0x%x,expect:0x%x", register_data, hex_crc);
		return GET_CRC_ERROR;
	}
}

/**
 * @brief wirte bootloader code data
 * @note
 * @param  startadd  bootloader write regsiter start address
 * @param  hex bootloader code start address
 * @param  hex_size bootloader hex size
 * @param  block_size the block size that divide the bootloader into blocks size
 * @return operate_state operate result
 */
static operate_state write_hex_data(u32 startadd, u8 hex[], u16 hex_size, u16 block_size)
{
	u16 load_pointer = 0;
	operate_state state;
	u16 segment = hex_size / block_size;
	u16 reminder = hex_size % block_size;
	for (load_pointer = 0; load_pointer < segment; load_pointer++)
	{
		state = write_program_data(startadd + load_pointer * block_size, &hex[load_pointer * block_size], block_size);
		if (state != CPS_SUCCESS)
		{
			return WRITE_FAIL;
		}
		mdelay(2);
	}
	if (reminder)
	{
		load_pointer *= block_size;
		state = write_program_data(startadd + load_pointer, &hex[load_pointer], reminder);
		if (state != CPS_SUCCESS)
		{
			return WRITE_FAIL;
		}
	}
	mdelay(2);
	return state;
}

/**
 * @brief wirte firmware code to SRAM
 * @note
 * @param  hexaddr firmware hex address
 * @param  size firemware hex size
 * @return operate_state operate result
 */
static operate_state write_progarm_hex_data(u8 hexaddr[], u16 size)
{
	u16 load_poiner = 0;
	operate_state state;
	u16 segment = size / PGM_HEX_WRITE_BUF_SIZE;
	u16 reminder = size % PGM_HEX_WRITE_BUF_SIZE;
	u32 wirte_add = BOOTLOADER_ADDR_BUFFER0;
	u32 wirte_cmd;
	write_hex_data(wirte_add, hexaddr, PGM_HEX_WRITE_BUF_SIZE, PGM_HEX_ONCE_BLOCK_SIZE);
	mdelay(1);
	send_bootloader_cmd(PGM_BUFFER0);
	mdelay(15);
	for (load_poiner = 1; load_poiner < segment; load_poiner++)
	{
		if (load_poiner % 2)
		{
			wirte_add = BOOTLOADER_ADDR_BUFFER1;
			wirte_cmd = PGM_BUFFER1;
		}
		else
		{
			wirte_add = BOOTLOADER_ADDR_BUFFER0;
			wirte_cmd = PGM_BUFFER0;
		}
		write_hex_data(wirte_add, &hexaddr[load_poiner * PGM_HEX_WRITE_BUF_SIZE], PGM_HEX_WRITE_BUF_SIZE, PGM_HEX_ONCE_BLOCK_SIZE);
		state = check_bootloader_flag_pass();
		if (state != CPS_SUCCESS)
		{
			printk("Transimit Data ERROR! Add:%d", load_poiner * PGM_HEX_WRITE_BUF_SIZE);
			return state;
		}
		send_bootloader_cmd(wirte_cmd);
		mdelay(10);
	}
	if (reminder)
	{
		if (load_poiner % 2)
		{
			wirte_add = BOOTLOADER_ADDR_BUFFER0;
			wirte_cmd = PGM_BUFFER0;
		}
		else
		{
			wirte_add = BOOTLOADER_ADDR_BUFFER1;
			wirte_cmd = PGM_BUFFER1;
		}
		load_poiner *= PGM_HEX_WRITE_BUF_SIZE;
		write_hex_data(wirte_add, &hexaddr[load_poiner], reminder + 1, PGM_HEX_ONCE_BLOCK_SIZE);
		state = check_bootloader_flag_pass();
		if (state != CPS_SUCCESS)
		{
			printk("Transimit Data ERROR! Add:%d", load_poiner);
			return state;
		}
		sendcmd_with_check_bootloader_pass(wirte_cmd);
		mdelay(2);
	}

	return CPS_SUCCESS;
}

static operate_state check_ic(void)
{
	operate_state state = CPS_SUCCESS;
	u32 register_data = 0;
	state |= write_register(ACCESS_32BIT_REG_ADD, ENABLE_32BIT_ADD_ACCESS); // Enable 32bit wide register address access
	mdelay(110);
	read_register(ACCESS_32BIT_REG_ADD, &register_data);
	if (register_data != ENABLE_32BIT_ADD_ACCESS)
	{
		printk("Check Fail %08x", register_data);
		return READ_DATA_FAIL | CHECK_IC_FAIL;
	}
	mdelay(25);
	state |= write_register(CLKCTRL_REG_I2C_BUS_MODE, I2C_BUS_MODE_LITTLE_ENDIAN); // CLKCTRL_REG_I2C_BUS_MODE
	if (state != CPS_SUCCESS)
	{
		printk("Check Fail %08x", CLKCTRL_REG_I2C_BUS_MODE);
		return state | CHECK_IC_FAIL;
	}
	else
	{
		printk("Find CPS8601!");
		return CPS_SUCCESS;
	}
}

static operate_state download_boot(void)
{
	operate_state state = CPS_SUCCESS;
	u32 boot_address = 0x20000000;
	u8 i;
	const Register_Data reg_write_scq[] =
	{
		{CLKCTRL_PASSWORD, ENABLE_PASSWORD, 2},
		{CLKCTRL_SYSCONFIG, RESET_MCU, 2},
		{DMACTRL_CHANNEL, DISABLE_ALL_CHANNEL, 2},
		{CLKCTRL_WATCHDOG_LOAD, WATCH_DOG_RELOAD_MAX, 385},
		{CLKCTRL_REG_I2C_BUS_MODE, I2C_BUS_MODE_BIG_ENDIAN, 3},
		{0, 0, 0},
		{CLKCTRL_REG_I2C_BUS_MODE, I2C_BUS_MODE_LITTLE_ENDIAN, 3},
		{CLKCTRL_TRIM_DIS, TRIMING_LOAD_DISABLED, 2},
		{CLKCTRL_SYSCONFIG, SET_BOOT_SOURCE_SRAM, 115}
	};

	for (i = 0; i < 9; i++)
	{
		if (reg_write_scq[i].add != 0)
		{
			state = write_register(reg_write_scq[i].add, reg_write_scq[i].w_data);
			if (state != CPS_SUCCESS)
			{
				printk("CPS8601 Wirte REG ERROR,ADD:0x%x", reg_write_scq[i].add);
				return state;
			}
			mdelay(reg_write_scq[i].inteval_ms);
		}
		else
		{
			if (write_hex_data(boot_address, (u8 *)BootLoader_HEX, BOOT_HEX_SIZE, BOOT_HEX_BLOCK) != CPS_SUCCESS)
			{
				printk("CPS8601 Wirte Bootloader code ERROR");
				return BOOT_FAIL;
			}
		}
	}
	printk("CPS8601 Check_IC\n");
	/*After successful download bootloader,check ic again*/
	if (check_ic())
	{
		return CHECK_IC_FAIL;
	}
	state = bootloader_test_crc();
	if (state != CPS_SUCCESS)
	{
		printk("CPS8601 Bootload CRC Fail");
		return state;
	}
	mdelay(3);
	printk("CPS8601 Bootlaoder Code Download SUCCESS!");
	return state;
}

static operate_state download_hex(void)
{
	operate_state state = CPS_SUCCESS;

	state = send_bootloader_cmd(PGM_BUFFER3);
	if (state != CPS_SUCCESS)
	{
		return state;
	}
	mdelay(50);
	state = sendcmd_with_check_bootloader_pass(PGM_ERASER_1);
	if (state != CPS_SUCCESS)
	{
		printk("Download Hex Fail! ERASER PGM 1 ERROR!~");
		return state;
	}

	mdelay(10);
	write_progarm_hex_data(cur_hex.addr, cur_hex.size);

	if (bootloader_cacl_app_crc(cur_hex.size))
	{
		printk("Download Hex Fail! APP CRC ERROR!");
		return GET_CRC_ERROR;
	}

	state = sendcmd_with_check_bootloader_pass(PGM_WR_FLAG);
	if (state != CPS_SUCCESS)
	{
		printk("Write_MCU_FLAG_FAIL");
		return state;
	}

	printk("Download Hex SUCCESS!");
	return CPS_SUCCESS;
}

//operate_state reset_cps8601(struct i2c_client *client)
int reset_cps8601(struct i2c_client *client)
{
	i2c_client = client;

	if (check_ic())
	{
		//return CHECK_IC_FAIL;
		return -1;
	}
	if (write_register(CLKCTRL_PASSWORD, ENABLE_PASSWORD))
	{
		//return WRITE_FAIL;
		return -2;
	}
	mdelay(2);
	if(write_register(CLKCTRL_SYSCONFIG, RESET_ALL_SYSTEM))
	{
		//return WRITE_FAIL;
		return -2;
	}

	//return CPS_SUCCESS;
	return 0;
}

static void load_hex(u8 *hex_add, u16 size)
{
	cur_hex.size = size;
	cur_hex.addr = hex_add;
	cur_hex.crc = get_crc(hex_add, size);
	printk("Load HEX SUCCESS! Lenth:%d,CRC:%x", (int)cur_hex.size, (int)cur_hex.crc);
}

int download_fw(struct i2c_client *client)
{
	u8 retry = 0;
	u32 data;
	i2c_client = client;

	printk("CPS8601 Load HEX File ...\n");
	/*step 1 first load you need download firmware code*/
	load_hex((u8 *)CPS8601_MTP, sizeof(CPS8601_MTP));

	/*step 2 you need check ic is exists or not*/
	if (check_ic())
	{
		printk("CPS8601 check cps8601 failed.");
		return -1;
	}

	do {
		/*step 3 download bootloader to SRAM */
		if (download_boot())
		{
			printk("CPS8601 download cps8601 boot failed. retry=%d", retry);
		}
		/*step 4 Download firmware code*/
		else if (download_hex())
		{
			printk("CPS8601 download cps8601 MTP hex failed. retry=%d", retry);
		}
		else //sucess
			break;
	} while (retry++ < 3);

	if (retry == 3) {
		printk("CPS8601 download failed.");
		return -2;
	}

	/*step 5 reset system at last*/
	if (reset_cps8601(client))
	{
		printk("CPS8601 Reset CPS8601 FAIL!");
		return -4;
	}

	write_register(ACCESS_32BIT_REG_ADD, DISABLE_32BIT_ADD_ACCESS); // Disable 32bit wide register address access
	read_register(ACCESS_32BIT_REG_ADD, &data);

	printk("CPS8601 download HEX File finish.\n");
	return 0;
}

int enable_32bit_register(struct i2c_client *client, bool enable)
{
	u32 value;
	u32 register_data = 0;

	i2c_client = client;

	value = enable ? ENABLE_32BIT_ADD_ACCESS : DISABLE_32BIT_ADD_ACCESS;

	write_register(ACCESS_32BIT_REG_ADD, value);
	mdelay(110);
	read_register(ACCESS_32BIT_REG_ADD, &register_data);
	if (register_data != value)
	{
		printk("%s check fail %08x", __func__, register_data);
		return READ_DATA_FAIL | CHECK_IC_FAIL;
	}

	return CPS_SUCCESS;
}

int read_calibrate_data(struct i2c_client *client, u32 *data)
{
	int ret;

	if (enable_32bit_register(client, true)) {
		printk("cps8601 enable 32bit register error.\n");
		return -1;
	}

	ret = read_register(CALIBRATE_DATA_ADD, data);

	enable_32bit_register(client, false);

	return ret;
}
