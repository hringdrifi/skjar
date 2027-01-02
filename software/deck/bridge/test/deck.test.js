// ブリッジ全体：にせの Companion と、にせの CM0 の間で動かす

import assert from 'node:assert/strict';
import { after, test } from 'node:test';

import { Deck } from '../src/deck.js';
import { formatLine } from '../src/line.js';
import { FakeCm0, FakeCompanion, picture, sleep, until } from './helpers.js';

const cleanups = [];
after(async () => {
  for (const cleanup of cleanups) await cleanup();
});

async function setup({ companion = {}, cm0 = {}, options = {} } = {}) {
  const server = await new FakeCompanion(companion).start();
  const board = new FakeCm0(cm0);
  const log = [];
  const deck = new Deck((body) => {
    formatLine(body); // 長すぎる行は、ここで例外になる
    setImmediate(() => board.receive(body));
  }, { host: '127.0.0.1', port: server.port, wifi: false, syncPages: 3, version: '0', ...options }, (t) => log.push(t));
  board.attach(deck);
  const timer = setInterval(() => deck.tick(), 10);
  cleanups.push(async () => {
    clearInterval(timer);
    deck.shutdown();
    board.stop();
    await server.stop();
  });
  if (!companion.addError) await until(() => board.messages.some((m) => m.startsWith('S,1')), 'surface ready', 10000);
  return { server, board, deck, log };
}

const rgb = (seed, noise) => picture(136, seed, noise).toString('base64');

test('registers a surface and passes presses both ways', async () => {
  const { server, board } = await setup();
  const [add] = server.all('ADD-DEVICE');
  assert.equal(add.get('DEVICEID'), 'skjar:0123456789abcdef');
  assert.equal(add.get('KEYS_TOTAL'), '36');
  assert.equal(add.get('KEYS_PER_ROW'), '12');
  assert.equal(add.get('BITMAP_FORMAT'), 'png');
  board.say('E,5,1');
  board.say('E,5,0');
  board.say('E,99,1');
  board.say('G,1');
  await until(() => server.all('CHANGE-PAGE').length, 'page');
  assert.deepEqual(server.all('KEY-PRESS').map((a) => [a.get('KEY'), a.get('PRESSED')]), [['5', '1'], ['5', '0']]);
  assert.equal(server.all('CHANGE-PAGE')[0].get('DIRECTION'), '1');
});

test('shows text first, then the image, and does not send an image twice', async () => {
  const { server, board } = await setup();
  server.key(0, { text: '録画\n開始', BITMAP: rgb(3) });
  server.key(1, { text: 'only text' });
  await until(() => board.images.size === 1, 'image');
  await until(() => board.text(1) === 'only text', 'text');
  assert.equal(board.text(0), '録画\n開始');
  assert.equal(board.keys.get(0).bg, '102030');
  const chunks = () => board.messages.filter((m) => m[0] === 'C').length;
  const before = chunks();
  server.key(13, { BITMAP: rgb(3) });
  await until(() => board.keys.get(13)?.image === board.keys.get(0).image, 'same image');
  await sleep(50);
  assert.equal(chunks(), before);
});

test('long text fits the lines', async () => {
  const { server, board } = await setup();
  server.key(35, { text: 'あ'.repeat(200) });
  await until(() => board.text(35) === 'あ'.repeat(80), 'text');
});

test('survives lost lines', async () => {
  let n = 0;
  const { server, board } = await setup({ cm0: { lose: (body) => body[0] !== 'H' && body[0] !== 'h' && ++n % 11 === 0 } });
  for (let key = 0; key < 12; key++) server.key(key, { BITMAP: rgb(key + 1) });
  for (let i = 0; i < 6; i++) board.say(`E,${i},1`);
  await until(() => server.all('KEY-PRESS').length === 6, 'presses', 15000);
  await until(() => [...Array(12).keys()].every((k) => board.images.has(board.keys.get(k)?.image)), 'images', 30000);
  // 行が続けて落ちると、つなぎ直して、押しているボタンを離す。押したことが二重に届いていないかだけを見る
  const down = server.all('KEY-PRESS').filter((a) => a.get('PRESSED') !== 'false' && a.get('PRESSED') !== '0');
  assert.deepEqual(down.map((a) => a.get('KEY')), ['0', '1', '2', '3', '4', '5']);
});

test('the current page comes first and a press is not held up by images', async () => {
  const { server, board } = await setup();
  for (let key = 0; key < 4; key++) server.key(key, { BITMAP: rgb(key + 50, true) }); // 1 枚 55 KB
  await until(() => board.messages.some((m) => m[0] === 'C'), 'transfer');
  const old = board.keys.get(0).image;
  server.key(0, { page: 2, BITMAP: rgb(3) });
  await until(() => board.images.has(board.keys.get(0).image), 'new image');
  assert.ok(!board.images.has(old));
  board.say('E,7,1');
  await until(() => server.all('KEY-PRESS').length, 'press');
  assert.ok(board.images.size < 4);
});

