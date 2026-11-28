#!/usr/bin/env python3
"""起動画面（スプラッシュ）の画像を、元の絵（source.jpg、1536 × 768）から作る。

パネル（1920 × 480）に合わせ、元の絵を拡大も縮小もせずに使う（2026-11-17 に 1 倍に決めた）：
上下を切り落として高さを 480 にし、足りない左右は絵の端の色を引き延ばしてぼかす。
絵に描かれていた棒グラフは消し、棒グラフは別の画像（溝と中身）にする。起動の進み具合に合わせて、
中身を横に伸ばして溝の上に重ねる（Plymouth のテーマで使う予定）。

    python software/os/splash/make_splash.py            # out/ に書く
    python software/os/splash/make_splash.py --progress 0.75   # 見本（preview.png）の進み具合

出力（out/）：
    background.png  1920 × 480。ロゴ込みの背景
    track.png       棒グラフの溝（半透明の白）
    fill.png        棒グラフの中身（水色 → 紫。先が白く光る）。表示するときに横に伸ばす
    glow.png        中身のにじみ（fill.png をぼかしたもの。左右上下に GLOW px の余白付き）
    bar.txt         溝の位置と大きさ（x、y、幅、高さ、GLOW）
    preview.png     進み具合を入れた見本
"""

import argparse
import os

from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
W, H = 1920, 480

# 元の絵の中の位置（source.jpg を調べた値）
LOGO_TOP, BAR_BOTTOM = 279, 486          # ロゴの上端と、棒グラフの下端
BAR_X0, BAR_X1, BAR_CY = 520, 1016, 478.5  # 棒グラフの左右の端と、中心の高さ
ERASE = (498, 459, 1038, 498)            # 棒グラフを消す範囲（左、上、右、下）
BAR_R = 7                                # 棒グラフの太さの半分（角の丸み）
GLOW = 24                                # にじみの広がり


def erase_bar(im):
    """描かれていた棒グラフを、すぐ上とすぐ下の色を混ぜて塗りつぶす"""
    px = im.load()
    x0, y0, x1, y1 = ERASE
    for x in range(x0, x1):
        a, b = px[x, y0], px[x, y1]
        for y in range(y0 + 1, y1):
            t = (y - y0) / (y1 - y0)
            px[x, y] = tuple(int(a[i] * (1 - t) + b[i] * t) for i in range(3))


def background(src):
    im = src.copy()
    erase_bar(im)
    sw = im.width
    top = int(round((LOGO_TOP + BAR_BOTTOM) / 2 - H / 2))
    mid = im.crop((0, top, sw, top + H))
    off = (W - sw) // 2
    edge = 80
    left = mid.crop((0, 0, 40, H)).resize((off + edge, H), Image.BILINEAR).filter(ImageFilter.GaussianBlur(30))
    right = mid.crop((sw - 40, 0, sw, H)).resize((W - off - sw + edge, H), Image.BILINEAR)
    right = right.filter(ImageFilter.GaussianBlur(30))
    bg = Image.new("RGB", (W, H))
    bg.paste(left, (0, 0))
    bg.paste(right, (off + sw - edge, 0))
    mask = Image.new("L", (sw, H), 255)
    d = ImageDraw.Draw(mask)
    for i in range(edge):
        v = int(255 * i / edge)
        d.line((i, 0, i, H - 1), fill=v)
        d.line((sw - 1 - i, 0, sw - 1 - i, H - 1), fill=v)
    bg.paste(mid, (off, 0), mask)
    bar = (off + BAR_X0, int(BAR_CY) - top - BAR_R, BAR_X1 - BAR_X0, 2 * BAR_R + 1)
    return bg, bar


def fill_image(w, h):
    """水色 → 紫のグラデーション。右端の 1 割で白く光る"""
    im = Image.new("RGBA", (w, h))
    px = im.load()
    for x in range(w):
        t = x / max(1, w - 1)
        c = (int(235 * t), int(230 - 150 * t), 255)
        k = max(0.0, (t - 0.9) / 0.1)
        c = tuple(int(v + (255 - v) * k * 0.8) for v in c)
        for y in range(h):
            px[x, y] = c + (255,)
    mask = Image.new("L", (w, h), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, w - 1, h - 1), radius=h // 2, fill=255)
    im.putalpha(mask)
    return im


def glow_image(fill):
    g = Image.new("RGBA", (fill.width + 2 * GLOW, fill.height + 2 * GLOW), (0, 0, 0, 0))
    g.paste(fill, (GLOW, GLOW), fill)
    return g.filter(ImageFilter.GaussianBlur(9))


def preview(bg, bar, fill, glow, track, p):
    x, y, w, h = bar
    f = bg.convert("RGBA")
    f.alpha_composite(track, (x, y))
    fw = max(h, int(w * p))
    part = fill.resize((fw, h), Image.LANCZOS)
    gl = glow.resize((fw + 2 * GLOW, h + 2 * GLOW), Image.LANCZOS)
    f.alpha_composite(gl, (x - GLOW, y - GLOW))
    f.alpha_composite(gl, (x - GLOW, y - GLOW))
    f.alpha_composite(part, (x, y))
    return f.convert("RGB")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", default=os.path.join(HERE, "out"))
    ap.add_argument("--progress", type=float, default=0.75, help="preview.png の進み具合（0〜1）")
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)

    src = Image.open(os.path.join(HERE, "source.jpg")).convert("RGB")
    bg, bar = background(src)
    x, y, w, h = bar
    track = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    ImageDraw.Draw(track).rounded_rectangle((0, 0, w - 1, h - 1), radius=h // 2, fill=(255, 255, 255, 34))
    fill = fill_image(w, h)
    glow = glow_image(fill)

    bg.save(os.path.join(args.out, "background.png"))
    track.save(os.path.join(args.out, "track.png"))
    fill.save(os.path.join(args.out, "fill.png"))
    glow.save(os.path.join(args.out, "glow.png"))
    with open(os.path.join(args.out, "bar.txt"), "w") as f:
        f.write(f"x={x}\ny={y}\nwidth={w}\nheight={h}\nglow={GLOW}\n")
    preview(bg, bar, fill, glow, track, args.progress).save(os.path.join(args.out, "preview.png"))
    print(f"wrote {args.out} (bar at {x},{y} {w}x{h})")


if __name__ == "__main__":
    main()
