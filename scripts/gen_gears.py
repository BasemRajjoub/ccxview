#!/usr/bin/env python3
"""gen_gears.py -- write samples/gears/gears.inp: a spur gear pair in mesh.
Solved by ccx: scripts/solve_showcase.sh gears

A 17-tooth pinion with a hub and a keyed bore drives a 29-tooth wheel with a
recessed web, six lightening holes and a keyed bore (module 5, pressure angle
20 deg, face width 20, involute flanks, splined root fillets). The geometry is
built and meshed (C3D10) by gmsh (the gmsh binary on PATH, OpenCASCADE kernel);
this script writes the .geo, runs gmsh, reads the .msh and writes the ccx deck.

mm, N, MPa, steel, linear elastic, NLGEOM: the gears really turn. The wheel is
set so that the driving flanks are a few microns apart and the coast flanks
have the backlash. Each bore is a rigid body turning about its own axis, both
rotations prescribed:
  step 1  preload: the pinion turned PRE against the held wheel, the driving
          flanks close and the teeth in mesh take the load;
  step 2  both turned one tooth pitch at the gear ratio (pinion 360/17 deg,
          wheel 360/29 deg), NINC increments: the teeth roll through the mesh
          zone, the load passing from one tooth pair to the next. The last
          increment looks like the first, so step 2 loops seamlessly.
View it at deformation scale 1 (true motion); field DISP colours both gears
in rings from the bore to the teeth. Coarse by default: about 45k nodes,
a few minutes per rolling increment with spooles.

Node to surface contact, pinion flanks slave (finer), wheel flanks master,
LINEAR pressure-overclosure. *CONTACT FILE writes the contact pressure.
GEARS_FINE / GEARS_COARSE: mesh size in the mesh zone / elsewhere (mm);
GEARS_NINC: increments of the rolling step.
"""
import math
import os
import subprocess
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "samples", "gears")
NAME = "gears"

M = 5.0                  # module
ALPHA = math.radians(20.0)
Z1, Z2 = 17, 29
B = 20.0                 # face width
BACKLASH = 0.2           # circumferential, on the pitch circle, both gears together
GAP = 0.004              # driving flanks apart at the start
A = M * (Z1 + Z2) / 2.0  # centre distance
PRE = 1.5e-3             # preload: pinion turned this far against the held wheel, rad
NINC = int(os.environ.get("GEARS_NINC", "24"))     # increments of the rolling step = frames
ZONE_Y, ZONE_R = -9.0, 23.0   # contact/refinement zone around the pitch point: the teeth
                              # coming into mesh are below it (y < 0), both turn them up
FINE = float(os.environ.get("GEARS_FINE", "2.0"))
COARSE = float(os.environ.get("GEARS_COARSE", "7"))


def inv(a):
    return math.tan(a) - a


def tooth_half(z, rho, thin):
    """Angle from the tooth centre line to the flank at radius rho."""
    r = M * z / 2.0
    rb = r * math.cos(ALPHA)
    psi = math.pi / (2 * z) - thin / (2 * r)
    if rho <= rb:
        return psi + inv(ALPHA)
    return psi + inv(ALPHA) - inv(math.acos(rb / rho))


