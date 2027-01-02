#!/usr/bin/env python3
"""Draw one picture per keymap layer: the 42 physical keys and, on the display, the 24 touch keys.

Reads the key positions from skjar_kle.json and the default keymap from
firmware/rp2040/src/keymap.rs, and writes images/layer-<n>.svg. Run it again after changing either:

    python hardware/layout/make_layer_images.py

Only the Python standard library is used.
"""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
KLE = os.path.join(HERE, "skjar_kle.json")
KEYMAP = os.path.join(HERE, "..", "..", "firmware", "rp2040", "src", "keymap.rs")
OUT = os.path.join(HERE, "images")

U = 54                  # px per key unit (19.05 mm)
MM = U / 19.05          # px per mm
GAP = 3                 # px between keycaps
MARGIN = 24
TITLE_H = 64

# Physical key -> (row, col) in the keymap. Same as "キーマトリクス" in README.md: the legend in
# skjar_kle.json (first line) names the key.
MATRIX = {
    "`": (0, 0), "Q": (0, 1), "W": (0, 2), "E": (0, 3), "R": (0, 4), "T": (0, 5),
    "Y": (1, 5), "U": (1, 4), "I": (1, 3), "O": (1, 2), "P": (1, 1), "-": (1, 0),
    "Tab": (2, 0), "A": (2, 1), "S": (2, 2), "D": (2, 3), "F": (2, 4), "G": (2, 5),
    "H": (3, 5), "J": (3, 4), "K": (3, 3), "L": (3, 2), "Enter": (3, 1),
    "LShift": (4, 0), "Z": (4, 1), "X": (4, 2), "C": (4, 3), "V": (4, 4), "B": (4, 5),
    "N": (5, 5), "M": (5, 4), ",": (5, 3), ".": (5, 2), "/": (5, 1),
    "LCtrl": (6, 0), "LGui": (6, 1), "LAlt": (6, 2), "Space L1": (6, 4), "Space L2": (6, 5),
    "RAlt": (6, 3), "RGui": (5, 0), "FN": (3, 0),
}

# Display (8.8-DSI-TOUCH-A, used landscape): 1920 x 480 px over 219.88 x 55.72 mm, centred on the keys.
# Header 80 px, Widget strip 80 px, then 2 rows of 12 touch keys, 160 px each, at the bottom (nearest the keys).
PANEL_W_MM, PANEL_H_MM = 219.88, 55.72
PANEL_PX = PANEL_W_MM / 1920

TITLES = {
    0: ("レイヤー 0：基本", "キーボードモード（PC に打つ。画面にタッチキーがある）"),
    1: ("レイヤー 1：左のスペースを長押し", "キーボードモード。数字・記号・矢印・移動"),
    2: ("レイヤー 2：右のスペースか FN を長押し", "キーボードモード。F キー・メディア・タブ"),
    3: ("レイヤー 3：基本", "サイバーデッキモード（CM0 のコンソール）と、画面が使えないとき。タッチキーはない"),
    4: ("レイヤー 4：左のスペースを長押し", "サイバーデッキモード。物理キーはレイヤー 1 と同じ"),
    5: ("レイヤー 5：右のスペースか FN を長押し", "サイバーデッキモード。物理キーはレイヤー 2 と同じ"),
}

