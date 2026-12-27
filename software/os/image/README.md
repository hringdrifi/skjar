# image

SKJÁR の基板（CM0）で動かす OS のイメージを作るスクリプト。公式の Raspberry Pi OS Lite（64-bit、trixie）に、[software/](../../) の UI とアプリ、[os/](../) の設定、自分のユーザーや Wi-Fi を入れて、microSD に書ける 1 つのファイルにする。

自分で使うためのもの。**できたイメージは人に配らない**：ログインのパスワードのハッシュ、Wi-Fi のパスワード、SSH の公開鍵が入る。配るときには GPL のソースの提供も要る（[docs/open-items.md](../../../docs/open-items.md)）。

## 作り方

要るもの：Docker（Windows なら Docker Desktop。起動しておく）、Python 3.11 以降、空き約 20 GB。

1. 設定を書く。[image.conf.example](image.conf.example) を `image.conf` に写して、ユーザー名、Wi-Fi の SSID などを書き換える（`image.conf` は Git に入らない）。

   ```powershell
   Copy-Item software/os/image/image.conf.example software/os/image/image.conf
   ```

2. 作る。最初にログインと Wi-Fi のパスワードを聞く（画面にもファイルにも残らない）。

   ```powershell
   python software/os/image/build.py
   ```

3. できた `out/skjar-cm0-<日付>.img.zst` を、Raspberry Pi Imager の「カスタムイメージを使う」で microSD に書く。**Imager の OS のカスタマイズは使わない**（cloud-init を外してあるので効かない。設定は `image.conf` で入れる）。

最初の起動で、ルートのパーティションがカードいっぱいに広がり、SSH のホスト鍵が作られる。

UI やアプリ、設定を変えたら `--rebuild`（公式のイメージと apt のパッケージはそのまま）。パッケージも新しくするなら `--clean`。ユーザーや Wi-Fi だけ変えたときは、何も付けない（個人の設定だけ入れ直す）。

## 中の流れ

| 段 | スクリプト | すること |
|---|---|---|
| 1 | [compile.sh](compile.sh) | UI とアプリ、Doom を arm64 向けにクロスコンパイルして、テスト（ctest）を QEMU で動かす。オーバーレイを作る |
| 2 | [packages.sh](packages.sh) | 公式のイメージを 2 GB 広げ、apt のパッケージを入れ、cloud-init を外す（1 と同時に動く） |
| 3 | [install.sh](install.sh) | 1 の結果、config.txt、cmdline.txt、systemd のユニット、サウンドカードのドライバ（DKMS）とミキサーの初期設定、起動画面を入れ、initramfs を作る（パネルのドライバは、ビルド中は見えないので名前で指定する） |
| 4 | [personalize.sh](personalize.sh)、[personalize.py](personalize.py) | ユーザー、ホスト名、Wi-Fi、SSH、ロケールを書く |
| 5 | [check.sh](check.sh) | 中身を確かめる（オーバーレイ、ドライバ、ライブラリ、ユニットなど）。1 つでも違えば、イメージを出さない |

途中の結果は Docker のボリューム `skjar-image` に残る（消すなら `docker volume rm skjar-image`）。元にする公式のイメージの版と SHA-256 は [build.py](build.py) の先頭。

## 公式のイメージと違うところ

- **cloud-init がない。** 毎回の起動で約 5 秒かかるため。Wi-Fi は NetworkManager のキーファイルで置き、netplan を通さない（起動を約 17 秒延ばしていたため）。ただし、あとから `nmcli` や System タブの Wi-Fi で足した接続は、Raspberry Pi OS の NetworkManager が netplan に書く
- **UART（GPIO14 / 15）にログインのシェルを出さない。** RP2040 との通信に使う
- **ルートは書き込みできるまま。** 読み取り専用のルートとデータのパーティション（[design-decisions.md](../../../docs/design-decisions.md) の 1.5）は後の版で入れる。それまでは、いきなり電源を切るとファイルが壊れることがある
- コンソールの自動ログインはしない。コンソールで `skjar` と打つと、`sudo` がパスワードを聞くことがある

## 確かめたこと

2026-12-23、仮のユーザーで作ったイメージで：

- [check.sh](check.sh) の 59 項目
- イメージの中の sshd に、鍵とパスワードで入れて、`sudo` が通ること。Wi-Fi のキーファイルを NetworkManager（`nmcli --offline`）が読めること
- QEMU（Pi 3B のまね）で、ルートのパーティションが広がり、SSH のホスト鍵ができ、`skjar-ui@boot` が始まるところまで。そのあとは QEMU の上の SD カードのドライバが落ちて、起動の完了までは見られていない

2026-12-25、基板の CM0 で起動した。見つかった問題（起動画面の向き、音が出ない、UI の代わりにログイン画面が出る、Wi-Fi が切れたまま）は、作成手順を直した。

**直した手順で作り直したイメージを焼いて、最初の起動で問題がないかは、まだ記録がない。** 起動の速さもまだ測っていない。
