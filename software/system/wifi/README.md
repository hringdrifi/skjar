# skjar-wifi（Wi-Fi の接続先）

見えている Wi-Fi の一覧から選んでつなぐ、パスワードを打つ、保存した接続を消すアプリ。NetworkManager（`nmcli`）を使う。タッチ UI（`skjar-ui`）とは別の実行ファイルで、タッチ UI と一緒にビルドされ、`cmake --install` で一緒に入る。

- **タッチ UI の System タブの「Wi-Fi」から起動する。** Apps タブには出さない（登録ファイル `.app` はなく、UI が `skjar-wifi` を自分の隣か PATH から探す。見つからなければボタンを薄くする）。起動のしかたは Apps タブのアプリと同じで、UI を手放して動かし、終わると UI が **System タブで** 出直す（[software/ui/README.md](../../ui/README.md) の「Apps タブ」）。
- **root で動かす**（NetworkManager の設定を変えるため）。UI から起動したときは、UI と同じ root のまま動く（`--app-user` のユーザーに切り替えない）。コンソールからは：

```sh
sudo skjar-wifi
```

- 動いている間は物理キーを CM0 が受け取る（サイバーデッキモード）ので、パスワードは物理キーで打てる。タッチ UI が出ている間は起動しない（skjar-type と同じ）。
- 画面いっぱいに出る。左にいまの接続（SSID、IP アドレス、デバイス）と状態の 1 行とボタン、右に見えている Wi-Fi の一覧（つながっているもの、電波の強い順。同じ SSID のアクセスポイントは 1 行にまとめる。名前のない（隠した）Wi-Fi は出さない）。一覧の行には、保存しているか（Saved）、暗号（WPA2 など。なければ Open）、電波の強さが出る。20 秒ごとに一覧を読み直す（探し直しはしない）。
- キー（ボタンや行をタッチしても同じ）：

| キー | 動き |
|---|---|
| **↑ ↓**（**← →** も） | Wi-Fi を選ぶ |
| **Enter** か **C** | つなぐ。保存した接続があればそれで、パスワードのない Wi-Fi はそのまま、パスワードが要って保存していなければパスワードの箱を出す |
| **P** | パスワードを打ってつなぐ（保存したパスワードを替えるときも） |
| **Backspace** か **F** を 2 回 | 保存した接続を消す（1 回目で確かめる文が出て、3 秒以内にもう一度押すと消す。つながっていれば切れる） |
| **R** | 探し直す（数秒かかる） |
| **Esc** | 終わる |

- **パスワードの箱：** 文字を打つ、**Backspace** で 1 文字消す、**Tab** で見せる・隠す、**Enter** でつなぐ（8〜63 文字か、16 進の 64 文字でなければつながない）、**Esc** でやめる。打てるのは US 配列の英数字と記号（`keys_source.c`）。
- **保存：** NetworkManager の接続として保存される（`/etc/NetworkManager/system-connections/`）。新しい Wi-Fi につなげなかったとき（パスワードの間違いなど）は、`nmcli` が作った接続を消す（間違えたパスワードを残さない）。保存した接続のパスワードを P で替えて、つなげなかったときは、替えたパスワードのまま残る（もう一度 P で打ち直す）。
- **仕組み：** `nmcli` を子プロセスで動かし（シェルを通さない。出力は英語にする `LC_ALL=C.UTF-8`）、`-t` の出力を読む。手順は [src/wifi.c](src/wifi.c) の先頭。保存した接続の名前が SSID と違っても（cloud-init が作った `netplan-wlan0-…` など）、接続ごとに SSID を読んで一覧に結びつける。パスワードは `nmcli` の引数で渡すので、`nmcli` が動いている数秒の間は `ps` から見える（1 人で使う端末なので許す）。
- **SSH でつないでいるとき：** 接続先を替えたり、つながっている接続を消したりすると、SSH は切れる。
- **見た目：** タッチ UI の System タブの Look に合わせる（起動したときの `ui.conf` の `look` を読む。書き換えはしない）。Plain はこれまでの色のまま、Glass は背景の絵（オーロラ。UI の `--background` の PNG は使わない）と半透明の行とボタン、Steam・Sport・Cyber・Term は UI と同じスキンと背景（Term はドットの字）。選んでいる行は縁の色で見せる。電波の強さや状態の 1 行の赤・黄・緑は、どの見た目でも同じ。共有のコードは [software/common/src/](../../common/src/) の `skin.c`・`fonts.c`・`background.c`。
- SSID の日本語などは、画面のフォント（Montserrat、Term ではドットの字）にない文字が出ない。
- オプション：`--rotate`、`--fb`、`--touch`、`--vt`、`--zoom` はタッチ UI と同じ（[software/ui/README.md](../../ui/README.md) の「起動のオプション」）。確認用に：
  - `--demo`：`nmcli` の代わりに、中のにせものの `nmcli` を使う（Wi-Fi のない PC で試す。Windows ではいつも）
  - `--look <name>`：`ui.conf` の代わりに、この見た目にする（`plain` `glass` `steam` `sport` `cyber` `term`）
  - `--press <keys>`：一覧を読んだあと、そのキーを順に押す（`>` は ↓、`<` は ↑、`|` は Enter、`~` は Tab、`^` は Esc、ほかは文字）
  - `--snapshot <bmp>`：一覧を読み、`--press` のキーを押して、`nmcli` が終わるのを待ってから、画面を BMP に書いて終わる
