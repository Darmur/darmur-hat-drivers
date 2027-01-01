// SPDX-License-Identifier: GPL-2.0-only
// ASoC driver for BassCrab-uHAT: SGTL5000 codec with its own 12.288 MHz clock

#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/property.h>
#include <linux/unaligned.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>
#include <sound/tlv.h>

#include "sgtl5000.h"
#include "basscrab-eq.h"

#define BASSCRAB_RATES		(SNDRV_PCM_RATE_44100 | SNDRV_PCM_RATE_48000 | \
				 SNDRV_PCM_RATE_96000)
#define BASSCRAB_FORMATS	(SNDRV_PCM_FMTBIT_S16_LE | \
				 SNDRV_PCM_FMTBIT_S24_LE | \
				 SNDRV_PCM_FMTBIT_S32_LE)

#define VAG_RAMP_MS		500
#define I2C_TRIES		3

#define VOL_MAX			100
#define VOL_SCALE		10	/* control units per step */
#define VOL_DEFAULT		20	/* -40 dB */
#define VOL_REG_0DB		0x3c
#define VOL_REG_MUTE		0xfc

#define NUM_REGS		(SGTL5000_DAP_AVC_CTRL / 2 + 1)
#define COEF_LOAD		0x0100

#define DAC_MUTE		(SGTL5000_DAC_MUTE_LEFT | SGTL5000_DAC_MUTE_RIGHT)
#define ALL_MUTE		(SGTL5000_LINE_OUT_MUTE | SGTL5000_HP_MUTE | \
				 SGTL5000_ADC_MUTE)
#define ZERO_CROSS		(SGTL5000_HP_ZCD_EN | SGTL5000_ADC_ZCD_EN)
#define PLL_44K			0x7599	/* 180.63 MHz from 12.288 MHz */
#define PLL_96K			0x8000	/* 196.608 MHz */
#define PLL_POWER		(SGTL5000_PLL_POWERUP | SGTL5000_VCOAMP_POWERUP)
#define POWER_BASE		(SGTL5000_DAC_STEREO | SGTL5000_ADC_STEREO | \
				 SGTL5000_REFTOP_POWERUP | PLL_POWER)
#define POWER_OUTPUTS		(SGTL5000_VAG_POWERUP | SGTL5000_DAC_POWERUP | \
				 SGTL5000_HP_POWERUP | \
				 SGTL5000_CAPLESS_HP_POWERUP | \
				 SGTL5000_LINE_OUT_POWERUP)

