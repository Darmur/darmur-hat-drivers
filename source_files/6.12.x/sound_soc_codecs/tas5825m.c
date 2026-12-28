// SPDX-License-Identifier: GPL-2.0
//
// Driver for the TAS5825M Audio Amplifier
//
// Author: Andy Liu <andy-liu@ti.com>
// Author: Daniel Beer <daniel.beer@igorinstitute.com>
//
// This is based on a driver originally written by Andy Liu at TI and
// posted here:
//
//    https://e2e.ti.com/support/audio-group/audio/f/audio-forum/722027/linux-tas5825m-linux-drivers
//
// It has been simplified a little and reworked for the 5.x ALSA SoC API.
//
// Adapted from tas5805m.c

#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/unaligned.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>

#include "tas5825m-dsp.h"

/* book, page, register */
#define ADDR(b, p, r)		((b) << 16 | (p) << 8 | (r))

#define REG_PAGE		0x00
#define REG_RESET_CTRL		0x01
#define REG_DEVICE_CTRL_1	0x02
#define REG_DEVICE_CTRL_2	0x03
#define REG_SIG_CH_CTRL		0x28
#define REG_CLOCK_DET_CTRL	0x29
#define REG_DSP_CTRL		0x46
#define REG_AUTO_MUTE		0x50
#define REG_ANA_CTRL		0x53
#define REG_AGAIN		0x54
#define REG_GPIO_INPUT_SEL	0x64
#define REG_CHAN_FAULT		0x70
#define REG_FAULT		0x78
#define REG_BOOK		0x7f

#define DSP_DRC_ENERGY		ADDR(0x8c, 0x06, 0x64)
#define DSP_DRC_ATTACK		ADDR(0x8c, 0x06, 0x68)
#define DSP_DRC_DECAY		ADDR(0x8c, 0x06, 0x6c)
#define DSP_DRC_SLOPE		ADDR(0x8c, 0x06, 0x78)
#define DSP_DRC_THRESHOLD	ADDR(0x8c, 0x07, 0x08)
#define DSP_DEFAULTS_MARK	ADDR(0x8c, 0x09, 0x28)
#define DSP_VOLUME		ADDR(0x8c, 0x0b, 0x0c)
#define DSP_MIXER		ADDR(0x8c, 0x0b, 0x14)

/* 15 left filters, then 15 right */
#define DSP_EQ_BQ(n)		ADDR(0xaa, 1 + ((n) + 2) / 6, \
				     0x08 + 20 * (((n) + 2) % 6))
#define DSP_EQ_RIGHT		15

/* 9.23 format */
#define DSP_GAIN_0DB		0x00800000
#define DSP_DEFAULTS_MARK_VALUE	0x02dead00
#define DSP_GAIN_HALF		0x00400000
#define DSP_SLOPE_LIMIT		0xff8147ae /* 100:1 */
#define DSP_THRESHOLD_1DB	1393318
#define DSP_THRESHOLD_OFFSET	22 /* dB, measured */

#define RESET_ALL		0x11

#define DCTRL1_PBTL		BIT(2)

#define DCTRL2_MODE_HIZ		0x02
#define DCTRL2_MODE_PLAY	0x03
#define DCTRL2_MUTE		BIT(3)

#define CLOCK_DET_BCLK_ONLY	0x18

#define SIG_CH_64FS		0x50
#define SIG_CH_48K		0x09
#define SIG_CH_96K		0x0b
#define SIG_CH_192K		0x0d

/* DSP at 88.2/96 kHz; bit 0: load defaults at DSP start */
#define DSP_CTRL_KEEP_MEMORY	0x10
#define DSP_CTRL_LOAD_DEFAULTS	0x11

#define ANA_CTRL_PWM_IN_PHASE	0x01
#define ANA_CTRL_BW_175KHZ	0x60

#define GPIO1_IS_MUTE		0x02

#define FAULT_CLEAR		0x80
#define GLOBAL_FAULT1_CLOCK	0x04

#define TAS5825M_MAX_AMPS	2
#define TAS5825M_I2C_TRIES	3
#define TAS5825M_BOOT_TRIES	10

/* register, value */
static const u8 tas5825m_boot[][2] = {
	/* TI start-up values, needed above 48 kHz */
	{ REG_PAGE, 0x00 }, { REG_BOOK, 0x00 }, { 0x7d, 0x11 }, { 0x7e, 0xff },
	{ REG_PAGE, 0x01 }, { 0x51, 0x05 },
	{ REG_PAGE, 0x02 }, { 0x1d, 0x00 }, { 0x19, 0x80 },
	{ REG_PAGE, 0x00 },
};

