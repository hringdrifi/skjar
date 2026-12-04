# agent（skjar-agent）

SKJÁR から Claude Code と Codex を使うアプリ。ライセンスは [MIT](../../../LICENSES/MIT.txt)。

エージェントの本体は PC で動かし、CM0 は表示と入力だけを受け持つ。CM0（RAM 512 MB）では、どちらの CLI も動かせないため（Claude Code は 4 GB 以上を求める）。決めたことは [docs/design-decisions.md](../../../docs/design-decisions.md) の 5.5、残っていることは [docs/open-items.md](../../../docs/open-items.md)。

```
CM0：skjar-agent ── SSH の標準入出力（1 行 1 JSON） ── PC：skjar-agent-bridge ─┬─ Claude Code（Agent SDK）
                                                                              └─ Codex（codex app-server）
```

| フォルダ・ファイル | 内容 | 状態 |
|---|---|---|
| [src/](src/)、[tests/](tests/) | CM0 のアプリ（`skjar-agent`。LVGL）。コンソールから起動し、画面いっぱいに出す | 実装した。Windows の窓で、ブリッジにつないで Codex の再開・送信・承認まで確かめた（2026-12-04）。aarch64 Linux 向け（fbdev）はコンパイルまで。実機と SSH 越しは未確認 |
| [bridge/](bridge/) | PC 側のブリッジ（Node.js） | 実装した。Codex は実際のターン・承認・再開まで確かめた。Claude は一覧まで（ターンと承認は、SDK を差し替えたテストで確かめた） |
| [protocol.md](protocol.md) | アプリとブリッジの間の行の形 | 版 1 |

| ソース | 内容 |
|---|---|
| [src/agent_main.c](src/agent_main.c) | 起動、描画先、メインループ |
| [src/agent_view.c](src/agent_view.c) | 画面（一覧、会話、承認） |
| [src/agent_link.c](src/agent_link.c) | ブリッジとの行のやり取り（[protocol.md](protocol.md)） |
| [src/agent_proc.c](src/agent_proc.c) | ブリッジを子プロセスで動かす（パイプ。Linux と Windows） |
| [src/json.c](src/json.c) | 小さな JSON の読み書き（LVGL を使わない） |
| [software/ui/src/](../../ui/src/) の `keys_source.c`、`platform.c`、`settings.c` | キーの読み取り、時刻、設定のフォルダ。タッチ UI・`skjar-type` と共通（[software/README.md](../../README.md) の「コンソールから起動するアプリ（apps/）」） |

## CM0 のアプリ（skjar-agent）

タッチ UI（`skjar-ui`）とは別の実行ファイル。ビルドはタッチ UI と一緒で（[software/ui/README.md](../../ui/README.md) の「ビルド」。LVGL を 1 回でビルドするため）、`cmake --install` で一緒に入る。

- **コンソール（サイバーデッキモード）から起動する。** PC のブリッジを SSH で起動するので、先に、下の「PC の準備」と「CM0 の準備」を済ませておく：

```sh
skjar-agent
```

- **一覧の画面：** PC にあるセッションが新しい順に並ぶ（PC の CLI やデスクトップアプリで始めたものも出る）。
  - **Tab**（か画面のボタン）で Claude と Codex を切り替える。**↑ ↓** で選び、**Enter**（か Open）で続きから再開する。画面では、選んである行をもう一度叩いても開く。
  - **N**（か New）で新しいセッションを始める。作業フォルダは、選んであるセッションと同じフォルダ（左に名前が出る）。
  - **R** で読み直す（ブリッジが切れていたら、つなぎ直す）。**Esc**（か Quit）で終わり、コンソールに戻る。
- **会話の画面：** これまでのやり取り（新しいほうから 30 個）が出て、下の欄に打って **Enter**（か Send）で送る。
  - 応答は届いた分から出る。コマンドの実行やファイルの編集は、灰色の 1 行で出る（終わると印が付き、失敗は赤）。
  - **↑ ↓**（か指）で会話を上下に送る。上へ送ると、新しい行を追いかけるのをやめる（いちばん下に戻すと、また追いかける）。
  - **Esc**：ターンの途中なら止める（画面の Stop も同じ）。そうでなければ一覧に戻る。
