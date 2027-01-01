// CM0 とのセッションと、届くことの保証（../../protocol.md の 2 章）。PC の側（H を送る側）

import { randomInt } from 'node:crypto';

export const PROTOCOL_VERSION = 1;
export const WINDOW = 8; // 途中に置ける行
export const BULK_WINDOW = 4; // 画像の行は、途中の行がこれより少ないときだけ出す
const RESEND_MS = 300;
const STALL_MS = 1500;
const TIMEOUT_MS = 3000;
const PERIOD_MS = 1000;

export class Transport {
  #write;
  #handlers;
  #sid = 0;
  #open = false;
  #outstanding = []; // { seq, msg, first, sent }
  #nextSeq = 0;
  #expected = 0;
  #ackPending = false;
  #duplicateAcks = 0;
  #lastRx = 0;
  #lastPeriodic = -Infinity;
  #versionWarned = false;

  /**
   * @param {(body: string) => void} write 行の中身を送る
   * @param {{open: (info: object) => void, close: (reason: string) => void, message: (msg: string) => void,
   *          next: (bulkAllowed: boolean) => string | null, log?: (text: string) => void}} handlers
   *   next：送るものがあれば 1 つ返す。急ぎのものから。bulkAllowed が偽なら、画像の行は返さない
   */
  constructor(write, handlers) {
    this.#write = write;
    this.#handlers = handlers;
    this.#newSession();
  }

  get isOpen() {
    return this.#open;
  }

  get sid() {
    return this.#sid;
  }

  #newSession() {
    let sid;
    do sid = randomInt(1, 65536);
    while (sid === this.#sid);
    this.#sid = sid;
    this.#outstanding = [];
    this.#nextSeq = 0;
    this.#expected = 0;
    this.#ackPending = false;
    this.#duplicateAcks = 0;
    this.#lastPeriodic = -Infinity;
  }

  /** セッションを切って、始め直す */
  reset(reason) {
    const wasOpen = this.#open;
    this.#open = false;
    this.#newSession();
    if (wasOpen) this.#handlers.close(reason);
  }

  /** 終わることを知らせる（ブリッジを閉じるとき） */
  bye() {
    if (this.#open) this.#write(`B,${this.#sid}`);
    this.reset('bye');
  }

  receive(body, now) {
    const [kind, ...fields] = body.split(',');
    if (kind === 'R') {
      if (this.#open && Number(fields[0]) === this.#sid) this.reset('the app does not know this session');
      return;
    }
    if (kind === 'h') {
      this.#hello(fields, now);
      return;
    }
    if (!this.#open || Number(fields[0]) !== this.#sid) return;
    this.#lastRx = now;
    switch (kind) {
      case 'D': {
        this.#acked(Number(fields[2]), now, false);
        if (Number(fields[1]) === this.#expected) {
          this.#expected = (this.#expected + 1) & 0xff;
          this.#ackPending = true;
          this.#handlers.message(fields.slice(3).join(','));
        } else {
          this.#ackPending = true; // 飛んだか、もう受け取ったもの。次に欲しい番号を知らせ直す
        }
        break;
      }
      case 'A':
        this.#acked(Number(fields[1]), now, true);
        break;
      case 'B':
        this.reset('the app was closed');
        return;
      default: // P と、知らないもの
        break;
    }
    this.pump(now);
  }

  #hello(fields, now) {
    const [version, sid, device, cols, rows, size] = fields;
    if (Number(sid) !== this.#sid || this.#open) return;
    if (Number(version) !== PROTOCOL_VERSION) {
      if (!this.#versionWarned) this.#handlers.log?.(`the app speaks version ${version}, not ${PROTOCOL_VERSION}`);
      this.#versionWarned = true;
      return;
    }
    const info = { device, cols: Number(cols), rows: Number(rows), size: Number(size) };
    if (!/^[0-9a-f]{16}$/.test(device ?? '') || !(info.cols > 0 && info.rows > 0 && info.size >= 16)) return;
    this.#open = true;
    this.#lastRx = now;
    this.#handlers.open(info);
    this.pump(now);
  }

  #acked(ack, now, pure) {
    if (!Number.isInteger(ack)) return;
    const base = this.#outstanding.length ? this.#outstanding[0].seq : this.#nextSeq;
    const count = (ack - base) & 0xff;
    if (count > this.#outstanding.length) return; // 古い ack
    if (count > 0) {
      this.#outstanding.splice(0, count);
      this.#duplicateAcks = 0;
      // 残りの待ち時間は、ここから数え直す（列の後ろのものを、早く送り直しすぎない）
      for (const frame of this.#outstanding) frame.sent = Math.max(frame.sent, now - RESEND_MS / 2);
    } else if (pure && this.#outstanding.length && ++this.#duplicateAcks >= 2) {
      this.#duplicateAcks = 0;
      if (now - this.#outstanding[0].sent > 60) this.#resend(now);
    }
  }

  #frame(frame) {
    this.#write(`D,${this.#sid},${frame.seq},${this.#expected},${frame.msg}`);
    this.#ackPending = false;
  }

  #resend(now) {
    for (const frame of this.#outstanding) {
      frame.sent = now;
      this.#frame(frame);
    }
  }

  /** 送れるだけ送る。新しく送るものができたときにも呼ぶ */
  pump(now) {
    while (this.#open && this.#outstanding.length < WINDOW) {
      const msg = this.#handlers.next(this.#outstanding.length < BULK_WINDOW);
      if (msg === null) break;
      const frame = { seq: this.#nextSeq, msg, first: now, sent: now };
      this.#nextSeq = (this.#nextSeq + 1) & 0xff;
      this.#outstanding.push(frame);
      this.#frame(frame);
    }
    if (this.#open && this.#ackPending) {
      this.#ackPending = false;
      this.#write(`A,${this.#sid},${this.#expected}`);
    }
  }

  /** 定期的に呼ぶ（50 ms ごとくらい） */
  tick(now) {
    if (this.#open) {
      if (now - this.#lastRx >= TIMEOUT_MS) {
        this.reset('no answer');
      } else if (this.#outstanding.length) {
        const oldest = this.#outstanding[0];
        if (now - oldest.first >= STALL_MS) this.reset('messages are not getting through');
        else if (now - oldest.sent >= RESEND_MS) this.#resend(now);
      }
    }
    if (now - this.#lastPeriodic >= PERIOD_MS) {
      this.#lastPeriodic = now;
      this.#write(this.#open ? `P,${this.#sid}` : `H,${PROTOCOL_VERSION},${this.#sid}`);
    }
    this.pump(now);
  }
}