static const u32 tas5825m_volume[] = {
	0x00001B92, /*   0, -61.5dB */ 0x00001D34, /*   1, -61.0dB */
	0x00001EEF, /*   2, -60.5dB */ 0x000020C5, /*   3, -60.0dB */
	0x000022B6, /*   4, -59.5dB */ 0x000024C4, /*   5, -59.0dB */
	0x000026F2, /*   6, -58.5dB */ 0x00002941, /*   7, -58.0dB */
	0x00002BB2, /*   8, -57.5dB */ 0x00002E49, /*   9, -57.0dB */
	0x00003107, /*  10, -56.5dB */ 0x000033EF, /*  11, -56.0dB */
	0x00003703, /*  12, -55.5dB */ 0x00003A45, /*  13, -55.0dB */
	0x00003DB9, /*  14, -54.5dB */ 0x00004161, /*  15, -54.0dB */
	0x00004541, /*  16, -53.5dB */ 0x0000495C, /*  17, -53.0dB */
	0x00004DB5, /*  18, -52.5dB */ 0x0000524F, /*  19, -52.0dB */
	0x00005730, /*  20, -51.5dB */ 0x00005C5A, /*  21, -51.0dB */
	0x000061D3, /*  22, -50.5dB */ 0x0000679F, /*  23, -50.0dB */
	0x00006DC3, /*  24, -49.5dB */ 0x00007444, /*  25, -49.0dB */
	0x00007B28, /*  26, -48.5dB */ 0x00008274, /*  27, -48.0dB */
	0x00008A2E, /*  28, -47.5dB */ 0x0000925F, /*  29, -47.0dB */
	0x00009B0B, /*  30, -46.5dB */ 0x0000A43B, /*  31, -46.0dB */
	0x0000ADF6, /*  32, -45.5dB */ 0x0000B845, /*  33, -45.0dB */
	0x0000C330, /*  34, -44.5dB */ 0x0000CEC1, /*  35, -44.0dB */
	0x0000DB01, /*  36, -43.5dB */ 0x0000E7FB, /*  37, -43.0dB */
	0x0000F5BA, /*  38, -42.5dB */ 0x00010449, /*  39, -42.0dB */
	0x000113B5, /*  40, -41.5dB */ 0x0001240C, /*  41, -41.0dB */
	0x0001355A, /*  42, -40.5dB */ 0x000147AE, /*  43, -40.0dB */
	0x00015B19, /*  44, -39.5dB */ 0x00016FAA, /*  45, -39.0dB */
	0x00018573, /*  46, -38.5dB */ 0x00019C86, /*  47, -38.0dB */
	0x0001B4F8, /*  48, -37.5dB */ 0x0001CEDC, /*  49, -37.0dB */
	0x0001EA49, /*  50, -36.5dB */ 0x00020756, /*  51, -36.0dB */
	0x0002261C, /*  52, -35.5dB */ 0x000246B5, /*  53, -35.0dB */
	0x0002693C, /*  54, -34.5dB */ 0x00028DCF, /*  55, -34.0dB */
	0x0002B48C, /*  56, -33.5dB */ 0x0002DD96, /*  57, -33.0dB */
	0x0003090D, /*  58, -32.5dB */ 0x00033718, /*  59, -32.0dB */
	0x000367DE, /*  60, -31.5dB */ 0x00039B87, /*  61, -31.0dB */
	0x0003D240, /*  62, -30.5dB */ 0x00040C37, /*  63, -30.0dB */
	0x0004499D, /*  64, -29.5dB */ 0x00048AA7, /*  65, -29.0dB */
	0x0004CF8B, /*  66, -28.5dB */ 0x00051884, /*  67, -28.0dB */
	0x000565D1, /*  68, -27.5dB */ 0x0005B7B1, /*  69, -27.0dB */
	0x00060E6C, /*  70, -26.5dB */ 0x00066A4A, /*  71, -26.0dB */
	0x0006CB9A, /*  72, -25.5dB */ 0x000732AE, /*  73, -25.0dB */
	0x00079FDE, /*  74, -24.5dB */ 0x00081385, /*  75, -24.0dB */
	0x00088E08, /*  76, -23.5dB */ 0x00090FCC, /*  77, -23.0dB */
	0x00099941, /*  78, -22.5dB */ 0x000A2ADB, /*  79, -22.0dB */
	0x000AC515, /*  80, -21.5dB */ 0x000B6873, /*  81, -21.0dB */
	0x000C1580, /*  82, -20.5dB */ 0x000CCCCD, /*  83, -20.0dB */
	0x000D8EF6, /*  84, -19.5dB */ 0x000E5CA1, /*  85, -19.0dB */
	0x000F367C, /*  86, -18.5dB */ 0x00101D3F, /*  87, -18.0dB */
	0x001111AF, /*  88, -17.5dB */ 0x0012149A, /*  89, -17.0dB */
	0x001326DD, /*  90, -16.5dB */ 0x00144961, /*  91, -16.0dB */
	0x00157D1B, /*  92, -15.5dB */ 0x0016C311, /*  93, -15.0dB */
	0x00181C57, /*  94, -14.5dB */ 0x00198A13, /*  95, -14.0dB */
	0x001B0D7B, /*  96, -13.5dB */ 0x001CA7D7, /*  97, -13.0dB */
	0x001E5A84, /*  98, -12.5dB */ 0x002026F3, /*  99, -12.0dB */
	0x00220EAA, /* 100, -11.5dB */ 0x00241347, /* 101, -11.0dB */
	0x00263680, /* 102, -10.5dB */ 0x00287A27, /* 103, -10.0dB */
	0x002AE026, /* 104,  -9.5dB */ 0x002D6A86, /* 105,  -9.0dB */
	0x00301B71, /* 106,  -8.5dB */ 0x0032F52D, /* 107,  -8.0dB */
	0x0035FA27, /* 108,  -7.5dB */ 0x00392CEE, /* 109,  -7.0dB */
	0x003C9038, /* 110,  -6.5dB */ 0x004026E7, /* 111,  -6.0dB */
	0x0043F405, /* 112,  -5.5dB */ 0x0047FACD, /* 113,  -5.0dB */
	0x004C3EA8, /* 114,  -4.5dB */ 0x0050C336, /* 115,  -4.0dB */
	0x00558C4B, /* 116,  -3.5dB */ 0x005A9DF8, /* 117,  -3.0dB */
	0x005FFC89, /* 118,  -2.5dB */ 0x0065AC8C, /* 119,  -2.0dB */
	0x006BB2D6, /* 120,  -1.5dB */ 0x00721483, /* 121,  -1.0dB */
	0x0078D6FD, /* 122,  -0.5dB */ 0x00800000, /* 123,   0.0dB */
};

#define TAS5825M_VOLUME_MAX	100
#define TAS5825M_VOLUME_SCALE	10 /* control units per step */
#define TAS5825M_VOLUME_DEFAULT	20 /* -40dB */

/* sent in this order at the start */
enum {
	SET_BASS,
	SET_TREBLE,
	SET_EQ1,
	SET_EQ2,
	SET_EQ3,
	SET_EQ4,
	SET_EQ5,
	SET_EQ6,
	SET_EQ7,
	SET_HPF,
	SET_LIMITER,
	SET_LIMITER_ATTACK,
	SET_LIMITER_LEVEL,
	SET_LIMITER_RELEASE,
	SET_AGAIN,
	SET_AUTO_MUTE,
	SET_MODULATION,
	SET_FSW,
	SET_BALANCE,
	SET_VOL_LEFT,
	SET_VOL_RIGHT,
	SET_SWITCH, /* last: starts the output */
	NUM_SETTINGS
};

#define GAIN_0DB		12

struct tas5825m_settings {
	int val[NUM_SETTINGS];
};