/* sent in this order */
static const struct {
	u16 reg;
	u16 val;
} basscrab_regs[] = {
	{ SGTL5000_CHIP_LINREG_CTRL, SGTL5000_VDDC_ASSN_OVRD |
		SGTL5000_VDDC_MAN_ASSN_VDDIO << SGTL5000_VDDC_MAN_ASSN_SHIFT },
	{ SGTL5000_CHIP_REF_CTRL, 0x01f1 },	/* 1.575 V, slow ramp */
	{ SGTL5000_CHIP_LINE_OUT_CTRL, 0x0722 },	/* 1.65 V, 0.45 mA */
	{ SGTL5000_CHIP_LINE_OUT_VOL, 0x0d0d },	/* 0.5 dB, clips above */
	{ SGTL5000_CHIP_SHORT_CTRL, 0x6666 },	/* 175 mA, 350 mA */
	{ SGTL5000_CHIP_I2S_CTRL, SGTL5000_I2S_MASTER |
		SGTL5000_I2S_DLEN_24 << SGTL5000_I2S_DLEN_SHIFT },
	{ SGTL5000_CHIP_SSS_CTRL,
		SGTL5000_DAP_SEL_I2S_IN << SGTL5000_DAP_SEL_SHIFT |
		SGTL5000_DAC_SEL_DAP << SGTL5000_DAC_SEL_SHIFT },
	{ SGTL5000_CHIP_PAD_STRENGTH, 0x015f },
	{ SGTL5000_CHIP_ANA_ADC_CTRL, 0 },
	{ SGTL5000_CHIP_ANA_HP_CTRL, 0x1818 },	/* 0 dB */
	{ SGTL5000_CHIP_MIC_CTRL, 0 },
	{ SGTL5000_CHIP_ADCDAC_CTRL, SGTL5000_DAC_VOL_RAMP_EN | DAC_MUTE },
	{ SGTL5000_CHIP_CLK_TOP_CTRL, 0 },
	{ SGTL5000_CHIP_PLL_CTRL, PLL_96K },
	{ SGTL5000_CHIP_ANA_POWER, POWER_BASE | POWER_OUTPUTS },
	{ SGTL5000_CHIP_CLK_CTRL, SGTL5000_CHIP_CLK_CTRL_DEFAULT },
	{ SGTL5000_CHIP_DIG_POWER, SGTL5000_DAC_EN | SGTL5000_DAP_POWERUP |
		SGTL5000_I2S_IN_POWERUP },
	{ SGTL5000_DAP_BASS_ENHANCE, 0x0040 },	/* off */
	{ SGTL5000_DAP_SURROUND, 0x0040 },	/* off */
	{ SGTL5000_DAP_AVC_CTRL, 0x5100 },	/* off */
	{ SGTL5000_DAP_AUDIO_EQ, SGTL5000_DAP_SEL_PEQ },
	{ SGTL5000_DAP_PEQ, BASSCRAB_EQ_BANDS },
	{ SGTL5000_DAP_CTRL, SGTL5000_DAP_EN },
	{ SGTL5000_DAP_MAIN_CHAN, 0x8000 },
	{ SGTL5000_CHIP_DAC_VOL, VOL_REG_MUTE * 0x101 },
	{ SGTL5000_CHIP_ANA_CTRL, ALL_MUTE | ZERO_CROSS },
};

struct basscrab_settings {
	bool mute;
	bool stream_mute;
	u8 vol;
	u8 rate;			/* index in basscrab_eq */
	u8 gain[BASSCRAB_EQ_BANDS];
	u16 regs[NUM_REGS];
};

struct basscrab_priv {
	struct i2c_client *i2c;
	struct basscrab_settings cur;	/* accepted by the chip */
	bool line_in;
	bool mic_in;
};

/* reads into val, or writes val when read is false */
static int basscrab_transfer(struct i2c_client *i2c, u16 reg, u16 *val, bool read)
{
	u8 data[4];
	struct i2c_msg msg[] = {
		{ .addr = i2c->addr, .len = read ? 2 : 4, .buf = data },
		{ .addr = i2c->addr, .flags = I2C_M_RD, .len = 2, .buf = data + 2 },
	};
	int num = read ? 2 : 1;
	int i, ret;

	for (i = 0; i < I2C_TRIES; i++) {
		if (i)
			usleep_range(1000, 2000);
		put_unaligned_be16(reg, data);
		if (!read)
			put_unaligned_be16(*val, data + 2);
		ret = i2c_transfer(i2c->adapter, msg, num);
		if (ret >= 0)
			ret = ret == num ? 0 : -EIO;
		/* a stuck bus blocks for 1 s */
		if (!ret || ret == -ETIMEDOUT)
			break;
	}

	if (ret) {
		dev_err_ratelimited(&i2c->dev,
				    "codec %#x: %s register %#x failed: %pe\n",
				    i2c->addr, read ? "read from" : "write to",
				    reg, ERR_PTR(ret));
		return ret;
	}

	if (i)
		dev_warn_ratelimited(&i2c->dev,
				     "codec %#x: %s register %#x needed %d tries\n",
				     i2c->addr, read ? "read from" : "write to",
				     reg, i + 1);
	if (read)
		*val = get_unaligned_be16(data + 2);

	return 0;
}

