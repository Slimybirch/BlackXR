# pack_room.py <export dir>: the room (UPDATE_ROOM.md) from the prototype's exporter (out/room, room.js exportRoom,
# run with ?export: our own geometry and textures, no stills) into assets_room/: meshes.z (room_meshes.bin deflated)
# and texNN.png scaled to 512 at most (each under the repo's 1 MB), embedded in the game by CMake (embed_room.py)
import os, subprocess, sys, zlib

src = sys.argv[1]
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
out = os.path.join(root, 'assets_room')
os.makedirs(out, exist_ok=True)
for f in os.listdir(out):  # (hum.pcm, the bulb's hum from lightsound.mp3, is made apart and kept)
    if f == 'meshes.z' or f.startswith('tex'):
        os.remove(os.path.join(out, f))
# the meshes: the exporter's json header and floats, rewritten as plain records the game reads (native/room_draw.inc):
# 'BXRM', u32 count; each: u8 part, u8 flags (1 unlit, 2 glass, 4 two-sided, 8 a still's place), i16 texture,
# i16 still, i16 0, f32 opacity, colour[3], roughness, metalness, still rect[4], pivot[16] (column-major, identity
# for the room), u32 vertices, then vertices * 8 f32 (position, normal, uv)
import json, struct
with open(os.path.join(src, 'room_meshes.bin'), 'rb') as f:
    data = f.read()
n = struct.unpack('<I', data[:4])[0]
head = json.loads(data[4:4 + n])
at = 4 + n
recs = [b'BXRM', struct.pack('<I', len(head['meshes']))]
ident = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
for m in head['meshes']:
    floats = data[at:at + m['count'] * 32]
    at += m['count'] * 32
    flags = (1 if m['unlit'] else 0) | (2 if m['glass'] else 0) | (4 if m['double'] else 0) | (8 if m['still'] else 0)
    still = m['still'] or {'i': -1, 'rect': [0, 0, 0, 0]}
    recs.append(struct.pack('<BBhhhffffff4f16fI', m['part'], flags, m['tex'], still['i'], 0, m['opacity'],
                            *m['color'], m['rough'], m['metal'], *still['rect'], *(m['pivot'] or ident), m['count']))
    recs.append(floats)
with open(os.path.join(out, 'meshes.z'), 'wb') as f:
    f.write(zlib.compress(b''.join(recs), 9))
for name in sorted(os.listdir(src)):
    if not (name.startswith('tex') and name.endswith('.png')):
        continue
    # the walls' and floor's tiles keep 512; the rest (papers, labels) at most 512 on their long side
    subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', os.path.join(src, name), '-vf',
                    "scale='if(gt(iw,ih),min(512,iw),-2)':'if(gt(iw,ih),-2,min(512,ih))':flags=lanczos",
                    '-pix_fmt', 'rgba', '-compression_level', '9', os.path.join(out, name)], check=True)
total = 0
for name in sorted(os.listdir(out)):
    size = os.path.getsize(os.path.join(out, name))
    total += size
    assert size < 1 << 20, name
print('assets_room: %d files, %d KB' % (len(os.listdir(out)), total // 1024))
