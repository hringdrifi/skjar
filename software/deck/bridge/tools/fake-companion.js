#!/usr/bin/env node
// 確認用のにせの Companion：Satellite の口を開き、見本のボタンを 4 ページ分出す。押すと、押された姿と値が変わる。
//   node tools/fake-companion.js [--port 16622] [--no-subscriptions] [--moving]
// --moving：最後のボタンの絵を 0.2 秒ごとに変える（よく変わる画像）

import { parseArgs } from 'node:util';

import { encodePng } from '../src/png.js';
import { FakeCompanion } from '../test/helpers.js';

const { values } = parseArgs({
  options: { port: { type: 'string', default: '16622' }, 'no-subscriptions': { type: 'boolean' }, moving: { type: 'boolean' } },
});
const COLS = 12;
const ROWS = 2;
const NAMES = ['録画\\n開始', '配信', 'マイク', 'Scene 1', 'Scene 2', 'Scene 3', '字幕', '照明', 'Vol +', 'Vol -', 'Mute', '休憩'];

/** 地の色に、輪と、ページと番号で変わる形を描いた絵 */
function draw(size, page, key, value) {
  const rgb = Buffer.alloc(size * size * 3);
  const hue = ((key * 29 + page * 80) % 360) / 60;
  const wave = (n) => Math.max(0, Math.min(1, Math.abs(((hue + n) % 6) - 3) - 1));
  const colour = [wave(0), wave(4), wave(2)];
  for (let y = 0; y < size; y++) {
    for (let x = 0; x < size; x++) {
      const dx = (x - size / 2) / size;
      const dy = (y - size / 2) / size;
      const r = Math.hypot(dx, dy);
      const angle = (Math.atan2(dy, dx) / Math.PI + 1) * 50;
      const edge = (d) => Math.max(0, Math.min(1, d * size + 0.5)); // なめらかな縁
      const ring = Math.min(edge(r - 0.3), edge(0.38 - r)) * (angle < value ? 1 : 0.3);
      const shape = [edge(0.16 - r), edge(0.14 - Math.max(Math.abs(dx), Math.abs(dy))), edge(0.14 - Math.abs(dx) - Math.abs(dy))][key % 3];
      const ink = Math.max(ring, shape);
      colour.forEach((c, i) => {
        const ground = (0.10 + c * 0.16) * (1.2 - y / size / 2);
        rgb[(y * size + x) * 3 + i] = Math.round(255 * (ground * (1 - ink) + (0.45 + c * 0.55) * ink));
      });
    }
  }
  return `data:image/png;base64,${encodePng(size, size, rgb).toString('base64')}`;
}

class Demo extends FakeCompanion {
  page = 1;
  pressed = new Set();
  values = Array.from({ length: 5 }, () => Array.from({ length: COLS * ROWS }, (_, i) => (i * 17) % 100));

  onCommand(command, args) {
    if (command === 'ADD-DEVICE') {
      this.size = Number(args.get('BITMAPS'));
      this.showPage();
    } else if (command === 'KEY-PRESS') {
      const key = Number(args.get('KEY'));
      const down = args.get('PRESSED') === '1';
      console.log(`${down ? 'press  ' : 'release'} ${key} (page ${this.page})`);
      if (down) this.pressed.add(key);
      else this.pressed.delete(key);
      if (!down) this.values[this.page][key] = (this.values[this.page][key] + 25) % 100;
      this.show(key);
    } else if (command === 'CHANGE-PAGE') {
      this.page = ((this.page - 1 + (args.get('DIRECTION') === '1' ? 1 : 3)) % 4) + 1;
      console.log(`page ${this.page}`);
      this.showPage();
    } else if (command === 'ADD-SUB') {
      const [page, row, column] = args.get('LOCATION').split('/').map(Number);
      const location = `${page}/${row}/${column}`;
      if (page <= 4 && this.hasImage(row * COLS + column)) {
        this.bitmaps.set(location, draw(this.size, page, row * COLS + column, this.values[page][row * COLS + column]));
      }
    }
  }

  hasImage(key) {
    return key % 12 < 10;
  }

  show(key) {
    const text = `${NAMES[key % 12]}${this.page > 1 ? ` ${this.page}` : ''}`;
    if (key === 23 || key === 22) this.key(key, { page: this.page, bg: '#000000' });
    else {
      this.key(key, {
        page: this.page, text, pressed: this.pressed.has(key), bg: key % 12 < 10 ? '#101418' : '#7A1F2B',
        ...(this.hasImage(key) ? { BITMAP: draw(this.size, this.page, key, this.values[this.page][key]) } : {}),
      });
    }
  }

  showPage() {
    for (let key = 0; key < COLS * ROWS; key++) this.show(key);
  }
}

const demo = new Demo({ api: '1.14.0' });
demo.subscriptions = !values['no-subscriptions'];
await demo.start(Number(values.port));
console.log(`fake Companion on 127.0.0.1:${demo.port}`);
if (values.moving) {
  setInterval(() => {
    if (!demo.size) return;
    demo.values[demo.page][21] = (demo.values[demo.page][21] + 3) % 100;
    demo.show(21);
  }, 200);
}
