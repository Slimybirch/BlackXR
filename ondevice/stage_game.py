"""stages what the on-device build's apk (app/build.gradle -Pondevice) carries beyond the normal one, into
out/ondevice/stage-game: clang, lld and xbe_recomp for arm64 as jniLibs (lib<name>.so, so android extracts them where
they may be run), and assets: toolchain.zip (the ndk's arm64 sysroot, clang's resource dir, the sdk's runtime headers
and xdk folder, config/game.toml, and the host kit the pc built: libblackhost.a, glslang, image_symbols.h,
europe.patch), toolchain.ver (its hash), hd_map.txt, and the licenses of all of it. Never game data: the player's xbe
is read on the headset, and the generated code only ever exists there.
stage_game.py [--out <out/ondevice>] [--deps <the cmake build's _deps>]"""
import argparse, glob, hashlib, os, shutil, sys, zipfile

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))


def first(*paths):
    for p in paths:
        if p and os.path.isfile(p):
            return p
    sys.exit('missing: ' + ' or '.join(p for p in paths if p))


def tree(src, dst, skip_dirs=()):
    for d, dirs, files in os.walk(src):
        dirs[:] = [x for x in dirs if x not in skip_dirs]
        for f in files:
            p = os.path.join(d, f)
            yield p, dst + '/' + os.path.relpath(p, src).replace(os.sep, '/')


