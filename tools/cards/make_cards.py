# make_cards.py: tools/cards/cards.html -> app/src/main/assets/vr/cards.png (Edge takes its picture, ffmpeg makes it 8 bit).
# The drawings are ours (user 2026-12-29: the look of a real, worn deck; the pictures sent were examples only)
import os, subprocess, tempfile
here = os.path.dirname(os.path.abspath(__file__))
out = os.path.join(here, "..", "..", "app", "src", "main", "assets", "vr", "cards.png")
edge = r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as t:
    shot = os.path.join(t, "s.png")
    subprocess.run([edge, "--headless=new", "--disable-gpu", "--hide-scrollbars", "--user-data-dir=" + t, "--window-size=1120,4312", "--force-device-scale-factor=1",
                    "--screenshot=" + shot, "file:///" + os.path.join(here, "cards.html").replace("\\", "/")], check=True, timeout=60, capture_output=True)
    subprocess.check_call(["ffmpeg", "-v", "error", "-y", "-i", shot, "-vf", "crop=1120:4312:0:0,split[a][b];[a]palettegen=max_colors=52[p];[b][p]paletteuse=dither=bayer:bayer_scale=5", out])
print(os.path.getsize(out))
