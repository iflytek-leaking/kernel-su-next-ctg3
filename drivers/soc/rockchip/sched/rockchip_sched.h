/* SPDX-License-Identifier: (GPL-2.0+ OR MIT) */

/* Copyright (c) 2023 Fuzhou Rockchip Electronics Co., Ltd */

#ifndef _ROCKCHIP_SCHED
#define _ROCKCHIP_SCHED

#include <linux/module.h>
#include <linux/sched.h>
#include <linux/types.h>

extern unsigned int sysctl_input_boost_ms;
extern unsigned int sysctl_input_boost_freq[8];

extern int input_boost_init(void);

#endif