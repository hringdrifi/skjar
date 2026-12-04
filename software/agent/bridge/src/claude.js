// Claude Code のバックエンド。Agent SDK（@anthropic-ai/claude-agent-sdk）を使う
//
// セッションは PC の ~/.claude/projects/ にあるもの（CLI やデスクトップアプリで作ったものも含む）。
// 承認は SDK の canUseTool で受け、クライアントの答えを待つ

import { getSessionMessages, listSessions, query } from '@anthropic-ai/claude-agent-sdk';

import { clip, clipTail, describeToolInput, oneLine, splitDelta } from './protocol.js';

/** 再開したときに送る、過去のやり取りの数（新しいほうから） */
const HISTORY_LIMIT = 30;

/** メッセージの content（文字列か、ブロックの並び）から文章だけを取り出す */
export function textOfContent(content) {
  if (typeof content === 'string') return content;
  if (!Array.isArray(content)) return '';
  return content
    .filter((block) => block && block.type === 'text' && typeof block.text === 'string')
    .map((block) => block.text)
    .join('\n');
}

/** 保存されたメッセージの並びを、画面に出す履歴にする */
export function historyFromMessages(messages, limit = HISTORY_LIMIT) {
  const items = [];
  for (const entry of messages) {
    if (entry.type !== 'user' && entry.type !== 'assistant') continue;
    if (entry.parent_tool_use_id) continue; // サブエージェントの中のやり取り
    const text = textOfContent(entry.message?.content).trim();
    if (!text) continue; // ツールの呼び出しや結果だけのメッセージ
    // ハーネスが差し込んだもの（<system-reminder> や <command-name> など）は人の発言ではない
    if (entry.type === 'user' && text.startsWith('<')) continue;
    items.push({ role: entry.type, text: clip(text) });
  }
  return items.slice(-limit);
}

/**
 * SDK のメッセージ 1 つを、クライアントへのイベントの並びにする。
 * state は { textId, seq, tools: Map<tool_use_id, name> }（呼び出しをまたいで持つ）
 */
export function eventsFromMessage(message, state) {
  const events = [];
  const top = !message.parent_tool_use_id; // サブエージェントの中身は出さない

  if (message.type === 'stream_event' && top) {
    const event = message.event;
    if (event.type === 'content_block_start' && event.content_block?.type === 'text') {
      state.seq += 1;
      state.textId = `t${state.seq}`;
    } else if (event.type === 'content_block_delta' && event.delta?.type === 'text_delta') {
      if (!state.textId) {
        state.seq += 1;
        state.textId = `t${state.seq}`;
      }
      for (const part of splitDelta(event.delta.text)) {
        events.push({ ev: 'text', id: state.textId, delta: part });
      }
    } else if (event.type === 'content_block_stop' && state.textId) {
      events.push({ ev: 'text_end', id: state.textId });
      state.textId = null;
    }
  } else if (message.type === 'assistant' && top) {
    for (const block of message.message?.content ?? []) {
      if (block.type !== 'tool_use') continue;
      state.tools.set(block.id, block.name);
      events.push({
        ev: 'tool',
        id: block.id,
        state: 'start',
        name: block.name,
        summary: describeToolInput(block.name, block.input),
      });
    }
  } else if (message.type === 'user' && top) {
    const content = message.message?.content;
    if (Array.isArray(content)) {
      for (const block of content) {
        if (block.type !== 'tool_result' || !state.tools.has(block.tool_use_id)) continue;
        events.push({
          ev: 'tool',
          id: block.tool_use_id,
          state: 'end',
          name: state.tools.get(block.tool_use_id),
          ok: !block.is_error,
          output: clipTail(textOfContent(block.content)),
        });
        state.tools.delete(block.tool_use_id);
      }
    }
  }
  return events;
}

export class ClaudeBackend {
  /**
   * @param {(event: object) => void} emit クライアントへ 1 行送る
   * @param {{ queryFn?: typeof query }} [deps] テストで SDK を差し替える
   */
  constructor(emit, deps = {}) {
    this.emit = emit;
    this.queryFn = deps.queryFn ?? query;
    this.listFn = deps.listFn ?? listSessions;
    this.messagesFn = deps.messagesFn ?? getSessionMessages;
    this.query = null;
    this.sessionId = null;
    this.cwd = null;
    this.inTurn = false;
    this.interrupting = false;
    this.inputWaiter = null;
    this.inputQueue = [];
    this.inputClosed = false;
    this.pending = new Map(); // 承認の id → { resolve, input, suggestions }
    this.approvalSeq = 0;
  }

  async list(limit) {
    const sessions = await this.listFn({ limit });
    return sessions.map((session) => ({
      id: session.sessionId,
      title: oneLine(session.customTitle || session.summary || session.firstPrompt || '(no title)'),
      cwd: session.cwd ?? '',
      updated: session.lastModified,
    }));
  }

  /** セッションを開く。session が null なら、最初の send で新しく作る */
  async open({ session, cwd }) {
    this.sessionId = session ?? null;
    this.cwd = cwd ?? null;
    let history = [];
    if (session) {
      const messages = await this.messagesFn(session);
      history = historyFromMessages(messages);
      if (!this.cwd) {
        // 再開は、そのセッションを作ったフォルダで行う（SDK はフォルダごとに履歴を探す）
        const info = (await this.listFn({})).find((item) => item.sessionId === session);
        this.cwd = info?.cwd ?? null;
      }
    }
    this.cwd = this.cwd ?? process.cwd();
    return { session: this.sessionId, cwd: this.cwd, model: '', history };
  }

