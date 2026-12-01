# Makes the footprint and the 3D model of the speaker 3525BOX-4R3W-2P1.25 (XHXDZ, C49247004),
# glued face-down onto the back of the board so that it fires up through holes in the board.
#
#   "C:\Program Files\FreeCAD 1.1\bin\freecadcmd.exe" hardware/pcb/lib/make_speaker.py
#
# Writes skjar.pretty/Speaker_XHXDZ_3525BOX_SoundHoles.kicad_mod and
# 3dmodels/Speaker_XHXDZ_3525BOX.step. The footprint is drawn on the front like any other;
# flip it to the back when placing it.
#
# Sizes from the maker's outline drawing (LCSC product page): box 25 x 35 mm (+-0.2), 5.8 mm
# thick plus 0.5 mm of double-sided tape on the front, corners R5 (measured on the drawing).
# The front opening (cone) is about 21.7 x 30.4 mm, measured on the drawing. The wires leave
# the middle of one short side; the tape's pull tab sticks out of the middle of the other.
# Footprint +Y (down on the screen) is the wire side.

import math
import os
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
NAME = "Speaker_XHXDZ_3525BOX_SoundHoles"
MODEL = "Speaker_XHXDZ_3525BOX.step"

W, H, R = 25.0, 35.0, 5.0          # box outline
TAPE = 0.5                          # tape on the front
BODY = 5.8                          # box without the tape
OPEN_W, OPEN_H = 21.7, 30.4         # front opening (stadium)

HOLE_D = 1.5                        # sound holes (NPTH)
HOLE_PITCH = 2.5                    # hexagonal grid
HOLE_AREA_W, HOLE_AREA_H = 17.0, 24.5   # holes stay inside this stadium in the middle of the opening

VIA_KEEPOUT_MARGIN = 0.5           # no vias in the hole stadium grown by this much (a rule area on both sides)

SILK_OFF = 0.15                    # silk outline this far outside the box (tolerance +-0.2 -> visible)
CRT_OFF = 0.5                       # courtyard margin outside the box


def u():
    return str(uuid.uuid4())


# ---------------------------------------------------------------- footprint


def stroke(width):
    return "(stroke (width %s) (type solid))" % width


def line(x0, y0, x1, y1, layer, width):
    return ('\t(fp_line (start %.4f %.4f) (end %.4f %.4f) %s (layer "%s") (uuid "%s"))'
            % (x0, y0, x1, y1, stroke(width), layer, u()))


def arc(cx, cy, r, a0, a1, layer, width):
    p = lambda a: (cx + r * math.cos(math.radians(a)), cy + r * math.sin(math.radians(a)))
    s, m, e = p(a0), p((a0 + a1) / 2), p(a1)
    return ('\t(fp_arc (start %.4f %.4f) (mid %.4f %.4f) (end %.4f %.4f) %s (layer "%s") (uuid "%s"))'
            % (s + m + e + (stroke(width), layer, u())))


def rrect(w, h, r, layer, width):
    """Rounded rectangle centred on the origin, as lines and arcs (KiCad y points down)."""
    x, y = w / 2, h / 2
    out = [line(-x + r, -y, x - r, -y, layer, width), line(x, -y + r, x, y - r, layer, width),
           line(x - r, y, -x + r, y, layer, width), line(-x, y - r, -x, -y + r, layer, width)]
    out += [arc(x - r, -y + r, r, 270, 360, layer, width), arc(x - r, y - r, r, 0, 90, layer, width),
            arc(-x + r, y - r, r, 90, 180, layer, width), arc(-x + r, -y + r, r, 180, 270, layer, width)]
    return out


def in_stadium(x, y, w, h):
    """Inside a stadium of width w and height h (round ends at top and bottom)."""
    a = w / 2
    b = h / 2 - a
    dy = max(0.0, abs(y) - b)
    return x * x + dy * dy <= a * a + 1e-9


