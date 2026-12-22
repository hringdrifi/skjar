"""Generate the "Keel" version of the SKJÁR case as STEP: the inside of the one-piece case, a new outside.

Run with FreeCAD's command-line Python (1.1):
    "C:/Program Files/FreeCAD 1.1/bin/freecadcmd.exe" make_case_keel.py

Everything the board and the display touch (wells, columns, screw holes, port openings, ribs, vents under the CM0,
SKUF slots) comes from make_case.py, which is run here with its outside rounds switched off and its output sent to a
temporary folder: generated/skjar-case-onepiece.step is not written. Change the inside there, the outside here.

The outside: a crease runs round the case. Above it a thin blade, whose back and front faces rake outwards going down;
below it the body draws in on all sides, so the blade seems to float. Behind the old back wall the case grows by BACK_EXT,
cut into fins; the connectors sit in bays between the fins, on the old back wall, so their fit is unchanged.
Coordinates as in make_case.py (KiCad x and y, z 0 at the bottom of the board).
"""
import hashlib
import math
import os
import re
import tempfile
import FreeCAD as App
import Part

try:
    HERE = os.path.dirname(os.path.abspath(__file__))
except NameError:
    HERE = os.getcwd()
OUT_FILE = os.environ.get("KEEL_OUT") or os.path.join(HERE, "generated", "skjar-case-keel.step")
V = App.Vector

# ---- Outside ---------------------------------------------------------------------------------------
BACK_EXT = 6.0                  # the crease at the back is this far behind the old back wall
CREASE_BACK, CREASE_FRONT = 5.0, 1.8    # height (z) of the crease at the back and front edges
R_BACK, R_FRONT = 8.0, 9.0      # corners of the crease (plan view)
TOP_R_BACK = 4.0                # back corners of the top (3.5 on the old outline)
TOP_BACK_IN = 0.05              # the top starts this far inside the old back wall: coinciding corners left slivers that no
                                # fillet could follow
TOP_FRONT_IN = 4.2              # how far the front face has raked in by the height of the glass (the key deck is lower)
BOTTOM_IN = 4.5                 # how far the bottom draws in from the crease: sides and front
BOTTOM_IN_BACK = 5.0            # and at the back
BOTTOM_R = 6.0
TOP_FILLET = 0.6                # round-over of the top outer edge
BOTTOM_FILLET = 0.5             # round-over of the bottom outer edge

# ---- Fins and bays ---------------------------------------------------------------------------------
FIN_T, FIN_GAP = 1.4, 1.6
FIN_TOP = 3.4                   # the grooves end here, under the crease
BAY_TOP = 4.0
BAY_R = 2.0                     # upper corners of the bays
MID_BAY_HALF = 9.0              # half width of the middle bay (audio)
MID_FINS = 15                   # fins between the middle bay and an outer bay
SIDE_BAY_W = 44.0               # USB-C + microSD on one side, USB-C + logo on the other (mirrored)
END_FINS = 5                    # grooves outside the outer bays
VENT_Z = (-9.5, -3.6)           # grooves opened through the back wall (warm air out)
VENT_X = [(105.0, 138.5), (173.5, 191.0)]   # where: clear of the battery holder, H7's column and C206

# ---- Logo ------------------------------------------------------------------------------------------
LOGO_FILE = os.path.join(HERE, "..", "pcb", "lib", "skjar.pretty", "SKJAR_Logo.kicad_mod")
LOGO_W = 21.0                   # strokes about 0.33 wide
LOGO_DEPTH = 0.5
LOGO_Z = -1.7                   # level with the USB-C
LOGO_X = -64.9                  # centre, from the middle of the case


# ---- The inside, from make_case.py -----------------------------------------------------------------
def run_base():
    path = os.path.join(HERE, "make_case.py")
    with open(path, encoding="utf-8") as fh:
        src = fh.read()
    tmp = tempfile.gettempdir()
    for name, value in (("HERE", repr(HERE)), ("OUT_DIR", repr(os.path.join(tmp, "skjar-keel-base"))),
                        ("EDGE_FILLET", "0.0"), ("BOTTOM_FILLET", "0.0")):
        src, n = re.subn(r"^%s = .*$" % name, lambda m: "%s = %s" % (name, value), src, flags=re.M)
        if n != 1:
            raise SystemExit("make_case.py: %s not found once" % name)
    with open(os.path.join(HERE, "..", "pcb", "skjar.kicad_pcb"), "rb") as fh:
        key = hashlib.sha1(src.encode("utf-8") + fh.read()).hexdigest()[:16]
    cache = os.path.join(tmp, "skjar-keel-base-%s.brep" % key)
    head, body = src.split("# ---- One-piece case ---", 1)      # the constants and helpers are needed either way
    ns = {"__name__": "make_case", "__file__": path}
    exec(compile(head, path, "exec"), ns)
    if os.path.exists(cache):
        ns["case"] = Part.Shape()
        ns["case"].read(cache)
    else:
        exec(compile("# " + body, path, "exec"), ns)
        ns["case"].exportBrep(cache)
    return ns