static int basscrab_send(struct basscrab_priv *priv, u16 reg, u16 val)
{
	return basscrab_transfer(priv->i2c, reg, &val, false);
}

static int basscrab_send_filter(struct basscrab_priv *priv,
				const struct basscrab_settings *set, int band)
{
	static const u16 msb[] = {
		SGTL5000_DAP_COEF_WR_B0_MSB, SGTL5000_DAP_COEF_WR_B1_MSB,
		SGTL5000_DAP_COEF_WR_B2_MSB, SGTL5000_DAP_COEF_WR_A1_MSB,
		SGTL5000_DAP_COEF_WR_A2_MSB,
	};
	const u32 *coef = basscrab_eq[set->rate][band][set->gain[band]];
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(msb); i++) {
		ret = basscrab_send(priv, msb[i], coef[i] >> 4);
		if (!ret)
			ret = basscrab_send(priv, msb[i] + 2, coef[i] & 0xf);
		if (ret)
			return ret;
	}

	return basscrab_send(priv, SGTL5000_DAP_FLT_COEF_ACCESS, COEF_LOAD | band);
}

/* setting i: first the registers, then the filters */
static bool basscrab_differs(const struct basscrab_settings *a,
			     const struct basscrab_settings *b, int i)
{
	int band = i - ARRAY_SIZE(basscrab_regs);

	if (band >= 0)
		return a->rate != b->rate || a->gain[band] != b->gain[band];

	return a->regs[basscrab_regs[i].reg / 2] != b->regs[basscrab_regs[i].reg / 2];
}

static int basscrab_send_setting(struct basscrab_priv *priv,
				 const struct basscrab_settings *set, int i)
{
	int band = i - ARRAY_SIZE(basscrab_regs);

	if (band >= 0)
		return basscrab_send_filter(priv, set, band);

	return basscrab_send(priv, basscrab_regs[i].reg,
			     set->regs[basscrab_regs[i].reg / 2]);
}

/* boosts are taken off before the filters, the rest after them */
static void basscrab_split_volume(struct basscrab_settings *new)
{
	int atten = VOL_MAX - new->vol;	/* 0.5 dB steps */
	int boost = 0;
	int i, val;

	for (i = 0; i < BASSCRAB_EQ_BANDS; i++)
		boost += max(new->gain[i] - BASSCRAB_EQ_0DB, 0);
	boost = min(boost, atten / 2);

	val = new->vol ? VOL_REG_0DB + atten - 2 * boost : VOL_REG_MUTE;
	new->regs[SGTL5000_CHIP_DAC_VOL / 2] = val * 0x101;
	new->regs[SGTL5000_DAP_MAIN_CHAN / 2] = basscrab_pre_volume[boost];
}

/* all or nothing; returns 1 if something changed */
static int basscrab_apply(struct basscrab_priv *priv,
			  struct basscrab_settings *new, bool send_all)
{
	struct basscrab_settings *cur = &priv->cur;
	int i, ret;

	new->regs[SGTL5000_CHIP_ADCDAC_CTRL / 2] = SGTL5000_DAC_VOL_RAMP_EN |
		(new->mute || new->stream_mute ? DAC_MUTE : 0);
	basscrab_split_volume(new);

	for (i = 0; i < ARRAY_SIZE(basscrab_regs) + BASSCRAB_EQ_BANDS; i++) {
		if (!send_all && !basscrab_differs(new, cur, i))
			continue;
		ret = basscrab_send_setting(priv, new, i);
		if (ret)
			goto undo;
	}

	ret = !!memcmp(cur, new, sizeof(*cur));
	*cur = *new;
	return ret;

undo:
	while (i--) {
		if (basscrab_differs(new, cur, i) &&
		    basscrab_send_setting(priv, cur, i) == -ETIMEDOUT)
			break;
	}

	return ret;
}

