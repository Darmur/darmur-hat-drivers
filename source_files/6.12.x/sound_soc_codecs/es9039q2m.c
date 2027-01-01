// SPDX-License-Identifier: GPL-2.0-only
// Driver for one or two ESS ES9039Q2M DACs

#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/unaligned.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>

#define ES9039Q2M_MAX_DACS	2
#define ES9039Q2M_I2C_TRIES	3

#define REG_SYSTEM		0
#define REG_MODE		1
#define REG_DAC_CLOCK		3
#define REG_CLOCK_GEAR		5
#define REG_DPLL		29
#define REG_GPIO		37
#define REG_INPUT		57
#define REG_SLOT1		64
#define REG_SLOT2		65
#define REG_VOLUME1		74
#define REG_VOLUME2		75
#define REG_MUTE		86
#define REG_INVERT		87
#define REG_FILTER		88
#define REG_AUTOMUTE		123
#define REG_AUTOMUTE_TIME	124	/* 16 bit */
#define REG_AUTOMUTE_LEVEL	126	/* 16 bit */
#define REG_AUTOMUTE_OFF	128	/* 16 bit */
#define NUM_REGS		130
#define REG_CHIP_ID		225

#define CHIP_ID_ES9039Q2M	0x63

/* 0.5 dB steps */
#define VOL_MAX			100
#define VOL_SCALE		10	/* control units per step */
#define VOL_DEFAULT		20
#define ATT_MUTE		0xff
#define BALANCE_CENTRE		18

enum {
	SET_VOLUME,
	SET_SWITCH,
	SET_FILTER,
	SET_AUTOMUTE,
	SET_PHASE,
	SET_CHANNELS,
	SET_BALANCE,
	SET_STREAM_MUTE,
	NUM_SETTINGS
};

enum { CH_STEREO, CH_LEFT, CH_RIGHT, CH_SWAPPED };

struct es9039q2m_settings {
	unsigned int val[NUM_SETTINGS];
	u8 regs[ES9039Q2M_MAX_DACS][NUM_REGS];
};

struct es9039q2m_priv {
	struct es9039q2m_settings cur;	/* accepted by all DACs */
	struct i2c_client *client[ES9039Q2M_MAX_DACS];
	unsigned int channel_sel[ES9039Q2M_MAX_DACS];
	unsigned int gpio_cfg[ES9039Q2M_MAX_DACS];
	int num_dacs;
};

/* in sending order, mute first and enable last */
static const u8 es9039q2m_regs[] = {
	REG_MUTE, REG_VOLUME1, REG_VOLUME2, REG_MODE, REG_DAC_CLOCK,
	REG_CLOCK_GEAR, REG_DPLL, REG_GPIO, REG_INPUT, REG_SLOT1, REG_SLOT2,
	REG_INVERT, REG_FILTER, REG_AUTOMUTE, REG_AUTOMUTE_TIME,
	REG_AUTOMUTE_TIME + 1, REG_AUTOMUTE_LEVEL, REG_AUTOMUTE_LEVEL + 1,
	REG_AUTOMUTE_OFF, REG_AUTOMUTE_OFF + 1, REG_SYSTEM
};

/* 0: left, 1: right */
static unsigned int es9039q2m_channel(unsigned int sel, unsigned int side)
{
	switch (sel) {
	case CH_LEFT:
		return 0;
	case CH_RIGHT:
		return 1;
	case CH_SWAPPED:
		return !side;
	default:
		return side;
	}
}

static void es9039q2m_calc_regs(struct es9039q2m_priv *priv,
				struct es9039q2m_settings *new)
{
	int balance = new->val[SET_BALANCE] - BALANCE_CENTRE;
	bool mute = !new->val[SET_SWITCH] || new->val[SET_STREAM_MUTE];
	unsigned int side, src, att;
	int dac, out;
	u8 *regs;

