# range_models.py --out <header>: the shooting range's meshes (src/game/range_objects.cpp, native/range_draw.inc), made
# here from numbers alone: no game data, no pictures. Steel silhouettes on a post (the user's photos of AR500 plates
# for the shape), bottles and cans turned on a lathe, a glass pane in a wooden frame, and the shards of both.
# metres, y up, +z toward the shooter. A vertex: place, normal, colour, and what it's made of (gloss, metal, tint,
# grain: how much of the instance's colour it takes, how mottled it is); u, v only for the game's own (range_extra.h).
# Wood is the game's own (range_draw.inc): its colour's alpha 0.5 says so, the colour only shades it, and its material is (gloss, the way its grain runs, 0, where on the texture its board was cut)
import argparse
import math
import random

VERTS, IDX, MESHES, SEEN = [], [], [], {}
PLATE = []


def s8(v):
    return int(round(max(-1.0, min(1.0, v)) * 127)) & 0xFF


def u8(v):
    return int(round(max(0.0, min(1.0, v)) * 255))


class Mesh:
    def __init__(self, name):
        self.name, self.tris = name, []

    def tri(self, a, b, c, na, nb, nc, col, mat):
        self.tris.append(((a, na), (b, nb), (c, nc), col, mat))

    def flat(self, pts, col, mat, n=None):
        # a convex polygon, one normal
        a, b, c = pts[0], pts[1], pts[2]
        if n is None:
            u, v = [b[i] - a[i] for i in range(3)], [c[i] - a[i] for i in range(3)]
            n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
            k = math.sqrt(sum(x * x for x in n)) or 1
            n = tuple(x / k for x in n)
        for i in range(1, len(pts) - 1):
            self.tri(pts[0], pts[i], pts[i + 1], n, n, n, col, mat)

    def box(self, x0, x1, y0, y1, z0, z1, col, mat):
        p = lambda x, y, z: (x, y, z)
        self.flat([p(x0, y0, z1), p(x1, y0, z1), p(x1, y1, z1), p(x0, y1, z1)], col, mat)
        self.flat([p(x1, y0, z0), p(x0, y0, z0), p(x0, y1, z0), p(x1, y1, z0)], col, mat)
        self.flat([p(x1, y0, z1), p(x1, y0, z0), p(x1, y1, z0), p(x1, y1, z1)], col, mat)
        self.flat([p(x0, y0, z0), p(x0, y0, z1), p(x0, y1, z1), p(x0, y1, z0)], col, mat)
        self.flat([p(x0, y1, z1), p(x1, y1, z1), p(x1, y1, z0), p(x0, y1, z0)], col, mat)
        self.flat([p(x0, y0, z0), p(x1, y0, z0), p(x1, y0, z1), p(x0, y0, z1)], col, mat)

    def wood(self, x0, x1, y0, y1, z0, z1, shade=0.85):
        # a board: the grain along its longest side, cut from a place of its own
        size = (x1 - x0, y1 - y0, z1 - z0)
        self.cut = getattr(self, "cut", 0) + 1
        self.box(x0, x1, y0, y1, z0, z1, (shade, shade, shade, 0.5),
                 (0.1, size.index(max(size)) / 2, 0, (self.cut * 0.381966) % 1))

    def lathe(self, prof, seg, col_of, a0=0.0, a1=2 * math.pi, origin=(0, 0, 0)):
        # prof: (radius, height) going up; smooth round, each band's own slope; col_of(i) -> (colour, material)
        for i in range(len(prof) - 1):
            (r0, y0), (r1, y1) = prof[i], prof[i + 1]
            k = math.hypot(r1 - r0, y1 - y0)
            if k < 1e-9:
                continue
            nr, ny = (y1 - y0) / k, (r0 - r1) / k
            col, mat = col_of(i)
            for j in range(seg):
                t0, t1 = a0 + (a1 - a0) * j / seg, a0 + (a1 - a0) * (j + 1) / seg
                q = lambda r, y, t: (r * math.sin(t) - origin[0], y - origin[1], r * math.cos(t) - origin[2])
                n = lambda t: (nr * math.sin(t), ny, nr * math.cos(t))
                if r0 > 1e-6:
                    self.tri(q(r0, y0, t0), q(r0, y0, t1), q(r1, y1, t1), n(t0), n(t1), n(t1), col, mat)
                if r1 > 1e-6:
                    self.tri(q(r0, y0, t0), q(r1, y1, t1), q(r1, y1, t0), n(t0), n(t1), n(t0), col, mat)

    def done(self):
        first = len(IDX)
        for a, b, c, col, mat in self.tris:
            for p, n in (a, b, c):
                key = (tuple(round(v, 5) for v in p), tuple(s8(v) for v in n), tuple(u8(v) for v in col),
                       tuple(u8(v) for v in mat))
                if key not in SEEN:
                    SEEN[key] = len(VERTS)
                    VERTS.append(key)
                IDX.append(SEEN[key])
        MESHES.append((self.name, first, len(IDX) - first))


