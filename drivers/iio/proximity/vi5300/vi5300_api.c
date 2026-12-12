/*
 *  vi5300_module.c - Linux kernel modules for VI5300 FlightSense TOF
 *						 sensor
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 */

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/errno.h>
#include <linux/gpio.h>
#include <linux/delay.h>
#include <linux/time.h>

#include "vi5300.h"
#include "vi5300_platform.h"
#include "vi5300_firmware.h"
#include "vi5300_api.h"

#define PILEUP_A (9231000)
#define PILEUP_B (4896)
#define PILEUP_C (1922)
#define PILEUP_D (10)

#define STATUS_TOF_CONFIDENT_V3_2      ((uint32_t)0)   /* v3.2 only */
#define STATUS_TOF_SEMI_CONFIDENT_V3_2 ((uint32_t)1)   /* v3.2 only */
#define STATUS_TOF_NOT_CONFIDENT_V3_2  ((uint32_t)255) /* v3.2 only */
#define VALUE_TOF_NOT_CONFIDENT_V3_2   ((int16_t)4000) /* v3.2 only */

#define STATUS_TOF_CONFIDENT_V3_3      0               /* v3.3 only */
#define STATUS_TOF_SEMI_CONFIDENT_V3_3 6               /* v3.3 only */
#define STATUS_TOF_NOT_CONFIDENT_V3_3  7               /* v3.3 only */
#define STATUS_TOF_NO_OBJECT_V3_3      255             /* v3.3 only */

static uint32_t VI5300_Calculate_Pileup_Bias(VI5300_DEV dev, uint32_t peak, uint32_t noise, uint32_t intetimes);
static uint32_t VI5300_Calculate_Confidence(VI5300_DEV dev, uint32_t peak, uint32_t noise, uint32_t intetimes);

static int api_version = VI5300_API_VERSION_NOINIT;

void vi5300_api_set_version_value(int version)
{
	api_version = version;
	vi5300_infomsg("set version = %d\n", api_version);
}

int vi5300_api_get_version_value(void)
{
	return api_version;
}

VI5300_Error VI5300_Chip_PowerON(VI5300_DEV dev)
{
	VI5300_Error Status = VI5300_ERROR_NONE;

	//Status = gpio_direction_output(dev->xshut_gpio, 0);
	//mdelay(5);
	Status = gpio_direction_output(dev->xshut_gpio, 1);
	mdelay(5);
	if (Status != VI5300_ERROR_NONE) {
		vi5300_errmsg("Chip Power ON Failed Status = %d\n", Status);
		Status = VI5300_ERROR_POWER_ON;
	}
	return Status;
}

VI5300_Error VI5300_Chip_PowerOFF(VI5300_DEV dev)
{
	VI5300_Error Status = VI5300_ERROR_NONE;

	Status = gpio_direction_output(dev->xshut_gpio, 0);
	if (Status != VI5300_ERROR_NONE) {
		vi5300_errmsg("Chip Power OFF Failed Status = %d\n", Status);
		Status = VI5300_ERROR_POWER_OFF;
	}
	return Status;
}

void VI5300_Chip_Register_Init(VI5300_DEV dev)
{
	vi5300_write_byte(dev, VI5300_REG_MCU_CFG, 0x00);
	vi5300_write_byte(dev, VI5300_REG_SYS_CFG, 0x0C);
	vi5300_write_byte(dev, VI5300_REG_PW_CTRL, 0x00);
	vi5300_write_byte(dev, VI5300_REG_PW_CTRL, 0x01);
	vi5300_write_byte(dev, VI5300_REG_PW_CTRL, 0x00);
	vi5300_write_byte(dev, VI5300_REG_INTR_MASK, 0x21);
	vi5300_write_byte(dev, VI5300_REG_I2C_IDLE_TIME, 0x0E);
	vi5300_write_byte(dev, VI5300_REG_SPCIAL_PURP, 0x00);
	vi5300_write_byte(dev, VI5300_REG_RCO_AO, 0x80);
	vi5300_write_byte(dev, VI5300_REG_DIGLDO_VREF, 0x30);
	vi5300_write_byte(dev, VI5300_REG_PLLLDO_VREF, 0x00);
	vi5300_write_byte(dev, VI5300_REG_ANALDO_VREF, 0x30);
	vi5300_write_byte(dev, VI5300_REG_PD_RESET, 0x80);
	vi5300_write_byte(dev, VI5300_REG_I2C_STOP_DELAY, 0x80);
	vi5300_write_byte(dev, VI5300_REG_TRIM_MODE, 0x80);
	vi5300_write_byte(dev, VI5300_REG_GPIO_SINGLE, 0x00);
	vi5300_write_byte(dev, VI5300_REG_ANA_TEST_SINGLE, 0x00);
	vi5300_write_byte(dev, VI5300_REG_PW_CTRL, 0x0E);
	vi5300_write_byte(dev, VI5300_REG_PW_CTRL, 0x0F);
}

void VI5300_Wait_For_RCO_Stable(VI5300_DEV dev)
{
	vi5300_write_byte(dev, VI5300_REG_PW_CTRL, 0x0F);
	vi5300_write_byte(dev, VI5300_REG_PW_CTRL, 0x0E);
	mdelay(4);
}

VI5300_Error VI5300_Wait_For_CPU_Ready(VI5300_DEV dev)
{
	VI5300_Error Status = VI5300_ERROR_NONE;
	uint8_t stat;
	int retry = 0;

	do {
		mdelay(1);
		vi5300_read_byte(dev, VI5300_REG_DEV_STAT, &stat);
	} while ((retry++ < VI5300_MAX_WAIT_RETRY) && (stat & 0x01));
	if (retry >= VI5300_MAX_WAIT_RETRY) {
		vi5300_errmsg("CPU Busy stat = %d\n", stat);
		return VI5300_ERROR_CPU_BUSY;
	}
	return Status;
}

