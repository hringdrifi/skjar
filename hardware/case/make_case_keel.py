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
R_BACK, R_FRONT = 8.0, 9.05     # corners of the crease (plan view); the front a hair over the old outline (9.0), so
                                # that the two do not coincide and leave slivers
TOP_R_BACK = 4.0                # back corners of the top (3.5 on the old outline)
TOP_BACK_IN = 0.05              # the top starts this far inside the old back wall: coinciding corners left slivers that no
                                # fillet could follow
TOP_FRONT_IN = 4.2              # how far the front face has raked in by the height of the glass (the key deck is lower)
SIDE_IN = 5.8                   # how far the bottom draws in from the crease at the back end of the sides. The sides lean
                                # at one angle all along, so they are flat; the body is lower at the front, so there the
                                # bottom draws in less (a constant width would twist them)
BOTTOM_IN = 4.5                 # how far it draws in at the front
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
VENT_Z = (-9.5, -3.6)           # grooves can be opened through the back wall between these heights...
VENT_X = []                     # ...within these x ranges. None (2026-12-23): little use for the heat, the speaker fires up
                                # through the board, and holes let in dust. Clear of the battery holder, H7's column and
                                # C206: [(105.0, 138.5), (173.5, 191.0)]

# ---- Logo ------------------------------------------------------------------------------------------
SKUF_SIDE = 9.0                 # feet: further in than on the one-piece case (7.0), clear of the leaning sides
LOGO_FILE = os.path.join(HERE, "..", "pcb", "lib", "skjar.pretty", "SKJAR_Logo.kicad_mod")
LOGO_W = 21.0                   # strokes about 0.33 wide
LOGO_DEPTH = 0.4
ACCENT_LIFT = 0.2               # the accent of the A sits this much higher than in the logo: the ridge left between them was
                                # only 0.40 wide, now 0.60
LOGO_Z = -1.7                   # level with the USB-C
LOGO_X = -64.9                  # centre, from the middle of the case


# ---- The inside, from make_case.py -----------------------------------------------------------------
def run_base():
    path = os.path.join(HERE, "make_case.py")
    with open(path, encoding="utf-8") as fh:
        src = fh.read()
    tmp = tempfile.gettempdir()
    for name, value in (("HERE", repr(HERE)), ("OUT_DIR", repr(os.path.join(tmp, "skjar-keel-base"))),
                        ("EDGE_FILLET", "0.0"), ("BOTTOM_FILLET", "0.0"),
                        ("SKUF_SIDE", repr(SKUF_SIDE))):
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


def ring(corners, radii, z_of_y):
    """Edges of a rounded quadrilateral lying in the plane z = z_of_y(y): line, corner, line, corner... The corners are
    plan-view points (KiCad x, y), clockwise from the back left; each corner is an arc in plan view."""
    s = z_of_y(1.0) - z_of_y(0.0)
    shear = App.Matrix(1, 0, 0, 0, 0, 1, 0, 0, 0, -s, 1, z_of_y(0.0), 0, 0, 0, 1)
    pts = [V(x, -y, 0) for x, y in corners]
    arcs = []
    for i, (p, r) in enumerate(zip(pts, radii)):
        a, b = (pts[i - 1] - p).normalize(), (pts[(i + 1) % 4] - p).normalize()
        half = a.getAngle(b) / 2
        t = r / math.tan(half)
        mid = p + (a + b).normalize() * (r / math.sin(half) - r)
        arcs.append((p + a * t, mid, p + b * t))
    edges = []
    for i in range(4):
        edges.append(Part.LineSegment(shear.multVec(arcs[i][2]), shear.multVec(arcs[(i + 1) % 4][0])).toShape())
        arc = Part.Arc(*arcs[(i + 1) % 4]).toShape()
        edges.append(arc.translated(V(0, 0, z_of_y(0.0))) if abs(s) < 1e-12 else arc.transformGeometry(shear).Edges[0])
    return edges


def flat(points):
    """A plane face through four points; stops if they are not in one plane."""
    n = (points[1] - points[0]).cross(points[2] - points[0]).normalize()
    off = abs((points[3] - points[0]).dot(n))
    if off > 1e-6:
        print("an outside face is twisted by %.4f mm" % off)
        raise SystemExit(1)
    return Part.Face(Part.makePolygon(points + [points[0]]))


def ends(e):
    return e.valueAt(e.FirstParameter), e.valueAt(e.LastParameter)


def wall(low, high):
    """Faces between two rings: planes between the lines, ruled surfaces round the corners."""
    faces = []
    for i, (a, b) in enumerate(zip(low, high)):
        if i % 2 == 0:
            (p, q), (u, v) = ends(a), ends(b)
            faces.append(flat([p, q, v, u]))
        else:
            faces.append(Part.makeRuledSurface(a, b))
    return faces


def side_in(y):
    """How far the bottom edge is in from the side at y: the same angle everywhere."""
    return SIDE_IN * (crease(y) - bottom(y)) / (crease(YB) - bottom(YB))


# The envelope: blade above the crease, hull below it
yb, yf = YB + BOTTOM_IN_BACK, Y1 - BOTTOM_IN
ring_c = ring([(X0, YB), (X1, YB), (X1, Y1), (X0, Y1)], [R_BACK, R_BACK, R_FRONT, R_FRONT], crease)
ring_t = ring([(X0, Y0 + TOP_BACK_IN), (X1, Y0 + TOP_BACK_IN), (X1, Y1 - TOP_FRONT_IN), (X0, Y1 - TOP_FRONT_IN)],
              [TOP_R_BACK, TOP_R_BACK, R_FRONT, R_FRONT], lambda y: TOP)
ring_b = ring([(X0 + side_in(yb), yb), (X1 - side_in(yb), yb), (X1 - side_in(yf), yf), (X0 + side_in(yf), yf)],
              [BOTTOM_R] * 4, bottom)
shell = Part.makeShell(wall(ring_b, ring_c) + wall(ring_c, ring_t)
                       + [Part.Face(Part.Wire(ring_b)), Part.Face(Part.Wire(ring_t))])
shell.sewShape()
envelope = Part.Solid(shell.Shells[0])
if envelope.Volume < 0:
    envelope.reverse()
print("envelope: valid=%s, closed=%s; sides lean %.2f deg, bottom drawn in %.2f at the back, %.2f at the front"
      % (envelope.isValid(), envelope.isClosed(),
         math.degrees(math.atan(SIDE_IN / (crease(YB) - bottom(YB)))), side_in(yb), side_in(yf)))
ring_b = Part.Wire(ring_b)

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
    cap = min(min(y for x, y in p) for p in polys if max(y for x, y in p) > 0)     # top of the letters
    polys = [[(x, y - ACCENT_LIFT / k) for x, y in p] if max(y for x, y in p) < cap else p for p in polys]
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
