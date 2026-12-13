#!/usr/bin/env python3
"""UI の「Regulatory & licenses」に出す、他者のライセンスの原文を C の文字列にする。

    py tools/make_licenses.py            # software/.deps/lvgl（build_windows.py が取ってくる LVGL）から読む
    py tools/make_licenses.py --lvgl <LVGL のフォルダ>
    py tools/make_licenses.py --firmware <RP2040 のファームのフォルダ>   # 初期値は firmware/rp2040

src/licenses.inc を書き直す（できたファイルもリポジトリに入れる。ビルドではこのスクリプトを走らせない）。
LVGL の版を上げたとき、RP2040 のファームの依存（firmware/rp2040/Cargo.lock）が変わったときに走らせ直す。

- LVGL 本体（MIT）、Montserrat と Font Awesome（SIL OFL 1.1。LVGL の組み込みのフォントと LV_SYMBOL の元）、
  Tiny TTF（stb_truetype と、その改変版の MIT）、lodepng（zlib）は、LVGL のフォルダの LICENSE から読む。
- SKJAR の MIT は、リポジトリの LICENSES/MIT.txt から読む。
- Raspberry Pi のブートファームウェアの表示（LICENCE.broadcom）は、下の BROADCOM に写してある
  （https://github.com/raspberrypi/firmware/blob/master/boot/LICENCE.broadcom、2026-12-03 に取得）。
- RP2040 のファーム（キーボード）に入る Rust のクレートは、`cargo metadata` で集める（cargo が要る。
  thumbv6m-none-eabi 向けに実際にリンクされるものだけ。ビルドにだけ使うものと proc-macro は除く）。
  選べるクレートは Apache-2.0 で使い（本文 1 つで足りる）、MIT と BSD-3-Clause だけのものは、
  クレートのライセンスのファイルから著作権の行を集める（ファイルがないものは COPYRIGHT_OVERRIDE）。
  知らないライセンスがあれば止まる（中身を見て、下の決まりを足す）。
- UI のフォント（Montserrat）は ASCII しか持たないので、引用符などは ASCII に置き換える。
"""

import argparse
import json
import os
import re
import subprocess
import unicodedata

UI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO = os.path.dirname(os.path.dirname(UI))
OUT = os.path.join(UI, "src", "licenses.inc")

BROADCOM = """Copyright (c) 2006, Broadcom Corporation.
Copyright (c) 2015, Raspberry Pi (Trading) Ltd
All rights reserved.

Redistribution.  Redistribution and use in binary form, without
modification, are permitted provided that the following conditions are
met:

* This software may only be used for the purposes of developing for,
  running or using a Raspberry Pi device, or authorised derivative
  device manufactured via the element14 Raspberry Pi Customization Service
* Redistributions must reproduce the above copyright notice and the
  following disclaimer in the documentation and/or other materials
  provided with the distribution.
* Neither the name of Broadcom Corporation nor the names of its suppliers
  may be used to endorse or promote products derived from this software
  without specific prior written permission.

DISCLAIMER.  THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND
CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING,
BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND
FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE
COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT,
INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING,
BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS
OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR
TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE
USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH
DAMAGE.
"""

# BSD-3-Clause の本文（SPDX の標準の文。著作権の行は各クレートのものを前に並べる）
BSD_3_CLAUSE = """Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice,
   this list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its contributors
   may be used to endorse or promote products derived from this software
   without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
"""

# ライセンスのファイルを持たないクレートの著作権の行（ソースの中の表示から。2026-12-14 に確かめた）
COPYRIGHT_OVERRIDE = {
    # RP2040 のレジスタの定義（Raspberry Pi の SVD から作られている）
    "rp-pac": ["Copyright (c) 2020 Raspberry Pi (Trading) Ltd."],
    # ブートの第 2 段階（Raspberry Pi の pico-sdk のアセンブリから作られている）
    "rp2040-boot2": ["Copyright (c) 2019-2021 Raspberry Pi (Trading) Ltd."],
}

# 選べるときに使う順
LICENSE_PREFERENCE = ["Apache-2.0", "MIT", "BSD-3-Clause"]

REPLACE = {"“": '"', "”": '"', "‘": "'", "’": "'", "–": "-", "—": "-",
           " ": " ", "©": "(c)", "ł": "l", "Ł": "L"}


def ascii_text(s):
    s = "".join(REPLACE.get(c, c) for c in s)
    s = unicodedata.normalize("NFKD", s).encode("ascii", "ignore").decode("ascii")
    return s.replace("\r\n", "\n").strip() + "\n"


def read(path):
    with open(path, encoding="utf-8") as f:
        return ascii_text(f.read())


def c_string(s):
    out = []
    for line in s.split("\n"):
        line = line.replace("\\", "\\\\").replace('"', '\\"')
        out.append('    "' + line + '\\n"')
    return "\n".join(out)


def firmware_crates(firmware):
    """ファームにリンクされるクレート（名前、版、ライセンスの式、フォルダ、作者）を名前の順で返す"""
    out = subprocess.run(
        ["cargo", "metadata", "--format-version", "1", "--locked", "--filter-platform", "thumbv6m-none-eabi"],
        cwd=firmware, check=True, capture_output=True, text=True, encoding="utf-8").stdout
    meta = json.loads(out)
    packages = {p["id"]: p for p in meta["packages"]}
    nodes = {n["id"]: n for n in meta["resolve"]["nodes"]}
    root = meta["resolve"]["root"]

    def proc_macro(p):
        return any("proc-macro" in t["kind"] for t in p["targets"])

    seen, todo = set(), [root]
    while todo:
        i = todo.pop()
        if i in seen:
            continue
        seen.add(i)
        for d in nodes[i]["deps"]:
            normal = any(k["kind"] is None for k in d["dep_kinds"])
            if normal and not proc_macro(packages[d["pkg"]]):
                todo.append(d["pkg"])
    seen.discard(root)
    crates = [packages[i] for i in seen]
    return sorted(crates, key=lambda p: (p["name"], p["version"]))


