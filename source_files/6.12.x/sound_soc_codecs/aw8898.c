// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Driver for the Awinic AW8898 I2S amplifier with boost converter
 *
 * Volume register format and start sequence from the Awinic driver,
 * Copyright (c) 2018 AWINIC Technology CO., LTD
 * Author: Nick Li <liweilei@awinic.com.cn>
 */

#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>

#define AW8898_ID			0x00
#define AW8898_ID_RESET			0x55aa
#define AW8898_SYSCTRL			0x04
#define AW8898_SYSCTRL_PWDN_SHIFT	0
#define AW8898_I2SCTRL			0x05
#define AW8898_I2SCTRL_INPLEV_SHIFT	13
#define AW8898_I2SCTRL_CHSEL_MASK	GENMASK(11, 10)
#define AW8898_I2SCTRL_CHSEL_SHIFT	10
#define AW8898_I2SCTRL_SR_MASK		GENMASK(3, 0)
#define AW8898_I2SCTRL_SR_44100		7
#define AW8898_I2SCTRL_SR_48000		8
#define AW8898_I2SCTRL_SR_96000		9
#define AW8898_PWMCTRL			0x08
#define AW8898_PWMCTRL_HMUTE		BIT(0)
#define AW8898_HAGCCFG1			0x09
#define AW8898_HAGCCFG1_RVTH_SHIFT	8
#define AW8898_HAGCCFG1_AVTH_SHIFT	0
#define AW8898_HAGCCFG2			0x0a
#define AW8898_HAGCCFG3			0x0b
#define AW8898_HAGCCFG4			0x0c
#define AW8898_HAGCCFG4_HOLDTH_SHIFT	0
#define AW8898_HAGCCFG5			0x0d
#define AW8898_HAGCCFG5_HAGCE_SHIFT	8
#define AW8898_HAGCCFG7			0x0f
#define AW8898_HAGCCFG7_VOL_MASK	GENMASK(15, 8)
#define AW8898_HAGCCFG7_VOL_SHIFT	8
#define AW8898_GENCTRL			0x60
#define AW8898_GENCTRL_BSTILIMIT_SHIFT	4
#define AW8898_GENCTRL_BSTVOUT_SHIFT	0
#define AW8898_BSTCTRL2			0x62
#define AW8898_BSTCTRL2_MODE_SHIFT	3
#define AW8898_BSTCTRL2_TDEG_SHIFT	0
#define AW8898_MAX_REGISTER		0x69

#define AW8898_CHSEL_LEFT		1
#define AW8898_CHSEL_BOTH		3

/* 0.5 dB steps */
#define AW8898_VOL_STEPS_6DB		12
#define AW8898_VOL_MAX			100
#define AW8898_VOL_SCALE		10 /* control units per step */
#define AW8898_ATT_MAX			(16 * AW8898_VOL_STEPS_6DB - 1)

#define AW8898_MAX_AMPS			2
#define AW8898_I2C_TRIES		3

struct aw8898_settings {
	unsigned int mute;
	unsigned int stream_mute;
	unsigned int regs[AW8898_MAX_REGISTER + 1];
};

struct aw8898_priv {
	struct aw8898_settings cur;	/* accepted by all amplifiers */
	struct i2c_client *client[AW8898_MAX_AMPS];
	unsigned int chsel[AW8898_MAX_AMPS];
	int num_amps;
};

static const struct {
	unsigned int reg;
	unsigned int def;
} aw8898_regs[] = {
	{ AW8898_SYSCTRL,	0x0045 },
	{ AW8898_I2SCTRL,	0x24e7 }, /* -6 dB input */
	{ AW8898_PWMCTRL,	0x200f },
	{ AW8898_HAGCCFG1,	0x5b66 }, /* limiter -8/-9 dBFS */
	{ AW8898_HAGCCFG2,	0x03c2 },
	{ AW8898_HAGCCFG3,	0x03c2 },
	{ AW8898_HAGCCFG4,	0x3007 }, /* MPD off */
	{ AW8898_HAGCCFG5,	0x001b }, /* limiter off */
	{ 0x0e,			0x0329 },
	{ AW8898_HAGCCFG7,	0x6800 }, /* -40 dB */
	{ 0x20,			0x0001 },
	{ AW8898_GENCTRL,	0x1c94 }, /* boost 3 A, 7.5 V */
	{ 0x61,			0x0f0e },
	{ AW8898_BSTCTRL2,	0xf5b5 }, /* boost hold 340 ms */
	{ 0x63,			0x307f },
	{ 0x67,			0x007c },
	{ 0x69,			0x0241 },
};

