# エージェントのブリッジのプロトコル

CM0 のクライアントと、PC のブリッジ（[bridge/](bridge/)）の間のやり取り。RP2040 との UART（[docs/protocol.md](../../../docs/protocol.md)）とは別のもの。

- クライアントが `ssh <PC> skjar-agent-bridge` を子プロセスとして起動し、その標準入出力を使う。
- 1 行に 1 つの JSON（UTF-8、改行は `\n`）。クライアントからの行は `op`、ブリッジからの行は `ev` で種類を表す。
- 版は 1。クライアントが知らない `ev` やフィールドは読み飛ばす。
- 1 本の接続で開けるセッションは 1 つ。別のセッションを開くと、前のものは閉じる。
- 長い文字列はブリッジが切る（1 フィールド 4,000 文字、ツールの出力は末尾 2,000 文字、文章の差分は 1 行 2,000 文字まで）。切ったところには `…` が付く。

## クライアントから（op）

| op | フィールド | 意味 |
|---|---|---|
| `hello` | — | 最初に送る。`ready` が返る |
| `list` | `agent`、`limit`（1〜50、既定 20） | セッションの一覧。`sessions` が返る |
| `open` | `agent`、`session`（id。新しく始めるなら `null`）、`cwd`（作業フォルダ。省くと、再開ではそのセッションのフォルダ、新規ではブリッジを起動したフォルダ） | セッションを開く。`opened`、`history`（0 個以上）、`history_end` が返る |
| `send` | `text` | プロンプトを送る。ターンが始まる。ターンの途中には送れない |
| `approve` | `id`、`decision`（`allow` / `allow_session` / `deny`） | `approval` に答える。`allow_session` は「このセッションでは同じものを聞かない」 |
| `interrupt` | — | 走っているターンを止める |
| `close` | — | セッションを閉じる。`closed` が返る |

`agent` は `claude` か `codex`。

## ブリッジから（ev）

| ev | フィールド | 意味 |
|---|---|---|
| `ready` | `v`（版）、`agents`、`cwd` | `hello` の答え |
| `sessions` | `agent`、`items`（`id`、`title`、`cwd`、`updated`（ミリ秒の UNIX 時刻）） | 新しい順の一覧 |
| `opened` | `agent`、`session`、`cwd`、`model` | セッションが開いた。Claude の新しいセッションは、最初の `send` まで `session` が `null` で `model` が空 |
| `history` | `role`（`user` / `assistant`）、`text` | 再開したセッションの、これまでのやり取り（新しいほうから 30 個まで。古い順に届く） |
| `history_end` | — | 履歴の終わり。ここから `send` できる |
| `session` | `session`、`model` | Claude で、セッションの id とモデルが決まった |
| `turn` | `state`（`start` / `end`）。`end` には `status`（`ok` / `error` / `interrupted`）と、`error` のとき `error`（説明） | ターンの始まりと終わり |
| `text` | `id`、`delta` | 応答の文章の続き。同じ `id` の `delta` をつなげる |
| `text_end` | `id` | その文章の終わり |
| `tool` | `id`、`state`（`start` / `end`）、`name`。`start` には `summary`（コマンドやファイル名）、`end` には `ok` と `output` | ツール（コマンドの実行、ファイルの編集など）の始まりと終わり |
| `approval` | `id`、`title`、`tool`、`detail`、`can_session` | 承認の求め。`approve` で答えるまでターンは進まない。`can_session` が偽なら `allow_session` は選べない |
| `approval_done` | `id` | その承認が片づいた（答えた、取り消された） |
| `closed` | — | `close` の答え |
| `error` | `message`、`op`（どの `op` で起きたか。ないこともある） | 失敗。ターンの途中の失敗は `turn` の `end` で伝える |

## 例

```
→ {"op":"hello"}
← {"ev":"ready","v":1,"agents":["claude","codex"],"cwd":"C:\\Users\\me"}
→ {"op":"open","agent":"codex","session":null,"cwd":"C:\\Users\\me\\proj"}
← {"ev":"opened","agent":"codex","session":"01a2…","cwd":"C:\\Users\\me\\proj","model":"…"}
← {"ev":"history_end"}
→ {"op":"send","text":"git status を見せて"}
← {"ev":"turn","state":"start"}
← {"ev":"tool","id":"c1","state":"start","name":"shell","summary":"git status"}
← {"ev":"approval","id":"0","title":"Codex wants to run a command","tool":"shell","detail":"git status\n\ncwd: …","can_session":true}
→ {"op":"approve","id":"0","decision":"allow"}
← {"ev":"approval_done","id":"0"}
← {"ev":"tool","id":"c1","state":"end","name":"shell","ok":true,"output":"…"}
← {"ev":"text","id":"m1","delta":"変更は"}
← {"ev":"text","id":"m1","delta":"ありません。"}
← {"ev":"text_end","id":"m1"}
← {"ev":"turn","state":"end","status":"ok"}
```