	for (dac = 0; dac < priv->num_dacs; dac++) {
		regs = new->regs[dac];
		regs[REG_SYSTEM] = 0x02;	/* DAC on, 64FS mode off */
		regs[REG_MODE] = 0xb5;		/* own clock, PCM and DoP */
		regs[REG_DAC_CLOCK] = 0x80;	/* automatic rate detection */
		regs[REG_CLOCK_GEAR] = 0x01;	/* never enter 64FS mode */
		regs[REG_DPLL] = 0x60;
		regs[REG_GPIO] = priv->gpio_cfg[dac];
		regs[REG_INPUT] = 0x41;		/* automatic PCM or DoP */
		regs[REG_MUTE] = mute ? 0x03 : 0;
		regs[REG_INVERT] = new->val[SET_PHASE] ? 0x03 : 0;
		regs[REG_FILTER] = 0xb8 | new->val[SET_FILTER];
		regs[REG_AUTOMUTE] = new->val[SET_AUTOMUTE] ? 0xff : 0xfc;
		put_unaligned_le16(0x0008, &regs[REG_AUTOMUTE_TIME]);
		put_unaligned_le16(0x0047, &regs[REG_AUTOMUTE_LEVEL]);	/* -95 dB */
		put_unaligned_le16(0x0059, &regs[REG_AUTOMUTE_OFF]);	/* -93 dB */

		for (out = 0; out < 2; out++) {
			side = es9039q2m_channel(priv->channel_sel[dac], out);
			src = es9039q2m_channel(new->val[SET_CHANNELS], side);
			att = ATT_MUTE;
			if (new->val[SET_VOLUME])
				att = VOL_MAX - new->val[SET_VOLUME] +
				      max(src ? -balance : balance, 0);
			regs[REG_VOLUME1 + out] = att;
			regs[REG_SLOT1 + out] = out << 5 | src;
		}
	}
}

/* returns the register value for a read */
static int es9039q2m_transfer(struct i2c_client *client, unsigned int reg,
			      int val, bool read)
{
	int i, ret;

	for (i = 0; i < ES9039Q2M_I2C_TRIES; i++) {
		if (i)
			usleep_range(1000, 2000);
		if (read)
			ret = i2c_smbus_read_byte_data(client, reg);
		else
			ret = i2c_smbus_write_byte_data(client, reg, val);
		/* a stuck bus blocks for 1 s */
		if (ret >= 0 || ret == -ETIMEDOUT)
			break;
	}

	if (ret < 0)
		dev_err_ratelimited(&client->dev,
				    "DAC %#x: %s register %#x failed: %pe\n",
				    client->addr, read ? "read from" : "write to",
				    reg, ERR_PTR(ret));
	else if (i)
		dev_warn_ratelimited(&client->dev,
				     "DAC %#x: %s register %#x needed %d tries\n",
				     client->addr, read ? "read from" : "write to",
				     reg, i + 1);

	return ret;
}

/* all or nothing; returns 1 if something changed */
static int es9039q2m_apply(struct es9039q2m_priv *priv,
			   struct es9039q2m_settings *new, bool send_all)
{
	struct es9039q2m_settings *cur = &priv->cur;
	int i, dac, reg, ret;

	es9039q2m_calc_regs(priv, new);

	for (i = 0; i < priv->num_dacs * ARRAY_SIZE(es9039q2m_regs); i++) {
		dac = i / ARRAY_SIZE(es9039q2m_regs);
		reg = es9039q2m_regs[i % ARRAY_SIZE(es9039q2m_regs)];
		if (!send_all && new->regs[dac][reg] == cur->regs[dac][reg])
			continue;
		ret = es9039q2m_transfer(priv->client[dac], reg,
					 new->regs[dac][reg], false);
		if (ret < 0)
			goto undo;
	}

	ret = !!memcmp(cur, new, sizeof(*cur));
	*cur = *new;
	return ret;

undo:
	while (i--) {
		dac = i / ARRAY_SIZE(es9039q2m_regs);
		reg = es9039q2m_regs[i % ARRAY_SIZE(es9039q2m_regs)];
		if (new->regs[dac][reg] != cur->regs[dac][reg] &&
		    es9039q2m_transfer(priv->client[dac], reg,
				       cur->regs[dac][reg], false) == -ETIMEDOUT)
			break;
	}

	return ret;
}

static int es9039q2m_set(struct snd_soc_component *component,
			 unsigned int setting, unsigned int val,
			 bool send_all)
{
	struct es9039q2m_priv *priv = snd_soc_component_get_drvdata(component);
	struct es9039q2m_settings new;
	int ret;

	mutex_lock(&component->io_mutex);
	new = priv->cur;
	new.val[setting] = val;
	ret = es9039q2m_apply(priv, &new, send_all);
	mutex_unlock(&component->io_mutex);

	return ret;
}

