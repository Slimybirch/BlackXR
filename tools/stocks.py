# The vr buttstocks (vr_gun.cpp): the G36C's skeleton stock (tools/g36stock.py), the M16's carbine stock (a 6-position
# collapsible stock on the game's own buffer tube) and the M249's (tools/m249stock.py), measured off the user's photos,
# in each gun's mesh
# (metres; z to the muzzle, y up, x across). Writes vr_stocks.h (the build makes it: CMakeLists.txt, --out into its
# binary folder; it's too big for git); with a folder argument also side and
# three-quarter preview renders (shaded, no texture) to check the shapes by.
#   python tools/stocks.py [preview_dir]
import math, os, struct, sys, zlib

# ---- meshes: positions, smooth normals, triangles ------------------------------------------------------------
class Mesh:
    def __init__(self):
        self.p, self.n, self.t = [], [], []

    def add(self, p, n):
        self.p.append(p)
        self.n.append(n)
        return len(self.p) - 1

def norm(v):
    l = math.sqrt(sum(c * c for c in v)) or 1.0
    return tuple(c / l for c in v)

def sub(a, b): return tuple(x - y for x, y in zip(a, b))
def cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
def dot(a, b): return sum(x * y for x, y in zip(a, b))

def loft(m, rings, cap_front=True, cap_back=True):
    """rings: list of point lists (same count), each at one z, front first. Smooth normals across the grid."""
    S, N = len(rings), len(rings[0])
    idx = [[0] * N for _ in range(S)]
    for s in range(S):
        ring = rings[s]
        cx = sum(q[0] for q in ring) / N
        cy = sum(q[1] for q in ring) / N
        for k in range(N):
            a, b = ring[(k - 1) % N], ring[(k + 1) % N]
            tk = sub(b, a)
            f, g = rings[max(s - 1, 0)][k], rings[min(s + 1, S - 1)][k]
            tz = sub(g, f)
            nrm = norm(cross(tk, tz))
            out = (ring[k][0] - cx, ring[k][1] - cy, 0)
            if dot(nrm, out) < 0: nrm = tuple(-c for c in nrm)
            idx[s][k] = m.add(ring[k], nrm)
    for s in range(S - 1):
        for k in range(N):
            a, b, c, d = idx[s][k], idx[s][(k + 1) % N], idx[s + 1][(k + 1) % N], idx[s + 1][k]
            m.t += [(a, b, c), (a, c, d)]
    for s, on, sign in ((0, cap_front, 1), (S - 1, cap_back, -1)):
        if not on: continue
        ring = rings[s]
        z = sum(q[2] for q in ring) / N
        c = m.add((sum(q[0] for q in ring) / N, sum(q[1] for q in ring) / N, z), (0, 0, sign))
        e = [m.add(q, (0, 0, sign)) for q in ring]
        for k in range(N): m.t.append((c, e[k], e[(k + 1) % N]))

def box(m, x0, x1, y0, y1, z0, z1):
    """an axis box, flat faces"""
    P = lambda i, j, k: ((x0, x1)[i], (y0, y1)[j], (z0, z1)[k])
    for axis in range(3):
        for side in (0, 1):
            n = [0, 0, 0]
            n[axis] = 1 if side else -1
            quad = []
            for u, v in ((0, 0), (1, 0), (1, 1), (0, 1)):
                ijk = [0, 0, 0]
                ijk[axis] = side
                o = [a for a in range(3) if a != axis]
                ijk[o[0]], ijk[o[1]] = u, v
                quad.append(m.add(P(*ijk), tuple(n)))
            m.t += [(quad[0], quad[1], quad[2]), (quad[0], quad[2], quad[3])]

def tube(m, y, r, z0, z1, sides=16):
    rings = [[(r * math.cos(2 * math.pi * k / sides), y + r * math.sin(2 * math.pi * k / sides), z) for k in range(sides)]
             for z in (z0, z1)]
    loft(m, rings)

def lerp_table(tab, x):
    """piecewise linear through (x, y) points, sorted by x"""
    if x <= tab[0][0]: return tab[0][1]
    for (x0, y0), (x1, y1) in zip(tab, tab[1:]):
        if x <= x1: return y0 + (y1 - y0) * (x - x0) / (x1 - x0)
    return tab[-1][1]

def smooth_table(tab, x):
    """a Catmull-Rom curve through the points (x by linear search, then the curve's own parameter)"""
    for i in range(len(tab) - 1):
        if x <= tab[i + 1][0] or i == len(tab) - 2:
            x0, x1 = tab[i][0], tab[i + 1][0]
            t = min(max((x - x0) / (x1 - x0), 0.0), 1.0)
            p0 = tab[max(i - 1, 0)][1]; p1 = tab[i][1]; p2 = tab[i + 1][1]; p3 = tab[min(i + 2, len(tab) - 1)][1]
            return 0.5 * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t + (-p0 + 3 * p1 - 3 * p2 + p3) * t ** 3)
    return tab[-1][1]

def area2(poly):
    return sum(poly[i][0] * poly[(i + 1) % len(poly)][1] - poly[(i + 1) % len(poly)][0] * poly[i][1]
               for i in range(len(poly)))

def triangulate(poly):
    """ear clipping (a simple polygon, either winding): index triples"""
    sgn = 1 if area2(poly) > 0 else -1
    idx, tris = list(range(len(poly))), []
    def cr(a, b, c): return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])
    while len(idx) > 3:
        for k in range(len(idx)):
            i0, i1, i2 = idx[k - 1], idx[k], idx[(k + 1) % len(idx)]
            a, b, c = poly[i0], poly[i1], poly[i2]
            if cr(a, b, c) * sgn <= 1e-14: continue
            if any(cr(a, b, poly[j]) * sgn > 0 and cr(b, c, poly[j]) * sgn > 0 and cr(c, a, poly[j]) * sgn > 0
                   for j in idx if j not in (i0, i1, i2)): continue
            tris.append((i0, i1, i2))
            idx.pop(k)
            break
        else:
            break  # only slivers left
    if len(idx) == 3: tris.append(tuple(idx))
    return tris

def sweep(m, path, section, closed=False, side=(1.0, 0.0, 0.0)):
    """a section (2D points: along side, along the path's normal) carried along a path of 3D points"""
    rings = []
    n = len(path)
    for i, p in enumerate(path):
        a = path[(i - 1) % n] if closed or i > 0 else p
        b = path[(i + 1) % n] if closed or i < n - 1 else p
        t = norm(sub(b, a))
        nn = norm(cross(t, side))
        sec = section(i / (n - 1)) if callable(section) else section
        rings.append([tuple(p[k] + side[k] * u + nn[k] * v for k in range(3)) for u, v in sec])
    if closed: rings.append(rings[0])
    loft(m, rings, cap_front=not closed, cap_back=not closed)

