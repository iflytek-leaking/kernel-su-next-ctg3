/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Rockchip MULTI DAIS driver
 *
 * Copyright (C) 2018 Fuzhou Rockchip Electronics Co., Ltd
 * Copyright (C) 2024-2025 Anhui Yunshu Zhihui Technology Co., Ltd.
 *
 */

#ifndef _ROCKCHIP_MULTI_DAIS_H
#define _ROCKCHIP_MULTI_DAIS_H

#define MAX_DAIS 4

#define SND_DMAENGINE_MPCM_DRV_NAME	"snd_dmaengine_mpcm"

struct rk_dai {
	struct device *dev;
	struct device_node *of_node;
	struct snd_soc_dai *dai;
	unsigned int fmt;
	unsigned int fmt_msk;
	bool always_on;
	bool trcm;
};

struct rk_mdais_dev {
	struct device *dev;
	struct rk_dai *dais;
	struct snd_soc_component *pcm_comp;
	unsigned int *playback_channel_maps;
	unsigned int *capture_channel_maps;
	int num_dais;
};

int snd_dmaengine_mpcm_register(struct rk_mdais_dev *mdais);
void snd_dmaengine_mpcm_unregister(struct device *dev);
int dmaengine_mpcm_trcm_dma_guard_ctrl(struct snd_soc_component *component,
				       int stream, bool en);

#endif
