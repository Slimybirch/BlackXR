# make_card_eat.py: assets_audio/source/crumpling-paper.mp3 and card-chewing.mp3 -> assets_audio/card_eat.bin, a card
# eaten (src/game/ons_cards.cpp): the paper crumpled, then chewed (the user's pick of five mixes, 2026-12-29: "Sound 2 is
# the one"). 16-bit mono PCM at 22050 Hz. needs ffmpeg on the PATH
import os, subprocess
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
src = os.path.join(root, "assets_audio", "source")
F = "aresample=44100,aformat=channel_layouts=mono"
# (user 2026-12-31: a low whoosh: two puffs of breath on the microphone, all under 200 Hz, the chewing over 700: off before the
# levelling, which had made them the loudest thing in it)
HUM = ",".join(["highpass=f=300:p=2"] * 4)
mix = (f"[0]{F},atrim=0.1:1.0,asetpts=N/SR/TB,afade=t=out:st=0.5:d=0.4,volume=1.2[p];"
       f"[1]{F},{HUM},atrim=1.3:5.3,asetpts=N/SR/TB,acompressor=threshold=-40dB:ratio=5:attack=1:release=60:makeup=8,volume=1.6,"
       "afade=t=out:st=3.6:d=0.4,adelay=600[c];[p][c]amix=2:duration=longest:normalize=0[m];"
       "[m]acompressor=threshold=-22dB:ratio=4:attack=2:release=80:makeup=2,loudnorm=I=-16:TP=-1.5:LRA=11,aresample=22050,"
       # (user 2026-12-31: a bit long: faded over its last 2.2 s, last of all, or the levelling above brings it back up)
       "atrim=0:3.9,afade=t=out:st=1.7:d=2.2:curve=tri[o]")
subprocess.check_call(["ffmpeg", "-v", "error", "-y", "-i", os.path.join(src, "crumpling-paper.mp3"), "-i", os.path.join(src, "card-chewing.mp3"),
                       "-filter_complex", mix, "-map", "[o]", "-ac", "1", "-f", "s16le", os.path.join(root, "assets_audio", "card_eat.bin")])
# and one taken out of the pouch (the user's take-a-card.mp3), its silence off -> assets_audio/card_take.bin
subprocess.check_call(["ffmpeg", "-v", "error", "-y", "-i", os.path.join(src, "take-a-card.mp3"), "-af",
                       "aformat=channel_layouts=mono,atrim=0.185:0.46,asetpts=N/SR/TB,afade=t=in:d=0.005,afade=t=out:st=0.235:d=0.04,volume=7dB,alimiter=limit=0.9,aresample=22050",
                       "-ac", "1", "-f", "s16le", os.path.join(root, "assets_audio", "card_take.bin")])
# and its flap lifted (the user's lift-flap.mp3) -> assets_audio/flap_lift.bin
subprocess.check_call(["ffmpeg", "-v", "error", "-y", "-i", os.path.join(src, "lift-flap.mp3"), "-af",
                       "aformat=channel_layouts=mono,atrim=0.185:0.56,asetpts=N/SR/TB,afade=t=in:d=0.005,afade=t=out:st=0.31:d=0.06,volume=13dB,alimiter=limit=0.9,aresample=22050",
                       "-ac", "1", "-f", "s16le", os.path.join(root, "assets_audio", "flap_lift.bin")])
# the weapon box (the user's open-box.mp3 and close-box.mp3, 2026-12-30): the hand on it, the lid's creak, its slam
for name, file, trim, end, gain in (("touch", "open-box", "0.13:0.60", 0.47, 15), ("creak", "open-box", "0.70:1.775", 1.075, 9), ("slam", "close-box", "0.075:0.95", 0.875, 2)):
    subprocess.check_call(["ffmpeg", "-v", "error", "-y", "-i", os.path.join(src, file + ".mp3"), "-af",
                           f"aformat=channel_layouts=mono,atrim={trim},asetpts=N/SR/TB,afade=t=in:d=0.005,afade=t=out:st={end - 0.09:.3f}:d=0.09,volume={gain}dB,alimiter=limit=0.9:level=0,aresample=22050",
                           "-ac", "1", "-f", "s16le", os.path.join(root, "assets_audio", f"box_{name}.bin")])
# shutting, the hinge's squeak alone (about 7 kHz), backwards, the knocks under it filtered off (user 2026-12-30)
subprocess.check_call(["ffmpeg", "-v", "error", "-y", "-i", os.path.join(src, "open-box.mp3"), "-af",
                       "aformat=channel_layouts=mono,atrim=1.445:1.76,asetpts=N/SR/TB,highpass=f=5000:p=2,highpass=f=5000:p=2,highpass=f=5000:p=2,areverse,afade=t=in:d=0.03,afade=t=out:st=0.295:d=0.02,volume=20dB,alimiter=limit=0.5:level=0,aresample=22050",
                       "-ac", "1", "-f", "s16le", os.path.join(root, "assets_audio", "box_squeak.bin")])
# opening, that squeak a quarter of a second sooner than it was recorded (user 2026-12-30): taken off the creak and laid over it
HP = "highpass=f=5000:p=2,highpass=f=5000:p=2,highpass=f=5000:p=2"
LP = ",".join(["lowpass=f=4500:p=2:enable='gte(t,0.68)'"] * 3)
subprocess.check_call(["ffmpeg", "-v", "error", "-y", "-i", os.path.join(src, "open-box.mp3"), "-filter_complex",
                       f"[0]aformat=channel_layouts=mono,asplit[a][b];[a]atrim=0.70:1.775,asetpts=N/SR/TB,{LP}[c];"
                       f"[b]atrim=1.445:1.76,asetpts=N/SR/TB,{HP},afade=t=in:d=0.005,afade=t=out:st=0.27:d=0.04,adelay=495[s];"
                       "[c][s]amix=2:duration=first:normalize=0,afade=t=in:d=0.005,afade=t=out:st=0.985:d=0.09,volume=9dB,alimiter=limit=0.9:level=0,aresample=22050[o]",
                       "-map", "[o]", "-ac", "1", "-f", "s16le", os.path.join(root, "assets_audio", "box_creak.bin")])
# a wave starting (the user's gamestart1.mp3, 2026-12-30), its silent ends off, both channels kept -> assets_audio/wave_start.bin
subprocess.check_call(["ffmpeg", "-v", "error", "-y", "-i", os.path.join(src, "wave-start.mp3"), "-af",
                       "aformat=channel_layouts=stereo,atrim=0.15:4.6,asetpts=N/SR/TB,afade=t=in:d=0.01,afade=t=out:st=3.45:d=1,aresample=22050",
                       "-ac", "2", "-f", "s16le", os.path.join(root, "assets_audio", "wave_start.bin")])