def profile(z, thin, npts=9):
    """One closed outline as a list of curve specs in polar coordinates.
    Per tooth: root spline (from the previous tooth's left flank foot to this
    tooth's right flank foot), right flank, tip arc, left flank.  Returns
    (points [(x,y)], curves [('spline'|'arc', [point idx])])."""
    r = M * z / 2.0
    rb = r * math.cos(ALPHA)
    ra = r + M
    rf = r - 1.25 * M
    rs = max(rb, rf + 0.35 * M)          # where the involute (or its radial run) starts
    pts, curves = [], []

    def P(rho, ang):
        pts.append((rho * math.cos(ang), rho * math.sin(ang)))
        return len(pts) - 1

    pitch = 2 * math.pi / z
    first_right_foot = None
    prev_left_foot = None
    for k in range(z):
        c = k * pitch
        # flank radii: from rs to ra, denser near the base
        rr = [rs + (ra - rs) * (i / (npts - 1)) ** 1.3 for i in range(npts)]
        right = [P(rho, c - tooth_half(z, rho, thin)) for rho in rr]
        tipmid = P(ra, c)
        left = [P(rho, c + tooth_half(z, rho, thin)) for rho in reversed(rr)]
        if prev_left_foot is not None:
            curves.append(("root", [prev_left_foot, right[0]]))
        else:
            first_right_foot = right[0]
        curves.append(("spline", right))
        curves.append(("arc", [right[-1], tipmid]))
        curves.append(("arc", [tipmid, left[0]]))
        curves.append(("spline", left))
        prev_left_foot = left[-1]
    curves.append(("root", [prev_left_foot, first_right_foot]))
    # expand root curves: a spline from one flank foot down to the root circle
    # and back up, through points on the root circle
    out = []
    for kind, ids in curves:
        if kind != "root":
            out.append((kind, ids))
            continue
        a0 = math.atan2(pts[ids[0]][1], pts[ids[0]][0])
        a1 = math.atan2(pts[ids[1]][1], pts[ids[1]][0])
        if a1 < a0:
            a1 += 2 * math.pi
        da = a1 - a0
        mid = []
        for t, rho in ((0.10, rf + 0.30 * (rs - rf)), (0.25, rf + 0.03 * M),
                       (0.5, rf), (0.75, rf + 0.03 * M), (0.90, rf + 0.30 * (rs - rf))):
            mid.append(P(rho, a0 + t * da))
        out.append(("spline", [ids[0]] + mid + [ids[1]]))
    return pts, out


def dense(pts, curves, n=40):
    """Points along the outline (straight chords between the spline points;
    the spline points are dense enough to measure a gap of microns only near
    the contact, which is all this is used for)."""
    seg = []
    for kind, ids in curves:
        for a, b in zip(ids[:-1], ids[1:]):
            p, q = np.array(pts[a]), np.array(pts[b])
            if kind == "arc":
                r = np.linalg.norm(p)
                a0, a1 = math.atan2(p[1], p[0]), math.atan2(q[1], q[0])
                if a1 - a0 > math.pi:
                    a1 -= 2 * math.pi
                if a0 - a1 > math.pi:
                    a1 += 2 * math.pi
                t = np.linspace(0, 1, n)
                ang = a0 + (a1 - a0) * t
                seg.append(np.c_[r * np.cos(ang), r * np.sin(ang)])
            else:
                t = np.linspace(0, 1, n)[:, None]
                seg.append(p + (q - p) * t)
    return np.vstack(seg)


def flank_exact(z, thin, side, n=600):
    """Exact involute flank points (side +1 left, -1 right) of every tooth."""
    r = M * z / 2.0
    rb = r * math.cos(ALPHA)
    ra = r + M
    out = []
    for k in range(z):
        c = k * 2 * math.pi / z
        for rho in np.linspace(rb + 1e-6, ra, n):
            a = c + side * tooth_half(z, rho, thin)
            out.append((rho * math.cos(a), rho * math.sin(a)))
    return np.array(out)


def rot2(p, ang, cx=0.0):
    c, s = math.cos(ang), math.sin(ang)
    x, y = p[:, 0] - cx, p[:, 1]
    return np.c_[c * x - s * y + cx, s * x + c * y]


def min_gap(gear_ang, side):
    """Smallest distance between pinion flanks of one side and the wheel's
    opposite flanks near the mesh zone, wheel turned by gear_ang."""
    p = flank_exact(Z1, BACKLASH / 2, side)
    g = flank_exact(Z2, BACKLASH / 2, side)
    # wheel: tooth space faces the pinion: wheel centre at (A,0), tooth k=0 at angle pi + pitch/2
    g = rot2(g, math.pi + math.pi / Z2 + gear_ang)
    g[:, 0] += A
    sel_p = p[np.hypot(p[:, 0] - A * Z1 / (Z1 + Z2), p[:, 1]) < 14]
    sel_g = g[np.hypot(g[:, 0] - A * Z1 / (Z1 + Z2), g[:, 1]) < 14]
    d = np.sqrt(((sel_p[:, None, :] - sel_g[None, :, :]) ** 2).sum(-1))
    # signed: positive while apart; we only need the closing side, apart
    return d.min()


