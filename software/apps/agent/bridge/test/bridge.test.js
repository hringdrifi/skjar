// ブリッジのテスト（node --test）。Claude の SDK と Codex の app-server は、にせものに差し替える

import assert from 'node:assert/strict';
import { EventEmitter } from 'node:events';
import { PassThrough } from 'node:stream';
import { createInterface } from 'node:readline';
import { test } from 'node:test';

import { Bridge } from '../src/bridge.js';
import { ClaudeBackend, eventsFromMessage, historyFromMessages } from '../src/claude.js';
import { CodexBackend, eventsFromNotification, historyFromTurns } from '../src/codex.js';
import { clip, clipTail, describeToolInput, splitDelta } from '../src/protocol.js';

const tick = () => new Promise((resolve) => setTimeout(resolve, 5));

/** cond が真になるまで待つ（1 秒まで） */
async function until(cond) {
  for (let i = 0; i < 200 && !cond(); i += 1) await tick();
  assert.ok(cond(), 'timed out');
}

test('clip keeps whole characters and marks the cut', () => {
  assert.equal(clip('abc', 5), 'abc');
  assert.equal(clip('あいうえお', 3), 'あいう…');
  assert.equal(clip('😀😀😀', 2), '😀😀…');
  assert.equal(clipTail('abcdef', 3), '…def');
  assert.deepEqual(splitDelta('abcde', 2), ['ab', 'cd', 'e']);
});

test('describeToolInput picks the part worth showing', () => {
  assert.equal(describeToolInput('Bash', { command: 'ls -l' }), 'ls -l');
  assert.equal(describeToolInput('Read', { file_path: 'a.txt' }), 'a.txt');
  assert.equal(describeToolInput('Edit', { file_path: 'a.txt', old_string: 'x', new_string: 'y' }), 'a.txt\n- x\n+ y');
  assert.equal(describeToolInput('Other', { a: 1 }), '{"a":1}');
});

test('claude: history keeps what people and the model said', () => {
  const history = historyFromMessages([
    { type: 'user', message: { content: 'hello' }, parent_tool_use_id: null },
    { type: 'user', message: { content: '<system-reminder>x</system-reminder>' }, parent_tool_use_id: null },
    { type: 'assistant', message: { content: [{ type: 'tool_use', id: 't', name: 'Bash', input: {} }] }, parent_tool_use_id: null },
    { type: 'user', message: { content: [{ type: 'tool_result', tool_use_id: 't', content: 'out' }] }, parent_tool_use_id: null },
    { type: 'assistant', message: { content: [{ type: 'text', text: 'hi' }] }, parent_tool_use_id: null },
    { type: 'assistant', message: { content: [{ type: 'text', text: 'inner' }] }, parent_tool_use_id: 'sub' },
  ]);
  assert.deepEqual(history, [
    { role: 'user', text: 'hello' },
    { role: 'assistant', text: 'hi' },
  ]);
});

test('claude: stream events become text, tool start and tool end', () => {
  const state = { textId: null, seq: 0, tools: new Map() };
  const run = (message) => eventsFromMessage({ parent_tool_use_id: null, ...message }, state);
  assert.deepEqual(run({ type: 'stream_event', event: { type: 'content_block_start', content_block: { type: 'text' } } }), []);
  assert.deepEqual(run({ type: 'stream_event', event: { type: 'content_block_delta', delta: { type: 'text_delta', text: 'Hi' } } }), [
    { ev: 'text', id: 't1', delta: 'Hi' },
  ]);
  assert.deepEqual(run({ type: 'stream_event', event: { type: 'content_block_stop' } }), [{ ev: 'text_end', id: 't1' }]);
  assert.deepEqual(
    run({ type: 'assistant', message: { content: [{ type: 'tool_use', id: 'u1', name: 'Bash', input: { command: 'ls' } }] } }),
    [{ ev: 'tool', id: 'u1', state: 'start', name: 'Bash', summary: 'ls' }],
  );
  assert.deepEqual(
    run({ type: 'user', message: { content: [{ type: 'tool_result', tool_use_id: 'u1', content: 'a.txt', is_error: false }] } }),
    [{ ev: 'tool', id: 'u1', state: 'end', name: 'Bash', ok: true, output: 'a.txt' }],
  );
  // サブエージェントの中の文章は出さない
  assert.deepEqual(
    eventsFromMessage(
      { type: 'stream_event', parent_tool_use_id: 'sub', event: { type: 'content_block_delta', delta: { type: 'text_delta', text: 'x' } } },
      state,
    ),
    [],
  );
});

