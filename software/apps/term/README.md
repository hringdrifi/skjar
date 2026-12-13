# skjar-term（ターミナル）

SSH でほかの機械に入るか、CM0 のシェルを、日本語も出る画面で使うアプリ。tty1 のコンソールは日本語を出せないので、LVGL で字を描く端末を別に用意した。ほかのアプリと同じく、タッチ UI（`skjar-ui`）とは別の実行ファイルで、コンソールか Apps タブ（Terminal）から起動し、画面いっぱいに出す。

## 接続先を選ぶ

起動すると、まず接続先の一覧が出る。

1. 前に繋いだ所（新しい順。`term.hosts` に残る。20 まで）
2. `~/.ssh/config` の `Host`（`*` などの型は除く）
3. `term.conf` の `host=`
4. Local shell（この機械のシェル）

矢印で選んで Enter（指で行に触れても同じ）。新しい所は、そのまま `user@host` と打って Enter。打つと一覧も絞られる。選ぶと `ssh 接続先` を端末の中で動かすので、ホストの鍵の確認、パスワード、鍵の合言葉は、ssh が聞いてきたときにそのまま打つ。ポートや鍵の指定は `~/.ssh/config` に書く。

接続が終わると（`exit`、切断、エラー）、画面を残したまま右上に札が出て、キーを押すと一覧に戻る。一覧で Esc を押すと、アプリが終わる。

| キー（一覧） | 動き |
|---|---|
| ↑ ↓、PageUp、PageDown、Home、End | 選ぶ |
| Enter | 繋ぐ |
| 字 | 接続先を打つ（一覧も絞る）。Backspace で消す |
| Tab | 選んだ所を欄に写す（ユーザー名を変えるときなど） |
| Delete | 前に繋いだ所を一覧から消す |
| Esc | 打った字を消す。空ならアプリを終える |

実機には `ssh`（openssh-client）が要る。Raspberry Pi OS には初めから入っている。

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
| Ctrl ＋ Shift ＋ Q | 接続（シェル）を終わらせて、アプリを終える |

物理キーは `keys_source.c` の編集用のモードで読む（コンソールから起動するので、キーは CM0 に届いている）。Alt と F1〜F12 は、いまは送らない（`keys_source.c` が読まないため。`vt_encode_key` は対応している）。

## 作り

| ファイル | 内容 |
|---|---|
| [src/vt.c](src/vt.c) | 端末の画面：シェルが書いたバイト列を読んで、セル（字・色・飾り）の表にする。LVGL にも OS にもよらない |
| [src/term_view.c](src/term_view.c) | 描く（画面いっぱいの部品 1 つに、セルを読んで描く。書き換わった行だけ描き直す）、キー、指でなぞって遡る |
| [src/pty.c](src/pty.c) | 子のシェルか ssh。Linux は `forkpty`（ログインシェル、ホームのフォルダから）、Windows は ConPTY（`cmd.exe` と、Windows の `ssh.exe`。PC で試すため） |
| [src/hosts.c](src/hosts.c) | 接続先の一覧（`term.hosts`、`~/.ssh/config`、`host=`） |
| [src/term_main.c](src/term_main.c) | 描画先（`skjar-agent` と同じ）、設定、確認用のオプション |
| [tests/vt_test.c](tests/vt_test.c) | 折り返し、全角の字、消去、スクロールの範囲、もう 1 つの画面、色、キーのテスト |

## 設定

`~/.config/skjar/term.conf`（skjar-ui の設定と同じフォルダ）。1 行に 1 つ `名前=値`。

| 名前 | 初期値 | 内容 |
|---|---|---|
| `host` | なし | 一覧に出す接続先（`user@host` など。何行でも） |
| `ssh` | `ssh` | ssh のコマンド（空白で区切って引数。例：`ssh -o ServerAliveInterval=30`） |
| `shell` | ユーザーのログインシェル | Local shell で動かすコマンド（空白で区切って引数。引用符は使えない） |
| `font` | IPA ゴシック（`/usr/share/fonts/opentype/ipafont-gothic/ipag.ttf`） | 字のフォント（TTF）。等幅のフォントにする |
| `size` | `20` | 字の大きさ（px） |
| `scrollback` | `2000` | 遡って見られる行の数 |

日本語のフォントがなければ、ドットの字（ASCII だけ）で動く。IPA ゴシックは `sudo apt install fonts-ipafont-gothic`。

## 試し方

```sh
skjar-term                                                  # 実機のコンソールから（接続先の一覧）
skjar-term --ssh pi@skjar.local                             # 一覧を出さずに繋ぐ（終わると一覧に戻る）
skjar-term --local                                          # この機械のシェルだけ（終わるとアプリも終わる）
skjar-term --snapshot /tmp/term.bmp --demo                  # シェルを動かさず、色・日本語・罫線の画面を書く
skjar-term --local --snapshot /tmp/term.bmp --type 'ls -l\n'  # シェルを動かし、打って 3 秒後の画面を書く
```

Windows の窓（`build-windows\skjar-term.exe`）では、ConPTY で Windows の `ssh.exe` と `cmd.exe` が動く（`--shell powershell.exe` も可）。