VI5300_Error VI5300_Init_FirmWare(VI5300_DEV dev)
{
	uint8_t  sys_cfg_data = 0, val;
	uint16_t fw_size = 0, fw_send = 0;
	VI5300_Error Status = VI5300_ERROR_NONE;

	fw_size = LoadFirmware(dev);
	if (!fw_size) {
		vi5300_errmsg("Firmware Load Failed!\n");
		return VI5300_ERROR_FW_FAILURE;
	}
	vi5300_infomsg("Firmware Load begin\n");
	VI5300_Wait_For_RCO_Stable(dev);
	vi5300_write_byte(dev, VI5300_REG_PW_CTRL, 0x08);
	vi5300_write_byte(dev, VI5300_REG_PW_CTRL, 0x0a);
	vi5300_write_byte(dev, VI5300_REG_MCU_CFG, 0x06);
	vi5300_read_byte(dev, VI5300_REG_SYS_CFG, &sys_cfg_data);
	vi5300_write_byte(dev, VI5300_REG_SYS_CFG, sys_cfg_data | (0x01 << 0));
	vi5300_write_byte(dev, VI5300_REG_CMD, 0x01);
	vi5300_write_byte(dev, VI5300_REG_SIZE, 0x02);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0, 0x0);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x01, 0x0);
	while (fw_size >= 32) {
		vi5300_write_reg_offset(dev, VI5300_REG_CMD, 0, VI5300_WRITEFW_CMD);
		vi5300_write_reg_offset(dev, VI5300_REG_SIZE, 0, 32);
		vi5300_write_multibytes(dev, VI5300_REG_SCRATCH_PAD_BASE, Firmware+fw_send * 32, 32);
		udelay(10);
		fw_send += 1;
		fw_size -= 32;
	}
	if (fw_size > 0) {
		vi5300_write_reg_offset(dev, VI5300_REG_CMD, 0, VI5300_WRITEFW_CMD);
		vi5300_write_reg_offset(dev, VI5300_REG_SIZE, 0, (uint8_t)fw_size);
		vi5300_write_multibytes(dev, VI5300_REG_SCRATCH_PAD_BASE, Firmware+fw_send*32, fw_size);
	}
	vi5300_write_byte(dev, VI5300_REG_SYS_CFG, sys_cfg_data & ~(0x01 << 0));
	vi5300_write_byte(dev, VI5300_REG_MCU_CFG, 0x06);
	vi5300_write_byte(dev, VI5300_REG_PD_RESET, 0xA0);
	vi5300_write_byte(dev, VI5300_REG_PD_RESET, 0x80);
	vi5300_write_byte(dev, VI5300_REG_MCU_CFG, 0x07);
	vi5300_write_byte(dev, VI5300_REG_PW_CTRL, 0x02);
	vi5300_write_byte(dev, VI5300_REG_PW_CTRL, 0x00);
	vi5300_infomsg("Firmware Load end\n");
	mdelay(5);
	vi5300_read_byte(dev, VI5300_REG_SPCIAL_PURP, &val);
	if (val != 0x66) {
		vi5300_errmsg("Download Firmware Failed Status = %d\n", Status);
		return VI5300_ERROR_FW_FAILURE;
	}
	return Status;
}

void VI5300_Integral_Counts_Write(VI5300_DEV dev, uint32_t inte_counts)
{
	union inte_data {
		uint32_t intecnts;
		uint8_t buf[4];
	} intedata;

	intedata.intecnts = inte_counts;
	VI5300_Wait_For_RCO_Stable(dev);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0, 0x01);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 1, 0x03);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 2, 0x01);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 3, intedata.buf[0]);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 4, intedata.buf[1]);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 5, intedata.buf[2]);
	vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_USER_CFG_CMD);
	msleep(5);
}

void VI5300_Delay_Count_Write(VI5300_DEV dev, uint16_t delay_count)
{
	union delay_data {
		uint16_t delay;
		uint8_t buf[2];
	} delaydata;

	delaydata.delay = delay_count;
	VI5300_Wait_For_RCO_Stable(dev);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0, 0x01);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 1, 0x02);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 2, 0x04);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 3, delaydata.buf[1]);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 4, delaydata.buf[0]);
	vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_USER_CFG_CMD);
	msleep(5);
}

/* v3.2 only */
VI5300_Error VI5300_Set_Integralcounts_Frame(VI5300_DEV dev, uint8_t fps, uint32_t intecoutns)
{
	VI5300_Error Status = VI5300_ERROR_NONE;
	uint32_t inte_time, fps_time, delay_time;
	uint16_t delay_counts;

	if (fps == 0 || intecoutns == 0)
		return VI5300_ERROR_INTE_FPS;

	inte_time = intecoutns * 1463 / 10;
	fps_time = 1000000000 / fps;
	delay_time = fps_time - inte_time - 1600000;
	delay_counts = (uint16_t)(delay_time / 40900);
	VI5300_Integral_Counts_Write(dev, intecoutns);
	VI5300_Delay_Count_Write(dev, delay_counts);
	return Status;
}

void VI5300_Temperature_Enable(VI5300_DEV dev, uint8_t enable)
{
	VI5300_Wait_For_RCO_Stable(dev);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0, 0x01);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x01, 0x01);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x02, 0x0E);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x03, enable);
	if (api_version == VI5300_API_VERSION_V3_2) {
		vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_USER_CFG_CMD);
	}
	mdelay(5);
}

/* v3.2 only */
void VI5300_Config_Xtalk_Ratio(VI5300_DEV dev, uint8_t ratio)
{
	VI5300_Wait_For_RCO_Stable(dev);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0, 0x01);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x01, 0x01);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x02, 0x1A);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x03, ratio);
	vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_USER_CFG_CMD);
	mdelay(5);
}

void VI5300_Get_Xtalk_Ratio(VI5300_DEV dev)
{
	uint8_t ratio;
	VI5300_Wait_For_RCO_Stable(dev);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0, 0x00);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x01, 0x01);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x02, 0x1A);
	vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_USER_CFG_CMD);
	mdelay(5);
	vi5300_read_byte(dev, VI5300_REG_SCRATCH_PAD_BASE, &ratio);
	vi5300_infomsg("vi5300 VI5300_Get_Xtalk_Ratio =%d\n",ratio);
}

