#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Crispy Doom の src/i_video.c に、SKJÁR のパネル用の 90° 回転を足す（build.sh が呼ぶ）。

    python3 crispy_rotate.py <crispy-doom>/src/i_video.c

パネルは 480 × 1920 の縦長で、SDL2 の KMSDRM は画面を回せない。そこで、最後に画面へ写すところ
だけを SDL_RenderCopyEx で回す。環境変数 SKJAR_ROTATE（90 か 270。UI の --rotate と同じ意味）が
あるときだけ働き、ないときは元の動きのまま。

変えるところ（crispy-doom-7.2 の i_video.c で確かめた形に合わせている）：
  1. 画面の縦横比を調べるところ（I_GetScreenDimensions）：回した後の大きさ（1920 × 480）で見る
  2. SDL_RenderSetLogicalSize：回すときは使わない（位置と大きさは SkjarCopy が決める）
  3. 拡大用のテクスチャの大きさ（CreateUpscaledTexture）：回した後の大きさで決める
  4. 画面へ写す SDL_RenderCopy の 2 か所：SkjarCopy に置き換える

どれかが見つからなければ、何も書かずにエラーで終わる（Crispy Doom の版が違うとき）。
"""
import re
import sys

DECL = r"""
// [skjar] 縦長のパネルに、絵を 90° 回して出す（crispy_rotate.py が足した）
static int SkjarRotation(void);
static void SkjarCopy(SDL_Texture *tex);
#define SDL_RenderSetLogicalSize(r, w, h) \
    (SkjarRotation() ? 0 : SDL_RenderSetLogicalSize(r, w, h))
"""

BODY = r"""// [skjar] 環境変数 SKJAR_ROTATE：90 か 270（UI の --rotate と同じ意味）。なければ回さない
static int SkjarRotation(void)
{
    static int rotation = -1;

    if (rotation < 0)
    {
        const char *env = getenv("SKJAR_ROTATE");

        rotation = env != NULL ? atoi(env) : 0;
        if (rotation != 90 && rotation != 270)
        {
            rotation = 0;
        }
    }

    return rotation;
}

// [skjar] テクスチャを画面へ写す。回すときは、横長にした画面に縦横比を保って収め、
// 中央を軸に回す（SDL の角度は時計回り。UI の 90 は反時計回りなので 270）
static void SkjarCopy(SDL_Texture *tex)
{
    int ow, oh, lw, lh;
    SDL_Rect dst;

    if (!SkjarRotation() || actualheight <= 0
     || SDL_GetRendererOutputSize(renderer, &ow, &oh) != 0)
    {
        SDL_RenderCopy(renderer, tex, NULL, NULL);
        return;
    }

    lw = oh;
    lh = ow;

    if (lw * actualheight <= lh * SCREENWIDTH)
    {
        dst.w = lw;
        dst.h = lw * actualheight / SCREENWIDTH;
    }
    else
    {
        dst.h = lh;
        dst.w = lh * SCREENWIDTH / actualheight;
    }

    dst.x = (ow - dst.w) / 2;
    dst.y = (oh - dst.h) / 2;

    SDL_RenderCopyEx(renderer, tex, NULL, &dst,
                     SkjarRotation() == 90 ? 270.0 : 90.0, NULL, SDL_FLIP_NONE);
}

"""

SWAP_MODE = r"""
		// [skjar] 回した後の大きさで見る
		if (SkjarRotation())
		{
			int t = mode.w;
			mode.w = mode.h;
			mode.h = t;
		}
"""

SWAP_OUTPUT = r"""

    // [skjar] 回した後の大きさで決める
    if (SkjarRotation())
    {
        int t = w;
        w = h;
        h = t;
    }
"""


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    path = sys.argv[1]
    with open(path, encoding="utf-8") as f:
        src = f.read()
    if "SkjarRotation" in src:
        print("already patched:", path)
        return

    def sub(what, pattern, repl):
        nonlocal src
        src, n = re.subn(pattern, repl, src)
        if n != 1:
            sys.exit("crispy_rotate.py: %s: found %d times, expected 1. Nothing written." % (what, n))

    # 宣言：renderer の宣言のすぐ後（この後の関数から使えるように）
    sub("renderer declaration",
        r"static SDL_Renderer \*renderer;[^\n]*\n",
        lambda m: m.group(0) + DECL)

    # 本体：LimitTextureSize の前（ここまでに actualheight などの変数が出そろっている）
    sub("LimitTextureSize",
        r"static void LimitTextureSize\(",
        lambda m: BODY + m.group(0))

    # 1. 画面の縦横比
    sub("display mode check",
        r"if \(SDL_GetCurrentDisplayMode\(video_display, &mode\) == 0\)\s*\{",
        lambda m: m.group(0) + SWAP_MODE)

    # 3. 拡大用のテクスチャの大きさ（CreateUpscaledTexture の中の最初の 1 つだけ）
    start = src.find("static void CreateUpscaledTexture(")
    m = re.compile(r"if \(SDL_GetRendererOutputSize\(renderer, &w, &h\) != 0\)\s*\{[^}]*\}").search(
        src, start if start >= 0 else len(src))
    if not m:
        sys.exit("crispy_rotate.py: renderer output size in CreateUpscaledTexture: not found. Nothing written.")
    src = src[:m.end()] + SWAP_OUTPUT + src[m.end():]

    # 4. 画面へ写すところ
    sub("copy of the upscaled texture",
        r"SDL_RenderCopy\(renderer, texture_upscaled, NULL, NULL\);",
        lambda m: "SkjarCopy(texture_upscaled);")
    sub("copy of the plain texture",
        r"(SDL_SetRenderTarget\(renderer, NULL\);\s*)SDL_RenderCopy\(renderer, texture, NULL, NULL\);",
        lambda m: m.group(1) + "SkjarCopy(texture);")

    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write(src)
    print("patched:", path)


if __name__ == "__main__":
    main()