def rrect(hw, ht, r, n=4):
    """a rounded rectangle's outline: half width, half thickness, corner radius"""
    pts = []
    for cx, cy, a0 in ((hw - r, ht - r, 0), (-hw + r, ht - r, 90), (-hw + r, -ht + r, 180), (hw - r, -ht + r, 270)):
        for i in range(n + 1):
            a = math.radians(a0 + 90 * i / n)
            pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return pts

def clean(poly):
    """a polygon without points on top of each other"""
    out = []
    for q in poly:
        if not out or abs(q[0] - out[-1][0]) + abs(q[1] - out[-1][1]) > 1e-6: out.append(q)
    while len(out) > 1 and abs(out[0][0] - out[-1][0]) + abs(out[0][1] - out[-1][1]) <= 1e-6: out.pop()
    return out

def fillet(poly, r, n=3):
    """a polygon's corners rounded to radius r (less where its sides are short; a point (u, v, r) its own radius);
    corners under 25 degrees are left as a curve's own"""
    out, N = [], len(poly)
    for i in range(N):
        p, a, b = poly[i][:2], poly[i - 1][:2], poly[(i + 1) % N][:2]
        rr = poly[i][2] if len(poly[i]) > 2 else r
        da, db = (a[0] - p[0], a[1] - p[1]), (b[0] - p[0], b[1] - p[1])
        la, lb = math.hypot(*da), math.hypot(*db)
        cs = max(-1.0, min(1.0, (da[0] * db[0] + da[1] * db[1]) / (la * lb)))
        ang = math.acos(cs)  # between the sides
        if math.pi - ang < math.radians(25) or rr <= 0:
            out.append(p)
            continue
        cut = min(rr / math.tan(ang / 2), 0.45 * la, 0.45 * lb)
        rr = cut * math.tan(ang / 2)
        bis = (da[0] / la + db[0] / lb, da[1] / la + db[1] / lb)
        lbis = math.hypot(*bis)
        c = (p[0] + bis[0] / lbis * rr / math.sin(ang / 2), p[1] + bis[1] / lbis * rr / math.sin(ang / 2))
        a0 = math.atan2(p[1] + da[1] / la * cut - c[1], p[0] + da[0] / la * cut - c[0])
        a1 = math.atan2(p[1] + db[1] / lb * cut - c[1], p[0] + db[0] / lb * cut - c[0])
        turn = (a1 - a0 + math.pi) % (2 * math.pi) - math.pi
        for k in range(n + 1): out.append((c[0] + rr * math.cos(a0 + turn * k / n), c[1] + rr * math.sin(a0 + turn * k / n)))
    return clean(out)

def inset(poly, d):
    """a polygon's outline moved in by d (out when negative), corner by corner (its winding either way)"""
    s, N, out = (1 if area2(poly) > 0 else -1), len(poly), []
    for i in range(N):
        p, a, b = poly[i], poly[i - 1], poly[(i + 1) % N]
        e, f = (p[0] - a[0], p[1] - a[1]), (b[0] - p[0], b[1] - p[1])
        le, lf = math.hypot(*e), math.hypot(*f)
        n1, n2 = (-e[1] / le * s, e[0] / le * s), (-f[1] / lf * s, f[0] / lf * s)
        k = max(1 + n1[0] * n2[0] + n1[1] * n2[1], 0.4)
        out.append((p[0] + (n1[0] + n2[0]) * d / k, p[1] + (n1[1] + n2[1]) * d / k))
    return out

def bridged(outer, holes):
    """one polygon of an outline and its holes, each hole joined by a slit to the nearest point in sight"""
    poly = list(outer)
    s_out = 1 if area2(poly) > 0 else -1
    def crosses(p, q, a, b):
        def o(u, v, w): return (v[0] - u[0]) * (w[1] - u[1]) - (v[1] - u[1]) * (w[0] - u[0])
        return o(p, q, a) * o(p, q, b) < 0 and o(a, b, p) * o(a, b, q) < 0
    left = [list(h) if (1 if area2(h) > 0 else -1) != s_out else list(h)[::-1] for h in holes]
    while left:
        best = None
        for hi, h in enumerate(left):
            loops = [poly] + left
            for i, p in enumerate(poly):
                for k, q in enumerate(h):
                    d = (p[0] - q[0]) ** 2 + (p[1] - q[1]) ** 2
                    if best and d >= best[0]: continue
                    if any(crosses(p, q, l[j], l[(j + 1) % len(l)]) for l in loops for j in range(len(l))): continue
                    best = (d, hi, i, k)
        _, hi, i, k = best
        h = left.pop(hi)
        poly = poly[:i + 1] + h[k:] + h[:k + 1] + poly[i:]
    return poly

class Parts(Mesh):
    """a mesh built of bare faces, each with a material (0 the gun's polymer, 1 its metal, 2 rubber, 3 a dark hole);
    finish() gives them their normals"""
    def __init__(self):
        super().__init__()
        self.mat, self.cur = [], 0

    def face(self, pts, out):
        """a flat or nearly flat polygon (a fan), turned to face `out`"""
        n = [0.0, 0.0, 0.0]
        for i in range(1, len(pts) - 1):
            c = cross(sub(pts[i], pts[0]), sub(pts[i + 1], pts[0]))
            n = [a + b for a, b in zip(n, c)]
        if dot(n, out) < 0: pts = pts[::-1]
        ix = [self.add(p, None) for p in pts]
        for i in range(1, len(ix) - 1): self.tri(ix[0], ix[i], ix[i + 1])

    def tri(self, a, b, c):
        self.t.append((a, b, c))
        self.mat.append(self.cur)

    def finish(self, crease=50):
        """corners at one place welded; each face's corner normal the mean, by area, of the faces round it within
        `crease` degrees of its own: the bevels shade into the flats, a big flat stays flat; the empty faces gone.
        Its edges over 25 degrees kept too: (corner, corner, 1 out / 0 in), for the painted wear and dirt"""
        at, pos, tris = {}, [], []
        for (a, b, c), mt in zip(self.t, self.mat):
            ids = []
            for i in (a, b, c):
                k = tuple(round(v * 2e5) for v in self.p[i])
                if k not in at:
                    at[k] = len(pos)
                    pos.append(self.p[i])
                ids.append(at[k])
            if len(set(ids)) < 3: continue
            n = cross(sub(pos[ids[1]], pos[ids[0]]), sub(pos[ids[2]], pos[ids[0]]))
            l = math.sqrt(dot(n, n))
            if l < 1e-11: continue
            tris.append((ids, mt, n, tuple(v / l for v in n)))
        round_ = {}
        for i, t in enumerate(tris):
            for v in t[0]: round_.setdefault(v, []).append(i)
        lim = math.cos(math.radians(crease))
        m, verts = Parts(), {}
        for i, (ids, mt, n, u) in enumerate(tris):
            ix = []
            for v in ids:
                s = (0.0, 0.0, 0.0)
                for j in round_[v]:
                    if dot(tris[j][3], u) > lim: s = tuple(a + b for a, b in zip(s, tris[j][2]))
                s = norm(s)
                k = (v, tuple(round(c * 200) for c in s))
                if k not in verts: verts[k] = m.add(pos[v], s)
                ix.append(verts[k])
            m.t.append(tuple(ix))
            m.mat.append(mt)
        sides, m.edges = {}, []
        for i, (ids, mt, n, u) in enumerate(tris):
            for k in range(3): sides.setdefault(tuple(sorted((ids[k], ids[(k + 1) % 3]))), []).append((i, ids[(k + 2) % 3]))
        for (a, b), f in sides.items():
            if len(f) != 2: continue
            (i, _), (j, w) = f
            if dot(tris[i][3], tris[j][3]) > math.cos(math.radians(25)): continue
            m.edges.append((pos[a], pos[b], 1 if dot(sub(pos[w], pos[a]), tris[i][3]) < 0 else 0))
        return m

