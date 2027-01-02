// OpenDeck の機器プラグインとしてのやり取り。satellite.js（Companion）の代わりに、Deck（deck.js）につながる。
//
// OpenDeck にはページがなく、プラグインからプロファイルを替えることもできない。そこで、1 ページを 1 台の機器として
// 登録し、いま見ているページの機器を SKJÁR に出す。段を増やした 1 台にすると、OpenDeck の画面で上の段が
// はみ出して、触れなくなる（2.14.4 で、12 × 8 の 1 段目にスクロールで届かない）

import { EventEmitter } from 'node:events';

import { encodePng } from './png.js';
import { decodeJpeg } from './jpeg.js';

/** 機器の id の先頭 2 文字。manifest.json の DeviceNamespace と同じ */
export const NAMESPACE = 'sj';
/** 押している間と離したあと、画像がこの間来なければ、最後のものを出す */
const SETTLE_MS = 150;
/** 色の刻み。JPEG のざらつきを均して、PNG を小さくする（UART が遅いため） */
const COLOUR_STEP = 8;

/** OpenDeck の画像（data URL の JPEG）を、size × size の PNG にする。読めなければ null */
export function convertImage(url, size) {
  const match = /^data:image\/jpeg;base64,(.*)$/s.exec(url);
  const rgb = match && decodeJpeg(Buffer.from(match[1], 'base64'), size, size);
  if (!rgb) return null;
  for (let i = 0; i < rgb.length; i++) rgb[i] = Math.min(255, Math.round(rgb[i] / COLOUR_STEP) * COLOUR_STEP);
  return encodePng(size, size, rgb);
}

/** OpenDeck への接続。SKJÁR が何台あっても 1 つ */
export class OpenDeck {
  #socket;
  #devices = new Map(); // 機器の id → { client, page }
  #log;

  /** @param {{port: number, uuid: string, event: string, onClose: () => void}} options */
  constructor({ port, uuid, event, onClose }, log = () => {}) {
    this.#log = log;
    this.#socket = new WebSocket(`ws://127.0.0.1:${port}`);
    this.#socket.addEventListener('open', () => {
      this.#socket.send(JSON.stringify({ event, uuid }));
      log('OpenDeck: connected');
      for (const client of new Set([...this.#devices.values()].map((device) => device.client))) client.connected();
    });
    this.#socket.addEventListener('message', ({ data }) => this.#message(data));
    this.#socket.addEventListener('close', () => {
      log('OpenDeck: disconnected');
      onClose();
    });
    this.#socket.addEventListener('error', () => {}); // このあと close が来る
  }

  get open() {
    return this.#socket.readyState === WebSocket.OPEN;
  }

  send(event, payload) {
    if (this.open) this.#socket.send(JSON.stringify({ event, payload }));
  }

  /** @param {string[]} ids ページの順 */
  add(ids, client) {
    ids.forEach((id, index) => this.#devices.set(id, { client, page: index + 1 }));
    if (this.open) client.connected();
  }

  remove(ids, client) {
    for (const id of ids) {
      if (this.#devices.get(id)?.client !== client) continue;
      this.#devices.delete(id);
      this.send('deregisterDevice', id);
    }
  }

  close() {
    this.#socket.close();
  }

  #message(data) {
    let message;
    try {
      message = JSON.parse(data);
    } catch {
      this.#log('OpenDeck: unreadable message');
      return;
    }
    if (message.event !== 'setImage') return;
    const device = this.#devices.get(message.device);
    device?.client.setImage(device.page, message);
  }
}

/**
 * 1 台の SKJÁR。出来事とメソッドは SatelliteClient と同じ（satellite.js）
 */
export class OpenDeckClient extends EventEmitter {
  #hub;
  #options;
  #images;
  #log;
  #ids; // ページごとの機器の id
  #count;
  #pages;
  #page = 1;
  #ready = false;
  #starting = null;
  #slots; // 場所（全ページの通し番号）ごとに { image, known, waiting, timer, shrunk }
          // shrunk：押している間の縮めた画像の id。undefined は、まだ来ていない
  #held = new Map(); // 押しているキー → 押したときの場所（途中でページが替わっても、同じ場所を離す）
  #subs = new Map(); // 購読の id → 場所