STEEL = (0.50, 0.485, 0.46, 1)  # (lighter than bare steel: seen against the wrecks 25 m off)
EDGE = (0.47, 0.46, 0.45, 1)
M_STEEL = (0.35, 0.7, 0, 0.6)
GALV = (0.60, 0.62, 0.63, 1)
M_GALV = (0.45, 0.8, 0, 0.5)
DARK = (0.10, 0.10, 0.10, 1)
M_DULL = (0.05, 0, 0, 0)
BLACK = (0.17, 0.17, 0.18, 1)
M_PAINT = (0.3, 0.1, 0, 0.3)

# ---- the steel plate: half its outline from the top down (metres off its hanging bolt at the origin), 61 cm tall and
# 44 wide, 9.5 mm thick: the head with rounded corners, a fillet at the neck, cut shoulders, a slight taper, cut corners
T = 0.0095 / 2
half = [(0.070, 0.214), (0.0785, 0.211), (0.0815, 0.203), (0.0815, 0.066), (0.0835, 0.0575), (0.090, 0.0525),
        (0.171, 0.0525), (0.177, 0.050), (0.2185, -0.018), (0.220, -0.026), (0.208, -0.300), (0.205, -0.309),
        (0.146, -0.394), (0.138, -0.398)]
PLATE = half + [(-x, y) for x, y in reversed(half)]


