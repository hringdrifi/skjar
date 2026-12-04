// Codex のバックエンド。`codex app-server`（JSON-RPC、標準入出力）を子プロセスで動かす
//
// app-server は experimental で、版ごとに形が変わる。package.json で版を固定し、
// 上げるときは `codex app-server generate-ts --out <dir>` の出力と見比べる

import { spawn } from 'node:child_process';
import { createRequire } from 'node:module';
import { createInterface } from 'node:readline';

import { clip, clipTail, oneLine, splitDelta } from './protocol.js';

const HISTORY_LIMIT = 30;

/** 同梱した Codex CLI（node_modules/@openai/codex）の起動のしかた。SKJAR_CODEX_BIN で差し替えられる */
function codexCommand() {
  if (process.env.SKJAR_CODEX_BIN) return { command: process.env.SKJAR_CODEX_BIN, args: [] };
  const require = createRequire(import.meta.url);
  return { command: process.execPath, args: [require.resolve('@openai/codex/bin/codex.js')] };
}

/** UserInput の並びから文章だけを取り出す */
function textOfInput(content) {
  if (!Array.isArray(content)) return '';
  return content
    .filter((part) => part?.type === 'text' && typeof part.text === 'string')
    .map((part) => part.text)
    .join('\n');
}

/** thread/resume の turns を、画面に出す履歴にする */
export function historyFromTurns(turns, limit = HISTORY_LIMIT) {
  const items = [];
  for (const turn of turns ?? []) {
    for (const item of turn.items ?? []) {
      if (item.type === 'userMessage') {
        const text = textOfInput(item.content).trim();
        if (text) items.push({ role: 'user', text: clip(text) });
      } else if (item.type === 'agentMessage') {
        const text = String(item.text ?? '').trim();
        if (text) items.push({ role: 'assistant', text: clip(text) });
      }
    }
  }
  return items.slice(-limit);
}

/** ツールにあたるアイテム（コマンド、ファイルの変更、MCP）の名前と説明。ほかは null */
export function describeItem(item) {
  if (item.type === 'commandExecution') {
    return { name: 'shell', summary: clip(item.command ?? '') };
  }
  if (item.type === 'fileChange') {
    const lines = (item.changes ?? []).map((change) => `${change.kind?.type ?? 'update'} ${change.path}`);
    return { name: 'edit', summary: clip(lines.join('\n')) };
  }
  if (item.type === 'mcpToolCall') {
    let args = '';
    try {
      args = JSON.stringify(item.arguments ?? {});
    } catch {
      // 表示できない引数は出さない
    }
    return { name: `${item.server}.${item.tool}`, summary: clip(args) };
  }
  if (item.type === 'webSearch') {
    return { name: 'web_search', summary: clip(item.query ?? '') };
  }
  return null;
}

/** 通知 1 つを、クライアントへのイベントの並びにする */
export function eventsFromNotification(method, params) {
  if (method === 'item/agentMessage/delta') {
    return splitDelta(params.delta).map((part) => ({ ev: 'text', id: params.itemId, delta: part }));
  }
  if (method === 'item/started' || method === 'item/completed') {
    const item = params.item ?? {};
    const done = method === 'item/completed';
    if (item.type === 'agentMessage') {
      return done ? [{ ev: 'text_end', id: item.id }] : [];
    }
    const tool = describeItem(item);
    if (!tool) return [];
    if (!done) return [{ ev: 'tool', id: item.id, state: 'start', ...tool }];
    let output = '';
    if (item.type === 'commandExecution') output = item.aggregatedOutput ?? '';
    else if (item.type === 'fileChange') output = (item.changes ?? []).map((change) => change.diff).join('\n');
    return [
      {
        ev: 'tool',
        id: item.id,
        state: 'end',
        name: tool.name,
        ok: item.status === 'completed' && (item.exitCode ?? 0) === 0,
        output: clipTail(output),
      },
    ];
  }
  if (method === 'turn/completed') {
    const turn = params.turn ?? {};
    const end = { ev: 'turn', state: 'end', status: 'ok' };
    if (turn.status === 'interrupted') end.status = 'interrupted';
    else if (turn.status === 'failed') {
      end.status = 'error';
      end.error = clip(turn.error?.message ?? 'failed');
    }
    return [end];
  }
  if (method === 'error' && !params.willRetry) {
    return [{ ev: 'error', message: clip(params.error?.message ?? 'error') }];
  }
  return [];
}

