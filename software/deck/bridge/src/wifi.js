// Wi-Fi で画像を渡す HTTP の口（../../protocol.md の 5 章）。
// CM0 と同じネットワークにある PC のアドレス 1 つだけで待ち、CM0 のアドレスからの、鍵の合う要求だけに答える

import { createHmac, randomBytes, timingSafeEqual } from 'node:crypto';
import http from 'node:http';
import os from 'node:os';

function toNumber(ip) {
  const parts = ip.split('.').map(Number);
  if (parts.length !== 4 || parts.some((n) => !Number.isInteger(n) || n < 0 || n > 255)) return null;
  return parts.reduce((sum, n) => sum * 256 + n, 0);
}

/** CM0 のアドレス（"192.168.1.5/24"）と同じネットワークにある、この PC のアドレス。なければ null */
export function localAddressFor(remote, interfaces = os.networkInterfaces()) {
  const [ip, prefix] = remote.split('/');
  const address = toNumber(ip);
  const bits = Number(prefix);
  if (address === null || !(bits >= 8 && bits <= 30)) return null;
  const size = 2 ** (32 - bits);
  for (const list of Object.values(interfaces)) {
    for (const item of list ?? []) {
      if (item.internal !== ip.startsWith('127.') || (item.family !== 'IPv4' && item.family !== 4)) continue;
      if (Math.floor(toNumber(item.address) / size) === Math.floor(address / size)) return item.address;
    }
  }
  return null;
}

export class ImageServer {
  #images;
  #server = null;
  #key = null;
  #peer = '';
  #counter = 0;
  active = false; // 接続先を CM0 に渡した

  constructor(images) {
    this.#images = images;
  }

  /** @returns {Promise<{address: string, port: number, key: string}>} CM0 に渡す接続先 */
  async start(address, peer) {
    this.stop();
    this.#key = randomBytes(16);
    this.#peer = peer;
    this.#counter = 0;
    const server = http.createServer((request, response) => this.#handle(request, response));
    this.#server = server;
    server.keepAliveTimeout = 60000;
    server.maxConnections = 4;
    await new Promise((resolve, reject) => {
      server.once('error', reject);
      server.listen(0, address, resolve);
    });
    server.on('error', () => {});
    return { address, port: server.address().port, key: this.#key.toString('base64url') };
  }

  stop() {
    this.#server?.close();
    this.#server?.closeAllConnections();
    this.#server = null;
    this.#key = null;
  }

  #authorized(request) {
    const from = request.socket.remoteAddress?.replace(/^::ffff:/, '');
    const match = /^(\d{1,15}):([0-9a-f]{64})$/.exec(request.headers['x-skjar-auth'] ?? '');
    if (!this.#key || from !== this.#peer || !match) return false;
    const expected = createHmac('sha256', this.#key).update(`${request.method} ${request.url} ${match[1]}`).digest();
    if (!timingSafeEqual(expected, Buffer.from(match[2], 'hex'))) return false;
    if (Number(match[1]) <= this.#counter) return false; // 盗み見た要求の使い回し
    this.#counter = Number(match[1]);
    return true;
  }

  #handle(request, response) {
    request.resume();
    if (!this.#authorized(request)) {
      response.writeHead(403, { 'Content-Length': 0 }).end();
      return;
    }
    const match = /^\/i\/([\w-]{22})$/.exec(request.url);
    const png = request.method === 'GET' && match ? this.#images.get(match[1]) : null;
    if (!png) {
      response.writeHead(404, { 'Content-Length': 0 }).end();
      return;
    }
    response.writeHead(200, { 'Content-Type': 'image/png', 'Content-Length': png.length }).end(png);
  }
}
