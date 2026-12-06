#!/usr/bin/env python3
"""横スクロールのランナー（skjar-run）の、説明付きの紹介の動画を作る：本体のレンダリングの画面に
ゲームの画面をはめ込み、下に説明の字幕を付け、キーの音を入れる。

    py tools/make_run_demo.py                   # build-demo/run_render.mp4 と run_render.webp を作る
                                                # （software/apps/run/ で走らせる）
    py tools/make_run_demo.py --still 32        # 32 秒のところの 1 コマだけ（build-demo/run_render.png）

やること：
  1. software/build-windows/skjar-run.exe --record で、台本どおりに動く画面（1920 × 480）の動画と、
     起きたこと（台本の区切り、押したキー、当たった）の記録を撮る
     （先に software で py tools/build_windows.py を走らせてビルドしておく）
  2. 1 コマずつ、レンダリング（docs/images/render_blank.png）の画面にはめ込み（skjar-type の
     make_type_demo.py の Compositor をそのまま使う）、下の帯に字幕と、押したキーを書く
  3. 合成したキーの音を、記録の時刻に置いて音の道を作る（ゲーム自体は音を出さないので、入れるのはキーの音だけ）
  4. 音付きの mp4 と、README に貼れる動く WebP（音なし）にする

字幕の文は CAPTIONS。どの台本の区切りで替えるかを、台本（src/run_main.c の run_record()）の名前で書く。

要るもの：ffmpeg（PATH に）、Python の numpy と Pillow、日本語のフォント（Windows なら游ゴシック。
ほかは --font で渡す）。出力先の build-demo/ は Git に入れない。
"""
import argparse
import os
import subprocess
import sys
import wave

import numpy as np
from PIL import Image, ImageDraw, ImageFont

APP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))     # software/apps/run
SOFTWARE = os.path.dirname(os.path.dirname(APP))
OUT = os.path.join(APP, "build-demo")
EXE = os.path.join(SOFTWARE, "build-windows", "skjar-run.exe")

sys.path.insert(0, os.path.join(SOFTWARE, "apps", "type", "tools"))
import make_type_demo  # noqa: E402
from make_type_demo import FPS, RENDER, SCREEN_H, SCREEN_W, Compositor, run  # noqa: E402

# レンダリングから切り出す範囲（左、上、幅、高さ）。画面とキーの上 2 段まで（パフィンが小さくならないように）
make_type_demo.CROP = (190, 70, 1540, 640)

BAND_H = 150                # 字幕の帯の高さ（レンダリングの下に足す）
BAND_BG = (24, 28, 34)      # 帯の色（黒い砂浜に合わせる）
INK, SUB, ACCENT = (240, 244, 248), (150, 160, 172), (255, 140, 60)
RATE = 48000                # 音の道のサンプリング周波数
FADE = 0.35                 # 字幕の出入り（秒）
KEY_SHOW = 0.35             # 押したキーを帯に出しておく時間（秒）

# 字幕：（替える台本の区切り、上の小さい行、大きい行）
CAPTIONS = [
    ("ready", "skjar-run", "SKJÁR の画面で、パフィンが黒い砂浜を走るゲーム"),
    ("run", "Space / ↑：跳ぶ", "玄武岩の岩を跳び越える。走るほど速くなる"),
    ("gull", "↓：かがむ", "250 点からカモメ。真ん中の高さはかがんでくぐり、低いのは跳び越える"),
    ("over", "当たったら終わり", "点は走った距離。最高点（HI）は覚えておく"),
    ("again", "Space / Enter", "すぐにもう一度"),
]
KEY_LABEL = {"space": "Space", "down": "↓"}
FONTS = ["C:/Windows/Fonts/YuGothB.ttc", "C:/Windows/Fonts/meiryob.ttc",
         "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"]


def read_events(path):
    """記録（「時刻 ms  種類  [値…]」）を [(秒, 種類, [値…])] にする"""
    out = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            p = line.split()
            if p:
                out.append((int(p[0]) / 1000.0, p[1], p[2:]))
    return out


def find_font(path):
    for p in [path] if path else FONTS:
        if p and os.path.exists(p):
            return p
    sys.exit("日本語のフォントが見つからない。--font で渡す")


