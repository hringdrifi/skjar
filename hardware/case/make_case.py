"""Generate the SKJÁR case (one piece) as STEP.

Run with FreeCAD's command-line Python (1.1):
    "C:/Program Files/FreeCAD 1.1/bin/freecadcmd.exe" make_case.py

Coordinates match the board STEP exported by KiCad (kicad-cli pcb export step):
X = KiCad x, Y = -KiCad y, Z = 0 at the bottom of the board. Positions below are written in KiCad
coordinates (mm, y down) so they can be read straight off the board; the script flips y.
The board lies flat in this frame; the typing angle (ANGLE) is in the wedge of the bottom, so to see the
case on a desk, rotate it -ANGLE degrees about X (front edge down).

One piece: the connectors on the back edge of the board stick out into the holes of the back wall, so the board
goes in tilted (back edge first) and is then laid down; the top of the key area is lowered (DECK_DROP) to leave room
for that. Modelled after the user's Fusion model skjar-case.step (2026-11-03).

Read from the board file (save the board first):
- the case outline (plan view): the lines, arcs, rectangles and circles on the user layer CASE_LAYER;
  without any, a rounded rectangle from the constants below;
- the board outline (Edge.Cuts), which sets the well for the board and the keys;
- the board screws: footprints whose reference is H<n> (mounting holes); without any, PCB_SCREWS;
- the positions of the display (DISP1) and of the parts the back ports and the floor holes are for (BACK_PORTS,
  FLOOR_HOLES).
"""
import math
import os
import re
import FreeCAD as App
import Part

HERE = os.path.dirname(os.path.abspath(__file__))
OUT_DIR = os.path.join(HERE, "generated")        # the STEP files the script makes (hand-made models stay in HERE)
BOARD_FILE = os.path.join(HERE, "..", "pcb", "skjar.kicad_pcb")
CASE_LAYER = "User.1"
SNAP = 0.01                     # join outline end points closer than this
V = App.Vector

# ---- Board and display (from hardware/pcb/skjar.kicad_pcb) -------------------------------------------
BOARD = (34.131, 15.725, 262.731, 161.925)      # Edge.Cuts, x0 y0 x1 y1 (replaced by the board file's)
BOARD_TOP = 1.2
DISPLAY_FRAME = (-120.325, -34.075, 120.325, 34.075)   # glass pocket (the User.Drawings frame), relative to the display
DISPLAY_RAISE = 0.04            # the display sits this much higher than before (2026-11-10: +0.035, then -0.2; 2026-11-29: +0.205, glass top 11.0 above the board top), before it leans back
GLASS_TOP = 12.16 + DISPLAY_RAISE   # top of the cover glass (DISP1 model, Z set by hand), with the display flat
GLASS_BOTTOM = 11.46 + DISPLAY_RAISE
GLASS_HALF_DEPTH = 34.0         # glass, front edge to the centre (both display models)
DISPLAY_CENTRE = (148.43125, 51.725)   # DISP1 (replaced by the board file's)
COVER = (-114.35, -33.05, 118.15, 33.05)       # back cover of the TOUCH-A, relative to the glass centre (DISP1 at 0 deg)
STUD_TIP = BOARD_TOP - 2.5 + DISPLAY_RAISE   # bottom of the display studs (model offset -2.5 from the board top)
STUDS = [(-106.8, -28.5), (-106.8, 28.5), (111.2, -28.5), (111.2, 28.5),     # relative to the glass centre (0 deg)
         (-36.8, -24.5), (-36.8, 24.5), (21.2, -24.5), (21.2, 24.5)]
LOWEST_PART = -1.9              # bottom of the key sockets (the parts at the front edge)

# ---- Case ------------------------------------------------------------------------------------------
ANGLE = 3.5                     # typing angle, degrees (3.0 from 2026-11-09 to 11-29)
DISPLAY_TILT = 0.0              # the display leans back this much more than the keys (front edge of the glass stays; 5.0 from 2026-11-09 to 11-29)
DECK_DROP = 4.0                 # the key area is this much lower than the glass
DECK_START = 1.25               # the step starts this far in front of the glass pocket (1.2 until 2026-11-29; 1.25 from the user's touched-up model)
RAMP_ANGLE = 15.0               # slope of the step, degrees
ROUNDS = False                  # rounds and fillets (top and bottom edges, the slope, the inside corners); off for now
                                # (2026-11-28: a plain case first)
RAMP_R = 9.0 if ROUNDS else 0.0   # radius of the rounds at both ends of the slope
GLASS_GAP = 0.175               # glass pocket around the glass, each side (0.22 until 2026-11-29)
BEZEL = 3.75                    # top bezel around the glass (back, left, right)
FRONT_BEZEL = 3.75              # from the key well to the front edge
CORNER_R = 6.0                  # outer corner radius (plan view)
EDGE_FILLET = 1.0 if ROUNDS else 0.0   # round-over of the top outer edge (made smaller if it does not fit)
BOTTOM_FILLET = 0.3 if ROUNDS else 0.0   # round-over of the bottom outer edge
GAP = 0.45                      # board to wall (the walls left, right and front are 7.0 mm)
FLOOR = 2.0                     # floor thickness, at least (1.6 until 2026-11-29)
FLOOR_GAP = 0.6                 # lowest part to the inside of the floor (at the front)
GLASS_LEDGE = 0.2               # the case steps in under the overhanging glass, this far below it
COVER_GAP = 0.5                 # around the back cover of the display
WELL_R = 2.3 if ROUNDS else 0.0     # inside corners of the board and key wells (plan view)
WELL_FRONT_R = 1.0              # front inside corners of those wells when WELL_R is 0 (2026-11-29)
GLASS_R = 2.25                  # corners of the glass pocket (2026-11-29; 2.0, and 0 without ROUNDS, before)
COVER_R = 1.0 if ROUNDS else 0.0    # corners of the space for the back cover of the display

