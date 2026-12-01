"""Generate a simplified SKJÁR case (a plain tub) as STEP, to work out how the board is fastened.

Run with FreeCAD's command-line Python (1.1):
    "C:/Program Files/FreeCAD 1.1/bin/freecadcmd.exe" make_case_tub.py

The tub has the same plan outline, floor and typing angle as make_case.py, but an open top with a level rim and
nothing for the display. The board stands on hexagonal female-female spacers (M2), one per mounting hole:

    screw from the top -> board -> spacer -> seat of the case <- screw from below (head in a counterbore)

Under each spacer the case has a seat whose top is parallel to the board: a pedestal where the floor is further
away than the spacer is long, a shallow pocket where it is closer. Screw holes and counterbores are square to the
board, not to the bottom of the case (the bottom slopes by ANGLE).

Coordinates are those of make_case.py: X = KiCad x, Y = -KiCad y, Z = 0 at the bottom of the board. Positions are
written in KiCad coordinates (mm, y down).

Read from the board file (save the board first):
- the case outline (plan view) on the user layer CASE_LAYER; without any, the board plus GAP and WALL;
- the board outline (Edge.Cuts);
- the board screws: the footprints whose reference is H<n>, plus EXTRA_SCREWS;
- the parts the openings in the back wall are for (BACK_PORTS; a part that is not on the board is skipped).
"""
import math
import os
import re
import FreeCAD as App
import Part

HERE = os.path.dirname(os.path.abspath(__file__))
BOARD_FILE = os.environ.get("SKJAR_BOARD") or os.path.join(HERE, "..", "pcb", "skjar.kicad_pcb")   # another board to try
OUT_DIR = os.environ.get("SKJAR_OUT") or os.path.join(HERE, "generated")   # the STEP files the scripts make
CASE_LAYER = "User.1"
SNAP = 0.01                     # join outline end points closer than this
V = App.Vector

# ---- Board -----------------------------------------------------------------------------------------
BOARD = (34.131, 15.725, 262.731, 161.925)      # Edge.Cuts, x0 y0 x1 y1 (replaced by the board file's)
BOARD_TOP = 1.2
LOWEST_PART = -1.9              # bottom of the key sockets (the parts at the front edge)

# ---- Tub (same floor as make_case.py) --------------------------------------------------------------
ANGLE = 3.5                     # typing angle, degrees (3.0 from 2026-11-09 to 11-29)
GAP = 0.45                      # board to wall
WALL = 2.0                      # wall thickness, used only without an outline on CASE_LAYER
WELL_R = 2.3                    # corner radius of the well
FLOOR = 2.0                     # floor thickness, at least (1.6 until 2026-11-29)
FLOOR_GAP = 0.6                 # lowest part to the inside of the floor (at the front)
RIM = 8.0                       # top of the walls, above the bottom of the board

# ---- Spacers and screws ----------------------------------------------------------------------------
SPACER_L = 3.0                  # length of the spacer
SPACER_AF = 4.0                 # across the flats
SPACER_HOLE = 1.6               # drawn hole of the spacer (M2 tap drill)
EXTRA_SCREWS = []               # more positions to try, KiCad (x, y), besides the H<n> footprints
SEAT_D = 6.5                    # pedestal under a spacer
SEAT_POCKET_D = 5.4             # pocket for a spacer where the floor is closer than SPACER_L (corners 4.62)
SEAT_T = 1.0                    # case material between the spacer and the screw head
SCREW_D = 2.2                   # M2 clearance hole
CBORE_D = 4.2                   # counterbore for the head of the screw from below
HEAD_H = 0.6                    # height of that head (extra low head), to report how far it sticks out
SCREW_TOP = 2.5                 # length of the screw from the top (through the board)
SCREW_BOTTOM = 2.5              # length of the screw from below

# Openings in the back wall: (part, x offset from the part, z centre, width, height, corner radius)
# (2026-11-29: sizes from the user's touched-up model case_20261129.step)
BACK_PORTS = [("J2", 0.0, -1.68, 9.54, 3.76, 1.5),           # USB-C (shell 8.94 x 3.26; was 10.0 x 4.4 at z -1.63)
              ("J1", 0.0, -1.68, 9.54, 3.76, 1.5),           # USB-C (shell 8.94 x 3.26; was 10.0 x 4.4 at z -1.63)
              ("J402", 0.0, -2.5, 5.6, 5.6, 2.8),            # audio, round (was 7.0)
              ("J201", 0.0, -1.4, 13.0, 2.0, 0.5)]           # microSD: card 0.75-1.75 below the board, its grip 0.3 more away from it (was 14.5 x 4.0 at z -2.0)
