#!/usr/bin/env python3
"""SKJÁR（CM0）の OS イメージを作る。Docker があれば、Windows でも Linux でも動く。使い方は README.md。

    python software/os/image/build.py             足りないところだけ作る
    python software/os/image/build.py --rebuild   UI や設定を変えたあと（公式のイメージと apt はそのまま）
    python software/os/image/build.py --clean     公式のイメージからやり直す（パッケージも新しくなる）
"""
import argparse
import datetime
import getpass
import hashlib
import json
import pathlib
import re
import subprocess
import sys
import urllib.request

HERE = pathlib.Path(__file__).resolve().parent
REPO = HERE.parents[2]
IN_REPO = "/repo/software/os/image"
TOOLS = "skjar-image-builder"
VOLUME = "skjar-image"

# 元にする公式のイメージ。新しくするときは、この 2 つを書き換えて --clean
BASE_URL = ("https://downloads.raspberrypi.com/raspios_lite_arm64/images/raspios_lite_arm64-2026-12-22/"
            "2026-12-22-raspios-trixie-arm64-lite.img.xz")
BASE_SHA256 = "3b8aa46f9bbac4bbcf38aeda827e2856c610b293deb283e71a9ed07bcaf592dc"

DEFAULTS = {"USER_NAME": "", "HOSTNAME": "skjar", "WIFI_SSID": "", "WIFI_COUNTRY": "JP", "SSH": "yes",
            "SSH_PUBLIC_KEY": "", "SSH_PASSWORD_LOGIN": "yes", "TIMEZONE": "Asia/Tokyo",
            "LOCALE": "ja_JP.UTF-8", "KEYBOARD": "us"}
RULES = {"USER_NAME": r"[a-z][a-z0-9-]{0,31}", "HOSTNAME": r"[A-Za-z0-9]([A-Za-z0-9-]{0,61}[A-Za-z0-9])?",
         "WIFI_COUNTRY": r"[A-Z]{2}", "SSH": r"yes|no", "SSH_PASSWORD_LOGIN": r"yes|no",
         "TIMEZONE": r"[A-Za-z0-9_+-]+(/[A-Za-z0-9_+-]+)*", "LOCALE": r"[a-z]{2,3}_[A-Z]{2}\.UTF-8",
         "KEYBOARD": r"[a-z]{2,}"}


def docker(*args, stdin=None):
    command = ["docker", "run", "--rm", "-i", "--privileged", "-v", f"{VOLUME}:/w", "-v", f"{REPO}:/repo:ro",
               "-v", f"{HERE / 'out'}:/out", TOOLS, *args]
    return subprocess.Popen(command, stdin=subprocess.PIPE if stdin else subprocess.DEVNULL)


def finish(*jobs):
    if any([job.wait() for job in jobs]):   # リストにして、全部が終わるまで待つ
        sys.exit("失敗した。上の出力を見る")


def exists(name):
    job = docker("test", "-e", f"/w/{name}")
    return job.wait() == 0


def read_conf(path):
    if not path.exists():
        sys.exit(f"{path} がない。image.conf.example を写して書き換える")
    conf = dict(DEFAULTS)
    for number, line in enumerate(path.read_text(encoding="utf-8-sig").splitlines(), 1):
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        key, separator, value = line.partition("=")
        if not separator or key.strip() not in DEFAULTS:
            sys.exit(f"{path.name} の {number} 行目が読めない：{line}")
        conf[key.strip()] = value.strip()
    for key, rule in RULES.items():
        if not re.fullmatch(rule, conf[key]):
            sys.exit(f"{path.name} の {key} が違う：{conf[key]!r}")
    if conf["USER_NAME"] in ("root", "pi"):
        sys.exit("USER_NAME は root と pi 以外にする")
    if len(conf["WIFI_SSID"].encode()) > 32:
        sys.exit("WIFI_SSID が長すぎる（32 バイトまで）")
    conf["ssh_key"] = ""
    if conf["SSH_PUBLIC_KEY"]:
        conf["ssh_key"] = pathlib.Path(conf["SSH_PUBLIC_KEY"]).expanduser().read_text(encoding="utf-8")
        if "PRIVATE KEY" in conf["ssh_key"]:
            sys.exit("SSH_PUBLIC_KEY が秘密鍵を指している。.pub のほうを書く")
    elif conf["SSH_PASSWORD_LOGIN"] == "no":
        sys.exit("SSH_PASSWORD_LOGIN=no には SSH_PUBLIC_KEY が要る")
    return conf