# Display studs: bosses up from the floor along the (tilted) stud, screwed from below (M2.5). The display leans
# back, so the back studs end above the board: their bosses go up through the board holes to the stud tips
STUD_BOSS_D = 8.0               # under the board (6.0 until 2026-11-10: 0.5 mm wall round the screw head)
STUD_BOSS_THRU_D = 6.0          # through the board holes (back holes 7.0 wide since 2026-11-10; 4.6 before)
STUD_BOSS_STEP = -0.4           # the wide part of the boss stays this far under the board (z 0), at its highest edge
STUD_BOSS_NECK_D = 5.0          # front studs end under the board: a neck this wide carries the stud tip (fits the hole)
STUD_SCREW_D = 2.7
STUD_HEAD_D = 5.0
STUD_HEAD_RECESS = 2.0          # the screw head sits at least this far up from the bottom of the case
STUD_SCREW_L = 6                # one screw length for all eight (2026-11-30; 10 at the front and 14 at the back before)
STUD_THREAD = 3.5               # of it, this much goes into the stud (the stud's hole is 8.4 deep): the counterbore
                                # goes up to the stud tip less the rest (2.5 mm of boss under the head)

# Board: on hexagonal female-female spacers (M2, as in make_case_tub.py, 2026-11-28; heat-set inserts before):
#   screw from the top -> board -> spacer -> seat of the case <- screw from below (head in a counterbore)
# The seats are square to the board; where the floor is further away than the spacer is long a pedestal stands,
# where it is closer a shallow pocket is cut. All spacers the same length (3 mm: the floor at the front is 3.0 mm
# under the board)
SPACER_L = 3.0                  # length of the spacer
SPACER_AF = 4.0                 # across the flats
SPACER_HOLE = 1.6               # drawn hole of the spacer (M2 tap drill)
SEAT_D = 6.5                    # pedestal under a spacer
SEAT_POCKET_D = 5.4             # pocket for a spacer where the floor is closer than SPACER_L (corners 4.62)
SEAT_T = 1.0                    # case material between the spacer and the screw head
SCREW_D = 2.2                   # M2 clearance hole
CBORE_D = 4.2                   # counterbore for the head of the screw from below
HEAD_H = 0.6                    # height of that head (extra low head), to report how far it sticks out
SCREW_TOP = 2.5                 # length of the screw from the top (through the board)
SCREW_BOTTOM = 2.5              # length of the screw from below
# KiCad coordinates. Picked clear of tracks, vias, the keys and the display holes (other parts are to be moved
# out of the way); to be adjusted on the board
PCB_SCREWS_DEFAULT = [(71.88, 23.98), (119.5, 35.5), (166.5, 38.0),
              (44.88, 51.98),
              (71.88, 79.97), (147.88, 78.72), (246.5, 79.0),
              (124.63, 133.22), (219.88, 133.22),
              (56.38, 151.97), (147.88, 151.97), (241.13, 151.97)]

# Openings in the back wall: (part, x offset from the part, z centre, width, height, corner radius)
# (2026-11-29: sizes from the user's touched-up model case_20261129.step)
BACK_PORTS = [("J2", 0.0, -1.68, 9.54, 3.76, 1.5),           # USB-C (shell 8.94 x 3.26; was 10.0 x 4.4 at z -1.63)
              ("J1", 0.0, -1.68, 9.54, 3.76, 1.5),           # USB-C (shell 8.94 x 3.26; was 10.0 x 4.4 at z -1.63)
              ("J402", 0.0, -2.5, 5.6, 5.6, 2.8),            # audio, round (was 7.0)
              ("J201", 0.0, -1.4, 13.0, 2.0, 0.5)]           # microSD: card 0.75-1.75 below the board, its grip 0.3 more away from it (was 14.5 x 4.0 at z -2.0)
# Recesses in the outside of the back wall round an opening: (part, margin round the opening, depth from the outside)
PORT_RECESSES = [("J201", 2.0, 1.0)]                         # microSD: the locked card comes out past the recess (2026-11-29)
# Holes in the floor, under a part: (part, diameter)
FLOOR_HOLES = [("SW101", 3.0)]                                # BOOTSEL
# Slots for SKUF feet in the bottom (https://github.com/Zambumon/SKUF, 2026-11-30): "42x6x0.5mm, 6mm endcaps and a
# 0.1mm x 45 deg chamfer" (the foot is 41.8 x 5.8 x 2, 0.5 of it in the slot). Square to the bottom, running left to
# right. Centres in KiCad coordinates: near the four corners, symmetric about the display centre (x 148.43),
# between the screw holes (at least 2.5 mm from every hole, 4 mm from the outline)
SKUF_L, SKUF_W, SKUF_DEPTH, SKUF_CHAMFER = 42.0, 6.0, 0.5, 0.1
SKUF = [(54.0, 31.0), (242.86, 31.0), (54.0, 162.0), (242.86, 162.0)]
SKUF_HOLE_CLEAR = 2.5
SKUF_EDGE_CLEAR = 4.0
# Vent slots through the floor under the CM0 (2026-11-30): cool air comes in from under the case (the SKUF feet hold
# the bottom 1.5 mm off the desk), the warm air leaves through the open key well. Slots running left to right, with
# round ends, square to the board, inside the courtyard of VENT_PART; they leave out the ribs, the SKUF slots and the
# holes in the floor
VENT_PART = "U201"              # CM0
VENT_W = 2.0                    # width of a slot
VENT_PITCH = 4.0                # centre to centre
VENT_MARGIN = 2.0               # inside the courtyard by this much
VENT_CLEAR = 1.5                # from a rib, a SKUF slot or a hole in the floor
VENT_MIN_L = 6.0                # shorter pieces are left out

