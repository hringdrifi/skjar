#!/usr/bin/env python3
"""タッチ UI と、コンソールから起動するアプリ（software/apps/）を Windows 向けにビルドする
（CMake も Visual Studio も要らない）。

C コンパイラには zig（PyPI の ziglang）を使う。LVGL は software/.deps/lvgl に取ってくる（git が要る）。

    py -m pip install ziglang
    py tools/build_windows.py            # build-windows/ に skjar-ui.exe、アプリ（skjar-<名前>.exe）、テストの exe を作る
    py tools/build_windows.py --test     # 作ったあとテスト（タッチ UI とアプリのもの）を走らせる
    build-windows\\skjar-ui.exe --zoom 75

software/ で走らせる（出力は software/build-windows/）。

2 回目からは、変わったファイルだけをコンパイルし直す。
"""

import argparse
import glob
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

LVGL_TAG = "v9.6.0"  # software/CMakeLists.txt と同じ版

SW = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))  # software/
UI = os.path.join(SW, "ui")
COMMON = os.path.join(SW, "common")  # タッチ UI とアプリが共有するコードと lv_conf.h
APPS = os.path.join(SW, "apps")
SYSTEM = os.path.join(SW, "system")  # System タブから起動する別アプリ（software/system/<名前>/）
LVGL = os.path.join(SW, ".deps", "lvgl")
OUT = os.path.join(SW, "build-windows")
OBJ = os.path.join(OUT, "obj")

ZIG = [sys.executable, "-m", "ziglang", "cc", "-target", "x86_64-windows-gnu"]
DEFS = ["-DSKJAR_UI_WINDOWS=1", "-DLV_CONF_INCLUDE_SIMPLE", "-D_CRT_SECURE_NO_WARNINGS"]
INCS = ["-I", COMMON, "-I", os.path.join(COMMON, "src"), "-I", LVGL, "-I", os.path.join(LVGL, "include"), "-I", os.path.join(LVGL, "include", "lvgl")]
CFLAGS = ["-std=gnu11", "-O2"] + DEFS + INCS
LIBS = ["-luser32", "-lgdi32", "-lwinmm", "-limm32", "-lshcore", "-ldwmapi", "-lws2_32"]

UI_SOURCES = ["main.c", "ui.c", "trackpad.c", "keytap.c", "touch_source.c", "keylabel.c", "keysound.c", "icons.c", "movie.c", "music.c", "music_player.c", "widgets.c", "recorder.c", "about.c",
              "sysinfo.c", "backlight.c", "applist.c", "muse_strip.c",
              "deck.c", "deck_view.c", "deck_model.c", "deck_proto.c", "deck_cache.c", "wifi_fetch.c", "sha256.c"]
# Deck タブのうち、画面を使わない部分（テストでも使う）
UI_DECK = ["deck_model.c", "deck_proto.c", "deck_cache.c", "wifi_fetch.c", "sha256.c"]
# Widget strip の Muse は、skjar-muse のつなぐ側をそのまま使う
UI_MUSE = ["muse_link.c", "muse_proc.c", "voice.c", "pcm.c", "road.c"]
# software/common/src/ の共有のコード。UI_COMMON は skjar-ui が使うもの
COMMON_SOURCES = ["platform.c", "settings.c", "keys_source.c", "link.c", "serial_port.c", "mic.c", "audio_out.c",
                  "skin.c", "fonts.c", "background.c"]
UI_COMMON = ["platform.c", "settings.c", "link.c", "serial_port.c", "skin.c", "fonts.c", "background.c", "mic.c"]