static int es9039q2m_volume_get(struct snd_kcontrol *kcontrol,
				struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct es9039q2m_priv *priv = snd_soc_component_get_drvdata(component);

	ucontrol->value.integer.value[0] = priv->cur.val[SET_VOLUME] * VOL_SCALE;
	return 0;
}

static int es9039q2m_volume_put(struct snd_kcontrol *kcontrol,
				struct snd_ctl_elem_value *ucontrol)
{
	long vol = ucontrol->value.integer.value[0];

	if (vol < 0 || vol > VOL_MAX * VOL_SCALE)
		return -EINVAL;

	return es9039q2m_set(snd_kcontrol_chip(kcontrol), SET_VOLUME,
			     DIV_ROUND_CLOSEST(vol, VOL_SCALE), false);
}

static int es9039q2m_switch_get(struct snd_kcontrol *kcontrol,
				struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct es9039q2m_priv *priv = snd_soc_component_get_drvdata(component);

	ucontrol->value.integer.value[0] = priv->cur.val[kcontrol->private_value];
	return 0;
}

static int es9039q2m_switch_put(struct snd_kcontrol *kcontrol,
				struct snd_ctl_elem_value *ucontrol)
{
	return es9039q2m_set(snd_kcontrol_chip(kcontrol), kcontrol->private_value,
			     !!ucontrol->value.integer.value[0], false);
}

static int es9039q2m_enum_get(struct snd_kcontrol *kcontrol,
			      struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct es9039q2m_priv *priv = snd_soc_component_get_drvdata(component);
	struct soc_enum *e = (struct soc_enum *)kcontrol->private_value;

	ucontrol->value.enumerated.item[0] = priv->cur.val[e->reg];
	return 0;
}

static int es9039q2m_enum_put(struct snd_kcontrol *kcontrol,
			      struct snd_ctl_elem_value *ucontrol)
{
	struct soc_enum *e = (struct soc_enum *)kcontrol->private_value;
	unsigned int item = ucontrol->value.enumerated.item[0];

	if (item >= e->items)
		return -EINVAL;

	return es9039q2m_set(snd_kcontrol_chip(kcontrol), e->reg, item, false);
}

/* in register order */
static const char * const filter_text[] = {
	"Minimum Phase", "Linear Phase Fast Apodizing", "Linear Phase Fast",
	"Linear Phase Fast Low Ripple", "Linear Phase Slow",
	"Minimum Phase Fast", "Minimum Phase Slow",
	"Minimum Phase Slow Low Dispersion"
};

static SOC_ENUM_SINGLE_DECL(filter_enum, SET_FILTER, 0, filter_text);

static const char * const phase_text[] = { "Normal", "Inverted" };

static SOC_ENUM_SINGLE_DECL(phase_enum, SET_PHASE, 0, phase_text);

static const char * const channels_text[] = {
	"Stereo", "Left", "Right", "Swapped"
};

static SOC_ENUM_SINGLE_DECL(channels_enum, SET_CHANNELS, 0, channels_text);

static const char * const balance_text[] = {
	"Left 9.0 dB", "Left 8.5 dB", "Left 8.0 dB", "Left 7.5 dB",
	"Left 7.0 dB", "Left 6.5 dB", "Left 6.0 dB", "Left 5.5 dB",
	"Left 5.0 dB", "Left 4.5 dB", "Left 4.0 dB", "Left 3.5 dB",
	"Left 3.0 dB", "Left 2.5 dB", "Left 2.0 dB", "Left 1.5 dB",
	"Left 1.0 dB", "Left 0.5 dB", "Centre", "Right 0.5 dB",
	"Right 1.0 dB", "Right 1.5 dB", "Right 2.0 dB", "Right 2.5 dB",
	"Right 3.0 dB", "Right 3.5 dB", "Right 4.0 dB", "Right 4.5 dB",
	"Right 5.0 dB", "Right 5.5 dB", "Right 6.0 dB", "Right 6.5 dB",
	"Right 7.0 dB", "Right 7.5 dB", "Right 8.0 dB", "Right 8.5 dB",
	"Right 9.0 dB"
};

