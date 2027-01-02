// テスト用の、にせの Companion（Satellite サーバー）と、にせの CM0（Deck タブの通信の側だけ）

import { createHash } from 'node:crypto';
import http from 'node:http';
import net from 'node:net';

import { formatMessage, parseParameters } from '../src/satellite.js';

export const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

export async function until(check, what = 'condition', ms = 5000) {
  const end = Date.now() + ms;
  for (;;) {
    const value = check();
    if (value) return value;
    if (Date.now() > end) throw new Error(`timeout: ${what}`);
    await sleep(5);
  }
}

export class FakeCompanion {
  received = [];
  sockets = new Set();
  subscriptions = true;
  bitmaps = new Map(); // "page/row/col" → BITMAP

  constructor({ api = '1.14.0', caps = { SUBSCRIPTIONS: true, BITMAP_FORMATS: 'rgb,png' }, addError = null } = {}) {
    Object.assign(this, { api, caps, addError });
  }

  async start(port = 0) {
    this.server = net.createServer((socket) => {
      this.sockets.add(socket);
      socket.on('close', () => this.sockets.delete(socket));
      socket.on('error', () => {});
      socket.write(`BEGIN CompanionVersion="5.1.5" ApiVersion="${this.api}"\n`);
      if (this.caps) socket.write(formatMessage('CAPS', this.caps));
      let buffer = '';
      socket.on('data', (data) => {
        buffer += data;
        const lines = buffer.split('\n');
        buffer = lines.pop();
        for (const line of lines) this.#line(socket, line);
      });
    });
    await new Promise((resolve) => this.server.listen(port, '127.0.0.1', resolve));
    this.port = this.server.address().port;
    return this;
  }

  #line(socket, line) {
    const [command] = line.split(' ', 1);
    const args = parseParameters(line.slice(command.length + 1));
    if (command === 'PING') {
      socket.write(`PONG ${line.slice(5)}\n`);
      return;
    }
    this.received.push({ command, args });
    if (command !== 'ADD-DEVICE') this.onCommand(command, args);
    if (command === 'ADD-DEVICE') {
      this.device = args.get('DEVICEID');
      socket.write(this.addError
        ? formatMessage('ADD-DEVICE ERROR', { DEVICEID: this.device, MESSAGE: this.addError })
        : formatMessage('ADD-DEVICE OK', { DEVICEID: this.device }));
      this.onCommand(command, args);
    } else if (command === 'ADD-SUB') {
      if (!this.subscriptions) {
        socket.write('ADD-SUB ERROR MESSAGE="Subscriptions not enabled"\n');
        return;
      }
      const bitmap = this.bitmaps.get(args.get('LOCATION'));
      socket.write(formatMessage('SUB-STATE', { SUBID: args.get('SUBID'), ...(bitmap ? { BITMAP: bitmap } : {}) }));
    }
  }

  /** 差し替えて、動きを足す（tools/fake-companion.js） */
  onCommand() {}

  all(command) {
    return this.received.filter((item) => item.command === command).map((item) => item.args);
  }

  key(key, { text = '', bg = '#102030', fg = '#FFFFFF', pressed = false, page = 1, cols = 12, ...rest } = {}) {
    this.send('KEY-STATE', {
      DEVICEID: this.device, KEY: key, LOCATION: `${page}/${Math.floor(key / cols)}/${key % cols}`, TYPE: 'BUTTON',
      PRESSED: pressed, COLOR: bg, TEXTCOLOR: fg, TEXT: Buffer.from(text).toString('base64'), ...rest,
    });
  }

  send(command, args) {
    for (const socket of this.sockets) socket.write(formatMessage(command, args));
  }

  drop() {
    for (const socket of this.sockets) socket.destroy();
  }

  async stop() {
    this.drop();
    await new Promise((resolve) => this.server.close(resolve));
  }
}