# コンソールから起動するアプリ（software/apps/<名前>/ で、実行ファイルは skjar-<名前>.exe）。
#   sources：アプリの src/ のファイル、shared：software/common/src/ から使うファイル、
#   tests：（アプリの tests/ のファイル, そのテストに要るアプリの src/ のファイル）
APP_LIST = [
    {"name": "type", "sources": ["type_main.c", "practice.c", "typetest.c"],
     "shared": ["keys_source.c", "platform.c", "settings.c"],
     "tests": [("typetest_test.c", ["typetest.c"])]},
    # テストでは、子プロセス（agent_proc.c）をテストの中のにせものに差し替える
    {"name": "agent", "sources": ["agent_main.c", "agent_view.c", "agent_ime.c", "agent_link.c", "agent_proc.c", "json.c"],
     "shared": ["keys_source.c", "platform.c", "settings.c"],
     "tests": [("agent_link_test.c", ["agent_link.c", "json.c"])]},
    # 個人エージェントの Muse と話す（橋渡しは bridge/muse_bridge.py。なければデモ）
    {"name": "muse", "sources": ["muse_main.c", "muse_view.c", "muse_ime.c", "stroke.c", "road.c", "demo.c", "muse_link.c", "muse_proc.c",
                                 "voice.c", "pcm.c"],
     "shared": ["keys_source.c", "platform.c", "settings.c", "mic.c"],
     "tests": [("road_test.c", ["road.c"]), ("pcm_test.c", ["pcm.c"])]},
    # ターミナル。Windows では ConPTY で cmd.exe を動かす（src/pty.c）。色は Look に合わせる（skin.c・fonts.c）
    {"name": "term", "sources": ["term_main.c", "term_view.c", "vt.c", "pty.c", "hosts.c"],
     "shared": ["keys_source.c", "platform.c", "settings.c", "skin.c", "fonts.c"],
     "tests": [("vt_test.c", ["vt.c"])]},
    # キーボードモードで動く（RP2040 と UART で話す）ので、link.c と serial_port.c も使う
    # 耳（マイク）があるので、mic.c も使う
    {"name": "neko", "sources": ["neko_main.c", "room.c", "kitten.c", "cat_sound.c", "ears.c"],
     "shared": ["keys_source.c", "platform.c", "link.c", "serial_port.c", "mic.c"],
     "tests": [("ears_test.c", ["ears.c"])]},
    {"name": "run", "sources": ["run_main.c", "run_view.c", "runner.c"],
     "shared": ["keys_source.c", "platform.c", "settings.c"],
     "tests": [("runner_test.c", ["runner.c"])]},
    {"name": "cave", "sources": ["cave_main.c", "cave_view.c", "cave.c"],
     "shared": ["keys_source.c", "platform.c", "settings.c"],
     "tests": [("cave_test.c", ["cave.c"])]},
    {"name": "rogue", "sources": ["rogue_main.c", "rogue_view.c", "game.c", "sprites.c", "sound.c"],
     "shared": ["audio_out.c", "keys_source.c", "platform.c", "settings.c"],
     "tests": [("rogue_test.c", ["game.c"]), ("sound_test.c", ["sound.c"])], "test_shared": ["audio_out.c"]},
    {"name": "tune", "sources": ["tune_main.c", "tune_view.c", "pitch.c", "mic.c"],
     "shared": ["keys_source.c", "platform.c", "settings.c"],
     "tests": [("pitch_test.c", ["pitch.c"])]},
    {"name": "write", "sources": ["write_main.c", "editor.c", "layout.c", "text.c", "markdown.c", "romaji.c", "dict.c", "kkc.c", "files.c"],
     "shared": ["keys_source.c", "platform.c", "settings.c"],
     "tests": [("write_test.c", ["text.c", "markdown.c", "romaji.c", "dict.c", "kkc.c", "files.c"])]},
    {"name": "recorder", "sources": ["recorder_main.c", "recorder_view.c", "mic.c", "wav.c", "clips.c", "level.c"],
     "shared": ["keys_source.c", "platform.c", "settings.c"],
     "tests": [("recorder_test.c", ["wav.c", "clips.c", "level.c"])]},
    # マイク（waveIn）を使う。winmm は LIBS に入っている
    {"name": "noise", "sources": ["noise_main.c", "noise_view.c", "level.c", "mic.c"],
     "shared": ["keys_source.c", "platform.c"],
     "tests": [("level_test.c", ["level.c"])]},
    {"name": "morse", "sources": ["main.c", "morse.c"],
     "shared": ["audio_out.c", "keys_source.c", "platform.c", "mic.c", "link.c", "serial_port.c"],
     "tests": [("morse_test.c", ["morse.c"])]},
    {"name": "loop", "sources": ["loop_main.c", "loop_view.c", "loop_leds.c", "engine.c", "effects.c", "pattern_edit.c", "project.c", "sample.c", "midi_out.c"],
     "shared": ["audio_out.c", "keys_source.c", "platform.c", "settings.c", "mic.c", "link.c", "serial_port.c"],
     "tests": [("loop_test.c", ["engine.c", "effects.c", "pattern_edit.c", "project.c", "sample.c", "loop_leds.c"])]},
    # System タブから起動する（software/system/wifi/。root はアプリのフォルダの親）。
    # テストは、にせものの nmcli を通すので platform.c も使う（test_shared）
    {"name": "wifi", "root": SYSTEM, "sources": ["wifi_main.c", "wifi_view.c", "wifi.c", "nmparse.c"],
     # 見た目は System タブの Look に合わせる（settings.c で読み、skin.c・fonts.c・background.c で描く）
     "shared": ["keys_source.c", "platform.c", "settings.c", "skin.c", "fonts.c", "background.c"],
     "tests": [("wifi_test.c", ["nmparse.c", "wifi.c"])], "test_shared": ["platform.c"]},
]


