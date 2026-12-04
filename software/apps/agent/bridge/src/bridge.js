// クライアントからの行を、Claude Code / Codex のバックエンドに振り分ける（仕様は ../protocol.md）

import { clip, PROTOCOL_VERSION } from './protocol.js';

export class Bridge {
  /**
   * @param {(event: object) => void} emit
   * @param {Record<string, object>} backends agent の名前 → バックエンド
   */
  constructor(emit, backends) {
    this.emit = emit;
    this.backends = backends;
    this.current = null; // 開いているセッションのバックエンド
  }

  #backend(agent) {
    const backend = this.backends[agent];
    if (!backend) throw new Error(`unknown agent ${agent}`);
    return backend;
  }

  #open() {
    if (!this.current) throw new Error('no open session');
    return this.current;
  }

  /** クライアントからの 1 行を処理する。失敗は error のイベントで返す */
  async handle(request) {
    try {
      await this.#dispatch(request);
    } catch (error) {
      this.emit({ ev: 'error', op: request?.op ?? '', message: clip(String(error?.message ?? error)) });
    }
  }

  async #dispatch(request) {
    switch (request?.op) {
      case 'hello':
        this.emit({ ev: 'ready', v: PROTOCOL_VERSION, agents: Object.keys(this.backends), cwd: process.cwd() });
        break;
      case 'list': {
        const limit = Math.min(Math.max(Number(request.limit) || 20, 1), 50);
        const items = await this.#backend(request.agent).list(limit);
        this.emit({ ev: 'sessions', agent: request.agent, items });
        break;
      }
      case 'open': {
        const backend = this.#backend(request.agent);
        if (this.current) await this.current.close();
        this.current = null;
        const opened = await backend.open({ session: request.session ?? null, cwd: request.cwd ?? null });
        this.current = backend;
        this.emit({ ev: 'opened', agent: request.agent, session: opened.session, cwd: opened.cwd, model: opened.model });
        for (const item of opened.history) this.emit({ ev: 'history', ...item });
        this.emit({ ev: 'history_end' });
        break;
      }
      case 'send':
        if (typeof request.text !== 'string' || !request.text.trim()) throw new Error('empty text');
        this.#open().send(request.text);
        break;
      case 'approve':
        this.#open().approve(String(request.id), request.decision);
        break;
      case 'interrupt':
        await this.#open().interrupt();
        break;
      case 'close':
        if (this.current) await this.current.close();
        this.current = null;
        this.emit({ ev: 'closed' });
        break;
      default:
        throw new Error(`unknown op ${request?.op}`);
    }
  }

  async shutdown() {
    await Promise.all(Object.values(this.backends).map((backend) => backend.shutdown().catch(() => {})));
  }
}