static const struct tas5825m_settings tas5825m_default = {
	.val = {
		[SET_BASS ... SET_EQ7]	= GAIN_0DB,
		[SET_HPF]		= 1,	/* 20Hz */
		[SET_LIMITER_ATTACK]	= 2,	/* 5ms */
		[SET_LIMITER_LEVEL]	= 18,	/* -6dBFS */
		[SET_LIMITER_RELEASE]	= 2,	/* 200ms */
		[SET_AGAIN]		= 16,	/* -8dB */
		[SET_AUTO_MUTE]		= 1,
		[SET_BALANCE]		= GAIN_0DB,
		[SET_VOL_LEFT]		= TAS5825M_VOLUME_DEFAULT,
		[SET_VOL_RIGHT]		= TAS5825M_VOLUME_DEFAULT,
		[SET_SWITCH]		= 1,
	},
};

/* 1 - exp(-1 / (96000 * t)), 1.31 format */
static const u32 limiter_attack[] = {
	0x01538fcc, 0x00aa3916, 0x00443213, 0x00221d95, 0x00110fee, 0x0006d372,
	0x000369c5
};

static const u32 limiter_release[] = {
	0x0006d372, 0x000369c5, 0x0001b4e5, 0x0000aec3, 0x00005762
};

/* ti,channel-select */
enum {
	CH_STEREO,
	CH_LEFT,
	CH_RIGHT,
	CH_MONO,
	CH_SWAPPED,
	NUM_CH
};

/* left to left, right to left, left to right, right to right */
static const u32 tas5825m_mixer[NUM_CH][4] = {
	[CH_STEREO]	= { DSP_GAIN_0DB, 0, 0, DSP_GAIN_0DB },
	[CH_LEFT]	= { DSP_GAIN_0DB, 0, DSP_GAIN_0DB, 0 },
	[CH_RIGHT]	= { 0, DSP_GAIN_0DB, 0, DSP_GAIN_0DB },
	[CH_MONO]	= { DSP_GAIN_HALF, DSP_GAIN_HALF,
			    DSP_GAIN_HALF, DSP_GAIN_HALF },
	[CH_SWAPPED]	= { 0, DSP_GAIN_0DB, DSP_GAIN_0DB, 0 },
};

enum tas5825m_state {
	STOPPED,
	RUNNING,
	FAILED,		/* muted, needs a new start */
};

struct tas5825m_priv {
	struct tas5825m_settings cur;	/* accepted by all amplifiers */
	struct i2c_client *client[TAS5825M_MAX_AMPS];
	u32 channel[TAS5825M_MAX_AMPS];
	int num_amps;
	bool bridged;
	enum tas5825m_state state;
	bool touched;			/* setting reached the chip */
	int rate;			/* index in the DSP tables */
	u8 fs_mode;
	struct gpio_desc *gpio_pdn_n;
	struct gpio_desc *gpio_mute;
};

/* addr: what the write is for, for the log */
static int tas5825m_send(struct tas5825m_priv *tas5825m, int amp, u32 addr,
			 u8 reg, const u8 *data, int len)
{
	struct i2c_client *client = tas5825m->client[amp];
	u8 buf[1 + 4 * DSP_BQ_COEFFS];
	int i, ret;

	buf[0] = reg;
	memcpy(&buf[1], data, len);

	for (i = 0; i < TAS5825M_I2C_TRIES; i++) {
		if (i)
			usleep_range(1000, 2000);
		ret = i2c_master_send(client, buf, len + 1);
		if (ret >= 0)
			ret = ret == len + 1 ? 0 : -EIO;
		/* a stuck bus blocks for 1 s */
		if (!ret || ret == -ETIMEDOUT)
			break;
	}

	if (ret)
		dev_err_ratelimited(&client->dev,
				    "amplifier %#x: write to book %#x page %#x register %#x failed: %pe\n",
				    client->addr, addr >> 16, addr >> 8 & 0xff,
				    addr & 0xff, ERR_PTR(ret));
	else if (i)
		dev_warn_ratelimited(&client->dev,
				     "amplifier %#x: write to book %#x page %#x register %#x needed %d tries\n",
				     client->addr, addr >> 16, addr >> 8 & 0xff,
				     addr & 0xff, i + 1);

	return ret;
}

static int tas5825m_send_byte(struct tas5825m_priv *tas5825m, int amp, u32 addr,
			      u8 reg, u8 val)
{
	return tas5825m_send(tas5825m, amp, addr, reg, &val, 1);
}

static int tas5825m_select(struct tas5825m_priv *tas5825m, int amp, u32 addr)
{
	int ret;

	ret = tas5825m_send_byte(tas5825m, amp, addr, REG_PAGE, 0);
	if (!ret)
		ret = tas5825m_send_byte(tas5825m, amp, addr, REG_BOOK, addr >> 16);
	if (!ret && (addr >> 8 & 0xff))
		ret = tas5825m_send_byte(tas5825m, amp, addr, REG_PAGE, addr >> 8);

	return ret;
}

static int tas5825m_write_reg(struct tas5825m_priv *tas5825m, int amp, u8 reg,
			      u8 val)
{
	int ret = tas5825m_select(tas5825m, amp, reg);

	if (ret)
		return ret;

	tas5825m->touched = true;
	return tas5825m_send_byte(tas5825m, amp, reg, reg, val);
}

static int tas5825m_write_dsp(struct tas5825m_priv *tas5825m, int amp, u32 addr,
			      const u32 *x, int len)
{
	u8 data[4 * DSP_BQ_COEFFS];
	int i, ret;

	for (i = 0; i < len; i++)
		put_unaligned_be32(x[i], &data[4 * i]);

	ret = tas5825m_select(tas5825m, amp, addr);
	if (ret)
		return ret;

	tas5825m->touched = true;
	return tas5825m_send(tas5825m, amp, addr, addr, data, 4 * len);
}

static int tas5825m_write_word(struct tas5825m_priv *tas5825m, int amp, u32 addr,
			       u32 x)
{
	return tas5825m_write_dsp(tas5825m, amp, addr, &x, 1);
}

