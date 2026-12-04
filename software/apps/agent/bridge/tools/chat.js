#!/usr/bin/env node
// ブリッジを端末から試すための、行だけのクライアント（CM0 のアプリの代わり）。
//
//   node tools/chat.js --agent claude                 新しいセッション
//   node tools/chat.js --agent codex --list           セッションの一覧
//   node tools/chat.js --agent codex --resume <id>    続きから
//   node tools/chat.js --via "ssh pc skjar-agent-bridge" ...   SSH 越し（CM0 と同じ道）
//
// 打った行をそのまま送る。承認を聞かれたら y（許可）/ s（このセッションでは聞かない）/ n（拒否）。
// ターンの途中で /stop と打つと中断、/quit で終わる。--events で受けた行をそのまま出す

import { spawn } from 'node:child_process';
import { dirname, join } from 'node:path';
import { createInterface } from 'node:readline';
import { fileURLToPath } from 'node:url';

function parseArgs(argv) {
  const args = { agent: 'claude', list: false, events: false, approve: '' };
  for (let i = 0; i < argv.length; i += 1) {
    const arg = argv[i];
    if (arg === '--agent') args.agent = argv[++i];
    else if (arg === '--resume') args.resume = argv[++i];
    else if (arg === '--cwd') args.cwd = argv[++i];
    else if (arg === '--via') args.via = argv[++i];
    else if (arg === '--approve') args.approve = argv[++i]; // 聞かずに答える（y / s / n）。試験用
    else if (arg === '--list') args.list = true;
    else if (arg === '--events') args.events = true;
    else throw new Error(`unknown option ${arg}`);
  }
  return args;
}

const args = parseArgs(process.argv.slice(2));
const here = dirname(fileURLToPath(import.meta.url));
const bridge = args.via
  ? spawn(args.via, { shell: true, stdio: ['pipe', 'pipe', 'inherit'] })
  : spawn(process.execPath, [join(here, '..', 'src', 'main.js')], { stdio: ['pipe', 'pipe', 'inherit'] });

const send = (request) => bridge.stdin.write(`${JSON.stringify(request)}\n`);
const out = (text) => process.stdout.write(text);
const decisions = { y: 'allow', s: 'allow_session', n: 'deny' };

let opened = false;
let inTurn = false;
let approval = null; // 答えを待っている承認の id
let inText = false;
let wantQuit = false;
const queued = []; // ターンの途中に打った行

const input = createInterface({ input: process.stdin });

function flushText() {
  if (inText) out('\n');
  inText = false;
}

function next() {
  if (!opened || inTurn || approval) return;
  if (queued.length) {
    send({ op: 'send', text: queued.shift() });
    inTurn = true;
  } else if (wantQuit) {
    bridge.stdin.end();
  } else {
    out('> ');
  }
}

function onEvent(event) {
  if (args.events) out(`${JSON.stringify(event)}\n`);
  switch (event.ev) {
    case 'ready':
      if (args.list) send({ op: 'list', agent: args.agent, limit: 20 });
      else send({ op: 'open', agent: args.agent, session: args.resume ?? null, cwd: args.cwd ?? null });
      break;
    case 'sessions':
      for (const item of event.items) {
        out(`${item.id}  ${new Date(item.updated).toISOString().slice(0, 16)}  ${item.title}\n    ${item.cwd}\n`);
      }
      bridge.stdin.end();
      break;
    case 'opened':
      out(`[${event.agent}] ${event.session ?? '(new session)'}  ${event.cwd}\n`);
      break;
    case 'history':
      out(`${event.role === 'user' ? '> ' : ''}${event.text}\n\n`);
      break;
    case 'history_end':
      opened = true;
      next();
      break;
    case 'text':
      out(event.delta);
      inText = true;
      break;
    case 'text_end':
      flushText();
      break;
    case 'tool':
      flushText();
      if (event.state === 'start') out(`  [${event.name}] ${event.summary.split('\n')[0]}\n`);
      else out(`  [${event.name}] ${event.ok ? 'ok' : 'failed'}\n`);
      break;
    case 'approval':
      flushText();
      out(`\n? ${event.title}\n${event.detail}\n`);
      if (args.approve) {
        send({ op: 'approve', id: event.id, decision: decisions[args.approve] });
      } else {
        approval = event.id;
        out(event.can_session ? '  y / s / n ? ' : '  y / n ? ');
      }
      break;
    case 'approval_done':
      if (approval === event.id) approval = null;
      break;
    case 'turn':
      if (event.state === 'end') {
        flushText();
        if (event.status !== 'ok') out(`  (${event.status}${event.error ? `: ${event.error}` : ''})\n`);
        inTurn = false;
        next();
      }
      break;
    case 'error':
      flushText();
      out(`  error: ${event.message}\n`);
      if (!inTurn) next();
      break;
    default:
      break;
  }
}

createInterface({ input: bridge.stdout }).on('line', (line) => {
  try {
    onEvent(JSON.parse(line));
  } catch {
    out(`  (not JSON) ${line}\n`);
  }
});
bridge.on('exit', (code) => process.exit(code ?? 0));

input.on('line', (line) => {
  const text = line.trim();
  if (approval) {
    const decision = decisions[text.toLowerCase()];
    if (decision) send({ op: 'approve', id: approval, decision });
    else out('  y / s / n ? ');
    return;
  }
  if (text === '/quit') {
    bridge.stdin.end();
  } else if (text === '/stop') {
    send({ op: 'interrupt' });
  } else if (text) {
    queued.push(text);
    next();
  } else {
    next();
  }
});
// 入力が閉じたら（パイプで行を流し込んだとき）、残りのターンを終えてから終わる
input.on('close', () => {
  wantQuit = true;
  next();
});

send({ op: 'hello' });
