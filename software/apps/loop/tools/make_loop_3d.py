#!/usr/bin/env python3
"""グルーブボックス（skjar-loop）の紹介の動画（3D。Three.js）を作る：KiCad の基板の 3D に Loop の画面を貼り、
押したキーに合わせてキーキャップを押し下げ、キーの RGB を光らせ、画面に触れた指を光で見せ、下の帯に字幕を出す。音は Loop が鳴らした音。

    py tools/make_loop_3d.py              # 要るものを作って、ブラウザでページを開く（software/apps/loop/ で走らせる）
    py tools/make_loop_3d.py --record     # Loop の画面と音を撮り直す（台本を変えたあと。台本は src/loop_main.c の demo_script）
    py tools/make_loop_3d.py --glb        # 基板を書き出し直す（PCB を変えたあと）

ページ（tools/loop_3d.html）で ▶ Play を押すと音つきで動く。「Export mp4」で 1 コマずつ描いて、
build-demo/loop_3d.mp4（1920 × 1080、30 fps、音つき）にする。書き出しの間は、そのタブを前に出したままにする。

光と構図の作りは UI の機能の動画（software/ui/tools/demo_3d.html、キーの音の動画）と同じ。サーバーと書き出しは
skjar-type の 3D 版（apps/type/tools/make_type_3d.py）のものを使う。

やること：
  1. KiCad の基板を GLB に書き出す（build-demo/skjar.glb。PCB は変えない）
  2. skjar-loop --record で、台本どおりに動かした画面の動画、鳴った音（.wav）、記録（押したキー、キーの RGB、指、字幕の区切り）を撮る
  3. 字幕と構図を build-demo/loop_demo.json にしてページに渡す
  4. このフォルダを配信して、ページを開く。ページから届いたコマと音を ffmpeg で mp4 にする

要るもの：KiCad 10（kicad-cli）、ffmpeg（PATH に）、ネットにつながったブラウザ（Three.js を CDN から）。
先に software で py tools/build_windows.py を走らせて skjar-loop.exe を作っておく。出力先の build-demo/ は Git に入れない。
"""
import argparse
import http.server
import json
import os
import subprocess
import sys
import webbrowser

APP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))     # software/apps/loop
SOFTWARE = os.path.dirname(os.path.dirname(APP))
sys.path.insert(0, os.path.join(SOFTWARE, "apps", "type", "tools"))
import make_type_3d as t3d  # noqa: E402

OUT = os.path.join(APP, "build-demo")
EXE = os.path.join(SOFTWARE, "build-windows", "skjar-loop.exe")
EVENTS = os.path.join(OUT, "loop_events.txt")
AUDIO = os.path.join(OUT, "loop_audio.wav")

# 字幕（cue、見出し、大きい字）：大きい字は「何ができるか」を言う（操作の手順や「〜すると〜になる」ではなく）。
# 見出し（Loop のアンバー）は機能の名前だけ。宣伝用なので設定の話はしない
CAPTIONS = [
    ("play", "Loop", "8 トラックのビートを、その場で鳴らせる"),
    ("steps", "ステップ入力", "16 個のキーで、16 ステップを直接打ち込める"),
    ("leds", "キーライト", "打ち込んだ音と再生位置が、キーの光で見える"),
    ("detail", "ステップ詳細", "1 ステップごとに、強さ・確率・連打を決められる"),
    ("live", "LIVE", "キーボードを鍵盤にして、弾いたフレーズをそのまま録音できる"),
    ("bank", "パターン", "16 のパターンを複製して、ランダムに変化を付けられる"),
    ("sampler", "サンプラー", "鳴っている音をその場で録って、8 つに切って叩ける"),
    ("fx", "LIVE FX", "押さえている間だけ、曲全体にエフェクトをかけられる"),
    ("end", "skjar-loop", "サンプラー、シーケンス、MIDI まで、この 1 台で"),
]

