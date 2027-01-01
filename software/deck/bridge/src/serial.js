// SKJÁR の USB の口（CDC-ACM）を探してつなぐ。つながっている間は、1 台ごとに Deck を 1 つ動かす

import { SerialPort } from 'serialport';

import { Deck } from './deck.js';
import { formatLine, LineReader } from './line.js';

const VENDOR = '1209';
const PRODUCT = '0001';
const SCAN_MS = 2000;
const TICK_MS = 50;

/**
 * Deck 用の口か。SKJÁR には仮想シリアルが 2 つあり（インターフェース 3 はログ、5 が Deck）、OS が番号を教えてくれれば
 * それで見分ける。教えてくれない OS（macOS）では両方を開く（ログの口は、H に答えないだけ）
 */
export function isDeckPort(info) {
  if (info.vendorId?.toLowerCase() !== VENDOR || info.productId?.toLowerCase() !== PRODUCT) return false;
  // 1209:0001 は試験用の番号で、SKJÁR 以外も使う。シリアル番号がわかるときは、それも見る
  if (info.serialNumber && /^vial:/i.test(info.serialNumber) && !/skjar/i.test(info.serialNumber)) return false;
  const interfaceNumber = /MI_([0-9A-F]{2})/i.exec(info.pnpId ?? '') ?? /-if([0-9a-f]{2})/i.exec(info.pnpId ?? '');
  return !interfaceNumber || parseInt(interfaceNumber[1], 16) === 5;
}

export class SerialWatcher {
  #options;
  #log;
  #open = new Map(); // path → { port, deck, timer }
  #failed = new Map(); // path → 最後の失敗（同じことを何度も出さない）
  #timer = null;
  #waiting = false;

  constructor(options, log) {
    this.#options = options;
    this.#log = log;
  }

  start() {
    const scan = async () => {
      await this.#scan().catch((error) => this.#log(`serial: ${error.message}`));
      if (this.#timer) this.#timer = setTimeout(scan, SCAN_MS);
    };
    this.#timer = setTimeout(scan, 0);
  }

  async #scan() {
    const paths = this.#options.ports.length
      ? this.#options.ports
      : (await SerialPort.list()).filter(isDeckPort).map((info) => info.path);
    if (!paths.length && !this.#open.size && !this.#waiting) this.#log('waiting for a SKJAR on USB');
    this.#waiting = !paths.length;
    for (const path of paths) if (!this.#open.has(path)) this.#connect(path);
  }

  #connect(path) {
    const port = new SerialPort({ path, baudRate: 115200, autoOpen: false });
    const deck = new Deck((body) => {
      if (port.isOpen) port.write(formatLine(body));
    }, this.#options, (text) => this.#log(`${path}: ${text}`));
    const reader = new LineReader();
    const entry = { port, deck, timer: null };
    this.#open.set(path, entry);

    port.on('data', (data) => {
      for (const body of reader.push(data)) deck.receive(body);
    });
    port.on('error', (error) => this.#log(`${path}: ${error.message}`));
    port.on('close', () => this.#lost(path, 'the USB port is gone'));
    port.open((error) => {
      if (error) {
        if (this.#failed.get(path) !== error.message) this.#log(`${path}: ${error.message}`);
        this.#failed.set(path, error.message);
        this.#open.delete(path);
        return;
      }
      this.#failed.delete(path);
      this.#log(`${path}: opened`);
      entry.timer = setInterval(() => deck.tick(), TICK_MS);
    });
  }

  #lost(path, reason) {
    const entry = this.#open.get(path);
    if (!entry) return;
    clearInterval(entry.timer);
    entry.deck.disconnected(reason);
    entry.deck.shutdown();
    this.#open.delete(path);
  }

  async stop() {
    clearTimeout(this.#timer);
    this.#timer = null;
    await Promise.all([...this.#open.values()].map(({ port, deck, timer }) => new Promise((resolve) => {
      clearInterval(timer);
      deck.shutdown();
      if (!port.isOpen) resolve();
      else port.drain(() => port.close(() => resolve()));
    })));
    this.#open.clear();
  }
}
