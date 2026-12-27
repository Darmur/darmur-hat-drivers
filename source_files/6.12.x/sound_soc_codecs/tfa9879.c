// SPDX-License-Identifier: GPL-2.0+
//
// tfa9879.c  --  driver for NXP Semiconductors TFA9879
//
// Copyright (C) 2014 Axentia Technologies AB
// Author: Peter Rosin <peda@axentia.se>

#include <linux/module.h>
#include <linux/init.h>
#include <linux/delay.h>
#include <linux/i2c.h>
#include <sound/soc.h>
#include <sound/tlv.h>
#include <sound/pcm_params.h>

#include "tfa9879.h"
#include "tfa9879-eq.h"

#define TFA9879_MAX_AMPS	2
#define TFA9879_I2C_TRIES	3
#define TFA9879_NUM_REGS	(TFA9879_MISC_CONTROL + 1)

/* 0.5 dB steps */
#define TFA9879_VOL_MAX		100
#define TFA9879_VOL_SCALE	10 /* control units per step */
#define TFA9879_VOL_0DB		0x30
#define TFA9879_VOL_MUTE	0xbd

struct tfa9879_settings {
	unsigned int rate;
	unsigned int eq_rate;
	unsigned int eq_gain[TFA9879_EQ_BANDS];
	unsigned int hpf_freq;
	unsigned int deemph;
	unsigned int mute;
	unsigned int stream_mute;
	unsigned int regs[TFA9879_NUM_REGS];
};

struct tfa9879_priv {
	struct tfa9879_settings cur;	/* accepted by all amplifiers */
	struct i2c_client *client[TFA9879_MAX_AMPS];
	unsigned int mono_sel[TFA9879_MAX_AMPS];
	int num_amps;
	int lsb_justified;
};

static const unsigned int hpf_freq_hz[] = {
	8, 20, 40, 60, 80, 100, 120, 150, 200, 250, 300, 400, 500
};

static void tfa9879_set_bits(struct tfa9879_settings *new, unsigned int reg,
			     unsigned int mask, unsigned int val)
{
	new->regs[reg] = (new->regs[reg] & ~mask) | val;
}

static void tfa9879_calc_regs(struct tfa9879_settings *new)
{
	unsigned int deemph = TFA9879_DE_PHAS_NONE;
	unsigned int x, hp_ctrl;
	bool active = false;
	int i;

	for (i = 0; i < TFA9879_EQ_BANDS; i++) {
		if (new->eq_gain[i] != TFA9879_EQ_GAIN_MAX)
			active = true;
		new->regs[TFA9879_EQUALIZER_A1 + 2 * i] =
			tfa9879_eq_word1[new->eq_rate][i];
		new->regs[TFA9879_EQUALIZER_A2 + 2 * i] =
			tfa9879_eq_word2[new->eq_rate][i][new->eq_gain[i]];
	}
	tfa9879_set_bits(new, TFA9879_BYPASS_CONTROL, TFA9879_EQ_BP_MASK,
			 !active << TFA9879_EQ_BP_SHIFT);

	/* 4096 * (1 - exp(-2 * pi * freq / rate)) */
	x = hpf_freq_hz[new->hpf_freq] * 628319 / new->rate;
	hp_ctrl = DIV_ROUND_CLOSEST((x - x * x / 200000) * 4096, 100000);
	tfa9879_set_bits(new, TFA9879_HIGH_PASS_FILTER, TFA9879_HP_CTRL_MASK,
			 hp_ctrl << TFA9879_HP_CTRL_SHIFT);

	if (new->deemph && new->rate == 44100)
		deemph = TFA9879_DE_PHAS_44100;
	else if (new->deemph && new->rate == 48000)
		deemph = TFA9879_DE_PHAS_48000;
	tfa9879_set_bits(new, TFA9879_MISC_CONTROL, TFA9879_DE_PHAS_MASK,
			 deemph << TFA9879_DE_PHAS_SHIFT);

	tfa9879_set_bits(new, TFA9879_MISC_CONTROL, TFA9879_S_MUTE_MASK,
			 (new->mute || new->stream_mute) << TFA9879_S_MUTE_SHIFT);
}