def holes():
    """Hexagonal grid of hole centres whose holes stay inside the HOLE_AREA stadium."""
    w, h = HOLE_AREA_W - HOLE_D, HOLE_AREA_H - HOLE_D
    dy = HOLE_PITCH * math.sqrt(3) / 2
    pts = []
    n = int(h / 2 / dy) + 1
    for j in range(-n, n + 1):
        y = j * dy
        off = HOLE_PITCH / 2 if j % 2 else 0.0
        k = int(w / 2 / HOLE_PITCH) + 2
        for i in range(-k, k + 1):
            x = i * HOLE_PITCH + off
            if in_stadium(x, y, w, h):
                pts.append((round(x, 4), round(y, 4)))
    return pts


def footprint(pts):
    prop = ('\t(property "%s" "%s" (at %s) (layer "%s")%s (uuid "%s") '
            '(effects (font (size 1 1) (thickness 0.15))))')
    descr = ("Speaker XHXDZ 3525BOX-4R3W-2P1.25 (LCSC C49247004), 25 x 35 x 6.3 mm, glued face-down "
             "onto the back of the board and firing up through %d holes of %.1f mm. Place it on the "
             "back (flip). The wires leave the middle of the short side at +Y and plug into J401. "
             "Made by lib/make_speaker.py" % (len(pts), HOLE_D))
    out = ['(footprint "%s"' % NAME, '\t(version 20260206)', '\t(generator "pcbnew")',
           '\t(generator_version "10.0")', '\t(layer "F.Cu")', '\t(descr "%s")' % descr,
           '\t(tags "speaker 3525 sound holes")',
           prop % ("Reference", "LS**", "0 %.2f 0" % (-H / 2 - 4.5), "F.SilkS", "", u()),
           prop % ("Value", "3525BOX-4R3W", "0 %.2f 0" % (H / 2 + 5.5), "F.Fab", "", u()),
           prop % ("Datasheet", "https://www.lcsc.com/product-detail/C49247004.html", "0 0 0", "F.Fab",
                   " (hide yes)", u()),
           prop % ("Description", "Speaker 4 ohm 3 W, 35 x 25 mm box", "0 0 0", "F.Fab", " (hide yes)", u()),
           '\t(attr board_only exclude_from_pos_files exclude_from_bom)',
           '\t(duplicate_pad_numbers_are_jumpers no)']
    # silk: the box outline, and an arrow where the wires leave
    out += rrect(W + 2 * SILK_OFF, H + 2 * SILK_OFF, R + SILK_OFF, "F.SilkS", 0.12)
    ys = H / 2 + SILK_OFF
    out += [line(-1.5, ys, 0, ys + 1.5, "F.SilkS", 0.12), line(0, ys + 1.5, 1.5, ys, "F.SilkS", 0.12)]
    # fab: the box, the front opening, the wires and the tape's pull tab
    out += rrect(W, H, R, "F.Fab", 0.1)
    a = OPEN_W / 2
    b = OPEN_H / 2 - a
    out += [line(-a, -b, -a, b, "F.Fab", 0.1), line(a, -b, a, b, "F.Fab", 0.1),
            arc(0, -b, a, 180, 360, "F.Fab", 0.1), arc(0, b, a, 0, 180, "F.Fab", 0.1)]
    out += [line(x, H / 2, x, H / 2 + 4, "F.Fab", 0.1) for x in (-0.6, 0.6)]
    out += [line(-1.5, -H / 2, -1.5, -H / 2 - 1.5, "F.Fab", 0.1),
            line(1.5, -H / 2, 1.5, -H / 2 - 1.5, "F.Fab", 0.1),
            arc(0, -H / 2 - 1.5, 1.5, 180, 360, "F.Fab", 0.1)]
    out.append('\t(fp_text user "${REFERENCE}" (at 0 0 0) (layer "F.Fab") (uuid "%s") '
               '(effects (font (size 1 1) (thickness 0.15))))' % u())
    # courtyard: the box plus margin, and the pull tab
    out += rrect(W + 2 * CRT_OFF, H + 2 * CRT_OFF, R + CRT_OFF, "F.CrtYd", 0.05)
    for x, y in pts:
        out.append('\t(pad "" np_thru_hole circle (at %.4f %.4f) (size %.2f %.2f) (drill %.2f) '
                   '(layers "*.Cu" "*.Mask") (uuid "%s"))' % (x, y, HOLE_D, HOLE_D, HOLE_D, u()))
    # rule area: no vias among the sound holes (tracks and the copper pour may still pass between them)
    a = HOLE_AREA_W / 2 + VIA_KEEPOUT_MARGIN
    b = HOLE_AREA_H / 2 - HOLE_AREA_W / 2
    ring = [(a * math.cos(math.radians(t)), -b + a * math.sin(math.radians(t))) for t in range(180, 361, 10)]
    ring += [(a * math.cos(math.radians(t)), b + a * math.sin(math.radians(t))) for t in range(0, 181, 10)]
    out.append('\t(zone (layers "F&B.Cu") (uuid "%s") (name "no vias among the sound holes") (hatch full 0.5) '
               '(connect_pads (clearance 0)) (min_thickness 0.25) '
               '(keepout (tracks allowed) (vias not_allowed) (pads allowed) (copperpour allowed) '
               '(footprints allowed)) (placement (enabled no) (sheetname "")) '
               '(fill (thermal_gap 0.5) (thermal_bridge_width 0.5) (island_removal_mode 0)) '
               '(polygon (pts %s)))' % (u(), " ".join("(xy %.4f %.4f)" % (x, y) for x, y in ring)))
    out.append('\t(embedded_fonts no)')
    out.append('\t(model "${KIPRJMOD}/lib/3dmodels/%s" (offset (xyz 0 0 0)) (scale (xyz 1 1 1)) '
               '(rotate (xyz 0 0 0)))' % MODEL)
    out.append(')')
    return "\n".join(out) + "\n"