NAMES = {
    "Escape": "Esc", "Backspace": "Bksp", "Enter": "Enter", "Tab": "Tab", "Space": "Space",
    "LShift": "Shift", "RShift": "Shift", "LCtrl": "Ctrl", "RCtrl": "Ctrl", "LAlt": "Alt", "RAlt": "Alt",
    "LGui": "Gui", "RGui": "Gui", "Grave": "`", "Minus": "-", "Equal": "=", "LeftBracket": "[",
    "RightBracket": "]", "Backslash": "\\", "Semicolon": ";", "Quote": "'", "Comma": ",", "Dot": ".",
    "Slash": "/", "Delete": "Del", "Insert": "Ins", "Home": "Home", "End": "End", "PageUp": "PgUp",
    "PageDown": "PgDn", "Left": "←", "Right": "→", "Up": "↑", "Down": "↓", "CapsLock": "Caps",
    "PrintScreen": "PrtSc", "ScrollLock": "ScrLk", "Pause": "Pause", "AudioMute": "Mute",
    "AudioVolDown": "Vol−", "AudioVolUp": "Vol+", "MediaPlayPause": "Play", "MediaPrevTrack": "Prev",
    "MediaNextTrack": "Next", "BrightnessDown": "Bri−", "BrightnessUp": "Bri+",
}
USER = {0: ("Power", "hold 3 s"), 1: ("Keys", "tab"), 2: ("Deck", "tab"), 3: ("Pad", "tab"), 4: ("Media", "tab"),
        5: ("Apps", "tab"), 6: ("System", "tab")}
SHIFTED = {"1": "!", "2": "@", "3": "#", "4": "$", "5": "%", "6": "^", "7": "&", "8": "*", "9": "(",
           "0": ")", "-": "_", "=": "+", "[": "{", "]": "}", "\\": "|", ";": ":", "'": '"', ",": "<",
           ".": ">", "/": "?", "`": "~"}

# Colours
INK, MUTED, CAP, CAP_EDGE = "#1f2328", "#9aa1a9", "#ffffff", "#c9ced4"
NEW, NEW_EDGE = "#e8f1ff", "#5b8def"          # keys this layer changes
HELD, HELD_INK = "#3b4250", "#ffffff"          # the key held to reach this layer
CASE = "#eef0f2"
PANEL, PANEL_EDGE, PANEL_INK, PANEL_MUTED = "#15181d", "#3a404a", "#e6e9ee", "#6c7480"
TKEY, TKEY_NEW = "#262b33", "#1d3a66"


def parse_keymap(path):
    """[[row][col]] of action strings for each layer, e.g. 'k!(Q)'."""
    src = open(path, encoding="utf-8").read()
    body = src[src.index("get_default_keymap"):]
    layers = []
    for block in body.split("layer!([")[1:]:
        block = block[: block.index("])")]
        rows = []
        for line in block.splitlines():
            line = line.split("//")[0].strip()
            if line.startswith("[") and line.rstrip(",").endswith("]"):
                inner = line.rstrip(",")[1:-1]
                rows.append(re.findall(r"[a-z]+!\([^()]*\)", inner))
        layers.append(rows)
    return layers


def label(action):
    """(main legend, small legend) for an action; None for 'nothing'."""
    m = re.fullmatch(r"([a-z]+)!\((.*)\)", action)
    kind, arg = m.group(1), m.group(2).strip()
    if kind == "k":
        if re.fullmatch(r"Kc\d", arg):
            d = arg[2]
            return d, SHIFTED.get(d, "")
        if re.fullmatch(r"F\d+", arg):
            return arg, ""
        name = NAMES.get(arg, arg)
        return name, SHIFTED.get(name, "")
    if kind == "a":
        return None
    if kind == "user":
        return USER[int(arg)]
    if kind == "mo":
        return "FN", f"hold: L{arg}"
    if kind == "lt":
        layer, key = [a.strip() for a in arg.split(",")]
        return NAMES.get(key, key), f"hold: L{layer}"
    if kind == "mt":
        key = arg.split(",")[0].strip()
        return NAMES.get(key, key), "hold: Shift"
    if kind == "df":
        return None
    return arg, ""


def is_transparent(action):
    return action == "a!(Transparent)"