def plate(name, k):
    m = Mesh(name)
    b = 0.0012  # the cut edge's bevel
    n = len(PLATE)
    area = [(x * k, y * k) for x, y in PLATE]
    inner = []
    for i in range(n):
        (px, py), (x, y), (qx, qy) = area[i - 1], area[i], area[(i + 1) % n]
        # inward off both edges
        e0, e1 = (x - px, y - py), (qx - x, qy - y)
        l0, l1 = math.hypot(*e0), math.hypot(*e1)
        nx, ny = -(e0[1] / l0 + e1[1] / l1), (e0[0] / l0 + e1[0] / l1)
        l = math.hypot(nx, ny) or 1
        nx, ny = nx / l, ny / l
        if (x + nx * 1e-3) ** 2 + (y + 0.09 * k + ny * 1e-3) ** 2 > x * x + (y + 0.09 * k) ** 2 and abs(y - 0.055 * k) > 0.02 * k:
            nx, ny = -nx, -ny
        inner.append((x + nx * b, y + ny * b))
    # the faces in level strips, right half's points against the left's
    h = n // 2
    for z, d in ((T, 1), (-T, -1)):
        for i in range(h - 1):
            a, c = inner[i], inner[i + 1]
            p = [(-a[0], a[1], z), (-c[0], c[1], z), (c[0], c[1], z), (a[0], a[1], z)]
            m.flat(p if d > 0 else p[::-1], STEEL, M_STEEL, (0, 0, d))
    for i in range(n):
        j = (i + 1) % n
        (x0, y0), (x1, y1), (u0, v0), (u1, v1) = area[i], area[j], inner[i], inner[j]
        l = math.hypot(x1 - x0, y1 - y0)
        o = (-(y1 - y0) / l, (x1 - x0) / l)
        mx, my = (x0 + x1) / 2, (y0 + y1) / 2 + 0.09 * k
        if o[0] * mx + o[1] * my < 0 and not (0.05 * k < (y0 + y1) / 2 < 0.07 * k):
            o = (-o[0], -o[1])
        if 0.05 * k < (y0 + y1) / 2 < 0.07 * k:  # (the neck's fillet, the shoulders: out is up or away)
            o = (abs(o[0]) * (1 if mx > 0 else -1), abs(o[1]))
        m.flat([(x0, y0, T - b), (x1, y1, T - b), (x1, y1, b - T), (x0, y0, b - T)], EDGE, M_STEEL, (o[0], o[1], 0))
        r = 0.7071
        m.flat([(u0, v0, T), (u1, v1, T), (x1, y1, T - b), (x0, y0, T - b)], EDGE, M_STEEL, (o[0] * r, o[1] * r, r))
        m.flat([(u0, v0, -T), (u1, v1, -T), (x1, y1, b - T), (x0, y0, b - T)], EDGE, M_STEEL, (o[0] * r, o[1] * r, -r))
    # the carriage bolt's round head
    R, seg = 0.0165, 12
    dome = [(R, T), (R * 0.97, T + 0.003), (R * 0.72, T + 0.0065), (R * 0.38, T + 0.0085), (0, T + 0.009)]
    for i in range(4):
        (r0, z0), (r1, z1) = dome[i], dome[i + 1]
        k2 = math.hypot(r1 - r0, z1 - z0)
        nr, nz = (z1 - z0) / k2, (r0 - r1) / k2
        for j in range(seg):
            a, c = 2 * math.pi * j / seg, 2 * math.pi * (j + 1) / seg
            q = lambda r, z, t: (r * math.cos(t), r * math.sin(t), z)
            nn = lambda t: (nr * math.cos(t), nr * math.sin(t), nz)
            m.tri(q(r0, z0, a), q(r0, z0, c), q(r1, z1, c), nn(a), nn(c), nn(c), GALV, M_GALV)
            if r1 > 0:
                m.tri(q(r0, z0, a), q(r1, z1, c), q(r1, z1, a), nn(a), nn(c), nn(a), GALV, M_GALV)
    m.done()


def stand(name, pivot, k):
    # the u-channel post on a foot plate, the bracket and its hook out to the plate; the post POST_BACK behind it
    m = Mesh(name)
    z, top = -0.12, pivot + 0.055
    w, d, t = 0.022, 0.022, 0.003
    m.box(-0.16, 0.16, 0, 0.008, z - 0.18, z + 0.14, BLACK, M_PAINT)
    for sx in (-1, 1):  # two gussets
        m.box(sx * 0.03 - 0.003, sx * 0.03 + 0.003, 0.008, 0.06, z - 0.05, z + 0.03, BLACK, M_PAINT)
    m.box(-w, w, 0.008, top, z + d - t, z + d, GALV, M_GALV)
    m.box(-w, -w + t, 0.008, top, z - d, z + d - t, GALV, M_GALV)
    m.box(w - t, w, 0.008, top, z - d, z + d - t, GALV, M_GALV)
    y = 0.10
    while y < top - 0.16:  # the row of holes
        f = z + d + 0.0004
        m.flat([(-0.005, y, f), (0.005, y, f), (0.005, y + 0.014, f), (-0.005, y + 0.014, f)], DARK, M_DULL, (0, 0, 1))
        y += 0.05
    m.box(-0.032, 0.032, top - 0.11, top + 0.012, z - 0.032, z + 0.034, STEEL, M_STEEL)
    m.box(-0.007, 0.007, pivot - 0.012, pivot + 0.012, z + 0.034, -T, STEEL, M_STEEL)
    m.done()