  /**
   * @param {OpenDeck} hub
   * @param {{deviceId: string, name: string, cols: number, rows: number, size: number, pages: number}} options
   * @param {import('./images.js').ImageStore} images
   */
  constructor(hub, options, images, log = () => {}) {
    super();
    this.#hub = hub;
    this.#options = options;
    this.#images = images;
    this.#log = log;
    // コロンと点は使えない（OpenDeck が、ファイル名と、場所の区切りに使う）。一覧は id の順なので、2 桁にそろえる
    const id = `${NAMESPACE}-${options.deviceId.replace(/^skjar:/, '').replace(/[^0-9A-Za-z-]/g, '')}`;
    this.#count = options.cols * options.rows;
    this.#pages = options.pages;
    this.#ids = Array.from({ length: this.#pages }, (_, i) => `${id}-${String(i + 1).padStart(2, '0')}`);
    this.#slots = Array.from({ length: this.#count * this.#pages },
      () => ({ image: null, known: false, waiting: null, timer: null, shrunk: undefined }));
  }

  get ready() {
    return this.#ready && this.#hub.open;
  }

  get canChangePage() {
    return this.ready && this.#pages > 1;
  }

  get canSubscribe() {
    return this.ready;
  }

  start() {
    // 呼んだ側の準備が済んでから、出来事を出す（もうつながっていれば、登録はその場で終わるため）
    this.#starting = setImmediate(() => this.#hub.add(this.#ids, this));
  }

  stop() {
    clearImmediate(this.#starting);
    this.#ready = false;
    for (const slot of this.#slots) clearTimeout(slot.timer);
    this.#hub.remove(this.#ids, this);
  }

  connected() {
    const { name, cols, rows } = this.#options;
    this.#ids.forEach((id, index) => this.#hub.send('registerDevice', {
      id, name: this.#pages > 1 ? `${name} page ${index + 1}` : name, rows, columns: cols, encoders: 0, type: 0,
    }));
    this.#log(`OpenDeck: registered ${name}, ${this.#pages} pages of ${cols} x ${rows}`);
    this.#ready = true;
    this.emit('ready');
    this.#showPage();
  }

  press(key, pressed) {
    if (pressed) this.#held.set(key, (this.#page - 1) * this.#count + key);
    const position = this.#held.get(key);
    if (position === undefined) return;
    if (pressed) {
      const slot = this.#slots[position];
      clearTimeout(slot.timer);
      slot.timer = null;
      slot.shrunk = undefined;
    } else {
      this.#held.delete(key);
      this.#settle(position);
    }
    this.#hub.send(pressed ? 'keyDown' : 'keyUp',
      { device: this.#ids[Math.floor(position / this.#count)], position: position % this.#count });
    this.#show(position);
  }

  changePage(forward) {
    if (this.#pages < 2) return;
    this.#page = ((this.#page - 1 + (forward ? 1 : this.#pages - 1)) % this.#pages) + 1;
    this.#showPage();
  }

  /** 先読み：画像はもう手元にあるか、これから届くので、OpenDeck には何も頼まない */
  subscribe(id, page, row, column) {
    const position = (page - 1) * this.#count + row * this.#options.cols + column;
    const slot = this.#slots[position];
    if (slot && !slot.known) this.#subs.set(id, position);
    else setImmediate(() => this.emit('sub', id, slot?.image ?? null));
  }

  unsubscribe(id) {
    this.#subs.delete(id);
  }

  setImage(page, { controller, position: key, image }) {
    if (controller && controller !== 'Keypad') return;
    const first = (page - 1) * this.#count;
    if (key === null || key === undefined) {
      for (let i = 0; i < this.#count; i++) this.#arrived(first + i, null);
      return;
    }
    if (!(key >= 0 && key < this.#count)) return;
    const position = first + key;
    let id = null;
    if (image) {
      const png = convertImage(image, this.#options.size);
      if (png) id = this.#images.add(png);
      else this.#log(`OpenDeck: cannot read the image for button ${key} of page ${page}`);
    }
    this.#arrived(position, id);
  }

  /**
   * OpenDeck は、押すとまず、いまの絵を縮めた画像を送ってくる。SKJÁR は自分で押した印を出すので、これは飛ばす。
   * 押している間にそのあと来た画像は、中身が変わったもの（押して話すボタンの印など）なので出す。どれも少し待って、
   * 最後のものだけを出す（遅い UART に、すぐ消える画像を流さない）
   */
  #arrived(position, id) {
    const slot = this.#slots[position];
    const held = this.#isHeld(position);
    if (held || slot.timer) {
      slot.waiting = { id };
      if (held && slot.shrunk === undefined) slot.shrunk = id;
      else this.#settle(position);
      return;
    }
    this.#apply(position, id);
  }

  #isHeld(position) {
    return [...this.#held.values()].includes(position);
  }

  #settle(position) {
    const slot = this.#slots[position];
    clearTimeout(slot.timer);
    slot.timer = setTimeout(() => {
      slot.timer = null;
      const { waiting } = slot;
      if (this.#isHeld(position) && waiting?.id === slot.shrunk) return; // 縮めた画像がもう一度来ただけ
      slot.waiting = null;
      if (waiting) this.#apply(position, waiting.id);
    }, SETTLE_MS);
  }

  #apply(position, id) {
    const slot = this.#slots[position];
    slot.image = id;
    slot.known = true;
    for (const [sub, at] of this.#subs) {
      if (at !== position) continue;
      this.#subs.delete(sub);
      this.emit('sub', sub, id);
    }
    this.#show(position);
  }

  #showPage() {
    for (let key = 0; key < this.#count; key++) this.#show((this.#page - 1) * this.#count + key);
  }

  #show(position) {
    if (!this.ready || Math.floor(position / this.#count) !== this.#page - 1) return;
    const key = position % this.#count;
    this.emit('key', key, {
      pressed: this.#held.get(key) === position,
      bg: '000000',
      fg: 'FFFFFF',
      text: '',
      image: this.#slots[position].image,
      page: this.#page,
    });
  }
}
