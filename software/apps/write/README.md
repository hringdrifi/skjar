# skjar-write（ワープロ）

本体だけで文章を書くアプリ。日本語をローマ字で打って漢字に変換し、Markdown のファイル（`.md`）に保存する。見出し・太字・箇条書きなどは、画面でそれらしく見える。タッチ UI（`skjar-ui`）とは別の実行ファイルで、タッチ UI と一緒にビルドされ（下の「ビルド」）、`cmake --install` で一緒に入る。

- **起動：** タッチ UI の Apps タブの「Write」を叩く。コンソール（サイバーデッキモード）からは：

```sh
skjar-write
```

- 前に開いていた文書が出る（なければ、新しい文書）。`skjar-write メモ.md` のように、開く文書を渡せる。
- 画面いっぱいに出る。**Esc**（か Ctrl+Q、画面の Quit）で終わる。保存していない変更があれば、保存するかを聞く。
- タッチ UI が出ている間は、コンソールからは起動しない（同じ画面に 2 つ描かないように断る）。

## 実機で要るもの

リポジトリには入れていない（どちらも apt で入る）。

```sh
sudo apt install skkdic fonts-ipafont-gothic
```

- **辞書（`skkdic`）：** SKK の辞書 `/usr/share/skk/SKK-JISYO.L`（GPL）。起動時に丸ごと読む。**なくても動くが、漢字にならない**（ひらがなとカタカナだけ。左下に「No dictionary: kana only」と出る）。探す順は、`--dict`、`write.conf` の `dict=`、設定のフォルダの `SKK-JISYO.L`、`/usr/share/skk/`。文字コードは EUC-JP でも UTF-8 でもよい。
- **フォント（`fonts-ipafont-gothic`）：** 日本語の TTF（タッチ UI のニュースや skjar-agent と同じ場所を探す。`--font` か `write.conf` の `font=` で指定できる）。なければ、日本語は出ない。

## 日本語の入力

左の「あ / A」が、いまの入力。**Ctrl+Space**（か Ctrl+J、画面のボタン）で切り替える。

| 状態 | キー | 動き |
|---|---|---|
| かなを打っている（下線） | 文字 | ローマ字 → ひらがな（`nn` で「ん」、子音を重ねて「っ」、`-` で「ー」、`,` `.` `[` `]` で「、。「」」） |
| | Space（か ↓） | 変換する |
| | Enter | ひらがなのまま確定 |
| | Ctrl+K | カタカナで確定 |
| | Backspace / Esc | 1 文字消す / 全部やめる |
| 変換している | Space（か ↓）/ ↑ | 次 / 前の候補（2 回目から候補の一覧が出る） |
| | 1〜9 | 一覧の番号で選ぶ（次の文節へ進む。最後の文節なら確定） |
| | ← → | 文節を移る（選んでいる文節は、太いオレンジの下線） |
| | Shift+← → | 文節を縮める / 伸ばす |
| | Enter（か、次の字を打つ） | 確定 |
| | Esc / Backspace | かなに戻る |

- **変換は簡易なもの。** 辞書にある語で文節に分け、文節ごとに候補を出すだけで、文のつながりは見ない（PC の日本語入力のように、長い文を一度に正しくは変換できない）。**単語か文節ごとに変換する**と楽。切り方が違うときは Shift+← → で直す。
- 選んだ候補は覚えて、次からその読みの最初に出す（設定のフォルダの `write-learn.txt`。保存するときと終わるときに書く）。
- 「は」「です」「する」など、ひらがなで書くことが多い語は、ひらがなが最初の候補。
- 送りがなのある語は、よくある活用の形だけ変換できる（書く、書きます、食べた、新しかった など）。
- 行の頭では、かなのままでも Markdown の記号（`#` `-` `>` `1.`）がそのまま入る。数字・大文字・空白は、いつも半角で入る。
- かなのとき、**Tab** は全角の空白 1 つ（段落の字下げ）。

## 編集

| キー | 動き |
|---|---|
| ← → ↑ ↓、Home / End、PageUp / PageDown、Ctrl+Home / End | カーソル（Shift を押しながらで選ぶ） |
| Ctrl+A / C / X / V | 全部選ぶ / コピー / 切り取り / 貼り付け（このアプリの中だけ） |
| Ctrl+Z / Ctrl+Y | 元に戻す / やり直す |
| Ctrl+B / Ctrl+I | 選んだところを `**太字**` / `*斜体*` にする |
| Enter | 箇条書き・番号つき・引用の行では、次の行に同じ記号を付ける（記号だけの行で打つと、記号を消して終わる） |
| Tab / Shift+Tab | 箇条書きを 1 段下げる / 上げる |
| Ctrl+F | 検索（下に入力欄。日本語も打てる。Enter で次、Esc で閉じる） |
| Ctrl+S / Ctrl+Shift+S | 保存 / 名前を付けて保存 |
| Ctrl+O / Ctrl+N | 開く（一覧から ↑ ↓ と Enter）/ 新しい文書 |

- 画面を叩くとカーソルがそこへ移り、上下になぞると送れる。左のボタン（New、Open、Save、Quit、あ / A）も叩ける。
- 左の柱に、ファイル名（変更があると `*`）、字数、行、お知らせ（保存した、見つからない など）が出る。

## Markdown の見え方

ファイルの中身はふつうのテキストで、記号（`#`、`**` など）もそのまま残り、画面では薄い色で見える。