def wheel_angle():
    """Wheel rotation (rad, + = ccw) leaving GAP on the pinion's left (+y)
    flanks: the side a ccw pinion rotation closes."""
    lo, hi = 0.0, BACKLASH / (M * Z2 / 2.0)
    # gap shrinks as the wheel turns ccw; bisection on the gap
    for _ in range(40):
        mid = 0.5 * (lo + hi)
        if min_gap(mid, +1) > GAP:
            lo = mid
        else:
            hi = mid
    return lo


def geo_outline(f, pts, curves, cx, ang, tag0):
    """Write points/curves/loop/surface; returns the surface tag."""
    c, s = math.cos(ang), math.sin(ang)
    pt = tag0
    for i, (x, y) in enumerate(pts):
        f.write("Point(%d) = {%.9f, %.9f, 0};\n" % (pt + i, c * x - s * y + cx, s * x + c * y))
    f.write("Point(%d) = {%.9f, 0, 0};\n" % (pt + len(pts), cx))
    centre = pt + len(pts)
    cl = []
    for j, (kind, ids) in enumerate(curves):
        t = tag0 + j
        if kind == "arc":
            f.write("Circle(%d) = {%d, %d, %d};\n" % (t, pt + ids[0], centre, pt + ids[1]))
        else:
            f.write("Spline(%d) = {%s};\n" % (t, ", ".join(str(pt + i) for i in ids)))
        cl.append(t)
    f.write("Curve Loop(%d) = {%s};\n" % (tag0, ", ".join(map(str, cl))))
    f.write("Plane Surface(%d) = {%d};\n" % (tag0, tag0))
    return tag0


def write_geo(path, gang):
    r1 = M * Z1 / 2.0
    xp = A * Z1 / (Z1 + Z2)                 # pitch point
    p1, c1 = profile(Z1, BACKLASH / 2)
    p2, c2 = profile(Z2, BACKLASH / 2)
    with open(path, "w") as f:
        f.write('SetFactory("OpenCASCADE");\n')
        f.write("Geometry.Tolerance = 1e-7;\n")
        s1 = geo_outline(f, p1, c1, 0.0, 0.0, 1000)
        s2 = geo_outline(f, p2, c2, A, math.pi + math.pi / Z2 + gang, 5000)
        # pinion: tooth slab + hub both sides, keyed bore
        f.write("v1[] = Extrude {0,0,%g} { Surface{%d}; };\n" % (B, s1))
        f.write("Cylinder(101) = {0,0,%g, 0,0,%g, %g};\n" % (-9.0, B + 18.0, 24.0))
        f.write("pin() = BooleanUnion{ Volume{v1[1]}; Delete; }{ Volume{101}; Delete; };\n")
        f.write("Cylinder(102) = {0,0,-20, 0,0,%g, 12.0};\n" % (B + 40))
        f.write("Box(103) = {10.5,-3,-20, 4.5,6,%g};\n" % (B + 40))
        f.write("pin2() = BooleanDifference{ Volume{pin()}; Delete; }{ Volume{102,103}; Delete; };\n")
        # wheel: rim + recessed web + holes + hub, keyed bore
        f.write("v2[] = Extrude {0,0,%g} { Surface{%d}; };\n" % (B, s2))
        rim_in, hub_out, rec = 56.0, 30.0, 6.0
        f.write("Cylinder(201) = {%g,0,%g, 0,0,%g, %g};\n" % (A, -1.0, rec + 1.0, rim_in))
        f.write("Cylinder(202) = {%g,0,%g, 0,0,%g, %g};\n" % (A, -2.0, rec + 3.0, hub_out))
        f.write("ra() = BooleanDifference{ Volume{201}; Delete; }{ Volume{202}; Delete; };\n")
        f.write("Cylinder(203) = {%g,0,%g, 0,0,%g, %g};\n" % (A, B - rec, rec + 1.0, rim_in))
        f.write("Cylinder(204) = {%g,0,%g, 0,0,%g, %g};\n" % (A, B - rec - 1.0, rec + 3.0, hub_out))
        f.write("rb() = BooleanDifference{ Volume{203}; Delete; }{ Volume{204}; Delete; };\n")
        holes = []
        for k in range(6):
            a = k * math.pi / 3 + math.pi / 6
            t = 210 + k
            f.write("Cylinder(%d) = {%g,%g,-5, 0,0,%g, 8.0};\n" % (t, A + 43.0 * math.cos(a), 43.0 * math.sin(a), B + 10))
            holes.append(t)
        f.write("Cylinder(220) = {%g,0,-5, 0,0,%g, 17.0};\n" % (A, B + 10))
        f.write("Box(221) = {%g,-4,-5, 6,8,%g};\n" % (A - 17.0 - 4.0, B + 10))
        f.write("wh() = BooleanDifference{ Volume{v2[1]}; Delete; }{ Volume{ra(), rb(), %s, 220, 221}; Delete; };\n"
                % ", ".join(map(str, holes)))
        # mesh sizes: fine near the pitch point, coarse elsewhere
        f.write("Mesh.MeshSizeFromPoints = 0;\nMesh.MeshSizeExtendFromBoundary = 0;\n")
        f.write("Mesh.MeshSizeFromCurvature = 0;\n")
        f.write("Field[1] = Cylinder;\n")
        f.write("Field[1].XCenter = %g; Field[1].YCenter = %g; Field[1].ZCenter = %g;\n" % (xp, ZONE_Y, B / 2))
        f.write("Field[1].ZAxis = %g; Field[1].Radius = %g;\n" % (B + 2, ZONE_R))
        f.write("Field[1].VIn = %g; Field[1].VOut = %g;\n" % (FINE, COARSE))
        f.write("Field[2] = Distance; Field[2].CurvesList = {1000:%d, 5000:%d}; Field[2].Sampling = 30;\n"
                % (1000 + len(c1) - 1, 5000 + len(c2) - 1))
        f.write("Field[3] = Threshold; Field[3].InField = 2; Field[3].SizeMin = %g; Field[3].SizeMax = %g;\n"
                % (2.0, COARSE))
        f.write("Field[3].DistMin = 0.5; Field[3].DistMax = 8;\n")
        f.write("Field[4] = Min; Field[4].FieldsList = {1, 3};\nBackground Field = 4;\n")
        f.write("Mesh.ElementOrder = 2;\nMesh.SecondOrderLinear = 1;\nMesh.HighOrderOptimize = 0;\n")
        f.write("Mesh.Optimize = 1;\nMesh.Algorithm3D = 10;\n")
        f.write("Physical Volume(1) = {pin2()};\nPhysical Volume(2) = {wh()};\n")
    return r1