static SOC_ENUM_SINGLE_DECL(balance_enum, SET_BALANCE, 0, balance_text);

#define ES9039Q2M_SWITCH(xname, xsetting) \
	SOC_SINGLE_BOOL_EXT(xname, xsetting, es9039q2m_switch_get, es9039q2m_switch_put)
#define ES9039Q2M_ENUM(xname, xenum) \
	SOC_ENUM_EXT(xname, xenum, es9039q2m_enum_get, es9039q2m_enum_put)

static const struct snd_kcontrol_new es9039q2m_controls[] = {
	SOC_SINGLE_EXT("Master Out Playback Volume", 0, 0, VOL_MAX * VOL_SCALE, 0,
		       es9039q2m_volume_get, es9039q2m_volume_put),
	ES9039Q2M_SWITCH("Master Out Playback Switch", SET_SWITCH),
	ES9039Q2M_ENUM("Filter", filter_enum),
	ES9039Q2M_SWITCH("Automute Playback Switch", SET_AUTOMUTE),
	ES9039Q2M_ENUM("Phase", phase_enum),
	ES9039Q2M_ENUM("Channels", channels_enum),
	ES9039Q2M_ENUM("Balance", balance_enum),
};

static const struct snd_soc_dapm_widget es9039q2m_widgets[] = {
	SND_SOC_DAPM_OUTPUT("Line Out"),
};

static const struct snd_soc_dapm_route es9039q2m_routes[] = {
	{ "Line Out", NULL, "Playback" },
};

static const struct snd_soc_component_driver es9039q2m_component = {
	.controls		= es9039q2m_controls,
	.num_controls		= ARRAY_SIZE(es9039q2m_controls),
	.dapm_widgets		= es9039q2m_widgets,
	.num_dapm_widgets	= ARRAY_SIZE(es9039q2m_widgets),
	.dapm_routes		= es9039q2m_routes,
	.num_dapm_routes	= ARRAY_SIZE(es9039q2m_routes),
	.idle_bias_on		= 1,
	.use_pmdown_time	= 1,
	.endianness		= 1,
};

static int es9039q2m_set_fmt(struct snd_soc_dai *dai, unsigned int fmt)
{
	if ((fmt & SND_SOC_DAIFMT_FORMAT_MASK) != SND_SOC_DAIFMT_I2S ||
	    (fmt & SND_SOC_DAIFMT_INV_MASK) != SND_SOC_DAIFMT_NB_NF ||
	    (fmt & SND_SOC_DAIFMT_CLOCK_PROVIDER_MASK) != SND_SOC_DAIFMT_CBC_CFC)
		return -EINVAL;

	return 0;
}

static int es9039q2m_hw_params(struct snd_pcm_substream *substream,
			       struct snd_pcm_hw_params *params,
			       struct snd_soc_dai *dai)
{
	return min(es9039q2m_set(dai->component, SET_STREAM_MUTE, 1, true), 0);
}

static int es9039q2m_mute_stream(struct snd_soc_dai *dai, int mute, int direction)
{
	return min(es9039q2m_set(dai->component, SET_STREAM_MUTE, mute, false), 0);
}

static const struct snd_soc_dai_ops es9039q2m_dai_ops = {
	.set_fmt	= es9039q2m_set_fmt,
	.hw_params	= es9039q2m_hw_params,
	.mute_stream	= es9039q2m_mute_stream,
	.no_capture_mute = 1,
};

static struct snd_soc_dai_driver es9039q2m_dai = {
	.name = "es9039q2m-hifi",
	.playback = {
		.stream_name = "Playback",
		.channels_min = 2,
		.channels_max = 2,
		.rates = SNDRV_PCM_RATE_44100 | SNDRV_PCM_RATE_48000 |
			 SNDRV_PCM_RATE_88200 | SNDRV_PCM_RATE_96000 |
			 SNDRV_PCM_RATE_176400 | SNDRV_PCM_RATE_192000 |
			 SNDRV_PCM_RATE_352800 | SNDRV_PCM_RATE_384000,
		.formats = SNDRV_PCM_FMTBIT_S16_LE | SNDRV_PCM_FMTBIT_S24_LE |
			   SNDRV_PCM_FMTBIT_S32_LE,
	},
	.ops = &es9039q2m_dai_ops,
};

