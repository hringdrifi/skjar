# os

Raspberry Pi OS Lite をベースにした OS の設定。カーネルとドライバは標準のまま、オーバーレイと `config.txt` の設定だけで、大体の機能が動くようにする（例外は音のドライバ 2 つだけ）。置く予定のもの：

- [config.txt](config.txt)（ディスプレイ、キー入力、RTC、音声、UART、シャットダウンの通知。基板の CM0 で、起動・表示・キー入力・再生・UART を確かめた（2026-12-26）。RTC と録音は未確認）
- 試作機（Pi 4B / Pi Zero 2 W ＋ Pico）のセットアップ：[devboard.md](devboard.md)。config.txt は [config-devboard.txt](config-devboard.txt) を OS の config.txt に足す
- 専用のオーバーレイ（[overlays/](overlays/)。音声とキー入力の下書きあり）
- サウンドカードのマシンドライバ（[drivers/skjar-sound/](drivers/skjar-sound/)。DKMS で入れる。DAC3100 とマイクを 1 本の I²S にまとめて、再生と録音をする）と、ALSA の既定のデバイスの設定（[asound.conf](asound.conf)。`/etc/asound.conf` に置く）
  - 最初の 1 回だけのミキサーの設定（[bin/skjar-mixer-init](bin/skjar-mixer-init)、[systemd/skjar-mixer.service](systemd/skjar-mixer.service)、[udev/91-skjar-mixer.rules](udev/91-skjar-mixer.rules)）。DAC は経路が閉じ、音量が最小の状態で始まるので、そのままでは音が出ない。サウンドカードが見つかったときに設定して保存し、そのあとで変えた音量は残す
- DAC のチップのドライバ（[drivers/tlv320aic31xx/](drivers/tlv320aic31xx/)。本家のものだが、標準のカーネルではビルドされていないので、これも DKMS で入れる）
- ハードウェアのウォッチドッグ（[systemd/skjar-watchdog.conf](systemd/skjar-watchdog.conf)。config.txt の `dtparam=watchdog=on` と組み。CM0 が固まったら自分で再起動する）
- systemd のユニット（[systemd/skjar-ui@.service](systemd/skjar-ui@.service)：UI の起動。落ちたら 1 秒後に起動し直し、固まったらウォッチドッグ（`WatchdogSec=5`）で起動し直す。60 秒に 5 回落ちたら諦めてコンソールを残す。RP2040 との UART も UI が持つ。入れ方はファイルの先頭）と、コンソールから UI に戻るコマンド（[bin/skjar](bin/skjar)）
  - UI（キーボードモード）と tty1 のコンソール（サイバーデッキモード）を行き来する。UI の System タブの Open console で UI が終わり、systemd が `getty@tty1` を立ち上げる。コンソールで `skjar` と打つと `skjar-ui@manual` が立ち上がり、tty1 を UI に戻す
  - 電源を入れたときは `skjar-ui@boot`：PC がつながっていなければ、UI を出さずにコンソールへ
  - `getty@tty1` は自動では始めない（[systemd/system-preset/50-skjar.preset](systemd/system-preset/50-skjar.preset)）。両方が自動で始まると取り合いになり、UI が出ない（2026-12-25、CM0）
  - コンソールの間（サイバーデッキモード）は、Port B を DRP にして USB 機器もつなげるようにする（[systemd/skjar-drp.service](systemd/skjar-drp.service) と [systemd/getty@tty1.service.d/skjar-drp.conf](systemd/getty@tty1.service.d/skjar-drp.conf)。`getty@tty1` に連動する。プログラムは [../system/drp/](../system/drp/)）
  - ニュースの見出しを 15 分ごとに取ってくるタイマー（[systemd/skjar-news.timer](systemd/skjar-news.timer)、[systemd/skjar-news.service](systemd/skjar-news.service)）。UI の Widget strip の News が読む `news.txt` を書く。ジャンルはウィジェットで選び、選んだら [systemd/skjar-news.path](systemd/skjar-news.path) がすぐに取り直す。入れ方は service の先頭
  - 天気を 30 分ごとに取ってくるタイマー（[systemd/skjar-weather.timer](systemd/skjar-weather.timer)、[systemd/skjar-weather.service](systemd/skjar-weather.service)）。Weather が読む `weather.txt` を書く。場所はウィジェットで選び、選んだら [systemd/skjar-weather.path](systemd/skjar-weather.path) がすぐに取り直す。入れ方は service の先頭
- ルートを読み取り専用にする設定（Overlay File System）と、書き込みが要るデータのパーティション（ケーブルをいきなり抜かれても壊れないようにするため。[design-decisions.md](../../docs/design-decisions.md) の 1.5）
- 起動画面（スプラッシュ）の画像：[splash/](splash/)。元の絵（[splash/source.png](splash/source.png)。パネルと同じ 1920 × 480 の、ロゴ込みの背景）から、背景と、進み具合の棒グラフの画像を [splash/make_splash.py](splash/make_splash.py) で作る（out/ に書く）。Plymouth のテーマ（[splash/plymouth/](splash/plymouth/)。縦長のパネル用に回した画像と、棒グラフを伸ばすスクリプト）も同じスクリプトが out/theme/skjar/ に作る。テーマ一式だけは Git に入れてあるので、**元の絵・スクリプト・plymouth/ を変えたら、スクリプトを実行し直してテーマも一緒にコミットする**（out/ のほかは Git に入れない）。試作機での試し方は [devboard.md](devboard.md) の 7。4B とパネルで表示を確かめた（2026-12-02）
- CM0 用のイメージを作るスクリプト（[image/](image/)。公式の Raspberry Pi OS Lite に、上のものと UI とアプリ、自分のユーザーや Wi-Fi を入れて、microSD に書けるファイルにする。ルートはまだ書き込みできるまま）
