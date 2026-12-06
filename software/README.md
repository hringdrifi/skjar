# software

CM0（Linux）側のソフトウェア。ライセンスは [MIT](../LICENSES/MIT.txt)（[apps/doom/](apps/doom/) だけ [GPL-2.0-or-later](../LICENSES/GPL-2.0-or-later.txt)）。

| フォルダ | 内容 |
|---|---|
| [ui/](ui/) | 専用 UI（タッチ UI、`skjar-ui`） |
| [apps/](apps/) | コンソール（サイバーデッキモード）から起動するアプリ。1 つずつフォルダに分ける（下） |
| [common/](common/) | タッチ UI とアプリが共有するコード（[src/](common/src/)：時刻と待ちの `platform.c`、設定のフォルダの `settings.c`、物理キーを読む `keys_source.c`）と、LVGL の設定（[lv_conf.h](common/lv_conf.h)） |
| [CMakeLists.txt](CMakeLists.txt)、[tools/build_windows.py](tools/build_windows.py) | ビルド（下） |
| [os/](os/) | OS の設定とイメージを作るスクリプト |

## コンソールから起動するアプリ（apps/）

- `apps/<名前>/` に 1 つずつ置く。実行ファイルは `skjar-<名前>`、設定は `~/.config/skjar/<名前>.conf`。
- そのアプリに関わるものは、全部そのフォルダに入れる（CM0 側の `src/`・`tests/`、README、PC 側の相方やプロトコルがあればそれも）。
- タッチ UI やほかのアプリと共有するコードは [common/](common/) に置く。アプリが [ui/](ui/) のソースを使うことはしない（共有したくなったら、common/ へ移す）。
- ビルドの設定は、アプリのフォルダの `CMakeLists.txt` に書く（下の「ビルド」が取り込む）。例外は [apps/doom/](apps/doom/)：LVGL を使わず、取得した Crispy Doom を自分の `build.sh` でビルドする（ライセンスも GPL-2.0-or-later）。

| アプリ | 内容 |
|---|---|
| [apps/agent/](apps/agent/) | `skjar-agent`：PC で動く Claude Code と Codex を使う（PC 側のブリッジとプロトコルも、このフォルダ） |
| [apps/doom/](apps/doom/) | `skjar-doom`：Doom（Crispy Doom にパッチを当ててパネルで動かす。GPL-2.0-or-later） |
| [apps/run/](apps/run/) | `skjar-run`：横スクロールのランナー（パフィンが岩を跳び越え、カモメの下をくぐる） |
| [apps/type/](apps/type/) | `skjar-type`：打鍵練習（決まった時間、英単語を打って WPM と正確さを見る） |

## ビルド

タッチ UI とアプリ（doom を除く）は、このフォルダから 1 本でビルドする（CM0 で LVGL を何度もコンパイルしないため）。

- **CMake（実機、Linux / WSL の窓）：** [CMakeLists.txt](CMakeLists.txt) が LVGL を用意して、[ui/](ui/) と、`CMakeLists.txt` のある `apps/<名前>/` を全部取り込む（アプリを足すときに、ここを書き換えなくてよい）。実行ファイルはビルドのフォルダの直下にできる。

  ```sh
  cmake -B build -DCMAKE_BUILD_TYPE=Release
  cmake --build build -j4
  sudo cmake --install build --prefix /usr/local
  ```

- **Windows の窓：** [tools/build_windows.py](tools/build_windows.py)（CMake も Visual Studio も要らない）。`build-windows\` に `skjar-ui.exe`、`skjar-<名前>.exe`、テストの exe ができる。アプリを足すときは、スクリプトの `APP_LIST` に 1 行足す。

  ```bat
  py tools\build_windows.py --test
  ```

必要なものと、描画先の選び方、試し方は [ui/README.md](ui/README.md) の「ビルド」。