def read_msh(path):
    """gmsh msh 2.2 ascii: nodes, tet10 with physical tag."""
    nodes, tets = {}, []
    with open(path) as f:
        lines = iter(f.read().split("\n"))
    for ln in lines:
        if ln == "$Nodes":
            n = int(next(lines))
            for _ in range(n):
                v = next(lines).split()
                nodes[int(v[0])] = (float(v[1]), float(v[2]), float(v[3]))
        elif ln == "$Elements":
            n = int(next(lines))
            for _ in range(n):
                v = list(map(int, next(lines).split()))
                if v[1] == 11:
                    nt = v[2]
                    tets.append((v[3], v[3 + nt:]))
    return nodes, tets


# gmsh tet10 -> ccx C3D10 node order (gmsh 8 is edge 2-3, 9 is edge 1-3)
G2C = [0, 1, 2, 3, 4, 5, 6, 7, 9, 8]
FACES = {1: (0, 1, 2), 2: (0, 3, 1), 3: (1, 3, 2), 4: (2, 3, 0)}


def main():
    os.makedirs(OUT, exist_ok=True)
    gang = wheel_angle()
    print("wheel turned %.3e rad: driving gap %.4f, coast gap %.4f mm"
          % (gang, min_gap(gang, +1), min_gap(gang, -1)))
    geo = os.path.join(OUT, NAME + ".geo")
    msh = os.path.join(OUT, NAME + ".msh")
    write_geo(geo, gang)
    r = subprocess.run(["gmsh", geo, "-3", "-format", "msh22", "-o", msh, "-nt", "8"],
                       capture_output=True, text=True)
    if r.returncode != 0 or not os.path.exists(msh):
        sys.stderr.write(r.stdout[-3000:] + r.stderr[-3000:])
        sys.exit(1)
    nodes, tets = read_msh(msh)
    os.remove(msh)
    # renumber nodes used by tets
    used = sorted({n for _, c in tets for n in c})
    nid = {old: i + 1 for i, old in enumerate(used)}
    X = np.array([nodes[o] for o in used])
    els = []
    for phys, c in tets:
        cc = [nid[c[i]] for i in G2C]
        # orientation: positive volume
        p = X[np.array(cc[:4]) - 1]
        if np.dot(np.cross(p[1] - p[0], p[2] - p[0]), p[3] - p[0]) < 0:
            cc = [cc[0], cc[2], cc[1], cc[3], cc[6], cc[5], cc[4], cc[7], cc[9], cc[8]]
        els.append((phys, cc))
    # check mid-side nodes
    E = np.array([cc for _, cc in els[:2000]]) - 1
    for m, (a, b) in zip(range(4, 10), ((0, 1), (1, 2), (2, 0), (0, 3), (1, 3), (2, 3))):
        d = np.linalg.norm(X[E[:, m]] - 0.5 * (X[E[:, a]] + X[E[:, b]]), axis=1)
        assert np.median(d) < 1e-6, "tet10 order"
    # boundary faces
    count = {}
    for ei, (phys, cc) in enumerate(els):
        for fs, (a, b, c) in FACES.items():
            key = tuple(sorted((cc[a], cc[b], cc[c])))
            count[key] = count.get(key, 0) + 1
    xp = A * Z1 / (Z1 + Z2)
    surf = {1: [], 2: []}
    for ei, (phys, cc) in enumerate(els):
        for fs, (a, b, c) in FACES.items():
            key = tuple(sorted((cc[a], cc[b], cc[c])))
            if count[key] != 1:
                continue
            p = X[np.array([cc[a], cc[b], cc[c]]) - 1]
            if np.ptp(p[:, 2]) < 1e-6 and (abs(p[0, 2]) < 1e-6 or abs(p[0, 2] - B) < 1e-6):
                continue                        # side faces
            cen = p.mean(0)
            if math.hypot(cen[0] - xp, cen[1] - ZONE_Y) > ZONE_R:
                continue
            rc = math.hypot(cen[0], cen[1]) if phys == 1 else math.hypot(cen[0] - A, cen[1])
            z = Z1 if phys == 1 else Z2
            if rc < M * z / 2.0 - 1.25 * M + 0.5:
                continue                        # root
            surf[phys].append((ei + 1, fs))
    # pinion bore nodes (rigid body), wheel bore nodes (held)
    rad1 = np.hypot(X[:, 0], X[:, 1])
    rad2 = np.hypot(X[:, 0] - A, X[:, 1])
    pin_nodes = {n for phys, cc in els if phys == 1 for n in cc}
    whl_nodes = {n for phys, cc in els if phys == 2 for n in cc}
    bore1 = [n for n in sorted(pin_nodes) if rad1[n - 1] < 12.0 + 1e-4 or
             (abs(X[n - 1, 1]) < 3 + 1e-4 and 10.5 - 1e-4 < X[n - 1, 0] < 15 + 1e-4 and rad1[n - 1] < 15.5)]
    bore2 = [n for n in sorted(whl_nodes) if rad2[n - 1] < 17.0 + 1e-4]
    nn = len(X)
    ref, rot, ref2, rot2 = nn + 1, nn + 2, nn + 3, nn + 4

    def wrap(vals, per=16):
        vals = list(vals)
        return "\n".join(", ".join(map(str, vals[i:i + per])) for i in range(0, len(vals), per))

    inp = os.path.join(OUT, NAME + ".inp")
    with open(inp, "w") as f:
        f.write("** gears.inp -- written by scripts/gen_gears.py: a spur gear pair in mesh\n")
        f.write("** m=%g, z=%d/%d, b=%g, a=%g mm; %d nodes, %d C3D10\n" % (M, Z1, Z2, B, A, nn, len(els)))
        f.write("*HEADING\nSpur gear pair in mesh: pinion z=%d drives wheel z=%d\n" % (Z1, Z2))
        f.write("*NODE\n")
        for i, (x, y, z) in enumerate(X):
            f.write("%d, %.6f, %.6f, %.6f\n" % (i + 1, x, y, z))
        f.write("%d, 0., 0., %g\n%d, 0., 0., %g\n" % (ref, B / 2, rot, B / 2))
        f.write("%d, %g, 0., %g\n%d, %g, 0., %g\n" % (ref2, A, B / 2, rot2, A, B / 2))
        for phys, en in ((1, "PINION"), (2, "WHEEL")):
            f.write("*ELEMENT, TYPE=C3D10, ELSET=%s\n" % en)
            for ei, (p, cc) in enumerate(els):
                if p == phys:
                    f.write("%d, %s\n" % (ei + 1, ", ".join(map(str, cc))))
        f.write("*NSET, NSET=PIN_BORE\n%s\n" % wrap(bore1))
        f.write("*NSET, NSET=WHEEL_BORE\n%s\n" % wrap(bore2))
        f.write("*NSET, NSET=PIN_REF\n%d\n*NSET, NSET=PIN_ROT\n%d\n" % (ref, rot))
        f.write("*NSET, NSET=WHEEL_REF\n%d\n*NSET, NSET=WHEEL_ROT\n%d\n" % (ref2, rot2))
        f.write("*NSET, NSET=ROTS\n%d, %d\n" % (rot, rot2))
        f.write("*SURFACE, NAME=PIN_FLANKS, TYPE=ELEMENT\n")
        for e, s in surf[1]:
            f.write("%d, S%d\n" % (e, s))
        f.write("*SURFACE, NAME=WHEEL_FLANKS, TYPE=ELEMENT\n")
        for e, s in surf[2]:
            f.write("%d, S%d\n" % (e, s))
        f.write("*MATERIAL, NAME=STEEL\n*ELASTIC\n210000., 0.3\n*DENSITY\n7.85e-9\n")
        f.write("*SOLID SECTION, ELSET=PINION, MATERIAL=STEEL\n")
        f.write("*SOLID SECTION, ELSET=WHEEL, MATERIAL=STEEL\n")
        f.write("*RIGID BODY, NSET=PIN_BORE, REF NODE=%d, ROT NODE=%d\n" % (ref, rot))
        f.write("*RIGID BODY, NSET=WHEEL_BORE, REF NODE=%d, ROT NODE=%d\n" % (ref2, rot2))
        f.write("*SURFACE INTERACTION, NAME=MESH\n*SURFACE BEHAVIOR, PRESSURE-OVERCLOSURE=LINEAR\n")
        f.write("1000000., 0., 0.05\n")
        f.write("*CONTACT PAIR, INTERACTION=MESH, TYPE=NODE TO SURFACE\nPIN_FLANKS, WHEEL_FLANKS\n")
        f.write("*BOUNDARY\nPIN_REF, 1, 3\nPIN_ROT, 1, 2\nWHEEL_REF, 1, 3\nWHEEL_ROT, 1, 2\n")
        out = ("*NODE FILE, CONTACT ELEMENTS\nU, RF\n*EL FILE\nS\n*CONTACT FILE\nCDIS, CSTR\n"
               "*NODE PRINT, NSET=ROTS, TOTALS=NO\nU, RF\n")
        # step 1: preload, the pinion turned PRE against the held wheel
        f.write("*STEP, NLGEOM, INC=1000\n*STATIC, DIRECT\n0.25, 1.\n")
        f.write("*BOUNDARY\nPIN_ROT, 3, 3, %.9f\nWHEEL_ROT, 3, 3, 0.\n" % PRE)
        f.write(out + "*END STEP\n")
        # step 2: both turned one tooth pitch at the gear ratio: the end looks like the start
        f.write("*STEP, NLGEOM, INC=1000\n*STATIC, DIRECT\n%.9f, 1.\n" % (1.0 / NINC))
        f.write("*BOUNDARY\nPIN_ROT, 3, 3, %.9f\nWHEEL_ROT, 3, 3, %.9f\n"
                % (PRE + 2 * math.pi / Z1, -2 * math.pi / Z2))
        f.write(out + "*END STEP\n")
    print("%s: %d nodes, %d C3D10, slave faces %d, master faces %d, bores %d/%d"
          % (inp, nn, len(els), len(surf[1]), len(surf[2]), len(bore1), len(bore2)))


if __name__ == "__main__":
    main()