VI5300_Error VI5300_Single_Measure(VI5300_DEV dev)
{
	VI5300_Error Status = VI5300_ERROR_NONE;

	Status = VI5300_Wait_For_CPU_Ready(dev);
	if (Status != VI5300_ERROR_NONE) {
		vi5300_errmsg("CPU Abnormal Single Measure!Status = %d\n", Status);
		return VI5300_ERROR_SINGLE_CMD;
	}
	VI5300_Wait_For_RCO_Stable(dev);
	Status = vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_SINGLE_RANGE_CMD);
	if (Status != VI5300_ERROR_NONE) {
		vi5300_errmsg("Single measure Failed Status = %d\n", Status);
		return VI5300_ERROR_SINGLE_CMD;
	}
	return Status;
}

VI5300_Error VI5300_Start_Continuous_Measure(VI5300_DEV dev)
{
	VI5300_Error Status = VI5300_ERROR_NONE;

	Status = VI5300_Wait_For_CPU_Ready(dev);
	if (Status != VI5300_ERROR_NONE) {
		vi5300_errmsg("CPU Abnormal Continuous Measure!Status = %d\n", Status);
		return VI5300_ERROR_CONTINUOUS_CMD;
	}
	VI5300_Wait_For_RCO_Stable(dev);
	Status = vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_CONTINOUS_RANGE_CMD);
	if (Status != VI5300_ERROR_NONE) {
		vi5300_errmsg("Continuous Measure Failed Status = %d\n", Status);
		return VI5300_ERROR_CONTINUOUS_CMD;
	}
	return Status;
}

VI5300_Error VI5300_Stop_Continuous_Measure(VI5300_DEV dev)
{
	VI5300_Error Status = VI5300_ERROR_NONE;

	Status = vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_STOP_RANGE_CMD);
	if (Status != VI5300_ERROR_NONE) {
		vi5300_errmsg("Stop Measure Failed Status = %d\n", Status);
		return VI5300_ERROR_STOP_CMD;
	}
	return Status;
}

/* v3.2 only */
VI5300_Error VI5300_Get_Measure_Data(VI5300_DEV dev)
{
	int32_t i, bias;
	uint8_t buf[32];
	uint16_t noise_level;
	int16_t millimeter, ref_tof;
	VI5300_Error Status = VI5300_ERROR_NONE;
	uint32_t lower = 0, upper = 0, ratio, lower_r, peak_tmp;
	uint32_t noise_r, peak1, peak1_r, peak2, integral_times, confidence;

	const uint32_t s_lower[10] = {16, 25, 45, 145, 258, 501, 1004, 1980, 3804, 6063};
	const uint32_t s_upper[10] = {26, 35, 61, 173, 303, 574, 1148, 2220, 4230, 6705};
	const uint32_t s_noise[10] = {19, 83, 163, 691, 1243, 2539, 5091, 10395, 20427, 33235};

	Status = vi5300_read_multibytes(dev, VI5300_REG_SCRATCH_PAD_BASE, buf, 32);
	if (Status != VI5300_ERROR_NONE) {
		vi5300_errmsg("Get Range Data Failed Status = %d\n", Status);
		return VI5300_ERROR_GET_DATA;
	}
	millimeter = *((int16_t *)(buf + 12));
	ref_tof = *((int16_t *)(buf + 20));
	noise_level = *((uint16_t *)(buf + 26));
	integral_times = *((uint32_t *)(buf + 22));
	peak1 = *((uint32_t *)(buf + 28));
	peak2 = *((uint32_t *)(buf + 8));
	integral_times = integral_times & 0x00ffffff;

	peak_tmp = peak2 * 16 / integral_times;
	bias = (int32_t)(PILEUP_A / (PILEUP_B - peak_tmp * PILEUP_D) - PILEUP_C) / PILEUP_D;
	if (bias < 0)
		bias = 0;
	millimeter = millimeter + (int16_t)bias;
	millimeter = millimeter - dev->offset_config;
	if (millimeter < 0)
		millimeter = 0;

	if (peak1 > 8000000)
		peak1_r = peak1 * 256 / integral_times * 4;
	else if (peak1 > 4000000)
		peak1_r = peak1 * 512 / integral_times * 2;
	else
		peak1_r = peak1 * 1024 / integral_times;

	noise_r = noise_level * 65536 / integral_times * 2;
	for (i = 0; i < ARRAY_SIZE(s_noise); i++) {
		if (noise_r < s_noise[i + 1]) {
			lower = (s_lower[i + 1] - s_lower[i]) * abs(noise_r - s_noise[i]) / (s_noise[i + 1] - s_noise[i]) + s_lower[i];
			upper = (s_upper[i + 1] - s_upper[i]) * abs(noise_r - s_noise[i]) / (s_noise[i + 1] - s_noise[i]) + s_upper[i];
			break;
		} else if(noise_r >= s_noise[9]) {
			lower = (s_lower[9] - s_lower[8]) * abs(noise_r - s_noise[8]) / (s_noise[9] - s_noise[8]) + s_lower[8];
			upper = (s_upper[9] - s_upper[8]) * abs(noise_r - s_noise[8]) / (s_noise[9] - s_noise[8]) + s_upper[8];
			break;
		}
	}
	if (peak1_r < lower) {
		confidence = 0;
	} else if(peak1_r > upper) {
		confidence = 100;
	} else {
		confidence = 100 * (peak1_r - lower) / (upper - lower);
	}

	dev->Rangedata.millimeter = millimeter;
	dev->Rangedata.confidence = confidence;
	ratio = (((uint32_t)noise_level) * 772 / 8 + 1993800) / 100000;
	lower_r = lower * 10 / ratio;

	if (lower_r < 101000) {
		dev->Rangedata.dmax = 13700000 / (lower_r + 3181) - 1326 * lower_r /1000000 + 415;
	} else {
		dev->Rangedata.dmax = 44620000 / (lower_r + 48830) -386 * lower_r / 10000000 + 123;
	}
	if (confidence >= 70) {
		dev->Rangedata.status = STATUS_TOF_CONFIDENT_V3_2;
	} else {
		dev->Rangedata.status = STATUS_TOF_NOT_CONFIDENT_V3_2;
		dev->Rangedata.millimeter = VALUE_TOF_NOT_CONFIDENT_V3_2;
	}
	if (millimeter < 50 && peak1 < 800000) {
		dev->Rangedata.status = STATUS_TOF_SEMI_CONFIDENT_V3_2;
		dev->Rangedata.millimeter = VALUE_TOF_NOT_CONFIDENT_V3_2;
	}

	if (dev->Rangedata.millimeter > 1200)
		dev->Rangedata.millimeter = 1200;
	else if (dev->Rangedata.millimeter < 0)
		dev->Rangedata.millimeter = 0;

	if (dev->enable_debug) {
		vi5300_infomsg("tof: %d, peak1: %d, noise: %d, reftof: %d confidence=%d dev->Rangedata.millimeter=%d\n",
			millimeter, peak1, noise_level, ref_tof, confidence,dev->Rangedata.millimeter);
	}
	return Status;
}