# Ribs on the inside of the floor (2026-11-29). Flat tops RIB_TOP under the board, so they grow towards the back and
# fade out where the floor comes closer than that (about y 153.7). They do not touch the board.
RIB_T = 1.2                     # thickness (0.6 x the floor)
RIB_TOP = -3.0                  # top of the ribs (the bottom of the board is 0)
RIBS_X = [76.43, 112.43, 148.43, 184.43, 220.43]   # ribs running front to back, at these KiCad x
RIBS_Y = [55.0, 79.78]                             # ribs running left to right, at these KiCad y
RIB_CLEAR = 0.5                 # ribs stay this far from the courtyards below and from the floor holes
# Parts under the board that come below about -2.5 (from the board's 3D models, 2026-11-29); the ribs leave out
# their courtyards (LS401, the speaker glued to the back of the board, 6.35 deep, since 2026-11-29)
RIB_PARTS = ["J1", "J2", "J401", "J402", "C4", "C412", "C413", "C206", "BT401", "J302", "LS401"]
# Display parts that come through the board (relative to the glass centre, display at 0 deg like COVER): what hangs
# through the notch at the back edge, and the standoffs of the 8.8inch DSI LCD (DISP2, 5.5 across)
RIB_DISPLAY_KEEPOUT = [(-44.17, 12.775, -23.37, 32.575)] + \
    [(x - 2.75, y - 2.75, x + 2.75, y + 2.75) for x, y in ((21.70, 20.495), (21.70, -28.505),
                                                           (-36.30, 20.495), (-36.30, -28.505))]



# ---- Board file ------------------------------------------------------------------------------------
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
    """Edges (z = 0, case coordinates) drawn on a layer. End points closer than SNAP are joined, since KiCad
    leaves tiny gaps between lines and arcs drawn by hand."""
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


def read_mounting_holes(text):
    holes = []
    for it in top_level_items(text, "footprint"):
        if re.search(r'\(property "Reference" "H\d+"', it):
            holes.append(xy(it, "at"))
    return holes


def footprint_at(text, ref, angle=False):
    for it in top_level_items(text, "footprint"):
        if re.search(r'\(property "Reference" "%s"' % re.escape(ref), it):
            if angle:
                m = re.search(r"\(at -?[\d.]+ -?[\d.]+ (-?[\d.]+)\)", it)
                return float(m.group(1)) if m else 0.0
            return xy(it, "at")
    raise SystemExit("no footprint %s on the board" % ref)


def courtyard(text, ref):
    """Bounding box (KiCad x0, y0, x1, y1) of a footprint's courtyard on the board."""
    for it in top_level_items(text, "footprint"):
        if re.search(r'\(property "Reference" "%s"' % re.escape(ref), it):
            m = re.search(r"\(at (-?[\d.]+) (-?[\d.]+)(?: (-?[\d.]+))?\)", it)
            x, y, a = float(m.group(1)), float(m.group(2)), math.radians(-float(m.group(3) or 0))
            pts = []
            for g in re.finditer(r'\((?:fp_line|fp_rect|fp_poly|fp_circle|fp_arc)(.*?)\(layer "[FB]\.CrtYd"\)', it, re.S):
                for px, py in re.findall(r"\((?:start|end|mid|xy|center) (-?[\d.]+) (-?[\d.]+)\)", g.group(1)):
                    px, py = float(px), float(py)
                    pts.append((x + px * math.cos(a) - py * math.sin(a), y + px * math.sin(a) + py * math.cos(a)))
            if not pts:
                raise SystemExit("%s has no courtyard" % ref)
            return (min(p[0] for p in pts), min(p[1] for p in pts), max(p[0] for p in pts), max(p[1] for p in pts))
    raise SystemExit("no footprint %s on the board" % ref)


def turned(p, deg):
    """A point relative to the display turned like the footprint (KiCad angle, y down)."""
    a = math.radians(deg)
    return (p[0] * math.cos(a) + p[1] * math.sin(a), -p[0] * math.sin(a) + p[1] * math.cos(a))


def turned_rect(r, deg):
    pts = [turned(p, deg) for p in ((r[0], r[1]), (r[2], r[3]))]
    return (min(p[0] for p in pts), min(p[1] for p in pts), max(p[0] for p in pts), max(p[1] for p in pts))


with open(BOARD_FILE, encoding="utf-8") as fh:
    board_text = fh.read()
