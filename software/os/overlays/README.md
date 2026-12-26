# overlays

CM0 用の Device Tree オーバーレイ。

## skjar-audio

[skjar-audio-overlay.dts](skjar-audio-overlay.dts)：TLV320DAC3100 と ICS-43434（マイク）を、自作のマシンドライバ `snd-soc-skjar`（[../drivers/skjar-sound/](../drivers/skjar-sound/)）でサウンドカード「skjar」にする。標準の `simple-audio-card` では録音ができないため（理由はドライバの README）。

- コーデック：I2C1（GPIO2 / 3）の 0x18。ドライバは本家の `tlv320aic31xx`（`ti,tlv320dac3100`。標準のカーネルに入っていないので [../drivers/tlv320aic31xx/](../drivers/tlv320aic31xx/) を入れる）
- マイク：ICS-43434。ドライバは本家の `ics43432`（`invensense,ics43432`）。バスも設定もなく、ルートにノードを置くだけ。SELECT が GND なので左のスロットに出す
- I2S：GPIO18 ← BCLK、GPIO19 ← WCLK、GPIO20 ← マイクの SD、GPIO21 → DAC の DIN。**コーデックが BCLK と WCLK のマスター**（Pi とマイクは受けるだけ。Pi は `i2s_clk_consumer`）
- MCLK：12 MHz の発振器（Y402）。`system-clock-frequency = <12000000>` でドライバに伝える
- リセット：GPIO22（Low でリセット）
- 電源：SPKVDD 5 V、AVDD / HPVDD / IOVDD 3.3 V、DVDD 1.8 V を `regulator-fixed` で定義
- イヤホン検出：GPIO17（Low で挿入）。`Headphones Jack` コントロールができ、挿入中だけイヤホン出力に電源が入り、スピーカーが止まる（ドライバがする）
- GPIO17 の内蔵プルダウン（リセット時の既定）を切る。基板の 100 kΩ プルアップと引き合うため
- カードが受け付けるのは S32_LE、2 チャンネル、8〜48 kHz だけ。アプリからは [../asound.conf](../asound.conf) の既定のデバイス（dmix / dsnoop ＋ plug）を通す

### ビルドと導入

先にドライバを DKMS で入れる（[../drivers/skjar-sound/README.md](../drivers/skjar-sound/README.md)）。オーバーレイは CM0 で：

```sh
sudo apt install device-tree-compiler
dtc -@ -I dts -O dtb -o skjar-audio.dtbo skjar-audio-overlay.dts
sudo cp skjar-audio.dtbo /boot/firmware/overlays/
```

`/boot/firmware/config.txt`：

```
dtparam=i2c_arm=on
dtparam=i2s=on
dtparam=audio=off
dtoverlay=skjar-audio
dtoverlay=i2c-rtc,pcf8563
```

### クロックの構成

ドライバは起動時に、コーデックの `set_sysclk()` を clk_id 0（MCLK）、12 MHz で呼ぶ。ドライバ（`tlv320aic31xx.c`）は MCLK を PLL の入力にして、分周表から周波数の設定を選ぶ。コーデックがマスターなので、BCLK も MCLK から作って出す（`hw_params` で BCLK の分周比を計算する）。録音だけのときは、マシンドライバが DAC の `hw_params` を代わりに呼び、DAPM で DAC のクロックを起こす。

- `mclk-fs` に当たる設定はしない。サンプリング周波数 × 倍率で `set_sysclk()` を呼ぶと、12 MHz と合わなくなる
- **当初の構成（MCLK を GND、BCLK から PLL）は使わない。** BCLK を PLL の入力に選ぶには、マシンドライバが `AIC31XX_PLL_CLKIN_BCLK` で `set_sysclk()` を呼ぶ必要があった

### 実機で確かめること

- 分周表（MCLK 12 MHz）：8〜48 kHz のどれも、32 ビット × 2（64 BCLK）のフレームで BCLK の分周比が割り切れる（48 kHz は DOSR 128 × MDAC 2 = 256 = 64 × 4）。実機で `dmesg` の `pll ... bclk_n` を確かめる
- Pi の I2S がクロックを受ける側（`i2s_clk_consumer`）で、再生や録音を始めたときに正しく同期するか
- 録音については [../drivers/skjar-sound/README.md](../drivers/skjar-sound/README.md) の「実機で確かめること」
- イヤホン検出の極性：J402（PJ-320D-4A）はスイッチのない 4 極ジャック。S は 4 極目（スリーブ）の接点で、R2 が GND。3 極プラグではスリーブが R2 と S をまたいで S が GND に落ちる。CTIA の 4 極プラグでは S はマイク極に当たり、マイク素子を通して GND に落ちる（Low になる見込みだが未確認）。抜き差しの途中でチップ（`JACK_L`）が S に触れるので、150 ms のデバウンスで足りるか確かめる
- `tlv320dac3100-coeffs.bin`（フィルタ係数）がないと警告が出る。動作には関係ない

