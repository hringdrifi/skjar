#!/usr/bin/env python3
"""打鍵練習のアプリ（skjar-type）の紹介の動画を作る：本体のレンダリングの画面に、アプリの画面をはめ込む。

    py tools/make_type_demo.py                # build-demo/type_render.mp4 と type_render.webp を作る
    py tools/make_type_demo.py --glare 1.0    # 画面への映り込みを、レンダリングと同じ強さにする
    py tools/make_type_demo.py --still 9      # 9 秒のところの 1 コマだけ（build-demo/type_render.png）

やること：
  1. build-windows/skjar-type.exe --record で、アプリの画面（1920 × 480）の動画を撮る
     （先に py tools/build_windows.py でビルドしておく）
  2. 1 コマずつ、docs/images/render.png の画面の四隅に合わせて台形に変形し、レンダリングに重ねる
  3. 本体のまわりを切り出して、mp4 と、README に貼れる動く WebP にする

レンダリングの画面にはもともと右側に光の映り込みがある。そのまま重ねると右の 3 割ほどの文字が
読めないので、既定では映り込みを弱めて重ねる（--glare。1.0 でレンダリングと同じ）。

要るもの：ffmpeg（PATH に）、Python の numpy と Pillow。
出力先の build-demo/ は Git に入れない。
"""
import argparse
import os
import subprocess
import sys

import numpy as np
from PIL import Image

UI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO = os.path.dirname(os.path.dirname(UI))
RENDER = os.path.join(REPO, "docs", "images", "render.png")
OUT = os.path.join(UI, "build-demo")
EXE = os.path.join(UI, "build-windows", "skjar-type.exe")

SCREEN_W, SCREEN_H = 1920, 480
FPS = 30

# render.png（2048 × 1536）の中の、画面の四隅（左上、右上、右下、左下）。画像から測った
QUAD = [(486.3, 475.0), (1562.0, 475.0), (1575.6, 676.8), (472.0, 677.0)]
# 切り出す範囲（左、上、幅、高さ）。本体とそのまわり
CROP = (320, 330, 1408, 792)
# 映り込みの縁（斜めの線）が通る点（x, y）を 2 つ。この線より右が明るい
GLARE_EDGE = ((1394.0, 466.0), (1276.0, 688.0))
GLARE_EDGE_WIDTH = 11.0     # 縁のぼけ（px）
GLARE_TOP, GLARE_BOTTOM = 155.0, 141.0   # 足される明るさ（0〜255）。画面の上の端と下の端で
AMBIENT = 14.0              # 消えている画素でも見える、ガラスの明るさ
SUPER = 3                   # 変形はこの倍率で作ってから縮める（文字のぎざぎざを減らす）


def homography(src, dst):
    """src の 4 点を dst の 4 点へ写す 3 × 3 の行列"""
    a, b = [], []
    for (x, y), (u, v) in zip(src, dst):
        a.append([x, y, 1, 0, 0, 0, -u * x, -u * y]); b.append(u)
        a.append([0, 0, 0, x, y, 1, -v * x, -v * y]); b.append(v)
    h = np.linalg.solve(np.array(a, float), np.array(b, float))
    return np.append(h, 1.0).reshape(3, 3)


class Compositor:
    def __init__(self, glare):
        base = Image.open(RENDER).convert("RGB")
        cx, cy, cw, ch = CROP
        self.base = np.asarray(base.crop((cx, cy, cx + cw, cy + ch)), np.float32)
        self.size = (cw, ch)
        # 出力（切り出したあと、SUPER 倍）の座標 → アプリの画面の座標。PIL の PERSPECTIVE はこの向き
        quad = [((x - cx) * SUPER, (y - cy) * SUPER) for x, y in QUAD]
        src = [(0, 0), (SCREEN_W, 0), (SCREEN_W, SCREEN_H), (0, SCREEN_H)]
        self.coeffs = tuple(homography(quad, src).reshape(9)[:8])
        self.big = (cw * SUPER, ch * SUPER)
        mask = Image.new("L", (SCREEN_W, SCREEN_H), 255)
        self.alpha = self._warp(mask)[..., None] / 255.0

        # 映り込み：斜めの線より右に、明るさを足す
        ys, xs = np.mgrid[0:ch, 0:cw].astype(np.float32)
        xs += cx; ys += cy
        (x0, y0), (x1, y1) = GLARE_EDGE
        edge_x = x0 + (ys - y0) * (x1 - x0) / (y1 - y0)
        t = np.clip((xs - edge_x) / GLARE_EDGE_WIDTH + 0.5, 0, 1)
        t = t * t * (3 - 2 * t)
        top, bottom = QUAD[0][1], QUAD[2][1]
        level = GLARE_TOP + (GLARE_BOTTOM - GLARE_TOP) * np.clip((ys - top) / (bottom - top), 0, 1)
        self.added = (AMBIENT + glare * t * level)[..., None]

    def _warp(self, img):
        big = img.transform(self.big, Image.PERSPECTIVE, self.coeffs, Image.BICUBIC)
        return np.asarray(big.resize(self.size, Image.LANCZOS), np.float32)

    def frame(self, rgb_bytes):
        screen = Image.frombuffer("RGB", (SCREEN_W, SCREEN_H), rgb_bytes, "raw", "RGB", 0, 1)
        lit = self._warp(screen) + self.added
        out = self.alpha * lit + (1 - self.alpha) * self.base
        return np.clip(out + 0.5, 0, 255).astype(np.uint8)