OUTLINE_EDGES = read_outline(board_text)
PCB_SCREWS = read_mounting_holes(board_text) or PCB_SCREWS_DEFAULT
_edge = read_outline(board_text, "Edge.Cuts")
if _edge:
    _bb = Part.Compound(_edge).BoundBox
    BOARD = (_bb.XMin, -_bb.YMax, _bb.XMax, -_bb.YMin)
DISPLAY_CENTRE = footprint_at(board_text, "DISP1")
DISPLAY_ANGLE = footprint_at(board_text, "DISP1", angle=True)   # the display can be turned (180: connector on the right)
STUDS = [turned(p, DISPLAY_ANGLE) for p in STUDS]
COVER = turned_rect(COVER, DISPLAY_ANGLE)
DISPLAY_FRAME = turned_rect(DISPLAY_FRAME, DISPLAY_ANGLE)
DISPLAY_FRAME = (DISPLAY_CENTRE[0] + DISPLAY_FRAME[0] - GLASS_GAP, DISPLAY_CENTRE[1] + DISPLAY_FRAME[1] - GLASS_GAP,
                 DISPLAY_CENTRE[0] + DISPLAY_FRAME[2] + GLASS_GAP, DISPLAY_CENTRE[1] + DISPLAY_FRAME[3] + GLASS_GAP)
PARTS = {ref: footprint_at(board_text, ref) for ref in [p[0] for p in BACK_PORTS + FLOOR_HOLES]}
print("board: %.2f..%.2f x %.2f..%.2f; display at %.3f, %.3f, %g deg" % (BOARD[0], BOARD[2], BOARD[1], BOARD[3],
                                                                   DISPLAY_CENTRE[0], DISPLAY_CENTRE[1], DISPLAY_ANGLE))
print("outline: %s; board screws: %d (%s)" % ("%d edges on %s" % (len(OUTLINE_EDGES), CASE_LAYER) if OUTLINE_EDGES
                                              else "default rounded rectangle", len(PCB_SCREWS),
                                              "H<n> footprints" if PCB_SCREWS is not PCB_SCREWS_DEFAULT else "default"))

# ---- Derived ---------------------------------------------------------------------------------------
if OUTLINE_EDGES:
    _bb = Part.Compound(OUTLINE_EDGES).BoundBox
    X0, X1, Y0, Y1 = _bb.XMin, _bb.XMax, -_bb.YMax, -_bb.YMin
else:
    X0 = DISPLAY_FRAME[0] - BEZEL
    X1 = DISPLAY_FRAME[2] + BEZEL
    Y0 = DISPLAY_FRAME[1] - BEZEL
    Y1 = BOARD[3] + GAP + FRONT_BEZEL
TAN = math.tan(math.radians(ANGLE))
# Inside of the floor clears the lowest part at the front edge of the board and drops by the angle towards the back
FLOOR_IN_AT_BOARD_FRONT = LOWEST_PART - FLOOR_GAP


def floor_in(y):
    return FLOOR_IN_AT_BOARD_FRONT - (BOARD[3] - y) * TAN


def bottom(y):
    return floor_in(y) - FLOOR


TOP = GLASS_TOP
DEEP = bottom(Y0) - 5.0          # below everything
# The display leans back about the front edge of its glass (top)
PIVOT_Y = DISPLAY_CENTRE[1] + GLASS_HALF_DEPTH   # front edge of the glass
TILT_TAN = math.tan(math.radians(DISPLAY_TILT))
TOP_MAX = TOP + (PIVOT_Y - Y0 + 5) * TILT_TAN + 2   # above the top everywhere


def tilt_point(x, y, z):
    """A point of the flat display (KiCad x, y, z) where it is once the display leans back."""
    a = math.radians(DISPLAY_TILT)
    u, w = PIVOT_Y - y, z - TOP            # u: towards the back
    return (x, PIVOT_Y - (u * math.cos(a) - w * math.sin(a)), TOP + u * math.sin(a) + w * math.cos(a))


def tilted(shape):
    s = shape.copy()
    s.rotate(V(0, -PIVOT_Y, TOP), V(1, 0, 0), DISPLAY_TILT)
    return s


def rrect(x0, y0, x1, y1, r, z0, z1, front_r=0.0):
    """Rounded rectangle prism from KiCad coordinates. With r 0, front_r rounds only the two front corners
    (largest KiCad y)."""
    w, h = x1 - x0, y1 - y0
    r = min(r, w / 2 - 0.01, h / 2 - 0.01)
    box = Part.makeBox(w, h, z1 - z0, V(x0, -y1, z0))
    edges = [e for e in box.Edges if abs(e.Vertexes[0].Point.z - e.Vertexes[1].Point.z) > 1e-6]
    if r <= 0 and front_r > 0:
        r, edges = min(front_r, w / 2 - 0.01, h / 2 - 0.01), [e for e in edges if abs(e.Vertexes[0].Point.y + y1) < 1e-6]
    if r <= 0:
        return box
    return box.makeFillet(r, edges)


def cyl(x, y, d, z0, z1):
    return Part.makeCylinder(d / 2, z1 - z0, V(x, -y, z0))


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


cx, cy = DISPLAY_CENTRE
if OUTLINE_EDGES:
    _wire = Part.Wire(Part.__sortEdges__(OUTLINE_EDGES))
    if not _wire.isClosed():
        print("the outline on %s is not closed" % CASE_LAYER)      # freecadcmd does not print the exit message
        raise SystemExit(1)
    outer = Part.Face(_wire).extrude(V(0, 0, TOP_MAX - DEEP))
    outer.translate(V(0, 0, DEEP))