static int tfa9879_send(struct tfa9879_priv *tfa9879, int amp,
			unsigned int reg, unsigned int val)
{
	struct i2c_client *client = tfa9879->client[amp];
	int i, ret;

	if (reg == TFA9879_SERIAL_INTERFACE_1) {
		val &= ~TFA9879_MONO_SEL_MASK;
		val |= tfa9879->mono_sel[amp] << TFA9879_MONO_SEL_SHIFT;
	}

	for (i = 0; i < TFA9879_I2C_TRIES; i++) {
		if (i)
			usleep_range(1000, 2000);
		ret = i2c_smbus_write_word_swapped(client, reg, val);
		/* a stuck bus blocks for 1 s */
		if (!ret || ret == -ETIMEDOUT)
			break;
	}

	if (ret)
		dev_err_ratelimited(&client->dev,
				    "amplifier %#x: write to register %#x failed: %pe\n",
				    client->addr, reg, ERR_PTR(ret));
	else if (i)
		dev_warn_ratelimited(&client->dev,
				     "amplifier %#x: write to register %#x needed %d tries\n",
				     client->addr, reg, i + 1);

	return ret;
}

/* all or nothing; returns 1 if something changed */
static int tfa9879_apply(struct tfa9879_priv *tfa9879,
			 struct tfa9879_settings *new, bool send_all)
{
	struct tfa9879_settings *cur = &tfa9879->cur;
	int i, reg, ret;

	tfa9879_calc_regs(new);

	for (i = 0; i < tfa9879->num_amps * TFA9879_NUM_REGS; i++) {
		reg = i % TFA9879_NUM_REGS;
		if (!send_all && new->regs[reg] == cur->regs[reg])
			continue;
		ret = tfa9879_send(tfa9879, i / TFA9879_NUM_REGS, reg, new->regs[reg]);
		if (ret)
			goto undo;
	}

	ret = !!memcmp(cur, new, sizeof(*cur));
	*cur = *new;
	return ret;

undo:
	while (i--) {
		reg = i % TFA9879_NUM_REGS;
		if (new->regs[reg] != cur->regs[reg] &&
		    tfa9879_send(tfa9879, i / TFA9879_NUM_REGS, reg,
				 cur->regs[reg]) == -ETIMEDOUT)
			break;
	}

	return ret;
}

/* called with io_mutex held */
static int tfa9879_write(struct snd_soc_component *component, unsigned int reg,
			 unsigned int val)
{
	struct tfa9879_priv *tfa9879 = snd_soc_component_get_drvdata(component);
	struct tfa9879_settings new = tfa9879->cur;

	new.regs[reg] = val;
	return min(tfa9879_apply(tfa9879, &new, false), 0);
}

static unsigned int tfa9879_read(struct snd_soc_component *component,
				 unsigned int reg)
{
	struct tfa9879_priv *tfa9879 = snd_soc_component_get_drvdata(component);

	return tfa9879->cur.regs[reg];
}

static int tfa9879_hw_params(struct snd_pcm_substream *substream,
			     struct snd_pcm_hw_params *params,
			     struct snd_soc_dai *dai)
{
	struct snd_soc_component *component = dai->component;
	struct tfa9879_priv *tfa9879 = snd_soc_component_get_drvdata(component);
	struct tfa9879_settings new;
	int eq_rate;
	int fs;
	int i2s_set = 0;
	int ret;

	switch (params_rate(params)) {
	case 44100:
		fs = TFA9879_I2S_FS_44100;
		eq_rate = 0;
		break;
	case 48000:
		fs = TFA9879_I2S_FS_48000;
		eq_rate = 1;
		break;
	case 88200:
		fs = TFA9879_I2S_FS_88200;
		eq_rate = 2;
		break;
	case 96000:
		fs = TFA9879_I2S_FS_96000;
		eq_rate = 3;
		break;
	default:
		return -EINVAL;
	}

