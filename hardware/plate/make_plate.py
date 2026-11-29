"""Generate the SKJÁR switch plate as a KiCad board (cut from FR-4 like a PCB).

Run with KiCad's Python (10.0):
    "C:/Program Files/KiCad/10.0/bin/python.exe" hardware/plate/make_plate.py

The plate uses the coordinates of the main board (hardware/pcb/skjar.kicad_pcb), so the two overlay. Read from the
main board (save it first):
- the keys: every footprint whose reference is SW5xx. A plain key gets a square cut-out; a key that has a
  stabilizer (a STAB<n> footprint at the same place) gets the matching Skjar:<stabilizer>_Plate footprint, which
  holds the switch hole, the stabilizer holes and the wire slot in one outline;
- the screws: over every mounting hole H<n> under the plate, a hole the screw head passes through (the plate is held
  by the switches only, so the board screws can be turned with the plate in place). Where that hole would come too
  close to the cut-out of a key, it is opened into that cut-out instead (a notch in the side of the cut-out);
- the width of the plate and its corner radius: the board outline (Edge.Cuts).

Sizes follow the user's Blað plate (blad_switch_plate.kicad_pcb), which is built and fits: 14.1 mm cut-outs with
0.5 mm corners, 1.2 mm FR-4.
"""
import math
import os
import re
import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
BOARD_FILE = os.environ.get("SKJAR_BOARD") or os.path.join(HERE, "..", "pcb", "skjar.kicad_pcb")   # another board to try
OUT_FILE = os.environ.get("SKJAR_PLATE") or os.path.join(HERE, "skjar-plate.kicad_pcb")
SKJAR_LIB = os.path.join(HERE, "..", "pcb", "lib", "skjar.pretty")

THICKNESS = 1.2
KEY_PITCH = 19.05
CUTOUT = 14.1                   # switch cut-out, square (Blað)
CUTOUT_R = 0.5                  # its corner radius (Blað)
BACK_MARGIN = KEY_PITCH / 2     # from the centres of the back row of keys to the back edge of the plate
# The plate is held by the switches only (2026-11-29). Over every board screw (H<n>) it has a hole the screw head
# passes through, so the board can be screwed down or undone with the plate and the switches in place
HEAD_HOLE = 4.4                 # pan head up to 4.0 mm (MountingHole_M2_CaseBoss) + 0.2 mm each side
HOLE_WEB_MIN = 1.0              # plate left between that hole and a cut-out or the edge; less: no hole, a warning
LINE = 0.05

mm = pcbnew.ToMM


def iu(v):
    return pcbnew.FromMM(float(v))


def pt(x, y):
    return pcbnew.VECTOR2I(iu(x), iu(y))


main = pcbnew.LoadBoard(BOARD_FILE)
plate = pcbnew.BOARD()
plate.GetDesignSettings().SetBoardThickness(iu(THICKNESS))


def line(a, b):
    s = pcbnew.PCB_SHAPE(plate)
    s.SetShape(pcbnew.SHAPE_T_SEGMENT)
    s.SetStart(pt(*a))
    s.SetEnd(pt(*b))
    s.SetLayer(pcbnew.Edge_Cuts)
    s.SetWidth(iu(LINE))
    plate.Add(s)
    return s


def arc(a, m, b):
    s = pcbnew.PCB_SHAPE(plate)
    s.SetShape(pcbnew.SHAPE_T_ARC)
    s.SetArcGeometry(pt(*a), pt(*m), pt(*b))
    s.SetLayer(pcbnew.Edge_Cuts)
    s.SetWidth(iu(LINE))
    plate.Add(s)
    return s


