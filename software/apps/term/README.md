# skjar-term（ターミナル）

CM0 のシェルを、日本語も出る画面で使うアプリ。tty1 のコンソールは日本語を出せないので、LVGL で字を描く端末を別に用意した。ほかのアプリと同じく、タッチ UI（`skjar-ui`）とは別の実行ファイルで、コンソールか Apps タブ（Terminal）から起動し、画面いっぱいに出す。シェルを終えると（`exit`、Ctrl+D）、アプリも終わる。

## できること

- 1920 × 480 に 192 × 24 字（字の大きさ 20 px のとき。`size=` で変えられる）。
- `TERM=xterm-256color` として動く：カーソルの移動と消去、スクロールの範囲、行と字の挿入・削除、色（16 色、256 色、24 ビット）、太字・薄く・下線・反転・取り消し線、もう 1 つの画面（vim、less、htop などの全画面）、DEC の罫線の字。
- UTF-8。全角の字は 2 セル、結合文字などの幅のない字は捨てる（あいまいな幅の字は 1 セル）。
- 罫線（U+2500〜）とブロック（U+2580〜）は、フォントの字ではなく、セルの大きさの線と四角で描く（日本語のフォントでは罫線が全角の幅で、隣のセルにはみ出すため）。
- 画面から流れた行を 2000 行まで残し、遡って見られる。
- 色は System タブの Look に合わせる（Steam・Sport・Cyber・Term ではスキンの地と字の色、カーソルは差し色）。

## キー

| キー | 動き |
|---|---|
| 字、Enter、Backspace、Tab、Esc、矢印、Home、End、PageUp、PageDown、Delete | シェルに送る（Shift・Ctrl 付きの矢印なども xterm と同じ並び） |
| Ctrl ＋ 英字など | 制御文字（Ctrl+C、Ctrl+D、Ctrl+Z、Ctrl+R など） |
| Shift ＋ PageUp / PageDown | 流れた行を遡って見る・戻る（指で画面を上下になぞっても同じ）。何か打つと、いちばん下に戻る |
| Ctrl ＋ Shift ＋ Q | シェルを終わらせて、アプリを終える |

物理キーは `keys_source.c` の編集用のモードで読む（コンソールから起動するので、キーは CM0 に届いている）。Alt と F1〜F12 は、いまは送らない（`keys_source.c` が読まないため。`vt_encode_key` は対応している）。

## 作り

| ファイル | 内容 |
|---|---|
| [src/vt.c](src/vt.c) | 端末の画面：シェルが書いたバイト列を読んで、セル（字・色・飾り）の表にする。LVGL にも OS にもよらない |
| [src/term_view.c](src/term_view.c) | 描く（画面いっぱいの部品 1 つに、セルを読んで描く。書き換わった行だけ描き直す）、キー、指でなぞって遡る |
| [src/pty.c](src/pty.c) | 子のシェル。Linux は `forkpty`（ログインシェル、ホームのフォルダから）、Windows は ConPTY（`cmd.exe`。PC で試すため） |
| [src/term_main.c](src/term_main.c) | 描画先（`skjar-agent` と同じ）、設定、確認用のオプション |
| [tests/vt_test.c](tests/vt_test.c) | 折り返し、全角の字、消去、スクロールの範囲、もう 1 つの画面、色、キーのテスト |

## 設定

`~/.config/skjar/term.conf`（skjar-ui の設定と同じフォルダ）。1 行に 1 つ `名前=値`。

| 名前 | 初期値 | 内容 |
|---|---|---|
| `shell` | ユーザーのログインシェル | 動かすコマンド（空白で区切って引数。引用符は使えない） |
| `font` | IPA ゴシック（`/usr/share/fonts/opentype/ipafont-gothic/ipag.ttf`） | 字のフォント（TTF）。等幅のフォントにする |
| `size` | `20` | 字の大きさ（px） |
| `scrollback` | `2000` | 遡って見られる行の数 |

日本語のフォントがなければ、ドットの字（ASCII だけ）で動く。IPA ゴシックは `sudo apt install fonts-ipafont-gothic`。

## 試し方

```sh
skjar-term                                                  # 実機のコンソールから
skjar-term --snapshot /tmp/term.bmp --demo                  # シェルを動かさず、色・日本語・罫線の画面を書く
skjar-term --snapshot /tmp/term.bmp --type 'ls -l\n'        # シェルを動かし、打って 3 秒後の画面を書く
```

Windows の窓（`build-windows\skjar-term.exe`）では、ConPTY で `cmd.exe` が動く（`--shell powershell.exe` も可）。