test('an app restart in the middle resumes with everything', async () => {
  const { server, board } = await setup();
  server.key(0, { BITMAP: rgb(60, true) });
  server.key(1, { text: 'two', pressed: true });
  await until(() => [...board.partial.values()][0]?.length > 3000, 'partial');
  const have = [...board.partial.values()][0].length;
  board.sid = 0; // メモリは空、受け取りかけは残っている
  await until(() => board.images.size === 1 && board.text(1) === 'two', 'resumed', 20000);
  const starts = board.messages.filter((m) => m[0] === 'I').map((m) => Number(m.split(',')[4]));
  assert.ok(starts.at(-1) >= have, `restarted from ${starts}`);
  assert.equal(board.keys.get(1).flags, 1);
});

test('a held button is released when the SKJAR disappears', async () => {
  const { server, board, deck } = await setup();
  board.say('E,2,1');
  await until(() => server.all('KEY-PRESS').length === 1, 'press');
  deck.disconnected('unplugged');
  await until(() => server.all('KEY-PRESS').length === 2, 'release');
  assert.equal(server.all('KEY-PRESS')[1].get('PRESSED'), '0');
});

test('reconnects to Companion', async () => {
  const { server, board } = await setup();
  server.drop();
  await until(() => board.messages.some((m) => m.startsWith('S,0')), 'lost');
  const count = board.messages.length;
  await until(() => board.messages.slice(count).some((m) => m.startsWith('S,1')), 'back');
  assert.equal(server.all('ADD-DEVICE').length, 2);
});

test('waiting for approval is shown', async () => {
  const { board } = await setup({ companion: { addError: 'Waiting for approval in Companion' } });
  await until(() => board.messages.some((m) => m.startsWith('S,2')), 'pending');
});

test('a changing image is delivered before it is shown, once a second', async () => {
  const { server, board } = await setup();
  for (let i = 0; i < 4; i++) {
    server.key(0, { BITMAP: rgb(i + 1) });
    await sleep(60);
  }
  await until(() => board.keys.get(0).flags & 2, 'dynamic');
  board.messages.length = 0;
  const end = Date.now() + 2500;
  for (let i = 10; Date.now() < end; i++) {
    server.key(0, { BITMAP: rgb(i, false) });
    await sleep(100);
  }
  const shown = board.messages.filter((m) => m.startsWith('K,0'));
  assert.ok(shown.length >= 2 && shown.length <= 4, `${shown.length} updates`);
  for (const m of shown) {
    const at = board.messages.indexOf(m);
    const id = m.split(',')[5];
    assert.ok(board.messages.slice(0, at).some((q) => q === `Q,${id},2`), 'offered first');
  }
});

test('toggling between known images is not a changing image', async () => {
  const { server, board } = await setup();
  for (let i = 0; i < 12; i++) {
    server.key(0, { BITMAP: rgb((i % 2) + 1), pressed: i % 2 === 1 });
    await sleep(20);
  }
  await until(() => board.images.size === 2, 'images');
  assert.ok(board.messages.filter((m) => m.startsWith('K,0')).every((m) => !(Number(m.split(',')[2]) & 2)));
});

test('prefetches the neighbouring pages, and all pages on request', async () => {
  const { server, board } = await setup();
  server.bitmaps.set('2/0/0', rgb(21));
  server.bitmaps.set('3/2/11', rgb(22));
  server.key(0, { text: 'a', page: 1 });
  await until(() => board.images.size === 1, 'page 2');
  board.say('M');
  await until(() => board.images.size === 2, 'page 3');
  await until(() => server.all('REMOVE-SUB').length === server.all('ADD-SUB').length, 'subscriptions removed');
  await until(() => board.messages.at(-1).startsWith('O,0,0'), 'progress is cleared');
});

test('works without subscriptions', async () => {
  const { server, board, log } = await setup();
  server.subscriptions = false;
  server.key(0, { text: 'a', page: 1 });
  await until(() => log.some((t) => t.includes('not prefetched')), 'message');
  server.key(1, { text: 'b', page: 1 });
  await until(() => board.text(1) === 'b', 'still working');
  assert.equal(log.filter((t) => t.includes('not prefetched')).length, 1);
});

test('old Companion: no CAPS, raw RGB; new Companion: bitmap cache', async () => {
  const old = await setup({ companion: { api: '1.7.0', caps: null } });
  assert.ok(!old.server.all('ADD-DEVICE')[0].has('BITMAP_FORMAT'));
  assert.ok(old.board.messages.some((m) => m === 'S,1,0,0'));

  const now = await setup({ companion: { api: '1.18.0', caps: { SUBSCRIPTIONS: true, BITMAP_FORMATS: 'rgb,png', BITMAP_CACHE: true } } });
  assert.equal(now.server.all('BITMAP-CACHE').length, 1);
  now.server.key(0, { BITMAP: rgb(1), BITMAP_ID: 'x1' });
  now.server.key(5, { BITMAP_ID: 'x1' });
  await until(() => now.board.keys.get(5)?.image === now.board.keys.get(0)?.image && now.board.images.size === 1, 'by id');
});
