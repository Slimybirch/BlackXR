# embed_room.py <assets_room dir> <out.h>: the room's packed files (tools/pack_room.py) as c++ byte arrays and a
# table by name (native/room_draw.inc reads meshes.z and texNN.png from it)
import os, sys

src, out = sys.argv[1], sys.argv[2]
names = sorted(f for f in os.listdir(src) if f == 'meshes.z' or f.endswith('.pcm') or (f.startswith('tex') and f.endswith('.png')))
with open(out, 'w', newline='\n') as f:
    f.write('// generated from assets_room by tools/embed_room.py\n#pragma once\n#include <cstddef>\nnamespace room_assets {\n')
    for i, name in enumerate(names):
        data = open(os.path.join(src, name), 'rb').read()
        f.write('static const unsigned char k%d[] = {\n' % i)
        for j in range(0, len(data), 32):
            f.write(','.join(str(b) for b in data[j:j + 32]) + ',\n')
        f.write('};\n')
    f.write('struct File { const char* name; const unsigned char* data; size_t size; };\n')
    f.write('static const File kFiles[] = {\n')
    for i, name in enumerate(names):
        f.write('    {"%s", k%d, sizeof(k%d)},\n' % (name, i, i))
    f.write('};\n}  // namespace room_assets\n')