def notched_line(p, q, notch):
    """A straight side from p to q. With notch = (centre, r): the side opens into a slot of width 2r that runs out to
    a half circle of radius r round the centre (the head hole joined to the cut-out)."""
    if notch is None:
        return [line(p, q)]
    (cx, cy), r = notch
    length = math.dist(p, q)
    ux, uy = (q[0] - p[0]) / length, (q[1] - p[1]) / length
    t = (cx - p[0]) * ux + (cy - p[1]) * uy             # along the side
    nx, ny = cx - p[0] - t * ux, cy - p[1] - t * uy     # from the side out to the centre
    d = math.hypot(nx, ny)
    nx, ny = nx / d, ny / d
    a = (p[0] + (t - r) * ux, p[1] + (t - r) * uy)
    b = (p[0] + (t + r) * ux, p[1] + (t + r) * uy)
    a2, b2 = (a[0] + d * nx, a[1] + d * ny), (b[0] + d * nx, b[1] + d * ny)
    return [line(p, a), line(a, a2), arc(a2, (cx + r * nx, cy + r * ny), b2), line(b2, b), line(b, q)]


def rounded_rect(x0, y0, x1, y1, r, notch=None):
    """Closed outline: four lines and four corner arcs, as a list of the shapes. notch = (side, centre, radius), side
    one of "top", "right", "bottom", "left": that side opens into a slot ending in a half circle round the centre."""
    k = r * (1 - math.sqrt(0.5))
    n = {} if notch is None else {notch[0]: (notch[1], notch[2])}
    return (notched_line((x0 + r, y0), (x1 - r, y0), n.get("top"))
            + [arc((x1 - r, y0), (x1 - k, y0 + k), (x1, y0 + r))]
            + notched_line((x1, y0 + r), (x1, y1 - r), n.get("right"))
            + [arc((x1, y1 - r), (x1 - k, y1 - k), (x1 - r, y1))]
            + notched_line((x1 - r, y1), (x0 + r, y1), n.get("bottom"))
            + [arc((x0 + r, y1), (x0 + k, y1 - k), (x0, y1 - r))]
            + notched_line((x0, y1 - r), (x0, y0 + r), n.get("left"))
            + [arc((x0, y0 + r), (x0 + k, y0 + k), (x0 + r, y0))])


def at(f):
    p = f.GetPosition()
    return (mm(p.x), mm(p.y))


def place(lib, name, ref, pos, deg=0.0):
    f = pcbnew.FootprintLoad(lib, name)
    if f is None:
        raise SystemExit("no footprint %s in %s" % (name, lib))
    plate.Add(f)
    f.SetPosition(pt(*pos))
    f.SetOrientationDegrees(deg)
    f.SetReference(ref)
    return f


def inside(fp, margin=1.0):
    """True if the Edge.Cuts outline of a footprint stays on the plate, at least margin from its edge."""
    for g in fp.GraphicalItems():
        if g.GetLayer() == pcbnew.Edge_Cuts:
            bb = g.GetBoundingBox()
            if (mm(bb.GetLeft()) < X0 + margin or mm(bb.GetRight()) > X1 - margin or mm(bb.GetTop()) < BACK + margin
                    or mm(bb.GetBottom()) > FRONT - margin):
                return False
    return True


# ---- What is on the main board ---------------------------------------------------------------------
keys = sorted((f for f in main.GetFootprints() if re.fullmatch(r"SW5\d\d", f.GetReference())),
              key=lambda f: f.GetReference())
stabs = [f for f in main.GetFootprints() if re.fullmatch(r"STAB\d+", f.GetReference())]
holes = sorted((f for f in main.GetFootprints() if re.fullmatch(r"H\d+", f.GetReference())),
               key=lambda f: int(f.GetReference()[1:]))
edge = [g for g in main.GetDrawings() if g.GetLayer() == pcbnew.Edge_Cuts]
xs = [mm(v) for g in edge for v in (g.GetStart().x, g.GetEnd().x)]
ys = [mm(v) for g in edge for v in (g.GetStart().y, g.GetEnd().y)]
X0, X1, FRONT = min(xs), max(xs), max(ys)
BACK = min(at(f)[1] for f in keys) - BACK_MARGIN
front_arcs = [mm(g.GetRadius()) for g in edge if g.GetShape() == pcbnew.SHAPE_T_ARC and mm(g.GetCenter().y) > FRONT - 5]
CORNER_R = front_arcs[0] if front_arcs else 2.0