def plate(m, outer, w, bevel, holes=(), pockets=(), place=None, sides=(1, -1)):
    """a side profile extruded across, its edges bevelled: outer the outline (u, v), w its half width there (a number,
    or a function of (u, v)), holes right through it, pockets (outline, depth, material) let into each side in `sides`.
    place(u, v, across) puts it in the gun (the default: u along z, v up)"""
    W = w if callable(w) else (lambda q: w)
    place = place or (lambda u, v, x: (x, v, u))
    def way(a, b):  # the direction of a step in (u, v, across), for a face's outward side
        return sub(place(*b), place(*a))
    outer, holes = clean(outer), [clean(h) for h in holes]
    s_out = 1 if area2(outer) > 0 else -1
    loops = [(outer, inset(outer, bevel), 1)] + [(h, inset(h, -bevel), -1) for h in holes]
    for side in (1, -1):
        cut = [(clean(o), d, mt) for o, d, mt in pockets] if side in sides else []
        face = bridged(loops[0][1], [l[1] for l in loops[1:]] + [o for o, _, _ in cut])
        P = [place(u, v, side * W((u, v))) for u, v in face]
        up = way((0, 0, 0), (0, 0, side))
        for t in triangulate(face): m.face([P[i] for i in t], up)
        for o, d, mt in cut:
            floor, keep = inset(o, d * 0.6), m.cur  # its walls lean in
            for i in range(len(o)):
                j = (i + 1) % len(o)
                q = [(*o[i], side * W(o[i])), (*o[j], side * W(o[j])), (*floor[j], side * (W(floor[j]) - d)),
                     (*floor[i], side * (W(floor[i]) - d))]
                m.face([place(*c) for c in q], [a + b for a, b in zip(way(q[0], q[3]), up)])
            m.cur = keep if mt is None else mt
            F = [place(u, v, side * (W((u, v)) - d)) for u, v in floor]
            for t in triangulate(floor): m.face([F[i] for i in t], up)
            m.cur = keep
    for loop, inn, sg in loops:
        s = (1 if area2(loop) > 0 else -1) * sg
        for i in range(len(loop)):
            j = (i + 1) % len(loop)
            a, b, c, d = loop[i], loop[j], inn[i], inn[j]
            e = (b[1] - a[1], -(b[0] - a[0]))
            out = way((0, 0, 0), (e[0] * s, e[1] * s, 0))
            m.face([place(*a, W(c) - bevel), place(*b, W(d) - bevel), place(*b, bevel - W(d)), place(*a, bevel - W(c))], out)
            for side in (1, -1):
                m.face([place(*a, side * (W(c) - bevel)), place(*b, side * (W(d) - bevel)), place(*d, side * W(d)),
                        place(*c, side * W(c))], [x + y / max(abs(e[0]) + abs(e[1]), 1e-9) for x, y in
                                                 zip(way((0, 0, 0), (0, 0, side)), out)])

def turned(m, rings, centre, close=True):
    """rings of points round `centre` (a function of the ring's index: a point inside it), faces between them"""
    n = len(rings[0])
    for s in range(len(rings) - 1):
        for k in range(n if close else n - 1):
            j = (k + 1) % n
            q = [rings[s][k], rings[s][j], rings[s + 1][j], rings[s + 1][k]]
            mid = tuple(sum(p[i] for p in q) / 4 for i in range(3))
            m.face(q, sub(mid, centre((s + 0.5))))

def pin(m, z, y, r, x0, x1, bevel=0.0006, n=12):
    """a round pin's head across the gun: out from x0 to x1"""
    sg = 1 if x1 > x0 else -1
    ring = lambda rr, x: [(x, y + rr * math.sin(2 * math.pi * k / n), z + rr * math.cos(2 * math.pi * k / n)) for k in range(n)]
    turned(m, [ring(r, x0), ring(r, x1 - sg * bevel), ring(r - bevel, x1)], lambda s: ((x0 + x1) / 2 - sg * 0.001 * (s > 1), y, z))
    m.face(ring(r - bevel, x1), (sg, 0, 0))

def ribs(m, rows, back, half, h, lean, dz=(0, 0, -1)):
    """raised ribs across a butt's face: each row (v0, v1) its foot from v0 to v1, half(v) its half width there,
    back(v) the face's z; h high, its sides leaning in by lean"""
    for v0, v1 in rows:
        w = min(half(v0), half(v1))
        if w < 0.004: continue
        b = [(-w, v0), (w, v0), (w, v1), (-w, v1)]
        t = [(-w + lean, v0 + lean), (w - lean, v0 + lean), (w - lean, v1 - lean), (-w + lean, v1 - lean)]
        B = [(x, y, back(y) + 0.0002) for x, y in b]
        T = [(x, y, back(y) - h) for x, y in t]
        m.face(T, dz)
        for i in range(4):
            j = (i + 1) % 4
            mid = ((b[i][0] + b[j][0]) / 2, (b[i][1] + b[j][1]) / 2 - (v0 + v1) / 2)
            m.face([B[i], B[j], T[j], T[i]], (mid[0], mid[1], -1e-4))

