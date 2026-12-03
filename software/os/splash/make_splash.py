#!/usr/bin/env python3
"""起動画面（スプラッシュ）の画像を、元の絵（source.jpg、2172 × 724）から作る。

パネル（1920 × 480）に合わせ、元の絵を幅 1920 に縮めて（約 0.88 倍）、上下を切り落として高さを 480 にする。
元の絵は棒グラフなしの絵（2026-12-03 に差し替えた。前の絵は 1536 × 768 で棒グラフが描いてあり、
1 倍のまま棒グラフを塗りつぶして使っていたが、塗りつぶした跡がシャットダウンの画面で見えた）。
ロゴの大きさと位置は、前の絵のときと同じになる。
棒グラフは別の画像（溝と中身）にする。起動の進み具合に合わせて、中身を横に伸ばして溝の上に重ねる
（Plymouth のテーマ。plymouth/skjar.script）。

    python software/os/splash/make_splash.py            # out/ に書く
    python software/os/splash/make_splash.py --progress 0.75   # 見本（preview.png）の進み具合

出力（out/）：
    background.png  1920 × 480。ロゴ込みの背景
    track.png       棒グラフの溝（半透明の白）
    fill.png        棒グラフの中身（水色 → 紫。先が白く光る）。表示するときに横に伸ばす
    glow.png        中身のにじみ（fill.png をぼかしたもの。左右上下に GLOW px の余白付き）
    bar.txt         溝の位置と大きさ（x、y、幅、高さ、GLOW）
    preview.png     進み具合を入れた見本
    theme/skjar/    Plymouth のテーマ一式（plymouth/ のスクリプトと、横長用 l-*.png、縦長用 p-*.png）。
                    Pi の /usr/share/plymouth/themes/skjar/ に置く（試し方は software/os/devboard.md の 7）
"""

import argparse
import os

from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
W, H = 1920, 480

LOGO_TOP = 253                 # 元の絵の中の、ロゴの上端（source.jpg を調べた値。ロゴは x 751〜1393、y 253〜399）
LOGO_Y = 137                   # パネルでのロゴの上端（前の絵のときと同じ高さ）
BAR = (712, 329, 496, 15)      # パネルでの棒グラフの溝（x、y、幅、高さ）。左右は中央、ロゴの下端の 62 px 下
GLOW = 24                      # にじみの広がり


def background(src):
    """幅を W に合わせて縮め、ロゴの上端が LOGO_Y に来るように上下を切り落とす"""
    k = W / src.width
    im = src.resize((W, round(src.height * k)), Image.LANCZOS)
    top = round(LOGO_TOP * k) - LOGO_Y
    assert 0 <= top and top + H <= im.height, "the source is too short for this crop"
    return im.crop((0, top, W, top + H)), BAR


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


def theme(out, bg, bar, track, fill, glow, rot):
    """Plymouth のテーマのフォルダ（out/theme/skjar/）を作る。Pi の /usr/share/plymouth/themes/skjar/ に置く"""
    x, y, w, h = bar
    d = os.path.join(out, "theme", "skjar")
    os.makedirs(d, exist_ok=True)
    # にじみは見本と同じく 2 回重ねた濃さにしておく（スクリプトでは 1 枚で済む）
    glow2 = Image.alpha_composite(glow, glow)
    turn = Image.Transpose.ROTATE_90 if rot == 90 else Image.Transpose.ROTATE_270
    for name, im in (("background", bg), ("track", track), ("fill", fill), ("glow", glow2)):
        im.save(os.path.join(d, f"l-{name}.png"))                  # 横長の画面用
        im.transpose(turn).save(os.path.join(d, f"p-{name}.png"))  # 縦長の画面（パネル）用
    with open(os.path.join(HERE, "plymouth", "skjar.script"), encoding="utf-8") as f:
        body = f.read()
    consts = (f"IMG_W = {W};\nIMG_H = {H};\nBAR_X = {x};\nBAR_Y = {y};\nBAR_W = {w};\nBAR_H = {h};\n"
              f"GLOW = {GLOW};\nROT = {rot};\n\n")
    with open(os.path.join(d, "skjar.script"), "w", encoding="utf-8", newline="\n") as f:
        f.write(consts + body)
    with open(os.path.join(HERE, "plymouth", "skjar.plymouth"), encoding="utf-8") as f:
        text = f.read()
    with open(os.path.join(d, "skjar.plymouth"), "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    return d


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", default=os.path.join(HERE, "out"))
    ap.add_argument("--progress", type=float, default=0.75, help="preview.png の進み具合（0〜1）")
    ap.add_argument("--rotate", type=int, choices=(90, 270), default=90,
                    help="縦長のパネル用の画像の回し方。90 は反時計回り（fbcon=rotate:3 と同じ）、270 は時計回り")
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
    d = theme(args.out, bg, bar, track, fill, glow, args.rotate)
    print(f"wrote {args.out} (bar at {x},{y} {w}x{h})")
    print(f"wrote {d} (Plymouth theme, portrait images turned {args.rotate})")


if __name__ == "__main__":
    main()
