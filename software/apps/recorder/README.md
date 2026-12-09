# skjar-recorder（録音）

マイク（ICS-43434）で録音して `.wav` に保存し、一覧から鳴らす・消すアプリ。タッチ UI（`skjar-ui`）とは別の実行ファイルで、タッチ UI と一緒にビルドされ、`cmake --install` で一緒に入る。タッチ UI の Apps タブ（「Recorder」）からも起動できる。

- **コンソール（サイバーデッキモード）から起動する。** タッチ UI からは Apps タブか、System タブの「Open console」でコンソールに出て、ログインして打つ：

```sh
skjar-recorder
```

- 画面いっぱいに出る。左に今の時間・状態・波形・音の大きさのメーター・ボタン、右に録音の一覧（新しい順）。**Esc** か、左上の × のボタン（タッチ）で終わる。録音中に終わると、そこまでを保存してから終わる。タッチ UI が出ている間は起動しない（skjar-type と同じ）。
- キー（ボタンをタッチしても同じ）：

| キー | 動き |
|---|---|
| **Space** か **R** | 録音を始める・止める（止めると保存して、その録音を選ぶ） |
| **Enter** か **P** | 選んだ録音を鳴らす・止める |
| **↑ ↓**（**← →** も） | 録音を選ぶ（一覧の行をタッチしても選べる） |
| **Backspace** か **D** を 2 回 | 選んだ録音を消す（1 回目で確かめる文が出て、3 秒以内にもう一度押すと消す。ごみ箱には入らない） |
| **G** | マイクのゲイン（0 → +12 → +24 → +36 dB → 0）。録音中でもすぐ効く |
| **Esc** | 終わる |

- **保存：** ホームの `Recordings`（`~/Recordings`。なければ作る。`--dir <path>` で変えられる）に、録音を始めた時刻の名前 `rec-YYYYMMDD-HHMMSS.wav` で置く（同じ秒にもう 1 つあれば `-2` を付ける）。形式は 48 kHz・16 ビット・モノラルの PCM（1 分で約 5.5 MB）。録音中も 1 秒ごとにファイルの頭を書き直すので、電池が切れても、それまでの分は開ける。一覧にはフォルダの `.wav` が全部出る（ほかで作ったものも鳴らせる。題はファイルの名前）。
- **ゲイン：** ICS-43434 の感度は −26 dBFS（94 dB SPL）なので、そのままだと話し声は −60 dBFS 前後と小さい（[skjar-sound の README](../../os/drivers/skjar-sound/README.md)）。初めは +24 dB。あふれる分は切る（メーターが赤くなったら下げる）。ゲインは `ui.conf` と同じフォルダの `recorder.conf` に覚える（`gain=24`。`--config <path>` で別のファイルにできる）。ゲインの前に、マイクの出力に乗る直流を取る（1 次の高域通過、約 8 Hz）。
- **波形：** 録音中は 50 ms ごとの振れ幅の最大を 1 本の棒にして右から流す（最後の約 9 秒）。録音していないときは、選んだ録音の全体の概略（区間ごとに 20 ms だけ読むので、長い録音でもすぐ出る）。再生中は、再生した所まで明るくする。高さは −60〜0 dBFS。
- **録る・鳴らす仕組み：** 録音は `arecord`（48 kHz・16 ビット・モノラル。既定の録音デバイスは [/etc/asound.conf](../../os/asound.conf) の dsnoop ＋ plug。`--device <alsa>` で `arecord -D` を変えられる）を子のプロセスで動かし、パイプで読む。マイクを開くのは録音している間だけ。鳴らすのは common の `platform_audio_play`（`aplay`）。再生の位置は、鳴らし始めてからの時間と録音の長さから見積もる。
- キーは skjar-type と同じく Linux のキーボード（evdev）から読み、動いている間は独り占めする。`video`・`input`・`audio` のグループが要る。
- オプション：`--rotate`、`--fb`、`--touch`、`--vt`、`--zoom` はタッチ UI と同じ（[software/ui/README.md](../../ui/README.md) の「起動のオプション」）。確認用に：
  - `--tone <hz>`：マイクの代わりに、その高さの音（倍音つき）を録る（マイクのない PC で試す）
  - `--auto <秒>`：起動してすぐ録音し、その秒数で止めて保存し、終わる
  - `--snapshot <bmp>`：画面を BMP に書いて終わる（`--auto` と一緒なら、止める直前の録音中の画面）
- **Windows で試す：** 録音は既定の録音デバイス（waveIn）、再生は PlaySound。保存先は `%USERPROFILE%\Recordings`。

```bat
..\..\build-windows\skjar-recorder.exe --zoom 75
```

## ビルド

LVGL をアプリごとにコンパイルしないよう、タッチ UI と 1 本のビルドで作る（[software/README.md](../../README.md) の「ビルド」）。

```bat
cd ..\..
py tools\build_windows.py --test
```

`software/build-windows/` に `skjar-recorder.exe` と、中身のテスト（`recorder-test.exe`）ができる。テストは `.wav` の書き読み（途中で落ちたファイルの長さも）、波形の概略、録音の名前と一覧の順、題と時間の書き方、消すこと、ゲインと直流取り、あふれる分を切ることを見る。

## ファイル

| ファイル | 内容 |
|---|---|
| [src/recorder_main.c](src/recorder_main.c) | 起動、描画先、メインループ、`--auto`、`--snapshot` |
| [src/recorder_view.c](src/recorder_view.c) | 画面（時間、波形、メーター、ボタン、一覧）と操作（録る、鳴らす、消す、ゲイン） |
| [src/mic.c](src/mic.c) | マイクを読む（Linux は arecord、Windows は waveIn。確認用の作る音） |
| [src/wav.c](src/wav.c) | `.wav` を書く・長さと波形の概略を読む |
| [src/clips.c](src/clips.c) | 置き場所、一覧、名前、題、時間の書き方 |
| [src/level.c](src/level.c) | 直流取り、ゲイン、振れ幅の最大 |
| [tests/recorder_test.c](tests/recorder_test.c) | 中身のテスト |
| [recorder.app](recorder.app) | タッチ UI の Apps タブの登録 |
| [CMakeLists.txt](CMakeLists.txt) | ビルドの設定（software/CMakeLists.txt から取り込まれる） |

## 実機で確かめること

- 録音できるか（マイクのドライバ [skjar-sound](../../os/drivers/skjar-sound/) の「実機で確かめること」が先）。話し声の大きさに、初めのゲイン（+24 dB）が合っているか
- 録音中に描き直しが重くて、`arecord` のパイプがあふれないか（あふれると `arecord` が overrun を出し、音が飛ぶ）
- 鳴らしている途中で録音を始めたとき・その逆で、音が途切れないか（dmix / dsnoop）
