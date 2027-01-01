import assert from 'node:assert/strict';
import { createHmac } from 'node:crypto';
import http from 'node:http';
import { test } from 'node:test';

import { clipUtf8 } from '../src/deck.js';
import { ImageStore, imageId } from '../src/images.js';
import { crc8, formatLine, LINE_MAX, LineReader, parseLine } from '../src/line.js';
import { decodePng, encodePng } from '../src/png.js';
import { formatMessage, parseParameters, versionAtLeast } from '../src/satellite.js';
import { isDeckPort } from '../src/serial.js';
import { Transport } from '../src/transport.js';
import { ImageServer, localAddressFor } from '../src/wifi.js';
import { picture } from './helpers.js';

test('line: CRC, format and parse', () => {
  assert.equal(crc8('123456789'), 0xf4); // CRC-8/SMBUS の決まった答え
  const line = formatLine('H,1,5');
  assert.equal(parseLine(line.trimEnd()), 'H,1,5');
  assert.equal(parseLine(`log text ${line.trimEnd()}`), 'H,1,5');
  assert.equal(parseLine(line.trimEnd().replace('H', 'h')), null);
  assert.throws(() => formatLine('x'.repeat(LINE_MAX)));
});

test('line: reader joins pieces and drops noise', () => {
  const reader = new LineReader();
  const text = `noise\n${formatLine('A,1,2')}$SK,KEY,1*00\n${formatLine('P,1')}`;
  const out = [];
  for (const c of text) out.push(...reader.push(Buffer.from(c)));
  assert.deepEqual(out, ['A,1,2', 'P,1']);
});

test('png: every colour kind survives', () => {
  for (const noise of [false, true]) {
    const rgb = picture(136, 3, noise);
    const image = decodePng(encodePng(136, 136, rgb));
    assert.equal(image.width, 136);
    assert.ok(image.rgb.equals(rgb));
  }
  assert.equal(decodePng(Buffer.alloc(100)), null);
});

test('images: same pixels give the same id, old ones are dropped', () => {
  const store = new ImageStore(150000);
  const rgb = picture(136, 1);
  const png = encodePng(136, 136, rgb);
  const a = store.addBitmap(rgb.toString('base64'), 136);
  const b = store.addBitmap(`data:image/png;base64,${png.toString('base64')}`, 136);
  assert.equal(a, b);
  assert.equal(a, imageId(store.get(a)));
  assert.equal(a.length, 22);
  assert.equal(store.addBitmap('AAAA', 136), null);
  assert.equal(store.addBitmap('data:image/webp;base64,AAAA', 136), null);
  for (let i = 0; i < 4; i++) store.addBitmap(picture(136, 10 + i, true).toString('base64'), 136);
  assert.equal(store.get(a), undefined);
});

test('satellite: parameters round trip', () => {
  const line = formatMessage('X', { A: 'say "hi" \\ there', B: true, C: 5 });
  const args = parseParameters(line.trimEnd().slice(2));
  assert.equal(args.get('A'), 'say "hi" \\ there');
  assert.equal(args.get('B'), '1');
  assert.equal(args.get('C'), '5');
  assert.ok(versionAtLeast('1.14.0', '1.7.0'));
  assert.ok(!versionAtLeast('1.6.1', '1.7.0'));
});

test('text is cut between characters', () => {
  assert.equal(clipUtf8('あいう', 7).toString(), 'あい');
  assert.equal(clipUtf8('abc', 7).toString(), 'abc');
});

test('serial: only the deck port of a SKJAR', () => {
  const port = { vendorId: '1209', productId: '0001' };
  assert.ok(isDeckPort({ ...port, pnpId: 'USB\\VID_1209&PID_0001&MI_05\\7&1' }));
  assert.ok(!isDeckPort({ ...port, pnpId: 'USB\\VID_1209&PID_0001&MI_03\\7&1' }));
  assert.ok(isDeckPort({ ...port, pnpId: 'usb-x_SKJAR-if05' }));
  assert.ok(isDeckPort(port));
  assert.ok(!isDeckPort({ vendorId: '2E8A', productId: '0001' }));
});

/** 2 つの Transport はどちらも H を送る側なので、相手は手で書く */
function openTransport(handlers = {}) {
  const out = [];
  const queue = [];
  const events = [];
  const t = new Transport((body) => out.push(body), {
    open: () => events.push('open'),
    close: (reason) => events.push(`close ${reason}`),
    message: (msg) => events.push(msg),
    next: () => queue.shift() ?? null,
    ...handlers,
  });
  t.tick(0);
  assert.equal(out.shift(), `H,1,${t.sid}`);
  t.receive(`h,1,${t.sid},0123456789abcdef,12,3,136`, 1);
  assert.deepEqual(events.splice(0), ['open']);
  return { t, out, queue, events };
}

