# make_metal_hits.py: assets_audio/source/metalhit1..6.mp3 -> assets_audio/metal_hits.bin, a bullet hitting the shooting
# range's steel targets. needs ffmpeg on the PATH. --preview <wav> also writes every clip in order, with gaps.
# .bin (little endian): "MHIT", u32 clip count; per clip u32 part, u32 rate, u32 frames, u32 offset (bytes, from the
# start of the file); then the frames (int16 mono). parts: 0 big body, 1 big head, 2 small body, 3 small head; the
# clips of a part are next to each other
import array, cmath, math, os, struct, subprocess, sys, wave

RATE = 32000
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
src = os.path.join(root, "assets_audio", "source")

# part, recording, speed (pitch and length together, as a smaller plate does). by what rings on after the hit the
# recordings go 3 1 6 2 4 5, low to high (3 is a thud, 1 and 6 nearly tie but 6 is brighter): 3 1 6 bodies, 2 4 5 heads
CLIPS = [
    (0, 3, 0.92), (0, 1, 0.90), (0, 3, 0.82),
    (1, 2, 1.00), (1, 4, 0.75), (1, 2, 1.15),
    (2, 6, 1.15), (2, 1, 1.45), (2, 6, 1.30),
    (3, 5, 1.00), (3, 4, 1.15), (3, 5, 1.12),
]
# recording 1 gets louder for 0.45 s after the hit: db/s taken off so it dies away like the others
DAMP = {1: 18.0}


def fft(x):
    n = len(x)
    if n == 1:
        return x
    e, o, r = fft(x[::2]), fft(x[1::2]), [0] * n
    for k in range(n // 2):
        t = cmath.exp(-2j * math.pi * k / n) * o[k]
        r[k], r[k + n // 2] = e[k] + t, e[k] - t
    return r


def aweight(f):  # power
    f2 = f * f
    a = 12194 ** 2 * f2 * f2 / ((f2 + 20.6 ** 2) * math.sqrt((f2 + 107.7 ** 2) * (f2 + 737.9 ** 2)) * (f2 + 12194 ** 2))
    return (a * 1.2589) ** 2


def loud(x):  # a-weighted rms of the first 150 ms: the hit, not how long it rings
    n, m = 8192, int(RATE * 0.15)
    s = fft([x[i] if i < min(m, len(x)) else 0.0 for i in range(n)])
    return math.sqrt(2 * sum(abs(s[k]) ** 2 * aweight(k * RATE / n) for k in range(1, n // 2)) / n / m)


def clip(part, rec, speed):
    # the highpass takes the rumble and the hum under the heads' ring; a body keeps its thump
    raw = subprocess.check_output(
        ["ffmpeg", "-v", "error", "-i", os.path.join(src, "metalhit%d.mp3" % rec), "-af",
         "aformat=sample_fmts=flt:channel_layouts=mono,aresample=48000,asetrate=%d,aresample=%d,highpass=f=%d"
         % (round(48000 * speed), RATE, 200 if part & 1 else 70), "-f", "f32le", "-"])
    x = array.array("f", raw)
    peak = max(abs(v) for v in x)
    s = max(next(i for i, v in enumerate(x) if abs(v) > 0.05 * peak) - RATE // 1000, 0)
    x = [v * 10 ** (-DAMP.get(rec, 0) * speed * i / RATE / 20) for i, v in enumerate(x[s:])]
    # ends where the ring is 55 db under the peak, what follows is room noise
    peak, h, e = max(abs(v) for v in x), RATE // 100, len(x)
    while e > h and max(abs(v) for v in x[e - h:e]) < peak * 10 ** (-55 / 20):
        e -= h
    x = x[:min(e, int(RATE * 1.5))]
    n = len(x) // 4
    for k in range(n):
        x[len(x) - 1 - k] *= 0.5 - 0.5 * math.cos(math.pi * k / n)
    for k in range(16):  # 0.5 ms in: no click from the cut
        x[k] *= k / 16
    return x


def main():
    clips = [clip(*c) for c in CLIPS]
    l = [loud(x) for x in clips]
    # one loudness for all, as loud as the spikiest allows with its peak at -1 dbfs
    target = min(10 ** (-1 / 20) / max(abs(v) for v in x) * a for x, a in zip(clips, l))
    pcm = [array.array("h", [round(v * target / a * 32767) for v in x]) for x, a in zip(clips, l)]
    out = os.path.join(root, "assets_audio", "metal_hits.bin")
    at = 8 + 16 * len(pcm)
    with open(out, "wb") as f:
        f.write(b"MHIT" + struct.pack("<I", len(pcm)))
        for (part, _, _), c in zip(CLIPS, pcm):
            f.write(struct.pack("<IIII", part, RATE, len(c), at))
            at += 2 * len(c)
        for c in pcm:
            f.write(c.tobytes())
    print(len(pcm), "clips,", os.path.getsize(out), "bytes:", [round(len(c) / RATE, 2) for c in pcm])
    if "--preview" in sys.argv:
        with wave.open(sys.argv[sys.argv.index("--preview") + 1], "wb") as w:
            w.setparams((1, 2, RATE, 0, "NONE", ""))
            for i, c in enumerate(pcm):
                last = i + 1 == len(CLIPS) or CLIPS[i + 1][0] != CLIPS[i][0]
                w.writeframes(c.tobytes() + bytes(2 * int(RATE * (0.8 if last else 0.3))))


main()