/* called with io_mutex held */
static int basscrab_write(struct snd_soc_component *component, unsigned int reg,
			  unsigned int val)
{
	struct basscrab_priv *priv = snd_soc_component_get_drvdata(component);
	struct basscrab_settings new = priv->cur;

	new.regs[reg / 2] = val;
	return min(basscrab_apply(priv, &new, false), 0);
}

static unsigned int basscrab_read(struct snd_soc_component *component,
				  unsigned int reg)
{
	struct basscrab_priv *priv = snd_soc_component_get_drvdata(component);

	return priv->cur.regs[reg / 2];
}

static int basscrab_switch_get(struct snd_kcontrol *kcontrol,
			       struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct basscrab_priv *priv = snd_soc_component_get_drvdata(component);

	ucontrol->value.integer.value[0] = !priv->cur.mute;
	return 0;
}

static int basscrab_switch_put(struct snd_kcontrol *kcontrol,
			       struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct basscrab_priv *priv = snd_soc_component_get_drvdata(component);
	struct basscrab_settings new;
	int ret;

	mutex_lock(&component->io_mutex);
	new = priv->cur;
	new.mute = !ucontrol->value.integer.value[0];
	ret = basscrab_apply(priv, &new, false);
	mutex_unlock(&component->io_mutex);

	return ret;
}

static int basscrab_volume_get(struct snd_kcontrol *kcontrol,
			       struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct basscrab_priv *priv = snd_soc_component_get_drvdata(component);

	ucontrol->value.integer.value[0] = priv->cur.vol * VOL_SCALE;
	return 0;
}

static int basscrab_volume_put(struct snd_kcontrol *kcontrol,
			       struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct basscrab_priv *priv = snd_soc_component_get_drvdata(component);
	long vol = ucontrol->value.integer.value[0];
	struct basscrab_settings new;
	int ret;

	if (vol < 0 || vol > VOL_MAX * VOL_SCALE)
		return -EINVAL;

	mutex_lock(&component->io_mutex);
	new = priv->cur;
	new.vol = DIV_ROUND_CLOSEST(vol, VOL_SCALE);
	ret = basscrab_apply(priv, &new, false);
	mutex_unlock(&component->io_mutex);

	return ret;
}

static int basscrab_eq_get(struct snd_kcontrol *kcontrol,
			   struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct basscrab_priv *priv = snd_soc_component_get_drvdata(component);
	struct soc_mixer_control *mc = (struct soc_mixer_control *)kcontrol->private_value;

	ucontrol->value.integer.value[0] = priv->cur.gain[mc->reg];
	return 0;
}

static int basscrab_eq_put(struct snd_kcontrol *kcontrol,
			   struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct basscrab_priv *priv = snd_soc_component_get_drvdata(component);
	struct soc_mixer_control *mc = (struct soc_mixer_control *)kcontrol->private_value;
	long gain = ucontrol->value.integer.value[0];
	struct basscrab_settings new;
	int ret;

	if (gain < 0 || gain >= BASSCRAB_EQ_STEPS)
		return -EINVAL;

	mutex_lock(&component->io_mutex);
	new = priv->cur;
	new.gain[mc->reg] = gain;
	ret = basscrab_apply(priv, &new, false);
	mutex_unlock(&component->io_mutex);

	return ret;
}

static const DECLARE_TLV_DB_SCALE(headphone_tlv, -2000, 50, 0);
static const DECLARE_TLV_DB_SCALE(line_tlv, -850, 50, 0);
static const DECLARE_TLV_DB_SCALE(eq_tlv, -BASSCRAB_EQ_0DB * 100, 100, 0);
static const DECLARE_TLV_DB_SCALE(input_tlv, 0, 150, 0);
static const DECLARE_TLV_DB_RANGE(mic_tlv,
	0, 0, TLV_DB_SCALE_ITEM(0, 0, 0),
	1, 3, TLV_DB_SCALE_ITEM(2000, 1000, 0)
);

enum { LEVEL_HEADPHONE, LEVEL_LINE, LEVEL_INPUT };