def kle_keys(path):
    """[(name, x, y, w, h)] in key units, display block included as name None."""
    rows = json.load(open(path, encoding="utf-8"))
    keys, y = [], 0.0
    for row in rows:
        x, w, h = 0.0, 1.0, 1.0
        for item in row:
            if isinstance(item, dict):
                y += item.get("y", 0)
                x += item.get("x", 0)
                w, h = item.get("w", 1.0), item.get("h", 1.0)
                continue
            legend = item.split("\n")
            name = legend[1] if len(legend) > 1 and legend[1] else legend[0]
            if name == "Space":
                name = "Space " + legend[-1]
            keys.append((name or None, x, y, w, h))
            x += w
            w, h = 1.0, 1.0
        y += 1
    return keys


def esc(t):
    return t.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def text(x, y, s, size, fill, weight="normal", anchor="middle"):
    return (f'<text x="{x:.1f}" y="{y:.1f}" font-size="{size}" fill="{fill}" font-weight="{weight}" '
            f'text-anchor="{anchor}" dominant-baseline="central">{esc(s)}</text>')


def keycap(x, y, w, h, main, small, style):
    """style: normal / new / muted / held / empty"""
    fill, edge, ink = CAP, CAP_EDGE, INK
    if style == "new":
        fill, edge = NEW, NEW_EDGE
    elif style == "held":
        fill, edge, ink = HELD, HELD, HELD_INK
    elif style in ("muted", "empty"):
        ink = MUTED
    out = [f'<rect x="{x + GAP:.1f}" y="{y + GAP:.1f}" width="{w - 2 * GAP:.1f}" height="{h - 2 * GAP:.1f}" '
           f'rx="6" fill="{fill}" stroke="{edge}" stroke-width="1.2"/>']
    cx, cy = x + w / 2, y + h / 2
    if main:
        size = 15 if len(main) <= 5 else 12
        out.append(text(cx, cy + (5 if small else 0), main, size, ink, "bold" if style != "muted" else "normal"))
    if small:
        out.append(text(cx, y + 14, small, 10, ink if style == "held" else MUTED))
    return "\n".join(out)


def touchkey(x, y, s, main, small, changed):
    out = [f'<rect x="{x + 3:.1f}" y="{y + 3:.1f}" width="{s - 6:.1f}" height="{s - 6:.1f}" rx="5" '
           f'fill="{TKEY_NEW if changed else TKEY}" stroke="{PANEL_EDGE}" stroke-width="1"/>']
    if main:
        cx, cy = x + s / 2, y + s / 2
        size = 14 if len(main) <= 5 else 11
        out.append(text(cx, cy + (5 if small else 0), main, size, PANEL_INK, "bold"))
        if small:
            out.append(text(cx, y + 14, small, 9, PANEL_MUTED))
    return "\n".join(out)


def draw(n, layers, keys):
    keymap, base = layers[n], layers[0 if n < 3 else 3]
    width = 12 * U + 2 * MARGIN
    rows_u = max(y + h for _, _, y, _, h in keys)
    height = TITLE_H + rows_u * U + 2 * MARGIN + 36
    ox, oy = MARGIN, TITLE_H + MARGIN
    title, sub = TITLES.get(n, (f"レイヤー {n}", ""))
    svg = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height:.0f}" '
           f'viewBox="0 0 {width} {height:.0f}" font-family="Segoe UI, Noto Sans JP, Helvetica, Arial, sans-serif">',
           f'<rect width="100%" height="100%" fill="#ffffff"/>',
           text(MARGIN, 24, title, 20, INK, "bold", "start"),
           text(MARGIN, 48, sub, 13, MUTED, "normal", "start"),
           f'<rect x="{ox - 10}" y="{oy - 10}" width="{12 * U + 20}" height="{rows_u * U + 20:.0f}" rx="14" fill="{CASE}"/>']

    held = None
    if n in (1, 4):
        held = "Space L1"
    elif n in (2, 5):
        held = "Space L2"

    for name, x, y, w, h in keys:
        px, py, pw, ph = ox + x * U, oy + y * U, w * U, h * U
        if name is None:
            svg.append(draw_display(n, keymap, layers, px, py, pw, ph))
            continue
        r, c = MATRIX[name]
        act = keymap[r][c]
        if name == held:
            main, small = label(base[r][c])
            svg.append(keycap(px, py, pw, ph, main, "hold", "held"))
            continue
        if is_transparent(act):
            main, small = label(base[r][c]) or ("", "")
            svg.append(keycap(px, py, pw, ph, main, "", "muted"))
            continue
        lab = label(act)
        if lab is None:
            svg.append(keycap(px, py, pw, ph, "", "", "empty"))
            continue
        changed = n not in (0, 3) and act != base[r][c]
        svg.append(keycap(px, py, pw, ph, lab[0], lab[1], "new" if changed else "normal"))

    # Legend
    ly = oy + rows_u * U + 26
    items = [(CAP, CAP_EDGE, "このレイヤーのキー")]
    if n not in (0, 3):
        items = [(NEW, NEW_EDGE, "このレイヤーで変わるキー"), (CAP, CAP_EDGE, "灰色の字：基本のまま"),
                 (HELD, HELD, "押し続けるキー")]
    lx = MARGIN
    for fill, edge, s in items:
        svg.append(f'<rect x="{lx}" y="{ly - 8}" width="16" height="16" rx="3" fill="{fill}" stroke="{edge}"/>')
        svg.append(text(lx + 22, ly, s, 12, INK, "normal", "start"))
        lx += 34 + 13 * len(s)
    svg.append("</svg>")
    return "\n".join(svg) + "\n"