/** protocol.md のとおりに答える CM0。lose(line, 向き) が真の行は失われる */
export class FakeCm0 {
  sid = 0;
  expected = 0;
  seq = 0;
  outstanding = [];
  messages = [];
  keys = new Map();
  texts = new Map();
  images = new Map(); // id → PNG
  partial = new Map();
  refs = new Map();
  requested = new Set();
  autoNeed = true;

  constructor({ device = '0123456789abcdef', cols = 12, rows = 3, size = 136, lose = () => false } = {}) {
    Object.assign(this, { device, cols, rows, size, lose });
    this.timer = setInterval(() => {
      if (!this.sid) return;
      const now = Date.now();
      if (now - (this.lastP ?? 0) > 1000) {
        this.lastP = now;
        this.out(`P,${this.sid}`);
      }
      if (this.outstanding.length && now - this.sentAt > 300) this.resend();
    }, 20);
  }

  stop() {
    clearInterval(this.timer);
  }

  attach(deck) {
    this.deck = deck;
  }

  out(body) {
    if (body.length + 11 > 64) throw new Error(`CM0 line too long: ${body}`);
    if (!this.lose(body, 'up')) setImmediate(() => this.deck.receive(body));
  }

  resend() {
    this.sentAt = Date.now();
    this.outstanding.forEach(({ seq, msg }) => this.out(`D,${this.sid},${seq},${this.expected},${msg}`));
  }

  say(msg) {
    if (!this.outstanding.length) this.sentAt = Date.now();
    this.outstanding.push({ seq: this.seq, msg });
    this.out(`D,${this.sid},${this.seq},${this.expected},${msg}`);
    this.seq = (this.seq + 1) & 0xff;
  }

  ack(value) {
    const count = this.outstanding.length ? (value - this.outstanding[0].seq) & 0xff : 0;
    if (count && count <= this.outstanding.length) {
      this.outstanding.splice(0, count);
      this.sentAt = Date.now();
    }
  }

  receive(body) {
    if (this.lose(body, 'down')) return;
    const f = body.split(',');
    if (f[0] === 'H') {
      const sid = Number(f[2]);
      if (sid !== this.sid) {
        Object.assign(this, { sid, expected: 0, seq: 0, outstanding: [] });
        this.keys.clear();
        this.texts.clear();
        this.refs.clear();
        this.requested.clear();
      }
      this.out(`h,1,${sid},${this.device},${this.cols},${this.rows},${this.size}`);
      return;
    }
    if (Number(f[1]) !== this.sid) {
      if (f[0] === 'P' || f[0] === 'D') this.out(`R,${f[1]}`);
      return;
    }
    if (f[0] === 'A') this.ack(Number(f[2]));
    if (f[0] !== 'D') return;
    this.ack(Number(f[3]));
    if (Number(f[2]) === this.expected) {
      this.expected = (this.expected + 1) & 0xff;
      this.message(f.slice(4));
    }
    this.out(`A,${this.sid},${this.expected}`);
  }

  message(f) {
    this.messages.push(f.join(','));
    if (f[0] === 'K') {
      const [, key, flags, bg, fg, image] = f;
      if (this.keys.get(Number(key))?.image !== image) this.texts.delete(Number(key));
      this.keys.set(Number(key), { flags: Number(flags), bg, fg, image });
      if (image !== '-' && !this.images.has(image) && this.autoNeed) this.need(image);
    } else if (f[0] === 'T') {
      const parts = Number(f[2]) ? this.texts.get(Number(f[1])) : [];
      parts.push(Buffer.from(f[4], 'base64url'));
      this.texts.set(Number(f[1]), parts);
    } else if (f[0] === 'Q') {
      if (this.images.has(f[1])) this.say(`Y,${f[1]}`);
      else this.need(f[1]);
    } else if (f[0] === 'I') {
      this.refs.set(f[1], { id: f[2], length: Number(f[3]) });
    } else if (f[0] === 'C') {
      const { id, length } = this.refs.get(f[1]);
      const have = this.partial.get(id) ?? Buffer.alloc(0);
      if (Number(f[2]) !== have.length) throw new Error(`gap in ${id}: ${f[2]} != ${have.length}`);
      const data = Buffer.concat([have, Buffer.from(f[3], 'base64url')]);
      this.partial.set(id, data);
      if (data.length < length) return;
      this.partial.delete(id);
      this.requested.delete(id);
      const hash = createHash('sha256').update(data).digest().subarray(0, 16).toString('base64url');
      if (hash !== id) throw new Error('wrong hash');
      this.images.set(id, data);
      this.say(`Y,${id}`);
    }
  }

