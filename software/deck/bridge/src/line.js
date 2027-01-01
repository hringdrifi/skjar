// CM0 との行の形：$SK,DK,<中身>*<CRC-8 の 16 進 2 桁>\n（../../protocol.md の 1 章）

/** PC → CM0 の 1 行の長さ（改行まで） */
export const LINE_MAX = 192;

/** CRC-8（多項式 0x07、初期値 0x00、反転なし） */
export function crc8(text) {
  let crc = 0;
  for (const byte of Buffer.from(text, 'latin1')) {
    crc ^= byte;
    for (let i = 0; i < 8; i++) crc = crc & 0x80 ? ((crc << 1) ^ 0x07) & 0xff : (crc << 1) & 0xff;
  }
  return crc;
}

/** 中身から、送る 1 行を作る */
export function formatLine(body) {
  const payload = `SK,DK,${body}`;
  const line = `$${payload}*${crc8(payload).toString(16).toUpperCase().padStart(2, '0')}\n`;
  if (line.length > LINE_MAX) throw new Error(`line too long (${line.length}): ${body}`);
  return line;
}

/** 1 行を読む。DK の正しい行なら中身を返す。そうでなければ null */
export function parseLine(line) {
  // 途中にログが混ざっても拾えるよう、最後の "$SK," から読む
  const start = line.lastIndexOf('$SK,DK,');
  if (start < 0) return null;
  const match = /^\$(SK,DK,(.*))\*([0-9A-F]{2})$/.exec(line.slice(start));
  if (!match || crc8(match[1]) !== parseInt(match[3], 16)) return null;
  return match[2];
}

/** 届いたバイトを行に分ける */
export class LineReader {
  #buffer = '';

  /** @returns {string[]} そろった行の中身（DK の正しい行だけ） */
  push(data) {
    this.#buffer += data.toString('latin1');
    const lines = this.#buffer.split('\n');
    this.#buffer = lines.pop();
    if (this.#buffer.length > 4096) this.#buffer = ''; // 改行の来ないごみをためない
    return lines.map((line) => parseLine(line.replace(/\r$/, ''))).filter((body) => body !== null);
  }
}
