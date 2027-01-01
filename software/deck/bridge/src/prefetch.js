// 非表示のページの画像の先読み。Satellite の購読（ADD-SUB）で 1 ページずつ画像をもらい、CM0 が持っていなければ送る。
// 購読は Companion の設定で許されているときだけ使える。ページの数は API ではわからないので、決めた数まで見る

const PAGE_TIMEOUT_MS = 3000;
/** 同じページを、これより短い間に見直さない */
const FRESH_MS = 10 * 60 * 1000;

export class Prefetcher {
  #client;
  #grid;
  #offer;
  #busy;
  #queue = [];
  #current = null; // { page, waiting: Set, started }
  #seen = new Map(); // ページ → 見た時刻
  #done = 0;
  #total = 0;
  available = true;

  /**
   * @param {import('./satellite.js').SatelliteClient} client
   * @param {{cols: number, rows: number}} grid
   * @param {(image: string) => void} offer 画像を CM0 に届ける
   * @param {() => boolean} busy 前の画像がまだ残っている（次のページを頼まない）
   */
  constructor(client, grid, offer, busy) {
    this.#client = client;
    this.#grid = grid;
    this.#offer = offer;
    this.#busy = busy;
  }

  get progress() {
    return { done: this.#done, total: this.#total };
  }

  /** ページを見る列に入れる。force なら、見たばかりのページも */
  request(pages, now, force = false) {
    if (!this.available || !this.#client.canSubscribe) return;
    for (const page of pages) {
      if (page < 1 || this.#queue.includes(page) || this.#current?.page === page) continue;
      if (!force && now - (this.#seen.get(page) ?? -Infinity) < FRESH_MS) continue;
      this.#queue.push(page);
      this.#total++;
    }
  }

  /** 接続が切れた、購読が断られた */
  reset() {
    this.#queue = [];
    this.#current = null;
    this.#seen.clear();
    this.#done = this.#total = 0;
  }

  received(sub, image) {
    if (!this.#current?.waiting.delete(sub)) return;
    this.#client.unsubscribe(sub);
    if (image) this.#offer(image);
  }

  tick(now) {
    if (this.#current) {
      if (this.#current.waiting.size && now - this.#current.started < PAGE_TIMEOUT_MS) return;
      for (const sub of this.#current.waiting) this.#client.unsubscribe(sub);
      this.#seen.set(this.#current.page, now);
      this.#current = null;
      this.#done++;
    }
    if (this.#busy()) return;
    if (!this.#queue.length) {
      this.#done = this.#total = 0;
      return;
    }
    const page = this.#queue.shift();
    this.#current = { page, waiting: new Set(), started: now };
    for (let row = 0; row < this.#grid.rows; row++) {
      for (let column = 0; column < this.#grid.cols; column++) {
        const sub = `skjar-${page}-${row}-${column}`;
        this.#current.waiting.add(sub);
        this.#client.subscribe(sub, page, row, column);
      }
    }
  }
}
