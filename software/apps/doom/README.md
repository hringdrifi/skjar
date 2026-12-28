# skjar-doom

SKJÁR のパネル（480 × 1920 を横長に使う）で Doom を動かす。コンソールから起動する全画面のアプリで、UI（`skjar-ui`）とは別のプログラム。

本体は [Crispy Doom](https://github.com/fabiangreffrath/crispy-doom) 7.2 で、リポジトリには入れず、ビルドのときに取得する。ここにあるのは、取得したソースに足すパッチと、ビルド・起動のスクリプトだけ。

**ライセンス：** このフォルダは [GPL-2.0-or-later](../../../LICENSES/GPL-2.0-or-later.txt)（Crispy Doom と同じ。パッチが足すコードは Crispy Doom の一部になるため）。`software/` のほかの部分（MIT）とは違う。ゲームのデータ（WAD）は含まない。

| ファイル | 内容 |
|---|---|
| [build.sh](build.sh) | Crispy Doom を取得し、パッチを当ててビルドする。`install` で入れる |
| [skjar-doom](skjar-doom) | 起動のスクリプト。設定を作り、画面と音の出し方を決めて本体を呼ぶ |
| [crispy_rotate.py](crispy_rotate.py) | パッチ：最後に画面へ写すところを 90° 回す（SDL2 の KMSDRM は画面を回せない） |
| [crispy_triple.py](crispy_triple.py) | パッチ：3 画面モード。視野 90° の絵を 3 回描いて横に並べる |

## ビルドと起動（Pi の上で）

```sh
sudo apt install -y build-essential automake autoconf libtool pkg-config python3 libsdl2-dev libsdl2-mixer-dev
sh software/apps/doom/build.sh
sudo sh software/apps/doom/build.sh install
```

`install` は、タッチ UI の Apps タブの登録（`/usr/local/share/skjar/apps/doom.app`）も置く。UI を起動し直すと、Apps タブに Doom が出る。

UI を閉じて（System タブ → Open console）、コンソールから：

```sh
sudo skjar-doom ~/doom1.wad
sudo skjar-doom --triple ~/doom1.wad
```

WAD を省くと Crispy Doom が探す。`sudo apt install freedoom` で入る Freedoom（自由に使える互換データ）は、そのまま見つかる。

`sudo` を付けているのは、試作機でそうして確かめたため（UI と同じく root で動かしている）。付けずに動くかは確かめていない。

## 画面

| 起動 | 絵 | 視野 |
|---|---|---|
| `skjar-doom` | 21:9。パネル上で幅 約 1120、左右は黒 | 約 121° |
| `skjar-doom --triple` | 4:3 を 3 枚（左・正面・右）。全幅 | 270°（90° × 3） |

- 1 枚の絵のまま全幅（4:1、約 143°）にもできるが（`doom-extra.conf` の `crispy_widescreen` を `1`）、端の絵が横に大きく伸びる。
- 3 画面モードは、当時の Doom の 3 画面モード（`-left` / `-right`。3 台の PC で映す）と同じ絵を、1 つのプログラムで描く。端は伸びないが、640 px ごとの継ぎ目で絵が折れる。武器は正面の画面にだけ出る。
- 高解像度（`crispy_hires`）は切ってある。入れると横幅の上限に当たって 3 画面にならず、CM0 には重い。

## キー

実機の基本のレイヤーだけで遊べる割り当て（矢印キーは Space を押している間のレイヤーにしかない）。

| 動き | キー |
|---|---|
| 前後 | W / S |
| 横移動 | A / D |
| 旋回 | J / L |
| 撃つ | K |
| 武器の前・次 | Q / E |
| 武器を選ぶ | 1 〜 7 |
| 開ける | Space |
| 走る | Shift |
| メニュー | Esc、上下は矢印キー |

動いている間は、画面に出ているコンソール（tty1）へのキー入力を止め、終わると戻す（[skjar-doom](skjar-doom)）。止めないと、SSH から起動したときに、打ったキーがコンソールのシェルにもたまる。

## 設定

`~/.config/skjar/` の下（`sudo` で動かしたときは `/root/.config/skjar/`）。なければ `skjar-doom` が作る。

| ファイル | 内容 |
|---|---|
| `doom.conf` | 当時の Doom からある項目（移動のキーなど） |
| `doom-extra.conf` | 後から足された項目（ワイド、武器の前・次のキーなど） |
| `doom-triple.conf` | `--triple` のときに `doom-extra.conf` の代わりに使う |

Crispy Doom の設定ファイルは 2 つに分かれていて、項目を違う方に書くと読まれずに消える。メニューから終了すると全項目が書き足されるので、どちらの項目かはそれで分かる。キーの値はスキャンコード。

セーブは `~/.local/share/skjar/doom/`。

## 確かめたこと・残っていること

- 2026-12-03、Pi 4B ＋ 8.8-DSI-TOUCH-A：絵の向き、21:9、全幅、3 画面モード、Q / E での武器の切り替え。
- 2026-12-29、基板の CM0：3 画面モードで起動すること、動いている間のキーがコンソールに届かないこと（SSH から起動）。OS のイメージに `libegl1` と `libgles2` が要る（ないと `EGL not initialized` で止まる）。
- 音は未確認（4B では出力先を指定していない）。`AUDIODEV=plughw:<番号>,0` で出力先を選べる。
- WASD などの移動の割り当ては、実機でも試作機でもまだ遊んで確かめていない。
- メニューの上下は矢印キーのまま。実機では文字キーで動かせるようにする必要がある。
- CM0（Zero 2 W）での重さは未確認。