/* left and right share one value, right is shifted */
static const struct basscrab_level {
	u16 reg;
	u8 shift;
	u8 mask;
	u8 lowest;
	s8 step;
} basscrab_levels[] = {
	[LEVEL_HEADPHONE] = { SGTL5000_CHIP_ANA_HP_CTRL, 8, 0x7f, 0x40, -1 },
	[LEVEL_LINE] = { SGTL5000_CHIP_LINE_OUT_VOL, 8, 0x1f, 0x1f, -1 },
	[LEVEL_INPUT] = { SGTL5000_CHIP_ANA_ADC_CTRL, 4, 0x0f, 0, 1 },
};

static int basscrab_level_get(struct snd_kcontrol *kcontrol,
			      struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct soc_mixer_control *mc = (void *)kcontrol->private_value;
	const struct basscrab_level *level = &basscrab_levels[mc->reg];
	int val = snd_soc_component_read(component, level->reg) & level->mask;

	ucontrol->value.integer.value[0] = (val - level->lowest) / level->step;
	return 0;
}

static int basscrab_level_put(struct snd_kcontrol *kcontrol,
			      struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct soc_mixer_control *mc = (void *)kcontrol->private_value;
	const struct basscrab_level *level = &basscrab_levels[mc->reg];
	long val = ucontrol->value.integer.value[0];
	int both = 1 | 1 << level->shift;

	if (val < 0 || val > mc->max)
		return -EINVAL;

	val = level->lowest + val * level->step;
	return snd_soc_component_update_bits(component, level->reg,
					     level->mask * both, val * both);
}

#define BASSCRAB_LEVEL(xname, xlevel, xmax, xtlv) \
	SOC_SINGLE_EXT_TLV(xname, xlevel, 0, xmax, 0, \
			   basscrab_level_get, basscrab_level_put, xtlv)

#define BASSCRAB_EQ(xname, xband) \
	SOC_SINGLE_EXT_TLV(xname, xband, 0, BASSCRAB_EQ_STEPS - 1, 0, \
			   basscrab_eq_get, basscrab_eq_put, eq_tlv)

static const struct snd_kcontrol_new basscrab_controls[] = {
	SOC_SINGLE_EXT("Master Out Playback Volume", SND_SOC_NOPM, 0,
		       VOL_MAX * VOL_SCALE, 0,
		       basscrab_volume_get, basscrab_volume_put),
	SOC_SINGLE_BOOL_EXT("Master Out Playback Switch", 0,
			    basscrab_switch_get, basscrab_switch_put),
	BASSCRAB_LEVEL("Headphone Level Playback Volume", LEVEL_HEADPHONE, 52,
		       headphone_tlv),
	SOC_SINGLE("Headphone Level Playback Switch", SGTL5000_CHIP_ANA_CTRL, 4, 1, 1),
	BASSCRAB_LEVEL("Line Level Playback Volume", LEVEL_LINE, 29, line_tlv),
	SOC_SINGLE("Line Level Playback Switch", SGTL5000_CHIP_ANA_CTRL, 8, 1, 1),
	BASSCRAB_EQ("Bass Volume", 0),
	BASSCRAB_EQ("Treble Volume", 1),
	BASSCRAB_EQ("EQ1 125 Hz Playback Volume", 2),
	BASSCRAB_EQ("EQ2 400 Hz Playback Volume", 3),
	BASSCRAB_EQ("EQ3 1.25 kHz Playback Volume", 4),
	BASSCRAB_EQ("EQ4 4 kHz Playback Volume", 5),
	BASSCRAB_EQ("EQ5 12.5 kHz Playback Volume", 6),
};

static const char * const input_text[] = { "Mic In", "Line In" };
static SOC_ENUM_SINGLE_DECL(input_enum, SGTL5000_CHIP_ANA_CTRL, 2, input_text);