static int tas5825m_write_eq(struct tas5825m_priv *tas5825m, int amp, int n,
			     const u32 *coeffs)
{
	int ret;

	ret = tas5825m_write_dsp(tas5825m, amp, DSP_EQ_BQ(n), coeffs, DSP_BQ_COEFFS);

	return ret ? ret : tas5825m_write_dsp(tas5825m, amp,
					      DSP_EQ_BQ(DSP_EQ_RIGHT + n),
					      coeffs, DSP_BQ_COEFFS);
}

static u32 tas5825m_gain(int vol, int balance)
{
	int att = TAS5825M_VOLUME_MAX - vol + 2 * max(balance, 0);

	return vol ? tas5825m_volume[ARRAY_SIZE(tas5825m_volume) - 1 - att] : 0;
}

static int tas5825m_write_volume(struct tas5825m_priv *tas5825m, int amp,
				 const struct tas5825m_settings *s)
{
	int balance = s->val[SET_BALANCE] - GAIN_0DB;
	u32 gain[2] = {
		tas5825m_gain(s->val[SET_VOL_LEFT], balance),
		tas5825m_gain(s->val[SET_VOL_RIGHT], -balance)
	};

	if (tas5825m->channel[amp] == CH_LEFT)
		gain[1] = gain[0];
	else if (tas5825m->channel[amp] == CH_RIGHT)
		gain[0] = gain[1];

	return tas5825m_write_dsp(tas5825m, amp, DSP_VOLUME, gain, 2);
}

static int tas5825m_write_setting(struct tas5825m_priv *tas5825m, int amp,
				  const struct tas5825m_settings *s, int set)
{
	static const u32 bypass[DSP_BQ_COEFFS] = { 0x08000000 };
	int rate = tas5825m->rate;
	int val = s->val[set];
	int ret;

	switch (set) {
	case SET_BASS ... SET_EQ7:
		return tas5825m_write_eq(tas5825m, amp, set, dsp_tone[rate][set][val]);
	case SET_HPF:
		return tas5825m_write_eq(tas5825m, amp, DSP_TONE_BANDS,
					 val ? dsp_hpf[rate][val - 1] : bypass);
	case SET_LIMITER:
		return tas5825m_write_word(tas5825m, amp, DSP_DRC_SLOPE,
					   val ? DSP_SLOPE_LIMIT : 0);
	case SET_LIMITER_ATTACK:
		ret = tas5825m_write_word(tas5825m, amp, DSP_DRC_ENERGY,
					  limiter_attack[val]);
		return ret ? ret : tas5825m_write_word(tas5825m, amp, DSP_DRC_ATTACK,
						       limiter_attack[val]);
	case SET_LIMITER_LEVEL:
		return tas5825m_write_word(tas5825m, amp, DSP_DRC_THRESHOLD,
					   (val - 24 - DSP_THRESHOLD_OFFSET) *
					   DSP_THRESHOLD_1DB);
	case SET_LIMITER_RELEASE:
		return tas5825m_write_word(tas5825m, amp, DSP_DRC_DECAY,
					   limiter_release[val]);
	case SET_AGAIN:
		return tas5825m_write_reg(tas5825m, amp, REG_AGAIN, val);
	case SET_AUTO_MUTE:
		return tas5825m_write_reg(tas5825m, amp, REG_AUTO_MUTE, val ? 0x07 : 0x00);
	case SET_BALANCE:
	case SET_VOL_LEFT:
	case SET_VOL_RIGHT:
		return tas5825m_write_volume(tas5825m, amp, s);
	case SET_SWITCH:
		return tas5825m_write_reg(tas5825m, amp, REG_DEVICE_CTRL_2,
					  DCTRL2_MODE_PLAY | (val ? 0 : DCTRL2_MUTE));
	default: /* modulation, frequency: at the next start */
		return 0;
	}
}

/* all or nothing; returns 1 if something changed */
static int tas5825m_apply(struct tas5825m_priv *tas5825m,
			  const struct tas5825m_settings *new)
{
	struct tas5825m_settings *cur = &tas5825m->cur;
	int i, set, ret;

	if (!memcmp(cur, new, sizeof(*cur)))
		return 0;

	if (tas5825m->state == FAILED)
		return -EIO;
	if (tas5825m->state == STOPPED)
		goto store;

	for (i = 0; i < tas5825m->num_amps * NUM_SETTINGS; i++) {
		set = i % NUM_SETTINGS;
		if (new->val[set] == cur->val[set])
			continue;
		tas5825m->touched = false;
		ret = tas5825m_write_setting(tas5825m, i / NUM_SETTINGS, new, set);
		if (ret)
			goto undo;
	}

store:
	*cur = *new;
	return 1;

undo:
	/* the failed setting may be half written */
	if (!tas5825m->touched)
		i--;
	for (; i >= 0; i--) {
		set = i % NUM_SETTINGS;
		if (new->val[set] == cur->val[set])
			continue;
		if (tas5825m_write_setting(tas5825m, i / NUM_SETTINGS, cur, set)) {
			gpiod_set_value_cansleep(tas5825m->gpio_mute, 1);
			tas5825m->state = FAILED;
			dev_err(&tas5825m->client[0]->dev,
				"old settings not restored, muted until the next playback\n");
			break;
		}
	}

	return ret;
}

/* DSP memory is only lost without supply */
static int tas5825m_has_defaults(struct tas5825m_priv *tas5825m, int amp)
{
	struct i2c_client *client = tas5825m->client[amp];
	__be32 mark;
	int i, ret;

	ret = tas5825m_select(tas5825m, amp, DSP_DEFAULTS_MARK);
	if (ret)
		return ret;

	for (i = 0; i < TAS5825M_I2C_TRIES; i++) {
		if (i)
			usleep_range(1000, 2000);
		ret = i2c_smbus_read_i2c_block_data(client, DSP_DEFAULTS_MARK & 0xff,
						    sizeof(mark), (u8 *)&mark);
		if (ret == sizeof(mark))
			return be32_to_cpu(mark) == DSP_DEFAULTS_MARK_VALUE;
		if (ret == -ETIMEDOUT)
			break;
	}

	ret = ret < 0 ? ret : -EIO;
	dev_err(&client->dev, "amplifier %#x: DSP memory not readable: %pe\n",
		client->addr, ERR_PTR(ret));
	return ret;
}

