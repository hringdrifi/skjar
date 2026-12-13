# drp（skjar-drp）

サイバーデッキモード（tty1 がコンソールの間）に、Port B を DRP（USB-C の Dual Role Port）にする常駐プログラム。PC や充電器を挿せば今まで通りデバイス、USB メモリ・有線 LAN・キーボードなどを挿せば CM0 がホストになる（[design-decisions.md](../../../docs/design-decisions.md) の 1.1、回路は [schematic/power.md](../../../docs/schematic/power.md) の 8 章）。画面は持たない。i2c-dev を使うので Linux だけ。

```
skjar-drp [--i2c <dev>|none] [--serial <dev>|-] [run|off|status]
```

| コマンド | 内容 |
|---|---|
| `run`（既定） | DRP にして、止められる（SIGTERM / SIGINT）まで続ける。systemd が動かす |
| `off` | UFP に戻して `DRP,0` を送る（手で戻すとき） |
| `status` | TUSB320 のモードと、何がつながっているかを表示する |

- `--i2c`：TUSB320 のいる I²C（既定 `/dev/i2c-1`、アドレス 0x47）。`none` なら TUSB320 に触らず、RP2040 に `DRP` を送るだけ（TUSB320 のない試作機で、RP2040 の側を試すとき）
- `--serial`：RP2040 との UART（既定 `/dev/serial0`）。`-` なら送る行を標準エラーに出す

## 動き

1. TUSB320 を確かめる（0x00〜0x07 が "TUSB320"）。いなければ、何もせずに終わる（Port B はデバイスのまま）。UART を開けないときも DRP にしない
2. RP2040 に `DRP,1` を送ってから、TUSB320 を DRP（Try.SNK）にする。逆の順だと、その間に機器を挿されたとき、TUSB320 の出す Rp を RP2040 が Default の充電器と見誤り、負荷を落とす
3. 1 秒ごとに `DRP,1` を送り直す（RP2040 は 3 秒届かなければ DRP をやめる）。TUSB320 のモードが変わっていたら DRP にし直す。つながったものが変わったらログ（journal）に出す
4. 止められたら、TUSB320 を UFP に戻し、0.3 秒待って（RP2040 は CC を 15 ms ごとに読み、3 回同じなら採る）から `DRP,0` を送る

- **Try.SNK にする理由：** ノート PC やスマートフォンの USB-C は DRP のことが多い。ふつうの DRP どうしでは、どちらがホストになるかが運次第になる。Try.SNK なら SKJÁR がデバイス（給電される側）になる
- **役割は基板が決める：** 機器がつながると TUSB320 の ID が Low になり、CM0 の USB_OTG を引く。`dwc2`（`dr_mode=otg`、[config.txt](../../os/config.txt)）がそれを見てホストになる。ここは TUSB320 のモードを変えるだけ
- **カーネルのドライバは使わない：** `extcon-usbc-tusb320` は Try.SNK を設定できず、probe でチップをリセットして PORT ピンのモード（SKJÁR では UFP）に戻すため。TUSB320 はデバイスツリーに書かず、INT（GPIO6）も使わない
- **レジスタ：** TI のデータシート SLLSEQ8D の 7.5 章。0x0A の MODE_SELECT（5:4）を 11（DRP）、SOURCE_PREF（2:1）を 01（Try.SNK）にする。モードを変えるときは、DISABLE_TERM（0 ビット目）を立ててから変え、5 ms 待って戻す（7.3.2）。計算は [src/tusb320.c](src/tusb320.c)、テストは [tests/tusb320_test.c](tests/tusb320_test.c)
- **UART を分け合う：** UART は UI や、キーボードモードのアプリ（`HELLO,0`）も開く。skjar-drp は書くだけで読まないので、相手の受信を横取りしない。1 行を 1 回の write で送る

## 入れ方

ビルドは software/ のほかと一緒（`cmake --install` で `/usr/local/bin/skjar-drp`）。systemd のユニットは [software/os/systemd/skjar-drp.service](../../os/systemd/skjar-drp.service) の先頭。`getty@tty1` に連動するので、UI（キーボードモード）の間は動かず、Port B はデバイスのまま（RP2040 が Port B の CC を見て、先回りで負荷を落とせるように。design-decisions.md の 2.4）。

## 確かめたこと・まだのこと

- PC：レジスタの計算と送る行のテスト（Windows）。WSL で、`--i2c none --serial -` の送る行（`DRP,1` を 1 秒ごと、止めると `DRP,0`）と、TUSB320 や UART がないときの終わり方。aarch64 向けのコンパイル
- 基板で：TUSB320 の読み書き、USB メモリを挿してホストになるか、RP2040 が負荷を落とさないか、DRP の PC を挿してもデバイスのままか、`skjar` で UI に戻ると UFP と `DRP,0` に戻るか（[docs/open-items.md](../../../docs/open-items.md)）
