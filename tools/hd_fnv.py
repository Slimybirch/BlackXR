# makes tools/hd_fnv.txt: portingpete's list of the HD Reimagined pack for the Xbox (hd_map_portingpete.map, from
# github.com/portingpete/Black-2006-Recomp textures/black-hd-reimagined.map, MIT: hd_map_portingpete.LICENSE) in
# the game's terms: "key file pack_file", key their FNV-1a 64 (over 64-bit words) of the texture's top level (the loader computes it,
# native/vulkan.cpp hd::Theirs), file the ktx2 in textures_hd it takes. A pack file ours (hd_map.txt) converts
# already reuses that file; any other becomes pp-<its name>.ktx2 (the converters make those). Also hd_ours.txt:
# "our hash pack_file" (the loader logs where the two lists differ)
import os, sys
here = os.path.dirname(os.path.abspath(__file__))
ours = {}
lines = []
for l in open(os.path.join(here, 'hd_map.txt'), encoding='utf-8'):
    f = l.split()
    if l.startswith('#') or len(f) < 2: continue
    ours.setdefault(f[1], f[0])
    lines.append(f'{f[0]} {f[1]}')
out, pp = [], set()
for l in open(os.path.join(here, 'hd_map_portingpete.map'), encoding='utf-8'):
    f = l.split()
    if l.startswith('#') or len(f) < 5: continue
    key, pack = f[0], f[4]
    file = ours[pack] + '.ktx2' if pack in ours else 'pp-' + os.path.splitext(pack)[0] + '.ktx2'
    if pack not in ours: pp.add(pack)
    out.append(f'{key} {file} {pack}')
hdr = '# key file pack_file (tools/hd_fnv.py from hd_map_portingpete.map, portingpete, MIT)\n'
open(os.path.join(here, 'hd_fnv.txt'), 'w', newline='\n').write(hdr + '\n'.join(out) + '\n')
open(os.path.join(here, 'hd_ours.txt'), 'w', newline='\n').write('# our hash pack_file (tools/hd_map.txt)\n' + '\n'.join(lines) + '\n')
print(f'{len(out)} of theirs, {len(pp)} pack files to convert as pp-*, {len(out) - sum(1 for o in out if " pp-" in o)} reuse ours')
