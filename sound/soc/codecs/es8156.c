/*
 * SPDX-License-Identifier: GPL-2.0-only
 * es8156.c -- es8156 ALSA SoC audio driver
 * Copyright Everest Semiconductor Co.,Ltd
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 */

#include <linux/clk.h>
#include <linux/module.h>

#include <linux/delay.h>
#include <linux/i2c.h>

#include <sound/core.h>
#include <sound/pcm_params.h>
#include <sound/tlv.h>
#include <sound/soc.h>
#include <sound/soc-dapm.h>
#include <linux/gpio.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/regmap.h>
#include <linux/delay.h>
#include "es8156.h"


#define INVALID_GPIO -1

static struct snd_soc_component *es8156_codec;

/* codec private data */
struct es8156_priv {
	struct regmap *regmap;

	u8 vdda;
	u8 hp_mode;
	u8 lineout_mode;
	u8 eq;
	u8 mclk_src;
	u8 mclk_inv;
	u8 bclk_inv;
	u8 doubelspeed;

	unsigned int sysclk;
	struct snd_pcm_hw_constraint_list *sysclk_constraints;
	struct clk *mclk;
	int debounce_time;
	int hp_det_invert;
	int mastermode;
	struct delayed_work work;

	int spk_ctl_gpio;
	int hp_det_gpio;
	bool muted;
	bool hp_inserted;
	bool spk_active_level;

	struct delayed_work init_work;
	struct mutex init_mlock;
};


static void init_work_events(struct work_struct *work)
{
	struct es8156_priv *es8156 = snd_soc_component_get_drvdata(es8156_codec);
	mutex_lock(&es8156->init_mlock);
	printk("%s\n", __func__);
	/*open ClassD here*/

	mutex_unlock(&es8156->init_mlock);
}

/*
 * es8156_reset
 */
static int es8156_reset(struct snd_soc_component *codec)
{
	snd_soc_component_write(codec, ES8156_RESET_REG00, 0x1c);
	usleep_range(5000, 5500);
	return snd_soc_component_write(codec, ES8156_RESET_REG00, 0x03);
}

static void es8156_enable_spk(struct es8156_priv *es8156, bool enable)
{
	bool level;

	level = enable ? es8156->spk_active_level : !es8156->spk_active_level;
	gpio_set_value(es8156->spk_ctl_gpio, level);
}

static const char *es8156_DAC_SRC[] = {
	"Left to Left, Right to Right",
	"Right to both Left and Right",
	"Left to both Left & Right",
	"Left to Right, Right to Left"
};

static const DECLARE_TLV_DB_SCALE(dac_vol_tlv, -9600, 50, 1);
static const DECLARE_TLV_DB_SCALE(alc_gain_tlv, -2800, 400, 1);
static SOC_ENUM_SINGLE_DECL(es8165_dac_enum, ES8156_MISC_CONTROL3_REG18,
		4, es8156_DAC_SRC);
static const struct snd_kcontrol_new es8156_DAC_MUX =
	SOC_DAPM_ENUM("Route", es8165_dac_enum);

/*
*ES8156 Controls
*/
static const struct snd_kcontrol_new es8156_snd_controls[] = {
	SOC_SINGLE("DAC Automute Gate", ES8156_AUTOMUTE_SET_REG12,
			4, 15, 0),
	SOC_SINGLE("ALC ENABLE", ES8156_ALC_CONFIG1_REG15,
			0, 1, 0),
	SOC_SINGLE_TLV("ALC Gain", ES8156_ALC_CONFIG1_REG15,
			1, 7, 1, alc_gain_tlv),
	SOC_SINGLE("ALC Ramp Rate", ES8156_ALC_CONFIG2_REG16,
			4, 15, 0),
	SOC_SINGLE("ALC Window Size", ES8156_ALC_CONFIG2_REG16,
			0, 15, 0),
	SOC_DOUBLE("ALC Maximum Minimum Volume", ES8156_ALC_CONFIG3_REG17,
			4, 0, 15, 0),
	SOC_SINGLE_TLV("DAC Playback Volume", ES8156_VOLUME_CONTROL_REG14,
			0, 0xff, 0, dac_vol_tlv),
	SOC_SINGLE("HP Switch", ES8156_ANALOG_SYS3_REG22, 3, 1, 0),
	SOC_SINGLE("DAC FS MODE", ES8156_SCLK_MODE_REG02, 1, 1, 0),
};
/*
static const struct snd_kcontrol_new es8156_dac_controls =
	SOC_DAPM_SINGLE("Switch", ES8156_RESET_REG00, 3, 1, 1);
*/
static const struct snd_soc_dapm_widget es8156_dapm_widgets[] = {
	SND_SOC_DAPM_AIF_OUT("SDOUT", "I2S Capture", 0,
			ES8156_P2S_CONTROL_REG0D, 2, 0),
	SND_SOC_DAPM_AIF_IN("SDIN", "I2S Playback", 0,
			SND_SOC_NOPM, 0, 0),
	SND_SOC_DAPM_MUX("Channel Select Mux", SND_SOC_NOPM, 0, 0,
			&es8156_DAC_MUX),

	SND_SOC_DAPM_DAC("DACL", "Left Playback", ES8156_DAC_SDP_REG11, 3, 1),
	SND_SOC_DAPM_DAC("DACR", "Right Playback", ES8156_DAC_SDP_REG11, 3, 1),

	SND_SOC_DAPM_PGA("SDOUT TRISTATE", ES8156_P2S_CONTROL_REG0D,
			0, 1, NULL, 0),

	SND_SOC_DAPM_OUTPUT("SDOUT"),
	SND_SOC_DAPM_OUTPUT("LOUT"),
	SND_SOC_DAPM_OUTPUT("ROUT"),
};

