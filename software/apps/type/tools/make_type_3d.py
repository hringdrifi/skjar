#!/usr/bin/env python3
"""打鍵練習のアプリ（skjar-type）の紹介の動画の 3D 版（Three.js）：KiCad の基板の 3D に、アプリの画面と
キーの押し下げ、打鍵の音を付ける。

    py tools/make_type_3d.py              # 要るものを作って、ブラウザでページを開く（software/apps/type/ で走らせる）
    py tools/make_type_3d.py --glb        # 基板を書き出し直す（PCB を変えたあと）
    py tools/make_type_3d.py --record     # アプリの画面を撮り直す（文章が変わる）

ページ（tools/type_3d.html）で ▶ Play を押すと音つきで動き、マウスで視点を回せる。
「Export mp4」で 1 コマずつ描いて、build-demo/type_3d.mp4（1920 × 1080、30 fps、音つき）にする。
書き出しの間は、そのタブを前に出したままにする（裏に回すとブラウザが描くのを止める）。

やること：
  1. KiCad の基板（hardware/pcb/skjar.kicad_pcb）を GLB に書き出す（build-demo/skjar.glb）。
     確認用の部品（EXCLUDE。DISP2 は液晶の寸法を確かめるための別の 3D）は入れない。PCB のファイルは変えない
  2. software/build-windows/skjar-type.exe --record --keylog で、画面の動画と打鍵の時刻を撮る
     （先に software で py tools/build_windows.py を走らせてビルドしておく）
  3. このフォルダを配信して、ページを開く。ページから届いたコマと音を ffmpeg で mp4 にする

要るもの：KiCad 10（kicad-cli）、ffmpeg（PATH に）、ネットにつながったブラウザ（Three.js を CDN から読む）。
出力先の build-demo/ は Git に入れない。
"""
import argparse
import http.server
import os
import re
import subprocess
import sys
import threading
import webbrowser

APP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))     # software/apps/type
REPO = os.path.dirname(os.path.dirname(os.path.dirname(APP)))
PCB = os.path.join(REPO, "hardware", "pcb", "skjar.kicad_pcb")
OUT = os.path.join(APP, "build-demo")
EXE = os.path.join(REPO, "software", "build-windows", "skjar-type.exe")
KICAD_CLI = r"C:\Program Files\KiCad\10.0\bin\kicad-cli.exe"

GLB = os.path.join(OUT, "skjar.glb")
SCREEN = os.path.join(OUT, "type_screen.mp4")
SCREEN_3D = os.path.join(OUT, "type_screen_intra.mp4")      # ページ用：全部のコマをキーフレームに
KEYLOG = os.path.join(OUT, "type_keys.txt")
RESULT = os.path.join(OUT, "type_3d.mp4")

# 動画に入れない部品（確認用で、実物にはないもの）
EXCLUDE = {"DISP2"}
FPS = 30


def run(cmd):
    r = subprocess.run(cmd)
    if r.returncode != 0:
        sys.exit(f"failed: {os.path.basename(cmd[0])} ...")


def export_glb():
    if not os.path.exists(KICAD_CLI):
        sys.exit(f"{KICAD_CLI} がない（KiCad 10 を入れる）")
    with open(PCB, encoding="utf-8") as f:
        refs = sorted(set(re.findall(r'\(property "Reference" "([^"]+)"', f.read())) - EXCLUDE)
    print(f"exporting {len(refs)} parts to {GLB} (without {', '.join(sorted(EXCLUDE))}) ...")
    run([KICAD_CLI, "pcb", "export", "glb", "--subst-models", "--component-filter", ",".join(refs),
         "-f", "-o", GLB, PCB])


def record():
    if not os.path.exists(EXE):
        sys.exit(f"{EXE} がない。先に software で py tools/build_windows.py")
    run([EXE, "--record", SCREEN, "--keylog", KEYLOG])
    intra()