### ミキサー

`amixer -c skjar contents` で確認する。ドライバのソースで名前を確かめたもの：

| コントロール | 内容 |
|---|---|
| `DAC Playback Volume` | DAC の音量（左右） |
| `DAC Left Input` / `DAC Right Input` | `Off` / `Left Data` / `Right Data` / `Mono` |
| `Output Left From Left DAC` / `Output Right From Right DAC` | DAC → 出力ミキサー |
| `HP Left Switch` / `HP Right Switch` | 出力ミキサー → イヤホン |
| `HP Driver Playback Switch` / `HP Driver Playback Volume` | イヤホンドライバ（0〜9 dB） |
| `HP Analog Playback Volume` | イヤホンのアナログ音量。初期設定（[../bin/skjar-mixer-init](../bin/skjar-mixer-init)）は −18 dB（スピーカーと同じ 0 dB では、イヤホンだけうるさいため。2026-12-26、実機で聴いて決めた） |
| `Speaker Switch` | 出力ミキサー（左）→ スピーカー |
| `Speaker Driver Playback Switch` / `Speaker Driver Playback Volume` | D 級アンプ（6〜24 dB） |
| `Speaker Analog Playback Volume` | スピーカーのアナログ音量 |
| `Headphones Jack` | イヤホン検出の状態（読むだけ） |

マイクにはコントロールがない（ICS-43434 は設定のないマイク）。

最初に試す例：

```sh
amixer -c skjar sset 'Output Left From Left DAC' on
amixer -c skjar sset 'Output Right From Right DAC' on
amixer -c skjar sset 'HP Left' on
amixer -c skjar sset 'HP Right' on
amixer -c skjar sset 'Speaker' on
amixer -c skjar sset 'HP Driver' on
amixer -c skjar sset 'Speaker Driver' on
```

- スピーカーは左の出力ミキサーにしかつながらない。イヤホンを挿していないあいだは、ドライバが `DAC Left Input` を `Mono` にして左右を混ぜ、挿すと `Left Data`（ステレオ）に戻す（[../drivers/skjar-sound/README.md](../drivers/skjar-sound/README.md)）

## skjar-keyboard

[skjar-keyboard-overlay.dts](skjar-keyboard-overlay.dts)：RP2040 を HID over I²C のキーボードとして、標準の `i2c-hid` ドライバにつなぐ（仕様は [docs/protocol.md](../../../docs/protocol.md) の 2 章）。

- バス：`i2c-gpio`（ソフトウェアの I²C）。SDA = GPIO23、SCL = GPIO24、約 100 kHz。I²C のハードウェアを使わないのは、RP2040 が読み出しのたびに SCL を引き延ばし、BCM283x の I²C がそれに正しく対応していないため
- デバイス：アドレス 0x2C、HID ディスクリプタの番地 0x0001
- 割り込み：GPIO25（Low で知らせる。レベル）
- GPIO23 / 24 / 25 の内部のプルは切る。基板の 4.7 kΩ / 4.7 kΩ / 10 kΩ のプルアップを使う

### ビルドと導入

CM0（試作では Pi Zero 2 W）で：

```sh
sudo apt install device-tree-compiler
dtc -@ -I dts -O dtb -o skjar-keyboard.dtbo skjar-keyboard-overlay.dts
sudo cp skjar-keyboard.dtbo /boot/firmware/overlays/
```

`/boot/firmware/config.txt`：

```
dtoverlay=skjar-keyboard
```

### 試作で確かめること

Pi Zero 2 W と Pico のつなぎ方は [firmware/rp2040/README.md](../../../firmware/rp2040/README.md)。

```sh
dmesg | grep -i -E 'i2c-hid|i2c_hid|hid-generic'   # 認識されたか
ls /sys/bus/i2c/devices/                           # i2c-N のバスと N-002c のデバイス
cat /proc/interrupts | grep -i gpio                # キーを押すと割り込みの数が増える
sudo evtest                                        # キーの入力を見る
```

- 起動直後に、`i2c-hid` が HID ディスクリプタとレポートディスクリプタを読み、`RESET` を送る。RP2040 のログ（USB の仮想シリアル）に `RESET` と出て、`dmesg` に `input: ... as /devices/...` が出れば成功
- `failed to reset device` が出るときは、割り込み（GPIO25）がつながっているか、プルアップがあるかを見る
- Caps Lock を押して、RP2040 のログに `LEDs = 0b00010` が出るか（出力レポート）
- レイヤー 2 の音量キーで、Consumer Control のレポートが届くか（`evtest` で `KEY_VOLUMEUP`）
- 速度を上げられるか（`i2c-gpio,delay-us` を 2 にすると約 250 kHz）。100 kHz でもキー入力には足りる