def main():
    ap = argparse.ArgumentParser()
    # the gitignored trees (toolchain/, ref/, the llvm build) live in the main checkout; a worktree points there
    ap.add_argument('--root', default=REPO, help='the checkout with toolchain/ and ref/')
    ap.add_argument('--out', default=None, help='out/ondevice (llvm-android, recomp-android, hostkit)')
    ap.add_argument('--deps', default=None, help="the on-device cmake build's _deps (glslang, imgui, toml++ licenses)")
    a = ap.parse_args()
    root = os.path.abspath(a.root)
    out = os.path.abspath(a.out or os.path.join(root, 'out', 'ondevice'))
    ndk = os.path.join(root, 'toolchain', 'android-sdk', 'ndk', '28.2.13676358', 'toolchains', 'llvm', 'prebuilt',
                       'windows-x86_64')
    sdk = os.path.join(root, 'ref', 'XboxXBE-Recomp')
    llvm = os.path.join(out, 'llvm-android')
    kit = os.path.join(out, 'hostkit')
    stage = os.path.join(out, 'stage-game')

    shutil.rmtree(stage, ignore_errors=True)
    libs = os.path.join(stage, 'jniLibs', 'arm64-v8a')
    os.makedirs(libs)
    tools = {
        'libclang.so': first(os.path.join(llvm, 'bin', 'clang-19'), os.path.join(llvm, 'bin', 'clang')),
        'liblld.so': first(os.path.join(llvm, 'bin', 'lld')),
        'libxbe_recomp.so': first(os.path.join(out, 'recomp-android', 'xbe_recomp')),
    }
    for name, src in tools.items():
        with open(src, 'rb') as f:
            head = f.read(20)
        # elf, 64-bit, little endian, e_machine 183 (aarch64)
        if head[:4] != b'\x7fELF' or head[4] != 2 or head[18] != 183:
            sys.exit(src + ' is not an aarch64 elf')
        shutil.copyfile(src, os.path.join(libs, name))
        print(f'{name:20} {os.path.getsize(src) >> 20:4} MB  <- {src}')

    files = []
    sysroot = os.path.join(ndk, 'sysroot')
    other = {'arm-linux-androideabi', 'i686-linux-android', 'x86_64-linux-android', 'riscv64-linux-android'}
    files += tree(os.path.join(sysroot, 'usr', 'include'), 'sysroot/usr/include', other)
    lib = os.path.join(sysroot, 'usr', 'lib', 'aarch64-linux-android')
    files += tree(os.path.join(lib, '29'), 'sysroot/usr/lib/aarch64-linux-android/29')
    for x in ('libc++_static.a', 'libc++abi.a'):
        files.append((os.path.join(lib, x), 'sysroot/usr/lib/aarch64-linux-android/' + x))
    # clang's own builtin headers from the clang built; the runtime libraries from the ndk
    res_inc = os.path.join(llvm, 'lib', 'clang', '19', 'include')
    if not os.path.isfile(os.path.join(res_inc, 'stddef.h')):
        sys.exit('no resource headers in ' + res_inc)
    files += tree(res_inc, 'clang/19/include')
    rt = os.path.join(ndk, 'lib', 'clang', '19', 'lib', 'linux')
    files.append((os.path.join(rt, 'libclang_rt.builtins-aarch64-android.a'),
                  'clang/19/lib/linux/libclang_rt.builtins-aarch64-android.a'))
    for x in ('libunwind.a', 'libatomic.a'):
        files.append((os.path.join(rt, 'aarch64', x), 'clang/19/lib/linux/aarch64/' + x))
    files += tree(os.path.join(sdk, 'runtime'), 'sdk/runtime')
    files += tree(os.path.join(sdk, 'harness', 'compat'), 'sdk/harness/compat')
    files += tree(os.path.join(sdk, 'xdk'), 'sdk/xdk')
    files += tree(os.path.join(REPO, 'native', 'compat'), 'compat')
    files.append((os.path.join(REPO, 'config', 'game.toml'), 'config/game.toml'))
    # the host the pc built (CMakeLists.txt, BLACKQUEST_ONDEVICE)
    for x in ('libblackhost.a', 'libglslang.a', 'libglslang-default-resource-limits.a', 'image_symbols.h',
              'europe.patch'):
        files.append((first(os.path.join(kit, x)), 'hostkit/' + x))

    for src, name in files:
        low = name.lower()
        if low.endswith(('.xbe', '.iso', '.xiso', '.ktx2', '.dds')) or 'x86_recomp' in low or 'func_mapping' in low:
            sys.exit('refusing to package ' + name)

    assets = os.path.join(stage, 'assets')
    os.makedirs(assets)
    zpath = os.path.join(assets, 'toolchain.zip')
    raw = 0
    with zipfile.ZipFile(zpath, 'w', zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for src, name in sorted(files, key=lambda x: x[1]):
            # fixed times: the same inputs make the same archive, and so the same version
            info = zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            with open(src, 'rb') as f:
                data = f.read()
            raw += len(data)
            z.writestr(info, data)
    h = hashlib.sha256(open(zpath, 'rb').read()).hexdigest()[:16]
    with open(os.path.join(assets, 'toolchain.ver'), 'w') as f:
        f.write(h + '\n')
    print(f'toolchain.zip: {len(files)} files, {raw >> 20} MB -> {os.path.getsize(zpath) >> 20} MB, version {h}')
    shutil.copyfile(os.path.join(REPO, 'tools', 'hd_map.txt'), os.path.join(assets, 'hd_map.txt'))
    for n in ('hd_fnv.txt', 'hd_ours.txt'):  # (portingpete's list in the game's terms: tools/hd_fnv.py)
        shutil.copyfile(os.path.join(REPO, 'tools', n), os.path.join(assets, n))

    # the notices of everything the apk carries, shown by the build screen's Licenses
    lic = os.path.join(assets, 'licenses')
    os.makedirs(lic)
    llvm_src = os.path.join(out, 'src', 'llvm-project-19.1.7.src')
    deps = a.deps
    if not deps:
        # the newest on-device cmake build's (gradle names its folder by a hash)
        found = sorted(glob.glob(os.path.join(REPO, 'app', '.cxx', '*', '*', 'arm64-v8a', '_deps')), key=os.path.getmtime)
        deps = found[-1] if found else None
    if not deps or not os.path.isdir(os.path.join(deps, 'glslang-src')):
        sys.exit('no cmake _deps (glslang, imgui, toml++) for their licenses: build the host kit first, or --deps')
    notices = {
        'BlackQuest.txt': [os.path.join(REPO, 'LICENSE')],
        'black-seamless-coop.txt': [os.path.join(REPO, 'src', 'game', 'COOP_LICENSE')],
        'llvm-clang-lld-libcxx-compiler-rt-libunwind.txt': [os.path.join(llvm_src, 'llvm', 'LICENSE.TXT')],
        'android-ndk-sysroot.txt': [os.path.join(sysroot, 'NOTICE')],
        'XboxXBE-Recomp.txt': [os.path.join(sdk, 'LICENSE'), os.path.join(sdk, 'THIRD_PARTY.txt')],
        'zydis.txt': [os.path.join(out, 'recomp-android', '_deps', 'zydis-src', 'LICENSE'),
                      os.path.join(out, 'recomp-android', '_deps', 'zydis-src', 'dependencies', 'zycore', 'LICENSE')],
        'SDL.txt': [os.path.join(REPO, 'third_party', 'SDL', 'LICENSE.txt')],
        'portingpete-hd-map.txt': [os.path.join(REPO, 'tools', 'hd_map_portingpete.LICENSE')],
    }
    notices['glslang.txt'] = [os.path.join(deps, 'glslang-src', 'LICENSE.txt')]
    notices['dear-imgui.txt'] = [os.path.join(deps, 'imgui-src', 'LICENSE.txt')]
    notices['tomlplusplus.txt'] = [os.path.join(deps, 'tomlplusplus-src', 'LICENSE')]
    for name, srcs in notices.items():
        with open(os.path.join(lic, name), 'w', encoding='utf-8', newline='\n') as o:
            for s in srcs:
                o.write(open(first(s), encoding='utf-8', errors='replace').read().replace('\r\n', '\n') + '\n')
    # the loader's aar carries no notice file: its license, apache-2.0, as the llvm notice holds it in full
    with open(os.path.join(lic, 'openxr-loader.txt'), 'w', encoding='utf-8', newline='\n') as o:
        o.write('OpenXR loader for Android 1.1.63 (org.khronos.openxr:openxr_loader_for_android)\n'
                'Copyright (c) 2017-2025 The Khronos Group Inc. and others.\n'
                'Licensed under the Apache License, Version 2.0; the full text is in the llvm notice.\n')
    print('licenses:', ', '.join(sorted(os.listdir(lic))))


main()