B = run_base()
base, X0, X1, Y0, Y1, TOP, bottom = (B[k] for k in ("case", "X0", "X1", "Y0", "Y1", "TOP", "bottom"))
PARTS = B["PARTS"]
XC = (X0 + X1) / 2
YB = Y0 - BACK_EXT              # the crease at the back


def crease(y):
    return CREASE_BACK + (CREASE_FRONT - CREASE_BACK) * (y - YB) / (Y1 - YB)


def ring(x0, y0, x1, y1, r_back, r_front, z_of_y):
    """Rounded rectangle lying in the plane z = z_of_y(y) (KiCad y): lines and arcs in plan view."""
    s = z_of_y(1.0) - z_of_y(0.0)
    shear = App.Matrix(1, 0, 0, 0, 0, 1, 0, 0, 0, -s, 1, z_of_y(0.0), 0, 0, 0, 1)
    p = lambda x, y: V(x, -y, 0)
    k = 1 - math.sqrt(0.5)
    b, f = r_back, r_front
    pts = [((x0 + b, y0), (x1 - b, y0)), ((x1 - b, y0), (x1 - b * k, y0 + b * k), (x1, y0 + b)),
           ((x1, y0 + b), (x1, y1 - f)), ((x1, y1 - f), (x1 - f * k, y1 - f * k), (x1 - f, y1)),
           ((x1 - f, y1), (x0 + f, y1)), ((x0 + f, y1), (x0 + f * k, y1 - f * k), (x0, y1 - f)),
           ((x0, y1 - f), (x0, y0 + b)), ((x0, y0 + b), (x0 + b * k, y0 + b * k), (x0 + b, y0))]
    edges = []
    for q in pts:
        if len(q) == 2:
            a, c = (shear.multVec(p(*t)) for t in q)
            edges.append(Part.LineSegment(a, c).toShape())
        elif abs(s) < 1e-12:
            edges.append(Part.Arc(*[shear.multVec(p(*t)) for t in q]).toShape())
        else:
            edges.append(Part.Arc(*[p(*t) for t in q]).toShape().transformGeometry(shear).Edges[0])
    return Part.Wire(edges)


def loft(a, b):
    s = Part.makeLoft([a, b], True, True)
    if s.Volume < 0:
        s.reverse()
    return s


# The envelope: blade above the crease, hull below it
ring_c = ring(X0, YB, X1, Y1, R_BACK, R_FRONT, crease)
ring_t = ring(X0, Y0 + TOP_BACK_IN, X1, Y1 - TOP_FRONT_IN, TOP_R_BACK, R_FRONT, lambda y: TOP)
ring_b = ring(X0 + BOTTOM_IN, YB + BOTTOM_IN_BACK, X1 - BOTTOM_IN, Y1 - BOTTOM_IN, BOTTOM_R, BOTTOM_R, bottom)
envelope = loft(ring_c, ring_t).fuse(loft(ring_b, ring_c))

# The old case, with a block behind it (over the old corners too), trimmed to the envelope
old = B["outer"].copy()
block = Part.makeBox(X1 - X0, 12 + BACK_EXT, TOP - B["DEEP"], V(X0, -(Y0 + 12), B["DEEP"])).cut(old)
case = base.fuse(block).common(envelope).removeSplitter()
print("envelope trimmed: valid=%s, %d solid(s), %.0f mm3" % (case.isValid(), len(case.Solids), case.Volume))


def outer_edges(z_test):
    """Edges on the outside of the envelope whose middle passes z_test(point)."""
    out = []
    for e in case.Edges:
        m = e.valueAt((e.FirstParameter + e.LastParameter) / 2)
        if z_test(m, e):
            out.append(e)
    return out


def flat_top(m, e):
    """Outer edge of the top: the glass level, the slope or the key deck, not the wells."""
    if any(v.Point.z < TOP - B["DECK_DROP"] - 0.01 for v in e.Vertexes) or m.z < TOP - B["DECK_DROP"] - 0.01:
        return False
    x, y = m.x, -m.y
    fx0, fy0, fx1, fy1 = B["DISPLAY_FRAME"]
    return x < fx0 - 0.3 or x > fx1 + 0.3 or y < fy0 - 0.3 or y > B["board_well"][3] + 0.5


try:
    c = case.makeFillet(TOP_FILLET, outer_edges(flat_top))
    assert c.isValid()
    case = c
except Exception as ex:
    print("top fillet skipped: %s" % ex)
try:
    low = outer_edges(lambda m, e: abs(m.z - bottom(-m.y)) < 0.02 and ring_b.distToShape(Part.Vertex(m))[0] < 0.02)
    c = case.makeFillet(BOTTOM_FILLET, low)
    assert c.isValid()
    case = c
except Exception as ex:
    print("bottom fillet skipped: %s" % ex)

# ---- Bays and fins ---------------------------------------------------------------------------------
pitch = FIN_T + FIN_GAP
mid_out = MID_BAY_HALF + MID_FINS * FIN_T + (MID_FINS - 1) * FIN_GAP      # from the centre to the inner edge of a side bay
side_out = mid_out + SIDE_BAY_W
DEEP = B["DEEP"] - 2