else:
    outer = rrect(X0, Y0, X1, Y1, CORNER_R, DEEP, TOP_MAX)
board_well = (BOARD[0] - GAP, BOARD[1] - GAP, BOARD[2] + GAP, BOARD[3] + GAP)
cover_well = [cx + COVER[0] - COVER_GAP, cy + COVER[1] - COVER_GAP, cx + COVER[2] + COVER_GAP, cy + COVER[3] + COVER_GAP]
# where the cover well pokes past the board well by a hair, leave the wall straight instead of a thin notch
for i, sign in ((0, -1), (1, -1), (2, 1), (3, 1)):
    if 0 < sign * (cover_well[i] - board_well[i]) < 0.2:
        cover_well[i] = board_well[i]



def deck():
    """Solid under the top surface: in the plane of the (leaning) glass over the display, then a rounded slope down
    to the key area (DECK_DROP lower), seen from the side (KiCad y, z) and extruded across the case."""
    a, r, d = math.radians(RAMP_ANGLE), RAMP_R, DECK_DROP
    y1 = DISPLAY_FRAME[3] + DECK_START
    run = (d - 2 * r * (1 - math.cos(a))) / math.sin(a)          # straight part of the slope
    y2, z2 = y1 + r * math.sin(a), TOP - r * (1 - math.cos(a))
    y3, z3 = y2 + run * math.cos(a), z2 - run * math.sin(a)
    y4 = y3 + r * math.sin(a)
    m1 = (y1 + r * math.sin(a / 2), TOP - r * (1 - math.cos(a / 2)))
    m2 = (y4 - r * math.sin(a / 2), TOP - d + r * (1 - math.cos(a / 2)))
    ya, yb, zb = Y0 - 20, Y1 + 20, DEEP - 1

    def q(y, z):
        return V(-10, -y, z)
    za = TOP + (PIVOT_Y - ya) * TILT_TAN
    edges = [Part.LineSegment(q(ya, za), q(PIVOT_Y, TOP)).toShape(),
             Part.LineSegment(q(PIVOT_Y, TOP), q(y1, TOP)).toShape(),
             Part.Arc(q(y1, TOP), q(*m1), q(y2, z2)).toShape() if r > 0 else None,
             Part.LineSegment(q(y2, z2), q(y3, z3)).toShape(),
             Part.Arc(q(y3, z3), q(*m2), q(y4, TOP - d)).toShape() if r > 0 else None,
             Part.LineSegment(q(y4, TOP - d), q(yb, TOP - d)).toShape(),
             Part.LineSegment(q(yb, TOP - d), q(yb, zb)).toShape(),
             Part.LineSegment(q(yb, zb), q(ya, zb)).toShape(),
             Part.LineSegment(q(ya, zb), q(ya, za)).toShape()]
    return Part.Face(Part.Wire([e for e in edges if e is not None])).extrude(V(330, 0, 0))


def on_rim(e, rim, top=True):
    """An edge along the outside of the top surface (top) or of the bottom: on the outline, not vertical."""
    p = e.valueAt((e.FirstParameter + e.LastParameter) / 2)
    ends = [v.Point for v in e.Vertexes]
    vertical = len(ends) == 2 and abs(ends[0].x - ends[1].x) < 1e-6 and abs(ends[0].y - ends[1].y) < 1e-6
    level = p.z > TOP - DECK_DROP - 0.5 if top else p.z < bottom(Y1) + 0.5
    return not vertical and level and rim.distToShape(Part.Vertex(V(p.x, p.y, 0)))[0] < 1e-4


def round_over(shape, edges, radius, name):
    """Fillet, made smaller if it does not fit; the sharp edge is kept rather than fail."""
    for r in (radius, radius * 0.8, radius * 0.6, radius * 0.4):
        try:
            filleted = shape.makeFillet(r, edges)
        except Exception:
            continue
        if filleted.isValid():
            if r != radius:
                print("%s fillet reduced to %.2f mm" % (name, r))
            return filleted
    print("%s fillet skipped" % name)
    return shape


# ---- One-piece case --------------------------------------------------------------------------------
case = outer.common(wedge(bottom, TOP_MAX)).common(deck())
ledge = GLASS_BOTTOM - GLASS_LEDGE
cut = rrect(*board_well, WELL_R, DEEP, ledge, WELL_FRONT_R).common(wedge(floor_in, ledge))   # board, plate and keys, above the floor
# the display's back cover hangs past the board edge; leaning back, it lifts off the board towards the back
cover_space = rrect(*cover_well, COVER_R, BOARD_TOP - 0.2, ledge)
cut = cut.fuse(cover_space).fuse(tilted(cover_space))
cut = cut.fuse(tilted(rrect(*DISPLAY_FRAME, GLASS_R, ledge, TOP_MAX + 10)))   # glass pocket
cut = cut.fuse(rrect(board_well[0], DISPLAY_FRAME[3] - 1.0, board_well[2], board_well[3], WELL_R, ledge, TOP + 1, WELL_FRONT_R))   # key well
case = case.cut(cut)
solid_outline = outer.common(wedge(bottom, TOP_MAX))