/** にせものの SDK。prompt を読み、1 回の送信ごとにツールの承認を 1 つ求めてから答える */
function fakeQuery(log) {
  return ({ prompt, options }) => {
    log.options = options;
    const controller = new AbortController();
    async function* run() {
      yield { type: 'system', subtype: 'init', session_id: 's-new', model: 'm' };
      for await (const message of prompt) {
        log.prompts.push(message.message.content);
        const verdict = await options.canUseTool(
          'Bash',
          { command: 'rm x' },
          { signal: controller.signal, title: 'Claude wants to run rm x', suggestions: [{ type: 'addRules', rules: [], behavior: 'allow', destination: 'localSettings' }] },
        );
        log.verdicts.push(verdict);
        yield { type: 'stream_event', parent_tool_use_id: null, event: { type: 'content_block_delta', delta: { type: 'text_delta', text: verdict.behavior } } };
        yield { type: 'result', subtype: 'success', is_error: false, result: verdict.behavior };
      }
    }
    const stream = run();
    stream.interrupt = async () => {
      log.interrupted = true;
    };
    stream.close = () => controller.abort();
    return stream;
  };
}

test('claude: a turn asks for approval and goes on with the answer', async () => {
  const events = [];
  const log = { prompts: [], verdicts: [] };
  const backend = new ClaudeBackend((event) => events.push(event), {
    queryFn: fakeQuery(log),
    listFn: async () => [{ sessionId: 's-old', summary: 'Old one', lastModified: 5, cwd: '/proj' }],
    messagesFn: async () => [{ type: 'user', message: { content: 'earlier' }, parent_tool_use_id: null }],
  });

  assert.deepEqual(await backend.list(10), [{ id: 's-old', title: 'Old one', cwd: '/proj', updated: 5 }]);
  const opened = await backend.open({ session: 's-old', cwd: null });
  assert.equal(opened.cwd, '/proj');
  assert.deepEqual(opened.history, [{ role: 'user', text: 'earlier' }]);

  backend.send('do it');
  await until(() => events.some((event) => event.ev === 'approval'));
  assert.equal(log.options.resume, 's-old');
  assert.equal(log.options.cwd, '/proj');
  const approval = events.find((event) => event.ev === 'approval');
  assert.equal(approval.title, 'Claude wants to run rm x');
  assert.equal(approval.detail, 'rm x');
  assert.equal(approval.can_session, true);
  assert.throws(() => backend.send('again'), /already running/);

  backend.approve(approval.id, 'allow_session');
  await until(() => events.some((event) => event.ev === 'turn' && event.state === 'end'));
  assert.equal(log.verdicts[0].behavior, 'allow');
  assert.deepEqual(log.verdicts[0].updatedInput, { command: 'rm x' });
  assert.equal(log.verdicts[0].updatedPermissions[0].destination, 'session');
  assert.deepEqual(
    events.map((event) => event.ev),
    ['turn', 'session', 'approval', 'approval_done', 'text', 'text_end', 'turn'],
  );
  assert.equal(events.at(-1).status, 'ok');

  // 2 回目は同じ query に流れる。拒否すると deny が返る
  events.length = 0;
  backend.send('once more');
  await until(() => events.some((event) => event.ev === 'approval'));
  backend.approve(events.find((event) => event.ev === 'approval').id, 'deny');
  await until(() => events.some((event) => event.ev === 'turn' && event.state === 'end'));
  assert.deepEqual(log.prompts, ['do it', 'once more']);
  assert.equal(log.verdicts[1].behavior, 'deny');

  await backend.close();
});

