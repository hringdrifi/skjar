#!/usr/bin/env node
// 確認用：skjar-ui を動かし、標準入出力を 115200 bps の線と同じ速さで通す（ブリッジの --exec に渡す）。
//   node tools/uart-proxy.js [--loss <%>] [--trace <file>] -- <skjar-ui のコマンド...>
// 終わるときに、流れたバイト数を標準出力に書く

import { spawn } from 'node:child_process';
import { createWriteStream } from 'node:fs';

const split = process.argv.indexOf('--');
const lossAt = process.argv.indexOf('--loss');
const loss = lossAt > 0 && lossAt < split ? Number(process.argv[lossAt + 1]) / 100 : 0;
const traceAt = process.argv.indexOf('--trace');
const trace = traceAt > 0 && traceAt < split ? createWriteStream(process.argv[traceAt + 1]) : null;
const started = Date.now();
const [command, ...args] = process.argv.slice(split + 1);
const child = spawn(command, args, { stdio: ['pipe', 'inherit', 'pipe'] });

function wire(from, write, arrow) {
  let buffer = '';
  let free = Date.now();
  const wire = { bytes: 0, lost: 0 };
  from.setEncoding('latin1');
  from.on('data', (data) => {
    buffer += data;
    const lines = buffer.split('\n');
    buffer = lines.pop();
    for (const line of lines) {
      const at = line.indexOf('$SK,');
      if (at < 0) {
        write(`${line}\n`);
        continue;
      }
      const length = line.length - at + 1;
      wire.bytes += length;
      free = Math.max(free, Date.now()) + (length * 10000) / 115200;
      const lost = Math.random() < loss;
      if (lost) wire.lost++;
      setTimeout(() => {
        trace?.write(`${Date.now() - started} ${arrow}${lost ? ' LOST' : ''} ${line.slice(at)}\n`);
        if (!lost) write(`${line}\n`);
      }, free - Date.now());
    }
  });
  return wire;
}

const down = wire(process.stdin, (line) => child.stdin.writable && child.stdin.write(line), '>');
const up = wire(child.stderr, (line) => process.stderr.write(line), '<');
child.stdin.on('error', () => {});
child.on('exit', (code) => {
  console.log(`uart: PC to CM0 ${down.bytes} bytes (${down.lost} lines lost), CM0 to PC ${up.bytes} bytes (${up.lost} lines lost)`);
  process.exit(code ?? 1);
});