static const struct snd_kcontrol_new basscrab_input_controls[] = {
	BASSCRAB_LEVEL("Input Level Capture Volume", LEVEL_INPUT, 15, input_tlv),
	SOC_SINGLE("Input Level Capture Switch", SGTL5000_CHIP_ANA_CTRL, 0, 1, 1),
	SOC_SINGLE("Input -6 dB Capture Switch", SGTL5000_CHIP_ANA_ADC_CTRL, 8, 1, 0),
};

static const char * const mic_supply_text[] = {
	"1.25 V", "1.50 V", "1.75 V", "2.00 V", "2.25 V", "2.50 V", "2.75 V", "3.00 V",
};

static SOC_ENUM_SINGLE_DECL(mic_supply_enum, SGTL5000_CHIP_MIC_CTRL, 4, mic_supply_text);

static const char * const mic_resistor_text[] = { "2 kOhm", "4 kOhm", "8 kOhm" };
static const unsigned int mic_resistor_values[] = { 1, 2, 3 };
static SOC_VALUE_ENUM_SINGLE_DECL(mic_resistor_enum, SGTL5000_CHIP_MIC_CTRL, 8, 3,
				  mic_resistor_text, mic_resistor_values);

static const struct snd_kcontrol_new basscrab_mic_controls[] = {
	SOC_SINGLE_TLV("Mic Gain Capture Volume", SGTL5000_CHIP_MIC_CTRL,
		       0, 3, 0, mic_tlv),
	SOC_ENUM("Mic Supply", mic_supply_enum),
	SOC_ENUM("Mic Resistor", mic_resistor_enum),
};

static const struct snd_kcontrol_new basscrab_source_control =
	SOC_ENUM("Input Source", input_enum);

static const struct snd_soc_dapm_widget basscrab_widgets[] = {
	SND_SOC_DAPM_OUTPUT("Headphone"),
	SND_SOC_DAPM_OUTPUT("Line Out"),
	SND_SOC_DAPM_INPUT("Input"),
};

static const struct snd_soc_dapm_route basscrab_routes[] = {
	{ "Headphone", NULL, "Playback" },
	{ "Line Out", NULL, "Playback" },
};

static int basscrab_component_probe(struct snd_soc_component *component)
{
	struct basscrab_priv *priv = snd_soc_component_get_drvdata(component);
	static const struct snd_soc_dapm_route route = { "Capture", NULL, "Input" };
	int ret;

	if (!priv->line_in && !priv->mic_in)
		return 0;

	ret = snd_soc_add_component_controls(component, basscrab_input_controls,
					     ARRAY_SIZE(basscrab_input_controls));
	if (!ret && priv->mic_in)
		ret = snd_soc_add_component_controls(component, basscrab_mic_controls,
						     ARRAY_SIZE(basscrab_mic_controls));
	if (!ret && priv->mic_in && priv->line_in)
		ret = snd_soc_add_component_controls(component,
						     &basscrab_source_control, 1);
	if (ret)
		return ret;

	return snd_soc_dapm_add_routes(snd_soc_component_get_dapm(component),
				       &route, 1);
}

static const struct snd_soc_component_driver basscrab_component = {
	.probe			= basscrab_component_probe,
	.read			= basscrab_read,
	.write			= basscrab_write,
	.controls		= basscrab_controls,
	.num_controls		= ARRAY_SIZE(basscrab_controls),
	.dapm_widgets		= basscrab_widgets,
	.num_dapm_widgets	= ARRAY_SIZE(basscrab_widgets),
	.dapm_routes		= basscrab_routes,
	.num_dapm_routes	= ARRAY_SIZE(basscrab_routes),
	.idle_bias_on		= 1,
	.use_pmdown_time	= 1,
	.endianness		= 1,
};

