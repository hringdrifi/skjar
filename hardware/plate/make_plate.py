"""Generate the SKJÁR switch plate as a KiCad board (cut from FR-4 like a PCB).

Run with KiCad's Python (10.0):
    "C:/Program Files/KiCad/10.0/bin/python.exe" hardware/plate/make_plate.py

The plate uses the coordinates of the main board (hardware/pcb/skjar.kicad_pcb), so the two overlay. Read from the
main board (save it first):
- the keys: every footprint whose reference is SW5xx. A plain key gets a square cut-out; a key that has a
  stabilizer (a STAB<n> footprint at the same place) gets the matching Skjar:<stabilizer>_Plate footprint, which
  holds the switch hole, the stabilizer holes and the wire slot in one outline;
- the screws: every mounting hole H<n> under the plate gets an M2 hole;
- the width of the plate and its corner radius: the board outline (Edge.Cuts).

Sizes follow the user's Blað plate (blad_switch_plate.kicad_pcb), which is built and fits: 14.1 mm cut-outs with
0.5 mm corners, 2.2 mm screw holes, 1.2 mm FR-4.
"""
import math
import os
import re
import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
BOARD_FILE = os.environ.get("SKJAR_BOARD") or os.path.join(HERE, "..", "pcb", "skjar.kicad_pcb")   # another board to try
OUT_FILE = os.environ.get("SKJAR_PLATE") or os.path.join(HERE, "skjar-plate.kicad_pcb")
SKJAR_LIB = os.path.join(HERE, "..", "pcb", "lib", "skjar.pretty")
KICAD_LIB = os.path.join(os.path.dirname(os.path.dirname(pcbnew.__file__ if os.path.exists(pcbnew.__file__) else "")),
                         "share", "kicad", "footprints")
if not os.path.isdir(KICAD_LIB):
    KICAD_LIB = "C:/Program Files/KiCad/10.0/share/kicad/footprints"

THICKNESS = 1.2
KEY_PITCH = 19.05
CUTOUT = 14.1                   # switch cut-out, square (Blað)
CUTOUT_R = 0.5                  # its corner radius (Blað)
BACK_MARGIN = KEY_PITCH / 2     # from the centres of the back row of keys to the back edge of the plate
HOLE_FOOTPRINT = ("MountingHole.pretty", "MountingHole_2.2mm_M2")   # as on the Blað plate
HOLE_EDGE_MIN = 2.0             # a mounting hole closer than this to the edge of the plate is left out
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


def arc(a, m, b):
    s = pcbnew.PCB_SHAPE(plate)
    s.SetShape(pcbnew.SHAPE_T_ARC)
    s.SetArcGeometry(pt(*a), pt(*m), pt(*b))
    s.SetLayer(pcbnew.Edge_Cuts)
    s.SetWidth(iu(LINE))
    plate.Add(s)


def rounded_rect(x0, y0, x1, y1, r):
    """Closed outline: four lines and four corner arcs."""
    k = r * (1 - math.sqrt(0.5))
    line((x0 + r, y0), (x1 - r, y0))
    arc((x1 - r, y0), (x1 - k, y0 + k), (x1, y0 + r))
    line((x1, y0 + r), (x1, y1 - r))
    arc((x1, y1 - r), (x1 - k, y1 - k), (x1 - r, y1))
    line((x1 - r, y1), (x0 + r, y1))
    arc((x0 + r, y1), (x0 + k, y1 - k), (x0, y1 - r))
    line((x0, y1 - r), (x0, y0 + r))
    arc((x0, y0 + r), (x0 + k, y0 + k), (x0 + r, y0))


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
        rounded_rect(x - CUTOUT / 2, y - CUTOUT / 2, x + CUTOUT / 2, y + CUTOUT / 2, CUTOUT_R)
        n_plain += 1
n_holes = 0
for f in holes:
    x, y = at(f)
    if not (X0 + HOLE_EDGE_MIN < x < X1 - HOLE_EDGE_MIN and BACK + HOLE_EDGE_MIN < y < FRONT - HOLE_EDGE_MIN):
        continue
    near = min(math.dist(at(k), (x, y)) for k in keys)
    place(os.path.join(KICAD_LIB, HOLE_FOOTPRINT[0]), HOLE_FOOTPRINT[1], f.GetReference(), (x, y))
    n_holes += 1
    print("%s: M2 hole at %.3f, %.3f (nearest key centre %.2f mm)" % (f.GetReference(), x, y, near))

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
    text = text.replace("(setup", "(setup" + chr(10) + chr(9) * 2 + stackup, 1)
    with open(OUT_FILE, "w", encoding="utf-8", newline=chr(10)) as fh:
        fh.write(text)
print("plate: %.3f..%.3f x %.3f..%.3f (%.2f x %.2f mm), corner radius %.3f, %g mm thick"
      % (X0, X1, BACK, FRONT, X1 - X0, FRONT - BACK, CORNER_R, THICKNESS))
print("%d keys: %d plain cut-outs (%g mm, r %g) and %d with a stabilizer; %d M2 holes of %d on the board"
      % (len(keys), n_plain, CUTOUT, CUTOUT_R, len(keys) - n_plain, n_holes, len(holes)))
print("written: %s" % OUT_FILE)
