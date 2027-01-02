# Deck

タッチ UI の Deck タブ（Keys の右）を、Stream Deck のように使う。ボタンの中身と動作は、PC のソフトで決める。つなぐのは Port A の USB ケーブル 1 本で、Wi-Fi はなくてもよい。

| PC のソフト | 向いている使い方 |
|---|---|
| [OpenDeck](https://github.com/nekename/OpenDeck)（こちらを勧める） | ふだんの PC の操作。サイトを開く、コマンド、キー入力などが初めから入っていて、Stream Deck 用のプラグインも多くが使える |
| [Bitfocus Companion](https://bitfocus.io/companion) | 配信や会場の機材の操作 |

```
OpenDeck  ── 機器プラグイン ──┐
Companion ── Satellite API ───┴ ブリッジ（PC） ── USB の 2 本目の仮想シリアル ── RP2040 ── UART ── タッチ UI の Deck タブ
```

| 場所 | 内容 |
|---|---|
| [bridge/](bridge/) | PC のプログラム（Node.js）。OpenDeck にはプラグインとして入り、Companion には Satellite の Surface として見える。どちらも改造は要らない |
| [protocol.md](protocol.md) | ブリッジと Deck タブの間の決まり |
| [../ui/src/](../ui/src/) の `deck*.c`、`wifi_fetch.c` | Deck タブ（ファイルの分け方は `deck.h` の先頭） |
| [../../firmware/rp2040/src/deck.rs](../../firmware/rp2040/src/deck.rs) | USB と UART の間の中継 |

## 使い始める

RP2040 のファームとタッチ UI の両方を、Deck の入った版にする。片方だけ新しいと「Waiting for the deck bridge on the PC」のまま変わらない。

OpenDeck と Companion は、どちらか片方だけを使う（USB の口を取り合う）。

### OpenDeck

1. PC に OpenDeck と Node.js（22 以降）を入れる。
2. プラグインのファイルを作る。初回だけ、`software/deck/bridge` で `npm ci` をしておく。

```powershell
npm run pack-opendeck
```

3. OpenDeck の Plugins → Install from file で、できた `software/build-deck/skjar-deck.streamDeckPlugin` を選ぶ。

あとは OpenDeck が起動するたびに、ブリッジも自動で動く。左上の一覧に「SKJAR（id の先頭 4 文字）page 1」〜「page 4」が出るので、ページを選び、右の一覧から動作をボタンに置く。

- SKJÁR の `<` `>` で見るページが替わる。OpenDeck の画面で選んでいるページとは連動しない。
- OpenDeck にはページがないので、1 ページを 1 台の機器として登録している。プロファイルはページごとに持つ。
- 使っているアプリに合わせて、ボタンを入れ替えられる（OpenDeck の機能）。左上のプロファイルの一覧 → Edit... で、プロファイルを作り、窓の形のボタン（Application profiles）でアプリと組にする。ページごとに設定する。Default も決めておくと、ほかのアプリに移ったときに戻る。切り替わるまで 1 秒ほどと、画像を送る時間がかかる（2.14.4 のソースで確かめた。SKJÁR では試していない）。
- OpenDeck は押している間だけ縮んだ絵を出すが、SKJÁR には送らない（SKJÁR が自分で押した印を出す）。押している間にボタンの中身が変わったときは、その絵を送る。
- ログは OpenDeck の Settings → Open logs の `plugins` にある。
- SKJÁR をつないだままプラグインを入れ直すと、OpenDeck の画面が閉じなくなったことがある。そのときは F5 で読み込み直す。

`npm run pack-opendeck -- --help` でオプションが出る。`--pages <n>` でページの数（1〜10、初期値 4）、`--wifi` で画像を Wi-Fi でも送る。

### Companion

1. PC に Companion と Node.js（20 以降）を入れる。
2. Companion の設定（Settings の Satellite）で、ボタンの購読（subscriptions）の許可を入れる。入れないと画像の先読みと全ページの同期が使えず、いまのページだけが動く。
3. Companion の Grid を 12 列 × 2 段以上に広げる（初めは 8 列）。
4. ブリッジを動かす。初回だけ、`software/deck/bridge` で部品を入れる。

```powershell
npm ci
```

```powershell
npm start
```

SKJÁR は USB の番号で探し、抜き差しや Companion の再起動のあとは自動でつなぎ直す。Companion の Surfaces に「SKJAR」と id の先頭 4 文字の名前で出る。

Companion につなぐときのオプションは `npm start -- --help` で出る。主なもの：

| オプション | 内容 |
|---|---|
| `--companion <host[:port]>` | Companion の場所（初期値は `127.0.0.1:16622`） |
| `--wifi` | 画像を Wi-Fi でも送る |
| `--sync-pages <n>` | Sync で揃えるページの数（初期値 10） |

サインインしたときに自動で動かすには、タスク スケジューラで `node.exe` を起動するタスクを作り、引数を `src\main.js`、開始のフォルダを `bridge` にする。インストーラーはまだない。

## 画面

- ボタンは 24 個（12 列 × 2 段）で、Keys タブのキーと同じ位置と大きさ。
- 上の帯：左につながり方（USB か Wi-Fi）、中央に前のページ・次のページ、右に Sync（全ページの画像を揃える。残りの枚数もここに出る）。
- 叩き方は、System タブの Swipe to pad で変わる（Keys タブと同じ設定）。
  - Off：触れたときに「押した」、離したときに「離した」を送る。
  - Stay / Return：離したときに「押した」と「離した」を続けて送る。0.4 秒載せ続けると、そこで「押した」を送り、指を離すまで押したままにする。ボタンの上をなぞると、押さずに Pad タブへ移る。Return なら、パッドを 1.5 秒触らないと Deck に戻る。
- 長押しで何をするかは、PC のソフトの側で決める。
- 指が隣のボタンや上の帯から滑ってきても、押したことにしない。
- 画像がまだないボタンは、背景の色と字で出す。その間も押せる。
- PC かソフトとつながっていない間は、暗くなって押せない。切れている間に叩いた分が、あとから効くことはない。
- 押したままタブを替えるか、画面が消えると、ボタンを離したことにする。
- ほかのタブを開いている間もつないだままにして、画像を受け取っておく。
- 物理キーを打ったときに Keys に戻るかは、ほかのタブと同じ（System タブの Back on typing）。
- Vial で USER6 を割り当てたキーでも開ける。初めのキーマップには入れていない。

列と段は、CM0 の `~/.config/skjar/deck.conf`（UI は root で動くので、いまは `/root` の下）で変えられる。変えたら UI を起動し直す。

```
cols=12
rows=2
cache_mb=64
```

画像は `~/.cache/skjar/deck/` に、合わせて `cache_mb` まで置く。超えたら、長く使っていないものから消す。よく変わる画像はメモリにだけ置く。

## Wi-Fi

`--wifi` を付けると、画像だけを HTTP で取る。押下と状態は、いつも USB を通る。接続先と鍵は USB で渡し、SKJÁR と PC が同じネットワークにいないとき、つながらないときは、USB で送る。初めて使うときに、Windows のファイアウォールが許可を聞くことがある。

- その SKJÁR だけが取れるように、鍵とアドレスを確かめる。
- **画像は暗号化しない。** 同じネットワークの人に、ボタンの絵を見られる可能性がある。

## 限界

- OpenDeck の画像は 144 px の JPEG で届く。ブリッジで 150 px の PNG に直し、色を 8 刻みに均して 2〜4 KB にする。なだらかな色の変化には、薄い段が出ることがある。
- 画像 1 枚（約 4 KB）は、USB で約 0.6 秒かかる（UART の 115200 bps で決まる。模擬の線での実測）。同じ画像を 2 回目に出すときは、送らない。
- USB では、動く画像は 1 つのボタンにつき 1 秒に 1 回まで。
- OpenDeck 2.14.4 に合わせて作った。画面の言葉に日本語はない。
- Companion の Satellite に暗号化を必須にする設定には、対応していない。Companion 5.1（API 1.14）に合わせて作った。
- ページがいくつあるかは API ではわからないので、Sync は `--sync-pages` の数だけ先のページを見る。
- 2 台を同じ PC につなぐと、USB のシリアル番号が同じなので COM ポートの番号が入れ替わることがある。ブリッジは、つないだあとに本体ごとの id で見分ける。
- ブリッジを試したのは Windows だけ。

## 試し方

SKJÁR と Companion がなくても、にせの Companion と PC の窓のタッチ UI で動かせる。`software` で UI を作り、`software/deck/bridge` で 2 つを動かす。

```powershell
node tools/fake-companion.js --port 17000
```

```powershell
node src/main.js --companion 127.0.0.1:17000 --exec "node tools/uart-proxy.js -- ../../build-windows/skjar-ui.exe --no-poweroff"
```

`uart-proxy.js` は UART と同じ速さに絞る。`--loss 3` を付けると、行の 3 % を落とす。本物の OpenDeck と PC の窓で試すときは、`npm run pack-opendeck` に `--exec` でタッチ UI のコマンド（絶対パス）を渡す。テストは `npm test`（ブリッジ）と `python tools/build_windows.py --test`（UI。`software` で）。