# ---- the M16: a carbine's 6-position stock ------------------------------------------------------------------
# On the game's own buffer tube: its M16 has one (centre x -0.0004, y 0.0698, r 13.5 mm, from the castle nut at
# z -0.119 back to -0.2653, NOTES 2026-12-24), so the housing is round that and no second tube is drawn over it. What's
# added on it: the castle nut's notched ring, the tube's rail with its position holes under it. The stock itself off
# the user's side-on photo (204 x 192 px) at 1.026 mm a px (their size: 2026-11-22, 10% smaller 2026-12-04)
S16, Z16, TUBE_X, TUBE_Y, TUBE_R = 0.0010260, -0.1722, -0.0004, 0.0698, 0.0135
def p16(px, py): return (Z16 - (193 - px) * S16, TUBE_Y - (py - 52.5) * S16)

def m16():
    m = Parts()
    X = TUBE_X
    def circle(r, z, n=28): return [(X + r * math.cos(2 * math.pi * k / n), TUBE_Y + r * math.sin(2 * math.pi * k / n), z) for k in range(n)]
    axis = lambda z: (lambda s: (X, TUBE_Y, z))
    # the castle nut: a ring over the game's plain one, its spanner notches cut round it
    m.cur = 1
    nut = []
    for k in range(8):
        for da, r in ((-15.5, 0.0184), (15.5, 0.0184), (16.5, 0.0174), (28.5, 0.0174)):
            a = math.radians(45 * k + da)
            nut.append((X + r * math.cos(a), TUBE_Y + r * math.sin(a)))
    plate(m, nut, 0.0045, 0.0005, place=lambda u, v, x: (u, v, -0.1140 + x))
    # the tube's rail and its position holes (the ones between the nut and the stock)
    rail = fillet([(-0.1185, -0.0048), (-0.1185, 0.0048), (-0.1800, 0.0048), (-0.1800, -0.0048)], 0.0004, 1)
    holes = [([(-0.1300 - 0.0190 * k + 0.0030 * math.cos(math.radians(a)), 0.0030 * math.sin(math.radians(a)))
               for a in range(0, 360, 36)], 0.0022, 3) for k in range(3)]
    plate(m, rail, 0.0030, 0.0005, pockets=holes, sides=(-1,),
          place=lambda u, v, x: (X + v, TUBE_Y - TUBE_R - 0.0008 + x, u))
    # the housing round the tube (py 33..72), three rows of five windows let into each side: a grid round it, each
    # window's floor 2 mm in, its walls leaning
    m.cur = 0
    R, DEEP, LEAN = 0.0200, 0.0020, 0.0006
    zf, zb = p16(188, 0)[0], p16(18, 0)[0]
    deg = lambda py: math.degrees(math.asin((52.5 - py) * S16 / R))
    rows = [(deg(66.5), deg(59.5)), (deg(56.5), deg(50.5)), (deg(47.5), deg(41.5))]
    cols = [p16(px, 0)[0] for px in (176, 149, 143, 116, 109, 86, 80, 54, 47, 24)]
    lean = math.degrees(LEAN / R)
    A = [(-90, 0), (-68, 0)]
    for lo, hi in rows: A += [(lo - lean, 0), (lo + lean, 1), (hi - lean, 1), (hi + lean, 0)]
    A += [(50, 0), (70, 0), (90, 0)]
    Zs = [(zf, 0)]
    for i in range(0, 10, 2): Zs += [(cols[i] + LEAN, 0), (cols[i] - LEAN, 1), (cols[i + 1] + LEAN, 1), (cols[i + 1] - LEAN, 0)]
    Zs += [(zb, 0)]
    def wall(side, a, z):
        r = R - DEEP * (a[1] and z[1])
        t = math.radians(a[0])
        return (X + side * r * math.cos(t), TUBE_Y + r * math.sin(t), z[0])
    for side in (1, -1):
        for i in range(len(A) - 1):
            for j in range(len(Zs) - 1):
                # (a run of the plain wall over or under the windows in one piece: no corners to shade)
                if not (A[i][1] or A[i + 1][1]) and not (A[i][0] >= rows[0][0] - 2 and A[i + 1][0] <= rows[2][1] + 2):
                    if j: continue
                    q = [wall(side, A[i], Zs[0]), wall(side, A[i + 1], Zs[0]), wall(side, A[i + 1], Zs[-1]), wall(side, A[i], Zs[-1])]
                else:
                    q = [wall(side, A[i], Zs[j]), wall(side, A[i + 1], Zs[j]), wall(side, A[i + 1], Zs[j + 1]), wall(side, A[i], Zs[j + 1])]
                mid = tuple(sum(p[k] for p in q) / 4 for k in range(3))
                m.face(q, (mid[0] - X, mid[1] - TUBE_Y, 0))
    # its front collar, a lip bevelled both ways, and the bore the tube goes into
    zc = p16(195, 0)[0]
    rr = [(0.0144, zc - 0.0060), (0.0144, zc), (0.0206, zc), (0.0216, zc - 0.0010), (0.0216, zf + 0.0008), (R - 0.0002, zf - 0.0006)]
    for (r0, z0), (r1, z1) in zip(rr, rr[1:]):
        a, b = circle(r0, z0), circle(r1, z1)
        for k in range(28):
            j = (k + 1) % 28
            o = (a[k][0] + a[j][0] - 2 * X, a[k][1] + a[j][1] - 2 * TUBE_Y)
            l = math.hypot(*o)
            m.face([a[k], a[j], b[j], b[k]], (o[0] / l * (z0 - z1), o[1] / l * (z0 - z1), r1 - r0))
    # the web under it, its outline off the photo: the sling slot through it, the lightening cut and the lever's
    # bed let into its sides; thicker toward the butt
    def W(q): return 0.0112 + (0.0160 - 0.0112) * min(max((Z16 - q[0]) / (188 * S16), 0.0), 1.0)
    P = lambda pts: [p16(*q[:2]) + tuple(v * S16 for v in q[2:]) for q in pts]
    web = fillet(P([(190, 60), (190, 74, 2), (161, 76, 3), (153, 83, 4), (152, 100, 3), (112, 101, 6), (78, 105, 8), (62, 111, 9),
                    (50, 119, 9), (40, 129, 9), (33, 140, 9), (28, 152, 6), (26, 158), (18, 158), (18, 60)]), 0.0, 3)
    slot = fillet(P([(27.5, 78), (64, 78), (64, 85), (27.5, 85)]), 0.0032, 4)
    cut = fillet(P([(30, 93), (74, 93), (76, 98), (62, 104), (48, 113), (38, 124), (30, 134)]), 0.0024, 2)
    bed = fillet(P([(82, 82), (146, 82), (146, 95), (82, 95)]), 0.0020, 2)
    plate(m, web, W, 0.0014, [slot], [(cut, 0.0018, None), (bed, 0.0010, None)])
    # the release lever along the web's underside: its bar, its back end the tab hanging down, on its pin
    lever = fillet(P([(150, 96), (150, 105, 3), (112, 105, 4), (87, 121, 4), (83, 128, 1), (76, 128, 1.5), (75, 104), (110, 96)]), 0.0008, 2)
    plate(m, lever, 0.0062, 0.0009)
    m.cur = 1
    for sg in (1, -1):
        z, y = p16(131, 89)
        pin(m, z, y, 0.0034, sg * 0.0095, sg * (W((z, y)) + 0.0009))
        z, y = p16(97, 89)
        pin(m, z, y, 0.0022, sg * 0.0095, sg * (W((z, y)) + 0.0002), 0.0004, 10)
    # the butt (py 31..164, raked back to the top): a stadium seen from behind, its rims rounded, ribs across its face
    m.cur = 0
    PW, pt, pb = 0.0222, 31, 164
    top, bot = p16(0, pt)[1], p16(0, pb)[1]
    frac = lambda y: (top - y) / (top - bot)
    back = lambda y: p16(8 + 11 * frac(y), 0)[0]
    front = lambda y: p16(21 + 8 * frac(y), 0)[0]
    RC = 0.0170  # its corners'
    def stadium(d, n=6):
        w, r, pts = PW - d, RC - d, []
        for cx, cy, a0 in ((w - r, top - RC, 0), (-w + r, top - RC, 90), (-w + r, bot + RC, 180), (w - r, bot + RC, 270)):
            for i in range(n + 1):
                a = math.radians(a0 + 90 * i / n)
                pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
        return pts
    def ring(d, t): return [(x, y, front(y) + (back(y) - front(y)) * t) for x, y in stadium(d)]
    rings = [ring(0.0024, 0.0), ring(0.0007, 0.05), ring(0.0, 0.18), ring(0.0, 0.80), ring(0.0008, 0.94), ring(0.0024, 1.0)]
    turned(m, rings, lambda s: (0, (top + bot) / 2, p16(19, 0)[0]))
    m.face(rings[0], (0, 0, 1))
    m.cur = 2
    m.face(rings[-1], (0, 0, -1))
    def half(y):
        d = max(top - RC - y, 0) and 0
        k = max(y - (top - RC), (bot + RC) - y, 0.0)
        return PW - RC + math.sqrt(max(RC * RC - k * k, 0.0)) - 0.0040
    pitch = (top - bot - 0.012) / 15
    ribs(m, [(bot + 0.006 + pitch * k + 0.0014, bot + 0.006 + pitch * (k + 1) - 0.0014) for k in range(15)], back, half, 0.0014, 0.0009)
    # the sling loop (user): a rectangle of rod across the stock, hanging from a block at the toe
    m.cur = 1
    z0, y0 = p16(21, 165)
    z1, y1 = p16(31, 156)
    plate(m, fillet([(z0, y0), (z1, y0), (z1, y1), (z0, y1)], 0.0012, 2), 0.0075, 0.0008)
    lz, lt, lb = p16(26, 0)[0], p16(0, 163)[1], p16(0, 177)[1]
    pts = rrect(0.0140, (lt - lb) / 2, 0.0034, 3)
    N = len(pts)
    loop = []
    for i, (u, v) in enumerate(pts):
        a, b = pts[i - 1], pts[(i + 1) % N]
        t = norm((b[0] - a[0], b[1] - a[1], 0))
        nn = (t[1], -t[0])
        loop.append([(u + nn[0] * 0.0016 * math.cos(math.radians(c)), (lt + lb) / 2 + v + nn[1] * 0.0016 * math.cos(math.radians(c)),
                      lz + 0.0016 * math.sin(math.radians(c))) for c in range(0, 360, 60)])
    for i in range(N):
        a, b = loop[i], loop[(i + 1) % N]
        c = tuple(sum(p[k] for p in a + b) / 12 for k in range(3))
        for k in range(6):
            j = (k + 1) % 6
            q = [a[k], a[j], b[j], b[k]]
            m.face(q, sub(tuple(sum(p[i2] for p in q) / 4 for i2 in range(3)), c))
    return m.finish()

