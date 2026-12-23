# tlv320aic31xx

DAC（TLV320DAC3100）のチップを動かす本家のドライバ（`snd-soc-tlv320aic31xx`）。Raspberry Pi OS の標準のカーネルは、ソースは持っているがビルドしていない（6.18.65 の `/boot/config-*` で `# CONFIG_SND_SOC_TLV320AIC31XX is not set`。2026-12-23 に確認）。これがないと音が出ず、録音もできないので、DKMS で足す。DAC とマイクを 1 枚のカードにまとめる [../skjar-sound/](../skjar-sound/) とは別のもので、両方要る。

- **出所：** [raspberrypi/linux](https://github.com/raspberrypi/linux) の `rpi-6.18.y`、コミット `ffa063910ce57d4d61d31097eb8e5bf2439d336c`（6.18.70）の `sound/soc/codecs/tlv320aic31xx.c` と `.h`。**書き換えない**（元と 1 バイトも変えずに置く）
- **ライセンス：** GPL-2.0（著作権は各ファイルの先頭。Texas Instruments ほか）
- カーネルの版が大きく変わって（6.18 → 次の LTS など）ビルドできなくなったら、その版のファイルに取り替え、`dkms.conf` の `PACKAGE_VERSION` も変える。標準のカーネルに入ったら、このフォルダは要らなくなる

## 導入

[OS のイメージ](../../image/) には初めから入っている。手で入れるとき：

```sh
sudo apt install dkms linux-headers-rpi-v8
```

```sh
sudo cp -r software/os/drivers/tlv320aic31xx /usr/src/skjar-tlv320aic31xx-6.18
```

```sh
sudo dkms install skjar-tlv320aic31xx/6.18
```
