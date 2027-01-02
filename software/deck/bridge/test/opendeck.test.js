// OpenDeck の機器として：にせの OpenDeck と、にせの CM0 の間で動かす

import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { readFileSync } from 'node:fs';
import { after, test } from 'node:test';
import { fileURLToPath } from 'node:url';
import { inflateRawSync } from 'node:zlib';

import { Deck } from '../src/deck.js';
import { decodeJpeg } from '../src/jpeg.js';
import { convertImage, OpenDeck, OpenDeckClient } from '../src/opendeck.js';
import { decodePng } from '../src/png.js';
import { pack, PLUGIN } from '../tools/pack-opendeck.js';
import { FakeCm0, FakeOpenDeck, sleep, until } from './helpers.js';

const fixture = (name) => readFileSync(new URL(`./fixtures/${name}`, import.meta.url));
const HALVES = fixture('halves.jpg');
const GREEN = fixture('green.jpg');
const PAGE = [1, 2, 3, 4].map((n) => `sj-0123456789abcdef-0${n}`);

const cleanups = [];
after(async () => {
  for (const cleanup of cleanups) await cleanup();
});

async function setup({ pages = 4 } = {}) {
  const server = await new FakeOpenDeck().start();
  const board = new FakeCm0({ rows: 2, size: 150 });
  const log = [];
  let closed = false;
  const hub = new OpenDeck({
    port: server.port, uuid: PLUGIN, event: 'registerPlugin', onClose: () => { closed = true; },
  }, (t) => log.push(t));
  const deck = new Deck((body) => setImmediate(() => board.receive(body)), {
    wifi: false, syncPages: pages, version: '0',
    createClient: (surface, images, l) => new OpenDeckClient(hub, { ...surface, pages }, images, l),
  }, (t) => log.push(t));
  board.attach(deck);
  const timer = setInterval(() => deck.tick(), 10);
  cleanups.push(async () => {
    clearInterval(timer);
    deck.shutdown();
    hub.close();
    board.stop();
    await server.stop();
  });
  await until(() => board.messages.some((m) => m.startsWith('S,1,1,')), 'surface ready');
  return { server, board, deck, log, isClosed: () => closed };
}

const near = (rgb, size, x, y, colour) => colour.forEach((value, i) => {
  const got = rgb[(y * size + x) * 3 + i];
  assert.ok(Math.abs(got - value) <= 12, `(${x}, ${y}): ${got} is not ${value}`);
});

test('jpeg: subsampled and full colour, scaled to the button', () => {
  const halves = decodeJpeg(HALVES, 150, 150);
  near(halves, 150, 10, 75, [254, 0, 0]);
  near(halves, 150, 140, 75, [0, 0, 254]);
  near(decodeJpeg(GREEN, 150, 150), 150, 149, 149, [32, 160, 64]);
});

test('jpeg: broken data is refused, not thrown', () => {
  assert.equal(decodeJpeg(Buffer.alloc(0), 10, 10), null);
  assert.equal(decodeJpeg(HALVES.subarray(0, HALVES.length - 40), 10, 10), null);
  for (let at = 2; at < HALVES.length; at += 7) {
    const broken = Buffer.from(HALVES);
    broken[at] ^= 0x55;
    decodeJpeg(broken, 10, 10); // 例外が出なければよい
  }
  assert.equal(convertImage('data:image/png;base64,AAAA', 10), null);
});

test('opendeck: registers every page as a device', async () => {
  const { server, board } = await setup();
  await until(() => server.all('registerDevice').length === 4, 'registered');
  assert.deepEqual(server.received[0], { event: 'registerPlugin', uuid: PLUGIN });
  const devices = server.all('registerDevice');
  assert.deepEqual(devices.map((d) => d.id), PAGE);
  assert.deepEqual(devices[1], { id: PAGE[1], name: 'SKJAR 0123 page 2', rows: 2, columns: 12, encoders: 0, type: 0 });
  assert.ok(board.messages.includes('S,1,1,1'));
});

test('opendeck: shows the image of the page in view, and turns pages both ways', async () => {
  const { server, board } = await setup();
  server.image(PAGE[0], 3, HALVES);
  server.image(PAGE[1], 3, GREEN);
  await until(() => board.images.has(board.keys.get(3)?.image), 'page 1');
  const first = board.keys.get(3).image;
  const png = decodePng(board.images.get(first));
  assert.equal(png.width, 150);
  near(png.rgb, 150, 10, 75, [254, 0, 0]);

  board.say('G,1');
  await until(() => board.images.has(board.keys.get(3)?.image) && board.keys.get(3).image !== first, 'page 2');
  assert.ok(board.messages.includes('S,1,2,1'));
  board.say('G,0');
  await until(() => board.keys.get(3).image === first, 'page 1 again');
  board.say('G,0');
  await until(() => board.messages.includes('S,1,4,1'), 'wraps to the last page');
  await until(() => board.keys.get(3).image === '-', 'empty button');
});