# ---- the bottle: 24.5 cm, its label a band of paper
GLASS = (0.55, 0.62, 0.55, 0.62)
M_GLASS = (0.95, 0, 1.0, 0)
PAPER = (0.80, 0.76, 0.64, 1)
M_PAPER = (0.1, 0, 0, 0.25)
BOTTLE = [(0.0, 0.004), (0.024, 0.0), (0.029, 0.002), (0.0305, 0.008), (0.0305, 0.145), (0.028, 0.163), (0.021, 0.182),
          (0.0155, 0.198), (0.0135, 0.215), (0.013, 0.232), (0.0148, 0.234), (0.0148, 0.245), (0.0105, 0.245)]
CAN = [(0.0, 0.004), (0.022, 0.003), (0.0245, 0.0), (0.0265, 0.001), (0.0325, 0.010), (0.033, 0.013), (0.033, 0.040),
       (0.033, 0.045), (0.033, 0.090), (0.033, 0.095), (0.033, 0.108), (0.0275, 0.119), (0.0275, 0.122), (0.0260, 0.122),
       (0.0245, 0.1175), (0.0, 0.1175)]
ALU = (0.74, 0.75, 0.77, 1)
M_ALU = (0.6, 0.9, 0, 0.1)
INK = (0.85, 0.85, 0.85, 1)
M_INK = (0.55, 0.3, 1.0, 0)
WHITE = (0.88, 0.87, 0.83, 1)
M_WHITE = (0.55, 0.3, 0, 0)

parts = []  # (kind 0 bottle 1 pane, centre)


def bottle():
    m = Mesh("Bottle")
    m.lathe(BOTTLE, 14, lambda i: (GLASS, M_GLASS))
    m.done()
    m = Mesh("BottleLabel")
    m.lathe([(0.0309, 0.050), (0.0309, 0.118)], 14, lambda i: (PAPER, M_PAPER))
    m.lathe([(0.0311, 0.056), (0.0311, 0.064)], 14, lambda i: (INK, (0.1, 0, 1.0, 0)))
    m.lathe([(0.0311, 0.104), (0.0311, 0.112)], 14, lambda i: (INK, (0.1, 0, 1.0, 0)))
    m.done()
    # its shards: the base, the body in two rows of four, the shoulder in three, the neck whole
    cuts = [(0, 3, 1), (3, 4, 4), (4, 7, 3), (7, 12, 1)]
    body = [(0.0305, 0.008), (0.0305, 0.075), (0.0305, 0.145)]
    rows = [(BOTTLE[0:4], 1), (body[0:2], 4), (body[1:3], 4), (BOTTLE[4:8], 3), (BOTTLE[7:], 1)]
    k = 0
    for prof, n in rows:
        for j in range(n):
            a0, a1 = 2 * math.pi * j / n, 2 * math.pi * (j + 1) / n
            mid, y = (a0 + a1) / 2, sum(p[1] for p in prof) / len(prof)
            r = 0 if n == 1 else sum(p[0] for p in prof) / len(prof) * 0.85
            c = (r * math.sin(mid), y, r * math.cos(mid))
            m = Mesh("BottleShard%d" % k)
            m.lathe(prof, 8 if n == 1 else 3, lambda i: (GLASS, M_GLASS), a0, a1, c)
            m.done()
            parts.append((0, c))
            k += 1
    return k


def can():
    m = Mesh("Can")
    def of(i):
        if 5 <= i <= 9:
            return (WHITE, M_WHITE) if i in (6, 8) else (INK, M_INK)
        return ALU, M_ALU
    m.lathe(CAN, 16, of)
    m.flat([(-0.006, 0.1178, 0.002), (0.006, 0.1178, 0.002), (0.005, 0.1178, 0.018), (-0.005, 0.1178, 0.018)], (0.5, 0.5, 0.52, 1), M_ALU, (0, 1, 0))
    m.done()


# ---- the pane: 50 x 70 cm of glass, its middle 1.25 m up, in a wooden frame on two feet
PW, PH, PY = 0.25, 0.35, 1.25
CLEAR = (0.62, 0.70, 0.69, 0.30)
M_CLEAR = (1.0, 0, 0, 0)