	switch (params_width(params)) {
	case 16:
		i2s_set = TFA9879_I2S_SET_LSB_J_16;
		break;
	case 24:
		i2s_set = TFA9879_I2S_SET_LSB_J_24;
		break;
	default:
		return -EINVAL;
	}

	mutex_lock(&component->io_mutex);
	new = tfa9879->cur;
	new.rate = params_rate(params);
	new.eq_rate = eq_rate;
	if (tfa9879->lsb_justified)
		tfa9879_set_bits(&new, TFA9879_SERIAL_INTERFACE_1,
				 TFA9879_I2S_SET_MASK,
				 i2s_set << TFA9879_I2S_SET_SHIFT);
	tfa9879_set_bits(&new, TFA9879_SERIAL_INTERFACE_1, TFA9879_I2S_FS_MASK,
			 fs << TFA9879_I2S_FS_SHIFT);
	ret = tfa9879_apply(tfa9879, &new, true);
	mutex_unlock(&component->io_mutex);

	return min(ret, 0);
}

static int tfa9879_mute_stream(struct snd_soc_dai *dai, int mute, int direction)
{
	struct snd_soc_component *component = dai->component;
	struct tfa9879_priv *tfa9879 = snd_soc_component_get_drvdata(component);
	struct tfa9879_settings new;
	int ret;

	mutex_lock(&component->io_mutex);
	new = tfa9879->cur;
	new.stream_mute = mute;
	ret = tfa9879_apply(tfa9879, &new, false);
	mutex_unlock(&component->io_mutex);

	return min(ret, 0);
}

static int tfa9879_set_fmt(struct snd_soc_dai *dai, unsigned int fmt)
{
	struct snd_soc_component *component = dai->component;
	struct tfa9879_priv *tfa9879 = snd_soc_component_get_drvdata(component);
	struct tfa9879_settings new;
	int i2s_set;
	int sck_pol;
	int ret;

	switch (fmt & SND_SOC_DAIFMT_CLOCK_PROVIDER_MASK) {
	case SND_SOC_DAIFMT_CBC_CFC:
		break;
	default:
		return -EINVAL;
	}

	switch (fmt & SND_SOC_DAIFMT_INV_MASK) {
	case SND_SOC_DAIFMT_NB_NF:
		sck_pol = TFA9879_SCK_POL_NORMAL;
		break;
	case SND_SOC_DAIFMT_IB_NF:
		sck_pol = TFA9879_SCK_POL_INVERSE;
		break;
	default:
		return -EINVAL;
	}

	switch (fmt & SND_SOC_DAIFMT_FORMAT_MASK) {
	case SND_SOC_DAIFMT_I2S:
		tfa9879->lsb_justified = 0;
		i2s_set = TFA9879_I2S_SET_I2S_24;
		break;
	case SND_SOC_DAIFMT_LEFT_J:
		tfa9879->lsb_justified = 0;
		i2s_set = TFA9879_I2S_SET_MSB_J_24;
		break;
	case SND_SOC_DAIFMT_RIGHT_J:
		tfa9879->lsb_justified = 1;
		i2s_set = TFA9879_I2S_SET_LSB_J_24;
		break;
	default:
		return -EINVAL;
	}

	mutex_lock(&component->io_mutex);
	new = tfa9879->cur;
	tfa9879_set_bits(&new, TFA9879_SERIAL_INTERFACE_1, TFA9879_SCK_POL_MASK,
			 sck_pol << TFA9879_SCK_POL_SHIFT);
	tfa9879_set_bits(&new, TFA9879_SERIAL_INTERFACE_1, TFA9879_I2S_SET_MASK,
			 i2s_set << TFA9879_I2S_SET_SHIFT);
	ret = tfa9879_apply(tfa9879, &new, false);
	mutex_unlock(&component->io_mutex);

	return min(ret, 0);
}

