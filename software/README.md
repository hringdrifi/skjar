# software

CM0（Linux）側のソフトウェア。ライセンスは [MIT](../LICENSES/MIT.txt)（[apps/doom/](apps/doom/) だけ [GPL-2.0-or-later](../LICENSES/GPL-2.0-or-later.txt)）。

| フォルダ | 内容 |
|---|---|
| [ui/](ui/) | 専用 UI（タッチ UI、`skjar-ui`） |
| [deck/](deck/) | タッチ UI の Deck タブ（Stream Deck のようなボタン）と、OpenDeck か Companion をつなぐ、PC のブリッジと決まり |
| [apps/](apps/) | コンソールか、タッチ UI の Apps タブから起動するアプリ。1 つずつフォルダに分ける（下） |
| [system/](system/) | タッチ UI の System タブから起動する別アプリ（下の「System タブから起動するアプリ」） |
| [common/](common/) | タッチ UI とアプリが共有するコード（[src/](common/src/)：時刻と待ちの `platform.c`、設定のフォルダの `settings.c`、物理キーを読む `keys_source.c`、RP2040 との UART の `link.c` と `serial_port.c`、マイクを読む `mic.c`、System タブの Look の見た目（スキンの `skin.c`、字の `fonts.c`、背景の絵の `background.c`））と、LVGL の設定（[lv_conf.h](common/lv_conf.h)） |
| [CMakeLists.txt](CMakeLists.txt)、[tools/build_windows.py](tools/build_windows.py) | ビルド（下） |
| [os/](os/) | OS の設定とイメージを作るスクリプト |

## コンソールから起動するアプリ（apps/）

- `apps/<名前>/` に 1 つずつ置く。実行ファイルは `skjar-<名前>`、設定は `~/.config/skjar/<名前>.conf`。
- そのアプリに関わるものは、全部そのフォルダに入れる（CM0 側の `src/`・`tests/`、README、PC 側の相方やプロトコルがあればそれも）。
- タッチ UI やほかのアプリと共有するコードは [common/](common/) に置く。アプリが [ui/](ui/) のソースを使うことはしない（共有したくなったら、common/ へ移す）。
- **タッチ UI の Apps タブに出すには、登録ファイル `apps/<名前>/<名前>.app` を置く。** 名前・説明・起動するコマンドを書く（項目は [ui/src/applist.h](ui/src/applist.h)。例は [apps/type/type.app](apps/type/type.app)）。ビルドとインストールが 1 つのフォルダに集め、UI はそれを読むだけなので、UI は書き換えない。UI から起動したときの動き（終わったら UI に戻る、動かすユーザー）は [ui/README.md](ui/README.md) の「Apps タブ」。
- ビルドの設定は、アプリのフォルダの `CMakeLists.txt` に書く（下の「ビルド」が取り込む）。例外は [apps/doom/](apps/doom/)：LVGL を使わず、取得した Crispy Doom を自分の `build.sh` でビルドする（ライセンスも GPL-2.0-or-later）。

| アプリ | 内容 |
|---|---|
| [apps/agent/](apps/agent/) | `skjar-agent`：PC で動く Claude Code と Codex を使う（PC 側のブリッジとプロトコルも、このフォルダ） |
| [apps/cave/](apps/cave/) | `skjar-cave`：1 ボタンの洞窟のゲーム（押している間は上がり、離すと落ちる） |
| [apps/doom/](apps/doom/) | `skjar-doom`：Doom（Crispy Doom にパッチを当ててパネルで動かす。GPL-2.0-or-later） |
| [apps/morse/](apps/morse/) | `skjar-morse`：モールス信号の音響送受信、電鍵、送受信練習、USB 入力 |
| [apps/muse/](apps/muse/) | `skjar-muse`：Meta の個人エージェント Muse と話す（Muse Gadget SDK を通す） |
| [apps/neko/](apps/neko/) | `skjar-neko`：部屋でくつろぐドット絵の子猫。キーを押すと鳴く（キーボードモードで動く。PC で打ちながら鳴く） |
| [apps/noise/](apps/noise/) | `skjar-noise`：騒音計（内蔵のマイクで、まわりの音を dB(A) で測る。最大・最小・Leq と 2 分のグラフ） |
| [apps/recorder/](apps/recorder/) | `skjar-recorder`：録音（マイクで録って `.wav` に保存し、一覧から鳴らす・消す） |
| [apps/rogue/](apps/rogue/) | `skjar-rogue`：ドット絵のローグライク（溶岩洞を 10 階まで降り、残り火の石を持ち帰る。松明や火鉢の明かりで照らす） |
| [apps/run/](apps/run/) | `skjar-run`：横スクロールのランナー（パフィンが岩を跳び越え、カモメの下をくぐる） |
| [apps/term/](apps/term/) | `skjar-term`：ターミナル（SSH でほかの機械に入るか、CM0 のシェルを、日本語・256 色・遡って見られる画面で使う。tty1 のコンソールは日本語を出せないため） |
| [apps/tune/](apps/tune/) | `skjar-tune`：楽器のチューナー（マイクで聴き、音名とずれを、オーディオ機器のパネルふうの画面に針のメーターで見せる） |
| [apps/type/](apps/type/) | `skjar-type`：打鍵練習（決まった時間、英単語を打って WPM と正確さを見る） |
| [apps/write/](apps/write/) | `skjar-write`：ワープロ（ローマ字からのかな漢字変換で日本語を書き、Markdown のファイルに保存する。見出しや太字は画面でそれらしく見える） |