# ---- Plate -----------------------------------------------------------------------------------------
rounded_rect(X0, BACK, X1, FRONT, CORNER_R)
n_plain = 0
plain = {}                                              # reference -> (centre, shapes of its square cut-out)
for f in keys:
    x, y = at(f)
    stab = next((s for s in stabs if math.dist(at(s), (x, y)) < 0.01), None)
    if stab:
        name = str(stab.GetFPID().GetLibItemName()) + "_Plate"
        deg = stab.GetOrientationDegrees()
        fp = place(SKJAR_LIB, name, stab.GetReference(), (x, y), deg)
        if not inside(fp):
            # the stabilizer holes of the board are the same either way up, the cut-out of the plate is not:
            # keep the long side (the wire) on the plate
            deg = (deg + 180.0) % 360.0
            fp.SetOrientationDegrees(deg)
            if not inside(fp):
                raise SystemExit("the cut-out of %s does not fit on the plate either way up" % stab.GetReference())
            print("%s: turned 180 deg, or its cut-out would cross the edge of the plate" % stab.GetReference())
        print("%s: %s at %.3f, %.3f, %g deg" % (f.GetReference(), name, x, y, deg))
    else:
        plain[f.GetReference()] = ((x, y), rounded_rect(x - CUTOUT / 2, y - CUTOUT / 2, x + CUTOUT / 2, y + CUTOUT / 2,
                                                         CUTOUT_R))
        n_plain += 1


def edge_segments():
    """Every edge of the plate so far (outline and cut-outs) as straight pieces, in mm."""
    polys = pcbnew.SHAPE_POLY_SET()
    plate.GetBoardPolygonOutlines(polys, False)
    segs = []
    for o in range(polys.OutlineCount()):
        for c in [polys.Outline(o)] + [polys.Hole(o, i) for i in range(polys.HoleCount(o))]:
            n = c.PointCount()
            for i in range(n):
                a, b = c.CPoint(i), c.CPoint((i + 1) % n)
                segs.append((mm(a.x), mm(a.y), mm(b.x), mm(b.y)))
    return polys, segs


def room(x, y, segs):
    """Distance from (x, y) to the nearest edge of the plate."""
    best = float("inf")
    for ax, ay, bx, by in segs:
        dx, dy = bx - ax, by - ay
        t = max(0.0, min(1.0, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy))) if dx or dy else 0.0
        best = min(best, math.hypot(x - ax - t * dx, y - ay - t * dy))
    return best


def square_segs(cx, cy):
    """The square cut-out of a key at (cx, cy) as four straight sides (its small corner arcs left out)."""
    h = CUTOUT / 2
    c = [(cx - h, cy - h), (cx + h, cy - h), (cx + h, cy + h), (cx - h, cy + h)]
    return [(*c[i], *c[(i + 1) % 4]) for i in range(4)]


def notch_into(ref, x, y):
    """Open the head hole at (x, y) into the square cut-out of the key ref: redraw the cut-out with a slot in the side
    that faces the hole. The side it used, or None if the hole does not face a straight part of a side."""
    (cx, cy), shapes = plain[ref]
    h = CUTOUT / 2
    r = HEAD_HOLE / 2
    if abs(y - cy) <= h - CUTOUT_R - r and abs(x - cx) > h:
        side = "right" if x > cx else "left"
    elif abs(x - cx) <= h - CUTOUT_R - r and abs(y - cy) > h:
        side = "bottom" if y > cy else "top"
    else:
        return None
    for s in shapes:
        plate.Remove(s)
    plain[ref] = ((cx, cy), rounded_rect(cx - h, cy - h, cx + h, cy + h, CUTOUT_R, (side, (x, y), r)))
    return side


