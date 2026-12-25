// SPDX-License-Identifier: GPL-2.0-only
/*
 * SKJAR sound card: TLV320DAC3100 (playback) and ICS-43434 (capture) on
 * one I2S link of the Raspberry Pi CM0.
 *
 * The codec drives BCLK and LRCLK from a 12 MHz MCLK; the Pi and the
 * microphone only receive them. The stock simple-audio-card cannot do
 * this board, for two reasons (rpi-6.12.y, rpi-6.18.y):
 *
 *  - it allows one codec per link (so does audio-graph-card, and the
 *    Pi kernel has no audio-graph-card2), so the DAC and the microphone
 *    cannot share the I2S of the Pi;
 *  - the DAC has no capture stream, so on a capture-only stream ASoC
 *    never calls its hw_params (no PLL setup) and DAPM never powers its
 *    clock tree: the codec puts no BCLK on the bus and the microphone
 *    stays silent.
 *
 * This card puts both codecs on one link and, while capturing:
 *  - calls the DAC's hw_params itself when the DAC is not playing;
 *  - adds the DAPM route "Mic Capture" <- "Activate I2S clocks" (the
 *    DAC's "keep BCLK/WCLK running" supply), plus a microphone widget
 *    so that the capture path counts as connected.
 *
 * The microphone needs 64 BCLK per frame and the Pi's I2S uses the same
 * sample width in both directions, so the link only offers S32_LE, two
 * channels and rates up to 48 kHz. ALSA's plug / dmix / dsnoop convert
 * for applications (software/os/asound.conf). The microphone is on the
 * left slot (its SELECT pin is tied low).
 *
 * The headphone detect GPIO enables the "Headphones" pin while a plug
 * is in and turns the "Internal Speaker" pin off for that time.
 *
 * The speaker hangs on the DAC's left output only, so without a plug the
 * left DAC gets (L + R) / 2 ("DAC Left Input" = "Mono"), and with a plug
 * the left channel, for stereo. This is set when the plug changes and at
 * the start of every playback, because alsactl may have restored an
 * older value in between. "Off" is left alone.
 */

#include <linux/bits.h>
#include <linux/gpio/consumer.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <sound/core.h>
#include <sound/jack.h>
#include <sound/pcm.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>
#include <sound/soc-dapm.h>

#define SKJAR_MCLK_HZ_DEFAULT	12000000

/* TLV320DAC3100, page 0, register 63 (AIC31XX_DACSETUP): what the left DAC
 * plays, the "DAC Left Input" control */
#define SKJAR_DACSETUP		63
#define SKJAR_LDAC_MASK		GENMASK(5, 4)
#define SKJAR_LDAC_OFF		(0 << 4)
#define SKJAR_LDAC_LEFT		(1 << 4)
#define SKJAR_LDAC_MONO		(3 << 4)

struct skjar_priv {
	struct snd_soc_card card;
	struct snd_soc_dai_link link;
	struct snd_soc_dai_link_component cpu;
	struct snd_soc_dai_link_component platform;
	struct snd_soc_dai_link_component codecs[2];
	struct snd_soc_codec_conf codec_conf;
	struct snd_soc_jack hp_jack;
	struct snd_soc_jack_pin hp_pin;
	struct snd_soc_jack_gpio hp_gpio;
	struct notifier_block hp_nb;
	struct snd_soc_component *dac;	/* NULL without headphone detection */
	struct device_node *nodes[3];
	u32 mclk_hz;
};

/* Order of the codecs in the link */
#define SKJAR_DAC	0
#define SKJAR_MIC	1

static const unsigned int skjar_rates[] = {
	8000, 11025, 16000, 22050, 32000, 44100, 48000,
};

static const struct snd_pcm_hw_constraint_list skjar_rate_list = {
	.count = ARRAY_SIZE(skjar_rates),
	.list = skjar_rates,
};

static int skjar_startup(struct snd_pcm_substream *substream)
{
	struct snd_pcm_runtime *runtime = substream->runtime;
	int ret;

	/* 32-bit slots: 64 BCLK per frame, which the microphone needs */
	ret = snd_pcm_hw_constraint_mask64(runtime, SNDRV_PCM_HW_PARAM_FORMAT,
					   SNDRV_PCM_FMTBIT_S32_LE);
	if (ret < 0)
		return ret;

	ret = snd_pcm_hw_constraint_single(runtime, SNDRV_PCM_HW_PARAM_CHANNELS, 2);
	if (ret < 0)
		return ret;

	/* Rates the DAC makes from 12 MHz and the microphone accepts */
	return snd_pcm_hw_constraint_list(runtime, 0, SNDRV_PCM_HW_PARAM_RATE,
					  &skjar_rate_list);
}

