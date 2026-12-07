# skjar-run（横スクロールのランナー）

パフィンが黒い砂浜を走り続け、玄武岩の岩を跳び越え、カモメの下をくぐるゲーム。だんだん速くなり、当たったら終わり。タッチ UI（`skjar-ui`）とは別の実行ファイルで、タッチ UI と一緒にビルドされ、`cmake --install` で一緒に入る。

- **コンソール（サイバーデッキモード）から起動する。** タッチ UI からは System タブの「Open console」でコンソールに出て、ログインして打つ：

```sh
skjar-run
```

- 画面いっぱいに出る。**Esc** か、左上の × のボタン（タッチ）で終わり、コンソール（タッチ UI の Apps タブから起動したときは UI）に戻る。タッチ UI が出ている間は起動しない（skjar-type と同じ）。
- キー：
  - **Space** か **W**：跳ぶ（止まっているときは始める）。跳ぶ高さは 1 つ（キーは押したときしか届かないので、長押しで高くはならない）
  - **S**：かがむ（0.55 秒）。空中で押すと急いで降りて、着いたらかがむ
  - SKJÁR のキーボードは ↑ ↓ が別のレイヤーにしかないので、1 つのキーで押せる W・S にした。↑ ↓ も同じに効く（PC の窓でも）
  - **Enter**：始める・やり直す
  - 当たったあとは、0.45 秒たってから、Space・W・↑・Enter をいったん止めて（0.3 秒以上あけて）押し直したときだけやり直す。跳ぼうとして押し続けていたキー（押しっぱなしの繰り返しや連打）では始まらない
- 障害物：岩は 3 種類（小さい、高い、幅の広い）。250 点からカモメが混ざる。低いカモメは跳び越え、真ん中の高さのカモメはかがんでくぐり（跳んでもよい）、高いカモメは立ったまま通れる（跳ぶと当たる）。
- 点は走った距離。最高点は `ui.conf` と同じフォルダの `run.conf` に覚える（`best=1234`。`--config <path>` で別のファイルにできる）。
- 絵はどれも 1 ドット = 5 px のドット絵で、起動のときにコードの中の表から描く（画像のファイルはない）。CM0 はソフトウェアで描くので、動くもの（パフィン、障害物、雲、砂の粒）は小さい部品を動かすだけにして、空と山は動かさない。
- キーは skjar-type と同じく Linux のキーボード（evdev）から読み、動いている間は独り占めする。`video` と `input` のグループが要る。
- オプション：`--rotate`、`--fb`、`--vt`、`--zoom` はタッチ UI と同じ（[software/ui/README.md](../../ui/README.md) の「起動のオプション」）。`--snapshot <bmp>` は確認用で、自動で 21 秒走らせた画面（`--over` を付けると当たって終わった画面）を BMP に書いて終わる。
- `--record <mp4>` は紹介の動画用で、台本（[src/run_main.c](src/run_main.c) の `run_record()`）どおりに動かし、画面を動画にして終わる（ffmpeg が要る）。タイトル → Space で始める → 自動の操作で避ける（キーを押したことにする）→ カモメが出てから 7 秒たったら避けるのをやめて当たる → もう一度、の順。時計は録画の中だけで進むので、毎回同じ動画になる。`--events <txt>` を付けると、台本の区切り・押したキー・当たった を時刻つきで書く。
- **説明付きの紹介の動画：** 画面を白く光らせた本体のレンダリング（[docs/images/render_blank.png](../../../docs/images/render_blank.png)）の画面に `--record` の動画をはめ込み（skjar-type の [make_type_demo.py](../type/tools/make_type_demo.py) を使う）、下の帯に説明の字幕と押したキー（Space、S）を出し、キーの音（合成）を `--events` の時刻に置く。ゲーム自体は音を出さないので、入れるのはキーの音だけ。このフォルダの `build-demo/run_render.mp4`（音つき）と、動く WebP（音なし）ができる（`build-demo/` は Git に入れない）。先に下の「ビルド」で `skjar-run.exe` を作っておく。Python の numpy と Pillow、日本語のフォント（Windows なら游ゴシック）が要る。

```bat
py tools\make_run_demo.py
```

- **Windows で遊ぶ：** 窓を選んで、PC のキーボードで打つ（日本語入力は切っておく）。

```bat
..\..\build-windows\skjar-run.exe --zoom 75
```

## ビルド

LVGL をアプリごとにコンパイルしないよう、タッチ UI と 1 本のビルドで作る（[software/README.md](../../README.md) の「ビルド」）。

```bat
cd ..\..
py tools\build_windows.py --test
```

`software/build-windows/` に `skjar-run.exe` と、中身のテスト（`runner-test.exe`）ができる。テストは跳ぶ高さと滞空時間、何もしなければ当たること、自動で動かすと 40 通りの並びで 3 分ずつ走りきれること（＝跳べない並びが出ないこと）を見る。

## ファイル

| ファイル | 内容 |
|---|---|
| [src/run_main.c](src/run_main.c) | 起動、描画先、メインループ、`--snapshot`、録画（`--record`） |
| [src/run_view.c](src/run_view.c) | 画面（ドット絵、景色、点、キー） |
| [src/runner.c](src/runner.c) | 中身（跳ぶ、障害物の並び、当たり、自動の操作。LVGL を使わない） |
| [tests/runner_test.c](tests/runner_test.c) | 中身のテスト |
| [tools/make_run_demo.py](tools/make_run_demo.py) | 説明付きの紹介の動画（レンダリングの画面にはめ込み、字幕とキーの音を付ける） |
| [CMakeLists.txt](CMakeLists.txt) | ビルドの設定（software/CMakeLists.txt から取り込まれる） |

## 実機で確かめること

- 60 コマ / 秒近くで動くか（CM0 で描き直しが間に合うか）。重ければ、砂の粒や雲を減らす
- 物理キーで Space、W、S が届くか
