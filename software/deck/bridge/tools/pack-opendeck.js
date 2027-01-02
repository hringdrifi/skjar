#!/usr/bin/env node
// ブリッジを、OpenDeck の「Install from file」で入れられる 1 つのファイルにする（../../README.md）

import { mkdirSync, readdirSync, readFileSync, writeFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';

import { NAMESPACE } from '../src/opendeck.js';
import { encodePng } from '../src/png.js';
import { zip } from '../src/zip.js';

const ROOT = fileURLToPath(new URL('..', import.meta.url));
export const PLUGIN = 'io.github.hringdrifi.skjar-deck.sdPlugin';
const SKIP = /\.(d\.ts|map|md|ts)$|android-|[\\/](test|\.bin)[\\/]/;

const USAGE = `usage: npm run pack-opendeck -- [--pages <n>] [--wifi] [--port <COMn>]... [--exec <command>] [--out <file>]

  --pages   pages of the deck, 1 to 10 (default 4). Each one is a device in OpenDeck
  --wifi    let the SKJAR fetch images over Wi-Fi
  --port    use this serial port instead of looking for one (may be repeated)
  --exec    run skjar-ui on this PC and talk to it, instead of a SKJAR on USB (for testing)`;

/** ボタンの並びの絵 */
function icon(size = 144) {
  const rgb = Buffer.alloc(size * size * 3);
  const lit = new Set([1, 5, 6]);
  for (let y = 0; y < size; y++) {
    for (let x = 0; x < size; x++) {
      const [px, py] = [x - 12, y - 32];
      const [column, row] = [Math.floor(px / 31), Math.floor(py / 42)];
      if (px < 0 || py < 0 || column > 3 || row > 1 || px % 31 > 26 || py % 42 > 26) continue;
      rgb.set(lit.has(row * 4 + column) ? [240, 160, 48] : [96, 100, 110], (y * size + x) * 3);
    }
  }
  return encodePng(size, size, rgb);
}

function tree(folder) {
  return readdirSync(path.join(ROOT, folder), { withFileTypes: true }).flatMap((entry) => {
    const name = `${folder}/${entry.name}`;
    if (SKIP.test(entry.isDirectory() ? `${name}/` : name)) return [];
    return entry.isDirectory() ? tree(name) : [name];
  });
}

export function pack(options = {}) {
  const { version } = JSON.parse(readFileSync(path.join(ROOT, 'package.json'), 'utf8'));
  const manifest = {
    Name: 'SKJAR Deck',
    Description: 'Uses the Deck tab of the SKJAR keyboard as a stream controller',
    Author: 'hringdrifi',
    Version: version,
    Icon: 'icon',
    Category: 'SKJAR',
    CodePath: 'src/opendeck-plugin.js',
    DeviceNamespace: NAMESPACE,
    OS: [
      { Platform: 'windows', MinimumVersion: '10' },
      { Platform: 'mac', MinimumVersion: '12' },
      { Platform: 'linux' },
    ],
    Actions: [],
  };
  const json = (value) => Buffer.from(`${JSON.stringify(value, null, 2)}\n`);
  const files = [
    { name: 'manifest.json', data: json(manifest) },
    { name: 'options.json', data: json(options) },
    { name: 'icon.png', data: icon() },
    ...['package.json', ...tree('src'), ...tree('node_modules')]
      .map((name) => ({ name, data: readFileSync(path.join(ROOT, name)) })),
  ];
  return zip(files.map(({ name, data }) => ({ name: `${PLUGIN}/${name}`, data })));
}

function main() {
  const { values } = parseArgs({
    options: {
      pages: { type: 'string', default: '4' },
      wifi: { type: 'boolean', default: false },
      port: { type: 'string', multiple: true, default: [] },
      exec: { type: 'string' },
      out: { type: 'string', default: path.join(ROOT, '../../build-deck/skjar-deck.streamDeckPlugin') },
      help: { type: 'boolean', default: false },
    },
  });
  if (values.help) {
    console.log(USAGE);
    return;
  }
  const pages = Number(values.pages);
  if (!Number.isInteger(pages) || pages < 1 || pages > 10) throw new Error('--pages must be 1 to 10');
  const data = pack({ pages, wifi: values.wifi, ports: values.port, ...(values.exec ? { exec: values.exec } : {}) });
  const out = path.resolve(values.out);
  mkdirSync(path.dirname(out), { recursive: true });
  writeFileSync(out, data);
  console.log(`${out} (${Math.round(data.length / 1024)} KB)`);
}

if (import.meta.url === pathToFileURL(process.argv[1]).href) {
  try {
    main();
  } catch (error) {
    console.error(error.message);
    process.exitCode = 2;
  }
}