/*
 * Stereo for the headphones, both channels mixed for the speaker.
 *
 * Writes the register instead of the control: the control's put() takes
 * the card's PCM mutex, which hw_params already holds. All the inputs of
 * the "DAC Left Input" mux come from "AIF IN", so DAPM powers the same
 * widgets either way; only "Off" differs, and that is not touched.
 */
static void skjar_set_left_dac(struct skjar_priv *priv, bool headphones)
{
	unsigned int val;

	if (!priv->dac)
		return;

	val = snd_soc_component_read(priv->dac, SKJAR_DACSETUP);
	if ((val & SKJAR_LDAC_MASK) == SKJAR_LDAC_OFF)
		return;

	snd_soc_component_update_bits(priv->dac, SKJAR_DACSETUP, SKJAR_LDAC_MASK,
				      headphones ? SKJAR_LDAC_LEFT : SKJAR_LDAC_MONO);
}

static int skjar_hw_params(struct snd_pcm_substream *substream,
			   struct snd_pcm_hw_params *params)
{
	struct snd_soc_pcm_runtime *rtd = snd_soc_substream_to_rtd(substream);
	struct snd_soc_dai *dac = snd_soc_rtd_to_codec(rtd, SKJAR_DAC);
	struct skjar_priv *priv = snd_soc_card_get_drvdata(rtd->card);

	if (substream->stream != SNDRV_PCM_STREAM_CAPTURE) {
		skjar_set_left_dac(priv, priv->hp_jack.status & SND_JACK_HEADPHONE);
		return 0;
	}

	/* While the DAC plays, its clocks already run at this rate and width
	 * (the Pi's I2S keeps both directions symmetric). */
	if (snd_soc_dai_stream_active(dac, SNDRV_PCM_STREAM_PLAYBACK))
		return 0;

	/* ASoC skips the DAC on capture: set its PLL and BCLK divider here.
	 * The DAC's hw_params only reads the rate and the width. */
	if (!dac->driver->ops || !dac->driver->ops->hw_params)
		return -EINVAL;

	return dac->driver->ops->hw_params(substream, params, dac);
}

static const struct snd_soc_ops skjar_ops = {
	.startup = skjar_startup,
	.hw_params = skjar_hw_params,
};

static int skjar_hp_event(struct notifier_block *nb, unsigned long status,
			  void *data)
{
	struct skjar_priv *priv = container_of(nb, struct skjar_priv, hp_nb);
	struct snd_soc_dapm_context *dapm = &priv->card.dapm;

	/* snd_soc_jack_report() syncs DAPM right after the notifiers */
	if (status & SND_JACK_HEADPHONE)
		snd_soc_dapm_disable_pin(dapm, "Internal Speaker");
	else
		snd_soc_dapm_enable_pin(dapm, "Internal Speaker");

	skjar_set_left_dac(priv, status & SND_JACK_HEADPHONE);

	return NOTIFY_OK;
}

static int skjar_init(struct snd_soc_pcm_runtime *rtd)
{
	struct snd_soc_card *card = rtd->card;
	struct skjar_priv *priv = snd_soc_card_get_drvdata(card);
	struct snd_soc_dai *dac = snd_soc_rtd_to_codec(rtd, SKJAR_DAC);
	struct gpio_desc *desc;
	int ret;

	/* MCLK (clk_id 0) from the oscillator is the DAC's PLL input */
	ret = snd_soc_dai_set_sysclk(dac, 0, priv->mclk_hz, SND_SOC_CLOCK_IN);
	if (ret && ret != -ENOTSUPP)
		return ret;

	desc = devm_gpiod_get_optional(card->dev, "hp-det", GPIOD_IN);
	if (IS_ERR(desc))
		return PTR_ERR(desc);
	if (!desc)
		return 0;

	gpiod_set_consumer_name(desc, "Headphone detection");

	priv->hp_pin.pin = "Headphones";
	priv->hp_pin.mask = SND_JACK_HEADPHONE;

	priv->hp_gpio.name = "Headphone detection";
	priv->hp_gpio.report = SND_JACK_HEADPHONE;
	priv->hp_gpio.desc = desc;
	priv->hp_gpio.debounce_time = 150;

	ret = snd_soc_card_jack_new_pins(card, "Headphones", SND_JACK_HEADPHONE,
					 &priv->hp_jack, &priv->hp_pin, 1);
	if (ret)
		return ret;

	priv->dac = dac->component;
	priv->hp_nb.notifier_call = skjar_hp_event;
	snd_soc_jack_notifier_register(&priv->hp_jack, &priv->hp_nb);

	return snd_soc_jack_add_gpios(&priv->hp_jack, 1, &priv->hp_gpio);
}