static const struct snd_soc_dapm_route es8156_dapm_routes[] = {
	{"SDOUT TRISTATE", NULL, "SDIN"},
	{"SDOUT", NULL, "SDOUT TRISTATE"},

	{"Channel Select Mux", "Left to Left, Right to Right", "SDIN"},
	{"Channel Select Mux", "Right to both Left and Right", "SDIN"},
	{"Channel Select Mux", "Left to both Left & Right", "SDIN"},
	{"Channel Select Mux", "Left to Right, Right to Left", "SDIN"},

	{"DACL", NULL, "Channel Select Mux"},
	{"DACR", NULL, "Channel Select Mux"},

	{ "LOUT", NULL, "DACL" },
	{ "ROUT", NULL, "DACR" },

};

/*
 * Clock coefficient structer
 */

struct _coeff_div {
		u32	Ratio;				/*Ratio = MCLK/LRKC*/
    u32 mclk;        /* mclk frequency */
    u32 rate;        /* sample rate */
    u8 DoubleSpeed;
    u8 REG01;
    u8 DLL_ON;
    u8 lrck_h;
    u8 lrck_l;
    u8 bclk_div;
    u8 DAC_OSR;
};

static const struct _coeff_div coeff_div[] ={
    /* 8k */
    {1536,12288000, 8000, 0x00, 0x26, 0x00, 0x06, 0x00, 0x04, 0x40},
    {1024,8192000 , 8000, 0x00, 0x24, 0x00, 0x04, 0x00, 0x04, 0x40},
    {768, 6144000 , 8000, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x40},
    {512, 4096000 , 8000, 0x00, 0x22, 0x00, 0x02, 0x00, 0x04, 0x40},
    {384, 3072000 , 8000, 0x00, 0x63, 0x00, 0x01, 0x80, 0x04, 0x40},
    {256, 2048000 , 8000, 0x00, 0x21, 0x00, 0x01, 0x00, 0x04, 0x40},
    {128, 1024000 , 8000, 0x00, 0x61, 0x00, 0x00, 0x80, 0x04, 0x40},
    {64,  512000  , 8000, 0x00, 0xA1, 0x01, 0x00, 0x40, 0x02, 0x40},

    /* 11.025k */
    {1536,16934400, 11025, 0x00, 0x26, 0x00, 0x06, 0x00, 0x04, 0x40},
    {1024,11289600, 11025, 0x00, 0x24, 0x00, 0x04, 0x00, 0x04, 0x40},
    {768, 8467200 , 11025, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x40},
    {512, 5644800 , 11025, 0x00, 0x22, 0x00, 0x02, 0x00, 0x04, 0x40},
    {384, 4233600 , 11025, 0x00, 0x63, 0x00, 0x01, 0x80, 0x04, 0x40},
    {256, 2822400 , 11025, 0x00, 0x21, 0x00, 0x01, 0x00, 0x04, 0x40},
    {128, 1411200 , 11025, 0x00, 0x61, 0x00, 0x00, 0x80, 0x04, 0x40},
    {64,  705600  , 11025, 0x00, 0xA1, 0x01, 0x00, 0x40, 0x02, 0x40},

    /* 12k */
    {1536,18432000, 12000, 0x00, 0x26, 0x00, 0x06, 0x00, 0x04, 0x40},
    {1024,12288000, 12000, 0x00, 0x24, 0x00, 0x04, 0x00, 0x04, 0x40},
    {768, 9216000 , 12000, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x40},
    {512, 6144000 , 12000, 0x00, 0x22, 0x00, 0x02, 0x00, 0x04, 0x40},
    {384, 4608000 , 12000, 0x00, 0x63, 0x00, 0x01, 0x80, 0x04, 0x40},
    {256, 3072000 , 12000, 0x00, 0x21, 0x00, 0x01, 0x00, 0x04, 0x40},
    {128, 1536000 , 12000, 0x00, 0x61, 0x00, 0x00, 0x80, 0x04, 0x40},
    {64,  768000  , 12000, 0x00, 0xA1, 0x01, 0x00, 0x40, 0x02, 0x40},

    /* 16k */
    {1536,24576000, 16000, 0x00, 0x26, 0x00, 0x06, 0x00, 0x04, 0x40},
    {1024,16384000, 16000, 0x00, 0x24, 0x00, 0x04, 0x00, 0x04, 0x40},
    {768, 12288000, 16000, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x40},
    {512, 8192000 , 16000, 0x00, 0x22, 0x00, 0x02, 0x00, 0x04, 0x40},
    {384, 6144000 , 16000, 0x00, 0x23, 0x00, 0x01, 0x80, 0x04, 0x40},
    {256, 4096000 , 16000, 0x00, 0x21, 0x00, 0x01, 0x00, 0x04, 0x40},
    {128, 2048000 , 16000, 0x00, 0x61, 0x00, 0x00, 0x80, 0x04, 0x40},
    {64,  1024000 , 16000, 0x00, 0xA1, 0x01, 0x00, 0x40, 0x02, 0x40},

    /* 22.05k */
    {1536,33868800, 22050, 0x00, 0x26, 0x00, 0x06, 0x00, 0x04, 0x40},
    {1024,22579200, 22050, 0x00, 0x24, 0x00, 0x04, 0x00, 0x04, 0x40},
    {768, 16934400, 22050, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x40},
    {512, 11289600, 22050, 0x00, 0x22, 0x00, 0x02, 0x00, 0x04, 0x40},
    {384, 8467200 , 22050, 0x00, 0x63, 0x00, 0x01, 0x80, 0x04, 0x40},
    {256, 5644800 , 22050, 0x00, 0x21, 0x00, 0x01, 0x00, 0x04, 0x40},
    {128, 2822400 , 22050, 0x00, 0x61, 0x00, 0x00, 0x80, 0x04, 0x40},
    {64,  1411200 , 22050, 0x00, 0xA1, 0x01, 0x00, 0x40, 0x02, 0x40},

    /* 24k */
    {1536,36864000, 24000, 0x00, 0x26, 0x00, 0x06, 0x00, 0x04, 0x40},
    {1024,24576000, 24000, 0x00, 0x24, 0x00, 0x04, 0x00, 0x04, 0x40},
    {768, 18432000, 24000, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x40},
    {512, 12288000, 24000, 0x00, 0x22, 0x00, 0x02, 0x00, 0x04, 0x40},
    {384, 9216000 , 24000, 0x00, 0x63, 0x00, 0x01, 0x80, 0x04, 0x40},
    {256, 6144000 , 24000, 0x00, 0x21, 0x00, 0x01, 0x00, 0x04, 0x40},
    {128, 3072000 , 24000, 0x00, 0x61, 0x00, 0x00, 0x80, 0x04, 0x40},
    {64,  1536000 , 24000, 0x00, 0xA1, 0x01, 0x00, 0x40, 0x02, 0x40},

    /* 32k */
    {1024,32768000, 32000, 0x00, 0x24, 0x00, 0x04, 0x00, 0x04, 0x40},
    {768, 24576000, 32000, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x40},
    {512, 16384000, 32000, 0x00, 0x22, 0x00, 0x02, 0x00, 0x04, 0x40},
    {384, 12288000, 32000, 0x00, 0x63, 0x00, 0x01, 0x80, 0x04, 0x40},
    {256, 8192000 , 32000, 0x00, 0x21, 0x00, 0x01, 0x00, 0x04, 0x40},
    {128, 4096000 , 32000, 0x00, 0x61, 0x00, 0x00, 0x80, 0x04, 0x40},
    {64,  2048000 , 32000, 0x00, 0xA1, 0x01, 0x00, 0x40, 0x02, 0x40},

    /* 44.1k */
    {768, 33868800, 44100, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x40},
    {512, 22579200, 44100, 0x00, 0x22, 0x00, 0x02, 0x00, 0x04, 0x40},
    {384, 16934400, 44100, 0x00, 0x63, 0x00, 0x01, 0x80, 0x04, 0x40},
    {256, 11289600, 44100, 0x00, 0x21, 0x00, 0x01, 0x00, 0x04, 0x40},
    {128, 5644800 , 44100, 0x00, 0x61, 0x00, 0x00, 0x80, 0x04, 0x40},
    {64,  2822400 , 44100, 0x00, 0xA1, 0x01, 0x00, 0x40, 0x02, 0x40},

    /* 48k */
    {768, 36864000, 48000, 0x00, 0x23, 0x00, 0x03, 0x00, 0x04, 0x40},
    {512, 24576000, 48000, 0x00, 0x22, 0x00, 0x02, 0x00, 0x04, 0x40},
    {384, 18432000, 48000, 0x00, 0x63, 0x00, 0x01, 0x80, 0x04, 0x40},
    {256, 12288000, 48000, 0x00, 0x21, 0x00, 0x01, 0x00, 0x04, 0x40},
    {128, 6144000 , 48000, 0x00, 0x61, 0x00, 0x00, 0x80, 0x04, 0x40},
    {64,  3072000 , 48000, 0x00, 0xA1, 0x01, 0x00, 0x40, 0x02, 0x40},

    /* 64k */
    {512, 32768000, 64000, 0x01, 0x04, 0x00, 0x02, 0x00, 0x04, 0x40},
    {384, 24576000, 64000, 0x01, 0x03, 0x00, 0x01, 0x80, 0x04, 0x40},
    {256, 16384000, 64000, 0x01, 0x02, 0x00, 0x01, 0x00, 0x04, 0x40},
    {128, 8192000 , 64000, 0x01, 0x01, 0x00, 0x00, 0x80, 0x04, 0x40},
    {64,  4096000 , 64000, 0x01, 0x41, 0x01, 0x00, 0x40, 0x02, 0x40},

    /* 88.2k */
    {512, 45158400, 88200, 0x01, 0x04, 0x00, 0x02, 0x00, 0x04, 0x40},
    {384, 16934400, 88200, 0x01, 0x03, 0x00, 0x01, 0x80, 0x04, 0x40},
    {256, 22579200, 88200, 0x01, 0x02, 0x00, 0x01, 0x00, 0x04, 0x40},
    {128, 11289600, 88200, 0x01, 0x01, 0x00, 0x01, 0x80, 0x04, 0x40},
    {64,  5644800 , 88200, 0x01, 0x41, 0x01, 0x00, 0x40, 0x02, 0x40},

    /* 96k */
    {384, 36864000, 96000, 0x01, 0x03, 0x00, 0x01, 0x80, 0x04, 0x40},
    {256, 24576000, 96000, 0x01, 0x02, 0x00, 0x01, 0x00, 0x04, 0x40},
    {128, 12288000, 96000, 0x01, 0x01, 0x00, 0x01, 0x80, 0x04, 0x40},
    {64,  6144000 , 96000, 0x01, 0x41, 0x01, 0x00, 0x40, 0x02, 0x40},

};
static inline int get_coeff(int mclk, int rate)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(coeff_div); i++) {
		if (coeff_div[i].rate == rate && coeff_div[i].mclk == mclk)
			return i;
	}
	return -EINVAL;
}


