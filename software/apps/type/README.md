# skjar-type（打鍵練習）

決まった時間、流れてくる英単語を物理キーで打って、速さと正確さを見るアプリ。タッチ UI（`skjar-ui`）とは別の実行ファイルで、タッチ UI と一緒にビルドされ（下の「ビルド」）、`cmake --install` で一緒に入る。

- **コンソール（サイバーデッキモード）から起動する。** タッチ UI からは System タブの「Open console」でコンソールに出て、ログインして打つ：

```sh
skjar-type
```

- 画面いっぱいに出る。**Esc**（か画面の Quit）で終わり、コンソールに戻る。タッチ UI に戻るには、コンソールで `skjar`。
- タッチ UI が出ている間は起動しない（同じ画面に 2 つ描かないように断る）。UI が出ている間、物理キーは PC に行っていて、CM0 には届かない。
- 上の段で時間（15 / 30 / 60 / 120 秒）を選ぶ（**← →** か、画面のボタン。打っている途中は ← → で変わらない）。最初の 1 打で時計が動き出し、時間が来たら結果を出す。
- 文章はワープロのように、左から右へ打ち、行の終わりで次の行に折り返す。見えるのは 3 行で、行が進むと上へ送られる（打っている行の 1 つ前の行から見える）。打った文字は白（間違いは赤で、打つはずだった文字。空白の間違いは `_`）、これから打つ文字は灰色。打つ位置は、次の文字に重ねたオレンジの四角。
- 1 打で 1 文字進む（間違えても進む）。**Backspace** で 1 文字戻って打ち直す。**Enter**（か New words）で、新しい文章にしてやり直す。
- 結果：
  - **WPM**：終わったときに合っている文字の数 ÷ 5 ÷ 分
  - **raw**：打った文字の数（間違いも含む）÷ 5 ÷ 分
  - **accuracy**：合っていた打鍵 ÷ すべての打鍵（あとで直しても、間違えた打鍵は数える）
- 終わると、文章の場所にグラフが出る（横が時間で 1 秒ごと、縦が速さ）。Enter（か New words）で文章に戻る。
  - **WPM**（オレンジの線）：始めからそこまでの平均。右の端が結果の WPM
  - **raw**（灰色の線）：その前後 3 秒に打った文字の数から出した速さ（間違いも含む）
  - **errors**（赤い点）：間違えた秒
- 選んだ時間と、秒数ごとの最高の WPM（正確さが 80% 以上の回だけ）は、`ui.conf` と同じフォルダの `type.conf` に覚える（`time=30`、`best_30=62` のように。`--config <path>` で別のファイルにできる）。タッチ UI は root で動くので、ログインしたユーザーで動かす `skjar-type` とはフォルダが違う（`~/.config/skjar/type.conf`）。
- 単語はよく使う英単語の小文字だけで、記号・数字・大文字は出ない。
- キーは Linux のキーボード（evdev）から読み、動いている間は独り占めする（打った文字が起動元のシェルに入らないように）。そのため Ctrl+C では止まらない（Esc で終わる）。文字にするのは US 配列。
- `/dev/fb0`、`/dev/input/event*`、`/dev/tty1` を開くので、ユーザーが `video` と `input` のグループに入っていること（Raspberry Pi OS の最初のユーザーは入っている）。
- オプション：`--rotate`、`--fb`、`--touch`、`--vt`、`--zoom` はタッチ UI と同じ（[software/ui/README.md](../../ui/README.md) の「起動のオプション」）。`--snapshot <bmp>` は確認用で、少し打った画面（`--finished` を付けると時間切れの結果）を BMP に書いて終わる。`--record <mp4>` は紹介の動画用で、決まった打ち方（30 秒の回を 1 つ）で自分を動かし、画面を動画にして終わる（ffmpeg が要る）。`--keylog <txt>` を付けると、打ったキーと時刻も書く（下の 3D の動画で使う）。
- **紹介の動画：** 画面を白く光らせた本体のレンダリング（[docs/images/render_blank.png](../../../docs/images/render_blank.png)）の画面に、`--record` の動画をはめ込む。このフォルダの `build-demo/type_render.mp4` と、動く WebP ができる（`build-demo/` は Git に入れない）。先に下の「ビルド」で `skjar-type.exe` を作っておく。Python の numpy と Pillow が要る。

```bat
py tools\make_type_demo.py
```

- **紹介の動画（3D 版）：** KiCad の基板の 3D（DISP2 など確認用の部品は外す）を Three.js で描き、画面に `--record` の動画を貼って、打ったキーを押し下げ、打鍵の音を付ける。下を走らせるとブラウザでページが開く。▶ Play で音つきで動き、マウスで視点を回せる。**Export mp4** で `build-demo/type_3d.mp4`（1920 × 1080、30 fps、音つき）ができる（書き出しの間はタブを前に出しておく）。KiCad 10 と ffmpeg が要り、Three.js はネットから読む。PCB を変えたら `--glb`、文章を変えたいときは `--record` を付けて作り直す。

```bat
py tools\make_type_3d.py
```

- **Windows で試す：** 窓を選んで、PC のキーボードで打つ（日本語入力は切っておく）。

```bat
..\..\build-windows\skjar-type.exe --zoom 75
```

- 無操作で画面を消す機能はない（タッチ UI の機能なので）。出したまま放っておかない。

## ビルド

LVGL をアプリごとにコンパイルしないよう、タッチ UI と 1 本のビルドで作る（[software/CMakeLists.txt](../../CMakeLists.txt) がこのフォルダを取り込む。Windows では [software/tools/build_windows.py](../../tools/build_windows.py)。[software/README.md](../../README.md) の「ビルド」）。

```bat
cd ..\..
py tools\build_windows.py --test
```

`software/build-windows/` に `skjar-type.exe` と、採点のテスト（`typetest-test.exe`）ができる。

## ファイル

| ファイル | 内容 |
|---|---|
| [src/type_main.c](src/type_main.c) | 起動、描画先、メインループ、録画（`--record`） |
| [src/practice.c](src/practice.c) | 画面（文章、結果、グラフ） |
| [src/typetest.c](src/typetest.c) | 中身（単語、文章を作る、採点。LVGL を使わない） |
| [tests/typetest_test.c](tests/typetest_test.c) | 採点のテスト |
| [tools/make_type_demo.py](tools/make_type_demo.py) | 紹介の動画（レンダリングの画面にはめ込む） |
| [tools/make_type_3d.py](tools/make_type_3d.py)、[tools/type_3d.html](tools/type_3d.html) | 紹介の動画の 3D 版（KiCad の 3D、キーの押し下げと音） |
| [CMakeLists.txt](CMakeLists.txt) | ビルドの設定（software/CMakeLists.txt から取り込まれる） |

タッチ UI やほかのアプリと共有するコードは、[software/common/](../../common/) のものを使う：[keys_source.c](../../common/src/keys_source.c)（物理キーの文字を読む。Linux はキーボードの evdev、PC の窓は窓に打ったキー）、[platform.c](../../common/src/platform.c)、[settings.c](../../common/src/settings.c)、[lv_conf.h](../../common/lv_conf.h)。

## 実機で確かめること

[docs/open-items.md](../../../docs/open-items.md) の「打鍵練習のアプリ」。
