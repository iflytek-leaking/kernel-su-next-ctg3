// SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (C) 2023 Rockchip Electronics Co., Ltd.
 */
#include <linux/sysctl.h>
#include "rockchip_sched.h"

static unsigned int one_hundred_thousand = 100000;
unsigned int sysctl_input_boost_ms = 200;
unsigned int sysctl_input_boost_freq[8] = {1200000, 1200000, 1200000, 1200000, 1200000, 1200000, 1200000, 1200000};

static struct ctl_table input_boost_sysctls[] = {
	{
		.procname	= "input_boost_ms",
		.data		= &sysctl_input_boost_ms,
		.maxlen		= sizeof(unsigned int),
		.mode		= 0644,
		.proc_handler	= proc_dointvec_minmax,
		.extra1		= SYSCTL_ZERO,
		.extra2		= &one_hundred_thousand,
	},
	{
		.procname	= "input_boost_freq",
		.data		= &sysctl_input_boost_freq,
		.maxlen		= sizeof(unsigned int) * 8,
		.mode		= 0644,
		.proc_handler	= proc_dointvec_minmax,
		.extra1		= SYSCTL_ZERO,
		.extra2		= SYSCTL_INT_MAX,
	},
	{ }
};

static struct ctl_table sched_table[] = {
	{
		.procname	= "input_boost",
		.mode		= 0555,
		.child		= input_boost_sysctls,
	},
	{ }
};

static struct ctl_table rockchip_base_table[] = {
	{
		.procname	= "rockchip",
		.mode		= 0555,
		.child		= sched_table,
	},
	{ }
};

static int rockchip_sched_init(void)
{
	input_boost_init();

	register_sysctl_table(rockchip_base_table);

	return 0;
}

late_initcall(rockchip_sched_init);

MODULE_AUTHOR("Liang Chen <cl@rock-chips.com>");
MODULE_DESCRIPTION("Rockchip Scheduler Features driver");
MODULE_LICENSE("GPL");