static int basscrab_set_fmt(struct snd_soc_dai *dai, unsigned int fmt)
{
	if ((fmt & SND_SOC_DAIFMT_FORMAT_MASK) != SND_SOC_DAIFMT_I2S ||
	    (fmt & SND_SOC_DAIFMT_INV_MASK) != SND_SOC_DAIFMT_NB_NF ||
	    (fmt & SND_SOC_DAIFMT_CLOCK_PROVIDER_MASK) != SND_SOC_DAIFMT_CBP_CFP)
		return -EINVAL;

	return 0;
}

static int basscrab_hw_params(struct snd_pcm_substream *substream,
			      struct snd_pcm_hw_params *params,
			      struct snd_soc_dai *dai)
{
	struct snd_soc_component *component = dai->component;
	struct basscrab_priv *priv = snd_soc_component_get_drvdata(component);
	u16 clk, pll = PLL_96K;
	struct basscrab_settings new;
	int rate, ret;

	switch (params_rate(params)) {
	case 44100:
		rate = 0;
		clk = SGTL5000_SYS_FS_44_1k << SGTL5000_SYS_FS_SHIFT |
		      SGTL5000_MCLK_FREQ_PLL;
		pll = PLL_44K;
		break;
	case 48000:
		rate = 1;
		clk = SGTL5000_SYS_FS_48k << SGTL5000_SYS_FS_SHIFT |
		      SGTL5000_MCLK_FREQ_256FS;
		break;
	case 96000:
		rate = 2;
		clk = SGTL5000_SYS_FS_96k << SGTL5000_SYS_FS_SHIFT |
		      SGTL5000_MCLK_FREQ_PLL;
		break;
	default:
		return -EINVAL;
	}

	mutex_lock(&component->io_mutex);
	new = priv->cur;
	new.rate = rate;
	new.regs[SGTL5000_CHIP_PLL_CTRL / 2] = pll;
	new.regs[SGTL5000_CHIP_CLK_CTRL / 2] = clk;
	ret = basscrab_apply(priv, &new, true);
	mutex_unlock(&component->io_mutex);

	return min(ret, 0);
}

static int basscrab_mute_stream(struct snd_soc_dai *dai, int mute, int direction)
{
	struct snd_soc_component *component = dai->component;
	struct basscrab_priv *priv = snd_soc_component_get_drvdata(component);
	struct basscrab_settings new;
	int ret;

	mutex_lock(&component->io_mutex);
	new = priv->cur;
	new.stream_mute = mute;
	ret = basscrab_apply(priv, &new, false);
	mutex_unlock(&component->io_mutex);

	return min(ret, 0);
}

static const struct snd_soc_dai_ops basscrab_dai_ops = {
	.set_fmt	= basscrab_set_fmt,
	.hw_params	= basscrab_hw_params,
	.mute_stream	= basscrab_mute_stream,
	.no_capture_mute = 1,
};

static const struct snd_soc_dai_driver basscrab_dai = {
	.name = "basscrab-hifi",
	.playback = {
		.stream_name = "Playback",
		.channels_min = 2,
		.channels_max = 2,
		.rates = BASSCRAB_RATES,
		.formats = BASSCRAB_FORMATS,
	},
	.capture = {
		.stream_name = "Capture",
		.channels_min = 2,
		.channels_max = 2,
		.rates = BASSCRAB_RATES,
		.formats = BASSCRAB_FORMATS,
	},
	.ops = &basscrab_dai_ops,
	.symmetric_rate = 1,
};

static int basscrab_silence(struct basscrab_priv *priv)
{
	u16 power;
	int ret;

	ret = basscrab_transfer(priv->i2c, SGTL5000_CHIP_ANA_POWER, &power, true);
	if (ret || !(power & SGTL5000_VAG_POWERUP))
		return ret;

	ret = basscrab_send(priv, SGTL5000_CHIP_ANA_CTRL, ALL_MUTE);
	if (ret)
		return ret;
	ret = basscrab_send(priv, SGTL5000_CHIP_ANA_POWER,
			    power & ~SGTL5000_VAG_POWERUP);
	if (ret)
		return ret;
	msleep(VAG_RAMP_MS);

	return 0;
}