test('opendeck: a press goes to the page in view, and is released where it was pressed', async () => {
  const { server, board } = await setup();
  board.say('G,1');
  board.say('E,5,1');
  board.say('G,1');
  board.say('E,5,0');
  board.say('E,0,1');
  board.say('E,0,0');
  await until(() => server.all('keyUp').length === 2, 'presses');
  assert.deepEqual(server.all('keyDown'), [{ device: PAGE[1], position: 5 }, { device: PAGE[2], position: 0 }]);
  assert.deepEqual(server.all('keyUp'), [{ device: PAGE[1], position: 5 }, { device: PAGE[2], position: 0 }]);
});

test('opendeck: the shrunken image shown while pressed is not sent', async () => {
  const { server, board } = await setup();
  server.image(PAGE[0], 0, HALVES);
  await until(() => board.images.size === 1, 'image');
  const before = board.keys.get(0).image;
  board.say('E,0,1');
  await until(() => server.all('keyDown').length, 'down');
  server.image(PAGE[0], 0, GREEN); // 押している間の画像
  await until(() => board.keys.get(0).flags & 1, 'pressed mark');
  await sleep(100);
  board.say('E,0,0');
  await until(() => server.all('keyUp').length, 'up');
  server.image(PAGE[0], 0, HALVES);
  await sleep(400);
  assert.equal(board.keys.get(0).image, before);
  assert.equal(board.images.size, 1);

  board.say('E,0,1'); // 押したことで絵が変わるボタン
  board.say('E,0,0');
  await until(() => server.all('keyUp').length === 2, 'up');
  server.image(PAGE[0], 0, GREEN);
  await until(() => board.images.has(board.keys.get(0).image) && board.keys.get(0).image !== before, 'new image');
});

test('opendeck: a button that changes while it is held is updated before the release', async () => {
  const { server, board } = await setup();
  server.image(PAGE[0], 0, HALVES);
  await until(() => board.images.size === 1, 'image');
  const before = board.keys.get(0).image;
  board.say('E,0,1');
  await until(() => server.all('keyDown').length, 'down');
  server.image(PAGE[0], 0, HALVES); // 縮めた画像
  server.image(PAGE[0], 0, GREEN); // 押したことで変わった中身
  await until(() => board.images.has(board.keys.get(0).image) && board.keys.get(0).image !== before, 'new image');
  assert.equal(server.all('keyUp').length, 0);
  assert.ok(board.keys.get(0).flags & 1);

  board.say('E,0,0');
  await until(() => server.all('keyUp').length, 'up');
  server.image(PAGE[0], 0, HALVES);
  await until(() => board.keys.get(0).image === before, 'old image');
});

test('opendeck: sync copies the hidden pages, and clearing works', async () => {
  const { server, board } = await setup();
  for (const page of PAGE) for (let i = 0; i < 24; i++) server.image(page, i, page === PAGE[2] && i === 7 ? GREEN : null);
  await sleep(50);
  assert.equal(board.images.size, 0);
  board.say('M');
  await until(() => board.images.size === 1, 'hidden page');
  server.image(PAGE[0], 1, HALVES);
  await until(() => board.keys.get(1)?.image?.length === 22, 'image');
  server.send({ event: 'setImage', device: PAGE[0], controller: null, position: null, image: null });
  await until(() => board.keys.get(1).image === '-', 'cleared');
});

test('opendeck: a single page has no page buttons', async () => {
  const { server, board } = await setup({ pages: 1 });
  await until(() => server.all('registerDevice').length, 'registered');
  assert.equal(server.all('registerDevice')[0].name, 'SKJAR 0123');
  assert.ok(board.messages.includes('S,1,1,0'));
});

test('opendeck: the program ends with OpenDeck', async () => {
  const server = await new FakeOpenDeck().start();
  cleanups.push(() => server.stop());
  const program = fileURLToPath(new URL('../src/opendeck-plugin.js', import.meta.url));
  const child = spawn(process.execPath, [program, '-port', String(server.port), '-pluginUUID', PLUGIN,
    '-registerEvent', 'registerPlugin', '-info', '{"a":"-port"}']);
  const code = new Promise((resolve) => child.on('exit', resolve));
  await until(() => server.received.length, 'registered');
  assert.deepEqual(server.received[0], { event: 'registerPlugin', uuid: PLUGIN });
  server.socket.destroy();
  assert.equal(await code, 0);
});

test('pack: one folder, with the entry point and the options', () => {
  const data = pack({ pages: 2 });
  const files = new Map();
  for (let at = 0; data.readUInt32LE(at) === 0x04034b50; ) {
    const [packed, name] = [data.readUInt32LE(at + 18), data.readUInt16LE(at + 26)];
    const start = at + 30 + name;
    files.set(data.toString('utf8', at + 30, start), data.subarray(start, start + packed));
    at = start + packed;
  }
  const read = (name) => JSON.parse(inflateRawSync(files.get(`${PLUGIN}/${name}`)));
  assert.ok([...files.keys()].every((name) => name.startsWith(`${PLUGIN}/`)));
  assert.equal(read('manifest.json').DeviceNamespace, 'sj');
  assert.ok(files.has(`${PLUGIN}/${read('manifest.json').CodePath}`));
  assert.deepEqual(read('options.json'), { pages: 2 });
  assert.ok(![...files.keys()].some((name) => name.includes('/test/')));
});