VI5300_Error VI5300_Get_Interrupt_State(VI5300_DEV dev)
{
	VI5300_Error Status = VI5300_ERROR_NONE;
	uint8_t stat;

	if (vi5300_api_get_version_value() != VI5300_API_VERSION_V3_3) {
		return -1;
	}
	Status = vi5300_read_byte(dev, VI5300_REG_INTR_STAT, &stat);
	if (!(stat & 0x01)) {
		vi5300_errmsg("Get Interrupt State Failed Status = %d\n", Status);
		return VI5300_ERROR_IRQ_STATE;
	}
	return Status;
}

VI5300_Error VI5300_Interrupt_Enable(VI5300_DEV dev)
{
	VI5300_Error Status = VI5300_ERROR_NONE;
	int loop = 0;
	uint8_t enable = 0;

	do {
		vi5300_read_byte(dev, VI5300_REG_INTR_MASK, &enable);
		enable |=  0x01;
		vi5300_write_byte(dev, VI5300_REG_INTR_MASK, enable);
		vi5300_read_byte(dev, VI5300_REG_INTR_MASK, &enable);
		loop++;
	} while ((loop < VI5300_MAX_WAIT_RETRY) && (!(enable & 0x01)));

	if (loop >= VI5300_MAX_WAIT_RETRY) {
		vi5300_errmsg("Enable interrupt Failed Status = %d\n", Status);
		return VI5300_ERROR_ENABLE_INTR;
	}
	return Status;
}

/* v3.2 only */
VI5300_Error VI5300_Chip_Init(VI5300_DEV dev)
{
	VI5300_Error Status = VI5300_ERROR_NONE;
	uint32_t integral;
	uint8_t frame;

	VI5300_Chip_Register_Init(dev);

	Status = VI5300_Wait_For_CPU_Ready(dev);
	if (Status != VI5300_ERROR_NONE) {
		vi5300_errmsg("Internal CPU busy!\n");
		return Status;
	}
	Status = VI5300_Interrupt_Enable(dev);
	if (Status != VI5300_ERROR_NONE) {
		vi5300_errmsg("Clear Interrupt Mask failed!\n");
		return Status;
	}
	Status = VI5300_Init_FirmWare(dev);
	if (Status != VI5300_ERROR_NONE) {
		vi5300_errmsg("Download Firmware Failed!\n");
		return Status;
	}

	integral = dev->integral_counts;
	frame = dev->frame_counts;
	Status = VI5300_Set_Integralcounts_Frame(dev, frame, integral);
	if (Status != VI5300_ERROR_NONE) {
		vi5300_errmsg("Set Integral Counts and Frame Failed!\n");
		return Status;
	}

	VI5300_Config_Xtalk_Ratio(dev, 5);
	VI5300_Get_Xtalk_Ratio(dev);
	return Status;
}

VI5300_Error VI5300_Start_XTalk_Calibration(VI5300_DEV dev)
{
	VI5300_Error Status = VI5300_ERROR_NONE;

	Status = VI5300_Wait_For_CPU_Ready(dev);
	if (Status != VI5300_ERROR_NONE) {
		vi5300_errmsg("CPU Abnormal XTALK Calibrating Status = %d\n", Status);
		return VI5300_ERROR_XTALK_CALIB;
	}
	VI5300_Wait_For_RCO_Stable(dev);
	VI5300_Temperature_Enable(dev, 0);

	Status = vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_XTALK_TRIM_CMD);
	if (Status != VI5300_ERROR_NONE) {
		vi5300_errmsg("XTALK Calibration Failed Status = %d\n", Status);
		return VI5300_ERROR_XTALK_CALIB;
	}
	return Status;
}