polys, segs = edge_segments()
n_holes = 0
no_room = []
for f in holes:
    x, y = at(f)
    if not polys.Contains(pt(x, y)):
        continue                                        # not under the plate (or inside a cut-out)
    web = room(x, y, segs) - HEAD_HOLE / 2
    if web < HOLE_WEB_MIN:
        # Too close to the cut-out of a key: open the head hole into that cut-out (a notch in its side), if the plate
        # round the rest of the hole is wide enough
        ref = min(plain, key=lambda k: room(x, y, square_segs(*plain[k][0]))) if plain else None
        side = None
        if ref:
            own = room(x, y, square_segs(*plain[ref][0]))
            rest = room(x, y, [sg for sg in segs if room(x, y, [sg]) > own + 0.5]) - HEAD_HOLE / 2
            if own - HEAD_HOLE / 2 < HOLE_WEB_MIN and rest >= HOLE_WEB_MIN:
                side = notch_into(ref, x, y)
        if side:
            n_holes += 1
            print("%s: %g mm head hole at %.3f, %.3f opened into the cut-out of %s (its %s side; %.2f mm of plate "
                  "round the rest)" % (f.GetReference(), HEAD_HOLE, x, y, ref, side, rest))
            continue
        no_room.append(f.GetReference())
        print("WARNING %s at %.3f, %.3f: only %.2f mm of plate round a %g mm head hole (at least %g) and no key "
              "cut-out to open it into: no hole" % (f.GetReference(), x, y, web, HEAD_HOLE, HOLE_WEB_MIN))
        continue
    s = pcbnew.PCB_SHAPE(plate)
    s.SetShape(pcbnew.SHAPE_T_CIRCLE)
    s.SetCenter(pt(x, y))
    s.SetEnd(pt(x + HEAD_HOLE / 2, y))
    s.SetLayer(pcbnew.Edge_Cuts)
    s.SetWidth(iu(LINE))
    plate.Add(s)
    n_holes += 1
    print("%s: %g mm head hole at %.3f, %.3f (%.2f mm of plate round it)" % (f.GetReference(), HEAD_HOLE, x, y, web))

pcbnew.SaveBoard(OUT_FILE, plate)


def block(text, head):
    """The text of the first (head ...) item, with its balanced parentheses."""
    i = text.find("(" + head)
    if i < 0:
        return None
    depth = 0
    for j in range(i, len(text)):
        depth += {"(": 1, ")": -1}.get(text[j], 0)
        if depth == 0:
            return text[i:j + 1]


# The STEP export takes the thickness from the stackup, which a new board does not have: copy the main board's
# (the same 1.2 mm FR-4)
with open(BOARD_FILE, encoding="utf-8") as fh:
    stackup = block(fh.read(), "stackup")
with open(OUT_FILE, encoding="utf-8") as fh:
    text = fh.read()
if stackup and "(stackup" not in text and "(setup" in text:
    # The STEP body is the core alone (the copper and the mask are left out), so a 1.2 mm stackup comes out 1.13 mm:
    # make the core THICKNESS, and the board thickness the sum of the stackup
    stackup, n_core = re.subn(r'(\(type "core"\)\s*\(thickness )[0-9.]+', r"\g<1>%g" % THICKNESS, stackup)
    if n_core != 1:
        raise SystemExit("expected one core in the stackup of %s, found %d" % (BOARD_FILE, n_core))
    total = sum(float(v) for v in re.findall(r"\(thickness ([0-9.]+)\)", stackup))
    text = re.sub(r"(\(general\s*\(thickness )[0-9.]+", r"\g<1>%g" % round(total, 4), text, count=1)
    text = text.replace("(setup", "(setup" + chr(10) + chr(9) * 2 + stackup, 1)
    with open(OUT_FILE, "w", encoding="utf-8", newline=chr(10)) as fh:
        fh.write(text)
print("plate: %.3f..%.3f x %.3f..%.3f (%.2f x %.2f mm), corner radius %.3f, %g mm thick"
      % (X0, X1, BACK, FRONT, X1 - X0, FRONT - BACK, CORNER_R, THICKNESS))
print("%d keys: %d plain cut-outs (%g mm, r %g) and %d with a stabilizer; %d head holes of %d screws on the board"
      % (len(keys), n_plain, CUTOUT, CUTOUT_R, len(keys) - n_plain, n_holes, len(holes)))
if no_room:
    print("NO ROOM for the head hole over %s" % ", ".join(no_room))
print("written: %s" % OUT_FILE)
