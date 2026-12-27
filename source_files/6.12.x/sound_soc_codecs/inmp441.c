// SPDX-License-Identifier: GPL-2.0-only
/*
 * I2S MEMS microphone driver for InvenSense INMP441
 *
 * - Non configurable.
 * - I2S interface, 64 BCLs per frame, 32 bits per channel, 24 bit data
 *
 * Based on ics43432.c, Copyright (c) 2015 Axis Communications AB
 */

#include <linux/module.h>
#include <linux/platform_device.h>
#include <sound/pcm.h>
#include <sound/soc.h>

#define INMP441_RATES (SNDRV_PCM_RATE_44100 | SNDRV_PCM_RATE_48000 | \
		       SNDRV_PCM_RATE_88200 | SNDRV_PCM_RATE_96000)

/* 24 bit only: same width as the playback */
static const struct snd_soc_dai_driver inmp441_dai = {
	.name = "inmp441-hifi",
	.capture = {
		.stream_name = "Capture",
		.channels_min = 1,
		.channels_max = 2,
		.rates = INMP441_RATES,
		.formats = SNDRV_PCM_FMTBIT_S24_LE,
	},
};

static const struct snd_soc_component_driver inmp441_component_driver = {
	.idle_bias_on		= 1,
	.use_pmdown_time	= 1,
	.endianness		= 1,
};

static int inmp441_probe(struct platform_device *pdev)
{
	struct snd_soc_dai_driver *dai;

	dai = devm_kmemdup(&pdev->dev, &inmp441_dai, sizeof(*dai), GFP_KERNEL);
	if (!dai)
		return -ENOMEM;

	if (device_property_read_bool(&pdev->dev, "tdk,no-88200"))
		dai->capture.rates &= ~SNDRV_PCM_RATE_88200;

	return devm_snd_soc_register_component(&pdev->dev,
					       &inmp441_component_driver,
					       dai, 1);
}

static const struct of_device_id inmp441_ids[] = {
	{ .compatible = "tdk,inmp441", },
	{ }
};
MODULE_DEVICE_TABLE(of, inmp441_ids);

static struct platform_driver inmp441_driver = {
	.driver = {
		.name = "inmp441",
		.of_match_table = inmp441_ids,
	},
	.probe = inmp441_probe,
};

module_platform_driver(inmp441_driver);

MODULE_DESCRIPTION("ASoC INMP441 driver");
MODULE_LICENSE("GPL");