# Recesses in the outside of the back wall round an opening: (part, margin round the opening, depth from the outside)
PORT_RECESSES = [("J201", 2.0, 1.0)]                         # microSD: the locked card comes out past the recess (2026-11-29)


# ---- Board file (as in make_case.py) ---------------------------------------------------------------
def top_level_items(text, kind):
    """Yield the text of each top-level (kind ...) item of a KiCad board file (as KiCad formats it: the item
    closes with a line holding a single tab and ")")."""
    for m in re.finditer(r"^\t\(%s\b" % kind, text, re.M):
        line_end = text.index("\n", m.start())
        if text[m.start():line_end].rstrip().endswith(")") and text.count("(", m.start(), line_end) == \
                text.count(")", m.start(), line_end):
            yield text[m.start():line_end]
        else:
            yield text[m.start():text.index("\n\t)", m.start()) + 3]


def xy(item, key):
    m = re.search(r"\(%s (-?[\d.]+) (-?[\d.]+)" % key, item)
    return (float(m.group(1)), float(m.group(2))) if m else None


def P(p):
    return V(p[0], -p[1], 0)


def read_outline(text, layer=CASE_LAYER):
    """Edges (z = 0, case coordinates) drawn on a layer. End points closer than SNAP are joined."""
    edges = []
    ends = []

    def E(p):
        for q in ends:
            if math.dist(p, q) < SNAP:
                return P(q)
        ends.append(p)
        return P(p)

    for kind in ("gr_line", "gr_arc", "gr_rect", "gr_circle", "gr_poly"):
        for it in top_level_items(text, kind):
            if '(layer "%s")' % layer not in it:
                continue
            if kind == "gr_line":
                edges.append(Part.LineSegment(E(xy(it, "start")), E(xy(it, "end"))).toShape())
            elif kind == "gr_arc":
                edges.append(Part.Arc(E(xy(it, "start")), P(xy(it, "mid")), E(xy(it, "end"))).toShape())
            elif kind == "gr_rect":
                (a, b), (c, d) = xy(it, "start"), xy(it, "end")
                pts = [(a, b), (c, b), (c, d), (a, d), (a, b)]
                edges += [Part.LineSegment(P(pts[k]), P(pts[k + 1])).toShape() for k in range(4)]
            elif kind == "gr_circle":
                c, e = xy(it, "center"), xy(it, "end")
                edges.append(Part.makeCircle(math.dist(c, e), P(c)))
            else:
                pts = [(float(a), float(b)) for a, b in re.findall(r"\(xy (-?[\d.]+) (-?[\d.]+)\)", it)]
                pts.append(pts[0])
                edges += [Part.LineSegment(P(pts[k]), P(pts[k + 1])).toShape() for k in range(len(pts) - 1)]
    return edges


def read_footprints(text, pattern):
    """{reference: (x, y)} of the footprints whose reference matches the pattern."""
    found = {}
    for it in top_level_items(text, "footprint"):
        m = re.search(r'\(property "Reference" "(%s)"' % pattern, it)
        if m:
            found[m.group(1)] = xy(it, "at")
    return found


with open(BOARD_FILE, encoding="utf-8") as fh:
    board_text = fh.read()
OUTLINE_EDGES = read_outline(board_text)
_edge = read_outline(board_text, "Edge.Cuts")
if _edge:
    _bb = Part.Compound(_edge).BoundBox
    BOARD = (_bb.XMin, -_bb.YMax, _bb.XMax, -_bb.YMin)
SCREWS = sorted(read_footprints(board_text, r"H\d+").items(), key=lambda kv: int(kv[0][1:]))
SCREWS += [("X%d" % (k + 1), p) for k, p in enumerate(EXTRA_SCREWS)]
PARTS = read_footprints(board_text, "|".join(re.escape(p[0]) for p in BACK_PORTS))
print("board: %.2f..%.2f x %.2f..%.2f; outline: %s; screws: %d"
      % (BOARD[0], BOARD[2], BOARD[1], BOARD[3],
         "%d edges on %s" % (len(OUTLINE_EDGES), CASE_LAYER) if OUTLINE_EDGES else "board + gap + wall", len(SCREWS)))