export class CodexBackend {
  /**
   * @param {(event: object) => void} emit
   * @param {{ spawnFn?: typeof spawn }} [deps] テストで子プロセスを差し替える
   */
  constructor(emit, deps = {}) {
    this.emit = emit;
    this.spawnFn = deps.spawnFn ?? spawn;
    this.child = null;
    this.ready = null;
    this.nextId = 1;
    this.calls = new Map(); // 送ったリクエストの id → { resolve, reject }
    this.pending = new Map(); // 承認の id（サーバーのリクエストの id）→ { method }
    this.items = new Map(); // 始まったアイテム（承認の説明に使う）
    this.threadId = null;
    this.turnId = null;
    this.inTurn = false;
  }

  #write(message) {
    this.child.stdin.write(`${JSON.stringify(message)}\n`);
  }

  #call(method, params) {
    const id = this.nextId++;
    return new Promise((resolve, reject) => {
      this.calls.set(id, { resolve, reject });
      this.#write({ method, id, params });
    });
  }

  /** app-server を起動し、initialize を済ませる（最初の 1 回だけ） */
  #ensure() {
    if (this.ready) return this.ready;
    const { command, args } = codexCommand();
    this.child = this.spawnFn(command, [...args, 'app-server'], {
      stdio: ['pipe', 'pipe', 'pipe'],
      windowsHide: true,
    });
    const child = this.child;
    child.on('error', (error) => this.#dead(`cannot start codex: ${error.message}`));
    child.on('exit', (code) => this.#dead(`codex app-server exited (${code})`));
    child.stderr?.on('data', () => {}); // ログは捨てる（標準出力はクライアントとの行に使う）
    createInterface({ input: child.stdout }).on('line', (line) => this.#line(line));

    this.ready = (async () => {
      await this.#call('initialize', {
        clientInfo: { name: 'skjar-agent', title: 'SKJAR agent', version: '0.1.0' },
        capabilities: null,
      });
      this.#write({ method: 'initialized' });
    })();
    return this.ready;
  }

  #dead(reason) {
    if (!this.child) return;
    this.child = null;
    this.ready = null;
    for (const call of this.calls.values()) call.reject(new Error(reason));
    this.calls.clear();
    for (const id of this.pending.keys()) this.emit({ ev: 'approval_done', id });
    this.pending.clear();
    if (this.inTurn) {
      this.inTurn = false;
      this.emit({ ev: 'turn', state: 'end', status: 'error', error: reason });
    }
  }

  #line(line) {
    let message;
    try {
      message = JSON.parse(line);
    } catch {
      return; // JSON でない行（ログ）は読み飛ばす
    }
    const hasId = message.id !== undefined && message.id !== null;
    if (hasId && message.method) {
      this.#serverRequest(message);
    } else if (hasId) {
      const call = this.calls.get(message.id);
      if (!call) return;
      this.calls.delete(message.id);
      if (message.error) call.reject(new Error(message.error.message ?? 'codex error'));
      else call.resolve(message.result);
    } else if (message.method) {
      this.#notification(message.method, message.params ?? {});
    }
  }

  #notification(method, params) {
    // ほかのスレッド（サブエージェントなど）の出来事は出さない
    if (params.threadId && this.threadId && params.threadId !== this.threadId) return;
    if (method === 'turn/started') {
      this.turnId = params.turn?.id ?? this.turnId;
      return;
    }
    if (method === 'item/started' && params.item?.id) this.items.set(params.item.id, params.item);
    if (method === 'item/completed' && params.item?.id) this.items.delete(params.item.id);
    if (method === 'serverRequest/resolved') {
      const id = String(params.requestId);
      if (this.pending.delete(id)) this.emit({ ev: 'approval_done', id });
      return;
    }
    if (method === 'turn/completed') {
      if (!this.inTurn) return;
      this.inTurn = false;
      this.turnId = null;
      this.items.clear();
    }
    for (const event of eventsFromNotification(method, params)) this.emit(event);
  }

  /** サーバーからのリクエスト。承認はクライアントに回し、ほかは「できない」と返す */
  #serverRequest(message) {
    const { id, method, params = {} } = message;
    const key = String(id);
    if (method === 'item/commandExecution/requestApproval') {
      this.pending.set(key, { id, method });
      this.emit({
        ev: 'approval',
        id: key,
        title: 'Codex wants to run a command',
        tool: 'shell',
        detail: clip(
          [params.command, params.cwd ? `cwd: ${params.cwd}` : '', params.reason].filter(Boolean).join('\n\n'),
        ),
        can_session: true,
      });
    } else if (method === 'item/fileChange/requestApproval') {
      this.pending.set(key, { id, method });
      const item = this.items.get(params.itemId);
      const changes = (item?.changes ?? [])
        .map((change) => `${change.kind?.type ?? 'update'} ${change.path}\n${change.diff ?? ''}`)
        .join('\n');
      this.emit({
        ev: 'approval',
        id: key,
        title: 'Codex wants to change files',
        tool: 'edit',
        detail: clip([changes, params.reason].filter(Boolean).join('\n\n')),
        can_session: true,
      });
    } else {
      // 追加の権限、MCP の問い合わせなどは、この版では扱わない（Codex は断られたものとして進める）
      this.#write({ id, error: { code: -32601, message: `not supported by skjar-agent: ${method}` } });
    }
  }

  async list(limit) {
    await this.#ensure();
    const result = await this.#call('thread/list', { limit, sortKey: 'updated_at' });
    return (result.data ?? []).map((thread) => ({
      id: thread.id,
      title: oneLine(thread.name || thread.preview || '(no title)'),
      cwd: thread.cwd ?? '',
      updated: (thread.updatedAt ?? 0) * 1000,
    }));
  }

  /** スレッドを開く。承認の方針とサンドボックスは PC の Codex の設定（config.toml）のまま */
  async open({ session, cwd }) {
    await this.#ensure();
    const result = session
      ? await this.#call('thread/resume', { threadId: session, ...(cwd ? { cwd } : {}) })
      : await this.#call('thread/start', { cwd: cwd ?? process.cwd() });
    this.threadId = result.thread.id;
    return {
      session: this.threadId,
      cwd: result.cwd ?? '',
      model: result.model ?? '',
      history: session ? historyFromTurns(result.thread.turns) : [],
    };
  }

  send(text) {
    if (!this.threadId) throw new Error('no open session');
    if (this.inTurn) throw new Error('a turn is already running');
    this.inTurn = true;
    this.emit({ ev: 'turn', state: 'start' });
    this.#call('turn/start', {
      threadId: this.threadId,
      input: [{ type: 'text', text, text_elements: [] }],
    }).then(
      (result) => {
        if (this.inTurn) this.turnId = result.turn?.id ?? this.turnId;
      },
      (error) => {
        if (!this.inTurn) return;
        this.inTurn = false;
        this.emit({ ev: 'turn', state: 'end', status: 'error', error: clip(error.message) });
      },
    );
  }

  approve(id, decision) {
    const entry = this.pending.get(id);
    if (!entry) throw new Error(`no pending approval ${id}`);
    const map = { allow: 'accept', allow_session: 'acceptForSession', deny: 'decline' };
    if (!map[decision]) throw new Error(`unknown decision ${decision}`);
    this.pending.delete(id);
    this.#write({ id: entry.id, result: { decision: map[decision] } });
    this.emit({ ev: 'approval_done', id });
  }

  async interrupt() {
    if (!this.inTurn || !this.threadId || !this.turnId) return;
    await this.#call('turn/interrupt', { threadId: this.threadId, turnId: this.turnId });
  }

  /** 開いているスレッドを閉じる（app-server は一覧のために残す） */
  async close() {
    if (this.inTurn) await this.interrupt().catch(() => {});
    for (const [key, entry] of this.pending) {
      this.#write({ id: entry.id, result: { decision: 'cancel' } });
      this.emit({ ev: 'approval_done', id: key });
    }
    this.pending.clear();
    this.items.clear();
    this.inTurn = false;
    this.threadId = null;
    this.turnId = null;
  }

  /** app-server を止める */
  async shutdown() {
    const child = this.child;
    this.child = null;
    this.ready = null;
    if (child) {
      child.removeAllListeners('exit');
      child.stdin.end();
      child.kill();
    }
  }
}
