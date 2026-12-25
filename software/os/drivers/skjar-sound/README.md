# skjar-sound

SKJÁR のサウンドカード「skjar」のマシンドライバ（`snd-soc-skjar`）。TLV320DAC3100（再生）と ICS-43434（マイク）を、CM0 の 1 本の I²S にまとめて 1 枚のカードにする。デバイスツリーは [../../overlays/skjar-audio-overlay.dts](../../overlays/skjar-audio-overlay.dts)（`compatible = "skjar,sound"`）。

「カーネルとドライバは標準のまま」の方針（[design-decisions.md](../../../../docs/design-decisions.md) の 3 章）の例外（もう 1 つは、標準のカーネルがビルドしていない DAC のドライバ [../tlv320aic31xx/](../tlv320aic31xx/)）。DKMS で入れるので、カーネルを更新すると自動でビルドし直される。

## なぜ自作するか

rpi-6.12.y と rpi-6.18.y（試作の Pi 4B は 6.18.60）のソースで確かめた（2026-12-04）。

- **`simple-audio-card` は 1 つのリンクにコーデックを 1 個しか持てない**（`simple-card.c` の `li->num[li->link].codecs = 1`）。CM0 の I²S は 1 本なので、DAC とマイクを同じリンクに並べる必要がある。Raspberry Pi のカーネルにモジュールで入っている `audio-graph-card` も同じ（`audio-graph-card.c` の `li->num[li->link].codecs = 1`）。複数のコーデックを持てる `audio-graph-card2` は入っていない（6.18.60 の Pi 4B で `modinfo` して確認）
- **DAC3100 は、再生していないと BCLK / WCLK を出さない。** コーデックがマスターのときに足されるルートは `AIF IN` → `Activate I2S clocks` だけ（`tlv320aic31xx.c` の `common31xx_cm_audio_map`。ADC を持つ AIC31xx には `AIF OUT` 側もあるが、DAC31xx にはない）。PLL と BCLK の分周比を決めるのも DAC 自身の `hw_params` だけで、ASoC は録音のときに録音できないコーデックの `hw_params` を飛ばす（`soc-pcm.c` の `__soc_pcm_hw_params`）

## このドライバがすること

- 1 つのリンクに DAC3100（`tlv320dac31xx-hifi`）と ICS-43434（`ics43432-hifi`）を並べる。どちらも本家のドライバ（`snd-soc-ics43432` は Raspberry Pi のカーネルにモジュールで入っている。`snd-soc-tlv320aic31xx` は入っていないので、[../tlv320aic31xx/](../tlv320aic31xx/) を DKMS で足す）
- フォーマットは I²S、DAC3100 がクロックを出す側（`CBP_CFP`）。MCLK は 12 MHz（`system-clock-frequency`）で、起動時に DAC の `set_sysclk()` を clk_id 0（MCLK）で呼ぶ
- 録音を始めるとき、DAC が再生していなければ、DAC の `hw_params` をこのドライバが呼んで PLL と BCLK の分周比を設定する
- DAPM に「マイク」→ `Mic Capture` と、`Activate I2S clocks` → `Mic Capture` のルートを足す。録音中は DAC のクロックの供給に電源が入り、バス上に BCLK / WCLK が出る
- 受け付けるのは **S32_LE、2 チャンネル、8〜48 kHz**（8 / 11.025 / 16 / 22.05 / 32 / 44.1 / 48 kHz）だけ
  - マイクは 1 フレーム 64 BCLK（32 ビットのスロット）が要る。Pi の I²S（`bcm2835-i2s`）は再生と録音でサンプルの幅をそろえる（`symmetric_sample_bits`）ので、再生も 32 ビットにする
  - 上限 48 kHz はマイクの上限（52.8 kHz）と、DAC が 12 MHz から作れる周波数から
  - アプリが別の形式で開けるように、[../../asound.conf](../../asound.conf) で既定のデバイスを dmix / dsnoop（48 kHz）＋ plug にする
- マイクは左のスロット（SELECT を GND）。`asound.conf` の既定の録音デバイスはモノラル（左だけ）
- イヤホンの検出（GPIO17、Low で挿入）：`Headphones` ピンを挿したときだけ有効にし、そのあいだ `Internal Speaker` ピンを止める。前の `simple-audio-card` の構成では、スピーカーを止めるのはユーザー空間の仕事だった
- 左の DAC に渡す音（`DAC Left Input`）を、イヤホンの抜き差しに合わせて切り替える。スピーカーは左の出力にしかつながっていないので、挿していないときは左右を混ぜた `Mono`、挿しているときは `Left Data`（ステレオ）
  - 抜き差ししたときのほかに、再生を始めるたびにも合わせる（起動時に `alsactl` が、保存してある古い値へ戻すことがあるため）。手で変えても、次の再生で元に戻る。`Off` にしたときだけは触らない

## ビルドと導入

CM0（試作では Pi Zero 2 W / Pi 4B）で。`linux-headers-rpi-v8` は 64 ビットのカーネルのとき（32 ビットなら `linux-headers-rpi-v7`）。

```sh
sudo apt install dkms linux-headers-rpi-v8
```

```sh
sudo cp -r software/os/drivers/skjar-sound /usr/src/skjar-sound-0.1
```

```sh
sudo dkms install skjar-sound/0.1
```

オーバーレイ（[../../overlays/README.md](../../overlays/README.md)）と `/etc/asound.conf`（[../../asound.conf](../../asound.conf)）も入れて、再起動する。モジュールはデバイスツリーの `skjar,sound` で自動で読み込まれる。

手でビルドだけするとき：`make`（`Makefile`。動いているカーネルのヘッダを使う）。

## 試し方

```sh
aplay -l                       # card N: skjar
arecord -l                     # 同じカードに録音のデバイスがある
```

```sh
arecord -d 5 -f S16_LE -r 16000 test.wav
```

```sh
aplay test.wav
```

`hw` で直接開くときは、形式をそろえる：

```sh
arecord -D hw:skjar,0 -f S32_LE -r 48000 -c 2 -d 5 raw.wav
```

## 実機で確かめること

- 録音だけのとき、BCLK（GPIO18）と LRCLK（GPIO19）にクロックが出るか。`dmesg` に `pll ... bclk_n 4`（48 kHz、32 ビット × 2 で 64 BCLK）が出るか
- 再生中に録音を始めたとき、再生中に録音を止めたとき、録音中に再生を始めたときに、音が途切れないか。録音中に再生を始めると、DAC の `hw_params` が同じ値で PLL を書き直す
- 録音の音量。ICS-43434 の感度は −26 dBFS（94 dB SPL）なので、話し声は −60 dBFS 前後と小さい見込み。足りなければ `asound.conf` に `softvol` を足す
- 左右のスロット：マイクの音が左に入るか（右は 0 のはず）
- イヤホンの抜き差しで、スピーカーが止まり、また鳴るか（`amixer -c skjar cget name='Headphones Jack'`）
- 挿していないときはスピーカーから左右両方の音が出て、挿すとイヤホンがステレオになるか。鳴らしている途中の抜き差しでも切り替わるか（`amixer -c skjar sget 'DAC Left Input'` で、いまの値が見える）。2026-12-25、実機（CM0）のスピーカーから左右両方の音が出るのを確認。イヤホンと、途中の抜き差しは未確認