# ---- the M249: its fixed stock ------------------------------------------------------------------------------
# traced off the user's side-on photo (968 x 729 px), scaled so its mounting flange (py 85..350) is the receiver's
# back end in the mesh (z -0.144, y 0.039..0.105, 4.4 cm wide; the user: the old one stood proud of it all round):
# 0.249 mm a px, the stock 20 cm long, as the whole gun's photo has it (3 times the flange's height). A flange, a slim
# wrist, the comb rising to a flat top with the cheek rest bevelled in above a crease, the underside dropping in a
# rounded chin to the butt, a rubber pad ridged across its face, the sling swivel on its top
S249 = 0.066 / 265
def p2m(px, py): return (-0.144 - (px - 110) * S249, 0.105 - (py - 85) * S249)

def m249():
    m = Mesh()
    top = [(120, 92), (160, 110), (200, 145), (250, 178), (300, 190), (350, 198), (400, 205), (450, 210), (500, 212),
           (530, 208), (560, 190), (580, 165), (600, 142), (630, 126), (680, 115), (750, 108), (855, 104)]
    bot = [(120, 345), (150, 340), (200, 336), (250, 334), (300, 338), (350, 345), (400, 352), (450, 362),
           (475, 375), (490, 398), (492, 430), (492, 460), (500, 482), (520, 492), (600, 494), (855, 494)]
    wid = [(120, 0.0215), (170, 0.0190), (300, 0.0155), (450, 0.0160), (600, 0.0185), (750, 0.0205), (855, 0.0210)]
    crease = [(560, 192), (650, 228), (745, 262), (855, 268)]  # the cheek rest's lower edge, bevelled in above it
    N = 40

    def ring(yt, yb, w, z, e=0.5, bevel=None):
        yc, h = (yt + yb) / 2, (yt - yb) / 2
        pts = []
        for k in range(N):
            t = 2 * math.pi * k / N
            c, s = math.cos(t), math.sin(t)
            x, y = w * math.copysign(abs(c) ** e, c), yc + h * math.copysign(abs(s) ** e, s)
            if bevel is not None and y > bevel:
                x *= 1 - 0.28 * ((y - bevel) / max(yt - bevel, 1e-6)) ** 1.5
            pts.append((x, y, z))
        return pts

    rings = []
    for px in range(120, 856, 8):
        yt = p2m(0, smooth_table(top, px))[1]
        yb = p2m(0, smooth_table(bot, px))[1]
        bev = None
        if px >= 560:
            fade = min((px - 560) / 40, 1.0)
            bev = yt - (yt - p2m(0, lerp_table(crease, px))[1]) * fade
        rings.append(ring(yt, yb, lerp_table(wid, px), p2m(px, 0)[0], bevel=bev))
    loft(m, rings)
    # the flange on the receiver's back: a plate the receiver's size, squarer, 5 mm thick
    ft, fb = p2m(0, 85)[1], p2m(0, 350)[1]
    loft(m, [ring(ft, fb, 0.0225, p2m(100, 0)[0], 0.3), ring(ft, fb, 0.0225, p2m(122, 0)[0], 0.3)])
    # the rubber butt pad, a little proud of the stock, ridges across its face
    pt, pb = p2m(0, 96)[1], p2m(0, 497)[1]
    zp0, zp1 = p2m(855, 0)[0], p2m(897, 0)[0]
    loft(m, [ring(pt, pb, 0.0225, zp0), ring(pt, pb, 0.0225, zp1)])
    for k in range(16):
        y = p2m(0, 150 + k * 21)[1]
        box(m, -0.018, 0.018, y - 0.0012, y + 0.0012, zp1 - 0.0015, zp1 + 0.0004)
    # the sling swivel on the pad's top: a plate and its ring
    zs, ys = p2m(860, 72)
    box(m, -0.003, 0.003, pt - 0.001, ys + 0.002, zs - 0.004, zs + 0.004)
    loop = [(0.0, ys + 0.0028 * math.sin(math.radians(a)), zs + 0.0028 * math.cos(math.radians(a))) for a in range(0, 360, 20)]
    sweep(m, loop, [(0.0012 * math.cos(math.radians(a)), 0.0012 * math.sin(math.radians(a))) for a in range(0, 360, 45)],
          closed=True)
    return m

