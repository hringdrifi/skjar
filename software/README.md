# software

CM0（Linux）側のソフトウェア。ライセンスは [MIT](../LICENSES/MIT.txt)。

| フォルダ | 内容 |
|---|---|
| [ui/](ui/) | 専用 UI |
| [os/](os/) | OS の設定とイメージを作るスクリプト |
| [apps/](apps/) | コンソール（サイバーデッキモード）から起動するアプリ。1 つずつフォルダを分ける |

## アプリの置き方

コンソールから起動するアプリ（タッチ UI に入れない機能）は、`apps/<名前>/` に 1 つずつ置く（2026-12-04）。

| アプリ | 内容 |
|---|---|
| [apps/agent/](apps/agent/) | `skjar-agent`：PC で動く Claude Code と Codex を使う |

- [ui/](ui/) はタッチ UI（`skjar-ui`）だけにする。
- 実行ファイルの名前は `skjar-<名前>`、設定は `~/.config/skjar/<名前>.conf`。
- アプリのフォルダには、そのアプリのものを全部入れる：CM0 のソース（`src/`、`tests/`）、README、PC の側で動かすものやプロトコルがあればそれも。
- **いまだけの決まり（あとで見直す）：**
  - 共通のソース（`platform.c`、`settings.c`、`keys_source.c`、`lv_conf.h`）は [ui/src/](ui/src/) に置いたままにして、アプリから使う。共通のフォルダに分けるのは、進めているほかのブランチが main に入ってから（いま動かすと、それぞれとぶつかる）。
  - ビルドは 1 本。[ui/CMakeLists.txt](ui/CMakeLists.txt) が LVGL を用意して、アプリのフォルダを取り込む（CM0 で LVGL を何度もビルドしないため）。Windows 向けも [ui/tools/build_windows.py](ui/tools/build_windows.py) の 1 本で全部を作る。
  - 打鍵練習（`skjar-type`）は、まだ [ui/src/](ui/src/) にある（この決まりの前に作った。`apps/type/` に移す）。
