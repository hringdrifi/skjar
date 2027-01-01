import { spawn } from 'node:child_process';

import { Deck } from './deck.js';
import { formatLine, LineReader } from './line.js';

/** 確認用：PC の skjar-ui（--link -）を子プロセスで動かし、標準入力と標準エラーを UART の代わりにする */
export function runApp(opt, log) {
  const child = spawn(opt.exec, { shell: true, stdio: ['pipe', 'inherit', 'pipe'] });
  const deck = new Deck((body) => child.stdin.writable && child.stdin.write(formatLine(body)), opt, log);
  const reader = new LineReader();
  child.stderr.on('data', (data) => {
    if (opt.verbose) process.stderr.write(data);
    for (const body of reader.push(data)) deck.receive(body);
  });
  child.stdin.on('error', () => {});
  child.stdin.write('OUT,PC\nUSB,1\n');
  const timer = setInterval(() => deck.tick(), 50);
  child.on('exit', () => {
    clearInterval(timer);
    deck.shutdown();
    setTimeout(() => process.exit(0), 200);
  });
  return { stop: async () => deck.shutdown() };
}
