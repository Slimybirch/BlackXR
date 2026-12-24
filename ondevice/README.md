# BlackQuest on the headset

This folder holds two things:

- **The on-device build** (`app/build.gradle -Pondevice`, built by `ondeviceuild-game.bat`): a BlackQuest APK that
  carries no game code. On first launch it builds the game on the Quest 3 from the player's own disc, in about
  3-5 minutes, then plays it. It can also convert the HD texture pack on the headset.
- **The compile test** (`ondevicepp`, `com.slimybirch.blackquest.compiletest`): the standalone app that measured
  this first. It recompiles and compiles the game but doesn't run it. It is described further down.

## For players: build on the headset

1. Put your disc image in `/storage/emulated/0/Black` on the headset, as `Black.iso` or any name ending in `.iso`.
   `default.xbe` also works, and so do the `assets` folder and the `Black` folder on an SD card. The USA and Europe
   releases both work; a Europe xbe is converted first, as the game itself does.
   Or keep the image in any other folder and pick it with **Choose the disc** on the build screen: it is read where
   it is, and the choice is remembered.
2. Install the APK. Open **BlackQuest** from Library > Unknown Sources.
3. Tap **File access** and allow all files access, then come back. The build starts by itself and the progress
   shows on screen. You can take the headset off while it runs. When it's done, the game starts.
4. On later launches the screen counts down 4 seconds and starts the game. Tap anywhere to stay on the build
   screen. After the APK is updated, the game is built again (the host it links with may have changed).

**HD textures** are optional and can be added at any time, before or after the first build. Copy the
*BLACK HD Reimagined* pack's folder (the one with `SLUS-21376/replacements` in it) anywhere under
`/storage/emulated/0/Black`. Then tap **Convert HD textures** on the build screen. With *Also convert the HD textures*
ticked, the first build converts them too when the pack is already there. Turn them on in the game with
**VR SETTINGS > TEXTURES > HD PACK**. Converted files are skipped when you run it again, so a stopped run carries on
where it left off. The launcher also does this by itself when a run was cut short or an update brought new textures.

The logs are in `Android/data/com.slimybirch.blackquest/files/logs`: `game-build-latest.log` and
`hd-textures-latest.log`, plus one log per run. **Rebuild from scratch** throws away what an interrupted build left.
**Licenses** lists the notices of everything the APK carries.

## How the on-device build works

- **On the PC** (`CMakeLists.txt`, option `BLACKQUEST_ONDEVICE`, off by default): everything the normal build puts
  in `libmain.so` except the recompiled code is built as a static library, `main_host`. That covers the SDK runtime,
  `src/`, `native/`, imgui, the vr stocks and TOTEST.md, with the same sources and flags. The *host kit* is
  `libblackhost.a` and glslang's archives, with debug info stripped, plus `image_symbols.h` (names and addresses from
  `config/game.toml`) and `europe.patch`. A stub library, `libblackquest_deps.so`, links SDL3 and the OpenXR loader
  so that they and `libc++_shared.so` go into the APK. `libblackquest_spawn.so` starts the tools and reports their
  peak memory. Nothing of the game is built: only `generated/game/image_symbols.h` is read, and the xbe SHA1 is the
  USA release's constant.
- **The APK** also carries clang 19.1.7 and lld (built from source, below) and xbe_recomp, all for arm64, as
  `lib*.so` in `nativeLibraryDir`. Its `assets/toolchain.zip` (13 MB) holds the NDK sysroot, clang's resource
  directory, the SDK's runtime headers and xdk folder, `config/game.toml` and the host kit. `toolchain.ver` is that
  archive's hash, and `hd_map.txt` and `licenses/` are there too.
- **On the headset**, `ondevice.BuildActivity`, the launcher, and `BuildService`, a foreground service with a wake
  lock, run `GameBuilder`:
  1. Unpack the toolchain.
  2. Find the xbe or extract it from the ISO, convert a Europe xbe, and check the SHA1.
  3. Run `xbe_recomp`.
  4. Check that the `image_symbols.h` it writes is the host's.
  5. Compile every partition with clang, one job per core (fewer when memory is short). There's no `-g`: the normal
     APK's `libmain.so` is stripped anyway.
  6. Link `files/game/libmain.so` with lld, using the PC link's flags (`--no-undefined`, `--fatal-warnings`): the
     objects, `--whole-archive libblackhost.a`, glslang, and the APK's own `libSDL3.so`, `libopenxr_loader.so` and
     `libc++_shared.so`.

  It writes `files/game/stamp` with the toolchain version, then deletes the sources and objects. `BlackActivity`
  (`BuildConfig.ONDEVICE`) loads SDL3 and that `libmain.so`. Without it, or when its stamp is from another
  toolchain, it hands over to the build screen. A static link keeps the PC build's symbol rules: the host's strong
  overrides win over the recompiled code's weak functions.