if not SCREWS:
    print("no H<n> footprint on the board and no EXTRA_SCREWS: the tub has no seats")

# ---- Derived ---------------------------------------------------------------------------------------
board_well = (BOARD[0] - GAP, BOARD[1] - GAP, BOARD[2] + GAP, BOARD[3] + GAP)
if OUTLINE_EDGES:
    _bb = Part.Compound(OUTLINE_EDGES).BoundBox
    X0, X1, Y0, Y1 = _bb.XMin, _bb.XMax, -_bb.YMax, -_bb.YMin
else:
    X0, Y0, X1, Y1 = board_well[0] - WALL, board_well[1] - WALL, board_well[2] + WALL, board_well[3] + WALL
TAN = math.tan(math.radians(ANGLE))


def floor_in(y):
    """Inside of the floor: clears the lowest part at the front edge of the board, drops towards the back."""
    return LOWEST_PART - FLOOR_GAP - (BOARD[3] - y) * TAN


def bottom(y):
    return floor_in(y) - FLOOR


DEEP = bottom(Y0) - 5.0          # below everything


def rrect(x0, y0, x1, y1, r, z0, z1):
    """Rounded rectangle prism from KiCad coordinates."""
    w, h = x1 - x0, y1 - y0
    r = min(r, w / 2 - 0.01, h / 2 - 0.01)
    box = Part.makeBox(w, h, z1 - z0, V(x0, -y1, z0))
    if r <= 0:
        return box
    edges = [e for e in box.Edges if abs(e.Vertexes[0].Point.z - e.Vertexes[1].Point.z) > 1e-6]
    return box.makeFillet(r, edges)


def cyl(x, y, d, z0, z1):
    return Part.makeCylinder(d / 2, z1 - z0, V(x, -y, z0))


def hexagon(x, y, af, z0, z1):
    """Hexagonal prism, two flats facing the front and the back."""
    r = af / math.sqrt(3)
    pts = [V(x + r * math.cos(math.radians(60 * k)), -y + r * math.sin(math.radians(60 * k)), z0) for k in range(6)]
    return Part.Face(Part.makePolygon(pts + [pts[0]])).extrude(V(0, 0, z1 - z0))


def wedge(z_of_y, z_top, x0=-10, x1=320):
    """Solid between the plane z = z_of_y(y) and z_top (KiCad y)."""
    ya, yb = Y0 - 20, Y1 + 20
    pts = [V(x0, -ya, z_of_y(ya)), V(x0, -yb, z_of_y(yb)), V(x0, -yb, z_top), V(x0, -ya, z_top)]
    face = Part.Face(Part.makePolygon(pts + [pts[0]]))
    return face.extrude(V(x1 - x0, 0, 0))


def slot_y(x, z, w, h, r, y0, y1):
    """Rounded opening through a wall that faces y (KiCad), centred at x, z (round when w == h == 2 r)."""
    if abs(w - h) < 1e-9 and r >= w / 2 - 1e-9:
        return Part.makeCylinder(w / 2, y1 - y0, V(x, -y0, z), V(0, -1, 0))
    r = min(r, w / 2 - 0.01, h / 2 - 0.01)
    box = Part.makeBox(w, y1 - y0, h, V(x - w / 2, -y1, z - h / 2))
    if r <= 0:
        return box
    edges = [e for e in box.Edges if abs(e.Vertexes[0].Point.y - e.Vertexes[1].Point.y) > 1e-6]
    return box.makeFillet(r, edges)


# ---- Tub -------------------------------------------------------------------------------------------
if OUTLINE_EDGES:
    _wire = Part.Wire(Part.__sortEdges__(OUTLINE_EDGES))
    if not _wire.isClosed():
        print("the outline on %s is not closed" % CASE_LAYER)      # freecadcmd does not print the exit message
        raise SystemExit(1)
    outer = Part.Face(_wire).extrude(V(0, 0, RIM - DEEP))
    outer.translate(V(0, 0, DEEP))
else:
    outer = rrect(X0, Y0, X1, Y1, WELL_R + WALL, DEEP, RIM)
solid = outer.common(wedge(bottom, RIM))
tub = solid.cut(rrect(*board_well, WELL_R, DEEP, RIM + 1).common(wedge(floor_in, RIM + 1)))