static const unsigned int tfa9879_defaults[TFA9879_NUM_REGS] = {
	[TFA9879_DEVICE_CONTROL]	= 0x0000, /* 0x00 */
	[TFA9879_SERIAL_INTERFACE_1]	= 0x0a18, /* 0x01 */
	[TFA9879_PCM_IOM2_FORMAT_1]	= 0x0007, /* 0x02 */
	[TFA9879_SERIAL_INTERFACE_2]	= 0x0a18, /* 0x03 */
	[TFA9879_PCM_IOM2_FORMAT_2]	= 0x0007, /* 0x04 */
	[TFA9879_EQUALIZER_A1]		= 0x59dd, /* 0x05 */
	[TFA9879_EQUALIZER_A2]		= 0xc63e, /* 0x06 */
	[TFA9879_EQUALIZER_B1]		= 0x651a, /* 0x07 */
	[TFA9879_EQUALIZER_B2]		= 0xe53e, /* 0x08 */
	[TFA9879_EQUALIZER_C1]		= 0x4616, /* 0x09 */
	[TFA9879_EQUALIZER_C2]		= 0xd33e, /* 0x0a */
	[TFA9879_EQUALIZER_D1]		= 0x4df3, /* 0x0b */
	[TFA9879_EQUALIZER_D2]		= 0xea3e, /* 0x0c */
	[TFA9879_EQUALIZER_E1]		= 0x5ee0, /* 0x0d */
	[TFA9879_EQUALIZER_E2]		= 0xf93e, /* 0x0e */
	[TFA9879_BYPASS_CONTROL]	= 0x0093, /* 0x0f */
	[TFA9879_DYNAMIC_RANGE_COMPR]	= 0x92ba, /* 0x10 */
	[TFA9879_BASS_TREBLE]		= 0x12a5, /* 0x11 */
	[TFA9879_HIGH_PASS_FILTER]	= 0x0004, /* 0x12 */
	[TFA9879_VOLUME_CONTROL]	= 0x1080, /* 0x13, -40 dB */
	[TFA9879_MISC_CONTROL]		= 0x0000, /* 0x14 */
};

static const DECLARE_TLV_DB_SCALE(tb_gain_tlv, -1800, 200, 0);
static const char * const tb_freq_text[] = {
	"Low", "Mid", "High"
};
static const struct soc_enum treble_freq_enum =
	SOC_ENUM_SINGLE(TFA9879_BASS_TREBLE, TFA9879_F_TRBLE_SHIFT,
			ARRAY_SIZE(tb_freq_text), tb_freq_text);
static const struct soc_enum bass_freq_enum =
	SOC_ENUM_SINGLE(TFA9879_BASS_TREBLE, TFA9879_F_BASS_SHIFT,
			ARRAY_SIZE(tb_freq_text), tb_freq_text);

static const DECLARE_TLV_DB_SCALE(eq_gain_tlv, -TFA9879_EQ_GAIN_MAX * 100, 100, 0);

static const DECLARE_TLV_DB_SCALE(p_lim_tlv, -12400, 50, 0);

static const char * const drc_at_lvl_text[] = {
	"-12 dBFS", "-10 dBFS", "-8 dBFS", "-6 dBFS", "-5 dBFS", "-4 dBFS",
	"-3 dBFS", "-2 dBFS", "-1 dBFS", "0 dBFS", "1 dBFS", "2 dBFS",
	"4 dBFS", "6 dBFS", "8 dBFS", "10 dBFS"
};

static const char * const drc_at_rate_text[] = {
	"3 dB/ms", "2.7 dB/ms", "2.25 dB/ms", "1.8 dB/ms", "1.35 dB/ms",
	"0.9 dB/ms", "0.45 dB/ms", "0.225 dB/ms", "0.15 dB/ms", "0.11 dB/ms",
	"0.09 dB/ms", "0.075 dB/ms", "0.065 dB/ms", "0.06 dB/ms",
	"0.055 dB/ms", "0.05 dB/ms"
};

/* relative to the attack level */
static const char * const drc_rl_lvl_text[] = {
	"-29 dB", "-26 dB", "-23 dB", "-20 dB", "-18 dB", "-16 dB", "-14 dB",
	"-12 dB", "-10 dB", "-8 dB", "-6 dB", "-4 dB", "-3 dB", "-2 dB",
	"-1 dB", "0 dB"
};