static int
es8156_set_dai_fmt(struct snd_soc_dai *codec_dai, unsigned int fmt)
{
	struct snd_soc_component *codec = codec_dai->component;
	struct es8156_priv *es8156 = snd_soc_component_get_drvdata(codec);

	/* set master/slave audio interface */
	switch (fmt & SND_SOC_DAIFMT_MASTER_MASK) {
	case SND_SOC_DAIFMT_CBM_CFM:
		printk( "%s ES8156 in master mode",__func__);
		es8156->mastermode = 1;
		snd_soc_component_update_bits(codec, ES8156_SCLK_MODE_REG02, 0x01, 0x01);
		break;
	case SND_SOC_DAIFMT_CBS_CFS:
		printk( "%s ES8156 in slave mode",__func__);
		es8156->mastermode = 0;
		snd_soc_component_update_bits(codec, ES8156_SCLK_MODE_REG02, 0x01, 0x00);
		break;
	default:
		return -EINVAL;
	}
	/* interface format */
	switch (fmt & SND_SOC_DAIFMT_FORMAT_MASK) {
	case SND_SOC_DAIFMT_I2S:
		snd_soc_component_update_bits(codec, ES8156_DAC_SDP_REG11, 0x07, 0x00);
		break;
	case SND_SOC_DAIFMT_RIGHT_J:
		return -EINVAL;
	case SND_SOC_DAIFMT_LEFT_J:
		snd_soc_component_update_bits(codec, ES8156_DAC_SDP_REG11, 0x07, 0x01);
		break;
	case SND_SOC_DAIFMT_DSP_A:
		snd_soc_component_update_bits(codec, ES8156_DAC_SDP_REG11, 0x07, 0x03);
		break;
	case SND_SOC_DAIFMT_DSP_B:
		snd_soc_component_update_bits(codec, ES8156_DAC_SDP_REG11, 0x07, 0x07);
		break;
	default:
		return -EINVAL;
	}
	/* clock inversion */
	switch (fmt & SND_SOC_DAIFMT_INV_MASK) {
	case SND_SOC_DAIFMT_NB_NF:
		snd_soc_component_update_bits(codec, ES8156_SCLK_MODE_REG02, 0x01, 0x00);
		break;
	case SND_SOC_DAIFMT_IB_IF:
		snd_soc_component_update_bits(codec, ES8156_SCLK_MODE_REG02, 0x01, 0x01);
		break;
	case SND_SOC_DAIFMT_IB_NF:
		snd_soc_component_update_bits(codec, ES8156_SCLK_MODE_REG02, 0x01, 0x01);
		break;
	case SND_SOC_DAIFMT_NB_IF:
		snd_soc_component_update_bits(codec, ES8156_SCLK_MODE_REG02, 0x01, 0x00);
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static int es8156_set_dai_sysclk(struct snd_soc_dai *codec_dai,
		int clk_id, unsigned int freq, int dir)
{
	struct snd_soc_component *codec = codec_dai->component;
	struct es8156_priv *es8156 = snd_soc_component_get_drvdata(codec);


	es8156->sysclk = freq;
	printk("enter into %s, freq = %d", __func__, freq);
	return 0;
}

static int es8156_pcm_hw_params(struct snd_pcm_substream *substream,
		struct snd_pcm_hw_params *params, struct snd_soc_dai *dai)
{
	struct snd_soc_component *codec = dai->component;
	struct es8156_priv *es8156 = snd_soc_component_get_drvdata(codec);
	unsigned int regv;
	int ret;
	u8 coeff;
	//unsigned int lrck_fs;

	switch (params_format(params)) {
	case SNDRV_PCM_FORMAT_S16_LE:
		snd_soc_component_update_bits(codec, ES8156_DAC_SDP_REG11, 0x70, 0x30);
		break;
	case SNDRV_PCM_FORMAT_S20_3LE:
		snd_soc_component_update_bits(codec, ES8156_DAC_SDP_REG11, 0x70, 0x10);
		break;
	case SNDRV_PCM_FORMAT_S24_LE:
		snd_soc_component_update_bits(codec, ES8156_DAC_SDP_REG11, 0x70, 0x00);
		break;
	case SNDRV_PCM_FORMAT_S24_3LE:
		snd_soc_component_update_bits(codec, ES8156_DAC_SDP_REG11, 0x70, 0x00);
		break;
	case SNDRV_PCM_FORMAT_S32_LE:
		snd_soc_component_update_bits(codec, ES8156_DAC_SDP_REG11, 0x70, 0x40);
		break;
	default:
		return -EINVAL;
	}
	/* If the es8156->sysclk is a fixed value, for example 12.288M,
	 * set es8156->sysclk = 12288000;
	 * else if es8156->sysclk is some value times lrck, for example 128Fs,
	 * set es8156->sysclk = 128 * params_rate(params);
	 */
	if (es8156->sysclk == 0) {
		dev_err(codec->dev, "Codec driver requires MCLK to configure \
				internal registers! define MCLK here.\n");
		return -EINVAL;
	}

	coeff = get_coeff(es8156->sysclk, params_rate(params));
	if (coeff < 0) {
		pr_info("Unable to configure sample rate %dHz with %dHz MCLK",
			params_rate(params), es8156->sysclk) ;
		return coeff;
	}

	if (coeff >= 0){
		ret = regmap_read(es8156->regmap, ES8156_MAINCLOCK_CTL_REG01, &regv);
		regv &= 0x00;
        regv += coeff_div[coeff].REG01;
        switch (params_rate(params))
        {
        case 1536:
            regv -= (0x03 * ES8156_EQ_ON);
            break;
        case 1024:
            regv -= (0x02 * ES8156_EQ_ON);
            break;
    	case 512:
            regv -= (0x01 * ES8156_EQ_ON);
            break;
        case 64:
            break;
        default:
            regv += (0x40 * ES8156_EQ_ON);
            break;
        }
        regmap_write(es8156->regmap, ES8156_MAINCLOCK_CTL_REG01, regv);

        ret |= regmap_read(es8156->regmap, ES8156_MISC_CONTROL2_REG09, &regv);
		regv &= 0xFD;
        regv += coeff_div[coeff].DLL_ON << 1;
        regmap_write(es8156->regmap, ES8156_MISC_CONTROL2_REG09, regv);

        ret |= regmap_read(es8156->regmap, ES8156_LRCLK_DIV_H_REG03, &regv);
		regv &= 0xF0;
        regv += coeff_div[coeff].lrck_h << 0;
        regmap_write(es8156->regmap, ES8156_LRCLK_DIV_H_REG03, regv);

        ret |= regmap_read(es8156->regmap, ES8156_LRCLK_DIV_L_REG04, &regv);
		regv &= 0x00;
        regv += coeff_div[coeff].lrck_l << 0;
        regmap_write(es8156->regmap, ES8156_LRCLK_DIV_L_REG04, regv);

        ret |= regmap_read(es8156->regmap, ES8156_SCLK_DIV_REG05, &regv);
		regv &= 0x80;
        regv += coeff_div[coeff].bclk_div << 0;
        regmap_write(es8156->regmap, ES8156_SCLK_DIV_REG05, regv);

   		regmap_write(es8156->regmap, ES8156_SCLK_DIV_REG05, coeff_div[coeff].DAC_OSR);

   		ret |= regmap_read(es8156->regmap, ES8156_SCLK_MODE_REG02, &regv);
		regv &= 0xFD;
        regv += coeff_div[coeff].DoubleSpeed << 1;
		es8156->doubelspeed = coeff_div[coeff].DoubleSpeed << 1;
        regmap_write(es8156->regmap, ES8156_SCLK_MODE_REG02, regv);
	}

	return 0;
}

static int es8156_mute(struct snd_soc_dai *dai, int mute, int direction)
{
	struct snd_soc_component *codec = dai->component;
	struct es8156_priv *es8156 = snd_soc_component_get_drvdata(codec);

	printk("enter into %s, mute = %d\n", __func__, mute);
	es8156->muted = mute;
	if (mute) {
		es8156_enable_spk(es8156, false);
		msleep(100);
		snd_soc_component_update_bits(codec, ES8156_DAC_MUTE_REG13, 0x06, 0x06);

	} else {
		snd_soc_component_update_bits(codec, ES8156_DAC_MUTE_REG13, 0x06, 0x00);
		if (!es8156->hp_inserted)
			es8156_enable_spk(es8156, true);
	}

	return 0;
}


static int es8156_set_bias_level(struct snd_soc_component *codec,
		enum snd_soc_bias_level level)
{
	u8 coeff;
	struct es8156_priv *es8156 = snd_soc_component_get_drvdata(codec);

	printk("enter into %s, level = %d\n", __func__, level);
	switch (level) {
	case SND_SOC_BIAS_ON:
		coeff = (es8156->mclk_src << 7) + (es8156->bclk_inv << 4) + es8156->doubelspeed;
		snd_soc_component_write(codec, ES8156_SCLK_MODE_REG02,
				(es8156->mastermode == 1) ? (0x05 + coeff) : (0x04 + coeff));

		snd_soc_component_update_bits(codec, ES8156_MISC_CONTROL1_REG07,
				0x80,  ((es8156->bclk_inv == CLOCK_NORMAL) ? 0x00: 0x80));

		snd_soc_component_write(codec, ES8156_ANALOG_SYS1_REG20,
				((es8156->hp_mode == DACHP_ON) ? 0x16 : 0x2a));
		snd_soc_component_write(codec, ES8156_ANALOG_SYS2_REG21,
				((es8156->hp_mode == DACHP_ON) ? 0x3f : 0x3c));
		snd_soc_component_write(codec, ES8156_ANALOG_SYS3_REG22,
				((es8156->hp_mode == DACHP_ON) ? 0x0a : 0x02));
		snd_soc_component_write(codec, ES8156_ANALOG_LP_REG24,
				((es8156->hp_mode == DACHP_ON) ? 0x01 : 0x07));

		snd_soc_component_write(codec, ES8156_ANALOG_SYS4_REG23,
				((es8156->vdda == ES8156_1V8) ? 0x30 : 0x00) +
				((es8156->hp_mode == DACHP_ON) ? 0xca : 0x40));

		snd_soc_component_write(codec, ES8156_TIME_CONTROL1_REG0A, 0x01);
		snd_soc_component_write(codec, ES8156_TIME_CONTROL2_REG0B, 0x01);
		snd_soc_component_write(codec, ES8156_DAC_MUTE_REG13, 0x00);
		snd_soc_component_write(codec, ES8156_VOLUME_CONTROL_REG14, 0xBF);
		snd_soc_component_write(codec, ES8156_MAINCLOCK_CTL_REG01, 0x21);
		snd_soc_component_write(codec, ES8156_P2S_CONTROL_REG0D, 0x14);
		snd_soc_component_write(codec, ES8156_MISC_CONTROL3_REG18, 0x00);
		snd_soc_component_write(codec, ES8156_CLOCK_ON_OFF_REG08, 0x3F);
		snd_soc_component_write(codec, ES8156_RESET_REG00, 0x02);
		snd_soc_component_write(codec, ES8156_RESET_REG00, 0x03);
		snd_soc_component_write(codec, ES8156_ANALOG_SYS5_REG25, 0x20);
		usleep_range(10000, 15000);
		if(MCLK_LRCK == meanwhile)
			snd_soc_component_update_bits(codec, ES8156_SCLK_MODE_REG02, 0x04, 0x00);
		else
			snd_soc_component_update_bits(codec, ES8156_SCLK_MODE_REG02, 0x04, 0x04);
		snd_soc_component_update_bits(codec, ES8156_RESET_REG00, 0x02, 0x00);
		break;
	case SND_SOC_BIAS_PREPARE:
		break;
	case SND_SOC_BIAS_STANDBY:
		snd_soc_component_write(codec, ES8156_VOLUME_CONTROL_REG14, 0x00);
		snd_soc_component_write(codec, ES8156_EQ_CONTROL1_REG19, 0x02);
		snd_soc_component_write(codec, ES8156_ANALOG_SYS5_REG25, 0xA1);
		snd_soc_component_write(codec, ES8156_MISC_CONTROL3_REG18, 0x01);
		snd_soc_component_write(codec, ES8156_MISC_CONTROL2_REG09, 0x02);
		snd_soc_component_write(codec, ES8156_MISC_CONTROL2_REG09, 0x01);
		snd_soc_component_write(codec, ES8156_CLOCK_ON_OFF_REG08, 0x00);
		if (SND_SOC_BIAS_OFF == snd_soc_component_get_bias_level(codec))
			usleep_range(100000, 200000);
		break;
	case SND_SOC_BIAS_OFF:
		/*
		 * set idle_bias_off = true in soc_codec_dev_es8156 struct,
		 * codec driver will go into SND_SOC_BIAS_OFF state while codec idle.
		 * the off current will be lower than 15uA.
		 * but a gentle pop noise when enter into SND_SOC_BIAS_OFF state.
		 *
		 * set idle_bias_off = false in soc_codec_dev_es8156 struct,
		 * codec driver will hold in SND_SOC_BIAS_STANDBY state while codec idle.
		 * the standby current will be lower than 300uA.
		 * no pop noise when codec driver enter into SND_SOC_BIAS_STANDBY state
		 */
		snd_soc_component_write(codec,  ES8156_VOLUME_CONTROL_REG14, 0x00);
		snd_soc_component_write(codec,  ES8156_EQ_CONTROL1_REG19, 0x02);
		snd_soc_component_write(codec,  ES8156_ANALOG_SYS3_REG22, 0x02);
		snd_soc_component_write(codec,  ES8156_ANALOG_SYS5_REG25, 0x81);
		snd_soc_component_write(codec,  ES8156_MISC_CONTROL3_REG18, 0x01);
		snd_soc_component_write(codec,  ES8156_MISC_CONTROL2_REG09, 0x02);
		snd_soc_component_write(codec,  ES8156_MISC_CONTROL2_REG09, 0x01);
		snd_soc_component_write(codec,  ES8156_CLOCK_ON_OFF_REG08, 0x00);
		msleep(500);
		snd_soc_component_write(codec,  ES8156_ANALOG_SYS5_REG25, 0x87);
		break;
	}

	return 0;
}

#define es8156_RATES SNDRV_PCM_RATE_8000_96000

#define es8156_FORMATS (SNDRV_PCM_FMTBIT_S16_LE | SNDRV_PCM_FMTBIT_S20_3LE |\
	SNDRV_PCM_FMTBIT_S24_LE | SNDRV_PCM_FMTBIT_S24_3LE | SNDRV_PCM_FMTBIT_S32_LE)

static const struct snd_soc_dai_ops es8156_ops = {
	.startup = NULL,
	.hw_params = es8156_pcm_hw_params,
	.set_fmt = es8156_set_dai_fmt,
	.set_sysclk = es8156_set_dai_sysclk,
	.mute_stream = es8156_mute,
	.shutdown = NULL,
};

static struct snd_soc_dai_driver es8156_dai = {
	.name = "ES8156 HiFi",
	.playback = {
		.stream_name = "Playback",
		.channels_min = 1,
		.channels_max = 2,
		.rates = es8156_RATES,
		.formats = es8156_FORMATS,
	},
	.ops = &es8156_ops,
	.symmetric_rates = 1,
};


static int es8156_init_regs(struct snd_soc_component *codec)
{
	struct es8156_priv *es8156 = snd_soc_component_get_drvdata(codec);

	snd_soc_component_write(codec, ES8156_SCLK_MODE_REG02, 0x04 +
			(es8156->mclk_src << 7) + (es8156->bclk_inv << 4));
	return 0;
}

static int es8156_suspend(struct snd_soc_component *codec)
{
	printk("es8156_suspend\n");
	es8156_set_bias_level(codec, SND_SOC_BIAS_OFF);
	return 0;
}

static int es8156_resume(struct snd_soc_component *codec)
{
	printk("es8156_resume\n");
	es8156_set_bias_level(codec, SND_SOC_BIAS_STANDBY);
	return 0;
}

#if 0
static irqreturn_t es8156_irq_handler(int irq, void *data)
{
	struct es8156_priv *es8156 = data;

	queue_delayed_work(system_power_efficient_wq, &es8156->work,
			   msecs_to_jiffies(es8156->debounce_time));

	return IRQ_HANDLED;
}

/*
 * Call from rk_headset_irq_hook_adc.c
 *
 * Enable micbias for HOOK detection and disable external Amplifier
 * when jack insertion.
 */
int es8156_headset_detect(int jack_insert)
{
	struct es8156_priv *es8156;

	if (!es8156_codec)
		return -1;

	es8156 = snd_soc_component_get_drvdata(es8156_codec);
	es8156->hp_inserted = jack_insert;

	/*enable micbias and disable PA*/
	if (jack_insert)
		es8156_enable_spk(es8156, false);

	return 0;
}
EXPORT_SYMBOL(es8156_headset_detect);
static void hp_work(struct work_struct *work)
{
	struct es8156_priv *es8156;
	int enable;

	es8156 = container_of(work, struct es8156_priv, work.work);
	enable = gpio_get_value(es8156->hp_det_gpio);
	if (es8156->hp_det_invert)
		enable = !enable;

	es8156->hp_inserted = enable ? true : false;
	if (!es8156->muted) {
		if (es8156->hp_inserted)
			es8156_enable_spk(es8156, false);
		else
			es8156_enable_spk(es8156, true);
	}
}
#endif
static int es8156_probe(struct snd_soc_component *codec)
{
	struct es8156_priv *es8156 = snd_soc_component_get_drvdata(codec);
	int ret = 0;

	printk("es8156_probe start\n");
	es8156_codec = codec;
	/*
	 * default slave mode
	 */
	es8156->mastermode = 0;
	/* get const properity value */
	ret = device_property_read_u8(codec->dev, "analog-supply",
			&es8156->vdda);
	if (ret != 0) {
		dev_dbg(codec->dev, "analog-supply return %d", ret);
		es8156->vdda = ES8156_AVDD;
	}
	printk("analog-supply %x\n", es8156->vdda);

	ret = device_property_read_u8(codec->dev, "equalizer",
			&es8156->eq);
	if (ret != 0) {
		dev_dbg(codec->dev, "equalizer return %d", ret);
		es8156->eq = ES8156_EQ;
	}
	printk("Equalizer %x\n", es8156->eq);

        ret = device_property_read_u8(codec->dev, "mclk-src",
                        &es8156->mclk_src);
        if (ret != 0) {
                dev_dbg(codec->dev, "mclk-src return %d", ret);
                es8156->mclk_src = MCLK_SOURCE;
        }
        printk("mclk-src %x\n", es8156->mclk_src);

        ret = device_property_read_u8(codec->dev, "bclk-inv",
                        &es8156->bclk_inv);
        if (ret != 0) {
                dev_dbg(codec->dev, "bclk-inv return %d", ret);
                es8156->bclk_inv = BCLK_INVERT;
        }
        printk("bclk-inv %x\n", es8156->bclk_inv);

        ret = device_property_read_u8(codec->dev, "hp-mode",
                        &es8156->hp_mode);
        if (ret != 0) {
                dev_dbg(codec->dev, "hp-mode return %d", ret);
                es8156->hp_mode = DACHPMode;
        }
        printk("hp-mode %x\n", es8156->hp_mode);

	/* Enable the following code if there is no mclk.
	 * a clock named "mclk" need to be defined in the dts (see sample dts)
	 *
	 * No need to enable the following code to get mclk if:
	 * 1. sclk/bclk is used as mclk
	 * 2. mclk is controlled by soc I2S
	 */

	es8156->mclk = devm_clk_get(codec->dev, "mclk");
	if (IS_ERR(es8156->mclk)) {
		dev_err(codec->dev, "%s,unable to get mclk\n", __func__);
		return PTR_ERR(es8156->mclk);
	}
	if (!es8156->mclk)
		dev_err(codec->dev, "%s, assuming static mclk\n", __func__);

	ret = clk_prepare_enable(es8156->mclk);
	if (ret) {
		dev_err(codec->dev, "%s, unable to enable mclk\n", __func__);
		return ret;
	}

	es8156_reset(codec);
	INIT_DELAYED_WORK(&es8156->init_work, init_work_events);
	mutex_init(&es8156->init_mlock);

	es8156_init_regs(codec);

	return ret;
}

static bool es8156_reg_is_volatile(struct device *dev, unsigned int reg)
{
	return (reg == ES8156_CHIPID1_REGFD || reg == ES8156_CHIPID0_REGFE);
}

const struct regmap_config es8156_regmap_config = {
	.reg_bits	= 8,
	.val_bits	= 8,
	.max_register	= 0xff,
	.cache_type	= REGCACHE_NONE,
	.volatile_reg	= es8156_reg_is_volatile,
};

static const struct snd_soc_component_driver soc_codec_dev_es8156 = {
	.probe = es8156_probe,
	.suspend = es8156_suspend,
	.resume = es8156_resume,
	.set_bias_level = es8156_set_bias_level,
	.idle_bias_on = false,
	.controls = es8156_snd_controls,
	.num_controls = ARRAY_SIZE(es8156_snd_controls),
	.dapm_widgets = es8156_dapm_widgets,
	.num_dapm_widgets = ARRAY_SIZE(es8156_dapm_widgets),
	.dapm_routes = es8156_dapm_routes,
	.num_dapm_routes = ARRAY_SIZE(es8156_dapm_routes),
};

static int es8156_i2c_probe(struct i2c_client *i2c, const struct i2c_device_id *id)
{
	struct es8156_priv *es8156;
	//int hp_irq;
	//enum of_gpio_flags flags;
	//struct device_node *np = i2c->dev.of_node;
	int ret = -1;
	unsigned int val;

	printk("es8156_i2c_probe start\n");

	es8156 = devm_kzalloc(&i2c->dev, sizeof(*es8156), GFP_KERNEL);
	if (!es8156)
		return -ENOMEM;

	es8156->debounce_time = 200;
	es8156->hp_det_invert = 0;
	es8156->hp_inserted = false;
	es8156->muted = true;

	es8156->regmap = devm_regmap_init_i2c(i2c, &es8156_regmap_config);
	if (IS_ERR(es8156->regmap)) {
		ret = PTR_ERR(es8156->regmap);
		dev_err(&i2c->dev, "Failed to init regmap: %d\n", ret);
		return ret;
	}

	/* verify that we have an es8156 */
	ret = regmap_read(es8156->regmap, ES8156_CHIPID1_REGFD, &val);
	if (ret < 0) {
		dev_err(&i2c->dev, "failed to read i2c at addr %X\n",
		       i2c->addr);
		return ret;
	}

	/* The first ID should be 0x81 */
	if (val != 0x81) {
		dev_err(&i2c->dev, "device at addr %X is not an es8156\n",
		       i2c->addr);
		return -ENODEV;
	}

	ret = regmap_read(es8156->regmap, ES8156_CHIPID0_REGFE, &val);
	/* The NEXT ID should be 0x55 */
	if (val != 0x55) {
		dev_err(&i2c->dev, "device at addr %X is not an es8156\n",
		       i2c->addr);
		return -ENODEV;
	}
	i2c_set_clientdata(i2c, es8156);
#if 0
	es8156->spk_ctl_gpio = of_get_named_gpio_flags(np, "spk-con-gpio",
			0, &flags);
	if (es8156->spk_ctl_gpio < 0) {
		dev_info(&i2c->dev, "Can not read property spk_ctl_gpio\n");
		es8156->spk_ctl_gpio = INVALID_GPIO;
	} else {
		es8156->spk_active_level = !(flags & OF_GPIO_ACTIVE_LOW);
		ret = devm_gpio_request_one(&i2c->dev, es8156->spk_ctl_gpio,
				GPIOF_DIR_OUT, NULL);
		if (ret) {
			dev_err(&i2c->dev, "Failed to request spk_ctl_gpio\n");
			return ret;
		}
		es8156_enable_spk(es8156, false);
	}

	es8156->hp_det_gpio = of_get_named_gpio_flags(np,
			"hp-det-gpio",  0, &flags);
	if (es8156->hp_det_gpio < 0) {
		dev_info(&i2c->dev, "Can not read property hp_det_gpio\n");
		es8156->hp_det_gpio = INVALID_GPIO;
	} else {
		INIT_DELAYED_WORK(&es8156->work, hp_work);
		es8156->hp_det_invert = !!(flags & OF_GPIO_ACTIVE_LOW);
		ret = devm_gpio_request_one(&i2c->dev, es8156->hp_det_gpio,
				GPIOF_IN, "hp det");
		if (ret < 0)
			return ret;

		hp_irq = gpio_to_irq(es8156->hp_det_gpio);
		ret = devm_request_threaded_irq(&i2c->dev, hp_irq, NULL,
				es8156_irq_handler, IRQF_TRIGGER_FALLING |
				IRQF_TRIGGER_RISING | IRQF_ONESHOT,
				"es8156_interrupt", es8156);
		if (ret < 0) {
			dev_err(&i2c->dev, "request_irq failed: %d\n", ret);
			return ret;
		}

		schedule_delayed_work(&es8156->work,
				msecs_to_jiffies(es8156->debounce_time));
	}
#endif
	ret = snd_soc_register_component(&i2c->dev,
			&soc_codec_dev_es8156, &es8156_dai, 1);

	return ret;
}

static  int es8156_i2c_remove(struct i2c_client *client)
{
	snd_soc_unregister_component(&client->dev);
	return 0;
}

static void es8156_i2c_shutdown(struct i2c_client *client)
{
	struct es8156_priv *es8156 = i2c_get_clientdata(client);

	if (es8156_codec != NULL) {
		es8156_enable_spk(es8156, false);
		msleep(20);
		es8156_set_bias_level(es8156_codec, SND_SOC_BIAS_OFF);
	}
}

static const struct i2c_device_id es8156_i2c_id[] = {
	{"es8156", 0},
	{ }
};
MODULE_DEVICE_TABLE(i2c, es8156_i2c_id);

static const struct of_device_id es8156_of_match[] = {
	{ .compatible = "everest,es8156", },
	{ }
};
MODULE_DEVICE_TABLE(of, es8156_of_match);

static struct i2c_driver es8156_i2c_driver = {
	.driver = {
		.name = "es8156",
		.of_match_table = es8156_of_match,
	},
	.probe    = es8156_i2c_probe,
	.remove   = es8156_i2c_remove,
	.shutdown = es8156_i2c_shutdown,
	.id_table = es8156_i2c_id,
};

static int __init es8156_modinit(void)
{
	int ret;
	printk("%s enter\n", __func__);
	ret = i2c_add_driver(&es8156_i2c_driver);
	if(ret != 0)
		printk("Failed to register es8156 i2c driver\n");
	return ret;
}
late_initcall(es8156_modinit);

MODULE_DESCRIPTION("ASoC es8156 driver");
MODULE_AUTHOR("Will <pengxiaoxin@everset-semi.com>");
MODULE_LICENSE("GPL");
