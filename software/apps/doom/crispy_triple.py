#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Crispy Doom に「3 画面モード」を 1 つのプログラムで描く機能を足す（build.sh が呼ぶ）。

    python3 crispy_triple.py <crispy-doom>/src/doom

当時の Doom の 3 画面モード（-left / -right。3 台の PC で左・正面・右を映す）と同じ絵を、
1 つのプログラムの中で 3 回描いて横に並べる。それぞれ視野 90° で、合わせて 270°。
端の絵が伸びない代わりに、画面の継ぎ目で絵が折れる。

環境変数 SKJAR_TRIPLE=1 があり、画面の幅が 320 × 3 以上あるとき（ワイドを「画面の比率に合わせる」、
高解像度なし → パネルでは 960 × 200）だけ働く。それ以外は元の動きのまま。

仕組み（crispy-doom-7.2 の src/doom/r_main.c と r_draw.c で確かめた形に合わせている）：
  r_main.c
    1. R_ExecuteSetViewSize：描く範囲を、ワイドでない 1 画面分（幅 320、視野 90°）にする
    2. R_RenderPlayerView：元の関数を R_RenderPlayerViewOne にして、描く場所（viewwindowx）と
       視点の向き（viewangleoffset。Doom に元からある）を変えながら 3 回呼ぶ。
       横の画面に武器を描かないのは、元からの動き（R_DrawMasked）
  r_draw.c
    3. SkjarTripleWindow：何番目の画面に描くかを切り替える（列と行の位置の表を作り直す）
    4. R_VideoErase：何もしない。描く範囲が画面より狭いと、Doom は枠の絵で左右を塗り直そうと
       するが、そこには左右の画面がある

どれかが見つからなければ、何も書かずにエラーで終わる（Crispy Doom の版が違うとき）。
"""
import os
import re
import sys

MAIN_DECL = r"""// [skjar] 3 画面モード（crispy_triple.py が足した）。90° の絵を 3 枚、横に並べて描く
int		skjar_triple;
extern void SkjarTripleWindow (int k);

static int SkjarTripleWanted (void)
{
    const char *env = getenv("SKJAR_TRIPLE");

    return env != NULL && atoi(env) != 0;
}

"""

MAIN_SIZE = r"""
    // [skjar] 3 画面モード：ワイドでない 1 画面分（幅 320、視野 90°）を描く範囲にする
    skjar_triple = SkjarTripleWanted() && SCREENWIDTH >= 3 * NONWIDEWIDTH;
    if (skjar_triple)
    {
	scaledviewwidth_nonwide = NONWIDEWIDTH;
	scaledviewwidth = NONWIDEWIDTH;
	viewheight = (setblocks >= 11) ? SCREENHEIGHT : SCREENHEIGHT-(ST_HEIGHT<<crispy->hires);
    }
"""

MAIN_BUFFER = r"""
    // [skjar] 縦の位置は画面の上端から（R_InitBuffer は枠がある前提で決める）
    if (skjar_triple)
	SkjarTripleWindow (1);
"""

MAIN_WRAPPER = r"""

// [skjar] 3 画面モード：左（+90°）、右（-90°）、正面の順に描く。最後を正面にして、
// 描く場所を使うほかの処理（ポーズの絵など）が中央に出るようにする
void R_RenderPlayerView (player_t* player)
{
    static const int order[3] = { 0, 2, 1 };
    int n;

    if (!skjar_triple || (automapactive && !crispy->automapoverlay))
    {
	R_RenderPlayerViewOne (player);
	return;
    }

    for (n = 0 ; n < 3 ; n++)
    {
	const int k = order[n];

	SkjarTripleWindow (k);
	viewangleoffset = (k == 0) ? ANG90 : (k == 2) ? ANG270 : 0;
	R_RenderPlayerViewOne (player);
    }

    viewangleoffset = 0;
}
"""

DRAW_ERASE = r"""
    // [skjar] 3 画面モードでは、左右は枠ではなく絵なので、塗り直さない
    extern int skjar_triple;

    if (skjar_triple)
	return;
"""

DRAW_WINDOW = r"""

// [skjar] 3 画面モード：k 番目（0 = 左、1 = 正面、2 = 右）の画面に描くようにする
void SkjarTripleWindow (int k)
{
    int		i;

    viewwindowx = (SCREENWIDTH - 3 * scaledviewwidth) / 2 + k * scaledviewwidth;
    viewwindowy = 0;

    for (i=0 ; i<scaledviewwidth ; i++)
	columnofs[i] = viewwindowx + i;

    for (i=0 ; i<viewheight ; i++)
	ylookup[i] = I_VideoBuffer + i*SCREENWIDTH;
}
"""


class Patch:
    def __init__(self, path):
        self.path = path
        with open(path, encoding="utf-8") as f:
            self.src = f.read()
        self.done = "skjar_triple" in self.src

    def sub(self, what, pattern, repl, flags=0):
        self.src, n = re.subn(pattern, repl, self.src, flags=flags)
        if n != 1:
            sys.exit("crispy_triple.py: %s: %s: found %d times, expected 1. Nothing written."
                     % (os.path.basename(self.path), what, n))

    def write(self):
        with open(self.path, "w", encoding="utf-8", newline="") as f:
            f.write(self.src)
        print("patched:", self.path)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    r_main = Patch(os.path.join(sys.argv[1], "r_main.c"))
    r_draw = Patch(os.path.join(sys.argv[1], "r_draw.c"))

    if not r_main.done:
        r_main.sub("R_ExecuteSetViewSize",
                   r"^void R_ExecuteSetViewSize\s*\(void\)\s*\n\{",
                   lambda m: MAIN_DECL + m.group(0), re.M)
        r_main.sub("detailshift = setdetail",
                   r"\n[ \t]*detailshift = setdetail;",
                   lambda m: MAIN_SIZE + m.group(0))
        r_main.sub("R_InitBuffer call",
                   r"R_InitBuffer \(scaledviewwidth, viewheight\);[^\n]*\n",
                   lambda m: m.group(0) + MAIN_BUFFER)
        r_main.sub("R_RenderPlayerView",
                   r"^void R_RenderPlayerView\s*\(player_t\*\s*player\)",
                   lambda m: "static void R_RenderPlayerViewOne (player_t* player)", re.M)
        r_main.src = r_main.src.rstrip("\n") + "\n" + MAIN_WRAPPER

    if not r_draw.done:
        r_draw.sub("R_VideoErase",
                   r"R_VideoErase\s*\(\s*unsigned\s+ofs\s*,\s*int\s+count\s*\)\s*\{",
                   lambda m: m.group(0) + DRAW_ERASE)
        r_draw.src = r_draw.src.rstrip("\n") + "\n" + DRAW_WINDOW

    # 両方とも当てられると分かってから書く
    for p in (r_main, r_draw):
        if p.done:
            print("already patched:", p.path)
        else:
            p.write()


if __name__ == "__main__":
    main()