# ---- texture layout: every triangle its own cell in a texture of the stock's own (user: shadows and darkened
# edges painted on, as the game's guns have), so each texel can be shaded on its own. The game fills it at run time
# (vr_gun.cpp VrStockBake): the receiver patch tiled over each triangle at its point on the stock (its st, metres
# on the plane square to the triangle's main axis), darkened by how much of the stock is near and in front of it
# and by nearness to a sharp edge (the edges marked here). No texel of the game's is in here
ATLAS_W = 1024
ATLAS_PX_PER_M = 600.0
PAD = 2

def atlas(m, ATLAS_W=ATLAS_W, ATLAS_PX_PER_M=ATLAS_PX_PER_M):
    """m's triangles unshared, each with its cell: per corner position, normal, atlas uv (0..1), st; per triangle
    its sharp edges (bit k: corners k, k+1), and its material and bone when m has them"""
    def key(p): return tuple(round(c, 5) for c in p)
    fn = []
    for a, b, c in m.t:
        n = cross(sub(m.p[b], m.p[a]), sub(m.p[c], m.p[a]))
        l = math.sqrt(dot(n, n))
        fn.append(tuple(x / l for x in n) if l > 1e-12 else (0.0, 0.0, 0.0))
    edges = {}
    for i, (a, b, c) in enumerate(m.t):
        for u, v in ((a, b), (b, c), (c, a)):
            edges.setdefault(tuple(sorted((key(m.p[u]), key(m.p[v])))), []).append(i)
    cells = []
    for i, (a, b, c) in enumerate(m.t):
        p0, p1, p2 = m.p[a], m.p[b], m.p[c]
        e1 = sub(p1, p0)
        l1 = math.sqrt(dot(e1, e1)) or 1e-9
        x = tuple(v / l1 for v in e1)
        y = cross(fn[i], x)
        q = [(0.0, 0.0), (l1, 0.0), (dot(sub(p2, p0), x), dot(sub(p2, p0), y))]
        if q[2][1] < 0: q = [(u, -v) for u, v in q]
        x0 = min(u for u, v in q)
        q = [(u - x0, v) for u, v in q]
        w = max(1, math.ceil(max(u for u, v in q) * ATLAS_PX_PER_M)) + 2 * PAD
        h = max(1, math.ceil(max(v for u, v in q) * ATLAS_PX_PER_M)) + 2 * PAD
        cells.append([i, w, h, q])
    # shelf packing, tallest first
    order = sorted(range(len(cells)), key=lambda k: -cells[k][2])
    cx = cy = row = 0
    place = {}
    for k in order:
        i, w, h, q = cells[k]
        if cx + w > ATLAS_W: cx, cy, row = 0, cy + row, 0
        place[i] = (cx, cy)
        cx += w
        row = max(row, h)
    H = cy + row
    H = 1 << max(0, (H - 1).bit_length())  # a power of two
    out = Mesh()
    out.uv, out.st, out.edge = [], [], []
    for i, (a, b, c) in enumerate(m.t):
        ox, oy = place[i]
        q = cells[i][3]
        n = fn[i]
        ax = max(range(3), key=lambda k: abs(n[k]))
        bits = 0
        for k, (u, v) in enumerate(((a, b), (b, c), (c, a))):
            others = [j for j in edges[tuple(sorted((key(m.p[u]), key(m.p[v]))))] if j != i]
            if not others or min(dot(fn[i], fn[j]) for j in others) < math.cos(math.radians(35)):
                bits |= 1 << k
        out.edge.append(bits)
        tri = []
        for k, vi in enumerate((a, b, c)):
            p = m.p[vi]
            tri.append(out.add(p, m.n[vi]))
            out.uv.append(((ox + PAD + q[k][0] * ATLAS_PX_PER_M) / ATLAS_W, (oy + PAD + q[k][1] * ATLAS_PX_PER_M) / H))
            out.st.append({0: (p[2], p[1]), 1: (p[2], p[0]), 2: (p[0], p[1])}[ax])
        out.t.append(tuple(tri))
    out.atlas = (ATLAS_W, H)
    out.ppm = ATLAS_PX_PER_M
    if hasattr(m, 'mat'): out.mat = m.mat
    if hasattr(m, 'bone'): out.bone = m.bone
    return out