/* v3.2 only */
VI5300_Error VI5300_Start_Offset_Calibration(VI5300_DEV dev)
{
	VI5300_Error Status = VI5300_ERROR_NONE;
	uint8_t buf[32];
	int16_t mm, ref_tof;
	uint32_t peak, inte_t, peak_t;
	int32_t bias;
	int16_t total_m = 0, total_r = 0, offset = 0;
	int cnt = 0;
	uint8_t stat;

	VI5300_Temperature_Enable(dev, 0);
	Status = VI5300_Start_Continuous_Measure(dev);
	if (Status != VI5300_ERROR_NONE) {
		vi5300_errmsg("Offset Calibtration Start Failed!\n");
		Status = VI5300_ERROR_OFFSET_CALIB;
		goto err_exit;
	}
	while (1) {
		mdelay(35);
		Status = vi5300_read_byte(dev, VI5300_REG_INTR_STAT, &stat);
		if (Status == VI5300_ERROR_NONE) {
			if ((stat & 0x01) == 0x01) {
				Status = vi5300_read_multibytes(dev, VI5300_REG_SCRATCH_PAD_BASE, buf, 32);
				if (Status != VI5300_ERROR_NONE) {
					vi5300_errmsg("Get Range Data Failed Status = %d\n", Status);
					break;
				}
				mm = *((int16_t *)(buf + 12));
				ref_tof = *((int16_t *)(buf + 20));
				inte_t = *((uint32_t *)(buf + 22));
				peak = *((uint32_t *)(buf + 8));
				inte_t = inte_t & 0x00ffffff;
				if (peak > 65536)
					peak_t = peak * 256 / inte_t * 256;
				else
					peak_t = peak *65536 / inte_t;
				peak_t = peak_t >> 12;
				bias = (int32_t)(PILEUP_A / (PILEUP_B - peak_t * PILEUP_D) - PILEUP_C) / PILEUP_D;
				if (bias < 0)
					bias = 0;
				mm = mm + (int16_t)bias;
				total_m += mm;
				total_r += ref_tof;
				++cnt;
			} else {
				continue;
			}
		} else {
			vi5300_errmsg("Can't Get irq State!Status = %d\n", Status);
			break;
		}
		if (cnt >= 30)
			break;
	}
	Status = VI5300_Stop_Continuous_Measure(dev);
	if (Status != VI5300_ERROR_NONE) {
		vi5300_errmsg("Offset Calibtration Stop Failed!\n");
		Status = VI5300_ERROR_OFFSET_CALIB;
		goto err_exit;
	}
	offset = total_m / cnt;
	dev->OffsetData.offset_cal = offset - 100;
	dev->OffsetData.ref_tof = total_r / cnt;

err_exit:
	VI5300_Temperature_Enable(dev, 1);
	return Status;
}

/* v3.2 only */
VI5300_Error VI5300_Get_XTalk_Parameter(VI5300_DEV dev)
{
	VI5300_Error Status = VI5300_ERROR_NONE;
	uint8_t val, cg_buf[5];

	Status = vi5300_read_byte(dev, VI5300_REG_SPCIAL_PURP, &val);
	if (Status == VI5300_ERROR_NONE && val == 0xaa) {
		vi5300_write_byte(dev, VI5300_REG_SPCIAL_PURP, 0x66);
		Status = vi5300_read_multibytes(dev, VI5300_REG_SCRATCH_PAD_BASE, cg_buf, 5);
		if (Status != VI5300_ERROR_NONE) {
			vi5300_errmsg("Get XTALK parameter Failed Status = %d\n", Status);
			Status = VI5300_ERROR_XTALK_CALIB;
			goto err_exit;
		}
		dev->XtalkData.xtalk_cal = *((int8_t *)(cg_buf + 0));
		dev->XtalkData.xtalk_peak = *((uint16_t *)(cg_buf + 1));
		dev->XtalkData.xtalk_tof = *((int16_t *)(cg_buf + 3));
	} else {
		vi5300_errmsg("XTALK Calibration Failed Status = %d, val = 0x%02x\n", Status, val);
		Status = VI5300_ERROR_XTALK_CALIB;
		goto err_exit;
	}
err_exit:
	VI5300_Temperature_Enable(dev, 1);
	return Status;
}

/* v3.2 only */
VI5300_Error VI5300_Config_XTalk_Parameter(VI5300_DEV dev)
{
	VI5300_Error Status = VI5300_ERROR_NONE;

	Status = VI5300_Wait_For_CPU_Ready(dev);
	if (Status != VI5300_ERROR_NONE) {
		vi5300_errmsg("CPU Abnormal Configing XTALK Failed Status = %d\n", Status);
		return VI5300_ERROR_XTALK_CONFIG;
	}
	VI5300_Wait_For_RCO_Stable(dev);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0, VI5300_XTALKW_SUBCMD);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x01, VI5300_XTALK_SIZE);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x02, VI5300_XTALK_ADDR);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x03, *((uint8_t *)(&dev->xtalk_config)));
	vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_USER_CFG_CMD);
	mdelay(5);
	return Status;
}

VI5300_Error VI5300_Read_OTP(VI5300_DEV dev, uint8_t base, uint8_t size, uint8_t* out)
{
	int opt_size;

	if (size > 32) {
		if (vi5300_api_get_version_value() == VI5300_API_VERSION_V3_2)
			opt_size = VI5300_ERROR_OTP_SIZE_V3_2;
		else
			opt_size = VI5300_ERROR_OTP_SIZE_V3_3;
		return opt_size;
	}

	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0, 0x03);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x01, size);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x02, base);
	vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_USER_CFG_CMD);
	mdelay(5);
	vi5300_read_multibytes(dev, 0x0F, out, size);
	return 0;
}

/* v3.2 only */
VI5300_Error VI5300_Config_RefTof_Parameter(VI5300_DEV dev)
{
	VI5300_Error Status = VI5300_ERROR_NONE;
	union reftof_data {
		int16_t reftof;
		uint8_t buf[2];
	} reftofdata;

	Status = VI5300_Wait_For_CPU_Ready(dev);
	if (Status != VI5300_ERROR_NONE) {
		vi5300_errmsg("CPU Abnormal Configing RefTof Failed Status = %d\n", Status);
		return VI5300_ERROR_REFTOF_CONFIG;
	}

	reftofdata.reftof = dev->reftof_config;
	if (reftofdata.reftof <= 0) {
		VI5300_Read_OTP(dev, 0x07, 2, reftofdata.buf);
		reftofdata.reftof = (int16_t)reftofdata.buf[1] | ((int16_t)reftofdata.buf[0]) << 8;
	}
	VI5300_Wait_For_RCO_Stable(dev);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0, 0x01);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 1, 0x02);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 2, 0x17);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 3, reftofdata.buf[1]);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 4, reftofdata.buf[0]);
	vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_USER_CFG_CMD);
	mdelay(5);
	return Status;
}

