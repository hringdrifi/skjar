# agent

SKJÁR から Claude Code と Codex を使うためのソフトウェア。ライセンスは [MIT](../../LICENSES/MIT.txt)。

エージェントの本体は PC で動かし、CM0 は表示と入力だけを受け持つ。CM0（RAM 512 MB）では、どちらの CLI も動かせないため（Claude Code は 4 GB 以上を求める）。

```
CM0（クライアント） ── SSH の標準入出力（1 行 1 JSON） ── PC：skjar-agent-bridge ─┬─ Claude Code（Agent SDK）
                                                                                  └─ Codex（codex app-server）
```

| フォルダ・ファイル | 内容 | 状態 |
|---|---|---|
| [bridge/](bridge/) | PC 側のブリッジ（Node.js） | 実装した。Codex は実際のターン・承認・再開まで確かめた。Claude は一覧まで（ターンと承認は、SDK を差し替えたテストで確かめた） |
| [protocol.md](protocol.md) | クライアントとブリッジの間の行の形 | 版 1 |
| CM0 側のクライアント（`skjar-agent`。[software/ui/](../ui/) の中） | コンソールから起動する、画面いっぱいの別アプリ（LVGL）。使い方は [software/ui/README.md](../ui/README.md) の「Claude Code と Codex（skjar-agent）」 | 実装した。Windows の窓で、ブリッジにつないで Codex の再開・送信・承認まで確かめた。実機と SSH 越しは未確認 |

## ブリッジ

- クライアントが SSH で起動し、SSH が切れると終わる。常駐しない。ポートも開けない。
- セッションは PC にあるものをそのまま使う。CLI やデスクトップアプリで作ったセッションも一覧に出て、続きから再開できる。
- **Claude Code** は [Agent SDK](https://code.claude.com/docs/en/agent-sdk/overview)（`@anthropic-ai/claude-agent-sdk`）で動かす。承認は `canUseTool`、一覧は `listSessions` を使う。システムプロンプト、CLAUDE.md、許可のルールは Claude Code と同じものが効く。
- **Codex** は `codex app-server`（JSON-RPC）を子プロセスで動かす。承認の方針とサンドボックスは、PC の Codex の設定（`config.toml`）のまま。app-server は experimental で版ごとに形が変わるので、`package.json` で版を固定している。上げるときは `codex app-server generate-ts --out <dir>` の出力と [bridge/src/codex.js](bridge/src/codex.js) を見比べる。
- Codex の「追加の権限の求め」と MCP の問い合わせには、まだ答えない（断ったものとして進む）。

### PC の準備

1. Node.js 20 以上を入れ、ブリッジの依存を入れる：

   ```
   cd software/agent/bridge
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

### 試す

端末から、CM0 のアプリの代わりに行だけのクライアントで試せる：

```
node tools/chat.js --agent codex --list
node tools/chat.js --agent codex --cwd <作業フォルダ>
node tools/chat.js --agent claude --resume <セッションの id>
```

打った行がプロンプトになる。承認を聞かれたら `y`（許可）/ `s`（このセッションでは聞かない）/ `n`（拒否）。`/stop` で中断、`/quit` で終わる。`--events` を付けると、ブリッジから届いた行をそのまま出す。`--via "ssh <PC> skjar-agent-bridge"` で、CM0 と同じ道（SSH 越し）を通す。

テストは `npm test`（SDK と app-server を、にせものに差し替えて走る）。
