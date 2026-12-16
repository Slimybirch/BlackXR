# make_distant_shots.py: assets_audio/source/distant-shot*.mp3 -> assets_audio/distant_shots.bin, the clips of far away
# gunfire the game plays for shots too far for its own sounds (src/game/audible.cpp). needs ffmpeg on the PATH.
# .bin: u32 clip count; per clip u32 rate, u32 frames, then the frames (int16 mono, peak 0.6)
import array, math, os, struct, subprocess, sys, tempfile

RATE = 11025
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
src = os.path.join(root, "assets_audio", "source")


def load(name):
    with tempfile.TemporaryDirectory() as t:
        wav = os.path.join(t, "x.raw")
        subprocess.check_call(["ffmpeg", "-v", "error", "-y", "-i", os.path.join(src, name), "-ac", "1", "-ar", str(RATE),
                               "-f", "s16le", wav])
        a = array.array("h")
        a.frombytes(open(wav, "rb").read())
    return a


def rms(a, i, n):
    return math.sqrt(sum(x * x for x in a[i:i + n]) / max(n, 1)) / 32768


def clip(a, start, end):
    c = a[max(start, 0):end]
    fade = int(RATE * 0.3)
    out = array.array("h", c)
    for k in range(min(fade, len(out))):
        out[len(out) - 1 - k] = int(out[len(out) - 1 - k] * (k / fade))
    peak = max(abs(x) for x in out) or 1
    g = 0.6 * 32767 / peak
    return array.array("h", [int(x * g) for x in out])


clips = [clip(load("distant-shot.mp3"), 0, 10 ** 9)]
b = load("distant-shot2.mp3")
step = RATE // 20
env = [rms(b, i, step) for i in range(0, len(b) - step, step)]
ons = [i for i in range(2, len(env)) if env[i] > 0.08 and env[i] > 3 * max(env[i - 2], 0.004)]
starts = []
for i in ons:  # one onset per shot: the next one 0.5 s later at least
    if not starts or i - starts[-1] > 10:
        starts.append(i)
for k, i in enumerate(starts):
    s = i * step - int(RATE * 0.08)
    e = min(starts[k + 1] * step - int(RATE * 0.15) if k + 1 < len(starts) else len(b), s + int(RATE * 2.4))
    clips.append(clip(b, s, e))
out = os.path.join(root, "assets_audio", "distant_shots.bin")
with open(out, "wb") as f:
    f.write(struct.pack("<I", len(clips)))
    for c in clips:
        f.write(struct.pack("<II", RATE, len(c)))
        f.write(c.tobytes())
print(len(clips), "clips,", os.path.getsize(out), "bytes:", [round(len(c) / RATE, 2) for c in clips])