static const char * const drc_rl_rate_text[] = {
	"0.5 dB/ms", "0.137 dB/ms", "0.075 dB/ms", "0.05 dB/ms", "0.036 dB/ms",
	"0.03 dB/ms", "0.026 dB/ms", "0.021 dB/ms", "0.020 dB/ms",
	"0.017 dB/ms", "0.015 dB/ms", "0.014 dB/ms", "0.013 dB/ms",
	"0.012 dB/ms", "0.011 dB/ms", "0.01 dB/ms"
};

static SOC_ENUM_SINGLE_DECL(drc_at_lvl_enum, TFA9879_DYNAMIC_RANGE_COMPR,
			    TFA9879_AT_LVL_SHIFT, drc_at_lvl_text);
static SOC_ENUM_SINGLE_DECL(drc_at_rate_enum, TFA9879_DYNAMIC_RANGE_COMPR,
			    TFA9879_AT_RATE_SHIFT, drc_at_rate_text);
static SOC_ENUM_SINGLE_DECL(drc_rl_lvl_enum, TFA9879_DYNAMIC_RANGE_COMPR,
			    TFA9879_RL_LVL_SHIFT, drc_rl_lvl_text);
static SOC_ENUM_SINGLE_DECL(drc_rl_rate_enum, TFA9879_DYNAMIC_RANGE_COMPR,
			    TFA9879_RL_RATE_SHIFT, drc_rl_rate_text);

static int tfa9879_eq_get(struct snd_kcontrol *kcontrol,
			  struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct tfa9879_priv *tfa9879 = snd_soc_component_get_drvdata(component);
	struct soc_mixer_control *mc = (struct soc_mixer_control *)kcontrol->private_value;

	ucontrol->value.integer.value[0] = tfa9879->cur.eq_gain[mc->reg];
	return 0;
}

static int tfa9879_eq_put(struct snd_kcontrol *kcontrol,
			  struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct tfa9879_priv *tfa9879 = snd_soc_component_get_drvdata(component);
	struct soc_mixer_control *mc = (struct soc_mixer_control *)kcontrol->private_value;
	long step = ucontrol->value.integer.value[0];
	struct tfa9879_settings new;
	int ret;

	if (step < 0 || step >= TFA9879_EQ_STEPS)
		return -EINVAL;

	mutex_lock(&component->io_mutex);
	new = tfa9879->cur;
	new.eq_gain[mc->reg] = step;
	ret = tfa9879_apply(tfa9879, &new, false);
	mutex_unlock(&component->io_mutex);

	return ret;
}

static const char * const hpf_freq_text[] = {
	"8 Hz", "20 Hz", "40 Hz", "60 Hz", "80 Hz", "100 Hz", "120 Hz",
	"150 Hz", "200 Hz", "250 Hz", "300 Hz", "400 Hz", "500 Hz"
};
static SOC_ENUM_SINGLE_EXT_DECL(hpf_freq_enum, hpf_freq_text);

static int tfa9879_hpf_freq_get(struct snd_kcontrol *kcontrol,
				struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct tfa9879_priv *tfa9879 = snd_soc_component_get_drvdata(component);

	ucontrol->value.enumerated.item[0] = tfa9879->cur.hpf_freq;
	return 0;
}

static int tfa9879_hpf_freq_put(struct snd_kcontrol *kcontrol,
				struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct tfa9879_priv *tfa9879 = snd_soc_component_get_drvdata(component);
	unsigned int item = ucontrol->value.enumerated.item[0];
	struct tfa9879_settings new;
	int ret;

	if (item >= ARRAY_SIZE(hpf_freq_hz))
		return -EINVAL;

	mutex_lock(&component->io_mutex);
	new = tfa9879->cur;
	new.hpf_freq = item;
	ret = tfa9879_apply(tfa9879, &new, false);
	mutex_unlock(&component->io_mutex);

	return ret;
}

