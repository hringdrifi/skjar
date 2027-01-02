// OpenDeck が起動するプログラム（tools/pack-opendeck.js が、これを入口にしたプラグインを作る）。
// ログは標準エラーに出し、OpenDeck が logs/plugins のファイルに書く

import { readFileSync } from 'node:fs';
import { parseArgs } from 'node:util';

import { OpenDeck, OpenDeckClient } from './opendeck.js';
import { runApp } from './run-app.js';

const log = (text, quiet = false) => {
  if (!quiet) console.error(`${new Date().toLocaleTimeString('sv')} ${text}`);
};

/** プラグインのフォルダの options.json（なくてもよい。tools/pack-opendeck.js が書く） */
function readOptions() {
  let given = {};
  try {
    given = JSON.parse(readFileSync(new URL('../options.json', import.meta.url), 'utf8'));
  } catch (error) {
    if (error.code !== 'ENOENT') log(`options.json: ${error.message}`);
  }
  return { pages: 4, wifi: false, ports: [], verbose: false, ...given };
}

async function main() {
  // -port のような 1 本線の引数なので、2 本線に直して読む
  const args = process.argv.slice(2).map((arg) => arg.replace(/^-(port|pluginUUID|registerEvent|info)$/, '--$1'));
  const text = { type: 'string' };
  const { values } = parseArgs({ args, options: { port: text, pluginUUID: text, registerEvent: text, info: text } });
  if (!values.port || !values.pluginUUID) throw new Error('this program is started by OpenDeck');
  if (typeof WebSocket === 'undefined') throw new Error(`Node.js 22 or later is needed (this is ${process.version})`);

  const opt = readOptions();
  let runner = null;
  let stopping = false;
  const stop = async () => {
    if (stopping) return;
    stopping = true;
    await Promise.race([runner?.stop(), new Promise((resolve) => setTimeout(resolve, 1000))]);
    hub.close();
    setTimeout(() => process.exit(0), 200);
  };
  const hub = new OpenDeck({
    port: Number(values.port),
    uuid: values.pluginUUID,
    event: values.registerEvent ?? 'registerPlugin',
    onClose: stop, // OpenDeck が終わったら、いっしょに終わる
  }, log);
  const options = {
    ...opt,
    syncPages: opt.pages,
    createClient: (surface, images, deckLog) => new OpenDeckClient(hub, { ...surface, pages: opt.pages }, images, deckLog),
  };
  if (opt.exec) {
    runner = runApp(options, log);
  } else {
    const { SerialWatcher } = await import('./serial.js');
    runner = new SerialWatcher(options, log);
    runner.start();
  }
  process.on('SIGINT', stop);
  process.on('SIGTERM', stop);
}

main().catch((error) => {
  console.error(error.message);
  process.exit(2);
});
