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

#include<linux/string.h>
#include <linux/kernel.h>
#include <linux/firmware.h>

#include "vi5300_api.h"
#include "vi5300_firmware.h"

#define API_V32_FW_NAME "VI5300_Firmware_R03_V5.9.bin"
#define API_V33_FW_NAME "VI5300_Firmware_R03_V5.28.bin"

uint8_t Firmware[FIRMWARE_NUM];

uint32_t LoadFirmware(VI5300_DEV dev)
{
	const struct firmware *vi5300_firmware;
	char *fw_name;
	uint32_t data_size;
	int err, version = -1;

	version = vi5300_api_get_version_value();
	if (version == VI5300_API_VERSION_V3_2) {
		fw_name = API_V32_FW_NAME;
	} else {
		fw_name = API_V33_FW_NAME;
	}
	vi5300_infomsg("selects %s\n", (const char *)fw_name);

	err = request_firmware(&vi5300_firmware, (const char *)fw_name, dev->dev);
	if (err) {
		vi5300_errmsg("Firmware version err!\n");
		return -1;
	}

	if (err || !vi5300_firmware) {
		vi5300_errmsg("Firmware request failed!\n");
		return err;
	} else {
		vi5300_infomsg("Firmware request succeeded!\n");
	}
	data_size = (uint32_t)vi5300_firmware->size;
	vi5300_infomsg("vi5300_firmware size:%d\n", data_size);

	memcpy(Firmware, vi5300_firmware->data, vi5300_firmware->size);
	release_firmware(vi5300_firmware);
	return data_size;
}
