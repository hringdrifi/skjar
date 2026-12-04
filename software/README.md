# software

CM0（Linux）側のソフトウェア。ライセンスは [MIT](../LICENSES/MIT.txt)。

| フォルダ | 内容 |
|---|---|
| [ui/](ui/) | 専用 UI（タッチ UI、`skjar-ui`）。コンソールから起動するアプリも、ここから 1 本でビルドする |
| [apps/](apps/) | コンソール（サイバーデッキモード）から起動するアプリ。1 つずつフォルダに分ける（下） |
| [os/](os/) | OS の設定とイメージを作るスクリプト |

## コンソールから起動するアプリ（apps/）

- `apps/<名前>/` に 1 つずつ置く。実行ファイルは `skjar-<名前>`、設定は `~/.config/skjar/<名前>.conf`。
- そのアプリに関わるものは、全部そのフォルダに入れる（CM0 側の `src/`・`tests/`、README、PC 側の相方やプロトコルがあればそれも）。
- タッチ UI と共有するコード（`platform.c`、`settings.c`、`keys_source.c`、`lv_conf.h`）は、当面 [ui/](ui/) に置いたまま使う。共通のフォルダへ切り出すのは、進行中のブランチが main に入ってから。
- ビルドは 1 本：[ui/CMakeLists.txt](ui/CMakeLists.txt) が LVGL を用意して各アプリのフォルダを取り込む（CM0 で LVGL を何度もコンパイルしないため）。Windows でも [ui/tools/build_windows.py](ui/tools/build_windows.py) が全部を作る。

| アプリ | 内容 |
|---|---|
| [apps/type/](apps/type/) | `skjar-type`：打鍵練習（決まった時間、英単語を打って WPM と正確さを見る） |