static int tfa9879_deemph_get(struct snd_kcontrol *kcontrol,
			      struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct tfa9879_priv *tfa9879 = snd_soc_component_get_drvdata(component);

	ucontrol->value.integer.value[0] = tfa9879->cur.deemph;
	return 0;
}

static int tfa9879_deemph_put(struct snd_kcontrol *kcontrol,
			      struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct tfa9879_priv *tfa9879 = snd_soc_component_get_drvdata(component);
	struct tfa9879_settings new;
	int ret;

	mutex_lock(&component->io_mutex);
	new = tfa9879->cur;
	new.deemph = !!ucontrol->value.integer.value[0];
	ret = tfa9879_apply(tfa9879, &new, false);
	mutex_unlock(&component->io_mutex);

	return ret;
}

static int tfa9879_volume_get(struct snd_kcontrol *kcontrol,
			      struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	unsigned int val;

	val = snd_soc_component_read(component, TFA9879_VOLUME_CONTROL) &
	      TFA9879_VOL_MASK;
	ucontrol->value.integer.value[0] =
		val == TFA9879_VOL_MUTE ? 0 :
		(TFA9879_VOL_MAX + TFA9879_VOL_0DB - val) * TFA9879_VOL_SCALE;

	return 0;
}

static int tfa9879_volume_put(struct snd_kcontrol *kcontrol,
			      struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct tfa9879_priv *tfa9879 = snd_soc_component_get_drvdata(component);
	long vol = ucontrol->value.integer.value[0];
	struct tfa9879_settings new;
	unsigned int val;
	int ret;

	if (vol < 0 || vol > TFA9879_VOL_MAX * TFA9879_VOL_SCALE)
		return -EINVAL;

	vol = DIV_ROUND_CLOSEST(vol, TFA9879_VOL_SCALE);
	val = vol ? TFA9879_VOL_MAX + TFA9879_VOL_0DB - vol : TFA9879_VOL_MUTE;

	mutex_lock(&component->io_mutex);
	new = tfa9879->cur;
	tfa9879_set_bits(&new, TFA9879_VOLUME_CONTROL, TFA9879_VOL_MASK,
			 val << TFA9879_VOL_SHIFT);
	ret = tfa9879_apply(tfa9879, &new, false);
	mutex_unlock(&component->io_mutex);

	return ret;
}

static int tfa9879_switch_get(struct snd_kcontrol *kcontrol,
			      struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct tfa9879_priv *tfa9879 = snd_soc_component_get_drvdata(component);

	ucontrol->value.integer.value[0] = !tfa9879->cur.mute;
	return 0;
}

static int tfa9879_switch_put(struct snd_kcontrol *kcontrol,
			      struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct tfa9879_priv *tfa9879 = snd_soc_component_get_drvdata(component);
	struct tfa9879_settings new;
	int ret;

	mutex_lock(&component->io_mutex);
	new = tfa9879->cur;
	new.mute = !ucontrol->value.integer.value[0];
	ret = tfa9879_apply(tfa9879, &new, false);
	mutex_unlock(&component->io_mutex);

	return ret;
}

#define TFA9879_EQ(xname, xband) \
	SOC_SINGLE_EXT_TLV(xname, xband, 0, TFA9879_EQ_STEPS - 1, 0, \
			   tfa9879_eq_get, tfa9879_eq_put, eq_gain_tlv)