def intra():
    """書き出しでは 1 コマずつ動画を動かすので、どのコマにもすぐ飛べるよう、全部をキーフレームにする"""
    run(["ffmpeg", "-loglevel", "error", "-y", "-i", SCREEN, "-c:v", "libx264", "-preset", "fast", "-crf", "14",
         "-g", "1", "-pix_fmt", "yuv420p", "-movflags", "+faststart", SCREEN_3D])


class Encoder:
    """ページから届いた JPEG のコマを ffmpeg に流し、最後に音と合わせる"""

    def __init__(self):
        self.proc = None
        self.lock = threading.Lock()
        self.frames = 0

    def start(self, wav):
        self.abort()
        wav_path = os.path.join(OUT, "type_3d_audio.wav")
        with open(wav_path, "wb") as f:
            f.write(wav)
        self.frames = 0
        self.proc = subprocess.Popen(
            ["ffmpeg", "-loglevel", "error", "-y", "-f", "image2pipe", "-framerate", str(FPS), "-c:v", "mjpeg",
             "-i", "-", "-i", wav_path, "-c:v", "libx264", "-preset", "slow", "-crf", "17", "-pix_fmt", "yuv420p",
             "-c:a", "aac", "-b:a", "192k", "-shortest", "-movflags", "+faststart", RESULT],
            stdin=subprocess.PIPE)

    def frame(self, index, jpeg):
        if not self.proc:
            raise RuntimeError("not started")
        if index < self.frames:
            return                  # 送り直されたコマ（前のは届いていた）
        if index > self.frames:
            raise RuntimeError(f"frame {self.frames} is missing")
        self.proc.stdin.write(jpeg)
        self.frames += 1

    def finish(self):
        if not self.proc:
            raise RuntimeError("not started")
        self.proc.stdin.close()
        code = self.proc.wait()
        self.proc = None
        if code != 0:
            raise RuntimeError("ffmpeg failed")
        print(f"wrote {RESULT} ({self.frames} frames, {self.frames / FPS:.1f} s)", flush=True)
        return RESULT

    def abort(self):
        if self.proc:
            self.proc.stdin.close()
            self.proc.kill()
            self.proc = None


ENCODER = Encoder()


class Handler(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *a, **kw):
        super().__init__(*a, directory=APP, **kw)

    def log_message(self, fmt, *args):
        pass

    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def _reply(self, code, text):
        body = text.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        n = int(self.headers.get("Content-Length") or 0)
        data = self.rfile.read(n) if n else b""
        try:
            with ENCODER.lock:
                if self.path == "/api/start":
                    ENCODER.start(data)
                    self._reply(200, "ok")
                elif self.path.startswith("/api/frame?i="):
                    ENCODER.frame(int(self.path.split("=", 1)[1]), data)
                    self._reply(200, "ok")
                elif self.path == "/api/finish":
                    self._reply(200, os.path.relpath(ENCODER.finish(), APP))
                elif self.path == "/api/abort":
                    ENCODER.abort()
                    self._reply(200, "ok")
                else:
                    self._reply(404, "no such api")
        except Exception as e:      # noqa: BLE001 ページに理由を返す
            self._reply(500, str(e))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--glb", action="store_true", help="基板を GLB に書き出し直す")
    ap.add_argument("--record", action="store_true", help="アプリの画面と打鍵を撮り直す")
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--no-open", action="store_true", help="ブラウザを開かない")
    args = ap.parse_args()

    os.makedirs(OUT, exist_ok=True)
    if args.glb or not os.path.exists(GLB):
        export_glb()
    if args.record or not (os.path.exists(SCREEN) and os.path.exists(KEYLOG)):
        record()
    elif not os.path.exists(SCREEN_3D):
        intra()

    server = http.server.ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    url = f"http://127.0.0.1:{args.port}/tools/type_3d.html"
    print(f"open {url}  (Ctrl+C to stop)", flush=True)
    if not args.no_open:
        webbrowser.open(url)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        ENCODER.abort()


if __name__ == "__main__":
    main()
