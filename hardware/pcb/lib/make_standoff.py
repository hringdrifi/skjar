# Makes the footprint and the 3D model of the SMT standoff that holds the board in the case:
# Sinhoo SMTWE2520CTJ (LCSC C36498731), M2.5, soldered to the back of the board at H1-H8. The
# board is screwed down from the bottom of the case into it (M2.5 x 5, hardware/case/make_case.py).
#
#   "C:\Program Files\FreeCAD 1.1\bin\freecadcmd.exe" hardware/pcb/lib/make_standoff.py
#
# Writes skjar.pretty/Standoff_SMT_M2.5_L2_CaseScrew.kicad_mod and
# 3dmodels/Standoff_SMT_M2.5_L2_Sinhoo_SMTWE2520CTJ.step. Define the footprint on F.Cu and
# place it on B.Cu so the placement file reports the solder side.
#
# Sizes from the Sinhoo drawing (SMTWE2520CTJ, M2.5*5*2+1.4, 2018-06-08): body 5.00 across and
# 2.00 high, pilot 3.50 across and 1.40 long, thread M2.5 x 0.45, brass C3604, tin plated. The
# drawing has no land pattern or torque; SMTWE is the size of Wurth WA-SMSI (9774020151R: 5.1
# across, same pilot), so the hole and the pad are Wurth's recommendation (3.7 / 6.0).

import math
import os
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
NAME = "Standoff_SMT_M2.5_L2_CaseScrew"
MODEL = "Standoff_SMT_M2.5_L2_Sinhoo_SMTWE2520CTJ.step"

BODY_D, BODY_L = 5.0, 2.0           # under the board
PILOT_D, PILOT_L = 3.5, 1.4         # up through the board
THREAD_MINOR = 2.05                 # M2.5 x 0.45, drawn as a plain hole
HOLE = 3.7                          # NPTH in the board (Wurth)
PAD = 6.0                           # copper ring on F.Cu round the hole (Wurth)
PASTE_R = (1.9, 2.95)               # paste: a ring cut in four (Wurth's stencil 3.8 / 5.9, 0.65 webs)
PASTE_WEB = 0.65
BOARD = 1.2                         # board thickness, for the model offset
EXPORT_DROP = 0.085                 # KiCad (stackup 1.22: core 1.13, copper and mask on each side) puts the
                                    # models on the back this much below the bottom of the board body that its STEP
                                    # export draws (z 0..1.13); offset by it so the body ends at z -2.0, on the seat of
                                    # the case (measured 2026-12-15: -2.085 without it)
CRT_OFF = 0.25


def u():
    return str(uuid.uuid4())


def circle(r, layer, width):
    return ('\t(fp_circle (center 0 0) (end %.4f 0) (stroke (width %s) (type solid)) (fill no) '
            '(layer "%s") (uuid "%s"))' % (r, width, layer, u()))


