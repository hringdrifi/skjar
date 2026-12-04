#!/usr/bin/env node
// SKJÁR のエージェント用クライアント（CM0）と、PC の Claude Code / Codex をつなぐブリッジ。
//
// クライアントが SSH で起動し、標準入出力で 1 行 1 JSON をやり取りする（仕様は ../protocol.md）。
// 常駐はしない。標準入力が閉じたら（SSH が切れたら）終わる。
// 標準出力はクライアントとの行だけに使う。ログは標準エラーへ

import { createInterface } from 'node:readline';

import { Bridge } from './bridge.js';
import { ClaudeBackend } from './claude.js';
import { CodexBackend } from './codex.js';

function main() {
  const emit = (event) => process.stdout.write(`${JSON.stringify(event)}\n`);
  const bridge = new Bridge(emit, {
    claude: new ClaudeBackend(emit),
    codex: new CodexBackend(emit),
  });

  // 行は届いた順に 1 つずつ処理する（open の途中に send が来ても順番が入れ替わらない）。
  // send はターンの終わりを待たずに戻るので、ターンの途中の承認や中断も待たされない
  let chain = Promise.resolve();
  const lines = createInterface({ input: process.stdin });
  lines.on('line', (line) => {
    if (!line.trim()) return;
    let request;
    try {
      request = JSON.parse(line);
    } catch {
      emit({ ev: 'error', op: '', message: 'bad JSON' });
      return;
    }
    chain = chain.then(() => bridge.handle(request));
  });
  lines.on('close', async () => {
    await chain; // 受け取った行は最後まで処理する
    await bridge.shutdown();
    process.exit(0);
  });
}

main();