static int tas5825m_reset(struct tas5825m_priv *tas5825m, int amp, u8 dsp_ctrl)
{
	int i, ret;

	ret = tas5825m_write_reg(tas5825m, amp, REG_RESET_CTRL, RESET_ALL);
	if (ret)
		return ret;
	usleep_range(5000, 6000);

	for (i = 0; i < ARRAY_SIZE(tas5825m_boot); i++) {
		ret = tas5825m_send_byte(tas5825m, amp, tas5825m_boot[i][0],
					 tas5825m_boot[i][0], tas5825m_boot[i][1]);
		if (ret)
			return ret;
	}

	return tas5825m_write_reg(tas5825m, amp, REG_DSP_CTRL, dsp_ctrl);
}

/* the left/right clock does not run yet; returns 1 when loaded */
static int tas5825m_load_defaults(struct tas5825m_priv *tas5825m, int amp)
{
	int i, ret;

	ret = tas5825m_reset(tas5825m, amp, DSP_CTRL_LOAD_DEFAULTS);
	if (!ret)
		ret = tas5825m_write_reg(tas5825m, amp, REG_CLOCK_DET_CTRL,
					 CLOCK_DET_BCLK_ONLY);
	if (!ret)
		ret = tas5825m_write_reg(tas5825m, amp, REG_SIG_CH_CTRL,
					 SIG_CH_64FS | tas5825m->fs_mode);
	if (!ret)
		ret = tas5825m_write_reg(tas5825m, amp, REG_DEVICE_CTRL_2,
					 DCTRL2_MODE_HIZ);

	for (i = 0; !ret && i < TAS5825M_BOOT_TRIES; i++) {
		usleep_range(5000, 6000);
		ret = tas5825m_has_defaults(tas5825m, amp);
	}

	return ret;
}

static int tas5825m_start(struct tas5825m_priv *tas5825m)
{
	static const u8 fsw[] = { 0x00, 0x20, 0x30, 0x40 };
	const struct tas5825m_settings *cur = &tas5825m->cur;
	int freq = cur->val[SET_FSW];
	int amp, i, ret;

	gpiod_set_value_cansleep(tas5825m->gpio_mute, 1);

	for (amp = 0; amp < tas5825m->num_amps; amp++) {
		ret = tas5825m_has_defaults(tas5825m, amp);
		if (!ret)
			ret = tas5825m_load_defaults(tas5825m, amp);
		if (ret < 0)
			return ret;
		if (!ret) {
			/* the left/right clock will load them */
			dev_err(&tas5825m->client[amp]->dev,
				"amplifier %#x: DSP did not start, muted until the next playback\n",
				tas5825m->client[amp]->addr);
			tas5825m->state = FAILED;
			return 0;
		}
	}

	for (amp = 0; amp < tas5825m->num_amps; amp++) {
		const u8 regs[][2] = {
			{ REG_GPIO_INPUT_SEL, GPIO1_IS_MUTE },
			{ REG_DEVICE_CTRL_1, fsw[freq] | cur->val[SET_MODULATION] |
					     (tas5825m->bridged ? DCTRL1_PBTL : 0) },
			{ REG_ANA_CTRL, ANA_CTRL_PWM_IN_PHASE |
					(freq == ARRAY_SIZE(fsw) - 1 ?
					 ANA_CTRL_BW_175KHZ : 0) },
			{ REG_FAULT, FAULT_CLEAR },
		};

		ret = tas5825m_reset(tas5825m, amp, DSP_CTRL_KEEP_MEMORY);
		if (ret)
			return ret;

		for (i = 0; i < ARRAY_SIZE(regs); i++) {
			ret = tas5825m_write_reg(tas5825m, amp, regs[i][0], regs[i][1]);
			if (ret)
				return ret;
		}

		ret = tas5825m_write_dsp(tas5825m, amp, DSP_MIXER,
					 tas5825m_mixer[tas5825m->channel[amp]], 4);
		if (ret)
			return ret;

		for (i = 0; i < NUM_SETTINGS; i++) {
			ret = tas5825m_write_setting(tas5825m, amp, cur, i);
			if (ret)
				return ret;
		}
	}

	tas5825m->state = RUNNING;

	return 0;
}

static int tas5825m_log_faults(struct tas5825m_priv *tas5825m, int amp)
{
	struct i2c_client *client = tas5825m->client[amp];
	u8 fault[3];
	int ret;

	ret = i2c_smbus_read_i2c_block_data(client, REG_CHAN_FAULT, sizeof(fault), fault);
	if (ret != sizeof(fault)) {
		ret = ret < 0 ? ret : -EIO;
		dev_err(&client->dev, "amplifier %#x: read of register %#x failed: %pe\n",
			client->addr, REG_CHAN_FAULT, ERR_PTR(ret));
		return ret;
	}

	if (fault[0] || fault[1] & ~GLOBAL_FAULT1_CLOCK || fault[2])
		dev_warn(&client->dev, "amplifier %#x: faults %3ph\n",
			 client->addr, fault);

	return 0;
}

static void tas5825m_stop(struct tas5825m_priv *tas5825m)
{
	int amp, ret;

	gpiod_set_value_cansleep(tas5825m->gpio_mute, 1);

	for (amp = 0; amp < tas5825m->num_amps; amp++) {
		ret = tas5825m_write_reg(tas5825m, amp, REG_DEVICE_CTRL_2,
					 DCTRL2_MODE_HIZ);
		if (!ret && tas5825m->state == RUNNING)
			ret = tas5825m_log_faults(tas5825m, amp);
		if (ret)
			break;
	}

	tas5825m->state = STOPPED;
}

static int tas5825m_hw_params(struct snd_pcm_substream *substream,
			      struct snd_pcm_hw_params *params,
			      struct snd_soc_dai *dai)
{
	struct snd_soc_component *component = dai->component;
	struct tas5825m_priv *tas5825m = snd_soc_component_get_drvdata(component);

	mutex_lock(&component->io_mutex);
	gpiod_set_value_cansleep(tas5825m->gpio_mute, 1);
	tas5825m->state = STOPPED;
	tas5825m->rate = params_rate(params) % 44100 ? 1 : 0;
	tas5825m->fs_mode = params_rate(params) <= 48000 ? SIG_CH_48K :
			    params_rate(params) <= 96000 ? SIG_CH_96K : SIG_CH_192K;
	mutex_unlock(&component->io_mutex);

