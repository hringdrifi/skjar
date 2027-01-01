// 1 台の SKJÁR：CM0 とのセッション（transport.js）と、Companion の Surface（satellite.js）か OpenDeck の機器
// （opendeck.js）をつなぐ。
//
// ボタンの状態は「今あるべき姿」と「送った姿」を持ち、違うところだけを送る。続けて変わったら最後の姿だけが
// 残るので、UART が遅くても古い状態がたまらない。画像は、急ぎの行が何もないときに少しずつ送る

import { ImageStore } from './images.js';
import { Prefetcher } from './prefetch.js';
import { SatelliteClient } from './satellite.js';
import { Transport } from './transport.js';
import { ImageServer, localAddressFor } from './wifi.js';

const CHUNK_BYTES = 111; // base64url で 148 文字。いちばん長い C の行が 192 バイトに収まる
const TEXT_BYTES = 240;
const TEXT_PART_BYTES = 96;
/** 1 分に、これだけ新しい絵になったボタンは、よく変わるとみなす */
const DYNAMIC_COUNT = 3;
const DYNAMIC_WINDOW_MS = 60000;
const DYNAMIC_USB_MS = 1000;
const DYNAMIC_WIFI_MS = 250;
/** CM0 が切れても、少しの間は Surface を残す（ケーブルの抜き差しで Companion の登録を出し入れしない） */
const SURFACE_GRACE_MS = 5000;

const BLANK = Object.freeze({ pressed: false, bg: '000000', fg: 'FFFFFF', text: '', image: null, page: null });

/** UTF-8 で limit バイトまでに切る（文字の途中では切らない） */
export function clipUtf8(text, limit) {
  const data = Buffer.from(text, 'utf8');
  if (data.length <= limit) return data;
  let end = limit;
  while (end > 0 && (data[end] & 0xc0) === 0x80) end--;
  return data.subarray(0, end);
}

export class Deck {
  #options;
  #log;
  #transport;
  #images = new ImageStore();
  #client = null;
  #prefetch = null;
  #server = null;
  #info = null;
  #graceTimer = null;

  #keys = []; // 今あるべき姿
  #sent = []; // 送った姿：{ look, text, image, page }
  #dynamic = []; // { pending, last }：よく変わる画像を、先に届けている
  #changes = new Map(); // ボタンの場所 → { ids, times }
  #slots = new Map(); // S、W、O：今の値と、送った値
  #urgent = [];
  #queries = [];
  #asked = new Set(); // Q を送って、まだ Y が来ていない
  #has = new Set(); // CM0 が持っている
  #missing = new Set(); // CM0 が持っていないと言った
  #wanted = new Map(); // N で頼まれた画像 → 次に送る位置
  #transfer = null; // { id, png, ref }
  #ref = 0;
  #pressed = new Set();
  #page = 0;
  #pending = false;

