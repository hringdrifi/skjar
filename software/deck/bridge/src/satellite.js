// Bitfocus Companion の Satellite API のクライアント（https://companion.free/for-developers/Satellite-API/）。
// 1 つの SKJÁR につき 1 本つなぎ、独立した Surface として登録する。
//
// 仕様書にないが、Companion の実装（companion/lib/Service/Satellite、v5.1）に合わせたこと：
// - 5 秒何も送らないと切られる（PING を 2 秒ごとに送る）
// - 値の中の " と \ は、\ を前に付けて書く
// - 同じ DEVICEID がほかの接続にあると、エラーはそちらの接続に届き、こちらには何も返らない（送り直して待つ）

import { EventEmitter } from 'node:events';
import net from 'node:net';

const PING_MS = 2000;
const SILENCE_MS = 7000;
const RETRY_MIN_MS = 1000;
const RETRY_MAX_MS = 10000;
const ADD_RETRY_MS = 5000;
const LINE_MAX = 4 * 1024 * 1024;
/** Companion に覚えておいてもらう画像の量。RGBA で数えるので、PNG の置き場（ImageStore の 64 MB）より必ず小さくなる */
const CACHE_BYTES = 48 * 1024 * 1024;

export function parseParameters(text) {
  const words = [''];
  let quoted = false;
  for (let i = 0; i < text.length; i++) {
    const c = text[i];
    if (c === '\\') words[words.length - 1] += text[++i] ?? '';
    else if (c === '"') quoted = !quoted;
    else if (c === ' ' && !quoted) words.push('');
    else words[words.length - 1] += c;
  }
  const out = new Map();
  for (const word of words) {
    if (!word) continue;
    const at = word.indexOf('=');
    if (at < 0) out.set(word, true);
    else out.set(word.slice(0, at), word.slice(at + 1));
  }
  return out;
}

export function formatMessage(command, args = {}) {
  const words = Object.entries(args).map(([key, value]) => {
    if (typeof value === 'boolean') return `${key}=${value ? 1 : 0}`;
    if (typeof value === 'number') return `${key}=${value}`;
    return `${key}="${String(value).replace(/[\r\n]/g, ' ').replace(/[\\"]/g, (c) => `\\${c}`)}"`;
  });
  return `${[command, ...words].join(' ')}\n`;
}

const truthy = (value) => value === true || value === '1' || String(value).toLowerCase() === 'true';

/** a >= b か（1.10.0 の形） */
export function versionAtLeast(a, b) {
  const x = String(a).split('.').map((n) => parseInt(n, 10) || 0);
  const y = b.split('.').map(Number);
  for (let i = 0; i < 3; i++) if ((x[i] ?? 0) !== (y[i] ?? 0)) return (x[i] ?? 0) > (y[i] ?? 0);
  return true;
}

function hexColour(value, fallback) {
  return /^#[0-9a-f]{6}$/i.test(value ?? '') ? value.slice(1).toUpperCase() : fallback;
}

/**
 * 出来事：
 *   ready()                    Surface が使えるようになった
 *   lost(reason)               使えなくなった（自動でつなぎ直す）
 *   pending()                  Companion の承認を待っている
 *   key(key, state)            ボタンの状態。state は { pressed, bg, fg, text, image, page }
 *   clear()                    すべてのボタンを消す
 *   sub(id, image)             購読したボタンの画像
 *   subsUnavailable(message)   購読が使えない
 */
export class SatelliteClient extends EventEmitter {
  #options;
  #images;
  #log;
  #socket = null;
  #timer = null;
  #retryTimer = null;
  #retryMs = RETRY_MIN_MS;
  #buffer = '';
  #lastRx = 0;
  #lastPing = 0;
  #lastAdd = 0;
  #api = null;
  #caps = null;
  #state = 'closed'; // closed、greeting、adding、ready
  #bitmapIds = new Map(); // Companion の BITMAP_ID → 自分の画像の id（この接続の間だけ）
  #stopped = false;
  #refused = '';

  /**
   * @param {{host: string, port: number, deviceId: string, name: string, cols: number, rows: number, size: number,
   *          version: string}} options
   * @param {import('./images.js').ImageStore} images
   */
  constructor(options, images, log = () => {}) {
    super();
    this.#options = options;
    this.#images = images;
    this.#log = log;
  }

  get ready() {
    return this.#state === 'ready';
  }