	return 0;
}

static int tas5825m_prepare(struct snd_pcm_substream *substream,
			    struct snd_soc_dai *dai)
{
	struct snd_soc_component *component = dai->component;
	struct tas5825m_priv *tas5825m = snd_soc_component_get_drvdata(component);
	int ret = 0;

	mutex_lock(&component->io_mutex);
	if (tas5825m->state != RUNNING)
		ret = tas5825m_start(tas5825m);
	mutex_unlock(&component->io_mutex);

	return ret;
}

static int tas5825m_hw_free(struct snd_pcm_substream *substream,
			    struct snd_soc_dai *dai)
{
	struct snd_soc_component *component = dai->component;
	struct tas5825m_priv *tas5825m = snd_soc_component_get_drvdata(component);

	mutex_lock(&component->io_mutex);
	tas5825m_stop(tas5825m);
	mutex_unlock(&component->io_mutex);

	return 0;
}

static int tas5825m_mute_stream(struct snd_soc_dai *dai, int mute, int direction)
{
	struct snd_soc_component *component = dai->component;
	struct tas5825m_priv *tas5825m = snd_soc_component_get_drvdata(component);

	mutex_lock(&component->io_mutex);
	gpiod_set_value_cansleep(tas5825m->gpio_mute, mute || tas5825m->state != RUNNING);
	mutex_unlock(&component->io_mutex);

	return 0;
}

static const struct snd_soc_dai_ops tas5825m_dai_ops = {
	.hw_params		= tas5825m_hw_params,
	.prepare		= tas5825m_prepare,
	.hw_free		= tas5825m_hw_free,
	.mute_stream		= tas5825m_mute_stream,
	.no_capture_mute	= 1,
};

static int tas5825m_vol_info(struct snd_kcontrol *kcontrol,
			     struct snd_ctl_elem_info *uinfo)
{
	uinfo->type = SNDRV_CTL_ELEM_TYPE_INTEGER;
	uinfo->count = 2;
	uinfo->value.integer.max = TAS5825M_VOLUME_MAX * TAS5825M_VOLUME_SCALE;

	return 0;
}

static int tas5825m_vol_get(struct snd_kcontrol *kcontrol,
			    struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct tas5825m_priv *tas5825m = snd_soc_component_get_drvdata(component);
	int i;

	mutex_lock(&component->io_mutex);
	for (i = 0; i < 2; i++)
		ucontrol->value.integer.value[i] =
			tas5825m->cur.val[SET_VOL_LEFT + i] * TAS5825M_VOLUME_SCALE;
	mutex_unlock(&component->io_mutex);

	return 0;
}

static int tas5825m_vol_put(struct snd_kcontrol *kcontrol,
			    struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct tas5825m_priv *tas5825m = snd_soc_component_get_drvdata(component);
	long *vol = ucontrol->value.integer.value;
	struct tas5825m_settings new;
	int i, ret;

	for (i = 0; i < 2; i++)
		if (vol[i] < 0 || vol[i] > TAS5825M_VOLUME_MAX * TAS5825M_VOLUME_SCALE)
			return -EINVAL;

	mutex_lock(&component->io_mutex);
	new = tas5825m->cur;
	for (i = 0; i < 2; i++)
		new.val[SET_VOL_LEFT + i] = DIV_ROUND_CLOSEST(vol[i], TAS5825M_VOLUME_SCALE);
	ret = tas5825m_apply(tas5825m, &new);
	mutex_unlock(&component->io_mutex);

	return ret;
}

static int tas5825m_set(struct snd_soc_component *component, int set, int val)
{
	struct tas5825m_priv *tas5825m = snd_soc_component_get_drvdata(component);
	struct tas5825m_settings new;
	int ret;

	mutex_lock(&component->io_mutex);
	new = tas5825m->cur;
	new.val[set] = val;
	ret = tas5825m_apply(tas5825m, &new);
	mutex_unlock(&component->io_mutex);

	return ret;
}

static int tas5825m_switch_get(struct snd_kcontrol *kcontrol,
			       struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct tas5825m_priv *tas5825m = snd_soc_component_get_drvdata(component);

	ucontrol->value.integer.value[0] = tas5825m->cur.val[SET_SWITCH];
	return 0;
}

static int tas5825m_switch_put(struct snd_kcontrol *kcontrol,
			       struct snd_ctl_elem_value *ucontrol)
{
	return tas5825m_set(snd_kcontrol_chip(kcontrol), SET_SWITCH,
			    !!ucontrol->value.integer.value[0]);
}

static int tas5825m_setting_get(struct snd_kcontrol *kcontrol,
				struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct tas5825m_priv *tas5825m = snd_soc_component_get_drvdata(component);
	struct soc_enum *e = (struct soc_enum *)kcontrol->private_value;

	ucontrol->value.enumerated.item[0] = tas5825m->cur.val[e->reg];
	return 0;
}

static int tas5825m_setting_put(struct snd_kcontrol *kcontrol,
				struct snd_ctl_elem_value *ucontrol)
{
	struct soc_enum *e = (struct soc_enum *)kcontrol->private_value;
	unsigned int val = ucontrol->value.enumerated.item[0];

	if (val >= e->items)
		return -EINVAL;

	return tas5825m_set(snd_kcontrol_chip(kcontrol), e->reg, val);
}

static const char * const gain_text[] = {
	"-12 dB", "-11 dB", "-10 dB", "-9 dB", "-8 dB", "-7 dB", "-6 dB",
	"-5 dB", "-4 dB", "-3 dB", "-2 dB", "-1 dB", "0 dB", "+1 dB", "+2 dB",
	"+3 dB", "+4 dB", "+5 dB", "+6 dB", "+7 dB", "+8 dB", "+9 dB",
	"+10 dB", "+11 dB", "+12 dB"
};
static SOC_ENUM_SINGLE_DECL(bass_enum, SET_BASS, 0, gain_text);
static SOC_ENUM_SINGLE_DECL(treble_enum, SET_TREBLE, 0, gain_text);
static SOC_ENUM_SINGLE_DECL(eq1_enum, SET_EQ1, 0, gain_text);
static SOC_ENUM_SINGLE_DECL(eq2_enum, SET_EQ2, 0, gain_text);
static SOC_ENUM_SINGLE_DECL(eq3_enum, SET_EQ3, 0, gain_text);
static SOC_ENUM_SINGLE_DECL(eq4_enum, SET_EQ4, 0, gain_text);
static SOC_ENUM_SINGLE_DECL(eq5_enum, SET_EQ5, 0, gain_text);
static SOC_ENUM_SINGLE_DECL(eq6_enum, SET_EQ6, 0, gain_text);
static SOC_ENUM_SINGLE_DECL(eq7_enum, SET_EQ7, 0, gain_text);

