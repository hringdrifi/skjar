# rp2040

RP2040 のファームウェア。[RMK](https://github.com/rmk-rs/rmk)（Rust、Embassy）で作る。担当する機能：

- キーマトリクス（7 行 × 6 列、42 キー）の読み取り
- PC への USB HID（物理キー、タッチキー、Consumer Control、マウス）
- CM0 への HID over I²C（物理キーを CM0 の Linux に普通のキーボードとして渡す。仕様は [docs/protocol.md](../../docs/protocol.md) の 2 章）
- キーボードモード（物理キーは PC へ）とサイバーデッキモード（CM0 へ）の切り替えと、モードごとのキーマップ
- キーの RGB（SK6812MINI-E ×42。GPIO17 から PIO で出す。GPIO16 で LED の電源を入れ切りする）
- CC の電圧による電流宣言の判定と、電源の動作の決定（CM0 の GLOBAL_EN、LCD の負荷スイッチ、キーの RGB の明るさの上限）
- CM0 の USB ブート（rpiboot）の要求。キーの組み合わせで受ける（専用のスイッチはない）
- CM0 との UART 通信（[docs/protocol.md](../../docs/protocol.md) の 1 章）

RMK を選んだ理由は [docs/design-decisions.md](../../docs/design-decisions.md) の 3 章。書き込みは Port A から UF2 で行う。

## いまの状態（試作）

HID over I²C を確かめるための試作。基板（revA。発注済み）が届く前に、Raspberry Pi Pico と Pi Zero 2 W（CM0 と同じ SoC）で試す。

| 機能 | 状態 |
|---|---|
| キーマトリクスと RMK のキーボード処理（レイヤー、タップ・ホールド） | 実装した。キーマップは仮（[src/keymap.rs](src/keymap.rs)） |
| HID over I²C のターゲット（[src/hid_i2c.rs](src/hid_i2c.rs)） | 実装した。XIAO RP2040 と Pi 4B で、キーボードとして認識され、物理キーとマウス（2026-11-12）、出力レポート（LED）が届くのを確かめた。基板の CM0 でもキーが効いた（2026-12-26）。Consumer Control は未確認。読み出しの途中で CM0 がやめてバスが止まったときは、返事が 200 ms で終わらないか、`KB_INT` を引いたまま 1 秒読まれなければ、I²C のブロックをリセットして立ち直る（2026-12-11。実機では未確認） |
| CM0 との UART（[src/cm0_link.rs](src/cm0_link.rs)、[docs/protocol.md](../../docs/protocol.md) の 1 章） | 実装した。XIAO RP2040 と Pi 4B で、UI との状態のやり取りを確かめた（2026-11-12）。`PWR` / `BLMAX` と、`LCD` での電源の入れ切り、シャットダウンの依頼（I²C の電源キー、`hid_i2c::press_power_key`）は、下の「電源」の判定で動く |
| Deck の中継（[src/deck.rs](src/deck.rs)、[docs/protocol.md](../../docs/protocol.md) の 1.5） | 実装した（2026-12-31。ビルドまで。実機では未確認）。USB に 2 本目の仮想シリアルを足し、`DK` の行を CM0 の UART との間で写す |
| タッチキー（[src/reports.rs](src/reports.rs)） | 実装した。UART で届いたキーを、RMK の物理キーのレポートと合わせて送る（修飾キーは OR、キーは合わせて 6 個まで） |
| キーの RGB（[src/rgb.rs](src/rgb.rs)） | CM0 の UI の指示どおりに光らせるところだけ実装した（隠し機能の動画、ポモドーロの点滅）。UART の `LEDC`（色）と `LEDF`（白）を受けて、GPIO17 から PIO で SK6812 を駆動し、GPIO16 で LED の電源を入れ切りする（Pico と XIAO は GPIO14 / 15）。1 色あたりの上限は 3 A で 48、1.5 A で 24、Default で 8（/255、仮）。給電能力の低下を検出すると、点灯中のコマを新しい上限で再送する。再送では 300 ms の自動消灯タイマーをリセットしない。普段の光り方は下の行。Pico で試すときは GP14 / GP15 に WS2812 のテープ LED などをつなぐ。基板で光ることは確かめた（2026-12-27、普段の光り方）。`LEDC` での向きと順番は未確認 |
| トラックパッド（UART の `PTR` / `WHEEL`） | 実装した。HID over I²C にマウスのレポート（ID 3）を足し、RMK のマウスキーと合わせて送る（ボタンは OR、動きはそのまま） |
| 画面のタッチキー（Keys タブの 2 段 × 12 キー） | 実装した。キーマップを 11 行にして、7〜10 行目をタッチキーにした（[src/keymap.rs](src/keymap.rs)）。UART の `TK` を RMK にキーの出来事として渡すので、レイヤーと Vial が効く。割り当てを `TKL` で CM0 に送る |
| タブを開くキーと、元のタブに戻すきっかけ | 実装した。RMK の `ActionEvent` を受け、USER キー（Vial の USER1〜6）で `USER`、文字や機能のキーで `ACT` を送る。受け取り口の数は [keyboard.toml](keyboard.toml) で増やしてある |
| モードの切り替え（[docs/protocol.md](../../docs/protocol.md) の 2.6） | 実装した。送り先（USB / I²C）は UART の `OUT,PC` / `OUT,CM0` で UI に知らせる。RMK の既定のレイヤーは、USB で UI が出ていて LCD が点いている（タッチキーが使える）なら 0、それ以外は 3（キーマップの 11 行目の `DF(0)` / `DF(3)` を押したことにする）。キーマップは 6 レイヤー：0〜2 がタッチキーあり、3〜5 が物理キーだけ（サイバーデッキモードと、画面が使えないときのキーボードモード。物理キーの並びは 0〜2 と同じで、タッチキーはなし。[hardware/layout/README.md](../../hardware/layout/README.md) の「レイヤー」）。CM0 が 3 秒黙ったらキーボードモードに戻す |
| USB（[src/usb_hid.rs](src/usb_hid.rs)） | キーボード（ブート対応）、マウス・メディアキー（RMK と同じディスクリプタ）、ログ用の仮想シリアルの複合機器（VID / PID は pid.codes の試験用 1209:0001）。USB の状態（認識された・スリープした・リセット）を見て、PC がつながっているかを `USB` で CM0 に送る。PC からの LED の状態は、キーの RGB の Caps Lock の表示に使う。リモートウェイクアップ（2026-12-14。ビルドまで）：PC がスリープしている間に物理キーを押すと、PC を起こす。PC が許したとき（SET_FEATURE）だけで、キーボードモードのとき（UI が出ている、または CM0 が止まっている）だけ。コンソールのサイバーデッキモードでは起こさない。起こすのに使ったキーは PC に送らない。embassy-rp 0.10 は `remote_wakeup` に対応していないので、SIE_CTRL の RESUME を直に立てる（`unstable-pac`。1 秒に 1 回まで） |
| 送り先の切り替え（[src/cm0_link.rs](src/cm0_link.rs)、[src/reports.rs](src/reports.rs)） | 実装した（[docs/protocol.md](../../docs/protocol.md) の 2.6）。RP2040 が決める：UI が出ている（`HELLO` / `ALIVE`）なら PC があれば USB、UI がいない（`BYE`、`ALIVE` が 3 秒途切れた）なら CM0 のカーネルが I²C を読みに来るかで I²C か USB。切り替わるときに、元の送り先で全部離す。I²C は `RESET` を待たずに送る。CM0 が固まったと分かったら、power.rs が電源を入れ直す（試作機にはその線がないので、ログに出すだけ） |
| Vial（[src/vial.rs](src/vial.rs)） | 実装した（2026-11-17）。USB に Vial の口（raw HID）を足し、RMK の `VialService` につないだ。変えたキーマップはフラッシュに残る。下の「Vial」。キーの変更と、電源を入れ直しても残ることを、基板で確かめた（2026-12-27） |
| 電源（[src/power.rs](src/power.rs)、[src/board.rs](src/board.rs)） | 実装した（2026-11-17）。基板で、CM0 の起動、3 A の判定、給電元の切り替え、半挿しでの正常な停止（2026-12-25、12-26）と、電源キーでの起動とシャットダウン（2027-01-03）を確かめた。ほかの確認は [docs/open-items.md](../../docs/open-items.md)。CC の電流宣言の判定（15 ms ごと、3 回続いたら採る。Port B に弱い電源が現れたら先回りで負荷を落とす）、`PWR` / `BLMAX` とキーの RGB の上限（値は仮）、CM0 と LCD の電源の順序（SKJÁR では電源管理開始から最初の CM0 起動まで 500 ms 以上待つ）、`CM0_HALT` を見て CM0 を切る、固まった CM0 の電源の入れ直し（3 回まで）、電源キー（Vial の USER0）、左上のキー（`` ` ``）を押しながら挿すと USB ブート、Port A に何もつながっていない間は USB の D+ を出さない。下の「本番の基板にしかない信号」 |
| 普段の RGB（[src/rgb.rs](src/rgb.rs)） | 実装した（2026-12-14）。光り方は [rmk-palettefx](https://github.com/jpds/rmk-palettefx)（Pascal Getreuer さんの QMK PaletteFx の移植、Apache-2.0）の計算と、SKJÁR で足した 11 種類（2026-12-26、[src/patterns.rs](src/patterns.rs)。虹色 5 種、波紋、十字、ヒートマップ、デジタルレイン、オーロラ、呼吸。実機で確認した、2026-12-27）を使う。電流の上限が低いと 1 色が 8〜48 段しかないので、1 コマ（16 ms）を 4 回に分けて送り、端数を時間でならす。光り方・速さ・色・明るさは Vial のアプリの Lighting タブ（VialRGB）で選び、Save でフラッシュに残す（下の「VialRGB」）。初期値は Reactive（押したキーのまわりが光る）と Amber のパレット。上のレイヤーにいる間は割り当てのあるキーだけ、Caps Lock が点いている間は Caps Lock のキーを、パレットの明るい色で光らせる（割り当ては cm0_link.rs がキーマップから求める）。CM0 のコマ（`LEDC` / `LEDF`）が届いている間はそちらが勝つ。キーを 10 分押さない、PC に打っていて PC がスリープした、上限が 0 のときは消して LED の電源も切る。キーの位置は vial.json から build.rs が作る（`OUT_DIR/led_layout.rs`） |
| VialRGB（[src/vialrgb.rs](src/vialrgb.rs)） | 実装した（2026-12-14。ビルドまで。Vial のアプリでは未確認）。RMK 0.9.0 は VIA の照明の命令（0x07 / 0x08 / 0x09）を受けないので、[src/vial.rs](src/vial.rs) が RMK に渡す前に見分けて vialrgb.rs に回し、RMK の答えを差し替える。**RMK の次の版が出たら、標準の口（rmk-rs/rmk#1550 の `VialService::with_custom_handler`）に切り替えて、この横取りは消す**（`vialrgb::handle` は #1550 の handler と同じ形）。選べる光り方は 19（Vial の表示の名前 → 光り方）：Disable（消す。表示も）、Solid Color、Gradient Left Right → Gradient、Breathing → 呼吸、Band Val → Flow、Band Spiral Val → Vortex、Cycle Left Right → 流れる虹、Rainbow Moving Chevron → 山形の虹、Cycle Out In → 広がる虹、Cycle Spiral → 渦の虹、Raindrops → Ripple、Hue Wave → オーロラ、Typing Heatmap → ヒートマップ、Digital Rain → デジタルレイン、Solid Reactive Simple → Reactive（初期値）、Solid Reactive Multicross → 十字、Multisplash → 虹の波紋、Solid Multisplash → 波紋、Pixel Rain → Sparkle。2026-12-26 に Flow と Vortex の番号を虹色に渡した（前に Save した設定は、起動時に新しい番号へ読み替える）。Hue はパレットの色相を回す（27 で元の色。虹色には効かない）。設定はフラッシュの最後から 3 つ目のセクタ（RMK の Storage の 8 セクタの後ろ。memory.x でプログラムから外した）に残す |
| ライセンスの表示 | ファームに入る Rust のクレート（128 個）と、そのライセンスの原文を、CM0 の UI の System → Regulatory & licenses に出す（「RP2040 firmware crates」ほか 2 項目）。[software/ui/tools/make_licenses.py](../../software/ui/tools/make_licenses.py) が `cargo metadata` で集める。**依存を変えたら（Cargo.lock が変わったら）走らせ直す** |

RMK は、USB がつながっているときだけ USB 用のチャンネル（`USB_REPORT_CHANNEL`）にレポートを出す。SKJÁR は RMK の USB を使わず、つながったことにして（`set_usb_state(Configured)`）そのチャンネルを横取りし、PC（[src/usb_hid.rs](src/usb_hid.rs)）か CM0（I²C）に送り分ける（[src/reports.rs](src/reports.rs)）。

### 本番の基板にしかない信号

電源まわりの信号（`LCD_EN`、`PWR_ST`、`CM0_PWROFF`、`CM0_RUN_PG`、`CM0_HALT`、`BOOT_EN`、CC の ADC）は SKJÁR の基板にしかない。[src/board.rs](src/board.rs) が基板の違いを吸収する：`skjar` では本物のピンを使い、`pico` / `xiao` では決まった値を返す代わり（Port A の 3 A、CM0 はいつも動いている、入れ切りはログに出すだけ）にする。そのため試作機では、電源の判断（[src/power.rs](src/power.rs)）は何も変えず、これまでどおりに動く。電源キーの長押しで `KEY_POWER` を送ることだけは、試作機でも効く。

- 本番の基板にしかない信号を使うコードは board.rs の中に置き、試作機の代わりも一緒に書く。
- 信号を待つ処理（RUN_PG など）は、試作機の代わりが「もう済んでいる」と答えるので止まらない。
- 変えたら 3 種類（`pico`、`xiao`、`skjar`）ともビルドする。

### Vial

PC で [Vial](https://get.vial.today/) を開くと、SKJAR が出る（USB のシリアル番号の `vial:f64c2b3c` で見つける）。キーの並びは [vial.json](vial.json)（build.rs が圧縮して埋め込む）で、物理キー 42 個と、その下に画面のタッチキー 24 個（2 段 × 12）を並べた。モードを切り替える 11 行目（[src/keymap.rs](src/keymap.rs)）は、消されるとモードが切り替わらなくなるので載せていない。

- **鍵：** マトリクスのテストなど一部の操作は、上の段の両端（Tab と `-`）を同時に押して鍵を開けてから。キーの割り当ての変更には鍵は要らない。
- **保存：** 変えたキーマップはフラッシュの 8 セクタ（32 KB。VialRGB の設定の手前）に残り、書き換え（UF2）をしても消えない。2026-12-25 までは 2 セクタで、432 キー分が入りきらず、変えたキーが電源を切ると元に戻っていた。
- **keymap.rs の初期値：** フラッシュに保存がある間は、keymap.rs を変えて書き込んでも反映されない。RMK がビルドし直されたとき（RMK のビルドのたびに変わる番号が保存と合わなくなったとき）だけ、保存を消して初期値に戻る。初期値に戻すときは `cargo clean -p rmk` してからビルドする（Vial で変えた分は消える）。
- **タッチキーの表示：** Vial でタッチキーを変えると、0.3 秒後に RP2040 が `TKL` を送り直し、画面のキーの文字も変わる（[src/vial.rs](src/vial.rs) が Vial の要求を見て、[src/cm0_link.rs](src/cm0_link.rs) が送る）。
- **XIAO RP2040 で試すとき：** マトリクスは 3 × 3 だけだが、Vial にはすべてのキーが出る。変えたキーのうち、XIAO で押せるのは 9 キー（上の「XIAO RP2040 で試すとき」の表）。

### ビルドと書き込み

```sh
rustup target add thumbv6m-none-eabi
cargo install elf2uf2-rs
cargo build --release                                          # Pico 用（初期値）
cargo build --release --no-default-features --features xiao    # Seeed Studio XIAO RP2040 用
cargo build --release --no-default-features --features skjar   # SKJÁR の基板用
elf2uf2-rs target/thumbv6m-none-eabi/release/skjar-rp2040 target/skjar-rp2040.uf2   # ドラッグして書く UF2
```

BOOTSEL を押しながら USB につなぎ、`cargo run --release` で書き込む（`elf2uf2-rs -d` が UF2 に変えてコピーする）。書き込んだあとは、USB の仮想シリアル（COM ポート）にログが出る。

### Pico と Pi Zero 2 W のつなぎ方

Pico は、SKJÁR のピンを並べ替える（2026-11-17）前の並びのまま試す（新しい並びは GPIO23〜25 を使うが、Pico では外に出ていない）。キーマトリクスは GPIO0〜12、`KB_INT` は GPIO13、キーの RGB は GPIO14 / 15、UART は GPIO16 / 17。I²C は I2C1 の GPIO26 / 27 を使う。

| 信号 | Pico | Pi Zero 2 W | 備考 |
|---|---|---|---|
| `KB_SDA` | GP26（31 番ピン） | GPIO23（16 番ピン） | 4.7 kΩ で Pi の 3.3V へ |
| `KB_SCL` | GP27（32 番ピン） | GPIO24（18 番ピン） | 4.7 kΩ で Pi の 3.3V へ |
| `KB_INT` | GP13（17 番ピン） | GPIO25（22 番ピン） | 10 kΩ で Pi の 3.3V へ |
| `RP_TXD` | GP16（21 番ピン） | GPIO15 / RXD（10 番ピン） | 1 kΩ を直列に入れる（下記） |
| `RP_RXD` | GP17（22 番ピン） | GPIO14 / TXD（8 番ピン） | |
| GND | GND | GND | |

- プルアップは Pi の 3.3V（1 番ピン）へつなぐ。SKJÁR と同じく、Pico 側の内部プルアップは使わない。
- キーは、列（COL、出力）と行（ROW、入力）をジャンパー線でつなぐと押したことになる。たとえば COL1（GP4）と ROW0（GP12）で `Q`。ダイオードを入れるなら、アノードを列、カソードを行に向ける。
- Pi 側の設定は [software/os/overlays/README.md](../../software/os/overlays/README.md) の「skjar-keyboard」と、[software/ui/README.md](../../software/ui/README.md) の「実機での設定」（UART）。
- UART は SKJÁR と同じ UART0（ピンは GPIO16 / 17。SKJÁR は GPIO0 / 1）。SKJÁR では `RP_TXD` を CM0 の 3.3V で動くバッファに通すが、試作にはないので、Pi の電源を切ったまま Pico を動かすときに流れ込む電流を 1 kΩ で抑える。
- タッチ UI と組み合わせて試すときは、Pi で `skjar-ui` を動かす（`--link /dev/serial0`）。UI がなくても、Pi で `python3 -c` などから `$SK,KEY,07,1E,1*9B` と `$SK,KEY,07,1E,0*9C` を送れば、「1」が入力される（CRC は [software/ui/tools/fake_rp2040.py](../../software/ui/tools/fake_rp2040.py) の `frame()` で作れる）。

### XIAO RP2040 で試すとき

Seeed Studio XIAO RP2040 は外に出ているピンが 11 本（D0〜D10）だけなので、`--features xiao` でビルドする。I²C は Pico と同じ GPIO26 / 27。割り込みと UART は別のピンに移し、キーマトリクスは 3 行 × 3 列（9 キー）だけを試す。抵抗とプルアップのつなぎ方は、上の Pico と同じ。

| 信号 | XIAO RP2040 | Pi（Zero 2 W / 4B） | 備考 |
|---|---|---|---|
| `KB_SDA` | D0（GPIO26） | GPIO23（16 番ピン） | 4.7 kΩ で Pi の 3.3V へ |
| `KB_SCL` | D1（GPIO27） | GPIO24（18 番ピン） | 4.7 kΩ で Pi の 3.3V へ |
| `KB_INT` | D2（GPIO28） | GPIO25（22 番ピン） | 10 kΩ で Pi の 3.3V へ |
| `RP_TXD` | D6（GPIO0、TX） | GPIO15 / RXD（10 番ピン） | 1 kΩ を直列に入れる |
| `RP_RXD` | D7（GPIO1、RX） | GPIO14 / TXD（8 番ピン） | |
| GND | GND | GND | |

キー（列と行をジャンパー線でつなぐと押したことになる。ダイオードを入れるなら、アノードを列、カソードを行に向ける）：

| | COL1：D9（GPIO4） | COL2：D10（GPIO3） | COL5：D8（GPIO2） |
|---|---|---|---|
| **ROW2：D4（GPIO6）** | A ／ レイヤー 2 で Mute | S ／ レイヤー 2 で音量 − | G |
| **ROW4：D5（GPIO7）** | Z ／ レイヤー 2 で USER1（Keys タブ） | X ／ レイヤー 2 で USER2（Deck タブ） | B |
| **ROW6：D3（GPIO29）** | LGui | LAlt | Space ／ 押し続けるとレイヤー 2 |

- レイヤー 2 のキーは、D3 と D8 をつないだまま（レイヤー 2）、たとえば D4 と D9 に触れると Mute。2 か所を同時につないでも、行も列も違うので、ほかのキーは誤って押されない。
- 残りの行と列は、外に出ていない GPIO に割り当ててある（押されることはない）。2026-11-13 に、レイヤー 2（音量キー、USER キー）を試せるよう、2 行 × 4 列（Esc Q W E ／ Tab A S D）から変えた。
- キーの RGB（GPIO14 / 15）も外に出ていないので、XIAO では試せない。基板の RGB LED（GPIO11 / 12）と LED（GPIO16 / 17 / 25）は使わない。

## CM0 に電流を流し込まないための約束

CM0 は OFF になることがあるが、RP2040 は常に電源が入っている。CM0 につながるピンでは次を守る（理由は [docs/design-decisions.md](../../docs/design-decisions.md) の 3 章）。

- `KB_SDA` / `KB_SCL` / `KB_INT`（GPIO8 / 9 / 10）：High を出さない（`KB_INT` は出力値を 0 に固定し、出力の有効・無効の切り替えでオープンドレインを真似る）。内部プルアップを使わない（初期設定のプルダウンも切る）。
  - 試作のコードでは、`i2c_slave::Config` の `sda_pullup` / `scl_pullup` を false にし（embassy-rp の初期値は true）、`KB_INT` は `Flex` で出力値を Low にしたまま、出力と入力を切り替えている。
- `RP_RXD` / `CM0_RUN_PG`（GPIO1 / 5）：内部のプルを使わない。
- `CM0_HALT`（GPIO4）：内部プルダウンを使う（CM0 が OFF の間に線が浮かないように）。Low に引くだけなので CM0 に電流は流れ込まない。`CM0_RUN_PG` が High の間だけ見る。
- キーの RGB の電源を切っているときは、`RGB_DATA`（GPIO17）を Low にしておく。

## キーマトリクスの向き

ダイオードは列 → 行（COL2ROW）。RMK の COL2ROW は、列を順に High にして、行をプルダウンで読む（QMK とは逆で、QMK は行を Low にして列をプルアップで読む）。どちらも同じダイオードの向きで動く。