static const struct {
	const char *name;
	unsigned int cfg;
} gpio_functions[] = {
	{ "off", 0 }, { "low", 1 }, { "high", 2 },
	{ "lock", 7 }, { "mute", 12 }, { "automute", 13 },
};

static int es9039q2m_parse_dac(struct device *dev, struct es9039q2m_priv *priv,
			       int dac)
{
	struct device_node *np __free(device_node) =
		of_get_child_by_name(dev->of_node, dac ? "dac2" : "dac1");
	u32 sel = CH_STEREO;
	const char *name;
	int i, j;

	of_property_read_u32(np, "ess,channel-select", &sel);
	if (sel > CH_SWAPPED)
		return dev_err_probe(dev, -EINVAL,
				     "dac%d: invalid ess,channel-select %u\n",
				     dac + 1, sel);
	priv->channel_sel[dac] = sel;

	for (i = 0; i < 2; i++) {
		if (of_property_read_string(np, i ? "ess,gpio2-function" :
					    "ess,gpio1-function", &name))
			name = i ? "lock" : "automute";	/* chip default */
		for (j = 0; j < ARRAY_SIZE(gpio_functions); j++)
			if (!strcmp(name, gpio_functions[j].name))
				break;
		if (j == ARRAY_SIZE(gpio_functions))
			return dev_err_probe(dev, -EINVAL,
					     "dac%d: unknown GPIO%d function %s\n",
					     dac + 1, i + 1, name);
		priv->gpio_cfg[dac] |= gpio_functions[j].cfg << (4 * i);
	}

	return 0;
}

static int es9039q2m_i2c_probe(struct i2c_client *i2c)
{
	struct device *dev = &i2c->dev;
	struct es9039q2m_settings new;
	struct es9039q2m_priv *priv;
	int i, ret;
	u32 val;

	priv = devm_kzalloc(dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	i2c_set_clientdata(i2c, priv);
	priv->client[0] = i2c;
	priv->num_dacs = 1;

	/* second DAC */
	if (!of_property_read_u32_index(dev->of_node, "reg", 1, &val)) {
		priv->client[1] = devm_i2c_new_dummy_device(dev, i2c->adapter, val);
		if (IS_ERR(priv->client[1]))
			return PTR_ERR(priv->client[1]);
		priv->num_dacs = 2;
	}

	for (i = 0; i < priv->num_dacs; i++) {
		ret = es9039q2m_parse_dac(dev, priv, i);
		if (ret)
			return ret;

		ret = es9039q2m_transfer(priv->client[i], REG_CHIP_ID, 0, true);
		if (ret < 0)
			return dev_err_probe(dev, ret, "DAC %#x does not answer\n",
					     priv->client[i]->addr);
		if (ret != CHIP_ID_ES9039Q2M)
			return dev_err_probe(dev, -ENODEV, "DAC %#x: wrong chip, ID %#x\n",
					     priv->client[i]->addr, ret);
	}

	priv->cur.val[SET_VOLUME] = VOL_DEFAULT;
	priv->cur.val[SET_SWITCH] = 1;
	priv->cur.val[SET_BALANCE] = BALANCE_CENTRE;
	priv->cur.val[SET_STREAM_MUTE] = 1;
	es9039q2m_calc_regs(priv, &priv->cur);
	new = priv->cur;
	ret = es9039q2m_apply(priv, &new, true);
	if (ret < 0)
		return dev_err_probe(dev, ret, "DAC setup failed\n");

	return devm_snd_soc_register_component(dev, &es9039q2m_component,
					       &es9039q2m_dai, 1);
}

static const struct of_device_id es9039q2m_of_match[] = {
	{ .compatible = "ess,es9039q2m" },
	{ }
};
MODULE_DEVICE_TABLE(of, es9039q2m_of_match);

static struct i2c_driver es9039q2m_i2c_driver = {
	.driver = {
		.name = "es9039q2m",
		.of_match_table = es9039q2m_of_match,
	},
	.probe = es9039q2m_i2c_probe,
};

module_i2c_driver(es9039q2m_i2c_driver);

MODULE_DESCRIPTION("ASoC ESS ES9039Q2M driver");
MODULE_LICENSE("GPL");