- **Windows で試す：** にせものの Wi-Fi が 5 つ出る。パスワードは `aterm-1a2b3c-g` が `password`、`Neighbor` が `secret-pass`（保存した `SKJAR-Home` は `skjar1234`、`Office:5G` は `office-pass`）。ほかのパスワードでは、つながらない。

```bat
..\..\build-windows\skjar-wifi.exe --zoom 75
```

## ビルド

LVGL をアプリごとにコンパイルしないよう、タッチ UI と 1 本のビルドで作る（[software/README.md](../../README.md) の「ビルド」）。`software/CMakeLists.txt` は `system/<名前>/` の `CMakeLists.txt` も取り込む。Windows は [tools/build_windows.py](../../tools/build_windows.py) の `APP_LIST`（`"root": SYSTEM`）。

```bat
cd ..\..
py tools\build_windows.py --test
```

`software/build-windows/` に `skjar-wifi.exe` と、テスト（`wifi-test.exe`）ができる。テストは `nmcli` の出力を読む部分（エスケープ、一覧のまとめと並び、デバイス、保存した接続、IP アドレス、パスワードの長さ、エラーの 1 行）と、にせものの `nmcli` を通した手順（読み直す、保存した接続につなぐ、新しい Wi-Fi に間違えたパスワード → 作られた接続が消える、正しいパスワード、パスワードなし、保存したパスワードを替える、消す）を見る。

## ファイル

| ファイル | 内容 |
|---|---|
| [src/wifi_main.c](src/wifi_main.c) | 起動、描画先、メインループ、`--press`、`--snapshot` |
| [src/wifi_view.c](src/wifi_view.c) | 画面（いまの接続、ボタン、一覧、パスワードの箱）と操作 |
| [src/wifi.c](src/wifi.c) | `nmcli` を動かす手順（待たない）と、にせものの `nmcli`（`--demo`） |
| [src/nmparse.c](src/nmparse.c) | `nmcli` の出力を読む |
| [tests/wifi_test.c](tests/wifi_test.c) | テスト |
| [CMakeLists.txt](CMakeLists.txt) | ビルドの設定（software/CMakeLists.txt から取り込まれる） |

## 実機で確かめること

- System タブの Wi-Fi から起動して、一覧が出るか。終わって UI が System タブで出直すか
- 本物の `nmcli` の出力が、テストの形と合っているか（`-t` のエスケープ、つながっていないときの `CONNECTION` が `--` か空か、`-g 802-11-wireless.ssid` の値）
- 新しい Wi-Fi に間違えたパスワードを打ったとき、`nmcli device wifi connect` が作った接続が残らないか（`nmcli connection show`）。正しいパスワードでつながって保存されるか
- 保存した接続（cloud-init が作ったもの）が Saved と出て、Enter でつながるか
- R の探し直しが断られたとき（直前に探したばかり）も一覧が出るか
- PC につないでいないとき：「PC につないで」のお知らせが System タブを覆うので、いまは UI からは開けない（コンソールから `sudo skjar-wifi`）
