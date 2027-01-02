#!/usr/bin/env node
// SKJÁR の Deck の画面と、同じ PC の Bitfocus Companion をつなぐ常駐のブリッジ（../../README.md）

import { readFileSync } from 'node:fs';
import { parseArgs } from 'node:util';

import { runApp } from './run-app.js';

const USAGE = `usage: skjar-deck-bridge [--companion <host[:port]>] [--wifi] [--sync-pages <n>] [--port <COMn>]...
                         [--exec <command>] [--verbose]

  --companion   Companion's Satellite API (default 127.0.0.1:16622)
  --wifi        let the SKJAR fetch images over Wi-Fi (opens a port on this PC, for that SKJAR only)
  --sync-pages  how many pages to copy when syncing everything (default 10)
  --port        use this serial port instead of looking for one (may be repeated)
  --exec        run skjar-ui on this PC and talk to it, instead of a SKJAR on USB (for testing)`;

function options() {
  const { values } = parseArgs({
    options: {
      companion: { type: 'string', default: '127.0.0.1:16622' },
      wifi: { type: 'boolean', default: false },
      'sync-pages': { type: 'string', default: '10' },
      port: { type: 'string', multiple: true, default: [] },
      exec: { type: 'string' },
      verbose: { type: 'boolean', default: false },
      help: { type: 'boolean', default: false },
    },
  });
  if (values.help) {
    console.log(USAGE);
    process.exit(0);
  }
  const address = /^([^:]+)(?::(\d+))?$/.exec(values.companion);
  const syncPages = Number(values['sync-pages']);
  if (!address) throw new Error('--companion must be host or host:port');
  if (!Number.isInteger(syncPages) || syncPages < 0 || syncPages > 99) throw new Error('--sync-pages must be 0 to 99');
  return {
    host: address[1],
    port: Number(address[2] ?? 16622),
    wifi: values.wifi,
    syncPages,
    ports: values.port,
    exec: values.exec,
    verbose: values.verbose,
    version: JSON.parse(readFileSync(new URL('../package.json', import.meta.url), 'utf8')).version,
  };
}

async function main() {
  const opt = options();
  const log = (text, quiet = false) => {
    if (!quiet || opt.verbose) console.error(`${new Date().toLocaleTimeString('sv')} ${text}`);
  };
  let runner;
  if (opt.exec) {
    runner = runApp(opt, log);
  } else {
    const { SerialWatcher } = await import('./serial.js');
    runner = new SerialWatcher(opt, log);
    runner.start();
  }
  let stopping = false;
  const stop = async () => {
    if (stopping) return;
    stopping = true;
    await Promise.race([runner.stop(), new Promise((resolve) => setTimeout(resolve, 1000))]);
    setTimeout(() => process.exit(0), 200);
  };
  process.on('SIGINT', stop);
  process.on('SIGTERM', stop);
}

main().catch((error) => {
  console.error(error.message);
  process.exit(2);
});