# ribs on the floor (the screw holes, counterbores and floor holes below cut through them)
ribs = [Part.makeBox(board_well[2] - board_well[0], RIB_T, RIB_TOP - DEEP, V(board_well[0], -y - RIB_T / 2, DEEP))
        for y in RIBS_Y]
ribs += [Part.makeBox(RIB_T, board_well[3] - board_well[1], RIB_TOP - DEEP, V(x - RIB_T / 2, -board_well[3], DEEP))
         for x in RIBS_X]
rib_keepout = [courtyard(board_text, ref) for ref in RIB_PARTS]
rib_keepout += [(cx + r[0], cy + r[1], cx + r[2], cy + r[3])
                for r in (turned_rect(k, DISPLAY_ANGLE) for k in RIB_DISPLAY_KEEPOUT)]
rib_keepout += [(PARTS[ref][0] - d / 2, PARTS[ref][1] - d / 2, PARTS[ref][0] + d / 2, PARTS[ref][1] + d / 2)
                for ref, d in FLOOR_HOLES]
rib_cut = [rrect(k[0] - RIB_CLEAR, k[1] - RIB_CLEAR, k[2] + RIB_CLEAR, k[3] + RIB_CLEAR, 0, DEEP - 1, 1.0)
           for k in rib_keepout]
ribs = ribs[0].multiFuse(ribs[1:]).cut(rib_cut[0].multiFuse(rib_cut[1:])).common(solid_outline)
ribs = Part.makeCompound([s for s in ribs.Solids if max(s.BoundBox.XLength, s.BoundBox.YLength) >= 3.0])  # no slivers
case = case.fuse(ribs).removeSplitter()
print("floor ribs %.1f thick, tops at z %.1f: %d across (y %s), %d front to back (x %s); %.1f high at y 22.8, "
      "%.1f at y 79.8, %.1f at y 133.4" % (RIB_T, RIB_TOP, len(RIBS_Y), ", ".join("%g" % y for y in RIBS_Y), len(RIBS_X),
                                         ", ".join("%g" % x for x in RIBS_X), RIB_TOP - floor_in(22.8),
                                         RIB_TOP - floor_in(79.8), RIB_TOP - floor_in(133.4)))
STUD_AXIS = V(0, -math.sin(math.radians(DISPLAY_TILT)), math.cos(math.radians(DISPLAY_TILT)))   # up the stud


def stud_tip(sx, sy):
    x, y, z = tilt_point(cx + sx, cy + sy, STUD_TIP)
    return V(x, -y, z)


def along(tip, z):
    """The point on the stud axis through tip at height z."""
    return tip + STUD_AXIS * ((z - tip.z) / STUD_AXIS.z)


def stud_cyl(tip, d, z0, z1):
    """Cylinder on the stud axis from height z0 up to height z1."""
    base = along(tip, z0)
    return Part.makeCylinder(d / 2, (z1 - z0) / STUD_AXIS.z, base, STUD_AXIS)


for sx, sy in STUDS:
    tip = stud_tip(sx, sy)
    # the end faces are square to the leaning stud, so their back edge is higher than the centre
    step = min(tip.z, STUD_BOSS_STEP - STUD_BOSS_D / 2 * math.sin(math.radians(DISPLAY_TILT)))
    boss = stud_cyl(tip, STUD_BOSS_D, DEEP, step)
    if tip.z > step:
        upper = STUD_BOSS_THRU_D if tip.z > 0 else STUD_BOSS_NECK_D   # through the board, or a neck under it
        boss = boss.fuse(stud_cyl(tip, upper, step - 0.5, tip.z))
    case = case.fuse(boss.common(solid_outline))
SEAT_TOP = -SPACER_L             # where the spacers stand
HEAD_SEAT = SEAT_TOP - SEAT_T    # where the heads of the screws from below sit
for x, y in PCB_SCREWS:
    case = case.fuse(cyl(x, y, SEAT_D, DEEP, SEAT_TOP).common(solid_outline))
print("display studs (leaning %g deg): tip height; boss centre at the board (z 0.6) vs the hole" % DISPLAY_TILT)
for sx, sy in STUDS:
    tip = stud_tip(sx, sy)
    case = case.cut(stud_cyl(tip, STUD_SCREW_D, DEEP, tip.z + 1))
    z = bottom(-tip.y)
    for _ in range(5):                      # where the stud axis meets the bottom of the case
        z = bottom(-along(tip, z).y)
    seat = along(tip, tip.z - (STUD_SCREW_L - STUD_THREAD) * STUD_AXIS.z).z   # head of the screw
    assert seat >= z + STUD_HEAD_RECESS, "stud %.2f %.2f: the screw head would stick out" % (cx + sx, cy + sy)
    case = case.cut(stud_cyl(tip, STUD_HEAD_D, DEEP, seat))
    reach = (tip.z - seat) / STUD_AXIS.z    # screw head to the stud tip, along the screw
    screw = STUD_SCREW_L
    mid = along(tip, BOARD_TOP / 2)
    print("  stud %7.2f %6.2f: tip z %5.2f, at the board %7.2f %6.2f (moved %.2f towards the back); head at z %.2f,"
          " M2.5 x %d (%.1f mm into the stud)"
          % (cx + sx, cy + sy, tip.z, mid.x, -mid.y, (cy + sy) + mid.y, seat, screw, screw - reach))
