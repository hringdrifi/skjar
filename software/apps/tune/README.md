# skjar-tune（チューナー）

楽器のチューナー（クロマチック）。SKJÁR のマイク（ICS-43434）で音を聴き、一番近い音名と、その音からのずれ（セント）を見せる。見た目は、ラックに積むオーディオ機器の前面パネル：左に蛍光表示管（VFD）ふうの音名・周波数・セント、真ん中に後ろから照らした針のメーター、右に FLAT / IN TUNE / SHARP のランプ、基準の A4、入力のレベルの LED。タッチ UI（`skjar-ui`）とは別の実行ファイルで、タッチ UI と一緒にビルドされ、`cmake --install` で一緒に入る。

- **コンソール（サイバーデッキモード）から起動する。** タッチ UI からは Apps タブ、または System タブの「Open console」でコンソールに出て、ログインして打つ：

```sh
skjar-tune
```

- 画面いっぱいに出る。**Esc** か、右下の電源のボタン（タッチ）で終わり、コンソール（タッチ UI の Apps タブから起動したときは UI）に戻る。タッチ UI が出ている間は起動しない（skjar-run と同じ）。
- 音を鳴らすと、音名（7 セグメントの A〜G。B は b、D は d）、♯、オクターブ（C4 が真ん中のド）、周波数（0.1 Hz まで）、ずれ（±50 セント）が出て、針が振れる。±3 セントの中なら緑の IN TUNE が点き、外なら FLAT か SHARP が赤く点く。音が消えてから 1.5 秒は表示を残し、そのあと針は左の止めに戻る。
- **基準の A4**（430〜450 Hz、初めは 440 Hz）：**,** と **.**（← → や - = でも）で 1 Hz ずつ、**0** で 440 Hz に戻す。画面の − ＋ のボタンでも変えられる。`ui.conf` と同じフォルダの `tune.conf` に覚える（`a4=442`。`--config <path>` で別のファイルにできる）。
- 字は Montserrat（40 px まで）しかないので、大きな音名と数字は 7 セグメントを四角で組んで描く（消えているセグメントもうっすら見せる）。CM0 はソフトウェアで描くので、変わったセグメント・ランプ・LED だけ色を替え、ふだん動くのは針だけにする。
- キーは skjar-run と同じく Linux のキーボード（evdev）から読み、動いている間は独り占めする。`video`・`input`・`audio` のグループが要る。
- オプション：`--rotate`、`--fb`、`--vt`、`--zoom` はタッチ UI と同じ（[software/ui/README.md](../../ui/README.md) の「起動のオプション」）。
  - `--device <alsa>`：録音のデバイス（`arecord -D`。既定は `/etc/asound.conf` の既定の録音デバイス＝マイクの左のスロット、モノラル）。
  - `--tone <hz>`：マイクの代わりに、決まった高さの音（倍音つき。少し揺らす）を作って聴かせる（確認用）。
  - `--snapshot <bmp>`：確認用。2 秒分を動かした画面を BMP に書いて終わる（`--tone` がなければ 110.5 Hz＝A2 の +8 セント）。
- **Windows で試す：** PC の既定のマイク（waveIn）で聴く。

```bat
..\..\build-windows\skjar-tune.exe --zoom 75
```

## 測り方

- マイクは 48 kHz・16 ビット・モノラルで読む。実機は `arecord` を子のプロセスで動かして、パイプを待たずに読む（[src/mic.c](src/mic.c)）。録音のカードは S32_LE・2 チャンネルだけなので、`/etc/asound.conf` の dsnoop ＋ plug が変換する（[software/os/drivers/skjar-sound/README.md](../../os/drivers/skjar-sound/README.md)）。
- 33 ms ごとに測る（[src/pitch.c](src/pitch.c)）。
  1. 2 つずつ平均して 24 kHz にし、最後の 75 ms に YIN（de Cheveigné & Kawahara, 2002）を使って周期のおおよそを出す。測れるのは 40 Hz〜2 kHz（ベースの E1 41 Hz から）。−54 dBFS より小さい音と、はっきりしない音（YIN の値が 0.25 より大きい）は使わない。
  2. 48 kHz のままの音（4 つの移動平均で雑音を減らしたもの）で、周期のまわりだけ差の関数を計算し直し、谷の底を放物線で補う。24 kHz のままでは、高い音で 2 セントほどずれたため。窓は 50 ms か、周期の 4 つ分の長いほう（低い音で雑音に負けないように）。
- 画面では、最後の 3 回の中央値を使う（半音より大きく変わったら、すぐ新しい音に替える）。針は、ばねと少し弱めの制動で動かす（アナログのメーターらしく、ほんの少し行き過ぎて戻る）。

## ビルド

LVGL をアプリごとにコンパイルしないよう、タッチ UI と 1 本のビルドで作る（[software/README.md](../../README.md) の「ビルド」）。

```bat
cd ..\..
py tools\build_windows.py --test
```

`software/build-windows/` に `skjar-tune.exe` と、中身のテスト（`pitch-test.exe`）ができる。テストは、作った音（正弦波と、基音より 2 倍音が強い弦のような音。41 Hz〜1.76 kHz の 16 の高さ）を 1 回で 1 セント以内、雑音入り（SN 比 15 dB くらい）を 2 セント以内で測れるか、小さい音と白色雑音を音にしないか、音名・オクターブ・セントの計算を見る。

## ファイル

| ファイル | 内容 |
|---|---|
| [src/tune_main.c](src/tune_main.c) | 起動、描画先、メインループ（聴く → 測る → 画面）、`--snapshot` |
| [src/tune_view.c](src/tune_view.c) | 画面（パネル、7 セグメント、メーター、ランプ、ボタン、キー） |
| [src/pitch.c](src/pitch.c) | 音の高さを測る（YIN と細かい補い）、音名（LVGL を使わない） |
| [src/mic.c](src/mic.c) | マイク（Linux は arecord、Windows は waveIn）と、確認用に作る音 |
| [tests/pitch_test.c](tests/pitch_test.c) | 測り方のテスト |
| [CMakeLists.txt](CMakeLists.txt) | ビルドの設定（software/CMakeLists.txt から取り込まれる） |

## 実機で確かめること

- マイクで測れるか（ギターの開放弦、声、口笛）。ICS-43434 の音の穴は基板の下面にあるので、ケースの中で音が小さければ `GATE_DB`（[src/tune_main.c](src/tune_main.c)）を下げる。
- 測るのと針の描き直しが CM0 で間に合うか（30 回 / 秒の測りと 60 コマ / 秒の画面）。重ければ測る間隔（`MEASURE_MS`）を延ばす。
- 録音できないとき（`audio` のグループがない、デバイスがないなど）は、arecord が終わり、VFD の窓に「MIC STOPPED」が出ることを確かめる。
