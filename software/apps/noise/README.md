# skjar-noise（騒音計）

内蔵のマイク（ICS-43434）で、まわりの音の大きさを dB で測る。タッチ UI（`skjar-ui`）とは別の実行ファイルで、タッチ UI と一緒にビルドされ、`cmake --install` で一緒に入る。タッチ UI の Apps タブ（「Sound level」）か、コンソールから起動する：

```sh
skjar-noise
```

- **左：** 今のレベル（大きな数字。70 dB から黄、85 dB から赤）、重み（dBA / dBC / dBZ）と時間の重み（FAST / SLOW）、20〜120 dB のバー（ピークの印は 1.5 秒止まってから下がる）、切り替えのボタン。
- **右：** 直近 2 分のグラフ（0.5 秒ごとの Leq。赤い線が 85 dB）、MAX・MIN・LEQ（最後にリセットしてから）・測った時間、今のレベルの目安（「会話」「掃除機」など）。
- キー（ボタンでも同じ）：
  - **W**：周波数の重み A → C → Z（変えると MAX・MIN・LEQ とグラフを消す）
  - **T**：時間の重み Fast（τ = 125 ms）⇄ Slow（τ = 1 s）
  - **R** か **Space**：MAX・MIN・LEQ・時間を消す
  - **Esc** か、左上の ×：終わる
- 画面いっぱいに出る。タッチ UI が出ている間は（コンソールから）起動しない（skjar-type と同じ）。

## 測り方

- 音は 48 kHz・16 ビット・モノラルで読む（[src/mic.c](src/mic.c)。実機は `arecord` で既定の録音デバイス、Windows は `waveIn`）。既定の録音デバイスは `/etc/asound.conf`（[software/os/asound.conf](../../os/asound.conf)）がマイクの左のスロットにする。
- 周波数の重みは IEC 61672 の A・C・Z（[src/level.c](src/level.c)）。A と C は IIR で、48 kHz で 20 Hz〜16 kHz の式との差が 0.03 dB 以内（高域は、双一次変換だと 16 kHz で 3 dB ずれるので、数値で合わせた段にした）。Z は平らで、直流だけ 10 Hz の高域通過で落とす。
- **dB SPL ＝ dBFS ＋ 120。** ICS-43434 の感度は −26 dBFS（94 dB SPL、1 kHz）。dBFS は「最大の振幅の正弦波が 0 dBFS」。感度のばらつきは ±1 dB（データシート）なので、較正しなければ ±1 dB くらいの目安。較正器（94 dB、1 kHz）があれば、当てて 94.0 と出るように `--offset` を合わせる。
- 下のほうは、マイク自身の雑音（S/N 65 dBA → 約 29 dBA）で止まる。30 dBA を切る静かな部屋は測れない。
- PC のマイクは感度がわからないので、PC で出る値は目安にもならない（動きを見るだけ）。

## オプション

- `--rotate`、`--fb`、`--touch`、`--vt`、`--zoom` はタッチ UI と同じ（[software/ui/README.md](../../ui/README.md) の「起動のオプション」）。
- `--device <alsa>`：`arecord` の `-D`（初期値は既定の録音デバイス）。
- `--offset <dB>`：dBFS に足す値（初期値 120）。
- `--weight A|C|Z`、`--slow`：始めの重み（初期値 A、Fast）。
- `--simulate`：マイクの代わりに、作った音（静かな部屋 → 話し声 → 大きな音 → 換気扇、の 20 秒のくり返し）を測る。
- `--snapshot <bmp>`：確認用。`--simulate` の音を 128 秒ぶん測った画面を BMP に書いて終わる。

## ビルド

LVGL をアプリごとにコンパイルしないよう、タッチ UI と 1 本のビルドで作る（[software/README.md](../../README.md) の「ビルド」）。

```bat
cd ..\..
py tools\build_windows.py --test
```

`software/build-windows/` に `skjar-noise.exe` と、中身のテスト（`level-test.exe`）ができる。テストは、A・C の重みが IEC 61672 の式と合うか（31.5 Hz〜16 kHz）、1 kHz の 94 dB が 94.0 と出るか、Fast と Slow の下がり方（0.5 秒で 17.4 dB と 2.2 dB）、MAX・MIN・LEQ を見る。

Windows で試す（既定の録音デバイスで測る。マイクがなければ `--simulate`）：

```bat
..\..\build-windows\skjar-noise.exe --zoom 75
```

## ファイル

| ファイル | 内容 |
|---|---|
| [src/noise_main.c](src/noise_main.c) | 起動、描画先、音を読んで測る、作った音（`--simulate`）、`--snapshot` |
| [src/noise_view.c](src/noise_view.c) | 画面（7 セグメント風の数字、バー、グラフ、数値、ボタンとキー） |
| [src/level.c](src/level.c) | 測る中身（重みのフィルタ、Fast / Slow、MAX・MIN・LEQ。LVGL を使わない） |
| [src/mic.c](src/mic.c) | マイクから読む（チューナーの skjar-tune と同じもの。共有するなら software/common/ へ移す） |
| [tests/level_test.c](tests/level_test.c) | 測る中身のテスト |
| [CMakeLists.txt](CMakeLists.txt) | ビルドの設定（software/CMakeLists.txt から取り込まれる） |

## 実機で確かめること

- 較正器か、較正した騒音計と並べて、値が合うか（ずれは `--offset` で直す）
- `asound.conf` の plug が S32 を S16 にするとき、上の 16 ビットを取るか（下を取ると、値が 96 dB ずれる）
- 静かな部屋で、MIN が 30 dBA 前後で止まるか（マイクの雑音）
- スピーカーで音を出している間も測れるか（dsnoop と dmix）