# ---------------------------------------------------------------- 3D model
# Model frame: z = 0 on the board surface, +z away from the board; model +Y is footprint -Y,
# so the wires go out at model -Y.


def model(path):
    import FreeCAD as App
    import Part
    import Import

    V = App.Vector

    def rbox(w, h, r, z0, z1):
        f = Part.Face(Part.Wire(Part.makePlane(w, h, V(-w / 2, -h / 2, z0)).Wires[0]))
        s = f.extrude(V(0, 0, z1 - z0))
        if r > 0:
            s = s.makeFillet(r, [e for e in s.Edges
                                 if abs(e.Vertexes[0].X - e.Vertexes[1].X) < 1e-6
                                 and abs(e.Vertexes[0].Y - e.Vertexes[1].Y) < 1e-6])
        return s

    def stadium(w, h, z0, z1):
        a = w / 2
        b = h / 2 - a
        s = Part.makeBox(w, 2 * b, z1 - z0, V(-a, -b, z0))
        for y in (-b, b):
            s = s.fuse(Part.makeCylinder(a, z1 - z0, V(0, y, z0)))
        return s.removeSplitter()

    tape = rbox(W, H, R, 0.0, TAPE).cut(stadium(OPEN_W, OPEN_H, -1, TAPE + 1))
    tab = Part.makeBox(3.0, 1.5, 0.1, V(-1.5, H / 2 - 0.01, 0)).fuse(
        Part.makeCylinder(1.5, 0.1, V(0, H / 2 + 1.5, 0))).removeSplitter()
    tape = tape.fuse(tab).removeSplitter()
    box = rbox(W, H, R, TAPE, TAPE + BODY).cut(stadium(OPEN_W, OPEN_H, TAPE - 1, TAPE + 0.6))
    cone = stadium(OPEN_W - 0.02, OPEN_H - 0.02, TAPE + 0.6, TAPE + 0.9)
    cone = cone.cut(Part.makeCylinder(5.5, 1, V(0, 0, TAPE + 0.5)))
    cap = Part.makeCylinder(5.5, 0.6, V(0, 0, TAPE + 0.9))
    label = Part.makeCylinder(7.5, 0.05, V(0, 0, TAPE + BODY))
    wires = [Part.makeCylinder(0.5, 6.0, V(x, -H / 2 + 0.5, TAPE + BODY / 2), V(0, -1, 0)) for x in (-0.6, 0.6)]

    parts = [(box, (0.08, 0.08, 0.08)), (tape, (0.92, 0.92, 0.92)), (cone, (0.18, 0.18, 0.18)),
             (cap, (0.25, 0.25, 0.25)), (label, (0.95, 0.95, 0.95)),
             (wires[0], (0.1, 0.1, 0.1)), (wires[1], (0.85, 0.1, 0.1))]
    doc = App.newDocument("spk")
    objs = []
    for i, (s, _) in enumerate(parts):
        o = doc.addObject("Part::Feature", "p%d" % i)
        o.Shape = s
        objs.append(o)
    doc.recompute()
    Import.export(objs, path)
    add_colours(path, [c for _, c in parts])