def draw_display(n, keymap, layers, x, y, w, h):
    pw, ph = PANEL_W_MM * MM, PANEL_H_MM * MM
    px, py = x + (w - pw) / 2, y + (h - ph) / 2
    out = [f'<rect x="{x + GAP}" y="{y + GAP}" width="{w - 2 * GAP}" height="{h - 2 * GAP}" rx="8" fill="#0b0d10"/>',
           f'<rect x="{px:.1f}" y="{py:.1f}" width="{pw:.1f}" height="{ph:.1f}" fill="{PANEL}" stroke="{PANEL_EDGE}"/>']
    px_to = pw / 1920
    head_h, strip_h, key_s = 80 * px_to, 80 * px_to, 160 * px_to
    if n >= 3:
        out.append(text(px + pw / 2, py + ph / 2,
                        "サイバーデッキモード：画面は CM0 のコンソール。タッチキーはない", 13, PANEL_INK))
        return "\n".join(out)
    out.append(f'<line x1="{px:.1f}" y1="{py + head_h:.1f}" x2="{px + pw:.1f}" y2="{py + head_h:.1f}" stroke="{PANEL_EDGE}"/>')
    out.append(text(px + pw / 2, py + head_h / 2, "Header（時計・タブ・状態）", 11, PANEL_MUTED))
    out.append(text(px + pw / 2, py + head_h + strip_h / 2, "Widget strip", 11, PANEL_MUTED))
    base = layers[0]
    for i in range(24):
        row, col = 7 + i // 6, i % 6
        act = keymap[row][col]
        tx = px + (i % 12) * key_s
        ty = py + head_h + strip_h + (i // 12) * key_s
        if is_transparent(act):
            lab = label(base[row][col]) or ("", "")
        else:
            lab = label(act) or ("", "")
        changed = n != 0 and act != base[row][col] and not is_transparent(act) and label(act) is not None
        out.append(touchkey(tx, ty, key_s, lab[0], lab[1], changed))
    return "\n".join(out)


def main():
    layers = parse_keymap(KEYMAP)
    keys = kle_keys(KLE)
    missing = [k[0] for k in keys if k[0] and k[0] not in MATRIX]
    if missing:
        sys.exit(f"keys not in MATRIX: {missing}")
    os.makedirs(OUT, exist_ok=True)
    for n in range(len(layers)):
        path = os.path.join(OUT, f"layer-{n}.svg")
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(draw(n, layers, keys))
        print("wrote", os.path.relpath(path, HERE))


if __name__ == "__main__":
    main()
