# The M249's para stock, out (user 2026-12-24: more like the real one), after the drawings and photos in FN's own
# M249S PARA manual: the end cap on the receiver's back, the body behind it (the buffer's cylinder with a rod's guide
# grown onto it above and below), the buffer's plunger stepping out of its middle, two bare rods, their coils at the
# butt's end, and the shoulder plate: a steel stadium with the latch at its top, a rubber pad let onto its back, two
# columns of slots across it. As before (user): the rods one over the other, the back dished to sit in the shoulder's
# crease, the butt where it was (its back at z -0.331, y -0.002..0.121). In the game's M249 mesh (metres; z to the
# muzzle, y up, +x the gun's left): its receiver's back is at z -0.1435, y 0.039..0.105, x +-0.0217, its lower corner
# cut away forward from y 0.055 down to y 0.018 at z -0.1185, open between its sides: the end cap fills that
import math
from stocks import Parts, plate, fillet, inset, pin, turned, bridged, triangulate

METAL, STEEL, RUBBER, DARK = 0, 1, 2, 3
CY, ROD, ROD_R = 0.0612, 0.0270, 0.0070  # the buffer's axis; the rods above and below it
BUTT, BACK = -0.3127, -0.3309            # the shoulder plate's front, its back's rim
BY, HW, HH = 0.0594, 0.0198, 0.0612      # its middle, half width and height
DISH = 0.0050


def lathe(m, y, prof, n=20, caps=(True, True)):
    """rings of radius r at z about (0, y): prof [(z, r)], front to back"""
    ring = lambda z, r: [(r * math.cos(2 * math.pi * k / n), y + r * math.sin(2 * math.pi * k / n), z) for k in range(n)]
    for (z0, r0), (z1, r1) in zip(prof, prof[1:]):
        a, b = ring(z0, r0), ring(z1, r1)
        for k in range(n):
            j, t = (k + 1) % n, 2 * math.pi * (k + 0.5) / n
            # out from the surface: across the profile's own slope
            m.face([a[k], a[j], b[j], b[k]], (math.cos(t) * (z0 - z1), math.sin(t) * (z0 - z1), r1 - r0))
    if caps[0]: m.face(ring(*prof[0]), (0, 0, 1))
    if caps[1]: m.face(ring(*prof[-1]), (0, 0, -1))


ROW = 0.0098                             # the pad's rows of slots: this far apart
SIDE = [ROW * (k - 4) for k in range(9)]  # where its long sides are cut, from the middle: between the rows


def stadium(d=0.0):
    """the butt's outline from behind, d in from its rim: down its right side's cuts, round its toe and up"""
    r, up = HW - d, HH - HW
    arc = [math.degrees(math.asin((ROW * 5 - up) / (HW - 0.0034)))] + [48, 69, 90]
    arc = [0] + arc + [180 - a for a in arc[-2::-1]] + [180]
    end = [(r * math.cos(math.radians(a)), up + r * math.sin(math.radians(a))) for a in arc]
    pts = [(r, y) for y in SIDE] + end + [(-r, y) for y in SIDE[::-1]] + [(-x, -y) for x, y in end]
    return [(x, BY + y) for x, y in pts]


def pad(m, front, back, slots):
    """the rubber's shape: its sides, its rim rounded over, its dished back in bands, one a row of slots (a band is
    flat across, so the light runs clean down the dish)"""
    zs = lambda d, up: [(x, y, back(y) + up) for x, y in stadium(d)]
    rings = [[(x, y, front) for x, y in stadium(0.0012)], zs(0.0012, 0.0024), zs(0.0018, 0.0009), zs(0.0034, 0.0)]
    turned(m, rings, lambda s: (0, BY, (front + BACK) / 2))
    rim, down = stadium(0.0034), (0, 0, -1)
    cuts = [-ROW * 6.5] + [-ROW * 5] + SIDE + [ROW * 5] + [ROW * 6.5]
    for lo, hi in zip(cuts, cuts[1:]):
        band = [q for q in rim if BY + lo - 1e-5 <= q[1] <= BY + hi + 1e-5]
        holes = [h for h in slots if BY + lo < h[0][1] < BY + hi]
        flat = bridged(band, holes)
        P = [(x, y, back(y)) for x, y in flat]
        for t in triangulate(flat): m.face([P[i] for i in t], down)
        for h in holes:
            floor, mid = inset(h, 0.0006), (sum(q[0] for q in h) / len(h), sum(q[1] for q in h) / len(h))
            for i in range(len(h)):
                j = (i + 1) % len(h)
                a, b, c, d = h[i], h[j], floor[j], floor[i]
                m.face([(*a, back(a[1])), (*b, back(b[1])), (*c, back(c[1]) + 0.0016), (*d, back(d[1]) + 0.0016)],
                       (2 * mid[0] - a[0] - b[0], 2 * mid[1] - a[1] - b[1], -1e-4))
            m.face([(*q, back(q[1]) + 0.0016) for q in floor], down)