  need(id) {
    if (this.requested.has(id)) return;
    this.requested.add(id);
    this.say(`N,${id},${this.partial.get(id)?.length ?? 0}`);
  }

  text(key) {
    return Buffer.concat(this.texts.get(key) ?? []).toString('utf8');
  }
}

/** size × size の、seed で変わる絵の生の RGB（noise なら縮まない） */
export function picture(size, seed, noise = false) {
  const rgb = Buffer.alloc(size * size * 3);
  let state = seed * 7919 + 1;
  for (let i = 0; i < rgb.length; i++) {
    state = (Math.imul(state, 1103515245) + 12345) & 0x7fffffff;
    rgb[i] = noise ? state >> 16 : (Math.floor(i / 300) * seed) & 0xf0;
  }
  return rgb;
}

/** テスト用の、にせの OpenDeck（WebSocket サーバー）。プラグインは 1 つだけつながる */
export class FakeOpenDeck {
  received = [];

  async start(port = 0) {
    this.server = http.createServer();
    this.server.on('upgrade', (request, socket) => {
      const accept = createHash('sha1')
        .update(`${request.headers['sec-websocket-key']}258EAFA5-E914-47DA-95CA-C5AB0DC85B11`).digest('base64');
      socket.write('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n'
        + `Sec-WebSocket-Accept: ${accept}\r\n\r\n`);
      socket.on('error', () => {});
      this.socket = socket;
      let buffer = Buffer.alloc(0);
      socket.on('data', (data) => {
        buffer = Buffer.concat([buffer, data]);
        for (;;) {
          if (buffer.length < 6) return;
          let length = buffer[1] & 0x7f;
          let at = 2;
          if (length === 126) {
            length = buffer.readUInt16BE(2);
            at = 4;
          }
          if (buffer.length < at + 4 + length) return;
          const mask = buffer.subarray(at, at + 4);
          const body = Buffer.from(buffer.subarray(at + 4, at + 4 + length)).map((byte, i) => byte ^ mask[i & 3]);
          const opcode = buffer[0] & 15;
          buffer = buffer.subarray(at + 4 + length);
          if (opcode === 8) socket.end(Buffer.from([0x88, 0]));
          if (opcode !== 1) continue;
          const message = JSON.parse(body.toString('utf8'));
          this.received.push(message);
          this.onMessage(message);
        }
      });
    });
    await new Promise((resolve) => this.server.listen(port, '127.0.0.1', resolve));
    this.port = this.server.address().port;
    return this;
  }

  /** 差し替えて、動きを足す */
  onMessage() {}

  all(event) {
    return this.received.filter((message) => message.event === event).map((message) => message.payload);
  }

  send(message) {
    const body = Buffer.from(JSON.stringify(message));
    const head = body.length < 126 ? Buffer.from([0x81, body.length]) : Buffer.alloc(body.length < 65536 ? 4 : 10);
    if (head.length > 2) {
      head[0] = 0x81;
      head[1] = head.length === 4 ? 126 : 127;
      if (head.length === 4) head.writeUInt16BE(body.length, 2);
      else head.writeBigUInt64BE(BigInt(body.length), 2);
    }
    this.socket.write(Buffer.concat([head, body]));
  }

  image(device, position, jpeg) {
    const image = jpeg && `data:image/jpeg;base64,${jpeg.toString('base64')}`;
    this.send({ event: 'setImage', device, controller: 'Keypad', position, image });
  }

  async stop() {
    this.socket?.destroy();
    this.server.closeAllConnections();
    await new Promise((resolve) => this.server.close(resolve));
  }
}