static const struct snd_soc_dapm_widget skjar_widgets[] = {
	SND_SOC_DAPM_HP("Headphones", NULL),
	SND_SOC_DAPM_SPK("Internal Speaker", NULL),
	SND_SOC_DAPM_MIC("Internal Mic", NULL),
};

static const struct snd_soc_dapm_route skjar_routes[] = {
	{ "Headphones", NULL, "HPL" },
	{ "Headphones", NULL, "HPR" },
	{ "Internal Speaker", NULL, "SPK" },

	/* The microphone's capture stream (codec prefix "Mic") */
	{ "Mic Capture", NULL, "Internal Mic" },
	/* Keep the DAC's BCLK/WCLK running while capturing */
	{ "Mic Capture", NULL, "Activate I2S clocks" },
};

static void skjar_put_nodes(void *data)
{
	struct skjar_priv *priv = data;
	int i;

	for (i = 0; i < ARRAY_SIZE(priv->nodes); i++)
		of_node_put(priv->nodes[i]);
}

static int skjar_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct skjar_priv *priv;
	struct snd_soc_dai_link *link;
	struct snd_soc_card *card;
	struct device_node *i2s, *dac, *mic;
	int ret;

	priv = devm_kzalloc(dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	/* Held until the driver goes away: the link points at them */
	i2s = priv->nodes[0] = of_parse_phandle(np, "i2s-controller", 0);
	dac = priv->nodes[1] = of_parse_phandle(np, "audio-codec", 0);
	mic = priv->nodes[2] = of_parse_phandle(np, "mic-codec", 0);
	ret = devm_add_action_or_reset(dev, skjar_put_nodes, priv);
	if (ret)
		return ret;
	if (!i2s || !dac || !mic)
		return dev_err_probe(dev, -EINVAL,
				     "needs i2s-controller, audio-codec and mic-codec\n");

	priv->mclk_hz = SKJAR_MCLK_HZ_DEFAULT;
	of_property_read_u32(np, "system-clock-frequency", &priv->mclk_hz);

	priv->cpu.of_node = i2s;
	priv->platform.of_node = i2s;
	priv->codecs[SKJAR_DAC].of_node = dac;
	priv->codecs[SKJAR_DAC].dai_name = "tlv320dac31xx-hifi";
	priv->codecs[SKJAR_MIC].of_node = mic;
	priv->codecs[SKJAR_MIC].dai_name = "ics43432-hifi";

	/* "Mic Capture" instead of a second "Capture" */
	priv->codec_conf.dlc.of_node = mic;
	priv->codec_conf.name_prefix = "Mic";

	link = &priv->link;
	link->name = "skjar";
	link->stream_name = "skjar";
	link->cpus = &priv->cpu;
	link->num_cpus = 1;
	link->platforms = &priv->platform;
	link->num_platforms = 1;
	link->codecs = priv->codecs;
	link->num_codecs = ARRAY_SIZE(priv->codecs);
	/* The DAC drives BCLK and LRCLK */
	link->dai_fmt = SND_SOC_DAIFMT_I2S | SND_SOC_DAIFMT_NB_NF |
			SND_SOC_DAIFMT_CBP_CFP;
	link->init = skjar_init;
	link->ops = &skjar_ops;

	card = &priv->card;
	card->dev = dev;
	card->owner = THIS_MODULE;
	card->name = "skjar";
	card->dai_link = link;
	card->num_links = 1;
	card->codec_conf = &priv->codec_conf;
	card->num_configs = 1;
	card->dapm_widgets = skjar_widgets;
	card->num_dapm_widgets = ARRAY_SIZE(skjar_widgets);
	card->dapm_routes = skjar_routes;
	card->num_dapm_routes = ARRAY_SIZE(skjar_routes);

	ret = snd_soc_of_parse_card_name(card, "card-name");
	if (ret)
		return ret;

	snd_soc_card_set_drvdata(card, priv);

	ret = devm_snd_soc_register_card(dev, card);
	if (ret)
		return dev_err_probe(dev, ret, "cannot register the card\n");

	return 0;
}

static const struct of_device_id skjar_of_match[] = {
	{ .compatible = "skjar,sound" },
	{ }
};
MODULE_DEVICE_TABLE(of, skjar_of_match);

static struct platform_driver skjar_driver = {
	.driver = {
		.name = "snd-soc-skjar",
		.of_match_table = skjar_of_match,
	},
	.probe = skjar_probe,
};
module_platform_driver(skjar_driver);

MODULE_DESCRIPTION("SKJAR sound card (TLV320DAC3100 + ICS-43434)");
MODULE_LICENSE("GPL");