for x, y in PCB_SCREWS:
    case = case.cut(cyl(x, y, SEAT_POCKET_D, SEAT_TOP, 0.0))      # only cuts where the floor is above the seat
    case = case.cut(cyl(x, y, SCREW_D, DEEP, 1.0))
    case = case.cut(cyl(x, y, CBORE_D, DEEP, HEAD_SEAT))
for ref, dx, z, w, h, r in BACK_PORTS:
    case = case.cut(slot_y(PARTS[ref][0] + dx, z, w, h, r, Y0 - 1, board_well[1] + 1))
for ref, m, depth in PORT_RECESSES:
    dx, z, w, h, r = [p[1:] for p in BACK_PORTS if p[0] == ref][0]
    case = case.cut(slot_y(PARTS[ref][0] + dx, z, w + 2 * m, h + 2 * m, r + m, Y0 - 1, Y0 + depth))
for ref, d in FLOOR_HOLES:
    case = case.cut(cyl(PARTS[ref][0], PARTS[ref][1], d, DEEP, 0.0))
case = case.removeSplitter()
rim = _wire if OUTLINE_EDGES else Part.Wire(rrect(X0, Y0, X1, Y1, CORNER_R, 0, 1).Faces[0].OuterWire.Edges)
if EDGE_FILLET > 0:
    case = round_over(case, [e for e in case.Edges if on_rim(e, rim)], EDGE_FILLET, "top edge")
if BOTTOM_FILLET > 0:
    case = round_over(case, [e for e in case.Edges if on_rim(e, rim, top=False)], BOTTOM_FILLET, "bottom edge")


def stadium(length, width, z):
    """Wire of a slot with round ends, centred on the origin, long along X, at height z."""
    r, h = width / 2, length / 2 - width / 2
    a = Part.LineSegment(V(-h, -r, z), V(h, -r, z)).toShape()
    b = Part.Arc(V(h, -r, z), V(h + r, 0, z), V(h, r, z)).toShape()
    c = Part.LineSegment(V(h, r, z), V(-h, r, z)).toShape()
    d = Part.Arc(V(-h, r, z), V(-h - r, 0, z), V(-h, -r, z)).toShape()
    return Part.Wire([a, b, c, d])


def skuf_slot(x, y):
    """SKUF slot at KiCad (x, y), cut up into the bottom, square to it; a little extra below the bottom."""
    c = SKUF_CHAMFER
    lip = Part.makeLoft([stadium(SKUF_L + 2 * (c + 0.5), SKUF_W + 2 * (c + 0.5), -0.5),
                         stadium(SKUF_L, SKUF_W, c)], True)        # 45 deg chamfer, from 0.5 below the bottom
    slot = lip.fuse(Part.Face(stadium(SKUF_L, SKUF_W, 0)).extrude(V(0, 0, SKUF_DEPTH)))
    slot.rotate(V(0, 0, 0), V(1, 0, 0), -ANGLE)                   # the bottom rises towards the front (-Y)
    slot.translate(V(x, -y, bottom(y)))
    return slot


def slot_clearance(x, y, px, py):
    """Distance from a point to the edge of the SKUF slot at (x, y) (plan view, negative inside)."""
    h = SKUF_L / 2 - SKUF_W / 2
    return math.hypot(px - min(max(px, x - h), x + h), py - y) - SKUF_W / 2


holes = [(cx + sx, cy + sy, STUD_HEAD_D, "display stud") for sx, sy in STUDS] + \
        [(x, y, CBORE_D, "board screw") for x, y in PCB_SCREWS] + \
        [(PARTS[ref][0], PARTS[ref][1], d, ref) for ref, d in FLOOR_HOLES]
print("SKUF slots %g x %g x %g (chamfer %g): centre, nearest hole, to the outline" % (SKUF_L, SKUF_W, SKUF_DEPTH,
                                                                                      SKUF_CHAMFER))
for x, y in SKUF:
    near = min((slot_clearance(x, y, hx, hy) - d / 2, name, hx, hy) for hx, hy, d, name in holes)
    edge = rim.distToShape(Part.Face(stadium(SKUF_L, SKUF_W, rim.BoundBox.ZMin)).translated(V(x, -y, 0)))[0]
    print("  %7.2f %6.2f: %.2f mm from the %s at %.2f %.2f, %.2f mm from the outline" % (x, y, near[0], near[1],
                                                                                       near[2], near[3], edge))
    if near[0] < SKUF_HOLE_CLEAR or edge < SKUF_EDGE_CLEAR:
        raise SystemExit("SKUF slot at %.2f %.2f is too close to a hole or the outline" % (x, y))
    case = case.cut(skuf_slot(x, y))
case = case.removeSplitter()

# Vent slots under the CM0: each row of slots runs left to right and is broken where a rib, a SKUF slot or a hole
# comes within VENT_CLEAR
vx0, vy0, vx1, vy1 = courtyard(board_text, VENT_PART)
vx0, vy0, vx1, vy1 = vx0 + VENT_MARGIN, vy0 + VENT_MARGIN, vx1 - VENT_MARGIN, vy1 - VENT_MARGIN
blocks = [(x - RIB_T / 2, -1e9, x + RIB_T / 2, 1e9) for x in RIBS_X] + \
         [(-1e9, y - RIB_T / 2, 1e9, y + RIB_T / 2) for y in RIBS_Y] + \
         [(x - SKUF_L / 2, y - SKUF_W / 2, x + SKUF_L / 2, y + SKUF_W / 2) for x, y in SKUF] + \
         [(hx - d / 2, hy - d / 2, hx + d / 2, hy + d / 2) for hx, hy, d, name in holes]