def stock():
    m = Parts()
    # the end cap: a wedge between the receiver's sides, its flange across the receiver's back, the pin through it
    m.cur = METAL
    plate(m, fillet([(-0.1400, 0.1010), (-0.1462, 0.1010), (-0.1462, 0.0215, 0.0015), (-0.1220, 0.0215, 0.0015), (-0.1400, 0.0500)], 0, 2), 0.0165, 0.0010)
    flange = fillet([(-0.0195, 0.0205, 0.005), (0.0195, 0.0205, 0.005), (0.0195, 0.1030, 0.007), (-0.0195, 0.1030, 0.007)], 0, 3)
    plate(m, flange, 0.0017, 0.0007, place=lambda u, v, x: (u, v, -0.1457 + x))
    m.cur = STEEL
    for sg in (1, -1): pin(m, -0.1370, 0.0300, 0.0036, sg * 0.0160, sg * 0.0176, 0.0005, 14)
    # the body, turning on the end cap behind a thin gap: round the buffer and the rods, a groove between them
    r, big, up = 0.0122, 0.0200, (0.0200 ** 2 - 0.0122 ** 2 + ROD ** 2) / (2 * ROD)  # where the circles cross
    a0, b0 = math.asin((up - ROD) / r), math.asin(up / big)
    half = [(big * math.cos(b0 * i / 3.5), big * math.sin(b0 * i / 3.5)) for i in (-2.5, -1.5, -0.5, 0.5, 1.5, 2.5)]
    half += [(r * math.cos(a0 + (math.pi - 2 * a0) * i / 16), ROD + r * math.sin(a0 + (math.pi - 2 * a0) * i / 16)) for i in range(17)]
    outline = [(x, CY + y) for x, y in half + [(-x, -y) for x, y in half]]
    plate(m, inset(outline, 0.0016), 0.0020, 0.0002, place=lambda u, v, x: (u, v, -0.1482 + x))
    m.cur = METAL
    plate(m, outline, 0.0250, 0.0010, place=lambda u, v, x: (u, v, -0.1742 + x))
    # its set screw, and the seam ring at its back round the buffer
    for sg in (1, -1): pin(m, -0.1905, CY, 0.0016, sg * 0.0196, sg * 0.0203, 0.0003, 8)
    # the buffer's plunger: its threaded ring, its collar, its tip and the bore in it
    m.cur = STEEL
    lathe(m, CY, [(-0.1980, 0.0158), (-0.2010, 0.0158), (-0.2016, 0.0148), (-0.2030, 0.0148), (-0.2036, 0.0154), (-0.2050, 0.0154), (-0.2056, 0.0126),
                  (-0.2175, 0.0126), (-0.2192, 0.0110), (-0.2198, 0.0066), (-0.2292, 0.0066), (-0.2302, 0.0056)], 20, (False, True))
    m.cur = DARK
    lathe(m, CY, [(-0.2304, 0.0034), (-0.2305, 0.0033)], 12, (False, True))
    # the rods: a scraper's ring where they leave the body, bare to the butt, the coils there, the weld's collar
    for y in (CY + ROD, CY - ROD):
        m.cur = STEEL
        lathe(m, y, [(-0.1988, 0.0092), (-0.2000, 0.0092), (-0.2006, 0.0086), (-0.2008, ROD_R)], 18, (False, False))
        lathe(m, y, [(-0.1980, ROD_R), (-0.2900, ROD_R)], 18, (False, False))
        coils, z = [(-0.2895, ROD_R)], -0.2895
        for k in range(5):
            coils += [(z - 0.0015, 0.0087), (z - 0.0031, 0.0071)]
            z -= 0.0036
        lathe(m, y, coils + [(-0.3090, 0.0071)], 18, (True, False))
        m.cur = METAL
        lathe(m, y, [(-0.3080, 0.0080), (-0.3082, 0.0098), (-0.3090, 0.0104), (-0.3112, 0.0104), (-0.3130, 0.0124)], 18, (True, False))
    # the shoulder plate, a rib up its front between the rods, the latch at its top with its grooves
    m.cur = METAL
    plate(m, stadium(), 0.0036, 0.0013, place=lambda u, v, x: (u, v, BUTT - 0.0036 - x))
    plate(m, fillet([(-0.3140, CY - ROD + 0.008), (-0.3140, CY + ROD - 0.008), (-0.3085, CY + ROD - 0.008, 0.003), (-0.3085, CY - ROD + 0.008, 0.003)], 0, 2), 0.0035, 0.0007)
    m.cur = STEEL
    plate(m, fillet([(-0.3140, 0.1035), (-0.3050, 0.1035, 0.0015), (-0.3035, 0.1150, 0.0020), (-0.3140, 0.1178)], 0, 2), 0.0072, 0.0009)
    for k in range(3):
        y = 0.1062 + 0.0030 * k
        plate(m, [(-0.3050, y), (-0.3034 + 0.0004 * k, y), (-0.3034 + 0.0004 * k, y + 0.0014), (-0.3050, y + 0.0014)], 0.0062, 0.0004)
    # the rubber pad on its back: dished, its rim rounded over, two columns of slots let into it
    m.cur = RUBBER
    front = BUTT - 0.0064
    back = lambda y: BACK + DISH * (1 - min(abs(y - BY) / HH, 1.0) ** 2)
    slots = []
    for k in range(10):
        y, w = BY + (k - 4.5) * ROW, 0.0126 if 0 < k < 9 else 0.0112
        slots += [fillet([(sg * 0.0024, y - 0.0016), (sg * w, y - 0.0016), (sg * w, y + 0.0016), (sg * 0.0024, y + 0.0016)], 0.0013, 1) for sg in (1, -1)]
    pad(m, front, back, slots)
    return m.finish()