VI5300_Error VI5300_Get_Measure_Data_v3_3(VI5300_DEV dev)
{
	uint8_t buf[32];
	uint32_t noise = 0, peak1 = 0, peak2 = 0, bias = 0;
	int16_t millimeter = 0;
	uint16_t xtalkcount = 0;
	uint32_t confidence = 0, integral_times = 0;
	VI5300_Error status = VI5300_ERROR_NONE;

	status |= vi5300_read_multibytes(dev, VI5300_REG_SCRATCH_PAD_BASE, buf, 32);
	if (status != VI5300_ERROR_NONE) {
		vi5300_errmsg("Get Range Data Failed Status = %d\n", status);
		return VI5300_ERROR_GET_DATA;
	}
	millimeter = *((int16_t *)(buf + 12));
	integral_times = *((uint32_t *)(buf + 22));
	peak1 = *((uint32_t *)(buf + 28));
	peak2 = *((uint32_t *)(buf + 8));
	integral_times = integral_times & 0x00ffffff;
	noise = *((uint32_t *)(buf + 26));
	noise = noise & 0x0000ffff;
	xtalkcount = *((uint16_t *)(buf + 14));
	bias = VI5300_Calculate_Pileup_Bias(dev, peak2, noise, integral_times);
	confidence = VI5300_Calculate_Confidence(dev, peak1, noise, integral_times);
	millimeter = millimeter + (int16_t)bias;
	millimeter = millimeter - dev->offset_config;
	millimeter = (millimeter < 0) ? 0 : millimeter;

	dev->Rangedata.RangeTof = millimeter;
	dev->Rangedata.RangeNoise = noise;
	dev->Rangedata.RangePeak = peak1;
	dev->Rangedata.RangeConfidence = confidence;
	dev->Rangedata.RangeCGcount = xtalkcount;
	dev->Rangedata.RangeIntegralTimes = integral_times;

	if (confidence >= 70) {
		dev->Rangedata.RangeStatus = STATUS_TOF_CONFIDENT_V3_3;
	} else if (confidence >= 30) {
		dev->Rangedata.RangeStatus = STATUS_TOF_SEMI_CONFIDENT_V3_3;
	} else if (confidence > 0) {
		dev->Rangedata.RangeStatus = STATUS_TOF_NOT_CONFIDENT_V3_3;
	} else {
		dev->Rangedata.RangeStatus = STATUS_TOF_NO_OBJECT_V3_3;
	}

	if (dev->enable_debug) {
		vi5300_infomsg("timeUSec:%d, millimeter:%d, noise:%d, peak1:%d, confidence:%d, integral_times:%d\n",
			dev->Rangedata.timeUSec, dev->Rangedata.RangeTof,
			dev->Rangedata.RangeNoise, dev->Rangedata.RangePeak,
			dev->Rangedata.RangeConfidence, dev->Rangedata.RangeIntegralTimes);
	}
	return status;
}

VI5300_Error VI5300_Chip_Init_v3_3(VI5300_DEV dev)
{
	VI5300_Error status = VI5300_ERROR_NONE;

	VI5300_Read_ChipVersion(dev);
	VI5300_Chip_Register_Init(dev);
	status = VI5300_Wait_For_CPU_Ready(dev);
	if (status != VI5300_ERROR_NONE) {
		vi5300_errmsg("Internal CPU busy!\n");
		return status;
	}
	status = VI5300_Interrupt_Enable(dev);
	if (status != VI5300_ERROR_NONE) {
		vi5300_errmsg("Clear Interrupt Mask failed!\n");
		return status;
	}
	status = VI5300_Init_FirmWare(dev);
	if (status != VI5300_ERROR_NONE) {
		vi5300_errmsg("Download Firmware Failed!\n");
		return status;
	}
	VI5300_Read_FW_Version(dev);
	return status;
}

VI5300_Error VI5300_Start_Offset_Calibration_v3_3(VI5300_DEV dev)
{
	uint8_t buf[32];
	int16_t mm = 0;
	uint32_t peak1 = 0, peak2 = 0, inte_t = 0, noise = 0, bias = 0;
	int16_t total_r = 0, total_m = 0, offset = 0, ref_tof = 0;
	int cnt = 0;
	uint8_t stat = 0;
	VI5300_Error status = VI5300_ERROR_NONE;

	status = vi5300_read_byte(dev, VI5300_REG_INTR_STAT, &stat);
	VI5300_Temperature_Enable(dev, 0);
	status = VI5300_Start_Continuous_Measure(dev);
	if (status != VI5300_ERROR_NONE) {
		vi5300_errmsg("Offset Calibtration Start Failed!\n");
		status = VI5300_ERROR_OFFSET_CALIB;
		goto err_exit;
	}
	while (1) {
		mdelay(35);
		status = vi5300_read_byte(dev, VI5300_REG_INTR_STAT, &stat);
		if (status == VI5300_ERROR_NONE) {
			if ((stat & 0x01) == 0x01) {
				status |= vi5300_read_multibytes(dev, VI5300_REG_SCRATCH_PAD_BASE, buf, 16);
				status |= vi5300_read_multibytes(dev, VI5300_REG_SCRATCH_PAD_BASE + 0x10, buf + 16, 16);
				if (status != VI5300_ERROR_NONE) {
					vi5300_errmsg("Get Range Data Failed Status = %d\n", status);
					break;
				}
				mm = *((int16_t *)(buf + 12));
				ref_tof = *((int16_t *)(buf + 20));
				inte_t = *((uint32_t *)(buf + 22));
				peak1 = *((uint32_t *)(buf + 28));
				peak2 = *((uint32_t *)(buf + 8));
				inte_t = inte_t & 0x00ffffff;
				noise = *((uint32_t *)(buf + 26));
				noise = noise & 0x0000ffff;
				bias = VI5300_Calculate_Pileup_Bias(dev, peak2, noise, inte_t);
				mm = mm + (int16_t)bias;
				total_m += mm;
				total_r += ref_tof;
				++cnt;
			} else {
				continue;
			}
		} else {
			vi5300_errmsg("Can't Get irq State!Status = %d\n", status);
			break;
		}
		if (cnt >= 30)
			break;
	}
	status = VI5300_Stop_Continuous_Measure(dev);
	if (status != VI5300_ERROR_NONE) {
		vi5300_errmsg("Offset Calibtration Stop Failed!\n");
		status = VI5300_ERROR_OFFSET_CALIB;
		goto err_exit;
	}
	offset = total_m / cnt;
	dev->OffsetData.offset_cal = offset - 100;
	dev->OffsetData.ref_tof = total_r / cnt;

err_exit:
	VI5300_Temperature_Enable(dev, 1);
	return status;
}

