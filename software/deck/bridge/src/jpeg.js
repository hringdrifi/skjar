// ベースラインの JPEG を読む。OpenDeck がボタンの画像を JPEG で送ってくるため（CM0 が読むのは PNG だけ）。
// 読むのは、ブラウザーの canvas が作る形：8 ビット、ハフマン、1 色か YCbCr。ほかの形（プログレッシブなど）なら null を返す

const ZIGZAG = [
  0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
  35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55,
  62, 63,
];
const MAX_EDGE = 1024;

/** COSINE[x * 8 + u]：逆 DCT の係数 */
const COSINE = Float64Array.from({ length: 64 }, (_, i) => {
  const u = i & 7;
  return Math.cos(((2 * (i >> 3) + 1) * u * Math.PI) / 16) * (u ? 0.5 : Math.SQRT1_2 / 2);
});

/** 長さごとの、最初の符号と、値の表での位置 */
function huffman(counts, values) {
  const table = { min: [], max: [], first: [], values };
  let code = 0;
  let index = 0;
  for (let length = 1; length <= 16; length++) {
    const count = counts[length - 1];
    table.min[length] = code;
    table.max[length] = count ? code + count - 1 : -1;
    table.first[length] = index;
    code = (code + count) << 1;
    index += count;
  }
  return table;
}

class Bits {
  #data;
  #buffer = 0;
  #count = 0;

  constructor(data, at) {
    this.#data = data;
    this.at = at;
  }