# 構図（software/ui/tools/make_demo_3d.py と同じ書き方）：at は見る所（center、keys、screen の px,py）、dx / dz は
# 本体の幅・奥行きに対する比でずらす量、az は左右の向き（度）、el は見下ろす角度（度）、dist は距離（本体の幅に対する比）、
# spin は回る速さ（度/秒。同じ場面の中で向きは変えない）、push は [初めの dist, 終わりの dist]（回さずに、かすかに寄る）
SHOTS = {
    "play": {"at": "center", "az": -20, "el": 34, "dist": 1.85, "spin": 1.0},
    "steps": {"at": "keys", "dz": -0.3, "az": 14, "el": 44, "dist": 1.3, "spin": -1.0},
    "leds": {"at": "keys", "dz": -0.25, "az": -10, "el": 48, "dist": 1.3, "spin": 1.0},
    "detail": {"at": "screen", "px": 1350, "py": 240, "az": 8, "el": 58, "dist": 1.0, "push": [1.0, 0.97]},
    "live": {"at": "center", "dz": -0.05, "az": -14, "el": 40, "dist": 1.45, "spin": 1.0},
    "bank": {"at": "keys", "dz": -0.3, "az": 16, "el": 46, "dist": 1.35, "spin": -1.0},
    "sampler": {"at": "center", "dz": -0.1, "az": 12, "el": 44, "dist": 1.4, "spin": -1.0},
    "fx": {"at": "screen", "px": 1500, "py": 240, "az": -6, "el": 56, "dist": 1.2, "push": [1.2, 1.16]},
    "end": {"at": "center", "az": 22, "el": 30, "dist": 1.9, "spin": -1.0},
}


def record():
    if not os.path.exists(EXE):
        sys.exit(f"{EXE} がない。先に software で py tools/build_windows.py")
    # 台本の MIX REC が WAV を書くので、ホームの Recordings ではなく build-demo/recordings に置く
    t3d.run([EXE, "--zoom", "25", "--dir", os.path.join(OUT, "recordings"),
             "--record", t3d.SCREEN, "--audio", AUDIO, "--events", EVENTS])
    t3d.intra()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--glb", action="store_true", help="基板を GLB に書き出し直す")
    ap.add_argument("--record", action="store_true", help="Loop の画面と音を撮り直す")
    ap.add_argument("--port", type=int, default=8768)
    ap.add_argument("--no-open", action="store_true", help="ブラウザを開かない")
    args = ap.parse_args()

    os.makedirs(OUT, exist_ok=True)
    t3d.APP = APP
    t3d.OUT = OUT
    t3d.GLB = os.path.join(OUT, "skjar.glb")
    t3d.SCREEN = os.path.join(OUT, "loop_screen.mp4")
    t3d.SCREEN_3D = os.path.join(OUT, "loop_screen_intra.mp4")
    t3d.RESULT = os.path.join(OUT, "loop_3d.mp4")

    if args.glb or not os.path.exists(t3d.GLB):
        t3d.export_glb()
    if args.record or not all(os.path.exists(p) for p in (t3d.SCREEN, AUDIO, EVENTS)):
        record()
    elif not os.path.exists(t3d.SCREEN_3D) or os.path.getmtime(t3d.SCREEN_3D) < os.path.getmtime(t3d.SCREEN):
        t3d.intra()
    with open(os.path.join(OUT, "loop_demo.json"), "w", encoding="utf-8") as f:
        json.dump({
            "video": "../build-demo/loop_screen_intra.mp4",
            "events": "../build-demo/loop_events.txt",
            "audio": "../build-demo/loop_audio.wav",
            "captions": [{"cue": c, "small": s, "big": b} for c, s, b in CAPTIONS],
            "shots": SHOTS,
        }, f, ensure_ascii=False, indent=1)

    server = http.server.ThreadingHTTPServer(("127.0.0.1", args.port), t3d.Handler)
    url = f"http://127.0.0.1:{args.port}/tools/loop_3d.html"
    print(f"open {url}  (Ctrl+C to stop)", flush=True)
    if not args.no_open:
        webbrowser.open(url)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        t3d.ENCODER.abort()


if __name__ == "__main__":
    main()