- **HD**: `HdConvert.java` ports `builder/HdPack.cs`'s conversion, and `HdJob` finds the pack and writes
  `textures_hd` beside the settings, where the game's loader looks. On the PC, all 563 pairs come out byte-identical
  to the Builder's output (`scripts/HdCompare.java`).

### Building the on-device APK

`ondeviceuild.bat` first, once: it downloads LLVM 19.1.7's source and builds clang and lld for arm64, plus the
compile test. Then `ondeviceuild-game.bat` builds `out\ondevice\BlackQuest-OnDevice.apk`:

1. xbe_recomp for arm64.
2. The host kit: `gradlew :app:externalNativeBuildRelease -Pondevice`.
3. `stage_game.py`, which stages into `out\ondevice\stage-game`.
4. `gradlew assembleRelease -Pondevice`.
5. `scripts\check_apk.py`, which fails if any xbe, image, texture or recompiled code is inside.

It needs `generated\game\image_symbols.h` from one normal `build.bat` run. From a worktree, set
`BLACKQUEST_TOOLS_ROOT` to the checkout that has `toolchain\`, `ref\` and `generated\`. Without `-Pondevice`,
`build.bat`, the Builder and Gradle build exactly what they always have.

PC checks:

- `python -I ondevice\scriptserify_game_pc.py <generated\game> <dir with libSDL3.so, libopenxr_loader.so,
  libc++_shared.so>` runs GameBuilder's compile and link lines with the NDK's Windows clang/lld and checks that
  nothing stays undefined.
- `HdCompare.java` compares the HD converter with the Builder's output.

# The compile test

## What it does on the headset

1. **Unpacks the toolchain** (first run only, or after an update) from `assets/toolchain.zip` into the app's private
   storage (`files/tc`): the NDK's arm64 sysroot (API 29, libc++ headers and libraries), clang's builtin headers,
   the NDK's compiler-rt builtins and libunwind, the SDK's `runtime/` headers, `harness/compat` and `xdk/` folder, the
   repo's `native/compat`, and `config/game.toml`.
2. **Checks the tools run**: `clang --version`, `lld -flavor gnu --version`, `xbe_recomp`. It also reports whether
   running a tool through a symlink in the app's data folder works. The test itself doesn't rely on that.
3. **Finds `default.xbe`** where the game looks for it: `/storage/emulated/0/Black`, its `assets` folder, the game
   app's own `Android/data/com.slimybirch.blackquest/files/assets` (Android 11+ normally hides this folder from other
   apps; the app tries anyway), and the `Black` folder on any SD card or USB drive. When there's no loose xbe, it
   takes `default.xbe` out of an `.iso` in those folders (an XDVDFS reader ported from `tools/xdvdfs.py`). It checks
   the SHA1 with the certificate's region/media patch undone (as `tools/xbe_sha1.py` / `CertSha1` do) against the US
   release's `c5bfed25…57713f`. If it doesn't match, the app says so and stops, unless you tick *run even if the
   sha1 doesn't match*.
4. **Recompiles** it: `xbe_recomp game.toml <xbe> <out> --xdk <sdk xdk>` writes about 107 MB of C++ into
   `files/work/generated/game`.
5. **Compiles** `x86_func_mapping.cpp` and the 64 `x86_recomp.N.cpp` with the same flags the root `CMakeLists.txt`
   and the NDK toolchain give the generated sources in a release build:
   `--target=aarch64-none-linux-android29 -O2 -g -std=gnu++20 -fPIC -fno-strict-aliasing -fsigned-char -w`, plus
   the NDK's defaults (`-DANDROID -ffunction-sections -fdata-sections -funwind-tables -fstack-protector-strong
   -D_FORTIFY_SOURCE=2 -DNDEBUG`). Files are compiled in parallel, biggest first. The full command line is in the
   log. Untick *-g* to compare times without debug info.
6. **Links** the objects into `libgame_test.so` with lld, using the same line the NDK's clang driver makes for a
   `-shared` C++ library (`-static-libstdc++`). Undefined symbols are allowed: only the generated code is built,
   not the SDK runtime, `src/` or `native/`, which would also need SDL3, glslang, imgui and OpenXR. The result is
   only a measurement. It isn't a usable `libmain.so`.

It runs in a foreground service with a partial wake lock, so taking the headset off or closing the panel doesn't
stop it. Runs **resume**: finished objects are skipped, and the recompile is skipped when its output for the same
xbe is already there. **Clean run** deletes `files/work` first, which is what you want for a timing. Objects with
and without `-g` are kept apart (`obj-g/`, `obj/`).

## What to tap

1. Copy `default.xbe` (or the disc image) into `/storage/emulated/0/Black` on the headset. The game's own folder
   already has it if BlackQuest found the game there.
2. Install `out/ondevice/BlackQuest-CompileTest.apk` and open *BlackQuest Compile Test* from Library → Unknown sources.
3. Tap **File access** and allow all files access, then come back.
4. Tap **Clean run**. Leave *-g, as the real build* ticked and jobs at `0` (auto: one per core, fewer if free memory
   is short). The status line, progress bar and log tail update live.
5. Wait for `DONE in …`. *Run / resume* continues an interrupted run. **Stop** kills the running compilers.

## Where the log goes

`/storage/emulated/0/Android/data/com.slimybirch.blackquest.compiletest/files/logs/`:
`run-<date>-<time>.log` for each run, plus `latest.log`, a copy of the last one. Each log has:

- the device, cores and their max clocks, total and free memory, and free storage
- the time of each step (`step unpack/tools/xbe/recompile/compile/link`) and a `SUMMARY` line
- for each file: wall time, CPU time, the clang's peak memory (`ru_maxrss` from `wait4`), and source and object
  sizes; on a failure, the last 30 lines of the compiler's output
- the highest per-clang peak, the lowest system `MemAvailable` seen, and every 15 s a monitor line with free memory,
  thermal status/headroom, battery temperature and the cores' current clocks (which shows throttling)

Per-file compiler output is in the app's private `files/work/obj*/<file>.txt`.

## How it's built (all on the Windows PC)

`ondevice\build.bat` does everything and skips steps that are already done:

1. Downloads the official `llvm-project-19.1.7.src.tar.xz` from github.com/llvm/llvm-project releases (sha256
   `82401fea…97501`) into `out\ondevice\src` and unpacks llvm, clang, lld, cmake, third-party and libunwind,
   without tests. LLVM 19.1.7 is the release closest to NDK r28c's clang 19.0.1.
2. `scripts\host-tblgen.bat` builds `llvm-tblgen`, `clang-tblgen` and `llvm-min-tblgen` for Windows (the
   portable `toolchain\llvm` clang-cl with VS Build Tools), because the cross build runs them.
3. `scripts\llvm-android.bat` cross-builds `clang` and `lld` with the NDK (arm64-v8a, android-29, `c++_static`,
   AArch64 target only, Release, no zlib/zstd/xml/terminfo, stripped) into `out\ondevice\llvm-android`. This takes
   about an hour the first time.
4. `scripts\recomp-android.bat` builds the SDK's `xbe_recomp` (`ondevice\recomp\CMakeLists.txt`, from the
   `ref\XboxXBE-Recomp` checkout, with the same zydis/toml++ tags as `tools\CMakeLists.txt`) for arm64 into
   `out\ondevice\recomp-android`.
5. `scripts\stage.py` copies the three executables as `jniLibs/arm64-v8a/lib{clang,lld,xbe_recomp}.so` and zips
   the toolchain into `out\ondevice\stage\assets\toolchain.zip`. It refuses to package any `.xbe`/`.iso` or
   `generated/` file.
6. Gradle (the repo's wrapper, `-p ondevice`) builds the APK, signed with the debug key, and copies it to
   `out\ondevice\BlackQuest-CompileTest.apk`.

Android (targetSdk ≥ 29) won't execute files from app data folders, so the tools ship as `lib*.so` with
`extractNativeLibs="true"` / `useLegacyPackaging`. They land in `nativeLibraryDir`, and the app runs them from
there: clang as the driver (`-no-canonical-prefixes`, explicit `-resource-dir`, cc1 runs in the same process, so
nothing is re-executed), and lld as `liblld.so -flavor gnu …` with the link line written out, so no `ld.lld` name
or symlink is needed. `libspawn.so` (`app/src/main/cpp`) starts them with `posix_spawn` and reads `wait4`'s
rusage for peak memory and CPU time.

`python -I ondevice\scriptserify_pc.py 12 --all` checks the staged toolchain on the PC: it unpacks
`toolchain.zip` and runs the app's own compile and link lines with the NDK's Windows clang/ld.lld (the arm64 ones
can't run on the PC) on the local `generated\game`, then fails if any header came from outside the archive.

## Sizes

The APK is about 56 MB: `libclang.so` is 80 MB (30 MB compressed), `liblld.so` 43 MB (18 MB), `libxbe_recomp.so`
1.2 MB, `libspawn.so` 0.3 MB, and `toolchain.zip` 8.7 MB (48 MB unpacked, 2733 files). On the headset a run needs
about 600 MB free: the toolchain is 50 MB, the generated C++ 107 MB, the objects about 240 MB with `-g`, and the
linked `.so` 118 MB.

Nothing of the game is in the APK or in git: the xbe is read on the headset at run time, and the recompiled code
and objects stay in the app's private storage. Uninstall the app to delete them.
