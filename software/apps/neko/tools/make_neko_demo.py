#!/usr/bin/env python3
"""部屋でくつろぐ子猫のアプリ（skjar-neko）の、説明付きの紹介の動画を作る：本体のレンダリングの画面に
アプリの画面をはめ込み、下に説明の字幕を付け、鳴き声とキーの音を入れる。

    py tools/make_neko_demo.py                  # build-demo/neko_render.mp4 と neko_render.webp を作る
                                                # （software/apps/neko/ で走らせる）
    py tools/make_neko_demo.py --still 30       # 30 秒のところの 1 コマだけ（build-demo/neko_render.png）

やること：
  1. software/build-windows/skjar-neko.exe --record で、台本どおりに動く画面（1920 × 480）の動画と、
     起きたこと（台本の区切り、打った 1 打、鳴いた、威嚇した）の記録を撮る
     （先に software で py tools/build_windows.py を走らせてビルドしておく）
  2. 1 コマずつ、レンダリング（docs/images/render_blank.png）の画面にはめ込み（skjar-type の
     make_type_demo.py の Compositor をそのまま使う）、下の帯に字幕を書く
  3. 鳴き声（アプリに埋め込んだ録音。--write-sounds で書き出す）と、合成したキーの音を、記録の時刻に
     置いて音の道を作る
  4. 音付きの mp4 と、README に貼れる動く WebP（音なし）にする

字幕の文は CAPTIONS。どの台本の区切りで替えるかを、台本（src/neko_main.c の RECORD_CUES）の名前で書く。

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

APP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))     # software/apps/neko
SOFTWARE = os.path.dirname(os.path.dirname(APP))
REPO = os.path.dirname(SOFTWARE)
OUT = os.path.join(APP, "build-demo")
EXE = os.path.join(SOFTWARE, "build-windows", "skjar-neko.exe")

sys.path.insert(0, os.path.join(SOFTWARE, "apps", "type", "tools"))
import make_type_demo  # noqa: E402
from make_type_demo import FPS, RENDER, SCREEN_H, SCREEN_W, Compositor, run  # noqa: E402

# レンダリングから切り出す範囲（左、上、幅、高さ）。画面とキーの上 2 段まで（子猫が小さくならないように）
make_type_demo.CROP = (190, 70, 1540, 640)

BAND_H = 150                # 字幕の帯の高さ（レンダリングの下に足す）
BAND_BG = (30, 26, 28)      # 帯の色
INK, SUB, ACCENT = (246, 240, 236), (170, 160, 164), (255, 150, 112)
RATE = 48000                # 音の道のサンプリング周波数
FADE = 0.35                 # 字幕の出入り（秒）

# 字幕：（替える台本の区切り、上の小さい行、大きい行）
CAPTIONS = [
    ("sit", "skjar-neko", "SKJÁR の画面が、ドット絵の子猫の部屋になる"),
    ("eat", "ふだん", "放っておくと、自分でくつろぐ（歩く・ごはん・毛づくろい・寝る）"),
    ("type", "キーボードモード：動いている間も、キーは PC へ", "PC で打っていると、ときどき「ニャー」（1 打ごとに 8%）"),
    ("enter", "Enter", "Enter では、ときどき（30%）毛を逆立てて「シャー」"),
    ("night", "時刻", "窓と時計は今の時刻。夜は暗くなり、子猫は寝に行きやすい"),
]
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
    """レンダリングの下の帯に、字幕を書く"""

    def __init__(self, events, width, font_path):
        cues = {}
        for t, kind, args in events:
            if kind == "cue":
                cues.setdefault(args[0], t)
        self.end = max(t for t, kind, _ in events if kind == "end")
        starts = [(cues[name], small, big) for name, small, big in CAPTIONS if name in cues]
        self.spans = [(t0, starts[i + 1][0] if i + 1 < len(starts) else self.end, small, big)
                      for i, (t0, small, big) in enumerate(starts)]
        self.keys = [t for t, kind, _ in events if kind == "key"]
        self.width = width
        self.base = BAND_BG
        self.small = ImageFont.truetype(font_path, 30)
        self.big = ImageFont.truetype(font_path, 46)
        self.cache = {}

    def _band(self, small, big, typing):
        key = (small, big, typing)
        if key not in self.cache:
            img = Image.new("RGB", (self.width, BAND_H), self.base)
            d = ImageDraw.Draw(img)
            ink, sub, accent = INK, SUB, ACCENT
            # 長い文は、帯に入る大きさまで字を小さくする
            font = self.big
            while d.textlength(big, font=font) > self.width - 120 and font.size > 24:
                font = font.font_variant(size=font.size - 2)
            x = (self.width - d.textlength(big, font=font)) / 2
            d.text((x, 22), small, font=self.small, fill=accent)
            d.text((x, 64 + (self.big.size - font.size) // 2), big, font=font, fill=ink)
            if typing:
                d.text((self.width - 230, 22), "PC に入力中", font=self.small, fill=sub)
            self.cache[key] = np.asarray(img, np.float32)
        return self.cache[key]

    def frame(self, t):
        base = np.empty((BAND_H, self.width, 3), np.float32)
        base[:] = self.base
        out = base
        typing = any(k <= t < k + 0.6 for k in self.keys)
        for t0, t1, small, big in self.spans:
            if t0 - 1e-6 <= t < t1:
                a = min(1.0, (t - t0) / FADE, (t1 - t) / FADE if t1 < self.end else 1.0)
                a = max(0.0, a)
                out = base * (1 - a) + self._band(small, big, typing) * a
                break
        band = np.clip(out + 0.5, 0, 255).astype(np.uint8)
        # 打っている間、1 打ごとに点が光る
        if typing:
            recent = [k for k in self.keys if k <= t < k + 0.6]
            pulse = max(0.0, 1.0 - (t - recent[-1]) / 0.18)
            cx, cy = self.width - 254, 42
            col = np.array(self.base) * (1 - pulse) + np.array(ACCENT) * pulse
            yy, xx = np.ogrid[-8:9, -8:9]
            m = xx * xx + yy * yy <= 64
            band[cy - 8:cy + 9, cx - 8:cx + 9][m] = col.astype(np.uint8)
        return band


def load_wav(path):
    """モノラル 16 bit の WAV を、RATE の float に直して返す"""
    with wave.open(path) as w:
        if w.getsampwidth() != 2:
            sys.exit(f"{path}: 16 bit だけ")
        n, ch, rate = w.getnframes(), w.getnchannels(), w.getframerate()
        x = np.frombuffer(w.readframes(n), "<i2").astype(np.float32) / 32768.0
    if ch > 1:
        x = x.reshape(-1, ch).mean(axis=1)
    if rate != RATE:
        t = np.arange(int(len(x) * RATE / rate)) * (rate / RATE)
        x = np.interp(t, np.arange(len(x)), x).astype(np.float32)
    return x


def key_click(rng):
    """キーの音（合成）：短い雑音を、2 つの共鳴で色付けして、すぐ減衰させる"""
    n = int(RATE * 0.045)
    t = np.arange(n) / RATE
    noise = rng.standard_normal(n).astype(np.float32)
    f1, f2 = rng.uniform(1800, 2600), rng.uniform(4200, 5200)
    body = np.sin(2 * np.pi * f1 * t) * 0.6 + np.sin(2 * np.pi * f2 * t) * 0.3
    return ((noise * 0.5 + body) * np.exp(-t * 140)).astype(np.float32)


def make_audio(events, path):
    prefix = os.path.join(OUT, "snd_")
    run([EXE, "--write-sounds", prefix], stderr=subprocess.DEVNULL)
    # 録音は大きさがまちまちで、どれも小さい（シャーは最大でも 0.13）。動画では、どれも山を 0.8 にそろえる
    def loud(x):
        return x * (0.8 / max(float(np.abs(x).max()), 1e-6))

    meows = [loud(load_wav(f"{prefix}meow{i}.wav")) for i in range(3)]
    hiss = loud(load_wav(f"{prefix}hiss.wav"))
    end = max(t for t, kind, _ in events if kind == "end")
    track = np.zeros(int(RATE * (end + 1)), np.float32)
    rng = np.random.default_rng(20261206)

    def put(sound, t, gain):
        i = int(t * RATE)
        j = min(len(track), i + len(sound))
        track[i:j] += sound[:j - i] * gain

    for t, kind, args in events:
        if kind == "meow":
            put(meows[int(args[0]) % len(meows)], t, 1.0)
        elif kind == "hiss":
            put(hiss, t, 1.0)
        elif kind == "key":
            put(key_click(rng), t, 0.08)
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
    screen_mp4 = os.path.join(OUT, "neko_screen.mp4")
    events_txt = os.path.join(OUT, "neko_events.txt")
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
        path = os.path.join(OUT, "neko_render.png")
        Image.fromarray(compose(buf, args.still)).save(path)
        print(f"wrote {path}")
        return

    audio = os.path.join(OUT, "neko_audio.wav")
    make_audio(events, audio)

    out_mp4 = os.path.join(OUT, "neko_render.mp4")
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
    out_webp = os.path.join(OUT, "neko_render.webp")
    run(["ffmpeg", "-loglevel", "error", "-y", "-i", out_mp4,
         "-vf", f"fps={FPS // 2},scale={args.width}:-2:flags=lanczos",
         "-c:v", "libwebp", "-lossless", "0", "-q:v", "70", "-compression_level", "6", "-loop", "0",
         out_webp])
    print(f"wrote {out_webp} ({os.path.getsize(out_webp) / 1e6:.1f} MB)")


if __name__ == "__main__":
    main()
