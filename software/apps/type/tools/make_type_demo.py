#!/usr/bin/env python3
"""打鍵練習のアプリ（skjar-type）の紹介の動画を作る：本体のレンダリングの画面に、アプリの画面をはめ込む。

    py tools/make_type_demo.py                # build-demo/type_render.mp4 と type_render.webp を作る
                                              # （software/apps/type/ で走らせる）
    py tools/make_type_demo.py --still 9      # 9 秒のところの 1 コマだけ（build-demo/type_render.png）

やること：
  1. software/ui/build-windows/skjar-type.exe --record で、アプリの画面（1920 × 480）の動画を撮る
     （先に software/ui で py tools/build_windows.py を走らせてビルドしておく）
  2. 1 コマずつ、レンダリング（docs/images/render_blank.png）の画面の四隅に合わせて台形に変形し、
     レンダリングに掛け合わせる
  3. mp4 と、README に貼れる動く WebP にする

レンダリングは、画面を真っ白に光らせて撮ったもの。白い画面にアプリの画面を掛け合わせる
（白 × 画面の色）ので、レンダリングの画面の明るさのむら（端が少し暗い、など）がそのまま残る。

要るもの：ffmpeg（PATH に）、Python の numpy と Pillow。
出力先の build-demo/ は Git に入れない。
"""
import argparse
import os
import subprocess
import sys

import numpy as np
from PIL import Image, ImageFilter

APP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))     # software/apps/type
REPO = os.path.dirname(os.path.dirname(os.path.dirname(APP)))
RENDER = os.path.join(REPO, "docs", "images", "render_blank.png")
OUT = os.path.join(APP, "build-demo")
EXE = os.path.join(REPO, "software", "ui", "build-windows", "skjar-type.exe")

SCREEN_W, SCREEN_H = 1920, 480
FPS = 30

# レンダリング（1920 × 1080）の中の、画面の四隅（左上、右上、右下、左下）。白い画面の縁を、明るさが
# 半分になるところで 1 列ずつ拾い、4 本の直線に当てはめて交点を出した（当てはめのずれは 0.15 px 以下）
QUAD = [(305.54, 132.61), (1613.43, 132.61), (1644.29, 431.16), (274.67, 431.19)]
# 切り出す範囲（左、上、幅、高さ）。いまは全体
CROP = (0, 0, 1920, 1080)
WHITE = 240.0               # レンダリングの白い画面のいちばん明るいところ（0〜255）
AMBIENT = 6.0               # 消えている画素でも見える、ガラスの明るさ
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
    def __init__(self, render):
        base = Image.open(render).convert("RGB")
        cx, cy, cw, ch = CROP
        self.out = np.asarray(base.crop((cx, cy, cx + cw, cy + ch))).copy()
        # 画面を囲む四角（少し広め）。変形と重ねるのは、この中だけ（全体でやると遅い）
        xs = [x - cx for x, _ in QUAD]
        ys = [y - cy for _, y in QUAD]
        self.x0, self.y0 = max(int(min(xs)) - 3, 0), max(int(min(ys)) - 3, 0)
        x1, y1 = min(int(max(xs)) + 4, cw), min(int(max(ys)) + 4, ch)
        self.box = (x1 - self.x0, y1 - self.y0)
        self.base = self.out[self.y0:y1, self.x0:x1].astype(np.float32)
        # 出力（四角の中、SUPER 倍）の座標 → アプリの画面の座標。PIL の PERSPECTIVE はこの向き
        quad = [((x - cx - self.x0) * SUPER, (y - cy - self.y0) * SUPER) for x, y in QUAD]
        src = [(0, 0), (SCREEN_W, 0), (SCREEN_W, SCREEN_H), (0, SCREEN_H)]
        self.coeffs = tuple(homography(quad, src).reshape(9)[:8])
        self.big = (self.box[0] * SUPER, self.box[1] * SUPER)
        mask = Image.new("L", (SCREEN_W, SCREEN_H), 255)
        # 1 px 太らせる：縁の画素に、レンダリングの白い画面が細い線になって残らないように
        alpha = Image.fromarray(self._warp(mask).astype(np.uint8)).filter(ImageFilter.MaxFilter(3))
        self.alpha = np.asarray(alpha, np.float32)[..., None] / 255.0
        # 白い画面の明るさ（むら）。画面の中では、これにアプリの画面の色を掛ける
        self.shade = np.clip(self.base / WHITE, 0, 1)
        self.size = (cw, ch)

    def _warp(self, img):
        big = img.transform(self.big, Image.PERSPECTIVE, self.coeffs, Image.BICUBIC)
        return np.asarray(big.resize(self.box, Image.LANCZOS), np.float32)

    def frame(self, rgb_bytes):
        screen = Image.frombuffer("RGB", (SCREEN_W, SCREEN_H), rgb_bytes, "raw", "RGB", 0, 1)
        lit = (self._warp(screen) + AMBIENT) * self.shade
        part = self.alpha * lit + (1 - self.alpha) * self.base
        bw, bh = self.box
        self.out[self.y0:self.y0 + bh, self.x0:self.x0 + bw] = np.clip(part + 0.5, 0, 255).astype(np.uint8)
        return self.out


def run(cmd, **kw):
    r = subprocess.run(cmd, **kw)
    if r.returncode != 0:
        sys.exit(f"failed: {' '.join(cmd[:3])} ...")
    return r


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--render", default=RENDER, help="画面を白く光らせた、本体のレンダリング")
    ap.add_argument("--still", type=float, metavar="SEC", help="この秒数の 1 コマだけを PNG にする")
    ap.add_argument("--width", type=int, default=960, help="WebP の幅（既定 960）")
    ap.add_argument("--keep-screen", action="store_true", help="画面の動画があれば、撮り直さない")
    args = ap.parse_args()

    os.makedirs(OUT, exist_ok=True)
    screen_mp4 = os.path.join(OUT, "type_screen.mp4")
    if not (args.keep_screen and os.path.exists(screen_mp4)):
        if not os.path.exists(EXE):
            sys.exit(f"{EXE} がない。先に software/ui で py tools/build_windows.py")
        run([EXE, "--record", screen_mp4])

    comp = Compositor(args.render)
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