  bit() {
    if (!this.#count) {
      if (this.at >= this.#data.length) throw new Error('truncated');
      const byte = this.#data[this.at];
      if (byte === 0xff) {
        if (this.#data[this.at + 1] !== 0) throw new Error('unexpected marker');
        this.at++;
      }
      this.at++;
      this.#buffer = byte;
      this.#count = 8;
    }
    return (this.#buffer >> --this.#count) & 1;
  }

  /** length ビットの、符号つきの値 */
  value(length) {
    if (!length) return 0;
    let value = 0;
    for (let i = 0; i < length; i++) value = (value << 1) | this.bit();
    return value < 1 << (length - 1) ? value - (1 << length) + 1 : value;
  }

  symbol(table) {
    let code = 0;
    for (let length = 1; length <= 16; length++) {
      code = (code << 1) | this.bit();
      if (code <= table.max[length]) return table.values[table.first[length] + code - table.min[length]];
    }
    throw new Error('bad code');
  }

  restart() {
    this.#count = 0;
    if (this.#data[this.at] !== 0xff || (this.#data[this.at + 1] & 0xf8) !== 0xd0) throw new Error('no restart marker');
    this.at += 2;
  }
}

const coefficients = new Float64Array(64);
const half = new Float64Array(64);

function block(bits, component, blockX, blockY) {
  const { quant, dc, ac, plane, stride } = component;
  coefficients.fill(0);
  component.previous += bits.value(bits.symbol(dc));
  coefficients[0] = component.previous * quant[0];
  for (let k = 1; k < 64; k++) {
    const symbol = bits.symbol(ac);
    const size = symbol & 15;
    if (!size) {
      if (symbol !== 0xf0) break;
      k += 15;
      continue;
    }
    k += symbol >> 4;
    if (k > 63) throw new Error('bad block');
    coefficients[ZIGZAG[k]] = bits.value(size) * quant[k];
  }
  for (let v = 0; v < 8; v++) {
    for (let x = 0; x < 8; x++) {
      let sum = 0;
      for (let u = 0; u < 8; u++) sum += coefficients[v * 8 + u] * COSINE[x * 8 + u];
      half[v * 8 + x] = sum;
    }
  }
  for (let y = 0; y < 8; y++) {
    for (let x = 0; x < 8; x++) {
      let sum = 128;
      for (let v = 0; v < 8; v++) sum += half[v * 8 + x] * COSINE[y * 8 + v];
      plane[(blockY * 8 + y) * stride + blockX * 8 + x] = Math.round(sum);
    }
  }
}

function parse(data) {
  const quants = [];
  const tables = { 0: [], 1: [] };
  let frame = null;
  let interval = 0;
  let at = 2;
  while (at + 4 <= data.length) {
    if (data[at] !== 0xff) return null;
    const marker = data[at + 1];
    if (marker === 0xff) {
      at++;
      continue;
    }
    const length = data.readUInt16BE(at + 2);
    const body = data.subarray(at + 4, at + 2 + length);
    at += 2 + length;
    if (marker === 0xdb) {
      for (let p = 0; p < body.length; p += 65) {
        if (body[p] >> 4) return null;
        quants[body[p] & 3] = body.subarray(p + 1, p + 65);
      }
    } else if (marker === 0xc4) {
      for (let p = 0; p < body.length; ) {
        const counts = body.subarray(p + 1, p + 17);
        const total = counts.reduce((a, b) => a + b, 0);
        tables[(body[p] >> 4) & 1][body[p] & 3] = huffman(counts, body.subarray(p + 17, p + 17 + total));
        p += 17 + total;
      }
    } else if (marker === 0xdd) {
      interval = body.readUInt16BE(0);
    } else if (marker === 0xc0 || marker === 0xc1) {
      frame = { height: body.readUInt16BE(1), width: body.readUInt16BE(3), components: [] };
      if (body[0] !== 8 || !frame.width || !frame.height) return null;
      if (frame.width > MAX_EDGE || frame.height > MAX_EDGE || ![1, 3].includes(body[5])) return null;
      for (let i = 0; i < body[5]; i++) {
        const [id, sampling, quant] = body.subarray(6 + i * 3, 9 + i * 3);
        frame.components.push({ id, h: sampling >> 4, v: sampling & 15, quantId: quant, previous: 0 });
      }
    } else if (marker > 0xc1 && marker <= 0xcf) {
      return null; // プログレッシブ、算術符号など
    } else if (marker === 0xda) {
      if (!frame || body[0] !== frame.components.length) return null;
      for (let i = 0; i < body[0]; i++) {
        const component = frame.components.find(({ id }) => id === body[1 + i * 2]);
        component.dc = tables[0][body[2 + i * 2] >> 4];
        component.ac = tables[1][body[2 + i * 2] & 15];
        component.quant = quants[component.quantId];
      }
      return { ...frame, interval, at };
    }
  }
  return null;
}

function decodePlanes(data) {
  const frame = parse(data);
  if (!frame) return null;
  const { components } = frame;
  if (components.length === 1) components[0].h = components[0].v = 1;
  const h = Math.max(...components.map((c) => c.h));
  const v = Math.max(...components.map((c) => c.v));
  const across = Math.ceil(frame.width / (8 * h));
  const down = Math.ceil(frame.height / (8 * v));
  for (const c of components) {
    c.stride = across * c.h * 8;
    c.plane = new Uint8ClampedArray(c.stride * down * c.v * 8);
    c.width = Math.ceil((frame.width * c.h) / h);
    c.height = Math.ceil((frame.height * c.v) / v);
  }
  const bits = new Bits(data, frame.at);
  for (let unit = 0; unit < across * down; unit++) {
    if (frame.interval && unit && unit % frame.interval === 0) {
      bits.restart();
      for (const c of components) c.previous = 0;
    }
    const x = unit % across;
    const y = Math.floor(unit / across);
    for (const c of components) {
      for (let by = 0; by < c.v; by++) for (let bx = 0; bx < c.h; bx++) block(bits, c, x * c.h + bx, y * c.v + by);
    }
  }
  return frame;
}

/** 面を width × height に伸び縮みさせる（となりの画素と混ぜる） */
function scale({ plane, stride, width: w, height: h }, width, height) {
  const out = new Float32Array(width * height);
  for (let y = 0; y < height; y++) {
    const sy = Math.min(h - 1, Math.max(0, ((y + 0.5) * h) / height - 0.5));
    const y0 = Math.floor(sy);
    const y1 = Math.min(h - 1, y0 + 1);
    for (let x = 0; x < width; x++) {
      const sx = Math.min(w - 1, Math.max(0, ((x + 0.5) * w) / width - 0.5));
      const x0 = Math.floor(sx);
      const x1 = Math.min(w - 1, x0 + 1);
      const top = plane[y0 * stride + x0] * (1 - sx + x0) + plane[y0 * stride + x1] * (sx - x0);
      const bottom = plane[y1 * stride + x0] * (1 - sx + x0) + plane[y1 * stride + x1] * (sx - x0);
      out[y * width + x] = top * (1 - sy + y0) + bottom * (sy - y0);
    }
  }
  return out;
}

/** @returns {Buffer | null} width × height に合わせた RGB */
export function decodeJpeg(data, width, height) {
  if (data.length < 4 || data[0] !== 0xff || data[1] !== 0xd8) return null;
  let frame;
  try {
    frame = decodePlanes(data);
  } catch {
    return null; // 壊れている
  }
  if (!frame) return null;
  const [luma, blue, red] = frame.components.map((c) => scale(c, width, height));
  const rgb = new Uint8ClampedArray(width * height * 3);
  for (let i = 0; i < width * height; i++) {
    const y = luma[i];
    const cb = blue ? blue[i] - 128 : 0;
    const cr = red ? red[i] - 128 : 0;
    rgb[i * 3] = y + 1.402 * cr;
    rgb[i * 3 + 1] = y - 0.344136 * cb - 0.714136 * cr;
    rgb[i * 3 + 2] = y + 1.772 * cb;
  }
  return Buffer.from(rgb.buffer);
}
