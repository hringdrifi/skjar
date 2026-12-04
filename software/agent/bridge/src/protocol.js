// クライアント（CM0）とブリッジの間の行の形。仕様は ../../protocol.md
//
// 1 行に 1 つの JSON。クライアントは小さな機械（512 MB）なので、ブリッジが長さを切りそろえる

export const PROTOCOL_VERSION = 1;

/** 1 つの文字列フィールドの上限（文字数）。超えた分は捨てて「…」を付ける */
export const MAX_FIELD = 4000;
/** ツールの出力の上限。画面に出すのは終わりのほうだけなので、末尾を残す */
export const MAX_OUTPUT = 2000;
/** 文章の差分（text の delta）を 1 行で送る上限。超えたら行を分ける */
export const MAX_DELTA = 2000;

/** 先頭を残して切る */
export function clip(text, max = MAX_FIELD) {
  if (typeof text !== 'string') return '';
  // サロゲートペアの途中で切らない
  const chars = Array.from(text);
  if (chars.length <= max) return text;
  return chars.slice(0, max).join('') + '…';
}

/** 末尾を残して切る（コマンドの出力は終わりのほうが大事） */
export function clipTail(text, max = MAX_OUTPUT) {
  if (typeof text !== 'string') return '';
  const chars = Array.from(text);
  if (chars.length <= max) return text;
  return '…' + chars.slice(chars.length - max).join('');
}

/** 長い差分を、上限ごとに分ける */
export function splitDelta(text, max = MAX_DELTA) {
  const chars = Array.from(text ?? '');
  const parts = [];
  for (let i = 0; i < chars.length; i += max) {
    parts.push(chars.slice(i, i + max).join(''));
  }
  return parts;
}

/** 1 行にまとめる（一覧の題名など） */
export function oneLine(text, max = 120) {
  return clip(String(text ?? '').replace(/\s+/g, ' ').trim(), max);
}

/**
 * ツールの入力を、画面に出す短い説明にする。
 * Claude のツール（Bash、Edit、Read など）の入力の形を見る。知らないツールは JSON のまま
 */
export function describeToolInput(name, input) {
  if (!input || typeof input !== 'object') return '';
  if (typeof input.command === 'string') return clip(input.command);
  if (typeof input.file_path === 'string') {
    if (typeof input.old_string === 'string' || typeof input.new_string === 'string') {
      return clip(`${input.file_path}\n- ${input.old_string ?? ''}\n+ ${input.new_string ?? ''}`);
    }
    if (typeof input.content === 'string') return clip(`${input.file_path}\n${input.content}`);
    return clip(input.file_path);
  }
  if (typeof input.pattern === 'string') {
    return clip(input.path ? `${input.pattern}  (${input.path})` : input.pattern);
  }
  if (typeof input.url === 'string') return clip(input.url);
  if (typeof input.query === 'string') return clip(input.query);
  if (typeof input.prompt === 'string') return clip(input.prompt);
  if (typeof input.description === 'string') return clip(input.description);
  try {
    return clip(JSON.stringify(input));
  } catch {
    return name;
  }
}