def charts(m, W, ppm, pad=3):
    """a Parts mesh's own unwrap (the M16's, the G36C's): faces joined into charts while they look the same way, each
    laid flat once at ppm texels a metre and packed: no texel shared, no cell a triangle, few seams. The paint comes
    from the point on the gun (stock_bake.h), so a seam doesn't show and nothing stretches"""
    fn = [norm(cross(sub(m.p[b], m.p[a]), sub(m.p[c], m.p[a]))) for a, b, c in m.t]
    area = [math.sqrt(sum(v * v for v in cross(sub(m.p[b], m.p[a]), sub(m.p[c], m.p[a])))) for a, b, c in m.t]
    key = lambda p: tuple(round(v * 2e5) for v in p)
    sides = {}
    for i, t in enumerate(m.t):
        for k in range(3): sides.setdefault(tuple(sorted((key(m.p[t[k]]), key(m.p[t[(k + 1) % 3]])))), []).append(i)
    near = [[] for _ in m.t]
    for f in sides.values():
        for i in f: near[i] += [j for j in f if j != i]
    done, groups = [False] * len(m.t), []
    for seed in sorted(range(len(m.t)), key=lambda i: -area[i]):
        if done[seed]: continue
        n, group, todo = fn[seed], [], [seed]
        done[seed] = True
        while todo:
            i = todo.pop()
            group.append(i)
            for j in near[i]:
                if not done[j] and m.mat[j] == m.mat[seed] and dot(fn[j], n) > 0.42:
                    done[j] = True
                    todo.append(j)
        groups.append((n, group))
    out = Parts()
    out.uv, out.t, out.mat, out.edges = [], [None] * len(m.t), m.mat, m.edges
    boxes = []
    for n, group in groups:
        ref = (0.0, 0.0, 1.0) if abs(n[2]) < 0.8 else (1.0, 0.0, 0.0)
        v = norm(cross(n, ref))
        u = cross(v, n)
        ids = sorted({i for t in group for i in m.t[t]})
        q = {i: (dot(m.p[i], u) * ppm, dot(m.p[i], v) * ppm) for i in ids}
        x0, y0 = min(a for a, b in q.values()), min(b for a, b in q.values())
        w, h = max(a for a, b in q.values()) - x0, max(b for a, b in q.values()) - y0
        flip = h > w
        q = {i: ((b - y0, a - x0) if flip else (a - x0, b - y0)) for i, (a, b) in q.items()}
        if flip: w, h = h, w
        boxes.append((math.ceil(w) + 2 * pad, math.ceil(h) + 2 * pad, group, q))
    # packed under a skyline, tallest first
    sky = [(0, 0, W)]  # (x, y, width)
    place, H = {}, 0
    for k in sorted(range(len(boxes)), key=lambda k: (-boxes[k][1], -boxes[k][0])):
        w, h = boxes[k][:2]
        best = None
        for i, (x, _, _) in enumerate(sky):
            if x + w > W: break
            y, j = 0, i
            while j < len(sky) and sky[j][0] < x + w:
                y = max(y, sky[j][1])
                j += 1
            if best is None or (y, x) < best: best = (y, x)
        y, x = best
        place[k] = (x, y)
        H = max(H, y + h)
        new = []
        for sx, sy, sw in sky:
            if sx + sw <= x or sx >= x + w: new.append((sx, sy, sw))
            else:
                if sx < x: new.append((sx, sy, x - sx))
                if sx + sw > x + w: new.append((x + w, sy, sx + sw - x - w))
        sky = sorted(new + [(x, y + h, w)])
    H = (H + 15) // 16 * 16
    for k, (w, h, group, q) in enumerate(boxes):
        ox, oy = place[k]
        new = {}
        for i, (a, b) in q.items():
            new[i] = out.add(m.p[i], m.n[i])
            out.uv.append(((ox + pad + a) / W, (oy + pad + b) / H))
        for t in group: out.t[t] = tuple(new[i] for i in m.t[t])
    out.atlas, out.ppm = (W, H), ppm
    return out

# ---- output ------------------------------------------------------------------------------------------------
def emit_parts(name, m, out):
    """a charts() mesh: corners (position, normal, uv), triangles and their materials, the edges to wear"""
    out.append('constexpr uint32_t k%sAtlas[] = {%d, %d};' % (name, m.atlas[0], m.atlas[1]))
    out.append('constexpr float k%sPxPerM = %.1ff;' % (name, m.ppm))
    for what, rows, form in (('Pos', m.p, '%.5ff, %.5ff, %.5ff'), ('Nrm', m.n, '%.4ff, %.4ff, %.4ff'),
                             ('Uv', m.uv, '%.6ff, %.6ff')):
        out.append('constexpr float k%s%s[] = {' % (name, what))
        out.append(',\n'.join('    ' + form % tuple(r) for r in rows) + '};')
    # each edge: its two ends, then 1 (sticks out: worn) or 0 (a crease: dirt)
    out.append('constexpr float k%sEdge[] = {' % name)
    out.append(',\n'.join('    %.5ff, %.5ff, %.5ff, %.5ff, %.5ff, %.5ff, %d' % (*a, *b, k) for a, b, k in m.edges) + '};')
    out.append('constexpr uint8_t k%sMat[] = {' % name)
    out.append(',\n'.join('    ' + ', '.join(str(e) for e in m.mat[k:k + 32]) for k in range(0, len(m.mat), 32)) + '};')
    out.append('constexpr uint16_t k%sIdx[] = {' % name)
    out.append(',\n'.join('    %d, %d, %d' % t for t in m.t) + '};')

def emit(name, m, out):
    out.append('constexpr uint32_t k%sAtlas[] = {%d, %d};' % (name, m.atlas[0], m.atlas[1]))
    out.append('constexpr float k%sPos[] = {' % name)
    out.append(',\n'.join('    %.5ff, %.5ff, %.5ff' % p for p in m.p) + '};')
    out.append('constexpr float k%sNrm[] = {' % name)
    out.append(',\n'.join('    %.4ff, %.4ff, %.4ff' % n for n in m.n) + '};')
    out.append('constexpr float k%sUv[] = {' % name)
    out.append(',\n'.join('    %.6ff, %.6ff' % uv for uv in m.uv) + '};')
    out.append('constexpr float k%sSt[] = {' % name)
    out.append(',\n'.join('    %.5ff, %.5ff' % st for st in m.st) + '};')
    out.append('constexpr uint8_t k%sEdge[] = {' % name)
    out.append(',\n'.join('    ' + ', '.join(str(e) for e in m.edge[k:k + 32]) for k in range(0, len(m.edge), 32)) + '};')
    if hasattr(m, 'mat'):
        out.append('constexpr float k%sPxPerM = %.1ff;' % (name, m.ppm))
        for what, arr in (('Mat', m.mat), ('Bone', getattr(m, 'bone', None))):
            if arr is None: continue
            out.append('constexpr uint8_t k%s%s[] = {' % (name, what))
            out.append(',\n'.join('    ' + ', '.join(str(e) for e in arr[k:k + 32]) for k in range(0, len(arr), 32)) + '};')
    out.append('constexpr uint16_t k%sIdx[] = {' % name)
    flat = [i for t in m.t for i in t]
    out.append(',\n'.join('    ' + ', '.join(str(i) for i in flat[k:k + 18]) for k in range(0, len(flat), 18)) + '};')