  /**
   * @param {(body: string) => void} write
   * @param {{host: string, port: number, wifi: boolean, syncPages: number, version: string,
   *          createClient?: Function}} options createClient：Companion のほかにつなぐとき（opendeck.js）
   */
  constructor(write, options, log = () => {}) {
    this.#options = options;
    this.#log = log;
    this.#transport = new Transport(write, {
      open: (info) => this.#opened(info),
      close: (reason) => this.#closed(reason),
      message: (msg) => this.#message(msg),
      next: (bulk) => this.#next(bulk),
      log,
    });
  }

  receive(body) {
    this.#transport.receive(body, Date.now());
  }

  /** 50 ms ごとくらいに呼ぶ */
  tick() {
    const now = Date.now();
    if (this.#transport.isOpen) this.#prefetch?.tick(now);
    this.#transport.tick(now);
  }

  /** 線が切れた */
  disconnected(reason) {
    this.#transport.reset(reason);
  }

  shutdown() {
    this.#releaseAll();
    this.#transport.bye();
    clearTimeout(this.#graceTimer);
    this.#client?.stop();
    this.#client = null;
    this.#server?.stop();
  }

  #pump() {
    this.#transport.pump(Date.now());
  }

  // ---- CM0 とのセッション ----

  #opened(info) {
    clearTimeout(this.#graceTimer);
    this.#log(`SKJAR ${info.device}: ${info.cols} x ${info.rows} buttons`);
    const same = this.#info && this.#client
      && ['device', 'cols', 'rows', 'size'].every((name) => this.#info[name] === info[name]);
    if (!same) this.#newSurface(info);
    const count = info.cols * info.rows;
    this.#sent = Array.from({ length: count }, () => ({ look: '0,000000,FFFFFF,-', text: '', image: null, page: null }));
    this.#dynamic = Array.from({ length: count }, () => ({ pending: null, last: -Infinity }));
    this.#slots.clear();
    this.#urgent = [];
    this.#queries = [];
    for (const set of [this.#asked, this.#has, this.#missing, this.#wanted]) set.clear();
    this.#transfer = null;
    this.#updateStatus();
  }

  #newSurface(info) {
    this.#client?.removeAllListeners();
    this.#client?.stop();
    this.#info = info;
    this.#page = 0;
    this.#keys = Array.from({ length: info.cols * info.rows }, () => BLANK);
    this.#changes.clear();
    const create = this.#options.createClient ?? ((...args) => new SatelliteClient(...args));
    const client = create({
      host: this.#options.host,
      port: this.#options.port,
      deviceId: `skjar:${info.device}`,
      name: `SKJAR ${info.device.slice(0, 4)}`,
      version: this.#options.version,
      cols: info.cols,
      rows: info.rows,
      size: info.size,
    }, this.#images, this.#log);
    this.#client = client;
    this.#prefetch = new Prefetcher(client, info, (image) => this.#query(image),
      () => this.#asked.size > 0 || this.#queries.length > 0 || this.#wanted.size > 0);

    client.on('ready', () => {
      this.#log('the surface is ready');
      this.#pending = false;
      this.#prefetch.available = true;
      this.#updateStatus();
      if (this.#server?.active) this.#syncAll();
    });
    client.on('lost', (reason) => {
      this.#log(`the surface is gone (${reason})`);
      this.#pressed.clear(); // Companion の側では、Surface が消えたときに離される
      this.#prefetch.reset();
      this.#updateStatus();
    });
    client.on('pending', () => {
      this.#pending = true;
      this.#updateStatus();
    });
    client.on('key', (key, state) => this.#keyState(key, state));
    client.on('clear', () => {
      this.#keys.fill(BLANK);
      this.#pump();
    });
    client.on('sub', (id, image) => {
      this.#prefetch.received(id, image);
      this.#pump();
    });
    client.on('subsUnavailable', (message) => {
      if (!this.#prefetch.available) return;
      this.#prefetch.available = false;
      this.#prefetch.reset();
      this.#log(`Companion: hidden pages are not prefetched (${message}). `
        + 'Turn on button subscriptions in Companion (Settings > Satellite) to allow it');
    });
    client.start();
  }

  #closed(reason) {
    this.#log(`SKJAR: disconnected (${reason})`);
    this.#releaseAll();
    this.#server?.stop();
    this.#server = null;
    clearTimeout(this.#graceTimer);
    this.#graceTimer = setTimeout(() => {
      this.#client?.stop();
      this.#client = null;
    }, SURFACE_GRACE_MS);
    this.#graceTimer.unref?.();
  }

  #releaseAll() {
    for (const key of this.#pressed) this.#client?.press(key, false);
    this.#pressed.clear();
  }

  #updateStatus() {
    const state = this.#client?.ready ? 1 : this.#pending ? 2 : 0;
    this.#slot('S', `S,${state},${this.#page},${this.#client?.canChangePage ? 1 : 0}`);
    this.#pump();
  }

  #slot(name, value) {
    const slot = this.#slots.get(name);
    if (slot) slot.value = value;
    else this.#slots.set(name, { value, sent: null });
  }

  // ---- Companion から ----

  #keyState(key, state) {
    const now = Date.now();
    if (state.image) this.#noteImage(this.#place(key, state), state.image, now);
    this.#keys[key] = state;
    if (state.page && state.page !== this.#page) {
      this.#page = state.page;
      this.#updateStatus();
      this.#prefetch.request([state.page + 1, state.page - 1], now);
    }
    this.#pump();
  }

  #place(key, state) {
    return `${state.page ?? '-'}/${key}`;
  }

  /** 新しい絵になった回数を数える。押す前と後のように、前にもあった絵に戻るのは数えない */
  #noteImage(place, image, now) {
    let entry = this.#changes.get(place);
    if (!entry) this.#changes.set(place, (entry = { ids: new Set(), times: [] }));
    if (entry.ids.has(image)) return;
    entry.ids.add(image);
    if (entry.ids.size > 64) entry.ids.delete(entry.ids.values().next().value);
    if (entry.ids.size > 1) entry.times.push(now);
  }

  #isDynamic(place, now) {
    const entry = this.#changes.get(place);
    if (!entry) return false;
    while (entry.times.length && now - entry.times[0] > DYNAMIC_WINDOW_MS) entry.times.shift();
    return entry.times.length >= DYNAMIC_COUNT;
  }

  // ---- CM0 から ----

  #message(msg) {
    const [kind, ...f] = msg.split(',');
    switch (kind) {
      case 'E': {
        const key = Number(f[0]);
        if (!(key >= 0 && key < this.#keys.length) || !this.#client?.ready) break;
        const down = f[1] === '1';
        if (down === this.#pressed.has(key)) break;
        if (down) this.#pressed.add(key);
        else this.#pressed.delete(key);
        this.#client.press(key, down);
        break;
      }
      case 'G':
        this.#client?.changePage(f[0] === '1');
        break;
      case 'N':
        this.#needed(f[0], Number(f[1]) || 0);
        break;
      case 'Y':
        this.#delivered(f[0]);
        break;
      case 'V':
        this.#wifiAddress(f[0] ?? '');
        break;
      case 'M':
        this.#syncAll(true);
        break;
      default:
        break;
    }
  }

  #needed(id, offset) {
    const png = this.#images.get(id);
    this.#has.delete(id);
    this.#missing.add(id);
    if (this.#transfer?.id === id) this.#transfer = null;
    if (!png) {
      this.#wanted.delete(id);
      this.#asked.delete(id);
      this.#urgent.push(`U,${id}`);
      for (const d of this.#dynamic) if (d.pending === id) d.pending = null;
      return;
    }
    this.#wanted.set(id, offset >= 0 && offset < png.length ? offset : 0);
  }

  #delivered(id) {
    if (this.#has.size > 10000) this.#has.clear(); // 忘れても、聞き直すだけ
    this.#has.add(id);
    this.#missing.delete(id);
    this.#wanted.delete(id);
    this.#asked.delete(id);
    if (this.#transfer?.id === id) this.#transfer = null;
    const now = Date.now();
    this.#dynamic.forEach((d, key) => {
      if (d.pending !== id) return;
      d.pending = null;
      d.last = now;
      this.#sent[key].image = id; // 次の K で、この画像に切り替わる
    });
  }

  #query(id, dynamic = false) {
    if (this.#has.has(id) || this.#asked.has(id)) return;
    this.#asked.add(id);
    this.#queries.push(`Q,${id},${dynamic ? 2 : 0}`);
  }

  // ---- Wi-Fi ----

  async #wifiAddress(remote) {
    this.#server?.stop();
    this.#server = null;
    if (!this.#options.wifi) return;
    const address = remote && localAddressFor(remote);
    if (!address) {
      this.#slot('W', 'W');
      if (remote) this.#log(`Wi-Fi: no address of this PC is on the same network as ${remote}, using USB`);
      return;
    }
    const server = new ImageServer(this.#images);
    this.#server = server;
    try {
      const offer = await server.start(address, remote.split('/')[0]);
      if (this.#server !== server) {
        server.stop();
        return;
      }
      server.active = true;
      this.#log(`Wi-Fi: serving images to ${remote.split('/')[0]} on ${offer.address}:${offer.port}`);
      this.#slot('W', `W,${offer.address},${offer.port},${offer.key}`);
      this.#syncAll();
    } catch (error) {
      this.#log(`Wi-Fi: cannot listen on ${address}: ${error.message}`);
      if (this.#server === server) this.#server = null;
    }
    this.#pump();
  }

  #syncAll(force = false) {
    const pages = Array.from({ length: this.#options.syncPages }, (_, i) => i + 1);
    this.#prefetch?.request(pages, Date.now(), force);
  }

  // ---- 送るもの ----

  #next(bulk) {
    const progress = this.#prefetch?.progress ?? { done: 0, total: 0 };
    this.#slot('O', `O,${progress.done},${progress.total}`);
    for (const slot of this.#slots.values()) {
      if (slot.value === slot.sent) continue;
      slot.sent = slot.value;
      return slot.value;
    }
    if (this.#urgent.length) return this.#urgent.shift();
    return this.#nextKey() ?? this.#queries.shift() ?? (bulk ? this.#nextChunk() : null);
  }

  #nextKey() {
    const now = Date.now();
    for (let key = 0; key < this.#keys.length; key++) {
      const state = this.#keys[key];
      const sent = this.#sent[key];
      const moving = this.#dynamic[key];
      const dynamic = state.image !== null && this.#isDynamic(this.#place(key, state), now);
      let image = state.image;
      if (dynamic && sent.image && sent.page === state.page && image !== sent.image && !this.#has.has(image)) {
        // 前の絵のまま、先に新しい画像を届ける。届け終わるまでは、もっと新しい絵が来ても替えない（いつまでも出ないのを防ぐ）
        const interval = this.#server?.active ? DYNAMIC_WIFI_MS : DYNAMIC_USB_MS;
        if (!moving.pending && now - moving.last >= interval) {
          moving.pending = image;
          this.#query(image, true);
        }
        image = sent.image;
      } else {
        moving.pending = null;
      }
      const look = `${(state.pressed ? 1 : 0) | (dynamic ? 2 : 0)},${state.bg},${state.fg},${image ?? '-'}`;
      if (look !== sent.look) {
        if (!sent.look.endsWith(`,${image ?? '-'}`)) sent.text = ''; // CM0 も、画像が替わったら字を消す
        sent.look = look;
        sent.image = image;
        sent.page = state.page;
        return `K,${key},${look}`;
      }
    }
    // 字は、画像が出せないボタンにだけ要る
    for (let key = 0; key < this.#keys.length; key++) {
      const { text, image } = this.#keys[key];
      const sent = this.#sent[key];
      if (text === sent.text || (image && !this.#missing.has(image))) continue;
      const data = clipUtf8(text, TEXT_BYTES);
      const parts = Math.max(1, Math.ceil(data.length / TEXT_PART_BYTES));
      for (let i = 1; i < parts; i++) this.#urgent.push(this.#textPart(key, data, i, parts));
      sent.text = text;
      return this.#textPart(key, data, 0, parts);
    }
    return null;
  }

  #textPart(key, data, index, parts) {
    const part = data.subarray(index * TEXT_PART_BYTES, (index + 1) * TEXT_PART_BYTES);
    return `T,${key},${index},${parts},${part.toString('base64url')}`;
  }

  /** 次に送る画像：いま出ているページのもの（左上から）、よく変わるもの、そのほか（頼まれた順） */
  #pickImage() {
    if (!this.#wanted.size) return null;
    for (const { image } of this.#keys) if (image && this.#wanted.has(image)) return image;
    for (const { pending } of this.#dynamic) if (pending && this.#wanted.has(pending)) return pending;
    return this.#wanted.keys().next().value;
  }

  #nextChunk() {
    const id = this.#pickImage();
    if (!id) return null;
    if (this.#transfer?.id !== id) {
      const png = this.#images.get(id);
      if (!png) {
        this.#wanted.delete(id);
        return `U,${id}`;
      }
      this.#ref = (this.#ref + 1) & 0xff;
      this.#transfer = { id, png, ref: this.#ref };
      return `I,${this.#ref},${id},${png.length},${this.#wanted.get(id)}`;
    }
    const { png, ref } = this.#transfer;
    const offset = this.#wanted.get(id);
    const data = png.subarray(offset, offset + CHUNK_BYTES);
    if (offset + data.length >= png.length) {
      this.#wanted.delete(id); // 送り終えた。揃えば Y、壊れていれば、また N が来る
      this.#transfer = null;
    } else {
      this.#wanted.set(id, offset + data.length);
    }
    return `C,${ref},${offset},${data.toString('base64url')}`;
  }
}