  /** SDK へ渡す入力の列。send のたびに 1 つ流す */
  async *#input() {
    for (;;) {
      if (this.inputQueue.length === 0) {
        if (this.inputClosed) return;
        await new Promise((resolve) => {
          this.inputWaiter = resolve;
        });
        this.inputWaiter = null;
        continue;
      }
      yield this.inputQueue.shift();
    }
  }

  #start() {
    const options = {
      cwd: this.cwd,
      includePartialMessages: true,
      // Claude Code と同じふるまい（システムプロンプト、CLAUDE.md、PC で決めた許可のルール）にする
      systemPrompt: { type: 'preset', preset: 'claude_code' },
      canUseTool: (toolName, input, context) => this.#askApproval(toolName, input, context),
    };
    if (this.sessionId) options.resume = this.sessionId;
    this.query = this.queryFn({ prompt: this.#input(), options });
    this.reader = this.#read(this.query);
  }

  async #read(stream) {
    const state = { textId: null, seq: 0, tools: new Map() };
    try {
      for await (const message of stream) {
        if (message.type === 'system' && message.subtype === 'init') {
          this.sessionId = message.session_id;
          this.emit({ ev: 'session', session: message.session_id, model: message.model ?? '' });
          continue;
        }
        if (message.type === 'result') {
          if (state.textId) {
            this.emit({ ev: 'text_end', id: state.textId });
            state.textId = null;
          }
          const failed = message.subtype !== 'success' || message.is_error;
          const end = { ev: 'turn', state: 'end', status: 'ok' };
          if (this.interrupting) end.status = 'interrupted';
          else if (failed) {
            end.status = 'error';
            end.error = clip(
              typeof message.result === 'string' && message.result
                ? message.result
                : Array.isArray(message.errors) && message.errors.length
                  ? message.errors.join('\n')
                  : message.subtype,
            );
          }
          this.inTurn = false;
          this.interrupting = false;
          this.emit(end);
          continue;
        }
        for (const event of eventsFromMessage(message, state)) this.emit(event);
      }
    } catch (error) {
      this.emit({ ev: 'error', message: clip(String(error?.message ?? error)) });
    }
    // SDK の側が終わった（ログインしていない、CLI が落ちた、など）
    if (this.inTurn) {
      this.inTurn = false;
      this.emit({ ev: 'turn', state: 'end', status: 'error', error: 'Claude Code stopped' });
    }
    if (this.query === stream) this.query = null;
  }

  send(text) {
    if (this.inTurn) throw new Error('a turn is already running');
    if (!this.query) {
      this.inputQueue = [];
      this.inputClosed = false;
      this.#start();
    }
    this.inTurn = true;
    this.emit({ ev: 'turn', state: 'start' });
    this.inputQueue.push({
      type: 'user',
      message: { role: 'user', content: text },
      parent_tool_use_id: null,
    });
    this.inputWaiter?.();
  }

  #askApproval(toolName, input, context) {
    this.approvalSeq += 1;
    const id = `a${this.approvalSeq}`;
    return new Promise((resolve) => {
      const finish = (result) => {
        if (!this.pending.delete(id)) return;
        this.emit({ ev: 'approval_done', id });
        resolve(result);
      };
      this.pending.set(id, { finish, input, suggestions: context?.suggestions });
      context?.signal?.addEventListener('abort', () =>
        finish({ behavior: 'deny', message: 'Cancelled' }),
      );
      this.emit({
        ev: 'approval',
        id,
        title: oneLine(context?.title || `Claude wants to use ${context?.displayName || toolName}`),
        tool: toolName,
        detail: clip(
          [describeToolInput(toolName, input), context?.description, context?.decisionReason]
            .filter(Boolean)
            .join('\n\n'),
        ),
        // 「このセッションでは聞かない」は、SDK がルールの案を出したときだけ選べる
        can_session: Array.isArray(context?.suggestions) && context.suggestions.length > 0,
      });
    });
  }

  approve(id, decision) {
    const entry = this.pending.get(id);
    if (!entry) throw new Error(`no pending approval ${id}`);
    if (decision === 'allow') {
      entry.finish({ behavior: 'allow', updatedInput: entry.input });
    } else if (decision === 'allow_session') {
      entry.finish({
        behavior: 'allow',
        updatedInput: entry.input,
        updatedPermissions: (entry.suggestions ?? []).map((suggestion) => ({
          ...suggestion,
          destination: 'session', // PC の設定ファイルは書き換えない
        })),
      });
    } else if (decision === 'deny') {
      entry.finish({ behavior: 'deny', message: 'The user denied this action.' });
    } else {
      throw new Error(`unknown decision ${decision}`);
    }
  }

  async interrupt() {
    if (!this.query || !this.inTurn) return;
    this.interrupting = true;
    for (const entry of [...this.pending.values()]) {
      entry.finish({ behavior: 'deny', message: 'Interrupted', interrupt: true });
    }
    await this.query.interrupt();
  }

  async close() {
    for (const entry of [...this.pending.values()]) {
      entry.finish({ behavior: 'deny', message: 'Closed', interrupt: true });
    }
    this.inputClosed = true;
    this.inputWaiter?.();
    const stream = this.query;
    this.query = null;
    this.inTurn = false;
    try {
      stream?.close();
    } catch {
      // すでに終わっている
    }
    await this.reader?.catch(() => {});
  }

  async shutdown() {
    await this.close();
  }
}
