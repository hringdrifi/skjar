// 画像の id と、CM0 に渡す PNG の置き場。id は中身だけで決まる（../../protocol.md の 4 章）

import { createHash } from 'node:crypto';

import { decodePng, encodePng, isPng } from './png.js';

/** CM0 が受け取れる 1 枚の大きさ（src/deck_model.h の DECK_IMAGE_MAX） */
export const IMAGE_MAX = 256 * 1024;

export function imageId(png) {
  return createHash('sha256').update(png).digest().subarray(0, 16).toString('base64url');
}

export class ImageStore {
  #byId = new Map(); // id → PNG。古いものが先
  #bySource = new Map(); // Companion から届いた形のハッシュ → id（同じ画像を何度も作り直さない）
  #bytes = 0;
  #limit;

  constructor(limitBytes = 64 * 1024 * 1024) {
    this.#limit = limitBytes;
  }

  get(id) {
    const png = this.#byId.get(id);
    if (png) {
      this.#byId.delete(id);
      this.#byId.set(id, png);
    }
    return png;
  }

  /**
   * Satellite の BITMAP（PNG の data URL か、生の RGB の base64）を入れて、id を返す。読めなければ null
   * @param {number} size 頼んだ 1 辺（生の RGB のとき）
   */
  addBitmap(bitmap, size) {
    const source = createHash('sha256').update(`${size}:`).update(bitmap).digest('base64');
    const known = this.#bySource.get(source);
    if (known && this.get(known)) return known;

    let png = null;
    if (bitmap.startsWith('data:')) {
      const match = /^data:image\/png;base64,(.*)$/s.exec(bitmap);
      const original = match ? Buffer.from(match[1], 'base64') : null;
      if (!original || !isPng(original)) return null;
      const image = decodePng(original);
      const small = image ? encodePng(image.width, image.height, image.rgb) : original;
      png = small.length < original.length ? small : original;
    } else {
      const rgb = Buffer.from(bitmap, 'base64');
      if (rgb.length !== size * size * 3) return null;
      png = encodePng(size, size, rgb);
    }
    const id = this.add(png);
    if (!id) return null;
    if (this.#bySource.size > 20000) this.#bySource.clear();
    this.#bySource.set(source, id);
    return id;
  }

  /** PNG をそのまま入れて、id を返す。大きすぎれば null */
  add(png) {
    if (png.length > IMAGE_MAX) return null;
    const id = imageId(png);
    if (!this.get(id)) {
      this.#byId.set(id, png);
      this.#bytes += png.length;
      for (const [oldest, data] of this.#byId) {
        if (this.#bytes <= this.#limit || oldest === id) break;
        this.#byId.delete(oldest);
        this.#bytes -= data.length;
      }
    }
    return id;
  }
}
