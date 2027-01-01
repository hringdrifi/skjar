# ui

CM0 で動く専用のタッチ UI。[LVGL](https://lvgl.io/) 9.6（C）で作る（選んだ理由は [docs/design-decisions.md](../../docs/design-decisions.md) の 4 章）。X も Wayland も使わず、DRM / KMS に直接描き（バッファを 2 枚持ち、垂直帰線で入れ替えるので、動画でもティアリングしない。使えなければフレームバッファ `/dev/fb0` に描く）、タッチは evdev から読む。

## いまの状態（試作）

| 機能 | 状態 |
|---|---|
| 画面：480 × 1920 のパネルを 90° 回して、1920 × 480 の横長で使う | 実装した。向き（90° か 270° か）は実機で決める |
| 割り付け：ヘッダー（80 px）に時計・タブのボタン・状態の札、下の面（400 px、物理キーに近い側）にタブの中身 | 実装した（[docs/design-decisions.md](../../docs/design-decisions.md) の 4 章） |
| タッチキー（Keys）：2 段 × 12 キー、160 px（18.32 mm）ピッチ。割り当ては RMK のキーマップの 7〜10 行目（レイヤーで変わり、Vial で変えられる） | 実装した。押した・離したを番号で送り（`TK`）、表示は RP2040 から届く割り当て（`TKL`）。マルチタッチで同時押しできる |
| タブ：上のボタンと、Vial の USER0〜4（Deck は USER6）キーで開く。キー入力で Keys タブに戻る（System タブの Back on typing で Never / Peek / Always。Peek は、USER キーか Swipe to pad で一時的に開いたタブだけ戻る。`ui.conf` の `return_mode=peek`。前の名前の `key` も読む） | 実装した |
| Swipe to pad（System タブで Off / Stay / Return。初期値は Off、`ui.conf` の `swipe_pad=stay` か `return`）：Stay と Return の間、タッチキーは離したときに打つ。動かさずに 0.4 秒載せ続けると長押しとみなし、そこで押して、指を離すまで押したままにする（PC のキーリピートや、長押しで別の働きをするキーが使える。長押しになったあとは指を動かしても Pad へ移らない）。触れたまま指を動かす（40 px）と、打たずに Pad タブへ移り、その指でそのままカーソルを動かせる。Stay は Pad タブに残り、Return は、パッドを触らないまま 1.5 秒たつと Keys タブに戻る。物理キーで文字を打ったときに戻るかは Back on typing で決まる（スワイプで開いた Pad は Peek に数える） | 実装した（[src/keytap.c](src/keytap.c)）。判定はテスト（`keytap-test`）で、Pad へ移ってカーソルが動くところは Windows の録画（台本の `finger`）で確かめた（2026-12-07）。実機のタッチパネルでは未確認。長押し（2026-12-10）は、判定をテストで、送る行（`TK` の押す・離す 1 組）を Windows の録画で確かめ、Pi 4B と 8.8 インチのタッチパネルで、長押しで PC に連続入力できることを確かめた（2026-12-10） |
| Widget strip（Keys タブのタッチキーの上、1920 × 80 px）：左右にスワイプして切り替える。None（初期値）と、System タブで有効にしたもの（ポモドーロ・タイマー、ニュースの電光掲示板、打鍵の速さ、天気） | 実装した（[src/widgets.c](src/widgets.c)。下の「Widget strip」）。Windows の窓で、スワイプ、タイマーの開始、ニュースが流れる、打鍵の速さ（標準入力の `ACT`）、天気の表示を確かめた |
| Deck：PC の OpenDeck か Bitfocus Companion のボタン（12 列 × 2 段）を画面から押す | 実装した（2026-12-31、OpenDeck は 2027-01-01。Windows の窓で確かめた。実機では未確認）。使い方は [../deck/](../deck/) |
| メディアキー（Media） | 実装した。割り当ては固定（`KEY`） |
| CM0 で音楽を鳴らす（Media タブの「PC / SKJAR」。初期値は PC）：SKJAR にすると、同じボタン（前・再生 / 一時停止・停止・次・消音・音量）が、SD カードのフォルダ（`~/Music`）の曲を操作する。ほかのタブで打っている間も鳴り続ける | 実装した（[src/music.c](src/music.c)、[src/music_player.c](src/music_player.c)。下の「CM0 で音楽を鳴らす」）。曲の並びと状態はテスト（`music-test`）で、Windows では ffplay で、再生・一時停止・次の曲・曲が終わると次へ・停止と、画面の表示（録画。台本の `media`）を確かめた（2026-12-07）。実機の側（ffmpeg → aplay、amixer の音量）は aarch64 向けのコンパイルまでで、動かしていない |
| キーの音（Media タブの「Key sound」。押すたびに 切 → Clack → Thock → Snap。初期値は切、`ui.conf` の `key_sound=clack` など）：キーを打つと、CM0 がタイプライターのような音を鳴らす。Enter はベルが付く（隣の「Enter bell」で、ほかのキーと同じ音にもできる。`enter_bell=off`） | 実装した（[src/keysound.c](src/keysound.c)。下の「キーの音」）。音を作るところはテスト（`keysound-test`）で、ボタンと、画面のキーを押して鳴るところは Windows で確かめた（2026-12-08）。実機では動かして確かめていない（aarch64 向けのコンパイルまで） |
| 隠し機能：ヘッダーの時計を 5 回叩くと、動画を全画面で流し、キーのライトも合わせて光らせる。叩くと止まる | 実装した（[src/movie.c](src/movie.c)）。動画（mp4 など）は自分で用意する（下の「隠し機能の動画」） |
| 見た目（試し）：背景の画像と、半透明のボタン・パネル（すりガラス風）。System タブの Look で Plain / Glass を選ぶ（`ui.conf` の `look=glass`。前の名前の `look=picture` も読む） | 実装した。画像は `--background` の PNG か、なければ起動時に描くオーロラ風の絵 |
| 見た目 Steam（スチームパンク風）：真鍮と銅のボタン、焦げ茶の板、噛み合った歯車の背景。System タブの Look で選ぶ（`ui.conf` の `look=steam`） | 実装した（[common/src/skin.c](../common/src/skin.c)。色と形は LVGL の既定のテーマに重ねるスキン、歯車は初めて出すときに [common/src/background.c](../common/src/background.c) が描く）。Windows の録画で、4 つのタブ、Widget strip、場所を選ぶ画面、Regulatory & licenses の画面と、Plain / Glass に戻しても元の見た目になることを確かめた（2026-12-07）。実機での描く速さ（ボタンのグラデーション）は未確認 |
| 見た目 Sport（スポーツカーの内装風）：黒地に白と赤。ピアノブラックのキー、選んでいるものは白、押すと動くボタンは赤、カーボン織りの背景、ヘッダーの下に赤いライン 1 本。System タブの Look で選ぶ（`ui.conf` の `look=sport`） | 実装した（Steam と同じスキンの仕組み）。Windows の録画で、4 つのタブ、Widget strip、場所を選ぶ画面と、ほかの見た目との行き来を確かめた（2026-12-07）。実機では未確認 |
| 見た目 Cyber（サイバーパンクのコンソール風）：黒に近い紺の地に、ネオンの水色の縁と字。選んでいるものは水色、押すと動くボタンは桃色の縁で、縁の外に光がにじむ。押している間は、キーやボタンが水色に光る（ほかの見た目は暗くなる。地が黒に近いので、暗くしても見分けられないため）。角はほとんど丸めない。背景は地平線へ狭まる桃色の床の格子、走査線、まばらな光る点。ヘッダーの下に水色のライン 1 本。System タブの Look で選ぶ（`ui.conf` の `look=cyber`） | 実装した（Steam と同じスキンの仕組み）。Windows の録画で、5 つのタブ、Widget strip と、Steam / Plain に戻すと元の見た目になることを確かめた（2026-12-10）。実機での描く速さ（光のにじみ）は未確認 |
| 見た目 Term（古い CRT 端末の画面風）：黒に近い緑がかった地に、ミント色の蛍光体の細い枠と字。選んでいるものはミント色で塗りつぶして字を黒く、押すと動くボタンはアンバーの枠と字。押している間は、ミント色に光る。時計、Media の曲名、Typing の WPM の数字もアンバー（差し色）。角は丸めない。背景は走査線とざらつき、四隅が暗いブラウン管の地。ヘッダーの下にミント色のライン 1 本。字はドットのフォント。System タブの Look で選ぶ（`ui.conf` の `look=term`） | 実装した（Steam と同じスキンの仕組み）。Windows の録画で、5 つのタブと Widget strip を確かめた（2026-12-10）。字は LVGL に入っているドットのフォント unscii_8 を縦長に拡大したもの（[common/src/fonts.c](../common/src/fonts.c)。アイコンは Montserrat のまま）で、Plain に戻すと Montserrat に戻ることも確かめた。実機では未確認 |
| トラックパッド（Pad）：1 本指で移動・叩いてクリック・叩いてすぐ動かしてドラッグ、2 本指でスクロール・間を広げる / 狭めるとズーム（Ctrl ＋ ホイール）・叩いて右クリック、3 本指で叩いて中クリック、スクロールの帯、L / M / R ボタン | 実装した。UART の `PTR` / `WHEEL` で RP2040 に送る。実機（Linux）ではタッチパネルの evdev からマルチタッチを読む。2 本指のピンチのズームは実機で動いた（2026-12-25） |
| バックライトの明るさ（スライダー）と、RP2040 から届く上限 | 実装した |
| 無操作で画面を消す：触らず、打たずに 15 分（Media タブの「Screen off」で Never / 5 / 15 / 30 分）たったら、黒で覆い、バックライトを 0 にして、パネルの表示を止める（DRM の DPMS。`--drm off` のときは FBIOBLANK）。LCD の電源は切らない（2026-12-29 から。切ると戻らないことがある）。どのキー（`ACT`、`USER`。2026-12-29 から修飾キーなどの `ACT,MOD` / `ACT,AUX` も）でも、画面を叩いても戻る。戻すのに叩いた指は、離れるまで何も押さない。隠し機能の動画を流している間と、録画中は消さない | 実装した（[src/ui.c](src/ui.c) の「画面を消す」）。Windows の窓で、消える・`ACT` で戻る・叩いて戻る（叩いた指でタッチキーが押されない）を確かめた（2026-12-04）。基板で、消えたあと修飾キーで戻ることを確かめた（2026-12-29）。長時間の放置のあとに毎回戻るかは、使いながら見る |
| System タブの並び：左から 4 つの列。Cyberdeck mode の Open console（上）と CPU のグラフとメモリ（下）、画面（Look、Widget strip）、入力（Back on typing、Swipe to pad。同じ高さ）、本体（Wi-Fi、Regulatory & licenses、RP2040 UF2、Power off。電源は右下の隅）。列の間は 24 px、箱の間は 12 px | 実装した（[src/ui.c](src/ui.c) の `create_system_panel`）。Windows の録画で、6 つの見た目を確かめた（2026-12-10）。実機では未確認 |
| サイバーデッキモードへ（System の Open console で UI を閉じる。コンソールで `skjar` と打つと戻る）、CPU のグラフ、RP2040 の UF2、電源を切る（System） | 実装した。UF2 と電源は長押し |
| Wi-Fi の接続先（System の「Wi-Fi」）：別アプリ [skjar-wifi](../system/wifi/) を、Apps タブのアプリと同じく UI を手放して動かす（root のまま）。終わると System タブで出直す。`skjar-wifi` が見つからなければボタンを薄くする | 実装した。Windows の窓で、ボタンを叩く → skjar-wifi が出る → 閉じる → UI が System タブで出直す、を確かめた（2026-12-09）。PC がないときは「PC につないで」のお知らせが System タブを覆うので、開けない |
| アプリの起動（Apps）：コンソールから起動するアプリ（[apps/](../apps/)）のタイルを叩くと、UI を手放してそのアプリを動かし、終わると UI に戻る。「PC につないで」のお知らせからも開ける | 実装した（下の「Apps タブ」）。Windows の窓で、タイルを叩く → UI の窓が閉じてアプリが出る → アプリを閉じる → UI が Apps タブで出直す、を確かめた（2026-12-07）。実機（Linux）の側はコンパイルまでで、動かしていない |
| 技適の表示とライセンス（System の「Regulatory & licenses」と、「PC につないで」のお知らせのボタン）：内蔵の CM0 の技適マーク・記号 R・番号（電磁的表示）と、ライセンス・出典の一覧と原文。天気のウィジェットに Open-Meteo の出典 | 実装した（[src/about.c](src/about.c)。[docs/design-decisions.md](../../docs/design-decisions.md) の 4 章）。Windows の窓で、開く・閉じる・項目を選ぶを確かめた。技適は CM0 の個体の表示とアンテナを現物で確かめた（2026-12-03）ので、「PROVISIONAL」は出さない |
| PC につないでいないとき（RP2040 から `USB,0`）に「Connect SKJAR to a PC」と Open console のボタンを重ねて出す。`--start boot` では、PC がなければ UI を出さずにコンソールへ | 実装した。標準入力の `USB,0` / `USB,1` で確かめた |
| RP2040 との UART（[docs/protocol.md](../../docs/protocol.md) の 1 章。形式は案） | 実装した。RP2040 側も [firmware/rp2040/](../../firmware/rp2040/) にある |
| 確認したこと | Windows の窓で起動し、画面とボタンが動く。レイヤーの切り替え、USER キーでタブを開く、`ACT` で戻るを、標準入力から確かめた。テスト 3 つは Windows で通る。aarch64 Linux 向け（fbdev）はコンパイルとリンクまで。実機と、Linux の SDL の窓はまだ |

- 記号のラベルは US 配列のもの。PC 側が JIS 配列だと、Shift を使う記号（`@` など）は別の文字になる。
- 文字は、ニュースの電光掲示板のほかは英数字だけ。LVGL の Montserrat には日本語の字形がない。電光掲示板だけ、日本語の TTF フォントを読んで描く（下の「Widget strip」）。
- いまは root で動かす（`/dev/fb0`、`/dev/input`、`/dev/serial0`、`/sys/class/backlight` と `poweroff` を使うため）。専用のユーザーに分けるのは後で。

## ファイル

| ファイル | 内容 |
|---|---|
| [src/main.c](src/main.c) | 起動、描画先（実機、SDL、Windows）、タッチ、メインループ |
| [src/display_drm.c](src/display_drm.c) | 実機の描画先：DRM / KMS のページフリップ（回して、表示していないバッファに写し、垂直帰線で入れ替える） |
| [src/ui.c](src/ui.c) | 画面の中身。タッチキーの既定の割り当て（RP2040 から届くまでの表示）もここ |
| [src/deck.c](src/deck.c) ほか | Deck タブ（分け方は [src/deck.h](src/deck.h) の先頭） |
| [src/keylabel.c](src/keylabel.c) | キーの動作の符号（`TKL`）をキーの表示にする |
| [common/src/background.c](../common/src/background.c) | 背景の画像（PNG を読むか、オーロラ風の絵を描く。Steam の歯車、Sport のカーボン織り、Cyber のネオンの格子、Term の CRT の地の絵も描く） |
| [common/src/fonts.c](../common/src/fonts.c) | UI の字（14、20、28、40 px）。普段は Montserrat、見た目 Term の間はドットのフォント（unscii_8 を拡大）に入れ替える |
| [common/src/skin.c](../common/src/skin.c) | スキン：見た目 Steam、Sport、Cyber、Term の色と形（LVGL の既定のテーマに重ねる） |
| [src/movie.c](src/movie.c) | 隠し機能の動画（再生、キーのライトの見本、音） |
| [src/music.c](src/music.c) | CM0 で鳴らす音楽：曲の並びと状態（再生・一時停止・次・前・音量）。LVGL も OS も使わない |
| [src/music_player.c](src/music_player.c) | 音楽を鳴らす側：フォルダから曲を探す、ffmpeg と aplay の子プロセス（Windows は ffplay）、amixer の音量 |
| [tests/music_test.c](tests/music_test.c) | 曲の並びと状態のテスト（鳴らす側は、テストの中のにせもの） |
| [src/keysound.c](src/keysound.c) | キーの音：タイプライターのような音を計算で作り、一時フォルダの .wav にして鳴らす |
| [tests/keysound_test.c](tests/keysound_test.c) | キーの音を作るところのテスト |
| [src/icons.c](src/icons.c) | LVGL の記号にないアイコン（明るさの太陽、見た目のパレット、天気、技適マーク）を、起動時に描く |
| [src/trackpad.c](src/trackpad.c) | トラックパッドの判定（指の数と重心から、動き・クリック・スクロール） |
| [src/keytap.c](src/keytap.c) | Swipe to pad のときのタッチキーの判定（離したときに打つ、動かしたらスワイプ） |
| [src/touch_source.c](src/touch_source.c) | 触れている指をすべて読む（Linux の evdev のマルチタッチ。ほかは LVGL のポインタ） |
| [src/backlight.c](src/backlight.c) | `/sys/class/backlight` の明るさ |
| [src/sysinfo.c](src/sysinfo.c) | CPU・メモリ・温度 |
| [src/recorder.c](src/recorder.c) | 録画：台本どおりに UI を動かし、画面を 1 コマずつ ffmpeg に渡して動画にする（デモ動画用） |
| [src/about.c](src/about.c) | 技適の表示とライセンスの画面。他者のライセンスの原文は [src/licenses.inc](src/licenses.inc)（[tools/make_licenses.py](tools/make_licenses.py) が書く） |
| [src/widgets.c](src/widgets.c) | Widget strip（スワイプでの切り替え、ポモドーロ・タイマー、ニュースの電光掲示板、打鍵の速さ、天気） |
| [../common/](../common/) | アプリと共有するコード：[platform.c](../common/src/platform.c)（時刻と待ち。Linux と Windows）、[settings.c](../common/src/settings.c)（設定のフォルダと保存）、[link.c](../common/src/link.c)（RP2040 との UART のやり取り）、[serial_port.c](../common/src/serial_port.c)（UART の線。Linux の tty、Windows の COM ポート）、[lv_conf.h](../common/lv_conf.h)（LVGL の設定） |
| [tests/link_test.c](tests/link_test.c) | UART の行の組み立てと読み取りのテスト |
| [tests/trackpad_test.c](tests/trackpad_test.c) | トラックパッドの判定のテスト |
| [tests/keylabel_test.c](tests/keylabel_test.c) | キーの表示のテスト |
| [src/applist.c](src/applist.c) | Apps タブの一覧：アプリごとの登録ファイル（`<名前>.app`）を読み、実行ファイルを探す。起動と、UI への戻りは [src/main.c](src/main.c) |
| [tests/applist_test.c](tests/applist_test.c) | 登録ファイルの読み取りのテスト |
| [tools/fake_rp2040.py](tools/fake_rp2040.py) | RP2040 の代わりに UART のやり取りをする道具（Linux 用） |
| [tools/fetch_news.py](tools/fetch_news.py) | ニュースの見出しを RSS / Atom から取ってきて `news.txt` にする（Python の標準ライブラリだけ） |
| [tools/make_demo.py](tools/make_demo.py) と [tools/demo/](tools/demo/) | デモ動画を撮る（台本、見本の設定・ニュース・天気） |
| [tools/aurora.py](tools/aurora.py) | 隠し機能の動画の見本「オーロラの海」を描く（numpy、Pillow、ffmpeg が要る。下の「隠し機能の動画」） |
| [tools/fetch_weather.py](tools/fetch_weather.py) | 天気を Open-Meteo から取ってきて `weather.txt` にする（Python の標準ライブラリだけ） |
| [tools/make_licenses.py](tools/make_licenses.py) | LVGL・フォント・RP2040 のファームのクレートなどのライセンスの原文を `src/licenses.inc` にする（LVGL の版を上げたとき、firmware/rp2040/Cargo.lock が変わったときに走らせ直す。cargo が要る） |

## ビルド

ビルドは 1 つ上の [software/](../) でする（[CMakeLists.txt](../CMakeLists.txt)。コンソールから起動するアプリ（[apps/](../apps/)）も一緒にできる。LVGL を 1 回だけコンパイルするため）。**この節のコマンドは、`software/` のフォルダで打つ。**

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
python3 ui/tools/fake_rp2040.py       # 疑似端末のパスが出る
./build-sdl/skjar-ui --link /dev/pts/N
```

`fake_rp2040.py` に `pwr A 1.5A`、`blmax 100`、`layer 2`、`shutdown` などを打つと、UI の表示が変わる。タッチキーを押すと、届いた `KEY` が表示される。

### PC の窓で試す（Windows）

CMake も Visual Studio も要らない。Python と git があればよい。C コンパイラには zig（PyPI の `ziglang`）を使う。

```bat
py -m pip install ziglang
py tools\build_windows.py --test
build-windows\skjar-ui.exe
```

- [tools/build_windows.py](../tools/build_windows.py) が作る。初回は LVGL を `software/.deps/lvgl` に取ってきて、全部をコンパイルする（数分）。2 回目からは変わったファイルだけ。
- コンソールから起動するアプリも一緒にできる（`build-windows\skjar-<名前>.exe`。いまは打鍵練習の `skjar-type.exe`、エージェントの `skjar-agent.exe`、猫の `skjar-neko.exe`）。
- 窓は 1920 × 480。画面に収まらないときは `--zoom 75` や `--zoom 50` で縮める（Windows の拡大率の設定には従わない）。
- RP2040 とはつながないので、送る行（`$SK,TK,...`、`$SK,PTR,...`）がコンソールに出る。タッチキーは、ファームの既定の割り当て（レイヤー 0〜2）で表示する。
- **RP2040 の代わりに、コンソールに行を打てる**（`--link -` のとき）。中身だけを打てば CRC は付け足す：
  - `LAYER,1` / `LAYER,2` / `LAYER,0`：レイヤーを切り替えたことにする（タッチキーの表示が変わる）
  - `USER,1,1`：USER1 キー（Pad を開く）を押したことにする。`USER,0,1` は Keys、`USER,2,1` は Media、`USER,3,1` は Apps、`USER,4,1` は System、`USER,6,1` は Deck
  - `ACT`：文字のキーを押したことにする（設定によって Keys タブに戻る）。`ACT,MOD` は修飾キー、`ACT,AUX` はメディアキーなど
  - `USB,0`：PC が外れたことにする（「PC につないで」が出る）。`USB,1` で消える
  - `PWR,B,1.5A`、`BLMAX,100`、`OUT,PC` なども同じように打てる
- Pad タブはマウスで試せる。マウスは 1 本指で、**Shift を押しながら操作すると 2 本指、Ctrl を押しながらだと 3 本指**として扱う（2 本指のスクロールや右クリックを試すため）。Windows では LVGL のポインタ（1 本）しか読まないので、タッチ画面の PC でも 2 本指は Shift で代わりにする。ピンチは **Alt を押しながら**左右に動かす（押した位置の 200 px 左に、動かない 2 本目の指があるものとする）。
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
- **Pomodoro：** 集中 25 分、休憩 5 分、4 回ごとに長い休憩 15 分。▶ / ⏸、⏭（次の区切りへ飛ばす）、⟳（最初から）。区切りが終わったら止めて待ち、画面に文字を出して、キーのライトを点滅させ（`LEDF`）、ベルを 1 回鳴らす（Key sound が切でも鳴る。音量は Media タブの音量。録画と隠し機能の動画の間は鳴らさない）。⏭ で飛ばしたときは知らせない。ほかのウィジェットやタブにしていても数え続ける。
- **Typing：** 打鍵の速さ。RP2040 の `ACT`（文字や機能のキーが押された）を数え、直近 15 秒の WPM（5 打鍵を 1 語）、今日の打鍵数と最高の WPM、直近 2 分のグラフ（1 本 5 秒）を出す。修飾キーやレイヤーキーは数えない。PC で試すときは、標準入力に `ACT` を続けて打つ。
- **Weather：** 設定のフォルダの `weather.txt` を読んで、いまの天気と気温、今日の最高・最低・降水確率、3 時間おきの 4 つ先まで、あしたを出す。30 秒ごとにファイルが変わったかを見る。
  - 天気は [tools/fetch_weather.py](tools/fetch_weather.py) で取ってくる（Open-Meteo。API キー不要、個人利用は無料）。実機では systemd のタイマーで 30 分ごと（[software/os/systemd/skjar-weather.timer](../os/systemd/skjar-weather.timer)）。
  - **場所：** ウィジェットの左（アイコン・気温・地名）を叩くと、都市の一覧（日本の 14 都市と、ソウル・台北・ロンドン・ニューヨーク）が出る。選んだ場所は `ui.conf` に `weather_city=Sapporo` のように覚え、`fetch_weather.py` が読む（選んでいなければ東京）。一覧にない場所は、`ui.conf` に英語の地名で書けば、一覧の最後に出る。
  - 選んだときは設定のフォルダに `weather.request` も書く。実機では [skjar-weather.path](../os/systemd/skjar-weather.path) がそれを見て、すぐに取り直す。Windows では UI が自分で `tools/fetch_weather.py` を動かす（PATH の `python`。exe の 1 つ上のフォルダの `ui/tools/` を使う）。届くまでは「Waiting for the weather」と出し、選んでから 1 秒ごとにファイルを見る。60 秒たっても届かなければ、取れなかったこと（ネットや `fetch_weather.py` を確かめる）を出す。
  - `fetch_weather.py --city` や `--lat` / `--lon` で場所を決めて取ると、ウィジェットで選んだ場所より優先する。
- **Muse：** 個人エージェントの Muse に声でひとこと頼み、返事の出だしを 1 行で見る（[src/muse_strip.c](src/muse_strip.c)）。
  - 「話す」を押している間だけ聞き、離すと送る。指をボタンから外して離すと、送らない。押し始めたら、横に動いてもスワイプにならない。Keys タブの間、物理キーは PC につながっているので、文字では頼めない。
  - 「開く」（返事が入りきらないときは「続きを開く」）で、別アプリの [skjar-muse](../apps/muse/) に移る。アプリを閉じると Keys タブに戻る。
  - Muse が選択肢つきで聞いてきたら、ボタンで答えられる（4 つまで。多いか長いときは、アプリで）。
  - つなぐ側のコードは skjar-muse のもの（`apps/muse/src/` の `muse_link.c`・`muse_proc.c`・`voice.c`・`pcm.c`・`road.c`）をそのまま使う。準備も skjar-muse と同じ（[apps/muse/README.md](../apps/muse/README.md)）。System タブで有効にしている間は、橋渡しのプログラム（Python）が `--app-user` のユーザーで動き続ける。
  - ロゴの形のアイコンは、聞いている間と考えている間だけ青くなる。
- 最後に出していたウィジェットは `ui.conf` に `widget=weather` のように覚えておき、次の起動でもそれから出す。
- **News：** 設定のフォルダ（`ui.conf` と同じ所）の `news.txt` の見出し（1 行に 1 つ）を、右から左へ流し続ける。30 秒ごとにファイルが変わったかを見て読み直す。左の札の時刻は、`news.txt` を書いた時刻。
  - 見出しは [tools/fetch_news.py](tools/fetch_news.py) で取ってくる。初期値は NHK の主要ニュースの RSS。NHK の RSS は個人で使う範囲で。BBC の見出しには、`fetch_news.py` が頭に「BBC News: 」を付ける（BBC の利用規約の 15 章が、見出しのそばに出典を出すよう求めているため。フィードを URL で指定したときも、BBC のドメインなら付ける）。
  - **ジャンル：** 左の NEWS の札を叩くと、ジャンルの一覧（NHK の Top・Society・Culture・Science・Politics・Business・World・Sports と、BBC World）が出る。いくつでも選べて、Done で決める。選んだものは `ui.conf` に `news_feeds=nhk,nhk-society,bbc` のように覚え、`fetch_news.py` が読む。いくつも選んだときは、各ジャンルから 1 本ずつ順に取り、合わせて 40 本まで。
  - 選んだら、すぐに取り直す（天気の場所と同じ。実機は [skjar-news.path](../os/systemd/skjar-news.path) が `news.request` を見て、Windows は UI が `tools/fetch_news.py` を動かす）。`fetch_news.py --feed` で決めて取ると、ウィジェットで選んだものより優先する（一覧にない RSS / Atom の URL も書ける）。
  - **日本語は、電光掲示板だけ TTF のフォントで描く**（LVGL の Tiny TTF。起動時にフォントのファイルを丸ごと読む）。フォントは `--font` で渡すか、決まった場所を探す：実機（Linux）は IPA ゴシック（`sudo apt install fonts-ipafont-gothic`）か Noto Sans CJK（`fonts-noto-cjk`）、Windows は BIZ UDゴシック・游ゴシック・メイリオ。どれもなければ英数字のフォントで、ASCII の見出しだけを出す（`fetch_news.py --ascii` で、英語の見出しを ASCII にして書ける）。
  - 実機では systemd のタイマーで 15 分ごとに回す（[software/os/systemd/skjar-news.timer](../os/systemd/skjar-news.timer)）。
  - Windows で試すとき：

```bat
python tools/fetch_news.py
```

## Apps タブ

コンソールから起動するアプリ（[apps/](../apps/)。打鍵練習、ワープロ、エージェント、ランナー、チューナー、録音、騒音計、猫、Doom）を、タッチ UI から起動する。ヘッダーの Apps を開き、タイルを叩く。タイルは幅 300 px で、1 画面に 6 枚。7 枚目からは横になぞって送る（そのときは、下のスクロールバーをいつも出しておく）。

- **一覧：** アプリごとの登録ファイル（`apps/<名前>/<名前>.app`。項目は [src/applist.h](src/applist.h)）を、次のフォルダから順に読んで 1 つの一覧にする（同じ名前なら先に読んだもの）：実行ファイルの隣の `../share/skjar/apps/`（インストールしたとき。`/usr/local/share/skjar/apps/`）、実行ファイルの隣の `apps/`（ビルドのフォルダ）、`/usr/local/share/skjar/apps/`（CMake の外で入れるアプリ。Doom の `build.sh install` が置く）。`--apps` を渡すと、そのフォルダだけ。
- **入っていないアプリ：** 登録ファイルはあるが実行ファイルが見つからないアプリは、薄いタイルで出し、叩いても起動しない。タイルの下に、探したコマンド（`Not installed (skjar-doom)`）が出る。Doom は [apps/doom/](../apps/doom/) の `build.sh install` で入れる。起動時のログに `apps: 7 (6 installed)` と、入っていないアプリが出る。
- **起動：** タイルを叩くと、UI は RP2040 に `BYE` を送り（物理キーが CM0 に届くようになる）、画面・タッチ・UART を手放して、アプリを動かす。UI のプロセスは残ったまま、アプリが終わるのを待つ（systemd のウォッチドッグには応え続ける。tty1 にログインは出ない）。
- **戻る：** アプリを終わる（Esc など）と、UI が自分自身を起動し直し、Apps タブで出る（起動と同じ約 1 秒）。ポモドーロの残り時間などの、保存していない状態は消える。
- **キーの行き先：** ふつうのアプリが動いている間は、物理キーは CM0 が受け取り、PC には打てない（タイルには何も書かない）。動いている間もキーを PC に送るアプリ（`keys=pc`。猫）だけ、タイルの下に「Keys stay on the PC」と出す。
- **PC がなくても使える：** 「PC につないで」のお知らせの Apps を叩くと、お知らせが引っ込んで Apps タブが出る（ほかのタブに替えると、お知らせが戻る）。
- **動かすユーザー：** UI は root で動いているので、`--app-user` のユーザーに切り替えてからアプリを動かす（設定や記録が、コンソールから起動したときと同じ `~/.config/skjar/` に入るように）。[skjar-ui@.service](../os/systemd/skjar-ui@.service) には `--app-user 1000`（Raspberry Pi OS の最初のユーザー）と書いてある。違うユーザーなら書き換える。そのユーザーが見つからなければ、起動しない。登録ファイルに `user=root` とあるアプリ（Doom）は、root のまま動かす。
- そのユーザーは、アプリが使うものを開けること：画面（`video`）、キー（`input`）、音（`audio`）、UART（`dialout`。猫だけ）。Raspberry Pi OS の最初のユーザーは、どのグループにも入っている。
- Windows と SDL の窓でも同じ流れ（UI の窓が閉じ、アプリの窓が出て、閉じると UI の窓が出直す）。Windows には `exec` がないので、新しい UI を別のプロセスで動かして、元のプロセスはそれを待つ。

## デモ動画

紹介用のデモ動画を、UI 自身に撮らせる。窓を撮るのではなく、UI が台本（[tools/demo/script.txt](tools/demo/script.txt)）どおりに動き、画面を 1 コマずつ ffmpeg に渡す。動画の中の時間は UI が自分で進めるので、マウスを使わず、何度撮っても同じ動画になる。

```bat
py ..\tools\build_windows.py
py tools\make_demo.py
```

- `build-demo/` に 3 本できる（git の対象外）：`demo_16x9.mp4`（1920 × 1080。画面を真ん中に置き、上にタイトル、下に 1 行。`--title` / `--subtitle` で変える）、`demo_2.39.mp4`（1920 × 804、2.39:1。タイトルなしで、下に 1 行）、`demo_screen.mp4`（画面だけ、1920 × 480。編集の素材）。ffmpeg が要る。録画をそのままに枠の動画だけ作り直すときは `--reuse`。
- 台本は 1 行に 1 つ、`<秒> <命令> [引数]`。命令は、RP2040 から届いたことにする行（`link LAYER,1` など）、打鍵（`type 80 5.0`）、タッチキー、タブ、見た目、Widget strip のスワイプ、ポモドーロのボタン（一覧は [src/recorder.h](src/recorder.h)）。
- 設定・ニュース・天気は [tools/demo/](tools/demo/) の見本を使う（自分の設定は使わず、録画中は設定を保存しない）。ニュースは SKJÁR の紹介文、天気は作った値（公開する動画に、NHK の見出しや Open-Meteo のデータを映さないため）。隠し機能の動画も映さない。
- 台本の `media <pc|skjar|prev|play|stop|next|mute|down|up>` は、Media タブの相手を替える・SKJAR のときのボタンを押す（確認用。実際に曲を鳴らすので、紹介の動画の台本では使っていない）。
- UI だけで撮るときは `skjar-ui --record out.mp4 --demo script.txt --config tools/demo/ui.conf`。

## CM0 で音楽を鳴らす

Media タブの上の行の「PC / SKJAR」で、ボタンの相手を選ぶ（`ui.conf` の `media_source=pc` か `skjar`。初期値は PC）。

- **PC：** これまでどおり、HID のメディアキーを、つないだ PC に送る。
- **SKJAR：** 同じボタンが、CM0 で鳴らす音楽を操作する。音は CM0 の既定の出力（スピーカーか、挿していればイヤホン。[software/os/asound.conf](../os/asound.conf)）から出る。物理キーに割り当てたメディアキーは、SKJAR のときも PC に行く。
- **曲：** SD カードのフォルダ `~/Music`（UI を動かしているユーザーのホーム。root なら `/root/Music`。`ui.conf` の `music_dir=/home/pi/Music` で変える）と、その下のフォルダ（4 段まで）にある、mp3・flac・m4a・aac・ogg・opus・wav・wma のファイル（5000 曲まで）。SKJAR に切り替えたとき（SKJAR のまま起動したときは起動時）に探す。曲を足したら、PC にしてから SKJAR に戻すと探し直す。
- **順：** パスの順（英字の大文字と小文字は区別しない）。アルバムごとにフォルダを分け、ファイル名の頭に番号を付けておくと、その順に鳴る。最後の曲のあとは最初に戻る。シャッフルと、一覧から曲を選ぶ画面はない。
- **ボタン：** ⏮ は、3 秒より先まで鳴らしていたら同じ曲の頭から、そうでなければ前の曲。⏯ は再生と一時停止。⏹ は止める（次は同じ曲の頭から）。⏭ は次の曲。⏮ と ⏭ は、止まっていても鳴らし始める。
- **表示：** 曲名（ファイル名から拡張子を除いたもの。タグは読まない）、再生 / 一時停止 / 停止、鳴らした時間、何曲目か、音量。日本語の曲名は、ニュースの電光掲示板と同じ日本語のフォントで出す（フォントがなければ、英数字のほかは出ない）。
- **音量：** 0〜100（`ui.conf` の `music_volume`、初期値 60）。下の行の Backlight の左に、スライダーと数字が出る。CM0 から出す音の音量で、PC のときも出す（PC の音量ではない。PC の音量は、音量のボタンで PC に頼む）。スライダーを動かすか、音量のボタン（5 ずつ）で変える。スライダーを動かしている間は 0.1 秒ごとに音量を合わせ、指を離したときに保存する。`amixer sset` で ALSA のコントロール（`ui.conf` の `music_mixer`、初期値は TLV320DAC3100 の `DAC`。空にすると変えない）を変える。100 が 0 dB、1 下げるごとに 0.5 dB 下がり、0 と消音は一番小さい値にする。音量は、鳴らし始めるときと、ボタンを押したときに合わせる。
- **鳴らし方：** 1 曲ごとに、ffmpeg（復号）と aplay を子プロセスで動かし、パイプでつなぐ（`ffmpeg -i <曲> -vn -f wav - | aplay`。**ffmpeg が要る**）。一時停止は、2 つの子プロセスを止める（SIGSTOP）・動かす（SIGCONT）。曲が終わる（aplay が終わる）と、次の曲を始める。読めないファイルは飛ばし、どの曲も鳴らせなければ 1 周して止まる。
- **止まるとき：** PC に切り替えたとき、UI を閉じたとき（Open console、Apps タブからアプリを起動、電源を切る）。隠し機能の動画を始めると、一時停止になる。画面が消えている間（Screen off）は鳴り続ける。
- **Windows で試す：** `%USERPROFILE%\Music` の曲を、ffplay（ffmpeg に付いてくる）で鳴らす。音量は、次の曲から効く。

## キーの音

Media タブの上の行の右端の「Key sound」を押すと、キーを打つたびに、CM0 がタイプライターのような音を鳴らす。ボタンは押すたびに 切 → Clack → Thock → Snap → 切 と回り、選んだ音を 1 回鳴らして、名前をボタンに出す（切のときの表示は「Key sound off」）（`ui.conf` の `key_sound=off` / `clack` / `thock` / `snap`。初期値は切）。

その右の「Enter bell」は、Enter のときにベルを鳴らすかを選ぶ。押すたびに入・切が替わり、Enter で鳴る音を 1 回鳴らす。切（表示は「Bell off」）にすると、Enter もほかのキーと同じ音になる（`ui.conf` の `enter_bell=on` / `off`。初期値は入）。Key sound が切の間は、押せない。録画（`--record`）で 3 通りの表示（Key sound 切、ベル入、ベル切）を確かめた（2026-12-08）。Key sound を切で起動すると、入にしても Enter bell が押せないままだった（LVGL の `lv_buttonmatrix_set_map` は、ボタンの数が同じだと前の DISABLED / CHECKED を残す）ので、付け直す前に消すようにした。Windows の窓で、切で起動 → Key sound を入 → Enter bell を押して切・入、Key sound を切まで回して印が外れ Enter bell が押せなくなることを確かめた（2026-12-09）。

| 音 | 聞こえ方 |
|---|---|
| Clack | 中くらい。標準的な打鍵 |
| Thock | 低くて重い。机に置いた大きな機械 |
| Snap | 高くて乾いた短い音。軽い携帯型 |

- **鳴るキー：** 文字や機能のキー（`ACT`）と、修飾キー・レイヤーキー（`ACT,MOD`。2026-12-29 から）。物理キーもタッチキーも。USER キー、メディアキー、マウスキーでは鳴らない。タップと長押しで動作が違うキー（Space など）は、どちらかに決まったときに鳴る。押したときに 1 回で、押し続けても繰り返さない。
- **音：** ふつうのキーは、活字が紙を打つ音（選んだ音ごとに、少しずつ違う 4 種類から、前と違うものを選ぶ）。Enter は、キーの音に続けてベルが鳴る（Enter bell を切にすると、ふつうのキーと同じ音）。どのキーかは RP2040 が知らせない（Enter だけ `ACT,ENT`）ので、スペースや Backspace の音は分けていない。
- **音の作り方：** 録音は使わず、起動時に計算で作る（雑音を 3 つの帯域で切り出した短い破裂と、低い胴鳴り。澄んだ高い音を重ねると空き缶を叩いたように聞こえたので、キーの音には使っていない。ベルは 2093 Hz と、その整数倍でない上の音）。48 kHz・モノラルの .wav を一時フォルダ（実機は `/dev/shm`）に書き、UI を閉じるときに消す。
- **音量：** Media タブの音量（スライダー）。音楽と同じ ALSA のコントロールなので、音楽を鳴らしながら打つと、同じ音量で重なる。
- **鳴らし方：** 1 回ごとに `aplay` を動かす（前の音と重なって鳴る。同時に 8 つまで）。Windows は PlaySound で、前の音は止まる。
- **鳴らないとき：** 隠し機能の動画の間と、録画の間。画面が消えている間（Screen off）は鳴る。
- **PC で試す：** 標準入力に `ACT`（ふつうのキー）か `ACT,ENT`（Enter）と打つと、RP2040 から届いたことになる。線を開いていないとき（`--link` なし）は、画面のタッチキーを押しても、RP2040 の代わりに UI が自分で `ACT`（Enter は `ACT,ENT`、修飾キーとレイヤーのキーは `ACT,MOD`）を返す。

## 隠し機能の動画

ヘッダーの時計を続けて 5 回叩くと、動画が全画面で流れ、キーのライトも映像に合わせて光る。画面のどこかを叩くと止まる（始まって 1 秒は止まらない）。

- **動画は自分で用意する。** リポジトリには入れない（作品の著作権のため。`.mp4` は `.gitignore` で外してある）。
- 見本の動画は [tools/aurora.py](tools/aurora.py) で作れる（空にオーロラ、下はオーロラを映す海、小舟に人、最後に SKJÁR のロゴ。60 秒、音つき）。`python ui/tools/aurora.py aurora.mp4` で可逆の動画（約 590 MB。描くのに 15 分ほど）ができ、`ffmpeg -i aurora.mp4 -c:v libx264 -pix_fmt yuv420p -crf 18 -c:a aac -b:a 192k movie.mp4` でふつうの mp4（約 20 MB）にする。
- ふつうの動画ファイル（mp4 など、ffmpeg が読めるもの）を、`movie.mp4` という名前で、設定と同じフォルダ（Windows：`%APPDATA%\skjar`、Linux：`~/.config/skjar`）に置くか、`--movie <path>` で渡す。変換は要らない。白黒もカラーも同じ扱い。
- **ffmpeg が要る**（PATH に置く。Raspberry Pi OS なら `sudo apt install ffmpeg`）。再生のとき、UI が ffmpeg を子プロセスで動かして、コマを受け取る。復号はソフトウェア（CM0 の H.264 のハードウェアの復号は、枠に重ねる処理につなぐと、ソフトウェアの約 2 倍の時間がかかった。2026-12-26 に実測）。
- **スクリーンとキーボードを 1 枚の画面に見立てて、動画を上下に分けて映す。** 実物の位置関係（スクリーンの表示領域と、キーの位置）のとおりに、動画を枠（998 × 604。横はキーボードの幅、縦はスクリーンの上端からキーボードの下端まで）に重ねる。動画は全体が枠に収まるように合わせる（余りは黒）。
  - 上（スクリーン）：表示領域にあたる部分（枠の x 19〜978、y 1〜240 の 960 × 240）を、30 fps で、縦横 2 倍にして画面いっぱいに出す。
  - 下（キーボード）：各キーの位置にあたる色（1 色 16 段階）を、コマごとに UART の `LEDC` で RP2040 に送る。
  - RP2040 とつながっていないとき（PC で試すとき）は、左下にキーのライトの見本（42 キーの並び）を小さく重ねる。
- 自分で動画を作るなら、998 × 604 で作ると枠にちょうど合う（上の 240 行がスクリーン、その下がキーのライト）。CM0 では拡大の計算も省ける。`yuv420p` にすると、色の変換も少ない。
- 音：始めるときに、ffmpeg で一時ファイルの `.wav` に取り出して鳴らす（Linux は `aplay`、Windows は PlaySound）。最初のコマが届いた時刻からの経過時間で、コマを決める。追いつかないときは、時計は遅らせずにコマを飛ばし、音に合わせる。
- 描き方：実機で DRM に描いているときは、ffmpeg が 960 × 240 のままパネルの向きに回し、表示回路のプレーンが 2 倍に拡大して、UI の手前に出す（`display_drm_video_*`。右下の「tap to stop」は隠れるが、叩けば止まる）。プレーンが使えないとき、PC、録画では、LVGL で描く。
- 止めると（最後まで流れたときも）、出したコマの数、かかった時間、最も遅れたときの時間を標準エラーに出す（`journalctl -u 'skjar-ui@*' | grep movie`）。

## 実機での設定

1. OS の設定：[software/os/config.txt](../os/config.txt) を `/boot/firmware/config.txt` に入れる（使うオーバーレイは [software/os/overlays/](../os/overlays/) でビルドする）。
2. UART：`raspi-config` の Interface Options → Serial Port で、ログインシェルを「いいえ」、ハードウェアを「はい」にする。カーネルのログ（`console=serial0,115200`）は残してよい。UI は、ログが混ざった行を読み飛ばす。
3. 起動：[software/os/systemd/skjar-ui@.service](../os/systemd/skjar-ui@.service) と [software/os/bin/skjar](../os/bin/skjar) を入れ、`skjar-ui@boot` を有効にする（入れ方はユニットの先頭）。UI が動いている間は `getty@tty1` を止め、UI が tty1 をグラフィックモードにして、コンソールの文字が画面に出ないようにする。UI が終わると（Open console）、tty1 にログインのコンソールが戻る。

起動のオプション：

| オプション | 初期値 | 内容 |
|---|---|---|
| `--link <path>` | `/dev/serial0`（SDL と Windows では `-`） | RP2040 との UART（Windows では `COM5` など）。`-` なら開かずに、送る行を標準エラーに出す |
| `--rotate <0/90/180/270>` | 90（SDL と Windows では 0） | 画面の回転（実機のみ） |
| `--drm <path/off>` | 自動で探す（`/dev/dri/card*`） | 描く先の DRM のカード。`off` ならフレームバッファに描く（ティアリングを見比べるとき）。DRM が使えないとき（ほかのプログラムが画面を持っている、など）も、フレームバッファに描く |
| `--fb <path>` | `/dev/fb0` | フレームバッファ（DRM が使えないときの描く先。UI を 2 つ動かさないためのロックにも使う） |
| `--touch <path>` | 自動で探す | タッチの evdev。探すときは、座標が絶対値のもの（タッチパネル）だけを使う |
| `--vt <path>` | `/dev/tty1` | グラフィックモードにする仮想端末。`-` で触らない |
| `--zoom <%>` | 100 | 窓の大きさ（SDL と Windows のみ） |
| `--background <png>` | 起動時に描くオーロラ風の絵 | 背景の画像（Look が Glass のとき）。1920 × 480 だと描き換えが軽い。ほかの大きさは画面を覆うように拡大・縮小する |
| `--movie <mp4>` | 設定のフォルダの `movie.mp4` | 隠し機能の動画 |
| `--config <path>` | Linux：`~/.config/skjar/ui.conf`、Windows：`%APPDATA%\skjar\ui.conf` | 設定のファイル（Keys タブに戻るか、見た目、Widget strip に出すもの、Swipe to pad（`swipe_pad=stay`）、画面を消すまでの秒数 `screen_off=900`。0 で消さない。試すときは `screen_off=10` のようにも書ける、Media タブの相手 `media_source`、音楽の `music_dir` / `music_mixer` / `music_volume`、キーの音 `key_sound=clack` と `enter_bell=off` など）。ニュースの `news.txt` と隠し機能の動画も、このファイルと同じフォルダから読む |
| `--font <ttf>` | 決まった場所を探す（上の「Widget strip」） | ニュースの電光掲示板の日本語のフォント（TTF / OTF / TTC。TTC は 1 つ目の書体） |
| `--start <boot/manual>` | `manual` | `boot`：電源を入れたときの起動。RP2040 から PC がつながっているかを 3 秒まで待ち、なければ UI を閉じてコンソールへ。`manual`：コンソールで `skjar` と打ったとき。PC がなければ「PC につないで」を出す |
| `--record <mp4>` と `--demo <script>` | なし | デモ動画を撮る（上の「デモ動画」）。撮り終えると終わる |
| `--no-poweroff` | SDL と Windows では常に有効 | 電源を切る要求を受けても、表示だけにする |
| `--apps <dir>` | 実行ファイルの隣の `../share/skjar/apps`、なければ `apps` | Apps タブの登録ファイルのフォルダ |
| `--muse-bridge <コマンド>` | 実機：入っていれば `/usr/local/lib/skjar/muse_bridge.py`、Windows：なし | Widget strip の Muse につなぐプログラム |
| `--muse-tone <hz>` | なし | 確認用：マイクの代わりに、この高さの音を送る |
| `--app-user <名前か uid>` | なし（UI と同じユーザー） | Apps タブから起動するアプリを動かすユーザー（UI が root のときだけ切り替える）。ユニットに書く（下の「Apps タブ」） |

## 実機で確かめること

- パネルの向き（`--rotate`）と、タッチの向きが画面と合うか
- フレームバッファの色の深さ（16 か 32 ビット。LVGL が合わせる）と、描き換えの速さ。Pi 4B では初期値が 16 ビットで、Glass のグラデーションに縞が出た。`cmdline.txt` に `video=DSI-1:480x1920-32@60` を足して 32 ビットにすると消え、動きも滑らかなまま（2026-11-12）。CM0 で 32 ビットのときの速さは未確認
- バックライトのデバイスの名前と、`max_brightness`
- 動画（隠し機能）や電光掲示板で、絵が途中で切れて見えないか（ティアリング）。起動のログに `drm: /dev/dri/card… page flipping` と出ていれば、ページフリップで描いている。`--drm off` と見比べる
- 無操作で画面を消したあと、戻るか（DRM の DPMS（`--drm off` のときは FBIOBLANK）、タッチパネル。[docs/open-items.md](../../docs/open-items.md)）
- CPU の負荷（1920 × 480 を回して描くので、ソフトウェアの回転が重くないか）
- キーの音（Media タブの Key sound）：打ってから鳴るまでの遅れ（1 回ごとに `aplay` を動かすので、CM0 では数十 ms かかる見込み。遅くて気になるなら、`aplay` を 1 つ動かしたままにして音を流し込む形に変える）、速く打ったときに音が抜けないか、打鍵や画面が重くならないか、スピーカー（F0 1.5 kHz）での聞こえ方と音量、音楽と重ねたときの聞こえ方
- CM0 で音楽を鳴らす（Media タブの SKJAR）：ffmpeg → aplay で鳴るか、曲の変わり目と一時停止（SIGSTOP）・続きで音が乱れないか、音量（`amixer sset DAC -- -20.0dB` の形が TLV320DAC3100 のドライバで通るか、0 dB を上限にしてスピーカーで割れないか、0 で聞こえなくなるか）、イヤホンを挿したときの音量、mp3 / flac を鳴らしている間の CPU の負荷、打鍵やタッチが遅れないか
- Apps タブ：タイルを叩いてアプリが出るか、終わると UI に戻るか（DRM を手放したあと、アプリがフレームバッファに描けるか。Doom は KMSDRM で出るか）。アプリが `--app-user` のユーザーで画面・キー・音を開けるか。アプリが出るまでと、UI に戻るまでに、コンソールの文字が見えないか。待っている間に systemd のウォッチドッグで止められないか。`skjar-neko` が UART を開けるか（UI が手放した直後）
- タッチパネルのマルチタッチ（evdev で `ABS_MT_SLOT` が出るか、何本まで取れるか）と、Pad の指の座標が画面と合うか → 2 本指は取れて、ピンチのズームが動いた（2026-12-25）。残り：何本まで取れるかと、座標
- トラックパッドの速さ・加速・スクロールの量（`trackpad.c` の先頭の定数）
- 背景の画像（Look が Glass）のときの描き換えの速さ。キーを押すたびに、背景ごと重ねて描き直す（画面を回して描くので、Plain より重い）