def pane():
    m = Mesh("PaneFrame")
    f = 0.045
    for sx in (-1, 1):
        a, b = sorted((sx * PW, sx * (PW + f)))
        m.wood(a, b, 0, PY + PH + f, -0.02, 0.02)
        m.wood(a, b, 0, 0.04, -0.20, 0.20)
    m.wood(-PW, PW, PY + PH, PY + PH + f, -0.02, 0.02)
    m.wood(-PW, PW, PY - PH - f, PY - PH, -0.02, 0.02)
    m.done()
    m = Mesh("Pane")
    z = 0.002
    c = [(-PW, PY - PH), (PW, PY - PH), (PW, PY + PH), (-PW, PY + PH)]
    m.flat([(x, y, z) for x, y in c], CLEAR, M_CLEAR, (0, 0, 1))
    m.done()
    # its shards: a crooked grid, some of its cells cut across
    rnd = random.Random(7)
    nx, ny = 4, 5
    g = [[(-PW + 2 * PW * i / nx + (rnd.uniform(-0.04, 0.04) if 0 < i < nx else 0),
           PY - PH + 2 * PH * j / ny + (rnd.uniform(-0.045, 0.045) if 0 < j < ny else 0)) for i in range(nx + 1)] for j in range(ny + 1)]
    k = 0
    for j in range(ny):
        for i in range(nx):
            q = [g[j][i], g[j][i + 1], g[j + 1][i + 1], g[j + 1][i]]
            polys = [q] if rnd.random() < 0.6 else [[q[0], q[1], q[2]], [q[0], q[2], q[3]]]
            for p in polys:
                cx, cy = sum(v[0] for v in p) / len(p), sum(v[1] for v in p) / len(p)
                m = Mesh("PaneShard%d" % k)
                m.flat([(x - cx, y - cy, 0) for x, y in p], CLEAR, M_CLEAR, (0, 0, 1))
                m.done()
                parts.append((1, (cx, cy, 0)))
                k += 1
    return k


# ---- the gun board: 6 x 1.5 m of planks on three posts, two pegs under each of its 18 guns (6 across 0.95 m apart, 3 up
# 0.42 m apart from 0.65 m), its face 3 cm ahead of its middle. And the firing line's bench, 1.8 x 0.6 m, its top 0.95 m up
BOARD_FACE, BENCH_TOP, BENCH_W, BENCH_D = 0.03, 0.95, 0.9, 0.3


def board():
    m = Mesh("Board")
    for i in range(8):
        y = 0.27 + i * 0.1875
        m.wood(-3, 3, y, y + 0.180, 0, BOARD_FACE, 1 if i % 2 else 0.88)
    for x in (-2.6, 0, 2.6):
        m.wood(x - 0.045, x + 0.045, 0, 1.72, -0.07, 0)
        m.wood(x - 0.045, x + 0.045, 0, 0.07, -0.42, 0.30)
    for c in range(6):
        for y in (0.65, 1.07, 1.49):
            for dx in (-0.11, 0.11):
                x, h = (c - 2.5) * 0.95 + dx, y - 0.045
                m.box(x - 0.007, x + 0.007, h - 0.014, h, BOARD_FACE, BOARD_FACE + 0.10, BLACK, M_PAINT)
                m.box(x - 0.007, x + 0.007, h, h + 0.022, BOARD_FACE + 0.088, BOARD_FACE + 0.10, BLACK, M_PAINT)
    m.done()


