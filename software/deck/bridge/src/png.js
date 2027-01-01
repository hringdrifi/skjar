// PNG の読み書き。Companion の画像を、画素を変えずに小さくする（UART が遅いため）。
// 読むのは 8 ビットの、インターレースのない PNG だけ。ほかの形なら decode は null を返し、元の PNG をそのまま使う

import { crc32, deflateSync, inflateSync } from 'node:zlib';

const SIGNATURE = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);
const CHANNELS = { 0: 1, 2: 3, 3: 1, 4: 2, 6: 4 };
const MAX_EDGE = 1024;

function chunk(type, data) {
  const out = Buffer.alloc(12 + data.length);
  out.writeUInt32BE(data.length, 0);
  out.write(type, 4, 'latin1');
  data.copy(out, 8);
  out.writeUInt32BE(crc32(out.subarray(4, 8 + data.length)), 8 + data.length);
  return out;
}

function paeth(a, b, c) {
  const p = a + b - c;
  const pa = Math.abs(p - a);
  const pb = Math.abs(p - b);
  const pc = Math.abs(p - c);
  return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

export function isPng(data) {
  return data.length > 33 && data.subarray(0, 8).equals(SIGNATURE);
}

/** @returns {{width: number, height: number, rgb: Buffer} | null} 透明なところは黒に重ねる */
export function decodePng(data) {
  if (!isPng(data)) return null;
  let header = null;
  let palette = null;
  let transparency = null;
  const parts = [];
  for (let at = 8; at + 12 <= data.length; ) {
    const length = data.readUInt32BE(at);
    if (at + 12 + length > data.length) return null;
    const type = data.toString('latin1', at + 4, at + 8);
    const body = data.subarray(at + 8, at + 8 + length);
    if (type === 'IHDR') header = body;
    else if (type === 'PLTE') palette = body;
    else if (type === 'tRNS') transparency = body;
    else if (type === 'IDAT') parts.push(body);
    else if (type === 'IEND') break;
    at += 12 + length;
  }
  if (!header || header.length < 13) return null;
  const width = header.readUInt32BE(0);
  const height = header.readUInt32BE(4);
  const type = header[9];
  const channels = CHANNELS[type];
  if (header[8] !== 8 || !channels || header[12] !== 0 || !width || !height) return null;
  if (width > MAX_EDGE || height > MAX_EDGE) return null;
  if ((type === 3 && !palette) || (transparency && type !== 3)) return null;

  const stride = width * channels;
  let raw;
  try {
    raw = inflateSync(Buffer.concat(parts), { maxOutputLength: (stride + 1) * height });
  } catch {
    return null;
  }
  if (raw.length !== (stride + 1) * height) return null;
  const pixels = Buffer.alloc(stride * height);
  for (let y = 0; y < height; y++) {
    const filter = raw[y * (stride + 1)];
    if (filter > 4) return null;
    const row = y * stride;
    for (let x = 0; x < stride; x++) {
      const a = x >= channels ? pixels[row + x - channels] : 0;
      const b = y ? pixels[row + x - stride] : 0;
      const c = y && x >= channels ? pixels[row + x - stride - channels] : 0;
      const add = filter === 0 ? 0 : filter === 1 ? a : filter === 2 ? b : filter === 3 ? (a + b) >> 1 : paeth(a, b, c);
      pixels[row + x] = raw[y * (stride + 1) + 1 + x] + add;
    }
  }

  const rgb = Buffer.alloc(width * height * 3);
  for (let i = 0; i < width * height; i++) {
    const s = i * channels;
    let r = pixels[s];
    let g = r;
    let b = r;
    let alpha = 255;
    if (type === 3) {
      if (r * 3 + 2 >= palette.length) return null;
      alpha = transparency?.[r] ?? 255;
      [r, g, b] = palette.subarray(r * 3, r * 3 + 3);
    } else if (channels >= 3) {
      g = pixels[s + 1];
      b = pixels[s + 2];
      if (channels === 4) alpha = pixels[s + 3];
    } else if (channels === 2) {
      alpha = pixels[s + 1];
    }
    rgb[i * 3] = Math.round((r * alpha) / 255);
    rgb[i * 3 + 1] = Math.round((g * alpha) / 255);
    rgb[i * 3 + 2] = Math.round((b * alpha) / 255);
  }
  return { width, height, rgb };
}

function build(width, height, type, palette, rows, strategy) {
  const header = Buffer.alloc(13);
  header.writeUInt32BE(width, 0);
  header.writeUInt32BE(height, 4);
  header[8] = 8;
  header[9] = type;
  return Buffer.concat([
    SIGNATURE,
    chunk('IHDR', header),
    ...(palette ? [chunk('PLTE', palette)] : []),
    chunk('IDAT', deflateSync(rows, { level: 9, memLevel: 9, ...strategy })),
    chunk('IEND', Buffer.alloc(0)),
  ]);
}

/** 行ごとに、差の合計がいちばん小さいフィルターを選ぶ */
function filterRows(pixels, stride, height, bpp) {
  const out = Buffer.alloc((stride + 1) * height);
  const line = Buffer.alloc(stride);
  for (let y = 0; y < height; y++) {
    let best = Infinity;
    for (let filter = 0; filter <= 4; filter++) {
      let sum = 0;
      for (let x = 0; x < stride; x++) {
        const at = y * stride + x;
        const a = x >= bpp ? pixels[at - bpp] : 0;
        const b = y ? pixels[at - stride] : 0;
        const c = y && x >= bpp ? pixels[at - stride - bpp] : 0;
        const sub = filter === 0 ? 0 : filter === 1 ? a : filter === 2 ? b : filter === 3 ? (a + b) >> 1 : paeth(a, b, c);
        line[x] = pixels[at] - sub;
        sum += line[x] < 128 ? line[x] : 256 - line[x];
      }
      if (sum < best) {
        best = sum;
        out[y * (stride + 1)] = filter;
        line.copy(out, y * (stride + 1) + 1);
      }
    }
  }
  return out;
}

/** RGB の画素から PNG を作る。256 色までならパレットにする。同じ画素からは、いつも同じファイルになる */
export function encodePng(width, height, rgb) {
  if (rgb.length !== width * height * 3) throw new Error('wrong pixel count');
  const colours = new Map();
  const indexed = Buffer.alloc(width * height);
  for (let i = 0; i < indexed.length && colours.size <= 256; i++) {
    const colour = rgb.readUIntBE(i * 3, 3);
    let index = colours.get(colour);
    if (index === undefined) colours.set(colour, (index = colours.size));
    indexed[i] = index;
  }
  const candidates = [build(width, height, 2, null, filterRows(rgb, width * 3, height, 3))];
  if (colours.size <= 256) {
    const palette = Buffer.alloc(colours.size * 3);
    for (const [colour, index] of colours) palette.writeUIntBE(colour, index * 3, 3);
    const plain = Buffer.alloc((width + 1) * height);
    for (let y = 0; y < height; y++) indexed.copy(plain, y * (width + 1) + 1, y * width, (y + 1) * width);
    candidates.push(build(width, height, 3, palette, plain));
  }
  return candidates.reduce((a, b) => (b.length < a.length ? b : a));
}