test('transport: window, resend and ack', () => {
  const { t, out, queue } = openTransport();
  for (let i = 0; i < 10; i++) queue.push(`m${i}`);
  t.pump(10);
  assert.equal(out.length, 8);
  out.length = 0;
  t.receive(`A,${t.sid},3`, 20);
  assert.deepEqual(out.splice(0).map((l) => l.split(',')[4]), ['m8', 'm9']);
  t.tick(600);
  assert.deepEqual(out.filter((l) => l[0] === 'D').map((l) => l.split(',')[4]), ['m3', 'm4', 'm5', 'm6', 'm7', 'm8', 'm9']);
});

test('transport: duplicates and gaps are not delivered', () => {
  const { t, events } = openTransport();
  t.receive(`D,${t.sid},0,0,E,1,1`, 2);
  t.receive(`D,${t.sid},0,0,E,1,1`, 3);
  t.receive(`D,${t.sid},2,0,E,3,1`, 4);
  t.receive(`D,${t.sid},1,0,E,2,1`, 5);
  assert.deepEqual(events, ['E,1,1', 'E,2,1']);
});

test('transport: a stuck message closes the session and is not sent again', () => {
  const { t, out, queue, events } = openTransport();
  const old = t.sid;
  queue.push('late');
  t.pump(10);
  t.receive(`P,${old}`, 1000);
  t.tick(1600);
  assert.equal(events[0], 'close messages are not getting through');
  assert.notEqual(t.sid, old);
  out.length = 0;
  t.receive(`h,1,${t.sid},0123456789abcdef,12,3,136`, 1700);
  t.tick(1800);
  assert.ok(!out.some((l) => l.includes('late')));
});

test('transport: silence and restart', () => {
  const a = openTransport();
  a.t.tick(3100);
  assert.deepEqual(a.events, ['close no answer']);
  const b = openTransport();
  b.t.receive('R,0', 10); // 前のセッションの行への、遅れた答え
  assert.deepEqual(b.events, []);
  b.t.receive(`R,${b.t.sid}`, 10);
  assert.deepEqual(b.events, ['close the app does not know this session']);
});

test('transport: sequence numbers wrap', () => {
  const { t, out, queue, events } = openTransport();
  for (let i = 0; i < 600; i++) {
    queue.push(`m${i}`);
    t.pump(i);
    assert.equal(out.at(-1).split(',')[2], String(i & 0xff));
    t.receive(`D,${t.sid},${i & 0xff},${(i + 1) & 0xff},r${i}`, i);
  }
  assert.equal(events.length, 600);
});

test('wifi: picks the address on the same network', () => {
  const list = {
    lo: [{ address: '127.0.0.1', family: 'IPv4', internal: true }],
    vpn: [{ address: '10.0.0.4', family: 'IPv4', internal: false }],
    lan: [{ address: 'fe80::1', family: 'IPv6', internal: false }, { address: '192.168.1.7', family: 'IPv4', internal: false }],
  };
  assert.equal(localAddressFor('192.168.1.50/24', list), '192.168.1.7');
  assert.equal(localAddressFor('192.168.2.50/24', list), null);
  assert.equal(localAddressFor('200.1.1.1/0', list), null);
});

test('wifi: only signed, fresh requests from the SKJAR are served', async () => {
  const store = new ImageStore();
  const id = store.addBitmap(picture(136, 5).toString('base64'), 136);
  const server = new ImageServer(store);
  const get = ({ port, key }, path, n, sign = path) => new Promise((resolve, reject) => {
    const mac = createHmac('sha256', Buffer.from(key, 'base64url')).update(`GET ${sign} ${n}`).digest('hex');
    http.get({ host: '127.0.0.1', port, path, headers: { 'X-Skjar-Auth': `${n}:${mac}` }, agent: false }, (r) => {
      const parts = [];
      r.on('data', (d) => parts.push(d)).on('end', () => resolve({ status: r.statusCode, body: Buffer.concat(parts) }));
    }).on('error', reject);
  });
  let offer = await server.start('127.0.0.1', '127.0.0.1');
  const ok = await get(offer, `/i/${id}`, 1);
  assert.equal(ok.status, 200);
  assert.equal(imageId(ok.body), id);
  assert.equal((await get(offer, `/i/${id}`, 1)).status, 403);
  assert.equal((await get(offer, `/i/${id}`, 2, '/i/other')).status, 403);
  assert.equal((await get({ ...offer, key: 'AAAAAAAAAAAAAAAAAAAAAA' }, `/i/${id}`, 3)).status, 403);
  assert.equal((await get(offer, `/i/${'x'.repeat(22)}`, 4)).status, 404);
  assert.equal((await get(offer, '/../package.json', 5)).status, 404);
  offer = await server.start('127.0.0.1', '10.1.1.1');
  assert.equal((await get(offer, `/i/${id}`, 1)).status, 403);
  server.stop();
});