def world():
    """the same stock for the game's M249 lying about or in others' hands (weapons.cpp StockWorldM249): the same places, far
    fewer faces, no slots, no latch grooves. Each corner's texel in that model's own 128 x 128 texture, read off it: the stock
    laid flat, seen along each face, over a plain patch of it (METAL the receiver's top, STEEL the same,
    RUBBER the grip)"""
    m = Parts()
    m.cur = METAL
    plate(m, [(-0.1400, 0.1010), (-0.1462, 0.1010), (-0.1462, 0.0215), (-0.1220, 0.0215), (-0.1400, 0.0500)], 0.0165, 0.0008)
    flange = fillet([(-0.0195, 0.0205, 0.005), (0.0195, 0.0205, 0.005), (0.0195, 0.1030, 0.007), (-0.0195, 0.1030, 0.007)], 0, 1)
    plate(m, flange, 0.0017, 0.0007, place=lambda u, v, x: (u, v, -0.1457 + x))
    r, big, up = 0.0122, 0.0200, (0.0200 ** 2 - 0.0122 ** 2 + ROD ** 2) / (2 * ROD)
    a0, b0 = math.asin((up - ROD) / r), math.asin(up / big)
    half = [(big * math.cos(b0 * i / 1.5), big * math.sin(b0 * i / 1.5)) for i in (-0.75, 0.75)]
    half += [(r * math.cos(a0 + (math.pi - 2 * a0) * i / 6), ROD + r * math.sin(a0 + (math.pi - 2 * a0) * i / 6)) for i in range(7)]
    plate(m, [(x, CY + y) for x, y in half + [(-x, -y) for x, y in half]], 0.0258, 0.0010, place=lambda u, v, x: (u, v, -0.1734 + x))
    m.cur = STEEL
    lathe(m, CY, [(-0.1980, 0.0156), (-0.2056, 0.0150), (-0.2060, 0.0126), (-0.2192, 0.0114), (-0.2198, 0.0066), (-0.2302, 0.0060)], 10, (False, True))
    for y in (CY + ROD, CY - ROD):
        lathe(m, y, [(-0.1980, ROD_R), (-0.2895, ROD_R)], 8, (False, False))
        lathe(m, y, [(-0.2895, ROD_R), (-0.2910, 0.0086), (-0.2942, 0.0072), (-0.2972, 0.0086), (-0.3004, 0.0072), (-0.3034, 0.0086), (-0.3084, 0.0086),
                     (-0.3130, 0.0112)], 8, (False, False))
    m.cur = METAL
    oval = lambda d: [((HW - d) * math.cos(a), BY + s * (HH - HW) + (HW - d) * math.sin(a))
                      for s, k0 in ((1, 0), (-1, 6)) for a in [math.pi * (k0 + k) / 6 for k in range(7)]]
    plate(m, oval(0), 0.0036, 0.0013, place=lambda u, v, x: (u, v, BUTT - 0.0036 - x))
    plate(m, [(-0.3140, CY - ROD + 0.008), (-0.3140, CY + ROD - 0.008), (-0.3085, CY + ROD - 0.010), (-0.3085, CY - ROD + 0.010)], 0.0035, 0.0005)
    m.cur = STEEL
    plate(m, [(-0.3140, 0.1035), (-0.3050, 0.1035), (-0.3035, 0.1150), (-0.3140, 0.1178)], 0.0072, 0.0009)
    m.cur = RUBBER
    front = BUTT - 0.0064
    back = lambda y: BACK + DISH * (1 - min(abs(y - BY) / HH, 1.0) ** 2)
    zs = lambda d, up: [(x, y, back(y) + up) for x, y in oval(d)]
    turned(m, [[(x, y, front) for x, y in oval(0.0012)], zs(0.0012, 0.0020), zs(0.0034, 0.0)], lambda s: (0, BY, (front + BACK) / 2))
    rim = [(x, y, back(y)) for x, y in oval(0.0034)]
    # its dished back in bands, side to side: up the toe, across the middle, up the heel
    band = lambda y0, y1: m.face([(-y0[0], y0[1], back(y0[1])), (y0[0], y0[1], back(y0[1])), (y1[0], y1[1], back(y1[1])), (-y1[0], y1[1], back(y1[1]))], (0, 0, -1))
    side = [q for q in oval(0.0034) if q[0] > -1e-9]
    side = sorted([(max(x, 0.0), y) for x, y in side], key=lambda q: q[1])
    for p, q in zip(side, side[1:]): band(p, q)
    m = m.finish()
    # {the patch's middle, texels a metre along it and up it}
    patch = {METAL: (108.0, 84.0, 95.0, 88.0), STEEL: (108.0, 84.0, 95.0, 88.0), RUBBER: (99.0, 55.0, 90.0, 100.0), DARK: (10.0, 61.0, 5.0, 5.0)}
    verts, out, tris = {}, [], []
    for t, mt in zip(m.t, m.mat):
        n = [sum(m.n[i][k] for i in t) for k in range(3)]
        ax = max(range(3), key=lambda k: abs(n[k]))
        cx, cy, su, sv = patch[mt]
        ids = []
        for i in t:
            x, y, z = m.p[i]
            u, v = {0: (z + 0.236, y - BY), 1: (z + 0.236, x), 2: (x, y - BY)}[ax]
            k = (i, mt, ax)
            if k not in verts:
                verts[k] = len(out)
                out.append((m.p[i], m.n[i], ((cx + u * su) / 128, (cy - v * sv) / 128)))
            ids.append(verts[k])
        # (its corners in turn as seen from outside, by its normals)
        a, b, c = (m.p[i] for i in t)
        u, v = [b[k] - a[k] for k in range(3)], [c[k] - a[k] for k in range(3)]
        w = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        if sum(p * q for p, q in zip(w, n)) < 0: ids = [ids[0], ids[2], ids[1]]
        tris.append(ids)
    return out, tris