class Captions:
    """レンダリングの下の帯に、字幕と押したキーを書く"""

    def __init__(self, events, width, font_path):
        cues = {}
        for t, kind, args in events:
            if kind == "cue":
                cues.setdefault(args[0], t)
        self.end = max(t for t, kind, _ in events if kind == "end")
        starts = sorted((cues[name], small, big) for name, small, big in CAPTIONS if name in cues)
        self.spans = [(t0, starts[i + 1][0] if i + 1 < len(starts) else self.end, small, big)
                      for i, (t0, small, big) in enumerate(starts)]
        self.keys = [(t, args[0]) for t, kind, args in events if kind == "key"]
        self.width = width
        self.small = ImageFont.truetype(font_path, 30)
        self.big = ImageFont.truetype(font_path, 46)
        self.key_font = ImageFont.truetype(font_path, 32)
        self.cache = {}
        self.key_cache = {}

    def _band(self, small, big):
        key = (small, big)
        if key not in self.cache:
            img = Image.new("RGB", (self.width, BAND_H), BAND_BG)
            d = ImageDraw.Draw(img)
            # 長い文は、帯に入る大きさまで字を小さくする（右の押したキーの場所はあけておく）
            room = self.width - 2 * 200
            font = self.big
            while d.textlength(big, font=font) > room and font.size > 24:
                font = font.font_variant(size=font.size - 2)
            x = (self.width - d.textlength(big, font=font)) / 2
            d.text((x, 22), small, font=self.small, fill=ACCENT)
            d.text((x, 64 + (self.big.size - font.size) // 2), big, font=font, fill=INK)
            self.cache[key] = np.asarray(img, np.float32)
        return self.cache[key]

    def _key(self, name):
        """押したキーの絵（キーキャップの形）。RGBA"""
        if name not in self.key_cache:
            label = KEY_LABEL.get(name, name)
            w = 150 if name == "space" else 74
            img = Image.new("RGBA", (w, 64), (0, 0, 0, 0))
            d = ImageDraw.Draw(img)
            d.rounded_rectangle((0, 0, w - 1, 63), radius=10, fill=ACCENT + (255,))
            tw = d.textlength(label, font=self.key_font)
            d.text(((w - tw) / 2, 10), label, font=self.key_font, fill=BAND_BG + (255,))
            self.key_cache[name] = np.asarray(img, np.float32)
        return self.key_cache[name]

    def frame(self, t):
        base = np.empty((BAND_H, self.width, 3), np.float32)
        base[:] = BAND_BG
        out = base
        for t0, t1, small, big in self.spans:
            if t0 - 1e-6 <= t < t1:
                a = min(1.0, (t - t0) / FADE, (t1 - t) / FADE if t1 < self.end else 1.0)
                a = max(0.0, a)
                out = base * (1 - a) + self._band(small, big) * a
                break
        out = out.copy()
        # 押したキー：右の端に、押した瞬間に出て、だんだん消える
        recent = [(k, name) for k, name in self.keys if k <= t < k + KEY_SHOW]
        if recent:
            k, name = recent[-1]
            a = 1.0 - (t - k) / KEY_SHOW
            img = self._key(name)
            h, w = img.shape[:2]
            x, y = self.width - 60 - w, (BAND_H - h) // 2
            alpha = img[:, :, 3:4] / 255.0 * a
            region = out[y:y + h, x:x + w]
            out[y:y + h, x:x + w] = region * (1 - alpha) + img[:, :, :3] * alpha
        return np.clip(out + 0.5, 0, 255).astype(np.uint8)


def key_click(rng):
    """キーの音（合成）：短い雑音を、2 つの共鳴で色付けして、すぐ減衰させる"""
    n = int(RATE * 0.045)
    t = np.arange(n) / RATE
    noise = rng.standard_normal(n).astype(np.float32)
    f1, f2 = rng.uniform(1800, 2600), rng.uniform(4200, 5200)
    body = np.sin(2 * np.pi * f1 * t) * 0.6 + np.sin(2 * np.pi * f2 * t) * 0.3
    return ((noise * 0.5 + body) * np.exp(-t * 140)).astype(np.float32)


def make_audio(events, path):
    end = max(t for t, kind, _ in events if kind == "end")
    track = np.zeros(int(RATE * (end + 1)), np.float32)
    rng = np.random.default_rng(20261206)
    for t, kind, args in events:
        if kind == "key":
            # スペースバーは少し大きく、低めに
            s = key_click(rng)
            if args and args[0] == "space":
                s = np.interp(np.arange(int(len(s) * 1.3)) / 1.3, np.arange(len(s)), s).astype(np.float32)
            i = int(t * RATE)
            j = min(len(track), i + len(s))
            track[i:j] += s[:j - i] * (0.35 if args and args[0] == "space" else 0.28)
    peak = float(np.abs(track).max()) or 1.0
    if peak > 0.95:
        track *= 0.95 / peak
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes((track * 32767).astype("<i2").tobytes())


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--render", default=RENDER, help="画面を白く光らせた、本体のレンダリング")
    ap.add_argument("--still", type=float, metavar="SEC", help="この秒数の 1 コマだけを PNG にする")
    ap.add_argument("--width", type=int, default=960, help="WebP の幅（既定 960）")
    ap.add_argument("--font", help="字幕の日本語のフォント")
    ap.add_argument("--keep-screen", action="store_true", help="画面の動画があれば、撮り直さない")
    args = ap.parse_args()

    os.makedirs(OUT, exist_ok=True)
    screen_mp4 = os.path.join(OUT, "run_screen.mp4")
    events_txt = os.path.join(OUT, "run_events.txt")
    if not (args.keep_screen and os.path.exists(screen_mp4) and os.path.exists(events_txt)):
        if not os.path.exists(EXE):
            sys.exit(f"{EXE} がない。先に software で py tools/build_windows.py")
        run([EXE, "--record", screen_mp4, "--events", events_txt])
    events = read_events(events_txt)

    comp = Compositor(args.render)
    w, h = comp.size
    caps = Captions(events, w, find_font(args.font))
    canvas = np.empty((h + BAND_H, w, 3), np.uint8)

    def compose(buf, t):
        canvas[:h] = comp.frame(buf)
        canvas[h:] = caps.frame(t)
        return canvas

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
        path = os.path.join(OUT, "run_render.png")
        Image.fromarray(compose(buf, args.still)).save(path)
        print(f"wrote {path}")
        return

    audio = os.path.join(OUT, "run_audio.wav")
    make_audio(events, audio)

    out_mp4 = os.path.join(OUT, "run_render.mp4")
    enc = subprocess.Popen(
        ["ffmpeg", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{w}x{h + BAND_H}",
         "-r", str(FPS), "-i", "-", "-i", audio, "-map", "0:v", "-map", "1:a",
         "-c:v", "libx264", "-preset", "slow", "-crf", "18", "-pix_fmt", "yuv420p",
         "-c:a", "aac", "-b:a", "160k", "-shortest", "-movflags", "+faststart", out_mp4],
        stdin=subprocess.PIPE)
    n = 0
    while True:
        buf = dec.stdout.read(size)
        if len(buf) != size:
            break
        enc.stdin.write(compose(buf, n / FPS).tobytes())
        n += 1
        if n % 150 == 0:
            print(f"  {n} frames", flush=True)
    enc.stdin.close()
    if enc.wait() != 0 or dec.wait() != 0 or n == 0:
        sys.exit("ffmpeg failed")
    print(f"wrote {out_mp4} ({n} frames, {n / FPS:.1f} s)")

    # README に貼れる形（音なし）。コマを半分に落とす
    out_webp = os.path.join(OUT, "run_render.webp")
    run(["ffmpeg", "-loglevel", "error", "-y", "-i", out_mp4,
         "-vf", f"fps={FPS // 2},scale={args.width}:-2:flags=lanczos",
         "-c:v", "libwebp", "-lossless", "0", "-q:v", "70", "-compression_level", "6", "-loop", "0",
         out_webp])
    print(f"wrote {out_webp} ({os.path.getsize(out_webp) / 1e6:.1f} MB)")


if __name__ == "__main__":
    main()