| 書き方 | 画面 |
|---|---|
| `# ` `## ` `### ` | 大きさの違う見出し（太字） |
| `**太字**` `*斜体*` `` `コード` `` `~~打ち消し~~` | 太字 / 色 / 色 / 線（斜体の字形はないので、色で分ける） |
| `- ` `* ` `+ `、`1. ` | 点つき・番号つきの一覧（折り返した行は、記号の幅だけ下がる） |
| `> ` | 左に線のある引用 |
| `---` | 罫線 |
| ```` ``` ```` の行の間 | 背景のあるコード |
| `[文字](URL)` | 下線つきの文字（開く機能はない） |

表、画像、脚注などは、書いたとおりの文字で出る。

## ファイル

- **文書：** ホームの `Documents`（`--dir` か `write.conf` の `dir=` で変えられる。なければ作る）。「開く」の一覧には、そこの `.md` と `.txt` が新しい順に出る。
- 名前を付けて保存では、最初の行（見出し）が名前の初めの案になる。拡張子を書かなければ `.md`。同じ名前があれば、上書きするかを聞く。
- 保存は、一時ファイルに書いてから名前を付け替える（書いている途中で電源が落ちても、元のファイルが残る）。**自動では保存しない。**
- **設定：** `ui.conf` と同じフォルダの `write.conf`（`~/.config/skjar/write.conf`。Apps タブから起動したときも、ログインしたユーザーのもの）。

| 項目 | 内容 |
|---|---|
| `last=` | 前に開いていた文書（アプリが書く） |
| `ime=` | 前に終わったときの入力（1 がかな。アプリが書く） |
| `dir=` | 文書のフォルダ |
| `dict=` | SKK の辞書 |
| `font=` | 日本語のフォント |
| `size=` | 本文の字の大きさ（px。初めは 26、16〜48） |

- オプション：`--dir`、`--dict`、`--font`、`--size` は上の項目と同じ。`--rotate`、`--fb`、`--touch`、`--vt`、`--zoom` はタッチ UI と同じ（[software/ui/README.md](../../ui/README.md) の「起動のオプション」）。`--snapshot <bmp>` は確認用で、設定を読み書きせず、`--keys` の打ち方（[src/write_main.c](src/write_main.c) の頭）をしてから画面を BMP に書いて終わる。
- キーは Linux のキーボード（evdev）から読み、動いている間は独り占めする（skjar-type と同じ）。文字にするのは US 配列。
- `/dev/fb0`、`/dev/input/event*`、`/dev/tty1` を開くので、ユーザーが `video` と `input` のグループに入っていること。
- 無操作で画面を消す機能はない（タッチ UI の機能なので）。

## Windows で試す

窓を選んで、PC のキーボードで打つ（**PC の日本語入力は切っておく**。アプリが自分でローマ字を変換する）。辞書は自分で用意して `--dict` で渡す（なければ、かなだけ）。フォントは BIZ UDゴシックなどを探す。

```bat
..\..\build-windows\skjar-write.exe --zoom 75 --dict SKK-JISYO.L
```

## ビルド

LVGL をアプリごとにコンパイルしないよう、タッチ UI と 1 本のビルドで作る（[software/CMakeLists.txt](../../CMakeLists.txt) がこのフォルダを取り込む。Windows では [software/tools/build_windows.py](../../tools/build_windows.py)。[software/README.md](../../README.md) の「ビルド」）。

```bat
cd ..\..
py tools\build_windows.py --test
```

`software/build-windows/` に `skjar-write.exe` と、中身のテスト（`write-test.exe`）ができる。

## ファイル（ソース）

| ファイル | 内容 |
|---|---|
| [src/write_main.c](src/write_main.c) | 起動、描画先、メインループ、確認用の画面の写し |
| [src/editor.c](src/editor.c) | キーと操作：編集、日本語の入力の進み方、開く・保存、検索、左の柱 |
| [src/layout.c](src/layout.c) | 表示：フォント、行の折り返し、描画（文章、候補の一覧、入力欄、ファイルの一覧）、タッチ |
| [src/text.c](src/text.c) | 文書の中身と、元に戻す・やり直す |
| [src/markdown.c](src/markdown.c) | Markdown の行の種類と、行の中の飾り |
| [src/romaji.c](src/romaji.c) | ローマ字 → ひらがな |
| [src/dict.c](src/dict.c) | SKK の辞書を読んで引く |
| [src/kkc.c](src/kkc.c) | かな漢字変換（文節に分ける、候補を並べる、覚える） |
| [src/files.c](src/files.c) | ファイルの読み書きと一覧（OS ごとの違い） |
| [tests/write_test.c](tests/write_test.c) | 中身のテスト（テストの中の小さな辞書を使う） |
| [write.app](write.app) | Apps タブの登録 |

text.c から files.c までは LVGL を使わない。共有するコードは [software/common/](../../common/) のものを使う：[keys_source.c](../../common/src/keys_source.c)（このアプリのために、Ctrl と Shift、Home / End / PageUp / PageDown / Delete、押しっぱなしの繰り返しを渡す `keys_source_set_editor` を足した）、[platform.c](../../common/src/platform.c)、[settings.c](../../common/src/settings.c)。

## 実機で確かめること

[docs/open-items.md](../../../docs/open-items.md) の「ワープロのアプリ」。
