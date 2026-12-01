# Makes the SKJAR logo footprint for the front silkscreen, behind the display (LOGO1 on the board),
# from the boot splash picture software/os/splash/source.jpg.
#
#   python hardware/pcb/lib/make_logo.py
#
# Writes skjar.pretty/SKJAR_Logo.kicad_mod. Needs OpenCV (cv2) and NumPy.
#
# - The letters "SKJÁR" are traced: the bright text is cut out of the picture, scaled up 4x,
#   thresholded and its outlines are filled polygons. A hole in a letter (A, R) is joined to the
#   outline by a keyhole cut, since a footprint polygon has no holes.
# - The two frames are lines of width W through the corners measured on the picture (the centre of
#   the glowing line). The back frame is cut where it passes behind the front one, leaving a gap.
# The logo is WIDTH wide; its origin is the middle of the logo's box in the picture.

import os
import uuid

import cv2
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
NAME = "SKJAR_Logo"
SRC = os.path.join(HERE, "..", "..", "..", "software", "os", "splash", "source.jpg")

WIDTH = 50.0                        # mm, width of the whole logo
X0, X1, Y0, Y1 = 471, 1036, 280, 410  # the logo's box in source.jpg (px)
W = 0.35                            # mm, line width of the frames (about the letters' stroke)
GAP = 2.0 * W                       # back frame stops this far (centre lines) from the front one
S = WIDTH / (X1 - X0)
CX, CY = (X0 + X1) / 2, (Y0 + Y1) / 2

# Frame corners in source.jpg (px), on the centre of the line
FRONT = [(662, 283), (628.5, 361), (473.5, 389.5), (509, 315)]
B_TR, B_BR, B_BL = (683.5, 310.5), (648.5, 385.5), (514, 405)
BACK = [B_TR, B_BR, B_BL, (B_TR[0] + B_BL[0] - B_BR[0], B_TR[1] + B_BL[1] - B_BR[1])]

TEXT_BOX = (700, 300, 1050, 390)    # x0, y0, x1, y1 of the letters in source.jpg (px)
UP = 4                              # scale-up before tracing
LEVEL = 190                         # brightness threshold of the letters (after a 5 px blur)


def u():
    return str(uuid.uuid4())


def mm(p):
    return ((p[0] - CX) * S, (p[1] - CY) * S)


def f(v):
    s = "%.4f" % v
    s = s.rstrip("0").rstrip(".")
    return "0" if s == "-0" else s


def outside(p, poly):
    """Distance of p outside a convex polygon (negative inside)."""
    n = len(poly)
    cx = sum(q[0] for q in poly) / n
    cy = sum(q[1] for q in poly) / n
    ds = []
    for i in range(n):
        a, b = poly[i], poly[(i + 1) % n]
        ex, ey = b[0] - a[0], b[1] - a[1]
        length = (ex * ex + ey * ey) ** 0.5
        nx, ny = ey / length, -ex / length
        if (cx - a[0]) * nx + (cy - a[1]) * ny > 0:
            nx, ny = -nx, -ny
        ds.append((p[0] - a[0]) * nx + (p[1] - a[1]) * ny)
    return max(ds)


def frame_lines():
    front = [mm(p) for p in FRONT]
    back = [mm(p) for p in BACK]
    lines = [(front[i], front[(i + 1) % 4]) for i in range(4)]
    for i in range(4):
        a, b = back[i], back[(i + 1) % 4]
        steps, run = 400, []
        for k in range(steps + 1):
            t = k / steps
            p = (a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t)
            if outside(p, front) > GAP:
                run.append(p)
            else:
                if len(run) > 1:
                    lines.append((run[0], run[-1]))
                run = []
        if len(run) > 1:
            lines.append((run[0], run[-1]))
    return lines


def letter_polygons():
    x0, y0, x1, y1 = TEXT_BOX
    g = cv2.imread(SRC, cv2.IMREAD_GRAYSCALE)[y0:y1, x0:x1]
    g = cv2.resize(g, None, fx=UP, fy=UP, interpolation=cv2.INTER_CUBIC)
    g = cv2.GaussianBlur(g, (5, 5), 0)
    b = (g > LEVEL).astype(np.uint8)
    cs, h = cv2.findContours(b, cv2.RETR_CCOMP, cv2.CHAIN_APPROX_NONE)

    def to_mm(c):
        pts = cv2.approxPolyDP(c, 0.8, True).reshape(-1, 2)
        return [mm((x0 + x / UP, y0 + y / UP)) for x, y in pts]

    polys = []
    for i, c in enumerate(cs):
        if h[0][i][3] != -1 or cv2.contourArea(c) < 40:
            continue
        outer = to_mm(c)
        holes = [to_mm(cs[j]) for j in range(len(cs))
                 if h[0][j][3] == i and cv2.contourArea(cs[j]) > 40]
        for hole in holes:          # keyhole: join the hole to the nearest outline point
            bi, bj, bd = 0, 0, 1e9
            for ii, p in enumerate(outer):
                for jj, q in enumerate(hole):
                    d = (p[0] - q[0]) ** 2 + (p[1] - q[1]) ** 2
                    if d < bd:
                        bi, bj, bd = ii, jj, d
            hole = hole[bj:] + hole[:bj]
            outer = outer[:bi + 1] + hole + [hole[0]] + outer[bi:]
        polys.append(outer)
    return polys


def footprint():
    prop = ('\t(property "%s" "%s" (at %s) (layer "F.Fab") (hide yes) (uuid "%s") '
            '(effects (font (size 1 1) (thickness 0.15))))')
    descr = ("SKJAR logo from the boot splash (software/os/splash/source.jpg), %.0f mm wide, "
             "on F.SilkS behind the display" % WIDTH)
    out = ['(footprint "%s"' % NAME, '\t(version 20260206)', '\t(generator "pcbnew")',
           '\t(generator_version "10.0")', '\t(layer "F.Cu")', '\t(descr "%s")' % descr,
           '\t(tags "SKJAR logo")',
           prop % ("Reference", "REF**", "0 -8 0", u()),
           prop % ("Value", NAME, "0 8 0", u()),
           prop % ("Datasheet", "", "0 0 0", u()),
           prop % ("Description", "", "0 0 0", u()),
           '\t(attr board_only exclude_from_pos_files exclude_from_bom)',
           '\t(duplicate_pad_numbers_are_jumpers no)']
    for p in letter_polygons():
        pts = " ".join("(xy %s %s)" % (f(x), f(y)) for x, y in p)
        out.append('\t(fp_poly (pts %s) (stroke (width 0) (type solid)) (fill yes) '
                   '(layer "F.SilkS") (uuid "%s"))' % (pts, u()))
    for a, b in frame_lines():
        out.append('\t(fp_line (start %s %s) (end %s %s) (stroke (width %s) (type solid)) '
                   '(layer "F.SilkS") (uuid "%s"))' % (f(a[0]), f(a[1]), f(b[0]), f(b[1]), W, u()))
    out += ['\t(embedded_fonts no)', ')', '']
    return "\n".join(out)


fp_path = os.path.join(HERE, "skjar.pretty", NAME + ".kicad_mod")
open(fp_path, "w", encoding="utf-8", newline="\n").write(footprint())
print("wrote", fp_path)