def ask_password(prompt, valid, hint):
    while True:
        first = getpass.getpass(prompt + "：")
        if not valid(first):
            print(hint)
        elif getpass.getpass("もう一度：") != first:
            print("2 回の入力が違う")
        else:
            return first


def download():
    path = HERE / "cache" / BASE_URL.rsplit("/", 1)[1]
    path.parent.mkdir(exist_ok=True)
    if not path.exists():
        print(f"公式のイメージを取ってくる：{BASE_URL}")
        part = path.with_suffix(".part")
        urllib.request.urlretrieve(BASE_URL, part)
        part.replace(path)
    with open(path, "rb") as f:
        if hashlib.file_digest(f, "sha256").hexdigest() != BASE_SHA256:
            sys.exit(f"{path} の SHA-256 が違う。消してやり直す")
    return path.name


def main():
    parser = argparse.ArgumentParser(description="SKJÁR（CM0）の OS イメージを作る")
    parser.add_argument("--conf", type=pathlib.Path, default=HERE / "image.conf")
    parser.add_argument("--rebuild", action="store_true", help="UI と設定を入れ直す")
    parser.add_argument("--clean", action="store_true", help="公式のイメージからやり直す")
    parser.add_argument("--base-only", action="store_true", help="個人の設定を入れる手前まで")
    parser.add_argument("--passwords-stdin", action="store_true",
                        help="パスワードを聞かず、標準入力の 1 行目（ログイン）と 2 行目（Wi-Fi）から読む")
    args = parser.parse_args()

    # 聞くことは先に済ませる（あとは放っておけるように）
    if not args.base_only:
        conf = read_conf(args.conf)
        wifi_ok = lambda p: 8 <= len(p.encode()) <= 63 or re.fullmatch(r"[0-9A-Fa-f]{64}", p) or not p
        if args.passwords_stdin:
            conf["password"] = sys.stdin.readline().rstrip("\r\n")
            conf["wifi_password"] = sys.stdin.readline().rstrip("\r\n")
            if not conf["password"] or not wifi_ok(conf["wifi_password"]):
                sys.exit("標準入力のパスワードが違う")
        else:
            conf["password"] = ask_password(f"{conf['USER_NAME']} のログインのパスワード", bool, "空にはできない")
            conf["wifi_password"] = conf["WIFI_SSID"] and ask_password(
                f"Wi-Fi「{conf['WIFI_SSID']}」のパスワード（なければ空）", wifi_ok, "8〜63 文字か、16 進の 64 文字")

    (HERE / "out").mkdir(exist_ok=True)
    subprocess.run(["docker", "build", "-q", "-t", TOOLS, "-"], check=True,
                   input=(HERE / "Dockerfile").read_bytes(), stdout=subprocess.DEVNULL)

    jobs = []
    fresh_packages = args.clean or not exists("packages.img")
    fresh_stage = args.clean or args.rebuild or not exists("stage/ok")
    if fresh_packages:
        jobs.append(docker("bash", f"{IN_REPO}/packages.sh", f"{IN_REPO}/cache/{download()}"))
    if fresh_stage:
        jobs.append(docker("bash", f"{IN_REPO}/compile.sh"))
    finish(*jobs)
    if jobs or not exists("skjar-base.img"):
        finish(docker("bash", f"{IN_REPO}/install.sh"))
    if args.base_only:
        return

    name = f"skjar-cm0-{datetime.date.today():%Y-%m-%d}"
    job = docker("bash", f"{IN_REPO}/personalize.sh", name, stdin=True)
    job.communicate(json.dumps(conf).encode())
    finish(job)
    print(f"できた：{HERE / 'out' / (name + '.img.zst')}")


main()
