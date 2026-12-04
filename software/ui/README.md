# ui

CM0 で動く専用のタッチ UI。[LVGL](https://lvgl.io/) 9.6（C）で作る（選んだ理由は [docs/design-decisions.md](../../docs/design-decisions.md) の 4 章）。X も Wayland も使わず、フレームバッファ（`/dev/fb0`）に直接描き、タッチは evdev から読む。

## いまの状態（試作）

| 機能 | 状態 |
|---|---|
| 画面：480 × 1920 のパネルを 90° 回して、1920 × 480 の横長で使う | 実装した。向き（90° か 270° か）は実機で決める |
| 割り付け：ヘッダー（80 px）に時計・タブのボタン・状態の札、下の面（400 px、物理キーに近い側）にタブの中身 | 実装した（[docs/design-decisions.md](../../docs/design-decisions.md) の 4 章） |
| タッチキー（Keys）：2 段 × 12 キー、160 px（18.32 mm）ピッチ。割り当ては RMK のキーマップの 7〜10 行目（レイヤーで変わり、Vial で変えられる） | 実装した。押した・離したを番号で送り（`TK`）、表示は RP2040 から届く割り当て（`TKL`）。マルチタッチで同時押しできる |
| タブ：上のボタンと、Vial の USER0〜3 キーで開く。キー入力で元のタブに戻る（戻らない / キーで開いたときだけ / いつでも。System タブで選ぶ） | 実装した |
| Widget strip（Keys タブのタッチキーの上、1920 × 80 px）：左右にスワイプして切り替える。None（初期値）と、System タブで有効にしたもの（ポモドーロ・タイマー、ニュースの電光掲示板、打鍵の速さ、天気） | 実装した（[src/widgets.c](src/widgets.c)。下の「Widget strip」）。Windows の窓で、スワイプ、タイマーの開始、ニュースが流れる、打鍵の速さ（標準入力の `ACT`）、天気の表示を確かめた |
| メディアキー（Media） | 実装した。割り当ては固定（`KEY`） |
| 隠し機能：ヘッダーの時計を 5 回叩くと、動画を全画面で流し、キーのライトも合わせて光らせる。叩くと止まる | 実装した（[src/movie.c](src/movie.c)）。動画は自分で用意して [tools/make_movie.py](tools/make_movie.py) で変換する（下の「隠し機能の動画」） |
| 見た目（試し）：背景の画像と、半透明のボタン・パネル（すりガラス風）。System タブの Look で Plain / Picture を選ぶ | 実装した。画像は `--background` の PNG か、なければ起動時に描くオーロラ風の絵 |
| トラックパッド（Pad）：1 本指で移動・叩いてクリック・叩いてすぐ動かしてドラッグ、2 本指でスクロール・叩いて右クリック、3 本指で叩いて中クリック、スクロールの帯、L / M / R ボタン | 実装した。UART の `PTR` / `WHEEL` で RP2040 に送る。実機（Linux）ではタッチパネルの evdev からマルチタッチを読む。実機のパネルでは未確認 |
| バックライトの明るさ（スライダー）と、RP2040 から届く上限 | 実装した |
| 無操作で画面を消す：触らず、打たずに 15 分（Media タブの「Screen off」で Never / 5 / 15 / 30 分）たったら、黒で覆い、バックライトを 0 にして、パネルの表示を止め（FBIOBLANK）、RP2040 に LCD の電源を切ってもらう（`LCD,0`）。キー（`ACT`、`USER`）か、画面を叩くと戻る（実機では、LCD の電源を切るとタッチも止まるので、キーで戻す）。戻すのに叩いた指は、離れるまで何も押さない。隠し機能の動画を流している間と、録画中は消さない | 実装した（[src/ui.c](src/ui.c) の「画面を消す」）。Windows の窓で、消える・`ACT` で戻る・叩いて戻る（叩いた指でタッチキーが押されない）を確かめた（2026-12-04）。実機では未確認 |
| サイバーデッキモードへ（System の Open console で UI を閉じる。コンソールで `skjar` と打つと戻る）、CPU のグラフ、RP2040 の UF2、電源を切る（System） | 実装した。UF2 と電源は長押し |
| Claude Code と Codex を使うアプリ（`skjar-agent`。タッチ UI とは別の実行ファイルで、コンソールから起動する）：PC のセッションの一覧、続きからの再開、プロンプトの送信、応答の表示、承認 | 実装した（[src/agent_main.c](src/agent_main.c)。下の「Claude Code と Codex（skjar-agent）」）。Windows の窓で、PC のブリッジにつないで、Codex のセッションの再開・送信・承認まで確かめた（2026-12-04）。aarch64 Linux 向け（fbdev）はコンパイルまで。実機と SSH 越しは未確認 |
| 打鍵練習のアプリ（`skjar-type`。タッチ UI とは別の実行ファイルで、コンソールから起動する）：決まった時間（15 / 30 / 60 / 120 秒）、流れてくる英単語を物理キーで打ち、WPM・Raw・正確さを出す | 実装した（[src/type_main.c](src/type_main.c)。下の「打鍵練習（skjar-type）」）。Windows の窓で起動し、画面の写し（`--snapshot`）で、打つ・間違いの表示・打ち直し・時間切れの結果・最高の記録を確かめた（2026-12-04）。aarch64 Linux 向け（fbdev）はコンパイルまで。実機では未確認 |
| 技適の表示とライセンス（System の「Regulatory & licenses」と、「PC につないで」のお知らせのボタン）：内蔵の CM0 の技適マーク・記号 R・番号（電磁的表示）と、ライセンス・出典の一覧と原文。天気のウィジェットに Open-Meteo の出典 | 実装した（[src/about.c](src/about.c)。[docs/design-decisions.md](../../docs/design-decisions.md) の 4 章）。Windows の窓で、開く・閉じる・項目を選ぶを確かめた。技適は CM0 の個体の表示とアンテナを現物で確かめた（2026-12-03）ので、「PROVISIONAL」は出さない |
| PC につないでいないとき（RP2040 から `USB,0`）に「Connect SKJAR to a PC」と Open console のボタンを重ねて出す。`--start boot` では、PC がなければ UI を出さずにコンソールへ | 実装した。標準入力の `USB,0` / `USB,1` で確かめた |
| RP2040 との UART（[docs/protocol.md](../../docs/protocol.md) の 1 章。形式は案） | 実装した。RP2040 側も [firmware/rp2040/](../../firmware/rp2040/) にある |
| 確認したこと | Windows の窓で起動し、画面とボタンが動く。レイヤーの切り替え、USER キーでタブを開く、`ACT` で戻るを、標準入力から確かめた。テスト 4 つは Windows で通る。aarch64 Linux 向け（fbdev）はコンパイルとリンクまで。実機と、Linux の SDL の窓はまだ |

- 記号のラベルは US 配列のもの。PC 側が JIS 配列だと、Shift を使う記号（`@` など）は別の文字になる。
- 文字は、ニュースの電光掲示板のほかは英数字だけ。LVGL の Montserrat には日本語の字形がない。電光掲示板だけ、日本語の TTF フォントを読んで描く（下の「Widget strip」）。
- いまは root で動かす（`/dev/fb0`、`/dev/input`、`/dev/serial0`、`/sys/class/backlight` と `poweroff` を使うため）。専用のユーザーに分けるのは後で。

## ファイル

| ファイル | 内容 |
|---|---|
| [src/main.c](src/main.c) | 起動、描画先（fbdev、SDL、Windows）、タッチ、メインループ |
| [src/ui.c](src/ui.c) | 画面の中身。タッチキーの既定の割り当て（RP2040 から届くまでの表示）もここ |
| [src/keylabel.c](src/keylabel.c) | キーの動作の符号（`TKL`）をキーの表示にする |
| [src/settings.c](src/settings.c) | 設定（元のタブに戻るか）の保存 |
| [src/background.c](src/background.c) | 背景の画像（PNG を読むか、オーロラ風の絵を描く） |
| [src/movie.c](src/movie.c) | 隠し機能の動画（再生、キーのライトの見本、音） |
| [src/icons.c](src/icons.c) | LVGL の記号にないアイコン（明るさの太陽、見た目のパレット、天気、技適マーク）を、起動時に描く |
| [src/link.c](src/link.c) | RP2040 との UART のやり取り |
| [src/serial_port.c](src/serial_port.c) | UART の線（Linux の tty、Windows の COM ポート） |
| [src/platform.c](src/platform.c) | 時刻と待ち（Linux と Windows） |
| [src/trackpad.c](src/trackpad.c) | トラックパッドの判定（指の数と重心から、動き・クリック・スクロール） |
| [src/touch_source.c](src/touch_source.c) | 触れている指をすべて読む（Linux の evdev のマルチタッチ。ほかは LVGL のポインタ） |
| [src/backlight.c](src/backlight.c) | `/sys/class/backlight` の明るさ |
| [src/sysinfo.c](src/sysinfo.c) | CPU・メモリ・温度 |
| [src/recorder.c](src/recorder.c) | 録画：台本どおりに UI を動かし、画面を 1 コマずつ ffmpeg に渡して動画にする（デモ動画用） |
| [src/about.c](src/about.c) | 技適の表示とライセンスの画面。他者のライセンスの原文は [src/licenses.inc](src/licenses.inc)（[tools/make_licenses.py](tools/make_licenses.py) が書く） |
| [src/type_main.c](src/type_main.c) | 打鍵練習のアプリ（`skjar-type`）の起動、描画先、メインループ |
| [src/agent_main.c](src/agent_main.c) | エージェントのアプリ（`skjar-agent`）の起動、描画先、メインループ |
| [src/agent_view.c](src/agent_view.c) | エージェントのアプリの画面（一覧、会話、承認） |
| [src/agent_link.c](src/agent_link.c) | ブリッジとの行のやり取り（[software/agent/protocol.md](../agent/protocol.md)） |
| [src/agent_proc.c](src/agent_proc.c) | ブリッジを子プロセスで動かす（パイプ。Linux と Windows） |
| [src/json.c](src/json.c) | 小さな JSON の読み書き（LVGL を使わない） |
| [src/practice.c](src/practice.c) | 打鍵練習の画面 |
| [src/typetest.c](src/typetest.c) | 打鍵練習の中身（単語、文章を作る、採点。LVGL を使わない） |
| [src/keys_source.c](src/keys_source.c) | 打鍵練習で、物理キーの文字を読む（Linux はキーボードの evdev、PC の窓は窓に打ったキー） |
| [src/widgets.c](src/widgets.c) | Widget strip（スワイプでの切り替え、ポモドーロ・タイマー、ニュースの電光掲示板、打鍵の速さ、天気） |
| [lv_conf.h](lv_conf.h) | LVGL の設定 |
| [tests/link_test.c](tests/link_test.c) | UART の行の組み立てと読み取りのテスト |
| [tests/trackpad_test.c](tests/trackpad_test.c) | トラックパッドの判定のテスト |
| [tests/keylabel_test.c](tests/keylabel_test.c) | キーの表示のテスト |
| [tests/typetest_test.c](tests/typetest_test.c) | 打鍵練習の採点のテスト |
| [tools/fake_rp2040.py](tools/fake_rp2040.py) | RP2040 の代わりに UART のやり取りをする道具（Linux 用） |
| [tools/make_movie.py](tools/make_movie.py) | 隠し機能の動画を作る（手元の動画 → .skm と .wav。ffmpeg を使う） |
| [tools/fetch_news.py](tools/fetch_news.py) | ニュースの見出しを RSS / Atom から取ってきて `news.txt` にする（Python の標準ライブラリだけ） |
| [tools/make_demo.py](tools/make_demo.py) と [tools/demo/](tools/demo/) | デモ動画を撮る（台本、見本の設定・ニュース・天気） |
| [tools/fetch_weather.py](tools/fetch_weather.py) | 天気を Open-Meteo から取ってきて `weather.txt` にする（Python の標準ライブラリだけ） |
| [tools/build_windows.py](tools/build_windows.py) | Windows 向けのビルド（zig を使う） |
| [tools/make_licenses.py](tools/make_licenses.py) | LVGL・フォントなどのライセンスの原文を `src/licenses.inc` にする（LVGL の版を上げたら走らせ直す） |

## ビルド

LVGL は CMake が取ってくる（`FetchContent`、v9.6.0）。

### 実機（CM0、または Pi Zero 2 W）で

```sh
sudo apt install build-essential cmake git pkg-config libevdev-dev
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
sudo cmake --install build --prefix /usr/local
```

512 MB のメモリでビルドが重いときは `-j2` にする。

### PC の窓で試す（Linux か WSL）

```sh
sudo apt install build-essential cmake git pkg-config libsdl2-dev
cmake -B build-sdl -DSKJAR_UI_BACKEND=sdl
cmake --build build-sdl -j
python3 tools/fake_rp2040.py          # 疑似端末のパスが出る
./build-sdl/skjar-ui --link /dev/pts/N
```

`fake_rp2040.py` に `pwr A 1.5A`、`blmax 100`、`layer 2`、`shutdown` などを打つと、UI の表示が変わる。タッチキーを押すと、届いた `KEY` が表示される。

### PC の窓で試す（Windows）

CMake も Visual Studio も要らない。Python と git があればよい。C コンパイラには zig（PyPI の `ziglang`）を使う。

```bat
py -m pip install ziglang
py tools/build_windows.py --test
build-windows\skjar-ui.exe
```

- 初回は LVGL を `.deps/lvgl` に取ってきて、全部をコンパイルする（数分）。2 回目からは変わったファイルだけ。
- 打鍵練習のアプリ（`build-windows\skjar-type.exe`）も一緒にできる（下の「打鍵練習（skjar-type）」）。
- エージェントのアプリ（`build-windows\skjar-agent.exe`）も一緒にできる（下の「Claude Code と Codex（skjar-agent）」）。
- 窓は 1920 × 480。画面に収まらないときは `--zoom 75` や `--zoom 50` で縮める（Windows の拡大率の設定には従わない）。
- RP2040 とはつながないので、送る行（`$SK,TK,...`、`$SK,PTR,...`）がコンソールに出る。タッチキーは、ファームの既定の割り当て（レイヤー 0〜2）で表示する。
- **RP2040 の代わりに、コンソールに行を打てる**（`--link -` のとき）。中身だけを打てば CRC は付け足す：
  - `LAYER,1` / `LAYER,2` / `LAYER,0`：レイヤーを切り替えたことにする（タッチキーの表示が変わる）
  - `USER,1,1`：USER1 キー（Pad を開く）を押したことにする。`USER,0,1` は Keys、`USER,2,1` は Media、`USER,3,1` は System
  - `ACT`：文字のキーを押したことにする（設定によって元のタブに戻る）
  - `USB,0`：PC が外れたことにする（「PC につないで」が出る）。`USB,1` で消える
  - `PWR,B,1.5A`、`BLMAX,100`、`OUT,PC` なども同じように打てる
- Pad タブはマウスで試せる。マウスは 1 本指で、**Shift を押しながら操作すると 2 本指、Ctrl を押しながらだと 3 本指**として扱う（2 本指のスクロールや右クリックを試すため）。Windows では LVGL のポインタ（1 本）しか読まないので、タッチ画面の PC でも 2 本指は Shift で代わりにする。
- USB シリアルの変換器で本物の RP2040 とつなぐときは `--link COM5` のように COM ポートを渡す。
- 電源を切るボタンは、PC で試すときは表示だけ（PC の電源は切らない）。
- CMake と MinGW / Visual Studio があれば、`cmake -B build-win` でもビルドできる（Windows では描画先が自動で `windows` になる）。

### テスト

```sh
ctest --test-dir build
```

## Widget strip

Keys タブの、ヘッダーとタッチキーの間の帯（1920 × 80 px）。ウィジェットを 1 つ出し、左右にスワイプして切り替える。

- **None**（何も出さない。初期値）の右に、System タブの「Widget strip」で有効にしたものが並ぶ（いくつでも選べる。`ui.conf` に `widgets=pomodoro,news` のように保存）。並びは輪になっていて、いちばん右から左へはらうと None に戻る（None から右へはらうと、いちばん右へ）。1 つも有効にしていなければ、スワイプしても何も起きない。
- 帯の中のボタンは、指で押した・離したをこの帯で決める。横に 40 px 動くとスワイプになり、ボタンは押されない。160 px 以上はらうと次のウィジェットへ移る。
- **Pomodoro：** 集中 25 分、休憩 5 分、4 回ごとに長い休憩 15 分。▶ / ⏸、⏭（次の区切りへ飛ばす）、⟳（最初から）。区切りが終わったら止めて待ち、画面に文字を出して、キーのライトを点滅させる（`LEDF`）。ほかのウィジェットやタブにしていても数え続ける。
- **Typing：** 打鍵の速さ。RP2040 の `ACT`（文字や機能のキーが押された）を数え、直近 15 秒の WPM（5 打鍵を 1 語）、今日の打鍵数と最高の WPM、直近 2 分のグラフ（1 本 5 秒）を出す。修飾キーやレイヤーキーは数えない。PC で試すときは、標準入力に `ACT` を続けて打つ。
- **Weather：** 設定のフォルダの `weather.txt` を読んで、いまの天気と気温、今日の最高・最低・降水確率、3 時間おきの 4 つ先まで、あしたを出す。30 秒ごとにファイルが変わったかを見る。
  - 天気は [tools/fetch_weather.py](tools/fetch_weather.py) で取ってくる（Open-Meteo。API キー不要、個人利用は無料）。実機では systemd のタイマーで 30 分ごと（[software/os/systemd/skjar-weather.timer](../os/systemd/skjar-weather.timer)）。
  - **場所：** ウィジェットの左（アイコン・気温・地名）を叩くと、都市の一覧（日本の 14 都市と、ソウル・台北・ロンドン・ニューヨーク）が出る。選んだ場所は `ui.conf` に `weather_city=Sapporo` のように覚え、`fetch_weather.py` が読む（選んでいなければ東京）。一覧にない場所は、`ui.conf` に英語の地名で書けば、一覧の最後に出る。
  - 選んだときは設定のフォルダに `weather.request` も書く。実機では [skjar-weather.path](../os/systemd/skjar-weather.path) がそれを見て、すぐに取り直す。Windows では UI が自分で `tools/fetch_weather.py` を動かす（PATH の `python`。exe の 1 つ上のフォルダの `tools/` を使う）。届くまでは「Waiting for the weather」と出し、選んでから 1 秒ごとにファイルを見る。60 秒たっても届かなければ、取れなかったこと（ネットや `fetch_weather.py` を確かめる）を出す。
  - `fetch_weather.py --city` や `--lat` / `--lon` で場所を決めて取ると、ウィジェットで選んだ場所より優先する。
- 最後に出していたウィジェットは `ui.conf` に `widget=weather` のように覚えておき、次の起動でもそれから出す。
- **News：** 設定のフォルダ（`ui.conf` と同じ所）の `news.txt` の見出し（1 行に 1 つ）を、右から左へ流し続ける。30 秒ごとにファイルが変わったかを見て読み直す。左の札の時刻は、`news.txt` を書いた時刻。
  - 見出しは [tools/fetch_news.py](tools/fetch_news.py) で取ってくる。初期値は NHK の主要ニュースの RSS。NHK の RSS は個人で使う範囲で。
  - **ジャンル：** 左の NEWS の札を叩くと、ジャンルの一覧（NHK の Top・Society・Culture・Science・Politics・Business・World・Sports と、BBC World）が出る。いくつでも選べて、Done で決める。選んだものは `ui.conf` に `news_feeds=nhk,nhk-society,bbc` のように覚え、`fetch_news.py` が読む。いくつも選んだときは、各ジャンルから 1 本ずつ順に取り、合わせて 40 本まで。
  - 選んだら、すぐに取り直す（天気の場所と同じ。実機は [skjar-news.path](../os/systemd/skjar-news.path) が `news.request` を見て、Windows は UI が `tools/fetch_news.py` を動かす）。`fetch_news.py --feed` で決めて取ると、ウィジェットで選んだものより優先する（一覧にない RSS / Atom の URL も書ける）。
  - **日本語は、電光掲示板だけ TTF のフォントで描く**（LVGL の Tiny TTF。起動時にフォントのファイルを丸ごと読む）。フォントは `--font` で渡すか、決まった場所を探す：実機（Linux）は IPA ゴシック（`sudo apt install fonts-ipafont-gothic`）か Noto Sans CJK（`fonts-noto-cjk`）、Windows は BIZ UDゴシック・游ゴシック・メイリオ。どれもなければ英数字のフォントで、ASCII の見出しだけを出す（`fetch_news.py --ascii` で、英語の見出しを ASCII にして書ける）。
  - 実機では systemd のタイマーで 15 分ごとに回す（[software/os/systemd/skjar-news.timer](../os/systemd/skjar-news.timer)）。
  - Windows で試すとき：

```bat
python tools/fetch_news.py
```

## 打鍵練習（skjar-type）

決まった時間、流れてくる英単語を物理キーで打って、速さと正確さを見るアプリ。タッチ UI（`skjar-ui`）とは別の実行ファイルで、タッチ UI と一緒にビルドされ、`cmake --install` で一緒に入る。

- **コンソール（サイバーデッキモード）から起動する。** タッチ UI からは System タブの「Open console」でコンソールに出て、ログインして打つ：

```sh
skjar-type
```

- 画面いっぱいに出る。**Esc**（か画面の Quit）で終わり、コンソールに戻る。タッチ UI に戻るには、コンソールで `skjar`。
- タッチ UI が出ている間は起動しない（同じ画面に 2 つ描かないように断る）。UI が出ている間、物理キーは PC に行っていて、CM0 には届かない。
- 上の段で時間（15 / 30 / 60 / 120 秒）を選ぶ（**← →** か、画面のボタン。打っている途中は ← → で変わらない）。最初の 1 打で時計が動き出し、時間が来たら結果を出す。
- 文章は 1 行の帯で、打つ位置（オレンジの線）は真ん中から動かない。線の左が打った文字（間違いは赤で、打つはずだった文字。空白の間違いは `_`）、右がこれから打つ文字。
- 1 打で 1 文字進む（間違えても進む）。**Backspace** で 1 文字戻って打ち直す。**Enter**（か New words）で、新しい文章にしてやり直す。
- 結果：
  - **WPM**：終わったときに合っている文字の数 ÷ 5 ÷ 分
  - **raw**：打った文字の数（間違いも含む）÷ 5 ÷ 分
  - **accuracy**：合っていた打鍵 ÷ すべての打鍵（あとで直しても、間違えた打鍵は数える）
- 終わると、文章の帯の場所にグラフが出る（横が時間で 1 秒ごと、縦が速さ）。Enter（か New words）で帯に戻る。
  - **WPM**（オレンジの線）：始めからそこまでの平均。右の端が結果の WPM
  - **raw**（灰色の線）：その前後 3 秒に打った文字の数から出した速さ（間違いも含む）
  - **errors**（赤い点）：間違えた秒
- 選んだ時間と、秒数ごとの最高の WPM（正確さが 80% 以上の回だけ）は、`ui.conf` と同じフォルダの `type.conf` に覚える（`time=30`、`best_30=62` のように。`--config <path>` で別のファイルにできる）。タッチ UI は root で動くので、ログインしたユーザーで動かす `skjar-type` とはフォルダが違う（`~/.config/skjar/type.conf`）。
- 単語はよく使う英単語の小文字だけで、記号・数字・大文字は出ない。
- キーは Linux のキーボード（evdev）から読み、動いている間は独り占めする（打った文字が起動元のシェルに入らないように）。そのため Ctrl+C では止まらない（Esc で終わる）。文字にするのは US 配列。
- `/dev/fb0`、`/dev/input/event*`、`/dev/tty1` を開くので、ユーザーが `video` と `input` のグループに入っていること（Raspberry Pi OS の最初のユーザーは入っている）。
- オプション：`--rotate`、`--fb`、`--touch`、`--vt`、`--zoom` はタッチ UI と同じ（下の「起動のオプション」）。`--snapshot <bmp>` は確認用で、少し打った画面（`--finished` を付けると時間切れの結果）を BMP に書いて終わる。`--record <mp4>` は紹介の動画用で、決まった打ち方（15 秒の回を 1 つ）で自分を動かし、画面を動画にして終わる（ffmpeg が要る）。
- **紹介の動画：** 本体のレンダリング（[docs/images/render.png](../../docs/images/render.png)）の画面に、`--record` の動画をはめ込む。`build-demo/type_render.mp4` と、動く WebP ができる（`build-demo/` は Git に入れない）。レンダリングの右側の光の映り込みは、文字が読めるように弱めて重ねる（`--glare 1.0` でレンダリングと同じ）。Python の numpy と Pillow が要る。

```bat
py tools\make_type_demo.py
```

- **Windows で試す：** 窓を選んで、PC のキーボードで打つ（日本語入力は切っておく）。

```bat
build-windows\skjar-type.exe --zoom 75
```

- 無操作で画面を消す機能はない（タッチ UI の機能なので）。出したまま放っておかない。

## Claude Code と Codex（skjar-agent）

PC で動く Claude Code と Codex を、SKJÁR から使うアプリ。エージェントの本体は PC で動き、このアプリは表示と入力だけを受け持つ（全体は [software/agent/](../agent/)）。`skjar-type` と同じく、タッチ UI とは別の実行ファイルで、一緒にビルドされ、`cmake --install` で一緒に入る。

- **コンソール（サイバーデッキモード）から起動する。** PC のブリッジを SSH で起動するので、先に PC の準備（[software/agent/README.md](../agent/README.md)）と、下の「CM0 の準備」を済ませておく：

```sh
skjar-agent
```

- **一覧の画面：** PC にあるセッションが新しい順に並ぶ（PC の CLI やデスクトップアプリで始めたものも出る）。
  - **Tab**（か画面のボタン）で Claude と Codex を切り替える。**↑ ↓** で選び、**Enter**（か Open）で続きから再開する。画面では、選んである行をもう一度叩いても開く。
  - **N**（か New）で新しいセッションを始める。作業フォルダは、選んであるセッションと同じフォルダ（左に名前が出る）。
  - **R** で読み直す（ブリッジが切れていたら、つなぎ直す）。**Esc**（か Quit）で終わり、コンソールに戻る。
- **会話の画面：** これまでのやり取り（新しいほうから 30 個）が出て、下の欄に打って **Enter**（か Send）で送る。
  - 応答は届いた分から出る。コマンドの実行やファイルの編集は、灰色の 1 行で出る（終わると印が付き、失敗は赤）。
  - **↑ ↓**（か指）で会話を上下に送る。上へ送ると、新しい行を追いかけるのをやめる（いちばん下に戻すと、また追いかける）。
  - **Esc**：ターンの途中なら止める（画面の Stop も同じ）。そうでなければ一覧に戻る。
- **承認：** コマンドの実行やファイルの変更の許可を求められると、右に枠が出る。**Y** 許可、**S** このセッションでは同じものを聞かない、**N** 拒否（画面のボタンでも）。枠が出ている間、ほかのキーは受けない。答えるまでターンは進まない。
- 打てるのは英数字と記号だけ（CM0 に日本語の入力はない）。表示は日本語も出す。日本語のフォント（TTF）を起動時に読む（`fonts-ipafont-gothic` など。Widget strip の News と同じ場所を探す。`--font <ttf>` か `agent.conf` の `font=` で指定できる）。見つからなければ、日本語は出ない。
- Markdown はそのまま出す（見出しや表の整形はしない）。
- キーは `skjar-type` と同じく evdev から読み、動いている間は独り占めする（Ctrl+C では止まらない。US 配列）。`video` と `input` のグループも同じ。
- オプション：`--rotate`、`--fb`、`--touch`、`--vt`、`--zoom` はタッチ UI と同じ。`--bridge <command>` はブリッジを起動するコマンド、`--config <path>` は設定のファイル。確認用：`--snapshot <bmp>` は画面を BMP に書いて終わる（`--demo <list|chat|approval>` を付けると、ブリッジにつながずに決まった場面を出す。付けなければ、つないで `--after <ms>` だけ動かしてから書く）。`--keys <keys>` は、キーを順に打ったことにする（`\n` Enter、`\t` Tab、`\e` Esc、`\u` `\d` ↑ ↓、`\w` 待つ）。

### CM0 の準備

1. PC に SSH の鍵で入れるようにする（パスワードを聞かれると、つながらない）。`~/.ssh/config` に PC を書いておくとよい：

   ```
   Host pc
       HostName 192.168.1.20
       User me
       BatchMode yes
       ServerAliveInterval 15
   ```

2. ブリッジを起動するコマンドを、`~/.config/skjar/agent.conf` に書く（`--bridge`、環境変数 `SKJAR_AGENT_BRIDGE` でもよい）：

   ```
   bridge=ssh pc skjar-agent-bridge
   ```

3. 日本語のフォントを入れる：

   ```sh
   sudo apt install fonts-ipafont-gothic
   ```

### Windows で試す

同じ PC のブリッジを、SSH を通さずに直接起動して試せる（窓を選んで、PC のキーボードで打つ。日本語入力は切っておく）：

```bat
build-windows\skjar-agent.exe --zoom 75 --bridge "node ..\agent\bridge\src\main.js"
```

## デモ動画

紹介用のデモ動画を、UI 自身に撮らせる。窓を撮るのではなく、UI が台本（[tools/demo/script.txt](tools/demo/script.txt)）どおりに動き、画面を 1 コマずつ ffmpeg に渡す。動画の中の時間は UI が自分で進めるので、マウスを使わず、何度撮っても同じ動画になる。

```bat
py tools/build_windows.py
py tools/make_demo.py
```

- `build-demo/` に 3 本できる（git の対象外）：`demo_16x9.mp4`（1920 × 1080。画面を真ん中に置き、上にタイトル、下に 1 行。`--title` / `--subtitle` で変える）、`demo_2.39.mp4`（1920 × 804、2.39:1。タイトルなしで、下に 1 行）、`demo_screen.mp4`（画面だけ、1920 × 480。編集の素材）。ffmpeg が要る。録画をそのままに枠の動画だけ作り直すときは `--reuse`。
- 台本は 1 行に 1 つ、`<秒> <命令> [引数]`。命令は、RP2040 から届いたことにする行（`link LAYER,1` など）、打鍵（`type 80 5.0`）、タッチキー、タブ、見た目、Widget strip のスワイプ、ポモドーロのボタン（一覧は [src/recorder.h](src/recorder.h)）。
- 設定・ニュース・天気は [tools/demo/](tools/demo/) の見本を使う（自分の設定は使わず、録画中は設定を保存しない）。ニュースは SKJÁR の紹介文、天気は作った値（公開する動画に、NHK の見出しや Open-Meteo のデータを映さないため）。隠し機能の動画も映さない。
- UI だけで撮るときは `skjar-ui --record out.mp4 --demo script.txt --config tools/demo/ui.conf`。

## 隠し機能の動画

ヘッダーの時計を続けて 5 回叩くと、動画が全画面で流れ、キーのライトも映像に合わせて光る。画面のどこかを叩くと止まる（始まって 1 秒は止まらない）。

- **動画は自分で用意する。** リポジトリには入れない（作品の著作権のため。`.skm` と `.wav` は `.gitignore` で外してある）。
- 手元の動画を [tools/make_movie.py](tools/make_movie.py) で変換する（ffmpeg が要る）。白黒の影絵のような動画が向いている。

```bat
py tools/make_movie.py 手元の動画.mp4 movie
```

- できた `movie.skm` と `movie.wav` を、設定と同じフォルダ（Windows：`%APPDATA%\skjar`、Linux：`~/.config/skjar`）に置くか、`--movie <path>.skm` で渡す。音は同じ名前の `.wav`（なければ映像だけ）。
- **スクリーンとキーボードを 1 枚の画面に見立てて、動画を上下に分けて映す。** 実物の位置関係（スクリーンの表示領域と、キーの位置）のとおりに、動画を枠（横はキーボードの幅、縦はスクリーンの上端からキーボードの下端まで）に重ねる。動画は全体が枠に収まるように合わせる（`--fit cover` なら枠を覆って、はみ出しを切る）。
  - 上（スクリーン）：表示領域にあたる部分を 960 × 240、4 段階の濃淡、30 fps で切り出し、縦横 2 倍にして画面いっぱいに出す。
  - 下（キーボード）：各キーの位置にあたる明るさ（16 段階）を、コマごとに UART の `LEDF` で RP2040 に送る。
  - RP2040 とつながっていないとき（PC で試すとき）は、左下にキーのライトの見本（42 キーの並び）を小さく重ねる。
- 音：Linux は `aplay`、Windows は PlaySound で鳴らす。音を鳴らし始めた時刻からの経過時間で、コマを決める。

## 実機での設定

1. OS の設定：[software/os/config.txt](../os/config.txt) を `/boot/firmware/config.txt` に入れる（使うオーバーレイは [software/os/overlays/](../os/overlays/) でビルドする）。
2. UART：`raspi-config` の Interface Options → Serial Port で、ログインシェルを「いいえ」、ハードウェアを「はい」にする。カーネルのログ（`console=serial0,115200`）は残してよい。UI は、ログが混ざった行を読み飛ばす。
3. 起動：[software/os/systemd/skjar-ui@.service](../os/systemd/skjar-ui@.service) と [software/os/bin/skjar](../os/bin/skjar) を入れ、`skjar-ui@boot` を有効にする（入れ方はユニットの先頭）。UI が動いている間は `getty@tty1` を止め、UI が tty1 をグラフィックモードにして、コンソールの文字が画面に出ないようにする。UI が終わると（Open console）、tty1 にログインのコンソールが戻る。

起動のオプション：

| オプション | 初期値 | 内容 |
|---|---|---|
| `--link <path>` | `/dev/serial0`（SDL と Windows では `-`） | RP2040 との UART（Windows では `COM5` など）。`-` なら開かずに、送る行を標準エラーに出す |
| `--rotate <0/90/180/270>` | 90（SDL と Windows では 0） | 画面の回転（fbdev のみ） |
| `--fb <path>` | `/dev/fb0` | フレームバッファ |
| `--touch <path>` | 自動で探す | タッチの evdev。探すときは、座標が絶対値のもの（タッチパネル）だけを使う |
| `--vt <path>` | `/dev/tty1` | グラフィックモードにする仮想端末。`-` で触らない |
| `--zoom <%>` | 100 | 窓の大きさ（SDL と Windows のみ） |
| `--background <png>` | 起動時に描くオーロラ風の絵 | 背景の画像（Look が Picture のとき）。1920 × 480 だと描き換えが軽い。ほかの大きさは画面を覆うように拡大・縮小する |
| `--movie <skm>` | 設定のフォルダの `movie.skm` | 隠し機能の動画 |
| `--config <path>` | Linux：`~/.config/skjar/ui.conf`、Windows：`%APPDATA%\skjar\ui.conf` | 設定のファイル（元のタブに戻るか、見た目、Widget strip に出すもの、画面を消すまでの秒数 `screen_off=900`。0 で消さない。試すときは `screen_off=10` のようにも書ける）。ニュースの `news.txt` と隠し機能の動画も、このファイルと同じフォルダから読む |
| `--font <ttf>` | 決まった場所を探す（上の「Widget strip」） | ニュースの電光掲示板の日本語のフォント（TTF / OTF / TTC。TTC は 1 つ目の書体） |
| `--start <boot/manual>` | `manual` | `boot`：電源を入れたときの起動。RP2040 から PC がつながっているかを 3 秒まで待ち、なければ UI を閉じてコンソールへ。`manual`：コンソールで `skjar` と打ったとき。PC がなければ「PC につないで」を出す |
| `--record <mp4>` と `--demo <script>` | なし | デモ動画を撮る（上の「デモ動画」）。撮り終えると終わる |
| `--no-poweroff` | SDL と Windows では常に有効 | 電源を切る要求を受けても、表示だけにする |

## 実機で確かめること

- パネルの向き（`--rotate`）と、タッチの向きが画面と合うか
- フレームバッファの色の深さ（16 か 32 ビット。LVGL が合わせる）と、描き換えの速さ。Pi 4B では初期値が 16 ビットで、Picture のグラデーションに縞が出た。`cmdline.txt` に `video=DSI-1:480x1920-32@60` を足して 32 ビットにすると消え、動きも滑らかなまま（2026-11-12）。CM0 で 32 ビットのときの速さは未確認
- バックライトのデバイスの名前と、`max_brightness`
- 打鍵練習のアプリ（`skjar-type`）：コンソールから起動して打てるか、終わるとコンソールが戻るか（[docs/open-items.md](../../docs/open-items.md)）
- エージェントのアプリ（`skjar-agent`）：SSH 越しにブリッジにつながるか、日本語が出るか、長い応答で描画が遅れないか（[docs/open-items.md](../../docs/open-items.md)）
- 無操作で画面を消したあと、戻るか（FBIOBLANK、LCD の電源の入れ直し、タッチパネル。[docs/open-items.md](../../docs/open-items.md)）
- CPU の負荷（1920 × 480 を回して描くので、ソフトウェアの回転が重くないか）
- タッチパネルのマルチタッチ（evdev で `ABS_MT_SLOT` が出るか、何本まで取れるか）と、Pad の指の座標が画面と合うか
- トラックパッドの速さ・加速・スクロールの量（`trackpad.c` の先頭の定数）
- 背景の画像（Look が Picture）のときの描き換えの速さ。キーを押すたびに、背景ごと重ねて描き直す（画面を回して描くので、Plain より重い）
