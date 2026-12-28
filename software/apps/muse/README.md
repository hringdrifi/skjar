# muse（skjar-muse）

SKJÁR から、Meta の個人エージェント [Muse](https://muse.ai/) と文字で話すアプリ。[Muse Gadget SDK](https://github.com/meta/muse-gadget-sdk) の Linux 版（`musegadget`）を通してつなぐ。ライセンスは [MIT](../../../LICENSES/MIT.txt)。

**実機（CM0）のコンソールから起動して、本物の Muse と話せた**（2026-12-29）。Apps タブからの起動、線の動きのなめらかさ、長く使ったときの様子は、まだ確かめていない。

[skjar-agent](../agent/) とコードは共有しない。エージェントごとに別のアプリにし、画面の考え方だけをそろえる。

```
Muse（Meta のクラウド） ─ musegadget のサービス ─ ソケット ─ bridge/muse_bridge.py ─ 標準入出力 ─ skjar-muse
```

## 画面「一筆の道」

会話が 1 本の線に沿って、左から右へ進む。依頼 1 つが 1 つの点になる。

- **線：** いつもゆるくうねっている。作業中は、最後の点から先端までだけが揺れる。終わると、揺れがおさまって止まる。
- **線の上の小さな印：** コマンドを動かした、ファイルを変えた印。失敗は赤。
- **答え：** 今見ている点のものだけを開き、縦に送って読む。届いている間は下端を追いかけ、終わったら先頭に戻る（途中で自分で送っていたら動かさない）。
- **過去の点：** 依頼と結果の 2 行に縮む。
- **Muse からの声かけ、スマホで頼んだこと：** 新しい点として出る。前の答えを読んでいる途中なら、見ている所は動かさない。
- **承認：** 線がコマンドを囲む枠になる。答えるまで進まない。いまはデモだけ（SDK のソケットには承認が届かないので、スマホの Muse アプリで答える）。

| キー | 動き |
|---|---|
| 文字、Backspace | 下の欄に打つ |
| Ctrl+Space、Ctrl+J | 英数と日本語を切り替える（欄の左の `A` / `あ` に触れても同じ） |
| Enter | 送る。欄が空なら、答えを画面いっぱいに広げる・戻す |
| Shift+Tab / Tab | 前の点へ / 次の点へ。端では何もしない |
| Space | 欄が空のとき、答えの続きへ。最後まで行ったら先頭に戻る（答えが届いている途中は、下端で待つ） |
| `` ` `` | 欄が空のとき、広げていれば戻る、作業中なら待つのをやめる。アプリは終わらせない |
| Y / S / N | 承認：許可 / このセッションでは聞かない / 拒否 |
| Esc | 広げていれば戻る → 作業中なら待つのをやめる → 欄の文字を消す → 終わる |
| 左上の ×（タッチ） | 広げていれば戻る、そうでなければアプリを終わる（作業中でも） |
| Ctrl＋N | デモの続き（`--demo` のときだけ） |
| Ctrl＋矢印 | 線の揺れを変える（↑ ↓ 幅、← → 速さ）。値は右下に出る |

**待つのをやめても、Muse の作業は止まらない。** SDK のソケットに、止める命令がないため。続きはスマホの Muse アプリで見られる。

SKJÁR の物理キーでは、矢印と Esc は別のレイヤー（左のスペースを押しながら）にあるので、使わなくても済む割り当てにした。矢印も効く（← → 前後の点。欄に文字があるときはカーソル。↑ ↓ 答えを上下に送る）。線の帯に触れると、いちばん近い点へ移る。

### 日本語入力

変換は [Write](../write/) と同じもの（実機では Anthy。なければ SKK の辞書、それもなければかなだけ）で、初めて切り替えたときに読み込む。確定していない字も欄の中に青く出し、候補は欄のすぐ上に並べる。使えるキーは右下に出る。

| いつ | キー |
|---|---|
| かなを打っているとき | Space 変換、Enter 確定、Ctrl+K カタカナで確定、Esc 取り消し |
| 候補を選んでいるとき | Space 次の候補、1〜9 か候補に触れる：選ぶ、Tab / Shift+Tab 次の文節 / 前の文節、「縮める」「伸ばす」に触れる（か Shift+← →）：区切りを変える、Enter 確定、`` ` `` か Backspace：かなに戻る |

Enter で確定しても、まだ送らない。もう一度 Enter で送る。

### 見出しの作り方

過去の点の 1 行目は、自分が送った依頼。2 行目は、AI に作らせず、記録から決まったルールで作る（[src/road.c](src/road.c) の `road_heading`）。上から順に、当てはまるものを使う。

| 状況 | 例 |
|---|---|
| 失敗した、止めた | `失敗`、`中断` |
| ファイルを変えた | `tune_view.c  +8 -2`、`2 ファイル  +3 -1` |
| コマンドを動かした | `build_windows.py --test  OK` |
| 話だけ | 最後のひとまとまりの、最初の文（前置き、Markdown の記号、コードは飛ばす） |

## 実機の準備

1. Muse に使わせるアカウントを作る。**SDK の初期設定では、Muse が確認なしにコマンドを動かし、ファイルを読み書きできる**ので、sudo を使えない専用のものにする：

   ```sh
   sudo adduser --disabled-password --gecos "" muse
   ```

2. SDK を入れる。トークンは聞かれたときに打つ（コマンドの行に書くと、履歴に残る）。`Your Muse can run commands ... as 'muse'` と出るのを確かめる：

   ```sh
   curl -fsSL https://raw.githubusercontent.com/meta/muse-gadget-sdk/main/linux/install.sh -o install.sh
   less install.sh
   bash install.sh --run-as muse
   ```

3. スマホの Muse アプリで **Settings > Devices > Developer mode** の **Allow community devices** を入れ、**Add Device** から `MuseGadget…` を選ぶ（10 分以内）。
4. サービスのソケットは `muse` グループだけが使える。コンソールに入るユーザーを足して、入り直す：

   ```sh
   sudo usermod -aG muse $USER
   ```

5. アプリより先に、SDK だけで話せるか確かめる：

   ```sh
   musegadget chat
   ```

6. software/ をビルドして入れ（[software/README.md](../../README.md)）、Apps タブの Muse か、コンソールで `skjar-muse`（SSH からでは画面とキーを使えない）。橋渡しは `/usr/local/lib/skjar/muse_bridge.py` に入り、SDK の Python（`/opt/musegadget/venv`）で動く。

別の場所の橋渡しを使うときは `--bridge <command>` か、環境変数 `SKJAR_MUSE_BRIDGE`。

## 橋渡し

[bridge/muse_bridge.py](bridge/muse_bridge.py)。SDK が用意しているローカルのソケット（`/run/musegadget/musegadget.sock`）で話し、鍵やトークンは読まない。依頼と答えの対応づけは SDK の `MuseTurn` に任せる。つながりが切れたら自分でつなぎ直すが、依頼を自動で送り直すことはしない（二重に頼まないため）。

標準入出力の 1 行が 1 つの出来事。項目はタブで区切り、文の中の改行・タブ・`\` は `\n`・`\t`・`\\` と書く。

| 向き | 行 | 意味 |
|---|---|---|
| アプリへ | `online` / `offline 理由` | 会話につながった / 切れた |
| | `incoming 依頼` | このアプリから頼んでいない会話が始まった（依頼は空のことがある） |
| | `status 文` | いま何をしているか |
| | `text 文` | 答えの続き |
| | `block` / `clear` | 次の文は別のひとまとまり / 答えを消して、送り直す |
| | `end done` / `end failed 理由` | 終わった |
| 橋渡しへ | `send 文` | 依頼 |
| | `stop` | 待つのをやめる |

## ソース

| ソース | 内容 |
|---|---|
| [src/muse_main.c](src/muse_main.c) | 起動、描画先、オプション |
| [src/muse_view.c](src/muse_view.c) | 画面とキー |
| [src/muse_ime.c](src/muse_ime.c) | 日本語入力（変換は [../write/src/](../write/src/)。テストは [tests/muse_ime_test.c](tests/muse_ime_test.c)） |
| [src/stroke.c](src/stroke.c) | 線、点、印を描く。揺れている間は、その区間だけを描き直す |
| [src/road.c](src/road.c) | 会話の点と見出し（LVGL を使わない。テストは [tests/road_test.c](tests/road_test.c)） |
| [src/muse_link.c](src/muse_link.c) | 橋渡しとのやり取り |
| [src/muse_proc.c](src/muse_proc.c) | 橋渡しを子プロセスで動かす |
| [src/demo.c](src/demo.c) | 決まった会話を、届く間合いをまねて流す（`--demo`） |
| [muse.app](muse.app) | タッチ UI の Apps タブの登録 |
| [bridge/muse_bridge.py](bridge/muse_bridge.py) | 橋渡し（テストは [tests/bridge_test.py](tests/bridge_test.py)） |

## Windows で試す

`software` のフォルダで：

```bat
py tools\build_windows.py
```

```bat
build-windows\skjar-muse.exe --zoom 75
```

つなぐ先を決めていなければ、デモになる（Ctrl＋N で進む）。にせのサービスにつないで試す方法は [tests/fake_muse.py](tests/fake_muse.py) の先頭。

`--sway <px>` と `--speed <n>` で線の揺れの幅（0〜32、初めは 16）と速さ（0〜6、初めは 1.2）を変えられる。確認用の `--snapshot`、`--keys`、`--after` は [src/muse_main.c](src/muse_main.c) の先頭。

## まだないもの

- 声：SDK のソケットは文字と画像だけで、録音を送るには、ペアリングの情報を読める権限（root）で動く別のプログラムが要る
- 前の会話の読み込み（開いてからの分だけが出る）
- Markdown の整形（コードの囲みなどの記号が、そのまま出る）
- キーの LED
- 作業中に次の依頼を送ること