## System タブから起動するアプリ（system/）

OS の設定を変えるものなど、アプリというより UI の機能に近いものは、別の実行ファイルにして `system/<名前>/` に置き、タッチ UI の System タブのボタンから起動する。

- 置き方・実行ファイルの名前・ビルドは apps/ と同じ（`system/<名前>/` に `CMakeLists.txt` があれば取り込む。Windows は `APP_LIST` に `"root": SYSTEM` で 1 行）。
- Apps タブには出さないので、登録ファイル（`.app`）は作らない。ボタンと、起動するアプリ（`app_entry_t`）は UI の側に書く（[ui/src/main.c](ui/src/main.c) の `wifi_app`）。起動のしかたは Apps タブと同じで、終わると UI は System タブで出直す（`--tab system`）。

| アプリ | 内容 |
|---|---|
| [system/wifi/](system/wifi/) | `skjar-wifi`：Wi-Fi の接続先を変える（一覧から選んでつなぐ、パスワードを打つ、保存した接続を消す。NetworkManager の `nmcli`。root で動かす） |
| [system/drp/](system/drp/) | `skjar-drp`：サイバーデッキモードの間、Port B を DRP（USB ホストにもなる）にする。**ボタンはなく**、tty1 がコンソールの間 systemd が動かす（os/systemd/skjar-drp.service）。Linux だけなので Windows の `APP_LIST` には入れない（テストは CMake の ctest で走る） |

### キーボードモードで動くアプリ

ふつうのアプリはサイバーデッキモードで動く（コンソールから起動するので、物理キーは CM0 に届く）。動いている間もキーを PC に送りたい（PC で打ちながら画面に何か出す）アプリは、タッチ UI と同じく RP2040 に「出ている」と知らせる（[docs/protocol.md](../docs/protocol.md) の 2.6）。例は [apps/neko/](apps/neko/)。

- [common/src/link.c](common/src/link.c) を使う。`link_set_touch_keys(false)` のあと `link_open("/dev/serial0", …)` で `HELLO,0` を送り、`link_poll` を 10 ms ごとに呼ぶ（1 秒ごとの `ALIVE,<seq>,0`）。終わるときは `link_send_bye()`。落ちても、`ALIVE` が 3 秒途切れればキーはコンソールに戻る。
- タッチキーは出さない前提（`0`）。RP2040 は既定のレイヤーを 3（物理キーだけで全部打てる配列）にする。
- キーの中身は届かない。届くのは「何か打たれた」（`activity`、`ACT`）と「Enter が押された」（`enter`、`ACT,ENT`）と「そのほかのキーが押された」（`other_key`。修飾キーとレイヤーキーの `ACT,MOD`、メディアキーなどの `ACT,AUX`）だけ。
- PC がつながっていないと、RP2040 はキーを CM0 に送る（`OUT,CM0`）。そのときはキーを `keys_source.c` で自分で読む（読まないと、起動元のシェルにたまる）。
- UART はタッチ UI と同時には開けない。フレームバッファのロック（skjar-type と同じ）で、UI が出ている間は起動しない。
- ユーザーが `dialout` のグループに入っていること（`/dev/serial0`。Raspberry Pi OS の最初のユーザーは入っている）。

## ビルド

タッチ UI とアプリ（doom を除く）は、このフォルダから 1 本でビルドする（CM0 で LVGL を何度もコンパイルしないため）。

- **CMake（実機、Linux / WSL の窓）：** [CMakeLists.txt](CMakeLists.txt) が LVGL を用意して、[ui/](ui/) と、`CMakeLists.txt` のある `apps/<名前>/` を全部取り込む（アプリを足すときに、ここを書き換えなくてよい）。実行ファイルはビルドのフォルダの直下にできる。

  ```sh
  cmake -B build -DCMAKE_BUILD_TYPE=Release
  cmake --build build -j4
  sudo cmake --install build --prefix /usr/local
  ```

  Apps タブの登録ファイル（`apps/*/*.app`）は、ビルドのフォルダの `apps/` と、インストール先の `share/skjar/apps/` に集まる。

- **Windows の窓：** [tools/build_windows.py](tools/build_windows.py)（CMake も Visual Studio も要らない）。`build-windows\` に `skjar-ui.exe`、`skjar-<名前>.exe`、テストの exe ができる。アプリを足すときは、スクリプトの `APP_LIST` に 1 行足す。登録ファイルは `build-windows\apps\` に集まる。

  ```bat
  py tools\build_windows.py --test
  ```

必要なものと、描画先の選び方、試し方は [ui/README.md](ui/README.md) の「ビルド」。
