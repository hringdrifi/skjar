# skjar-neko（部屋でくつろぐ子猫）

画面を部屋に見立てて、ドット絵の子猫がくつろぐファンアプリ。キーを打っていると、ときどき子猫がこちらを向いて「ニャー」と鳴く。Enter では、ときどき毛を逆立てて「シャー」と威嚇する。タッチ UI（`skjar-ui`）とは別の実行ファイルで、タッチ UI と一緒にビルドされ、`cmake --install` で一緒に入る。

- **コンソールから起動し、キーボードモードで動く。** タッチ UI からは System タブの「Open console」でコンソールに出て、ログインして打つ：

```sh
skjar-neko
```

- 動いている間、物理キーは **PC に行く**（タッチ UI が出ているときと同じ）。PC で打つたびに猫が鳴く。アプリが RP2040 に `HELLO,0` / `ALIVE,<seq>,0` を送り、RP2040 が「UI が出ている」とみなすため（[docs/protocol.md](../../../docs/protocol.md) の 2.6。決まりは [software/README.md](../../README.md) の「キーボードモードで動くアプリ」）。
- 画面にタッチキーはないので、キーマップは物理キーだけで全部打てるレイヤー 3 になる（`0` の引数）。
- アプリにはキーの中身は届かない。RP2040 の `ACT`（何か打たれた）で鳴き、`ACT,ENT`（Enter）で威嚇する。
- 終わるのは、画面の右上の **×**。終わると `BYE` を送り、キーはすぐコンソールに戻る。落ちても、3 秒でコンソールに戻る。
- **PC がつながっていない**と、キーは CM0 に来る（画面の左上に「No PC」）。そのときはキーを自分で読んで、同じように鳴く。**Esc** で終わる。
- 子猫を叩くと、必ず鳴く。床を叩くと、そこまで歩いてくる。
- **ふだん：** 放っておくと、座る（まばたき、しっぽ）・歩く・毛づくろい・ごはん・ベッドで寝る を気ままに繰り返す。夜は寝に行きやすい。
- **キーを押すと：** ときどき（初期値は 8%。`--meow-chance <0〜100>` で変えられる）、こちらを向いて鳴く。鳴いたあと 4 秒は鳴かない。外れたときは何もせず、くつろいだまま（寝ていれば起こさない）。毎回鳴いて吹き出しが変わるとうるさいので、こうした。鳴くときは、同じ 1 匹の子猫のしぐさが前と違うものになる（目を細めて鳴く・目を開けて鳴く・ウインク・前足を上げる・ぴょんと跳ねる）。吹き出しの言葉も変わる（NYA、MEW、NYAN…）。
- **Enter：** ときどき（初期値は 30%。`--hiss-chance <0〜100>` で変えられる）、毛を逆立てて牙をむき、震えて「SHAA!」。その間、部屋が赤くなる。外れたときは、ほかのキーと同じ扱い。
- **部屋：** 窓の外は時刻で昼と夜が替わり（18 時〜6 時が夜）、壁の時計は今の時刻を指す。夜は部屋が少し暗くなり、ランプのまわりだけ明るい。
- 絵は 320 × 80 ドットで描き、6 倍にして画面いっぱい（1920 × 480）に出す。部屋は四角の組み合わせ（[src/room.c](src/room.c)）、子猫は文字で書いたドット絵（[src/kitten.c](src/kitten.c)）で、画像のファイルは持たない。前のコマと違う所だけを描き直す。鳴き声は猫の録音（ニャー 3 種とシャー。Freesound の CC0：ニャーは [Luke100000](https://freesound.org/s/476918/)、シャーは [Zabuhailo](https://freesound.org/s/146963/)）を実行ファイルに埋め込み（[src/cat_recordings.inc](src/cat_recordings.inc)）、起動時に一時フォルダ（`$TMPDIR` か `/tmp`）に書いて、終わるときに消す（[src/cat_sound.c](src/cat_sound.c)）。音は `aplay` で鳴らす。
- タッチ UI が出ている間は起動しない（画面と UART を取り合わない）。
- `/dev/fb0`、`/dev/input/event*`、`/dev/tty1`、`/dev/serial0` を開くので、ユーザーが `video`、`input`、`dialout` のグループに入っていること（Raspberry Pi OS の最初のユーザーは入っている）。
- オプション：`--rotate`、`--fb`、`--touch`、`--vt`、`--zoom` はタッチ UI と同じ（[software/ui/README.md](../../ui/README.md) の「起動のオプション」）。`--link <tty|COMn|->` は RP2040 との UART（実機の初期値は `/dev/serial0`。`-` なら線を開かず、送る行を標準エラーに出す）。確認用に、`--snapshot <bmp>` は画面を BMP に書いて終わり（`--pose <名前>` で子猫の姿を選ぶ：`sit` `meow` `wink` `paw` `walk` `groom` `eat` `sleep` `hiss`）、`--hour <0〜23>` は時刻の「時」を決め（昼と夜を見る）、`--write-sounds <prefix>` は鳴き声を `<prefix>meow0.wav`〜`meow2.wav` と `<prefix>hiss.wav` に書いて終わる。`--record <mp4>` は紹介の動画用で、台本（[src/neko_main.c](src/neko_main.c) の `RECORD_CUES`）どおりに子猫を動かし、画面を動画にして終わる（ffmpeg が要る。音は入れない）。`--events <txt>` を付けると、台本の区切り・打った 1 打・鳴いた・威嚇した を時刻つきで書く。
- **紹介の動画：** 画面を白く光らせた本体のレンダリング（[docs/images/render_blank.png](../../../docs/images/render_blank.png)）の画面に `--record` の動画をはめ込み（skjar-type の [make_type_demo.py](../type/tools/make_type_demo.py) を使う）、下の帯に説明の字幕を付け、鳴き声とキーの音（合成）を `--events` の時刻に置く。42 秒で、座る → ごはん → 毛づくろい → PC で打つと、ときどき鳴く → Enter でシャー → 夜になって寝る、の順。動画では、鳴くのは見せたいところだけにしてある（実際は 1 打ごとに 8%）。鳴き声の録音は大きさがまちまちなので、動画ではそろえて大きくしている。このフォルダの `build-demo/neko_render.mp4`（音つき）と、動く WebP（音なし）ができる（`build-demo/` は Git に入れない）。先に下の「ビルド」で `skjar-neko.exe` を作っておく。Python の numpy と Pillow、日本語のフォント（Windows なら游ゴシック）が要る。

```bat
py tools\make_neko_demo.py
```
- **Windows で試す：** 窓を選んで、PC のキーボードで打つ（Enter で威嚇、Esc で終わり）。RP2040 がないので、線は開かない（`--link -`）。標準入力に `OUT,PC` と打つとキーボードモードのつもりになり、`ACT` や `ACT,ENT` と打つと、RP2040 から届いたことになる。XIAO RP2040 を COM ポートでつなげば `--link COM5` のようにもできる。

```bat
..\..\build-windows\skjar-neko.exe --zoom 75
```

## ビルド

LVGL をアプリごとにコンパイルしないよう、タッチ UI と 1 本のビルドで作る（[software/README.md](../../README.md) の「ビルド」）。

```bat
cd ..\..
py tools\build_windows.py
```

## ファイル

| ファイル | 内容 |
|---|---|
| [src/neko_main.c](src/neko_main.c) | 起動、描画先、部屋の絵を拡大して出す、キー（RP2040 の `ACT` と、自分で読むキー）、メインループ、録画（`--record`） |
| [src/room.c](src/room.c) | 部屋のドット絵（窓の昼と夜、時計、家具。LVGL を使わない） |
| [src/kitten.c](src/kitten.c) | 子猫のドット絵と動き、吹き出し（LVGL を使わない） |
| [src/cat_sound.c](src/cat_sound.c) | 鳴き声を一時フォルダに書いて鳴らす |
| [tools/make_neko_demo.py](tools/make_neko_demo.py) | 説明付きの紹介の動画（レンダリングの画面にはめ込み、字幕と音を付ける） |
| [src/cat_recordings.inc](src/cat_recordings.inc) | 鳴き声の録音（wav をそのまま C の配列にしたもの。CC0、出典はファイルの先頭） |
| [software/common/src/](../../common/src/) の `link.c`、`serial_port.c`、`keys_source.c`、`platform.c` | RP2040 との UART、キーの読み取り、時刻と音。タッチ UI・ほかのアプリと共通 |