def add_colours(path, colours):
    """Give the solids of a STEP file colours, in the order they were written."""
    text = open(path, encoding="utf-8").read()
    import re
    breps = re.findall(r"#(\d+) = MANIFOLD_SOLID_BREP", text)
    ctx = re.findall(r"#(\d+) = \( GEOMETRIC_REPRESENTATION_CONTEXT", text)[0]
    if len(breps) != len(colours):
        raise SystemExit("%d solids, %d colours" % (len(breps), len(colours)))
    n = max(int(x) for x in re.findall(r"^#(\d+)", text, re.M)) + 1
    lines, styled = [], []
    for brep, (r, g, b) in zip(breps, colours):
        ids = list(range(n, n + 8))
        n += 8
        styled.append("#%d" % ids[0])
        lines += ["#%d = STYLED_ITEM('color',(#%d),#%s);" % (ids[0], ids[1], brep),
                  "#%d = PRESENTATION_STYLE_ASSIGNMENT((#%d));" % (ids[1], ids[2]),
                  "#%d = SURFACE_STYLE_USAGE(.BOTH.,#%d);" % (ids[2], ids[3]),
                  "#%d = SURFACE_SIDE_STYLE('',(#%d));" % (ids[3], ids[4]),
                  "#%d = SURFACE_STYLE_FILL_AREA(#%d);" % (ids[4], ids[5]),
                  "#%d = FILL_AREA_STYLE('',(#%d));" % (ids[5], ids[6]),
                  "#%d = FILL_AREA_STYLE_COLOUR('',#%d);" % (ids[6], ids[7]),
                  "#%d = COLOUR_RGB('',%.3f,%.3f,%.3f);" % (ids[7], r, g, b)]
    lines.append("#%d = MECHANICAL_DESIGN_GEOMETRIC_PRESENTATION_REPRESENTATION('',(%s),#%s);"
                 % (n, ",".join(styled), ctx))
    text = text.replace("ENDSEC;\nEND-ISO-10303-21;", "\n".join(lines) + "\nENDSEC;\nEND-ISO-10303-21;")
    if "COLOUR_RGB" not in text:
        raise SystemExit("could not add the colours")
    open(path, "w", encoding="utf-8", newline="\n").write(text)


pts = holes()
fp_path = os.path.join(HERE, "skjar.pretty", NAME + ".kicad_mod")
open(fp_path, "w", encoding="utf-8", newline="\n").write(footprint(pts))
print("footprint: %s, %d holes" % (fp_path, len(pts)))
model(os.path.join(HERE, "3dmodels", MODEL))
print("model: %s" % MODEL)
