# embed_bin.py <in> <out> <name>: a binary file as a c++ byte array (assets_audio/distant_shots.bin, src/game/audible.cpp)
import sys

src, out, name = sys.argv[1], sys.argv[2], sys.argv[3]
data = open(src, "rb").read()
with open(out, "w", newline="\n") as f:
    f.write("// generated from %s by tools/embed_bin.py\n#pragma once\n" % src.replace("\\", "/").split("/")[-1])
    f.write("static const unsigned char %s[] = {\n" % name)
    for i in range(0, len(data), 24):
        f.write(",".join(str(b) for b in data[i:i + 24]) + ",\n")
    f.write("};\nstatic const unsigned %sSize = %d;\n" % (name, len(data)))