  get canChangePage() {
    return this.ready && versionAtLeast(this.#api, '1.10.0');
  }

  get canSubscribe() {
    return this.ready && truthy(this.#caps?.get('SUBSCRIPTIONS'));
  }

  start() {
    this.#stopped = false;
    this.#connect();
  }

  stop() {
    this.#stopped = true;
    clearTimeout(this.#retryTimer);
    if (this.#socket && !this.#socket.destroyed) {
      this.#socket.end('QUIT\n');
      this.#socket.destroySoon();
    }
    this.#closed('stopped');
  }

  #connect() {
    const socket = net.connect({ host: this.#options.host, port: this.#options.port });
    this.#socket = socket;
    this.#state = 'greeting';
    this.#buffer = '';
    this.#api = null;
    this.#caps = null;
    this.#bitmapIds.clear();
    this.#lastRx = this.#lastPing = Date.now();
    socket.setNoDelay(true);
    socket.setEncoding('utf8');
    socket.on('data', (data) => {
      if (socket === this.#socket) this.#receive(data);
    });
    socket.on('error', (error) => {
      if (socket === this.#socket) this.#log(`Companion: ${error.code ?? error.message}`, true);
    });
    socket.on('close', () => {
      if (socket === this.#socket) this.#closed(this.#refused || 'the connection was closed');
    });
    this.#timer = setInterval(() => this.#tick(), 500);
  }

  #closed(reason) {
    const wasReady = this.#state === 'ready';
    clearInterval(this.#timer);
    this.#state = 'closed';
    this.#socket = null;
    if (wasReady) {
      this.#retryMs = RETRY_MIN_MS;
      this.emit('lost', reason);
    }
    if (this.#stopped) return;
    this.#retryTimer = setTimeout(() => this.#connect(), this.#retryMs);
    this.#retryMs = Math.min(this.#retryMs * 2, RETRY_MAX_MS);
  }

  #tick() {
    const now = Date.now();
    if (now - this.#lastRx > SILENCE_MS) {
      this.#refused = 'Companion stopped answering';
      this.#socket?.destroy();
      return;
    }
    if (this.#socket?.readyState !== 'open') return;
    if (now - this.#lastPing >= PING_MS) {
      this.#lastPing = now;
      this.#socket.write(`PING ${now}\n`);
    }
    if (this.#state === 'adding' && now - this.#lastAdd >= ADD_RETRY_MS) this.#addDevice();
  }

  #send(command, args) {
    if (this.#socket?.readyState === 'open') this.#socket.write(formatMessage(command, args));
  }

  #receive(data) {
    this.#lastRx = Date.now();
    this.#buffer += data;
    let at;
    while ((at = this.#buffer.indexOf('\n')) >= 0) {
      const line = this.#buffer.slice(0, at).replace(/\r$/, '');
      this.#buffer = this.#buffer.slice(at + 1);
      this.#line(line);
      if (this.#state === 'closed') return;
    }
    if (this.#buffer.length > LINE_MAX) this.#socket?.destroy();
  }

  #line(line) {
    const at = line.indexOf(' ');
    const command = (at < 0 ? line : line.slice(0, at)).toUpperCase();
    const rest = at < 0 ? '' : line.slice(at + 1);
    if (command === 'PING') {
      this.#socket?.write(`PONG ${rest}\n`);
      return;
    }
    if (command === 'PONG') return;
    const args = parseParameters(rest);
    const error = args.has('ERROR') ? String(args.get('MESSAGE') ?? 'error') : null;
    const mine = !args.has('DEVICEID') || args.get('DEVICEID') === this.#options.deviceId;

    switch (command) {
      case 'BEGIN':
        this.#api = String(args.get('ApiVersion') ?? '1.0.0');
        this.#log(`Companion ${args.get('CompanionVersion') ?? '?'} (Satellite API ${this.#api})`);
        if (!versionAtLeast(this.#api, '1.10.0')) this.#greeted(new Map());
        break;
      case 'CAPS':
        if (this.#state === 'greeting') this.#greeted(args);
        break;
      case 'ADD-DEVICE':
        if (mine) this.#added(error);
        break;
      case 'KEY-STATE':
        if (mine && this.ready) this.#keyState(args);
        break;
      case 'KEYS-CLEAR':
        if (mine && this.ready) this.emit('clear');
        break;
      case 'SUB-STATE':
        if (this.ready) this.emit('sub', String(args.get('SUBID')), this.#image(args));
        break;
      case 'ADD-SUB':
        if (error) this.emit('subsUnavailable', error);
        break;
      case 'BITMAP-EVICT':
        if (truthy(args.get('ALL'))) this.#bitmapIds.clear();
        else for (const id of String(args.get('BITMAP_IDS') ?? '').split(',')) this.#bitmapIds.delete(id);
        break;
      default: // BRIGHTNESS、VARIABLE-VALUE、OK の答えなど
        if (error) this.#log(`Companion: ${command}: ${error}`);
        break;
    }
  }

  #greeted(caps) {
    this.#caps = caps;
    const encryption = caps.get('ENCRYPTION');
    if (typeof encryption === 'string' && !encryption.split(',').includes('plaintext')) {
      this.#log('Companion only accepts encrypted Satellite connections, which this bridge does not support. '
        + 'Allow unencrypted connections in Companion (Settings > Satellite)');
    }
    if (versionAtLeast(this.#api, '1.18.0')) {
      this.#send('CLIENT-INFO', { NAME: this.#options.name, APP_NAME: 'skjar-deck-bridge', APP_VERSION: this.#options.version });
    }
    if (truthy(caps.get('BITMAP_CACHE'))) this.#send('BITMAP-CACHE', { BYTES: CACHE_BYTES });
    this.#state = 'adding';
    this.#addDevice();
  }

  /** 画像の頼み方。PNG がなければ、生の RGB（ブリッジが PNG にする） */
  #bitmapFormat() {
    const formats = String(this.#caps?.get('BITMAP_FORMATS') ?? 'rgb').split(',');
    return formats.includes('png') ? { BITMAP_FORMAT: 'png' } : {};
  }

  #addDevice() {
    this.#lastAdd = Date.now();
    const { deviceId, name, cols, rows, size } = this.#options;
    const since = (version, args) => (versionAtLeast(this.#api, version) ? args : {});
    this.#send('ADD-DEVICE', {
      DEVICEID: deviceId,
      PRODUCT_NAME: 'SKJAR Deck',
      KEYS_TOTAL: cols * rows,
      KEYS_PER_ROW: cols,
      BITMAPS: size,
      COLORS: 'hex',
      TEXT: true,
      ...since('1.7.0', { BRIGHTNESS: false }),
      ...since('1.10.0', { SERIAL: deviceId, SERIAL_IS_UNIQUE: true, CAN_CHANGE_PAGE: 'Page buttons on the SKJAR screen' }),
      ...since('1.18.0', { DEFAULT_NAME: name }),
      ...this.#bitmapFormat(),
    });
  }

  #added(error) {
    if (this.#state !== 'adding') return;
    if (error && !/already added/i.test(error)) {
      if (error !== this.#refused) this.#log(`Companion refused the surface: ${error}`);
      this.#refused = error;
      if (/approval/i.test(error)) this.emit('pending');
      return; // ADD_RETRY_MS ごとに頼み直す
    }
    this.#refused = '';
    this.#state = 'ready';
    this.#retryMs = RETRY_MIN_MS;
    this.emit('ready');
  }

  /** BITMAP / BITMAP_ID から、自分の画像の id を求める */
  #image(args) {
    const theirs = args.get('BITMAP_ID');
    const bitmap = args.get('BITMAP');
    if (typeof bitmap === 'string') {
      const id = this.#images.addBitmap(bitmap, this.#options.size);
      if (id && typeof theirs === 'string') this.#bitmapIds.set(theirs, id);
      return id;
    }
    const id = typeof theirs === 'string' ? this.#bitmapIds.get(theirs) : undefined;
    return id && this.#images.get(id) ? id : null;
  }

  #keyState(args) {
    const { cols, rows } = this.#options;
    const raw = String(args.get('KEY') ?? '');
    const slash = /^(\d+)\/(\d+)$/.exec(raw);
    const key = slash ? Number(slash[1]) * cols + Number(slash[2]) : /^\d+$/.test(raw) ? Number(raw) : -1;
    if (key < 0 || key >= cols * rows) return;
    const type = args.get('TYPE');
    let text = Buffer.from(String(args.get('TEXT') ?? ''), 'base64').toString('utf8').replace(/\\n/g, '\n');
    if (!text) text = { PAGEUP: 'Page +', PAGEDOWN: 'Page -', PAGENUM: 'Page' }[type] ?? '';
    const page = /^(\d+)\//.exec(String(args.get('LOCATION') ?? ''));
    this.emit('key', key, {
      pressed: truthy(args.get('PRESSED')),
      bg: hexColour(args.get('COLOR'), '000000'),
      fg: hexColour(args.get('TEXTCOLOR'), 'FFFFFF'),
      text,
      image: this.#image(args),
      page: page ? Number(page[1]) : null,
    });
  }

  press(key, pressed) {
    if (this.ready) this.#send('KEY-PRESS', { DEVICEID: this.#options.deviceId, KEY: key, PRESSED: pressed });
  }

  changePage(forward) {
    if (this.canChangePage) this.#send('CHANGE-PAGE', { DEVICEID: this.#options.deviceId, DIRECTION: forward });
  }

  subscribe(id, page, row, column) {
    this.#send('ADD-SUB', {
      SUBID: id,
      LOCATION: `${page}/${row}/${column}`,
      BITMAP: this.#options.size,
      ...this.#bitmapFormat(),
    });
  }

  unsubscribe(id) {
    this.#send('REMOVE-SUB', { SUBID: id });
  }
}