def choose_license(p):
    expr = p.get("license") or ""
    if "AND" in expr or "WITH" in expr:
        raise SystemExit("unknown license expression for %s: %s" % (p["name"], expr))
    options = [o.strip(" ()") for o in re.split(r"\s+OR\s+|/", expr)]
    for lic in LICENSE_PREFERENCE:
        if lic in options:
            return lic
    raise SystemExit("unknown license for %s: %s" % (p["name"], expr))


def license_files(p):
    d = os.path.dirname(p["manifest_path"])
    names = sorted(f for f in os.listdir(d) if f.upper().startswith(("LICENSE", "LICENCE", "COPYING")))
    return [os.path.join(d, f) for f in names]


def copyright_lines(p):
    if p["name"] in COPYRIGHT_OVERRIDE:
        return COPYRIGHT_OVERRIDE[p["name"]]
    lines = []
    for path in license_files(p):
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                line = line.strip().lstrip("/*# ").strip()
                if re.match(r"copyright\b", line, re.I) and not re.search(r"notice|holder|owner", line, re.I):
                    if line not in lines:
                        lines.append(line)
    if not lines:
        authors = [re.sub(r"\s*<[^>]*>", "", a) for a in p.get("authors", [])]
        if not authors:
            raise SystemExit("no copyright notice for %s: add it to COPYRIGHT_OVERRIDE" % p["name"])
        lines = ["Copyright (c) " + ", ".join(authors)]
    return lines


def apache_text(crates):
    for p in crates:
        for path in license_files(p):
            with open(path, encoding="utf-8", errors="replace") as f:
                text = f.read()
            if text.lstrip().startswith("Apache License") and "END OF TERMS AND CONDITIONS" in text:
                return ascii_text(text)
    raise SystemExit("no Apache-2.0 licence text found among the firmware crates")


def firmware_sections(firmware):
    crates = firmware_crates(firmware)
    chosen = {(p["name"], p["version"]): choose_license(p) for p in crates}

    listing = ("The RP2040 keyboard firmware is built from SKJAR's own code (MIT) and the Rust crates\n"
               "below (from crates.io). Each crate is used under the licence shown; where a crate offers\n"
               "a choice, Apache-2.0 is used. rmk-palettefx is a port of PaletteFx by Pascal Getreuer\n"
               "(Apache-2.0). Licence texts: \"Apache License 2.0\" and \"MIT and BSD (firmware)\".\n\n")
    listing += "".join("%s %s - %s\n" % (p["name"], p["version"], chosen[(p["name"], p["version"])])
                       for p in crates)

    def notices(lic):
        out = []
        for p in crates:
            if chosen[(p["name"], p["version"])] == lic:
                out.append("%s %s:\n" % (p["name"], p["version"]))
                out.extend("  %s\n" % line for line in copyright_lines(p))
        return "".join(out)

    with open(os.path.join(REPO, "LICENSES", "MIT.txt"), encoding="utf-8") as f:
        mit = f.read()
    mit_terms = mit[mit.index("Permission is hereby granted"):]
    other = ("MIT License\n\n" + notices("MIT") + "\n" + mit_terms + "\n\n"
             "BSD 3-Clause License\n\n" + notices("BSD-3-Clause") + "\n" + BSD_3_CLAUSE)

    return [
        ("RP2040 firmware crates", ascii_text(listing)),
        ("Apache License 2.0", apache_text(crates)),
        ("MIT and BSD (firmware)", ascii_text(other)),
    ]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--lvgl", default=os.path.join(os.path.dirname(UI), ".deps", "lvgl"))
    ap.add_argument("--firmware", default=os.path.join(REPO, "firmware", "rp2040"))
    args = ap.parse_args()
    fl = os.path.join(args.lvgl, "scripts", "generators", "built_in_font", "font_license")

    sections = [
        ("SKJAR software (MIT)", read(os.path.join(REPO, "LICENSES", "MIT.txt"))),
        ("LVGL (MIT)", read(os.path.join(args.lvgl, "LICENCE.txt"))),
        ("Montserrat font (OFL 1.1)", read(os.path.join(fl, "Montserrat", "OFL.txt"))),
        ("Font Awesome (OFL 1.1)", read(os.path.join(fl, "FontAwesome5", "LICENSE.txt"))),
        ("Tiny TTF / stb_truetype (MIT)", read(os.path.join(args.lvgl, "src", "libs", "tiny_ttf", "LICENSE.txt"))),
        ("lodepng (zlib)", read(os.path.join(args.lvgl, "src", "libs", "lodepng", "LICENSE.txt"))),
        ("Raspberry Pi boot firmware", ascii_text(BROADCOM)),
    ] + firmware_sections(args.firmware)

    with open(OUT, "w", encoding="ascii", newline="\n") as f:
        f.write("/* Generated by tools/make_licenses.py. Do not edit by hand. */\n")
        f.write("static const char *const license_texts[][2] = {\n")
        for title, body in sections:
            f.write('{ "%s",\n%s },\n' % (title, c_string(body)))
        f.write("};\n")
    print("wrote", OUT)


if __name__ == "__main__":
    main()