- **承認：** コマンドの実行やファイルの変更の許可を求められると、右に枠が出る。**Y** 許可、**S** このセッションでは同じものを聞かない、**N** 拒否（画面のボタンでも）。枠が出ている間、ほかのキーは受けない。答えるまでターンは進まない。
- 打てるのは英数字と記号だけ（CM0 に日本語の入力はない）。表示は日本語も出す。日本語のフォント（TTF）を起動時に読む（`fonts-ipafont-gothic` など。Widget strip の News と同じ場所を探す。`--font <ttf>` か `agent.conf` の `font=` で指定できる）。見つからなければ、日本語は出ない。
- Markdown はそのまま出す（見出しや表の整形はしない）。
- キーは `skjar-type` と同じく evdev から読み、動いている間は独り占めする（Ctrl+C では止まらない。US 配列）。`video` と `input` のグループも同じ。
- オプション：`--rotate`、`--fb`、`--touch`、`--vt`、`--zoom` はタッチ UI と同じ（[software/ui/README.md](../../ui/README.md) の「起動のオプション」）。`--bridge <command>` はブリッジを起動するコマンド、`--config <path>` は設定のファイル。確認用：`--snapshot <bmp>` は画面を BMP に書いて終わる（`--demo <list|chat|approval>` を付けると、ブリッジにつながずに決まった場面を出す。付けなければ、つないで `--after <ms>` だけ動かしてから書く）。`--keys <keys>` は、キーを順に打ったことにする（`\n` Enter、`\t` Tab、`\e` Esc、`\u` `\d` ↑ ↓、`\w` 待つ）。

### CM0 の準備

1. PC に SSH の鍵で入れるようにする（パスワードを聞かれると、つながらない）。`~/.ssh/config` に PC を書いておくとよい：

   ```
   Host pc
       HostName 192.168.1.20
       User me
       BatchMode yes
       ServerAliveInterval 15
   ```

2. ブリッジを起動するコマンドを、`~/.config/skjar/agent.conf` に書く（`--bridge`、環境変数 `SKJAR_AGENT_BRIDGE` でもよい）：

   ```
   bridge=ssh pc skjar-agent-bridge
   ```

3. 日本語のフォントを入れる：

   ```sh
   sudo apt install fonts-ipafont-gothic
   ```

### Windows で試す

同じ PC のブリッジを、SSH を通さずに直接起動して試せる（窓を選んで、PC のキーボードで打つ。日本語入力は切っておく）。`software\ui` のフォルダで：

```bat
py tools\build_windows.py
```

```bat
build-windows\skjar-agent.exe --zoom 75 --bridge "node ..\apps\agent\bridge\src\main.js"
```

## ブリッジ

- クライアントが SSH で起動し、SSH が切れると終わる。常駐しない。ポートも開けない。
- セッションは PC にあるものをそのまま使う。CLI やデスクトップアプリで作ったセッションも一覧に出て、続きから再開できる。
- **Claude Code** は [Agent SDK](https://code.claude.com/docs/en/agent-sdk/overview)（`@anthropic-ai/claude-agent-sdk`）で動かす。承認は `canUseTool`、一覧は `listSessions` を使う。システムプロンプト、CLAUDE.md、許可のルールは Claude Code と同じものが効く。
- **Codex** は `codex app-server`（JSON-RPC）を子プロセスで動かす。承認の方針とサンドボックスは、PC の Codex の設定（`config.toml`）のまま。app-server は experimental で版ごとに形が変わるので、`package.json` で版を固定している。上げるときは `codex app-server generate-ts --out <dir>` の出力と [bridge/src/codex.js](bridge/src/codex.js) を見比べる。
- Codex の「追加の権限の求め」と MCP の問い合わせには、まだ答えない（断ったものとして進む）。

### PC の準備

1. Node.js 20 以上を入れ、ブリッジの依存を入れる：

   ```
   cd software/apps/agent/bridge
   npm install
   ```

2. Claude Code にログインする（デスクトップアプリのログインは、ブリッジからは使えない）：

   ```
   node_modules\@anthropic-ai\claude-agent-sdk-win32-x64\claude.exe auth login
   ```

   SDK に同梱の CLI を使う（上は Windows の場合。ほかの OS では `claude-agent-sdk-<OS>-<CPU>` のフォルダ）。`claude` を別に入れてあれば `claude auth login` でもよい。

3. Codex にログインする（デスクトップアプリか CLI でログイン済みなら、そのまま使える）：

   ```
   npx codex login
   ```

4. CM0 から SSH で入れるようにし（Windows なら OpenSSH サーバー）、`skjar-agent-bridge` で `node <このフォルダ>/bridge/src/main.js` が起動するようにする。

### 端末から試す

`bridge/` のフォルダで、CM0 のアプリの代わりに行だけのクライアントで試せる：

```
node tools/chat.js --agent codex --list
node tools/chat.js --agent codex --cwd <作業フォルダ>
node tools/chat.js --agent claude --resume <セッションの id>
```

打った行がプロンプトになる。承認を聞かれたら `y`（許可）/ `s`（このセッションでは聞かない）/ `n`（拒否）。`/stop` で中断、`/quit` で終わる。`--events` を付けると、ブリッジから届いた行をそのまま出す。`--via "ssh <PC> skjar-agent-bridge"` で、CM0 と同じ道（SSH 越し）を通す。

テストは `npm test`（SDK と app-server を、にせものに差し替えて走る）。