static int basscrab_start(struct basscrab_priv *priv)
{
	struct basscrab_settings new = {
		.stream_mute = true,
		.vol = VOL_DEFAULT,
		.rate = 1,
	};
	u16 ana = ZERO_CROSS;
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(basscrab_regs); i++)
		new.regs[basscrab_regs[i].reg / 2] = basscrab_regs[i].val;
	memset(new.gain, BASSCRAB_EQ_0DB, sizeof(new.gain));

	if (priv->mic_in)
		new.regs[SGTL5000_CHIP_MIC_CTRL / 2] = 0x0172;	/* 2 kOhm, 3 V, 30 dB */
	if (priv->line_in)
		ana |= SGTL5000_ADC_SEL_LINE_IN << SGTL5000_ADC_SEL_SHIFT;
	if (priv->line_in || priv->mic_in) {
		new.regs[SGTL5000_CHIP_ANA_POWER / 2] |= SGTL5000_ADC_POWERUP;
		new.regs[SGTL5000_CHIP_DIG_POWER / 2] |= SGTL5000_ADC_EN |
							 SGTL5000_I2S_OUT_POWERUP;
	} else {
		ana |= SGTL5000_ADC_MUTE;
	}
	priv->cur = new;

	ret = basscrab_silence(priv);
	if (ret)
		return ret;
	ret = basscrab_apply(priv, &new, true);
	if (ret < 0)
		return ret;
	msleep(VAG_RAMP_MS);

	new.regs[SGTL5000_CHIP_ANA_CTRL / 2] = ana;
	return min(basscrab_apply(priv, &new, false), 0);
}

static int basscrab_i2c_probe(struct i2c_client *i2c)
{
	struct snd_soc_dai_driver *dai;
	struct basscrab_priv *priv;
	u16 id;
	int ret;

	priv = devm_kzalloc(&i2c->dev, sizeof(*priv), GFP_KERNEL);
	dai = devm_kmemdup(&i2c->dev, &basscrab_dai, sizeof(*dai), GFP_KERNEL);
	if (!priv || !dai)
		return -ENOMEM;

	priv->i2c = i2c;
	i2c_set_clientdata(i2c, priv);
	priv->line_in = device_property_read_bool(&i2c->dev, "fsl,line-in");
	priv->mic_in = device_property_read_bool(&i2c->dev, "fsl,mic-in");
	if (!priv->line_in && !priv->mic_in)
		memset(&dai->capture, 0, sizeof(dai->capture));

	ret = basscrab_transfer(i2c, SGTL5000_CHIP_ID, &id, true);
	if (ret)
		return dev_err_probe(&i2c->dev, ret, "codec does not answer\n");
	if (id >> SGTL5000_PARTID_SHIFT != SGTL5000_PARTID_PART_ID)
		return dev_err_probe(&i2c->dev, -ENODEV, "wrong chip ID %#x\n", id);

	ret = basscrab_start(priv);
	if (ret)
		return dev_err_probe(&i2c->dev, ret, "codec setup failed\n");

	return devm_snd_soc_register_component(&i2c->dev, &basscrab_component,
					       dai, 1);
}

static void basscrab_i2c_shutdown(struct i2c_client *i2c)
{
	basscrab_silence(i2c_get_clientdata(i2c));
}

static const struct of_device_id basscrab_of_match[] = {
	{ .compatible = "fsl,basscrab" },
	{ }
};
MODULE_DEVICE_TABLE(of, basscrab_of_match);

static struct i2c_driver basscrab_i2c_driver = {
	.driver = {
		.name = "basscrab",
		.of_match_table = basscrab_of_match,
	},
	.probe = basscrab_i2c_probe,
	.shutdown = basscrab_i2c_shutdown,
};

module_i2c_driver(basscrab_i2c_driver);

MODULE_DESCRIPTION("ASoC BassCrab-uHAT driver");
MODULE_LICENSE("GPL");