def footprint():
    prop = ('\t(property "%s" "%s" (at %s) (layer "%s") (hide yes) (uuid "%s") '
            '(effects (font (size 1 1) (thickness 0.15))))')
    descr = ("SMT standoff M2.5, %.2f across, %.0f mm high (Sinhoo SMTWE2520CTJ, LCSC C36498731), "
             "soldered to the back of the board; the board is screwed down from the bottom of the case "
             "into it (M2.5 x 5). Its pilot (%.1f across, %.1f long) goes up through a %.1f hole and stands "
             "%.1f mm above the top of a %.1f mm board. Same size as Wurth WA-SMSI 9774020151R; hole and pad "
             "from Wurth (max. torque 0.35 N m for Wurth, not given by Sinhoo). Place it on B.Cu. "
             "The case script hardware/case/make_case.py puts "
             "a pedestal under every footprint whose reference is H<n>. Made by lib/make_standoff.py"
             % (BODY_D, BODY_L, PILOT_D, PILOT_L, HOLE, PILOT_L - BOARD, BOARD))
    out = ['(footprint "%s"' % NAME, '\t(version 20260206)', '\t(generator "pcbnew")',
           '\t(generator_version "10.0")', '\t(layer "F.Cu")', '\t(descr "%s")' % descr,
           '\t(tags "standoff SMT M2.5 mounting case")',
           prop % ("Reference", "REF**", "0 -3.6 0", "F.Fab", u()),
           prop % ("Value", "SMTWE2520CTJ", "0 3.6 0", "F.Fab", u()),
           prop % ("Datasheet", "https://www.lcsc.com/datasheet/C36498731.pdf", "0 0 0", "F.Fab", u()),
           prop % ("Description", "SMT standoff M2.5 x 2 mm, on the back", "0 0 0", "F.Fab", u()),
           '\t(attr smd)',
           '\t(duplicate_pad_numbers_are_jumpers no)']
    out += [circle(PILOT_D / 2, "B.Fab", 0.1), circle(PILOT_D / 2 + CRT_OFF, "B.CrtYd", 0.05),
            circle(BODY_D / 2, "F.Fab", 0.1), circle(max(BODY_D, PAD) / 2 + CRT_OFF, "F.CrtYd", 0.05)]
    out.append('\t(fp_text user "${REFERENCE}" (at 0 0 0) (layer "F.Fab") (uuid "%s") '
               '(effects (font (size 0.8 0.8) (thickness 0.12))))' % u())
    # One NPTH pad with copper on F.Cu: an SMD pad over a separate NPTH fails the hole clearance and the
    # solder mask bridge checks (KiCad's own Wurth footprint fails the first too)
    out.append('\t(pad "1" np_thru_hole circle (at 0 0) (size %.2f %.2f) (drill %.2f) '
               '(layers "F.Cu" "F.Mask") (uuid "%s"))' % (PAD, PAD, HOLE, u()))
    out += paste()
    out.append('\t(embedded_fonts no)')
    # Convert the existing STEP frame to the component side before KiCad flips the footprint.
    out.append('\t(model "${KIPRJMOD}/lib/3dmodels/%s" (offset (xyz 0 0 %.3f)) (scale (xyz 1 1 1)) '
               '(rotate (xyz 180 0 0)))' % (MODEL, -BOARD - EXPORT_DROP))
    out.append(')')
    return "\n".join(out) + "\n"


def paste():
    """Four paste segments of a ring with the webs on the axes (paste-only pads)."""
    r0, r1 = PASTE_R
    rm = (r0 + r1) / 2
    gap = math.degrees(PASTE_WEB / rm)
    out = []
    for q in range(4):
        a0, a1 = q * 90 + gap / 2, (q + 1) * 90 - gap / 2
        ac = math.radians((a0 + a1) / 2)
        ax, ay = rm * math.cos(ac), rm * math.sin(ac)
        angles = [a0 + (a1 - a0) * i / 12 for i in range(13)]
        pts = [(r1 * math.cos(math.radians(a)), r1 * math.sin(math.radians(a))) for a in angles]
        pts += [(r0 * math.cos(math.radians(a)), r0 * math.sin(math.radians(a))) for a in reversed(angles)]
        xy = " ".join("(xy %.4f %.4f)" % (x - ax, ay - y) for x, y in pts)
        out.append('\t(pad "" smd custom (at %.4f %.4f) (size 0.5 0.5) (layers "F.Paste") '
                   '(options (clearance outline) (anchor circle)) '
                   '(primitives (gr_poly (pts %s) (width 0) (fill yes))) (uuid "%s"))' % (ax, -ay, xy, u()))
    return out


# Model frame: z = 0 on the top of the board, the body under a
# 1.2 mm board.
def model(path):
    import FreeCAD as App
    import Part
    import Import

    V = App.Vector
    z_body = -BOARD - BODY_L
    s = Part.makeCylinder(BODY_D / 2, BODY_L, V(0, 0, z_body))
    s = s.fuse(Part.makeCylinder(PILOT_D / 2, PILOT_L, V(0, 0, -BOARD))).removeSplitter()
    s = s.cut(Part.makeCylinder(THREAD_MINOR / 2, BODY_L + PILOT_L + 2, V(0, 0, z_body - 1)))
    doc = App.newDocument("so")
    o = doc.addObject("Part::Feature", "standoff")
    o.Shape = s
    doc.recompute()
    Import.export([o], path)
    add_colours(path, [(0.80, 0.80, 0.78)])
    return s


def add_colours(path, colours):
    """Give the solids of a STEP file colours, in the order they were written (as make_speaker.py)."""
    import re
    text = open(path, encoding="utf-8").read()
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


fp_path = os.path.join(HERE, "skjar.pretty", NAME + ".kicad_mod")
open(fp_path, "w", encoding="utf-8", newline="\n").write(footprint())
print("footprint: %s" % fp_path)
s = model(os.path.join(HERE, "3dmodels", MODEL))
print("model: %s, volume %.2f mm3, z %.2f..%.2f" % (MODEL, s.Volume, s.BoundBox.ZMin, s.BoundBox.ZMax))