static void aw8898_set_bits(struct aw8898_settings *new, unsigned int reg,
			    unsigned int mask, unsigned int val)
{
	new->regs[reg] = (new->regs[reg] & ~mask) | val;
}

static int aw8898_send(struct aw8898_priv *aw8898, int amp,
		       unsigned int reg, unsigned int val)
{
	struct i2c_client *client = aw8898->client[amp];
	int i, ret;

	if (reg == AW8898_I2SCTRL) {
		val &= ~AW8898_I2SCTRL_CHSEL_MASK;
		val |= aw8898->chsel[amp] << AW8898_I2SCTRL_CHSEL_SHIFT;
	}

	for (i = 0; i < AW8898_I2C_TRIES; i++) {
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
static int aw8898_apply(struct aw8898_priv *aw8898,
			struct aw8898_settings *new, bool send_all)
{
	struct aw8898_settings *cur = &aw8898->cur;
	int i, reg, ret;

	aw8898_set_bits(new, AW8898_PWMCTRL, AW8898_PWMCTRL_HMUTE,
			new->mute || new->stream_mute ? AW8898_PWMCTRL_HMUTE : 0);

	for (i = 0; i < aw8898->num_amps * ARRAY_SIZE(aw8898_regs); i++) {
		reg = aw8898_regs[i % ARRAY_SIZE(aw8898_regs)].reg;
		if (!send_all && new->regs[reg] == cur->regs[reg])
			continue;
		ret = aw8898_send(aw8898, i / ARRAY_SIZE(aw8898_regs), reg,
				  new->regs[reg]);
		if (ret)
			goto undo;
	}

	ret = !!memcmp(cur, new, sizeof(*cur));
	*cur = *new;
	return ret;

undo:
	while (i--) {
		reg = aw8898_regs[i % ARRAY_SIZE(aw8898_regs)].reg;
		if (new->regs[reg] != cur->regs[reg] &&
		    aw8898_send(aw8898, i / ARRAY_SIZE(aw8898_regs), reg,
				cur->regs[reg]) == -ETIMEDOUT)
			break;
	}

	return ret;
}

/* called with io_mutex held */
static int aw8898_write(struct snd_soc_component *component, unsigned int reg,
			unsigned int val)
{
	struct aw8898_priv *aw8898 = snd_soc_component_get_drvdata(component);
	struct aw8898_settings new = aw8898->cur;

	new.regs[reg] = val;
	return min(aw8898_apply(aw8898, &new, false), 0);
}

static unsigned int aw8898_read(struct snd_soc_component *component,
				unsigned int reg)
{
	struct aw8898_priv *aw8898 = snd_soc_component_get_drvdata(component);

	return aw8898->cur.regs[reg];
}

static int aw8898_mute_stream(struct snd_soc_dai *dai, int mute, int direction)
{
	struct snd_soc_component *component = dai->component;
	struct aw8898_priv *aw8898 = snd_soc_component_get_drvdata(component);
	struct aw8898_settings new;
	int ret;

	mutex_lock(&component->io_mutex);
	new = aw8898->cur;
	new.stream_mute = mute;
	ret = aw8898_apply(aw8898, &new, false);
	mutex_unlock(&component->io_mutex);

	return min(ret, 0);
}

static int aw8898_hw_params(struct snd_pcm_substream *substream,
			    struct snd_pcm_hw_params *params,
			    struct snd_soc_dai *dai)
{
	struct snd_soc_component *component = dai->component;
	struct aw8898_priv *aw8898 = snd_soc_component_get_drvdata(component);
	struct aw8898_settings new;
	unsigned int sr;
	int ret;

	switch (params_rate(params)) {
	case 44100:
		sr = AW8898_I2SCTRL_SR_44100;
		break;
	case 48000:
		sr = AW8898_I2SCTRL_SR_48000;
		break;
	case 96000:
		sr = AW8898_I2SCTRL_SR_96000;
		break;
	default:
		return -EINVAL;
	}

	mutex_lock(&component->io_mutex);
	new = aw8898->cur;
	aw8898_set_bits(&new, AW8898_I2SCTRL, AW8898_I2SCTRL_SR_MASK, sr);
	ret = aw8898_apply(aw8898, &new, true);
	mutex_unlock(&component->io_mutex);

	return min(ret, 0);
}

static int aw8898_set_fmt(struct snd_soc_dai *dai, unsigned int fmt)
{
	if ((fmt & SND_SOC_DAIFMT_CLOCK_PROVIDER_MASK) != SND_SOC_DAIFMT_CBC_CFC ||
	    (fmt & SND_SOC_DAIFMT_INV_MASK) != SND_SOC_DAIFMT_NB_NF ||
	    (fmt & SND_SOC_DAIFMT_FORMAT_MASK) != SND_SOC_DAIFMT_I2S)
		return -EINVAL;

	return 0;
}

static const struct snd_soc_dai_ops aw8898_dai_ops = {
	.hw_params = aw8898_hw_params,
	.mute_stream = aw8898_mute_stream,
	.set_fmt = aw8898_set_fmt,
	.no_capture_mute = 1,
};

static int aw8898_volume_get(struct snd_kcontrol *kcontrol,
			     struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	unsigned int att, val;

	val = snd_soc_component_read(component, AW8898_HAGCCFG7) >>
	      AW8898_HAGCCFG7_VOL_SHIFT;
	att = (val >> 4) * AW8898_VOL_STEPS_6DB + (val & 0xf);
	ucontrol->value.integer.value[0] =
		att == AW8898_ATT_MAX ? 0 :
		(AW8898_VOL_MAX - att) * AW8898_VOL_SCALE;

	return 0;
}

static int aw8898_volume_put(struct snd_kcontrol *kcontrol,
			     struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	long vol = ucontrol->value.integer.value[0];
	unsigned int att, val;

	if (vol < 0 || vol > AW8898_VOL_MAX * AW8898_VOL_SCALE)
		return -EINVAL;

	vol = DIV_ROUND_CLOSEST(vol, AW8898_VOL_SCALE);
	att = vol ? AW8898_VOL_MAX - vol : AW8898_ATT_MAX;
	val = (att / AW8898_VOL_STEPS_6DB) << 4 | att % AW8898_VOL_STEPS_6DB;

	return snd_soc_component_update_bits(component, AW8898_HAGCCFG7,
					     AW8898_HAGCCFG7_VOL_MASK,
					     val << AW8898_HAGCCFG7_VOL_SHIFT);
}

static int aw8898_switch_get(struct snd_kcontrol *kcontrol,
			     struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct aw8898_priv *aw8898 = snd_soc_component_get_drvdata(component);

	ucontrol->value.integer.value[0] = !aw8898->cur.mute;
	return 0;
}

static int aw8898_switch_put(struct snd_kcontrol *kcontrol,
			     struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct aw8898_priv *aw8898 = snd_soc_component_get_drvdata(component);
	struct aw8898_settings new;
	int ret;

	mutex_lock(&component->io_mutex);
	new = aw8898->cur;
	new.mute = !ucontrol->value.integer.value[0];
	ret = aw8898_apply(aw8898, &new, false);
	mutex_unlock(&component->io_mutex);

	return ret;
}

static const char * const input_level_text[] = { "0 dB", "-6 dB" };
static SOC_ENUM_SINGLE_DECL(input_level_enum, AW8898_I2SCTRL,
			    AW8898_I2SCTRL_INPLEV_SHIFT, input_level_text);

static const char * const boost_mode_text[] = {
	"Disabled", "Force", "Adaptive", "Smart"
};
static const unsigned int boost_mode_values[] = { 0, 1, 5, 6 };
static SOC_VALUE_ENUM_SINGLE_DECL(boost_mode_enum, AW8898_BSTCTRL2,
				  AW8898_BSTCTRL2_MODE_SHIFT, 0x7,
				  boost_mode_text, boost_mode_values);

static const char * const boost_voltage_text[] = {
	"6.5 V", "6.75 V", "7 V", "7.25 V", "7.5 V", "7.75 V", "8 V", "8.25 V",
	"8.5 V", "8.75 V", "9 V", "9.25 V", "9.5 V"
};
static SOC_ENUM_SINGLE_DECL(boost_voltage_enum, AW8898_GENCTRL,
			    AW8898_GENCTRL_BSTVOUT_SHIFT, boost_voltage_text);

static const char * const boost_limit_text[] = {
	"2.75 A", "3 A", "3.25 A", "3.5 A", "3.75 A", "4 A", "4.25 A", "4.5 A"
};
static SOC_ENUM_SINGLE_DECL(boost_limit_enum, AW8898_GENCTRL,
			    AW8898_GENCTRL_BSTILIMIT_SHIFT, boost_limit_text);

static const char * const boost_hold_text[] = {
	"1.3 ms", "2.7 ms", "5.3 ms", "21 ms", "85 ms", "340 ms", "1.4 s", "2.7 s"
};
static SOC_ENUM_SINGLE_DECL(boost_hold_enum, AW8898_BSTCTRL2,
			    AW8898_BSTCTRL2_TDEG_SHIFT, boost_hold_text);

static const char * const limiter_level_text[] = {
	"0 dBFS", "-1 dBFS", "-2 dBFS", "-3 dBFS", "-4 dBFS", "-5 dBFS",
	"-6 dBFS", "-7 dBFS", "-8 dBFS", "-9 dBFS", "-10 dBFS", "-12 dBFS",
	"-15 dBFS", "-18 dBFS"
};
static const unsigned int limiter_level_values[] = {
	255, 228, 203, 181, 162, 144, 128, 114, 102, 91, 81, 64, 46, 32
};
static SOC_VALUE_ENUM_SINGLE_DECL(limiter_attack_level_enum, AW8898_HAGCCFG1,
				  AW8898_HAGCCFG1_AVTH_SHIFT, 0xff,
				  limiter_level_text, limiter_level_values);
static SOC_VALUE_ENUM_SINGLE_DECL(limiter_release_level_enum, AW8898_HAGCCFG1,
				  AW8898_HAGCCFG1_RVTH_SHIFT, 0xff,
				  limiter_level_text, limiter_level_values);

static const char * const limiter_time_text[] = {
	"0.1 ms", "0.2 ms", "0.5 ms", "1 ms", "2 ms", "5 ms", "10 ms", "20 ms",
	"50 ms", "100 ms", "200 ms", "500 ms", "1000 ms"
};
static const unsigned int limiter_time_values[] = {
	5, 10, 24, 48, 96, 240, 480, 962, 2400, 4800, 9600, 24000, 48000
};
static SOC_VALUE_ENUM_SINGLE_DECL(limiter_attack_enum, AW8898_HAGCCFG2, 0, 0xffff,
				  limiter_time_text, limiter_time_values);
static SOC_VALUE_ENUM_SINGLE_DECL(limiter_release_enum, AW8898_HAGCCFG3, 0, 0xffff,
				  limiter_time_text, limiter_time_values);

static const char * const limiter_hold_text[] = {
	"0.2 ms", "0.5 ms", "1.2 ms", "2.5 ms", "5 ms", "10 ms", "20 ms", "40 ms"
};
static const unsigned int limiter_hold_values[] = { 1, 3, 7, 15, 30, 60, 120, 240 };
static SOC_VALUE_ENUM_SINGLE_DECL(limiter_hold_enum, AW8898_HAGCCFG4,
				  AW8898_HAGCCFG4_HOLDTH_SHIFT, 0xff,
				  limiter_hold_text, limiter_hold_values);

static const struct snd_kcontrol_new aw8898_controls[] = {
	SOC_SINGLE_EXT("Master Out Playback Volume", AW8898_HAGCCFG7, 0,
		       AW8898_VOL_MAX * AW8898_VOL_SCALE, 0,
		       aw8898_volume_get, aw8898_volume_put),
	SOC_SINGLE_BOOL_EXT("Master Out Playback Switch", 0,
			    aw8898_switch_get, aw8898_switch_put),
	SOC_ENUM("Input Level", input_level_enum),
	SOC_ENUM("Boost Mode", boost_mode_enum),
	SOC_ENUM("Boost Voltage", boost_voltage_enum),
	SOC_ENUM("Boost Current Limit", boost_limit_enum),
	SOC_ENUM("Boost Hold Time", boost_hold_enum),
	SOC_SINGLE("Limiter Playback Switch", AW8898_HAGCCFG5,
		   AW8898_HAGCCFG5_HAGCE_SHIFT, 1, 0),
	SOC_ENUM("Limiter Attack Level", limiter_attack_level_enum),
	SOC_ENUM("Limiter Attack Time", limiter_attack_enum),
	SOC_ENUM("Limiter Release Level", limiter_release_level_enum),
	SOC_ENUM("Limiter Release Time", limiter_release_enum),
	SOC_ENUM("Limiter Hold Time", limiter_hold_enum),
};

static const struct snd_soc_dapm_widget aw8898_dapm_widgets[] = {
	SND_SOC_DAPM_DAC("DAC", "Playback", AW8898_SYSCTRL,
			 AW8898_SYSCTRL_PWDN_SHIFT, 1),
	SND_SOC_DAPM_OUTPUT("SPK"),
};

static const struct snd_soc_dapm_route aw8898_dapm_routes[] = {
	{ "SPK", NULL, "DAC" },
};

static const struct snd_soc_component_driver aw8898_component = {
	.read			= aw8898_read,
	.write			= aw8898_write,
	.controls		= aw8898_controls,
	.num_controls		= ARRAY_SIZE(aw8898_controls),
	.dapm_widgets		= aw8898_dapm_widgets,
	.num_dapm_widgets	= ARRAY_SIZE(aw8898_dapm_widgets),
	.dapm_routes		= aw8898_dapm_routes,
	.num_dapm_routes	= ARRAY_SIZE(aw8898_dapm_routes),
	.endianness		= 1,
};

/* 24 bit only: same width as the capture */
static struct snd_soc_dai_driver aw8898_dai = {
	.name = "aw8898-hifi",
	.playback = {
		.stream_name = "Playback",
		.channels_min = 2,
		.channels_max = 2,
		.rates = SNDRV_PCM_RATE_44100 | SNDRV_PCM_RATE_48000 |
			 SNDRV_PCM_RATE_96000,
		.formats = SNDRV_PCM_FMTBIT_S24_LE,
	},
	.ops = &aw8898_dai_ops,
};

static int aw8898_i2c_probe(struct i2c_client *i2c)
{
	struct device_node *np = i2c->dev.of_node;
	struct aw8898_settings new;
	struct aw8898_priv *aw8898;
	u32 val;
	int i, ret;

	aw8898 = devm_kzalloc(&i2c->dev, sizeof(*aw8898), GFP_KERNEL);
	if (!aw8898)
		return -ENOMEM;

	i2c_set_clientdata(i2c, aw8898);

	aw8898->client[0] = i2c;
	aw8898->num_amps = 1;

	/* second amplifier */
	if (!of_property_read_u32_index(np, "reg", 1, &val)) {
		aw8898->client[1] = devm_i2c_new_dummy_device(&i2c->dev,
							      i2c->adapter, val);
		if (IS_ERR(aw8898->client[1]))
			return PTR_ERR(aw8898->client[1]);
		aw8898->num_amps = 2;
	}

	for (i = 0; i < aw8898->num_amps; i++) {
		if (of_property_read_u32_index(np, "awinic,channel-select", i, &val))
			val = AW8898_CHSEL_BOTH;
		if (val < AW8898_CHSEL_LEFT || val > AW8898_CHSEL_BOTH)
			return dev_err_probe(&i2c->dev, -EINVAL,
					     "invalid awinic,channel-select %u\n", val);
		aw8898->chsel[i] = val;

		ret = aw8898_send(aw8898, i, AW8898_ID, AW8898_ID_RESET);
		if (ret)
			return dev_err_probe(&i2c->dev, ret, "amplifier does not answer\n");
	}
	usleep_range(5000, 6000);

	aw8898->cur.stream_mute = 1;
	for (i = 0; i < ARRAY_SIZE(aw8898_regs); i++)
		aw8898->cur.regs[aw8898_regs[i].reg] = aw8898_regs[i].def;
	new = aw8898->cur;
	ret = aw8898_apply(aw8898, &new, true);
	if (ret < 0)
		return dev_err_probe(&i2c->dev, ret, "amplifier does not answer\n");

	return devm_snd_soc_register_component(&i2c->dev, &aw8898_component,
					       &aw8898_dai, 1);
}

static const struct i2c_device_id aw8898_i2c_id[] = {
	{ "aw8898" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, aw8898_i2c_id);

static const struct of_device_id aw8898_of_match[] = {
	{ .compatible = "awinic,aw8898", },
	{ }
};
MODULE_DEVICE_TABLE(of, aw8898_of_match);

static struct i2c_driver aw8898_i2c_driver = {
	.driver = {
		.name = "aw8898",
		.of_match_table = aw8898_of_match,
	},
	.probe = aw8898_i2c_probe,
	.id_table = aw8898_i2c_id,
};

module_i2c_driver(aw8898_i2c_driver);

MODULE_DESCRIPTION("ASoC Awinic AW8898 driver");
MODULE_LICENSE("GPL");