static const struct snd_kcontrol_new tfa9879_controls[] = {
	SOC_SINGLE_EXT("Master Out Playback Volume", TFA9879_VOLUME_CONTROL, 0,
		       TFA9879_VOL_MAX * TFA9879_VOL_SCALE, 0,
		       tfa9879_volume_get, tfa9879_volume_put),
	SOC_SINGLE_BOOL_EXT("Master Out Playback Switch", 0,
			    tfa9879_switch_get, tfa9879_switch_put),
	SOC_SINGLE_TLV("Treble Volume", TFA9879_BASS_TREBLE,
		       TFA9879_G_TRBLE_SHIFT, 18, 0, tb_gain_tlv),
	SOC_SINGLE_TLV("Bass Volume", TFA9879_BASS_TREBLE,
		       TFA9879_G_BASS_SHIFT, 18, 0, tb_gain_tlv),
	SOC_ENUM("Treble Corner Freq", treble_freq_enum),
	SOC_ENUM("Bass Corner Freq", bass_freq_enum),
	TFA9879_EQ("EQ1 125 Hz Playback Volume", 0),
	TFA9879_EQ("EQ2 400 Hz Playback Volume", 1),
	TFA9879_EQ("EQ3 1.25 kHz Playback Volume", 2),
	TFA9879_EQ("EQ4 4 kHz Playback Volume", 3),
	TFA9879_EQ("EQ5 12.5 kHz Playback Volume", 4),
	SOC_SINGLE("DRC Playback Switch", TFA9879_BYPASS_CONTROL,
		   TFA9879_DRC_BP_SHIFT, 1, 1),
	SOC_ENUM("DRC Attack Level", drc_at_lvl_enum),
	SOC_ENUM("DRC Attack Rate", drc_at_rate_enum),
	SOC_ENUM("DRC Release Level", drc_rl_lvl_enum),
	SOC_ENUM("DRC Release Rate", drc_rl_rate_enum),
	SOC_SINGLE("High-Pass Filter Playback Switch", TFA9879_BYPASS_CONTROL,
		   TFA9879_HPF_BP_SHIFT, 1, 1),
	SOC_ENUM_EXT("High-Pass Filter Freq", hpf_freq_enum,
		     tfa9879_hpf_freq_get, tfa9879_hpf_freq_put),
	SOC_SINGLE_BOOL_EXT("De-emphasis Playback Switch", 0,
			    tfa9879_deemph_get, tfa9879_deemph_put),
	SOC_SINGLE_TLV("Power Limiter Playback Volume", TFA9879_MISC_CONTROL,
		       TFA9879_P_LIM_SHIFT, 248, 1, p_lim_tlv),
	SOC_SINGLE("Soft Clipping Playback Switch", TFA9879_BYPASS_CONTROL,
		   TFA9879_CLIPCTRL_SHIFT, 1, 1),
	SOC_SINGLE("Zero-Crossing Playback Switch", TFA9879_VOLUME_CONTROL,
		   TFA9879_ZR_CRSS_SHIFT, 1, 0),
};

static const struct snd_soc_dapm_widget tfa9879_dapm_widgets[] = {
SND_SOC_DAPM_AIF_IN("AIFINL", "Playback", 0, SND_SOC_NOPM, 0, 0),
SND_SOC_DAPM_AIF_IN("AIFINR", "Playback", 1, SND_SOC_NOPM, 0, 0),
SND_SOC_DAPM_DAC("DAC", NULL, TFA9879_DEVICE_CONTROL, TFA9879_OPMODE_SHIFT, 0),
SND_SOC_DAPM_OUTPUT("LINEOUT"),
SND_SOC_DAPM_SUPPLY("POWER", TFA9879_DEVICE_CONTROL, TFA9879_POWERUP_SHIFT, 0,
		    NULL, 0),
};

static const struct snd_soc_dapm_route tfa9879_dapm_routes[] = {
	{ "DAC", NULL, "AIFINL" },
	{ "DAC", NULL, "AIFINR" },

	{ "LINEOUT", NULL, "DAC" },

	{ "DAC", NULL, "POWER" },
};

static const struct snd_soc_component_driver tfa9879_component = {
	.read			= tfa9879_read,
	.write			= tfa9879_write,
	.controls		= tfa9879_controls,
	.num_controls		= ARRAY_SIZE(tfa9879_controls),
	.dapm_widgets		= tfa9879_dapm_widgets,
	.num_dapm_widgets	= ARRAY_SIZE(tfa9879_dapm_widgets),
	.dapm_routes		= tfa9879_dapm_routes,
	.num_dapm_routes	= ARRAY_SIZE(tfa9879_dapm_routes),
	.idle_bias_on		= 1,
	.use_pmdown_time	= 1,
	.endianness		= 1,
};