# ---- preview: a z-buffered, shaded render ----------------------------------------------------------------
def png(path, w, h, px):
    raw = b''.join(b'\x00' + bytes(px[y * w * 3:(y + 1) * w * 3]) for y in range(h))
    ch = lambda t, c: struct.pack('>I', len(c)) + t + c + struct.pack('>I', zlib.crc32(t + c) & 0xffffffff)
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
                           ch(b'IDAT', zlib.compress(raw)) + ch(b'IEND', b''))

def render(m, path, yaw, pitch, w=640, h=420):
    cy, sy, cp, sp = math.cos(yaw), math.sin(yaw), math.cos(pitch), math.sin(pitch)
    def view(p):  # turn about y, then x
        x, y, z = p
        x, z = x * cy + z * sy, -x * sy + z * cy
        y, z = y * cp - z * sp, y * sp + z * cp
        return x, y, z
    vp = [view(p) for p in m.p]
    vn = [view(n) for n in m.n]
    xs = [p[0] for p in vp]; ys = [p[1] for p in vp]
    sc = min((w - 40) / (max(xs) - min(xs)), (h - 40) / (max(ys) - min(ys)))
    ox, oy = (w - (max(xs) - min(xs)) * sc) / 2 - min(xs) * sc, (h + (max(ys) - min(ys)) * sc) / 2 + min(ys) * sc
    scr = [(ox + p[0] * sc, oy - p[1] * sc, p[2]) for p in vp]
    zb = [-1e9] * (w * h)
    px = bytearray([235] * (w * h * 3))
    light = norm((0.4, 0.7, 0.6))
    for a, b, c in m.t:
        A, B, C = scr[a], scr[b], scr[c]
        x0, x1 = int(max(min(A[0], B[0], C[0]), 0)), int(min(max(A[0], B[0], C[0]) + 1, w - 1))
        y0, y1 = int(max(min(A[1], B[1], C[1]), 0)), int(min(max(A[1], B[1], C[1]) + 1, h - 1))
        den = (B[1] - C[1]) * (A[0] - C[0]) + (C[0] - B[0]) * (A[1] - C[1])
        if abs(den) < 1e-9: continue
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                l0 = ((B[1] - C[1]) * (x - C[0]) + (C[0] - B[0]) * (y - C[1])) / den
                l1 = ((C[1] - A[1]) * (x - C[0]) + (A[0] - C[0]) * (y - C[1])) / den
                l2 = 1 - l0 - l1
                if l0 < 0 or l1 < 0 or l2 < 0: continue
                z = l0 * A[2] + l1 * B[2] + l2 * C[2]
                i = y * w + x
                if z <= zb[i]: continue
                zb[i] = z
                n = norm(tuple(l0 * vn[a][k] + l1 * vn[b][k] + l2 * vn[c][k] for k in range(3)))
                d = abs(dot(n, light))
                v = int(25 + 200 * d)
                px[i * 3:i * 3 + 3] = bytes((v, v, v))
    png(path, w, h, px)

if __name__ == '__main__':
    here = os.path.dirname(os.path.abspath(__file__))
    # the M249's para stock (tools/m249stock.py; -I keeps this folder off the path)
    sys.path.insert(0, here)
    import m249stock, g36stock
    meshes = {'M16Stock': m16(), 'M249Stock': m249stock.stock(), 'G36Stock': g36stock.stock()}
    previews = dict(meshes)
    meshes = {name: charts(m, 1024, 1500.0) if hasattr(m, 'edges') else atlas(m) for name, m in meshes.items()}
    out = ['// generated by tools/stocks.py (the vr buttstocks, lofted from the user\'s photos): do not edit by hand',
           '#pragma once', '#include <cstdint>', '', 'namespace game {']
    for name, m in meshes.items():
        (emit_parts if hasattr(m, 'edges') else emit)(name, m, out)
        print(name, len(m.p), 'vertices', len(m.t), 'triangles, atlas', m.atlas)
        assert len(m.p) < 65536
    out += ['}  // namespace game', '']
    args = sys.argv[1:]
    dest = os.path.join(here, '..', 'src', 'game', 'vr_stocks.h')
    if args[:1] == ['--out']: dest, args = args[1], args[2:]
    os.makedirs(os.path.dirname(os.path.abspath(dest)), exist_ok=True)
    open(dest, 'w', newline='\n').write('\n'.join(out))
    # the game's own M249's (weapons.cpp): its vertices as that model has them, 24 bytes: place, packed normal, texel
    verts, tris = m249stock.world()
    q = lambda v, b: int(round(max(-1.0, min(1.0, v)) * ((1 << (b - 1)) - 1))) & ((1 << b) - 1)
    w = ['// generated by tools/stocks.py: do not edit by hand', '#pragma once', '#include <cstdint>', '', 'namespace game {',
         'struct WorldStockVertex { float p[3]; uint32_t n; float uv[2]; };', 'constexpr WorldStockVertex kM249WorldStock[] = {']
    w += ['    {{%.5ff, %.5ff, %.5ff}, 0x%08Xu, {%.5ff, %.5ff}},' % (*p, q(n[0], 11) | q(n[1], 11) << 11 | q(n[2], 10) << 22, *uv) for p, n, uv in verts]
    w += ['};', 'constexpr uint16_t kM249WorldStockIdx[] = {']
    w += ['    %d, %d, %d,' % tuple(t) for t in tris] + ['};', '}  // namespace game', '']
    open(os.path.join(os.path.dirname(os.path.abspath(dest)), 'vr_world_stock.h'), 'w', newline='\n').write('\n'.join(w))
    print('M249 world stock', len(verts), 'vertices', len(tris), 'triangles')
    if args:
        for name, m in previews.items():
            render(m, os.path.join(args[0], name + '_side.png'), math.radians(90), 0)
            render(m, os.path.join(args[0], name + '_34.png'), math.radians(55), math.radians(-20))