def run(cmd, **kw):
    r = subprocess.run(cmd, **kw)
    if r.returncode != 0:
        sys.exit(f"failed: {' '.join(cmd[:3])} ...")
    return r


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--glare", type=float, default=0.35,
                    help="画面への映り込みの強さ（0 = なし、1 = レンダリングと同じ。既定 0.35）")
    ap.add_argument("--still", type=float, metavar="SEC", help="この秒数の 1 コマだけを PNG にする")
    ap.add_argument("--width", type=int, default=960, help="WebP の幅（既定 960）")
    ap.add_argument("--keep-screen", action="store_true", help="画面の動画があれば、撮り直さない")
    args = ap.parse_args()

    os.makedirs(OUT, exist_ok=True)
    screen_mp4 = os.path.join(OUT, "type_screen.mp4")
    if not (args.keep_screen and os.path.exists(screen_mp4)):
        if not os.path.exists(EXE):
            sys.exit(f"{EXE} がない。先に py tools/build_windows.py")
        run([EXE, "--record", screen_mp4])

    comp = Compositor(args.glare)
    w, h = comp.size
    dec_cmd = ["ffmpeg", "-loglevel", "error"]
    if args.still is not None:
        dec_cmd += ["-ss", str(args.still)]
    dec_cmd += ["-i", screen_mp4]
    if args.still is not None:
        dec_cmd += ["-frames:v", "1"]
    dec_cmd += ["-f", "rawvideo", "-pix_fmt", "rgb24", "-"]
    dec = subprocess.Popen(dec_cmd, stdout=subprocess.PIPE)
    size = SCREEN_W * SCREEN_H * 3

    if args.still is not None:
        buf = dec.stdout.read(size)
        dec.wait()
        if len(buf) != size:
            sys.exit("その秒数のコマがない")
        path = os.path.join(OUT, "type_render.png")
        Image.fromarray(comp.frame(buf)).save(path)
        print(f"wrote {path}")
        return

    out_mp4 = os.path.join(OUT, "type_render.mp4")
    enc = subprocess.Popen(
        ["ffmpeg", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{w}x{h}",
         "-r", str(FPS), "-i", "-", "-c:v", "libx264", "-preset", "slow", "-crf", "18",
         "-pix_fmt", "yuv420p", "-movflags", "+faststart", out_mp4], stdin=subprocess.PIPE)
    n = 0
    while True:
        buf = dec.stdout.read(size)
        if len(buf) != size:
            break
        enc.stdin.write(comp.frame(buf).tobytes())
        n += 1
        if n % 90 == 0:
            print(f"  {n} frames", flush=True)
    enc.stdin.close()
    if enc.wait() != 0 or dec.wait() != 0 or n == 0:
        sys.exit("ffmpeg failed")
    print(f"wrote {out_mp4} ({n} frames, {n / FPS:.1f} s)")

    # README に貼れる形（GitHub は、リポジトリの中の mp4 を README に出さない）。コマを半分に落とす
    out_webp = os.path.join(OUT, "type_render.webp")
    run(["ffmpeg", "-loglevel", "error", "-y", "-i", out_mp4,
         "-vf", f"fps={FPS // 2},scale={args.width}:-2:flags=lanczos",
         "-c:v", "libwebp", "-lossless", "0", "-q:v", "70", "-compression_level", "6", "-loop", "0",
         out_webp])
    print(f"wrote {out_webp} ({os.path.getsize(out_webp) / 1e6:.1f} MB)")


if __name__ == "__main__":
    main()