def fetch_lvgl():
    if os.path.isdir(os.path.join(LVGL, "src")):
        return
    os.makedirs(os.path.dirname(LVGL), exist_ok=True)
    print(f"fetching LVGL {LVGL_TAG} ...")
    subprocess.run(["git", "-c", "advice.detachedHead=false", "clone", "--depth", "1", "-b", LVGL_TAG,
                    "https://github.com/lvgl/lvgl.git", LVGL], check=True)


def lvgl_sources():
    out = []
    for root, _, files in os.walk(os.path.join(LVGL, "src")):
        out += [os.path.join(root, f) for f in files if f.endswith(".c")]
    return out


def compile_one(src, warn):
    rel = os.path.relpath(src, SW).replace(os.sep, "_").replace(".", "_")
    obj = os.path.join(OBJ, rel + ".o")
    headers_newer = os.path.getmtime(os.path.join(COMMON, "lv_conf.h"))
    # 自分のソース（LVGL 以外）は、ヘッダーの変更を追わないので毎回コンパイルし直す
    own = not src.startswith(LVGL)
    if os.path.exists(obj) and os.path.getmtime(obj) >= max(os.path.getmtime(src), headers_newer) and not own:
        return obj, 0, ""
    flags = ["-Wall", "-Wextra"] if warn else ["-w"]
    r = subprocess.run(ZIG + CFLAGS + flags + ["-c", src, "-o", obj], capture_output=True, text=True, encoding="utf-8", errors="replace")
    return obj, r.returncode, r.stderr