def bench():
    m = Mesh("Bench")
    for i in range(4):
        z = -BENCH_D + i * 0.15
        m.wood(-BENCH_W, BENCH_W, BENCH_TOP - 0.035, BENCH_TOP, z + 0.002, z + 0.148, 1 if i % 2 else 0.88)
    for sx in (-1, 1):
        for z in (-0.24, 0.24):
            m.wood(sx * 0.8 - 0.035, sx * 0.8 + 0.035, 0, BENCH_TOP - 0.035, z - 0.035, z + 0.035)
        m.wood(sx * 0.8 - 0.02, sx * 0.8 + 0.02, 0.20, 0.28, -0.205, 0.205)
    m.wood(-0.8, 0.8, 0.80, 0.90, 0.215, 0.24)
    m.wood(-0.8, 0.8, 0.20, 0.28, -0.02, 0.02)
    m.done()


def quad(name, mat):
    # a mark's square, its own place across it in the colour (the shader draws the splash)
    m = Mesh(name)
    for a, b, c in (((-1, -1), (1, -1), (1, 1)), ((-1, -1), (1, 1), (-1, 1))):
        n = (0, 0, 1)
        P = [(p[0], p[1], 0) for p in (a, b, c)]
        # (the corners' places are the vertices' own)
        m.tri(P[0], P[1], P[2], n, n, n, (1, 1, 1, 1), mat)
    m.done()


ap = argparse.ArgumentParser()
ap.add_argument("--out", required=True)
out = ap.parse_args().out
plate("Plate", 1.0)
plate("PlateSmall", 0.5)
stand("Stand", 1.35, 1.0)
stand("StandSmall", 1.20, 0.5)
nb = bottle()
can()
np = pane()
board()
bench()
quad("Splash", (0, 0, 0, 0))
assert len(VERTS) < 63000  # (room for the disc's own)
names = [m[0] for m in MESHES]
with open(out, "w") as f:
    f.write("// made by tools/range_models.py: the shooting range's meshes\n#pragma once\n#include <cstdint>\nnamespace range_models {\n")
    f.write("struct Vertex { float p[3]; uint32_t n, c, m; float u, v; };\nstruct Mesh { uint32_t first, count; };\n")
    f.write("enum : uint8_t { %s, kMeshCount };\n" % ", ".join(["k" + n for n in names] + ["kStaticMeshes", "kTin0 = kStaticMeshes", "kTin1", "kTin2", "kWall0", "kWall1", "kCrate", "kCrateBody", "kCrateLid"]))
    f.write("inline constexpr int kBottleShards = %d, kPaneShards = %d;\n" % (nb, np))
    f.write("inline constexpr float kPaneHalfW = %rf, kPaneHalfH = %rf, kPaneY = %rf;\n" % (PW, PH, PY))
    f.write("inline constexpr float kBenchTop = %rf, kBenchHalfW = %rf, kBenchHalfD = %rf;\n" % (BENCH_TOP, BENCH_W, BENCH_D))
    f.write("inline constexpr float kPlateHalf[][2] = {%s};  // the plate's right side, from the top down\n" %
            ", ".join("{%.4ff, %.4ff}" % p for p in half))
    for kind, n in ((0, "kBottlePart"), (1, "kPanePart")):
        f.write("inline constexpr float %s[][3] = {%s};\n" % (n, ", ".join("{%.4ff, %.4ff, %.4ff}" % c for k, c in parts if k == kind)))
    f.write("inline constexpr Mesh kMeshes[] = {%s};\n" % ", ".join("{%d, %d}" % (a, b) for _, a, b in MESHES))
    f.write("inline constexpr Vertex kVerts[] = {\n")
    for p, n, c, mt in VERTS:
        w = lambda v: "0x%08Xu" % (v[0] | v[1] << 8 | v[2] << 16 | (v[3] if len(v) > 3 else 0) << 24)
        f.write("{{%s}, %s, %s, %s, 0, 0},\n" % (", ".join("%.5ff" % v for v in p), w(n), w(c), w(mt)))
    f.write("};\ninline constexpr uint16_t kIndices[] = {\n")
    for i in range(0, len(IDX), 24):
        f.write(",".join(map(str, IDX[i:i + 24])) + ",\n")
    f.write("};\n}  // namespace range_models\n")
print("range_models: %d meshes, %d vertices, %d triangles" % (len(MESHES), len(VERTS), len(IDX) // 3))