def box(x0, x1, y0, y1, z0, z1):
    return Part.makeBox(x1 - x0, y1 - y0, z1 - z0, V(x0, -y1, z0))


def bay(x0, x1):
    b = box(x0, x1, YB - 3, Y0, DEEP, BAY_TOP)
    return b.makeFillet(BAY_R, [e for e in b.Edges if all(abs(v.Point.z - BAY_TOP) < 1e-6 for v in e.Vertexes)
                                and abs(e.Vertexes[0].Point.x - e.Vertexes[1].Point.x) < 1e-6])


bays = [(XC - MID_BAY_HALF, XC + MID_BAY_HALF), (XC + mid_out, XC + side_out), (XC - side_out, XC - mid_out)]
grooves = []                    # x of the left side of each groove
for sign in (1, -1):
    for start, n in ((MID_BAY_HALF, MID_FINS - 1), (side_out, END_FINS)):
        for i in range(n):
            a = start + FIN_T + i * pitch
            grooves.append(XC + a if sign > 0 else XC - a - FIN_GAP)
grooves.sort()
tools = [bay(*b) for b in bays] + [box(x, x + FIN_GAP, YB - 3, Y0, DEEP, FIN_TOP) for x in grooves]
vents = [x for x in grooves if any(a <= x and x + FIN_GAP <= b for a, b in VENT_X)
         and all(x + FIN_GAP < rib - B["RIB_T"] / 2 or x > rib + B["RIB_T"] / 2 for rib in B["RIBS_X"])]   # not into a rib
tools += [box(x, x + FIN_GAP, Y0 - 0.5, B["board_well"][1] + 0.3, *VENT_Z) for x in vents]
case = case.cut(Part.makeCompound(tools))

# The chamfered recesses of make_case.py (microSD, audio) were made in the old back wall and are still there.


# ---- Logo in the left bay (mirrors the microSD) ----------------------------------------------------
def loops(pts):
    """Split an outline that runs into its own holes over zero-width slits (KiCad writes A and R so) into closed
    loops, the largest first."""
    out, path = [], []
    for q in pts:
        hit = next((i for i, a in enumerate(path) if math.dist(a, q) < 1e-6), None)
        if hit is not None:
            out.append(path[hit:])
            path = path[:hit]
        path.append(q)
    out.append(path)
    area = lambda c: abs(sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(c, c[1:] + c[:1]))) / 2
    return sorted((c for c in out if len(c) > 2 and area(c) > 1e-4), key=area, reverse=True)


def logo():
    with open(LOGO_FILE, encoding="utf-8") as fh:
        polys = re.findall(r"\(fp_poly \(pts (.*?)\) \(stroke", fh.read())
    polys = [[(float(a), float(b)) for a, b in re.findall(r"\(xy (-?[\d.]+) (-?[\d.]+)\)", p)] for p in polys]
    xs, ys = [x for p in polys for x, y in p], [y for p in polys for x, y in p]
    k = LOGO_W / (max(xs) - min(xs))
    mx, my = (max(xs) + min(xs)) / 2, (max(ys) + min(ys)) / 2
    at = XC + LOGO_X
    solids = []
    for p in polys:             # read from behind: the letters run towards -x
        prisms = []
        for c in loops(p):
            pts = [V(at - (x - mx) * k, -(Y0 - 0.5), LOGO_Z - (y - my) * k) for x, y in c]
            prisms.append(Part.Face(Part.makePolygon(pts + [pts[0]])).extrude(V(0, -LOGO_DEPTH - 0.5, 0)))
        solids.append(prisms[0].cut(prisms[1:]) if len(prisms) > 1 else prisms[0])
    return Part.makeCompound(solids)


case = case.cut(logo())
if len(case.Solids) != 1:
    print("solids: %s" % [round(s.Volume, 2) for s in case.Solids])
case = case.Solids[0] if len(case.Solids) == 1 else case

os.makedirs(os.path.dirname(OUT_FILE), exist_ok=True)
case.exportStep(OUT_FILE)
back = Part.Shape()             # a shape can be valid here and not after the round trip: check the file itself
back.read(OUT_FILE)
if not (back.isValid() and len(back.Solids) == 1 and abs(back.Volume - case.Volume) < 1.0):
    print("the STEP file does not read back as one valid solid")
    raise SystemExit(1)
print("%s: valid=%s, solids=%d, %.0f mm3" % (os.path.basename(OUT_FILE), case.isValid(), len(case.Solids), case.Volume))
print("crease outline %.2f x %.2f mm; blade %.2f thick at the back, %.2f at the front; %d grooves, %d of them vents (%.0f mm2)"
      % (X1 - X0, Y1 - YB, TOP - CREASE_BACK, TOP - B["DECK_DROP"] - CREASE_FRONT, len(grooves), len(vents),
         len(vents) * FIN_GAP * (VENT_Z[1] - VENT_Z[0])))
print("bays x: %s" % ", ".join("%.2f..%.2f" % b for b in bays))