VI5300_Error VI5300_Get_XTalk_Parameter_v3_3(VI5300_DEV dev)
{
	uint8_t val;
	uint8_t cg_buf[5];
	VI5300_Error status = VI5300_ERROR_NONE;

	vi5300_infomsg("enter VI5300_Get_XTalk_Parameter_v3_3\n");
	status = vi5300_read_byte(dev, VI5300_REG_SPCIAL_PURP, &val);
	if (status == VI5300_ERROR_NONE && val == 0xaa) {
		status = vi5300_read_multibytes(dev, VI5300_REG_SCRATCH_PAD_BASE, cg_buf, 5);
		if (status != VI5300_ERROR_NONE) {
			vi5300_errmsg("Get XTALK parameter Failed Status = %d\n", status);
			status = VI5300_ERROR_XTALK_CALIB;
			goto err_exit;
		}
		dev->XtalkData.xtalk_cal = *((int8_t *)(cg_buf + 0));
		dev->XtalkData.xtalk_peak = *((uint16_t *)(cg_buf + 1));
		dev->XtalkData.xtalk_maxratio = *((uint8_t *)(cg_buf + 3));
	} else {
		vi5300_errmsg("XTALK Calibration Failed Status = %d, val = 0x%02x\n", status, val);
		status = VI5300_ERROR_XTALK_CALIB;
		goto err_exit;
	}

err_exit:
	mdelay(2);
	VI5300_Temperature_Enable(dev, 1);
	return status;
}

VI5300_Error VI5300_Config_XTalk_Parameter_v3_3(VI5300_DEV dev)
{
	VI5300_Error status = VI5300_ERROR_NONE;

	status = VI5300_Wait_For_CPU_Ready(dev);
	if (status != VI5300_ERROR_NONE) {
		vi5300_errmsg("CPU Abnormal Configing XTALK Failed Status = %d\n", status);
		return VI5300_ERROR_XTALK_CONFIG;
	}
	VI5300_Wait_For_RCO_Stable(dev);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0, 0x01);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x01, 0x01);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x02, 0x00);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x03, *((uint8_t *)(&dev->XtalkConfig.xtalk_config)));
	vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_USER_CFG_CMD);
	mdelay(5);

	VI5300_Wait_For_RCO_Stable(dev);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0, 0x01);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x01, 0x01);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x02, 0x1A);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x03, dev->XtalkConfig.maxratio);
	vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_USER_CFG_CMD);
	mdelay(5);
	return status;
}

VI5300_Error VI5300_Config_RefTof_Parameter_v3_3(VI5300_DEV dev)
{
	VI5300_Error status = VI5300_ERROR_NONE;
	union reftof_data {
		int16_t reftof;
		uint8_t buf[2];
	} reftofdata;

	status = VI5300_Wait_For_CPU_Ready(dev);
	if (status != VI5300_ERROR_NONE) {
		vi5300_errmsg("CPU Abnormal Configing RefTof Failed Status = %d\n", status);
		return VI5300_ERROR_REFTOF_CONFIG;
	}

	reftofdata.reftof = dev->reftof_config;
	if (reftofdata.reftof <= 0) {
		VI5300_Read_OTP(dev, 0x07, 2, reftofdata.buf);
		vi5300_errmsg("reftof: %d\n", reftofdata.reftof);
		reftofdata.reftof -= 30;
	}

	VI5300_Wait_For_RCO_Stable(dev);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0, 0x01);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 1, 0x02);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 2, 0x17);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 3, reftofdata.buf[1]);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 4, reftofdata.buf[0]);
	vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_USER_CFG_CMD);
	return status;
}

/* v3.3 only, no used */
__attribute__((unused)) static VI5300_Error VI5300_Set_Integralcounts_Frame_v3_3(VI5300_DEV dev, uint8_t fps, uint32_t intecoutns)
{
	uint32_t inte_time = 0;
	uint32_t fps_time = 0;
	uint32_t delay_time = 0;
	uint16_t delay_counts = 0;
	VI5300_Error status = VI5300_ERROR_NONE;

	if (fps == 0 || intecoutns == 0)
		return VI5300_ERROR_INTE_FPS;

	inte_time = intecoutns * 1463 / 10;
	fps_time = 1000000000 / fps;
	delay_time = fps_time - inte_time - 1600000;
	delay_counts = (uint16_t)(delay_time / 40900);

	VI5300_Integral_Counts_Write(dev, intecoutns);
	VI5300_Delay_Count_Write(dev, delay_counts);
	return status;
}

/* v3.3 only */
__attribute__((unused)) static uint8_t VI5300_Get_MA_Window_Data(VI5300_DEV dev)
{
	int i = 0;
	uint8_t sum_ma = 0, ma_val[8];

	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x00, 0x00);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x01, 0x08);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0x02, 0x06);
	vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_USER_CFG_CMD);

	mdelay(5);
	vi5300_read_multibytes(dev, VI5300_REG_SCRATCH_PAD_BASE, ma_val, 8);
	for (i = 0; i < 8; i++) {
		sum_ma += ((ma_val[i] & 0x0F) + ((ma_val[i] >> 4) & 0x0F));
	}
	return sum_ma;
}