static const struct snd_soc_dai_ops tfa9879_dai_ops = {
	.hw_params = tfa9879_hw_params,
	.mute_stream = tfa9879_mute_stream,
	.set_fmt = tfa9879_set_fmt,
	.no_capture_mute = 1,
};

#define TFA9879_RATES (SNDRV_PCM_RATE_44100 | SNDRV_PCM_RATE_48000 | \
		       SNDRV_PCM_RATE_88200 | SNDRV_PCM_RATE_96000)

/* same width as the capture */
#define TFA9879_FORMATS SNDRV_PCM_FMTBIT_S24_LE

static struct snd_soc_dai_driver tfa9879_dai = {
	.name = "tfa9879-hifi",
	.playback = {
		.stream_name = "Playback",
		.channels_min = 2,
		.channels_max = 2,
		.rates = TFA9879_RATES,
		.formats = TFA9879_FORMATS, },
	.ops = &tfa9879_dai_ops,
};

static int tfa9879_i2c_probe(struct i2c_client *i2c)
{
	struct device_node *np = i2c->dev.of_node;
	struct tfa9879_settings new;
	struct tfa9879_priv *tfa9879;
	u32 val;
	int i, ret;

	tfa9879 = devm_kzalloc(&i2c->dev, sizeof(*tfa9879), GFP_KERNEL);
	if (!tfa9879)
		return -ENOMEM;

	i2c_set_clientdata(i2c, tfa9879);

	tfa9879->client[0] = i2c;
	tfa9879->num_amps = 1;

	/* second amplifier */
	if (!of_property_read_u32_index(np, "reg", 1, &val)) {
		tfa9879->client[1] = devm_i2c_new_dummy_device(&i2c->dev,
							       i2c->adapter, val);
		if (IS_ERR(tfa9879->client[1]))
			return PTR_ERR(tfa9879->client[1]);
		tfa9879->num_amps = 2;
	}

	for (i = 0; i < tfa9879->num_amps; i++) {
		if (of_property_read_u32_index(np, "nxp,mono-select", i, &val))
			val = TFA9879_MONO_SEL_BOTH;
		if (val > TFA9879_MONO_SEL_BOTH)
			return dev_err_probe(&i2c->dev, -EINVAL,
					     "invalid nxp,mono-select %u\n", val);
		tfa9879->mono_sel[i] = val;
	}

	tfa9879->cur.rate = 44100;
	for (i = 0; i < TFA9879_EQ_BANDS; i++)
		tfa9879->cur.eq_gain[i] = TFA9879_EQ_GAIN_MAX;

	/* Ensure the device is in reset state */
	memcpy(tfa9879->cur.regs, tfa9879_defaults, sizeof(tfa9879_defaults));
	new = tfa9879->cur;
	ret = tfa9879_apply(tfa9879, &new, true);
	if (ret < 0)
		return dev_err_probe(&i2c->dev, ret, "amplifier does not answer\n");

	return devm_snd_soc_register_component(&i2c->dev, &tfa9879_component,
					       &tfa9879_dai, 1);
}

static const struct i2c_device_id tfa9879_i2c_id[] = {
	{ "tfa9879" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, tfa9879_i2c_id);

static const struct of_device_id tfa9879_of_match[] = {
	{ .compatible = "nxp,tfa9879", },
	{ }
};
MODULE_DEVICE_TABLE(of, tfa9879_of_match);

static struct i2c_driver tfa9879_i2c_driver = {
	.driver = {
		.name = "tfa9879",
		.of_match_table = tfa9879_of_match,
	},
	.probe = tfa9879_i2c_probe,
	.id_table = tfa9879_i2c_id,
};

module_i2c_driver(tfa9879_i2c_driver);

MODULE_DESCRIPTION("ASoC NXP Semiconductors TFA9879 driver");
MODULE_AUTHOR("Peter Rosin <peda@axentia.se>");
MODULE_LICENSE("GPL");