SEAT_TOP = -SPACER_L             # where the spacers stand
HEAD_SEAT = SEAT_TOP - SEAT_T    # where the heads of the screws from below sit
for name, (x, y) in SCREWS:
    tub = tub.fuse(cyl(x, y, SEAT_D, DEEP, SEAT_TOP).common(solid))
for name, (x, y) in SCREWS:
    tub = tub.cut(cyl(x, y, SEAT_POCKET_D, SEAT_TOP, RIM + 1))     # only cuts where the floor is above the seat
    tub = tub.cut(cyl(x, y, SCREW_D, DEEP, 1.0))
    tub = tub.cut(cyl(x, y, CBORE_D, DEEP, HEAD_SEAT))
for ref, dx, z, w, h, r in BACK_PORTS:
    if ref in PARTS:
        tub = tub.cut(slot_y(PARTS[ref][0] + dx, z, w, h, r, Y0 - 1, board_well[1] + 1))
    else:
        print("no %s on the board: its opening is left out" % ref)
for ref, m, depth in PORT_RECESSES:
    if ref not in PARTS:
        continue
    dx, z, w, h, r = [p[1:] for p in BACK_PORTS if p[0] == ref][0]
    tub = tub.cut(slot_y(PARTS[ref][0] + dx, z, w + 2 * m, h + 2 * m, r + m, Y0 - 1, Y0 + depth))
tub = tub.removeSplitter()

spacers = []
for name, (x, y) in SCREWS:
    spacers.append(hexagon(x, y, SPACER_AF, SEAT_TOP, 0.0).cut(cyl(x, y, SPACER_HOLE, SEAT_TOP - 1, 1.0)))

# ---- Report ----------------------------------------------------------------------------------------
print("spacers M2 x %g (across flats %g); seat at z %.2f, screw heads at z %.2f" % (SPACER_L, SPACER_AF, SEAT_TOP,
                                                                                HEAD_SEAT))
print("  screw from the top M2 x %g: %.1f mm in the spacer; from below M2 x %g: %.1f mm; %.1f mm between their ends"
      % (SCREW_TOP, SCREW_TOP - BOARD_TOP, SCREW_BOTTOM, SCREW_BOTTOM - SEAT_T,
         SPACER_L - (SCREW_TOP - BOARD_TOP) - (SCREW_BOTTOM - SEAT_T)))
if SPACER_L - (SCREW_TOP - BOARD_TOP) - (SCREW_BOTTOM - SEAT_T) < 0:
    print("  the two screws meet inside the spacer: use shorter screws or a longer spacer")
print("  hole     x       y    floor   seat: pedestal(+) / pocket(-)   counterbore   head sticks out")
for name, (x, y) in SCREWS:
    half = SEAT_POCKET_D / 2 * TAN                     # the floor slopes across the seat
    gap = -floor_in(y)                                 # board to floor at the centre
    rise = gap - SPACER_L                              # pedestal height (centre); negative: pocket depth
    left = FLOOR + min(rise - half, 0.0) - SEAT_T      # floor left under the head seat at the front of a pocket
    depth = HEAD_SEAT - bottom(y)                      # counterbore depth at the centre
    notes = []
    if depth < 0:
        notes.append("floor too thin here: the seat is below the bottom of the case")
    elif HEAD_H - (depth - CBORE_D / 2 * TAN) > 0:
        notes.append("%.2f" % (HEAD_H - (depth - CBORE_D / 2 * TAN)))
    else:
        notes.append("no")
    if rise - half < 0 and left < 0:
        notes.append("pocket eats into the head seat")
    print("  %-4s %7.2f %7.2f  %5.2f   %+6.2f                          %5.2f         %s"
          % (name, x, y, gap, rise, max(depth, 0.0), "; ".join(notes)))

for shape, name in ((tub, "skjar-case-tub.step"), (Part.Compound(spacers), "skjar-case-tub-spacers.step")):
    if name.endswith("spacers.step") and not spacers:
        continue
    os.makedirs(OUT_DIR, exist_ok=True)
    path = os.path.join(OUT_DIR, name)
    shape.exportStep(path)
    bb = shape.BoundBox
    print("%s: valid=%s, %.1f x %.1f x %.1f mm, z %.2f..%.2f" % (name, shape.isValid(), bb.XLength, bb.YLength,
                                                                bb.ZLength, bb.ZMin, bb.ZMax))
print("thickness: front %.2f mm, back %.2f mm" % (RIM - bottom(Y1), RIM - bottom(Y0)))