/* v3.3 only */
static uint32_t VI5300_Calculate_Pileup_Bias(
	VI5300_DEV dev, uint32_t peak, uint32_t noise, uint32_t intetimes)
{
	uint8_t i = 0, bias = 0;
	uint32_t peak_tmp = 0;
	uint32_t xth[] = {0, 8, 20, 44, 79, 117};
	uint32_t pth[] = {0, 0, 7, 26, 52, 79};

	if (intetimes == 0) {
		return bias;
	}

	peak_tmp = (peak - noise * 3 / 8) * 16 / intetimes;
	for (i = 0; i < ARRAY_SIZE(xth) - 1; i++) {
		if (peak_tmp < xth[i + 1]) {
			bias = (pth[i + 1] - pth[i]) * (peak_tmp - xth[i]) / (xth[i + 1] - xth[i]) + pth[i];
			break;
		} else if (peak_tmp >= xth[5]) {
			bias = (pth[5] - pth[4]) * (peak_tmp - xth[4]) / (xth[5] - xth[4]) + pth[4];
			break;
		} else {
		}
	}
	return bias;
}

/* v3.3 only */
static uint32_t VI5300_Calculate_Confidence(
	VI5300_DEV dev, uint32_t peak, uint32_t noise, uint32_t intetimes)
{
	int i = 0;
	uint32_t confidence, noise_r, peak_r, lower = 0, upper = 0;
	const uint32_t s_noise[10] = {19, 83, 163, 691, 1243, 2539, 5091, 10395, 20427, 33235};
	const uint32_t s_lower[10] = {16, 25, 45, 145, 258, 501, 1004, 1980, 3804, 6063};
	const uint32_t s_upper[10] = {26, 35, 61, 173, 303, 574, 1148, 2220, 4230, 6705};

	if (peak > 8000000)
		peak_r = peak * 256 / intetimes * 4;
	else if (peak > 4000000)
		peak_r = peak * 512 / intetimes * 2;
	else
		peak_r = peak * 1024 / intetimes;

	noise_r = noise * 65536 / intetimes * 2;

	for (i = 0; i < ARRAY_SIZE(s_noise) - 1; i++) {
		if (noise_r < s_noise[i + 1]) {
			lower = (s_lower[i + 1] - s_lower[i]) * abs(noise_r - s_noise[i]) / (s_noise[i + 1] - s_noise[i]) + s_lower[i];
			upper = (s_upper[i + 1] - s_upper[i]) * abs(noise_r - s_noise[i]) / (s_noise[i + 1] - s_noise[i]) + s_upper[i];
			break;
		} else if (noise_r >= s_noise[9]) {
			lower = (s_lower[9] - s_lower[8]) * abs(noise_r - s_noise[8]) / (s_noise[9] - s_noise[8]) + s_lower[8];
			upper = (s_upper[9] - s_upper[8]) * abs(noise_r - s_noise[8]) / (s_noise[9] - s_noise[8]) + s_upper[8];
			break;
		}
	}
	if (peak_r < lower) {
		confidence = 0;
	} else if (peak_r > upper) {
		confidence = 100;
	} else {
		confidence = 100 * (peak_r - lower) / (upper - lower);
	}

	return confidence;
}

/* v3.3 only */
void VI5300_Read_ChipVersion(VI5300_DEV dev)
{
	uint8_t chipid[3] = {0};
	uint32_t ChipVersion = 0;

	vi5300_read_multibytes(dev, VI5300_REG_CHIPID_BASE, chipid, 3);
	ChipVersion = (chipid[1] << 16) + (chipid[0] << 8) + chipid[2];
	vi5300_infomsg("VI5300 ChipVersion: 0x%x\n", ChipVersion);
}

/* v3.3 only */
void VI5300_Set_Period(VI5300_DEV dev, uint32_t period)
{
	uint32_t inte_time = 0, fps_time = 0, delay_time = 0;
	uint16_t delay_counts = 0;
	union inte_data pdata = {0};
	union delay_data {
		uint16_t delay;
		uint8_t buf[2];
	} delaydata;

	if (vi5300_api_get_version_value() != VI5300_API_VERSION_V3_3) {
		return;
	}

	VI5300_Wait_For_RCO_Stable(dev);
	if (period == 0) {
		vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0, 0x00);
		vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 1, 0x02);
		vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 2, 0x04);
		vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_USER_CFG_CMD);
		mdelay(5);
		vi5300_read_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0, &delaydata.buf[1]);
		vi5300_read_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 1, &delaydata.buf[0]);
	} else {
		vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0, 0x00);
		vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 1, 0x03);
		vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 2, 0x01);
		vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_USER_CFG_CMD);
		mdelay(5);
		vi5300_read_multibytes(dev, VI5300_REG_SCRATCH_PAD_BASE, pdata.buf, 3);
		inte_time = pdata.intecnts * 1463 / 10;
		fps_time = 1000000000 / period;
		delay_time = fps_time - inte_time - 1600000;
		delay_counts = (uint16_t)(delay_time / 40900);
		delaydata.delay = delay_counts;
	}
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0, 0x01);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 1, 0x02);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 2, 0x04);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 3, delaydata.buf[1]);
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 4, delaydata.buf[0]);
	vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_USER_CFG_CMD);
	mdelay(5);
}

/* v3.3 only */
void VI5300_Read_ChipID(VI5300_DEV dev, uint8_t *chipid)
{
	if (vi5300_api_get_version_value() == VI5300_API_VERSION_V3_3) {
		VI5300_Read_OTP(dev, 0x25, 5, chipid);
	}
}

/* v3.3 only */
void VI5300_Read_FW_Version(VI5300_DEV dev)
{
	uint8_t fw_version[4];

	if (vi5300_api_get_version_value() != VI5300_API_VERSION_V3_3) {
		return;
	}
	vi5300_write_reg_offset(dev, VI5300_REG_SCRATCH_PAD_BASE, 0, 0x06);
	vi5300_write_byte(dev, VI5300_REG_CMD, VI5300_USER_CFG_CMD);
	mdelay(5);
	vi5300_read_multibytes(dev, VI5300_REG_SCRATCH_PAD_BASE, fw_version, 4);

	vi5300_infomsg("fw version: %#x %#x %#x %#x\n", fw_version[0], fw_version[1], fw_version[2], fw_version[3]);
}