static const char * const balance_text[] = {
	"Left 12 dB", "Left 11 dB", "Left 10 dB", "Left 9 dB", "Left 8 dB",
	"Left 7 dB", "Left 6 dB", "Left 5 dB", "Left 4 dB", "Left 3 dB",
	"Left 2 dB", "Left 1 dB", "Centre", "Right 1 dB", "Right 2 dB",
	"Right 3 dB", "Right 4 dB", "Right 5 dB", "Right 6 dB", "Right 7 dB",
	"Right 8 dB", "Right 9 dB", "Right 10 dB", "Right 11 dB", "Right 12 dB"
};
static SOC_ENUM_SINGLE_DECL(balance_enum, SET_BALANCE, 0, balance_text);

static const char * const hpf_text[] = {
	"Off", "20 Hz", "30 Hz", "40 Hz", "50 Hz", "60 Hz", "80 Hz"
};
static SOC_ENUM_SINGLE_DECL(hpf_enum, SET_HPF, 0, hpf_text);

static const char * const off_on_text[] = { "Off", "On" };
static SOC_ENUM_SINGLE_DECL(limiter_enum, SET_LIMITER, 0, off_on_text);
static SOC_ENUM_SINGLE_DECL(auto_mute_enum, SET_AUTO_MUTE, 0, off_on_text);

static const char * const limiter_attack_text[] = {
	"1 ms", "2 ms", "5 ms", "10 ms", "20 ms", "50 ms", "100 ms"
};
static SOC_ENUM_SINGLE_DECL(limiter_attack_enum, SET_LIMITER_ATTACK, 0,
			    limiter_attack_text);

static const char * const limiter_level_text[] = {
	"-24 dBFS", "-23 dBFS", "-22 dBFS", "-21 dBFS", "-20 dBFS", "-19 dBFS",
	"-18 dBFS", "-17 dBFS", "-16 dBFS", "-15 dBFS", "-14 dBFS", "-13 dBFS",
	"-12 dBFS", "-11 dBFS", "-10 dBFS", "-9 dBFS", "-8 dBFS", "-7 dBFS",
	"-6 dBFS", "-5 dBFS", "-4 dBFS", "-3 dBFS", "-2 dBFS", "-1 dBFS",
	"0 dBFS"
};
static SOC_ENUM_SINGLE_DECL(limiter_level_enum, SET_LIMITER_LEVEL, 0,
			    limiter_level_text);

static const char * const limiter_release_text[] = {
	"50 ms", "100 ms", "200 ms", "500 ms", "1000 ms"
};
static SOC_ENUM_SINGLE_DECL(limiter_release_enum, SET_LIMITER_RELEASE, 0,
			    limiter_release_text);

static const char * const again_text[] = {
	"0 dB", "-0.5 dB", "-1 dB", "-1.5 dB", "-2 dB", "-2.5 dB", "-3 dB",
	"-3.5 dB", "-4 dB", "-4.5 dB", "-5 dB", "-5.5 dB", "-6 dB", "-6.5 dB",
	"-7 dB", "-7.5 dB", "-8 dB", "-8.5 dB", "-9 dB", "-9.5 dB", "-10 dB",
	"-10.5 dB", "-11 dB", "-11.5 dB", "-12 dB", "-12.5 dB", "-13 dB",
	"-13.5 dB", "-14 dB", "-14.5 dB", "-15 dB", "-15.5 dB"
};
static SOC_ENUM_SINGLE_DECL(again_enum, SET_AGAIN, 0, again_text);

static const char * const modulation_text[] = { "BD", "1SPW" };
static SOC_ENUM_SINGLE_DECL(modulation_enum, SET_MODULATION, 0, modulation_text);

static const char * const fsw_text[] = {
	"384 kHz", "480 kHz", "576 kHz", "768 kHz"
};
static SOC_ENUM_SINGLE_DECL(fsw_enum, SET_FSW, 0, fsw_text);

#define TAS5825M_ENUM(xname, xenum) \
	SOC_ENUM_EXT(xname, xenum, tas5825m_setting_get, tas5825m_setting_put)

static const struct snd_kcontrol_new tas5825m_snd_controls[] = {
	{
		.iface	= SNDRV_CTL_ELEM_IFACE_MIXER,
		.name	= "Master Out Playback Volume",
		.info	= tas5825m_vol_info,
		.get	= tas5825m_vol_get,
		.put	= tas5825m_vol_put,
	},
	SOC_SINGLE_BOOL_EXT("Master Out Playback Switch", 0,
			    tas5825m_switch_get, tas5825m_switch_put),
	TAS5825M_ENUM("Bass", bass_enum),
	TAS5825M_ENUM("Treble", treble_enum),
	TAS5825M_ENUM("Balance", balance_enum),
	TAS5825M_ENUM("EQ1 63 Hz", eq1_enum),
	TAS5825M_ENUM("EQ2 160 Hz", eq2_enum),
	TAS5825M_ENUM("EQ3 400 Hz", eq3_enum),
	TAS5825M_ENUM("EQ4 1 kHz", eq4_enum),
	TAS5825M_ENUM("EQ5 2.5 kHz", eq5_enum),
	TAS5825M_ENUM("EQ6 6.3 kHz", eq6_enum),
	TAS5825M_ENUM("EQ7 16 kHz", eq7_enum),
	TAS5825M_ENUM("High-Pass Filter", hpf_enum),
	TAS5825M_ENUM("Limiter", limiter_enum),
	TAS5825M_ENUM("Limiter Attack Time", limiter_attack_enum),
	TAS5825M_ENUM("Limiter Level", limiter_level_enum),
	TAS5825M_ENUM("Limiter Release Time", limiter_release_enum),
	TAS5825M_ENUM("Output Analog Gain", again_enum),
	TAS5825M_ENUM("Output Auto Mute", auto_mute_enum),
	TAS5825M_ENUM("Output Modulation", modulation_enum),
	TAS5825M_ENUM("Output Switching Freq", fsw_enum),
};

