#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/init.h>
#include <linux/bitops.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/i2c.h>
#include <linux/gpio.h>
#include <linux/regmap.h>
#include <linux/delay.h>
#include <linux/acpi.h>
#include <linux/of_gpio.h>
#include <linux/of_irq.h>
#include <linux/pm_runtime.h>
#include "lsm6dsow.h"
#include "../imu.h"

const struct imu_info lsm6dsow_info = {
	.name = "lsm6dsow",
	.id = LSM6DSOW_CHIP_ID,
	.read_id = lsm6dsow_read_id,
	.chip_init = lsm6dsow_chip_init,
	.mode_set = lsm6dsow_mode_set,
	.read_acce_raw = lsm6dsow_read_acce_raw,
	.read_gyro_raw = lsm6dsow_read_gyro_raw,
	.read_asix_one = lsm6dsow_read_asix_one,
};

struct imu_reg_value_map acce_only_regs_cfg_map[] = {
	{LSM6DSOW_REG_CTRL1_XL, 0x54},//acce 208hz,16g
	{LSM6DSOW_REG_CTRL2_G,  0x00},//gyro power down
};

struct imu_reg_value_map acce_gyro_regs_cfg_map[] = {
	{LSM6DSOW_REG_CTRL1_XL, 0x54},//acce 208hz,16g
	{LSM6DSOW_REG_CTRL2_G,  0x5C},//gyro 208hz,2000dps
};

struct imu_reg_value_map powerdown_regs_cfg_map[] = {
	{LSM6DSOW_REG_CTRL1_XL, 0x00},
	{LSM6DSOW_REG_CTRL2_G,  0x00},
};

static int lsm6dsow_regs_cfg_write(struct imu_ctrb *ctrb, struct imu_reg_value_map *maparrays, int regcnt)
{
	int i, ret;

	if (ctrb == NULL)
		return -1;

	if (regcnt <= 0) {
		dev_err(ctrb->dev, "reg map len err\n");
		return -1;
	}
	for (i = 0; i < regcnt; i++) {
		ret = regmap_write(ctrb->regmap, maparrays[i].reg, maparrays[i].value);
		if (ret) {
			dev_err(ctrb->dev, "regmap write err\n");
			return -1;
		}
	}
	return 0;
}

int lsm6dsow_read_id(void *ctrbp)
{
	int ret;
	unsigned int val = 0;
	struct imu_ctrb *ctrb = (struct imu_ctrb *)ctrbp;

	if (ctrb == NULL)
		return -1;

	ret = regmap_read(ctrb->regmap, LSM6DSOW_REG_WHOAMI, &val);
	if (ret) {
		dev_err(ctrb->dev, "regmap_read err\n");
		return 0;
	}
	dev_info(ctrb->dev, "ID = 0x%02x\n", val);
	return (int)val;
}

int lsm6dsow_mode_set(void *ctrbp, int mode)
{
	int ret = 0;
	struct imu_ctrb *ctrb = (struct imu_ctrb *)ctrbp;

	if (ctrb == NULL)
		return -1;

	switch (mode) {
	case IMU_POWER_MODE_INIT:
		break;
	case IMU_POWER_MODE_DOWN:
		ret = lsm6dsow_regs_cfg_write(ctrb, powerdown_regs_cfg_map,
			sizeof(powerdown_regs_cfg_map) / sizeof(struct imu_reg_value_map));
		break;
	case IMU_POWER_ACCE_ONLY:
		ret = lsm6dsow_regs_cfg_write(ctrb, acce_only_regs_cfg_map,
			sizeof(acce_only_regs_cfg_map) / sizeof(struct imu_reg_value_map));
		break;
	case IMU_POWER_ACCE_GYRO:
		ret = lsm6dsow_regs_cfg_write(ctrb, acce_gyro_regs_cfg_map,
			sizeof(acce_gyro_regs_cfg_map) / sizeof(struct imu_reg_value_map));
		break;
	default:
		ret = -1;
	}
	dev_info(ctrb->dev, "set power:%d success\n", mode);
	return ret;
}

int lsm6dsow_chip_init(void *ctrbp)
{
	return lsm6dsow_mode_set(ctrbp, IMU_POWER_MODE_DOWN);
}

static int lsm6dsow_read_acce_gyro_raw(void *ctrbp, void *rawdatap, uint8_t reg)
{
	int ret = 0;
	uint8_t rawarrays[6] = { 0 };
	struct imu_ctrb *ctrb = (struct imu_ctrb *)ctrbp;
	struct imu_3axis_data *rawdata = (struct imu_3axis_data *)rawdatap;

	if (ctrb == NULL || rawdata == NULL) {
		return -1;
	}

	ret = regmap_bulk_read(ctrb->regmap, reg, rawarrays, sizeof(rawarrays));
	if (!ret) {
		rawdata->raw[0] = ((uint16_t)rawarrays[1]) << 8 | rawarrays[0];
		rawdata->raw[1] = ((uint16_t)rawarrays[3]) << 8 | rawarrays[2];
		rawdata->raw[2] = ((uint16_t)rawarrays[5]) << 8 | rawarrays[4];
	} else {
		dev_err(ctrb->dev, "regmap_bulk_read err:%d\n", ret);
	}
	return ret;
}

int lsm6dsow_read_acce_raw(void *ctrbp, void *rawdatap)
{
	return lsm6dsow_read_acce_gyro_raw(ctrbp, rawdatap, LSM6DSOW_REG_OUTX_L_A);
}

int lsm6dsow_read_gyro_raw(void *ctrbp, void *rawdatap)
{
	return lsm6dsow_read_acce_gyro_raw(ctrbp, rawdatap, LSM6DSOW_REG_OUTX_L_G);
}

int lsm6dsow_read_asix_one(void *ctrbp, int addr, int *datap)
{
	int ret;
	struct imu_3axis_data accedata = {0}, gyrodata = {0};

	ret = lsm6dsow_read_acce_raw(ctrbp, &accedata);
	ret = ret || lsm6dsow_read_gyro_raw(ctrbp, &gyrodata);
	switch (addr) {
	case 0:
		(*datap) = accedata.raw[0];
		break;
	case 1:
		(*datap) = accedata.raw[1];
		break;
	case 2:
		(*datap) = accedata.raw[2];
		break;
	case 3:
		(*datap) = gyrodata.raw[0];
		break;
	case 4:
		(*datap) = gyrodata.raw[1];
		break;
	case 5:
		(*datap) = gyrodata.raw[2];
		break;
	}
	return ret;
}

struct imu_info * lsm6dsow_chip_probe(struct imu_ctrb *ctrb)
{
	int chip_id = -1;

	chip_id = lsm6dsow_read_id(ctrb);
	if (chip_id == lsm6dsow_info.id) {
		dev_info(ctrb->dev, "probe sensor: %s, id = 0x%02X\n",
			lsm6dsow_info.name, lsm6dsow_info.id);
		return (struct imu_info *)&lsm6dsow_info;
	}
	return NULL;
}