test('codex: notifications become text and tool events', () => {
  assert.deepEqual(eventsFromNotification('item/agentMessage/delta', { itemId: 'm1', delta: 'Hi' }), [
    { ev: 'text', id: 'm1', delta: 'Hi' },
  ]);
  assert.deepEqual(eventsFromNotification('item/completed', { item: { type: 'agentMessage', id: 'm1', text: 'Hi' } }), [
    { ev: 'text_end', id: 'm1' },
  ]);
  assert.deepEqual(eventsFromNotification('item/started', { item: { type: 'commandExecution', id: 'c1', command: 'ls' } }), [
    { ev: 'tool', id: 'c1', state: 'start', name: 'shell', summary: 'ls' },
  ]);
  assert.deepEqual(
    eventsFromNotification('item/completed', {
      item: { type: 'commandExecution', id: 'c1', command: 'ls', status: 'completed', exitCode: 1, aggregatedOutput: 'no' },
    }),
    [{ ev: 'tool', id: 'c1', state: 'end', name: 'shell', ok: false, output: 'no' }],
  );
  assert.deepEqual(eventsFromNotification('turn/completed', { turn: { status: 'failed', error: { message: 'boom' } } }), [
    { ev: 'turn', state: 'end', status: 'error', error: 'boom' },
  ]);
  assert.deepEqual(eventsFromNotification('error', { willRetry: true, error: { message: 'x' } }), []);
  assert.deepEqual(
    historyFromTurns([
      { items: [{ type: 'userMessage', content: [{ type: 'text', text: 'q' }] }, { type: 'reasoning' }, { type: 'agentMessage', text: 'a' }] },
    ]),
    [
      { role: 'user', text: 'q' },
      { role: 'assistant', text: 'a' },
    ],
  );
});

/** にせものの app-server。受けたリクエストを handler に渡し、返したものを result にする */
function fakeAppServer(handler) {
  const child = new EventEmitter();
  child.stdin = new PassThrough();
  child.stdout = new PassThrough();
  child.stderr = new PassThrough();
  child.kill = () => {};
  child.received = [];
  child.push = (message) => child.stdout.write(`${JSON.stringify(message)}\n`);
  createInterface({ input: child.stdin }).on('line', (line) => {
    const message = JSON.parse(line);
    child.received.push(message);
    if (message.method && message.id !== undefined) {
      child.push({ id: message.id, result: handler(message, child) ?? {} });
    }
  });
  return child;
}