static const struct snd_soc_dapm_widget tas5825m_dapm_widgets[] = {
	SND_SOC_DAPM_DAC("DAC", "Playback", SND_SOC_NOPM, 0, 0),
	SND_SOC_DAPM_OUTPUT("OUT"),
};

static const struct snd_soc_dapm_route tas5825m_dapm_routes[] = {
	{ "OUT", NULL, "DAC" },
};

static const struct snd_soc_component_driver tas5825m_component = {
	.controls		= tas5825m_snd_controls,
	.num_controls		= ARRAY_SIZE(tas5825m_snd_controls),
	.dapm_widgets		= tas5825m_dapm_widgets,
	.num_dapm_widgets	= ARRAY_SIZE(tas5825m_dapm_widgets),
	.dapm_routes		= tas5825m_dapm_routes,
	.num_dapm_routes	= ARRAY_SIZE(tas5825m_dapm_routes),
	.endianness		= 1,
};

static struct snd_soc_dai_driver tas5825m_dai = {
	.name		= "tas5825m-amplifier",
	.playback	= {
		.stream_name	= "Playback",
		.channels_min	= 2,
		.channels_max	= 2,
		.rates		= SNDRV_PCM_RATE_44100 | SNDRV_PCM_RATE_48000 |
				  SNDRV_PCM_RATE_88200 | SNDRV_PCM_RATE_96000 |
				  SNDRV_PCM_RATE_176400 | SNDRV_PCM_RATE_192000,
		.formats	= SNDRV_PCM_FMTBIT_S16_LE | SNDRV_PCM_FMTBIT_S24_LE |
				  SNDRV_PCM_FMTBIT_S32_LE,
	},
	.ops		= &tas5825m_dai_ops,
};

static void tas5825m_power_off(void *data)
{
	struct tas5825m_priv *tas5825m = data;

	gpiod_set_value_cansleep(tas5825m->gpio_pdn_n, 0);
}

static int tas5825m_i2c_probe(struct i2c_client *i2c)
{
	struct device *dev = &i2c->dev;
	struct tas5825m_priv *tas5825m;
	u32 val;
	int i, ret;

	tas5825m = devm_kzalloc(dev, sizeof(*tas5825m), GFP_KERNEL);
	if (!tas5825m)
		return -ENOMEM;

	i2c_set_clientdata(i2c, tas5825m);
	tas5825m->cur = tas5825m_default;
	tas5825m->bridged = device_property_read_bool(dev, "ti,bridged");
	tas5825m->client[0] = i2c;
	tas5825m->num_amps = 1;

	/* second amplifier */
	if (!of_property_read_u32_index(dev->of_node, "reg", 1, &val)) {
		tas5825m->client[1] = devm_i2c_new_dummy_device(dev, i2c->adapter, val);
		if (IS_ERR(tas5825m->client[1]))
			return PTR_ERR(tas5825m->client[1]);
		tas5825m->num_amps = 2;
	}

	for (i = 0; i < tas5825m->num_amps; i++) {
		if (of_property_read_u32_index(dev->of_node, "ti,channel-select", i, &val))
			val = CH_STEREO;
		/* bridged outputs play one channel */
		if (val >= NUM_CH ||
		    (tas5825m->bridged && (val == CH_STEREO || val == CH_SWAPPED)))
			return dev_err_probe(dev, -EINVAL,
					     "invalid ti,channel-select %u%s\n", val,
					     tas5825m->bridged ? " with ti,bridged" : "");
		tas5825m->channel[i] = val;
	}

	tas5825m->gpio_mute = devm_gpiod_get(dev, "mute", GPIOD_OUT_HIGH);
	if (IS_ERR(tas5825m->gpio_mute))
		return dev_err_probe(dev, PTR_ERR(tas5825m->gpio_mute), "no mute GPIO\n");

	tas5825m->gpio_pdn_n = devm_gpiod_get(dev, "pdn", GPIOD_OUT_LOW);
	if (IS_ERR(tas5825m->gpio_pdn_n))
		return dev_err_probe(dev, PTR_ERR(tas5825m->gpio_pdn_n), "no PDN GPIO\n");

	/* PDN# low for 100ms, or the I2C address is wrong */
	msleep(100);
	ret = devm_add_action_or_reset(dev, tas5825m_power_off, tas5825m);
	if (ret)
		return ret;
	gpiod_set_value_cansleep(tas5825m->gpio_pdn_n, 1);
	usleep_range(10000, 15000);

	for (i = 0; i < tas5825m->num_amps; i++) {
		ret = tas5825m_select(tas5825m, i, 0);
		if (ret)
			return dev_err_probe(dev, ret, "amplifier does not answer\n");
	}

	return devm_snd_soc_register_component(dev, &tas5825m_component,
					       &tas5825m_dai, 1);
}

static const struct i2c_device_id tas5825m_i2c_id[] = {
	{ "tas5825m" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, tas5825m_i2c_id);

static const struct of_device_id tas5825m_of_match[] = {
	{ .compatible = "ti,tas5825m", },
	{ }
};
MODULE_DEVICE_TABLE(of, tas5825m_of_match);

static struct i2c_driver tas5825m_i2c_driver = {
	.probe		= tas5825m_i2c_probe,
	.id_table	= tas5825m_i2c_id,
	.driver		= {
		.name		= "tas5825m",
		.of_match_table = tas5825m_of_match,
	},
};

module_i2c_driver(tas5825m_i2c_driver);

MODULE_AUTHOR("Andy Liu <andy-liu@ti.com>");
MODULE_AUTHOR("Daniel Beer <daniel.beer@igorinstitute.com>");
MODULE_DESCRIPTION("TAS5825M Audio Amplifier Driver");
MODULE_LICENSE("GPL v2");