def link(objs, exe):
    rsp = exe + ".rsp"
    with open(rsp, "w") as f:
        f.write("\n".join(o.replace("\\", "/") for o in objs))
    r = subprocess.run(ZIG + ["@" + rsp] + LIBS + ["-o", exe], capture_output=True, text=True, encoding="utf-8", errors="replace")
    if r.returncode != 0:
        print(r.stderr)
        sys.exit(f"link failed: {exe}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--test", action="store_true", help="run the tests after building")
    ap.add_argument("-j", type=int, default=os.cpu_count() or 4)
    args = ap.parse_args()

    fetch_lvgl()
    os.makedirs(OBJ, exist_ok=True)

    lv = lvgl_sources()
    ui = [os.path.join(UI, "src", f) for f in UI_SOURCES]
    common = [os.path.join(COMMON, "src", f) for f in COMMON_SOURCES]
    test = [os.path.join(UI, "tests", "link_test.c"), os.path.join(UI, "tests", "trackpad_test.c"),
            os.path.join(UI, "tests", "keylabel_test.c"), os.path.join(UI, "tests", "applist_test.c"), os.path.join(UI, "tests", "keytap_test.c"),
            os.path.join(UI, "tests", "music_test.c"), os.path.join(UI, "tests", "keysound_test.c"), os.path.join(UI, "tests", "deck_test.c")]
    apps = []
    for app in APP_LIST:
        d = os.path.join(app.get("root", APPS), app["name"])
        apps += [os.path.join(d, "src", f) for f in app["sources"]]
        apps += [os.path.join(d, "tests", t) for t, _ in app["tests"]]
    mine = ui + common + test + apps
    print(f"compiling {len(lv)} LVGL files and {len(mine)} SKJAR files ...")
    with ThreadPoolExecutor(args.j) as ex:
        res_lv = list(ex.map(lambda s: compile_one(s, False), lv))
        res_ui = list(ex.map(lambda s: compile_one(s, True), mine))

    failed = False
    for src, (obj, rc, err) in zip(lv + mine, res_lv + res_ui):
        if err.strip():
            print(f"== {os.path.relpath(src, SW)}\n{err}")
        failed |= rc != 0
    if failed:
        sys.exit("compile failed")

    lv_objs = [o for o, _, _ in res_lv]
    objs = dict(zip(mine, (o for o, _, _ in res_ui)))
    ui_objs = {os.path.basename(s): objs[s] for s in ui + test}
    common_objs = {os.path.basename(s): objs[s] for s in common}
    link(lv_objs + [ui_objs[f] for f in UI_SOURCES] + [common_objs[f] for f in UI_COMMON]
         + [objs[os.path.join(APPS, "muse", "src", f)] for f in UI_MUSE],
         os.path.join(OUT, "skjar-ui.exe"))
    link([ui_objs["link_test.c"], common_objs["link.c"], common_objs["serial_port.c"], common_objs["platform.c"]],
         os.path.join(OUT, "link-test.exe"))
    link([ui_objs["trackpad_test.c"], ui_objs["trackpad.c"]], os.path.join(OUT, "trackpad-test.exe"))
    link([ui_objs["keytap_test.c"], ui_objs["keytap.c"]], os.path.join(OUT, "keytap-test.exe"))
    link([ui_objs["keylabel_test.c"], ui_objs["keylabel.c"]], os.path.join(OUT, "keylabel-test.exe"))
    link([ui_objs["applist_test.c"], ui_objs["applist.c"]], os.path.join(OUT, "applist-test.exe"))
    link([ui_objs["music_test.c"], ui_objs["music.c"]], os.path.join(OUT, "music-test.exe"))
    link([ui_objs["keysound_test.c"], ui_objs["keysound.c"]], os.path.join(OUT, "keysound-test.exe"))
    link([ui_objs["deck_test.c"]] + [ui_objs[f] for f in UI_DECK], os.path.join(OUT, "deck-test.exe"))
    print(f"built {os.path.join(OUT, 'skjar-ui.exe')}")
    tests = ["link-test.exe", "trackpad-test.exe", "keylabel-test.exe", "applist-test.exe", "keytap-test.exe", "music-test.exe", "keysound-test.exe", "deck-test.exe"]

    # Apps タブの登録ファイル（apps/<名前>/<名前>.app）を、skjar-ui.exe の隣の apps\ に集める
    os.makedirs(os.path.join(OUT, "apps"), exist_ok=True)
    for f in glob.glob(os.path.join(APPS, "*", "*.app")):
        shutil.copy(f, os.path.join(OUT, "apps"))
        if os.path.isfile(f + ".png"):
            shutil.copy(f + ".png", os.path.join(OUT, "apps"))

    for app in APP_LIST:
        d = os.path.join(app.get("root", APPS), app["name"])
        src = [objs[os.path.join(d, "src", f)] for f in app["sources"]]
        if app["name"] in ("agent", "muse"):
            src += [objs[os.path.join(APPS, "write", "src", f)]
                    for f in ("romaji.c", "kkc.c", "dict.c", "text.c", "files.c")]
        exe = os.path.join(OUT, f"skjar-{app['name']}.exe")
        link(lv_objs + src + [common_objs[f] for f in app["shared"]], exe)
        print(f"built {exe}")
        for t, needs in app["tests"]:
            name = t[:-len("_test.c")] + "-test.exe"
            link([objs[os.path.join(d, "tests", t)]] + [objs[os.path.join(d, "src", f)] for f in needs]
                 + [common_objs[f] for f in app.get("test_shared", [])],
                 os.path.join(OUT, name))
            tests.append(name)

    if args.test:
        rc = 0
        for t in tests:
            rc |= subprocess.run([os.path.join(OUT, t)]).returncode
        sys.exit(rc)


if __name__ == "__main__":
    main()