vents = []
n_rows = int((vy1 - vy0 - VENT_W) // VENT_PITCH) + 1
first = (vy0 + vy1) / 2 - (n_rows - 1) * VENT_PITCH / 2        # rows centred in the area
for i in range(n_rows):
    y = first + i * VENT_PITCH
    a, b = y - VENT_W / 2 - VENT_CLEAR, y + VENT_W / 2 + VENT_CLEAR
    pieces = [(vx0, vx1)]
    for k in blocks:
        if k[1] < b and k[3] > a:                               # this block crosses the row: take it out
            pieces = [p for lo, hi in pieces for p in ((lo, min(hi, k[0] - VENT_CLEAR)), (max(lo, k[2] + VENT_CLEAR), hi))
                      if p[1] > p[0]]
    vents += [(lo, hi, y) for lo, hi in pieces if hi - lo >= VENT_MIN_L]
for lo, hi, y in vents:
    top = floor_in(y + VENT_W / 2) + 0.5                        # just above the inside of the floor (air above)
    slot = Part.Face(stadium(hi - lo, VENT_W, DEEP)).extrude(V(0, 0, top - DEEP))
    case = case.cut(slot.translated(V((lo + hi) / 2, -y, 0)))
case = case.removeSplitter()
print("vent slots under %s (%g wide, %g apart): %d, %.0f mm long in all, %.0f mm2 open"
      % (VENT_PART, VENT_W, VENT_PITCH, len(vents), sum(hi - lo for lo, hi, y in vents),
         sum((hi - lo - VENT_W) * VENT_W + math.pi * VENT_W ** 2 / 4 for lo, hi, y in vents)))
for lo, hi, y in vents:
    print("  y %6.2f: x %.2f..%.2f" % (y, lo, hi))

def hexagon(x, y, af, z0, z1):
    """Hexagonal prism, two flats facing the front and the back."""
    r = af / math.sqrt(3)
    pts = [V(x + r * math.cos(math.radians(60 * k)), -y + r * math.sin(math.radians(60 * k)), z0) for k in range(6)]
    return Part.Face(Part.makePolygon(pts + [pts[0]])).extrude(V(0, 0, z1 - z0))


spacers = Part.Compound([hexagon(x, y, SPACER_AF, SEAT_TOP, 0.0).cut(cyl(x, y, SPACER_HOLE, SEAT_TOP - 1, 1.0))
                         for x, y in PCB_SCREWS])
print("board spacers M2 x %g (across flats %g): seat at z %.2f, screw heads at z %.2f" % (SPACER_L, SPACER_AF,
                                                                                      SEAT_TOP, HEAD_SEAT))
print("  screw from the top M2 x %g: %.1f mm in the spacer; from below M2 x %g: %.1f mm; %.1f mm between their ends"
      % (SCREW_TOP, SCREW_TOP - BOARD_TOP, SCREW_BOTTOM, SCREW_BOTTOM - SEAT_T,
         SPACER_L - (SCREW_TOP - BOARD_TOP) - (SCREW_BOTTOM - SEAT_T)))
if SPACER_L - (SCREW_TOP - BOARD_TOP) - (SCREW_BOTTOM - SEAT_T) < 0:
    print("  the two screws meet inside the spacer: use shorter screws or a longer spacer")
print("  x       y    floor   seat: pedestal(+) / pocket(-)   counterbore   head sticks out")
for x, y in PCB_SCREWS:
    half = SEAT_POCKET_D / 2 * TAN                     # the floor slopes across the seat
    gap = -floor_in(y)                                 # board to floor at the centre
    rise = gap - SPACER_L                              # pedestal height (centre); negative: pocket depth
    left = FLOOR + min(rise - half, 0.0) - SEAT_T      # floor left under the head seat at the front of a pocket
    depth = HEAD_SEAT - bottom(y)                      # counterbore depth at the centre
    if depth < 0:
        note = "floor too thin here: the seat is below the bottom of the case"
    elif HEAD_H - (depth - CBORE_D / 2 * TAN) > 0:
        note = "%.2f" % (HEAD_H - (depth - CBORE_D / 2 * TAN))
    else:
        note = "no"
    if rise - half < 0 and left < 0:
        note += "; pocket eats into the head seat"
    print("  %6.2f %6.2f  %5.2f   %+6.2f                          %5.2f         %s"
          % (x, y, gap, rise, max(depth, 0.0), note))

for shape, name in ((case, "skjar-case-onepiece.step"), (spacers, "skjar-case-spacers.step")):
    os.makedirs(OUT_DIR, exist_ok=True)
    path = os.path.join(OUT_DIR, name)
    shape.exportStep(path)
    bb = shape.BoundBox
    print("%s: valid=%s, %.1f x %.1f x %.1f mm, z %.2f..%.2f" % (name, shape.isValid(), bb.XLength, bb.YLength,
                                                                bb.ZLength, bb.ZMin, bb.ZMax))
print("thickness: front %.2f mm, back %.2f mm" % (TOP - bottom(Y1), TOP + (PIVOT_Y - Y0) * TILT_TAN - bottom(Y0)))
