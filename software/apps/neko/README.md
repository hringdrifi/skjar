# skjar-neko（鳴く猫）

画面に猫の顔を出し、キーを押すたびに顔が変わって「ニャー」と鳴くファンアプリ。Enter では威嚇の顔になって「シャー」と鳴く。タッチ UI（`skjar-ui`）とは別の実行ファイルで、タッチ UI と一緒にビルドされ、`cmake --install` で一緒に入る。

- **コンソールから起動し、キーボードモードで動く。** タッチ UI からは System タブの「Open console」でコンソールに出て、ログインして打つ：

```sh
skjar-neko
```

- 動いている間、物理キーは **PC に行く**（タッチ UI が出ているときと同じ）。PC で打つたびに猫が鳴く。アプリが RP2040 に `HELLO,0` / `ALIVE,<seq>,0` を送り、RP2040 が「UI が出ている」とみなすため（[docs/protocol.md](../../../docs/protocol.md) の 2.6。決まりは [software/README.md](../../README.md) の「キーボードモードで動くアプリ」）。
- 画面にタッチキーはないので、キーマップは物理キーだけで全部打てるレイヤー 3 になる（`0` の引数）。
- アプリにはキーの中身は届かない。RP2040 の `ACT`（何か打たれた）で鳴き、`ACT,E`（Enter）で威嚇する。
- 終わるのは、画面の右上の **×**。終わると `BYE` を送り、キーはすぐコンソールに戻る。落ちても、3 秒でコンソールに戻る。
- **PC がつながっていない**と、キーは CM0 に来る（画面の左下に「No PC」）。そのときはキーを自分で読んで、同じように鳴く。**Esc** で終わる。
- 猫の顔を叩いても鳴く。
- 顔は押すたびに前と違うものにする：毛の色 6 種類（茶トラ・灰色・黒・白・クリーム・キジトラ）、目 5 種類（丸い目・^ ^・ウインク・細めた目・きらきら）、目の色、瞳の太さ、首の傾き、口の開き、ほっぺ。威嚇の顔は、毛の色はそのまま、耳を伏せ、毛を逆立て、目を吊り上げ、牙をむく。
- 顔は形の式で描き（[src/cat_face.c](src/cat_face.c)）、鳴き声は起動時に合成して一時フォルダ（`$TMPDIR` か `/tmp`）に書き、終わるときに消す（[src/cat_sound.c](src/cat_sound.c)）。画像と音のファイルは持たない。音は `aplay` で鳴らす。
- タッチ UI が出ている間は起動しない（画面と UART を取り合わない）。
- `/dev/fb0`、`/dev/input/event*`、`/dev/tty1`、`/dev/serial0` を開くので、ユーザーが `video`、`input`、`dialout` のグループに入っていること（Raspberry Pi OS の最初のユーザーは入っている）。
- オプション：`--rotate`、`--fb`、`--touch`、`--vt`、`--zoom` はタッチ UI と同じ（[software/ui/README.md](../../ui/README.md) の「起動のオプション」）。`--link <tty|COMn|->` は RP2040 との UART（実機の初期値は `/dev/serial0`。`-` なら線を開かず、送る行を標準エラーに出す）。確認用に、`--snapshot <bmp>` は顔を 1 つ描いた画面を BMP に書いて終わり（`--hiss` で威嚇の顔、`--seed <n>` で顔を選ぶ）、`--write-sounds <prefix>` は鳴き声を `<prefix>meow0.wav`〜`meow4.wav` と `<prefix>hiss.wav` に書いて終わる。
- **Windows で試す：** 窓を選んで、PC のキーボードで打つ（Enter で威嚇、Esc で終わり）。RP2040 がないので、線は開かない（`--link -`）。標準入力に `OUT,PC` と打つとキーボードモードのつもりになり、`ACT` や `ACT,E` と打つと、RP2040 から届いたことになる。XIAO RP2040 を COM ポートでつなげば `--link COM5` のようにもできる。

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
| [src/neko_main.c](src/neko_main.c) | 起動、描画先、画面、キー（RP2040 の `ACT` と、自分で読むキー）、メインループ |
| [src/cat_face.c](src/cat_face.c) | 猫の顔（決め方と描き方。LVGL を使わない） |
| [src/cat_sound.c](src/cat_sound.c) | 鳴き声の合成と .wav |
| [software/common/src/](../../common/src/) の `link.c`、`serial_port.c`、`keys_source.c`、`platform.c` | RP2040 との UART、キーの読み取り、時刻と音。タッチ UI・ほかのアプリと共通 |
