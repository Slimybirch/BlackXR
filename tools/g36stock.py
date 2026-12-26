# The G36C's folding skeleton stock, out (user 2026-12-01: the game's held G36C has none; traced off the user's
# side-on photo of a G36C, the right side, 2560 x 1805, the gun 2338 px long for its real 72 cm: 0.308 mm a px).
# Its parts as the photo shows them: the top arm off the hinge to the butt, the front section with its small
# rounded window and the release latch, the large open frame behind it, the thin lower arm thickening into the toe's
# curved web, the angled brace and the sling hole's boss at the butt, the tall butt plate. At that scale its front is
# 6.5 cm tall, the game's receiver's back 6.7 (z -0.113, y 0.024..0.091, 4.2 cm wide; the gun dump
# gun_ASR_6856): its front's top on the receiver's top. Photo px are of the crop from (1600, 600).
# The game's gun has a bare bar and a block standing in for a stock behind its receiver (z -0.111..-0.251,
# y 0.032..0.069): it ran through the frame's windows, so vr_gun.cpp (VrMirror) folds it away.
import math
from stocks import Parts, plate, fillet, pin, ribs, turned

S = 0.000308 * 0.875     # metres a photo px, then 12.5% smaller (user 2026-12-01)
Z0, PX0 = -0.113, 105    # the receiver's back: the hinge's px
Y0, PY0 = 0.091, 88      # the stock's top at the hinge

def p(px, py): return (Z0 - (px - PX0) * S, Y0 - (py - PY0) * S)
def P(pts): return [p(*q[:2]) + tuple(v * S for v in q[2:]) for q in pts]

def rounded(x0, x1, y0, y1, r): return [(x0, y0, r), (x1, y0, r), (x1, y1, r), (x0, y1, r)]

def stock():
    m = Parts()
    # the frame: its top arm off the hinge, the butt plate's front, the toe's web and the lower arm back to the hinge
    outer = fillet(P([(122, 90, 8), (175, 99), (210, 107), (260, 114), (330, 120), (400, 123), (560, 124), (700, 121),
                      (790, 118), (790, 577), (757, 575, 8), (745, 555), (735, 515), (718, 470), (695, 430), (665, 398),
                      (625, 370), (580, 350), (520, 332), (450, 316), (390, 303), (300, 299), (200, 300), (122, 302, 8)]), 0, 3)
    # the front section's small rounded window, the large open frame (its back the angled brace, its bottom the lower
    # arm's top), the sling hole through the boss at the butt
    small = fillet(P(rounded(196, 352, 168, 254, 14)), 0, 3)
    big = fillet(P([(392, 146, 14), (733, 146, 14), (724, 190), (714, 240), (704, 285, 20), (686, 307, 20), (640, 312), (580, 304),
                    (500, 292), (440, 286), (392, 283, 14)]), 0, 3)
    sling = [p(712 + 13 * math.cos(math.radians(a)), 352 + 13 * math.sin(math.radians(a))) for a in range(0, 360, 36)]
    # the toe's web and the brace hollowed into their sides, as the moulding is
    toe = fillet(P([(690, 392, 12), (738, 392, 12), (752, 420), (752, 500, 5), (738, 497, 5), (730, 470), (712, 430)]), 0, 2)
    brace = fillet(P([(742, 160, 8), (758, 160, 8), (758, 318, 8), (722, 318, 8), (730, 245)]), 0, 2)
    lower = fillet(P([(408, 291, 5), (470, 299), (540, 311), (610, 326), (668, 343, 6), (672, 372, 8), (636, 352), (585, 334), (520, 317), (450, 303), (408, 297, 3)]), 0, 2)
    plate(m, outer, 0.0125, 0.0016, [small, big, sling], [(toe, 0.0020, None), (brace, 0.0018, None), (lower, 0.0014, None)])
    # a raised rim round the small window, the cheek rail over the open frame: wider than the arm, rounded over
    rim = fillet(P(rounded(180, 368, 152, 270, 24)), 0, 3)
    plate(m, rim, 0.0137, 0.0009, [small])
    rail = fillet(P([(352, 116, 7), (400, 117.5), (560, 118.5), (700, 115.5), (786, 112, 8), (786, 134, 8), (700, 137), (560, 139), (400, 138), (352, 136, 7)]), 0, 2)
    plate(m, rail, 0.0155, 0.0024)
    # the hinge: the plate on the receiver's back, the knuckles down its right side on their pin, the latch's button
    # on its left with its grooves
    m.cur = 1
    plate(m, fillet([(-0.0168, 0.0300), (0.0168, 0.0300), (0.0168, 0.0800), (-0.0168, 0.0800)], 0.0035, 2), 0.0032, 0.0006,
          place=lambda u, v, x: (u, v, -0.1142 + x))
    def ring(r, y): return [(-0.0150 + r * math.cos(math.radians(a)), y, -0.1205 + r * math.sin(math.radians(a))) for a in range(0, 360, 30)]
    for y0, y1, r in ((0.0330, 0.0455, 0.0054), (0.0463, 0.0637, 0.0054), (0.0645, 0.0770, 0.0054), (0.0318, 0.0782, 0.0026)):
        b = 0.0005
        rr = [ring(r - b, y0), ring(r, y0 + b), ring(r, y1 - b), ring(r - b, y1)]
        turned(m, rr, lambda s: (-0.0150, y0 + (0.0008 if s < 1 else y1 - y0 - 0.0008 if s > 2 else (y1 - y0) / 2), -0.1205))
        m.face(rr[0], (0, -1, 0))
        m.face(rr[-1], (0, 1, 0))
    m.cur = 0
    def latch(u, v, x): return (0.0142 + x, v, u)
    plate(m, fillet(P([(126, 172, 8), (170, 172, 8), (170, 250, 8), (126, 250, 8)]), 0, 2), 0.0024, 0.0008, place=latch, sides=(1,),
          pockets=[(P([(133, y), (163, y), (163, y + 7), (133, y + 7)]), 0.0008, None) for y in (184, 198, 212, 226)])
    pin(m, *p(262, 283), 0.0020, -0.0120, -0.0131, 0.0004, 10)
    pin(m, *p(262, 283), 0.0020, 0.0120, 0.0131, 0.0004, 10)
    # the butt: the frame's end widening to it, then the rubber plate, its heel and toe rounded, ribs across its back
    plate(m, fillet(P([(770, 113, 5), (826, 114, 3), (834, 577, 3), (766, 579, 8)]), 0, 2), 0.0180, 0.0012)
    m.cur = 2
    pad = fillet(P([(809, 112, 4), (834, 117, 18), (846, 150), (851, 210), (854, 400), (858, 530), (854, 574, 20), (812, 580, 4)]), 0, 3)
    plate(m, pad, 0.0190, 0.0026)
    line = [(150, 846), (210, 851), (400, 854), (530, 858)]
    def back(y):
        py = PY0 + (Y0 - y) / S
        for (a, u), (b, w) in zip(line, line[1:]):
            if py <= b: break
        return p(u + (w - u) * (py - a) / (b - a), 0)[0]
    y0, y1 = p(0, 536)[1], p(0, 152)[1]
    step = (y1 - y0) / 16
    ribs(m, [(y0 + step * k + 0.0012, y0 + step * (k + 1) - 0.0012) for k in range(16)], back, lambda y: 0.0152, 0.0011, 0.0007)
    return m.finish()