test('codex: start a thread, approve a command, finish the turn', async () => {
  const events = [];
  let child;
  const backend = new CodexBackend((event) => events.push(event), {
    spawnFn: () => {
      child = fakeAppServer((message, self) => {
        if (message.method === 'thread/list') {
          return { data: [{ id: 'th0', name: null, preview: 'First\nprompt', cwd: '/proj', updatedAt: 7 }] };
        }
        if (message.method === 'thread/start') return { thread: { id: 'th1', turns: [] }, cwd: '/proj', model: 'gpt' };
        if (message.method === 'turn/start') {
          setTimeout(() => {
            self.push({ method: 'turn/started', params: { threadId: 'th1', turn: { id: 'tu1' } } });
            self.push({ method: 'item/started', params: { threadId: 'th1', item: { type: 'commandExecution', id: 'c1', command: 'ls' } } });
            self.push({ method: 'item/commandExecution/requestApproval', id: 0, params: { threadId: 'th1', itemId: 'c1', command: 'ls', cwd: '/proj' } });
            self.push({ method: 'item/agentMessage/delta', params: { threadId: 'other', itemId: 'x', delta: 'not ours' } });
          }, 1);
          return { turn: { id: 'tu1' } };
        }
        return {};
      });
      return child;
    },
  });

  assert.deepEqual(await backend.list(5), [{ id: 'th0', title: 'First prompt', cwd: '/proj', updated: 7000 }]);
  assert.equal(child.received[0].method, 'initialize');
  assert.deepEqual(child.received[1], { method: 'initialized' });

  const opened = await backend.open({ session: null, cwd: '/proj' });
  assert.deepEqual(opened, { session: 'th1', cwd: '/proj', model: 'gpt', history: [] });

  backend.send('list files');
  await until(() => events.some((event) => event.ev === 'approval'));
  const approval = events.find((event) => event.ev === 'approval');
  assert.equal(approval.id, '0');
  assert.equal(approval.detail, 'ls\n\ncwd: /proj');
  assert.ok(!events.some((event) => event.ev === 'text'), 'another thread must stay hidden');

  backend.approve('0', 'allow');
  await until(() => child.received.some((message) => message.id === 0 && message.result));
  assert.deepEqual(child.received.find((message) => message.id === 0 && message.result).result, { decision: 'accept' });

  await backend.interrupt();
  assert.deepEqual(child.received.at(-1).params, { threadId: 'th1', turnId: 'tu1' });

  child.push({ method: 'turn/completed', params: { threadId: 'th1', turn: { id: 'tu1', status: 'interrupted' } } });
  await until(() => events.some((event) => event.ev === 'turn' && event.state === 'end'));
  assert.equal(events.at(-1).status, 'interrupted');

  // 知らないリクエストには「できない」と返す
  child.push({ method: 'item/tool/requestUserInput', id: 9, params: { threadId: 'th1' } });
  await until(() => child.received.some((message) => message.id === 9));
  assert.equal(child.received.find((message) => message.id === 9).error.code, -32601);

  await backend.shutdown();
});

test('bridge: routes requests and reports errors', async () => {
  const events = [];
  const calls = [];
  const backend = {
    list: async (limit) => [{ id: 's', title: 't', cwd: '', updated: limit }],
    open: async (request) => ({ session: request.session, cwd: '/c', model: 'm', history: [{ role: 'user', text: 'old' }] }),
    send: (text) => calls.push(['send', text]),
    approve: (id, decision) => calls.push(['approve', id, decision]),
    interrupt: async () => calls.push(['interrupt']),
    close: async () => calls.push(['close']),
    shutdown: async () => {},
  };
  const bridge = new Bridge((event) => events.push(event), { claude: backend });

  await bridge.handle({ op: 'hello' });
  assert.equal(events[0].ev, 'ready');
  assert.deepEqual(events[0].agents, ['claude']);

  await bridge.handle({ op: 'send', text: 'early' });
  assert.deepEqual(events.at(-1), { ev: 'error', op: 'send', message: 'no open session' });

  await bridge.handle({ op: 'list', agent: 'claude', limit: 500 });
  assert.equal(events.at(-1).items[0].updated, 50); // 上限は 50

  await bridge.handle({ op: 'open', agent: 'claude', session: 'abc' });
  assert.deepEqual(
    events.slice(-3).map((event) => event.ev),
    ['opened', 'history', 'history_end'],
  );

  await bridge.handle({ op: 'send', text: 'hi' });
  await bridge.handle({ op: 'approve', id: 3, decision: 'deny' });
  await bridge.handle({ op: 'interrupt' });
  await bridge.handle({ op: 'close' });
  assert.deepEqual(calls, [['send', 'hi'], ['approve', '3', 'deny'], ['interrupt'], ['close']]);
  assert.deepEqual(events.at(-1), { ev: 'closed' });

  await bridge.handle({ op: 'list', agent: 'gemini' });
  assert.equal(events.at(-1).message, 'unknown agent gemini');
  await bridge.handle({ op: 'nope' });
  assert.equal(events.at(-1).message, 'unknown op nope');
});
