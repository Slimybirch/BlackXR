# BlackQuest notes

Addresses are x86 VAs in the **USA** `default.xbe` (image base 0x10000) unless said otherwise. Each entry says how
it was found. Sources: **bp** = black-pc `NOTES.md` (GPL-2.0, facts only, no code taken), **ba** = black-android
source (MIT, our base), **me** = checked here.

## 2026-11-18 — Phase 0

### Repo layout

- Repo root = black-android tree at `8e9c6fc` (2026-11-01, "fix: GENERAL options crashed the app"), copied without
  its git history: upstream history contains `ci/default.xbe.enc` (encrypted game code), which must never be in our
  git. Also dropped: `.github/workflows/build.yml` and `ci/` (the encrypted-xbe release CI, rule 3).
- `ref/` (gitignored, reading only):
  - `black-android` @ `8e9c6fc`
  - `XboxXBE-Recomp` @ `99078b1` — the commit black-android pins in both CMakeLists (`GIT_TAG 99078b11…`).
    The root and `tools/` CMakeLists now look in `ref/XboxXBE-Recomp` before `../XboxXBE-Recomp` and FetchContent,
    so the build uses this checkout (same commit).
  - `black-pc` @ `c065917` (Release 0.4.0, 2026-11-14) — GPL, read only.
  - `black-seamless-coop` @ `422eeaa` (2026-10-18) — matches the commit the prompt names.
- `build.bat` now takes `BLACK_ISO=<path>` or the first `*.iso` in `assets/`, `iso/`, then the repo root, so
  `Black.iso` stays where it is.

### The disc (me)

- `Black.iso`: XISO, game partition at offset 0 (`MICROSOFT*XBOX*MEDIA` at 0x10000).
- `default.xbe` from it (`tools/xdvdfs.py`): 2,813,952 bytes.
  - SHA-1   `82d0588124e70102ee650f8969c0a56374476234`
  - SHA-256 `42eb02fcd811f57e003e3c144dc2e1ee15445f53d172ed23711573dfbefb3cf3`
  - matches **neither** listed hash (NTSC-U `df2739c3…68f6`, PAL `67f35121…30f0`).
- Why: the certificate was patched by the dump tool. Title `Black` 0x45410083, version 2, xbe time 2006-01-09
  18:22:23, cert time 2006-01-24 05:01:34, entry 0x25A3F, XDK 5849 — all equal to black-pc's NTSC-U report
  (`notes/phase1-xbe-report.txt`). Different: **region 0x7** (was 0x1 NA) and **allowed media 0x400001FF** (was 0x202),
  the usual region-free + any-media patch.
- All 13 section SHA-1 digests in the header match the section data: code and data are untouched.
- Setting cert +0x9C = 0x202 and +0xA0 = 0x1 gives SHA-256 `df2739c3…68f6` exactly → **NTSC-U (USA)**.
  Stock US SHA-1 (for `kImageSha1`): `c5bfed25449c8212d7a976f15246e87ead57713f`.
- Effect today: none for a build from this ISO. CMake hashes whatever xbe is in `assets/` into `kImageSha1`, and
  the app on the headset hashes the xbe from the same ISO, so they match. But an APK built from a stock xbe would
  reject this ISO, and vice versa. TODO (Phase 10 Builder, and `game_files.cpp`): normalise those two cert fields
  before hashing, accept only if the section digests also check out.

### Baseline on the Quest 3 (2026-11-18)

- Native build (Gradle) 4 m 32 s after the recompile; APK 22.3 MB. `adb install -r` ok.
- Storage: `adb shell appops set com.slimybirch.blackquest MANAGE_EXTERNAL_STORAGE allow` works on Horizon OS
  (Android 14, UP1A.231005.007.A1); no in-app dialog needed after that. ISO pushed to `/sdcard/Black/Black.iso`
  (adb push 221 MB/s over USB). Game found it: "574 files", xbe sha1 82d05881… matched.
- Launched by `monkey` with the headset **asleep** (off the head): SDL window 1280x800 @ 72 Hz; activity went
  onResume → onPause → onStop within 0.1 s; `d3d: renderer init failed` with no `vulkan:` error line (so a silent
  early return in `VulkanBackend::Init`, likely surface/size), then **SIGSEGV in `vkCreateImage`** on the render
  thread: `EnsureBackend` (`src/d3d/d3d8.cpp:305`) logs the failed Init and carries on with a dead backend. Base
  port bug; harmless while awake if Init succeeds.
- **Headset worn (user, 2026-11-18): it runs.** Flat window from Unknown Sources; GPU Adreno 740, Vulkan 1.3.295,
  driver 80345009; display reported 1280x800 @ 72 Hz. Session 44 s, quit through the port's exit menu, `Exit (0)`.
  Log line `quit: ConfirmWarning, FEAudio failed` (`src/game/exit_menu.cpp:173`): the quit page's sound clips
  weren't found; the quit still works. Cosmetic, not chased.
- So the asleep crash is only the launch-while-off case. TODO: bail out cleanly (or wait for a surface) when
  `Init` fails instead of crashing — moot once OpenXR owns the session (Phase 1).
- User, 2026-11-18, second session (3 min, played): "played really well on the headset, no framerate drops".
  Log clean apart from the FEAudio quit line; `Exit (0)`.
- **europe.patch out of the repo** (user, 2026-11-18: nothing close to game files shipped). It is black-android's
  PAL→US xbe patch, built from the game's bytes. `src/common/europe.patch` deleted and gitignored; `CMakeLists.txt`
  takes it from `ref/black-android` or downloads it from raw.githubusercontent at black-android `8e9c6fc7…` and
  checks SHA-256 `3cb0f57b…c390`, into the CMake build dir. Fallback: empty patch = US disc only, with a warning.
  README tells builders this. The Builder (Phase 10) will do the same fetch.

### Package rename (user ok 2026-11-18)

- `com.racas.black` → `com.slimybirch.blackquest` (Gradle `namespace`/`applicationId`, Java package dir, JNI
  names `Java_com_slimybirch_blackquest_BlackActivity_*` in `native/input.cpp`). App name "BlackQuest" (strings.xml,
  storage dialogs, FPS watermark, `settings.gradle`). Device data now in
  `Android/data/com.slimybirch.blackquest/files`. Game folder unchanged: `/storage/emulated/0/Black`.
- UpdateChecker → `Slimybirch/BlackQuest` releases; the dialog no longer offers an APK download (none can exist:
  each APK is built from the player's disc) and says to run the PC launcher to rebuild and reinstall.
- Credits: SUPPORT row (black-android author's donation link) removed at the user's request, 2026-11-18; the
  author's credit, YouTube and GitHub rows stay.
- Wireless adb works (the headset was paired already, mDNS `adb-2G0YC5ZG6L0989-…._adb-tls-connect._tcp`):
  `adb install -r` over Wi-Fi keeps the storage appop.

### HD texture pack inventory (me, counted 2026-11-18)

`BLACK_HD_Reimagined_Texture_Pack/` — "BLACK HD Reimagined", PCSX2 replacement pack for the **PS2 USA release
SLUS-21376**.

- `SLUS-21376/replacements/`: 1,324 textures, flat folder, named by PCSX2 hashes
  `<tex hash>-<clut hash>-<tex0 bits>` (e.g. `108d09fad126df42-f541a70889ace26c-00001dd4.dds`).
  - 1,204 DXT5 + 7 DXT1 `.dds` (1,211) and 113 `.png`.
  - sizes: mostly 2048 px (709) and 1024 px (431), a few up to 4096.
  - 4.5 GB. Plus a Windows `desktop.ini` in the folder (ignore).
- `BLACK HD Reimagined.ini` is **not** a texture setting: it is a **ReShade** preset. Techniques, in order:
  Sepia/Tint (strength 0.10, tint 0.55/0.43/0.42), qUINT sharpen (0.294, depth + RMS mask), PD80 Bonus LUT
  (#2, intensity 0.513, chroma 0.245), Vignette (amount -1, radius 2, ratio 2.342), PD80 Cinetools LUT (#7, full),
  BaBa FakeHDR (preset 2, 0.555). Nothing the texture loader needs. A light grade like this could be an optional
  post effect later; not planned.
- Two install PDFs (EN, PT).
- The port runs the **Xbox** code with Xbox textures (swizzled, DXT/palettised), so PS2 hashes will not match:
  Phase 8 matches images visually and re-keys them by our own Xbox hash.

### Toolchain on this PC (me)

- Found: git 2.x, Python 3.11, adb 1.0.41 (34.0.5, `C:\Users\codyp\platform-tools`), VS Build Tools 2026
  (MSVC 14.51, at `S:\Microsoft Visual Studio18BuildTools`; vswhere finds it with VC.Tools.x86.x64, so `build.bat`'s
  check passes), VS Community 2022 (no C++ workload).
- Missing: Android SDK (platform 34), NDK 28.2.13676358, CMake 3.31.6 (SDK package; also gives ninja), JDK 17–21.
  No Clang in VS: `build.bat` falls back to the NDK's clang-cl for the recompiler, fine.
- adb: no device connected at the time.
- Installed (user ok, 2026-11-18) into `toolchain/` (gitignored), portable, nothing system-wide:
  `toolchain/jdk17` = Temurin 17.0.21+9 (Adoptium API zip); `toolchain/android-sdk` = cmdline-tools
  `commandlinetools-win-13114758` + platforms;android-34, build-tools;34.0.0, platform-tools, ndk;28.2.13676358,
  cmake;3.31.6 (SDK licences accepted). `build.bat` prefers these when present. This is also the layout the Phase 10
  Builder can download to.
- Baseline `build.bat` run started 2026-11-18; log in `out/build-baseline.log`.
- **Build fixes for VS Build Tools 2026** (2026-11-18, found by running the recompiler build by hand; `build.bat`
  sends that step's output to nul):
  - MSVC 14.51's STL defines its "doom function" as `__builtin_verbose_trap` under clang; the NDK's clang-cl
    19.0.1 doesn't have it → 7 errors in `xmemory`. `tools/CMakeLists.txt` defines
    `_MSVC_STL_USE_ABORT_AS_DOOM_FUNCTION` (the STL's own switch, `__msvc_doom_core.hpp`).
  - **Not enough**: MSVC 14.51's `yvals_core.h` refuses any clang below 20 (STL1000, "expected Clang 20 or newer")
    and its `type_traits` uses clang-20 builtins. The NDK's clang-cl is 19.0.1. MSVC `cl.exe` can't build the
    recompiler either (the SDK's `tools/recomp/*.cpp` use `__attribute__`). Needs a Clang ≥ 20 for Windows: VS
    "C++ Clang tools" component (build.bat already prefers `%VSDIR%\VC\Tools\Llvm`) or LLVM 20.1.8 portable.
    The abort() define stays: harmless and still needed with a newer STL under clang.
  - **Fix**: LLVM 20.1.8 portable (`clang+llvm-20.1.8-x86_64-pc-windows-msvc.tar.xz`, 940 MB, llvm/llvm-project
    GitHub release; user ok 2026-11-18) in `toolchain/llvm`; `build.bat` prefers it. Recompiler builds; recompile
    of the xbe: 15,042 functions, 680,140 instructions, 457 jump tables, 64 partitions (`generated/game`, 68 files).
    Logs a few hundred "unimplemented" rare opcodes (aas, les, iretd…): data decoded as code in gap fill, expected.
  - `NoDefaultCurrentDirectoryInExePath=1` in this environment: cmd doesn't run `gradlew.bat` from the current
    folder by bare name ("not recognized"). `build.bat` now calls `"%~dp0gradlew.bat"`.
  - Git Bash rewrites `/sdcard/...` into `C:/Program Files/Git/sdcard/...` for adb: use `MSYS_NO_PATHCONV=1`.
  - Its `VsDevCmd.bat` calls `vswhere.exe` by name: `build.bat` puts the VS Installer folder on PATH first.
  - Rewriting `build.bat` with Python's text mode turned it into LF; `.gitattributes` wants CRLF for `*.bat`, and
    cmd's `goto` labels need it. Edit it with a CRLF-preserving tool.

### VR plan — where things are

**Camera, view, projection**
- Game code reads D3D device fields directly: transforms at device +0xC60 + State·0x40, Xbox D3DTS order VIEW,
  PROJECTION, TEXTURE0-3, WORLD0-3; viewport {X,Y,W,H,MinZ,MaxZ} at +0xEE0 (bp). In ba the device copy is written
  by `D3DDevice_SetTransform` (`src/d3d/d3d8.cpp:725`, `XDK_CDevice_Transforms`), also into
  `g_state.transforms[]` that the render thread copies (`render_thread.cpp:87-90`).
- **World shaders get a combined WVP in VS constants**: FUN_0016F770 copies VIEW/PROJECTION/viewport into the
  renderer context (`*0x2D67F4` +0x70/+0xB0/+0x170), multiplies (FUN_00022424) and uploads WVP with
  SetVertexShaderConstant4 at slot 10 (= c-86) (bp). In ba, the four VS-constant HLE entry points
  (`d3d8.cpp:899-927`) write `g_state.vsc[]`. → Phase 2 per-eye correction goes in clip space on draws using the
  main camera: `P_eye · T_eye · P_game⁻¹`, or rebuild WVP from WORLD·VIEW_eye·PROJ_eye where WORLD is known.
- First-person view matrix: player object (ebx in FUN_001E5FA0, also `*0x2D45D4 + 0x30`) builds it in FUN_001DFD90
  (only caller 0x1E5FE1): yaw `[[obj+0x324]+0x18]` deg, pitch `+0x1C`, smoothed position +0xA0, eye height +0x104 =
  y + [obj+0x2E0] - 0.2 (store at 0x1DFFEC). Rows at +0xD0 **left** (right-handed), +0xE0 up, +0xF0 forward,
  +0x100 eye (bp). ba uses the same offsets (`hooks.cpp` kPlayerForward 0xF0, kPlayerEye 0x100).
- Camera manager `*0x2D12B8` runs 14 controllers in FUN_002033A0; FUN_002007D0 copies the player matrix into its
  quaternion +0x760 / position +0x770, built back into +0x7E0..+0x810 (bp). FOV in degrees at camera +0x750
  (horizontal, near 1.2, aspect +0x74) (bp). ba hooks the FOV at 0x1BB2D6 (`FieldOfView`) and zoom at 0x1BB2BA.
  → Phase 3 head pose: likely inject after FUN_001DFD90 / at FUN_002007D0 so body yaw drives movement and the head
  pose only the rendered view. Co-op's spectate also writes these rows (player +0xD0) — Phase 9 overlap.
- Gun is placed from the view matrix (0x14DE0 at 0x1E6150), pulled out of walls by line test FUN_001DAFF0 (bp).

**Viewmodel (gun + arms)**
- Draw list 5 (`kGunDrawList`, `src/game/layout.h:46`) = first-person models, drawn through FUN_00176F60 (ba hooks it
  in `hooks.cpp:209`: `d3d::ViewScale(g_gun)` around the list). bp: list at renderer `*0x2D67F4 + 0xCAE4`, drawn by
  FUN_001EE820 at 0x1EE97C (or 0x1EEB2B after the effects pass when `[[0x2D1990]+0x830D4] == 1`).
- Muzzle flash / locators: ba moves them for the viewmodel FOV — `FlashSprite` 0x16B312, `GunEffect` 0x176C6E,
  `GunEffectStart` 0x162A20, `TracerStart` 0x1E285F, muzzle matrix FUN_001D2860 (tracer callers 0x1DBAAB,
  0x1DC4D4). Same points move effects to the hand in Phase 4.
- Sway FUN_001E5FA0 eases the weapon (+0x4CC/+0x4D0) toward look values (bp); ba scales it at 0x1E6392/0x1E644A.

**Aim and fire**
- Player input FUN_001EC450 (ecx = player controller; binding table `*0x2F3BD4`): look +0xD8/+0xDC, then
  FUN_001BD3F0(vertical, horizontal) integrates turn rates; aim flag +0x45, toggle mode +0x103 (bp).
- Auto-aim pulls the view (FUN_001D1E40, 30 m query FUN_001CDA30 along camera matrix `[ebx+0x8C]+0xD0`) — not bullet
  correction (bp). ba's `AimAssist` hooks 0x1ECE64/0x1DCDAB. Turn it off in VR.
- Fire: weapon state machine FUN_001EEFD0 (state +0xD8, wait +0xDC; ba wraps it at `hooks.cpp:359`); ammo decrement
  at 0x1EFBBB (clip, word +0x18) / 0x1EFBC5 (total +0x14) (bp+ba). Player fire request at player +0x32C (ba).
- Bullets start from the game's own muzzle matrix (ba comment: "the game's own stays where bullets start").
  **Not yet found**: the function that builds the fire ray (origin + direction) for hitscan and projectiles —
  Phase 4 work, start from the shot struct (`bullet +0x70` → shot, shot +4 → weapon) and callers of FUN_001D2860.

**Reload**
- Weapon controller (char +0x29C) state +0xD8: 0 idle, 1 firing, 4 magazine reload (~1.5 s, entered at 0x1EF4E9 /
  0x1BB3AC), 8 refill-to-end (refill is an animation event, handler near 0x1E89BE → FUN_001BAF70), 5/6 shotgun
  shell-by-shell (0x1BB385, flag +0xC7) (bp). Jump table 0x1F0150, byte index 0x1F0188.
- Ammo object at weapon +0xF4 (alt/underbarrel +0xF8): total +0x14, clip +0x18 (ba `hooks.cpp:322-326`).
- Reload blur: post controller `*0x2D1990 + 0x830A0` mode 1, started by FP animation handler FUN_0017B130 for names
  ending `101`/`501` (not `FP_RPG`) and `180` (shotgun loop start); `182` ends it (bp). ba switches it at 0x17B239
  (`ReloadBlur`) / 0x17B31C (`ReloadBlurHold`).

**Grenades**
- Count: char +0x286 (uint16) (ba `cheats.cpp`).
- Character animation event FUN_001E8830 (64-bit hash, then pointer to the character); the throw event takes a
  grenade at 0x1E8934 (ba). **Spawn (position/velocity/fuse) not yet found** — Phase 6: follow from 0x1E8934.
- Grenades are host-synced world objects in co-op (Phase 9).

**Screen-space passes** (bp, mission 2 frame of reference: ~520 scene draws)
1. scene (stereo), 2. depth downsample (640x480 Z24S8 read as A8R8G8B8) into 160x120/80x60, 3. blur ping-pong
160x120↔80x60, 4. **DOF composite** (SRCALPHA into the back-buffer alias), 5. **first-person weapon**, 6. **bloom**
(ONE/SRCALPHA add), 7. **colour grade** (dot(t0, green) × tint, alpha 0.1), 8. **HUD**.
- **Light shafts / lamp cones**: drawn into 160x120 0x02DB0000 with the scene's view-projection, depth-tested
  against a 160x120 depth copy — world-space geometry at low res: needs per-eye matrices too.
- **Reload blur** = post mode 1 (above). **Fades and brightness** = the game's gamma ramp, FUN_001762B0 per frame
  (bp); ba has an `Op::Gamma` on the render thread.
- **HUD**: not Apt; the game's 2D overlay node list walked by FUN_00021260 (from FUN_000DA4B0), pre-transformed
  640x480 `DrawVerticesUP` through the sprite flush 0x2AC1E < 0xD4CA1 (bp). Sniper scope (WpnScope.bin) and hit ring
  (Ring.bin) are Apt. ba: `HudItem` hook at 0x2139D, `DrawOverlay` 0x20F8BF. → separate quad layer.
- **FMV**: film player at game object `*0x2D45F0` + 0x2026C, state +0x1A8 (bp; ba `SkipVideo` 0x20F0DE). XMV
  decoder. → virtual screen.
- **Menus**: Apt (`FEMain.bin`, `PseMenu.bin` for pause); ba `MenuTick` 0x124351 etc. → virtual screen.

**Frame step**
- Fixed world step chosen at start-up (NTSC 1/30 at 0x2F3A38) (bp). ba instead keeps 1/30 and scales timers to the
  real frame time (`FrameTime`, timer hook FUN_000BE3F0, physics `PhysicsTime` 0x1F11CD and many per-step fixes).
  So any display rate already plays at speed in ba; 72 Hz needs no new step constant, but each "per frame" leftover
  must keep using `FrameShare()`.

**Render pipeline risk for stereo (ba)**
- `render_thread.cpp` records calls on the game thread and replays them on a Vulkan thread, reading vertex, texture
  and surface memory **at replay time**. Replaying a frame twice (per eye) means the second replay may see memory the
  game already changed for the next frame. Phase 2 must either replay both eyes in one pass per draw (multiview /
  two passes per command before the fence releases) or snapshot dynamic buffers. Multiview (VK_KHR_multiview,
  Vulkan 1.1 core) with per-eye matrices in a push constant is the cleanest fit.

## 2026-11-18 — Phase 1 (OpenXR bring-up, theater mode)

- Loader: Khronos `org.khronos.openxr:openxr_loader_for_android:1.1.63` (Apache-2.0) from Maven Central, as a
  Gradle prefab package; CMake `find_package(OpenXR CONFIG)` → `OpenXR::openxr_loader`; `libopenxr_loader.so` in
  the APK. Newest on Maven at the time: 1.1.65.
- Manifest: `android.hardware.vr.headtracking` (required, v1), `org.khronos.openxr.permission.OPENXR(_SYSTEM)`,
  `<queries>` for the runtime broker providers and the runtime/API-layer services (Android 11 package visibility),
  `com.oculus.supportedDevices` = quest3|quest3s|quest2|questpro, `com.oculus.vr.focusaware`, launcher intent also
  `com.oculus.intent.category.VR`, orientation `landscape`.
- `native/xr.cpp` / `xr.h`: loader init (XrLoaderInitInfoAndroidKHR with the activity as a global ref), instance
  (XR_KHR_android_create_instance + XR_KHR_vulkan_enable2, API 1.0), HMD system, Vulkan instance/physical
  device/device made through the runtime, session, LOCAL space, one 1920x1080 swapchain for the virtual screen.
  - Colour: swapchain `R8G8B8A8_SRGB` with MUTABLE_FORMAT, views `R8G8B8A8_UNORM`: the game's gamma-encoded bytes go
    in unchanged and the compositor reads them as sRGB (a plain UNORM chain would be read as linear = too bright).
  - The screen is an `XrCompositionLayerQuad`, 3.2 m wide, 2.6 m in front at eye height in LOCAL space (≈63°),
    no projection layer: the runtime's empty dark space is the "room"; it does reprojection and recentring.
  - Frame loop on the Vulkan render thread in `VulkanBackend::Present`: PollEvents → xrWaitFrame (paces the game at
    the display rate) → xrBeginFrame → acquire/wait image → `DrawFrame` into it (same blit/filters/ImGui as the flat
    path; final layout COLOR_ATTACHMENT_OPTIMAL) → Submit → release → xrEndFrame with the quad.
  - Session states: READY → xrBeginSession(PRIMARY_STEREO); STOPPING → xrEndSession; EXITING/LOSS_PENDING →
    SDL_EVENT_QUIT. Not running: no frame wait, 10 ms sleep so the game doesn't spin.
  - Fallback: `xr::Init` fails without a runtime → the flat Android path runs unchanged.
- `native/vulkan.cpp`: `xr_` flag; under XR no window surface, no VK_KHR_swapchain, GPU from
  xrGetVulkanGraphicsDevice2KHR, any graphics queue; `CreateSwapchain` fills `swap_images_/views/fmt/extent` from
  the XR swapchain so `DrawFrame`, ImGui and the filter pipelines are untouched.
- Input (`xr::ApplyPad`, called in `input::Poll` before the sticks are shaped), Touch → Xbox pad:
  sticks → sticks; triggers → LT/RT; A B X Y → A B X Y; right grip → black, left grip → white; stick clicks →
  L3/R3; left menu: tap = START, hold ≥ 0.5 s = BACK. No D-pad on Touch (menus move with the stick). A paired
  Bluetooth pad still works: the further-pushed value wins. No haptics yet (Phase 4).
- Not handled yet: Android dialogs (storage access, update notice) don't show in an immersive app — storage is
  granted by `appops` for now; the update notice needs moving onto the virtual screen (Phase 7).
- Build: 3 m 04 s incremental. Wireless adb dropped ("offline", then no answer) while the headset was charging,
  probably asleep.
- **First XR run (2026-11-18, installed over Wi-Fi, launched by monkey, proximity sensor off by the user):**
  loader found no runtime broker (`Null cursor` for both content providers) and fell back to the system manifest
  `/odm/etc/openxr/1/active_runtime.aarch64.json` — fine, that is Meta's runtime. Runtime "Oculus 209.174.0",
  system "Meta Quest 3", screen swapchain sRGB, 3 images. Session READY → SYNCHRONIZED → VISIBLE → FOCUSED,
  app load 1.23 s to BeginSession. VrApi: `FPS=72/72, Stale=0, Tear=0`, App 1.8 ms, GPU% 0.20, CPU% 0.55,
  1 layer. SDL now reports the display as 4128x2208 @ 90 Hz (the immersive panel; not our frame rate).
  The `XR_ERROR_CALL_ORDER_INVALID` lines in logcat at launch are another process (pid 4409), not ours.
- **User's headset run (2026-11-19):** "all good" — picture, Touch controls, menus, mission 1. Headset removal
  not tested (proximity sensor off in dev mode). Exiting: the first run had to be force closed; the second run quit
  from the game's own Quit → Yes and closed cleanly (`black.log`: `Exit (0)`, no tombstone or ANR in dropbox).
  The `quit: ConfirmWarning, FEAudio failed` line before it is the base port's quit page failing to borrow the
  title menu's click sounds; harmless, the quit still works.
- **Exit fix (me, 2026-11-19).** Cause of the hang, from the code: the runtime's events were only read in
  `xr::BeginFrame`, on the render thread, inside a present. In the background (`SDL_EVENT_WILL_ENTER_BACKGROUND`)
  the game thread parks in `game::WaitWhileUnfocused` before presenting, so nothing read STOPPING/EXITING; and the
  old EXITING handler pushed `SDL_EVENT_QUIT` to SDL's thread, which SDL blocks while the activity is paused
  (`SDL_HINT_ANDROID_BLOCK_ON_PAUSE`, default on). Now:
  - a watch thread polls the runtime's events every 20 ms under `g_session_lock`, which the render thread holds from
    BeginFrame to EndFrame (one display period at most), so STOPPING → xrEndSession happens even while paused;
  - EXITING / LOSS_PENDING / instance loss → destroy session + instance and `kernel::Shutdown(0)` from that thread;
  - the app's own quit (`SDL_EVENT_QUIT`/`TERMINATING` in `Dispatch`) → `xr::Shutdown()` first (500 ms timed lock,
    then destroy session + instance), so the runtime never waits on a dead process;
  - session state changes are logged at report level now (they're in `black.log`).
  Checked on the headset: launch → states 1-5 (FOCUSED); Home → VISIBLE, SYNCHRONIZED, STOPPING, IDLE, then
  Horizon finishes the activity → `xr: app quit, session closed`, process died 0.3 s after
  `IMMERSIVE_APP_EXITED`, no crash/ANR. On Quest, Home closes an immersive app (no background state to resume).
  Runtime is now 210.135.0 (updated overnight).

## 2026-11-19 — Phase 2 (true stereo): design

What the code says (me, reading `render_thread.cpp`, `native/vulkan.cpp`, the SDK's `gpu/shaders.cpp`):
- The title's thread records calls into batches of 64 commands (`Threaded`); the render thread executes a batch,
  then sets `done_` to its id. Every title-side wait (fence, busy resource, read-back, frame) is a wait on `done_`,
  so **guest memory a batch reads stays valid until that batch is marked done**.
- Each `Draw` reads vertex/index/texture memory when it runs (`VulkanBackend::Draw` copies vertices into the upload
  ring then), and the state arrives as byte deltas applied to `state_`.
- Vertex shaders end in the SDK's `kVsEpilogue`: the program's screen-space `oPos` (pixels, depth units, clip w) is
  turned back into Vulkan clip space `q`, then `o.pos = q`. That's the one place a per-eye clip-space matrix goes:
  `o.pos = mul(E[eye], q)`, with `E = F · P_eye · T_eye · P_game⁻¹ · F` (F = diag(1,−1,1,1), the y flip the
  epilogue applies), P_game from `transforms[D3DTS_PROJECTION]` of the draw, P_eye from the OpenXR per-eye FOV
  with the game's near/far. E = identity for draws that aren't the world camera (2D, HUD, post passes, an
  orthographic or missing projection).
- Pixel shaders sample render targets as `Texture2D` (`tex%d.Sample`), so making targets array layers
  (multiview) would mean rewriting generated pixel shaders and every copy/blit/read-back path.

Two ways to get two eyes:
- **A. Multiview** (VK_KHR_multiview): every target a 2-layer image, render passes with viewMask 0b11, the VS
  matrix chosen by `SV_ViewID`, pixel shaders sampling targets as `Texture2DArray` at the view index; copies,
  read-backs, depth copies, shrinks, feedback copies and clears all made layer-aware. One pass, cheapest GPU, but
  it touches the shader generator's output and ~15 backend paths.
- **B. Replay each batch twice** (chosen): the render thread executes a batch for the left eye, keeps it, and
  replays it for the right eye with the right-eye target set and matrices before marking it done, so the right eye
  reads the same guest memory the left did. Targets are looked up through a per-eye map, so render-to-texture
  passes (shadows, DOF, light shafts, bloom) stay per eye with no shader change beyond the VS matrix. Ops with side
  effects outside the GPU run once (read-back `Sync`, `RecordLate`, `Flush`, reports, `Gamma`); `Present` after
  both eyes. To keep eye switches (render pass store/load on the Adreno) down, the right-eye replay is deferred
  while nobody waits: batches pile up with the left eye done, and the right eye catches up when the title waits on
  one of them or at Present — about 1–2 switches per frame instead of one per batch.
- OpenXR side: a projection layer with one 2-layer (or two) swapchain(s) at the recommended size × a scale option;
  the per-eye `XrView` pose/FOV from `xrLocateViews` each frame; the quad screen stays for menus/FMV (Phase 1).
- Order of work: (1) projection layer + per-eye swapchains showing the mono frame in both eyes; (2) per-eye target
  sets and the double replay; (3) the VS matrix with P_game⁻¹ and IPD from the views; (4) pass classification —
  HUD to a quad layer, post passes checked per eye; (5) world scale (units per metre) and render scale option.

## 2026-11-19 — Phase 2, first stereo build (me)

- `adb exec-out screencap -p` on the Quest 3 returns the compositor's output for both eyes (4128x2208, lens
  warped): stereo can be checked over Wi-Fi without wearing the headset. `adb shell input keyevent KEYCODE_ENTER`
  reaches the game's menus (keyboard Enter = confirm), but the main menu remembers its last choice (CREDITS after
  one run), so Enter alone doesn't reliably reach a mission.
- OpenXR: two swapchains at the recommended 1680x1760 per eye (max 8192), projection layer in LOCAL space with
  the views located one frame ahead (draws run before the present that waits for the headset), the quad screen
  kept: `xr::ScreenImages()` = left eye's 3, right eye's 3, screen's 3.
- **glslang trap**: `[[vk::push_constant]] EyePc eye_pc;` (a struct variable) compiles to a member of the `$Global`
  uniform block, so the matrix read zero and every vertex collapsed (black eyes). `[[vk::push_constant]] cbuffer
  EyePc { row_major float4x4 eye_m; };` is a real push constant (checked with the NDK's glslc + spirv-dis).
- **Which draws get the eye matrix**: depth test alone was wrong — menu/title draws (Apt, their own camera)
  went through the device projection of another camera and left the screen. Now only draws made inside the game's
  draw-list function `sub_00176F60` (hooked in `hooks.cpp` already for the viewmodel) count: `d3d::SceneDraws`
  marks them in transform slot 4 (unused by D3D8; sent to the render thread with view/projection), and the draw must
  also be depth tested, not ZFUNC ALWAYS, not pretransformed, with a perspective projection.
- Frames with no marked world draw (menus, films, loading, briefings) go on the theater screen quad as in Phase 1;
  frames with any go to the stereo layer. Menus checked over screencap: on the screen, both eyes, 72/72 fps.
- Logged every 5 s at report level: `stereo: N draws, W world, U unmoved; front WxH; proj ...; eye ...`.
- Debug files in the app folder (`Android/data/com.slimybirch.blackquest/files`), read at start:
  `stereo_off` (theater only), `stereo_nohead` (eye offsets only, no head pose: desk screenshots),
  `stereo_noeye` (both eyes, matrices left identity).
- Not verified yet: a level in stereo (needs the user), the gun (draw list 5 is drawn with `d3d::ViewScale`, which
  changes the viewport constants the eye matrix doesn't know about: may sit wrong until Phase 4), shadow maps (if a
  light's camera is perspective and drawn through a draw list, it would wrongly get the eye matrix), and world
  scale (1 unit = 1 m assumed, `kUnitsPerMetre` in vulkan.cpp).

## 2026-11-19 — Phase 2, second build: pass classification (me, after the user's first level test)

User's level test: depth good, smooth head look, 72 fps, menus float. Problems: gun far off to the left; buildings
and enemies missing when the head turns off the aim (enemies still shoot); hud and effects (dust, bullets,
explosions) doubled, not fused; view a little low.
- **Culling**: the game culls by its own camera, 70° hip FOV widened to ~83 x 51° here (proj 1.132 / 2.116), while
  the eye shows ~104 x 96° anywhere the head points. black-pc NOTES: the FOV at camera +0x750 is horizontal and
  widening it (their --fov 100) widens culling with no gaps. In stereo the FOV hook (`FieldOfView`, 0x1BB2D6) now sets
  160° (about 145° tall on the game's 16:9 view); the drawn view doesn't change since the eye matrix undoes the
  game's projection. Scripted cameras write their own FOV after this, so cutscenes still cull narrow. Head turns past
  ~70° off the aim still cull: the real fix is the Phase 3 decoupled camera following the head. Watch for lower LODs
  if the game picks them by projected size.
- **Effects**: black-pc NOTES name the effects pass FUN_00178C80 (particles FUN_0015B380) and shell casings
  FUN_00173650, outside the draw-list function, so they had no scene mark and kept identity in both eyes. Now a
  draw is world when it is marked (draw lists) **or** uses the exact projection of the last marked world draw of the
  same eye's replay, and is depth tested, not pretransformed, perspective. Light shafts (scene projection, 160x120)
  take the same path. The remembered projection is cleared after a theater frame.
- **Gun**: `SceneDraws` now marks the gun list 2 (world lists 1). The gun's eye matrix uses only each eye's offset
  from the head's middle, not the head's position in the room, so it no longer slides when the player stands away
  from where the session started (LOCAL space origin), the likely cause of "off to the left". In stereo
  `d3d::ViewScale` is left at 1 (g_gun = 1): the viewmodel FOV scale would have widened the gun's view-space place.
- **HUD**: the 2D layer's Begin/End (sub_000D99A0 / sub_000D3740, hud.cpp) at the screen's width, game or Flash, set
  `d3d::Overlay` (transform slot 4, [1]). In a frame after a world frame those draws get `HudMatrix`: the target's
  clip position becomes a point on a head-locked plane 1.5 m ahead, ±30° wide, the screen's 16:9 tall, seen from each
  eye's offset; depth 1e-4 so it's in front. Before, each eye showed it at the same spot of its own asymmetric
  frustum, which doesn't fuse.
- **Height**: the view follows the headset up and down (local space, origin where the session started) plus
  `kEyeRaise` 0.05 m (user: 0.15 was too high, down 10 cm).
- **Real crouch** (`src/game/vr_body.cpp`, user asked for it with the button kept): the game thread's pad filter
  (port 0) reads the head height (`xr::HeadHeight`, from the located views) against the highest seen; 0.35 m under
  it holds the crouch button (left stick click, the default binding, action 12 per black-pc) until back within
  0.25 m. A toggle-crouch game stays down after the release, so 0.6 s later, still down, one 150 ms press stands it.
  While that crouch is the headset's, `game::VrViewLift` = standing stance − stance (player +0x2E0, read 1.65
  standing) is added back to the view, so the view drops by the player's real crouch only. The button alone crouches
  the game's way. Logged every 5 s: `vr body: head, top, stance, stand, crouch real/ours, lift`.
- The stats line (every 5 s) now counts `world (effects)`, `gun`, `hud`, `flat z` (pretransformed, depth tested,
  off the 2D layer: CPU-projected effects would show there) and `unmoved`.
- Checked here: builds, menus/films on the theater screen, no crash. One run reached the first level over adb
  (Enter x4 from the title, Enter x3 over the films): ~20k effect draws, 1440 gun, 8640 hud, 0 `flat z`, 0 unmoved
  per 5 s, cull projection 0.140 / 0.261. Later runs fell back to the title's attract films; the crouch isn't
  tested in play (desk headset).

Headset checklist (second level test):
1. Look around a street: buildings/enemies stay drawn within ~70° of the aim; note where they pop.
2. Dust, bullets, tracers, explosions, muzzle flash, smoke: single and at depth, not doubled.
3. HUD (ammo, health, prompts, pause menu over play): one sharp image, readable, not doubled.
4. The gun: where it sits, size, whether it moves when you step sideways.
5. Height feels right; shadows/light shafts look the same in both eyes.
6. After, pull the log (stats lines) for the `flat z` and `unmoved` counts.

## 2026-11-19 — Phase 2, third build: far cars, muzzle flash (me, after the user's second level test)

User: height right, real crouch works, nothing culled looking away, effects single, HUD sharp, gun in place. Left:
the muzzle flash 4-5 inches left of the barrel; cars far off not drawn (their shadows sometimes were).
- **Far cars**: the view setups store tan(half view) at camera manager `*0x2D12B8 + 0x16A0` (0x2034CE in
  FUN_002033A0, 0x203918 in FUN_00203610; computed fov x 0.5 x pi/180, fptan, read off the recompiled listing). The
  LOD pick multiplies the object's distance by it (FUN_001C8360 at 0x1C8419), as do ~15 other readers (particles,
  character detail, aim assist 0x1DCDBF). With the 160° cull view that value went from ~0.88 to 5.67, so things
  dropped detail and vanished 6x nearer. New hook `ViewTan` at both stores: in stereo, a value over tan 75° (only the
  vr cull view is that wide) is replaced by the hip view's tan, which `FieldOfView` saves before widening. Culling
  still uses the wide view (the setups' frustum comes from the stack copy, not +0x16A0).
- **Muzzle flash**: a sprite on the aim line near the screen centre (black-pc NOTES), made for the flat picture; in
  vr the gun is drawn where it really sits. `FlashSprite` in stereo moves a copy of its matrix 0.115 m right (minus
  the player's left row +0xD0). The game's own matrix stays (bullets start there).
- Checked here: recompiled (hook emitted before the store at 0x2034CE), builds, starts. Not seen in play (user
  trusts the fixes).

## 2026-11-19 — Phase 3, first build: the head drives the look (me)

Phase 2 committed (7256333, user's go-ahead). Design choice for Phase 3 item 1: rather than keep the game's camera
on the body yaw (which would bring back the culling of anything ~70° off it), the **head drives the game's look**
and the right stick turns a body offset. The game's view, culling, aim and walking direction follow the head; the
renderer turns each eye only by what the head did since the frame was simulated. Phase 4 moves the aim to the hand.
- Hook `VrLook` at 0x1E5FE1 (the call to FUN_001DFD90, the player view builder, in FUN_001E5FA0; ebx the character,
  checked == `*0x2D45D4 + 0x30`). Look angles at `[ebx+0x324]` +0x18 yaw / +0x1C pitch, degrees (black-pc NOTES);
  the listing shows the recoil kick `[ebx+0x4C4]` taken off the pitch just before the call and put back after.
  Yaw rows (c,0,-s)(0,1,0)(s,0,c) with forward (sin, 0, cos): yaw grows turning left, the same way as the head's yaw
  about local +y. Written: yaw = body + head yaw, pitch = sign x head pitch. Body = its first offset, then plus
  whatever the game turned since the last write (smooth turning, scripted turns), wrapped to ±180.
- The pitch's sign isn't read off the code: each frame the player's built forward row (+0xF0, y) is compared with
  the head pitch written last time, and the sign flips when they disagree (logged `vr look: ... sign`).
- `d3d::VrLookUsed` puts the head yaw/pitch used into transform slot 4 [2], [3] (flag [4]); `EyeMatrix` replaces the
  eye's rotation and position by Uᵀ R and Uᵀ p, U = Ry(yaw) Rx(pitch): what's left is the head's motion since the
  sim (latency), its roll and the room-scale offset. The gun's offset is turned the same way, so the gun stays at
  the face, pointing where the head does.
- Right stick in play (view built in the last 250 ms): Y dropped (the head pitches); X a snap turn of
  `vr_snap_turn` degrees (black.toml, default 45; 0 = the game's smooth turning), re-armed under a third of the throw.
- Auto-aim (`AimAssist`, 0x1ECE64 / 0x1DCDAB) off in stereo: its pull would turn the body.
- Checked: recompiled and builds. Not seen in play (adb didn't reach a level this time).

## 2026-11-19 — Phase 3, second build: explosions, flash, touch scheme (me, after the user's Phase 3 test)

User: smooth; view, aim, up/down and walking follow the head; far cars back. Explosions lost part of their effect
(first report: a car went up in smoke with no fire; then: the fire shows, not the smoke). Flash ~2 inches right.
- **Explosions**: the change since the build where effects were right was `ViewTan`, which replaced the stored
  tan(half view) (`+0x16A0`) for all ~15 readers. They all scale a distance by it (0x16087D particle counts, 0x17C00D
  effect priority, 0x17DAC3 effect distance pick, 0x1BDF55, 0x1C4DD8, 0x1C5647 character detail, 0x1CCAC7/0x1CCB47,
  0x1DCDBF aim assist), so some effect choice went another way. Not pinned down (adb couldn't hold a level long
  enough to watch one). `ViewTan` is gone; only the LOD pick in FUN_001C8360 is compensated, at its compare 0x1C8427
  (`LodDistance` = the old `DistanceShorter` x hip tan / tan 80°). Cars far off should stay; if the smoke is still
  missing, the effect isn't the tan's.
- Flash: 0.065 m right instead of 0.115.
- **Touch scheme** (user's): in play, right stick up/down = d-pad up/down (firing mode / health pack); right grip = X
  (pick up, use; the grip had been the black button, which the game's controls don't use); right grip closed with
  the hand behind the face's plane, right of the head, higher than 0.35 m under it (head yaw frame) = d-pad right,
  a weapon switch; either hand moving away from the head faster than 2.5 m/s = B (melee), re-armed after 0.6 s.
  Hand grips come from a new OpenXR pose action (`/input/grip/pose`) located in local space with velocities each
  frame (`xr::Hands`).
- User: the melee should not play the game's animation, the arms' own swing is the animation, but still hit as a
  melee. Not done: needs the melee's damage call (weapon state machine FUN_001EEFD0 / the melee animation event) so
  the hit can run without the animation. For now the swing presses B.
- A bug caught here: the snap-turn block cleared the right stick's Y before the controls read it.

## 2026-11-19 — Phase 3, third build: smoke, flash, melee, smooth turn (me, after the user's tests)

User: smoke still missing (fire shows), far cars fine; flash 4 in right at 0.065 m; snap turn works but smooth is
preferred; stick up/down, grip, shoulder switch and melee gesture work ("not too easy or too hard"); melee should
not play the game's animation, the hit lands where you aim.
- **Smoke**: particle setup FUN near 0x16DF00 scales each type's fade distances (+0xC0 near start, +0xC4 far cut,
  +0xC8/+0xCC ramps) by the renderer view's `[[*0x2D67F4+0xD590]+0x50]`. The 30° setup at 0x15ABA0..0x15ABF5 shows
  what that field is: 1 / (near x tan(half view)), the same struct. The 160° vr view made it ~6x smaller, so a near
  start floored by the view's +0x84 could pass the scaled ramp and the near fade went negative: invisible. Hook
  `ParticleView` at 0x16DF4D (xmm1 just loaded, used to 0x16DFFB) divides it by `VrDistance()` (hip tan / tan 80°).
- **Flash**: three offsets gave 4-5 in left, 2 in right, 4 in right: not a fixed sideways error. The gun list has
  its own muzzle mesh on the barrel, so in vr the sprite's axes are scaled by 1e-4 (drawn as nothing).
- **Smooth turn** default: `vr_snap_turn` = 0 (black.toml can set degrees).
- **Melee**: the button sets controller +0x4B on the press edge (0x1ECB3C reads binding slot 32, `[edi+0x80]`);
  FUN_001F0650 (weapon requests: aim +0x45, melee +0x4B, +0x44) passes it to FUN_001F0210. The hit most likely lands
  on the animation's event, so the animation runs; in vr the gun list (draw list 5) isn't drawn for 650 ms after any
  melee press, so the player's own swing is the only one seen and the game's hit still lands where they aim.

## 2026-11-20 — Phase 3 closed (user's retest)

User: explosions perfect (smoke back); melee good, the 650 ms hide is long enough for the arm's own swing to stand in
for the game's; smooth turning as the default. The flash sprite (hidden) wanted back: "I like the game's muzzle
flash", at the barrel's end. The cause of the three earlier offsets, found for Phase 4: the gun list is drawn with
the head's eye (only the eyes' half separation) and the sprite with the room's eye (the head's place in the room +
the 5 cm raise), so the sprite sat off by wherever the player stood. Fixed with the gun in the hand (Phase 4 notes).

## 2026-11-20 — Phase 4, first build: the gun in the hand (me)

- **How**: the game still poses its first person list (gun, arms, muzzle mesh) ahead of its camera. The renderer
  draws that list through one rigid transform K, from the gun's grip in the camera's frame (the anchor) to the
  right controller, seen with the room's eye like the world (vulkan.cpp EyeMatrix, `hand`). Frames: C = the game
  camera's in openxr axes; a local point q is U^T (q + raise) in C, U from the head angles the camera was built from.
  K: v → U^T A (v − anchor) + U^T (hand + raise), A the aim pose's orientation, the grip pose's position.
- **Anchor**: the player's muzzle each frame from FUN_001D2860 (thiscall, ecx the player, out [esp+4]: a locator of
  the model at [player+0x328] times [player+0x420] times the camera rows at player+0xD0; called with CallGuest from
  the gun list's hook), into C with the rows (right, up, forward, eye at +0xD0/+0xE0/+0xF0/+0x100), 0.28 m behind and
  0.07 m under it (one guess for all weapons), followed with a 0.25 s lag (a kick or swing still shows, a weapon
  switch jumps). Passed to the renderer in transform slot 4 [5..8] (`d3d::VrGunUsed`). Log `vr gun: muzzle ...`.
- **Shots**: the player's bullet spawn 0x1DB7B0 (ecx origin; stack gun, dir, range, speed, flags; one call at
  0x1DC0D1, black-seamless-coop's notes) is wrapped: origin = the muzzle moved by K, direction = the game's
  (spread kept) turned by K's rotation. Projectiles (RPG, launcher) not done yet.
- **Flash and effects**: the sprite (FlashSprite 0x16B312), the gun's effects (GunEffect, GunEffectStart) and the
  tracers' muzzle matrix go through the same K (`game::VrGunMap`), so the game's own flash is back, on the barrel.
- **Haptics**: the game's rumble (port 0) to the controllers, left motor left hand, right motor right
  (`/output/haptic`, `xr::Rumble`).
- Unchanged: the view and walking follow the head; melee hides the list for 650 ms; the hud's crosshair is still
  head-locked (meaningless now; to hide).

## 2026-11-20 — Phase 4, second build: handles, the gun's own frame, left arm, shots, flash (me, after the user's test)

User (first build): gun too far back (hand at the action, not the handle; each gun differs); it points along the
controller but shoots where the head looks; the flash in a random place; melee still hides the gun; both arms on
the right controller, wanted apart. Tested here without the user: the headset on the desk, adb screenshots
(`adb shell screencap -p`, the compositor's two eyes) and the dev markers below.
- **The camera rows are renderware's**: det(rows) = +1 and the first row is screen-left (right = at × up). The first
  build read it as right, so every game-thread mapping (flash, effects, tracers, shot) was mirrored sideways: the
  "random" flash. `ToCamera`/`ToWorld` flip it.
- **Shots**: the owner check read the wrong field (the spawn's first argument isn't the weapon: owner 0x0064003B),
  so no shot was ever moved. Now keyed on the spawn's return address 0x1DC0D6 (its one player call, checked in the
  recompiled code); log `vr gun: shot from the hand`.
- **The gun's own frame**: the muzzle matrix from FUN_001D2860 is renderware too (x left, y up, z along the barrel)
  and moves with the gun's animation (raise, kick, the melee swing: seen 31° in a shot). K now maps that frame onto
  the controller, so the game's animation of the gun is taken out: steady in the hand through melee (screenshots), so
  melee no longer hides it in the hand (still hidden head-locked, no controller).
- **Handles per weapon**: `weapons::HeldCode()` (the table code, weapons.cpp); `kGrips` in vr_gun.cpp: muzzle → handle
  along the barrel and under it, and → fore-grip, from real guns at about viewmodel size (pistol 0.13 back, AK 0.45,
  M16 0.50, shotguns 0.55-0.58...). Checked on the tutorial's pistol side on (dev_fakehands_side): the hand on the
  grip. The flash locator sits exactly on the muzzle in the gun's frame (0.081 -0.070 -0.433 against 0.081 -0.071
  -0.436), so it is drawn on the barrel's tip.
- **Left arm**: the gun list is two draws, the gun (5905 indices) and both arms (2927, one mesh: hidden by a dev file
  in turn). On two handed guns the arms draw is drawn twice, each kept by a clip plane (SV_ClipDistance0 from a plane
  pushed after the eye matrix: push constants 80 bytes, `shaderClipDistance` on), the gun hand's part with the gun's K,
  the left arm's with the left controller's K (its rest the fore-grip). The plane stands along the gun from 6 cm
  left of the handle to 5 cm right of the fore-grip. Pistols stay one piece (the left hand cups the right).
- Gun frame to the renderer: transform slot 4 [5..15] (handle, forward, up, fore-grip distance, flags).
- Dev markers (files in the app's folder, testing without the controllers in hand): `dev_autostart` presses A through
  the menus, `dev_autofire` / `dev_automelee` pulse RT / B in play, `dev_fakehands` holds both hands still in front of
  the view (`dev_fakehands_side` turns the gun side on), `dev_twohand` splits any gun's arms. Remove them after.

## 2026-11-20 — VR settings panel (cheats in the headset) (me)

User: the cheats are needed for testing each level; a trimmed version of the planned VR settings, cheats toggleable,
open from the main menu and in play (paused).
- **Open/close**: left grip held + the menu button, anywhere (title, pause, play); while open the menu button or B
  closes it and the game's pad gets nothing (xr::ApplyPad).
- **Where**: in menus (theater frames) imgui already drew over the game's frame on the theater screen; in stereo it
  had drawn into the left eye only. Now imgui never draws into an eye: over play the screen's swapchain is drawn with
  imgui alone over a transparent clear and submitted as a second, alpha blended quad layer (premultiplied: imgui over
  zero), 1.6 m wide, 1.2 m ahead of where the head looked when it opened, upright, facing it (xr::EndFrame `panel`).
- **Navigation**: the left stick moves (up/down) and steps values (left/right), A presses (ui::NewFrame, when no SDL
  controller), through ImGui's gamepad nav.
- **Content**: the base port's cheats panel (CHEATS, titled VR SETTINGS in the headset) with a VR heading on top:
  TURNING smooth / snap 30 / 45 / 90 (`vr_snap_turn`). Cheat toggles work anywhere (unlock missions from the title);
  give-a-weapon and the supplies are greyed outside a level.
- Dev marker `dev_menu`: opens the panel 5 s into play (with dev_autostart) or 20 s after boot (the title).
- Not yet seen in the headset: the headset slept before the build could be installed.

## 2026-11-20 — Phase 4, third build: shot aim, AK grip, pointer, reload blur (me, after the user's test)
User test: shots leave the barrels and hit up close; haptics felt. At range the AK lands left of centre, and
aiming in doesn't shoot where the barrel points. AK hand ~4" too far forward. The panel couldn't be navigated.
- **Shot direction**: was the game's direction mapped by K. The game aims from its camera along the view (spread
  added), but the viewmodel's barrel isn't parallel to the view (toe-in, and different again when aiming in), so K
  turned the shot a constant angle off the drawn barrel: right up close, a growing miss with range. Now the
  direction is taken into C (where the view is −z) and turned by the gun hand's aim orientation (AC), which is
  the drawn barrel's forward: `VrGunAim`. The origin still goes through K (the muzzle as drawn); the spread is
  kept, as the offset from the view.
- **AK grip**: AK1/AK5 back 0.45 → 0.55 m from the muzzle.
- **Reload blur**: the `ReloadBlur` hook returns false while xr is active, whatever the option says.
- **Panel input**: `ImGuiConfigFlags_NavEnableGamepad` was never set (the Android menu was driven by touch), so
  imgui dropped the pad keys. Set now. Added a pointer: the right aim pose's ray is taken into the quad imgui was
  last shown on (the theater screen, or the panel over play; xr.cpp records its pose and size each EndFrame), the
  hit becomes the imgui mouse, the right trigger its button, and imgui draws the cursor (`MouseDrawCursor`), only
  while the menu is open. The aim pose's position is now read as well (`aim_pos`).
- Checked in the headset with fake hands (side on), AK1 given by `dev_give`, trigger held by `dev_firehold`:
  the hand sits on the pistol grip just behind the magazine, and the game's flash bursts from the muzzle. Hip fire
  with the hand straight ahead hit around the view's middle at the far windows.
- New dev markers (app folder): `dev_give` holds a weapon code (`AK1`), given ~4 s into a level and retried till
  it's in hand; `dev_firehold` holds the trigger in play and turns infinite ammo on.

## 2026-11-21 — Phase 4, fourth build: left arm free, recoil, haptics, grip rows (me, after the user's test)
User test: aiming in shoots right, long range better, the menu pointer works. Rifles' hand still off; the left arm
never leaves the gun; the left elbow rises in melee; no recoil at all; no vibration felt.
- **Left arm stuck on rifles**: the split matched the arms by one index count, 2927, the pistol's arms. Logged per
  weapon (`vulkan: gun list draws a mesh of N indices`, with dev_give cycling weapons): arms PST 2927, AK1 2921,
  SHG 2923, M16 2921, SMG 2919; guns 5156 to 6773. Textures move between frames (streamed), so the arms are now
  any gun list mesh of 2880 to 2970 indices (`IsArms`).
- **Left hand on and off the gun**: off, the left arm follows the left controller (as the split meant). A fresh
  left grip press within 15 cm of the fore-grip as drawn takes hold: the left arm is then drawn with the gun hand's
  K, where the game holds it; releasing the grip lets go (`LeftHold`, game thread). While near or holding, the
  left grip is kept from the game's white button (`xr::TakeLeftGrip`). Pistols split too now (all kGrips two
  handed), with the plane along the barrel 2.5 cm left of the grip (the old across-the-gun plane degenerated to
  one across the barrel when the fore-grip sits at the handle).
- **Melee elbow**: the arms are skinned, so the swing animates the left arm whatever K does; its piece is not
  drawn while a swing is on (`VrMeleeHidden`).
- **Recoil**: the game keeps each gun's view kick at player +0x4C4 (degrees, dying away; RecoilDecay's value,
  the no recoil cheat zeroes it). In vr the view is the head's, so it never showed. Now the gun hand turns up about
  the grip by 1.5x the kick and comes back 6 mm a degree (`HandInCamera`); the shot direction uses the unkicked
  hand, since the game's own direction already carries the kick. The strongest kick per gun goes to the log
  (`vr gun: AK1 kicked up to N degrees`) for tuning.
- **Haptics**: a 60 ms buzz on the gun hand each shot, 0.45 plus 0.08 a degree of kick, and on the left hand at 70%
  when it holds the gun. The game's rumble is now resent as 120 ms buzzes every 80 ms instead of one infinite
  duration. In ~50 s of held fire the game sent no rumble at all (`xr: game rumble` never logged): its firing
  rumble may be off or absent; the per-shot buzz doesn't depend on it.
- **Grip rows**: VR SETTINGS has GRIP FORWARD and GRIP HEIGHT (1 cm a step) for the gun in hand, kept in
  `vr_grips.txt` in the app folder, to be baked into kGrips.
- New dev markers: `dev_fakeleft_low` (the left hand by the hip), `dev_lefton` (the left hand held on the gun);
  `dev_give` takes a list (10 s each). Not verified in the headset: its cameras saw too little light ("images too
  dark", 3DoF), every screencap black.

## 2026-11-21 — Own hands: first look (me, after the user's test)
User: vibration felt; rifle grip changed in VR SETTINGS (vr_grips.txt, to bake into kGrips once the headset is
reachable again); moving the gun hand's grip offsets the hands (the arms mesh is rigid to the gun, so moving the
gun in the hand moves the arms with it). Wants the game's arms replaced by our own that look the same, with
articulated elbows, and the hands to work the parts each reload animation uses.
- Diagnostic built (not yet run): for each gun list mesh the vertex shader's inputs, length and constants set, and
  for the arms whether their vertices change frame to frame. VS-skinned (bone matrices in constants, weights and
  indices in the stream) means our hands can be the game's own arms mesh posed by our bones; CPU-skinned means
  reading the mesh's bind pose ourselves.
- **Result: the gun list is skinned on the GPU.** All gun list meshes (guns and arms) share one vertex shader
  (hash 28B8D86D1CECC165, 56 instructions). Stride 36: v0 position float3 +0, v1 weights PBYTE4 +12, v4 bone
  indices (bytes) +16, v2 normal packed +24, v9 uv float2 +28. The arms' vertices don't change (2 of 600 draws), so
  the animation is all in the constants. Bone matrices are 3 rows (4x3) each from **c-36**; a vertex's index byte
  is the register offset (0, 9, 12, ... in steps of 3). The AK's guns also come as bones, so the reload parts
  (magazine, bolt) can be found the same way.
- AK arms (2921 indices, 1465 vertices; model space metres-ish, x right, z forward): index 0 the root (845
  vertices, identity); right arm 9 upper arm (z -0.19), 12 forearm (-0.02), 15 wrist (0.13), 18 hand (0.18), 21-63
  fingers and thumb (0.20-0.31); left arm 66 upper arm (x -0.12, z -0.18), 69 forearm (0.11), 72 hand (0.21),
  90-129 fingers. The view-projection rows sit at c-86..c-83, the camera at c-82..c-79.
- Dumps (`dev_dumpgun`: the program, constants, indices and vertices of each gun list mesh, once each) are game
  data: they stay on the headset and in the scratchpad, never in git.

## 2026-11-21 — Own hands, first build (me)
- **The bone indices are SHORT4** (D3DVSDT 0x45 at +16), not bytes; read as shorts, the skin is the plain palette
  `c[-36 + index]`, 3 rows a bone, model-space vertices (joint gap 0.025 at base c-36, 0.08+ anywhere else).
  The vertex shader (disassembled with a small nv2a reader, scratchpad `vsh.py`): `arl a0.x, v4` then 4 weighted
  `mul/mad c[a0.x-36..-34]`, `dp4` with v0, projection rows c-86..c-83; c-82..c-80 the camera's axes for the
  environment map. Bones output the game's view space G = C with z flipped.
- Rig (AK 2921 and pistol 2927 the same): right 9 upper arm, 12 forearm, 15 forearm twist, 18 hand, 21-63
  fingers; left 66 upper arm, 69 forearm, 72 hand, 75-129 fingers. Pivots (mesh space): right elbow
  (0.128 -0.004 -0.107), wrist (0.116 0.005 0.137); left elbow (-0.128 -0.004 -0.107), wrist (-0.118 -0.015
  0.145). Forearm 0.245 m: life size.
- `VrPoseArms` (vr_gun.cpp), called by the renderer on the arms' draw with a copy of the constants: the draw keeps
  the gun's K, and each posed bone becomes D⁻¹ Δ D B (D: G → C, z flip then K). The gun hand keeps the game's hand
  on the grip; the off hand on the gun likewise, off it moved by its controller's K over the gun's. Shoulders from
  the head's middle (17 cm out, 24 down, 6 back, the head's yaw); upper arm 0.28 m; out of reach the shoulder
  comes to the hand. Elbow by two-bone IK, pole down/out/back; upper arm and forearm bones turned onto the new lines
  about their joints (minimal rotation: no twist yet); hand and fingers moved together.
- Grip points from the game's own hands: each frame the arms are drawn, the palms (S·B·palm, C before K) become
  the rests VrGunPose puts on the controllers (eased, held during a melee swing). kGrips is only the first frame's
  fallback now; the GRIP rows and vr_grips.txt are gone. The clip-plane split is gone.
- Off hand: **toggle grip** (a press near where it holds the gun takes hold, the next press lets go); on a long
  gun, holding aims the barrel from the gun hand toward the off hand (the shot too); pistols are held, not aimed.
- Not yet seen in the headset (it went offline after the build).
- **Mirror**: the arms came out on the wrong sides with the gun 20 cm off. The shader's projection (c-86) has x
  -1.13, the d3d projection transform (what EyeMatrix inverts) +1.13, so G is x left: C = G with x **and** z
  flipped, and the mesh's +x arm (bones 9-63, the one with the twist bone) is the left. With that, the game's
  palms land within 2-8 cm of the old kGrips handles (AK right palm 0.065 -0.224 -0.162 vs handle -0.016 -0.243
  -0.182; pistol 0.183 -0.231 -0.166 vs 0.207 -0.263 -0.247).
- Seen in the headset with fake hands (AK): free left arm ends at the left controller, right arm up to the grip;
  with dev_lefton both hands on the gun (left on the handguard), the barrel aimed from the right hand toward the
  left, the flash at the muzzle. Elbows bend down and out. Not seen: pistols, twist, real controllers.

## 2026-11-21 — Phase 4 closed; rough edges (me, after the user's test)
User: hands, melee, pistols and two-handed aim (any grip angle) all good. Committed Phase 4 (cbccf25, the
user's go-ahead). Then: the free off hand turned 45° clockwise; off-hand grip **hold** by default with a VR
SETTINGS row OFF-HAND GRIP (HOLD / TOGGLE, `vr_grip_toggle` in black.toml).
- Free off hand: AC · Rz(-45°) in VrGunPose for hand 0 off the gun, a roll about the controller's pointing axis
  (clockwise looking down the arm). If the user meant another axis, this is the one constant (kFreeHandRoll).
- Forearm twist: after the minimal rotation, each forearm bone turns about the elbow→wrist line by a share of how
  much more the hand rolls against the forearm than in the game's pose (bone y axes laid flat across the line):
  left arm 12 30%, 15 (the twist bone) 80%; right arm 69 50%.
- Built, not yet seen (the headset was off adb).

## 2026-11-21 — Fingers from the controllers (me)
User asked for open free-hand poses that close naturally on the gun: grip closes middle/ring/little, trigger the
index, thumb by the thumb rest. Looked at RoboHands-UnityXR (no licence file; some models paid third-party; a
Unity/Blender rig) and stewdio/vr-hands (MIT, but WebXR hand tracking with no poses or angles): neither usable, so
the poses are procedural on the game's own finger bones.
- Inputs: new OpenXR actions `thumb_touch` (thumbrest, stick, A/B/X/Y touch) and `trigger_touch`; xr::Hand has
  trigger, thumb_touch, trigger_touch.
- Fingers are found once per arms mesh from its vertices (`FindFingers`): bones sharing vertices are joined, the
  pivot between two is where they share; chains of up to 3 from the hand bone; the thumb is the chain rooted nearest
  the wrist, index to little by distance from the thumb's root (the left hand's finger bones differ between the AK
  and the pistol, so nothing is hard-coded but the ranges).
- `CurlFingers`: each joint turned about the knuckle line (little→index root, oriented so the game's grip reads
  as flexed) from the game's angle to open (6/8/5°) .. closed (the game's own pose when the hand holds the gun, a
  fist 80/95/55° when free). Thumb: down = the game's pose; up = lifted 40° at the root, the joints above eased
  straight. Index rests half closed with the finger on the trigger. Eased (~55 ms).
- `dev_curl` in the app folder: "grip trigger thumb" for both hands. Built; not yet seen.
- User test: the thumb was backwards (down without a touch, up on the rest) and twisted on the mesh. Fixed: the
  lift goes the other way about the knuckle line; a 12° twist about the thumb's own line at its root (clockwise
  down the thumb on the right hand, mirrored on the left: kThumbTwist).
- Gun hand (user's choice): its middle/ring/little fingers close on the gun by a **toggle**: a right grip press
  that isn't the over-the-shoulder switch opens or closes them (closed with each new weapon); the gun never
  leaves the hand, the grip still does use/pick-up. The off hand keeps the OFF-HAND GRIP option.
- User test: gripping must close every finger on the gun whatever is pressed; the free thumb's rest looked broken
  (laid flat). Now a hand that grips (the gun hand by its toggle, the off hand while it holds) has all five fingers
  in the game's pose on the gun; otherwise they follow the controller. A free thumb on a touch comes down 60% of
  the way (kThumbRest), not to the game's flat pose.

## 2026-11-21 — Phase 5 begun: manual reloading (me)
Phase 4 follow-ups committed (3630144, the user's go-ahead). Phase 5 groundwork:
- **Reload start** in the weapon state machine FUN_001EEFD0 (ebp the weapon controller, char +0x29C; recompiled in
  x86_recomp.52.cpp): at 0x1EF4A5 `mov al, [esp+0x28]` reads the reload request (the function's 5th stack
  argument, passed through from FUN_001F0210); skipped while the state is 5/6 (shotgun shells); then, unless
  forced (`[esp+0x18]`, the 1st argument slot reused: controller +0xF0 → +0xC4 == 2), it needs reserve
  (`word [[ctrl+0xFC] + type*2] > 0`, type = `[[ammo+8]+0x64]`) and a clip not full (`word [ammo+0x18] !=
  [[ammo+8]+0x60]`, ammo = ctrl+0xF4); then 0x1EF4E9 sets state 4 and calls FUN_001EEF50. So the reserve is a
  per-ammo-type word array at `[ctrl+0xFC]`, the clip's size `[[ammo+8]+0x60]`.
- **Gate for manual mode**: a hook at 0x1EF4A5 with `on_false = 0x1EF4F8` (the code after the reload start) vetoes
  every reload (button or empty clip) while manual mode is on; the clip is then filled by us when a magazine is
  seated (clip = min(size, clip + reserve), reserve less what went in). Needs the recompile step.
- **Magazine bones**: dev_dumpreload (vr_body taps X every 6 s; the renderer writes each gun list mesh's vertices
  once to dumps/mesh_<n>.bin and every gun list draw's constants for 2.5 s after a tap to dumps/reload.bin), to
  find the bones a reload moves (magazine, bolt, the shells). Built, not yet run.
- User: magazines come from the chest with the **trigger**.
- **Bug (mine)**: dev_firehold set `Opt().infinite_ammo = true` at runtime and the options are saved, so the
  user's black.toml had infinite ammo on (the clip never emptied, no reload could start). Set back to false on the
  headset; the marker no longer touches options.
- **Reload is A** (the touch layout's reload is the pad's A; X is use). A tap during a burst is ignored (a firing
  gun takes no reload), so dev_dumpreload taps between dev_autofire's bursts.
- **The AK's magazine is gun bone 87.** The AK gun mesh (5878 indices, vertices 1465.. of the buffer it shares with
  the arms: the arms are the first 1465) has two bones: 75 the body (2445 vertices) and 87 (72 vertices, centroid
  0.003 0.052 0.099, at the receiver). Over a reload (~1.6 s from the tap) the off hand (bone 18: mesh +x = the
  left) leaves the gun to 0.54 m and comes back, bone 87 travelling with it (0.49 m); the gun hand stays; idle,
  bone 87 sits exactly on the body. The AK has no separate bolt or charging handle bone: racking would be a gesture
  only.
- Screenshots of the game's AK reload (side on, dev_dumpreload): the curved magazine leaves the gun in the off
  hand and comes back, matching bone 87's travel. Its vertices as dumped from the stream's start look like a 1 cm
  sliver at the receiver, and the gun draw's indices (base -1465) reach the whole 3982-vertex buffer: the dumped
  bytes aren't what's drawn for that mesh (a stream offset not accounted for). Bones and constants are reliable;
  vertex positions for the gun mesh are not yet. The magazine's middle is taken as (0, -0.03, 0.12) in the mesh
  (below the receiver, the mesh's lowest point -0.083 its bottom) until the gun's real vertices are read.
- **Built (vr_reload.cpp, VrPoseGun)**: no recompile needed: the weapon state machine's existing wrapper
  (hooks.cpp) clears the reload request (the 5th argument, `[esp+0x14]` on entry) for the player's controller
  while manual reload is on and the gun's magazine is known, and puts state 4 back to idle if a reload starts some
  other way. A (gun hand) ejects: the clip's rounds go back to the reserve (none lost), the clip is 0, the
  magazine falls 0.6 s and is hidden (its bone collapsed far below). The off hand's trigger within 25 cm of the
  chest (35 cm below the head, 12 cm ahead) takes one (fingers closed on it, drawn on the palm turned with the
  hand); within 8 cm of the well it seats: clip = min(size, reserve), reserve less that, a buzz in both hands;
  let go of the trigger elsewhere and it falls. VR SETTINGS: RELOAD (BY HAND / BUTTON), `vr_manual_reload`.
  Only the AK so far (kMagBone). xr::Hand.primary = A (right) / X (left). dev_eject presses A once.
- Slides (the user wants each gun's slide or bolt worked by hand and animated): the AK has no bone for it, so it
  needs its vertices moved onto a spare bone (index 3: c-33..-31 is an unused identity), which needs the gun's
  real vertices first.
- First headset runs (dev_eject, fake hands): the block missed at first. (1) The character's +0x29C is not the
  state machine's controller; and the state machine runs for the other slot's gun too, so the controller is now the
  inventory's held weapon (`weapons::HeldWeapon`, player +0x278 → +0x24), checked against the wrapper's argument.
  (2) An empty gun goes by itself to **state 8** (refill) ~2 s after it runs dry, not through the request: the
  wrapper now undoes 4 and 8, and while the magazine is out the tick keeps the clip at 0 (anything refilled goes
  back to the reserve). (3) The magazine (bone 87) is drawn with the **arms** mesh as well: VrPoseGun runs on the
  arms' draw too.
- Seen: after the eject the HUD reads 000 / 360 (the 60 rounds back in the reserve), the AK without its magazine,
  no reload by the game. Not seen: the chest grab and the seat (they need the controllers). Screenshots lag the log
  by many seconds here (a frame from 10+ s earlier at times): judge by the log's times.
- User test: after A the game's reload ran over and over (the wrapper undid states 4/8 only after each had
  started, so the animation restarted each frame); the pistol (no magazine bone known) reloaded by the game, its
  hand putting a magazine in from anywhere. Fixed by holding the reloads off instead of undoing them: every reload
  start checks the reserve first (0x1EF4D7 in the state machine; FUN_001BB340's 0x1BB35E, called only from inside
  the state machine at 0x1EFD08/0x1EFFA9/0x1F0006), so the wrapper shows the player's gun an empty reserve while
  the state machine runs and puts it back after (plus anything the call added). The HUD reads it outside, so it
  shows the real count. Manual reload now covers every gun but shotguns and launchers (SHG SH5 RPG GRL keep the
  game's reload for now); a gun without a known magazine bone seats at the gun hand's grip (12 cm), its magazine
  not drawn moving yet. dev_dumpreload turns the hold-off off (to record the game's reload).
- Seen after the fix (fake hands, dev_eject, autofire on the AK): the weapon stays in state 0, the clip at 0, no
  reload animation.
- **Pistol (PST) recorded** (dev_dumpreload, dev_give PST): its gun mesh bones (vertices 1465.. of the buffer)
  are 117 (1903 vertices: the slide and top, 22 cm), 111 (131: the hammer, up 0.054-0.113 in the slide's frame),
  114 (84: the magazine, in the grip, middle 0 -0.046 -0.062; leaves ~0.6 m down in the reload and comes back up
  into the grip), 108 (48) and 120 (56): small frame parts. Against the slide, 108/114/120 move +0.037 along z
  at each shot and stay there through a reload: the slide goes back 3.7 cm, locked through the reload.
- **Gun parts table** (vr_reload.cpp kParts): magazine bone, slide bone and its travel (back along the mesh's -z),
  the magazine's middle: AK 87/none, PST 114/117 0.037. VrPoseGun hides/moves the magazine and holds the slide
  back by VrSlide (0..1).
- **Slide**: locks back when the clip reaches 0 (also after an eject of an empty gun); a magazine seated then
  keeps its rounds pending until a rack; the off hand's grip within 12 cm of the gun hand (only while the slide
  needs it) takes the slide, pulling back along the gun hand's aim (6 cm a full pull); let go past 70% (or from a
  locked slide) and it runs forward, the pending rounds go into the clip, a buzz. The AK racks the same way with
  nothing drawn moving (its handle isn't a bone).
- Seen (PST, fake hands, side on): after the eject the HUD reads 000 / 045 and the slide sits locked back.
- User test: the magazine never went into the gun (the well was a guess); on the AK they want to take the
  magazine out by hand and throw it aside. Now:
  - The magazine's middle and up (the way it goes into its well) are **measured** once per mesh from the draw's
    own vertices (`a.buffers[0]`, the indices with their base: exactly what's drawn), those weighted mostly to its
    bone; up runs from its middle to its top tenth. Logged: `vr reload: magazine bone N of mesh M: ...`. The table's
    middle is only the fallback.
  - Seating is guided: with the palm within 7 cm of the well's axis and up to 18 cm below it, the magazine is drawn
    on the axis, out of the well by the hand's distance, and seats when pushed within 2 cm of home.
  - The off hand's trigger within 10 cm of the magazine in the gun pulls it out into the hand (its rounds back to
    the reserve); let go away from the well and it's thrown with the hand's velocity (falling 1.2 s, then gone);
    A drops it straight down.
- Measured in the headset: PST magazine (bone 114, 138 vertices in the gun's draw) middle 0 -0.022 -0.057, up
  0 0.96 0.28 (the grip's rake); dev_magslide (the magazine held 6 cm out along the well's line after an eject)
  shows it sticking out of the bottom of the grip on that line. The AK's bone 87 measures as 72 vertices at the
  receiver (0.003 0.052 0.099), and moving it leaves the curved magazine where it is: **the AK's magazine is part
  of its body (bone 75)**. Its vertices as read from the draw don't plot as an AK, so they can't be picked out
  yet. The AK reloads by hand with nothing drawn moving (well at the table's guess, under the receiver);
  kParts.measured false for it.
- **The AK's magazine is bone 81.** Found by collapsing bones in the gun list draws (dev_hidebone, several numbers
  and ranges; collapsed onto the body's origin, not sent away: vertices carry small weights on other bones and a
  far translation dragged the whole gun off), side on: all but 75 → no magazine; 0..63 → magazine stays; 66..72
  and 78..129 → gone; 78/81/84 → gone; 114 → stays; 78 → stays; 81 → gone. Measured from the gun draw: 288
  vertices, middle 0 -0.054 0.127, up 0 0.94 -0.35. dev_magslide shows it 6 cm out along that line. (Bone 87, the
  72 vertices at the receiver, is something else; the retag-a-box path is kept for guns whose magazine really is
  in the body, unused now.)

## 2026-11-21 — Phase 5 state (consolidated; the entries above are the trail)
**Files**: src/game/vr_reload.cpp (game thread: the reload's state, ammo, the hold-off), src/game/vr_gun.cpp
(render thread VrPoseGun / VrHandMag: the magazine and slide bones; the arms' posing), hooks.cpp (the weapon
state machine wrapper hides the reserve), native/vulkan.cpp (calls the posing on the gun list draws; the second
pass for the magazine in hand).
**Ammo**: the held weapon `weapons::HeldWeapon()` (inventory +0x24) is the state machine's controller; its ammo
`[ctrl+0xF4]`: clip word +0x18, kind +0x08 (size +0x60, ammo type +0x64); reserve = inventory word by type.
Reload is A. Every reload start checks the reserve (0x1EF4D7; FUN_001BB340 at 0x1BB35E, called only from inside
the state machine), so hiding the reserve during the state machine stops them all, the empty-gun refill (state 8)
too. Shotguns and launchers (SHG SH5 RPG GRL) keep the game's reload.
**Bones**: magazine AK 81, PST 114; slide PST 117 (3.7 cm along the mesh's -z). AK 87 is a small receiver piece,
not the magazine. Bone matrices are 3 rows from c-36 by the index short; G = the game's view space, x left.
Measured from the draw's own vertices (`a.buffers[0]` with the indices and base): magazine middle and up.
**States** (VrMag): 0 seated; 1 out (dropped/thrown/knocked: falls 1.2 s, then collapsed); 2 in the off hand,
well empty (lined up within 7 cm of the axis and 18 cm below: drawn on the axis, rocked 15° at 6 cm out, seats
within 2 cm); 3 a fresh one in hand with the old one in (a strike within 12 cm of the well faster than 0.6 m/s
knocks the old out). Off hand's trigger: at the chest (35 cm below the head, 12 cm ahead, 25 cm reach) takes one;
at the magazine in the gun (10 cm) pulls it; let go away from the well: thrown with the hand's speed. The slide
locks back at clip 0; a seated magazine waits (pending) for a rack: the off hand's grip within 12 cm of the gun
hand, pull 6 cm back, let go.
**Dev markers**: dev_eject (A once), dev_magslide (held 6 cm out on the well line), dev_magfresh (a fresh one in
hand, the old in), dev_dumpreload (records the game's reload; the hold-off off), dev_hidebone (collapse bones:
numbers, "a -b" ranges), dev_magbox (the retag box), dev_give (weapon codes in turn), dev_fakehands(_side),
dev_autostart, dev_autofire, dev_firehold, dev_lefton, dev_fakeleft_low, dev_curl. Remove them after a run.
**Headset rules** (user): ask before driving it over adb; never send the vrpowermanager prox broadcasts (the user
sets the proximity sensor in SideQuest); find the wireless port with `adb mdns services`; screenshots lag the
log by up to 10+ s.

## 2026-11-21 — Phase 5: tighter zones, rack on the trigger (user test 1)
User: the off hand's trigger brought a magazine up almost anywhere; wanted it only at the chest, the magazine to
snap to the well only centimetres away, the rack on the trigger (the grip was too near the fore-grip and the
weapon switch), smaller grip and switch zones. Cause of "anywhere": on the AK the fore-grip sits next to the well,
so a trigger press while holding the gun pulled the magazine out (10 cm reach), and the chest ball was 25 cm.
Now (vr_reload.cpp, vr_gun.cpp kReach, vr_body.cpp shoulder):
- no reload trigger action while the off hand holds the gun (VrLeftOnGun)
- chest 15 cm; pull-out 6 cm; lining up within 3.5 cm of the well's axis and 5 cm below it, home at 1.5 cm
- rack: the off hand's trigger held within 7 cm of a rack point (per gun, from the gun hand's grip along its aim:
  AK 12 cm forward 5 up, pistol 1 back 7 up: guesses), pull back 6 cm, let go; only while the slide is locked,
  and it wins over a pull-out
- fore-grip take 8 cm (was 15)
- weapon switch: the right grip with the hand in a 12 cm ball 15 cm right, 8 cm behind, 8 cm below the head's
  middle (was: anywhere right of the head and behind the face, above the chest)
Not yet seen in the headset.

## 2026-11-21 — Phase 5: grip rack at the parts, 1-2 cm zones (user test 2)
User: still couldn't rack; the trigger still grabbed the magazine from too far; wanted the pull-out 1-2 cm from
the magazine, a light buzz entering the chest zone, the chest under the headset (not 15 cm out), and the rack on
the off hand's grip within 1-2 cm of the charging handle. Noted for polish: the elbow rolls over counter-clockwise
reaching to the chest.
- rack points from the meshes' vertices (scratchpad dumps): the AK gun mesh is narrow (x ±0.018); a block on its
  +x side (the game's inside, where the user saw the port) at z 0.172, y 0.043..0.057 is the charging handle
  (muzzle at +z: the front sight at z 0.54, the stock to -0.32, the pistol grip at z -0.08). Rack point (0.037,
  0.05, 0.172) on body bone 75 (the palm 2 cm out). Pistol: slide 117 spans z -0.094..0.129, top y 0.071
  (hammer 111 at z -0.098..-0.079: the rear is -z); rack point (0, 0.085, -0.078) on 117, so it follows the
  slide when it's locked back
- the render thread (VrPoseGun, gun draws only) puts the rack point into C each frame (VrRackAt); the off hand's
  grip within 2.5 cm of it takes the slide (any time in state 0; it only chambers if it was locked or pulled most
  of the way). Near it, the fore-grip can't take that press (VrRacking covers "near" too)
- pull-out: the trigger within 3.5 cm of the magazine's body: a line along its axis from 8 cm below its middle to
  2 cm above
- chest: a column 9 cm in radius, 4 cm ahead of the head's middle, from 15 to 50 cm below it; entering it with a
  magazine to take (state 0/1, reserve, the hand off the gun) buzzes the off hand lightly
Not yet seen in the headset.

## 2026-11-21 — Phase 5: all on the grip, the AK's handle animated, rack sounds (user test 3)
User: still couldn't reliably rack the AK; wanted the charging handle to move back with its sounds (at least the
sound, to know it's done); every reload action on the off hand's grip (the trigger is for grenades from an empty
weapon slot and the M16's under-barrel launcher: TODO); every finger closing on what the hand grips; the thumb on
the polish list.
- grip for all: chest, the magazine off the gun (3.5 cm of its body), the slide/handle (2.5 cm). The chest, the
  magazine and the rack point count as "near" for the fore-grip (VrRacking), which then can't take that press; the
  left grip isn't the game's white button meanwhile (TakeLeftGrip)
- the AK's charging handle: the 12 receiver vertices at x > 0.0155, y 0.040..0.059, z 0.169..0.175 on body bone 75
  (the only part of the receiver not mirrored in x) are retagged onto spare bone 3 (RetagMag, gun draws only: the
  arms' mesh numbers its bones differently), which is the AK's slide: 7 cm back along -z at full pull. The rack
  point is on bone 3 now, so it follows the handle. The log line "vr reload: mesh N: K body vertices of bone 75
  moved onto bone 3" says whether the box caught it
- rack sounds: sound::Cue in mixer.cpp, made there (noise + tone clicks, mono into the front pair): a light double
  click when the handle reaches the back (or on the grab when it's locked back), a heavier clack with a low thump
  when it runs forward. The game's own reload sounds weren't searched for yet (TODO)
- fingers close while holding the slide/handle (VrRackHeld), as with a magazine or the fore-grip
Not yet seen in the headset.

## 2026-11-21 — Phase 5: magazines held upright, dropped ones land, loaded racks (user test 4)
User: a magazine from the chest stayed in the hand ~2 s then vanished; wanted it held indefinitely, upright in the
fist with the fingers round it (a reference photo: pistol magazine in a fist, its top out past the index/thumb);
dropped magazines should hit the ground; the pistol's never slid in; rack with or without a magazine, and racking a
loaded gun should throw a round out (one fewer). Gave the go-ahead to install and test on the headset.
- the vanish: VrHandMag drew from the gun's posed constants, where the dropped magazine's bone had been collapsed
  after 1.2 s; its pass now copies the game's own constants (vulkan.cpp, sv.vsc)
- the hold: the fist's axis is the aim pose's -z tilted 55 deg up toward its +y (kRodTilt); the magazine's up runs
  along it, its front (the mesh's +z, toward the muzzle) forward-down, its middle `hold` up the fist from the grip
  point (pistol 2.5 cm, AK 5 cm). HeldMagOf (vr_reload.cpp, real controllers) and VrHeldMag (vr_gun.cpp, HandPose,
  so dev_fakehands holds one too) compute the same frame. The magazine's own frame in the mesh is its measured
  middle and up with the mesh's +z squared to it (MagFrame)
- lining up: the held magazine's middle within 3.5 cm of the well's axis, 0..5 cm below, its up within ~35 deg of
  the axis (kAlignTurn 0.82). The pistol's well is inside the gun hand, so the palm could never get there
- drops: the out path now hides the gun's own magazine and starts a world drop (StartDrop): the camera rows and the
  floor (eye y - (stance 0x2E0 - 0.2)) come from the game thread (VrGunFrame snapshot), the fall is analytic to the
  floor (+1.5 cm), turning about its horizontal axis to lie flat as it lands, drawn by a third pass of the gun mesh
  (VrDropMag, everything else collapsed) for 60 s, whatever the gun's own magazine is doing. Seen in the log:
  "magazine dropped from ... feet -0.33, lands in 0.51 s"
- racking: in state 0 or 1 (the off hand empty); released after > 70 % pull with the slide not locked and rounds in
  the clip: one round out (clip - 1, not to the reserve)
- the arms' draw no longer calls VrPoseGun: the arms' mesh has no gun parts, and its bones under those numbers are
  fingers (81, 114, 117 and 3 would have moved finger bones)
- dev_maghand: 2 s after an eject a magazine is in the off hand, held, never lined up (with dev_eject, dev_fakehands)
Headset (dev hands, pistol): eject, the drop logged, the magazine held in the left fist 30+ s, its top out of the
fist. The floor landing wasn't in view (the dev view looks ahead).

## 2026-11-22 — The guns' real reload sounds: names found on the disc
User: find the game's real rack sounds (syncing them to the hand's motion is a later TODO).
- Disc layout (XDVDFS, walked recursively with a scratch lister): `/levels/level_NN/fpguns/bg1_<gun>.db` (+`.wdd`)
  per first-person gun; `/sound/banks/Anim.awd` (character foley: ChngWpn0-2, Silencer_On/Of, melee, steps: no
  reloads); `/sound/streams/*.bks` music/ambience; `/levels/*/stg_0001/AIWpns.awd` the AI's guns.
- Each gun's `.db` carries its reload animation's triggers: `animtrigger:weapon reload`, and
  `animtrigger:gunaudio <name>...`, the sounds the animation plays, plus a wave dictionary naming them (entries:
  name, then a size field: AkCock0 32000 bytes, AkCock1 20000, AkLd1 24000; a "04 01 12 00" field that looks like
  4-bit (Xbox ADPCM) mono). Gun audio per gun (level_01's files):
  - AK1/AK5: AkUnld0, AkLd0, AkLd1, AkCock0, AkCock1 (cock in two parts: pull and release), SbmgnPin0/1, FireSelect
  - PST/PS5: PstUnld0, PstLd0, PstLd0b, PstCockP1, PstBrch0, PstBbrch1 (breech open / release), PstFire
  - GK1/GK5: GkUnld0, Gkld0, GkCock0, GkFire
  - M16/M45/BNS: M16UnLd0, M16Ld0, M16Ld1, M16Cock0
  - MP1/MP5: Mp1Unld0, Mp1Ld0, Mp1Cock0; P90/P95: P90Unld0, P90Ld0, P90Ld1, P90Cock0
  - HVY/HV5: HvMgnULd0/1, HvMgnLd0, HvMgnCk0/1; MGN/MG5: MgnUnLd0, MgnLd0-3, MgnCock0
  - none: shotguns, RPG, GRL, RM1/RM5 (shells / launchers), AS5/ASR (AssRflFire), SM3/MC5/SMG/SM5 (FireSelect)
- Next (needs the headset): dev_dumpsound (buffers.cpp: each buffer Play logged with address, length, format, a
  hash, and each new sample saved to dumps/ on the headset) during dev_dumpreload (which now also stands our
  reload aside so the game's own runs) gives each named sound's address, length (matching the dictionary sizes)
  and rate; then find the dictionary entry in memory by name to play them at the rack.

## 2026-11-22 — Rack sounds: the game's own samples (recorded on the headset)
Recorded with dev_dumpsound + dev_dumpreload (+ dev_autofire so the game reloads), AK1 and PST, dev hands.
- Guns' sounds are Xbox ADPCM (tag 0x69) mono buffers. Each gun's `.db` wave dictionary: entries marked by the
  u32 0x0043CDC0, then rate, 4, length (bytes). **An entry's fields come just before its name** (so a
  name belongs to the rate/length printed before it); checked against what plays:
  AK draw = AkCock0 then AkCock1, AK reload starts with AkUnld0, each shot SbmgnPin0/1, pistol draw = PstBrch0
  then PstBbrch1, pistol reload PstUnld0, PstLd0, PstLd0b.
- The samples themselves are the gun's `.wdd`, loaded as one block (the first entry, the fire loop, at its
  start): AK1 base 0x81813A80 in that run, AkCock0 at +0x7C00, AkCock1 at +0x6B00 (the same offsets as in the
  file). AK5/PS5 use the same samples.
- Rack sounds (length, rate): AK1/AK5 pull AkCock0 3420 B @ 20000 Hz, release AkCock1 4212 B @ 24000 Hz; PST/PS5
  pull PstBrch0 5436 B @ 32000, release PstBbrch1 5112 B @ 32000. Others for later: AkUnld0 3492@24000,
  AkLd0 4248@20000, AkLd1 2880@20000; PstUnld0 9036@32000, PstLd0 6552@24000, PstLd0b 5652@32000, PstCockP1
  5400@24000.
- Playing them: mixer.cpp remembers every ADPCM mono sample the game plays (Seen, by length and rate, with a hash
  of its start to drop it once the memory is reused); the gun's draw plays its cock sounds, so they're known by
  the time it's held. vr_reload.cpp PlayRack: the pull's sample at 40 % of the pull (a locked slide: on the
  grab), the release's when the hand lets go, decoded and resampled into our cues (CueSample, gain 0.8); our
  clicks only when the sample hasn't been seen. dev_racksound: 10 s in, pull then release (to hear them).
- Not yet heard on the headset (the install of this build wasn't approved yet).
- (later the same day) magazine sounds too: AK eject/pull-out/knock AkUnld0 (wdd +0x4000, 3492 @ 24000), seat
  AkLd0 (+0x4E00, 4248 @ 20000); pistol PstUnld0 (+0x7400, 9036 @ 32000), PstLd0 (+0xC500, 6552 @ 24000). The game
  only plays these in its own reload, so they're found from the pull's sample (seen at the draw) by their .wdd
  offsets, checked to look like ADPCM (every block's step index <= 88, reserved byte 0). Offsets from the
  recordings (base = the fire loop's address), every block header checked in the files. Unrecorded: AkLd1
  (2880 @ 20000, most likely +0x5F00, the only gap that fits) and PstCockP1 (5400 @ 24000: +0x9800, 0xDF00 or
  0xE800); PstLd0b (+0xAE00) follows PstLd0 in the game's empty reload (likely the slide release). The headset was
  put to sleep (KEYCODE_SLEEP, at the user's word) with this build not yet installed.

## 2026-11-22: seating by the magazine's top (user test 5)

- User test 5: neither gun ever seated a magazine (the log: many held magazines dropped, no "magazine in").
  The pistol's rack sounds were found and played (PstBrch0 at 817E1880, PstBbrch1 at 817E0480), the AK's
  unload found from its pull (817DFA80); the pistol's unload wasn't (its draw hadn't played the pull yet).
- The cause: the well (the seated magazine's middle and axis in C) was only published while the magazine was in
  the gun (states 0 and 3), so once it was out the target stayed where the gun had been at the eject while the
  gun moved on with the hand. Lining up also wanted the held magazine's middle within 1.5 cm of the seated
  middle and turned within 35 degrees: on a pistol that puts the off fist inside the gun hand.
- Now (the user's rule): vr_gun.cpp publishes the well every gun draw (the game's own pose of the magazine bone
  is still in the gun), with the magazine's top and bottom measured along its up (MeasureMag). vr_reload.cpp
  seats when the held magazine's top (its middle + up x top) is within 2 cm (kSeatReach) of the line from the
  well's mouth to where the top sits seated; the mouth is the seat less GunParts depth (AK 4 cm, a guess) or, 0,
  the whole magazine but its 1.5 cm base (the pistol's grip). The hand's angle no longer matters. It then slides
  home along the well in 0.1 s (g_insert counting down; the renderer draws it on the axis) and seats.
  Diagnostic: "held top D from the well, B below its seat" twice a second within 15 cm.

## 2026-11-22: the AK's charging handle zone

- User: the pistol's slide racks fine, the AK's handle couldn't be taken. Its zone was a 2.5 cm ball 2 cm out
  from the knob (mesh x 0.037), fine for a slide taken palm over (the controller sits right on it) but a knob is
  pinched from its side, which puts the controller's grip point several cm out past that ball (the log had no AK
  rack at all).
- Now a rack zone can be a line: GunParts rack_out/rack_len. The AK's runs from the knob's tip (x 0.03, y 0.05,
  z 0.172 on the spare bone) 7 cm out along mesh +x (the side it's on); the hand within 2.5 cm of that line takes
  it. vr_gun.cpp publishes both ends in C (VrRackAt). The pistol's stays a point. Racking works with the
  magazine in or out (states 0 and 1) as before.
- Diagnostic: "off hand D from the rack zone (state, on the gun)" twice a second within 12 cm, not racking.

## 2026-11-22: user test 6 (seating works; the handle zone, the handle not moving)

- Seating worked on both guns: the pistol at 2.7 cm then in (its top 10 cm below the seat, in the grip), the AK at
  1.6-2.9 cm. The game's load sounds played (PstLd0 at 817E7F80, AkLd0 at 817E0880). The AK racked five times;
  a rack after seating on a locked (empty) gun chambered the pending 60 (no round thrown, correctly).
- The AK's handle zone: while trying, the off hand sat 2.3-3.5 cm from the 7 cm line (reach 2.5), so most
  presses missed. The user's idea: an invisible extension of the handle, a cylinder 2-3 cm out from the knob. Now
  the zone is 3 cm out from the knob's tip along mesh +x, taken within 3.5 cm of it (GunParts rack_reach); the
  diagnostic adds where the hand is from the knob (out, up, toward the muzzle, cm) to fit it by.
- The handle didn't move on the headset although the 18 vertices are retagged (the log) and the slide (bone 3)
  is offset by VrSlide; the vertices are written before the draw's upload, so the cause isn't visible from the
  code. dev_rackheld (VrSlide always 1) and the retag's log line now giving the moved vertices' bounds are there
  to look at it side on (dev_fakehands_side).

## 2026-11-22: the AK's charging handle made (headset test, fake hands, with the user's okay)

- Why it never moved: the AK's mesh models **no charging handle** (it's painted in the texture). The 12 vertices
  (18 entries) the retag box caught, x 0.0162-0.0172, y 0.041-0.058, z 0.171-0.173 on bone 75, are three tiny
  rivet bevels (each a 1 mm slope from an inner edge to an outer one) ahead of the magazine. They were moved back
  with the rack all along, unseen. The receiver is +-0.0173 wide; nothing on it sticks out (aklow/ak.csv dumps).
- The fix: RetagMag (vr_gun.cpp) also rewrites those vertices' positions each draw (GunParts tab, AK 0.04): the
  rivets' inner edges stay, their outer edges go out to x = 0.04 and forward 1.2 cm, their heights spread to meet
  (one tab 1.7 cm tall, 2.3 cm out). Forward, not back: the bevels face out and to the rear, and raked back the
  face turns inward and isn't drawn (culled: a 15 cm tab raked back was invisible from every side).
- Seen: dev_tab "0.15 0.12" (a tab 15 cm out, lifted 12 cm) drew a big slab off the gun, so the vertex writes
  reach the draw; dev_tab "0.06 0.04" side on (dev_fakehands_side) showed the slab ahead of the receiver, and with
  dev_rackheld the same slab ~7 cm back. At its real size it's small and as dark as the receiver side-on; from
  the player's place (behind, the port side, the gun's left: shells go left) it faces the eye.
- The handle zone is on the tab's tip now (rack point x 0.04), 3 cm out from it, reach 3.5 cm.
- Dev markers added: dev_rackheld (the slide/handle held back), dev_tab ("reach [lift]": the tab's x, and raised,
  to see it). Screenshots: `adb shell screencap -p` to a file then pull (PowerShell's `>` mangles the PNG).

## 2026-11-22: every gun's parts and sounds from the disc (user: the AK's way for rifles, the pistol's for pistols)

Done offline from the disc (the user away; no headset run), with scratch scripts reading `/levels/*/fpguns/bg1_<gun>.db`
and `.wdd` (every level's copy of each gun file is the same, checked by hash).
- **Bones by name.** Each gun's `.db` holds its skeleton's names, NUL-terminated, from `World`: World, Extra, Root,
  the left arm, the right arm, the gun's own bones, the right thumb. A bone's palette row is 3 x its place in that
  list. This gives the AK's 81 (AssualtRifle_Magazine) and 87 (Bullets), the pistol's 111/114/117 (Hammer,
  Magazine, Slide), all found earlier on the headset, and the magnum's speed loader at 9 before its arm.
- **Vertices.** The gun's mesh is in the `.db` raw, stride 36 as drawn (position, PBYTE4 weights, SHORT4 rows): the
  largest skinned run (twice, two copies). The AK's is 3528 + 288 + 94 + 72 = 3982 vertices, its gun draw's
  buffer. A copy of MeasureMag run on them gives the AK magazine's middle 0 -0.054 0.127, up 0.03 0.94 -0.33, as
  measured on the headset.
- **The AK has a real charging handle.** Bone 84 AssualtRifle_Slide (94 vertices: the bolt carrier, x 0.005-0.031,
  z -0.024-0.136), its knob tip at (0.031, 0.065, 0.132). The csv dumps that showed "no handle" held only bones 75
  and 87 (part of the draw). The rivet tab, the retag path, dev_tab and dev_magbox are gone; the AK racks bone 84.
- **Parts** (vr_reload.cpp kParts; knob = the slide bone's outermost vertices; all on mesh +x but the M16's T):

| gun | magazine | rounds | slide/handle | rack point | magazine middle / up (table) |
|---|---|---|---|---|---|
| AK1 AK5 (AK-47) | 81 | 87 | 84 | 0.031 0.065 0.132 | measured |
| PST PS5 (pistol) | 114 | - | 117 | 0 0.085 -0.078 (palm over) | measured |
| GK1 GK5 (Glock) | 117 | 114 | 120 | 0 0.077 -0.074 (palm over) | measured |
| ASR AS5 (G36C) | 78 | - | 81 | 0.025 0.076 0.100 | 0 -0.055 0.075 / 0 0.99 -0.14 |
| M16 M45, BNS | 78 | 81 | 84 (T handle) | 0 0.095 -0.100, zone back along -z | 0 -0.010 0.077 / 0 1 0 |
| MP1 MP5 (MP5) | 78 | 81 | 84 (lever) | 0.030 0.097 0.208 | 0 -0.032 0.094 / 0 0.94 -0.34 |
| P90 P95 | 78 (on top) | - | 81 | 0.025 0.028 0.102 | 0 0.067 -0.164 / 0 -1 0 (in downward) |
| SMG SM5 (Uzi) | 114 (grip) | - | 117 | 0.029 0.051 0.029 | 0 -0.070 -0.028 / 0 1 0 |
| SM3 MC5 (MAC-10) | 111 (grip) | 114 | 117 | 0.0365 0.0736 0 | 0 -0.038 -0.025 / 0 1 0 |
| SNR SN5 (WA2000) | 81 | - | 84 | 0.025 0.045 0.120 | 0 -0.002 0.092 / 0 1 0 |
| HVY HV5 (M249) | 99 (box) | - | 114 | 0.035 0.077 0.082 | 0.025 0.035 0.128 / 0 1 0 |

  Where the measure's up (toward the highest tenth) wasn't the well's, the table's is the magazine's long axis
  (principal axis of its vertices) or straight up (the P90's lies flat; the WA2000's is a short box; the M249's box
  is wider than tall); those guns use the table's middle, up, top and bottom. Rifle handles: the zone 3 cm on from
  the knob, 3.5 cm round it (the AK's user-tested values). hold ~0.6 of the top over the middle; depth from the
  lowest receiver vertex beside the magazine (rifles 3-5 cm; grip magazines all but the base). Slide travels are
  guesses (rifles 6-7 cm, Glock 3.5). The rounds bone of a magazine rides with it (in hand, seating, dropped).
- **Sounds.** A wave dictionary entry: u32 0x0043CDC0, rate, 4, length, ..., **the sample's offset in the .wdd at
  +0x40**, then its name. This reproduces every offset recorded for AK1 and PST. The sample bytes the game played
  on the headset (snd_ dumps: AkCock0, AkCock1) are the disc's exactly. Each role sound (pull, release, unload,
  load) is found from any of the gun's samples the game has played (its fire loop every shot, its cock at the draw)
  and played only if a hash of all its bytes matches the disc. Guns share lengths and rates (M16UnLd0 = P90Ld0's;
  AS5's UnLd0 = Gkld0's), and the silver ones move the same sounds. **PS5's samples sit elsewhere than PST's**
  (PstUnld0 +0x7E00, PstLd0 +0xCF00): the old table played PST's offsets for it.
- One-piece cock sounds split where they go quiet (loudness every 10 ms, whole 36-byte blocks): GkCock0 at 0.09 s,
  G36 Cock 0.25, M16Cock0 0.10-0.42 / 0.46-, P90Cock0 0.235, Uzi/MAC-10 Cock 0-0.20 / 0.24-. MP5: Mp1Cock0 back,
  Mp1Tap0 (the slap) forward. M249: HvMgnCk0 back, HvMgnCk1 from 0.28 s forward; HvMgnULd0 out, HvMgnLd0's first
  0.4 s in. WA2000: Cock0 is one burst, played whole on the release (no pull sound); its Unld0 from 0.3 s (silence
  before).
- RM1/RM5 (Remington 870, shells) and MGN/MG5 (the magnum: the user's exception) now keep the game's reload; they
  had been on by hand with no parts (seated at the gun hand).
- Built; not run on the headset (no okay this turn).

## 2026-11-22: first multi-gun headset run (cut short), switch fixes

- Installed (the package is `com.slimybirch.blackquest`; its folder `Android/data/com.slimybirch.blackquest/files`)
  and run with dev_autostart, dev_fakehands(_side), dev_rackheld, dev_give. Seen in the log before the headset
  dropped off Wi-Fi (asleep, off the head): the pistol's magazine measured as before (bone 114, mesh 5905, middle
  0 -0.022 -0.057, up 0 0.96 0.28) and the AK's (81, mesh 5878, 0 -0.054 0.127, up 0 0.94 -0.35). No screenshots.
- dev_give can't give a gun already carried (the pistol at the start: ten tries, then the list stops): list the
  held gun first.
- Git Bash turns `/sdcard/...` arguments to adb into Windows paths: MSYS_NO_PATHCONV=1.
- Fixed (found reading the switch paths): the slide's lock and pending rounds belonged to no gun, so an AK left
  locked empty (or with a magazine seated on the lock) passed its lock and rounds to the next gun. Now kept per gun
  code across switches (g_kept); a kept lock with rounds in the gun is dropped as stale. The dev markers' timers
  (dev_eject, dev_magfresh, dev_racksound) now count from each switch, so one dev_give run covers every gun.
- Fixed: the measured magazine shapes were cached by bone number alone, which guns share (AK/WA2000 81, pistol/Uzi
  114); a change of parts now clears them, and ends a dropped magazine (its pass draws the held gun's mesh, so it
  would have turned into the new gun's).
- Seen on the headset (below): both fixes ran through the whole cycle.

## 2026-11-22: every gun run on the headset (dev hands, with the user's okay)

- Runs: dev_autostart, dev_fakehands(_side), dev_rackheld, dev_give `PST AK1 GK1 ASR M16 BNS MP1 P90 SMG SM3 SNR HVY`
  (10 s each), then again with dev_eject, dev_magslide, dev_racksound (eject 8 s into each gun, the magazine back
  6 cm out on the well line, the rack's pull and release). Screenshots every ~2.5 s (scratchpad only).
- Every gun was given; each magazine bone found its vertices where the disc table has them (log "magazine bone N of
  mesh M": AK 81/5878, pistol 114/5905, Glock 117/4118, G36 78/6856, M16 78/5679, M203 78/6966, MP5 78/7042, P90
  78/4985, Uzi 114/6773, MAC-10 111/4758, WA2000 81/6464, M249 99/8345). Each eject dropped its magazine (landing
  logged), ammo went back to the reserve, no game refill.
- Sounds: every gun's unload, pull and release came from the game's memory, but the pistol's and (in one run) the
  Uzi's: none of their samples had played yet (no shots, and their draws play no cock). **Fixed**: then the gun's
  `.wdd` is read from the disc once (weapons::GunWaves, the first level that has it) and the sample played from it
  after the same whole-sample hash (sound::CueAdpcm). Seen: "PST unload: from the disc's .wdd at +7400", pull +5E00,
  release +4A00.
- Seen: the G36's magazine out below the well on its line, the M249's box below its feed (the belt goes with it).
- **Fixed: the P90's magazine went into the gun.** It lies on top and goes in downward, but its table had the way
  in as mesh +y (every other gun's), so out was down into the receiver (hidden) and seating aimed upside down. Now
  up 0 -1 0, top 0.015 / bottom -0.013 (its faces swapped). Seen after: the magazine lifted above the gun on its
  line.
- Not checked (needs hands): the zones, the travels, seating by hand, the P90 held in the fist. Dev markers removed.

## 2026-11-22: user test 7 (every gun by hand), and the fixes from it

User: reloads and handles good on every gun but the pistols (wants the top and back half of the slide); the arms
glitch holding the Uzi and the M249; the M16, M16+M203 and M249 need buttstocks (the viewmodels have none: first
person never showed them; from the user's photos); shots go low at distance on the M249, M16, MP5 and Uzi; the
WA2000's bolt should be worked by hand after every shot, the game's animation gone. Next: shotguns, the magnum.
- Log of the test: every eject, seat, pull-out and rack logged as meant on all twelve guns, the game's sounds
  found (the pistol's from the disc copy once).
- **Arms on the Uzi and M249**: the arm rig (vr_gun.cpp kRig) had fixed bone rows from the AK's and pistol's
  skeletons. Each gun's .db names its own (World first, row = 3 x place): the Uzi's left hand lacks
  Finger4_Tip_lft, so its right arm is a row early (63/66/69, fingers 72-129); the M249 lacks the left
  Joint_wrist_twist and that fingertip (left 9/12/-/15, fingers 18-60; right 63/66/69, fingers 72-123); the
  magnum's speed loader bones come first (left 30/33/36/39, fingers 42-84; right 87/90/93, fingers 96-129). Every
  other gun matches the table. RigOf(code) now gives each its own; the fingers' cache is by gun and mesh. Seen
  with test hands: the M249's arms hold it right.
- **Aim low at range**: the drawn gun kicks up 1.5x the game's view kick, but the shot followed the unkicked hand
  ("the game's direction carries its kick"). Logged against the game's camera, it doesn't: the M249's shot 0.9 deg
  up of the camera at kick 0, 0.8 at kick 3.5 (that constant is the game's muzzle-to-crosshair convergence). So
  sustained fire went under the rising barrel by ~1.5x the kick (the M249 to 7.5 deg, Uzi 4.4, M16 3.2, AK 2.2):
  the guns the user named kick hardest. Shots now follow the kicked hand. Also checked: each gun's muzzle locator
  is exactly its root bone's +z (logged, all twelve), so the barrel and the aim agree.
- **Pistol slides**: the zone is a line 1.4 cm over the slide's top from its rear end to its middle, 4 cm round
  it (pistol slide z -0.094..0.129, top y 0.066; glock -0.090..0.101, top 0.060; from the disc).
- **WA2000 bolt** (GunParts bolt): a shot (the clip down since the last tick) leaves the rest pending, the clip at
  0, the bolt forward (g_spent); a rack (pulled > 70 %) chambers them; a magazine seated on a spent chamber waits
  for the rack too. The game's cycling after each shot (its fire animation: animtrigger:weapon "Shell Eject" and
  gunaudio SnpRfl-Cock0, bg1_snr.db 0x9B010) isn't drawn: while the slide bone (84) is off the root (75) the slide
  is put back on the root and the arms keep their last pose relative to the root; the game's own play of Cock0
  (6156 B @ 32000) is muted (sound::Mute, buffers.cpp Play) while it's held by hand. Seen: after a shot the HUD 0,
  the rest waiting. Not seen with hands: the rack after each shot.
- **Fixed (found reading)**: rounds pending on a locked slide were lost when that magazine was ejected, knocked or
  pulled out (the next seat overwrote them); they go back to the reserve now.
- **Stocks** (vr_gun.cpp StockOf, a second draw of the gun draw that holds its pistol grip, vulkan.cpp): the M16,
  M45, BNS get a carbine's collapsible stock (a buffer tube r 1.55 cm on the bore's line from the receiver's back
  at z -0.115 to -0.33, the stock z -0.215..-0.355, 4.4 cm wide, butt y -0.062..0.090); the M249 its fixed stock
  (z -0.125..-0.435, 4.2 cm wide, top 0.104..0.094, butt down to -0.078). On the root bone (75, the M249's 90),
  vertices as the gun's (36 bytes: position, weights, bones, normal packed 11:11:10, uv), uv a point in the gun's
  own black pistol grip (M16 0.0817 -0.159, M249 0.4785 -0.0369, from the disc), both windings. Seen drawn (test
  hands, M16 and M249), flat black; their shapes not yet judged in the hand.

## 2026-11-22: the stocks textured from the handguards

- User: the M16's stock in the texture of its handguard; the M249's likewise (its own handguard: the M16's
  coordinates would read another part of the M249's texture sheet).
- Found on the disc: the M16's handguard (bone 75, z 0.13..0.31, r 0.032 round the bore at y 0.0715) repeats every
  4.6 cm along its length, u 0.309 (z 0.150) to 0.170 (0.195) and back; round it v -0.62 at its sides to -0.84 at
  its top and bottom, a quarter turn (5 cm of arc). The M249's handguard side (bone 90, x 0.024..0.030) is mapped
  flat: u = 0.134 - 2.27 (z - 0.341), v = -0.254 - 5.26 (y - 0.028), over z 0.341..0.371, y 0.028..0.070.
- StockFace now cuts each face into cells of that patch's size (its own s, t: along z and up the sides, along the
  edge and across the rims, along and round the tube) and textures each cell with the patch, mirrored in odd cells
  as the handguard repeats; the side outlines are cut at their one inward corner into two convex pieces.
- Seen (test hands, side on): the M16's stock and tube in the handguard's ribs; the M249's in its patch, which
  holds repeating oval shapes (as on its handguard side), mirrored cell to cell: a busy, quilted look.
- Added to TODO (user): no fire-mode change animation, the mode kept on right stick up (the pad's d-pad up), no blur;
  no blur for objectives and tips; the title cards' text without its black box, and the head not moving opposite
  to the player in a level's first seconds.

## 2026-11-22: detailed stocks from the user's photos, plain black

- User: plain black stocks (the handguard texture's cooling holes showed on the M249's), and new photos: an M4
  6-position stock for the M16, the FN M249 stock; as detailed as possible.
- tools/stocks.py lofts them from cross-sections (smooth normals) and writes src/game/vr_stocks.h (positions,
  normals, triangles); with a folder argument it also renders shaded side and three-quarter previews, which were
  checked against the photos. M16 (1734 vertices, 2852 triangles): the end plate and castle nut, the buffer tube
  (r 1.55 cm) on the bore's line, the stock z -0.200..-0.368 (round top over the tube, two rib grooves along each
  side, a web deepening from nothing at the front to the toe at y -0.060, 4.4 cm wide at the butt), a pad to
  -0.380, the release lever under the front, the sling mount at the toe. M249 (3114 vertices, 5712 triangles), from
  the side-on photo at 1180 px = 30 cm (z = -0.125 - (px - 160) x 0.000254, y = 0.105 - (py - 140) x 0.000254):
  the mounting flange with its lugs, the slim wrist, the comb rising to the flat top, the underside's rounded chin,
  the rubber pad; superellipse sections 3.7-4.9 cm wide.
- Colour: one point of the gun's own texture. The pistol grip's black (the first try) was too dark for the light to
  show any shape. dev_stockuv (the app folder: "u v" pairs, each for 3 s) cycled candidates on the headset: the
  back of each receiver shows the shape as a dark grey-black with a sheen: M16 u 0.99 v -0.40 (its strip at
  u 0.978..0.999), M249 u 0.6752 v -0.7416.
- Seen with test hands, side on (the shapes and the colour candidates); installed with the chosen colours.

## 2026-11-22: the M16 stock in more detail (user: the M249's is perfect, keep it)

- tools/stocks.py m16(): four grooves along each side of the housing (smooth dips 1.4 mm deep, 6 degrees wide at
  12, -2, -16 and -30 degrees, fading over the first and last centimetre), a 1.2 mm collar at its front, the castle
  nut's four notches; the release latch swept along a curve from its hinge (two bosses) under the housing's front
  back 4.5 cm, a flat lever 1.2 cm wide ending in a thicker finger tab curling down, in its pocket; the web now
  starts behind the latch (z -0.25); the sling slot's rim (raised 1.3 mm, crisp: a recess let into the smooth loft
  shaded as a smudge in the preview) on each side, z -0.300..-0.346; ridges across the butt pad's face; a sling loop
  under the toe. 8020 vertices, 13828 triangles. Previews checked; installed and seen with test hands (the
  test view is from behind and below, against a lit window: the pad's ridges and the loop show in silhouette, the
  sides' details are in shadow there).

### 2026-11-22: the M16 stock traced off the photo
- The user wanted the M16 stock exact to their photos. The old one was a loft from my reading of the photos (round
  housing with grooves); the photos (an M4 stock, side-on and three-quarter, only 204 x 192 px) show something
  else: a flat-sided housing with 3 rows of 5 windows, a web with a sling slot through it, a lever under it with its
  tab hanging down, a lock-pin knob, a raked butt pad, a sling loop under the toe. Now traced: the side-on photo
  upscaled with a pixel grid (scratchpad up.py), every outline read off it in photo px, mapped by p16() at 0.95 mm
  a px (188 px = 17.9 cm; the front at z -0.200, the tube's middle on y 0.066). Flat-faced extruded profiles
  (slab(): ear-clipped sides, tapered 1.1 to 1.5 cm half width front to butt), the windows as a frame of rails
  and posts 2.5 mm proud of the housing's sides, the slot as the web built in bands round it. 2086 vertices. The
  side preview matches the photo's outline. Built, not installed yet.
- Revised (user, marked on the render): the housing is a round tube (r 1.85 cm; the windows' frame now curved
  strips of its wall over a 1.65 cm core), the butt pad oval seen from behind (straight sides, round ends 4.2 cm
  across, edges rounded over, the ridges cut to its width; the web stops at py 156 inside its round bottom), the
  sling loop lying flat across the stock under the toe. 3208 vertices. Built, not installed.
- The sling loop (user): a rectangle of rod 2.6 cm across the stock, hanging 1.3 cm below the pad's bottom from a
  hinge block at the toe (px 21..30, py 157..166). Installed on the headset.
- dev_bright (vulkan.cpp, the frame filter's post.z): a gamma lift of the whole frame for test shots, the value
  in the file (2 if empty). Shot at 2.2 and 4: the scene lifts well, but the stock barely does: its colour is the
  pistol grip's texel, near pure black, so a lift has little to work on. The windows' frame, the pad's oval edge
  and the hanging loop show; the faces stay black. Markers removed, the game stopped.

### 2026-11-22: the stock's sliver, and the stocks' greys
- The line the user circled by the M16's stock (a thin strap from the castle nut down to the sling loop, a faint
  wedge beside it) was the stock's own draw: the gun's pipeline draws triangle strips (vulkan.cpp, a.strip; the
  M16's gun draw is one), and the stock's indices are a list, so each triangle was joined to the next. Most joins
  were small and hidden; the join from the list's last triangle (the loop) to the reversed copy's first (the
  castle nut) was the sliver. Found by elimination on the headset: not the sleeves, the cord's bones (87 90 99 102),
  the left arm or the gun's mesh (dev_hidebone); gone with the stock drawn empty; the drawn data dumped and matching
  vr_stocks.h exactly; only whole-stock draws had it. Fix: when the gun's draw is a strip, the stock goes as a strip
  of lone triangles (a a b c c, the joins without area), both windings (a strip's culling flips with each
  triangle's place). dev_stockcut (vr_gun.cpp: "from to" fractions of the stock's triangles, each drawn alone in
  turn for 3 s) kept for finding parts; parts of the M16 stock: tube 0-0.078, housing 0.078-0.685, web -0.712,
  lever -0.729, pad and ridges -0.892, loop -1.
- Colours (user: grey like the receiver): M16 u 0.91 v -0.33 (the lower receiver's back, verts 299-303 of the
  mesh), M249 u 0.70 v -0.76 (its receiver's flat side). Picked by single-colour runs; dev_stockuv's cycling log
  lags the screen, so its labels can't be trusted for a burst. Seen at normal brightness: both match their
  receivers, the M16's line gone. Test markers removed.
- dev_bright (vulkan.cpp) stays as a test-shot tool.
- Textured instead (user: the colour to change with the light as the receiver's does): the stocks now carry a plain
  patch of their own receiver's texture, alpha included (the gun textures' alpha is the worn-shine mask). The gun
  textures are in each .db: DXT5, 512 x 256, at offset 512, the size at 440 (scratchpad guns/dxt.py decodes them);
  texel (x, y) is u = x/512, v = y/256 - 1. tools/stocks.py: split_long() cuts every edge over 1.2 cm at its middle
  (shared cuts, no cracks), texture() projects each vertex square to its normal's main axis and tiles the patch
  mirrored. Patches, found by searching for the evenest shade and checked texel by texel: M16 x 358..390 y 192..207
  (its lower receiver between the pins and the bottom edge; at 600 texels/m, stretched 2x so the folds sit 2.5 cm
  apart: a thinner strip folded faster than the triangles and smeared), M249 x 248..296 y 120..152 at 1200/m (its
  receiver's scale, measured off its vertices). M16 18676 vertices 32782 triangles, M249 7730 / 14768. Textured
  previews (scratchpad texprev.py) clean. dev_stockuv removed. The strip form of the stock's indices is made once
  per list. Built, not installed (needs the user's okay).
- The M249 stock retraced (user: model it exactly, smaller, its front lined up with the receiver): off the user's
  new side photo (968 x 729), scaled so its flange (py 85..350) is the receiver's back end in the mesh (z -0.144,
  y 0.039..0.105, 4.4 cm wide; the old one, 0.0254 cm a px off a bigger crop, made the flange 12 x 6 cm): 0.249 mm
  a px, 20 cm long, 3 flange heights as in the whole gun's photo. Wrist, comb, the cheek rest bevelled in above its
  crease, the chin, the pad with 16 ridges, the sling swivel; the flange the receiver's size, squarer. Textured as
  before (its receiver's patch). 7265 vertices. Installed and seen lit on the headset: the flange flush with the receiver's back, the M16's textured stock clean, no line. Test markers removed.
- The M16 stock scaled up (user, with a photo of a whole carbine for scale): against that photo's receiver (its
  back to the handguard's rear, 0.24 m in the mesh: 1.05 mm a px) the stock is 21 cm long and 15 cm tall, its front
  6 cm behind the receiver's end. tools/stocks.py: K16 = 1.2 times every size (S16 1.14 mm a photo px, the housing
  r 2.22 cm, the web, lever, pad 5 cm across, loop), the front moved to z -0.178, still on the bore's line. 21438
  vertices. Built; not installed (the install was refused this turn without a fresh okay).
- The M16 stock's own texture (user: the stretched receiver patch came out too light; a new texture modeled on the
  gun's). Made at run time, so nothing game-derived is in the repo: vulkan.cpp decodes the gun's stage-0 texture
  (DecodeLevel, once per texture address), shades the receiver patch the stock's uvs use (vr_gun.cpp
  VrStockTexture: x 358..390 y 192..207) down to the mean of the gun's own plastic (the pistol grip, x 35..85
  y 120..200: x0.73 on the M16), uploads it (PixelImage, outside the pass) and binds it in stage 0's place for the
  stock's draw only (its own descriptor set; the gun's set back after). Alpha (the shine) kept. Log line "vulkan:
  stock texture from ..". The M249 keeps the gun's texture as it is. Built with the 1.2x M16 stock; not installed
  yet (needs the user's okay this turn).
- Tested on the headset (lit): the first build made no texture: DecodeLevel leaves DXT as blocks (its Host format
  is BC3), so the size check failed quietly; now DecodeDxt turns the blocks into BGRA first. Log: "stock texture:
  stage 0 .. 512x256 format 0f" then "stock texture from 83cb7200, the patch shaded by 0.73". The stock now reads
  as dark as the receiver, 1.2x bigger, no line. Test markers removed, the game stopped.

### 2026-11-22: the stocks' painted shading
- User: the game's guns have shadows and darkened edges painted into their textures; the stocks should too. Shorter
  normals do nothing (tried with a dev switch: the game's lighting normalises), so it's in a texture of the stocks'
  own. tools/stocks.py atlas(): every triangle unshared with its own cell (shelf-packed, 600 texels/m, 2 texels of
  rim; M16 1024x1024, M249 1024x512), per corner its atlas uv and st (metres on the plane square to its triangle's
  main axis, so the patch tiles without the old smearing across folds), per triangle its sharp edges (35 degrees,
  or open). No game texel in it: vr_gun.cpp BakeStock paints the cells at run time from the gun's texture
  (vulkan.cpp decodes it, DXT to BGRA): the receiver patch mirrored at each repeat (bilinear), times the plastic
  tone (M16 x0.73, the grip's mean; M249 1), times occlusion (disks of the stock's own surface about 1 cm across,
  by area, within 3 cm, in front of the texel and facing it: area cos cos / (pi r^2 + area), x1.1, floor 0.35;
  worked out once a 3x3 block) and sharp-edge darkening (0.35, falling off over 1.5 mm). Alpha shaded the same.
  On its own thread (about 0.7 s on the headset for either); the stock waits for it (not drawn till its texture is
  up). Log: "vr gun: stock texture baked, ..". Seen lit on the headset: the M16's window frame and housing edges
  shaded like the gun's, the M249's edges and crease. First tries took 17 s and 10.6 s on the render thread
  (6 mm disks; a long thin strip cut into thousands): disks by area and the thread fixed it.
- The M249's stock darker (user, with a photo of the gun): its tone now from its own pistol grip (x 235..290
  y 170..245, x0.86 of the patch) and 0.8 more on top (StockSrc::darker): about 0.69 in all; the painted shading
  stays on top of it. Installed and seen lit on the headset ("patch shaded by 0.69"); markers removed.
- Darker still (user): the M249's darker 0.8 -> 0.58, about 0.5 of the patch in all; the M16 the same 0.58 on its
  grip tone (0.42 in all). Installed and seen lit on the headset: both darker, their edges and crevices still show.
- A bit darker again (user, "almost there"): both darker 0.58 -> 0.46: the M16 0.33 of its patch in all, the M249
  0.39. Installed and seen lit on the headset; edges and crevices still show. Markers removed.
- Darker again (user): both 0.46 -> 0.36: the M16 0.26 of its patch, the M249 0.31 ("patch shaded by" in the
  log). Seen lit on the headset; each step shows less than its number (the game's light on the gun is mostly flat
  ambient, which evens out the texture's shade). Markers removed.

### 2026-11-22: shotguns, a shell at a time
- User: the SPAS 12 (SHG/SH5) and Remington 870 (RM1/RM5) loaded a shell at a time, pumped after each shot, a
  shell loadable after any number of shots up to the game's own count, shells pinched between the off hand's
  thumb and index finger. Off the game's reload (kGameReload) and onto ours (vr_reload.cpp GunParts .shells).
- Skeletons (.db): both Shotgun_Root 108. SPAS: Shotgun_Pumpgrip 111 (z 0.212..0.454), Shotgun_Shell 114 (a mesh
  of its own, 275 vertices, drawn by the game only in its reload: z 0.129..0.177, round y -0.054, r 7.5 mm; its
  texture u 0.947..1.0, hull v -0.067..-0.225, brass v -0.001..-0.067; the SPAS texture is 256 x 256),
  Shotgun_Trigger 117. Remington: Door 111 (loading gate), Shotgun_Door 114 (ejection cover), Shotgun_Pumpgrip 117
  (z 0.229..0.434), Shotgun_Shell 120 (in the gun's main mesh, z 0.12..0.177 under the receiver).
- Sounds (.db dictionaries, scratchpad guns/gen2.py): SPAS Cock0 (0.56 s, split at 0.23 s: pump back / forward),
  Ld1 a shell in; Remington Cock0 / Cock1, Ld0. The game's own per-shot pump is muted: sound::Mute has two slots
  now (the Remington's back and forward are two samples).
- How it plays: the shell is the gun's own shell bone (mag), carried in the off hand from the chest (grip), loaded
  when its tip comes within 3 cm of the loading port's line (kShellReach; the port = the shell bone's rest, its
  axis the barrel's way, 5 cm deep): into the chamber if it's live, else waiting (g_pending) for the pump. Each shot
  (the bolt rule, as the walther) puts the rest waiting and the chamber empty; pumping (the off hand's grip anywhere
  on the pump: a 17 cm zone along it, 5 cm round, worked 8 cm back) chambers them; pumping a live round throws it
  out (as a real gun); pumping on nothing leaves the chamber empty (the next shell waits for a pump). No drop, no
  eject button, no lock on the last shot; a shell let go of away from the gun goes back (nothing taken). The game's
  pump animation after a shot isn't drawn (vr_gun.cpp WorkedGun: the pump back on the root, the arms kept, as the
  walther's bolt). The fingers pinch a held shell (thumb 0.85, index 0.7, the rest loose).
- The SPAS's shell is ours (vr_gun.cpp MakeSpasShell, the same size and place, its texture where the game's is),
  drawn as the gun's extra mesh (the stocks' draw; no texture of its own: the gun's) and in the hand pass too
  (vulkan.cpp: the extra mesh drawn with the hand's constants when VrStockShell). The shell is hidden in the gun
  except while going in.
- dev_shells (vr_reload.cpp): from 6 s into a shotgun, every 6 s: a shell in the hand (0.5 s), out along the port
  (0.5 s), loaded, then the pump worked back (1.5 s) and forward; it logs each phase. Tested on the headset with
  dev hands, both guns: shells load ("shell in, clip 6"), the pump moves back (seen) and cycles with the game's
  sounds, the per-shot pump is quiet. The held shell is drawn where the real controllers are (they lay on the
  desk; dev hands only fake the arms' pose), so its place in the pinch needs the user's hands.
- SPAS modes and pumping from the fore-grip (user): the game's SPAS has no second mode (dev_modeflip: the d-pad's
  up pressed every 6 s, the weapon's words diffed round each press: nothing flips with it; the game pumps after
  every shot whatever is pressed). So ours: the fire-mode button (the right stick up) on the SPAS switches pump /
  semi-auto (vr_reload.cpp, kept per gun; a click: sound::Cue). Any gun: the button's press buzzes the gun hand very
  lightly (vr_body.cpp, 0.12 for 20 ms); a gun the game gives modes still plays its own sound. Pump mode is read off
  the game: a shot needs the hand's pump only if the game starts its own pump within 0.7 s of it (vr_gun.cpp
  g_cycled_ms, when WorkedGun's part is off its rest); semi-auto: the next round's in.
- The pump is the fore-grip now (no rack zone for shells): the off hand holding the fore-end aims two-handed; a shot
  that needs the pump puts it in pump mode, the hand locked on the pump from its most forward point: a clear rock
  back, 7 cm (kPumpStroke) with the hand at least 0.5 m/s back along the barrel (kPumpSpeed) when it gets there,
  counts (the back sound, a buzz); forward again under a quarter of the stroke chambers (the forward sound) and it's
  aiming again. A slower or shorter pull moves the pump but counts for nothing; letting go of the fore-end cancels.
  The drawn off hand goes back with the pump (vr_gun.cpp PumpBack, into the arms' left delta).
- Tested on the headset with dev hands (dev_lefton, dev_autofire, dev_shells, dev_modeflip): pump mode "fired, pump
  to chamber" then "pumped, clip 6" every cycle with a shell loaded between; with the mode button "mode semi-auto",
  shots "fired semi-auto, clip 5, 4", back to pump "pump to chamber". Markers removed.

### 2026-11-23: the user's shotgun test, fixes
- Play log: a shell was taken twice (SPAS and Remington state 2, a second each) and let go: the take was the off
  hand's grip, and the user pinched (its trigger). Shells are taken and held on the off hand's trigger now
  (vr_reload.cpp take), and xr::TakeLeftTrigger keeps that trigger from the game (its grenade) while the off hand
  is at the chest with a shotgun or holds a shell.
- The pump stays open (user: to load shells): worked back and let go of, it stays back (pump_open); shells loaded
  then wait in the tube; taken again, the hand is locked on it at the back, and forward chambers. Opening throws out
  a live round and puts the rest in the tube. A clear rock back on the fore-end opens it at any time, not only
  after a shot that needs it.
- The shot clock (the weapon controller's +0xDC, a float: set to the kind's interval at a shot, counting down; the
  game fires only at 0): found with dev_dumpkind (the ammo kind's words: +0x20 is the interval, SPAS 1.315 s,
  Remington 1.67, Walther 1.999, pistol 0.3; the kind is shared by every gun of the type, enemies' too, so it's left
  alone) and dev_shotclock (the controller's clocks every 0.1 s). The SPAS in semi-auto clears it whenever the fire
  trigger is up (vr_body.cpp VrFireHeld, the pad's analog 7): dev_rapid (pulls every 0.3 s, over the controller's
  trigger, which lay pressed on the desk) fired every 0.3 s, where before it was every 1.33 s. A pump or bolt
  worked by hand clears it too (the Remington fired 0.5 s after a pump).
- The rock after a shot: a worked gun's root (SPAS, Remington, Walther) is held where it rests (vr_gun.cpp
  RootRest: taken 1.5 s after the gun is out and not cycling, or 3 s: the walther's handle never sits on its root),
  and the arms kept on that root while the game's root moves. Logged "root held at rest" for all three.
- Walther: the handle's reach 3.5 -> 6 cm (the play log had the hand 5-6 cm off it when the user reached for it).
- Not found yet: the off hand turning on the Uzi and Walther (the log shows nothing for it; test screenshots were
  washed out by the boundary showing on the desk).
- The off hand on the uzi and walther (user: turned when free, and neither could be held): dev_lefthand logs the
  game's left hand relative to the gun's root, once a gun. M16 rows 0.035 0.532 -0.846 | -0.974 0.206 0.089 |
  0.222 0.821 0.526, palm 0.003 0.034 0.167 (under the handguard); AK and SPAS within a few degrees of it. Uzi: palm
  0.231 -0.470 -0.336 (hidden half a metre off), Walther: turned, palm 7 cm out at the stock's side. The free hand's
  angle and the fore-grip's point both come from that hand (VrGunPose's rest, g_rest from the palm). So on the Uzi
  and Walther (SMG SM5 SNR SN5) the left hand and its fingers are put at the M16's angle to the root, the palm at
  the gun's kGrips fore-grip (vr_gun.cpp VrPoseArms). After: Uzi left palm 0.205 -0.471 -0.458 (8 cm ahead of the
  handle), Walther 20 cm ahead. Test shots with dev hands show the hand under each gun's front with dev_lefton;
  the views were washed by the boundary again, so the user's hands are the check.

### 2026-11-23: the magnum, reloaded by hand
- User: the cylinder released on the mag-drop button (A), swung out by angling the gun down or rolling it
  counter-clockwise; a speed loader from the chest between the thumb and fingers; the cylinder spun by hand.
- Its .db: Pistol_Magazine_loader 9 (the speed loader, z -0.019..-0.008 behind the cylinder), Bullet1..6 12..27 (the
  rounds, in the chambers to z 0.028), Pistol_Root 111, Pistol_Hammer 114, Pistol_Magazine_Pin 117 (the crane arm
  before the cylinder, down to y 0.015), Pistol_Magazine 120 (the cylinder, its axis x 0.001 y 0.045). Sounds:
  MgnUnLd0 (out), MgnLd0 (the rounds in), MgnLd3 (shut), MgnLd1/2, MgnCock0.
- vr_reload.cpp (GunParts .revolver, kMagnum; off the game's reload): A lets the latch go; out it swings when the
  gun's muzzle is 45 degrees under level or it's rolled 45 counter-clockwise (from the gun hand's aim pose); its
  rounds wait (none fire). Out, the off hand's grip at the chest takes a speed loader; it seats with its rounds'
  tips within 2 cm of the chambers' line (the magazines' seating, the well from the swung cylinder): what was in
  it goes back to the reserve, six in. A swipe within 8 cm spins it (the swipe's speed about its axis over 2 cm,
  slowing, settling on a chamber); the off hand's grip on it, or a clockwise flick of the gun hand (6 rad/s),
  shuts it and the rounds can fire. vr_gun.cpp: the cylinder and crane turn 80 degrees out about the crane's pin
  (x -0.002 y 0.018), the cylinder about its axis with the spin, its rounds in it while it has any; the loader
  hidden but in the hand (the hand pass takes its six rounds too) or going in; the fingers round the loader.
- dev_revolver: from 6 s into the magnum, every 10 s: latch, out, a loader in the hand, seated, spun, shut.
  Run on the headset with dev hands (2026-11-23): two cycles of latch, out ("6 in it"), loader in ("6 rounds,
  reserve 30"), spin, shut ("clip 6") with the game's own sounds; the screenshots were washed by the boundary
  again and taken side on, so the swing's side and the loader in the hand need the user's eyes.
- Fixes from the magnum's test (user: it looked to go both ways): the speed loader's and rounds' bones are parked
  out of view by the game but in its reload (the rounds were drawn high over the player), so the rounds and the
  loader's seat are drawn on the cylinder's bone (in the mesh they sit in its chambers). The swing went right: the
  mesh's +x is the player's left (C -x: logged, "mesh +x is C -1.00 0 0"), so it turns the other way about a pin at
  x +0.002 y 0.018. Measured (vr gun: "cylinder swung", once): angled down 60 degrees, -0.027 -0.010 0.017 (C:
  left and down); rolled 60 counter-clockwise, -0.000 -0.033 -0.003 (the gun's left, which points down rolled).
  dev_fakegun ("pitch roll" degrees) turns the test hands' gun, and the revolver's swing waits for those angles.

## 2026-11-23: the in-game test checklist (TOTEST.md on the left wrist)

- `TOTEST.md` (repo root) is the single list of what waits for the user's hands; `tools/embed.py` builds it into the
  library (`<build>/game/vr_totest_md.h`, CMake), `src/game/vr_totest.cpp` parses its `- [ ]` lines: the text, then a
  last parenthesis `(auto: a, b; confirm)`. An item with no events is confirm-only.
- Shown one at a time on a card over the left wrist (VR SETTINGS > TEST CHECKLIST, on by default): white while
  waiting, green and DONE once all its events came while it was current (and PASS if it asks for it), then after
  1.5 s the next. Its events show under it, each `[x]` green once seen.
- PASS / SKIP: the gun hand's aim ray held on one for 1 s (a fill shows it; a buzz on choosing; the ray must leave
  before the next). PASS also overrides a missed event. SKIP sends it to the back for this run only.
- Passes are appended to `totest_done.txt` in the app folder (`pass<TAB>line`), and left out next run (delete the file
  to start over). Log lines: `vr totest: ...`.
- Drawing: the settings panel's path. When the panel is shut and an item is waiting, imgui is drawn into the screen
  swapchain (cleared transparent) with only the card window in its top left 768x432 (`xr::kCardW/H`), and
  `xr::EndFrame(..., card)` adds a 0.17 m quad of that corner: 9 cm above the grip, 7 cm back toward the wrist (the
  left aim pose's frame), turned to face the head (yaw, then tilt). `xr::CardPointer` is the right aim ray on it
  (`RayOnQuad`, shared with the panel's pointer).
- Events (`TestEvent(name)`, any thread; `x:CODE` names take the variant codes as their first, e.g. SN5 → SNR):
  vr_reload.cpp: shell_taken, shell_in, shell_in_open, pump_open, pumped, pump_left_open, pump_live_out,
  fore_grip:CODE, fore_grip_shotgun, fire_after_pump / fire_after_rack:CODE (a shot within 3 s of the hand's pump
  or rack), spas_semi, spas_rapid (three shots each within 0.8 s in the SPAS's semi-auto), cyl_latch, cyl_out_down /
  cyl_out_roll, cyl_spin (a swipe over 6 rad/s), loader_taken, loader_in, cyl_shut_push / cyl_shut_flick,
  mag_in:CODE, rack:CODE; vr_body.cpp: mode_press; vr_gun.cpp: stock:CODE (its bake done).
- Not yet seen in the headset (built only, 2026-11-23).
- FAIL (user, same day): a third button, red, between PASS and SKIP. A failed item turns red ("FAILED: kept for
  review"), is written `fail<TAB>line` to totest_done.txt and stays off the card; the card's header counts the
  failed. To bring one back after a fix, its TOTEST.md line gets `retest N` in its parenthesis (a new line, a new
  key; the parser ignores parts that aren't `auto:` or `confirm`). Skips aren't written: they come back next run.

## 2026-11-23: launchers by hand (RPG, grenade launcher), the fire-mode blur hunt

- **Bones** (each `.db`, as before): RPG root 108, RPG_Rocket 111 (only the part out of the tube is modelled: z
  0.132..0.607 on the bore at y 0.056; its back flange r 0.039 at the muzzle z 0.134, a narrow bar r 0.021 about z
  0.18..0.28, the warhead r 0.043 to 0.36, the nose to 0.607), RPG_Site 114. The grenade launcher (GRL) is built on
  the shotgun skeleton: Shotgun_Root 105, Shotgun_Clip 108, Shotgun_Pumpgrip 111 (the tube, z 0.074..0.550),
  Shotgun_Shell 114 (the grenade, z 0.109..0.199, tip forward), Site 117, Small_Site 120. The M16+M203 (BNS):
  BottomLead 87, Flap_Bone 90, G_Slide 93 (the M203's barrel, z 0.200..0.572), GrenadeShell 96, MidLead 99, TopLead 102.
- **Ours** (vr_reload.cpp kRpg, kGrl; GunParts .launcher, .take, .root): one round at a time, shells' rules otherwise
  (a start with more in the gun puts the rest in the reserve). Taken with the off hand's grip, not the pinch: the
  rocket over the left shoulder (a 14 cm ball, the weapon switch's mirrored), grenades low by the waist (a column
  45-85 cm under the head, 18 cm round). The RPG's rocket goes in backward (mesh -z), held by its bar (hold 0); the
  GRL's tube opens forward only after a shot (kTubeStroke 10 cm at the pump's 0.5 m/s; dir -1 through the pump code,
  travel -0.10 so the bone and the off hand go forward), stays open let go, the grenade goes into its back tip
  first, back again shuts it. The round is drawn on the root bone while loaded (moving with an open tube), gone when
  empty (the game hides it, so the held one is posed from the root too). The game's reload for both is off
  (kGameReload is empty now).
- **Hints** over the off hand (vr_totest.cpp DrawTip; SetTip in vr_reload.cpp): "Grip over your left shoulder for a
  rocket", "Push the tube forward to open it", "Grip low by your waist for a grenade". The strip under the checklist
  card in the screen swapchain (y 448, 112 high), its own 15 cm quad 4 cm ahead of the grip and 4 cm up, facing the
  head (xr::EndFrame's tip).
- **Fixed**: MagFrame's front for a part whose up is the barrel's way (shotgun shells, rockets, grenades) was a zero
  vector, so the held shell drew flat: now the mesh's top.
- **dev_shells** works the tube: open at phases 0-2, the grenade taken at 3, seated 4-5, shut at 6.
- **The fire-mode blur**: not the reload blur (FUN_0017B130's, already off in VR: ReloadBlur jumps past it). The
  post controller's mode (`*0x2D1990 + 0x830D4`) is set by several others: 0x1C6850 (9, a zoom's), 0x1F6C67/0x1F6C88
  (3 and 7, damage), 0x1FDBB2, 0x149227, 0x20DFB2, 0x2030BB/0x2031D9. "SetFireRateMode" (0x2910BC) is a HUD event
  (0x13495C, the fire mode byte at `[[player+0x2CC]+0xF4]+0x20`). **dev_modelog** logs every first-person animation
  through 0x17B239 by name, and the post mode and weapon state as they change with the time since the mode press:
  one run with dev_modeflip on a gun with modes (AK, M16) names both.
- Not yet: the M203 (BNS) grenades by hand: how the game fires and reloads them (its alt ammo at weapon +0xF8) needs
  a run.
- **The fire-mode change, found** (dev_modelog run, 2026-11-23): on every gun with modes the press goes through
  FUN_001BB3C0 (esi the controller): if the kind has modes (`[ctrl+0xEC]+0xC4`) it calls FUN_001BAE70 (ecx the ammo
  object: its mode byte +0x20 becomes (mode + 1) % 3, mode 2 sets +0x14 = 1, and the HUD's fire-rate word), then
  sets state 30 (0x1BB3DB). State 30 (the jump table's case at 0x1EF1DD) asks for animation 8, `FP_<gun>_S_105`, and
  holds the gun in state 31 for about 2 s, back to 0 with `FP_<gun>_S_001`. The post blur's mode didn't change with
  it (the blur seen is the animation's, the gun pulled up to the face). So the mode changes at the press, the state
  is only the animation: hook **FireModeAnim** at 0x1BB3DB (on_false 0x1BB3E5, the ret) skips it for the player's gun
  in the headset and plays the gun's FireSelect itself (the animation's `gunaudio` trigger played it). Tested with
  dev_modeflip: AK, M16 and M16+M203 change mode (+0x20 0→1→2), no _105, no state 30/31, FireSelect heard in the log.
  The M16+M203's mode press only cycles the rifle's modes: its grenades are another input.
- **Sounds by name** (PlayNamedSound): the gun's `.db` dictionary entries hold the name at +0x60 (not the first letters
  after +0x44: AK1's FireSelect entry has a 'd' in a field before it), some with the gun's prefix ("Rpg-Ld0",
  "Grdlch-Cock", "Shtg01-Cock0"): matched after the dash. The launchers (no kGunAudio entry) play Cock (open), C0
  (shut), Ld0 (load) from it.
- **Launcher runs** (dev hands, dev_shells + dev_autofire + dev_lefton): RPG "shell in, clip 1" after each shot, five
  times to an empty reserve, the rocket drawn on its front; GRL: fired → "the tube to open" → open (Grdlch-Cock) →
  grenade in (waiting 1, Grdlch-Ld0) → shut (Grdlch-C0) → clip 1 → fired, to an empty reserve. The checklist card and
  hint are hidden under dev_fakehands (the desk's controllers put them in the face). The pale jagged shape in the
  dev-hand shots is the level's (it stays with the card hidden).

## 2026-11-23: the M203 (M16+M203, BNS) by hand

- User: the M203 fires on the off hand's trigger, and should only with that hand gripping the gun. Ours: on BNS the
  pad's left trigger is held back from the game (xr::TakeLeftTrigger) unless VrLeftOnGun.
- Its ammo is the weapon's second object (+0xF8), its reserve by its kind's slot as the first's. The game's own M203
  reload is held off as the rifle's is: the state machine wrapper (hooks.cpp) hides both reserve words
  (VrHideReserve2).
- The gun switches parts (vr_reload.cpp, pseudo code "B203", kM203Tube): from when the M203 is empty with grenades
  in the reserve (and the off hand's free) until it's loaded and its barrel shut; the rifle's magazine the rest of
  the time. B203 is a launcher like the GRL: barrel G_Slide 93 forward 10 cm to open (an empty launcher with a tube
  counts as fired now: the M203's shot was the rifle's code's), the grenade from the waist into the barrel's back
  tip first, back to shut. Its sounds from the BNS files (Ld0 the load; no open/shut samples: our clicks).
- The grenade is ours (GrenadeShell 96 has no mesh): vr_gun.cpp MakeM203Grenade, a 40 mm round z 0.200..0.300 on the
  bore (y 0.0055), merged into the BNS's extra mesh with the stock (each its own bone), textured with one texel of
  the stock's bake; in the hand pass the extra mesh draws with the stock's texture (vulkan.cpp). In the rifle's turn
  bone 96 sits on the root while loaded, else gone.
- dev_altfire: the off hand's trigger pulled 0.3 s every 4 s in play. dev_modelog also logs the second ammo's clip,
  size and reserve as they change.
- **Run with dev hands (2026-11-23)**: the M203's shots count down its ammo's **+0x14** (an int), not the clip word
  (+0x18 stays 1: a shot needs it non-zero). Its alt fire (state 2, animation `FP_bns_S_126`, request 12) is in the
  state machine at 0x1EFDBE: +0x14 > 0 fires (0x1EFEED dec), else state 3 refills it at once to the kind's +0x98
  (3) and the reserve (slot 5) is never touched: the stock game's M203 is endless. The hand-grenade count (character
  +0x286) was 0 throughout: the off hand's trigger on BNS is the M203's alone. Ours: one at a time (the game's 3 at the
  start: 2 to the reserve), +0x14 is B203's clip (Ammo.clip), each load one from the reserve; the trigger is held back
  from the game while it's empty (a pull would be the endless refill) and unless the off hand grips the gun with its
  grip held (user: also in toggle grip, where the hand stays on let go; dev_lefton counts as held). Seen: fired →
  "B203 empty, the tube to open" → open → grenade in (reserve 7→6) → shut "clip 1" → fired, five times to the end;
  the barrel forward in the shots. dev_altfire takes a hold in ms (the file), skips while the trigger's held back;
  dev_nohide2 turns the M203's reserve hiding off (it made no difference: the game never reads it there).
- **The M203's grenade is an M433 HEDP** (user's photo, 2026-11-23; vr_gun.cpp MakeM203Grenade, PaintM433): 40 mm
  across, 121.5 mm long, measured off the photo's sides at 0.164 mm a pixel (the band edges sag toward the front:
  the camera looks down, so the printing is placed against the nearest edge at the front). Rim 0..7.4 (dark green,
  chamfered), case to 60 (olive), a dark joint to 61, the silver body to 93, the gold ogive (a half ellipse 19.4 round,
  28 up) and the fuze's pin. Printed in 5 x 7 letters: FUZE, PIBD, M550 / LOT 2213425 (gold), PROJ 40MM / M433 HEDP
  (silver), CTG40MM HEDP / AMMLOT GA-WS-14-1 (the case, a shade darker), centred on the mesh's +x. Painted into a
  512 x 512 strip under the M16 stock's atlas (the BNS's bake only: its stock's v scaled to make room). The M203's
  barrel opens 13 cm (the round goes in whole; tubes now open their own parts' travel).
- **The M16+M203's own texture is 256 x 256** (not the M16's 512 x 256), so its stock had never baked (BakeStock
  refused it; it drew with the gun's texture). Now a StockSrc of its own: the receiver's flat 180..208 x 198..208, the
  pistol grip 20..30 x 150..175 (read off a dump: dev_dumptex writes tex_<code>.bgra when a bake is refused), 300 px/m;
  baked 1024 x 1536 with the M433's strip, the stock seen textured on the headset.
- **Open**: the M433 isn't seen drawn yet. dev_grenadeout puts it 11 cm over the gun (logged there, between the
  muzzle and the stock in C) but no screenshot shows it; the stock in the same extra mesh draws. dev_grenaderoot
  builds it on the root bone (75) instead of 96, to tell bone 96's constants from its drawing: that run was stopped
  (user: will test the grenade later).
- dev_grenadeout and dev_grenaderoot removed (user: no placing it to be seen; it's taken from the waist and inspected
  in the hand when the user tests). The grenade is only ever in the barrel (loaded), going in, or in the off hand.

## 2026-11-23: Phase 6, the grenade's spawn (from the code)

- The throw is an animation event (FUN_001E8830, the character in edi): 0x1E8925 takes one from the count (char
  +0x286), then for the player (`[char]+0xC4 == 2`) FUN_001E32A0 (ebx the weapon controller, char +0x29C), for the
  AI FUN_001E3000; then weapon state 14 (0x1E897C).
- FUN_001E32A0: a random spread (the LCG at 0x2D6848..0x2D684C, FUN_00011C10) turned by the character's camera rows
  (`[ctrl+0xF0]+0xD0`, FUN_00012670), scaled into the throw's velocity (esp+0x10, a vector); the hand's matrix (4 x 4)
  from `[[[char+0x328]+0x50]+0x4C]+0x40` (or 0x5655C0) into esp+0x30..0x6F; then **FUN_001DD000(matrix*, velocity*,
  3, 0)** at **0x1E3464** (edi = `[0x2D1998]`): the grenade made. A hook there sees [esp] the matrix (its row 3 the
  place), [esp+4] the velocity, to replace with the real hand's (world units, as the dropped magazines' conversion).
- **Piece 2 (built, not run)**: no hook needed. FUN_001DD000 takes only edi (the pool, `[0x2D1998]`: 32 slots, a
  slot's kind at +0x3600, in use at +0x3700) and its four arguments (stdcall, `ret 0x10`): mtx (row 3 the place),
  velocity, 3, 0. hooks.cpp ThrowGrenade, run in the weapon state machine's wrapper for the player each frame: a
  throw asked for (vr_grenade.cpp VrRequestThrow(hand)) takes one from the count (char +0x286) and calls the maker
  on a frame of ours below the stack (identity turn, the hand's grip point; its velocity × kThrowGain 1.2), the
  registers put back after. The hand in the world: vr_gun.cpp VrHandWorld (HandInCamera, then CamToWorld: the world
  is metres, as the dropped magazines found). Nothing calls VrRequestThrow yet (piece 3: the release).
- **Piece 3 (built, not run)**, vr_grenade.cpp VrGrenadeGrip (vr_body.cpp's pad poll, before the right grip's other
  uses): the right hand holds the gun, a grenade, or nothing. The right grip takes a grenade (if the count has one)
  at the right hip (12-32 cm right of the head, ±15 cm fore and aft, 55-85 cm down standing, 40-70 cm crouched:
  vr_body's real crouch) or, standing only, a band across the front of the waist (±20 cm, 5 cm back to 25 cm ahead,
  48-75 cm down), all in the head's yaw frame (user: under and in line with the headset; no grab by a crouch). Held
  while the grip is; let go, VrRequestThrow(1). Then empty till the right grip over the right shoulder (the weapon
  switch's ball) brings the gun back (no switch). While away: the first-person list isn't drawn (hooks.cpp
  sub_00176F60: the arms with it, till the grenade hand of piece 4), the trigger's zeroed, the reload tick stands
  aside. The off hand's trigger (the game's own throw) is kept from the game in the headset except on the M16+M203.
- **Piece 4 (built, not run)**: while the gun's away, VrPoseGun collapses every gun bone to a point (the
  first-person list is drawn again, so the arms show) and, a grenade held, puts bone 3 ("Extra": no gun mesh uses it)
  at the right palm (HandInCamera; the fuze up the controller's top, the spoon on mesh +x to the palm, its middle 3 cm
  ahead of the grip point). VrStock returns our M67 (vr_gun.cpp MakeM67: a ball 64 mm across, the fuze's body r 10 mm
  to 50 mm up, the spoon a 14 mm strip down its side, the ring pin 26 mm across) on the gun's biggest draw, and
  vulkan.cpp binds its own texture (PaintM67, 512 x 256: the olive body with GRENADE,HAND,FRAG,DELAY and COMB B
  IP-51-514D in yellow facing the player, no INERT (user); the fuze, spoon and ring's colours in patches). The 5 x 7
  letters are shared now (Font5x7, with N and Y).
- **Piece 5 (built, not seen)**: a dev run (dev_throw: a throw every 6 s, the count topped to 3, from half a metre
  ahead of the eyes when the hand isn't tracked; dev_drawdiff: the world draws' kinds new in the 2 s after a throw)
  made grenades (the first level gives none) and found the game's grenade: **stride 24, 5280 vertex bytes (220
  vertices), 479 indices** (the rest new then were stride-32 quad batches: its smoke and sparks). Its 24-byte vertex
  taken as the guns' 36 less their bone words (position, packed normal, uv: not yet checked by eye). vulkan.cpp
  draws our M67 for that draw instead (vr_gun.cpp VrM67World: MakeM67's vertices cut to 24 bytes; a strip's indices
  as the stock's), with the M67's texture (made once, shared with the hand's).
- **The throw's sound** (user: as it leaves the hand, only then): the only grenade sound on the disc is
  /sound/pcm/GrdPin.dav, a RIFF WAVE (16-bit mono PCM, 48 kHz, 0.49 s); /chars/guns/GrdPin.wdo/.wdd are a tiny
  bank of the same name and /sound/banks/Anim.awd names no throw. vr_grenade.cpp reads it once (weapons.cpp
  DiscFile) and plays it as the grenade's made (mixer.cpp CuePcm, PCM resampled to the output).

## 2026-11-24: fixes from the user's checklist and notes

- Grenade throw (vr_grenade.cpp): the hand's world velocity is sampled each poll while one's held; the throw takes the
  fastest of the last 100 ms (at the release the arm has slowed: the throws all went short), x 1.5. The gun is back in
  the hand as soon as it leaves (no second grenade could be thrown with it).
- Chest zone (vr_reload.cpp): radius 0.13, its middle under the head (kChestAhead 0), deeper toward the chest.
- Fore-grips: the Walther's 6 cm nearer the trigger, the grenade launcher's 8 cm farther out.
- SPAS: its shell bone is parked by the game outside its reload (the port read 10-13 cm low): the port is placed from
  the root (108, `.root`).
- Launcher rounds and the hand grenade: fingers wrapped round ({0.65, 0.6, 0.6, 0.6, 0.55}), the pinch only for shells.
- Grenade launcher: its round is our M433 (MakeM203Grenade on bone 3, back at z 0.109 y 0.018, own texture id 2);
  the game's own round (bone 114) is collapsed; the tube opens 13 cm.
- Magnum: a fast counter-clockwise flick swings the cylinder out too (a big roll wraps past -180 and was never
  seen as rolled); the flick that shuts it waits 0.6 s after it opened (the log showed "out" then "shut (flicked)"
  within 0.05-0.1 s: the hand coming back from the roll). The game's animations turn the cylinder (120) and crane
  (117) bones (user: its off hand spinning the cylinder still showed): both are now posed from the gun's root (111)
  plus our swing and spin, never their own bones. (Assumes the cylinder's rest is the root's, as the launchers'
  parts are: needs the user's eyes.)
- Magnum, every game animation off (user: one "took over" at times, maybe when brought up: the off hand spinning
  the cylinder): it joins WorkedGun (root 111, part 120), so once settled (1.5 s out, or 3 s) its root is held at
  rest in every draw (no rock, no draw or check animation moving the gun); its arms are snapshotted relative to the
  gun hand (rig hand bone) once settled and drawn from that snapshot always (log "vr arms: MGN arms held as
  settled"); the controllers then move the hands as before. Its first 1.5-3 s out (the draw) still show the game's.
- M249 remodelled (user, replacing the mirror below: the whole gun again from their photos, an M249 Para, the
  bipod off, the box green, the para stock out): tools/m249para.py (imported by tools/stocks.py, built into
  vr_stocks.h as kM249Para*: 3664 triangles, atlas 2048x1024 at 800 px/m), each triangle with a material and a bone
  (90 the gun, 99 the box and its belt, 114 the charging handle). Fitted to the game's mesh, dumped with
  dev_dumpgun (dumps/gun_HVY_8345.bin: one strip, 4546 triangles; bones 90 gun, 93 top cover, 96 a small part on
  the left, 99 box, 102-111 belt rounds, 114 feed/handle) and dev_dumptex (its texture 512x256): bore y 0.093,
  muzzle z 0.675, receiver back z -0.145, grip z -0.10..0.01 down to y -0.097. The photos' side view is 1.03 mm a
  px against that receiver (its muzzle lands at 0.68 too). The charging handle is on the right as on the real gun
  (kM249 .rack x -0.043 y 0.073 z 0.118, rack_out -x); the box x -0.018..0.060 y -0.082..0.048 z 0.100..0.196
  (kM249 .mid/.top/.bottom).
- Drawn as the gun's extra mesh (StockOf, MakeParts: a bone per triangle); its texture baked from the game's
  (BakeStock with kParaLook: per material a patch of the game's texture or a paint; the receiver's flat
  248,120..296,152, the grip 240,175..280,210, the handguard's grooves 60,130..230,186; the green, brass and dark
  painted). The game's alpha on its guns is their shine (dull metal 15-30, its brass round 200): paint at 255 drew
  white, so each look has the game's alpha. dev_m249own: every material painted (no texel of the game's), to
  compare. Once the bake's taken (g_baked) VrMirror gives the game's draw one empty triangle in every pass; ours
  is drawn in the hand and drop passes too (VrStockShell). Seen on the headset (test hands, both sides, both
  textures): the game's M249 gone, ours in the hands, the bake ~0.9 s.
- (superseded) M249's right side (user: never drawn, the flat game's view never showed it): vr_gun.cpp VrMirror, called by
  vulkan.cpp's gun draw before its upload, swaps the draw's vertices and indices for copies with every triangle
  wholly on the left (mesh +x, past x0 + 3 mm) added mirrored to x0 - (x - x0), both windings, the normal's x
  turned. The gun is one triangle strip of 8345 indices (so the mirrored triangles join it by degenerates); x0 is
  the middle of its front 3 cm (the muzzle): 0.0001 (x -0.0121..0.0122), front z 0.675; 2745 triangles mirrored
  (log "vr gun: HVY mirror of the draw of 8345 indices (a strip)"). Only draws reaching z 0.3 (the barrel) are
  mirrored. Seen on the headset (test hands pointing right): the receiver's right side textured as the left.
- dev_fakehands_side: "r" in the file points the test gun hand right (the gun's right side seen); empty, left.
- The headset's adb port is now 36153.

## 2026-11-24: the guns' right sides (report: what the game has, for modelling the M249's)

How: one headset run with dev_dumpgun (vr_gun.cpp VrMirror and vulkan.cpp: each gun draw's mesh and its stage-0
texture, BGRA, saved once a gun and draw; the guns' textures load at one address in turn, so keyed by the draw too),
dev_give through 17 guns; read offline (scratchpad guns_an*.py: faces by where they sit, |n.x| > 0.6, centroid
x < -4 mm the right half, > 4 mm the left; their uvs in 8-texel cells). The Para remodel was scrapped (user) and the
game's M249 is back; tools/m249para.py is no longer built.

- No gun's texture has a right-side section. Every gun's right side is drawn from the same texels as its left (its
  uvs mirrored): right cells shared with the left 95-100% (AK1 97, ASR 97, BNS 97, GRL 96, HVY 96, M16 95, MP1 99,
  P90 94, PST 94, RPG 100, SHG 100, SM3 98, SMG 100, SNR 95). The few right-only texels: GK1 25%, RM1 20%,
  MGN 14% (small parts: the slide's and receiver's other markings, the ejection side).
- Every gun but two is modelled on both sides (right side area against the left: AK1 94%, ASR 84, BNS 98, GK1 96,
  GRL 98, M16 99, MGN 96, MP1 101, P90 105, PST 98, RM1 95, RPG 85, SHG 100, SM3 92, SMG 93). The M249 has 42% and
  the WA2000 (SNR) 21%: the flat game's camera never saw them.
- The M249's right half has: the top cover, a strip of the receiver under it, the barrel and gas tube, the front
  sight, the pistol grip, a sliver of the box. Missing: the receiver's whole side wall (z -0.145..0.205,
  y 0.03..0.106), the handguard's side (z 0.20..0.43, y 0.033..0.115), the trigger guard's far side, the box's right
  face. Its texture (512 x 256, texels): the cover's top and the rail's slot 120..490 x 0..70; the receiver's
  side (ribs, the four dark slots at 225..300 x 78..98) 0..490 x 72..112; the handguard's grooved side
  55..235 x 113..190; the receiver's back end and a screw 0..120 x 0..70; the sling swivel 0..60 x 180..245; the
  bolt knob 55..90 x 195..235; a round 135..245 x 190..205 and its base 150..180 x 215..235; the grip
  225..295 x 165..250; the box's sides 300..385 x 117..250 and 400..500 x 95..250. Alpha is shine (dull metal
  15-30, the round 200).
- Options for the M249's right side:
  A. The game's own way: our right-side panels (modelled from the user's photos: the receiver wall with its plates
     and rivets, the charging handle's slot, the handguard's side with its grooves and vent holes, the trigger
     guard, the box's face) with uvs onto the left's texels where the same surface is (receiver side, handguard,
     box), so it matches the left exactly, as every other gun does. No new texture; drawn with the gun.
  B. As A, plus a section of our own added to the texture (the bake: the game's 512 x 256 and a strip under it,
     filled from the game's plain receiver texels) for what's only on the right (the charging handle's slot, the
     ejection port), so the left's own details (its slots, the feed's rounds) aren't repeated there.
  C. The mirror (built and shown earlier): the left copied across; quickest, but repeats the left's details.
- The WA2000 is missing the same way and can take the same treatment.
- The M249's para stock (user, on the game's own M249, after the report): tools/m249stock.py replaces the old fixed
  stock (kM249Stock*, 688 triangles): the buffer's housing (r 1.9 cm, y 0.036) under the receiver's back plate
  (z -0.144), two bars (r 7.5 mm) one over the other at y 0.090 and 0.030 back to the butt at z -0.385, the butt an
  upright oval 4.4 x 13.6 cm, 2.6 cm deep, bevelled at its front, its back dished 1 cm (for the shoulder's crease).
  Its parts' looks by material (kParaLook through StockSrc.mat: the bars dark steel, the housing and sockets metal,
  the butt the grip's polymer). Seen on the headset from both sides (bake 1024 x 256, 60 ms).
- The M249's right side, options A and B built (user: both, shown, then they choose): tools/m249stock.py's
  right_side() in the stock's mesh: the receiver's wall (x -0.020, z -0.140..0.200, y 0.030..0.092, 1 cm cells),
  the side plates (z -0.135..-0.062 and 0.122..0.196, y 0.035..0.060), the ejection port's cover (z 0.040..0.112,
  y 0.032..0.046), the charging handle's slot (y 0.068..0.078) between two rails, eight rivets, the handguard's side
  (x -0.024, z 0.205..0.435, y 0.035..0.105). vr_gun.cpp M249RightSide (once, from the game's draw in VrStock):
  each panel triangle takes the left side face under its middle's (z, y), nearest the mirrored wall (1425 left
  faces), and that face's uv map onto its corners, into the game's own texture baked under the stock's rows
  (BakeStock: the atlas 1024 x 768, the stock's v squeezed into its 512 rows). A: all 998 panel triangles so;
  B (dev_right_b): the handguard's (material 7, 322) so, the receiver's (materials 10+look) their own baked cells
  (kParaLook: metal, the slot dark). Seen on the headset from the right, both: A the left's paint, B plainer metal
  with the plates standing out. A is the default till the user picks.
- User: A, but the right's upper receiver band (under the top cover) was the game's own plain strip, set in from
  our wall, against the left's slots and channel there: our panel now covers it too, set in as the left's is
  (x -0.0165, y 0.092..0.112, z -0.140..0.200) with a ledge (y 0.092) out to the wall; 1202 panel triangles on the
  left's texels. Seen on the headset from the right: the four slots and the channel there.
- The WA2000's right side (user: A, as the M249's): its gaps follow the wooden stock's outline (the thumbhole, the
  cheek's triangle), so flat panels won't do: vr_gun.cpp WaRightSide copies every left side face of bone 75 that
  has no right face across from it (none under its (z, y) within 5 mm of its mirrored x) to the right, x and its
  normal's x turned, its own uvs: 873 of 1214 left faces (376 right faces already there). Drawn as the gun's extra
  mesh with the gun's own texture (no stock bake for it). It first drew see-through: the extra mesh's strip (a
  list drawn in a strip pipeline) put each triangle in five indices, so alternate triangles fell on the other
  parity, and a triangle and its reverse next to it ended up facing the same way; now six indices each (every
  triangle on an odd start, its reverse facing the other way). The M249's and M16's stocks only worked by their
  halves' counts. Seen on the headset from the right: the stock, fore-end and receiver solid.

## 2026-11-24: the Walther (WA2000): its rock, its magazine, its off hand

- The rock after a shot, found with dev_rocklog (vr_gun.cpp: for 1.5 s after a shot, each gun draw: the game's root
  against the held rest, the kick, the gun's pose in the camera, the camera's and head's angles): the game rocks the
  WA2000's root 0.74 (rotation terms) off its rest for a second; its view kick is only 0.5 degrees; the camera and
  head never moved; the gun's pose in the camera swung up to 25 degrees. The pose maps the hand through the gun's
  frame, which is the game's muzzle locator each frame (VrGunFrame), and the muzzle rocks with the gun. Holding the
  root (WorkedGun) held the bones but not that frame. Now: a worked gun's frame is held once it's settled (and 1.5 s
  from a shot; log "frame held at rest"), and every bone gets the root's correction (not the root alone: the
  magazine, handle and the rest are bones the game rocks too). Logged after: the pose identical frame to frame
  through the rock. (The shotguns, the Remington and the magnum are worked guns too: theirs held the same way.)
- Our own kick on the Walther: no tip up, its push back at most 2 cm (g_kick_no_turn).
- Its off hand: the fore-grips were moved the wrong way earlier today (kGrips' fore is back from the muzzle): the
  Walther's now 0.26 (was 0.20 before, 0.14 by mistake), 6 cm nearer the trigger; SN5 0.25; the grenade launcher's
  0.04 (was 0.12), 8 cm farther out. Seen (test hands): the off hand on the wooden fore-end, under it.
- Its magazine (user: slide home once its top reaches the well's bottom): the well's mouth measured 2.6 cm under the
  seated top (the body's underside y -0.002 against the top's 0.024); the line the held top is caught on now runs
  to 5 cm under the seat (2.4 cm past the mouth) and 3 cm round it (GunParts.seat_reach), was 3 cm and 2 cm. Held
  in the off hand (dev_eject, dev_maghand) it's upright, its top past the thumb; the measured magazine (368
  vertices) is 8.8 cm deep and 7 cm tall, its insert straight up.

## 2026-11-24: Phase 7 begins: the in-game UI (user: the pause menu fixed, the menu after quitting in front, the hud
brighter and bigger)

- The pause menu fixed in space: the game paused over play (vr_body.cpp VrMenuOverPlay: the weapons' logic,
  hooks.cpp's sub_001EEFD0 wrapper, hasn't run for 300 ms; the menu level and "a page takes input" were tried first
  and failed: the level's title card loads at the menu level and takes input, and both hold through play) turns
  the hud plane from head-locked to the room (log "the game paused over play"): vulkan.cpp HudMatrix places it once,
  1.5 m ahead of the head's level forward as the menu comes up, upright, and each eye sees it from where it is
  (the clip (x, y) to the plane, to the eye: Reᵀ Rp and Reᵀ(c - eye), then the eye's frustum). dev_pause (xr.cpp
  ApplyPad, before its live-controller check): START 40 s after the first poll; the game pauses (page "PauseMenu",
  then "" 2.7 s on, the logic stopped) but no menu draws in that test, head-locked (dev_hudlocked) or fixed: the
  menu itself is for the user's hands. The pages' names are logged as they change (vr body: page "...").
- The menu after quitting in front: the theater screen (xr.cpp EndFrame's quad, menus, films, loading) was fixed at
  the room's origin forward; now each time play hands over to it, it's placed 2.6 m ahead of the head from play's
  last views (log "theater screen placed ahead of the head"). Before any play, as before.
- The hud: its plane's half width 0.87 to 1.02 m at 1.5 m (17% bigger); its draws brighter: every pixel shader's
  last line (a gpu::ShaderHooks Output of our own, VrShaderHooks, set before any shader) lifts the colour's
  saturation by ext.y and gains it by ext.x, DrawConstants.ext 0 (unchanged) but for the hud's draws (1.35, 0.25,
  re-uploaded and rebound once the draw is known to be the hud's). The shader cache keys on the text: new shaders.

## 2026-11-24: the VR settings panel beside the game's menus; gunstock support

- User: the settings panel with the pause menu and the main menu, drawn to their right, no button combo; physical
  gunstock support with its options. Committed first: e202e52 (the pause menu fixed, the theater in front, the hud).
- xr.cpp: a swapchain of the panel's own (g_panel, the screen's size, its images last in the renderer's list from
  g_panel_first; kPanel = 3, AcquireScreen/ReleaseScreen/ImageEye know it). Its quad (PanelBeside): to the right of
  the game's menu, 8 cm off its edge, at its height, turned to the head: beside the theater screen (1.6 m wide) on
  the title's menus, beside the paused hud plane (1.0 m wide; the plane's place as vulkan.cpp's HudMatrix puts it,
  1.5 m ahead on the head's level forward, 1.02 m each side) in a pause. The pointer (MenuControls' quad) is the
  panel's while it shows. The combo (left grip + menu) and B closing it are gone; xr::LastTheater says whether the
  last frame went to the theater screen.
- vr_body.cpp VrPad: in the headset the panel shows (app::SetMenuOpen, menu.cpp) while the game's paused over play
  (its logic stopped, the world still drawn) or a title menu page is up (on the theater screen; the page name not
  "", FMVPlayer, BootSequence, IntroCredits, BlackIntroSequence or memcardmessage); log "the settings panel beside
  the menu / away". The game keeps its input (game_info.cpp Pad blocks it only off the headset); imgui takes the
  pointer and the right trigger alone (ui.cpp: the sticks and A are the game's menu's).
- vulkan.cpp: the panel drawn in a pass of its own on its swapchain (app::SetPanelPass; menu.cpp DrawUi draws the
  panel only then in the headset), in play or on the theater; while it shows, the other passes run no imgui (a pass
  with no window would take its clicks). The checklist's card keeps the screen's swapchain in play.
- Gunstock (VR SETTINGS, GUNSTOCK): PHYSICAL GUNSTOCK (vr_gunstock: the barrel aims from the gun hand to the off hand
  whenever it's 8-90 cm ahead within 35 degrees of the barrel, no grip), GUN ANGLE (vr_gun_angle, -45..+45 degrees in
  5s: the gun's pitch on the controller, any time), OFF-HAND HEIGHT (vr_stock_height, -10..+10 cm: the off
  controller over the barrel's line, taken off along the gun's up before aiming). vr_gun.cpp HandInCamera.
- Tested on the headset: the panel's swapchain made (1920x1080, 3 images); beside the title's pages (PressStart,
  blacktitlemenu2: seen to the right of the theater screen, its VR and GUNSTOCK rows), away for films and the
  memory card message. In a dev pause it came 0.3 s after the game paused; the dev START's pause lets go by itself
  2.6 s on (the page clears and the logic runs again), so the pause menu and the panel beside it are for the
  user's hands. Not tested: the pointer on the panel, the gunstock (no controllers).

## 2026-11-24: the VR settings page in sections; the HD textures' choice

- The panel's VR page (menu.cpp kCheatRows, rows step by id whatever page holds them) in sections: COMFORT (TURNING;
  SMOOTH TURN SPEED, vr_turn_speed 50-200%: under 100 the right stick's push scaled down, over it the game's full
  turn and the body turned on, about 90 degrees a second at full push per 100%), HANDS (OFF-HAND GRIP, RELOAD),
  HEIGHT (VIEW HEIGHT, vr_view_height -20..+20 cm: added in VrViewLift, which the view and the hands both take),
  GUNSTOCK, GRAPHICS (RENDER RESOLUTION, DRAW DISTANCE: the recomp's own; TEXTURES, vr_hd_textures, ORIGINAL or HD
  PACK: user, the choice of the HD pack or the authentic look, stored now and used when Phase 8 loads the pack),
  TESTING (TEST CHECKLIST), then the cheats.
- More on the page (user: the rest of it): COMFORT gets VIGNETTE WHILE MOVING (vr_vignette OFF/LOW/MEDIUM/HIGH:
  vr_body.cpp eases an amount from the left stick's push and, turning smoothly, the right's, times 0.35/0.55/0.75;
  vulkan.cpp's final pass (kFilterHlsl Frame, post.w) darkens an eye's frame from 45% of the way out to its rim) and
  SEATED MODE (vr_seated: the view and hands raised 0.45 m, VrViewLift; no real crouch). HEIGHT gets STAND STRAIGHT
  AND PRESS (the head's height now is standing, real crouch's g.top, instead of the highest it was ever lifted;
  reads DONE after: the head's height is from where the session began, not the floor). GRAPHICS gets REFRESH RATE
  (vr_refresh: the headset's, 72, 80, 90, 120: xr.cpp enables XR_FB_display_refresh_rate when the runtime has it
  and asks for the nearest offered rate when the setting changes). Left-handed play (the gun and both arms
  mirrored, not just the controllers swapped) and foveation (the renderer drawing with a fragment density map)
  are bigger and left in TODO. dev_panelfront: the panel over the menu itself, for screenshots. Seen on the
  headset: the page in its sections.

## 2026-11-24: the title's prompt, the Quest's dialogs

- prompts.cpp Wording: in the headset the game's controller wording, no touch hints ((TAP)/(DRAG)/(<)), and the
  title's PRESS START is PRESS A (user; was the touch port's PRESS ANYWHERE).
- Dialogs on the Quest (user: hooks for the Quest's permissions?): the headset has no dialog hook of its own; its
  system shows runtime permission prompts and the settings pages (as 2D windows in Horizon). The storage and game
  files dialogs come before the game starts its renderer (app::FindGame waits for the files before kernel::Boot, so
  no XR session yet): the app is a 2D window then and its Android dialogs show. Checked on the headset (SDK 34):
  MANAGE_APP_ALL_FILES_ACCESS_PERMISSION opens com.android.settings' AppManageExternalStorageActivity (the access
  page; MANAGE_ALL_FILES_ACCESS_PERMISSION has none; app details go through com.oculus.vrshell's relay). On a
  Quest (Build.MANUFACTURER Oculus or Meta) the dialogs say headset, and point to the app's own folder
  (Android/data/<package>/files/assets, no access needed). The update notice, which can come once the game's in
  VR (where an Android dialog isn't seen), goes to the settings panel's top line instead (nativeUpdateNotice,
  ui.cpp, menu.cpp DrawPanel), as does CHECK FOR UPDATES' answer.

## 2026-11-24: Phase 8 begins: the texture dump

- VR SETTINGS, TESTING, DUMP TEXTURES (vr_dump_textures; dev_texdump turns it on for tests): vulkan.cpp
  UploadTexture keys each 2D texture by TextureHash: gpu::Hash of level 0's bytes as the game holds them (the
  Xbox's swizzled or DXT data, so the same every run and device), seeded with its format, width and height, xored
  with its palette's hash. The first upload of a hash decodes level 0 (DecodeLevel, then DecodeDxt for the DXT
  formats; R32F and depth skipped) and queues it to a writer thread: textures_dump/<16 hex>.png (RGBA, zlib level
  1; zlib now linked) and a line in textures_dump/index.csv (hash, the format's name, width, height, levels), in the
  app's folder. Skipped: cubes, volumes, under 4 px, and any texture whose contents were uploaded more than twice
  (Tex.uploads: a film's frames, a texture drawn into). The queue holds 64; past that a texture's left for its next
  upload. This key is what the converter maps the HD pack to and the loader will look up.
- Run on the headset (dev_texdump, the first level, ~50 s from launch): 177 textures, 4.8 MB (97 DXT1, 41 DXT3,
  12 DXT5, 22 P8, 5 LIN_A8R8G8B8 640x480: the front end's), frames as usual. A sheet of 20 pulled to the scratchpad
  (never git): every format decoded right (walls, wood, signs, the button glyphs, effects, a soldier's).

## 2026-11-24: Phase 8, the load-time dump and a dump of every mission

- The game builds its D3D texture headers itself (no CreateTexture in config/game.toml's symbols to hook), so the
  load-time dump scans guest memory every 8 s (vulkan.cpp ScanTextures, started with the dump's first upload):
  user space and system space page by page where committed, the contiguous range above the kernel's megabyte.
  A header: Common's type 0x40000 with a reference count, Lock 0, Data physical and 128-aligned, a 2D non-cube
  format of a known kind (not P8: its palette is SetPalette's, only known when drawn), sizes to 2048. One seen in
  two scans running with the same bytes (not half loaded) goes through the same TextureHash and writer as the
  draw-time dump; index.csv's 6th column says which found it (d drawn, l loaded). index.csv is read back at start
  (SeedDumped), so relaunches don't dump a hash again.
- dev_mission (file holding 0..7): difficulty.cpp's sub_00124CF0 wrapper (the mission start) writes the level id
  for that mission into [0x2D45F0]+0x2020C (the picked level's byte, read there) from the table at 0x288648
  (mission -> level id: 0,1,5,3,4,6,7,8), with the missions unlocked as UNLOCK ALL MISSIONS does. dev_autostart's
  A presses reach it (title, MissionModeSelect, Difficulty). Found by reading the recompiled sub_00124CF0.
- Run (scratchpad levelrun.sh: each mission launched, 150 s idle, killed): 1144 textures, 36 MB: 658 DXT1, 219
  DXT3, 51 DXT5, 204 P8, 8 LIN_A8R8G8B8, 4 A8B8G8R8; 675 drawn, 292 found by the scan, 177 the first run's. The
  scan sees 600-1000 headers a mission (many shared between missions, or already drawn). Samples decode right.
  Gaps in TODO (Phase 8).

## 2026-11-24: Phase 8, the HD pack's replacement loader

- vulkan.cpp namespace hd + VulkanBackend::HdFor. With TEXTURES on HD PACK (vr_hd_textures; dev_hdtex for tests),
  textures_hd/ in the app's folder is listed once (<16 hex>.ktx2, the dump's TextureHash). UploadTexture keeps
  Tex.hash for 2D non-linear textures (linear ones are sampled by texel, unnormalised: not replaced). BindGuestTexture
  asks HdFor: resident, its view is bound with its format and mip count (the sampler's minLod clamp follows);
  otherwise the file is read on a loader thread (KTX2: header, level index; no supercompression, no cubes, layers or
  depth) and up to 4 wait for the render thread, which uploads up to 8 MB a frame. Budget 1 GB: the least recently
  bound image not bound in the last two frames goes (and can be read again). A format the GPU doesn't sample is
  logged and skipped; ASTC LDR is now enabled at device creation (logged: "vulkan: BC .., ASTC LDR ..").
- The converter must write UNORM (not sRGB) formats: the game's shaders work on gamma-space texels.

## 2026-11-24: scopes, the scope as a lens (the WA2000: SNR, SN5)

- Phase 8 paused (TODO: the pack converter next). The design of 2026-11-20: the zoomed view drawn on the scope's
  glass, never the headset's view zoomed; the game's aim-in zoom and its scope overlay (WpnScope.bin) aren't used
  (no control reaches the game's aim-in in VR).
- render_thread.cpp: with stereo::Scope() (a scoped gun held, its eyepiece within 0.5 m of the head), after the
  right eye's replay the pending batches replay a third time as stereo::kScopeEye (2), from the right eye's state
  before its replay (scope_start_). Its present keeps the picture, nothing reaches the headset, no flush.
- vulkan.cpp: eye 2 has its own targets (scope_targets_, swapped in for the right eye's and back in BeginEye) at the
  game's own size (640x480, render scale 1); it skips the gun list (mark 2) and the 2D overlay. EyeMatrix takes
  game::VrScopeEye for it: the camera at the eyepiece, the gun's axes (A), half-height tan 0.06 (about 4x in a
  glass of ~20 degrees). Present copies its front to scope_img_ (KeepScope). Each eye's filter pass then draws
  that picture inside the eyepiece's circle (lens/lens2 in the filter's constants, t2): VrScopeLens projects the
  eyepiece into the eye, turns the picture level by the gun's roll against the eye, the game's gamma and tone on
  it, a reticle (hairs and outer posts), its rim shaded, dark past ~12 degrees off the scope's axis.
- vr_gun.cpp: HandInCamera keeps the gun hand's local frame (after the angle, the two-hand aim and the kick);
  the eyepiece is grip + up 0.14 + back -0.04 + side -0.025 (metres, the gun's frame), radius 0.022, fitted
  from headset shots with test hands; dev_scope "up back radius [side]" overrides, dev_scope_any draws it off-axis.
- HLSL trap: `line` is a keyword (a geometry shader's primitive type): a variable named so fails to parse.

## 2026-11-24: Phase 9 begins: co-op (black-seamless-coop ported), the barrel reticle

- The mod (MIT, Murilo D'agustin; licence kept in src/game/COOP_LICENSE, credited in README) is host code over the
  same kind of recompiled port: it wraps ~50 game functions with X86_FUNC (no game.toml hooks), so its sources
  drop into src/game. Only two clash with ours and are chained: 0x1DB7B0 (the player's bullet: coop_shots, then
  vr_gun.cpp VrFireShot, then the game) and 0x1E74B0 (TakeDamage: coop_npcs, then cheats.cpp CheatTakeDamage, then
  the game). Its Win32 socket file is rewritten for BSD sockets (coop_net.cpp; command-line args from
  dev_coop_args); its nickname cleaner decodes UTF-8 by hand; the PC port's sprint key isn't here (calls dropped).
  Its two host hooks added: TracerStart skips a partner's bullet, PhysicsTime marks the simulated frame. Not yet:
  its overlay (names over teammates, status: 2D, wrong in VR) and LatchCamera (the PC port's AO hook).
- The protocol: UDP 45410, the host runs the enemies and the mission; joiners follow (even mid-level). Up to 8.
- CO-OP tab (vr_coop.cpp, the panel's second tab): HOST asks api.ipify.org for the internet address (plain HTTP,
  only when hosting starts) and shows ip:port with COPY ADDRESS (SDL's clipboard: the Quest's, pasted into its
  messaging); JOIN takes PASTE, a number pad, or FIND GAMES ON THIS WI-FI (the mod's broadcast search). The name is
  picked on a letter pad (no text keyboard in VR); coop_host remembers the last address.
- **Room codes (later)**: the mod's EOS transport (coop_online.cpp, BLACK_WITH_EOS) needs: a free Epic developer
  account; a product in the Epic Developer Portal with its Product, Sandbox and Deployment IDs and a client
  (ID and secret) whose policy allows P2P and lobbies; the EOS C SDK for Android (arm64 .so and its Java part,
  initialised from the activity) in the Gradle and CMake builds; the IDs in a coop-online.toml kept out of git
  (they end up in the APK; device-ID login is anonymous, no Epic account for players). Then a ROOM CODE row.
- Barrel reticle: each eye's filter pass draws a ring and dot (Overlay, after the scope's lens) where a point 20 m
  down the barrel lands in that eye (VrReticle, from the gun frame HandInCamera keeps). HANDS > RETICLE. The game's
  head-fixed crosshair is the HUD item drawn by 0xD9480 (dev_huditems listed the items: 0xD8D90, 0xD8A10 at 30,22;
  0xD9110, 0xD84B0 at 610,22; 0x1355B0 at 320,22; 0x135370 at 320,458; 0xD9480, 0xD71A0 (the title fade) and
  0xD8B80 at 320,240. Hiding 0xD8B80 left the dot; hiding 0xD9480 took it away), hidden in the headset with RETICLE
  on (hud.cpp kCrosshair). Headset runs 2026-11-24: the CO-OP tab hosting (status, the internet address found,
  COPY, the list) and the reticle drawn, both seen in shots.

## 2026-11-24: Phase 10, the Builder

- builder/ (BlackQuestBuilder.csproj, Program.cs, MainForm.cs, Pipeline.cs): C# WinForms on .NET Framework 4.8,
  built with the .NET 8 SDK (`dotnet build builder -c Release`), the exe copied to the repo root (gitignored). It
  finds the BlackQuest folder by build.bat and works there. The window: 1 GAME DISC (.iso), 2 HD TEXTURES (the
  pack's folder; logged as coming with the converter), 3 HEADSET (adb devices -l: model and USB / Wi-Fi; Wi-Fi
  Connect does adb connect ip[:5555]), BUILD & INSTALL (BUILD with no headset), Install the last build only, a
  progress bar fed by build.bat's [n/5] stages and Gradle's tasks, the log. Choices kept in
  %LOCALAPPDATA%\BlackQuestuilder.txt.
- The work (Pipeline): the tools into toolchain/ when missing: Temurin 17 (Adoptium API zip), the Android command-
  line tools then sdkmanager (platform 34, build-tools 34.0.0, platform-tools, NDK 28.2.13676358, CMake 3.31.6;
  the licences answered yes, as Android Studio asks), Python embeddable 3.11.9 and MinGit 2.47.1 when not on PATH,
  and Visual Studio's C++ build tools (VCTools + its Clang) through vs_BuildTools.exe --passive (its own UAC).
  A new disc (path and size in assets/disc.txt) drops assets/default.xbe so build.bat takes it again. build.bat runs
  with CI=1 (no pause), BLACK_ISO, ANDROID_HOME, JAVA_HOME. Install: adb install -r (signed with this PC's debug
  key, as now: another PC's key needs an uninstall first, which loses the saves), then the .iso pushed to
  Android/data/com.slimybirch.blackquest/files/assets unless the same size is there (the app reads it there with
  no storage permission).
- Hidden switches: --shot <png> (the window drawn to a file), --build <iso> --log <file> (no window, build only).

## 2026-11-24: co-op player model, magazine handover, the silencer by hand (built, the headset away)

- Co-op state (coop.cpp State, packed): `aim[3]`, `vr_aim` added at the end: the view's forward through
  game::VrGunAim (the head's view turned to the gun hand's: the barrel in the world). coop::PartnerAim. DriveBody
  (coop_npcs.cpp): a VR partner's controller angles: [0] its walk's heading when moving (g_body_dir, rate > 0.15),
  else the head's, [1] and [2] the barrel's heading, [3] its pitch. Which index is body / torso / aim is the mod's
  reading ("body, torso and aim"), to check on a real partner. Both players need this build (the packet grew).
- Magazine handover: vr_reload.cpp's let-go branch, before the throw: HandOver() (game thread) loops the connected
  partners (PartnerScope), their eye less 0.4 m as the chest, within 0.55 m of VrHandWorld(0): coop::world::SendAmmo
  (event kAmmo, e.shooter the receiver; the host relays all events). The giver's reserve loses one clip (the held
  magazine's rounds were still in it); the receiver's ApplyAmmo -> weapons::AddMagazines(1): the held gun's
  ammunition type's reserve (inventory + type*2) plus its clip (data +kDataClip), capped.
- Silencer (vr_silencer.cpp, ticked from WeaponsTick): states none / on the gun / holster / in hand / lined up /
  unscrewing. weapons::SuppressorHeld (the held gun's type takes one: SuppSupportedType; weapon+0x108) and
  SetSuppressorHeld; game::VrGunLocal (vr_gun.cpp: the gun's axes and muzzle in local space, from the frame
  HandInCamera keeps and kGrips' back and down). The twist: the off hand's up projected across the barrel, its
  angle against the gun's up; +60 degrees (toward the gun's right) on, -60 off. Owned: a gun seen with its silencer
  on (or given one) keeps it in the holster when off. The hip: 20 cm left, 4 cm back, 80 cm under the head.

## 2026-11-24: HD on the headset, the silencer's model hunt

- Builder reinstall (Wi-Fi debugging came back on port 38003): built, installed, disc found, 173 HD textures put
  in place through /data/local/tmp. HD on vs off at mission 1's start: the roof panel's speckle is gone (mips
  used); it now shows an even dimpled-sheet pattern where the original is plainer: a match to check by eye.
- **Trap: dev marker files written over adb after a reinstall are closed to the app** (shell-owned, 0660 in the
  app's folder): std::filesystem::exists still sees them, but their contents can't be read, so dev_give, dev_mission,
  dev_scope and the like silently did nothing. Test scripts chmod 666 dev_* now (the Builder already opens what it
  pushes). This, not the new-game path, is why dev_mission didn't apply earlier.
- dev_give "CODE+S": that gun with its suppressor on (a held gun of that code counts as given only once suppressed).
- Silencer model: the pistol (PST) dumped plain and suppressed (after a weapon switch, so the suppressed one came
  out fresh): the same 5905-index mesh, and no other draw in the gun list. Setting weapon+0x108 doesn't draw a
  silencer; the game's silencer on the model comes with its own attach (the suppressor pickup's animation,
  inventory busy 0x13), not found how to start yet.

## 2026-11-24: the suppressor pickup hunt (for the silencer by hand), read from the recompiled code

- Pickups are 0x160-byte records, 64 of them (a pickup's slot freed at world (0x2D0D64) +0x5804 + index); the kind
  at +0x140 (0..5, set by the level loader around 0xC1E00-0xC2080 and 0xC5584-0xC58CC; 4 = suppressors, as the
  pickup message's), the type at +0x148, flags at +0x152 (8: taken next, 4: touched), +0x154 set once taken.
- 0x1BED90 (ecx the world, esi the pickup, stack: show the message): the pickup taken: its slot freed, the message
  0x12B510 (ecx the kind, al the type), +0x154 = 1. Called from 0x1C9EB9 (the weapon pickup: the gun's state 0x0B,
  swapped in), 0x1E454D (0x1E4530: a pickup's use, flag 8 -> taken, else 0x1CE1F0 and flag 4) and 0x1EAF18.
- 0x12C2D0: a pickup message by an index into a 0xA8-byte table at *0x2D12E4 +0x0C (calls 0x12B510).
- Not found yet: where kind 4 is applied to the gun (weapon+0x108 = 1 with the attach animation, inventory +0xB4 =
  0x13), and so whether a pickup can be spawned at runtime and its apply called later. Next: 0x1EAF18's caller,
  or a watch on +0xB4 going to 0x13 when a level's own suppressor is picked up (the first mission has none: a
  later one's).

## 2026-11-24: our silencer's model and icon; the game's attach watched in mission 2

- Our silencer (user's photo for a baseline, no markings): drawn in each eye's filter pass (Overlay), ray cast
  against a tube (16 cm, r 1.6 cm) and its thread collar (r x0.72, the back 7.5%): matte black, a key light, two
  grooves at 42% and 58%, a vent hole at 88%. vr_silencer.cpp VrSilencerPose: on the hip (upright, collar up), in the
  off hand (along the controller, the collar 5 cm behind the grip), at the muzzle along the barrel (screwed on: the
  collar 1.2 cm inside). No depth test (drawn over what's behind it; the hand under it in the fist).
- The icon: a white silencer shape (tube, collar, two grooves) on the hud under the grenade count, while the
  silencer is carried off the gun (holster, hand, lined up): HudMatrix maps the hud's 640x480 point (588, 94) and
  (608, 102) into the eye (y 78 overlapped the grenade digits). Headset shots: on the pistol's muzzle; the icon.
- dev_silencer hip|hand (an owned silencer on the gun taken off 8 s after it's seen); dev_give stops after its last
  gun is given once (it gave the pistol again when the test took its silencer off).
- dev_invreq N: the inventory request +0x38 written once 25 s in (7: taken and cleared next tick, nothing else:
  not the attach). dev_invreq 0 only watches. **Mission 2's start (dev_mission 1): busy +0xB4 = 0x13 at +0.5 s
  (the game's attach animation), the suppressor flag on at +7.1 s, busy back to 0 at +9.5 s; the request stays 0.**
  So the attach is a ~9 s animation that sets the flag near its end, started by something that isn't the request.
  No literal 0x13 store to +0xB4 in the code: computed. Next: what sets busy at mission 2's start.

## 2026-11-25: the game's suppressor attach, hunt round 2

- The busy word (inventory +0xB4) is an output: written 0x13 by hand (dev_invbusy 13) it was 0 again the next tick.
  It mirrors the attach animation while it plays; it doesn't start one.
- No store of the 17 candidate functions with a `[reg+0xB4]` store (0x1A0000-0x210000; 0x1DA1A0, co-op's death
  wrapper, left out) turns it to 0x13 within its call (vr_attachprobe.cpp, dev_attachprobe, mission 2's start): it's
  written elsewhere (through another register base, or a copy).
- The weapon's first person animation id (+0xD8, earlier notes: 0x19 attach, 0x1A detach) written 0x19 by hand
  (dev_weapanim 19) on the held pistol: nothing (busy, the flag and the hands unchanged): also an output, or it
  needs the attach's own setup with it.
- So the attach starts elsewhere: mission 2 starts it at +0.5 s by itself. Next: wrap the functions that write the
  weapon's +0xD8 to 0x19 (or call the weapon's animation player with it), the same way as the probe.

## 2026-11-25: the suppressor attach's start found (round 3)

- The gun's state function (around 0x1EF000, ebp the weapon, edi a pointer to the inventory's busy word +0xB4)
  switches on its animation field: index = weapon+0xD8 - 1 (`cmp ecx, 0x1D`), a byte table at 0x1F0188 picks one of
  14 cases at 0x1F0150 (read from the xbe). **0x17 -> 0x1EF331, the attach: 0x1EEF50(ebp), busy = 0x13, busy+0x10 = 1,
  the field = 0x19. 0x18 -> 0x1EF34E, the detach: the same with 0 and 0x1A.** So the field is a request as well as
  the state: writing 0x19 (the attach running) did nothing, the request is 0x17 (0x18 to take it off).
  Other requests there: 0x13 -> 0x1EF234 (sets 0x15), 0x14 -> 0x1EF2CB (sets 0x16), 0x15 -> 0x1EF249, 0x1E -> 0x1EF1DD.
- The test (dev_weapanim 17 on the pistol in mission 1) didn't run: the headset dropped the app from focus at
  18 s (its sleep), so the game paused before the write at ~42 s. To run again with the headset on.

- **Confirmed on the headset (2026-11-25):** +0xD8 = 0x17 on the held pistol (dev_weapanim 17): busy 0x13 at once,
  the suppressor flag on at +0.5 s, busy back to 0 at +2.9 s (the pistol's attach; mission 2's 9 s had more in it).
  dev_silencer cycle (detach 0x18, then 6 s later attach 0x17, both through weapons::RequestSuppressorAnim): detach
  busy 0x13 -> flag off at +2.3 s -> idle +2.9 s; attach busy 0x13 -> flag on +0.5 s -> idle +2.9 s. Our model back
  on the muzzle after. The silencer by hand now asks for the game's attach at the twist (its animation, the flag,
  the sound) and its detach at the reverse twist; the flag isn't read for 4 s after a request (it lags our state).
  A gun that gains a suppressor while our state is none goes to "on the gun" (it stayed none before).

## 2026-11-25: the silencer in the inventory, the levels' own (user's icon, horizontal)

- vr_silencer.cpp: one silencer in the inventory (g_carried). It comes from the levels' own suppressors (user: only
  where the game places them; a test that laid one at every level's start is gone): any attach the game starts that
  the twist didn't ask for (the held gun's +0xD8 = 0x17 or 0x19 outside our 4 s request window) is called off
  (weapons::CancelSuppressorAttach: the animation back to idle, the flag off) and the silencer goes into the
  inventory; for 12 s after, the flag put on again is taken off again (mission 2's start sets it by itself ~7 s
  after its attach began). The game's pickup taken (0x1BED90, wrapped: esi the pickup, +0x140 its kind) with kind 4
  also puts it in the inventory (its message and sound as ever); mission 2's isn't a pickup (that hook stayed quiet).
- Headset, mission 2's start: attach called off at +0.5 s, the flag back off at +7.17 s, the icon glowing.
- On the gun it's that gun's (carried false); twisted off, taken off another way, or the dev cycle: carried again.
- The icon (the user's, drawn flat and horizontal in the filter: a slate tube, its lower half plum, a light stripe,
  two dark bands, a brass collar): always under the grenades in play, dark (x0.38, 70%) with none carried, bright
  with a soft teal glow round its edge with one.
- game::VrWorldToLocal and VrPlayerWorld (vr_gun.cpp: world -> local, the player in the world) stay for later use.
- VR SETTINGS, TESTING, SPAWN A SILENCER (menu.cpp kVrGiveSilencer -> game::VrSilencerGive; user: on the ground,
  not straight to the inventory): one laid on the floor 1.2 m ahead, across the way; walked over (0.7 m across the
  floor) it goes into the inventory with the game's pickup message (weapons::PickupMessage(4) -> 0x12B510: ecx the
  kind, al and dl 0, the message list *0x2D12E4 +0x0C pushed). The row reads PRESS / ON THE GROUND / IN THE
  INVENTORY. dev_spawn_silencer presses it 8 s into play (headset log: laid ahead in mission 1).

## 2026-11-25: the Uzi one-handed, its free off hand

- kGrips: SMG and SM5 no longer two-handed (user: the game holds the Uzi one-handed), so the fore-grip isn't taken.
- dev_lefthand also logs the game's left hand in the gun's own axes (Q = Rᵀ F B F, R = GunAxes, F the x/z flip):
  PST -0.037 0.996 -0.064 | -0.994 -0.043 -0.087 | -0.088 0.062 0.994; SMG's own (hidden) hand 1.000 -0.016 0.004
  | 0.002 0.363 0.932 | -0.016 -0.932 0.363. The Uzi's borrowed hand is now F R Q_pst F (the pistol's turn on the
  Uzi's axes) instead of the root times the M16's: test-hands shots show the Uzi's free hand at the pistol's angle
  (root·PST-on-root gave the same: both roots sit alike in their guns) but still a fist: the free fingers open by a
  set flex from the game's pose, and the Uzi's hidden left hand is clenched. Next: open the free fingers from the
  mesh's own bind directions (or the pistol's finger pose) on guns whose game left hand isn't a real pose.
- The free fingers' curl direction: CurlFingers can take it from the mesh (the thumb's side of the knuckles' plane)
  instead of the game's pose (geo, used for the borrowed left hands: SMG, SM5, SNR, SN5); logged per gun: PST and
  SMG left both "flipped" either way, so the direction wasn't the Uzi's fault. dev_curl "1 0 0" (grip, trigger,
  thumb: the point gesture) on the Uzi: the gun hand's index straight out, the others closed; the off hand's fingers
  out of the test view (low, pointing away). Pointing is the grip pressed with the index off the trigger.
- The Walther (SNR, SN5): dev_lefthand in the gun's axes: AK1 0.035 -0.400 -0.916 | 0.974 0.217 -0.058 | 0.222
  -0.890 0.397; SNR's own 0.416 -0.129 -0.900 | 0.536 0.833 0.128 | 0.733 -0.536 0.416. Its borrowed hand is now the
  AK's turn on the Walther's axes while the off hand holds the fore-end (a rifle's grip; the M16's had it cupped from
  under), the pistol's when free, as the Uzi's. Built and installed; the test shots came out as the Meta Store over
  passthrough (the Store in front of the game both runs): not seen yet.


## 2026-11-25: the frame report; the Walther seen
- `xr: frames: N ended, N with no layers, N not to render, session state S` every 5 s (native/xr.cpp FrameReport):
  the walther runs that showed only passthrough were the shell (the Store, QGO) in front, not the game stalling: 0
  empty frames, focused throughout once they were closed.
- 72 fps for the first 15 s, then ~47-50 once the walther is given (test hands, ruins start): a drop to chase.
- the walther's free hand at the pistol's angle, and grip with the trigger off points the index (test hands). The
  fore-end grip is unseen: fake hands never reach it.

## 2026-11-25: the frame rate drop, measured
- runs: every weapon 10 s each (dev_give list), dev_autofire, dev_altfire, dev_throw, new `dev_god` (god mode for
  tests without black.toml: cheats.cpp), test hands, the ruins start; once without and once with dev_hdtex (173
  HD textures loaded). Logged: the frame report (now with xrWaitFrame's hold, the worst gap, gaps over 21 ms) and the
  runtime's VrApi lines (`adb logcat -s VrApi`).
- menus: 72 fps, 12 ms a frame waiting in xrWaitFrame, GPU 20-35%. In play (from ~17 s, before any gun is given):
  ~58-60 fps, 0 ms waiting, VrApi App (GPU) 12-14 ms of the 13.9 ms budget, GPU% 0.85-0.95 at 640 MHz, CPU% ~0.85,
  CPU4/GPU4 levels. GPU bound, the level itself: eyes 1680x1760, Fov=0 (no foveation).
- HD textures change nothing measurable (both runs alike). By weapon: most 57-60 fps; the SMG and SNR windows the
  lowest (48-56), the GRL, RPG, grenades and the M203 no spikes beyond 37 ms. black.toml had vr_hd_textures false.
- foveated rendering tried (VK_EXT_fragment_density_map: the Quest 3's Adreno has it, non-subsampled targets ok,
  texel 16x16 to 256x256): the scene's target is 1972x1479 (4:3), not the eye's 1680x1760, its post passes
  986x740, 493x370, 247x185, 197x99. Density map on the scene target, high: 45 fps, App 17 ms, worse than without
  (55-59). With the extension on but no map applied: ~55, also worse. Reverted (the patch kept outside the repo).
  Why: the next line.
- renderings counted (vulkan.cpp BeginRender, every 5 s): ~40 begun a frame, ~14 on the 1972x1479 targets (both
  eyes, ~7 each). Each loads and stores the whole colour and depth: ~47 MB, ~40 GB/s at 60 fps, the tiled GPU's
  bandwidth. The likely cause of the drop; next: why the scene's rendering breaks (transitions for sampling,
  clears, copies) and keeping it whole, or depth not stored when nothing reads it.
- why the scene's renderings end (vulkan.cpp, `big ended` every 5 s and one frame's `seq:` 40 s in), per eye:
  a colour-only rendering on the scene target, then its copy (to TRANSFER_SRC: Feedback or CopyRects), colour-only
  again, then colour+depth for the scene; the 197x99 pass; back to the scene; the scene sampled (SHADER_READ: the
  post effects); the 493x370 and 247x185 passes with their own depths; the scene once more; then the eye's end.
  Fixed: a clear of colour or depth alone began its own rendering (a depth-only one on the 1972x1479 depth each
  eye): now cleared in one rendering with the other attachment of the same size (Clear/ClearTarget). Big renderings
  4322 -> 3453 in 5 s, the picture unchanged, the frame rate not measurably better (~59). So the loads and stores
  aren't the whole cost: the scene target's 4:3 at 1972x1479 against the eye's 1680x1760 (0.95) looks like
  shading pixels outside the eye's view; next to check, with render_percent (67) for what sets that size.
- the 4:3 target checked: nothing is drawn outside the eye. The scene target is the guest's 640x480 scaled to
  render_percent of the display's height (main.cpp RenderScale: 2208 x 0.67 = 1479, x4/3 = 1972), and EyeMatrix
  maps the eye's whole frustum (its four tangents) onto the target's full extent. Each eye's view is drawn into
  4:3 and stretched to the eye's 1680x1760: ~1.17x the eye's pixels across, ~0.84x down (vertical detail lost),
  about the same total (2.92M vs 2.96M). The cost is the shading itself. Leads: request the higher CPU/GPU levels
  (XR_EXT_performance_settings: VrApi shows CPU4/GPU4, GPU at 640 MHz; xr.cpp asks for none), or a target of the
  eye's shape at fewer pixels (sharper vertically for the same cost).
- XR_EXT_performance_settings tried: BOOST asked for CPU and GPU, both accepted (XR_SUCCESS). VrApi still showed
  GPU level 4 at 640 MHz (the CPU briefly 8): the GPU is already at its top clock in play. Frames 295-305 per 5 s
  against 290-300 before, within noise. Reverted: no gain, and boost costs heat and battery. What's left is the
  work itself: render_percent (67, the user's setting) and the post effects' passes.

## 2026-11-25: the reticle at what the barrel hits
- The game's line test 0x1DAFF0 (the one that keeps the gun out of walls): eax &from, ecx &to; stack: the world
  (*0x2D45D4), flags (1 as 0xB7489 passes it: the level's geometry), an entity passed through, 0, &result; al set
  on a hit, the point at result+0 (0xB74D2 reads its y at +4). Checked with dev_raydown: straight down from the gun
  it hits the floor 1.6 m under it (-4.60 -0.33 52.83 from -4.6 1.3 52.8).
- vr_gun.cpp VrReticleTick (game thread, WeaponsTick): the barrel's line (the gun frame, 6 cm up, 60 m out) mapped
  to the world (new VrLocalToWorld, VrWorldToLocal backwards), the line test, the hit's distance kept; VrReticle
  puts the ring there instead of 20 m, so both eyes converge on the surface. Headset (test hands): pointing up
  through the ruins' roof it misses (60 m); turned left (dev_fakehands_side) it hits a wall at 4.0 m. Characters
  aren't in flags 1: on an enemy the ring sits on what's behind (the other caller, 0xE05A4, passes 3).
- The look changed to the game's crosshair dot (user): 0xD9480 is wrapped (hud.cpp): its rect's +0x10 holds the
  colour as floats r g b (0 at +0x1C); it draws twice a frame, 0.39 and 0.5 grey over nothing (the glow and the
  dot), the brighter kept and scaled to full brightness (grey to white, black stays black). With RETICLE on the
  game's own draw is skipped there (HudItem no longer skips the item) and the filter draws a dot with a soft glow
  in that colour at the barrel's hit point. Headset (test hands): white dot with its glow on the wall at the
  barrel. Not seen yet: the colours over targets; the game picks them from its own aim, which may be the head's
  view rather than the barrel's (the user's check).

## 2026-11-25: the gun out of walls; haptics by gun
- Walls (user: the gun pushed through them): vr_gun.cpp VrWallTick each tick (WeaponsTick) casts the game's line test
  (0x1DAFF0, flags 1) from 30 cm behind the grip to 3 cm past the muzzle (kGrips' back); a hit short of the end
  pulls the gun back along its barrel by what's left (g_wall_pull, eased in fast and out slowly), applied to the gun
  hand's grip in HandInCamera, so drawing, the muzzle, shots, the reticle and the scope all follow. A faint tick on
  touching. HANDS > GUN AT WALLS (vr_wall_pull: PULLED BACK / THROUGH). Run with the test hands: no crash, nothing
  near enough to touch; the user's check.
- Firing (user: each gun its own, bigger more): ShotFeel by weapon code (strength, length): uzi/mac-10 0.30-0.32
  for 22-25 ms, mp5/p90 ~0.35, pistols 0.4, rifles 0.5-0.62, M249 0.66, magnum 0.85, WA2000 0.9, shotguns 0.95
  for 100-110 ms; a little more as the game's kick builds; the off hand on the gun 75%. Launchers through the
  player's projectile wraps (coop_world.cpp: a grenade made on side 3, the M203's and the GRL's: 0.85 for 120 ms;
  a rocket made on side 3, not a co-op replay: 1.0 for 200 ms, both hands). Seen in the all-weapons run: "grenade
  made: side 3" and "rocket made: side 3" from the player.
- Touch (user: reload steps and pickups felt): faint ticks (0.12, 15 ms) as the off hand reaches the slide or the
  magazine, 0.22 on the fore-end, 0.2 leaving a pump open, 0.35 on the magazine release; the existing reload
  buzzes kept. Pickups: 0x1BED90 (vr_silencer.cpp's wrap) touches both hands (0.3, 18 ms). Hits left out (user).

## 2026-11-25: first launch setup
- The user chose the steps (standing or seated, the height, turning) and the form (cards on the panel beside the
  title). menu.cpp DrawSetup draws them in the settings panel's place while vr_setup_done is false (new option,
  saved in black.toml by the game's own Save): 1 STANDING / SEATED (vr_seated; seated skips the height), 2 SET
  HEIGHT (VrCalibrateHeight) then NEXT, 3 SMOOTH / SNAP 30 / SNAP 45 (vr_snap_turn) with TURN SPEED - / + for
  smooth (vr_turn_speed, 50-200 by 25), FINISH. BACK and SKIP SETUP on each card; VR SETTINGS > FIRST LAUNCH SETUP
  (RUN AGAIN) clears the flag. Every choice saves as it's made. Headset shot: SETUP 1/3 beside PRESS A with the two
  buttons; the buttons need the user's hands. Handedness left out until left-handed play exists.

## 2026-11-25: the rifles' lock back checked
- Emptied on the headset (test hands, side on, dev_firehold; the M16 with dev_rapid, its trigger fires bursts):
  AK, M16, M249, G36, MP5, P90, Uzi, MAC-10 each log "empty: its slide (or handle) locked back". Shots against the
  same pose loaded: the AK's carrier and handle back with the ejection port open; the M16's charging handle back
  out of the receiver's rear; the M249's run moved between shots (its log alone). The game's guns are mirrored:
  the handle's bone is on the mesh's +x, the side facing the player (the AK's 84: x 0.005..0.031). Every parts
  table has a slide bone but the magnum's and the RPG's (none to lock). Nothing found broken; the user's case
  (which gun, what was done before) wanted.
- dev_hidebone with the gun's mesh dump (bones.py over dumps/gun_<code>.bin: 36-byte vertices, weights at +12,
  int16 bone registers at +16) finds which register holds a part.

## 2026-11-25: lock back as the real guns (user)
- User: only the guns that hold open in real life lock back; the M16's action opens but its charging handle stays
  home. GunParts gains hold_open (M16 and its M203 form, G36, WA2000, pistol, Glock) and lock_bone (the part the
  lock holds back if not the slide). The others, emptied, set g_spent (the bolt forward on an empty chamber): a
  seated magazine's rounds wait for a rack as before; the uzi, mac-10 and m249 fire from an open bolt that rides
  forward when the trigger's held through the last round.
- The M16's mesh (dump gun_M16, bones.py): 75 the gun, 78 magazine, 81 its rounds, 84 the T charging handle
  (y 0.092..0.098, z -0.100..0.003), 87 (+x, y 0.011..0.056, z 0.004..0.027: the bolt catch?), 90 (-x, y
  0.074..0.093, z 0.028..0.111, 8.3 cm: taken as the bolt in the ejection port, the lock moves it back 7 cm), 99
  (+x, z 0.031..0.052), 102 (top, z 0.050..0.095). Bone 90 not yet confirmed (the headset was off the network for
  the dev_hidebone run); the handle now moves with the off hand's pull alone (g_handle).

## 2026-11-25: release prep (Phase 11): prebuilt recompiler, the disc check, the version
- User: push and release so a friend can build and install; the recompiler prebuilt, the disc check fixed, a signed
  release, a licence of my choosing.
- Recompiler prebuilt: tools/CMakeLists.txt links the C runtime statically (CMAKE_MSVC_RUNTIME_LIBRARY
  MultiThreaded): the exes import only KERNEL32 (they needed MSVCP140/VCRUNTIME140 before). Built into
  out/build/prebuilt-tools (clang-cl 20 from toolchain/llvm, VS 2026's libs) from the pinned SDK 99078b1; its
  output over config/game.toml is byte for byte the old build's (generated/game's hashes equal). The release
  zip carries them in tools/bin; build.bat and the Builder skip Visual Studio when tools/bin has both, build.bat
  then cloning the SDK (for its xdk folder) into sdk/ at the pinned commit unless sdk/, ref/ or ../ has it.
- Disc check: the xbe's sha1 is taken with the certificate's allowed media (+0x9C) and region (+0xA0) set back to
  the US release's 0x202 and 1, on the PC (tools/xbe_sha1.py, CMake's kImageSha1) and in game_files.cpp
  (CertSha1). The user's patched dump now hashes to the stock US c5bfed25…, so any US dump, patched or not,
  matches any build. Seen on the headset: the disc found, no "another release". The Europe check (its stock sha1,
  then europe.patch) is unchanged: a patched PAL dump still isn't recognised.
- Version: VERSION (0.1.0) at the root; app/build.gradle takes versionName from it and versionCode 1.2.3 -> 10203
  unless -P sets them; the headset reports 0.1.0 / 100 (was 1.0 / 1: an upgrade, kept data).
- Signing: no APK can be published (it holds the game's code), so each player's build is signed by their own PC's
  Android debug key; same PC, updates install over and keep the data. BLACK_KEYSTORE still signs with a real key.
- Licence: MIT kept (black-android's, the base, is MIT; XboxXBE-Recomp, black-seamless-coop, toml++, zydis are MIT
  too); the zip's tools/bin carries the recompiler's, zydis' and toml++'s licence texts.
- tools/package.py packs out/release/BlackQuest-<VERSION>.zip: what git tracks (and new unignored files), the
  Builder exe, tools/bin; refuses game-data extensions and files over 2 MB (2.8 MB, 139 files).
- origin/main holds only GitHub's "Initial commit" (a 2-line README), not an ancestor of local main.

## 2026-11-25: the update path (user: option 2, the Builder updates; release only once it exists)
- Builder (builder/Updater.cs): at start it asks GitHub for the latest release; newer than VERSION, a line and
  UPDATE & INSTALL show (a git clone is told to pull instead). The update downloads the release's zip, removes
  what the old MANIFEST.txt had and the new one doesn't (a stale source would still be globbed into the build),
  writes only the files whose bytes changed, stamped now (the zip's times can be older than the player's last
  build, which ninja would then skip), never touching toolchain, out, generated, assets, sdk, ref, .git. Its own
  exe, if changed, is renamed to BlackQuestBuilder.old.exe (deleted at the next start) and the new one started
  with --after-update, which rebuilds and installs at once. Then the usual build and install; "HD textures: redo"
  replaces the headset's HD textures without asking. --apply <zip|url> <tag> applies alone (tests).
- Release notes (tools/package.py -> out/release/notes.md): the commit subjects since the last tag under "## What's
  Changed", "Rebuild: full" when config/game.toml, tools/CMakeLists.txt or CMakeLists.txt changed (the game's code
  recompiled, 30-90 minutes), else "Rebuild: quick"; "HD textures: redo" when tools/hd_map.txt or HdPack.cs did.
  The zip carries MANIFEST.txt.
- Headset (UpdateChecker): the launch check only on Wi-Fi (or ethernet); the panel's notice says to start the
  Builder and press UPDATE & INSTALL, a quick or full rebuild, HD textures redone.
- Tested on S:\bqtest (the 0.1.0 zip unzipped): a 0.1.1 zip applied (140 files, a planted stale source removed),
  then a 0.1.2 (2 files written, the Builder's exe swapped); build.bat after it: 8 s (no game or host code
  changed). The headset build launched, its check quiet (no release yet: 404). The GUI's update button itself
  wasn't clicked (no release on GitHub yet to offer one).
- xbe_recomp leaves unchanged generated files alone (their times kept), so the recompile step costs seconds and
  the native build only redoes partitions whose code changed.

## 2026-11-25: v0.1.0 released (user go)
- The repo made public (user: option 1; the anonymous update checks need it). Tag v0.1.0, release with
  BlackQuest-0.1.0.zip (2.9 MB) and notes.md (Rebuild: full). Checked without signing in: the API answers v0.1.0
  with the zip and the marker, the zip downloads (200, 2,928,558 bytes). gh 2.105.0 portable in toolchain/gh.

## 2026-11-26: the user's test round (log 2026-11-25 22:18, build 5d29559) and its fixes
- Checklist: the shotgun steps all pass; both shells "look right in the hand" fail; RPG hint, rocket taking and
  loading pass. Log clean (the quit's FEAudio line only).
- Silencer (vr_silencer.cpp rewritten, user): as the game does it. A level's pickup is fitted by the game with its
  animation (no inventory, no icon, no hip). Off hand grip within 7 cm of our silencer's tube: the game's detach
  (+0xD8 = 0x18); within 7 cm of the muzzle on a gun that has had one on: its attach (0x17). Our model still drawn on
  the muzzle while the flag is on; SPAWN A SILENCER's walk-over now asks for the attach.
- SPAS tipped 45 degrees up after AK -> SPAS: "SHG frame held at rest" was logged the moment it came back to hand
  (401.169): g_root_rest from its first time out still matched, so the frame was held mid raise and kept. Now
  held only 2 s or more after the gun came to hand.
- Shotguns' loading points 10 cm higher (user: "at least 4 inches"): SPAS mid y -0.054 -> 0.046, Remington -0.018 ->
  0.082. The shell's hold in the hand still to be described by the user.
- Launcher hint: shown until the first round ever goes into a launcher (vr_launcher_tips_done, saved).
- Handles: kKnobLen 3 -> 6 cm, kKnobReach 3.5 -> 5 cm, kSlideReach 4 -> 5 cm, the WA2000's 6 -> 7 cm.
- AK rounds (bone 87, y 0.045..0.057) sit over its magazine's top (81: up to 0.031) in the mesh: sunk 2 cm down
  the magazine's axis wherever we place the magazine (SetMag).
- Rockets: 0x1E35F0's &matrix and &velocity (player's side, not a co-op replay) copied, moved with the gun to the
  hand (VrGunMap axes) and turned onto the barrel (VrGunAim), speed kept (VrLauncherAim); the co-op partner gets
  the moved one.
- Free off hand on every gun: the pistol's left hand in the gun's axes (kPstInGun, as the Uzi's and Walther's
  were), the game's own hold only while gripping the gun.
- Paused menu head-locked again (the room fix off; dev_hudroom brings it back). Settings panel 3x: 3.0 m wide
  beside the paused hud, 4.8 m beside the title's screen.
- Hud (hud.cpp): each player-hud item's points about its anchor (the game's x, y share, 0x2AD968 + id*8): the
  anchor pulled toward the middle (0.8) and the item grown 1.25 about it. Headset shot at 0.72: health and ammo
  bigger, nearer, nearly touching; 0.8 kept.
- Round 2 (user): hud in 35-50% of the way: kVrPullY 0.55, kVrPullX 0.78 (0.7 put health under the ammo box in a
  headset shot; the top corners' items meet across first). Shotgun shells held 9 cm out along their axis (was 5:
  "too deep in the hand", the user's photo: pinched at the brass, most of it out).
- Pickup hint: in vr the X glyph (kPickupGlyphs, 0x2AB72C) says RIGHT GRIP and a pickup text's HOLD reads PRESS
  (prompts.cpp; its string logged once as "prompts: the pickup hint").
- The cocking on pickup: logged +0xD8 as guns were given: each new gun 0x9 for 1.3-1.9 s (busy 6), then 0; 0x9 is
  set by the draw request 0x8 (0x1EF11A stores it). A gun's first time in hand, 0x9 is written back to 0 at once
  (weapons.cpp WeaponsTick); later draws of the same gun are the game's. Headset: AK, M16, MP5 given, each idle at
  once, all fired after (dev_firehold).
- Draws: every 0x9 (user: a switch back cocks the gun too) written back to 0 in vr, not just a gun's first.
- HD matching with the user's dump (2026-11-25, 338 textures): only 3 not already in texdump_all (the 8 missions'
  1144); merged. --match: 175 of 898 (was 173). HdPack.Match now also writes <map>.near: the best pair left out,
  with why (not-mutual 427, unclear 106, far 85). The unclear and far ones up to 0.85 (168) reviewed on three
  --sheet sheets by eye: 116 the same picture (walls, signs, doors, machines, the arms' camo, a gun, the skyline,
  the sanatorium sign), kept in tools/hd_map.txt (291 pairs). The not-mutual 427 (a pack image better matched to
  another texture) not reviewed yet.
- The 427 not-mutual near misses on 8 sheets by score: the first three reviewed (168 pairs, 0.36-0.73): 5 the same
  picture (two soldier atlases, a car's, a brass part's, a machine's), the rest a few generic pack images (a grey
  panel, a grey door, a fire sprite) each nearest to dozens of unrelated textures. The third sheet had none; the
  five past it score worse and were left. tools/hd_map.txt: 296 pairs, on the headset.
- The smarter matcher (user: 600 by hand is too many): the raw rule's false pairs were hubs (a plain grey panel, a
  grey door, a fire sprite nearest to dozens). HdPack.Match now keeps every distance and scores pairs by CSLS
  (cross-domain similarity local scaling: 2d - rx - rp, r each side's mean distance to its 10 nearest on the
  other side), writing <map>.all (both rules' best per texture). Graded on the eye-checked set (296 right, 215
  rejected): raw kept 196 right; CSLS (mutual, <= -0.25, runner-up 0.03 clear) 259 right, 15 wrong, 93 new.
  Its new pairs from -0.88 to -0.06 on three sheets: 84%, 79%, 67% right by score; the 123 right ones kept (tools/
  hd_map.txt 419, on the headset). --match's map is now CSLS's (367 kept on this dump; the raw rule's in .raw).
  Still to try: effect sprites and blurred textures are most of its misses (skip strong-alpha sprites; weigh
  detail).
- Upscaling the unmatched (user, a sample first): Real-ESRGAN's Windows build (realesrgan-ncnn-vulkan 20220424,
  v0.2.5.0, MIT, 45 MB) in toolchain/realesrgan. builder/Upscale.cs (--upscale <dumps> <map> <out> <n> <sheets>
  [model]): the dump's textures without a pair, 32 px and up, not flat (464 of them), each padded by an eighth of
  its own wrap (no seam where it tiles), 4x with realesrgan-x4plus, cropped, alpha upscaled apart as grey, capped
  at 1024; review sheets with each whole and its middle quarter magnified. 48 sampled: 12 s on this PC (all 464
  about 2 minutes). Seen: wood, concrete and its cracks, riveted panels, stone, diamond plate come out clean and
  sharper; perforated metal and fine grilles turn into an invented bubbly mesh; smoke and dirt sprites go harsh;
  text stays a blur turned crisp gibberish.
- Upscaled set (user: all of them; skip fine grilles, smoke, dirt, sparks, unreadable text; a second pass of our own
  on grilles and text): Upscale.cs --contact sheets of the 464 candidates sorted by eye: 131 with alpha (sprites,
  decals, UI) and 18 effects left out; 247 plain through realesrgan-x4plus (38 s); 18 grilles/perforated and 21
  text set apart. Second pass compared realesrgan-x4plus-anime against bicubic + unsharp (--upscale ... bicubic):
  the anime model keeps grilles as clean straight lines and large lettering crisp and correct (border sign, "30",
  "ДОК", "кред"); small print still turns to crisp gibberish, and hex perforation and a weave went to speckle and
  waves: those 11 skipped, 28 kept. out/textures_upscaled (275 PNGs, gitignored) is converted after the pack's
  pairs (HdPack.Convert: a pack image wins). Headset: 694 HD textures (419 pack + 275 upscaled), 623 MB.

## 2026-11-26: grenades lobbed (user: the throw's speed didn't change how far they went)
- Logged a thrown grenade every 100 ms (hooks.cpp ThrowGrenade, kept at 250 ms): its velocity at +0xF0 is kept as
  given (a 38 m/s dev throw flew straight till a wall in the start room took it); +0x110 is its time in flight,
  not a budget (0x1DE740 adds dt; 0x1DE630's check against it is the fuse's). The game's gravity is ~20 m/s2 (vy
  falls 2.1 m/s a 0.1 s). The user's throws left at 10-13 m/s (hand 6-9 m/s x 1.5): ~7 m at most.
- vr_grenade.cpp: gain 1.5 to 4 m/s, +0.25 a m/s past it, the throw at most 40 m/s; the peak taken over the last
  150 ms (was 100). Headset: dev_throw 8 -> the hand 8.2 m/s x2.56, 20.8 m/s out. dev_throw's file can hold a
  speed now (m/s, 8 when empty).
- Shotguns (user): the shell held 2 cm out along its axis (9 was too far out of the hand). Loading: a shell goes in
  anywhere its middle comes within 8 cm of the loading point, below and to the sides as well, but not more than
  2 cm up the gun from it (g_rack_up, the pump's up: the gun's) (kShellBall, kShellAbove); was 3 cm from the
  loading line. Built and installed, not run with the controllers.

## 2026-11-26: hud out 25%

src/game/hud.cpp kVrPullX 0.78 -> 0.975, kVrPullY 0.55 -> 0.69 (each corner's distance from the middle x1.25; user: too close in). Headset capture: health and ammo well apart, no overlap.

## 2026-11-26: off hand turned 90° holding a shell

Watched in play (screencaps every 3 s): with a shell the off hand stood up, back of the hand to the eye. vr_gun.cpp WorkedGun (the shotguns): while cycling, bones 9+ are put back from a snapshot taken at rest, which can hold the off hand as it was on the fore-end, over the free hand's kPstInGun. The free off hand's bones (rig[0].hand..finger_hi) are now left out of that restore.

## 2026-11-26: test round 3 (silencer model, M203, pause menu, texts)

- Our modelled silencer drew on the muzzle beside the game's own (AK, M16): VrSilencerPose now returns only the
  ground test one.
- M16+M203 (BNS): the game's M203 reload after a shot is anim 0x2 (busy C, log 438.997); skipped to idle in
  WeaponsTick like the draw's 0x9. The drop that failed: with the M203 empty and grenades left the reload code ran
  the gun as "B203" (the tube's parts, no magazine) until loaded, so A dropped nothing. A now hands it back to the
  rifle (rifle_first) until the rifle's reload is done, then the M203's back.
- Silencer: RequestSuppressorAnim refuses while +0xD8 or the busy word is set (a shot's 0x1): a grip then retries
  for 1 s. Anim logging no longer counts the shots' 0x1/0x0 (the 200 lines ran out before the second detach).
- Pause menu room-fixed again (dev_hudlock for head-locked): xr::kMenuDistance 0.76 m, half width 0.762 (5 ft);
  the settings panel beside it 1.52 m wide. The panel's window clamped to its image.
- HUD items with anchor (0.5, 0.2-0.8) (callbacks 0xD71A0, 0xD8B80, 0x1355B0 texts; 0xD9480 the crosshair) grow
  0.75 (kVrGrowMiddle) instead of 1.25: the objective texts; "hud: item" lines log each callback's anchor once.
- vr_totest off by default; its key renamed vr_totest_on so saved settings start off.

## 2026-11-26: the menus' laser pointer

The game's Flash menus already take a cursor (src/game/mouse.cpp, black-android's mouse support: input::Cursor,
the focus stepped to the button under it, a click confirms). In the headset input::Cursor (native/touch.cpp) now
comes from xr::GameMenuPointer: the right aim ray on the paused menu's plane (vulkan.cpp HudMatrix reports it with
xr::SetMenuPlane) or the theater screen (16:9, the frame in its middle), the right trigger the click; the settings
panel takes the ray when it's nearer (xr.cpp PointerHit). Drawn: in play the silencer's eye-space tube (silB.w 2: a
plain lit beam, 2.2 mm) from the controller to the hit, the reticle's dot (ret, white, 1.2 cm) at it; on the theater
only the dot (the frame is a quad layer, nothing 3d over it). Not seen yet with live controllers.

## 2026-11-26: watched play (42 screencaps, 3 s apart; notes only, nothing changed)

- Pause menu (room-fixed, 5 ft at 2.5 ft): its text is mirrored left to right ("BLACK", "PAUSE MENU" read backwards)
  in every frame: HudMatrix's room-fixed plane is flipped across x. At 2.5 ft it overfills the view and bends
  round the lens's edge.
- The laser shows (a pale blue line from the right controller to the menu or the panel); the white dot isn't
  seen at its end in these frames.
- The VR settings panel is small next to the menu, in front of its right part and tilted (1.52 m wide beside a
  1.52 m menu: PanelBeside's offset puts it at the menu's edge, nearer the head).
- M16+M203: the M203's reload skipped (log 295.1); A dropped the rifle's magazine with the M203 empty
  (308.3, reloaded 320.5): the fix works.
- Shotgun: "pumped on a live round: thrown out" twice (127.3, 159.5): the pump worked with a round chambered.
- The ammo item 0xD9110 was once drawn at the middle (304.8, anchor 0.5 0.5): it got the middle's smaller size.
- No crash; pistol reload took a minute (41.3 out, 102.8 in).

## 2026-11-26: fixes from the watched play (installed, not run)

- Pause menu plane: HudMatrix's Rp listed the plane's axes as rows but was used by columns: the transpose, the
  plane turned the wrong way for any yaw but the room's forward (the mirrored text). Now its columns. Size and
  distance per the user: xr::kMenuDistance 1.52, kMenuHalfWidth 0.381; the settings panel keeps its place from
  kPanelMenuDistance 0.76 / kPanelMenuHalfWidth 0.762.
- Fore-grip lockout after a reload: once the magazine's well was measured (the first reload), near_mag (and the
  chest zone) set g_near_rack whenever the off hand was by the magazine, and LeftHold dropped any grip while
  VrRacking(): on the AK and the shotguns the fore-end is in that zone. Now the fore-grip wins within its reach
  (vr_gun.cpp g_left_fore, VrLeftFore; near_mag needs > 5 cm from it and never on a shotgun; the chest > 8 cm);
  only a magazine in the hand or the slide held block it. The hand "upside down" with a shell/magazine: likely the
  same (the hand never took the gun); not seen since.
- One-handed long guns (fore >= 0.05, not the uzi): the drawn kick x2 (kOneHandKick), the shot within 4 degrees of
  the barrel's line (kOneHandSpread, VrFireShot).
- M16 handle zone: rack y 0.110, 10 cm back, 7 cm round (was 0.095, 6, 5).
- M203 (B203 tube): opens on kPumpStroke (7 cm) at kPumpSpeed after a shot (was the whole 13 cm travel); its zero
  then reset so it's fully open. Spent case: a case-only M433 (to 60 mm) merged into the BNS's extra mesh on bone
  126, out of the barrel's back and falling 0.5 s (VrM203CaseOut).

## 2026-11-26: watched play on v0.2.0 (49 screencaps; notes only, nothing changed)
- Asked for one every 2 s; full 4128x2208 screencaps over wi-fi adb take ~7-8 s each, so 49 in 6 min.
- Played: SHG picked up (no shells loaded, so the fore-grip after shells is still untested), AK1 and PST. AK1 drop,
  insert and rack worked three times (one "racked loaded: a round out"); PST reloads worked.
- The pause menu reads right now (not mirrored), smaller and further out; the laser and dot hit it. The user then
  quit to the title and out ("quit: ConfirmWarning, FEAudio failed" logged at the quit, harmless so far).
- Long guns mostly held one-handed. The free off hand showed palm up and open in two shots (the "upside down" look?).
- Pacing in play: 250-300 of 360 frames per 5 s (~50-60 of 72 Hz), 20-100 gaps over 21 ms; the menus held 72.

## 2026-11-27: off hand turned, the fore-grip after loads, pause menu, middle texts, Y (installed, dev-tested)
- Free off hand: dev_fakehands now logs it in its controller's axes ("vr arms: free left in its controller"; the
  wrist to the thumb's last joint, to the middle knuckle). At kFreeHandRoll -45 the thumb was 72 degrees below the
  controller's right (the user's thumb down). The user's check, the controller turned 90 degrees clockwise showing
  the thumb on top and the fingers out to the right, puts it on the controller's left: kFreeHandRoll -153. Measured
  after: thumb in the view 0.00 0.67 -0.74 (up) at that turn, and seen so in a shot.
- dev_fakeleft_<roll>_<yaw> (the marker's name carries the degrees): the fake left controller rolled clockwise and
  turned right. The app can't read files adb's shell writes in its folder (exists works, open fails: dev_give and
  dev_fakegun's contents were never read this way); names only.
- Fore-grip lockout: LeftHold let go whenever VrRackHeld(), which (vr_reload.cpp) is also the pump's or M203 tube's
  pump_mode, entered from the fore-grip itself whenever the gun waits for a pump (any shot, or a shell loaded into an
  empty gun): taken, then dropped the next frame, for good until a fresh press. Now only VrSlideHeld() (g_racking,
  the slide or handle in the hand). And a grip still held from a magazine in the hand ("carry") takes the fore-grip
  as the hand reaches it, without a fresh press. "vr gun: off hand on/off the gun[: why]" logs each change.
- Pause menu: kMenuHalfWidth x1.3 (0.495). Middle texts (anchor 0.5, 0.2-0.8, not the crosshair 0xD9480 or the
  title fade 0xD71A0): kVrGrowText 0.375 (half of 0.75).
- Y: kept from the pad in play (xr.cpp ApplyPad), passed only while the theater screen shows (menus): in play it
  changed the fire mode by a path FireModeAnim doesn't cover, with the animation. The right stick's up (the d-pad's)
  stays the fire mode.
- Dev runs: the headset on the desk looks up; the pause menu is placed level ahead, out of the shot (seen in the
  log: "the hud plane fixed in the room").
- dev_reload (with dev_fakehands; a magazine gun, e.g. dev_give_AK1): a scripted reload through the real code.
  xr::SetDevHands gives Hands' consumers the script's hands (the left at the targets in C: the chest, the well, the
  rack zone, the fore-grip point LeftHold measures, VrForeAt; the right aimed as the head), and HandPose's fake left
  takes its position. 6 s into the gun and every 16 s: A, chest grip, seat, let go, handle gripped and pulled 8 cm,
  let go, fore-grip gripped: "vr reload: dev_reload ... the fore-grip after the reload TOOK / DID NOT TAKE".
  dev_reload_carry: the grip held from the seat straight onto the fore-grip instead (no rack). dev_nocarry turns
  the carry fix off. dev_give_<CODE> gives a gun by the marker's name.
- AK results (2026-11-27): the full reload then a fresh press at the fore-grip took (twice). The grip held from the
  seat: without the carry fix DID NOT TAKE (twice, the hand within 2 mm of the point), with it TOOK (twice): the
  AK's lockout after a reload was the held grip needing a fresh press.

## 2026-11-27: the SPAS through dev_reload; the held shell's stretched draw
- dev_reload on a shotgun (every 27 s): the right trigger fires (xr::SetDevHands now feeds ApplyPad too: triggers,
  grips, A and X reach the game as the controllers' would), the pump gripped, worked back 12 cm at 0.6 m/s and let
  go open, a shell pinched at the chest and held before the eyes 6 s, put in the port, the open pump gripped and run
  forward, held (the fore-grip check), then the left grip pressed and let go every half second down by the hip.
  Result: pump open, shell in, pumped, the fore-grip TOOK; the grips away from the gun never took it ("off hand on"
  never logged) and the gun was aimed at the off hand only while it held the gun (a once-a-second log, removed).
- The user's "a SPAS in the off hand for a split second": the held shell is the gun's draw drawn again with every
  bone but the shell's collapsed to one point, that point the shell bone's own place, which the game parks off the
  gun (0.24-0.64 m from the hand, measured). Triangles partly on the shell's bone stretched from the hand to there:
  dark gun-coloured spikes across the view while a shell was held. Now collapsed onto the held part's own middle
  (VrHandMag; dev_fakehands logs "the held part's middle ... from the palm": 0.020 m).
- Headset screencaps (adb) land a second or more from when they're asked for and take ~5 s each on the device:
  pictures of short steps can show the step before; the log is the timing.

## 2026-11-27: level 1's start and tips (blur, title card, look, hands, wording; headset runs with dev hands)

- **Driving the player from the PC**: `dev_control` (a marker by name, adb's files are closed to the app) opens the
  co-op test channel (coop_control.cpp) on the headset at 127.0.0.1:45500; from adb: `echo state | nc -u -w2 -q2
  127.0.0.1 45500` (teleport, stand <trigger>, turn, triggers...). The `stick` command doesn't move the player in VR
  (the pad's left stick is the controllers'); teleport is the noclip. Level 1's route: teleport -5.0 -0.33 63.0 (out
  past the shotgun door), `stand 0.1` (trigger 72AE2D2C5038CB6E at -10.1 0.4 69.0): the street's first enemy shoots
  from there after 5-50 s (or never: rerun).
- **The blurs**: the post controller's mode (`*0x2D1990 + 0x830D4`): 1 from 30.2 s to 34.4 s as the title card
  fades and the objective comes up (not through the reload hook: 0x17B380's path), 2 at each pausing tip (0x20DFB2;
  level 1: "red hit ring indicates attack direction" after the first hit, "heartbeat indicates health is low"),
  grey and blurred (screenshots). vr_body.cpp VrNoBlur puts 1 and 2 back to 0 as the game's reset does (0x2035DF:
  mode 0, 0x830A0 = 16 bytes from 0x2AD690, 0x830B0 = 0), from VrLook (play) and hud.cpp HudItem (a hint's pause
  stops the look's tick). Checked: mode 2 gone within one frame at both tips. Damage's 3/7, low health's 8 and a
  zoom's 9 kept.
- **The title card's black box**: the HUD item kTitleFade (0xD71A0, "the title card's full screen rectangle") is a
  black square on the head-locked plane over the world in VR; hidden in VR (HudItem). It draws all through play
  (clear after the card), so it's hidden always. Seen: "4 days earlier" / "veblensk city street 07:36hrs" alone.
- **The start's look** (user: "the controls are flipped right at the start"): two things. The pitch sign began at 1
  and every run's log turned it to -1 on the first frame looked 14° up or down: until then up was down. Now -1 from
  the start, and turned only after half a second of disagreeing (a death's camera flipped it every frame). And as the
  card ends the game sets its look back to the level's start yaw (`dev_headsweep`'s log: the game's own turn 24.4°
  in one frame at 34.47 s), which VrLook took into the body: the view snapped round so the way the head faced
  became the start's. A game turn over 10° in a frame (kLookReset) isn't taken now (logged "the game set its look
  N degrees round, not taken"; a death's camera turns 22-27° a frame, also not taken). The camera follows the look
  during the card (its forward row always the yaw written); dev_headsweep's sweep cancels in the eyes, so shots
  can't show it.
- **The hands at a tip's pause** (user: the arms dropped and let go of the gun): the pause stops the game's logic and
  VrLook, so VrLookAngles failed after 250 ms; LeftHold then let go (`off hand off the gun` 280 ms into each tip,
  dev_lefton) and the arms lost their pose. VrLookAngles keeps the last angles while the logic is stopped (100 ms).
  The tip's pause also counted as the pause menu (settings panel out, the hud fixed in the room): VrMenuOverPlay now
  needs a menu page up or the hud gone; VrLookAngles asks with hints. Checked (dev_lefton, two tips): no let go, no
  panel. dev_pause still shows the panel and the room-fixed menu on PauseMenu; 1.7 s on its page goes "" with the
  hud drawn (the known dev_pause quirk: no menu draws then either) and that now counts as not a menu.
- **The tips' wording**: a hint's string is the pad button's private-use glyph (U+F0xx, e.g. U+F009 before " to fire
  weapon", U+F00B before " to continue") and its action; the game expands the glyph by asking for kButtons' string.
  In VR the touch screen counts as active, so it got the touch names ("PRESS FIRE"). prompts.cpp kVrButtons names the
  headset's controls (README's table, ApplyPad / VrControls: RIGHT TRIGGER, A, RIGHT GRIP, SWING A CONTROLLER, RIGHT
  STICK UP/DOWN, GRIP BEHIND RIGHT SHOULDER, GRIP AT YOUR WAIST, THROW for the game's LT grenade...), kVrHints adds to
  actions the button doesn't say (reload, grenade, aim, crouch, sniper, suppressor). A hint with its glyph taken out
  didn't show at all: the glyph stays. Seen: "PRESS RIGHT TRIGGER  TO FIRE WEAPON" (the font has no colon). dev_strlog
  logs each string as first asked for. README says the right stick's click crouches; the game's crouch is the left
  stick's (vr_body.cpp kThumbL): the crouch tip says CLICK LEFT STICK (to check).
- The M249's option B and dev_right_b removed (user: A).

## 2026-11-27: the renderer's start, the HD gate, the camera's motion (built; not run: no install go-ahead)

- **EnsureBackend** (d3d8.cpp): a failed Init (the headset asleep at launch: no surface; see "Baseline on the Quest
  3") carried on with a dead backend into vkCreateImage's crash. Now a new backend and Init again every 500 ms, 20
  tries, then `kernel::Shutdown(1)` with "renderer init failed 20 times, quitting" logged. Not run.
- **HD pack gate**: vulkan.cpp `hd::On()` (TEXTURES: HD PACK, or dev_hdtex) gates both the texture lookup (3632)
  and the bind's swap (3691); the default is ORIGINAL (options.h vr_hd_textures false). Nothing loads when off, as
  the user saw.
- **The camera's motion** (FUN_001E5FA0, the player's view): the view matrix (player +0xD0) comes from 0x1D2F20,
  built from the look ([player+0x324]): rotations by +0xCC (a roll), +0x1C (pitch), +0xDC, +0x18 (yaw), and +0xA0 its
  position (the eye). Before the look hook (0x1E5FE1) the game takes the shot's view kick (player +0x4C4, dying by
  +0x4C8 a frame) off the pitch and adds it back after (0x1E5FF1): every shot tipped the whole view up in the
  headset. VrLook now writes the pitch less the kick's unwanted share. New VR setting COMFORT > CAMERA SHAKE (OFF
  default / A LITTLE: a quarter / FULL; vr_camera_motion). The gun in the hand keeps the kick (vr_gun.cpp reads
  +0x4C4 itself). Still to find: whatever writes +0xCC / +0xDC (shakes?) and moves the eye against the feet (the
  walk's bob): `dev_camlog` logs the roll, +0xDC, the eye's height and offset over the feet and the kick as they
  change (a run with dev_autofire and level 1's enemy: teleport -5.0 -0.33 63.0, stand 0.1).
- **Headset runs (dev_camlog, the go-ahead given)**: the look's +0xCC is a constant 0.5 and +0xDC 0 all through
  (no shake there); look +0xA0 isn't the eye in world space. The built view (forward row against the yaw written,
  its pitch, the right row's height for a roll, its position row +0x100 against the feet) matched the look exactly
  through level 1's enemy shooting the player and three rockets fired from the eye into the start room's ceiling
  (`ctl rocket`): no shake in the player's view build. A hit's flinch comes through the same view kick (1.72° at a
  hit, dev_autofire's shots 0.1-0.3°), so CAMERA SHAKE covers it. The eye over the feet: 1.455-1.505 m standing,
  a 1-2 cm twitch now and then (the head bone's idle). The walk's bob isn't measured: the control channel's stick
  doesn't move the player in VR (the controllers' sticks win in ApplyPad); whatever shake explosions make, if any,
  would be later than the view build (the renderer's own matrices).


## 2026-11-27: the view kick undone, the off hand's roll, the fore-grip a stretch (headset, dev hands)

- **The view kick was ours**: the game takes player +0x4C4 off the pitch before VrLook (0x1E5FCD) and puts it back
  after (0x1E5FF1); VrLook's write of the head's pitch in between leaves the view without it. The earlier round's
  "kick taken off" (game_pitch less +0x4C4) put a whole kick into the view instead (dev_camlog: built pitch head +
  kick, 18.56 to 21.32 at kick 2.76, the user: "knocks the head back, sickening"); with the sign turned it dropped
  the view by the kick (15.84). With nothing taken off: 18.60-18.63 through dev_autofire's AK bursts. The eye over
  the feet 1.455-1.478 firing or not, no position kick. CAMERA SHAKE removed (nothing left for it: no explosion
  shake in the view's build either, earlier entry).
- **The free off hand's roll** (user's screenshots, controller held normally: the thumb out flat to the left, the
  fingers curled up like an open palm): the roll moves the thumb one for one about the controller's axis (-45 gave
  -72°, -153 gave -180°): kFreeHandRoll +117°. dev_fakehands' log: thumb in the controller -0.12 0.87 -0.49 (its
  top), fingers -0.10 -0.07 -0.99 (forward). Every gun's free off hand is the one pose (VrPoseArms' free_left), so
  all take it; on the gun, the gun's own hold.
- **The fore-grip a stretch** (user's play log: two AK grips at the handguard pulled the magazine out, the hand 5-10
  cm ahead of the charging handle and never "on the gun"; after a shotgun's shell no grip took): LeftHold measures
  the hand from a line along the gun's +z through the fore-grip point, from 0.4 of the grip-to-fore-grip way back
  to 0.12 m ahead (reach 8 cm as before); the magazine's pull-out zone needs the hand 8 cm off that line (was 5 cm
  from the point). Each grip press within 30 cm logs "off hand grip N cm from the fore-grip ..." for the next
  miss. dev_reload: AK1 TOOK 3 of 3 after drop, take, seat, rack; SHG TOOK after shot, pump, shell, pump.

## 2026-11-27: the menus' prompts in the controllers' names (built; not run: no install go-ahead)

- User: no walking bob; the menus without the green A and red B icons, plain buttons, RT/A to confirm.
- prompts.cpp: MenuPrompts hides each menu prompt's "Button" icon in the headset as on the keyboard (the text moved
  into its place); Wording leads the prompts with the controls: FE_CONFIRM "(RT/A) CONFIRM" (the laser's right
  trigger, or A), FE_BACK / backspace "(B) BACK", FE_SELECT as it was (its ▲▼ are its text, not an icon: seen on the title menu); the
  font's coloured A (²) and B (¹) glyphs in other texts ("press ² to save") become the letters; the pickup glyphs
  A and B the plain letters (X was RIGHT GRIP already). The pause menu's prompts (seen in a user's screenshot: ▲▼
  SELECT, green A CONFIRM, red B BACK) are on the menu level (kMenuLevel), which Prompts walks.
- Seen on the headset (title menu, theater screen): "▲▼ SELECT", "(RT/A) CONFIRM", no coloured icon. The pause menu
  sits level ahead of the head, out of a desk shot: not seen.

## 2026-11-27: the elbow's roll-over and the wrist's twist (built; not run: no install go-ahead)

- **Elbow** (vr_gun.cpp VrPoseArms): the elbow's way was a fixed down-and-out (side 0.6, -1, 0.3 in C) less its part
  along the shoulder-to-wrist line; with the hand at the chest that line runs nearly along it, the rest is small
  and swings round: the elbow rolled over. Now the way is toward the elbow of a straight wrist (the drawn elbow
  carried rigidly with the hand bone: the forearm line back from the wrist, L2 long), with 0.15 of the fixed way to
  steady it (the fixed way alone if that's on the line). It follows the hand, so it turns smoothly with it.
  dev_elbowlog logs the left elbow's way and the wrist from the shoulder 4 a second (dev_reload takes the hand to
  the chest: watch it there).
- **Twist**: the forearm bones took 0.3 and 0.8 of the hand's roll about the forearm (the right 0.5), so the skin
  between them wrung like a towel (user). Every forearm bone takes all of it now (twist 1): the forearm turns as one
  piece with the hand; the turn shows at the elbow, where the elbow's way (above) now follows the hand too.
- Run (dev_reload, AK1, dev_elbowlog): ahead of the head the left elbow's way -0.18 -0.97 -0.14 (down, a little out);
  the hand at the chest (wrist 0.17 -0.09 0.04 from the shoulder) -0.37 -0.35 0.86 (out, down and back, as an elbow
  goes with the hand pulled in); racking the handle across the gun 0.09..0.46 -0.96..-0.87 (down, drifting a little
  in as the hand goes right); no swing round between the steps.

## 2026-11-27: magazines held as the user's photo, the hand stays on a seated one, the AK's rounds (installed)

- The magazine in the off hand (vr_reload.cpp HeldMagOf, vr_gun.cpp VrHeldMag, both the same): a magazine gun's
  (not shells, launcher rounds or the speed loader: UprightMag) is upright on the palm, its up the controller's top
  (over the thumb), its front the controller's forward (its flat side against the palm, the fingers across it), as
  the user's photo of an AR's magazine held; its middle `hold` up from the palm as before. Was the fist's axis (a
  rod in the fist, along the controller).
- Seated by hand: g_seat_pin; VrGunPose (the free off hand) keeps the hand where it was against the gun as the
  magazine went in, till the left grip lets go (< 0.4) or the controller is 12 cm from there.
- The AK's rounds out of the gun 2 inches lower (RoundsSink 0.02 -> 0.071 m down the magazine's axis); in the gun the
  rounds' bone (seen in the open action) collapsed while the gun's empty (clip and chamber: g_empty), shown while
  there are rounds.
- dev_reload AK1 ran (seated, racked); desk shots can't show the held magazine (the hand at the chest out of view):
  the look is the user's.

## 2026-11-27: shotgun shells pinched in the fingers (installed, dev hands)

- The shotguns never had finger poses: VrPoseArms' finger search (FindFingers) only ever saw the shotgun's own mesh
  (one bone, Shotgun_Root 108: logged), cached it as the arms' with no hands, so no pinch and no curl. Now a draw
  with no hands isn't cached as the arms' (no_hands), and a gun whose arms draw isn't seen borrows the fingers of a
  gun with the table's arm rows (not the Uzi, M249, magnum: RigOf). (The search also looks past the table's rows when
  none share skin with the hand.)
- A shell in the off hand (user's gif: pinched between the thumb and index finger, brass in the fingertips, pointing
  forward): VrPoseArms measures the thumb's and index finger's last joints' middle each frame in the left controller's
  axes from its grip (g_pinch; VrPinchAt); the drawn shell (VrHeldMag) and the reload's (HeldMagOf) put the shell
  along the controller's forward, its middle kPinchIn (1.7 cm) past that point. Measured: the pinch 0.007 0.063 -0.020
  (6.3 cm over the grip, 2 cm ahead); the shell's middle 7.3 cm from the grip (was 2.0: in the fist). dev_reload SHG:
  the shell in at the port, the fore-grip TOOK after.
- Not done: parts of the game's own reload animation at the take and the push in (the user's "if they could").

## 2026-11-27: saving every player's log in co-op (built, not run)

- CO-OP tab, under the players: SAVE LOGS (ALL PLAYERS). coop::SaveAllLogs copies this copy's log (logx::Path, after
  logx::Flush) to logs/coop_<YYYYMMDD_HHMMSS>_<name>.log and sends a kLogs world event (coop_world.cpp); every
  partner saves its own the same way on receiving it (any stage or level; the host passes it on to the others).
- native/main.cpp: the last run's black.log is renamed black_prev.log before the new run's starts (a crash and a
  relaunch had lost it).

## 2026-11-27: the RPG's hand, the AK's hold (user's recording; installed, not run)

- The RPG's off hand came out mangled (the user's video): its draw has no arms either (log: RPG 0 finger chains), so
  it borrowed the pistol's fingers, whose bones aren't its. The borrowing is the shotguns' only now (SHG SH5 RM1
  RM5); the RPG's fingers are the game's pose as before.
- The AK's hold 7.5 cm back along the barrel (user: too far toward it): ForeBack moves the grab zone's point (LeftHold) back by it;
  the hand drawn on the gun stays the game's hold (user: that was perfect).
- Recordings: the user's Quest video recordings pulled to S:/BlackQuest_videos (outside the repo).
- The grab point, simply (user): where the hand is drawn on the gun (Rest: the game's palm on it), every gun, within
  kReach 10 cm of the controller's grip; the stretch along the barrel and the AK's ForeBack are gone. The reload's
  zones give way within those 10 cm.
- The user's log after that: AK grips that took were 3.5-7 cm from the drawn hold, most misses 10-18 cm. The drawn
  free palm is the controller's grip itself (measured 0 cm, so not the cause). The AK's grab point now 10 cm back
  toward the receiver from the drawn hold (the hand still drawn at the game's hold); each press logs its offset in
  the gun's axes ("side / up / along" cm) to aim by next time. dev_reload AK1: TOOK twice.
- Backwards: the next log's presses landed +9..+29 cm along the barrel (mesh +z, toward the muzzle) from the point 10
  cm behind the hold, side and up within 4 cm. The AK's grab point now 10 cm ahead of the drawn hold (back = -0.10).
- User: the AK's grab point right now. Then: the objective text too low to see, A on a tip dropped the magazine.
  hud.cpp: the bottom middle's items (anchor 0.5, 1.0: 0x135370 and 0x1355B0, the objective lines and the tips)
  pulled toward the middle by kVrPullBottom 0.35 (were kVrPullY 0.69: 0.85 of the height, under the lenses).
  vr_reload.cpp: the reload's tick doesn't run in a tip's pause; A held as play came back read as a fresh press and
  ejected: after a gap of 200 ms a held A isn't an edge.
- Neither worked (user). The log: the magazines came out at 34 s and 47 s with no tip's pause (A on an objective
  message, not a pausing tip), and the low texts aren't anchored at the bottom (only the corners and middles are
  hud components). Now, not by anchor: hud.cpp lifts any hud item (not the crosshair) whose drawn points reach past
  kVrLowest 0.72 of the height, as a whole, till they don't; a text drawn at the middle or below marks
  game::NoteHudText, and the reload's A doesn't eject while one's newly up (HudTextNew: drawn in the last 250 ms,
  up less than 8 s, so a text that never goes can't lock reloading out). Built and installed, not run (the user
  tests; no headset runs asked).
- Round 3 (user: the text in view but every line on one, A still drops, the Uzi's shots and spread). hud.cpp: a
  hud item reaching past 0.62 of the height goes up by a fixed 0.25 of it (one clamp height for each line had put
  them on one line); not seen yet (the autostart run went to another mission). A: the reload's tick runs with the
  gun's draw while the game's logic is paused (dev_tipa + dev_pause: "A in the paused game" every frame); A there is
  the game's now (game::VrLogicStopped, logic stale 100 ms), and held A doesn't count after: no magazine out.
  Uzi: LogMuzzleTip (the mesh's frontmost vertex against the muzzle, in C): its muzzle is 1.6 cm past the barrel's
  end (the MP5's 2.5), so it leaves the barrel; its shots went 0-9.5 degrees off the barrel (the game's spread,
  logged): pulled to a third (kUziSpread) toward the barrel's line.
- The WA2000's right hand turned after the M249 (user's captures): its right palm 0.170 -0.382 -0.340 at its first
  draw, 0.151 -0.173 -0.231 after switching from the M249 and back. g_root_rest (a worked gun's held root) was only
  reset by another worked gun's draw, and the arms' snapshot by another worked gun's code: the M249 isn't one, so the
  WA2000 came back on its old rest and arms. Now any switch (VrPoseGun: the held code changing) resets the rest
  and the snapshot (g_gun_gen).
- Uzi (user: shots a few degrees right at range; the one-handed spread is the long guns' only, never the Uzi's):
  the third-spread pull undone; the game's scatter about the barrel kept, its steady lean taken off (a running mean
  of the shots' offset from the barrel, 0.1 a shot). Installed with the WA2000 fix; not run.
- The checklist's fails (totest_done.txt and the logs) put in TODO; the Uzi's fore-grip item dropped (one-handed).
- The AK's grab zone lengthened, not moved (user): a line from its point 8 cm on toward the muzzle (kAkGrabLonger),
  reach 10 cm round it. Installed, not run.

## 2026-11-27: the crash switching to the WA2000; the WA2000's aim (installed, not run)

- Crash (logcat -b crash): SIGSEGV, null dereference in vulkan.adreno.so's vkCmdDrawIndexed on the render thread,
  just after switching from the SPAS to the WA2000 (the log stops at "SNR's draw skipped"). (The crashing build's
  id f7676e... wasn't the one on disk: no lines.) Cause, from the code: Upload() submits and starts a new command
  buffer when the 32 MB ring is full; Draw binds its pipeline and buffers, and then uploads more for our extra passes
  (the gun's extra mesh: the WA2000's right side is a big one; the M67, the hand's and dropped magazines), so a full
  ring there drew on a command buffer with nothing bound. Draw now submits first when the ring has under
  kDrawHeadroom (2 MB) left, before anything's bound (the same place Upload would have).
- The previous log (black_prev) wasn't a crash: mission failed, quit to the title, quit (Exit 0).
- The WA2000's shots went right of the scope's aim (user): the game's direction leans toward its flat crosshair (as
  the Uzi's did); the scope's camera looks down the barrel. Its shots now go exactly along the barrel as drawn.

## 2026-11-28: shots along the barrel for every gun; objectives swallowed by a dead join (installed, not run)

- Shots (user: SPAS reticle left of its shots, the AK left, the Uzi high-right): VrFireShot takes the barrel as drawn
  (the muzzle frame through VrGunMap) plus the game's scatter only: its direction against the game camera's
  straight ahead (Row 0/1 components) put on the barrel's own axes. Replaces the Uzi's and WA2000's patches.
- Secondary objectives not taken (user, twice): coop_world's ObjectiveAction skips the game's while
  coop::JoiningMission(), which stayed on after a join that never connected; now only while the host is heard.
- Co-op with the PC mod (user: neither hosting nor joining worked): the log showed the headset hosting and joining
  with nothing heard. Same magic and protocol (18), but our State carried the VR aim (13 bytes) inside it and both
  sides take only a state of their exact size: every state dropped. State is the mod's layout again; the aim is a
  packet of its own (kVrAim, after kFull) the mod passes over. The handshake also compares the xbe's sha1 (ours the
  stock US xbe's, the cert patch undone): a PC build from a patched xbe would still be refused. Installed, not run.
- Pistols' cupping hand (user: after the Glock's silencer went on the off hand held nothing, off to the left; the grip took):
  the game parks its left hand away after the attach; VrPoseArms keeps the left hand's bones relative to the gun
  hand while the palms are within 12 cm, and puts them back past 15 cm. Built, not installed.
- The Glock's off hand takes the pistol's cup (kept from the last pistol held; its own put the hand's top on the gun's
  bottom, user). Silencers: owned by gun type, not the gun object (a newly picked up AK wouldn't take its own). Installed.

## 2026-12-01: the user's run of 2026-11-29 (built, not installed)

- Glock's cup: the log showed no pistol held that session, so the pistol's snapshot never existed. It's now kept in
  the app's folder (pistol_cup.bin, written the first time a pistol's taken; "vr arms: the pistol's cup kept/loaded
  for the glock"). With none yet, the Glock's own off hand moves to where the pistol's sits against its gun hand: the
  palms logs (PST right 0.193 -0.241 -0.285 left 0.159 -0.302 -0.325; GK1 right 0.078 -0.253 -0.239 left 0.066 -0.290
  -0.293; the log flips x and z) give +0.022 -0.024 -0.014 in bone space.
- The silencer on the grenade (video, 00:55:13 on): the game's suppressor is a rigid draw on the gun list; the gun
  list is carried to the hand by K, and only skinned parts collapse when the gun's away. vulkan.cpp now skips the gun
  list's own draws while VrGunAway() (the M67's replacement draw and the magazine passes stay).
- Silencer attach: a segment from 4 cm behind the muzzle to 10 cm ahead (was a 7 cm ball at the muzzle).
- WA2000: the scope's camera looks down the hand frame's -z (g_scope_a), the shot down the drawn barrel plus the
  game's scatter (unscoped in VR, so the hip spread). The shot now aims from the muzzle at the scope's line 40 m
  out (VrScopeAimPoint), no scatter.
- Barrels: every gun's "barrel against the muzzle's forward" logs along 1.000, 0 deg: shots leave along the barrel.
- AK +20%: TakeDamage (0x1E74B0) works the damage out inside (0x11D40's result at [esp+0x20], subtracted at
  0x1E788E). CheatTakeDamage takes a fifth of the health the hit took again; if that kills, the hit runs again from
  a sliver (its args are only read: re-entered at the saved esp), so the death is the game's.
- Tactical reload: a fresh magazine from the chest with the old one in is the AK's alone (shells and the revolver as
  before). MP5: hold_open.
- Magnum: the shot's hammer pull turns the gun hand bone; the arms were held relative to it. Now every arm bone is
  held as it was once settled (the root's held at rest, so they stay on the gun).
- MP5 modes: hooks.cpp logs each trigger pull's shots and the mode byte ([[player+0x2CC]+0xF4]+0x20).
- HD: the 2026-11-29 dump (1436 textures) matched 444 (CSLS); 175 not in hd_map. Review sheets in
  S:\BlackQuest_videos6-12-01\hd_review; 31 left out (wrong, or tied in score with a wrong one), 144 added.
  vulkan.cpp logs each gun list texture once with HD on: "hd: gun list texture <hash> (draw of N indices): the
  pack's / none in the pack".

## 2026-12-01 (later): the G36C's stock, the Walther's hand, the SPAS's pump

- G36C stock (user's photos of a G36C): tools/g36stock.py, traced at true scale (0.308 mm a px; its front 6.5 cm, the receiver's 6.7), built into vr_stocks.h as kG36Stock* (346
  triangles): the hinge block and its knuckles on the receiver's back (the old gun dump, gun_ASR_6856: the receiver
  ends at z -0.113, y 0.024..0.091, 4.2 cm wide; the bore y 0.076; the root bone 75), the body's outline traced off
  the right side photo at 0.40 mm a px (the real gun's size: the game's G36C is squatter, its grip short), its
  top on the receiver's top, two windows, the butt plate. Drawn by VrStock on the root as the M16's, baked by
  BakeStock from the gun's 512 x 256 texture (the handguard's flat underside, texels 350..380 x 185..205).
- Walther's gripping hand (user: upside down): kAkInGun turned half round the barrel (kWaInGun); its fore-grip 0.26
  -> 0.16 (SN5 0.25 -> 0.15), 4 inches back toward the player.
- SPAS's pump (user: the gun pulled down every pump): the two-handed aim turns the barrel onto the off hand; while
  a shotgun's pump is off home (VrSlide > 0.02) the line between the hands is held as it was before the stroke, in
  the gun hand's axes.
- Dev: dev_dumpworld (vulkan.cpp: world meshes first seen after a weapon's dropped, with their constants and
  texture) and the control channel's droppickup <CODE> (weapons.cpp DevDropPickup: the game's drop 0x1E0EB0, eax
  the pickup manager *0x2D0D64; type, &position, &velocity, &direction, rounds). A drop at 1.5 m ahead made a
  pickup (83A09490) but no new world mesh was dumped; the G36C's world model wasn't needed after the user's photos.
- Fixes after the user's test: the build hadn't regenerated the stock (CMakeLists' vr_stocks.h DEPENDS lacked
  tools/g36stock.py: the first G36C stock went in, not the traced one); now listed. The Walther's fore-grip went the
  wrong way: kGrips' fore is measured back from the muzzle, so 0.26 -> 0.36 (SN5 0.25 -> 0.35) is 10 cm toward the
  handle. A crash on the Walther's first shot (SIGSEGV in our sub_001EEFD0 wrapper): the fire-mode log's
  [[player+0x2CC]+0xF4]+0x20 read garbage (guest 0xEEE60FD9); its pointers are now checked to be in the heap
  (0x80000000..0x84000000), mode 255 when not. It would have crashed any gun's first shot.
- Round 3 (user's videos 20261201-111415 / -111718, in S:\BlackQuest_videos6-12-01): the Walther's hand lay on
  top of the fore-end, palm down; it and the Glock's now take the M16's own left hand (kM16Left, cups from under,
  palm up) through F R Q F; the Glock's palm 6.5 cm under the handle; the pistol cup block is the pistol's alone
  (its pistol_cup.bin and the Glock's fallback shift gone). Walther fore 0.43 (SN5 0.42). G36C stock 12.5% smaller.
- MP5 modes: the log's mode was read off the player (always 255); the mode is the weapon's ammo record's +0x20
  ([weapon+0xF4]+0x20, FireModeAnim's note), now logged from there. Its pulls fired 1, 8, 4, 9, 11: the game's
  semi or burst limit isn't holding in VR; the next run's "a pull fired N in mode M" lines say which mode is which.
- Round 3, tested on the headset: the Walther's cupping hand is kAkInGun after all (its hand x, the palm's normal,
  0.97 up the gun's y; the M16's and the half-turned AK's 0.97 down: under the gun palm down, as the user saw); a
  side-on shot (dev_fakehands_left, by name; two-hand aim off then) shows it under the fore-end, palm up. The Glock
  takes the same, 6.5 cm under its handle.
- Fire modes: [weapon+0xF4]+0x20 is 0 fully automatic, 1 burst fire, 2 single shot (dev_strlog's hud words at each
  dev_modeflip press). With the trigger held (dev_fakehands holds it down) the game fired the MP5 15 a second in
  every mode: it doesn't keep to the mode in vr. hooks.cpp's sub_001EEFD0 wrapper now does: a pull (VrFireHeld down
  to up) fires 3 in burst, 1 in single, then the shot's wait is held at 0.05 s until the trigger's let go (not the
  shotguns, launchers or M203). Re-run: fire only in mode 0, none in 1 or 2 with the trigger never let go.

## 2026-12-01 evening: Glock closer, Walther's hand turned
- User's run (video 18:25): Glock palm up good but the hand sat away from the gun; Walther's off hand still upside down.
- The hand bone's axes, read from kPstInGun (the pistol's level, thumb-on-top free hand): x toward the little finger,
  -y the palm, z the fingers. Read so, kAkInGun has its palm forward (y 0.89 back), which looks wrong from behind
  whichever way round (the AK turned half round was too). kWaInGun now: palm up (y = -gun y), fingers across to gun -x
  tipped 20 deg forward, little finger back. Glock's "under" 6.5 -> 3.5 cm.
- Correction (user's photo, same evening): that kWaInGun gave the back of the hand on the gun's underside, palm down,
  fingers forward: the hand's -x is the fingers, +y the palm (the reading above was wrong). Turned half round the
  gun's z: {0.34 0 0.94 | 0 1 0 | -0.94 0 0.34}, palm up, fingers forward.

## 2026-12-01 late: Glock back, Walther across, idle inspection off
- User's run (video 22:20, totest_done): Glock under the grip good, wants it 1-2 in back: want - fwd * 0.04 (Frame's
  fore is ahead of the grip). Walther still wrong (a fist under the wood, fingers forward): a left hand's thumb is +z
  (-x fingers, +y palm; the photo had the thumb on the gun's right, its -x): now palm up, fingers to gun -x 15 deg
  forward, thumb forward: {0.966 0 0.259 | 0 1 0 | -0.259 0 0.966}. The run's log had the off hand on the gun only
  0.8-2 s at a time (released, no reason logged); two-hand aim code unchanged.
- MP5 fire modes in that run: burst fired 3 a pull, single 1 (the log's "a pull fired"): working.
- The idle inspection (MP5: magazine pulled and looked at): not a weapon anim (+0xD8 stays 0). Facts from
  black-pc's NOTES (GPL: facts only): FP_<gun>_S_001 is a sequence of the plain idle loop and, last, the inspection's
  leaf; the clip player [ac+0x54] +0x14 time in frames (unwrapped), +0x18 previous, +0x1C length, +0x0C node (+0 low
  byte 2 sequence / 0x16 leaf, next byte children, children's pointers from +0x10, a leaf's length +4).
  hooks.cpp SkipInspection (in our sub_0017B130 wrapper, the player's clips, vr only) moves both times to the next
  loop's start when the phase reaches the leaf; logs each clip's numbers once (int or float read by plausibility:
  unverified) and the first 10 skips.
- The Walther's grip let go after 1-2 s with the grip held (user): LeftHold let go on one frame of grip < 0.4 or one
  missed pose (look angles, hands, gun pose: the else branch). Now 0.15 s under 0.4, or 0.3 s without the poses, and
  each let-go logs "off hand let go: grip N" or "no pose for 0.3 s": the next run's log says which it was.
- M16 (and M45): the grab zone runs along the handguard, 10 cm toward the muzzle and 20 cm back from the drawn
  hold (LeftHold's line, as the AK's kAkGrabLonger; user 2026-12-01). BNS left out: its M203 is worked from there.
- Walther, the fifth look (user 2026-12-01 late): still palm down, and no aim by the off hand. The log had the grip
  held 10 s (84.7-94.7): the aim was off because g_two_aim wants the Frame's fore >= 0.05 (pistols out) and the
  Walther's drawn hold is 0.45 - 0.43 = 2 cm ahead of its handle since it moved back: the Walther is let through.
  GunAxes are (right, up, BACK): z toward the butt (the earlier kWaInGun reasoning had it forward).
- WaltherCradle: the off hand's turn from the hand's mesh, not the bone's axes: Q = D Mᵀ, M = (palm, thumb side,
  cross) through F, D = (up, forward, cross). The palm's side from the user's photo (the turn {-0.34 0 -0.94 | 0 -1 0
  | -0.94 0 0.34} put the palm down: the palm through F has y > 0); the thumb side little -> index knuckle. The log's
  "walther cradle" lines give the mesh vectors, the check (want near -1) and whether the thumb's root agrees.
- M16's zone: an M4's handguard, 18 cm back from the drawn hold and none ahead (the 10 cm ahead reached the
  silencer's zone, user).
- Why the Walther's off hand never changed (user: "the same as before" through four turns): it's a WorkedGun, and
  its snapshot of the arms (taken only with the root at rest, off < 1e-3) was put back every frame the root swayed,
  so the hand kept the turn it had when the snapshot was last taken. Now, while the gun isn't cycling, the gripping
  off hand is left as posed and its snapshot refreshed. The Glock, not a worked gun, showed each change.
- WaltherCradle's palm: fingers × thumb side (a left hand's make), checked against kAkInGun (the AK's own left hand,
  palm up on its handguard) and flipped if it comes out down there. The run's numbers (through F): the thumb side
  (-0.09 1.00 0.02), the palm +-(0.99 0.09 -0.06).
- M16's zone: 10-28 cm behind the drawn hold (the user's grips logged 22-28 cm behind; "too far forward" twice).
- Correction: LeftHold's "along" is on rot's z, and rot carries GunAxes' (right, up, BACK): + is toward the player.
  The M16 zones were all toward the muzzle (the logged grips "along -22..-28" were 22-28 cm AHEAD of the drawn hold).
  Now -8..+10 cm (an M4's 18 cm, the 0..18-ahead one moved 10 cm toward the player). (The AK's kAkGrabLonger +0.08
  then runs toward the player too, not toward the muzzle as its comment says; the user's fine with the AK.)
- The Walther's off hand as finally drawn is logged every 3 s while gripped ("walther off hand drawn": palm, thumb
  side, fingers in the gun's axes): the user's next run shows what's on screen, whatever overrides it.
- Headset test (dev_fakehands, dev_lefton, dev_give_SNR; side-on with dev_fakehands_left): the drawn off hand logged
  exactly as WaltherCradle meant (palm by the make 0 1 0, thumb side 0 0 -1, fingers 0.99 0 0.17), yet the shot showed
  the back of the fist on the wood: the make's cross product is mirrored in these coordinates (the AK check, 0.01, and
  the photo's, -0.09, couldn't tell). D now wants that palm DOWN: the side shot then shows the forearm up under the
  fore-end and the fingers wrapping up its far side, palm up. (Shots in S:\BlackQuest_videos\2026-12-01\r7.)
- User's run after that (23:51): still wrong, and a crash on gripping. The run's "walther off hand drawn" had the palm
  (by the make) down as meant but the thumb side pointing right and the fingers forward: a quarter turn off WaltherCradle,
  the WorkedGun snapshot's pose (the gun counted as cycling, so the last fix's "not while cycling" still put it back).
  Now the snapshot never touches the Walther's left hand (ours, from the gun's frame); shotguns keep it on the pump.
- The crash: SIGSEGV in vkCmdDrawIndexed from Draw's main emit (vulkan.cpp, addr2line on the RelWithDebInfo .so,
  build b567720e): the upload ring submitted mid-draw. The headroom check ran for gun list draws only; the world's
  M67 swap uploads after its binds too. Now every stereo draw makes room before binding.
- dev_fakehands_right (by name): the gun hand pointing right, its right side seen, the hand 0.40 left and 0.60 out so the
  gun's in frame (two-hand aim off, as dev_fakehands_left). Shots: S:\BlackQuest_videos\2026-12-01\r10.

## 2026-12-02: the Walther's own hold, the game's sniper skin on the scope
- The Walther gripped takes the game's own left hand again (user: "why not use this gun's original grip"): out of the
  borrowed-hand block when on, its curl from the pose, the WorkedGun snapshot holding it through cycles as a shotgun's.
  Free, it's the pistol's like every gun's. WaltherCradle stays but isn't called. Test shots with dev_hidearms (new,
  by name: the upper arms and forearms shrunk to the wrists, the hands left): the hand cups the fore-end from under,
  ahead of the magazine, fingers up its right side (r11 in S:\BlackQuest_videos\2026-12-01).
- The game's sniper overlay is export\frontend\WpnScope.bin (an Apt movie). Its art: a rect table at 0x5120 (u v w h
  page id, 24 bytes each), then two DXT5 pages, each a 0x80-byte header ("TexturePage0"/"1" at +0x44, width +0x38,
  height +0x3C) and its pixels: TexturePage0 256x256 (0x5280) is a quarter of the lens's ring (clear middle, teal
  rim, green band, black past it; the middle at its lower left corner); TexturePage1 64x64 (0x15300): the curve
  (0,0 64x32), three line pieces (8x16 each at 0/8/16, 32), the arrow (16x16 at 24, 32), two 8x8 marks (0/8, 48).
- vr_scope.cpp VrScopeSkin reads it from the disc (weapons::DiscFile), finds the pages by name, decodes them and lays
  out a 512x512 BGRA picture: the ring mirrored whole, the arrow's top at the middle. vulkan.cpp makes it an image once
  (PixelImage, the first scoped frame) and binds it as the filter's t3; lens2.y 1 says it's there, and the lens takes
  it over its picture (the lens's edge at 0.9 of the ring's radius) in place of our hairs and posts.
- dev_fakehands_right (by name) shows the gun's right side.
- The reticle (user 2026-12-02: the original's screenshot, "right down to the pixel"): measured off it in a script
  (its dark marks against a 21x21 box mean of the scene, then each mark's box; the circle fitted at 358.8 359.8, r
  319.3; missed small ticks found on the tick row's profile). vr_scope.cpp keeps those numbers (in the screenshot's
  pixels): the horizontal line's halves, four tall ticks at 274/312.5/402/441, four small ticks in each gap ~7 px
  apart, the "^" from its tip (358.2, 361.6), three triangles at y 404/446/487, the vertical line 510-657, the
  rangefinder's nine ticks, its curve (23 points) and the straight line under it. Drawn black at 0.9 on a 1024 picture
  (16 samples a texel, each mark over its own texels), the screenshot's circle on the lens's edge. Checked by drawing
  the same numbers in red over the screenshot: nothing of the original showed past them. The game's arrow sprite
  isn't used (the screenshot's arrow is the "^").
- No barrel dot with the WA2000 (user 2026-12-02: distracting in the scope): VrReticle returns false for SNR/SN5.
- The skin's read failed in later builds: an edit had left "export\frontend\WpnScope.bin" with single backslashes
  (\f a form feed); now a raw string. The read is tried once a second, 20 times, if it fails. The lines' soft edges
  showed the ring's colour from its clear middle (teal at alpha 0) as a cyan fringe: blended with straight alpha now.
- dev_scopeview (by name, with dev_scope_any): the glass large in the middle of each eye for shots through the scope.
  The headset's screenshots are fisheye: the reticle looks low in them, not in the headset.

## 2026-12-02: a switch over the shoulder never takes the gun on the ground
- User: by a weapon lying on the ground, the switch over the shoulder (d-pad right, buttons bit 3) took that weapon
  instead of the next carried one. The pickup 0x1C9DD0 (takes the world's +0x5848, the pickup the player stands by;
  sets the gun's +0xD8 0x0B) has two callers: 0x1ECAA7 in the player's controls 0x1EC450 (an action's button over
  its threshold, once a press: +0x10B/+0x10C on the controller, cleared on release once the gun is idle) and
  0x1F068F in the weapon's switch 0x1F0650 (with [inv+0x1C]+0xC4 == 2, push 0).
- hooks.cpp wraps both: for 1.5 s after a switch over the shoulder (vr_body.cpp VrShoulderSwitching, set as the
  grip's switch begins) the world's +0x5848 reads 0 inside them and is put back after (unless the game set another).
  Logged "the pickup by the player kept out of a switch over the shoulder" (first 10). Not tested on the headset.

## 2026-12-02: burst and single held the gun in its fire state

User: the MP5's auto animation, recoil and shots kept running after switching to burst or single, until the modes came
round to auto again. Cause (hooks.cpp, the sub_001EEFD0 wrapper): after a pull's limit (3 burst, 1 single) the shot's
wait was pinned at 0.05 s, and the count only reset at the next press, so with the trigger up the wait never ran out
and the weapon stayed in state 1 with its fire loop playing; auto has no limit, so it freed it. Now the block holds
only while the trigger is down, and the count resets whenever it's up.

## 2026-12-02: the magnum's spin heard and felt

The magnum's wave dictionary (bg1_mgn.db, level 3/4/8) has no spin sound: MgnUnLd0, MgnLd0-3, MgnCock0 (and the
two shared fire loops). MgnLd1 opens on a sharp click at its adpcm blocks 21-34 (~20 ms, peak 31040 at block 24,
read with a decode of the .wdd in the scratchpad). vr_reload.cpp: each chamber (a sixth) the cylinder turns past
plays that slice (PlayNamedSound now takes a byte slice and a gain), its gain with the spin's rate, at most 25 a
second, with a 0.05 buzz in the gun hand; the swiping hand's first contact (in reach, |w| > 3) buzzes it 0.25 and
the gun hand 0.06.

## 2026-12-02: mission 2 starts without the silencer; mission 1's pistol loaded

- weapons.cpp: `LevelSeconds()` (since the level's weapon manager was first seen: a new load makes a new one, a
  pause keeps it; logged "a level's play began (level N)"), `LevelId()` (world +0x5AEC), `MissionLevel(m)` (the
  mission-to-level table at 0x288648, read as difficulty.cpp's dev_mission does). Mission 2 is MissionLevel(1).
- Mission 2 (user: start without it, a tip, the grip puts it on): vr_silencer.cpp calls off the held gun's attach
  (+0xD8 0x17/0x19, not ours) in the level's first 20 s (CancelSuppressorAttach), marks the gun's type owned (so the
  muzzle grip's attach is allowed), and for 12 s takes the game's own flag off again (it sets it ~7 s after its start
  by itself: NOTES 2026-11-25). The tip "Grip the end of the barrel to apply the silencer" (user: the middle of the
  view, the game's tip font and size, no border) goes through the game's own in-game hint: FUN_0012B3C0 (eax = N,
  the hud *0x2D12E4 +0x0C and a colour pushed; ret 8; callers 0x12C110, a script's, and 0x12F723, once per hint by
  the flag 0x2DB670+N) looks up HINT_INGAME_%d (0x2911D0) and writes the hud's +0x22A4 = N, +0x2114 the text
  (UTF-16, 0xC8, through 0xBFD30; 0x113BF0 then expands U+F0xx button glyphs), +0x22B0 the colour (0x295EAC/A8/A4
  and 1: 0.408 0.616 0.459 1); FE_HINTPROMPT (0x2911C0) is added only for the five pausing hints (0x28AA80: 12 13
  23 87 24). The hud's state machine (0x1315AC: +0x2114 non-empty -> state 5; 0x131BDD copies it to +0x1F80,
  N to +0x2110, clears +0x2114 and +0x22A4) asks 0x12A900 of N only whether it pauses. vr_silencer.cpp ShowGameHint
  writes the three directly (N 0x7F00, none of the five) while +0x2114 is empty and 0x2F3B0E is set (the same byte
  0x12B3C0 tests before it copies any text): once, 1 s after the attach is called off, taken down after 10 s or
  when it's on (ClearGameHint: ours waiting, +0x2114 and +0x22A4 cleared; up, +0x2110 ours, its drawn text +0x1F80
  emptied), never again this run once our grip has put it on (user: not pushed to play it one way). A restart of
  the mission (LevelSeconds going back) calls the attach off again.
  Our attach clears the window and the tip. Not run yet.
- Mission 1's pistol started empty (user; no log of it): not seen why. Two candidates handled in vr_reload.cpp: the
  game loading it at the start by a reload (held off here, the reserve hidden), and the per-gun slide state
  (g_kept: locked, spent, rounds waiting for a rack) carried from the last level by the gun's code. At a level's
  start the kept slides are dropped; each gun first held in the first 30 s with an empty magazine (nothing waiting)
  and a reserve is loaded from it, logged "empty at the level's start ... loaded".

## 2026-12-02: the settings panel's pointer, and the right stick scrolls it

- User: the panel's pointer sat 6-7 inches down and left of the game's. Both come from the same ray (xr.cpp
  RayOnQuad on the right aim pose); the panel's imgui frame was the wrong size: `ImageExtent` gave the panel's images
  (ImageEye kPanel) the eyes' extent (1680x1760), while the panel swapchain is the screen's 1920x1080. imgui laid
  the panel out at 1680x1760 and put the mouse at u x 1680, v x 1760, which in the image is u x 0.875 across and
  v x 1.63 down: left and below the laser's end (also why its bottom was cut off, 2026-11-26). Now the panel gets
  1920x1080; its font scale is held at 1760 / 720 in the panel pass (menu.cpp DrawUi) so the text stays the size
  it's been seen at (at 1080 / 720 it would be 61%).
- The right stick scrolls the rows (menu.cpp DrawPanel, xr::MenuInput right_y): a 0.15 dead zone, squared, up to
  40 em a second. While the panel's open the right stick isn't the d-pad's up and down (vr_body.cpp VrControls), so
  the game's menu beside it doesn't move. Not run yet.

## 2026-12-02: the magnum's tip log, the M16's dust cover, dropped magazines that stay

- Magnum "barrel's end from the muzzle" 0.54 m off: LogMuzzleTip took root 75 (108 for its list) while LogBarrel
  beside it has the magnum's 111, the M249's 90, the GRL's 105. Both use BarrelRoot now. The shots were right
  (the muzzle frame); only the log read the wrong bone.
- The M16's bone 90 (lock_bone, "the bolt") from bg1_m16.db's names (24-byte records from World: 25
  AssualtRifle_Root = 75, 26 _Magazine 78, 27 Bullets 81, 28 _Slide 84 (the T handle), 29 BottomLead 87, 30
  Flap_Bone 90, 31 G_Slide 93, 32 GrenadeShell 96, 33 MidLead 99, 34 TopLead 102): it's the dust cover, and the model
  has no bolt part. Locked, it slid back 7 cm; now it swings open about the barrel's line on its lower edge (the
  hinge from its vertices: their lowest y, their middle x and z; FlapHinge, logged "flap bone 90 of mesh N"),
  105 degrees, its top edge outward (the side its x is on). The hold-open guns: pistol, Glock, G36, M16/M203, MP5
  (the user's), WA2000; the AK, P90, Uzi, MAC-10 and M249 close on an empty chamber.
- Dropped magazines (user: stay till every player's 15 m off): vr_gun.cpp keeps a list (12 at most, the oldest
  goes) of drops, each its gun's code, the bone rows its triangles are on (the magazine, its rounds, a speed
  loader's 12..27), when it left and where it lies (the fall as before). vulkan.cpp copies each once from its gun's
  next draw (before the pass: its triangles whose vertices' top weight >= 128 is one of those rows, re-indexed; a
  strip's every other triangle turned back; stage 0's texture decoded to BGRA, PixelImage) and then draws every
  live one in any gun draw (once a frame a target: the gun is a pair), in that draw's pipeline with every bone row
  set to where the drop lies (VrDropBones), as a list, or for a strip pipeline i0 i0 i2 i1 i1 i1 a triangle. Gone:
  every player 15 m from where it lies (the eye; the partner's feet, sampled on the game thread in VrReticleTick,
  when one's in this level), the level's play starting again (LevelSeconds going back), or not copied within 3 s.
  Not drawn while no gun is drawn (a grenade in the hand). Not run yet.

## 2026-12-02 (late): the M249's grey right side, the Walther's wandering glass and its M16 hold
- The M249's right side a plain grey (user's video 22:20): the stock bakes were keyed by the gun texture's address,
  and every gun's texture loads at one address in turn, so after the M16 baked, the M249 found that key taken (log:
  no "stock texture baked" after "HVY stock with the draw") and drew its panels with the M16's atlas. Bakes and the
  renderer's images are now keyed by the address and the held gun (vr_gun.cpp VrStockKey).
- The Walther's scope glass wandered round the tube (user's video 22:12): the eyepiece was a fixed spot off the
  controller's grip (Fit), but the drawn gun moves against the controller (K follows the game's hand frame; its
  root is held at rest). vr_gun.cpp ScopeFromDraw (after each gun pose, VrPoseGun wrapping PoseGunInner): once the
  gun's settled, the fitted eyepiece is put on the worked root's mesh (log "scope glass put on the drawn gun"),
  then each draw carries it and the drawn gun's turn into the hand's frame; ScopeFrame uses those (fresh within
  250 ms) for the lens, the scope's camera and its aim point. Every 3 s the log gives how far that is off the fit
  ("scope glass off the fitted spot ... mm, turned ... deg").
- The Walther gripped (user: "use the M16 off hand grip"): the M16's left hand at its angle to the root (kM16Left,
  measured 2026-11-23) on the Walther's root, the palm at its fore-grip; the worked-gun snapshot leaves it alone
  (our_hold) and the fingers curl from the mesh (borrowed).
- User: the Walther's off hand (the M16's on its root) and the scope glass on the drawn gun both right.
- SPAS: after loading shells no grip on the pump took (log 22:43: the hand 1-4 cm from the rack zone, the pump, and
  23-30 cm from the fore-grip's point, along +; before the shells 6 cm and taken). The point is the game's left palm
  (g_rest, eased each draw), which goes off with the shell's pose. vr_reload.cpp g_near_pump (a shotgun, state 0,
  the hand within 6 cm of its rack zone) and LeftHold takes the gun there too (VrNearPump; the grip line logs "at
  the pump").
- Shells (user: the trigger on one weapon was confusing): taken and held on the off hand's grip like every round
  (vr_reload.cpp take); the left trigger is the M203's alone; dev_reload's shotgun steps grip too. Still drawn pinched.
- M249: the off hand's zone a stretch from its point to 5 cm (2 in) toward the trigger (LeftHold's longer).
- User: M249's longer grip and the SPAS's pump grip right. The switch over the shoulder by a pickup broke (log 23:07:
  the first at 226.9 switched and kept the pickup out; a second grip at ~228.8 wasn't taken as the shoulder, so it was
  X, the game's pickup, and the Uzi came up). The zone was a 12 cm ball; now also anywhere right of the head's middle
  (> 2 cm), no further forward than the face (back > -3 cm), above -25 cm, within 50 cm (vr_body.cpp VrControls).
  Each right grip press logs "vr body: right grip at right/back/up ... from the head" and which it was.

## 2026-12-03: the game built on the headset (-Pondevice), the HD pack converted there
- The question first (ondevice/README.md's compile test, `com.slimybirch.blackquest.compiletest`): clang 19.1.7 and
  lld built from llvm-project's release source with the NDK (ondevice/scripts/llvm-android.bat: arm64, android-29,
  c++_static, AArch64 only, stripped; needs only libc/libm/libdl), xbe_recomp built the same way
  (ondevice/recomp/CMakeLists.txt). On the Quest 3 (6 jobs, clean, with -g): recompile 3.6 s, compile 186.6 s, link
  0.4 s, 191.7 s in all; no throttling; lowest MemAvailable 2.7 GB; the biggest clang 432 MB. Executables run from
  nativeLibraryDir (shipped as lib<name>.so, extractNativeLibs) and through a symlink too.
- Only generated/game is the game's: image_symbols.h is config/game.toml's names and addresses, tools/stocks.py's
  meshes are hand made, the xbe is read for the sha1 only. So `app/build.gradle -Pondevice` (CMake
  BLACKQUEST_ONDEVICE, default off) builds everything else on the pc as `main_host`, a static library with the same
  sources and flags as libmain.so, and writes the host kit (BLACKQUEST_HOSTKIT_DIR): libblackhost.a and glslang's
  archives (debug info stripped), image_symbols.h and europe.patch. A stub, libblackquest_deps.so, links SDL3 and the
  openxr loader so they (and libc++_shared) are packed; libblackquest_spawn.so starts the tools (posix_spawn, wait4's
  rusage). The headset links libmain.so itself: the generated objects, the host as a --whole-archive (so every JNI
  entry point and host override stays), glslang, the apk's libSDL3.so/libopenxr_loader.so/libc++_shared.so from
  nativeLibraryDir, with the pc link's own flags (--no-undefined, --fatal-warnings, --gc-sections, 16 KB pages). A
  static link keeps the weak generated sub_X losing to the host's strong ones, as in the pc build; a split into two
  shared libraries would have needed the host's overrides to win over a dlopen'd library's own weak definitions,
  which the dynamic linker's lookup order doesn't give.
- On the pc (ondevice/scripts/verify_game_pc.py, the NDK's windows clang/lld on the same lines): the 65 sources
  compile, libmain.so links (22.6 MB, no -g) with nothing undefined that its NEEDED libraries don't define, and its
  exported symbols are the pc build's (bar the local-only flat-test code).
- The game's compile has no -g (the pc build's -g is stripped from the apk anyway, and it's a third of the time).
- The app (-Pondevice): ondevice.BuildActivity is the launcher (a 2D panel). Not built, or built by another
  toolchain (files/game/stamp's first word against assets/toolchain.ver, a hash of the archive with the host kit in
  it, so an update with another host rebuilds), it starts the build by itself once all files access is allowed:
  BuildService (foreground, partial wake lock) runs GameBuilder: the toolchain unpacked to files/tc, default.xbe from
  the Black folders, the app's assets or a disc image (Xdvdfs.java, tools/xdvdfs.py's reader), a Europe xbe
  converted (EuropePatch.java, ConvertEurope's format) and the cert sha1 checked; xbe_recomp; the recompile's
  image_symbols.h checked against the host's; clang per partition (one job per core, fewer when free memory is
  short); lld to files/game/libmain.so; then the sources and objects deleted. Built, the screen starts the game after
  a 4 s countdown that a tap stops (Play, Build the game, Rebuild from scratch, Convert HD textures, Stop, Licenses).
  BlackActivity (BuildConfig.ONDEVICE) loads SDL3 and that libmain.so (System.load; SDL's getMainSharedObject is
  that path); without it, it hands over to the build screen. BlackActivity keeps the VR category (MAIN, no LAUNCHER).
- HD on the headset: HdConvert.java is builder/HdPack.cs's Convert (DDS levels kept from the cap down, the others
  shrunk, mipped, BC3-encoded; c#'s Math.Round as rint). HdJob finds the pack (a SLUS-21376 or replacements folder
  with .dds in it, up to 3 folders under a Black folder) and writes textures_hd beside the settings (the loader's
  folder), skipping files already newer than their source, written beside and renamed. On the pc
  (ondevice/scripts/HdCompare.java, java's PNG decoder in android's place) all 563 pairs are byte-identical to
  HdPack.Convert's output (cap 1024). The Builder's upscaled textures (textures_upscaled) aren't made on the headset.
- TOTEST.md is built into the host (vr_totest.cpp), so any change to it is a new host kit and a rebuild on the
  headset after the update (a few minutes).
- Logs: Android/data/com.slimybirch.blackquest/files/logs/game-build-*.log and hd-textures-*.log (and -latest.log).
- adb: `am start -n com.slimybirch.blackquest/.ondevice.BuildActivity -e run clean|resume [--ei jobs N] [-e hd 1]`;
  `-e hd 1` alone converts the textures; `--ez stay true` stays on the screen.
- Build it: ondevice/build-game.bat (after ondevice/build.bat's llvm build). The licenses of all it carries go in
  assets/licenses (stage_game.py), shown by Licenses: all permissive (Apache-2.0 with the LLVM exception, the NDK's
  notices, zlib, MIT, BSD, Apache-2.0).

## 2026-12-03: co-op rescue on the sticks; the on-device kit refreshed
- `coop::PadRescue` (both stick clicks held 1 s, coop.cpp) had no caller: "get me out of here" was only reachable
  from the control channel's `rescue`. now called first in `game::Pad` (game_info.cpp) on the raw buttons; in vr the
  controllers' stick clicks are pad bits 6 and 7 (xr.cpp), so it works with the quest controllers too.
- the host kit (out/ondevice/hostkit) is copied in blackquest_deps' POST_BUILD, but that stub never changed, so it
  never relinked: host code changes after the first kit didn't reach the apk (v0.5.0-0.5.2 changed only java, so they
  were right). LINK_DEPENDS on the three archives makes it relink (CMakeLists.txt). check: llvm-nm on the kit.

## 2026-12-04: aim, spread, grips, stocks, scope, M203 grenade, co-op death camera and partner shots (installed, not run)

- Reticle off the shots (user): the reticle ran down the hand's -z from 6 cm over the controller's grip; the shot from
  the muzzle as drawn (the game's locator through VrGunMap), its direction the game's muzzle row mapped (a worked
  gun's held frame turned it off the hand), plus the game's scatter taken against its camera, which carries a steady
  lean toward its flat crosshair (NOTES 2026-11-27/28). Now: VrReticleTick measures the drawn muzzle in the hand's
  axes each tick (g_ret_off) and the reticle's ray and dot start there; VrAimShot's direction is the hand's barrel
  (the camera's rows through VrGunAim), the scatter's running mean per gun (kLeanShots, 10) taken off.
- Spread (user): SpreadScale keeps the game's scatter x0.25 single shot, x0.7 burst, x1 full auto on the AK, G36C,
  M16 (and M45, BNS), M249; x0.3 on the magnum. The mode is the ammo record's +0x20 (hooks.cpp, VrFireMode).
- Co-op partner damage (user): coop_shots' 0x1DB7B0 wrapper took the pellet (ecx origin, [esp+8] direction) before
  VrFireShot turned them onto the hand, so a vr player's shots went to the other copy along its head's view, from the
  game's origin: they missed there. VrFireShot is VrAimShot now (no call of its own): aim, then take, then the game.
  (Read for it, not changed: TakeDamage 0x1E74B0 works damage out (0x1CC1A0 at 0x1E77F4) only when the attacker's
  controller [+0x324] is there with +0x4D set, else none; the host swaps a partner's hit's attacker to its body, an
  ally. If partner damage is still low, that flag on the body's controller is the next look.)
- Physical gunstock (user: a snap with the off hand): the off hand's grip still holds the gun logically (the pump,
  the M203's trigger) but with VR SETTINGS > PHYSICAL GUNSTOCK on its hand stays drawn on its controller (VrGunPose,
  VrPoseArms' free_left), the grip never aims (only the stock's line), no one-handed kick or spread.
- Magnum's off hand: the glock's (the AK's hand in the gun's axes under the grip), free the pistol's; the magnum's
  settled-arms snapshot leaves the off hand's bones alone.
- Remington: gripping off hand 7.5 cm back along the barrel, gun hand 1.5 cm down on the gun. The grenade launcher
  (GRL: the user's "M203"; the M16+M203's hold is as it was): gripping off hand 30.5 cm back; its grab point is
  that drawn hand (g_grl_grab: the game's palm, read in VrPoseArms before the free hand replaces it, less
  kLauncherOffBack), the zone on 7.5 cm toward the muzzle (LeftHold's along, negative that way). Bones moved in VrPoseArms, so
  the rests (the gun's placing, the grab point) move too.
- Stocks: Scaled() in StockOf: the M16's (and BNS's) x0.9 about its bore at the receiver's end (y 0.0715, z -0.12);
  the M249's x0.9 across, x0.7 along about its back plate (y 0.072, z -0.144), only vertices behind z -0.1405 (its
  right side shares the mesh).
- Walther scope glass radius 0.022 -> 0.044 (ScopeFit).
- RPG rocket's take point (NearLeftShoulder): 22 cm out from the head's middle (was 15), 3 cm back (was 8).
- Pistol and glock magazine taken 7.5 cm lower: GunParts entry_below lengthens the well's line down (the seat check).
- Launched grenades: 0x1DCE60's wrap (coop_world.cpp) calls VrGrenadeAim for the player's (GRL, BNS): placed at
  the drawn muzzle, the M203's 17 cm back and 6.6 cm down (its bore y 0.0055 vs the rifle's 0.0715), velocity
  turned with the hand.
- Co-op death camera: Watch() is third person: 2.2 m behind and 0.6 m over the partner's eye, level, the way it
  faces; the game's line test (0x1DAFF0) from just behind its head brings it in 0.3 m short of a wall. The control
  channel's `watch ahead N` is `watch behind N`.
- Not looked at yet: the partner's crash and its quit (its logs weren't on this PC or the headset).

## 2026-12-04: the launcher's progress and the restart after an update

- No bar seen (user, a build and an update): the status and ProgressBar sat under the long description, three lines
  and two button rows, off the Quest panel's bottom. Now at the top (BuildActivity `working`): the step, a 24 dp bar
  tinted green on a light track, and a readout: `done of total unit` (Job.unit: "files compiled", "textures
  converted"; the update's MB), the time so far, and about how long left from the rate since the count began (after
  3 s). A step with no count (unpack, recompile, link, install) runs the bar indeterminate.
- Restart after an update (user): Updater marks prefs `launcher/restart_after_update` before the install (cleared on a
  failed one); UpdatedReceiver (MY_PACKAGE_REPLACED, not exported) takes the mark, starts BuildService's game build
  (a foreground start is allowed from this broadcast) and the launcher (an activity start from a receiver may be
  blocked as a background start: then the build's notification or opening the app gets there).
  UpdatedReceiver.playWhenBuilt makes the launcher count down when that build ends, however it was opened. An adb
  install opens nothing, unless `dev_restart` is in the app's files folder (taken once): the restart's test.

## 2026-12-04: the partner's body: its gun, name tags (and what the hands and the model need)

- **The gun.** A new packet kVrBody (after kVrAim; an old copy passes over a type it doesn't know): the weapon type's
  name in the hand (player+0x29C -> weapon+0xE8 entry -> name, as coop_shots names a shot's) and both grips in the
  world (VrHandWorld). kVrAim's copy was one global for every partner: now Participant::vr (and ::body).
  An ally's gun model: 0x1DA4F0 (the character init) calls 0x1C5CD0 (ebx the character; name lo, hi; ret 8), which
  joins the name with 0xE69A1DD748000000 by 0xC09F0 and finds it with 0x1F83E0 (stdcall: [0x2D45D8], lo, hi), then
  sets [char+0x258]+0xC, +0x3A5, +0x3AC. Calling it on the body swaps the drawn gun only (its weapon, the ally's
  M4 0001_bg1_asr, stays: its fire is the partner's anyway). Checked first with our own join and find, so a gun the
  level lacks keeps the last.
- **Names.** 12 base-40 digits, the first letter the highest: '0'-'9' 3-12, 'a'-'z' 13-38, '_' 39 (bg1_asr =
  0x5446127AD7970000; the suffix is "_lod"). 0xC09F0 (with __aullrem 0xA30B0, __aulldiv 0xA3380 and the powers of
  40 at 0x28B578): b goes after a's last letter (a + b / 40^letters of a). A prefix like 0001_ isn't part of the hash.
- **Which guns each level has** (its stg_0001/guns.bin, the _lod names): 00 ak1 asr bns hvy pst rpg shg smg snr;
  01 + gk1, no pst; 03 asr bns grl hvy mgn p90 pst rpg shg smg; 04 asr bns gk1 hvy m16 mgn mp1 rpg shg smg;
  05 ak1 asr bns grl hvy pst rpg shg smg snr; 06 ak1 asr bns hvy rm1 rpg sm3 smg snr; 07 asr bns grl hvy m16 pst
  rm1 rpg sm3 smg snr; 08 asr bns gk1 hvy mgn mp1 rm1 rpg sm3 smg snr. The gold guns (ak5 as5 hv5 ps5 sh5 sm5 sn5)
  have none: shown as the plain ones.
- **Mission one's soldier** is type 1E (the log's "body made, type 1E" in mission 1). Character type definitions are
  found by name (0x288A10 + type*8) in the level's resources ([pool+0x8528]+0x24, 0x1C4C30), its model by the
  definition's +0/+4 in [+0x20]. 1E (B3628000:53B11252) is in StLevel.bin of levels 00, 04, 06, 07 only; 25
  (80000000:B875C7A2) in most, some in their StUnitNN.bin (a unit streams its types). Every mission having 1E means
  loading it from level 00's StLevel.bin: not started.
- **The skeleton** (every soldier's, from StLevel.bin's names): World, GAME_RIG, Root, LowerSpine, MidSpine,
  UpperSpine, NeckBase, Clav_lt, Shoulder_lt, Elbow_lt, Wrist_lt, Clav_rt, Shoulder_rt, Elbow_rt, Wrist_rt, Neck,
  Head, UpperLeg_lt, Knee_lt, Ankle_lt, Toe_lt, UpperLeg_rt, Knee_rt, Ankle_rt. The real hands' posing needs where
  an ally's bone matrices are made (or its draw on the render thread), not found yet.
- **Name tags** (vr_tags.cpp): coop::GatherTags (game thread, each frame) puts each partner in this level over its
  eye +0.32 m (its feet +0.6 m when down), eased as the flat marker; the render thread takes them to local space
  (VrWorldToLocal), draws each a 640x128 strip at (800, i*144) of the screen swapchain in the card's pass, and
  xr.cpp shows it on a quad there, turned to the head, 0.075 x the distance wide (0.22-4 m). No depth: seen
  through walls.
- Level files on the disc: scratchpad tools isolist.py, isoscan.py (find 8-byte names in files), gunlods.py.

## 2026-12-04: the elbows near the chest

- User: the own arms' elbows moved around with the hands close to the chest. VrPoseArms' elbow way was the hand's
  forearm hint plus 0.15 of a fixed down-and-out, made square to the shoulder-to-wrist line: folded, the hint runs
  back along that line and what's left of it swings with any turn of the wrist. Now each way (the hand's, the
  body's down-and-out, plain out) is made square on its own and weighted by how square it was; the hand's counts
  from 0 at 0.22 m shoulder-to-wrist to full (1.6x) at 0.42 m; plain out fills in where down runs along the line
  (a hand under the shoulder). Then eased by time, 70 ms (kElbowNear/Far/HandWeight/EaseMs). dev_elbowlog still logs it.

## 2026-12-04: an ally's bones, and posing them (the partner's arms' groundwork)

- **Where they're made** (read from the recompiled code): the character update 0x1F08D0 calls the animation update
  **0x1801B0** (eax the controller [char+0x328], whose [+0] is the character; dt, defer; ret 8; its only caller).
  It evaluates the blend tree (0x92190, pose = [ctl+0x54]) -> 0x91EB0, which flips the pose's double buffer
  (**[pose+0x50]** = [pose+0x54], or [pose+0x54] + count*64) and builds the hierarchy in **0x97410(pose, locals)**
  (cdecl): 4x4 row-vector matrices (rows x y z, row 3 the place), **model space** (bone 0 the scale [pose+0x60],
  1.0 for soldiers), bone = local x parent (0x9C940(a, b, out, 4) = b x a). The skeleton: [[pose+4]+0x1C] +
  16 * short [pose+8]: count +0, entries +4 (8 bytes a bone: parent int, flags byte). After that, in the same
  update, 0x16DA0 places the controller's eight attachments ([ctl+0x30..0x4C], bone numbers in [ctl+0x50]+8..)
  from the bones by 0x96760 (pose, bone, out: a locator x bone); the draw uses the bones as they are.
- **Model to world**: the character's matrix at **char+0x70** (rows x, y, z at +0x70/+0x80/+0x90, the place
  +0xA0, the yaw in degrees at +0xAC; row z = (sin yaw, 0, cos yaw)). Logged for allies and enemies.
- **The hook** (no recompile, src/game/vr_ally_arms.cpp): sub_001801B0 wrapped to know whose controller is
  updating; sub_00097410 wrapped: after it returns, when the pose is [ctl+0x54], the bones in [pose+0x50] are that
  character's, just made, and may be overwritten (once per evaluation; a deferred update keeps last frame's,
  already posed). The gun follows the posed hand (the locators come after).
- **Bone order** (logged, the same for allies and enemies in mission 1): 25 bones, parents
  `-1 0 1 1 1 2 3 4 5 6 7 8 9 10 11 14 14 14 15 16 17 19 20 21 22`: parents first, a level at a time, **not** the
  order of StLevel.bin's names. Named from the positions (model +y up, +z forward, **+x the left**; the hand on
  the grip is the right, the left reaches 0.3 m further to the fore-end, the left leg forward):
  0 World, 1 Root, 2 LowerSpine, 3/4 UpperLeg rt/lt, 5 MidSpine, 6/7 Knee rt/lt, 8 UpperSpine, 9/10 Ankle rt/lt,
  11 a fourth spine bone (one more than the disc's 24 names), 12/13 Toe rt/lt, 14 NeckBase, 15 Neck,
  16/17 Clav rt/lt, 18 Head, **19/20 Shoulder rt/lt, 21/22 Elbow rt/lt, 23/24 Wrist rt/lt**.
- **Proof on the headset** (dev_allyarms with dev_autostart, dev_mission 0): every ally posed (~680 poses / 5 s),
  0 skeletons refused. Empty file: the right upper arm turned straight up about the shoulder (bones 19 and down),
  the left forearm 90 degrees more bent at the elbow; "raise" / "bend" for the right arm alone. The test keeps the
  first ally 2.5 m ahead of the player's eye facing it (teleport 0x1CCCA0 after each update) so a headset on the
  desk sees it. Screens (scratchpad arms/pin1, pin3): the squad mate's right arm up by the helmet; in pin3 the
  rifle is up in the raised hand. Characters' 0xC4 == 2 the player; allies team 0 ([char+0x39C]).
- Next for the partner's hands: the hand's world place -> model (minus +0xA0, times the transpose of the rows at
  +0x70), then a two-bone IK on 19-21-23 (and 20-22-24) by turning the bones in place as the test's Turn does
  (each bone and what's under it, about its joint), the wrist's rows set to the controller's turn; only the body
  (coop_npcs IsBody) in the 0x97410 wrapper. Not checked: whether the rifle always rides the right hand (pin1 shows
  it low with the right arm up: maybe the left hand's locator in some clips).

## 2026-12-04: the partner's arms to its real hands

- kVrBody now carries each hand's grip point from the sender's feet (world axes; world minus player+0xA0) and its
  controller's pointing way (-z) and top (+y) in the world (vr_gun.cpp VrHandFrameWorld: HandInCamera's AC, the gun
  hand's with the gun angle option, through CamToWorld). From the feet so the hands sit on the body where it is
  drawn (eased), not where the last state put the partner.
- vr_ally_arms.cpp: 0x1801B0's wrapper always notes whose bones 0x97410 makes; after 0x97410, a partner's body
  (coop::npcs::BodyOf) gets PartnerArms: the hand into model space (the char's rows at +0x70/+0x80/+0x90,
  transposed; its feet the origin), eased 50 ms; the wrist's target kGripToWrist 0.07 m behind the grip along the
  hand's line (the controller's way 35 deg down toward its underside, kHandDown); two bones, the elbow's way as the
  own arms' (down and out, plain out under the shoulder, the hand's forearm line counted from 0.22 to 0.42 m, eased
  70 ms); upper arm then forearm turned with their children (Turn), then the hand's x row (along the hand) onto
  that line, at most 75 deg off the forearm. The hand's roll is the animation's, carried. A hand not heard from in
  500 ms (or a flat partner) is left to the game's animation.

## 2026-12-04: last night's partner drop, and logging for the next one

- The host's logs only (the partner's stayed on its headset). 23:01 session: the partner joined (its load 1) at
  130.9 s; its game loaded the level again at 279.6 (load 2), 290.4 (3) and 315.3 (4), seen as "sending mission
  progress ... to load N" (the host sends it to a partner whose state says joining 2). Its body was never let go
  (no "body let go", released only at the host's quit, npc~ s4 ...C0FFEE01): its packets never stopped 8 s while
  the host played (it paused from 284.9). No "partner left" (no Bye) in either session. No down was seen: its
  death, if that's what it was, wasn't held, so the game's retry reloaded it. Cause not in the host's log.
- Now logged (coop.cpp, coop_world.cpp): each partner's state change (load, level, in play, ready, in mission,
  joining, down, its feet); a partner silent 1.5 s and heard again; the host's timeout of a partner (5 s); a partner's
  new session (its game restarted or it rejoined); the joining copy's reason to load the host's mission again (the
  host's load, and here: ready, level, difficulty, stage, variant, ammo, in the level state, attached load) and the
  load it asked for; every level load here. Rescue placements were logged already ("get me out of here: put at").

## 2026-12-04: the walther's and uzi's odd finger

- User: both off hands good, but the walther's middle finger mangled, the uzi's little finger. Their game left hands
  aren't real poses, and CurlFingers only bends about the knuckle line, so a twist or splay the game left stays.
  LayOddFinger (vr_gun.cpp, borrowed hands only: SMG SM5 SNR SN5, before the curl): of middle/ring/little, each
  finger's bones' turn angle against the other two's, averaged; the farthest, if over 25 deg, is laid with the
  nearest one's turns, put on at its own knuckle (where the hand has it) and joints. Logs once per gun: "off hand's
  fingers apart: middle, ring, little deg; X laid as Y".
- FindFingers: middle to little ordered by distance from the index's root (was from the thumb's: the walther's
  middle and ring came swapped, "middle 39, ring 30"; harmless to the curl, all three close together, but wrong).

## 2026-12-04: the partner's drop at 23:22 (its saved log on the headset)

- logs/coop_20261203_232253_SLIMYBIRCH.log is the 23:01 session saved again at 1301 s (missed before: only the 294 s
  save had been read). The partner's body was let go at 1261.2 s (gone 3 s: its last packets about 1258). Just
  before, 1254.7-1255.5 s, this copy sent ~60 props broken (k3, "now -1") in 0.7 s, a burst nothing else in the
  session comes near; the user's "a bullet hit next to him and the game crashed" fits. After it, the host went down
  alone (1281.5) and the mission failed. Earlier, 616-617 s: "npc 0000000000000000 hurt by partner 1's body" eight
  times (a victim with no spawner name), worth a look.
- Guess (no partner log): the joining copy played all ~60 at once in one tick (TickOne applied the whole g_props
  queue), each ApplyProp a hit through the game's own damage (debris, effects, sound, a barrel's blast): a pool
  full (as the behaviour slots' crash of 0x189A23) seems likeliest. Now kPropsPerTick 6 a logic tick, the rest the
  next ticks, and 20+ waiting logged ("prop changes of the partner's to play").

## 2026-12-04: the shotguns' shell held as the game's loading picture

- User (a picture of the game's own hand loading the 870, to match): the shell upright out of the pinch, red end up,
  the brass between the thumb's pad and the index finger's tip, leaning toward the gun, the other three fingers
  closed. Was along the fingers (the controller's way). Now its axis is the controller's top leaned kShellLean 20 deg
  toward its way (vr_gun.cpp VrHeldMag, vr_reload.cpp HeldMagOf via VrShellLean), its front a quarter turn on (a
  rotation: (fl, ul) -> (ul, -fl) at no lean, not a mirror of the mesh). The pinch's curls: thumb 0.8, index 0.75,
  middle 0.9, ring 0.95, little 1.0 (were 0.85 0.7 0.35 0.4 0.45). The pinch point stays the thumb's and index's last
  joints' middle, measured as drawn. A shell loads anywhere in the 8 cm ball at the port, whatever its angle.
- Not checked against the picture in the headset (no install yet): kShellLean and the curls are the dials.
- Headset run (dev_autostart, dev_mission 0, dev_give_SHG, dev_fakehands, dev_maghand, dev_autofire, dev_bright;
  the headset face up on the desk): dev_maghand now also puts a shotgun's shell in the hand from the reserve while
  the gun has room, and never lets it go in (dist 1). The SPAS's arms give no finger chains: it borrows the
  pistol's (same rig). First shot: the shell upright, but the thumb stood straight up (CurlFingers bends the thumb
  about the knuckle line, which doesn't carry it across the palm) and the brass over the knuckles. Now PinchThumb:
  after the curl, the whole thumb turned about its root till its tip points at the index's tip, kPinchGap 1.9 cm
  short; kPinchIn 0.017 -> 0.006. Second shot: the thumb over, the shell deeper (from behind, only a sliver shows).
  Not seen from the front: the desk headset sees the back of the hand.
- Turned views (dev_fakeleft_0_90, 0_-90, 90_0): pointing left showed the held shell floating a fist's length off,
  lying along the pointing way: the shotguns' measured "up" is across the shell (2.3 cm, the log's "magazine bone
  114 ... up 0 0.98 -0.19, top 0.011 bottom -0.012"); its length is the mesh's z, the frame's front. So a pinched
  shell's front is now its line (upright, kShellLean toward the way), up square to it, the middle kPinchIn 1.5 cm up
  the line from the pinch. After that the shell no longer floats, but from the desk camera (face up) it shows in none
  of the three turns while the log has it held (its middle 7.2 cm from the grip, 1.5 from the pinch): likely behind
  the fist from below. To see in the headset.
- dev_fakeleft_near (vr_gun.cpp HandPose): the fake left hand 30 cm ahead in the view's middle, the gun hand 30 cm to
  the right; with dev_fakeleft_0_90 (pointing right, as the user's picture) and dev_hidearms. Seen so: laid on the
  front the shell lay flat under the fist, so its length is the frame's up after all (back to up = the upright
  line, the middle kPinchIn along it). Then upright and red end up, but drawn ~12 cm to the right, by the gun, while
  the log puts its middle 7.2 cm from the grip (1.5 from the pinch) and 0.40 m from the shell bone's place. Open:
  where the drawn shell's pivot is against the measured middle (bone 114's 84 vertices: middle 0 -0.054 0.149, up
  0 0.98 -0.19, 2.3 cm top to bottom: maybe not the whole shell) or another frame mismatch.
- Found (the held part's box logged in the left controller's axes, dev_fakehands): the SPAS's shell (bone 114,
  mesh 5156) is 4.8 cm long on the mesh's z, 1.5 across (box x -0.007..0.007, y -0.062..-0.046, z 0.129..0.177), and
  it was drawn with the parts table's middle on the pinch (its measured shape not in use for the well), the real
  shell 10 cm behind the pinch (mid 0 0.070 0.073 against the pinch 0.023 0.043 -0.032). g_held_mid_m: the measured
  middle, used only by HandMag for a pinched shell (the well and the loading ball keep the table's, the user's
  "the open pump takes shells properly"). Now mid 0.023 0.057 -0.037, its length up and leaning forward, red end up
  above the thumb (the user's picture's hold, screenshot from dev_fakeleft_near + 0_90).

## 2026-12-04: the first tip's A, and the partner's pistol hold

- User: mission 1's first tip, cleared with A, dropped the magazine. The guard (A while VrLogicStopped is the
  game's) needs this tick to see the press during the pause; the game can take it and play on in the same frame.
  Now vr_body's VrLogicTick records when the logic comes back after a gap over 100 ms (g_resumed_ms,
  VrSinceResumeMs), and vr_reload ignores an A press starting within 600 ms of that, or of its own last paused
  tick ("A as play came back from a pause, left to the game").
- User: the partner holding a pistol like a pistol. An ally's hold comes from its weapon's type, and the body kept
  the ally's M4 (only its model swapped). Now BodyTick sets BodyState::weapon to the partner's pistol (bg1_pst,
  gk1, gk5, mgn, mg5; gold to plain) when this level has its third person model, and the body is released and made
  again with it (MakeBody's weapon arguments) when the partner goes between a pistol and a long gun; long guns keep
  the ally's M4 with the model swapped. Not run with a partner.

## 2026-12-04: pistols on the reticle, melee without the game's swing, the ARMS option

- Pistols (PST PS5 GK1 GK5 MGN MG5; user: hit the reticle, out of the barrel; hardly any scatter one-handed, none
  two-handed): the game tilts its gun model a few degrees toward its crosshair, so the hand's -z ran beside the drawn
  barrel. VrReticleTick maps the muzzle with its axes (VrGunMap(m, true)) and keeps the barrel's way in the hand's
  axes (g_ret_dir, used only near the hand's -z); VrReticle and the line test use it; VrAimShot fires a pistol down
  the mapped muzzle's +z (m[8..10]). Scatter: kPistolOneHand 0.15 of the game's, 0 with the off hand on it.
- Melee (user: either hand, none of the game's swing, the hit and sound as the action's made; the speed needed is
  fine): either hand's swing already pressed B. Now vr_gun.cpp VrPoseArms holds the game's arm bones as they were
  the frame before the swing while VrMeleeHidden (the off hand no longer lets go), and hooks.cpp FastMelee runs the
  gun's melee clip (weapon state 0x1B..0x1D) kMeleeFast 4x: its time (+0x14) moved on before the update, the time
  before (+0x18) kept, so the clip's events between still fire (as SkipInspection's both-times write shows the update
  fires them from +0x18 to +0x14). The hit is still the game's own, its timing a quarter of the swing's. Not run:
  the automatic check (dev_automelee) was stopped; the log line "weapons: melee clip ... time a -> b" shows it working.
- ARMS (VR settings > HANDS, vr_arms): FULL; SHORT: each forearm bone squeezed along the forearm's line to
  kShortFore 0.5 of its length from the wrist (girth kept), the upper arm collapsed onto that end; HANDS ONLY: as
  dev_hidearms (upper arm and forearms collapsed at the wrist).
- (correction, same day) the clip-time move in 0x17B130's wrapper did nothing ("time X -> X": both times equal there,
  the update keeps its own) and is gone. Now vr_ally_arms.cpp's 0x1801B0 wrapper (FastMelee) scales the update's time
  step (its first argument) kMeleeFast 4x for the player's controller while its gun is in states 0x1B..0x1D, so the
  clip's events in each longer step (the hit, the sound) fire as the game fires them. Headset run (dev_automelee,
  dev_autofire, dev_fakehands): state 1C (the wind-up to the hit) 30 ms, was 162 ms; PST shots "x0.15" one-handed.

## 2026-12-04 night: shotgun reload fixes, Walther glass
- User's run (black.log 21:58, pulled to the scratchpad): the log had "pumped on a live round: thrown out" 9 times,
  most within 0.6 s of a shot: the shot waits up to kCycleWait (700 ms) to see the game's own pump (VrGameCycledMs)
  before the chamber counts as spent, and a quick hand pump in that time threw out a live shell. Now a pump with
  shot_ms pending takes the chamber as spent ("pumped right after a shot: its case out"). Others came with no shot
  (the gun full): a pump nobody needs now starts at kPumpLiveSpeed 1.0 m/s (was 0.5), and a locked-on pump moves only
  past kPumpSlack 1.5 cm back (user: slippery after reloading).
- Partial loads worked in that log (SHG 3 -> 6 at 262 s, 4 -> 6 at 189 s); RM1 started with 8 and was loaded to 6.
  A grip in the shell zone that takes none now logs why ("no shell taken: clip, waiting of size ...").
- The off hand's pose after loading (palm down, curled, the gun on it, slow to come back): WorkedGun's snapshot of the
  arms was refreshed with the free off hand (holding the shell) and put back on the pump while the root swayed. The
  left hand's part of it is no longer refreshed while the hand is free (vr_gun.cpp, left_have).
- Remington's loading point 9 cm up (mid y 0.082 -> 0.172, user: 3-4 in too low).
- Walther glass: radius 4.4 -> 1.3 cm (user: 70% smaller). With the eyepiece under 4 cm before the eye (or behind it,
  the stock on the shoulder) the glass was not drawn; now it's taken on down the scope's line to 4 cm, and the
  off-axis dark is measured from there ("vr scope: eyepiece ... before the eye's plane", first 3).
- Built, not installed (user).

## 2026-12-04 late: M203 and silencer, rifles on the reticle, builds on the PC
- User's run (black.log 22:15): every "vr silencer: gripped: the game's detach" (499.8, 529.5, 535.6, 544.5,
  556.7 s) came as the off hand shut the M203's tube by the muzzle (B203 pumped within 0.2 s), each a 3 s 0x18/0x1A
  animation (busy 13), and the flag stayed on after each (the next grip detached again, never attached). Now the
  silencer's grips are left alone while the off hand is on the gun, at an open or held launcher tube, or holding a
  round (and 1 s after: VrOffHandBusy, vr_reload.cpp g_hand_busy_ms); and once the game's attach or detach is done,
  its flag is set as asked if it isn't ("the game's detach left it on: set").
- 561.8 s: an M203 grenade ("grenade made: side 3 from 001E2D2B") with the rifle fired just before; then the clip
  FP_bns_S_050, first seen. The off hand's trigger went to the game as its raw value while gripping a loaded M203: a
  resting finger could fire it. Now it's a press past 60% (let go under 40%), xr.cpp.
- Rifles a few degrees right of the reticle at range (user): the shot ran down the camera's axes turned onto the
  hand (VrGunAim), the reticle down the posed gun's frame (g_scope_a). Every shot now takes the reticle's line
  (VrReticleWay) when it's within 25 deg of the hand's; "shot down the reticle's line, N deg off the hand's" (first 6).
- Not found: the M203 round drawn 6 in under the gun when loaded (user). The main pass, hand pass and drop pass all
  pose bone 96 / 126 as meant in reading; needs a look in the headset.
- Builds: test builds are now the full game built on the PC (no -Pondevice; the worktree's full cache 5s5x3n2j,
  generated from the main checkout, its config/game.toml differs only in comments) and installed over the headset's
  app (both debug-signed: its data stays). The on-device APK is still the release's.
- Every gun on its reticle (user, same night): VrReticleWay already took every gun's shots (pistols: the barrel as
  drawn; the rest: the posed gun's line); the Walther's went to its scope's crosshair always, now only with the
  eyepiece within 15 cm of an eye (VrScopeAtEye), down the barrel's reticle otherwise. Left as they were: the
  one-handed long guns' kOneHandSpread (no stock), and the reticle off (no line: the hand's axes).

## 2026-12-04 night: the M203's sound, its spent case, its grip; Remington, Walther glass
- The M16+M203 kept the M203's sound on rifle shots after a grenade (user; log 22:46: a grenade 0.6 s after a rifle
  shot, twice). The game's M203 reload (weapon +0xD8 = 2, busy C) ends at 0x1EF0D1 (its time up): 0x147FD0 (al 1,
  args [hud+0x12C4], [hud+0x358], [hud+0x35C], esi the hud = [[[0x2D0D60]+0xD3C8]+0x0C]) and the weapon's byte +0x10A
  cleared; the secondary fire sets +0x10A = 1 at 0x1EFE7D (then [esp+0x34] = 0xC). Ours zeroed +0xD8 at 2, so that
  end never ran: now weapons.cpp does both as it skips it (found reading the recompiled code; not run yet).
- The stray round (user's video 22:43, frames 3-6 s): the M203's spent-case mesh (white, black band, brass base),
  ~0.5 m under the gun, held there for seconds: drawn with bones not ours (the case's bone 126 is past the M16's
  skeleton). The extra mesh is now drawn only with posed bones (vulkan.cpp, moved).
- The M16+M203's gripping off hand rides the tube forward as it opens (-0.13 x VrSlide, the shift block).
- Remington's loading point another inch up (mid y 0.197). Walther glass back to 2.2 cm (user: too small).

## 2026-12-04 night: the rifles' scatter is ours
- The M16 still a little right at range (user). The last run's log had the reticle's line 0.00 deg off the hand's
  (the shot and reticle agree), so the drift was the game's scatter: its own recoil walk in sustained fire, which
  the running mean (lean) didn't take off. The long rifles (AK, G36C, M16, M16+M203, M249: IsLongRifle) now take
  none of it: down the reticle's line, plus a cone of ours by the shot's place in a quick string (kStringGap 0.3 s):
  1st none, 2nd-3rd within kBurstCone 0.15 deg, 4th on within kAutoCone 0.45 deg, even round the line. By how the
  player fires, not the mode set (user). "shot N of a string, within D deg" (first 30). Kept: the one-handed
  kOneHandSpread with no stock.

### 2026-12-06: spent cases from the gun in the hand
- User (TODO, 2026-12-01): cases came out of one place by the head. Found reading: the guns' anim trigger handler
  (0x1E8A4C/0x1E8A6A, two trigger hashes, the "Shell Eject" pair, push 0/1) calls FUN_00162FE0 (ecx the case pool
  [0x2D1990]+0x506D0, args the shooter, its weapon's data, the flag). It copies a locator matrix of the flat gun
  ([[shooter+0x328]+0x50]+0x48, 0x5655C0 when none) and fills the first free of 14 slots (pool+0x30, 0x80 each):
  +0 active, +0x10..+0x30 axes, +0x40 place (backed one frame along the velocity), +0x50 velocity (per second; its
  sideways from the gun's forward and world up, its sizes from the weapon data +0x5C..+0x64, x [0x295C6C] with the
  flag), +0x60 spin, +0x70 life, +0x74 shooter, +0x78, +0x7C. Drawn by FUN_00173650 from the frame (0x1EEAA5).
- Fix (hooks.cpp ShellEject, [[hook]] 0x1636A0, after the slot is filled: ebx the slot, [ebp+8] the shooter): the
  player's case's axes and place go through VrGunMap (flat gun → hand), its velocity is turned the same way (so the
  gun's roll turns the throw) plus the gun hand's own velocity (VrHandWorld). Partners' cases untouched. Log:
  "vr gun: <code> spent case out of its port, moved <m> to the hand, <m/s>" (first 12). Built, installed, not run.
- Each gun's port is the game's own locator: a gun whose port is modelled on the left (TODO "ejection ports on the
  wrong side") still throws left until that's done.

### 2026-12-06: the restart after an update, seen
- The v0.5.6 headset build updated to v0.5.7 by its Update (logcat, 13:02:22): UpdatedReceiver's own start of
  BuildActivity was `BAL_BLOCK` ("Background activity launch blocked", proc state FOREGROUND_SERVICE), its BuildService
  start allowed (PACKAGE_REPLACED); the launcher still came up 50 ms later, `BAL_ALLOW_PENDING_INTENT` from uid 1000
  (the install session's status PendingIntent to BuildActivity), and at 13:08 counted down into the game. So the
  launcher's return rests on that PendingIntent, not the receiver's start. "The launcher didn't open" before: the
  headset had the PC build (no launcher; its update notice points at the PC Builder).

### 2026-12-06: the M203 fired silent; a picked-up AK took no silencer
- M203 (user: no sound when it fires). The bank bg1_bns.db has no launch sample (bg1_bnsLF, bg1_m16sLF, M16Cock0,
  M16Ld0/1, M16UnLd0, FireSelect, Grdlch-Ld0), so the shot's sound is picked from the "fired" byte +0x10A (set at
  0x1EFE7D on the secondary fire; read at 0x1ECAFB / 0x1ECFA0) after the tick: v0.5.6 cleared it in the same tick the
  game asked for its reload (anim 2, skipped), so the launch went silent. Now the clear (and the hud's 0x147FD0) waits
  0.45 s (weapons.cpp g_m203_clear_w). Log: "BNS's m203 fired byte cleared after its shot's sound".
- AK silencer (user: picked one up, gripped the barrel's end, nothing). The log has no "vr silencer" line with AK1:
  ownership was by gun type, and only the Glock's had been on. Now any silencer had (a type's been on, or a level's
  suppressor pickup taken: 0x1BED90 with pickup+0x140 == 4, VrSilencerPicked) lets every gun that takes one have it
  put on. A grip at the barrel's end with none had logs "no silencer picked up yet".

### 2026-12-06 later: cases from the port; the M203's after-fire; silencers per gun again
- Cases (user: none seen coming out, they're on the ground; M16, AK, Glock). The log's "moved 8.96 / 16.05 / 2.43 m to
  the hand": the game's "Shell Eject" locator (the flat gun's, [[shooter+0x328]+0x50]+0x48) isn't by the head in vr,
  so mapping it with VrGunMap threw them metres off. Now vr_gun.cpp VrShellPort: the port from the gun as drawn
  (VrGunLocal: the grip kGrips back/down from the muzzle; the port ahead/up of it by kind: pistol 3/7.5 cm, smg
  6/7.5, shotgun 9/6, rifle 7/7.5; 1.5 cm right), out right 0.85, up 0.45, back 0.25 at the game's speed (1.5-3.5
  m/s) plus the hand's. Revolvers left alone. Log: "spent case out of its port, N m from the eye".
- The round under the M16+M203 (user's video 2026-12-04 22:43, 2-4 s: a white case with a dark band and brass base
  rolling on the floor under the gun): the game's own spent M203 case from that same casing system. Cases spawned
  while the inventory is busy 0xC (the M203's fire) are dropped (slot +0 = 0); ours leaves the opened tube.
- The M203's fire animation (busy 0xC, clip FP_bns_S_126, 2.8 s after each grenade, user): 0.2 s after the shot,
  busy and the anim go to 0 (weapons.cpp g_m203_busy_at); the fired byte still clears at 0.45 s.
- The tube after a shot (user: slippery): pump_need locks the hand on the tube at once and it followed every move;
  now kTubeSlack 3 cm before it moves at all, and it opens only on the pump's shove (7 cm at 0.5 m/s), as before.
- Silencers per gun type again (user: a silencer is for its gun, or the one you start with): owned when on, or a
  suppressor pickup's type (pickup +0x148, logged against the held gun's: "picked up for type N (the gun in hand's
  M)" to confirm the field). A grip with none for that type logs "no silencer for this gun (type N)".

### 2026-12-06 later still: why that round of fixes missed (user: none fixed)
- The build ran (its "spent case out of its port" lines), but:
  - cases: "0.14 m from the eye": VrGunLocal is the room's local space and VrLocalToWorld takes the head-relative kind,
    so the port landed at the face. Now VrShellPort works from the gun hand's own axes in the world (VrHandAxesWorld,
    VrHandFrameWorld's way with the controller's right too).
  - the M203's after-fire and fired byte: their log lines were LOG_FIRST, which writes at Info: not in black.log, so
    whether they ran isn't known. Now LOGR, with the busy value seen at 0.2 s; and the fire clip FP_bns_S_126 is run
    to its end as it starts (SkipInspection: its player's time to its length), whatever busy does.
  - the tube: 3 cm of slack still let it slide; now it doesn't move at all until the shove has opened it.
  - the round under the gun: not the casing system. The log: "magazine bone 96 of mesh 6966: 131 vertices, middle
    0.001 -0.239 0.029": GrenadeShell 96 carries the game's own grenade, at rest 24 cm under the gun, put "in the
    barrel" with ours each time 96 was posed so. Ours is on bone 123 now (kM203RoundBone, taking 96's pose after
    every posing: M203Bones in VrPoseGun and VrHandMag); 96 collapsed. (NOTES' "GrenadeShell 96 has no mesh" was wrong.)

### 2026-12-06 night: the case pool's frame; ports from the models; the tube shut at once
- Read: a case slot's +0x74 is its shooter. FUN_0016BAA0 (the pool's step) takes +0x40/+0x50 through 0x1C6060's
  matrix of the shooter (0x12600 the point, 0x12450 back), and FUN_00173650 draws it the same way (0x1C6060, then
  0x14DE0 the slot's matrix by it); with +0x74 0 both use the identity. So a flying case is in its shooter's frame:
  why the world positions of the last two tries landed metres off or out of sight (log: 0.48 m from the eye, none
  seen). Now ShellEject writes the case in the world and +0x74 = 0.
- Ports (vr_gun.cpp PortOf/NotePort/VrShellPort): each gun's port and way in its model, on BarrelRoot, noted as drawn
  (VrPoseGun) in the gun hand's axes and put in the world from that hand on the game thread (VrHandAxesWorld). AK
  +x (the left, as modelled, with its carrier), M16/M203 the dust cover (bone 90, -x), Beretta/Glock out of the
  slide's top, P90 down behind the grip, M249 our right side's port cover, the rest the receiver's right side.
  The game's M203 case (busy 0xC, or a kind of case other than the rifle's last) dropped. Log: "spent case out of
  its port (kind K), N m from the eye, M m from the gun hand".
- The M203's tube opened and shut in the same tick ("pump open" then "pumped" 1 ms later, every try): the shut test
  read the tube's pull of 0 (held still till opened); pull is 1 the tick it opens now.
- The after-fire clip: run to its end (log "fire clip run to its end (1 of 169)"; busy 0 by 0.2 s).

### 2026-12-06 night: tested in the headset (dev hands), and the hook moved
- The real reason no case was ever seen: ShellEject's hook at 0x1636A0 ran before the spawn's own last stores
  (0x1636A6 +0x74 the shooter, 0x1636B5 +0x78 the kind, 0x1636BE +0x7C), so +0x74 = 0 was undone every time and the
  world place was read in the shooter's frame (log: "shooter 816AF1B0" right after it was set 0; "kind 0" stale).
  [[hook]] now at 0x1636C1 (after them; also where the spawn jumps with no free slot, ebx 0: skipped).
- Tested (dev_autostart, dev_mission 0, dev_fakehands, dev_firehold, dev_give, then the M203 with dev_lefton,
  dev_shells, dev_altfire 300; screenrecord on the headset, frames read here):
  - cases: "shooter 00000000", kind 4, 0.44-0.62 m from the eye at the port, falling 1.5 m in 0.5 s (ShellTrackTick's
    "case +N ms" lines, the first three of a run); the M16 held side on (dev_fakehands_right): brass cases seen leaving
    the receiver by the carry handle and flying up and back, frame by frame.
  - VrHandAxesWorld no longer needs xr::Hands (HandInCamera has the pose, dev hands' too): with the controllers asleep
    it had failed ("no port drawn").
  - M203, three cycles: fired, "fire clip run to its end (1 of 169)", busy 0 by 0.2 s, the tube held; opened ("pump
    open", no instant "pumped"), the grenade in, shut ("pumped, clip 1"), fired again. No round under the gun in a
    12 s recording across a cycle. The game's own M203 case never spawned (its trigger was in the skipped clip).
- Fixed after (launchers kept out of the level-start load; not run): at the level's start (the first ~18 s) a held M203 trigger fired twice 35 ms apart: the first
  shot emptied it and the level-start load ("B203 empty at the level's start: loaded 1") refilled it under the held
  trigger (dev_altfire holds 300 ms).

### 2026-12-06 night: landed cases kept their kind; shotgun cases on the pump (built, not run: the user tests)
- Landing (user: the AK's cases became shotgun shells on the ground, the shotgun's AK cases; the pistol's right):
  FUN_0016BAA0 hands a landed case to FUN_00162F20 (stdcall: pool, slot, matrix; eax the ground cell), which files it
  in the cell's store (kind - 1) / 2 (cell +0xC10/+0xC13 counts, 32 each); FUN_00173650's second loop draws store g
  with the pool's model +0x37B4 + 8g, while a flying case's is +0x37B0 + 4 x kind. So kinds 2/4 land as 1/3's model.
  hooks.cpp sub_00162F20: ours (shooter 0) go to the store drawn with the very model they flew with (pointers
  compared; kind set to 2g + 1), or aren't kept if no store has it. Log: "landed: kept as kind N" / "not kept".
- Shotguns (user: a case only when pumped by hand): ShellEject holds the shot's case (slot freed, the spawn's
  arguments kept); vr_reload.cpp's pump opening calls VrShotgunCaseOut (spent, or a live shell thrown out) and
  ShellCaseTick (the weapons' tick) calls the game's spawn 0x162FE0 itself (ecx the pool), which ShellEject then puts
  at the port. The SPAS in our semi-auto throws its case at the shot (VrShotgunSemi).

### 2026-12-06 night: the grenade launcher held along its tube; the Walther's off hand looked into
- GRL gripped (user: held like a pistol grip): vr_gun.cpp grl_tube: the AK's fore-end turn (kAkInGun, B = F R Q F)
  with the palm left where the game's hand had it (then moved back kLauncherOffBack as before). Built, not run.
- Walther off hand (user: "rotated a few degrees to the left", wrong again): every "walther off hand drawn" log since
  the M16 hold went in (2026-12-02 22:43, the build the user confirmed) through today reads the same: palm 0.04 0.99
  0.11, thumb side -0.55 0.12 -0.82, fingers 0.91 0.01 -0.41 in the gun's axes. The hand bone hasn't turned; since then
  only its fingers changed (v0.5.5: FindFingers' order, LayOddFinger for the middle finger) and the arms' elbow ways.
  Gunstock off in the user's settings. Asked the user which hand and which way.
- The user: the fore-end hand. Turned back 6 deg to the right about the gun's up (kWaltherHandTurn, vr_gun.cpp:
  M = F R Rq Rᵀ F before the hand's turn, the palm kept at the fore-grip): the log should read its fingers about
  0.95 0.0 -0.31 (18 deg toward the muzzle, was 24). Built, not run.
- User: the Walther's hand perfect again (the 6 deg turn kept). The GRL's gripping hand sat a few inches behind its
  trigger (user's video 22:36, 10 s, side on): kLauncherOffBack 0.305 -> 0.155 (15 cm forward, in front of the
  trigger on the tube); its grab zone moves with it. Built, not run.
- GRL again (user's video 22:47, 11 s and 19 s side on; the free hand pointing at the tube's back, 5-16 s): at 0.155
  back the hand sat on the pistol grip under the trigger, the game's front-grip height. Now (grl_tube) its palm is
  placed from the model: along the barrel the game's palm back kGrlTubeBack 0.065 (9 cm further forward), across and
  up on the tube's line (y 0.018 on root 105) less kGrlUnderTube 0.035 (the palm under it); the grab point is that
  spot too, free or gripped. kLauncherOffBack gone. Built, not run.
- GRL, the user's video 22:53 (grip point right, drawn wrong): the log's grips were "along -13.1 .. -20.8" cm, along
  + toward the player: the real hand took the tube 13-17 cm toward the muzzle from the drawn spot (the zone reaches
  forward, kLauncherGrabAhead, so it took). Now the drawn hand goes where the hand took it: LeftHold stores the take's
  along (g_grl_take_fwd, + to the muzzle, -10..+25 cm) and grl_tube adds it to the tube spot. The grab spot no longer
  follows the drawn palm (that would have crept with each take). Log: "grenade launcher taken N cm along the tube
  from its grab spot: drawn there". Built, not run.

### 2026-12-07: the grenade launcher's reload, the hand on its tube
- The run of 2026-12-06 22:53 worked the reload in steps (shot, "GRL pump open" on the shove, "shell in", "GRL
  pumped, clip 1" pulled shut); the hand stayed put. vr_gun.cpp: the gripping hand (grl_tube) and the grab spot (the
  GRL block before it) both ride the tube, kGrlTubeTravel 0.13 (kGrl's travel) x VrSlide: open, the hand is 13 cm
  forward with it; let go open, the grab spot is there (the take's offset measured from it), and pulling shut carries
  the hand back. Built, not installed (the user was testing).
- RPG (user 2026-12-07): the off hand's zone 2.5 cm further toward the rocket end (LeftHold shorter, kRpgGrabAhead);
  the rocket's zone (vr_reload.cpp NearLeftShoulder) a stretch on top of the left shoulder, 14 to 30 cm out of the
  head's middle, 15 cm under the eyes, 3 cm back, reach 12 cm (was a 14 cm ball 22 cm out, 8 under). Installed with
  the GRL tube ride.

### 2026-12-07: low fps in a big fight; the open tube steady
- The run of 22:18 (black.log), 466-511 s: 144-218 frames in 5 s (29-44 fps of 72), "waited 0.0 ms a frame" (no
  headroom: the app late, not the headset), 100-146 gaps over 21 ms each 5 s. Draws per frame about 3x a quiet
  stretch (stereo: ~960k world draws a window, effects 70-90k, against ~400k / 40k; 3000 a frame against 1050);
  the big 1972x1479 passes a frame the same (~12-14: the game's targets 197x99, 247x185, 493x370 between them).
  So the cost is the fight's draws and their pixels (smoke, fire, sparks: alpha over the whole eye target, twice),
  on top of the passes' load/store a frame. The user's settings: render_percent 67, dynamic_resolution false.
- Fix: the base port's dynamic resolution (native/dynamic_resolution.cpp) on in vr by a new VR SETTINGS row
  (GRAPHICS > IN HEAVY FIGHTS: LOWER RESOLUTION (NOW N%) / KEEP RESOLUTION; vr_dynamic_res, default on): aiming at
  the headset's own rate (xr::DisplayHz, from xrWaitFrame's display period), never above RENDER RESOLUTION, down to
  dynamic_min_percent (40). A second under 92% of the rate drops it at once by what it takes; 5 s held at 98% steps
  it back up. Each change remakes the targets (a hitch, at most once a second). Not run.
- Next if still short: the passes' load/store (a pass kept open across the game's small targets where it can), and
  the effects' fill (their own lower-resolution target).
- The open tube (GRL, and the M16+M203's: both tubes): after the shove opens it, g_slide stays 1 till the hand's
  pulled it back past half its travel, then follows (pull x 2); the shut at a quarter as before. The GRL's hand rides it.

### 2026-12-07: icons on the body
- The user's pictures (S:mmoicon.png 200x200 black, S:\grenadeicon.png 512x512 grey): made black and 256x256 with
  ffmpeg (colorchannelmixer to 0, alpha kept) into app/src/main/assets/vr/ammo.png, grenade.png. vulkan.cpp
  UploadIcons (as UploadSkin: SDL_LoadPNG from the assets, an imgui texture) once in stereo; vr_icons.cpp draws each
  into the screen swapchain's strip (xr::kIconX, kIconY 600, 240 square: a faint light disc behind the black picture)
  in the card's pass, and places them (VrIconsWanted, before the pass): ammo 12 cm ahead of the head, 32 cm down (the
  chest zone's front, NearChest); grenade 22 cm right, 70 cm down (55 crouched: AtWaist's hip). 6 cm across, x1.3
  while the hand that takes it is in its zone (VrAmmoZone / VrGrenadeZone, the zones' own tests), eased. xr.cpp
  SetIcons and quads turned to the head (yaw and tilt) under the tags. Layers have no depth: an icon shows over the
  hand that reaches it. Not run.

### 2026-12-07 later: SPAS grip after shells, shotgun reticle, gentler dynamic resolution, icon tweaks
- SPAS (user's video 22:52, 11.5 s; log 236.5 "SHG pumped, clip 5"): the left forearm under the gun, palm down, the
  gun on it, for seconds: the game's left hand still in its loading pose after the shells, and WorkedGun's snapshot
  (outside a cycle) copied it as the grip. Now for kShellSettleMs 4 s after the off hand last held a round
  (VrSinceHandBusyMs) a shotgun's gripping hand keeps its last good snapshot and is drawn from it.
- Shotgun reticle off the barrel (user: the shots right, the reticle not the barrel): shotguns take the pistols' way,
  the barrel as drawn (VrReticleTick); the shots follow the reticle (VrAimShot).
- Dynamic resolution in vr (user: at 40% it looked terrible): floor 80% of RENDER RESOLUTION rounded up to 5 (67 ->
  55), a 5% step a second down; the row renamed DYNAMIC RESOLUTION: ON (NOW N%) / OFF.
- Icons: the disc behind them alpha 70 -> 40; the ammo icon 9.5 cm ahead of the head (was 12: an inch nearer).

### 2026-12-08: the eyes in turns (TODO 38, 48), from Black-VR
- Black-VR (Bassquake, MIT, forked from black-android): its xr.cpp draws one eye a frame (g_eye ^= 1 at each frame's
  views), each eye's picture shown from the views it was drawn with, the headset's reprojection between; also its
  dynamic resolution on by default (min 70%, target the refresh) and GPU timestamps in the log. Our double replay
  draws every batch twice a frame.
- Ours (EYES DRAWN, vr_alt_eyes: 0 BOTH EVERY FRAME, 1 IN TURNS WHEN HEAVY default, 2 ALWAYS IN TURNS):
  render_thread.cpp Run: at a frame's first batch stereo::AltEye() picks the eye (-1 both; kept to its present); its
  batches run once as the flat game's (kMono: the left state, read-backs, the present) into that eye's targets
  (BeginEye swaps them, so each eye keeps its own). vulkan.cpp Present draws and submits that eye's swapchain alone
  (alt_frame_), xr::SetEyesDrawn tells EndFrame, whose projection views keep each eye's last drawn views
  (g_shown_views) for the eye not drawn; then the next frame's eye flips. Back to both: states_[1] = states_[0].
  Not with a scope up (its third replay follows the right eye's).
- The switch (dynamic_resolution.cpp, each second's measure): on when a second falls under 92% of the rate with the
  resolution at its floor (not within 4 s of leaving); off once the headset waited over 55% of each frame for 3 s in a
  row (xr::TakeWaitShare: twice the work then fits). Log "dynres: the eyes in turns / both every frame (..)".
  Built, installed, not run.

### 2026-12-08: the AK's rounds like the user's photo; none over a held magazine
- Held (the off hand's pass, VrHandMag) the rounds' bone 87 had the magazine's pose, unsunk: they stood 1.4-2.6 cm
  over its lips. Now SetMag's sink (RoundsSink 0.071) there too, and in a dropped AK magazine (VrDropBones).
- Ours (vr_gun.cpp MakeAkRounds): the photo (a 7.62x39 round, 534x374, white ground) read in the scratchpad's
  unwrap.py: its axis by the silhouette's principal axis (-9.7 deg), 529 px long, 5.11 x its widest diameter; the
  outline's half width at 29 stations, rim's back to tip (kAkRoundProfile; the extractor groove put in at 4.5-6.2%),
  and the picture unwrapped round that axis (each texel: the photo at the axis point plus the half width x 0.92 x
  cos of its angle) into app/src/main/assets/vr/ak_round.png, 64 x 256 (BGRA in vulkan.cpp own texture 3).
  Fitted to the game's rounds' box (MeasureMag on 87 in the gun's draw, once; logged "the AK's rounds ours: N
  across, L mm long, D mm round"), two side by side if the box is over 1.5 diameters wide, tip forward, on bone 123
  taking 87's pose (AkRoundBones, after VrPoseGun); 87 collapsed. The AK's extra mesh (StockOf) with own texture 3
  (VrExtraOwn). Built, installed, not run.

### 2026-12-08: the eyes in turns flashed the right eye
- The run of 15:14: in turns from 45.8 s ("60 fps of 72, waited 0%, 55%"), then "the theater screen placed ahead of
  the head" every 28 ms: every other frame (the right eye's) had no world counted (vulkan.cpp counted world draws on
  the left eye's pass alone, frame_world_ at eye_ == 0) and went to the theater screen. Counted on the one eye's pass
  too now (alt_frame_). In turns, 358-360 frames in 5 s at 55% (it held 72); it never went back to both (the wait
  40% of a frame, under the 55% that asks for). Rebuilt, installed, not run.
- User's video (later): out of the gun the new rounds deep in the magazine, and changing look as it went in (the hand's
  pass drew the game's own, sunk 7.1 cm). Now kAkRoundsSink 0.012 (right on the lips) wherever it's out (SetMag,
  drops), and ours on the held magazine too (AkRoundBones in VrHandMag; VrStockShell true for the AK, so the hand pass
  draws the extra mesh). A dropped magazine still shows the game's rounds (its copy is the game's triangles).

### 2026-12-08: screen shake, the AK's rounds lower and darker, dropped magazines with them
- Screen shake (user: odd with the eyes in turns; 10-13% less; an option to turn it off). The player's own view never
  shook (dev_camlog, 2026-11-27); the shake is in the render camera. Now hooks.cpp passes the player's camera rows
  (+0xD0: left, up, at, the eye) in transform slot 5 as the world's lists begin (d3d::VrViewUsed), and vulkan.cpp
  ShakeCorrection takes C = Vg^-1 Vp (the render view, slot 2, against the player's, as it is or x mirrored: the nearer)
  and puts it, blended from identity by 12% (or all, SCREEN SHAKE OFF), into the eye matrix of every world draw (not
  the gun's). A gap over 20 deg or 1.5 m is a scripted camera: left. A shake seen (over 0.09 deg or 4 mm) keeps the
  eyes both for 0.7 s (stereo::AltEye), so in turns both eyes shake alike. Log "vr shake: the game's camera off the
  player's by N deg, M m" (first 40, twice a second at most). COMFORT > SCREEN SHAKE: ON (A LITTLE LESS) / OFF
  (vr_screen_shake). Not run: whether the render view and the player's agree when nothing shakes is the log's to tell.
- AK rounds: kAkRoundsSink 0.025 (half an inch lower, into the magazine's top); the bullet a darker copper (the
  texture's rows from the brass's end, found by green over blue under 1.24 at row 172 of 256, recoloured by
  brightness: 0.78 / 0.46 / 0.32). Dropped AK magazines draw ours (VrDropAkRounds in the drop pass, bone 123 set by
  VrDropBones, the game's 87 collapsed there).

## 2026-12-08: empty AK magazines, explosions in both eyes

- Rounds per magazine (vr_reload.cpp): g_drop_rounds = clip + pending at an eject or a knock-out (before zeroing),
  g_hand_mag_rounds = min(size, reserve) for a fresh one from the chest, clip + pending for one pulled out by hand.
  vr_gun.cpp: Drop::rounds from the one that applies at StartDrop; 0 collapses 87 and our 123 (AkRoundsGone) in the
  hand pass, the seating pose and the drop, and VrDropAkRounds skips it. In the gun, VrGunEmpty already collapsed 87.
- Explosions (vulkan.cpp): effect draws (outside the lists, through their projection) counted per frame on the eye
  drawn; over max(40, 1.8 x their running average + 12) is a burst: gpu::g_burst_ms, and stereo::AltEye draws both
  eyes for 1.5 s after (the shake hold lengthened to 1.5 s too). Logged `stereo: effect burst N draws`. Thresholds
  are a guess: check the log's numbers against a grenade.
- The M67 (vr_gun.cpp): drawn at kM67Scale 1.3 (held and in the world, one mesh); its texture's alpha is the guns'
  shine (255 everywhere read as chrome): body 18, fuze 120, spoon and ring 190. Held 2.5 cm to the controller's
  left (kM67Palm), into the palm.
- M67 again: kM67Scale 1.2; its printing laid right to left in u (it read mirrored); the gun hand's curl on it 0.35-0.5
  (0.55-0.65 closed through the bigger ball).
- The AK's gun hand (GripDonor, vr_gun.cpp): its game pose's fingers splayed. The M16's (else G36's) right finger
  bones' turns from the hand bone (18) recorded while held, saved to files/vr_grip_right.bin, and laid on the AK's at
  its own joints before CurlFingers (held: closed = that pose). One skeleton in every gun (kRig), so the turns carry.

## 2026-12-08: silver guns' reload, the game's rack grip

- Black Ops' silver guns (world +0x5CB1, unlimited ammo): 0x1DEE54 gives their ammo record the silver kind
  (3E9D8000:5446129C) while the weapon's own data (+0xEC) keeps its kind. Of the two reload starts, 0x1EF4D7 reads the
  reserve at [+0xFC] + [[+0xF4]+8]+0x64 (ours hidden), FUN_001BB340 at 0x1BB35E reads it at [[+0xEC]+0x64]: not
  hidden with the silver ones. VrHideReserve3 hides that word too; and a reload state (4, or 5 from FUN_001BB340) the
  game reaches on the player's hand-reloaded gun anyway is set back at once and logged. Not seen in a log (the user's
  Black Ops run had rotated out): the cause is read from the code.
- The game's rack grip (vr_gun.cpp, RackGrip): the gun draw notes its raw rack part and root (NoteRackRaw) and the
  part as drawn; the arms draw, raw, takes the left hand (hand..finger_hi, every 3rd) relative to the part whenever
  the game's animation has the part 1.2 cm or more off the root and still (under 6 mm a frame), its palm the nearest
  yet (under 9 cm). Saved to files/vr_rackgrips.bin, silver codes sharing their twins'. While VrRackHeld (not the
  shotguns) and free: those bones laid on the drawn part, left_delta identity (the hand rides the part).
- Grips learned from the game's own reloads (2026-12-08, the user's go-ahead to drive the headset): LearnGrips
  (vr_gun.cpp) pairs the gun draw's raw parts (NoteGunRaw: root, rack part, magazine from kParts via VrPartsOf, the
  magnum's hammer 114) with the arms draw's raw left hand (NoteArmsRaw) when both are of one frame (within 3 ms):
  ":rack" (part 1.2 cm+ off the root, palm under 9 cm), ":mag" (2 cm+ off, under 12 cm), the nearest kept;
  ":hammer" the magnum's largest turn from root 111. files/vr_grips.bin (16-byte key, RackGrip). LayGrip lays the
  left hand on the drawn part (g_drawn_rack from the gun draw, g_drawn_mag from VrHandMag and the seating pose) while
  VrRackHeld / VrMagInHand, free, not shells or launchers; HammerCocked holds 114 at the learned turn.
- The run: dev_autostart, dev_fakehands, dev_autofire, dev_dumpreload (dev_give now holds each gun 20 s with it),
  dev_give_ AK1 PST GK1 ASR M16 BNS MP1 P90 SMG SM3 SNR HVY MGN (the silver twins share). Learned, palm to part:
  AK1 mag 4.3 rack 4.3; ASR 3.4 / 2.2; BNS and M16 4.7-5.1 / 5.5; GK1 6.6 / 4.4; HVY 7.8 / 7.4; MP1 5.6 / 8.6;
  P90 3.8 / 6.1; PST 3.5 / 2.9; SM3 8.7 / 6.6; SMG mag 5.2 (no rack in its reload); SNR 6.1 / 5.3; MGN loader 6.9,
  hammer 43 deg. A copy in out/pc/vr_grips.bin (gitignored: derived from the game, never in git). The markers are
  removed; vr_grip_right.bin (the AK's trigger hand, from the G36 in the run) went with them: held again from an
  M16 or G36.
- Other players: the magazine grips need the game's reloads, which play only with the hold-off off; a learn run (or
  an option for one) is needed before a release can carry this.

## 2026-12-08: the guns' animations on the disc (for learning grips without running the game)

- Each gun's clips are in its own `.db` (/levels/level_NN/fpguns/bg1_<gun>.db). bg1_ak1.db (level_01, 792567 bytes):
  a section at 0x87F80 (first word 0x21980, its size; offsets below from it). +0x40: 17 clip records' offsets
  (0xF0, 0x160, ...); +0x90: the leaves' data blocks (0xC50 .. 0x20DB0); names at the records (FP_AK_S_001, 050,
  100-105, 110-113, 125, 173, 190, 300, 501). A record is the runtime's node tree (SkipInspection): 0x102 a sequence
  (+4 -1.0f, children's offsets from +0x10), 0x01xx0016 a leaf (+4 -1.0f, +8 its record: the data block's offset,
  then 0, its length in frames as a float, 2.0f: FP_AK_S_103 40, _102 96, _001 61).
- The data blocks are packed, not floats: a header (0x3509A708, 7, ..., a further offset), then a stream of tags
  (0x7F00xxyy words) and byte deltas with a few raw floats between. The decoder wasn't found yet: 0x9D2FC and
  0xE6432 (the first two `cmp al, 0x7F` sites) are text routines. Next: the leaf evaluator reached from the
  controller's update (FUN_0017B130 calls 0x91E00 / 0x92B60 / 0x91E70, the animation library at 0x9xxxx).

## 2026-12-09: the animations decoded from the disc (grips with no game run)

User: option 1, a silent step after the compile, with a clean way back. Revert: `out/revert/pre-animdecode.patch` is
the tree before (gitignored); the work itself is three pieces: `ondevice/game/java/.../GripExtractor.java` (new),
its call after the link in `GameBuilder.work()`, and `LoadDiscGrips` + the disc lookup in `FindGrip` (vr_gun.cpp).
`tools/animgrips.py` is the same in Python (the reference; `--check <learned.bin>` compares).
- **Clips** (each gun's .db, /levels/*/fpguns/bg1_<gun>.db): a section whose base is the first clip name less the
  u32 0x10 before it; +0 its size, +0x24 clip count, +0x28 their records' offsets, +0x2C data-block count, +0x30
  their offsets. A record: +0 name offset, +4 root node. Nodes: low byte 2 (or 8) a sequence (children from +0x10,
  count in byte 1), 0x16 a leaf (+8 its params: 0, length in 60 Hz frames, rate 2.0; +0x10 its data block). A data
  block: +0 a hash, +8 loop, +0x14 frames (30 Hz: the leaf's length / rate + 1), +0x1C kind (4 streamed, 3 baked),
  the stream from +0x30 to the next block (padded with '_', or not at all).
- **Stream** (FUN_000959A0, sizes FUN_00095850): per track a rotation record then a position record. A record: byte
  kind, u16 count (frames it covers), byte flags (0x7F). Kinds: 0 a float per frame; 1 segments (count children, each
  over its own count, sharing ends); 2-5 vec3 polynomials of degree 0-3 in the frame (highest first, Horner: 0x95750
  is a + b t); 6 a vec3 per frame; 7/8 base and scale vec3 then a u8/u16 triple per frame; 9 zero; 10-13 quaternion
  polynomials (0x957F0: four 24-bit floats in 12 bytes, each a float's top three bytes); 14 a quaternion per frame;
  15/16 base and scale quaternions then u8/u16 quads; 17 the identity. Between frames: lerp (vec3), the game's
  0x92C60 (quaternions; nlerp here); frame fraction under 0.01 snaps.
- **Skeleton** (in the .db): its block at the first name less the names table's first entry; +0x5C the bone count,
  +0x70 the inverse bind matrices (row-vector 4x4, their last column stored 0 not 1: set to 1, or every product
  drops a translation - the bug that cost the first runs), the names (24 bytes each) at +0xC20. Palette row = 3 x
  the name's place (the game's c rows). The +0xB70 table did not read as parents.
- **Tracks** are the bones level by level (breadth first), each parent's children together in its track's order;
  bones without a track drop out (the AK's Clip, Finger3_Tip_rt: the game leaves them zero). Within a parent the order
  isn't the names' (the wrist before the twist, the right fingers before the gun's root): each track is matched to the
  child whose bind offset from the parent equals its stored position (exact for every rigid bone; the moving ones,
  shoulders and the gun's root, by elimination). Parents from the names (arms, finger chains, the gun's parts under
  its *_Root, that under Wrist_rt). Checked on the AK and pistol against reload.bin (the game's own palettes,
  dev_dumpreload): every bone's local transform matches the game's within 0.3-3 degrees (blends between clips).
- **Grips** chosen per clip frame: a magazine 2 cm+ off the root (palm within 12 cm), a slide 1.2 cm+ (9 cm), held =
  the palm on the part steady within 6 mm and 6 degrees frame to frame; the longest run's middle. Against the grips
  learned on the headset (2026-12-08), where both took the same moment: the AK magazine 0.2 cm / 0 deg, the Uzi's
  and WA2000's 0.1 cm / 1 deg, the Glock's and MP5's slides under 1 cm. 22 grips (11 guns x magazine + slide); the
  M249 finds no steady hold and the magnum's streams (47 tracks on 44 bones: its loader and rounds) don't map: both
  keep the learned ones. Java and Python outputs are byte-identical; the Java step takes 0.3 s on the PC.
- Found on the way: GunRoot() is 75 for every gun but four, which on the pistols is a right finger, not their
  root (108): the headset learning's "moved off the root" was against that finger for them.

### 2026-12-09 later: magnum double action, no draw animation
- Magnum (user: double action, quick shots): vr_body.cpp MagnumTrigger, after VrControls in play: the right
  trigger's pull (from 8%) draws the hammer back, at 90% the game gets its press (255, held) and the hammer is down;
  under 45% it's ready again. The game sees 0 until the break. vr_gun.cpp HammerCocked poses bone 114 between its
  rest (the game's own, taken when under 1 deg from root 111) and the learned cocked turn ("MGN:hammer") by that
  amount (axis and angle of rest⁻¹·cocked, a part of it). Test event magnum_double_action.
- The draw on pickup or switch (user: its cocking kept the off hand from gripping at once): black-pc's notes (facts)
  name FP_<gun>_S_102 the draw (173 when empty; the pistol's 67 frames); our logs agree (FP_gk1_S_103 put away,
  FP_AK_S_001 then FP_AK_S_102 16 ms later at a switch). hooks.cpp SkipInspection now runs any player's _S_102 or
  _S_173 to its end as it starts, as the M203's fire clip ("weapons: FP_.._S_102 run to its end").
- Mission 1's start (user: A clearing the start message still dropped the pistol's magazine): VrLogicTick counts
  the logic's first tick as a resume too (g_logic_ms was 0, so the 600 ms after-pause window never opened), and
  vr_reload.cpp leaves any A in the level's first 2 s (LevelSeconds) to the game ("A in the level's first 2 s").
- Magnum speed loader (user: from the chest it showed one round or the last load's): VrHandMag set only bone 12
  (kMagnum's bullets) on the held loader, rounds 15..27 collapsed to its middle. Now all six (12..27) ride it, as
  many as VrHandMagRounds (min of six and the reserve). Going in (the revolver branch of the gun pose) the loader's
  drawn place is noted (g_drawn_mag), so the off hand keeps the game's learned "MGN:mag" grip on it all the way in
  (it let go before: that branch returned before the generic NoteDrawn). The path in is still ours, straight down
  the chambers' line: the magnum's reload clip isn't decoded (its 47 tracks don't map to its 44 bones).

### 2026-12-09: the M249's reload by hand on the game's animation
User: a grip point for the box, the top cover, the belt laid, the cover shut and the rack, each from the game's own
reload animation. Built, not run on the headset.
- **Skeleton** (bg1_hvy.db, 42 bones): 90 Heavy_Root, 93 Heavy_Case (the top cover, its origin at the hinge,
  mesh 0 0.110 0.173), 96 Heavy_Clip (the feed tray's part, a child of the case: its stored offset from it is the
  bind's, held at a fixed 29 deg in every clip), 99 Heavy_Magazine (the box), 102/105/108/111 Heavy_Bullet1..4 (the
  belt's rounds: children of the box, not the root; 4, not 10), 114 Heavy_Slide (the handle), left hand 15..60. With
  the generic parents (all on the root) the five tracks after the tips (Bullet2, 1, 3, 4, Clip: 41 tracks in all)
  went unmatched, which is why the box and rounds read as never held; with these parents all 41 match.
- **Clips**: FP_HVY_S_101 (143 frames at 30 Hz) is the reload, FP_HVY_S_102 the draw (it racks). Phases of _S_101,
  from the parts' motion: box down 15-20 (out 13 cm), hand away, cover up 42-54 (0 to 107 deg, the hand on its back
  at mesh ~0.02 0.13 0.03), the new box up into the gun 73-76, the belt's rounds lifted from the box onto the tray
  95-110 (4.4 cm up, the last at 85 deg on the way), cover down 117-122 (107 to 0), the hand back to the handguard
  132-142. _S_102: the handle back 6.8 cm at frame 47, forward by 52. The clip's own sound triggers (a time table
  before its strings at 0x10E60 of the section, 60 Hz times) agree: HvMgnULd0 at 15.5 (box out), HvMgnULd1 at 43
  (cover up), HvMgnLd0 at 76 (box in), weapon "reload" at 110.5 (rounds given), HvMgnULd1 at 121.5 (cover down).
- **Grips** (animgrips.py m249_of, GripExtractor.m249Of, byte-identical: sha256 7ff1fb4a..14ec20d3 both, the other
  guns' 22 entries unchanged): "HVY:mag" _S_101 frame 17 (palm 7.8 cm, box 7.3 cm out), "HVY:rack" _S_102 frame 47
  (7.4 cm): against the headset-learned ones 0.9 cm / 3 deg and 0.1 cm / 1 deg. "HVY:cover" frame 48, "HVY:coverdn"
  frame 119 (their dist the frame), "HVY:belt" frame 103 on round 108 (the round the palm moves least on; its dist
  that row). Poses for scrubbing, a frame's number in each bone slot: "HVY:cvup" frames 42..54 and "HVY:cvdn"
  122..117 (the cover from the root, both shut to open), "HVY:bt102".."bt111" 95..110 (each round from the box).
- **Runtime**: vr_reload.cpp M249Work (from VrReloadTick, before the rack's start; a grip it takes is its alone,
  and near its points g_near_rack keeps the fore-grip off). The off hand's grip within 5 cm of the cover's grip point
  (the game's palm on it, traced along the poses: vr_gun.cpp M249Parts sends them each gun draw, VrM249At) takes it;
  the cover's place is the point on that line nearest where the hand has moved it (scrubbed, not timed). Past 15%
  it's open: the rounds in the gun wait (g_pending), HvMgnULd1 plays (m249_cover_open). Let go under 35% it falls
  shut, over it swings open. Open fully, the belt's point (under the cover) takes the hand; it follows at half the
  hand's travel; at 97% it's laid (HvMgnLd0 past its first 0.4 s, m249_belt_laid); let go before, it drops back
  into the box. Pushed down under 2%: shut (HvMgnULd1, m249_cover_shut). A seated box's rounds always wait
  (g_pending), its belt in the box; the box out of the gun takes the belt with it. The rack feeds them only with the
  cover shut on a laid belt (M249Fed; else "racked with its cover open or the belt not laid"). Each M249's cover and
  belt are kept while put away, reset at a level's start (shut, laid).
- vr_gun.cpp M249Parts (VrPoseGun, after the gun's own pose): the cover on "cvup" or "cvdn" at its place (the clip
  96 carried by the same change), the rounds on "btNNN" from the box till laid (then the game's own, which has them
  laid: its idle and fire clips keep them at the bind), and g_drawn_cover / g_drawn_belt for the arms' draw, where
  M249Grip lays the game's "cover" / "coverdn" / "belt" grip on them (with rack_grip, as the rack's and box's).
- Unverified (needs the headset): the grip points' reach (5 cm) and where they sit for the user's hand; the cover's
  lerped poses between frames (12 deg apart at most); the belt's 2:1 travel; the sounds' choice (HvMgnULd1 twice as
  the game's triggers have it, the belt on HvMgnLd0's tail). The headset's vr_grips_disc.bin from the last on-headset
  build has none of the new keys (a PC-built APK doesn't run the step): without them the cover and belt stay the
  game's, the belt counts as laid, and a seated box's rounds wait for the rack alone. The new file:
  out/pc/vr_grips_disc.bin (gitignored), to go in the app's files folder, or the on-headset build's step again.
- The M249's belt on a box in the hand (user 2026-12-09): VrHandMag puts its four rounds (102..111) on the held box
  (99) at the disc's in-box poses ("HVY:bt102".. their first, frame 95), when the box has rounds (from the chest, or
  pulled loaded from the gun). Not on a dropped box (a drop draws every row on one pose). Needs the disc grips.

### 2026-12-09: ragdoll engine (test build)

- **What**: src/game/ragdoll.cpp/.h, our own verlet ragdoll (the xbe has none). 20 particles at the soldier's joints
  (bones 1 3 4 5 11 15 18 19-24 6 7 9 10 12 13 of the 25-bone skeleton in NOTES 2026-12-04, plus a head top made
  from the head), 54 distance constraints (rigid pelvis, chest and head blocks; ranges for the spine's bend and
  twist, the feet, the folds of elbows and knees; minimum distances keeping hands and knees out of the body), cone
  limits (spine on pelvis, neck on chest, hips, shoulders), hinges at elbows and knees (bent only the way they were
  at the death, else forward/back), gravity, damping, friction, sleep. 5 distance passes, the limits, 2 more.
  Bones back from particles: pelvis and chest frames from three points, every other segment swung from its parent
  onto its own line (no twist of its own); each bone kept where it sat in its segment at the death. Written in
  model space (the character's rows +0x70/+0x80/+0x90, feet +0xA0) into both halves of the pose's double buffer.
- **Hooks** (no recompile, calls added in existing wrappers): vr_ally_arms.cpp's 0x97410 wrapper (after the
  composition: a living character's flinch and its joints tracked for the death's velocity, a ragdoll's bones
  written over the death animation); cheats.cpp CheatTakeDamage (TakeDamage 0x1E74B0: the hit); coop_world.cpp's
  0x205C60 (the death's &dir and damage, when no TakeDamage came first), 0x1DA240 (to a corpse: the ragdoll starts
  after it), 0x1DA1A0 (let go: dropped), 0x1E7FF0 (the logic tick, after the characters' update: stepped and
  written; dt the world timer's +0x1C); coop_npcs.cpp's 0x1DF830 (blast); coop_shots.cpp's 0x1DB7B0 (the player's
  bullet: a ray-sphere test against ragdoll particles, the game's bullets don't hit corpses).
- **TakeDamage's arguments** (thiscall ecx the victim, ret 0x1C), from the bullet's hit 0x1D89E0 (its call at
  0x1D8B31, `call [edx+0x20]`; the characters' vtable 0x28C1E8, +0x20 TakeDamage, +0x2C the blast 0x1DF830, +0x48
  the melee 0x1DFA90): 1 the hit record (+0 the point, read movaps at 0x1E75E1; +0x24 the victim, +0x2C the part),
  2 &dir (the bullet's +0x80), 3 damage (float, after range falloff), 4 the part (byte), 5 the weapon type, 6 the
  attacker (weapon +0xF0), 7 a flag. Headset: the record's point lands 0.8-1.5 m over the victim's feet, the way a
  unit vector: both as read. Enemies' shots on allies: damage 26.
- **The blast** 0x1DF830 (thiscall, ret 0x1C): [esp+0xC] damage, [esp+0x10] &centre (the character's +0xA0 is
  taken from it at 0x1DF8B7); it runs for corpses too (its +0x384 check comes after), so bodies get each blast.
- **The line test** 0x1DAFF0 (as the reticle): flags 1 = the static world alone (bit 0 the BSP at world+0x49D8;
  0x6F the entities through 0x1CDDE0); result +0 the point, +0x10 taken as the normal where it is unit length and
  faces the ray (else the ray's reverse), +0x20 the fraction, +0x24 the entity.
- **World collision**: each particle a ground plane from a ray down (0.45 m over it to 4 m under), refreshed for
  particles never cast, moved 5 cm sideways since, or 0.5 s old, the most moved first; a plane counts within 0.45 m
  sideways of where it was cast, so a body going over a ledge drops as its particles get new rays. Sideways moves
  quicker than 1.8 m/s get a swept ray (walls, railings: what's over a railing goes over it). Budget 6 rays a
  frame for all bodies. The corpse's own place follows the pelvis by the game's teleport 0x1CCCA0 when the body is
  1 m away or 1.2 m below it (dev_ragdoll_nofollow off), so it isn't left (or culled) up on the ledge.
- **Start**: the death's velocity from the last two compositions (the torso's for all, limbs' swing over it kept to
  2 m/s, all to 6 m/s), plus the killing hit's push (a gaussian 0.25 m about the point, power by gun: pistol 1.6,
  SMGs 1.8, rifles 2.4, M249 and magnum 3, sniper 4.5, shotgun 1 a pellet; an AI attacker damage/40) and a blast's
  (7 m/s outward and up, less to 8 m). 12 bodies kept (the oldest given back to the game), 4 awake (the oldest put
  to sleep). Asleep: mean speed under 0.12 m/s for 0.8 s (or 15 s), then only written each frame.
- **Living**: a flinch, the bones under the nearest joint's part turned about it (neck 15, mid spine 5, lower spine
  2, shoulder 19/20, elbow 21/22, hip 3/4) along the shot, rising in 60 ms, gone at 300 ms, power x 0.11 rad (max
  0.55); the game's animation and AI untouched.
- **The test build**: gradle -Pragdoll sets the applicationId com.slimybirch.blackquest.ragdoll and the name
  "BlackQuest Ragdoll" (app/src/ragdoll/res over main's); no cmake argument (a new one is a new .cxx folder, every
  partition again), the engine turns itself on when its files folder is the ragdoll package's. In the game it is
  off: black.toml `ragdoll = true` would turn it on. Built in S:\BlackQuest-ondevice (its 5s5x3n2j native folder:
  only the host files rebuilt, a minute). It needs the game files in its own folder: the ISO pushed to
  Android/data/com.slimybirch.blackquest.ragdoll/files/assets/Black.iso (adb push: read fine), or all-files access.
- **Dev markers** (the test package's files folder): dev_ragdoll_kill (every 6 s) / dev_ragdoll_kill_<s>: the
  nearest living enemy killed the way co-op plays a partner's kill (coop::world::DevKill: health 0, the death
  0x205C60 from the player); dev_ragdoll_pin: that one kept 2.5 m ahead of the eye its last 1.5 s; dev_ragdoll_lift:
  bodies start 3 m up (a fall); dev_ragdoll_log: each body every 2 s; dev_ragdoll_nofollow; dev_ragdoll_off.
  The log: a line per start, sleep, fall over 2 m, and every 5 s the tick's avg/max us and rays.
- **Headset runs** (dev_autostart, mission 1, dev_fakehands, dev_god, dev_hidearms): round 1, bodies start, land and
  sleep (pelvis 0.7-0.9 m down, head level with it: lying), but 14 rays a frame at 13-36 us each made the tick
  100-370 us avg; round 2, rays only where needed (1-3 a frame), the tick 40-80 us avg; a start speed of 9 m/s seen
  (a hand thrown by an animation blend): now the torso's velocity with limbs capped; round 3, dev_ragdoll_lift:
  every body fell 3 m and lay on the floor below (fell 3.7-3.8 m, all 20 particles over ground), a screenshot shows
  a body lying whole on its back, arms out; some took 12-15 s to sleep (a jitter of the limits); round 4, damped
  harder near rest: asleep in 1.7-4.6 s. **Cost**: the tick 23-85 us avg with 0-1 awake and 8-9 bodies kept,
  max 0.3-1.3 ms in a 5 s window (a kill's own game call is in it); the solver alone ~10 us a body a frame; a ray
  13-36 us.
- **Unverified**: the look in motion (only stills); a real ledge or railing fall (the lift test only); corpse shots
  (dev_autofire's shots never crossed a body: no "a shot into the body" line) and blasts; the flinch's look (it
  ran: hits from allies' fire, power 0.8); the player's own hits' power table; whether +0x10 of the line test's
  result is the normal; whether the corpse is culled when its place is left behind (follow is on); deaths of other
  skeletons (left to the game, logged).
- dev_ragdoll_test (the ragdoll build's shoot-each-gun test, user 2026-12-09), with dev_give_<CODE> files, dev_shells,
  dev_fakehands, dev_god, dev_autostart: the nearest living enemy anywhere in the level (AnyEnemy; Nearest stops at
  40 m) pinned 5 m ahead, every shot, launched round and thrown grenade aimed at its chest (or its waist for
  explosives: ragdoll::DevTarget in VrAimShot, VrLauncherAim, VrGrenadeAim, VrTakeThrow), the trigger pulsed (DevFire
  in DevPad), allies' damage to it zeroed (DevShielded in Hit: they killed the targets first); once it's down, 3 s,
  then dev_give's next gun (DevGiveNext; the pistol first, a gun that won't come skipped) and fired only once it's in
  hand; none alive: the last one's spawner (its name kept from life: a dead one's is cleared) makes it again
  (coop::npcs::DevRespawn, 0x1B3030). After the list, hand grenades (a throw from in front of the eyes:
  DevThrowFrom, the dev hands have no world place).
- Run 4 (mission 1): all 17 guns killed with that gun, the RPG, grenade launcher and hand grenade each by their blast
  ("start ... (blast ...)"); bodies settled in 1.8-3.4 s, fell 0.70-0.82 m; the tick 90-200 us average, worst frames
  ~1 ms; no crash. Clips (left eye, out/ragdoll/review): an MP5 kill (falls back in ~0.4 s, then slides ~0.5 m along
  the floor: friction to look at), the RPG's (the body thrown up and back through the smoke) and a hand grenade's.
  The blast's start line logged power 0 (the push is BlastImpulse's, ~6.5 m/s close): now it logs that push.
- Weight and no slide (user 2026-12-09: bodies slid ~0.5 m after landing, wanted weight): gravity x1.5, the floor's
  kept sideways speed 0.55 -> 0.2 a frame, a part within 1.5 cm of the floor counts as on it (a resting body barely
  pressed in, so it got no friction), under 0.8 m/s along the floor it stops dead; the shots' pushes x0.65, the start
  speed cap 6 -> 4.5 m/s. The sleep line now gives the pelvis's travel across, all and after 0.6 s. Headset (SPAS,
  AK, a grenade): after landing 0.00-0.06 m on the SPAS's and the grenade's (0.23), the AK's 0.45 (still falling back
  at 0.6 s: the clip shows it lying still once down); settled 1.4-2.7 s. Clips out/ragdoll/review/4_, 5_.
- The test's target 4.5 m straight ahead (1.4 m left put it behind a table); dev_hidearms and dev_fakehands_right
  keep the gun off the view for recordings. Only dev_give's guns fire (the level's pistol took the first kill).
- (user, after the heavier try) gravity and the shots' pushes back to normal (9.81, x1, start cap 6 m/s); the floor's
  grip kept. The killing hit by where it struck (DeathImpulse): a shotgun throws the whole body back (kShotgunThrow
  4 m/s, more at the hit, 0.8 up); the head: the head's point pushed hardest (it goes back first); a shoulder or that
  arm: pushed there, the other shoulder pulled forward (the body turns that way); a leg: its knee, ankle and toe swept
  back (1.8x), the trunk and head pushed toward the shooter (0.55x: it pitches forward over it); else as any hit.
  Where it struck: the player's bullet's line (Shot keeps it) against the victim's latest joints (StruckAt), the
  nearest within 35 cm; the hit record's point is coarse (a head shot read 1.44 m up, the shoulders read as the head
  or the body). The neck's point goes to the nearer shoulder (or the head, above it).
- Headset (AK aimed at the head, each shoulder, the right knee; SPAS at the chest): read as aimed every time; the
  SPAS's bodies thrown 2.2-3.0 m; settled 1.6-2.1 s. Clips out/ragdoll/review/6_ to 10_.
- Blasts (user: a grenade's push very large): kBlastThrow 15 m/s at the blast (was 7), less by distance to 8 m, more
  up (0.6). The first try threw bodies 11-13 m and 4 m down: through the warehouse's walls (only 1-2 of the 20 parts
  were swept a frame). Now while the pelvis moves over 1.2 m/s, the pelvis's and chest's moves are swept every frame
  and a hit takes the whole body back off the wall, its speed into it gone ("thrown into a wall, held off it"). Headset
  (hand grenades only, no dev_give list: grenades from the start): bodies thrown 1.7-5.2 m, against the walls 2-3
  times each, none through; fell 0.35-0.72 m (the floor); settled 2.3-3.9 s. The grenade's smoke hides most of the
  flight in the recordings (review/11_, 12_).
- In the game (user 2026-12-09: "perfect", commit it): VR settings > ENEMIES > RAGDOLL DEATHS (menu.cpp kVrRagdoll),
  `ragdoll` on by default; Enabled() reads it each call (was fixed at the first: the row now takes at the next
  death). The test build is kept on the headset for the user's own tests.

### 2026-12-09: the front end in the game's own menus (the user's plan, TODO Phase 7), part 1
- VR settings as pages of the game's options in the headset (options_menu.cpp kVrCaptions/kVrPages: VR SETTINGS,
  CONTROLS, GRAPHICS, GENERAL in place of the touch and mouse pages; menu.cpp kVrRows, kControlsRows,
  kVrGraphicsRows, pages 6-8). The side panel is CHEATS only and shows beside the pause menu (and for the first
  launch setup), no more beside the title menu (vr_body.cpp VrPad).
- Title menu (exit_menu.cpp, Title/Relink/Place): blacktitlemenu's root has continueButton, optionsButton,
  profileButton (script objects, their movieClip the TextAnim clips continuemission_text -85, options_text -60,
  operatorprofile_text -35: 25 apart), TriggerGamecode1-3, MissionMode, ChallengeMode (dumped once to the log,
  "menus:"). The first stock button's text shows $RC_SINGLEPLAYER; a confirm on it is taken (kMenuInput 0) and
  only it shows, with its own text ($FE_CONTINUEMISSION, or NEW GAME's) and action; back closes it. CO-OP under
  it, the stock ones moved down a row each tick, then CREDITS, CHEATS, QUIT; the ring relinked to match.
- CO-OP and CHEATS open the options page as theirs, as CREDITS does (options_menu.cpp OpenTitlePage, modes 7/8,
  menu.cpp pages 9/10). CO-OP's rows (vr_coop.cpp CoopRow): STATUS, HOST (start/stop/leave), YOUR ADDRESS (A
  copies), MISSION and START MISSION (not wired yet), JOIN ADDRESS, PASTE, CONNECT, GAMES ON THIS WI-FI (left/right
  pick, A searches or joins), YOUR NAME, KEYS (left/right pick a key, A types it into the field being edited),
  PORT. A row's confirm is told apart from right (rows::SetConfirm).
- The control channel's pad (dev_control) is merged into the headset's pad now (coop::control::Merge in VrPad):
  the menus driven from the PC (nc on the headset) for screenshots. Seen on the headset: the title list, CO-OP,
  CHEATS, VR SETTINGS pages, SINGLEPLAYER opening to CONTINUE MISSION and back.
- Next: MISSION (the game's mission select through it, its choice brought back, a thumbnail), START MISSION,
  STANDARD / ONSLAUGHT after a map (Onslaught from the agent's worktree), the game's own name entry for typing.
- Co-op missions (next, not built): START MISSION can use coop::LoadMission(ctx, level id, difficulty, 1) (the
  front end's own transition, 0x20DCA0); missions 0-7 map to level ids through 0x288648; the game's pick sits at
  [0x2D45F0]+0x2020C, the Difficulty page's start is 0x124CF0 (difficulty.cpp). CoopRow has no ctx: a request to
  be served on the game thread. Mission names from Language/Strings/MainUS.bin (u32 count +8, offsets from +0x10,
  id then latin-1 text; read in the scratchpad): veblensk city street 0xCF4A7AD1, naszran town 0xBF208E5E,
  treneska border crossing 0xB84D4A47, graznei bridge 0x512EEF72, naszran foundry 0x56432B6B, vratska dockyard
  0x2629DFE4, tivliz asylum 0xC827BEC8, spetriniv gulag 0xC191F2E3 (the missions' order to check against 0x288648).
  Plan: MISSION's A goes to the game's MissionModeSelect, its pick brought back when it reaches Difficulty (a
  co-op flag), its name and the select's thumbnail shown; START MISSION asks LoadMission with the pick.
- Co-op missions wired (vr_coop.cpp CoopMenuTick, from exit_menu.cpp's front end tick): MISSION steps through the 8
  (left/right) or A opens the game's own MissionModeSelect (the options page's mstrPageBack set to it, then a back);
  its A is taken there, the mission it shows read at [0x2D45F0]+0x2020C, and the options page loaded as CO-OP again
  with it (OpenTitlePage, mstrPageBack, a back). Going on to Difficulty and backing from there returned to the select:
  the take on the select's own A is what works. Missions 1-8 = levels 0,1,5,3,4,6,7,8 (0x288648); names are the
  strings file's FE_LEVELNAME<level> (the format string in the xbe, ids hashed with 0x2AC908's table): Veblensk City
  Street, Treneska Border Crossing, Naszran Town, Naszran Foundry, Tivliz Asylum, Vratska Dockyard, Graznei Bridge,
  Spetriniv Gulag. START MISSION (left/right the difficulty) calls coop::LoadMission on the game thread. Headset:
  picked Vratska Dockyard in the game's select, back on CO-OP with it, START: "loading host mission 6 difficulty 1",
  play began. No thumbnail on CO-OP yet (the game's select shows its map).

### 2026-12-09: Onslaught (waves mode) on mission 1

User (2026-12-09): the level's own start, loadout, pickups and enemy spawners (no marker editor), random spawners per
enemy, the caption and objective as Onslaught's, night, other missions' enemies, waves growing, a prize every 3
waves, then ENDLESS.md's lives and readout. Built, not run (no headset in this session). Code: src/game/onslaught.cpp/.h.

- **How it's on**: onslaught::SetRequested(true) before mission 1 loads (the front end, to wire: another session's
  menus), or the dev marker dev_onslaught. Active() once level 0 is in play (world+0x5AE0 0x1C, the game's state the
  in-level one); LevelReset (coop_world.cpp's, from the loader's bullet reset 0x1CEED0) ends it, a retry starts it
  again.
- **The script off** (hooks in existing wrappers, no recompile): each logic tick (0x1E7FF0, coop_world.cpp) first
  the manager's two trigger lists (+0x48/+0x4C, counts u16 +0/+2: the dispatcher's own loops, read in its
  recompiled body: armed byte +0x11C, mode +0x120, `call [vt+0x48]`) disarmed, all but visibility zones (mode 4) and
  triggers with a look output (vtables 0x28F0A4/0x28F0E0, coop_world.cpp's SetsTheScene); objective actions 0x1C2290
  skipped; level complete 0x1F45B0 refused; the spawners' tick 0x1B3070 makes nothing (coop_npcs.cpp, as the joining
  copy's). Type 11's test is 0x1C9370, type 67's 0x1C8B40 (vtables 0x28EF88/0x28EB40 +0x48, read from the xbe).
- **Spawners**, read in the recompiled 0x1B3070 / 0x1B3030 / 0x1B2BC0 / 0x1B2640 (S:/BlackQuest/generated/game,
  partition 44): 0x1B3070 (eax the spawner) needs +0x28 on, +0x2C left, +0x2A/+0x2B set, no live character at +0x24
  (state 0 or 1), its timer +0x30 down (interval +0x34), then 0x1B3030; that (esi the spawner) calls 0x1B2BC0(AI+0xFA4,
  [+0x18], [+0x1C], [+0x40], [+0x44]; ecx byte +0x14, ebx +0x10, edi +0x38, dl +0x29), al 1 and +0x24 the character
  when made. 0x1B2BC0 jumps by [[+0x18]] through 0x1B2D00: 0 0x1B2AF0 (type 0x1F CAE, a sniper's BG1_SNR given:
  0x54461524B8230000), 1 0x1B29D0 (0x1E TOM), 2 0x1B2A60 (0x1D MAT), 3-9 0x1B2970 0x1B2910 0x1B28B0 0x1B2870 0x1B2810
  0x1B27B0 0x1B2750 (pushing 0x24-0x2A into 0x1B2640). 0x1B2640 takes [esp+0x14]/[esp+0x18] (the spawner's
  +0x40/+0x44, traced through the pushes) as the weapon's name, the descriptor data's +0x20/+0x24 when both 0;
  +0x5D/+0x5C give hand grenades (+0x286). Types' names at 0x288A10 (8 bytes each, base 40): 0x24 REG, 0x25 SOL,
  0x26 SHK, 0x27 LRG, 0x28 SHD, 0x29 COM, 0x2A ELT; 1-0x22 the BC1_* models, 0x23 TESTCHAR.
- **Classes per level** (scratch script: each level's StLevel.bin, LevelDat.bin, Unit_01.bin searched for the packed
  names): only StLevel.bin has them. Level 0: SOL LRG. 1: REG SOL SHK LRG. 3: SOL SHK LRG. 4: SHD COM. 5: SOL LRG COM.
  6: SOL ELT. 7: SHK ELT. 8: SHK SHD COM ELT. The shotgun heavies (SHK), riot shields (SHD), commandos (COM) and
  elites (ELT) aren't in mission 1's resources; MakeBody's check (0x17FC0 on the resources' +0x24 with the type's
  name) is what the game's type loader 0x1C4C30 asks too. Loading one would take its definition, model, textures and
  animations out of another level's StLevel.bin (2-2.5 MB packages) into level 0's dictionaries: not tried.
  **Stand-ins** (onslaught.cpp kKinds): rifleman (the spawner's own), shotgunner (SHG, health x1.6, from wave 3),
  sniper (SNR, far spawners, from 4, 2 at most), machine gunner (HVY, x2.5, from 5, 2), rocketeer (RPG, from 7, 1);
  every kind's health x(1 + 0.05 a wave), at most x2. The gun through the spawner's +0x40/+0x44 for that one spawn
  (put back after), its world model first through weapons.cpp's EnsureWorldModel (now weapons::EnsureGunModel), so a
  gun the level lacks comes from another level's Guns.bin. Mission 1's first person banks (Levels\Level_00\fpguns):
  AK1 AK5 AS5 ASR BNS HV5 HVY PS5 PST RPG SH5 SHG SM5 SMG SN5 SNR (the disc's listing).
- **Waking them**: 0x1BE350 (eax the character, push the level, ret 4): its controller's +0x90 1 (an AI) and
  [+0x648]+0x60 raised to the level (TakeDamage's calls 0x1E7667... push 2-4). Onslaught gives 4 at birth and every
  5 s. Whether that sends them to the player is not known: an enemy never within 25 m for 70 s is let go (0x1DA1A0,
  as co-op does) and another made (snipers and rocketeers kept).
- **Waves**: wave N has 4 + 2(N-1) enemies (40 at most), at most 2 + N alive at once (10 at most), one each 1.3 s
  while the pool's living enemies are under 12 and 2 behaviour slots are free (coop_npcs.cpp's cull note: 16 living,
  16 slots). The first 14 s after play starts (the caption, the start's hint), 9 s between waves. A spawner is picked
  at random among the level's enemy ones (kind 3-9) with none of its own alive and not refused before (it made
  nothing, or an ally: let go); weighted by where its last one came out (learned: the spawners' own place isn't
  known): under 12 m from the player 0.15, 12-70 m 3, past 70 m 1, past 90 m 0.4, never used 1.5; snipers like 30 m
  and more. Each spawn logged: kind, class, health, spawner, place, distance.
- **Prize** every 3rd wave: the left wrist's card (vr_totest.cpp's card and the gun hand's ray, held a second): two
  of GK1 MGN M16 MP1 P90 RM1 SM3 GRL (none in mission 1's banks; weapons::GiveCode, DoGive's way: the slot not in
  hand), HEALTH PACKS (player +0x8E1 to 3) or 4 GRENADES (+0x286, 9 at most). The next wave waits for it (the game
  goes on: no enemy is left). Flat (no headset): health packs after 20 s; any: after 60 s. dev_onslaught_prize_<n>
  picks n (0-3) 3 s in.
- **Lives**: 3. coop::life::HoldDeath also holds a death while a life is left (onslaught::HoldDeath), alone too;
  4.5 s later coop::life::Revive and the player put at the start (feet, world+0x1C0, controller yaw, as
  PlaceByPartner), health 100. A scripted death becomes a plain one in Onslaught (0x1D54C0). The third: GAME OVER:
  WAVE N REACHED and the game's failed page (retry starts Onslaught again). In co-op each copy keeps its own lives.
- **Readout**: hints in the hud's hint box (as vr_silencer.cpp's ShowGameHint, our number 0x7F01, red), queued one at
  a time: the start's ONSLAUGHT - OBJECTIVE: SURVIVE, WAVE N: M ENEMIES, WAVE N CLEARED, the prize, BACK IN: n LIVES
  LEFT, GAME OVER. The wrist's strip (vr_totest.cpp DrawTip, when no launcher's hint) WAVE n ENEMIES n LIVES n.
- **Caption**: the strings file (Language\Strings\MainUS.bin: u32 count at +8, offsets from +0x10, each an id then
  the text) read with a scratch script: "4 days earlier" 0x13578A67 -> "onslaught", "07:36hrs" 0x3B12312A ->
  "23:40hrs", "find the shotgun" 0x06DD643B -> "survive" (in case an objective still shows), through 0x1F3A80
  (prompts.cpp) while requested and in level 0 (or no level yet). Other night times on the disc: 19:38, 18:37,
  19:14, 18:27, 03:01. Each replacement logs once ("onslaught: string ...").
- **Night**: the game has no time of day (its look is the level's textures, prelit colours, fog and the scene look
  triggers 31/32). The full screen filter ([0x2D1990]+0x830A0, colours 0x2AD690: mode 0 white strength 0, 3/4 red,
  5/6 blue-white 0.7/0.5, 7 orange, 9 the death's red; run by 0x15E260) is the hits' and low health's: not used. So
  the renderer: every pixel shader's last lines (vulkan.cpp VrShaderHooks) take ext.z/ext.w: the colour toward its
  luma times (0.62 0.74 1.0) by w (0.55), then times z (0.34; the gun in the hand x1.6). Set for world draws, the gun
  list and the lists' draws without depth (the sky), not for additive ones (Xbox D3DBLEND_ONE 1: flashes, fire,
  tracers, explosions) nor the hud. dev_onslaught_night_<percent> sets z (0 none).
- **Co-op**: the waves run on the host only (coop::npcs::HostsEnemies, or offline); the joining copy plays them as
  puppets of the same spawners (a puppet comes with its spawner's own gun, its health the host's). The joining copy
  must have Onslaught requested too (night, caption, no script, lives): the front end's to send.
- **Unverified** (nothing ran): that disarming triggers leaves the street as it should (doors the script opens stay
  shut?), whether any enemy is placed without a spawner, the enemies finding the player, AI with SHG/SNR/HVY/RPG,
  night's look and strength, the hint box's red, the card, a respawn's place and controls, the string ids at the
  caption.
- Test events: onslaught_start, onslaught_wave, onslaught_cleared, onslaught_prize, onslaught_life_lost,
  onslaught_respawn, onslaught_game_over. APK: S:\BlackQuest\out\onslaught\BlackQuest-Onslaught.apk.
- **Headset smoke test** (the ragdoll test build, where mission 1 is always Onslaught: its files folder named
  blackquest.ragdoll, dev_onslaught_off for the plain mission; dev_autostart, dev_fakehands, dev_control's teleport
  -5.0 -0.33 63.0 to the street). Caption ONSLAUGHT then VEBLENSK CITY STREET 23:40HRS seen; night seen (dark,
  moonlit; fire and the hud bright); 73 enemy spawners; waves 1-3 made, cleared by the squad mates' fire (mission 1
  has two allies, types 0x1E 0x1D), a shotgunner made with its gun (no crash, 2.7 h in one run). Mission 1's enemies
  are type 0x24 REG (the StLevel.bin name scan missed it). The player's health is 1200 there (respawn now restores the
  start's, not 100).
- **A spawner's place**: +0x20 a record (also the descriptor's data, [+0x18]+4): +0x10 x y z, +0x1C yaw degrees,
  +0x20 its name, +0x28 the gun's name, +0x40 three floats (10 30 10), +0x53 a path count (+0x30), +0x5C grenades;
  a character's first place matched it. +0x1C of every spawner: one shared record (+0x30 the player's start).
  PickSpawner now weights by it (15-45 m wanted).
- **Broken: the enemies don't fight.** Onslaught's enemies stand where they come out and never shoot (22-38 m from
  the player in the open street for minutes, health unchanged), triggers disarmed or not. Their controllers'
  action (+0x648, set by the 0x18A0xx setters; 0x1BE350's alert needs it) stays 0; in the plain mission the level's
  own enemies and allies have one at times. What gives a fresh enemy its first action is the next research (who
  calls 0x18A0xx for a script's spawn; the controller's +0x11C target, filled for allies and the plain enemies).
- Onslaught's idle enemies (2026-12-09, me, headset runs with dev_onslaught_aitrace): a character's AI brain is its
  controller +0xED0: a stack of requested actions (count +0x4C0, ids 0-0x49, 0x4A none; the actions' objects from
  +0x718; 0x1874E0 pushes, eax the id, the brain its argument; 0x187290 gives the top its turn, through the action
  object's table; 11 setters write the current action at controller +0x648: 0x189FC0, 0x18A050, 0x18A110,
  0x18A600, 0x18A9B0, 0x191500, 0x191AC0, 0x1923F0, 0x198970, 0x199D80, 0x19A370). A level's enemy gets base action
  34 as it's set up (0x18D920 from 0x18D97F; allies 70, 71), then its AI pushes 22, 12, 35, 37, 15... Onslaught's
  spawns get no push at all, and their controllers are pooled: the brain holds a dead enemy's stack, 4 deep, the
  current action 0. Clearing it and pushing 34 (dev_onslaught_brain) fills it 4 deep as the level's own (the push
  runs the action's start, which pushes its own), but they still idle: something else the level's set-up does is
  missing, likely the AI manager's update list or the encounter's activation. Next: trace what calls 0x18D920 for a
  level enemy (0x1959F6, 0x1CC970, 0x1D2464) and what that caller does besides.
- Onslaught's enemies, found (2026-12-09, headset runs of 45 s): 0x29 (TakeDamage's 0x1CC930 call) is the dead's
  class, not a fight behaviour (npcs' "type" is the character's +0x394: REG 36/37; dev_onslaught_fight keeps the
  try). A level's own REG at the start stands still too till it sees the player. Put 6 m ahead facing the player
  (dev_onslaught_near) they fight at once (health 1200 to 8 in 10 s): the AI runs, they never saw the player. Now each
  spawn is brought in (BringIn) toward the player along its spawner's side, to the first of 18/14/10 m with floor
  under it and a clear line to the player's eyes (0x1DAFF0), facing it (0x1CCCA0), at its spawn and every 5 s while
  it has no action; spawners with a clear line weighted x25. Seen: brought in from 97 and 38 m, actions taken, the
  player hit (1200 to 992); some still find no spot and idle. The menus call it ONSLAUGHT (WIP).
- (user 2026-12-09 late) Ragdolls off by default: `ragdoll` false, its toml key now `ragdoll_deaths` (the old key was
  saved on while it defaulted on). The side panel: never on the front end now (the first launch's setup shows at the
  first pause); beside the pause menu only the cheats used in a mission, the guns and the dev tools; its CO-OP tab
  gone (the title menu's CO-OP page; dev_coop_tab still opens it), the unlocks only on the title menu's CHEATS page.
- (user 2026-12-09 late) The pause menu's plane the theater screen's size and distance (xr.h kMenuDistance 2.6 m,
  kMenuHalfWidth 1.6 m: 3.2 m wide, as kScreenMetres at kScreenDistance); the panel beside it where it was. The
  first launch's setup back on the front end (before the game; and when FIRST LAUNCH SETUP asks). The theater screen
  placed ahead of the head at the game's start (xr.cpp from_play starts true), not at the room's origin.
- (user 2026-12-09 late, from play) M249: the belt goes on by how far the hand has gone (any way, one for one, over
  the poses' length), not by the hand's way along the poses' line (lifting and moving it right never laid it). MP5's
  handle and P90's magazine: the disc grips left out (FindGrip: the MP5's came from a fire clip 8.5 cm off, the P90's
  turned the hand round), the hand as before. Walther: semi-automatic (kWa2000 .bolt false: racked after a reload
  only), every FP_SR_ clip but its idle run to its end (no reload or cocking animation), racked with the G36's grip.
  Launchers: their draw (S_102) no longer skipped (the grenade launcher's reload rides the game's drawn off hand:
  "GRL palms ... left 0.026 -0.776 -0.723" right after the skipped draw).
- (user 2026-12-09 late) Explosions with the eyes in turns still looked crossed (log: "the eyes in turns", no "effect
  burst" line): a burst is now over max(15, 1.3 avg + 6) effect draws (was 40, 1.8 avg + 12) and both eyes are drawn
  3 s after a burst or a shake (was 1.5). The SPAS's hold changed after reloading: its draw had been skipped and its
  game palms read mid-pose ("left 0.002 -0.655 -0.428"): the shotguns' draws (FP_SG_, FP_RM) play again, as the
  launchers'.
- (user 2026-12-09 late, a screenshot and video) Magnum: the hammer sat up at rest: the game's unturned hammer is
  the cocked one, the learned "MGN:hammer" turn (43 deg) the down one: HammerCocked's amount inverted (down at rest,
  up with the pull, down at the shot); every FP_MGN_ clip but the idle run to its end (its fire clip moved the
  hammer and the gun, the reticle with it). M249: the held box's belt 5 cm along the left controller's forward (the
  rounds sat behind the knuckles). Shotguns: the two hands' line at the pump's grab, in the gun hand's axes, is the
  barrel's (g_sg_held): the grab no longer lifts the gun; the pump's stroke keeps its line as before.
- (user 2026-12-09 late) M249 belt: held, it goes along the disc's poses by how near the hand has come to the
  poses' last grip point (where the hand lays it), laid within 5 cm (the instant lay on a grab taken out). Walther:
  every shot from the scope's eyepiece down its line (VrScopeAimPoint 0 and 100 m), no scatter, scope at the eye or
  not (the 40 m point matched the reticle only at 40 m).
- (user 2026-12-09 late) Walther and magnum: no kick at all on the gun in the hand (VrGunPose deg 0: the reticle
  moved after a shot); the walther's cocking sound muted (kGunAudio's pull and release, as a bolt worked by hand)
  and its wait after a shot at most 0.15 s (hooks.cpp: no bolt pause, semi-automatic).
- (user 2026-12-09 late) Magnum: its clips are FP_mgn_ (lower case; the last build's FP_MGN_ matched nothing):
  _S_001 idle, _S_102 draw, _S_050 after the draw, _S_100 fire (first seen 14 ms after the first shot), _S_103 put
  away, _S_101 reload (as the HVY's). All but the idle and the reload are run to their end. Its held frame
  (vr_gun.cpp) was taken 1.5 s after the first shot, which came before the 2 s wait, so it held the gun as the fire
  clip left it ("moved for good"): the magnum's is taken once settled if it hasn't fired since it came. Its shot's
  wait capped at 0.15 s as the walther's. Shotgun pump: kPumpStroke 7 to 5.5 cm, kPumpSpeed 0.5 to 0.35 m/s,
  chambered forward under 40% (was 25%); the live-round guard (1.0 m/s) kept.
- (user 2026-12-09 late) Grenades: the throw's gain (and its 40 m/s cap) x1.35. The left grip (xr::Hand.grip >= 0.6)
  pressed at the left hip (AtLeftHip: the right hip's box mirrored; not the front band, the launchers' rounds are taken
  low in front) takes one when the off hand isn't at a reload, holding a magazine or on the gun; the gun goes away as
  with the right; let go, thrown from the left (VrRequestThrow(0)). g_nade_hand: the M67 on HandInCamera(0) turned
  180 deg about the controller's up from the right's (spoon to the palm, +x), the fingers' wrap on that hand, and the
  left grip kept from the game's white button while it's held.
- (user 2026-12-09 late: by hand, but held as the game's animation holds it) The speed loader in the off hand is put
  where the learned "MGN:mag" grip (the game's reload, the frame its palm was nearest the loader) has it against the
  hand: the arms draw keeps the free hand's bone against the gun hand's K (g_free_left), VrHandMag places the loader
  at K_left · that · rel_hand⁻¹, and LayGrip lays the fingers round it with the hand unmoved (it used to move the
  hand onto our fist-placed loader). Logged "speed loader held as the game's reload holds it".
- (user 2026-12-09 late, the log: the belt still dropped under the box with the carry by distance) M249 belt: once
  grabbed and the hand moved 1.5 cm, it plays along the disc's poses (frames 95-110) at the clip's pace (0.5 s for the
  whole lift), let go or not, and is laid at its end ("belt moved: the game's lift plays"); the hand rides it on the
  game's "belt" grip while held. The distance carry is gone.
- (user 2026-12-09 late: after a new box goes in, the rounds are drawn under it; not visible in the video) The 5 cm
  push of the in-hand box's rounds taken out (a misread). M249Parts logs once a second while the belt's not laid
  with no reload under way: the laid round's place as the poses move it, the box's middle and origin, all in the
  root's mesh ("vr gun: M249 belt ... the tray's round drawn at"), to find where they go wrong.
- (user 2026-12-09 late) The log after a box swap: the new box at its bind (origin unmoved), the belt's rounds 4.7 cm
  under the tray at the box's mouth (the tray point 0 0.12 0.15 drawn at -0.009 0.073 0.150): frame 95 of the disc's
  reload, where the game has them before its lift. Eyes in turns: a shot's muzzle flash (a frame or two) was drawn
  in one eye; stereo::AltEye draws both for 400 ms after the player's last shot (game::VrShotMs).
- (user 2026-12-09 late, video 21:25: the rounds under the gun) They were a dropped box's: VrDropBones put every bone
  on the box's pose, so the belt's rounds (102..111) lay where the tray is from the box, apart from it on the floor.
  Now an M249 drop's rounds take "btNNN" first pose against the box (in its mouth), collapsed when it has none.
- (user 2026-12-09 late) M249: the drop's copy holds only the belt's rounds (175 triangles; the box is in another part
  of the mesh), so they fell to the floor alone: an M249 drop's rounds are collapsed, never drawn. Co-op partner's
  arms over its head: the hands come from the sender's feet, and its camera stands higher over its feet than the
  body's head: PartnerArms now moves the hands by the body's eye (head bone +9 cm up, +9 cm ahead) minus the
  partner's eye (coop::PartnerEyeFromFeet: its view's eye row minus its feet), logged "the partner's eye ... its hands
  moved". Co-op page: while the title menu's options page is CO-OP (options_menu.cpp CoopPageShown, mode 7), the
  panel shows under the theater screen (xr::SetPanelBelow: 2.6 m wide, 5 cm under it) with VrCoopBelowPanel: two
  columns, your address with COPY (and the Wi-Fi one), the join address on a pointer keyboard, DELETE, CLEAR,
  PASTE, CONNECT; the players; five lines of how to connect.
- (user 2026-12-09 late: in a new box the rounds, and the hand on them, sat ~6 inches under the gun, the lift right but
  low) M249Parts raises the belt's rounds and their grip line along the root's up by 15 cm at the lift's start,
  (1 - u) of it along the way, none laid (kBeltRaise; the tray's place unchanged). Empirical: the cause (the box
  bone's place in this draw against the game's at frame 95) not found.
- (user 2026-12-09 late, after the raise: the start right, but moved they went lower) The raise faded with the lift,
  so they sank as it played: kBeltRaise now the same the whole lift (rounds and grip line); laid, the game's pose.
- (user 2026-12-09 late, video 23:53: raised, the rounds floated over the gun, jumbled) The raise and the lift's
  middle poses gone: the belt's rounds stay on "btNNN" first pose (the box's opening) till laid; grabbed and moved
  1.5 cm, it's laid at once (the game's pose across the tray, the bottom round at the box). The co-op panel back
  beside the menu, where the VR settings were (xr::SetPanelBelow(false); the below placement kept, unused).
- (user 2026-12-10) Co-op: the game menu's KEYS row removed (no key press ever reached it: the logs), its YOUR NAME
  and JOIN ADDRESS rows only show; the panel's keyboard types the name too (CHANGE YOUR NAME, SAVE NAME, logged
  "name changed ... (the panel)"); the saved address loaded once (CLEAR refilled it); the instructions say the menu
  is to the left. M249: no pose from the disc on a new box's belt: the game's own place, moved 2.54 cm toward the
  gun's right (the root's -x), till laid (then the game's), its grab point there.
- (user 2026-12-10: start where the game puts it, moved over the tray only by the hand) The belt's rounds on "btNNN"
  first pose (the box) at the start; held, carried by the hand's move since it took them (VrM249Carry, C, drawn
  through D), the hand's grip riding them; within kM249Lay 6 cm of the laid grip point (the line's last), laid;
  let go before, back on the box. The inch-right shift and the auto-lay on a move gone.
- (user 2026-12-10) Co-op panel: CHANGE NAME started the mission: the right trigger is the menus' confirm too, so
  the panel's click confirmed the game menu's START MISSION row ("menus: co-op START MISSION" 4 s after the panel
  opened). xr.cpp's pad: A and the right trigger kept from the game while the pointer's on the panel, and till a
  press begun there is let go. The name and the join address each CHANGE on their own (a copy typed, SAVE
  writes it: the name to coop_nickname, which the game menu's YOUR NAME row shows; the address to coop_host),
  CANCEL, PASTE, CONNECT. M249: the belt's rounds stay on the disc's first pose while held (no carry); moved
  1.5 cm, laid (the game's pose); the hand no longer laid on the belt (it was pulled onto the rounds).

- 2026-12-10, M249 belt under the gun, the cause: once laid (belt 1) M249Parts left 102/105/108/111 to the game, and the
  game's own pose of an unfed gun (clip 0, rounds pending, or the cover up) puts them far under it (the last video: on
  the tray at the grab, under the trigger guard from the move till the handle). Now g_m249_wait (vr_reload.cpp: box in,
  belt laid, cover open or clip 0 with rounds pending) keeps them on the disc's last pose (identity from the box: the
  tray) till fed; logged once a second with where the game had them ("belt laid, not fed").
- 2026-12-10 (user) The pause menu's plane halved: xr.h kMenuHalfWidth 0.8 (1.6 m wide at 2.6 m); the panel beside
  it unchanged (kPanelMenu*). Co-op Onslaught: the State packet carries onslaught, ons_wave, ons_left, ons_over and
  ons_out (coop.cpp Sample, from onslaught::Status). A joining copy takes the host's mode before it follows a load
  (onslaught::SetRequested in MissionTick; a mode that differs counts as a mismatch, so it loads again), shows the
  host's wave and enemies left (coop::OnslaughtHost), and ends when the host says so. Game over is when this copy is
  down with no lives and every partner heard in Onslaught is out too (coop::OnslaughtPartnersOut); out of lives with a
  partner still up, this copy stays down (co-op's hold) and gets "OUT OF LIVES: YOUR PARTNER FIGHTS ON". Built, not run.
- 2026-12-10 (user) **Enemy AI research** (dev_aiwatch, mission 1 run from the PC: dev_control's `mission 0 1`,
  teleports into the street; hits taken, health refilled under 300). Black's AI is built on Kynogon's Kynapse (xbe
  strings: CHideAgent ResearchType CLOSE_TO_ME / FAR_FROM_ENEMY, CFleeAgent, CGotoAgent, CShooterAgent, CPathFinder
  A*, CConstraintStealthPath, a sound manager with combat/danger/player slots; hide agent 0x49BD0, flee 0x4B360,
  shooter 0x48A70), but the game's brain never called those agents in the run (hooked: 0 calls). Its own brain: the
  stack's ids at brain +0 (bottom first, up to 8), count +0x4C0, per-entry records +0x20 + n*0x94, each id's action
  object at +0x718 + id*4 (tables 0x28BC90..0x28D84C; slot +0x0C enter, +0x10 leave, +0x14 tick, 0x14230 an empty
  tick); a push of an id already on the stack does nothing. Seen (enemies, ~3 min under fire): 34 the root; 22 not
  engaged with 23 -> 12 (walks a route, 1.9 m/s); 30 scripted stand, 27; combat 35 or 36 -> 37, under it 15 (fires
  standing), 20 (fires walking 0.6 m/s), 3 (crouches still), 10 (runs 1.2 m/s), 19; 59 -> 60..65 hit reactions;
  allies 70/71 -> 73. Action 10's enter (0x19DC80): with a target (controller +0x110) it moves to the target's place
  (+0x130) through 0x18D4B0 (ecx the mover, controller +0x820; eax &place; 2 stack args, 0 0; ret 8); action 3's
  enter stops the mover (0x1871A0, esi the mover) and sets [ctl+0x6A4]+0x40. The dispatcher pushing most ids is at
  0x1924CF. +0x398 and the action's +0x60 read 0 throughout (not the alert).
- **Onslaught's own AI** (onslaught.cpp Think, built on the above): each enemy a role (cover, flank, cover, rush in
  turn); every ~0.8 s it looks (a clear line within 60 m) and hears (the player firing within 35 m), the team keeps
  where the player was last known. Not seen 3 s: goes to the last known place, then searches points 4-12 m round it
  (nothing known: round the player's part of the map). Seen: cover (16 ways x 3-9 m, a floor, 8-35 m off the player,
  hidden at 0.8 m, best when seen at 1.65 m: half cover; a new spot when hit, exposed or after 15 s; crouches there
  every 4 s, action 3), flank (12 m at the player's side, a way round, with a line to the player), rush (to 8 m). The
  player reloading (weapon state 4/5/6/8) or under 35% health: the rushers and any within 15 m close to 3 m. Stuck 6 s:
  chosen again. The level's allies (team of the player, not co-op bodies) released over the first 20 s
  (dev_onslaught_allies keeps them); dev_onslaught_noai: the game's AI alone. Log lines "onslaught ai:".
- Onslaught AI headset runs (2026-12-10, dev_onslaught + dev_aiwatch, three runs): the allies were taken out at the
  start (both logged). A bare 0x18D4B0 moved nobody: the game sets the mover's goal itself every turn. Writing the goal
  to controller +0x130 and pushing action 10 moved some a few metres to a cover spot ("arrived"), but while 10 sits on
  top the game's fight never runs (5-6 m from the player, never fired; the player's autofire killed one). Popping it
  when the game's perception has a target (+0x280 != -1) left the game dropping 10 at once, every order re-pushed each
  0.8 s and nobody moving. **Open**: how the game holds a move for an enemy under its fight (action 20 fires walking,
  10 runs: what keeps their mover going, and where 37 picks them: its tick 0x19BC20, resume 0x19BBC0), and why
  Onslaught's enemies stay in 22 (not engaged) at 25-35 m: perception's target slots are controller +0x160.. (4 x
  0x60, set up in 0x1D21F0), +0x280 the chosen one (2 seen), rewritten every frame (a poke went back to -1 at once).
  Think is off unless dev_onslaught_ai; DropAllies on.
- 2026-12-10 (user: dev work on the ragdoll test build, com.slimybirch.blackquest.ragdoll, its markers left in place:
  dev_onslaught_ai dev_aiwatch dev_control dev_autostart dev_fakehands dev_autofire; its mission 1 is always
  Onslaught; build with -Pragdoll, out/ragdoll/BlackQuest-Ragdoll.apk). **Moving an enemy, solved**:
  - The brain's tick (0x187370) runs the top action's +0x08 then 0x187290 (pops a top whose record's done byte,
    record +8, is set; then the new top's +0x14 resume with the popped id). 0x192490 (an action switching its child)
    cuts the stack above itself (0x187480: leave, +0x10, of each) and pushes its pick: that cut our runs.
  - Action 10's update (0x1A5FD0) finishes it on the mover's idle states: not usable for our own goals. Action 0 is
    inert (enter, update, resume all return). A run is now: push 0, its record's span and deadline set (+0, +4 =
    world +0x20 + 3.5 s), the gait set as 10's enter does (0x19DC20, ecx 10's action object), then 0x18D4B0 on the
    mover with our goal; while it runs (3.5 s a leg) 0x187480 and the game's pushes on that brain are skipped
    (onslaught::Held), popped by its done byte on arrival, when the game's perception has a target and it was a
    search, or after 4 s engaged.
  - The mover's state (controller +0x850 = mover +0x30): 2 refused (0x18CDF0: one of the AI's 4 watched entities, the
    player within 3 m of the goal (2 m others) and nearer it than the mover's owner), 3 can't move now (mover +0x35
    clear and the character's +0xD70 bit 4: firing), 8 there, 0/1/4/7 under way. Goals kept 5 m off the player; a
    refused one (2/3) rests that enemy 3 s.
  - Seen (headset, the player in the street at -14 -3.6 44): searches from 33 m to 9 m and arrivals, cover spots 7-9 m
    off taken, a flank leg round the player, and the enemies firing (1200 to 732 in 30 s). From the mission's start
    (3 m above the street, indoors) no enemy's perception ever had the player (+0x280 -1 at 8.8 m).
- 2026-12-10 (user) Onslaught's enemies never appear where a player can see them, 360 degrees round: SeenByAny (every
  player's eyes, this copy's and each co-op partner's from coop::PartnerFeet; a clear line to the head, chest or knees
  within 150 m, or within 12 m of a player). PickSpawner skips a spawner whose place is unknown or seen (it used to
  want the ones in sight, x25); a character that came out in sight anyway is released the same tick; BringIn moves
  one only while nobody sees it, to an unseen floor 30/25/20/16 m off along its side (it put them in the player's
  sight 18-10 m ahead); a far one is let go only unseen. Ragdoll build run: three spawned 20-25 m off, all unseen.
- 2026-12-10 (user) Onslaught's own AI (Think) on by default; dev_onslaught_noai turns it off.

## 2026-12-10: the partner's gun, its world model (user: the held _lod model is flat)

- A dropped gun's model: the pickup manager (*0x2D0D64) +0x5844 is a table (count byte; +8 entries of 0x18: +0 the
  gun's name, +8 its pickup model's name, +0x10 the pickup type, 0xFF for extras), found by 0x1E0EB0 with 0x1F83E0
  (cached at manager+0x5800 + index*4). Read off mission 1 with peek: 33 entries, e.g. bg1_asr 5446127A:D7970000 ->
  5446127A:DDA28B40 type 4. coop_npcs.cpp WorldModel finds the partner's gun there (its own name, then the plain one
  for a gold gun) and sets it on the body as 0x1C5CD0 does a found model ([char+0x258]+0xC, +0x1A at least 1,
  char+0x3A5 = 1, +0x3AC = 0); without one it falls back to the _lod. dev_coop_lodgun keeps the old model.
  Tested solo with dev_coop_args "--coop-echo" (this copy's player of 3 s ago is the partner's body).
- The echo (dev_coop_args "--coop-echo") now stands in a partner's body too (npcs bodies on, PartnerFeet and
  PartnerInLevel take the echo, its gun and hands this copy's own): seen in the ragdoll build, "the partner's body holds
  544614B7:182C0000 (its world model 83FA5A00)" for the pistol. MakeBody and BodyTick log why no body was made
  ("no partner's body yet: ...", every 10 s at most). How the world model sits in the hand: not seen yet.
- The ragdoll APK is app/build/outputs/apk/release/app-release.apk, copied by hand to out/ragdoll (out/pc for the game):
  a build alone doesn't refresh them.

## 2026-12-10: two Onslaught crashes (ragdoll build), from the allies taken out

- Crash 1 (0x18D7F0 +120 from a spawn's 0x1AF880 -> 0x1D21F0 -> 0x19FBC0 -> 0x194E40): a brain's top without an action
  object. Crash 2 (0x189560 +104, [0+0x280], from an ally's think 0x1E5F70 -> 0x193CF0): the player's squad, AI
  manager (*0x2D1988) +0x22900 (another at +0x22BE0), members at +0x70 (slot 3) and +0x74..+0x7C (0-2), each one's
  controller [char+0x324] read (an empty slot skipped). DropAllies released the level's two allies (0x1DA1A0) but left
  them in the squad; the next character made in their place (an enemy, or the partner's body) had the squad read
  through a dead member. Now: their squad slots emptied before the release; with the slots empty the spawner tick
  (0x1B3070's 0x1B31A9) made them again within 2 s, so 0x1B2BC0 (make by a descriptor: stack ?, descriptor ([+0] the
  kind, 0-2 squad mates by 0x1B29D0), 3 more; ret 0x14) makes no squad mate in Onslaught (dev_onslaught_allies keeps
  them; the partner's body comes from 0x1AF880 itself). Logged "a squad mate (kind N) not made (from 1B31A9)".
- Our run (action 0) also held off a dying enemy's own pushes and cuts: the hold (g_hold) now keeps the character and
  its name, ends the moment it isn't that living one (health 0 included), and marks our run done in its stack
  (DropRun); dead and let-go foes drop theirs.
- Ragdoll runs after: 160+ s each, no crash, no level allies, the partner's body (echo) made and holding its gun.

## 2026-12-10: Onslaught's score, shop and end page (user: score kills, price the shop, kills and score at the end)
- Score (onslaught.cpp): a kill its kind's points (rifleman 100, shotgunner 150, sniper 200, machine gunner 250,
  rocketeer 300), a head shot's x2, a melee kill's x2.5; a wave cleared 50 x the wave. Earned points are also cash;
  the shop spends cash, never the score. 10 waves (kWaves) is a win. In co-op the host's score and kills go in the
  state (ons_score, ons_kills; protocol 19) and the joining copy shows them.
- How a kill was made: the death 0x205C60 (coop_world.cpp's override) passes onslaught::OnDeath the victim, the
  instigator ([esp+0x18]) and its return address: 0x1DFBF5 is the melee hit's call (0x1DFBF0, in 0x1DFA90), 0x1E79AF
  TakeDamage's (0x1E79AA). A head shot: the kill's score 0x1FF640 (esi the player's stats [0x2D12CC], plain ret) runs
  just before TakeDamage's death (0x1E796F, then 0x1E79AA) with [stats+4] the kill's flags; 0x20 is set at 0x1E78F9
  when 0x1E6EF0 (the hit part's one-hit kill: the part's +0x0A, 0 no helmet, else hits counted at char+0x380) said
  so for an attacker of type 2. Flags 4 and 8 are the blast's (0x1DF98D/0x1DF99E). 0x1FF640 has the kill counter at
  [[stats]+0x1C] (u16, flags 0) and multi kills (+0x0E, 0x800/0x400/0x1000).
- The ends: the level's complete (vf6 0x1F45B0) has no results page: "Mission Complete" a moment, mission 2
  unlocked in the save (it did on the ragdoll build's save, the first try), then the mission select. The mission
  failed page (vf5 0x1F45C0, ecx game+0x20F78) is used: its title "mission failed" (0xAC132742) becomes
  "kills n   score n", its greyed "continue mission" (0x89BE6887) how it ended; restart mission (0xA07438E8) and
  quit (0x4A8272D7) stay. Its other words: not available 0xEC31FAA6, select 0x12309FEF, confirm 0xE0CA7C5F. Unused
  ids found on the way: enemies killed 0xD11F5A72, mission time 0xD1E29B3A, mission status 0xA16EE1FE, results
  0xDD472B82, Mission Complete 0xB15A9357.
- Every Onslaught death is held now (HoldDeath); the last life's goes to the end page 5 s after the game over hint.
- The hud's strip: imgui in the card's pass at (0, xr::kScoreY 870), 640x120; xr.cpp shows it as a quad 1.5 m ahead
  of the eyes as drawn, 0.44 m up, 0.46 m wide (between the health and the ammo in the headset shot).
- The shop: three guns, a health pack (300, +1 to 3), 2 grenades (250, to 9), DONE; guns GK1 400, MGN 700, SM3
  800, MP1/RM1 1000, P90 1200, M16 1400, GRL 2000. dev_onslaught_prize_<n> buys n 3 s in and closes 3 s later.
- Tests: dev_onslaught_manual (no spawns but the control's); control "onslaught spawn | kill [head|melee] |
  end win|fail | score". Run on the ragdoll build: spawn, kill = 100; spawn, kill head = 300; (earlier run, melee
  +250 = 550); three "die": lives 2, 1, game over, end page "KILLS 2  SCORE 300" (screenshot). The head and melee
  kills there were the dev kill's labels, not real ones; the shop's card wasn't seen (dev_fakehands hides it).

## 2026-12-10: Onslaught's difficulties, lives on the hud, more in the shop, co-op back to CO-OP
- Waves to win by the game's difficulty (game+0x2014C at Start): easy 9, normal 15, hard 21, black ops 0 (until
  death). A win sets its bit in Opt().onslaught_won (black.toml's onslaught_won, saved then); a difficulty is open
  when the one before is won. (The earlier fixed 10 waves is gone.)
- The page: MISSION MODE's ONSLAUGHT now opens ONSLAUGHT DIFFICULTY (menu.cpp page 12, options_menu mode 10, rows
  kOnsEasy..kOnsBlackOps = vr_coop.cpp CoopRow 15-18), the options page loaded again as it (g_ask 4: OpenTitlePage
  then mstrPageBack OptionsMenuXbox and a back). A pick (g_ask 5) starts the mission select's level (game+0x2020C)
  at that difficulty through coop::LoadMission. Locked rows say "LOCKED: WIN <the one before> FIRST". The co-op
  page's START MISSION shows the waves too in ONSLAUGHT mode and refuses a locked one. Driven on the ragdoll build
  with the control's pad (dev_autostart moved aside, then back): the page as built, NORMAL picked, "difficulty 1,
  15 waves to win".
- Lives: a second strip in the card's swapchain (xr::kLivesX 660, 320 wide, at kScoreY), shown 0.58 m left of
  the middle and 0.24 m up at 1.5 m, 0.23 m wide: under the health packs' row in the headset shot.
- The shop: 8 buttons (4 guns, health pack, grenades, EXTRA LIFE 5000 up to 9, DONE at 7); SHG 1100, SNR 2500,
  RPG 3000 added to the guns.
- Co-op: vr_coop.cpp g_from_level (set each level logic tick, coop_world.cpp 0x1E7FF0 after onslaught::Tick);
  in the front end with coop::Networked(), the title menu or the mission select opens the CO-OP page instead, once.
  Not run (needs two players). Each player still picks Quit on its own Onslaught end page (the failed page's Quit
  isn't synced; 0x124250/0x124330 beside continue 0x1240D0 and restart 0x124190 not looked at).
- Build note: with MSYS_NO_PATHCONV=1 exported in the same shell, `cmd //c` gets no /c and the build silently
  doesn't run (the log only cmd's banner): run gradle in a shell without it.

## 2026-12-10: Onslaught: tip off, more aggressive, no spawning past walls, blue night; the museum door (not found)
- The left hand's onslaught tip off (dev_onslaught_tip brings it back).
- Aggression: roles rush, flank, cover, rush (was cover, flank, cover, rush); search after 1.5 s unseen (3); a weak
  player rushed by anyone seeing it within 25 m (15); rush to 6 m when over 8 m, every 2 s (8 m when over 10, 3 s);
  flank re-picked at 6 s (9), cover at 8 s (15); cover spots scored nearer the player (+0.25 a metre), and with none
  it closes to 12 m from over 18 (18 from 25).
- Through walls: BringIn's teleport (0x1CCCA0) put an unseen enemy on the line to the player, 30-16 m off, which
  could be inside a building or past a wall. Now only onto a spot an enemy came out of a spawner before
  (g_spawner_at), 14-35 m from the player, nearer than it was, unseen; none: not moved.
- Night: 0.5 light (0.34), tint 0.8 (0.55) toward l x (0.42, 0.62, 1.15) (was 0.62 0.74 1): mission 2's blue. No
  moon drawn yet: the post pass has no depth, the sky's draws could add one in the pixel hook (i.pos is there, ext
  has x/y free outside the hud) but its place on the sky is the open question.
- Dev, the control: "view <yaw> <pitch> | off" (xr.cpp SetDevView: the views' orientation replaced as located, the
  projection layer told the headset's own so the compositor doesn't turn it back: the first try without that showed
  black), "fire <trigger id>" (coop::control::FireTrigger: armed, its test vt+0x48 run with the place at its centre),
  "explode x y z" (Explode: the level's first explosion output, vtable 0x28EFE0, copied there and run, 0x1E1790).
- The museum door (the user's screenshot 2026-12-10 20:31, main build): not found. Output types by vtable (vt+8 their
  run): 0x28EFE0 an explosion at +0x60 (0x1E1790 -> 0x1E0970), 0x28EF14 a once-relay (0x1B4910), 0x28EF88 a
  trigger in a list toggles armed (0x1B3FD0), 0x28EB2C the objective action (0x1C2290), 0x28EEF0 0x1890E0 (AI),
  0x28F0B8 0x1C1FF0, 0x28F110 0x1B9800, 0x28EF34 0x1B4990, 0x28F0CC 0x1B7BF0, 0x28EB98 0x1BA090, 0x28EAE8 0x1C1CF0.
  The first unit's triggers blow only: D728 (-79.7 -2.3 23.2, a doorway plane, armed later) three blasts 6 m up in
  the museum (-86.7 6.3 17.4, -88.0 6.3 12.9, -91.0 6.3 16.2); CBE7 (-38.5 -2.6 66.5) one at -72.7 -2.6 63.0.
  Fired D728 (pokef its armed byte, "stand"): disarmed itself, the doors' props (90CD810C664E2800/664D2E00, hp 10,
  -79.6/-80.3 -2.1 22.9/23.7) untouched; a rocket there left them too. The museum's inside is at about -88 -2.6 18
  (a checkered floor). Its door may be the static world and the opening the next unit's. The player's place is now
  logged every 5 s ("onslaught: the player at"): a screenshot's time gives where the user stood.

## 2026-12-10: Onslaught's hud in the game's font, its loading screen, the quit's flicker (built, not run)
- ons_hud.cpp: the game's text draw 0xD8B80 (cdecl (frame, text): frame +0 x +4 y +8/+0xC scale +0x10 rgba floats;
  text +0 font, +4 UTF-16 string, +8 scale; 0xCBA00 lays out, 0xD6C00 draws shadow then colour) wrapped: its first
  call's frame and text copied ("ons hud: the game's text borrowed" logged), ours drawn with the string swapped,
  inside the hud items' callbacks (cdecl (frame, item), plain ret): health 0xD8D90 (LIVES at 40,100), ammo 0xD84B0
  (WAVE n OF m at 500,100, ENEMIES at 500,118), the top middle's text 0x1355B0 (its first call after the health:
  SCORE and CASH centred at y 24), so hud.cpp's anchor pull and growth place them with that corner. Until the game
  has drawn any text the imgui strips stand in (no wave or enemies there). Places and scale are guesses: unseen.
- The loading screen: while onslaught is asked for and not in play, any "black intel" tip text becomes onslaught's
  line; "find the shotgun" says "survive the waves"; the ids asked logged ("onslaught: loading text") to find the
  rest of its lines.
- The flicker after quitting: the night's tint applied while Active() outlived play (the loading after a quit);
  OnslaughtNight now needs InPlay(). A guess at the cause: not reproduced.

## 2026-12-10: Onslaught's hud banks, second pass (user's headset shot: too big, lives twice, score cut off) (built, not run)
- ons_hud.cpp rewritten: words in the borrowed text font at half its size; numbers through the ammo count's own
  callback 0xD84B0 (its item +0 UTF-16, +4 a style: +0/+4 an offset (zeroed in our copy), +8 the font, +0xC a turn;
  0xCB6B0 lays out), its first all-digits call copied; boxes through 0xD9480's own body (rect x y w h, rgba +0x10;
  item +0x10 a material, texture at +0x14: ours has none, and 0x26B530(0, 0) clears stage 0's texture first), a 0.55
  grey and two white lines; hud.cpp's crosshair wrapper lets ours through (OnsHudDrawing). The health's callback runs
  twice a frame: ours on every other. Banks (640x480 before the corner's pull): lives 28,92 104x26; wave and enemies
  498,92 126x46; score and cash 248,10 144x48.
- The dollar: the user's picture cut from its white (a flood fill from the edges), 48x48 alpha (src/game/
  dollar_icon.h), drawn green in the card's pass at (1460, 0) 64 px, shown by xr.cpp at the hud's 285,44 (top middle
  item: x 0.14 m left, 0.352 m up at 1.5 m, 0.072 m square), the imgui strips off once the game's fonts are borrowed.

## 2026-12-10: the crash in Onslaught's hud banks (headset): the boxes' null texture
- Tombstone: SIGSEGV reading guest 0 (host 0x100000000) in 0x2745E, from the xdk's draw (0x26B370 -> 0x26C410) under
  the batch flush 0xD4C50 <- 0xD52D0 <- 0xD6850 <- our number through 0xD84B0 <- the health's wrapper. ons_hud.cpp's
  Box had set stage 0's texture to null (0x26B530(0, 0)); the flush's draw reads the bound texture. Boxes dropped
  (they need a real texture: a solid region of the hud's own, or the hud's panel sprite stretched). The dollar is
  the imgui "$" again (green, 0.085 m), the picture's bitmap removed.
- (user, after) the boxes removed altogether: Box and hud.cpp's pass-through for it deleted.
- (later) The health's callback 0xD8D90 runs 8 times a frame (all anchored 0,0): the lives drawn on the first a
  frame (by time, over 4 ms since the last). Score and cash in one row at half the ammo digits' size (the ammo
  count's frame scale 33.07, the text's 5.33); the "$" quad at the hud's 322,27 (0.008, 0.42 m), 0.05 m. Checked on
  the ragdoll build with the control's view: one lives number, the row right; the "$" quad sits off under a dev view
  (its pose is the overridden head's), not checked in play.

## 2026-12-11: renamed Black XR (step 1, the app side; not committed)
- What players see: the app's name (strings.xml, the ragdoll build's too; the headset build's manifest takes the same
  string), OpenXR's applicationName, the fps watermark, the Builder's title, captions and messages (its Product),
  the README's title ("formerly BlackQuest"), the release zip's name (BlackXR-<VERSION>.zip) and the notes' Builder
  line.
- Kept on purpose: the package id com.slimybirch.blackquest (saves, settings, updates over the old install), the
  zip's inner folder BlackQuest/ (the Builder's updater unpacks that), BlackQuestBuilder.exe (its self-update swaps
  that name), the repo URL in Updater.cs and UpdateChecker.java (to change after the repo's rename; GitHub redirects
  the old one meanwhile), the code's "blackquest:" comments. The updaters take a release's files by .zip/.apk, not
  by name, so the new names don't stop old installs updating.
- The Builder's exe is rebuilt at the next release (its new texts are only in the source now).
- (after) The repo renamed BlackXR (gh repo rename); origin set to github.com/Slimybirch/BlackXR; the updaters' and README's addresses changed to it (old installs reach it through GitHub's redirect).

## 2026-12-15: hand melee, Quest clocks, Naszran Town's body on every level
- **Hand melee** (user: only the hand's swing): the gesture no longer presses B. vr_body.cpp queues the hand
  (VrTakeMelee); coop_world.cpp HandMelee, from the bullet step 0x1E28C0, finds the living enemy (team != 0) whose
  feet (+0xA0) to 1.8 m up is within 0.7 m of the hand (VrHandWorld) and calls the melee hit 0x1DFA90 (thiscall
  victim; 0, &dir, 0, attacker; the hand's way as dir). Sound: Sound\Banks\Anim.awd "meleeGun" (found by a disc scan;
  entry as a gun .db's: 0x0043CDC0, +4 rate 24000, +12 19616 bytes, +0x40 0x22400 an offset in the file, +0x60 the
  name; Xbox ADPCM mono). Anim.awd also has meleePunch, hit1, hit2. The AK's .db names "melee" / "meleeGun".
- **Quest clocks** (from the TimeSplitters 2 VR port, GPL: ideas only): XR_EXT_performance_settings CPU and GPU at
  SUSTAINED_HIGH, XR_KHR_android_thread_settings marks the frame-beginning thread RENDERER_MAIN (xr.cpp ApplyPerformance).
- **Naszran Town = level 5** (kMissionLevel). Its squad mate CAE is type 0x1F (name A8F68000:53B10FBC at
  0x288A10+0x1F*8), only in Levels\Level_05\Stg_0001\StLevel.bin. The level loader (0x1EE051 pushes the path
  0x28F458) requests it through 0x1F37E0 with the callback 0x1D3830 (relocates via 0xB6030, ebx the buffer, then
  files it in the resource manager's table +0xD14.. kind 0x0B, id level|stage<<8), finds it with 0x1F3CC0 (edi kind,
  esi id), calls 0x144FC0 (makes it the level's own: [obj+0x288]; not for a second package) and the type loader
  0x1C4C30 (pool, [package+0xC] the resource set, flag; ret 0xC): flag 1 sets pool+0x8528 and loads every type the
  set has; flag 0 only those the current set lacks. 0xB6030 relocates and, through 0xB5E10, registers the set's
  TEXTURE / MODELS dictionaries in 0x2D45D8 +0xC64 / +0xC90. coop_npcs.cpp EnsureCae does 0xB6030 and 0x1C4C30(...,0)
  on a copy of level 5's package, once a level, and MakeBody uses 0x1F; the last level's registrations inside the
  buffer are cleared first. Not run yet.
- **Binaural sound** (user 2026-12-15, steps 1-3): mixer.cpp MixVoice, for a mono 3D voice in the headset
  (BinauralOn): the listener from ListenerNow (the game's heading from IDirectSound_SetOrientation's front, turned
  by the head's yaw since that call, device.cpp records xr::HeadAngles there; pitch the head's own); PlaceBinaural:
  Woodworth ITD (a 0.0875 m, c 343), Brown-Duda head shadow per ear (alpha 1.05 + 0.95 cos(theta/150 * 180),
  bilinear at 48 kHz), two of their pinna echoes at half strength ((0.25,1,2,1), (-0.5,5,4,0.5)), the air's one-pole
  low pass at 22000/(1 + d/25) Hz (2.5-20 kHz), near ear up to x2 within 1 m. The voice's level is the game's
  loudest front-pair gain over its rows, put on the ears (BinauralGains); reverb sends kept. Elsewhere (flat, PC
  without a headset) the original's light HRTF as before.

## 2026-12-15: the interrogation room in the game (UPDATE_ROOM.md; prototype out/room)
- Assets: out/room's exporter (room.js exportRoom, ?export: no stills) -> tools/pack_room.py -> assets_room/
  (meshes.z: 'BXRM' records, texNN.png <= 512 px, hum.pcm the bulb's hum from the user's royalty-free
  lightsound.mp3, 10 s 22.05 kHz mono) -> tools/embed_room.py -> <build>/game/room_assets.h (CMake ROOM_ASSETS),
  read through room::Asset (vulkan.cpp). Nothing game-derived ships; the fan's sound is synthesized (room.cpp FanPcm).
- native/room.cpp: placement (the chair under the head, the table ahead; the floor from the stage on pcvr, else a
  1.62 m standing eye), the folder (pointer ray on the open folder: lifts; trigger/A edge: stays; the down arrow),
  the film on the TV (hooks.cpp SkipVideo -> game::RoomFilm: not the menus' background film; intros LO_/02_ zoom
  from 0.9 m ahead to the TV over 9 s, 0.45 s once skipped), the fan by its sound loop's clock (2.062 s a blade).
- native/room_draw.inc (in vulkan.cpp): its own pipeline layout and HLSL (glslang, checked with the SDK's
  glslangValidator), lamp/duct/door/over-door/TV spots, sky ambient, fog, ACES; drawn into both eye images in the
  theater branch; xr.cpp EndFrame (g_room_eyes) submits the eyes + the game's screen quad on the folder or TV + the
  co-op panel quad on the right page; the pointer follows (g_screen_pose). dev_noroom turns it off; a load or
  pipeline failure falls back to the plain theater screen.
- host_voice.cpp StartLoop/SetLoop/StopLoop: head-relative (DS3D mode 1) looping host voices.
- Not yet: stills captured from the game's films onto the papers; the menu music only with the folder up; the
  menus' background film hidden on the folder; no shadows or smoke in the game's room yet. Then B (in-headset
  updater, PCVR/Steam Frame).

### A's gaps filled, and B (2026-12-15, later)
- Stills: `RoomCapture` (room_draw.inc) blits the game's frame (its middle 75%, the films' bars off) into a 4x4 atlas
  of 256x192 slots every 6 s of a story film (`room::StillDue`: not the logos, not skipped, from 2.5 s in); slots fill
  in order, then round-robin; the atlas is read back and saved to `room_stills.bin` (ExeDir: 'BXRS', mask, next,
  BGRA) 8 frames later and loaded at the next start. The shader draws a slot over a mesh's still rect (flag 8,
  material `params.w` the slot, `rect` its place) once its bit is in the frame's `stills.x`.
- Menu music: `sound::SetGameGain` scales every voice that isn't the host's own (`Voice::host`) in `Render`; the room
  sets it from the folder's lift (films 1, `Leave` 1).
- Background film: `SkipVideo` (hooks.cpp) sets the player's stop byte (+0x1B9) on a film the table marks as menu
  background while `room::Shown()`. Untested: whether the front end restarts it each frame or settles on none.
- Shadows: the lamp's map, R32F 1024x1024, straight down from the bulb (90 degrees, near 0.1, far 6), drawn once a
  frame before the left eye from the opaque lit meshes (`psd`); 3x3 taps in `LampShadow`. Smoke: 12 camera-facing
  puffs from the ember's mesh centre, materials 240-251 (alpha written each frame).
- B (pcvr): `host::StartUpdate` (update.cpp) moves BlackXR.exe and its dlls from dist\pcvr to out\pcvr_running (a
  running image can be moved, not replaced), runs `BlackQuestBuilder.exe --update-build pcvr --log
  out\ingame_update.log` (Program.cs: Updater.Check/Apply, a changed Builder carries on with `--no-apply`, then the
  Pipeline with the window's saved disc), reads its "== N%" lines; OK: starts the new exe and exits; failed: moves the
  files back. `FreshDir` empties a folder it can't remove (the game's working folder). The panel's "Update now"
  (menu.cpp) and its progress go on the TV (`room::PanelQuad`). Steam Frame standalone can't rebuild on the headset
  (the game is cross-built on the PC): its notice still says to rebuild there.

## 2026-12-16: co-op room codes (epic online services), beside DIRECT IP
- The CO-OP page's top row CONNECTION (`Opt().coop_room_codes`, black.toml `coop_room_codes`): DIRECT IP or ROOM CODE.
  menu.cpp has two row lists of one length (`kCoopRows`, `kCoopCodeRows`, row id `kCoopConnection` = CoopRow 19);
  options_menu.cpp refills the page when the list changes. ROOM CODE: HOST makes a room, ROOM CODE shows and copies it,
  JOIN CODE / PASTE CODE / JOIN ROOM; the window beside the menu (VrCoopBelowPanel) switches with it.
- The transport is the co-op mod's EOS code (MIT), moved into an add-on with a C interface (`src/game/coop_eos_abi.h`):
  `eos_plugin/` builds `blackxr_eos.dll` / `libblackxr_eos.so` with the EOS SDK 1.20.1.3 (`S:\tools\eos`) and the ids
  compiled in from `coop-online.toml` (git-ignored). `coop_online.cpp` loads it at run time (beside the exe; android
  from the apk's libs); without it ROOM CODE says it isn't in the build. Epic's headers and ids are never in the source.
- `powershell -File eos_plugin\build.ps1` builds win64, linux-arm64 (steam frame) and android-arm64 and stages
  `prebuilt\eos\` (git-ignored): package.py puts win64/linux-arm64 in the release zip, the Builder copies them into
  dist (`CopyRoomCodes`), app/build.gradle adds the aar, the android add-on and a generated `eos_login_protocol_scheme`
  string (android.useAndroidX now true; desugaring and epic's androidx dependencies on). BlackActivity calls
  `EOSSDK.init` by reflection.
- Epic's platform must be created on the thread that ticks it (the main loop): made at start-up (the `--coop-online`
  switch from `dev_coop_args`) it crashed in its first tick (0xC0000005). coop::Init now posts a RequestOnline.
- Tested 2026-12-16: PCVR on the Meta XR Simulator hosted (sign-in, room 9V5KUGDK open), the Quest joined it by the
  code (`dev_coop_args`: `--coop-online <code>`): "joined room", "coop: joined EOS:...", the host saw player 1 join.
  Quest add-on and EOSSDK.init work. Not tested: a mission played over it, the menu pages on screen, Steam Frame.


## 2026-12-16: Onslaught anywhere (built, not run)
- Every level offers ONSLAUGHT (`Available`: levels 0-15). Level 0 (Veblensk City Street) runs as before; on the
  others (`g_anywhere`) the host (or offline) picks a random enemy spawner's place (place record +0x20, its +0x10
  x y z: the same read PickSpawner uses) from the half with the most other spawners within 100 m, puts the player
  there (feet +0xA0 and the world's last position +0x1C0, as Respawn does) and makes it the lives' start.
- The wall: 100 m across the ground (x, z) from that place, less on small levels (the distance of the 40th
  percentile spawner, 25 m least); past it the player is held at it, a hint every 6 s. Enemies come from spawners
  outside it (weighted 8 / 2 / 0.3 by 40 / 80 m past the wall), inside only when none outside is free; Think's
  search brings them in.
- Co-op: the joining copy waits for the host's wave 1, then takes the spawner place nearest the host's feet (player
  0) as the centre (same level, same list: the host's pick) and moves its player there.
- The dev marker and the ragdoll test build still turn on only level 0's (`Wanted`); the others only from the menu.

## 2026-12-16: Onslaught, every enemy in sight shoots (built, not run)
- Think: a clear line from the enemy's head to the player's eye within 150 m (was 60 m) is `los`; with it none of our
  runs (rush, flank, cover, search) is put over the game's fight and any of ours is dropped (Arrive): the game fires
  only from under none (2026-12-10 runs). The moves stay for the enemies out of sight.
- The perception wrapper (coop_npcs.cpp 0x1AD440): after the game's, an Onslaught enemy with `los` and no target
  (perception +4 0 or -1) gets the player's character there (onslaught::SeenTarget). Its log line gives the
  perception's offset from the controller (+0x280 is thought to be perception +4: to confirm from it).
- Not done: the co-op partner as a forced target (the line is to this copy's player alone).
- (same day, later) Bursts and cover: an enemy in sight fires 5-8 s (`fire`, the forced target on), then 4 s to cover
  nearer its target (FindCover's `toward`: a spot under its distance less 1 m; none: 5 m in, or crouched within 12 m),
  then fires again. The run to cover isn't cut by the game's engagement (the 4 s rule waits for `cover_until`).
  Reloading is the game's own (not forced).
- Co-op partners as targets (onslaught Targets): this copy's player (up) and each partner's body on the host
  (coop::npcs::Body under PartnerScope, alive, PartnerFeet); each enemy takes the nearest with a clear line, its
  character forced on the perception (SeenTarget returns it).
- (same day, simulator runs, PCVR on the Meta XR Simulator, dev_mission 1 + dev_autostart + the new marker
  dev_onslaught_anywhere: every level's Onslaught without hands) Anywhere worked on level 1 (a random spawner place,
  walls of 40 and 58 m, spawns 42-121 m out searching in). The perception is at controller +0x700, its target at
  +0x704 (0x1AD440 writes [edi+4], edi = controller+0x700); forcing it alone: no shot in 40 s at 9-15 m.
- **Why**: action 34's test 0x19C0E0 reads controller +0x280 (-1: push 22, idle/search; else 0x18AAA0 picks 35 or 36,
  the fight). The controller's four slots are +0x160, +0x1C0, +0x220, +0x280 (0x60 each, 0x1D21F0 sets them up,
  byte +4 their index); +0x280's dword holds the chosen target's squad slot ([AI]+0x22974, the player in slot 3
  here). Set with the forced target (when -1): the enemies fired, the player 1200 to 732 in the first bursts.
- Think's `engaged` (controller +0x280 != -1) reads the same field: right after all.

## 2026-12-16: Onslaught's time of day, caption, wall, distant pop (user's Quest run of missions 2 and 3)

- **Wall**: 100 m always (`ArenaRadius`); the level's own edges stop it where it can't reach (was the spawners' 40th
  percentile, 25-100 m).
- **Time of day**: random per level load (`LevelReset`): 0 night, 1 an overcast morning, 2 mid afternoon. The shader's
  ext.w is now 2 * colour + amount (0 moon blue 0.42 0.62 1.15, 1 grey 0.86 0.92 1.02, 2 warm 1.15 1.0 0.8), ext.z
  the light (night 0.5, morning 0.85, afternoon 1.05). Level 1 (the border crossing) is night already: night there is
  the mission's own (no darkening), the day looks x1.8. Co-op: the host sends 2 + the look in its `onslaught` byte
  (older copies read it as on/off, no size change); `coop::OnslaughtHostLook` on the joiner.
- **Caption** (MainUS.bin read from the ISO, Language/Strings): on every level, in play, the levels' names
  (B84D4A47 treneska border crossing, BF208E5E naszran town, 56432B6B naszran foundry, 512EEF72 graznei bridge,
  C827BEC8 tivliz asylum, C191F2E3 spetriniv gulag) -> "onslaught"; any "dd:ddhrs" -> the look's time (23:40, 07:10,
  15:20); objective-like strings (find/eliminate/destroy/reach/...) -> "survive the waves". Veblensk keeps its name,
  "4 days earlier" -> "onslaught" as before.
- **Co-op screen**: the mission row shows the name alone (the mode has its own row).
- **Distant pop**: from 100 m (audible.cpp `from`, was 75: heard with the shooter in sight).
- Not done: mission 2's start audio (not found: level speech is Speech.bks/speech.slb, music Music.bks per level).
- **Enemies that didn't fire** (Quest log, mission 2): bursts ran with the player's health unchanged; the forced target
  was written only when perception's target was empty, so ones holding another target never turned. Now forced over
  any other target, and +0x280 set to the player's squad slot whenever it differs. Also: enemies the game was already
  fighting (+0x280 set) but with no clear line got our rush every 2 s, ended by the game in ~1 s ("run ended by the
  game", mover state 4) and sent again; now left to the game within 40 m, and any run the game ends rests 3 s.
- The loading screen asks "mission briefing" (9ADFB9DD) on mission 2: likely the audio the user heard, unconfirmed.
- **Mission 2's radio talk** (not found yet): not the level's triggers (all but visibility zones, outputs 28EB40, and
  the scene's look, 28F0E0/28F0A4, are disarmed from the first logic tick, which runs 0.5 s after play begins). Not
  CDirectSoundStream (no stream goes active in play). Sounds play through buffers from the sound library (0x08xxxx);
  dev_dumpsound now logs each play's 3d flag and the stack's code addresses. At play start (simulator, mission 2):
  a 16 kHz mono 62586-byte clip (stack 08FC42 08E4A9 08EAAA 081FF1 082069 ...) and a 32015 Hz pair of 110336-byte
  buffers, not looping (stack 08FC42 0825E9 0BD312 08EAAA): either may be the radio; all report 3d 0.

## 2026-12-16 (later): Onslaught doors, pop-in, night levels, enemies coming in (user's second Quest run)

- **Doors** (user: put in a building, out only by blowing the door): the arena only at spawner places with open sky
  (`Outdoors`: a clear line 1.7 to 30 m up); mission 2: 46 of 52.
- **Pop-in** (things unseen until a point minutes in, then all at once): the scene's look triggers (outputs 0x28F0A4
  `0x1C22E0` world+0x5C98, 0x28F0E0 `0x1C2370` world+0x5C90; vtable slot 2, thiscall, ret 4) are only crossed walking
  from the start. After the arena's teleport the look trigger whose box (+0x70 axes, +0xA0 offset, +0x130 half sizes)
  is nearest the centre has its look outputs run (BeforeLogic, now given ctx). Simulator: run, 99 m from its box;
  the pop-in itself not seen there.
- **Night levels** (the border crossing's "day" was a lighter night: the sky stays night): night levels (level 1) roll
  night only; the x1.8 lift removed.
- **Enemies** (headset: forced every 0.2 s for 12 s at 23-31 m, health never moved; stop, go):
  - MoveTo moves in steps of at most 12 m; each step arrived, Arrive popped the run, the next tick sent another:
    stop, go. Out of sight now: straight at the nearest player (the chase place kept, `Foe::chase`), the next step
    given within 5 m of the last one's end; stalled 3 s (no line where its way ends): 6 s to a place round the player
    (AroundPoint). The search to the last known place and round it is gone.
  - Engaged by the game with no line of ours: +0x280 set -1 (its fight stood them still, 40 s at 27 m), our run not
    ended by `engaged` unless in sight; a run the game ends rests 3 s only when in sight.
  - Simulator, mission 2: in from 117 m, firing (top action 20) at 11 and 27 m, the player 1200 -> 862 -> 550 -> 103,
    down. `onslaught ai: ... firing?` logs each firing enemy's top action, +0x280 and perception every 1.5 s.

## 2026-12-16 (third run): Onslaught sections, enemies readying their guns

- **Nobody fired (headset)**: the firing ones sat in action 31 (vtable 0x28D4F4, object brain +0xAF4; update
  0x19D470): the gun readied (the controller's weapon, list +0xD20 index +0xD25, its +0x04 with char +0x8C) only once
  the mover stands (+0x850 0 or 8, else waits, 0x192500(0)); our chase kept the mover going. Now: 31 on top -> no
  order of ours and the mover given its own place (`StandStill`, 0x18D4B0) every 0.7 s while it moves. Action 20's
  object brain +0x9C0 (vtable 0x28BC90). The brain's action table: brain +0x718 + id*4 (0x182AC5.., the brain +0x940..).
- **Fire range**: the line test for a target within 45 m (was 150): in sight at 110-118 m on open ground they stood in
  the game's fight (action 30) and never came. Past 45 m they come on as unseen.
- **Sections** (user: anywhere in the level, the farm, the bridge; sections 1-3 under ONSLAUGHT): the ONSLAUGHT page's
  SECTION row (menu.cpp kOnsSection, vr_coop.cpp row 20; mission 1 one only). Section n: n - 1 units on from the
  start, stepped as the co-op rescue does (`coop::world::StepToUnit`: the next slot loaded, ActivateNext 0x1C7620,
  Advance 0x1B73B0), then the arena picked (the waves' clock from then; 40 s at most). Mission 2 has 5 units
  (world+0x5AF4 +0x11); section 3 reached in 0.4 s, the player at -422 10 121, standing. dev_onslaught_section_<n>.
- Open: the pop-in (the look trigger fired, still seen); mission 2's day (night levels roll night only: its sky).

## 2026-12-16 (fourth run): sections by units, groups, enemy grenades, the hud's words

- **Hud words gone** (headset screenshot: WAVE/ENEMIES/LIVES/SCORE missing, the numbers there): ons_hud.cpp borrowed
  the first text draw's frame, now the caption's at scale 0.000 (5.333 before): borrowed only at scale > 1.
- **The dollar** 5 in too low: xr.cpp at(0.008, 0.547) (was 0.42; metres at 1.5 m).
- **Sections = units**: the SECTION row runs 1..the level's units, learned as it loads (world+0x5AF4 +0x11) into
  onslaught_units.txt in the app's folder (mission 2: 5, known); unknown: up to 8, cut at the load.
- **The current unit's spawners only** (`g_unit_list`): the logic manager's two spawner lists (+0x18 counts, +0x78
  arrays) are the two loaded unit slots' (world+0x49D0 + k*0x880, +0x08 the unit). Section 2 of mission 2: unit 2 in
  slot 1, 5 spawners (52 in the other); its enemies' runs ended at once (mover 0/2), stuck 57 m off: a poor section.
  Section 3: unit 3 in slot 0, 42 spawners, fine.
- **Groups**: each wave 2 (3 from 6 enemies) places among the spawners 0-80 m past the wall (else 25-110 m), 60 deg
  apart at least; each spawn x12 near (30 m) the next group in turn, x0.15 elsewhere.
- **Enemy grenades** (`ThrowAt`): the game's maker 0x1DD000 (edi the pool; mtx, velocity, 3, 0) from 1.6 m up, a
  path landing at the player's feet in 0.9-1.8 s (g 9.81 assumed); as a burst starts 8-28 m, 35%, 15 s an enemy, 5 s
  in all; none with another enemy 8 m from the landing. Simulator: thrown at 20 and 17 m; the first's blast killed an
  enemy 8 m from the player (the player unhurt: short, or the radius): the landing not measured.
- Within 20 m with no line of ours the game's fight is kept (its own target), no order of ours.
- Hud words, take two (headset screenshot 2026-12-16, level 8: no sized text draw by wave 1, so the stand-in strips
  stayed: LIVES and SCORE, no WAVE/ENEMIES): the first text draw borrowed again, its scale set to 5.333 (the earlier
  runs') when under 1.

## 2026-12-17: explosions light the world (user: "light sources give off light and shadows, as well as explosions")

- The blast: 0x1E0970 (cdecl-ish: [esp+8] its place, a float3; xmm2 its damage radius, maxss with [0x28B524]; eax a
  kind, cmp 0x0D). Callers: 0x1E17E1 (level explosion outputs, 0x1E1790), 0x1805A6, 0x1E15FF, 0x1E2F2D, 0x1E35B1
  (near the rocket's 0x1E35F0), 0x1E375E, 0x1E41DF, 0x1E5B14 (projectiles). Found from the explode output's run
  (0x1E1790 -> 0x1E0970), its args read from its first lines. Wrapped in vr_lights.cpp (X86_FUNC override, no
  recompile): the newest blast's place and reach (2x the radius, 8-30 m), fading over 0.7 s (exp(-t/0.22), flicker),
  colour 1 0.58 0.24 x 3.2. Log: "light: blast kind ..." (first 30).
- The light (vulkan.cpp): fixed-function light 7's constant slots (lt[49..55]) carry it on the world's lit draws (not
  additive ones, not fixed-function draws using light 7): the inverse of eye_m · VP_game · P_game (rows 49-52, final
  clip back to the game's view space), the blast in view space + reach (53), colour + on (54), the host viewport (55,
  kept by SetViewport). The pixel hook rebuilds its view position from SV_Position, the normal from ddx/ddy, and adds
  colour × distance falloff² × (0.3 + 0.7 facing). No shadows yet.
- Dev: control "light x y z [radius]" lights it alone. Sim check: 5 m ahead, 1.1 m down came out as view (0 -1.1 5),
  on screen at 1079 785 of 1728x1296 (left eye), depth 0.984: the chain is right. Not seen on screen (the PC's display
  was asleep: screen captures black). Not yet seen with a real blast.
- Seen in the sim (2026-12-17, mission 1's forest, the light held 5 m ahead): first too faint (3.2, falloff², 0.03 glow:
  the forest's textures are dark). Now 5.0 × exp(-t/0.22), falloff smoothstep(1 - d/r), glow 0.12 × facing: the ground,
  grass and trunks around it lit orange. dev_lightdebug paints reach (red), facing (green), distance/10 m (blue): it
  showed the place right. "light: N draws lit in the last second" (first 10): ~55,000 a second, all the world's.
- Street lights (user 2026-12-17, PCVR first): the game has no light objects for its lamps. D3DDevice_SetLight
  (0x26AE50) is never called on level 0 (logged: none); a scan of every committed guest page for RenderWare RpLight
  headers (type 3, subtype 0x80/0x81/0x82/1/2, a frame, radius, colour) found only noise (14 hits, all zero radius
  or colour, at 0 0 0). The lamps are baked: lit textures, prelit vertex colours, glow sprites. Real light from them
  needs their places from elsewhere (placed by hand per level, or found from their glow sprites).
- Shootable bulbs: props (the control's "props"), but on level 0 the 1-hp props near the start are a wall of window
  panes (a grid at x -10, y 0.3-2.3); a prop's list entry carries no sign of being a light (an id hash, kind, state,
  health, place). Telling bulbs from glass needs their models' names: not looked for (user: move on to sun and moon).

## 2026-12-17: screen-space lighting, sun and moon (PCVR; user: "TimeSplitters-style")

- vulkan.cpp kLightHlsl/LightPass: once per eye, before the first gun (mark 2) or hud (overlay) draw, else at the
  eye's change (BeginEye) or Present: the eye's colour and depth targets copied (Feedback) and a full-screen pass
  draws over the colour. Matrices kept from the eye's first listed world draw (LightKeep: final clip <-> the game's
  view space, as the explosion light's; the game's view; the host viewport). Per pixel: its view place from depth,
  its surface's way from the nearer of each pair of neighbours, lit from the sky's light (world 0.35 0.82 0.45, y up,
  a guess: to match each level's shafts later), shadowed by 24 steps toward it over 8 m against the depth image
  (screen-space shadows), ambient occlusion from 8 neighbours out to 0.5 m (0.55). colour x lerp(1, shade + light x
  lit) x ao: moon 0.33 0.41 0.6, shade 0.82 (looks 0 and Veblensk City Street, the forest); overcast 0.3 0.31 0.33,
  0.85; sun 0.62 0.55 0.42, 0.78 (game::SkyLook, onslaught.cpp). Not on Android.
- Dev: dev_lightingdebug (red lit, green not shadowed, blue ao), dev_nolighting (off). Log "lighting: pass on ..." (4).
- Seen in the sim (mission 1's start): the debug view right (the ground lit, foliage shaded); the look: moonlit
  patches on the ground, dark under the trees. Sim frames ~33/s with it (the sim's usual).
- Tuned (user 2026-12-17): Veblensk City Street (level 0) is evening: SkyLook 3, a low soft sun (world 0.62 0.38
  0.69; 0.5 0.34 0.2, shade 0.86). Half resolution + governor (option vr_light_half, GRAPHICS' LIGHTING row: on by
  default on the Quest, off on PCVR and the Steam Frame): the factor (shade, light, ao) drawn at half size into
  light_half_ (RGBA8, halved; grown only, the GPU idle first) and the colour times it filtered up; LightGovern at each
  present: a second under 92% of the headset's rate drops a quality step (3: 24 shadow steps, 8 ao taps; 2: 12, 4;
  1: 8, none; 0 off), five seconds at 98% raise one. The lighting now runs on the Quest too (half res there).
  Seen in the sim: the governor went 3 -> 0 in 3 s (the sim runs ~35 of 72 fps); dev_lightnogovern holds it at 3:
  Veblensk's start warm and soft at half resolution, no blocks seen. The Quest build not built yet (user: wait).
- (user 2026-12-17) An orange flicker as Veblensk loaded, better after: the pass began with the first frame of world
  draws (still loading) and kept the eye's first world draw's camera; then the governor took it off. Now the last
  world draw's matrices before the pass (LightKeep on each, same-size targets), and the light waits for 2 s of frames
  with the world drawn, then fades in over 1 s (light_fade_ into sun.w, ao too). Half resolution + governor always
  (the option and GRAPHICS' LIGHTING row removed: full resolution was too dear). Lighting on the Quest too.
- (user 2026-12-17) The moonlight flashed on and off each frame: the game draws the world twice per eye, into the
  eye's image and again into a quarter-size copy (522x392 by 2088x1566, its glow); LightKeep kept the last, so the
  pass lit the copy every other frame. Now targets under 800 wide aren't kept. Two captures in a row both lit. Moon
  toned down: 0.2 0.26 0.4, shade 0.88 (was 0.33 0.41 0.6, 0.82: too blue). The Quest build installed earlier has
  the flashing too (not rebuilt).
- (user 2026-12-17) Still the ground flashing blue: two more causes. (1) The last world draw's camera varied (parts of
  the world through other projections): back to the eye's first world draw on its own image (LightKeep returns while
  pending on the same target). The pass also runs before any Clear or Copy (the game clears depth for the gun).
  (2) The half-resolution factor image was one for both eyes: full resolution (dev_lightfull) was steady in 4
  captures, half flickered (one frame strongly lit, three not). Now an image per eye (light_half_[2]): 4 captures
  steady. The barriers looked right (Transition's masks); the cause of the shared image's trouble not pinned down.
- (user 2026-12-17, the real cause) The renderer draws the eyes interleaved, in batches (a few dozen draws of the
  left, then the right, and back: logged "world draw eye 0 x64, eye 1 x18 ..."). The pass ran at each change of eye
  (BeginEye), so right after the world's first draw, and whether a later trigger relit it depended on the batches:
  the flicker. Also the gun is drawn right after the world's first draw (so not a trigger). Now all of it is per eye
  (light_pending_/rt/ds/inv/fwd/v/vp [2], LightPass(e)); triggers: the eye's hud draw, the game reading the eye's
  world image or depth (BindTargetTexture), a clear of them, any Copy, Present (both). Once an eye a frame
  (light_done_). Measured on the sim's captures (blue in the view, 14 in a row): before 20.2-34 jumping, now 18.8
  every one; dev_lightingdebug's colours cover the whole world.
- (user 2026-12-17) Lighting off on the Quest (LightKeep under !__ANDROID__): its 10 s run (screenrecord) had the
  governor take it 3 -> 0 in 2 s at 36-50 fps of 72 as play began, never back; the user: too dear to be worth it.
  The explosion light (forward, in the pixel hook) stays on the Quest. PCVR keeps half resolution + the governor.

## 2026-12-17: pcvr grenade take, onslaught random spawn spots
- PCVR took no grenade: the floor guard (vr_grenade.cpp) compared the hand's local-space height (steamvr's local
  origin at the head) with VrStandTop, read from the floor (stage space, xr.cpp g_head_y): "2.46 m under the standing
  head" on every grab. Now the hand is measured from the head, then put in the head height's frame (xr::HeadHeight).
  The Quest's frames agree (local), unchanged there.
- Onslaught section 5, mission 1 (PC log): 3 spawners only, enemies 105-217 m off outside the 100 m wall, never
  reached the player. Now each spawner-made enemy is moved at once (teleport 0x1CCCA0) to a random spot 30-70 m
  from the player on its group's side: FloorAt ground, Outdoors, inside the wall, unseen (SeenByAny), and a clear
  knee and chest line within 30 m to a place the player has walked (g_trail, every 4 m). 40 tries, else the spawner
  and BringIn as before. Logs "onslaught: placed at random" / "no random spot".
- Onslaught last enemy marker (2026-12-17): onslaught.cpp sets its place (feet + 2.1 m) each wave tick while it is the only one left (g_left 1, all made); vr_tags.cpp adds it as a red tag (coop::Tag.enemy, never sent) on the partners' tag quads, through walls.
- Onslaught shut sections (2026-12-17): level 5 section 6 started in three basement rooms with no way out (PickArena: 0 of 3 spawner places under open sky, it used them anyway). Such a section is now written to onslaught_shut.txt (level 5 section 6 built in) and the SECTION picker (vr_coop.cpp case 20) steps past it.

## 2026-12-18: portingpete's HD Reimagined list (1,161 textures, ours 567)
- Source: github.com/portingpete/Black-2006-Recomp textures/black-hd-reimagined.map (MIT; tools/hd_map_portingpete.map
  and .LICENSE; found through guilhermehanti/BLACK-XBERecomp-HD-Textures, which has no licence: facts only). Lines
  "key w h fmt pack_file". The key (learned from portingpete/xboxrecomp, branch black, src/nv2a/kelvin/kelvin_gpu.c
  tex_pack_index, MIT): FNV-1a 64 over the top level's bytes taken as little-endian 64-bit words (not bytes), DXT1/3/5
  and P8, 16 x 16 and up. Checked: 31 of 32 textures both lists pair agreed (dev_hdkeydump wrote their guest bytes).
- tools/hd_fnv.py makes tools/hd_fnv.txt ("key file pack_file": a pack file ours converts reuses <our hash>.ktx2, 540;
  552 others become pp-<name>.ktx2) and tools/hd_ours.txt. The converters (builder/HdPack.cs, ondevice HdJob.java)
  make the pp- files and copy them as textures_hd/fnv.txt, ours.txt. Builder --convert <pack> <dest> does only that.
- Loader (native/vulkan.cpp hd::): a texture ours has no file for looks its key up at upload (Theirs) and is aliased
  to their file. Ours wins where both have one; "hd: lists differ" logs a different pack file (4 in a mission 1 run).
- Protected (user: shells, grenades, AK rounds, M67, right sides): every texture the gun list draws (mark 2) is kept
  from their list (Protect: learned at the draw, hd_protect.txt; 7 seeded from earlier "gun list texture" logs). Our
  own images (M67, M433, AK round, stock bakes) are host images, never the pack's.
- Leaves gone (user): the pack is PS2 alpha (128 opaque). For theirs only, where the game's texture reaches alpha 200+
  and the BC3 file's endpoints top out at 150 or under, the endpoints are stretched to 255 at Read (linear in BC3).

## 2026-12-18: learned from Black-VR (Bassquake, MIT) and blackVR (dpusceddu, MIT)
- Black-VR's speed: its dynamic resolution and eyes drawn in turns, both already ours since 2026-12-08. The Quest log
  showed ours flipping turns/both every 3-8 s; now (dynamic_resolution.cpp) both eyes again that falls short within
  8 s holds the turns 30 s, doubled each failure to 240 s, reset after 60 s of both eyes (Black-VR's ceiling idea).
- Silencer by hand without the game's animation (user; blackVR's in-hand silencer): the end of the barrel gripped
  (the gun's type owned) brings ours into the off hand, it glides 0.3 s onto the muzzle and the gun's flag is set
  (weapons::SetSuppressorHeld, a click: sound::Cue(1)); a grip on the fitted one clears the flag and leaves ours in the
  hand (Cue(0)) till let go. vr_silencer.cpp; the game's own draw shows it fitted.
- AK mirrored (blackVR's way): VrMirror (vr_gun.cpp) gives the AK's gun draws a copy with x and the packed normal's x
  turned (mesh +x is the player's left), winding turned (list: 2nd/3rd swapped; strip: first index repeated). Rack
  point and its outward way (vr_reload.cpp g_parts, VrPartsOf) and the eject port (PortOf) cross to -x. VR SETTINGS,
  WEAPONS, AK-47: HANDLE ON THE RIGHT / ORIGINAL GAME DESIGN (vr_ak_original). Simulator: both AK draws mirrored.
- Control channel: give <CODE> (weapons::GiveCode).
- Owed rack (user 2026-12-18, blackVR's NeedsRack: its fore-end grip is off till racked): an empty gun locked back
  (g_locked/g_spent) given a fresh magazine (g_pending > 0), magazine guns only (no shells, launcher, revolver,
  M249), owes a rack (vr_reload.cpp g_rack_owed, VrRackOwed). Meanwhile vr_gun.cpp's fore-grip doesn't take hold
  (nor the carried grip), and a fresh grip within 12 cm of the handle's zone or the fore-grip's stretch starts the
  rack (pulled back along the barrel from wherever the hand is). Logs "owes a rack", "grip left to the owed rack".
  Not tried in the simulator: infinite ammo is on there (the gun never empties).
- Arms (user 2026-12-18, blackVR's, MIT: src/vr/rig.h FollowingElbowPole, SolveGraspArm; openxr.cpp LocateBody):
  - Elbow way (vr_gun.cpp VrPoseArms): down-and-out (side*0.6, -1, 0.3) plus the away-from-thumb way (the controller's
    -y, to C by Uᵀ) at kElbowRoll 0.7, both square to the shoulder-wrist line, no state kept (was: hand line, body and
    outward ways weighed by reach, eased 70 ms). A tracked elbow is followed from 1 cm off that line, wholly from 4 cm.
  - The off hand on the gun: the forearm straight in along the hand's own line, the upper arm at most 65 degrees off it
    (kGraspBendMax), the shoulder moved to fit (the mesh has no shoulder).
  - Body tracking (xr.cpp LocateBody): XR_FB_body_tracking (+ XR_META_body_tracking_fidelity, high) when offered, the
    lower arms' joints (XR_BODY_JOINT_LEFT/RIGHT_ARM_LOWER_FB) in local space, tracked bit required, fresh 0.1 s
    (xr::Elbow, game::VrTrackedElbow). Quest: com.oculus.permission.BODY_TRACKING in both manifests, asked once by
    BlackActivity.bodyTrackingAllowed (host::BodyTrackingAllowed, at most once a second). VR SETTINGS, WEAPONS,
    ELBOW TRACKING: BODY TRACKING / OFF (PLACED). Simulator: tracker made at high fidelity, no tracked elbows given.
- Fingers closing on what the hand holds (user 2026-12-18, blackVR's WrapFingers, MIT; vr_gun.cpp CurlFingers' Wrap):
  the held thing a cylinder along the knuckle line (lat) or a ball, its middle 85% of the way from the wrist to the
  knuckles' middle and 1.2 cm plus its radius out on the palm's side (lat x wrist->knuckles); each finger joint bent
  from kOpenFlex toward kFistFlex (48 steps, 8 halvings) till its bone's end (the next pivot, or 80% of the bone before
  for the tip) is 9 mm off the surface. Radii: grenade ball 3.0 cm, silencer 1.6, speed loader 1.9, launcher round 2.0,
  magazines 2.0 (pistols 1.3). Was: set curls (0.35-0.65) or the game's own pose on the gun. Simulator: logs "closed on
  a cylinder 2.6/4.0 cm round" for the Glock's and AK's; the held hand out of view there.
- Two-handed pistols (user 2026-12-18, blackVR's supports[] grasps, MIT; vr_gun.cpp kPistolFits): the Glock, M9 and
  magnum's off hand placed and closed as blackVR fitted it. Their gun frame is ours turned half about up (x, z
  negated); their palm is from the model's root, taken as row 111 (the row before each pistol's first own bone: M9
  magazine 114, Glock rounds 114, magnum hammer 114) at the mesh's origin. Our hand's frame from its mesh (HandAxes: F
  wrist->middle knuckle, T the knuckle line square to F, P to the thumb root's side; palm the wrist/knuckle midpoint)
  is moved onto theirs (left_delta in VrPoseArms); fingers: their absolute curls as bends (each bone's less the one
  before's) in CurlFingers' grasp; thumb: each bone turned onto their way (-x fingers, -y thumb, +z palm). Simulator,
  Glock seen side on: "palm moved 5.2 cm, hand axes right-handed", the hand on the grip's left panel, fingers round
  its front.
- Rack grasps (user 2026-12-18, blackVR's racks[], MIT; vr_gun.cpp kRackFits): the Glock's and M9's slides and the
  M16's T-handle (M45, BNS too). Placed as the pistol grasp (place_fit) but anchored on the slide's or handle's own bone
  (vr_reload.cpp's rack bone: Glock 120, M9 117, M16 84), so the hand rides it back; the game's laid rack grip
  (LayGrip "rack") skipped for them. Fingers and thumb from their fit while the slide's held. Their palms in our mesh:
  Glock (0.022, 0.080, -0.052) on the slide's top-left ahead of the rack point, M16 (0.068, 0.124, -0.085) left of and
  above the T. Simulator: "rack grasp" logged for GK1 and M16, the hand over the slide's top-left / the receiver's rear.

## 2026-12-18: PCVR update as a prompt
- update.cpp: the startup check keeps the release's notes (JSON "body", JsonString unescapes; Changes() takes the
  "## What's Changed" list's "- " lines, ** dropped). host::UpdateOffer (tag, changes; while CanUpdateHere, not under
  way, not put off) and DismissUpdate (LATER: this run only).
- menu.cpp: a card in the settings panel after the first launch's setup: "BLACK XR vX IS OUT", WHAT'S NEW (this
  platform's lines, the "All:" / "PCVR / Steam Frame:" prefix dropped, Quest-only ones left out; 8 at most), UPDATE NOW
  (host::StartUpdate, as before) / LATER; drawn on a solid fill. xr::SetPanelFront puts the panel over the menu (as
  dev_panelfront) while it's offered or under way; vr_body.cpp opens the panel on the title menus for it (it was
  shut on the main menu since 2026-12-09).
- dev_update_offer in the app folder pretends v9.9.9 (the real release's changes): the prompt's test.
- CMakeLists.txt: VERSION a configure dependency (build-win had kept 0.8.1, so 0.8.3 looked newer).
- Simulator: the card over the main menu, WHAT'S NEW with v0.8.3's line, UPDATE NOW / LATER. The update itself (the
  Builder's --update-build) still untried end to end.
- The update's disc (user 2026-12-18: "couldn't find the disc", Black.iso beside the game): the Builder's
  --update-build only used its window's saved disc (%LOCALAPPDATA%\BlackQuest\builder.txt, empty here). Now the game
  records the image it loaded (game_files.cpp -> host::SetLoadedDisc) and passes it as --iso; the Builder takes it,
  else its window's, else BLACK_ISO, dist\pcvr, the game's data folder (%APPDATA%\slimybirch\blackxr), the repo root,
  and saves it as the window's. Tried: BlackQuestBuilder.exe --update-build pcvr --iso <the data folder's Black.iso>
  found it, rebuilt dist\pcvr, "== OK". The in-game button's restart still untried.
- The in-headset update run end to end (simulator, 2026-12-18): dist\pcvr\BlackXR.exe with dev_update_offer, the
  control channel's new "update" (host::StartUpdate, as UPDATE NOW): the card in front (91% "reading the guns'
  animations"), the Builder rebuilt in ~30 s, "rebuilt; restarting", the new exe (built 12:50:59) up in the headset.
  The progress card given the solid fill too. (Run from build-win it can't: the exe moved aside is the build folder's.)

## 2026-12-18: GitHub issues
- #2 ALVR floor (GoldSrc3): the view 1.5 m up with ALVR's "Local floor"; its "Local" at 0 m fixed the view but read
  as always crouching. The view was the headset's local height added to the game's eye, which took local space's
  origin at the standing head (the Quest's, steamvr's start); ALVR's local floor puts it on the floor. Now (desktop,
  stage space known) xr.cpp keeps local space's origin over the floor (stage head less local head) and VrViewLift
  adds origin - standing top: the view is the head over the floor less the standing height, wherever the origin is.
  And vr_body.cpp takes the standing height again when the floor-measured head jumps 40 cm in a tick (a recentre with
  no event: the old top kept "crouching"). Simulator: head 1.70 top 1.70, the view as before, no jumps.
- #1 an ISO with spaces (C0br4, v0.5.8): xdvdfs.py and animgrips.py take a quoted path with spaces and brackets fine
  (tried on "Black copy (USA).iso", a hard link); build.bat echoed %ISO% inside a ( ) block, where a ")" in the name
  ends it: now outside any block. (The test wrote S:\BlackQuest\assets\default.xbe again from the data folder's
  Black.iso: its certificate-undone sha c5bfed25... is disc.txt's, the same code and data.)

## 2026-12-18: the SPAS's folding stock (blackVR's, MIT) and its shoulder anchor
- vr_spas.cpp: blackVR's src/vr/spas_stock.h ported (StockPose: arms 155 degrees about kStockPin {0,.03475,.061}, the
  plate 115 more about kPlatePin {0,.082,-.1332} past 55% open; their frame = ours with x, z negated; SpasStock's grab
  (arms or plate within 5.5 cm), swing by the angle about the pin, detents at 3.5%, spring back 4/s). The vertex runs
  from their vr.cpp: black finish (last index 4971) arms 987+260, plate 1247+247, arms 1494+964; silver (4972) arms
  3749+1224, plate 2683+247; each checked on row 108 (Shotgun_Root), weight 255, in the stock's box. Bent on our copy
  of the draw (VrMirror -> VrSpasBend; normals DEC3N 11/11/10 repacked), never the game's memory.
- Hand: their overhand grasp (palm rotation arms * {.4798,-.3746,-.4882,.6253}, palm {-.0146,.115,z+.0033}, curls and
  thumb kStockFingers) through place_fit on row 108; vr_reload.cpp runs VrSpasTick in the hands' frame (its grips its
  own while held); the fore-grip doesn't take hold then.
- Anchor (ours): the butt (the plate's pad unfolded, model) through row 108 into the viewmodel (C before K), then from
  the game's grip along its gun axes (VrGunPose: rest, G) = the hand's axes; in HandInCamera the gun hand's shoulder
  (head + 17 cm right, 6 back, 24 down, yaw-turned): within 16 cm (21 to let go) the gun turns about the hand so the
  butt sits on it; the one-handed kick and spread off while shouldered. Simulator: vertices found (black), the stock
  open side on; the butt 16.5 cm back, 3.9 up, 2.5 aside of the grip. The shouldered state untried (fixed test hands).
- Control channel: "spasstock open|fold" (tests).

## 2026-12-18: rolled back after the user's run; a PCVR crash
- Taken out (user): the SPAS's shoulder anchor ("a no-go"; the stock still folds), blackVR's two-handed pistol and rack
  grasps (back to ours: the game's laid grips; "the hands wouldn't move with the pistol slide ... the fingers didn't
  grab the charge handle"), the silencer by hand (vr_silencer.cpp back to 3f4307f: the game's attach and detach).
  Kept: the arms (elbow way, grasp bend, body-tracked elbows) and the fingers closing on held items.
- PCVR crash 22:13 (0xC0000005 at exe 0x99a280, dump BlackXR.exe.24300.dmp): TakeDamage's body (sub_001E74B0) read
  [ecx+0x268] with ecx 0. Its caller was ours, cheats.cpp CheatTakeDamage's AK path: when the AK's extra 20% kills, the
  hit runs again from a sliver with esp restored but not ecx, which the first call left as 0. Now ctx.ecx = victim
  again. Traced from the dump: a small Python minidump reader (the exception context: rdx 0, r8 0x268, rsi the
  context), the function's prologue (8 pushes + 0x38) putting its return at rsp+0x78 (RVA 0x93160), that caller's
  disassembly writing 0.001f to +0x2F0 (kCharHealth) before the call. llvm-objdump: the NDK's.

## 2026-12-18: P90 magazine and magnum speed loader held as blackVR's
- From blackVR's notes (its numbers are poses in its own frames): vr_reload.cpp VrHeldMagAxes, used by HeldMagOf (game
  thread) and vr_gun.cpp VrHeldMag (drawn). The P90's magazine: its up (the face against the receiver) toward the palm
  (-x of the left controller), its length along the fist's axis toward the thumb, its middle 1.9 cm to the palm's side;
  the fingers close on a 2.8 cm cylinder. The speed loader: its up (the rounds' way) the controller's forward turned 18
  degrees into the palm, its middle 2 cm ahead and 2 cm to the palm's side; the game's laid "MGN:mag" grip no longer
  used (LayGrip skipped for the revolver; the hand pass's learned placement kept behind "&& false").
- The speed loader fresh from the chest drawn with all six rounds (VrHandMagFresh) in the hand and going in (it showed
  what the reserve could fill: user "fewer than 6"); the rounds that load stay min(size, reserve).
- Simulator (P90, the reload script): taken, the fingers on 2.8 cm, seated ("magazine in, clip 100"). The magnum's not
  scripted: untried.

## 2026-12-20: the lighting switch

`vr_lighting` (black.toml, default on): VR GRAPHICS, LIGHTING (PCVR only, `#ifndef __ANDROID__`) gates the screen-space sun/moon pass in vulkan.cpp beside the `dev_nolighting` marker. Onslaught's night tint is separate (OnslaughtNight).

The player's wrong shadows (2026-12-21): the pass runs at the hud's first draw, after the gun's (kind 2), so the gun, hands and arms are in the depth and cast screen-space shadows that move with the head. The march now skips occluders within 1.1 m of the eye (`length(s) < 1.1`).

## 2026-12-21: Onslaught: other missions' enemies, co-op's player two, and three crashes

- **Classes.** A spawner's class is its descriptor's first word ([spawner desc +0]: 3 REG, 4 SOL, 5 SHK, 6 LRG, 7 SHD,
  8 COM, 9 ELT; 0x1B2BC0 jumps by it, 0x1B3030 spawns); the character's type is 0x21 + class (+0x394; 0x29 is both COM's
  and what TakeDamage gives the dead). MakeAs swaps it for one spawn. Their guns: [world+0x5B2C] +0x2C8 REG, +0x2D0 SOL,
  +0x2D8 SHK, +0x2E0 SHD, +0x2E8 COM, +0x2F0 ELT (packed names, a level's own).
- **Where they come from.** Level 8's StLevel.bin has SHK, SHD, COM and ELT: loaded like the body's package (coop_npcs.cpp
  LoadPackage: 0xB6030 relocates, 0x1C4C30 fills the pool's types, +0x7A20, 0x40 each, 0x2C of them, definition +0x38).
  dev_onslaught_ownclasses: not loaded. Each package takes one of 11 slots in both [0x2D45D8] +0xC64 (textures) and +0xC90
  (models); given back when under two would be left for the game's streaming. The game's texture lookup (0x1FBCE0) passes
  over dictionaries outside its heaps: weapons.cpp also looks in the packages' (PackageTextures).
- 0x1C4C30 fills every type the level's own set lacks, over another package's: the body's (level 5), loaded when a partner
  is first seen, replaced the commando, and the host made riflemen where player two saw commandos. Put back after it.
- **Co-op.** Each spawn's kind goes in the snapshot (Entry.life = kind + 1), the puppet made as it. s.ons_over's bits: 1
  over, 2 won, 4 a joining copy's shop open; protocol still 19. The allies are taken out on every copy. The shop opens on
  every copy after each third wave, each spending its own cash (all of the team's points go to each); the host waits for
  the others, 60 s at most.
- **Crash 1 (the original's, in every release): two bodies on one spot.** 0x71770 lists the directions two shapes may be
  parted in; upright capsules with one centre have none and it returns 0. 0x71CC0 takes the list's start from that: a
  huge count, off the end of the stack (0x69930). 11 dumps. Overridden (cheats.cpp): given (1, 0, 0). Found by spawning
  10 at a time; the released stand-in shotgunner did it too. Also ClearOfOthers: none is placed within 1.2 m of another.
  dev_onslaught_stack leaves them on one spot: the guard ran, no crash.
- **Crash 2: 0x18D7F0** (the top action's settings, ecx the brain) with nothing on the brain, from a spawn (0x194E8A).
  One dump, guarded, not seen again (the guard hasn't fired in a test).
- **Crash 3: 0xBB1A0** (a picture by name, esi the list) with no list: 0x148C21, [page +0x24C] 0, a restart straight
  after a win. One dump, guarded, not reproduced since in 9 reloads (the guard hasn't fired in a test).
- **Two copies on one PC:** BLACKXR_DIR sets the data folder (desktop); dev_coop_args "--coop host --coop-port N
  --coop-control M" and "--coop join --join 127.0.0.1 ...". Control: "onslaught classes | spawn <kind> | pick <0-7> |
  score | kill | end win|fail".

## 2026-12-22: the hands, magazine sounds, and Onslaught's radio, door and moon (tested on the PC, no headset)

- **Open hand and thumb** (vr_gun.cpp kFreeOpen, kFreeFist, kFreeSpread, kFreeThumb): the free off hand's bones are laid by
  their ways in the hand's own axes (HandAxes), not bent on from the pistol's cupping grip, whose splay and flat thumb it kept.
  Looked at from four sides in the simulator: dev_fakeleft_live ("roll yaw") and dev_curl are read again as it runs, and
  dev_eyeshot writes one eye's frame to eyeshot.ppm.
- **Magnum**: only its idle and draw clips play. Each time it came out, root, arms and muzzle were the game's for 1.5 s, its hand
  jumping up to 0.9 m in the first 55 ms, before they were held. That rest is kept for the session (MagnumRest): held from
  the second draw's first frame; the first draw still settles. Its gun hand has 3 finger chains (96, 105, 123), not 5: not ours.
- **Magazine sounds** (vr_magsound.cpp): PckUpAm0 (levels\level_00\Level.awd) from the chest; WEAPONDROP12 / 22 (Collide.awd) on
  landing. 16-bit mono PCM. A bank: +8 where samples begin; an entry 0x0043CDC0, rate +4, bytes +0xC, place +0x40, name +0x60.
- **Radio talk**: a line of streamed speech, 5 s into mission 2's play in the campaign. All the disc's speech (Speech.ssh,
  spch_EN.ssh) is 32000 Hz, no level's ambience is (32001 to 32059); a stream's buffer is 110336 bytes, looping. Muted in
  Onslaught until wave 1 (Voice.hushed). It did not start by itself in Onslaught here: tested by firing every trigger of the
  level (ctl "fire"), two lines muted. The one the user heard is taken to be this kind; not confirmed.
  0x82550 updates every voice of the sound library, not only streams (+0x3C its sample).
- **Museum door** (level 0): two props of kind 3, 90CD810C664E2800 (-79.6, -2.1, 22.9) and 90CD810C664D2E00 (-80.3, -2.1, 23.7).
  coop::world::BreakProp changes their state (0x1E3DB0) and tells the partners; then the level's own blast, not with a player
  within 9 m. At wave 3's end (or wave 4 on a joining copy). Walked from the street into the hall. ctl: "breakprop <id>".
- **Moon** (vulkan.cpp, light 7's slots, w < 0): in the pixel shader of the sky's dome, the world's one unblended draw that
  writes no depth (1344 indices on level 0; its depth test is on, unlike the 2026-12-16 note). World way (0.50, 0.60, 0.62), the
  PCVR moonlight's too. Not on levels with their own night. ctl: "onslaught look 0|1|2", "onslaught wave N" for tests.
- `Black.iso` is not in S:\BlackQuest's root; the copy in use is in the app's data folder.

## 2026-12-22: magazines on the chest, guns taken by hand, enemies shared in co-op (tested on the PC, no headset)

- **Chest row** (vr_chest.cpp; vulkan.cpp ChestCopy draws copies of the held gun's own magazine parts): copied 0.7 s after a
  gun switch, 8 more looks for a fuller part (M16, M249, MP5 were first copied off the last gun's draw). RPG: none. dev_chest_view
  "<ahead> <down>" holds the row up in view. Simulator: every gun's row seen, one taken by dev_reload leaves its place.
- **Guns by hand** (vr_pickup.cpp round 0x1EC450): the pickup manager *0x2D0D64, 64 records of 0x160; used bytes +0x5804+i, the
  models +0x5800, +0x5844 the type table (+8 rows of 0x18, type index +0x10), +0x5848 the pickup the player stands by, +0x584C its
  distance squared. A record: +0xA0 place, +0x13B active, +0x140 kind (2 a weapon: 0x1EAF28 sends it to 0x1EAD69), +0x148 table
  index, +0x150 rounds (word), +0x152 flags, +0x154 taken. 0x1EAF40 clears +0x5848 a tick, then tests touches; the controls
  0x1EC450 take it by 0x1C9DD0 (edi the inventory) on the use button. 0x1E0EB0 (drop) takes a 4x4 matrix for its place.
  ctl: "droppickup <CODE>", "devgrab <hand> <grip>". The ring is a quad layer: not seen in a picture yet.
- **Enemies shared** (coop_npcs.cpp, protocol 20): the host's Elect picks each enemy's player 5 times a second: the nearest, under
  0.7 of the owner's distance and 3 m less for 0.7 s, 2.5 s at least between changes, and only once it fights (controller +0x280
  not -1; Onslaught's always). The owner is in the snapshot's bits (0x70). That copy runs the game's own think 0x1E5F70 and sends
  kNpcOwn to the host 30 times a second; the host's is its puppet meanwhile and goes on to the others in its snapshot. Not heard
  0.4 s: the host's AI runs it; 1.5 s: taken back, that player shut out of it 10 s. Player down, gone or paused: back to the host.
  TakeOver: kinematic +0x3A7 off, the mover (0x18D4B0) sent to where it stands, 0x1BE350 alert. Harm, deaths, spawns and waves
  the host's; the owner takes health and hit reactions from it. Rockets and grenades: sent by the copy that runs the shooter.
  Onslaught's orders (Think) run on the owner's copy (OwnTick). dev_coop_hostai: all the host's, as before. ctl: "owners".
  +0x398, thought to be the alert, read 0 on every enemy, fighting or not: the chosen target is what tells.
  Runs: 40 changes of hands, 822 looks, the two copies 0.61 m apart at most, none fell; three players; an owner that quit
  or died; mission 2's scripted enemies; the guest's kills scored, the guest hurt by the ones it runs; rockets once on each copy.

## 2026-12-22: Onslaught's own enemy brain, stage 1 (ons_ai.cpp; PC only, no headset)

- **An enemy's think** (0x1E5F70 -> 0x1E5EF0, read from its disassembly): 0x1E5DE0 perception, shooting (0x1A7D80) and the mover's
  tick (0x195810, controller +0x820); 0x195A00 the brain (eax controller +0xED0); 0x1A0BA0 the motor (ebx controller +0x660),
  which turns the wants into the controller's outputs. Only 0x195A00 is replaced, for the enemies given to it (Add): the
  mover and motor stay the game's. Its event list (brain +0x710 the count) is emptied each turn: 0x1873A0 doesn't check its end.
- **Motor wants** (+): 0x20 the aim's direction (a point 1000 m along it goes in weapon +0x10, 0x1C5FE0), 0x4C pitch (up is less),
  0x50 and 0x54 aim and body yaw with 0x7F set, 0x68 torso with 0x81, 0x7D fire (stays till cleared), 0x7E reload, 0x8C busy.
  Crouch: controller +0x40. Not automatic: weapon record +0x14's +0x10 is 0, +0x0C its gap. Barrel +0x1C: distance / 16 (0x1A7E6D).
- **Mover**: 0x18D4B0 (ecx mover, eax &place16, stack straight, run): straight 1 is a line, 0 the pathfinder. State 3 to every goal:
  controller +0xD70 bit 4 off (a spawner's guard told to hold), let go by mover +0x35. Getting up and turning takes 1.5 s.
- **The walking graph** (CPathFinder; found through the mover's object vtable 0x28C270 and [AI 0x2D1988]+0x70, +4, vtable 0x28F574):
  +0x0C points, +0x18 them (20 bytes, x y z at +4, 0.8 m over the floor), +0x28 links, +0x38 from, +0x3C to, +0x48 length. Links can
  be one way (down a ledge). Level 0: 1277 points, 5329 links; level 3 1273, level 5 1906. No point in sight of the start or the
  goal: state 2. Shut ways aren't in it (level 0 at -47.8 -3.6 61.7): found by getting stuck, kept clear of till the level loads again.
- **Spawns, a bug for every kind**: SpawnOne's random spot was undone at once by Alert -> BringIn (nearest spawner in sight): five in one
  place, at -21 2 31 with no way off. A placed one is no longer brought in; and the spot is a point of the graph with a way to the player.
- **What it does**: hunt, fight, to cover, hide, peek, back, push (kStName). Cover: graph points within 18 m of walking, not seen at 1.05 m,
  seen at 1.35 m (half) or from 1.3 m to a side (side). kSkill by difficulty: reaction, error, hiding time, burst, peeks.
- **Compared** (5 riflemen, 25 s, three places, four runs each, the player still): shot at the player: new 36 of 60, old 12 of 60. In
  the open street the old ones that do fire do as much harm. 2-5 us an enemy a frame on the PC. Co-op: 12 changes of hands, 0.50 m
  apart at most, the guest runs the new brain too, by the host's switch (state byte onslaught bit 0x10). Waves with kills on levels 0, 3, 5.
- Switch: Options::onslaught_ai (on), CO-OP row 21 on the difficulty page (not looked at in a picture). dev_onslaught_oldai and dev_onslaught_newai go over it.
  ctl: "onslaught ai", "onslaught hurts" (0x1ED990, the player's TakeDamage, by attacker).

## 2026-12-22: Onslaught's enemy brain, stages 2 to 4 and learning (ons_ai.cpp; PC only, no headset)

Addresses read from the disassembly unless said otherwise.
- **The stand-ins' guns, a bug**: the spawner's +0x40/+0x44 name never reached a class 3 soldier: rocketeers, snipers and machine
  gunners all had the AK (seen by logging 0x1DA4F0's name argument). Set there now: 0x1DA4F0, the character's init, [ebp+0x1C] and
  [ebp+0x20] the gun's name (vr_attachprobe.cpp, onslaught::SpawnGun), so the guest's copy too, and with the OLD AI as well.
  0x14090 finds the name in *0x2D12D0's records (+0 count at byte 1, +4 them, 0x20 each), 0x1CEE10 makes the weapon.
- **What a hit takes** of the player's 1200 (measured): a rifle 26, M249 44-70, SPAS up to 100, sniper 200, a rocket near 350, a
  grenade 100-350. The same at every difficulty in the game; Harm scales the bullets x0.65, 1, 1.2, 1.4 (easy to black ops).
- **Rockets**: 0x1E35F0 the maker (ecx [0x2D1998], edi side; &matrix, &velocity, fx lo, hi), from 0x1E8540 (a weapon's fire, ebx+4 the
  weapon) and 0x1E7BB7. "enemy rocket" in the log (coop_world.cpp). Seen on both copies in co-op, hurting both.
- **The player**: 0x1ED990 TakeDamage, the third argument (esp+0xC at entry) the damage, the sixth the attacker; 0x1ED2B0 in a blast
  (vtable 0x28CFE0 +0x2C); 0x1E0970 every blast.
- **Can it be walked**: 0x1ADE70, the game's sweep (edi &from, ecx &to; [AI 0x2D1988]+0xFA0, radius char+0x310, mask 0x23; al set:
  blocked), as 0x1AF220 uses it for the pathfinder's first and last steps, points raised 1.1 m. It stops at what line of sight
  (0x1DAFF0) goes through. Level 0: 49 shut links of 5329 (the line test found 8). 0x1AF430 the nearest point's search; graph +0x40
  and +0x44 are the links' reverse pairs, not doors. Places they stick at are kept in ons_jams.txt once found twice.
- **Squads** (SquadTick): 1 to 3 on the move at once by difficulty while the others fire, routes out of the player's sight coming in
  55 deg or more from the others, none fires through a mate, pressing fire at where the player was last seen.
- **Kinds** (kWay): distance, reaction, bursts, plans for each of the 8. Grenades at a player who stays put.
- **Learning** (Learn, per level load): each plan's worth by hits and time alive (rifleman, commando, elite), time out of cover, the
  distance, accuracy (up when a wave was easy for the player, down when it died), grenade gap, places many died at. Tested with
  riflemen of one plan killed on sight for 45 s: that plan's chance 33% -> 5 to 10%, peeks 5.5 -> 3.3 s. "learnt by wave" in the log.
- **Compared**: bot fights, squads come from more sides (2.0 against 1.7) and die as slowly or slower, but land fewer hits than without.
  A still player in the open: easy lives 40 s, hard and black ops dead in 17 to 19 s. Co-op handovers 0.36 m apart at most.
- Switches: dev_ons_nosquad, _nokinds, _nonades, _nolearn, _nolinks. ctl "onslaught list, killat, difficulty, learn, links, ai".

## 2026-12-22: Onslaught's enemies read the player, decide, and their guns grow with the waves (PC only, no headset)

- **Read** (ons_ai.cpp ReadPlayer, by this copy's own player, per level load): stays put, comes at them, kills from far or close, several
  at once, each 0 to 1 over about 9 s of fighting; the share of a magazine left at a reload (soon: about to); the places it stops at by
  8 m and where it goes from each (NextPlace). Counted by Sure(): what they've seen, the wave (0.5 + 0.1 a wave), the difficulty.
  The player's facing: character +0x90/+0x98 (its matrix's third row, checked against the view's yaw); its magazine: weapon +0xF4, +0x18.
- **Decide**: six options (hold, flank, push, back, ambush, press) scored by distance, health, sight, mates, the player's habits and what
  each has brought (Reward: hits, health lost, death); one taken by chance, nearer the best the higher the difficulty. Every 7 s behind
  cover, at a contact, and as the player reloads. New state wait (gun on where the player will come, up at its steps within 10 m); flankers
  wait for each other out of sight and go together. Want(): the next kinds' weights against the habits.
- **Compared** with bots of one habit, 6 riflemen, 50 s, two runs each, hits landed for each one killed, on against off (dev_ons_noread and
  dev_ons_nolearn): camper 1.10 / 0.76, rusher 1.65 / 1.39, one walking a loop 0.92 / 0.69; on better in all six pairs.
- **Guns** (kGuns): by wave AK1 and SMG 1, MP1 3 (missions that have it), ASR 4, P90 6, BNS (the M16 with the M203) 8, HVY 11; commandos and
  elites from 10. The game's rounds take 26 from every one of them but the M249 (70), so power scales them 0.8 to 1.4. To the other
  copies in Entry.life: kind + 1 in the low 4 bits, the gun's step in the high ones; the same gun on both copies in 16 of 16.
- **World models**: a gun without one in the level falls back to the spawner's own, silently till now. Which Guns.bin has which (read off the disc):
  every one SMG SHG ASR HVY RPG BNS; AK1 only 0 1 5; SNR not 3 4; P90 3; MP1 4 8; M16 4 7. (AK1 and SNR also 6.) An extra file takes one of 11
  places (kTextureDicts, kModelDicts); 7 to 9 are used already and missions 4 and 7 load one more later. KeepSlots: AK first, the P90 if 3 stay free.
- ctl "onslaught spawn <kind>:<gun>", "onslaught learn", "onslaught ai" (what they decided).

## 2026-12-22: Black.iso in any folder on the headset (built, not tried on the headset)

- blackVR (6e6f829, MIT): Android's file picker (ACTION_OPEN_DOCUMENT), the uri and its lasting read permission kept, the game reading the
  disc through that open file, or a copy into the app's data. Ours: the same picker, but the picked file's path is kept (files/disc_path.txt,
  DiscChoice.java), as the xbe's extraction, the grips and the game all open paths and all files access is asked for anyway. The path is
  the open file's link (/proc/self/fd), else the document's id; the size must match. No path (a cloud drive): copied as Import game did.
- The chosen image comes before the Black folders everywhere (Places.gameFolders, native ChosenDisc); gone, those are looked in again.
- The launcher shows the disc it found, and neither builds, counts down nor plays without one. The HD pack is still looked for in Black.
- disc_path.txt beside the desktop build's settings works too (BLACK_ISO first).

## 2026-12-22: Onslaught's enemies quicker, with reflexes, and the player's shadow (PC only, no headset)

- **Looks** (Sense): every 0.07-0.10 s with something going on (was 0.20-0.23 always), 0.17-0.20 at rest, by the real time passed. From out of sight
  to a player put before them to seen, the median: 0.08-0.09 s (3 runs), before 0.15-0.17 (3 runs). To the first round after it 0.40-0.56 against
  0.41-0.51: the same, that's the difficulty's `react`.
- **Told**: with no sight of the player, the squad's last sighting is taken over 0.35 s late and 0.01 s a metre, within 60 m. Gone from sight, the
  place it's thought to be runs on 0.8 s along its way, if nothing's between.
- **Watched**: `marked` (seconds with the player's gun on it), `unwatched` (looking over 55 degrees away). Marked past Nerve() (0.9 / 0.55 / 0.35 s by the
  difficulty, never on easy) ends a peek after its burst; unwatched leans to pushing and flanking; the player's gun on its peek place holds it down.
- **Grenades**: the pool [0x2D1998], 32 slots of 0x120: in use +0x3700 + slot (0x1DD013), the place +0xA0 (0x1CE6C0 copies the matrix to +0x70, so its
  row 3), the velocity +0xF0. Within 6.5 m they run (state dodge) after a moment; 35 / 55 / 70 / 85% see it by the difficulty. Let fall 2.5 m
  off, 8 each: alive after 4 on easy, 5 on hard, 6 on black ops (before those chances were put in).
- **Cost**: cover candidates sorted by the least they can score, the search ends once none can win (a search 0.02-0.08 s); no memory asked for in a
  walk, plain roots, 14 lines a frame (was 24). Worst search 1000 -> about 250 us, a turn 3-10 us. A frame's worst still 0.2-0.8 ms on the PC, a
  few times over 1 ms with three copies running: states and links. The worst of each part is in "onslaught ai". The Quest's not measured.
- Each state is its own function (OnHunt ... OnBack).
- **The shadow** (kind 8, kShadowKind): one each 5th wave once a third of it is made, counted in it, 1000 points, 3 x health, +25% for each life it has taken
  (4 at most). Mirror(): kill distance, camping, charging, reload habit from g_read. Its gun: the one fought with most by the clock
  (FavouriteGun, ShadowGun), or a kindred one, the ASR if that isn't loaded. SHG and SNR added to kGuns for it (steps 8, 9). In co-op it's the
  host's habits, or those of whoever's copy runs it after a hand-over. Seen in real waves 5 (two levels) and 10; both copies the same gun.
- Hits taken per kill against the old build, bots that aim: too noisy to tell (camp 0.7, 1.3 / 1.1, 4.0; loop 1.8 / 0.9, 1.8; rush 3.4 / 0.7).
- ctl: "onslaught shadow", "onslaught spawn 8", "onslaught bomb <hex>" (a grenade by that one).

## 2026-12-23: the wrist hud, the reticle's colour, no stopping hints, the well, the HD pack's picker (PC simulator only, no headset)
- **Wrist hud** (vr_wrist_hud, off by default; the way from blackVR, MIT, Daniele Pusceddu). The hud's components by vtable (list hud +0xA0): health
  0x290F90, its frame 0x290FC4, packs 0x290FB8; rounds, reserve, grenades 0x290F28 (blackVR's; seen in ours with dev_huditems). hud.cpp SetPlace draws the
  game's waiting quads (count 0x2F3710, flush 0xD4C50) when the place changes and marks the draws: transforms[4][1] 1 the head's plane, 2 the
  wrist, 3 the ammunition. Each group's points are centred by its box of the frame before. vulkan.cpp HudMatrix asks vr_gun.cpp VrHudPlane where; not
  looked at: every point on one. The bend: EyeHlsl's EyeBend, only in shaders of the wrist's draws (kBentSalt), the push constant eye_clip its
  radians, metres, radius and the mark -7777; EmitBent cuts the quads in 7 pixel strips.
- Shown when turned to the eyes within 40 degrees and within 30 of the look, kept to 55 and 40. Wrist: VrPoseArms' drawn wrist, 3.5 cm up the forearm, radius 3.8 cm.
- The clip's row: 15 items at 0x2E2548, 0x50 apart, colour alpha +0x24 (1 lit, 0.2 not): the magazine's while one's in the hand. Counts: 0xD84B0 at
  557,39 (clip), 557,62 (reserve), 531,62 (grenades). A magazine in the hand: its rounds, the reserve less them.
- **Reticle**: the barrel's ray (0x1DAFF0) had mask 1, walls alone, and the points' fourth part 0: now 0x47, the player skipped, 1. Colour from the
  hit's entity (result +0x24): type +0xC4 1 a person (+0x39C an enemy), 3 and 4 props (+0xD0 flags 0x42 black, 4 blue, while 0x1BB670 / 0x1BC440 say they
  can break). Red seen on enemies in the simulator; green, black and blue not seen. Dot: tan 0.0012 / 0.0018 / 0.0028 (was 0.0041).
- **Hints**: 0x12B3C0 overridden: the five at 0x28AA80 are never set in vr. 0x12C110 (eax the colour's address, N pushed) raises one: ctl "hint N".
- **Lines** under the 0.5 anchor, callbacks 0x1355B0 / 0x135370: objectives at y 82, 107, 132 of 480, hints 402: now 0.74 to 0.81 and 0.86 of the height, grown 0.7
  (was 1.25). Above 70 (Onslaught's score): as before.
- **The well**: free along the gun by 9 cm either way (pistols 4), 4.5 cm round that, 4 cm further under, 5 past the seat. Scripted (dev_reload with
  dev_reload_at "along side"): in at +8, -8 and +12 cm, not at +15 or 9 to the side. A magazine just pulled out has to come clear, or 5 cm out and turn back, first (dev_reload_pull)
  (g_well_left). The fore-grip isn't taken by a grip still held till 0.4 s after the hand's off the magazine.
- **HD pack** (HdChoice.java): files/hd_path.txt, a folder or a .zip. On the PC: the real pack by its top, SLUS-21376 or replacements; 4 images out of
  a zip the same bytes as unpacked. The picker itself isn't tried on a headset.
- **Quest speed, blackVR's ways** (read, nothing taken yet): a full clear waits and becomes the next pass's LOAD_OP_CLEAR, and DONT_CARE where the old picture
  isn't needed (ours loads and stores every time, clears as draws); its glow and blur targets (160x120, 80x60) stay the game's size on the Quest (ours grow
  with the render scale); multiview, both eyes in one pass (ours draws all twice). Both ask for performance levels. It has no foveation or space warp.
- dev markers: dev_wristhud (both always shown), dev_reticlelog, dev_reload_look (the magazine before the eyes first).

## 2026-12-23: The Quest's leaner frame
- Asked: "best visuals and performance mix, smooth as butter and pretty". Before (the headset's log of 2026-12-17, Onslaught): 56-58 fps of 72 in fights at 70%,
  the eye's 2061x1546 target begun 8 times an eye a frame, each a load and a store; about 8 passes an eye on the 515x386 glow targets.
- vulkan.cpp Lean(letter), all on on the Quest, none on the PC; a file dev_lean holds the letters instead (empty: none), to compare one build with itself:
  s the view's targets in the eye's shape (rows kept, 2061 -> 1476 columns by 1546 at 70%: 28% fewer pixels; ScaleAcross, scale_x_), g the view's targets under 640
  wide (160x120, 80x60, 320x240) at the game's size (blackVR's way), c a whole clear waits on its Image and is the next rendering's load op (FlushClear if
  something else touches it first), d the depth kept attached through draws without it (want_depth_: which of an eye's big renderings came to want it last frame),
  t small targets made readable before the next big rendering, not in its middle, r the left eye's draws kept (Again) and replayed for the right with its own matrix
  (not the gun list's, nor draws that read a render target; explosion light worked out again for the eye), v dynamic resolution by the measures.
- In the simulator, the same scene: big renderings 15.4 -> 10.9 a frame, 98% of the right eye's draws reused, render thread 16 -> 9 ms, 42-47 -> 70 fps; average
  colours the same to 1 of 255; the scope's picture the same.
- The log's `perf:` line every 5 s: fps, gpu ms (timestamps: scene, post, small, headset), the render thread's cpu by eye, the game thread's cpu, draws, renderings.
- dynamic_resolution.cpp by them: under rate with the gpu under 80% of a frame, the cpu is late: the resolution stays; else one step to what fits. Up only if it fits.
- Ragdolls: not the cost. The headset's own log has their tick at 0.03-0.08 ms a frame of 13.9.
- DUMP TEXTURES on (it was, in the user's Quest settings) scanned all guest memory every 8 s for good; now further apart (to 5 min) when nothing's new, at low priority.
- dev_scopeshot: with dev_eyeshot, the scope's picture to scopeshot.ppm (PC).
- **Measured on the Quest 3** (2026-12-23, dev_autostart, mission 1 by dev_mission 0, dev_lean "" against all; one run of each but the still scene, on twice):
  - still scene, 85%, resolution fixed: 50 fps, gpu 19.5 ms (scene 7.9, post 2.0, small 4.8, headset 4.2) -> 72 fps, 12.8 (6.7, 1.0, 0.9, 3.5).
  - Onslaught wave 1, the user's settings: 50 fps at 70%, then the eyes in turns -> 71-72 fps at 70%, both eyes every frame, gpu 12.3, render cpu 11.7, game 6.
- Lean 'o', the last step (DrawFrame): the overlays' shader ran over the whole eye, 3.4 ms; now psbase, then that shader in the reticle's, scope's, silencer's
  rectangles only: 2.4 ms. Off with hdr, fxaa, a vignette. dev_finalshot (PC) draws a frame both ways: 0 values differ (reticle, scope, silencer).
- The governor's faults seen there: a load's hitch (gpu idle 64%) put the eyes in turns for a whole fight, and both eyes came back only if they fit at the
  resolution in use. Now: neither gpu nor cpu late, nothing changes; turns only after 2 short seconds at the floor; back at the resolution that fits (Fit).
- A dev file made by adb's touch is unreadable to the game (it exists, that's all): chmod 666 one with something in it, or it reads as if absent.
- Left: the render thread (11.7 of 13.9 ms in a fight) is as near its limit as the gpu; bigger waves not measured.

## 2026-12-23: hands, grips and gun switches smoothed; the shotgun's palm-down grip (PC simulator only, no headset)

The user: after reloading and switching, the shotgun's grip "went palm down for a second, then it was locked in behind
where the player grips the gun"; and smooth every animation, the shotguns first.

**Palm down: cause found, reproduced, fixed.** VrPoseArms' WorkedGun snapshot (`rel[44]`, the arms as they were with the
root at rest) took our own FREE hand while the hand was off the gun. The first grip after a switch that met the root off
its rest (a shot, the idle sway over 1e-3) had that laid on the pump: turn (-.05 .01 .72 .69) for (.31 -.35 -.50 .72), 166
degrees off. Scenario: switch away and back, some with a shot, grip, 8 times: before 7 of 8 grips wrong, 6.25 s of 18.7;
after 0 of 8. Now the gripping hand is laid on a known hold per gun (`kHolds`: palm and turn on the root bone, read with
dev_handlog; twins by GripCode), whatever the root or clip is doing. The skipped draw animation wasn't it. The sniper
went through the same snapshot: before, it kept a mid-draw hold 9 cm too far forward (0.283 m, now the game's 0.191).
**Locked in behind (likely, not proven):** the game's palm is at the pump's back edge (SPAS: palm 0.225, pump bone 111's
box 0.212..0.454 on the root; remington: bone 117, 0.229..0.434); the user's log had the hand 4 to 11 cm ahead. The hand
is now drawn where it took hold along the pump (`PumpAhead`: SPAS up to 18 cm, remington 16).

**Fingers never found on some guns.** VrPoseArms was given the vertex stream's start, but base_vertex counts from the
draw's first vertex (the SDK's vertex.cpp:305, `data + first_vertex * stride`): right only if the arms came first in the
buffer. RPG, M249, M203, MAC-10 and both shotguns read 1 to 4 bones for 30 and kept the game's fingers (the shotguns borrowed
another gun's). vulkan.cpp now passes `a.buffers[0].src`; the off hand's five are found on all 12 guns looked at. Some
guns' right hands have 2 chains (the game's own mesh): left as they were. The MAC-10's right hand finds none by bone 72:
its rig may differ (RigOf), not looked into.

**A gun's draws carry its own name**: the render thread runs 1-2 frames behind, so the old gun's last frames were posed as
the next one's. An id in the frame's flags (`CodeId`, `DrawsGun`; flags = 1 + 2 two-handed + 4 * id).

**Eased by time, only the difference (EaseHand, EaseFingers)**: free, gun, handle, magazine, another gun: 0.09 to 0.15 s
from the last hand drawn to the new place, in the hand's own space, so the controller's motion shows at once. Curl: a
critically damped spring (35/s, the same 0.11 s to nine tenths). DrawnSlide: a part's drawn travel takes at least 40 ms.
The chest's turn (62 ms) and the wall pull (15 in, 48 ms out) by time too, as they were at 72 Hz.

Worst single-draw step of the off hand (against the gun hand when on the gun, its controller when free), before -> after:
| | palm cm | turn deg |
|---|---|---|
| SPAS reload | 17.5 -> 6.1 | 156 -> 42 |
| Remington reload | 26.9 -> 6.0 | 175 -> 39 |
| AK reload | 15.9 -> 4.0 | 89 -> 26 |
| M16 reload | 18.8 -> 5.9 | 103 -> 32 |
| Pistol reload | 22.8 -> 3.6 | 146 -> 46 |
| grips and switches, 8 guns (AK SPAS M16 PST RM1 MP5 GK1 P90) | 35.0 -> 4.9 | 109 -> 30 |
| the same, 8 more (MGN GRL BNS RPG SMG SM3 HVY ASR) | 18.3 -> 5.4 | 110 -> 32 |
(The M16's row and the 8-gun rows are from before the finger fix.) After a switch the gun was 15 to 56 cm off the hand for 0.12 to 1.2 s;
now 0 to 1 frame at up to 7 cm on some guns. On the pump's stroke the hand rose 4.4 cm off it; now 0.0 off the barrel's line. Two handed
aim (`offhand 15`, a set path): the same range and lag as before on the SPAS, AK, M16, MP5 and remington. Render cpu
20.3 -> 20.4 ms on the PC (noise); not measured on the Quest.

Tried and dropped: a one-frame wait on the game thread at a switch (the render thread's lag beat it); looking for the
fingers again (it wasn't timing). Not checked: the silencer going on by hand (the holds stand aside for it: InvBusy 0x13,
0x18), the magnum's and launchers' reloads (dev_reload does nothing on them), a grenade in the hand.
The gripping arm (after the agent's round): it went straight along the hand's line, sideways on the long guns, its open shoulder end in
view. The wrist now bends toward the arm's own way to the real shoulder, up to 55 degrees (kGraspWristMax; 17 to 54 seen, by gun), the grip
unmoved. Held further out than the arm's 53 cm the sleeve's end still shows (the simulator's hands are). Checked again after: 8
switches and grips on the SPAS, half with a shot: no twist (the 0.02 s first read was the log's gun root, a draw behind).
The twist checked again (user 2026-12-23): SPAS and Remington shot, pumped open, a shell loaded, pumped, then switched away and back
and gripped twice: 0 of 29.4 s twisted; 10 other guns gripped, 0 s (coop2 rl3.sh, twist.py). dev_reload's own steps 21 to 25 spin the
gun (its hand is put at the drawn fore-grip, which the gun aims by): the test's fault, not the game's.

The shotguns' hand low after a pump (user on the Quest 2026-12-23: "it would stay down lower than where I was holding it"; their log: the
pump taken at -1.2 cm, the hand then up to 10 cm further on). The drawn hand's place along the pump was set at the grab alone: it now
follows the hand along the pump once a stroke is over (still through it, 1.2 cm of slack; VrPoseArms). The two handed aim kept the
grab's angle: now the hand's distance off the barrel's line (HandInCamera at_grab), so a hand further along doesn't tip the gun, and an
open pump taken after loading goes by its own line, not the last hold's. A pump started and not worked runs forward again as the hand
rests (g_rack_from, 0.35 s). Tests: offhand 6 (a pumping hand on its own path) and 7 (an open pump taken and shut), coop2 pumprun.sh:
before, 7 to 11 cm behind and 0.8 degrees off after a pump; after, 0.1 to 0.5 (SPAS, Remington) and level. The Remington's grab point
is some 8 cm ahead of its pump's front (seen, left).

Dev: `dev_handlog` (handlog.csv, each arms draw; its gun root is the draw before's), `dev_reload_smooth` (the script's hand
carried at 1.2 m/s); control channel `swap`, `offhand N` (1 rest, 2 fore-grip, 3 hip, 4 fore-grip + 8 cm, 5 swung; +10
grip, +20 trigger, 0 gives it back).

## 2026-12-23: the new HD textures not on the user's Quest
- Their log: "hd textures: 834 in textures_hd, 0 in portingpete's list". textures_hd last changed 2026-12-03; no pp- file (551 expected), no fnv.txt or
  ours.txt, last conversion 2026-12-09 (563 pairs). Cause: only the on-headset build's launcher (BuildActivity, UpdatedReceiver) and the Builder convert;
  the apk with the game in it (built here, put in by adb) starts at BlackActivity, had no converter and no lists.
- Two more, in the published one too: a file newer than its pack image counted as done whatever it was made from, so v0.8.3's two re-paired textures
  (e25c81592f0d7900, 1c3fb8ab79e5d427) stayed old (and four upscaled ones on the user's: 49b60808d23a6318, c8845cdad3f102ac, e45cf49549946487,
  2d9b7c32642a74e2); and a conversion cut short after the game's build was never taken up again (the launcher looked at the game alone; fnv.txt came last).
- HdSync.java (plain java, HdJob runs it): textures_hd/made.txt, "file pack_file bytes" a line and "# lists <hash>" once all is done for those lists. A file
  without a line is converted and compared, written only when it differs. The lists are written first. The Builder (HdPack.cs) keeps the same made.txt.
- The normal apk carries the lists (stageHdLists) and the launcher's classes; HdBackground converts behind the game (2 threads, background priority) when
  textures_hd has some, made.txt isn't for these lists and the pack is found. hd::List looks again when made.txt changes: the next level load takes them.
- The launcher does what is due by itself once a run, then counts down; without a pack it says new ones wait for Choose the HD pack.
- PC test: ondevice/scripts/HdSyncTest.java. Protection as before (hd_protect.txt, ours wins); a pp- name can't be one of ours.

## 2026-12-23: the lighting pass: each level's sky light, flashes and blasts in it, the governor by gpu time (PC simulator only, no headset)
- **The way to the light, per level** (vr_lights.cpp kSky; el up, az round from +z toward +x; way = cos el sin az, sin el, cos el cos az). Found by casting
  shadows through one frame's world meshes (a dump of the left eye's draws, tool since removed) in every direction and correlating with the baked lightmaps
  (world vs 0xe7404609: texture stage 1, brightness in its **alpha**; uv1 at +20, stride 28). Correlation, then the next best peak's:
  level 0 10.8/54.1 (.252, .106); 1 31/315 (weak, .074 against .063; taken from its light shafts, az 312-324, el about 33, and probes 303-325);
  5 26/286.2 (.296, .046); 3 39.5/281.1 (.317, .134; its sky's glow is about 20 deg further left); 4 26/191.9 (.159, .049; probes 210-228);
  6 41.2/319.3 (.226, .089; the sky's own moon hangs there); 7 20.2/146.9 (.352, .056); 8 46.8/16.9 (.302, .029). Level 2 isn't on the disc; an unknown
  level gets a soft near-white light. Probes: props' vs 0x5d3a9e1d, order-2 harmonics in c2-c4, hue in c5; the colours come from that hue, the strength
  from how much the lightmaps brighten where the light reaches. The strengths are judged by eye, not measured against anything.
- Onslaught: the same way, its own colours by time of day. Its drawn moon turned to the level's az (OnslaughtMoon, not Android), none on level 6 (it has one).
- Indoors: 5 lines (0x1DAFF0, mask 1, 80 m) from the head toward the light, one each 60 ms, eased: none free, the light at 30% and the shade mostly gone.
  The sky's light also fades out 50 to 200 m off (the haze there stood out from the sky). A surface in baked shadow still takes some of it (not known here).
- **Point lights** (SceneLights, sampled once a frame, both eyes the same): 4 blasts, 10 flashes, the 4/3/2 strongest by quality. Inverse square past a core,
  nothing at their reach, by how the surface faces them, with marched shadows (not the player's own flash). Blast: 60 ms white, then .38 s; flash: 25 ms, then
  gone by 90. With the pass on, the old light on each draw (BlastLight) is off but for the scope's view; LIGHTING off, or the governor at 0: as before.
- Where they fall, some of what the surface would give back well lit is added (Lit: the picture over its own brightness): near black, a flash times it was nothing.
- Flashes from: 0x1DB860's override (audible.cpp; any character but the player; its matrix +0x70, forward row 2, checked in the log) and VrAimShot (the player's).
  Weapon +0x108 is the silencer as a **byte**: +0x109 is 1 through a burst, so weapons::SuppressorHeld (32 bits) says 1 while an automatic fires. Not changed.
- The shadow steps start by a 4x4 ordered pattern, undone by a 4x4 filter that keeps to the pixel's surface (depth and slope).
- **Governor**: each second by gpu time (frames over 40 ms left out): under 92% of the rate and over 85% of the budget, a step down; room for 3 s, a step up,
  waited longer after a failed one. Late by the cpu: it stays (the old one went to 0). 3 half size, 2 fewer steps, 1 a third, 0 off. Integrated gpus start at 1.
- Cost (this PC, eyes about 1728x1296 to 1872x1404, mission 3): gpu 2.5 ms off, 3.2-3.3 the old pass, 3.3-3.5 step 3 (1.1 of it the pass), 3.1-3.2 step 2 (.90),
  3.0 step 1 (.5), full size 3.9 (1.6). The perf line has "lighting".
- Dev: dev_lightnogovern (a step 1-3 in it), dev_lightpoints, dev_lightfull, dev_lightingdebug, dev_nolighting; control: lighting 0|1, flash, lighthold; dev_eyeshot
  writes both eyes of one frame (eyeshot2.ppm).
- The gun arm black on the muzzle flash's frames (LIGHTING off too), fixed 2026-12-23: 0x2F3C44, set round the gun list (0xCAE4) for a shot's first 3 frames
  (0x1EE976, 0x1EEB26; frames since the shot at 0x2D1990's +0x4E2B9), makes the probe setups 0x16EF20, 0x16F070 and 0x16F2D0 add x +0.5, z +1.25, xz +1.25 to
  the harmonics (c4, c3; camera axes: left, up, forward), which takes as much from what faces the camera. Found by logging the arms' constants c0-c59 shot by shot.
  Now sub_00164250 (the probe unpacked: arg c2, edi c3, esi c4), inside those three, puts k((1+n.d)/2)^2 there instead, d the shot's barrel (VrFlashWay). All builds.
- The silencer's flag (weapon +0x108) is a byte: +0x109 is set through an automatic's burst, so the word read "silenced" while firing. Bytes everywhere in weapons.cpp.
- Unverified: a headset; the Steam Frame (its 7 changed files compile for aarch64, not linked or run); the governor stepping down under a real gpu load; the
  Onslaught sections off mission 1; co-op. Android: the pass is compiled in but never runs, the 7 files pass the ndk's compiler, no apk built.
- Steam Frame: xr.cpp used XR_META_body_tracking_fidelity (5a536ca, v0.8.4), unknown to the Steam Runtime's OpenXR 1.1.47 headers: its build stopped. Declared by hand when missing. Link build-steamframe before every release.

## 2026-12-23: the Remington's grab point, depth stores, the headset's sharpening
- Remington: LeftHold took its grab point from the game's free off hand (Rest), which waits 16 cm ahead of the pump's middle on it (SPAS: on its pump). Now the pump's
  middle as drawn (VrPumpAt, the rack zone's ends). The kHolds palm is 11 cm behind that middle: bone 117's z isn't the root's. pumprun.sh RM1: 3 pumps, within 2 cm.
- Tried and removed: not storing the right eye's last big depth (nothing reads it; 1 skip a frame, 0 read after). Measured on the Quest, same scene, 626 draws, fixed
  85%: gpu 11.8-11.9 ms without, 11.8-12.0 with (VrApi App 10.37 / 10.54). Not worth its bookkeeping. The left's isn't safe: 3 reads after in half a minute.
- SHARPENING (VR GRAPHICS, Quest): XR_FB_composition_layer_settings on the eyes' layer, OFF by default, NORMAL, STRONG (the quality bit). Its cost is the compositor's (VrApi TW): 1.05 ms off, 1.16 NORMAL,
  1.15 STRONG, 72 fps in all three (Quest, 2026-12-23).

## 2026-12-23: melee that reaches, the M249's reload grips (user's PCVR log, 22:06; simulator)
- Melee: 19 swings, 0 hits, 7 of them grenade throws. HandMelee tried once, as the hand reached 2.5 m/s, within 0.7 m of the hand; the enemies stood about 2 m off.
  Now a swing lasts 350 ms, tried each frame along the line from the hand on (away from the eyes): 0.7 m on for the gun's hand, 0.35 the other, 0.65 m round the
  enemy's middle, nothing of the level between (0x1DAFF0). A throw no longer counts. A miss logs how far off the nearest was. Hands: 0 the left, 1 the right (the log had them
  swapped). Control "swing <0|1>". Test (coop2/mel.py, mission 0): kills from 1.9 and 1.6 m; none from 3.3.
- M249 (kM249Due): the part the reload waits for (cover, belt, cover, handle) is taken from 13 cm (was 5), before any other; the box, once empty, from 8 (was 3.5); a loaded
  box can't be pulled while another part is due (the log: reached for the belt, the box came out). A grip that takes nothing logs the distances. Test: "offhand" 8 / 9
  (10.5 cm off the due part, then along its way), coop2/m249.sh: the whole reload.

## 2026-12-24: the second player's missing enemies, a crash after the menu, the Walther's glass (user's co-op, Quest host log)
- The user's Quest log (host, level 5, 2026-12-23 23:25-23:54): of the enemies handed to the partner, none lost until 1163 s, then more and more taken back as "silent on it":
  the partner's copy didn't have them. The partner's own log wasn't available.
- Cause found and reproduced: 0x1E688B looks for a free byte among twenty at [0x2D45F4]+0x2960, one per body, living and corpse alike; none free, no character is made. Corpses
  (list pool+0x79C0, up to 8), two allies, the partner's body and both players' enemies fill it, and the joining copy's puppet was refused. sub_001E6860's wrapper now lets a corpse go first, the
  game's own pick (0x1C4A90, edx the list, as 0x1DA263). Two copies through a slow link (30-110 ms, 3% lost): 3 refused in 42 s before, 0 after.
- Not explained by it: a few of the log's failures came with only 3 enemies alive. The joining copy now logs why one isn't there ("npc: ... is not here: ..."): ask for the partner's log.
- The snapshot (15 of up to 16) goes by who runs them, then the nearest to that player; it was the pool's order.
- Still seen: with 13 or more alive, an enemy up to a second or so late on the joining copy (its sixteen behaviour slots).
- Quest hosting (v0.9.1's code), PC joined over wifi, level 4: 44 enemies made, 30 killed by the PC player's shots, none silent, in 60 s. A dev marker pushed by adb needs chmod 666 to be read.
- Crash there, on the PC as it came back from a 13 s menu: 0x180537 in 0x1804A0 (stack arg 3: &character) takes the held weapon of an AI's controller ([+0x1EA0+4*[+0x1EA8]], type +0x90 1) unchecked.
  Guarded: without one it takes the path of a character with no controller. Seen once; the menu test passed before the guard with two PC copies, and the guard hasn't been seen to act.
- Walther: the eyepiece on its mesh (root 75) is (0.0006, 0.1165, -0.0440), a ring of 32 vertices; the glass had been 4.3 mm right, 8.7 mm low, and moved from start to start. kScopeMesh.
- Control: room (behaviour slots, bodies), kill <name>. dev_meshdump writes the held gun's mesh to gunmesh.bin.
- Walther checked in the simulator: the glass's circle is centred on the ocular in the eye's picture; a shot broke the pane under the crosshair. dev_scopeshot logs where the glass goes.

## 2026-12-24: the partner's gun in their hands (all 17 codes; simulator only)
- Causes: the gun hand's roll stayed the animation's, so guns pointed about 50 deg off (98 at worst); the 2026-12-14 "10 cm lower" compared a locator's number with a bone's and never ran (removed);
  a gun the level hasn't kept the last one shown.
- An ally's gun is drawn from attachment 0 ([ctl+0x30], world matrix +0x40; look [char+0x258], model +0xC). 0x16DA0 places it from a locator ([[ctl+0x50]+0x38+4i] are locator numbers, not bones:
  0x96760, 0x30-byte entries, bone at +0x2C), fixed on the right wrist and the same for every gun. PartnerArms lays the gun on the sent hand frame (its forward the barrel) and the hand on the gun by
  that locator backwards; 0x16DA0's hook then writes the gun's matrix. kGunFits: each model's origin from the palm and its fore-end, from the world models' meshes and the first-person muzzle.
- VrBody.pad[1] (sizes and protocol 20 unchanged): off hand on the gun 2, off 1, unknown 0 (0.9.1 and before: worked out from how near the hand is to the fore-end).
- The partner's missing gun models may leave 2 dictionary places free (EnsurePartnerGunModel); missions 4 and 7 load a package later: not tried there with two extra guns.
- Barrel 0 deg, grip within 1 cm on average, 5.3 at worst (RM1 at arm's length); a fast stick turn lags 9.7 cm. Left: the body stands about 22 cm off (its stance's lean).

## 2026-12-24: the menu's flicker after a level, the eyes in turns measured on the Quest
- The menus' theater screen shows the left eye's targets; with the eyes in turns those were a frame old every other frame. The switch (IN TURNS WHEN HEAVY) stayed on into the menu (the user's log: menu "in turns"
  at 72 fps till 1696 s). AltEye: never in turns while the last present was the theater screen.
- Quest, v0.9.1's code, Onslaught mission 1 section 1, 4 riflemen at 14 m, no shots, 65 s a run (13 perf lines): BOTH 71.0 and 71.4 fps (min 68.5) at 75/70%, gpu 13.0/12.2 ms, render cpu 11.6, 1600 draws;
  ALWAYS IN TURNS 71.6 and 71.7 (min 70.2) at 85%, gpu 8.1, render cpu 9.0, 830 draws; WHEN HEAVY 71.3 (min 68.2), never switched. The user's co-op: both 67.5 fps mean (worst tenth 59.7), in turns 68.7 (62.8).
  Bigger fights not measured this way.
- Cut the same day (user: "Cut it"): EYES DRAWN, vr_alt_eyes, AltEye/SetAltFrame, the governor's switch and the effect-burst/shake/shot timers that forced both eyes. An old vr_alt_eyes line in black.toml is ignored.

## 2026-12-24: MENU VIDEOS (user: a toggle for the films behind the menus)
- menu_videos (options.h, on): off, SkipVideo sets the film player's stop byte (+0x1B9) on a film the film table marks as behind the menu, as the room does. Simulator: stopped once (state 4 as it opens, 0x1C while
  playing), black behind the title and the main menu, not restarted by the front end; turned on again, no film till the menus load anew. The films hold no sound (xmv header +32: 0 tracks), so the music isn't theirs.
  Control command `menuvideos 0|1`.

## 2026-12-24: The shooting range (src/game/range.cpp, range_objects.cpp, native/range_draw.inc, tools/range_models.py)

- The title menu's SHOOTING RANGE loads level 0 as Onslaught's quiet (no script, spawners, allies) without waves. Line (-68.7, -3.698,
  11.0) yaw 0, the wall of guns 2.5 m to its left, the targets in range.cpp Targets(). Off the street: put back on the line.
- The guns are the game's own pickups (manager [0x2D0D64], 64 records of 0x160, taken +0x154, dropped with 0x1E0EB0), held to their pegs
  and put back 2.5 s after one is taken; guns left on the floor go after 15 s.
- Spare rounds: the words at [controller +0xFC] by the kind's slot (+0x64), NOT the ammo record's +0x14 (that reads 3 for the pistol and
  doesn't move): kept at four magazines (weapons::RackSpares). Checked: zeroed, back to 60 at once.
- The headset decides the facing: writing the controller's yaw alone was not taken; VrFace (vr_body.cpp) turns the body.
- Simulator: plates hit at 9 to 49 m, heads counted, glass, all stood up again, restart, quit, a normal mission after it.
- `.gitignore`'s /Tools/ hides tools/range_models.py: git add -f.
- No new game address was needed. Used, all known before: 0x1DB7B0 (a bullet: ecx from, [esp+8] way, [esp+0xC] range, [esp+0x10] speed;
  one call a pellet: 9 for a Remington shell, counted), 0x1E0970 (a blast), 0x1DAFF0 (the line test), 0x1E7FF0 (the logic tick).
- A steel plate shortens [esp+0xC] to its own distance. Level 0's prop 90CD810C66CA2E00 (kind 4, hp 5): three pistol shots on a plate
  before it left hp 5; three without the plate, hp 2.
- 0x1DAFF0 with mask 0x47 (the reticle's) meets the cars and hedgehogs as well as people. Mask 1 passed the hedgehog in the lane.
- Props as `props` lists them: window panes are kind 3, hp 1, one a pane. One pistol bullet: state -1, id read back as 0, that pane gone.
  Not back after 12 s, nor after going 65 m away and back. Setting one back was not tried.
- Level 0's hedgehogs at z 17 to 18 are not in the prop list and stood through a blast at their foot (`explode`).
- vkshader::Compile names every entry point "main" in the module: a pipeline asking for "vs"/"ps" fails with -13. room_draw.inc asks for
  "vs"/"ps" (lines 469, 470, 517): the room was off in these runs, so whether it fails there was not seen.
- Level 0 takes no shot for about the first 11 s.

## 2026-12-24: The range's explosives, the game's own (src/game/range_props.cpp; simulator only)
- User: "fuel tanks, cars, and ammo crates from the game to use, no need to model them". Level 0 unit 1 has 10 red ammo crates (kind 3, blast effect
  6855DD9BB1665600, hp 1, r 8.5) and 3 blue cars (kind 4, effect 684C1291FE416F96, hp 5, r 4). Found by their effect, not their addresses.
- The oil drum is only in other missions: Levels\Level_03\Unit_01.bin + 0xA094F0, 0x6080 bytes, all in one block but its two textures (+0x196900,
  +0x193D80, 0x2B80 each, "JL_Oildrum_Exp"). Read from the player's disc at run time, its pointers set as in mission 3 loaded (file against
  memory, word by word), and given to four of the crates as their definition (+0x118). No such file or another version: crates instead.
- A prop: unit slot (world + 0x49D0 + n*0x880) +0x18/+0x1C the kind 3/4 arrays (0x1D0/0x200 each), +0x30/+0x34 counts. Prop +0x114 its placement
  record (matrix, id at +0x48), +0x118 its definition (+0x48 the states, 0xD0 each: +0x18 blast effect, +0x28 hp, +0x34 radius, +0x38 damage).
- Vtable +0x48 (0x1DD810 / 0x1D9BB0) sets a prop up from its record. NEVER call it by itself: it clears +0x13B ("in the world's list", head
  world + 0x5CB4, next +0xB0), 0x1CE270 then never takes the prop out, and the next load links it twice: 0x1F1080 goes round for ever (a hang on
  restart, seen). As the game does: 0x1CE270 (esi prop, edi world, 1), +0x48, 0x0E0820 (its body, unless +0x139 or vt +0x60), 0x1CE1F0, +0x13B = 1.
- 0x1EB1F0 = a unit unloading, 0x1EB440 = activating. The records are put back after the first, so a mission after the range has its own.
- A car's second blast (r 6) goes off at a place of the mission's own: moved in 0x1E0970's hook (PropsBlast).
- Mission 0 starts with two enemy soldiers (type 36) that the range had left in: they shot at a player who walked down the street. Taken out.
- Found with: a thread sampler (GetThreadContext), and the same objects relinked with /MAP (ninja -d keeprsp) to name the addresses.

## 2026-12-24: co-op voice chat (src/game/coop_voice.cpp/.h)
- No new game addresses or hooks. Packet type kVoice = 16 in coop.cpp's enum; protocol still 20, no struct resized. Older
  copies relay it (the host's router names the types it refuses) and pass over it (no case in Receive's switch).
- Wire after Header (20 bytes): Head 6 bytes {version 1, flags (1 mic on, 2 "don't send me yours"), frames 0..6, pad, u16
  seq of the first}, then 163 bytes a frame: 20 ms of 16 kHz IMA ADPCM with its own decoder state (predictor i16, index
  u8, its top bit = the last of a spell). Exact size checked, index clamped. A status (no frames) each second or on a
  change; voice goes only to copies that have sent a voice packet and haven't said "don't send".
- Threads: the worker opens the mic (only: a partner connected, not muted, app and headset in focus), gate + level +
  encoder; the game thread sends after the game's own packets; the audio callback (native/audio.cpp Feed, after Fold)
  decodes and mixes, no lock or allocation. Jitter buffer 60 ms, up to 180 after late frames; a hole is filled from the
  last pitch period, fading over 60 ms; speed -2..+3 % holds the depth (clock drift, stalls). Game at 70 % while a
  partner talks. Muted: the device is closed, not just silenced.
- Bandwidth to each partner while talking 65 kbit/s of voice, about 86 with every header at 50 packets/s; silent ~0.4.
  Guests send through the host. All talking at once, the host's upload: 2 players 86, 3 players 344, 4 players 774 kbit/s.
- A frame waiting long for its drawing (render_thread.cpp Wait; a level's first frame, 0.4-2.6 s seen on the pc) calls
  coop::Pump each 20 ms: voices only, other packets kept (g_held) for the next Receive.
- App in the background (the permission's dialog): WaitWhileUnfocused calls coop::KeepAlive twice a second (an empty voice
  packet; it keeps this copy's place, which the host frees after 5 s of silence).
- Android: RECORD_AUDIO in both manifests; asked once a run by the worker (SDL_RequestAndroidPermission), not by SDL's
  open, which blocks on the answer; capture preset 7 (VOICE_COMMUNICATION: the echo canceller).
- UI: the co-op page's right column (vr_coop.cpp DrawMembers), VR SETTINGS > CO-OP VOICE CHAT (mic, volume; for in a
  mission), name tags green while talking. Options coop_mic_muted, coop_voice_volume.
- Dev: dev_voice_mic ("tone", a wav's path, or "real"); without it a run with --coop-control NEVER opens the mic.
  dev_voice_net "loss% jitter_ms drift_ppm", dev_voice_out (voice_out_p<n>.raw, 48 kHz mono s16). Control channel:
  "voice", "voice mic", "voice mute <player> <0|1>".

## 2026-12-24: the M16's and G36C's stocks remade; the M249's and WA2000's right sides (tools/stocks.py, g36stock.py, src/game/stock_bake.h, gun_mesh.h)
- Found by dev_dumpgun dumps, drawn offline, and simulator pictures: the game's M16 and M16+M203 already have a buffer tube (centre x -.0004 y .0698, r .0135, to z -.265); ours was a second one 3 mm off it. The game's G36C has a bar and a block (32 triangles, bone 75, z -.111..-.251, y .032..0.069) that ran through our stock's windows. The old paint was a 32 x 15 texel patch mirrored every 2.5-5 cm.
- Meshes: bevelled edges, their own normals, each face unwrapped once at 1500 texels/m (checked: M16 0 texels shared, G36C 11). M16 3398 triangles, 4007 vertices (was 3084, 9252), G36C 2568, 3164 (was 346, 1038); atlases 1024 x 368 (were 1024 x 1024 and 1024 x 256). The M16's is at its size in the hand (the 0.9 scale is in the mesh).
- Paint (stock_bake.h): the grain of a plain patch of the gun's texture, by the place on the gun, in blended hexagonal cells (no repeat), round the mean colour and shine of a part of the gun; shade, dirt in creases, worn edges in the gun's own brightest texels. Made at run time; no texel in the source. ~0.4 s on a thread on the PC.
- Painted from the texture as drawn: with the HD pack, its image drawn small and copied back without waiting for the GPU (vulkan.cpp). The key is gun + texture content (was its address: a new paint per address, and one gun's could be made from another's texture). The last one stays on while a new one's made. The M249's stock keeps its old paint, always from the original texture.
- Right sides: left faces with nothing across from them are copied into the gun's own draw (VrMirror, MendGun), so they take its texture, HD too. M249 637 triangles (bones 90, 93), WA2000 1597 (75, and 84 with x < .0135). The WA2000's writing (receiver z -.034...0139 y .0297...0365; fore-end z .1375...1835 y .008...0232) is laid over so it reads forward. A mesh with far fewer matches is left alone: the held code runs a few frames ahead of the gun drawn.
- The AK mirrored (blackVR's way, the user's choice) has its small marks mirrored too: left.
- blackVR: newest public version (6e6f829, 2026-12-19), still MIT. Its idea of drawing on the game's own tube and in the gun's own draw is used; no code or geometry copied. README's credit line could add that.

## 2026-12-24: PCVR and Steam Frame speed, co-op motion
No new guest addresses.

**Measured (Meta XR simulator, 72 Hz, mission 1's fight, this PC).** The simulator's xrEndFrame waits for the gpu
(7 to 9 ms a frame) and holds the game to 36 fps when the rest doesn't fit beside it: its fps isn't a headset's. "The
renderer's own" (the frame less its waits: no batch, gpu fence, xrWaitFrame, xrEndFrame, swapchain) is the number to
compare. The gpu took 4 to 6 ms at 150%: a pc is held up by the render thread, not the gpu.

- Lean 'r' (the right eye's draws from the left's), p50 ms of the renderer's own, second window of interleaved runs:
  off 10.2 / 9.6, on 6.2 / 6.0, with c d t too 6.6 / 6.2 (so those stay off on a pc). Builds ran during a1, a2 (off) and b1.
  Final build 5.8 (p95 8.2, p99 11.0).
- Lean 'v' (the governor by measured gpu and cpu): without it in heavy fights took 150% down to 120% with the gpu idle.
  With it 150% held in mission 1, Onslaught and the range. (A screenshot's read-back stall can still cost one 5% step.)
- Range, 24 blasts at its objects 0.25 s apart: longest frame with no screenshot in it 41 ms (once), p99 29 to 31.
- Pipelines: 52 to 54 in use; made ahead on a thread at start in 19 to 31 ms. The very first run (no
  shadercache/pipelines.keys) still makes them in play.
- Tried and taken out: the render thread at a higher priority on Windows (no gain on a quiet pc; not tried on a busy one).

**New log lines / dev tools:** "frames:" (p50 p95 p99 max of the frame, the renderer's own, the game's own; count over 1.5
periods; the headset's missed), "hitch:" (the first 8 long frames each 5 s, with causes); native/perf_frame.h. `dev_lean` holds the
letters (0 for none), `dev_nowarm` no pipelines ahead, `dev_motionlog` writes motion.csv, control command `motion`.
src/game/dev_file.h: DevFile("x") for dev markers looked for in play (twice a second; each frame they were about 1.5% of samples
on both threads).

**Depth bias is dynamic state**: it was in the pipeline key and its slope goes with the resolution.

**Co-op motion** (src/game/coop_motion.h): states are played back by their sender's stamp (Header::ms, already on the
wire: protocol still 20, no struct changed), one packet plus the link's measured jitter behind; run on at most 100 ms past the newest,
errors eased over 60 ms. Partners' feet, view, barrel, hands, and enemies. States now go at a true 30 Hz (about 24 at 72 fps
before, worked out from the code). The host plays enemies a joiner runs at "now", not behind: that joiner's shots were aimed there.
Two copies on this PC, flat, 72 fps cap. Poor link = each way 30 to 110 ms at random, 3% lost. "Old" is a switch in the new build that
skipped the playback, with the old chase for bodies: near the old way, not the old exe.

| | total lag | speed error p50 / p95 | stood still / jumped |
|---|---|---|---|
| enemies on the joiner, poor link, old | 148 ms | 29 / 80 % | 1.5 / 1.9 % |
| same, new | 155 ms | 3 / 19 % | 0.2 / 0.2 % |
| joiner seen by host, poor link, old | 144 ms | 25 / 68 % | 0.2 / 0.7 % |
| same, new | 148 ms | 3 / 17 % | 0.1 / 0.0 % |
| host seen by joiner, clean link, new | 48 ms | 4 / 16 % | 0.0 / 0.1 % |

The joiner killed 3 of 3 host-run enemies through the poor link.
vr_ally_arms.cpp kEaseMs 50 -> 20 (was 50; to revert, put 50 back): the hands' targets are even now. Not looked at in a picture.

**Steam Frame**: Lean() on by default for linux arm64 (all 8 letters). 74 host files compile and link against the prebuilt game
objects of build-steamframe. Never run: no device.

## 2026-12-24: The Quest's fights, what makes them late (from the logs of 2026-12-23; the changes not yet run on a headset)
- play1.log, 78 windows of 5 s with 800+ draws: 70.1 fps average, only 35% of them at 71.5 or more, gpu 11.7 ms, render thread 10.7, game thread 6.1: none
  over the 13.9 ms on average. fps goes with the game's cpu (r -0.70) and the render thread's (-0.54), hardly the gpu's (-0.18).
- Likely why: D3DDevice_Swap (src/d3d/d3d8.cpp) held the game until the gpu was through frame N-1, so game, render thread and gpu run as one
  chain two frames long. A model with the worst window's times (8.0, 8.4 + 3.8, 13.2 ms; 12% jitter assumed) gives 67 fps held so and 72 with
  a frame more; measured in that window: 63.5. The model is agents\quest\model.py. Not proven on the headset: the "sync:" line will tell.
- Lean 'q': gpu::TitleAhead, the game may be 2 presents ahead of the gpu, not 1, for 10 s after the headset's wait (xrWaitFrame) averaged under a sixth of a
  period or a frame came late (xr::Short). Costs up to a frame (14 ms) from the game to the picture while it's on; head tracking isn't in it.
- The governor went 75% / 70% in turns about 20 times in 7 minutes, each making every target again. Now a step up that lasts under 20 s failed, and the next
  waits 30 s, doubling to 240 (dynamic_resolution.cpp, measured mode: the Quest). In the simulator at 340-420% (4 to 5 times the Quest's pixels) one
  change was a 79 ms frame; the Quest's own is unmeasured.
- Lean 'w': no wait for the gpu at a change; the old targets go with the frame's garbage. Lean 'm': the game's thread marked APPLICATION_MAIN
  (XR_KHR_android_thread_settings), the HD loader and the stock bake at nice 10. (The HD conversion was at background priority already.)
- DrawFull made a gpu::State (46,776 bytes, zeroed) on every full draw for dev_hidebone: 0.49 us each on the PC, 0.32 ms per 650 draws. Static now, all platforms.
- Log: "sync:" after "perf:" (the game's waits, resolution changes, the upload ring's peak and overruns); "frames:" and "hitch:" are perfpc's.
- The PC can't show q's gain: in the simulator the render thread is the limit and the game never waits for the gpu (0.0 ms).
- Multiview: multiview.md in the agent's kit (put it in TODO's item): layered targets and array-sampling shader variants first, both on the normal path.
- Not done: fixed foveation. The scene is drawn to our own targets, not the headset's swapchain, so XR_FB_foveation would only touch the last step; a density
  map on our targets would have to go through the glow and blur passes that read them.

## 2026-12-24: the M249's para stock remade (tools/m249stock.py, StockPaintOf in vr_gun.cpp)
- What was unreal in the old one: a flat-lit oval for a butt with some back faces turned the wrong way (the black and white glints from behind), a cone hanging off the receiver's lower edge with a gap round it, the upper rod straight into the receiver, no edges, one mirrored patch of the original texture even with the HD pack.
- After the drawings and photos in FN's M249S PARA addendum (looked at, nothing copied): an end cap filling the receiver's open lower corner (its back at z -.1435, the corner cut from y .055 down to y .018 at z -.1185), a body round the buffer and both rods, the buffer's plunger, two bare 14 mm rods, coils at the butt, a steel shoulder plate with its latch, a dished rubber pad with two columns of slots.
- Same butt as before to within 1 mm (x +-.020, y -.002...121, back at z -.330), modelled at that size (the 0.9 / 0.7 scale in StockOf is gone). 4434 triangles, 4563 vertices (was 688), atlas 1024 x 272, no texel shared by two faces.
- Painted by stock_bake.h as the M16's (receiver flat {132,74,222,102}, wear {0,70,390,112}, grip {245,175,280,230}, texels of 512 x 256), from the HD pack too. About 0.4 s on a thread on the PC. The old per-triangle bake (StockSrc, Look, kParaLook, dev_m249own) had no user left and is out of vr_gun.cpp.
- To put the old one back: `patch -p1 < m249_old_stock.patch` from the repo root (tools/m249stock.py and vr_gun.cpp; the patch has LF ends, the files CRLF: `git apply --ignore-whitespace` or strip the CRs first). The old mesh alone is also m249stock.py in git at f4dc346, but it needs the old vr_gun.cpp code.

## 2026-12-24: the eyes took turns through a frame (render_thread.cpp Wait)
- The Quest's first speed run: with the game a frame further ahead (Lean 'q') the big renderings a frame went from 8 to 16.5 and the gpu's scene time up 0.7 ms.
  The title's wait at a present (WaitFor::Frame) raised waiting_, which has the right eye catch up at every batch. It no longer does: the present's own batch
  does it. PC simulator: 17 to 14 big renderings.
- On the Quest 3 after that fix (Onslaught waves 1 and 2, 80 s a run, ten 5 s windows of 800+ draws each, same 70% resolution, 41 C; old switches / new "qwm"):
  fps 70.4, 70.2 / 71.5, 71.5; worst window 65.6, 66.2 / 69.5, 69.2; gaps over 21 ms 27, 37 / 9, 11; the game waited 7.6 ms a frame for the gpu / 0;
  big renderings 8.0 in all. So 'q' stays on. Waves of 10 and more enemies, co-op and the lag's feel: not measured.

## 2026-12-25: The range's wood is the game's (range_props.cpp LoadWood, range_draw.inc)
- User: "make sure the wood is the game's wood". It was a flat colour with noise. Now "Old_wood", level 0's own: Levels\Level_00\Unit_01.bin + 0x233680 on the
  USA disc (128 x 128 DXT1, 8 mips, texels 0x80 past the header), found by its name at header + 0x44. Read from the player's disc; its hash finds the HD pack's.
  Others there: Darkwood1 0x80D00, DirtyWood1 0xA9100 (tried on the wall: grey, reads as concrete), WoodenBoard1 0x2D5280, WoodenBoard2 0x2D7E00, floorboard1 0xB8900.
- A board's vertices: colour alpha 0.5 = wood, colour = shade, material y = the grain's axis (0, 0.5, 1), w = where it was cut. The texture repeats every 0.71 m.
- vk_shader.cpp shifts registers (t + 2, s + 6), also ones with an explicit [[vk::binding]]: binding(2) on t0 ended at 4 and drew black. room_draw.inc has explicit
  bindings on its textures and samplers: likely wrong the same way (not looked at in a run).

## 2026-12-25: The M249's stock on its world model (weapons.cpp StockWorldM249, tools/m249stock.py world)
- User: "make the world model of the M249 have the updated stock". BG1_HVY_LOD (the wall's, a dropped one, enemies', a partner's) has none: it ends at the receiver
  (z -0.1445). Same bytes in all 16 Guns.bin / Guns_s.bin, in the first person mesh's own metres, so the stock's places are the same; a lighter one, 832 triangles.
- A model in Guns.bin (read off the disc, against the drum's of 2026-12-24): +0 its sphere {x, y, z, size}, +0x90 the vertex buffer {1, place, 0}, +0xA4 the vertex's
  size (24: place, packed normal, uv), +0xB0 / +0xC0 its box's far and near corners, +0xD0 6 (a strip), +0xD4 indices, +0xD8 their place. The HVY: 455 vertices, 696 indices.
- Done in the guest's memory after 0xB5F20 (eax a Guns.bin: relocates it): the model pointed at a copy of ours with the stock's vertices and strip after its own, its
  box and sphere grown. One draw as before, the gun's own 128 x 128 texture (plain patches of it), so the HD pack's goes on too.
- The range's wall: the M249 24 cm along, the place past it empty, the WA2000 to the last column.
- dev_dumpworld misses a dropped gun: it is drawn within the 300 ms its "before" list still fills.

## 2026-12-25: Every world gun is the hand's (weapons.cpp WorldGuns, world_guns.h; replaces StockWorldM249)
- User: "use all the guns' real textures on their world models". The world models' uvs don't fit the hand's texture, so the hand's own mesh and texture (bg1_<code>.db, read
  off the disc as it runs) take their place: kPlaces has each gun's size and shift, the grips laid over the old model's (the world's are 0-37% bigger than the hand's).
- Near 2,500-6,000 triangles, far 1,400-2,700 (Coarse), 200-485 KB a gun with 7 mips. HVY, M16, BNS, GRL, RM1 and SM3 have one draw only in Guns.bin, so no far one.
- Layout: +0x1C the draws' records of 28 {1, vertices' place, .., +20 size 24}, +0x24 how many; after them, on a 16, 48 each: box far, box near, {5 list / 6 strip, count,
  indices' place (virtual)}. Texture: +4 texels (physical), +0xC the format word, +0x34 {format, w, h}, +0x44 its name. The game draws lists too. (Corrects the entry above.)
- Silver guns (Guns_s.bin, 0x5CB0 set) go by their texture's name: AK5 AS5 GK5 HV5 M45 MC5 MG5 MP5 P95 PS5 RM5 SH5 SM5 SN5. dev_silver makes every level load them.
- Memory: at most 6 MB of the game's 64 for these, and only with 4 MB left besides, or the game's model stays; ones of earlier levels go first. `guestmem` over the control:
  5-8 MB free in levels 1, 3, 4 and 6 with them on. dev_worldguns_off leaves the game's.
- The MP5's and Uzi's muzzles are 3-5 cm behind where the old models' were: flashes there not looked at.
- The range's wall: the SPAS to the bottom row and the M203 to the last column, the RPG reached over the SPAS.

## 2026-12-25: The magnum (MGN, silver MG5): recoil, one shot a pull, held as the Glock, its cases out of the back
- No recoil: our kick was off for it on purpose (HandInCamera, user 2026-12-09, with the walther). What kicked for the first rounds was the game's own gun rocking,
  until the root and the frame were held at rest. The game's kick (player+0x4C4) was there on every shot: 6.4-6.9 deg, the barrel up 10. Only the walther is still now.
- Too low: the held root, arms and muzzle frame were each taken at their own time with the fire clip between them, and kept for the session: the barrel 11.0 deg down,
  3.8 aside, 23.6 rolled, the gun 3 cm low. Now one draw (idle clip FP_mgn_S_001, no shot for 1.5 s, still for 0.12 s) gives root and arms, and the frame comes from
  the root: its grip is at (0, -0.0369, 0.0174) on the root (kMagnumGrip). The muzzle's bullets and flash go by the live frame (g_frame_live).
- The game's animation on one shot in six: sub_001EEFD0 took "a shot" as the record's count of rounds going down, unsigned; that count isn't kept with ours reloaded by
  hand and goes 0 -> 0xFFFFFFFF, so that shot kept the game's 1.8 s wait and all of FP_mgn_S_100. Signed now, for every gun.
- One shot a pull: its record (ammo+0x20) says mode 0, full auto; limited to 1 like mode 2. Wait 0.10 s (was 0.15), the trigger breaks at 0.6 of its travel (was 0.9).
- Cases: fired rounds are counted (g_cyl_cases, kept a gun), stay in their chambers, and fall one a tick once it's 0.9 out: FUN_00162FE0 with the weapon's case data
  ([[player+0x29C]+0xE8]+0x10, kind 0, the Glock's), placed by ShellEject at the chambers on bone 120. Kind 0 isn't kept once landed, as with the Glock's.
- A revolver holding more than its size (300 from a pickup) has the rest moved to the reserve.
- Control: `cylinder [out|load|shut]` works it without hands and prints its rounds; `gunstate` gives the gun and hand as drawn, the kick and the clip.

## 2026-12-25: the range, second round (solid benches, the walls' backs, paint tins, the level's cars, sound's place)
- Going in behind the benches and not back: a concrete wall of the level (Levels\Level_00\Unit_01.bin) stands over them, its back missing, and its collision
  stops only from down range. The three walls: middles (-73.67, 16.02), (-68.46, 15.87), (-63.77, 15.375) x z, 5.04 m long, 3.7 tall. Found by listing the static
  triangles round there. The outer two get their front mirrored (range_props.cpp LoadWalls); the middle one stays open, the range is shot through it.
- Static meshes in a unit file: a descriptor {1, vertices' offset, 0, box's offset, 1, stride, 0}, offsets from the descriptor; the box {max 4f, min 4f, 5 list or 6 strip,
  index count, index offset from the box, 0}, 16 bytes before it {flags, texture, lightmap}. Static stride 0x1C (place, uv, lightmap uv), props' 0x18 (place, normal 11:11:10, uv).
  The walls' upright 0x369614 (Concrete3), their foot 0x3695CC (Concrete1), the hedgehogs 0x369638 (RustyMetal1).
- The player held back: range.cpp KeepIn, feet (player+0xA0) and last place (world+0x1C0) pushed out of the boxes and kept at z <= 15.4.
- Paint tins: the game has no drinks can. Level_05 Unit_01.bin definition 0x884EB0, meshes 0x885150, 0x88516C, 0x8851C0, texture TW_tinpaint; drawn at 0.44 of their size.
- 0x1D1770 makes a kind 4 prop from a record (esi prop, edx record, a byte; ret 4): the definition by the record's id +0x40/+0x44, its arrays from the current arena
  (0x2D164C {+0xC end, +0x10 used, +0x14 align, +0x18 last}, taken when 0x2D1658 is set, else the heap, which isn't 16 aligned: crash). The level's plain cars (definitions
  82B29DD0 and 82B442D0 when loaded, health 1, no blast) down the range are made again with the exploding car's id; arrays from our own arena.
- Sound: the game's listener is always at 0 0 0 facing +z: it places its 3d voices from the player itself (right, up, ahead). Ours had world places: heard from anywhere.
  sound::Ears (audible.cpp, each frame) keeps the host voices placed. The distant shots (audible.cpp) had the same fault, and measured distance from the map's origin.
- Rack: a gone pickup's record is never free again (0x1CE380 wants used and taken both 0, 0x1BED90 leaves taken 1); 64 swaps and drops took the rack's guns. RackReclaim.
- Control: `range empty`, `range props`, `rangeobjects ears`, `rangeobjects bang <x y z>`.

## 2026-12-25: The steel's own sounds (range_objects.cpp RingSteel, assets_audio/metal_hits.bin)
- User: their 6 metalhit clips on the targets, "higher pitched ones for when a bullet hits the top of the target, lower pitched for the big part", small targets higher
  in general, from the source, quieter further away. tools/make_metal_hits.py makes 4 parts x 3 takes (0 big body, 1 big head, 2 small body, 3 small head); embedded as
  kMetalHits. A hit: a take that isn't the last one, pitch +-3%, volume 0.75 + 0.028 x push (at most 9). The foot on its post: the body's, 0.8 of the pitch, volume <= 0.14.
  The synthesized ring (MakeSteel) is gone.
- Distance: min_dist 9 (big), 7.5 (small body), 8 (small head); it was 16 and 13, so nothing changed inside 16 m. Measured in the mix's output, the game's own sounds
  off, a pistol's volume, dBA over the first 170 ms, at 10 / 15 / 20 / 25 / 30 / 50 m:
  big body -19.3 -23.1 -25.4 -27.4 -29.0 -33.7, big head -18.9 -22.5 -25.1 -27.0 -28.7 -33.2, small body -20.4 -24.1 -26.6 -28.2 -30.1 -34.5,
  small head -21.9 -25.6 -28.2 -30.1 -32.5 -36.7. A Glock's shot is about -17 and still -24 half a second on; its ring at 50 m comes 0.5 s after the shot, 2-4 dB
  over the shot's tail in its bands. Under a sniper's shot 50 m is masked for the first second.
- Pellets on one plate within 30 ms are one ring of all their push, head or body by where most went. A plate has 2 rings at most (all of them 8, of the mixer's 12), the
  oldest let go over 40 ms (sound::FadeHost). A ring within 0.25 s of the plate's last is at 0.55: at full an M16's burst at 6 m went over the mix's top (the bare
  gun's does a little too).
- Tests: dev_recsound (what goes to the device to recsound.wav, the clock in recsound.txt), dev_eyefilm with a folder eyefilm (every other frame's middle there, pc only),
  `rangeobjects bang <x y z> [part] [volume]`, `rangeobjects quiet <0|1>` (only our own sounds).
- The level's car at (-68.78, 29.91), behind the first targets: taken away (user), made again 200 m under the street (range_props.cpp LevelCars, `away`);
  its collision goes with it. Four of the level's explode, and our two.

## Melee's static and what it breaks, the scope on pause, the range's ammo and score line (2026-12-25, after v0.10.0)

- **Static on every melee hit** (since v0.7.0): Sound\Banks\Anim.awd is 16-bit PCM, not Xbox ADPCM. A wave entry's word at +8 is its kind: 1 PCM (all of
  this bank), 4 ADPCM (the guns' .wdd). MeleeSound now uses CuePcm. Found by decoding the bank both ways: read as ADPCM half the block headers are nonsense.
- The user's log: 14 swings in Naszran Town, all noticed, no enemy alive or the nearest 104-113 m off. Nothing else took a hit since the gesture stopped pressing B.
- `0x1E2D80` (esi the gun, plain ret): the game's strike at the end of the player's melee clip (from the event 0x1E89A5): from the eye (+0x100) along the
  forward (+0xF0) a sweep of characters (0xCC1F0, callback 0x1B5540), a line test, mark and sound 0x146260, alert 0x1C2880, then the blast 0x1E0970 of
  kind 0x0D (200, 1.5 m). 0x1CD7A0 (the blast on one entity) gives kind 0x0D only to entities of kind 0 (+0xC4), never props (3, 4, 7).
- Props' TakeDamage: vtable +0x20, the arguments of the characters' (0x1E8D80 kind 3, 0x1E5710 kind 4). Kind 3: health a float at +0x1A0, state +0x1A4;
  kind 4: +0x1A0 a list by part, 12 bytes each (health, state). A state's rules: [+0x118]+0x48 + state*0xD0, +0x58: bits 8 and 1 = the player's shots break it.
- A swing that meets no enemy: five lines (0x1DAFF0, 0x47, the player passed through; without that it meets the player's own body) from the eyes past the
  hand, 14 cm to each side; a prop takes the held gun's shot (100), the level the game's strike. Simulator, mission 0: each pane touched broke (rules 013F);
  the museum's exhibits (rules 00B1) take neither melee nor bullets. Not seen in a headset.
- **Scope on pause**: PCVR pauses with both sticks clicked, and the right one's click toggles the game's aim ([player+0x324]+0x45, in al into 0x1EEFD0). Cleared
  there, and in al, while a gun with a scope is held (weapon data +0xC0; +0xC5 the RPG's optic). Controller: +0x105 aiming in, 0x1BB110 the state 0x13.
- **Range ammo**: the pickup 0x1E0EB0's last argument (300) goes to the magazine (+0x18): cut to the gun's size (RackSpares), spares full at four
  magazines, filled again below one. RM1 seen: 8, one shot 7 and the pump, 32 spare. A shell loaded by hand there: not seen.
- **Score line**: the strip is as wide as its text (xr.h SetScoreWidth, kScoreMaxW 1440, kScoreLong 0.72 m).
- Dev: `props <n> shot` lists only what the player's bullets break.

## 2026-12-26: Co-op measured, a Quest 3 (v0.10.1) joined to a PC host in the simulator
- How: `--coop-port` is also the host's port for a joining copy (`--join` takes no port). `gunstate` and `npcs` over both controls, the shooter's real eye, feet, grip and
  muzzle against the other copy's drawn body; dev_hits logs each bullet's hit (whose, part, type, worth, health). A flat copy ignores `view`.
- **Partner's body** (vr_ally_arms.cpp PartnerArms): the feet were right (0.0 cm), its head 15-24 cm and its gun 16-25 cm off, the same both ways. Cause: the aiming
  stances lean the body's eye (head bone + 0, 9, 9 cm) from over its feet (another stance: 15 cm), and the hands were moved by the whole difference to stay with the head.
  Now the skeleton's bones go back level so its eye is over the real one (150 ms ease, 0.6 m at most), the hands take the height only. After: head 0-1 cm, gun 0 level,
  4-6 cm in height as before (12 once with the Uzi), barrel 0 deg, arms reach.
- **Guest's shotgun**: the same on both: 9 of 9 pellets sent, spawned, the spread (3.5-6 deg), 51 a pellet on a type 36 soldier and 34 on a type 37, the pump. (With the
  host's INFINITE AMMO on, the host's needs no pump and the guest's does: each copy has its own cheats.) Different: ragdoll::Hit knew only this copy's own player's gun.
  On the host a guest's pellet (attacker = the partner's body) counted as a soldier's rifle, power 0.8-0.9 at one place; on the guest a host's enemy took no Hit at all
  (0x1E74B0 returned first): no flinch, and its death fell the "death's way". Now the gun is the bullet's type's ([esp+0x14] of 0x1E74B0, weapons::TypeCode) and a
  player's hits on another copy's enemies go to Hit too, kept 0.7 s for the kill to come back. Two PC copies: 3 guest kills old, "head/shoulder" there and "death's way"
  here; 3 new, "shotgun" on both.
- 0x1E74B0's damage is a table's (0x1CC1A0, by part and weapon type), not its worth argument; an AI victim is hurt only if [attacker+0x324]+0x4D is set.
- **Others' muzzle flash**: 0x176BD0 puts it on attachment 0 (the gun, world rows +0x40) at a place of the weapon's type, [type entry +8] +0x80 (x y z, read at 0x176D0E
  and nowhere else). Against the hand's meshes' barrel ends: SMG 0.450 / 0.365, MP1 0.450 / 0.492 (short, not past): both put on the end (weapons.cpp WorldMuzzles, logged
  a gun a level). Left alone: PST 0.215 / 0.221, SHG 0.720 / 0.705, ASR 0.610 / 0.594, AK1 0.780 / 0.771, SM3 0.400 / 0.377, GK1 0.215 / 0.200, M16 0.800 / 0.807,
  SNR 0.890 / 0.920, P90 0.340 / 0.375, HVY 1.020 / 0.963, RM1 0.720 / 0.801, BNS 0.610 / 0.781, RPG 1.200 / 0.872, MGN and GRL none (0).
- A partner's flash was at the sender's real muzzle, 6-7 cm from the gun as drawn: now on the drawn barrel's end (PartnerGunPoint); its bullets still leave from the real one.

## 2026-12-26: MSAA (PCVR, Steam Frame)
After blackVR's (6e6f829, MIT, Daniele Pusceddu: src/d3d/vulkan.cpp). `anti_aliasing` keeps 0 OFF, 1 FXAA, 2 SSAA 2X; new 3 MSAA 2X, 4 MSAA 4X. On the
Quest build MsaaWanted is 1, the menu doesn't offer them and a saved 3 or 4 goes back to OFF (game_info.cpp Init).
- **Targets**: only colour and depth of the guest's frame size are multisampled (EnsureTarget; Image::samples), an eye's and the scope's alike. Whatever
  reads one takes Flat(t), its one-sample copy in Target::fb: colour resolved, depth its first sample (kDepthMsHlsl), never averaged. Image::flat says the
  copy still matches; Transition clears it when the image is about to be written, so it is made once a write. 8 a frame seen, both eyes (perf: line).
- **Pipelines**: PsoKey::msaa (was pad) is 0 at one sample, so the keys and the warm cache with it off are as they were.
- **Cut-outs**: the shader gives the coverage (CoverageHlsl, SV_Coverage), not the pipeline's alpha to coverage: the game's glow reads the alpha written.
  The forest's leaves are blended too (src alpha, GREATER 128, depth written), so blended draws count as cut-outs at a reference of 64 up with depth on.
- **Lighting**: run on the resolved colour it drew bright dotted rims (an edge pixel's sky, lit as the beam before it). Now pslightup runs a sample at a time
  (#define MS, SV_SampleIndex, feature sampleRateShading) from a multisampled copy of the colour (light_ms_, an eye each) and the multisampled depth; the
  half-size factor is made as before. dev_lightfull with MSAA still takes the old way (rims).
- **Cost** (RTX 3060 Ti, simulator, 1440x1080 an eye, lighting held at 3, two runs each; gpu ms off / 2X / 4X / SSAA): forest 3.8 / 4.5 / 5.5 / 9.2; the
  first level 3.1-3.6 / 4.4 / 4.9 / 8.5. Off against the build before: 3.0-3.4 against 3.0-3.3. The simulator falls to 36 fps from about 5.5 ms on, the old
  build with a higher resolution as well: its fps say nothing here.
- **Validation layer**: the same 8 messages (the simulator's swapchain) before and after, with dynamic rendering and with render passes.
- Dev: `aa <0-4>` in the co-op control, not saved; dev_renderpass takes the render pass way on a driver that has both.

## 2026-12-26: the pause menu alone in the dark (user, as blackVR; built, simulator only)

- vulkan.cpp Present: while `VrPausePage` (vr_body.cpp: a PauseMenu* page up, or what it opened, ConfirmWarning, and the weapons' logic stopped 120 ms) and the
  world still drawn, the frame goes to the theater screen. `pause_` is set at the end of a present for the next frame, whose draws outside the 2d layer are
  skipped (`Draw`; still counted in `frame_world_`), so a frame is never shown the wrong way: neither the world on the screen nor an empty eye.
- The menu gets the hud's gain (kHudGain) there too. The interrogation room stays off for it. `xr::PauseScreen` tells it from the title's menus (VrPad's panel:
  the CHEATS beside it at the theater's size, no first launch setup, co-op page or update prompt).
- MissionFailed isn't one: the game runs on behind it, its logic only stopped a moment, the dark screen came for one frame.
- dev_pauseover: over the frozen level, as before. In the simulator the pause lets go by itself after 3 s or so (known since dev_pause, not new).

## 2026-12-26: Screen shake really off (the default), RECOIL a setting
- **The old option did nothing** (corrects 2026-12-08): it compared the render view with the player's camera, sent by VrViewUsed in transform 5, but StateRanges
  (render_thread.cpp) sends the draws' thread transforms 2-4 only: always zeros there, so no correction and no "vr shake:" line ever. Taken out.
- **The shake**: 0x202080, the camera's shake modifier (vtable 0x28C1A0, slot 0x28C1B0; found from blackVR's hook at 0x2020ED, MIT, Daniele Pusceddu). ecx it: +4 age,
  +8 length, +0xC strength, +0x10 kind (1-8, jump table 0x202824); [esp+4] the camera's state: +0x10 field of view, +0x20 turn, +0x30 place; [esp+8] the time.
  0x1F2960 ends it. It comes after the player's own view, so shots never had it.
- OFF: run on a copy of the state (ages and ends as ever, the camera untouched). ON: its strength x0.88 for the call. Both in hooks.cpp sub_00202080, no recompile.
- The setting's new key is `screen_shake_on` (false); the old `vr_screen_shake`, saved true, is no longer read, so everyone gets OFF once.
- **Numbers** (simulator, `explode` ahead, head still; the eye as drawn, dev_shakelog; the same in both eyes): before, whatever the option said, 4.4-4.9 deg at 3 m, 3.9-4.2 at
  8 m, 2-5 mm; now OFF 0.000 deg, 0.0 mm; ON 4.3-4.6 and 3.6-3.7. The scope's picture: ON 3.9 deg and 31 mm, OFF nothing. The kinds of shake differ a little a blast.
  Firing the AK: 0.13 deg before, none now. Walking, and a fall of 2.5 m: none, on or off. The gun in the hand stays put in a blast either way.
- dev_shakelog's g lines are the gun list's matrix, which makes up for the game's gun animation: they move while the gun as drawn doesn't (gunstate's "drawn gun").
- **RECOIL** (VR SETTINGS, COMFORT; ON by default): the same setting as the cheat NO RECOIL (`no_recoil`), whose rows are gone from both cheats pages; RESTORE DEFAULTS of the
  cheats leaves it. OFF: hooks.cpp RecoilDecay ends the game's kick (+0x4C4), and VrGunTick's g_kick is 0, so neither the gun nor its line climbs. Held one-handed, barrel up
  on / off: PST 2.5 / 0 deg, AK1 and M16 9.3 / 0, RM1 kick 8.6 / 0. Kept: flash, haptics (less the little they grow with the kick), slide, spread, one-handed scatter, the
  rifles' own cones, the game's fire clip (the drawn gun's root 0-4 mm).
- Dev: `shake <0|1>`, `recoil <0|1>` in the co-op control, not saved; dev_shakelog.

## 2026-12-26: Both eyes in one pass (multiview), after blackVR's; MSAA on the Quest (letters, off until measured there)
Three new Lean letters (vulkan.cpp, dev_lean holds the letters instead of the default): **b** both eyes in one pass, **z** no needless discard or clip distance,
**e** MSAA's one-sample copy made as the pass ends. None is on anywhere: without them the path is as it was. To try: dev_lean `sgcdtrvoqwmbze`.
- **Why blackVR (6e6f829) is smoother on a Quest 3**, from its source: every draw is recorded once for both eyes, over two-layer targets with viewMask 3
  (ours twice; the right eye's reuse, Lean 'r', still costs 3-4 ms of the render thread); half the renderings, so half the tile loads and stores begun; `discard` only
  in shaders whose alpha test is on (ours has one in every pixel shader, which delays the depth write till the shader ran). Its default size is the
  runtime's 1680x1760; no dynamic resolution (each step a hitch), no foveation. It splits the frame as ours does and always stores.
- **b**: Image::both, two layers: `view` and `attach` hold both, `layer[2]` one each. render_thread.cpp Run: a batch is executed once (stereo::Together), then again for the
  scope only while one is up, whose targets stay single. Draw makes the matrix for each eye; the push constants are 144 bytes (two matrices and the clip), the range's
  176. Shaders by text: EyeHlsl picks a position by SV_ViewID (not a matrix: blackVR notes that doesn't compile on the Adreno), BothHlsl reads the eye's layer of a render
  target; the right eye's way back for the explosion's light and the moon is in fixed-function light 6's slots (lt[42..45]), so a draw using lights 6 or 7 gets neither.
  VR GRAPHICS' LIGHTING isn't drawn with b (a PC's; b is meant for the Quest). Needs multiview and 176 bytes of push constants, or it stays off and says so.
- pipelines.keys is "PSY2" once it holds both eyes' pipelines: an older build then ignores it.
- **e**: want_copy_ remembers which big rendering's colour or depth was read after it, last frame, and has it resolve as it ends (VkRenderingAttachmentInfo; depth and stencil by
  sample zero). A rendering whose first draw reads the copy resolves into a second one, and the two trade places: into the same one was the validation layer's one complaint.
- **The passes left, a frame**: 4 big (8 for two eyes before): the world; what's drawn after the game reads its depth; the glow put on; the hud, whose first draw reads the frame. Each
  break is a read of what was just drawn, the game's own. blackVR has the same.
- **Simulator** (RTX 3060 Ti, the first level's start, 150%, the Quest's letters, runs in turns, two each): gpu 2.7 -> 1.8 ms (scene 2.1 -> 1.4), the render thread's own
  part 6.9 -> 5.5 ms, draws 1790 -> 900, big renderings 8 -> 4. With b, z and e MSAA 2X is 1.9 ms, 4X 2.05; without e 2.1 and 2.2, a fifth big rendering and 3 copies.
  A desktop gpu isn't tiled: what the Quest gains is for the headset to say. Pictures old against new, each eye: 0.01-0.5 of 255 apart, as two runs of one build are.
- When b (or e) goes on for players: TOTEST lines for the guns, hands, wrist hud, explosions, smoke, scope, range and menus in both eyes, and MSAA 2X and 4X in a big fight.
- Co-op's name tags are the compositor's own layers: not touched.
- Merged with the pause menu alone in the dark and the shake: play, pause, return in both eyes right with b z e, MSAA off and 4X, and with them off (simulator).

### Measured on the Quest 3 (2026-12-27, dev_lean letters, a self-running Onslaught fight, 80 s each, cool: 32-40 C, plugged in)
Medians of 5 s windows; 13.9 ms is 72 fps. Resolution held still.

| run | eyes | fps (lowest) | gpu ms | render cpu ms | p99 frame ms |
|---|---|---|---|---|---|
| each eye in turn, 85% (twice) | 1791x1877 | 68.8 / 68.2 (62.0) | 14.1 / 14.3 | 11.8 / 11.9 | 17.0 |
| one pass (b z e), 85% (twice) | 1791x1877 | 71.8 / 71.8 (68.5) | 12.9 / 12.9 | 9.3 / 9.1 | 14.9 |
| one pass, 85%, MSAA 2X | 1791x1877 | 57.0 (54.6) | 16.8 | 9.3 | 22.8 |
| one pass, 85%, MSAA 4X | 1791x1877 | 45.5 (43.0) | 20.9 | 9.7 | 33.2 |
| one pass, 80% | 1686x1766 | 72.0 (71.8) | 12.1 | 9.3 | 14.5 |
| one pass, 80%, MSAA 4X | 1686x1766 | 49.5 (44.8) | 19.2 | 9.7 | 29.9 |

- One pass is worth having; MSAA isn't as it stands (4X: scene +6.2 ms, post +1.6). No crashes; nobody has looked at the one-pass picture in a headset yet.

### blackVR's MSAA against ours (2026-12-27, its source 6e6f829 and the user's own session's log and settings on the headset)
- It ran at MSAA 4X (its default), 1680x1760, 72 Hz asked for by nobody, sustained high clocks as ours; no dynamic resolution, no foveation. Its log has no frame rate (XBE_PERF only, an environment variable): how fast it really ran isn't known. The headset's own logcat line a second (VrApi: FPS=, clocks, App=) can tell, for any app.
- Same method as ours: samples stored and loaded at every rendering, always STORE, a one-sample copy for readers; it resolves apart (vkCmdResolveImage, a depth pass), ours as the pass ends. Cut-outs by the pipeline's alpha to coverage, ours by SV_Coverage. No trick there to take.
- The user's last session on our old drawing (settings backup's black.log) dipped to 35-50 fps with the render thread at 18-21 ms and the gpu at 16, 37 small renderings and 2500 draws: a third view, likely the scope's.
- Idea for cheaper MSAA: the glow and the hud on the one-sample picture (post is 0.6 -> 2.2 ms at 4X), so only the world's renderings carry samples.

### Measured: blackVR against ours, the user playing the first mission in both (2026-12-27, VrApi's line a second)
Ours: one pass, 80% (1686x1766), MSAA 4X, no dynamic resolution. blackVR: its defaults, 1680x1760, MSAA 4X. Both at cpu 2208, gpu 640 MHz, 41-44 C, gpu 96% busy: gpu bound.
- ours secs 308 fps mean 51.9 median 51 worst tenth 44 lowest 33 at 70+: 1% under 50: 38% app 17.0 tw 1.03 layers 2 stale/s 25 longest freeze median 2 max 12 app+tw 18.1
- blackVR secs 357 fps mean 58.5 median 57 worst tenth 47 lowest 34 at 70+: 17% under 50: 16% app 15.4 tw 0.68 layers 1 stale/s 17 longest freeze median 2 max 96 app+tw 16.1

### Closing the 2 ms to blackVR (2026-12-27; Lean 'i' and 'n', on by default on the Quest with b z e; not measured on a headset yet)
- The compositor had 2 layers of ours to blackVR's 1 (VrApi LCnt, its own time 1.03 against 0.68 ms). The second was the body's icons (vr_icons.cpp): the 1920x1080 card picture drawn and handed over each frame for one or two icons.
- **i**: the card's imgui is laid out first and hashed (UiHash); the same as last time, and nothing is acquired, drawn or released: a quad shows its swapchain's last released picture. Again once in 72 frames, after the theater screen (same swapchain) and after a new swapchain (xr::ScreenMade). An icon neither eye sees isn't sent (xr.cpp InView, a quarter of a tangent to spare). In Onslaught the cash's "$" keeps one layer up.
- **n**: a big rendering whose depth the game has cleared whole before any use for 60 frames running isn't stored (depth_idle_); anything that wants it after all finds it far, and the count starts again. In practice the frame's last one, the gun and the hud.
- Log: a "passes:" line every 5 s, each big rendering's gpu ms in order, the layers' picture and how often it was drawn, depths not stored. "headset" is the eyes' copies alone now.
- Simulator, the Quest's letters: layers' picture 1.00 -> 0.01 a frame, 0.7 depths a frame not stored, pictures alike in both eyes, pausing and coming back too; validation layer: the 8 known messages.
- Onslaught's hud (user 2026-12-27): the cash and its "$" layer gone, the score alone, centred on the hud's 320 by its digits (ons_hud.cpp); cash is still earned and shown in the store. So Onslaught too sends no strip layer once the hud's fonts are borrowed
- Measured on the Quest (2026-12-27, Onslaught, 85%, MSAA off, 80 s each, 28 to 38 C, no crash), gpu ms: bze 13.1, 13.1; + i 12.7 (another run 13.8, slower in every rendering from start to end, cause unknown); + i n 12.7, 12.7. So i saves 0.4 (the layers' picture 0.35 -> 0.01; the compositor's own saving not recorded), **n nothing: off by default**. All about 72 fps, dips to 63..68 for 5 s with enemies near (draws 800 -> 820..870), with and without n
- Where the 12.7 goes: the world 7.5, glow 0.7 + 0.6, gun and hud 1.3 (these with the small ones in between: scene 9.5, post 0.6, small 0.3), the copy to the two eyes 1.8

### Anisotropic filtering on the Quest, measured (2026-12-27; user: is blackVR's distance crisper for its ambient occlusion?)
- blackVR's saved settings on the user's headset: ambient_occlusion 0, anisotropic_filtering 8, msaa 4. Ours: filtering 0 (the game's own), MSAA off. Its AO (SSAO / GTAO from the depth, before the alpha list) is off by default.
- A scripted heavy fight, 6 minutes a run, 85%, MSAA off, dynamic resolution held, 640 MHz, god mode: up to 9 enemies shooting, the M249 fired at the nearest, 2 blasts every 2 s, grenades, dropped to 41 C before each; the first 3 minutes standing: off 51.5 fps, gpu 18.7 ms, the world 8.2; 4X 48.3, 20.0, 9.5; 8X 47.3, 20.4, 10.0 (spread within a run 0.4). So 4X costs 1.3 ms, 8X 1.7, all in the world's rendering. The second 3 minutes walking: the smoke's rendering 4.8 -> 5.7..7.7 by where the player stood, not comparable to a tenth.
- The compositor has 1 layer now (LCnt 1.00; it was 2), its time 1.02 ms: no lower than the 1.03 before.
- The scripted fight: dev_control (coop_control.cpp, 127.0.0.1:45500 on the headset, nc -u) with explode, onslaught spawn, aim, yaw, pad, stick.

### Quest: smoke and fire shaded by 2x2 pixels (2026-12-27; Lean 'p', on by default on the Quest only)
- VK_KHR_fragment_shading_rate, the pipeline's rate (the Quest 3's Adreno 740 has it; without it nothing changes, a Quest 2 not checked): a dynamic state on the game's pipelines, set for each draw (Coarse). 2x2 for the world's draws outside its lists (the effects: `world && !listed`) that blend and don't write depth; all else 1x1. Coverage and the depth test stay by the pixel, so edges against walls are whole; the glass and decals in the lists too.
- The scripted heavy fight, standing, 85 s each, 85%, the same build: off 50.8 fps, gpu 18.9 ms, the smoke's rendering 5.0; on 58.4 fps, 16.5 ms, 2.2. A usual frame has little smoke (0.7 ms) and gains little.
- Simulator: smoke the same, fire and tiny debris a little blocky at 4x zoom and 1031 wide; validation: only the 8 known messages.

### Quest: MSAA in the world's rendering alone, and the governor under a system screen (2026-12-27; Lean 'k', in the Quest's letters; 2X by default on the Quest 3)
- User: "see how the edges are jagged on distant things? That's the main difference between us and blackvr" (its default is MSAA 4X, and it's softer to run there at 57 fps median). Ours whole-frame cost +3.9 ms at 2X, +8 at 4X.
- **k**: the eyes' targets have one sample; the big rendering that begins with colour and depth both cleared whole (the world's, once a frame) draws into two transient pictures of 2 or 4 samples (ms_color_, ms_depth_: cleared on load, never stored) and resolves into the targets as it ends, the depth by its first sample. All after it (smoke, glow, gun, hud) is as without MSAA: so the gun's own edges aren't smoothed. If an upload ends the world's rendering early the rest of that frame has one sample a pixel (DrawFull makes its pipeline again: RendSamples).
- Log: "msaa: the world's alone, 4x, in 1.00 renderings a frame". Simulator: edges and window bars smooth, blast and range right, validation the 8 known messages. Cost on the headset: below.
- The governor (dynamic_resolution.cpp) doesn't measure while the session isn't focused, nor 0.5 s after: the user's run had two drops, 28 fps for 6 s and 57 for 3 s, in session state 4 (something of the system's over the game), gpu 11-12 ms as before, and the resolution was lowered for both.
- That run, mission 0, sharpening off then STRONG: 71.6 / 71.9 fps, in windows of 550-650 draws 71.8 both; resolution 76% / 84% on average.
- **Measured on the Quest 3** (2026-12-27 23:29-23:47, 25 to 42 C; the scripted Onslaught fight, 45 s, two runs of each, order off 4X 2X 2X 4X off; focused throughout, the gpu at 640 MHz in the fights but for a few seconds):
  - resolution held at 85%: off 58.7 / 58.1 fps, gpu 16.1 / 16.3 ms; 2X 57.1 / 56.5, 16.6 / 16.8; 4X 52.5 / 52.1, 18.1 / 18.3. So 2X is +0.5 ms, 4X +2.0.
  - IN HEAVY FIGHTS on (the player's own setting; all went to its floor, 70%): off 71.3 / 71.4 fps, lowest 5 s 69.7 / 70.8; 2X 69.4 / 69.1, 67.4 / 66.7; 4X 65.3 / 64.6, 62.9 / 62.5.
  - The user's headset set to 2X (anti_aliasing = 3) by their word. Quest 2 not measured.
- **The default** (user: "Yes, make it default"): game_info.cpp Quest3Default, by ro.product.model starting "Quest 3" (the 3S too: same chip, not measured), once a player (`msaa_default_done` in black.toml), only from OFF. Elsewhere still off. Confirmed on the headset 2026-12-28: given on the first start, and an OFF with the flag set stays off.

### Quest: more picture for the same time (2026-12-28; Lean 'x', 'f' and 'y', on by default on the Quest only)
- **f**: the world's draws shaded by place (VK_KHR_fragment_shading_rate's attachment, FoveaMap): whole to 40 degrees from straight ahead, 2x1 to 50,
  2x2 past it (42 / 31 / 28% of the picture). Only in the world's rendering, not the gun, the hud, cut-outs or the passes over the frame.
  `dev_fovea` holds other angles. At 85% held it saves 1.2 ms gpu; 35 45 1.5; 30 40 1.85, but softer and blockier at the far edge.
- **y**: where the game mixes the eyes' picture with itself (a full-screen triangle, alpha blended or added) the picture and its copy trade places and the
  shader mixes, where it was copied, loaded and blended (Trades). 0.7 ms at 85%. In the simulator at most 1 of 255 off the old way.
- **x**: the eyes' images are 2128x2224 and our picture goes in at its own size, shown by imageRect, so the compositor alone resamples it. Headset's part -0.4 ms at 70%,
  +0.5 at 85%. Far tiles and bricks a little clearer.
- **Measured on the Quest 3** (q3, the scripted heavy fight, 40 s, MSAA 2X, automatic resolution, off on on off): old letters 69.1 / 67.7 fps, 13.8 / 14.2 ms;
  with the three 71.9 / 71.9, 12.0 / 12.0; all at 70%. Earlier old-letter runs were 69.6 to 70.5, so about 70 -> 72. A quiet street's far view (q2, the same letters): 72 fps
  either way, resolution 70 / 70% -> 80 / 80%. On battery the gpu ran at 545 MHz, not 640: measure on the charger.
- Tried and taken out: the gamma ramp as a curve (no gain), the swapchains' formats told (the log: not here), anisotropy 4x on the base texture (1.7 ms), mips 0.3 sharper (no
  clear gain in a still), MSAA for the gun (has it already).
- Not measured: Quest 2 and 3S. Validation (simulator): only the 8 known messages.
- Old behaviour without a rebuild: `dev_lean` with `sgcdtrvoqwmbzeipk`.

### Round 2 (2026-12-28, after the user's play: "so much better", then enemies low-poly at first sight and after a ragdoll, dust blocky)
- Enemy detail: CharacterDetail (hook 0x1C5655, hooks.cpp). The character's detail goes by its distance (+0xC0) x tan of half the view against 5 / 22, its level at +0xC8
  (0 full, 1 medium, 2 lowest; forced by *(0x2D45D4)+0x5B24, -1 none). The 160 degree culling view made that x5.67, not the game's x0.68: the lowest model from about 4 m.
  Now full to about 7 m, medium to about 32 m (simulator, the levels read from memory). All platforms. dev_lodold the old way, dev_lodlog the log. Ragdolls not measured apart.
- Effects (Lean 'p', EffectRate, EffectsLoad): smoke, dust, fire and blasts by 2x1, by 2x2 while the frame's gpu time is over 90% of the headset's period, till it's under 79%
  (a second at least), so they give way before the resolution. Whole at the top resolution (q5) held it at 70%: "distance resolution was considerably lower". dev_dust2x2: always 2x2.
- The user's play, mission 0, Quest 3 at 43-44 C, gpu mostly 545 MHz, 275 s: 71.7 fps, lowest 5 s 69.4, resolution 78% on average; effects about half by 2x2, half by 2x1. (With the letters
  alone, 400 s: 71.7, 68.6, 81%.) "Yes it did" (look good enough).

### Shotguns: the reticle on the barrel (2026-12-28; user: "the shotgun reticle is off again, off to the side")
- The shotguns' root (bone 108) and frame were each held on their own clock, the game's gun swaying or kicking between them, and its live muzzle was put on the held frame. Now the held frame is
  worked out from the held root, as the magnum's (RootGrip; the locator is fixed to the root): kSpasGrip 0, -0.0465, 0.0607, kRemingtonGrip 0, -0.0213, 0.2099, measured with dev_retlog.
- Simulator, standing, walking, shooting: before, the SPAS up to 0.9 deg off its drawn barrel, a Remington picked up while shooting 21 deg for good; now 0.00 both. dev_retold: the old way.

### The Uzi in both hands (2026-12-28; user: "blackVR's two handed grip on the Uzi"; reverses 2026-11-25's one-handed)
- kGrips' SMG and SM5 are two-handed; the off hand's placed by kUziFit on root bone 108 (place_fit): blackVR's support_grasp turn (MIT), the palm under the handguard at -0.004 -0.014 -0.100 in the
  model (its box, blackVR's: x +-0.023, y 0.005 to 0.037, z -0.15 to -0.05); the fingers' and thumb's curls ours, by eye in the simulator from both sides.
- Taken within 8.5 cm of there (kUziReach), and not when the bolt's zone is nearer (VrRackDistance). It keeps its angle as it's taken (the shotguns' at_grab). The hands' line aims it fully from
  12 cm apart, not at all at 8 (they're about 12 apart on it). In both hands half the game's scatter. One-handed: as before.
- Simulator, dev_reload: the magazine, the bolt, then the fore-grip each took. Not checked with real hands. dev_uzifit: 28 numbers (turn, palm, curls, thumb) read again as it runs.

## 2026-12-29: Onslaught stage 1 (built, simulator only; the plan: .claude/onslaught-research/PLAN.md in the main folder)
- **Arenas**: `kArenas` (onslaught.cpp), 23 (level, section) pairs with names (drafts, the user's to change), picked by measuring each
  section's walking graph on the disc: main joined part, area, spawners. The other 19 (small or cut up) aren't offered.
- **The wall**: `ai::Bounds` (ons_ai.cpp): the graph's biggest joined part; its middle is the point with the least 95% distance; the
  radius its farthest point + 10 m if within 100, else the 95% distance + 10, 100-160. City Street (level 0) has none, as before.
  The Quarry (3:1) is two halves with no way between (596 and 555 points): the arena is the bigger one.
- **Level's own enemies**: 3:1 starts with six of the enemy's team; they held AI slots ([0x2D1988]+0x22C48+0x7C, sixteen, 0x1899F0)
  and the wave stopped at 6 alive. `DropAllies` takes out every character before wave 1.
- **Waves**: PickSpawner, RandomSpot and SpawnOne fall back in steps; `g_dry_ms` counts while enemies are owed and none can be made:
  5 s looser places, 20 s with none alive the wave is cut short.
- **Start**: `OnShot` (hooks.cpp's shot hook) or 30 s; the clocks shift by any gap in the ticks over 0.5 s (a pause).
- **Coming back**: `SafeSpot`: 25 m from every enemy and unseen, then 25 m, then 15 m, else the farthest seen; the shield is
  TakeDamage's invulnerable flag for 3 s or to the first shot.
- **Cheats**: `CheatsOff()` in cheats.cpp, hooks.cpp, esp.cpp; the options themselves aren't changed.
- **Records**: `onslaught_best.txt`: level section difficulty wave score.
- **Checked in the simulator**: all 23 load and make enemies in wave 8; dying twice, the shield, a shot ending it, a pause, the store
  opening, the end page, the menus and a start from them. **Not checked**: co-op, the store card's look, the Quest.
- Test channel: onslaught section <n> | go | arena.

## 2026-12-29: Onslaught stage 2 (built, simulator and two flat copies on one PC; uncommitted; undo: .claude/revert/2026-12-29-stage1.patch is the state before)
- **Files**: `src/game/ons_director.inc` (included in onslaught.cpp): the director, the box, the buffs' ticks, co-op help. Cards, prices and the store in onslaught.cpp.
- **Director** (`Direct`): stress 0-100 a player (health lost x1.2 a percent, enemies fighting near, kills within 12 m), build -> peak at 70 (4 s) -> fade (till 2 alive,
  under 40, or 25 s) -> rest 8-15 s. A wave of 8 or more always has one rest. Only when and where: totals and skill are as before. Groups of 2 to 4 from `ai::WaysTo`
  (points of the walking graph by the walk to the player), rules in kRules, looser each time none is found; 3 empty rounds: the old way for that wave.
  The game's voice lines can't be told apart (Speech.ssh lists only places and lengths), so far-off shots (`audible::Far`) stand for the shout.
  A point can have ways out and none in (mission 6's start): WaysTo tries the 12 nearest.
- **Cards** kCardOf, CardWants, CardMost. NIGHT FALLS fades over 6 s (LookFade) and only when it isn't night already.
- **The box**: the ammo crate of Levels\Level_00\Unit_01.bin: definition 0x8330D0 (magic 0x95820AD4 at +0x14), mesh 0x833160 (stride 0x18, a strip, 88 triangles), texture
  "Ammo_Crate"; found by its blast effect's hash 0x6855DD9BB1665600 at 0x834458. Read from the disc as it runs (range_props.cpp LoadCrate), cut at 0.155 m into box and lid.
  Its picture takes the paint tins' place in the shader (not on the range). Guns laid as the range's rack lays them; a hand that lifted the lid takes nothing till it lets go, and
  the game's own reach never takes the box's gun (pickup manager +0x5848 emptied).
- **Gun models**: a level has 11 dictionary places; `EnsureGunModels` picks the disc's Guns.bin with the most missing guns. A gun with no model is never rolled: 9 to 12 of 13 by level.
- **Buffs**: VEST in ons_ai.cpp's 0x1ED990 and 0x1ED2B0 hooks (x 0.667); QUICK HANDS in CheatTakeDamage (x 1.5, five shots); HARD KNUCKLES in OnDeath.
- **Co-op protocol 21**: `onslaught::Net` in State. Down 20 s with a partner up; helped by 3 s of a grip within 1.1 m; out of lives: back at the next wave, 1 life, half the cash.
- **Markers**: dev_ons_oldspawns, dev_ons_nobox, dev_ons_soft (health growth 1.3 at most), dev_ons_card_1..6. **Control**: onslaught card <n> | cash | lives | buff <bits> | quick |
  night <n> | stage | first <1|5> | box [near|buy|open|take|move|rolls].
- **Checked**: all 23 arenas make the wave's enemies and hold a box; director stages and rests; every card's enemies; the store's new row bought from; vest, melee healing and a 2.6 s reload;
  the lid lifted and the gun taken by a simulated hand; two copies: the box shared, a partner got up, a life lost after 20 s, out of lives and back, both out ends the run.
  Quick hands' extra damage is the AK's own code, not measured. A start is only picked where enemies can walk to it.
- **Not checked**: a headset; the store card's and wrist patches' look (layers of their own, not in the simulator's pictures); the lid with two real hands; how loud its sounds are.

## 2026-12-29: Onslaught's buff cards, the box's medkit and grenades (built, simulator and two flat copies; uncommitted; undo: .claude/revert/2026-12-29-stage2.patch is the state before)
- **The cards** (`src/game/ons_cards.inc`, in onslaught.cpp): two dealt after every wave, one bought a wave, 60 s; odds 50 / 34 / 13 / 3 for common, medium, rare, ultra; $500 / 1000 / 2200 / 4500
  (a common costs what you have if that's less; the second card is always one you can pay for). A drawback on every card but half the commons, for the card's own waves (2 for those kept for good).
  `g_fx`: a bit a card (Buff), the drawbacks from bit 16 (Curse). The last life takes them all.
- **Co-op protocol 22**: `Net.fx`. Who shot decides (`ShooterFx`); SOFT TARGETS and MORE OF THEM hold for everyone; GHOST and THEY HEAR YOU by body (`CharFx`, ons_ai.cpp Sense).
- **Head shots**: 0x1E74B0's fourth argument is the part, 0 the head (its own way to the kill, the rest the same harm: hits of 3 on parts 0 to 4); the head's word is bit 0x20 of [[0x2D12CC]+4],
  set at 0x1E78F9 for the player's bullets. HEADSHOTS ONLY: the hit taken on 65536 more health, then put back unless that bit came on.
- **BODY ARMOR**: 60% of the health on top for the length of 0x1ED990 / 0x1ED2B0, taken off first. Its blue: the health callback 0xD8D90's first argument, +0x10 r g b a.
- **The pouch** (`vr_cards.cpp`): four parts (case, flap, two cards) on bones 0, 3, 6, 9 of the gun's own draw, own texture 4 = `vr/cards.png` (our drawings: tools/cards). Its cloth, webbing and
  buckles are put in as it loads from `bc1_sd1_bla` (Levels\Level_08\stg_0001\stlevel.bin at 0x2bd80, DXT1, 512x256, found by the name at +0x44). The picture's alpha is the gun shader's shine.
  On the back of the forearm as last drawn, carried with the left controller (`VrPouchArm`). The gun hand: `kHoldCards` (vr_grenade.cpp) puts the gun away; the palm on the controller's left, thumb up.
- **SILVER**: (2026-12-31: in the pixel shader's last lines, ext.x under 0, from the lit colour: the texture swap of before never showed in test pictures, why wasn't found; our stocks turn silver too now.) Was the gun's texture redrawn in silver in vulkan.cpp, one copy a texture; no reloads (KeepAmmo). Our own stocks stay black.
- **RADAR**: tags as the last enemy's, the nearest seven (the headset's layers are few).
- **The box**: all 17 guns: `PoolGuns` puts every file's models in one dictionary of ours. The medkit and grenades (`RackExtra`): a gun's pickup given their model (+0x118) and kind 4, which nothing
  collects. The pickup table's ammo rows are named by number, their model's key at +8 (BP1_HGR_AMO); the medkits' at +0 (BP1_MED).
- **The sound**: assets_audio/card_eat.bin (tools/make_card_eat.py: the user's paper and chewing, mix 2 of 3).
- **Control**: onslaught deal [a,b[,u,v]] | pick <0|1> | eat <card>[,<drawback>] | over | cards | hit <part>,<worth> | put <m>; hands ... [left grip [right grip [right trigger]]].
- **Not checked**: a headset; how the reach, the flap and the mouth feel with real hands; the tags' look; the sound's level.
- **The box's mark** (user 2026-12-29): `OnslaughtBox` gives a price while it can be opened (`g_box_ready`, BoxTick): a green tag at any distance, in a fight too; `onslaught box` ends with tag ready|plain|none and the distance x10.

## 2026-12-29: checkpoints kept on disk, LOAD CHECKPOINT, CONTINUE MISSION (built; uncommitted; undo: .claude/revert/2026-12-29-before-checkpoints.patch is the state before)
- **From** black-xberecomp (TGP482, MIT, 2026-12-28: c7c92e6, 2698fd8, 7b5b608; reading copy in ref/black-xberecomp): `src/game/checkpoints.cpp`, `load_checkpoint.cpp`, licence in
  `src/game/CHECKPOINTS_LICENSE`. Its addresses are theirs, checked against our generated code (the asm comments). No new `[[hook]]`: the functions beside their hook places are wrapped, so the game isn't
  recompiled and an update stays "quick".
- **Theirs -> ours**: 0x20CE3A -> after 0x1B3E80 (a mission entered; one caller). 0x1EDFD0 -> before 0x13EF10 while world+0x5AE0 is 0x0A (objectives loaded, the player not made). 0x20EB92 -> after 0x1FC5D0
  inside 0x20EB60 (mission done, in the profile). 0x203EAB -> 0x1F5A80 (new profile; one caller). 0x1F8BD2 / 0x113915 -> after 0x1F8B50 / 0x1138F0, the page asked for again through 0x14240 (eax name, esi front end).
  0x1242FD -> 0x20DBC0 inside 0x124250 (RestartLevel). 0x12462A -> after 0x124330. 0x124374 -> our ExitMenu.
- **The file**: `T:\checkpoint.bin` (hdd/E/TDATA/45410083), one: mission, difficulty, unit, time, stats, guns and ammo and health (world+0x3F0, 0x50 bytes; owned guns at +0x50), objectives. Written on a mission's
  start, at each checkpoint (0x1C8D20: has 0x2F3BF8, unit 0x2A7EDC, continue allowed 0x2EC464), and the next mission after one is done.
- **When the game makes one**: 0x1EB7F0 (state 0x1C of a streaming slot, world+0x49D0 and +0x880), as the section left behind is let go of: section left + 1; never at level 6's unit 7, nor with the slot's +0x39 on.
- **Ours**: nothing kept and no button in onslaught, the range or as a partner's guest (`CheckpointsOff`); the host's co-op missions do count. SINGLEPLAYER opens CONTINUE MISSION (starts the save, or the furthest
  mission with its briefing) and LOAD MISSION (the mission select, where continue led before). NEW GAME alone with no profile and no save.

## 2026-12-29: ONSLAUGHT on the title menu, an arena select; the intro film once (built; uncommitted; undo: .claude/revert/2026-12-29-before-onslaught-menu.patch is the state before)
- **The page** is the game's MissionModeSelect (`src/game/arena_select.cpp`, from CoopMenuTick): Main.Map's first child is one long satellite picture of the country, slid along per mission; Point1..8 the missions' markers
  (the one picked plays to frame 69, its box 74x101 about 81,-42 from its clip). Found with the new control command `clips [depth] [level]` (the page's clip tree; `clips set <address> x y sx sy`). Ours holds the picture
  (kClipPlaced 0x10000, else its timeline moves it) at 4x over the arena's spot (kArenas' x, y: by eye), the marker in the middle, and takes left, right (arenas), up, down (missions) before the script. The name:
  bindings 0x2EC928 (shown) and 0x2EC6EC (0x11B9BB, 0x11B9C7), a line break for the mission under it. The column's middle is 162,240 in the Map clip.
- Every arena is open, whatever missions were reached, as the CO-OP page's always were. The level byte (game+0x2020C) is given back on the title menu, so LOAD MISSION never opens on a mission not reached.
- MISSION MODE (standard or onslaught, after a mission is picked) is gone; LOAD MISSION goes to the game's difficulty. ONSLAUGHT DIFFICULTY is as it was.
- **The film after pressing start** is film 6, C_N_US on the us disc, on the page IntroCredits: SKIP INTROS looked for "02_" and never matched it. Now by the page. `intro_seen` (black.toml) is set as it first plays; a
  settings file without the key is an earlier player's, taken as seen. `intro_film` plays it every time. The logos (LO_) are as before.
- Checked in the simulator: all 23 pictures, an arena played and quit, one won, a new player with no save, LOAD MISSION, a co-op partner following, checkpoint.bin untouched, the film once then not.

## 2026-12-29: the CO-OP page: CO-OP CAMPAIGN or ONSLAUGHT, its pick under it; long values scroll (built; uncommitted; undo: .claude/revert/2026-12-29-before-coop-modes.patch is the state before)
- MODE (now over MISSION) is one or the other; the row under it is MISSION (the 8) or ARENA (the 23, onslaught::ArenaAt), its own label by a second pair of row lists (menu.cpp OnslaughtRows, swapped in place as
  CONNECTION's are). A on ARENA opens the arena select for a pick (arena_select::Open(at)), and the page comes back on that row (OptionsFocus). The section is set as the game starts, not as the row steps.
- options_menu.cpp Scrolled: a value wider than 158 stage units waits 1.6 s, goes by at 30 units a second, waits 2 s, starts over. No mask on the clips: letters past either end are left out, the clip slid by the rest.
  Every page loaded as OptionsMenuXbox has it, so no value runs off the page's edge.
- Checked in the simulator with two copies: an arena and a campaign mission each started from the page, the partner in both.

## 2026-12-29: cards that add up, the bad cards, the gun stowed, the pouch always on (built; uncommitted; undo: .claude/revert/2026-12-29-before-card-stack.patch, then -before-stow.patch, with the folders beside them)
- **On the flap**: three kept (`g_kept`), each with its waves left; a kept kind's twin stays in the pocket and goes up as the other is eaten. Full: one off by hand first; unplaced as it shuts, its price is back.
  30% of cards have no drawback (50% of the number cards).
- **The bad five** (`Event`, fx bits 24-28): 0.4% of deals for YOUR SHADOW, 1% each for the others, from wave 2; on by themselves for the next wave, two of each a run; a random kept one goes if three are on. ALL ROCKETS
  has six alive at most. PERFECT AIM: hits per round 0.81, 0.37 without (simulator, 32 s each). GRENADIERS: half the gaps, thrown in the open too; most throws are still refused for a wall in the arc.
- **Co-op** (protocol 23): SOFT TARGETS, RADAR, MORE OF THEM and the five count for all (`kSharedBits`), the rest for the eater.
- **Stowed** (onslaught only): grip over the shoulder let go before 450 ms switches, held longer stows (`VrStow`, vr_grenade.cpp kHoldCards); pressed there again, another gun or a death brings it back. It replaces the gun
  put away by itself near the pouch.
- **The pouch** (`PouchTick`) is on the arm all the run; pockets empty but at a prize. The gun back shuts the flap, not the choosing.
- **The numbers on it** with `vr_wrist_hud`: a plate on the flap's outside (`Plate`, vr_cards.cpp), digits and words in the sheet's row at y 1570 (now 1120x1700); the head hud's four words are left out then.
- **The words** (ons_hud.cpp Word): the text font's frame scales, +8 across x0.46, +0xC down x1.35 (both were x0.5; the font is wide by itself).
- **Sounds**: `card_take.bin` and `flap_lift.bin` (the user's take-a-card and lift-flap, by tools/make_card_eat.py).
- **Every other wave** (the user, the same day; undo: .claude/revert/2026-12-29-before-every-other.patch): dealt after 2, 4.. (`DealsAfter`), so waves 9, 15 and 21 are fought with the last pick. The timed cards last twice as long (2 -> 4 waves, SILVER STORM 3 -> 6), else none
  would meet the next deal. YOUR SHADOW comes by its card alone, no more each 5th wave.

## 2026-12-29: twenty more cards, the difficulty in the draw, the waves to pick, silencers (built; uncommitted; undo: .claude/revert/2026-12-29-before-more-cards.patch with its -new folder is the state before)
- fx is 64 bits (Buff 0-24, Curse 25-38, Event 39-47), protocol 24; Net also has the host's `waves`, flags 4 (BIG GAME's shot flying) and 8 (three of a suit). Suits and ranks: `kFace` (ons_cards.inc), as drawn by tools/cards/cards.html.
- Good: VAMPIRE 8% health a kill; LAST STAND x2 under 25%; CHAIN REACTION a blast of 5 m, 400, at a head shot's kill, no harm to players; SCAVENGER the held gun's kind dropped; SLOW BLOOD speed 0.3 for 2 s under 20%, once a wave, never dealt in co-op; BIG GAME x3 on the
  first shot after a reload (4 shells for a shell gun); PICKPOCKET; HOUSE MONEY the box's first turn a wave free; DEAD MAN'S HAND (only with two good ones kept): both twice (`Twice`), and their waves left. No new blood: a blast's kill chains no further.
- Drawbacks: BUTTERFINGERS (over 8% health within 0.8 s, 60%, 5 s apart: the release button's path, vr_reload.cpp), ONE GUN, BLEEDER (1.2%/s in a fight down to 8%, 10 s off a kill), $50 A RELOAD, BLIND (hud.cpp HudItem places 1 and 2, VrHudPlane, the last enemy's tag), RECESSION (x0.25 rounds).
- Bad: LIGHTS OUT (OnslaughtNight 0.28 (0.075 was too dark, user), +0.5 for 110 ms at each unsilenced shot), BOUNTY HUNTER (kind 9, `MayTarget`), MARTYRS, SILENT NIGHT (mixer: a game 3D voice within 1.3 m of an enemy at 2%, 45% if begun within 120 ms of its shot). Each 0.7% of a deal, the shadow 0.3%, times the difficulty's.
- Hands (`HandsTick`), each paid once a run: a pair $1000, three of a suit all three `Twice`, three faces a life; three with drawbacks (a bad card counts) pay x2, "2x" by the money.
- **Difficulty**: `kOdds` no drawback 65/45, 50/30, 35/18% (number cards/the rest), bad ones x0.5/1/2, the rarities; `kPayPct` 125/100/80; a medkit at the box each wave, one in 3, one in 5 (`MedkitWave`, by the place: the same on every copy). BLACK OPS: odds between easy's and hard's drawn each deal, pay 100, 1 in 3, no end.
  Silently: the box's good guns (`Good`) x1/1.2/1.4/1.2 in weight. `onslaught_waves` 5-25, default 10; a win of 10 or more unlocks the next difficulty (`kUnlockWaves`).
- **Silencers**: in onslaught every gun that takes one is `g_owned` as it's held (vr_silencer.cpp), never put on by itself (user).
- Addresses (read in the disassembly): weapon+0x108 the silencer byte: 0x1DB8A4 and 0x1DBE4E pick the quiet fire effect by it, 0x1BDFDA the noise's class, 0x1EF51A the animation. 0x1E7090 (stdcall the character) drops a dead one's gun: type from [ch+0x29C], rounds the magazine or word [ch+0x2C0] when [ch+0x2C4] is 2,
  through 0x1E0EB0 returning to 0x1E7218 (type at esp+4, rounds esp+0x14). The grenade's blast 0x1E3700-0x1E375E: 0x1E0970 with eax 3, edx the attacker, xmm2 [0x2888F4], the stack: [0x2D45D4], &place, 0x2AF560 (up), harm, effect 0x5E980000 0x6855DD90, 0, 1, side; ret 0x24.
- Checked in the simulator: each card's effect (SCAVENGER: three magazines, 60 at most; RECESSION 90 rounds to 22); the odds over 4000 deals a difficulty; the hunter's kill ($9000 to $4500, a life) and its bounty; co-op with two copies: shared dark and silence, the hunter's $2000 to its drawer only. No ear on SILENT NIGHT, no headset.

## 2026-12-29: Onslaught's crash on the headset, the difficulty page, the arena select's sound
- Crash (21:31:03, level 5 section 7, SIGSEGV at 0xF8 in vulkan.adreno.so under vkCmdDrawIndexed, from draw_rounds with the cards,
  vulkan.cpp): `own_ready(4)` made the cards' texture between BeginRender and the draw; the upload ends the pass, so the draw
  had none open. Shown on the PC by holding the load back until the arm is posed: pass open 0, VUID-vkCmdDrawIndexed-renderpass.
  (A plain run loads it a draw early, the pouch's bones not ready, and never shows it.) Now `own_ready(3)`/`(4)` run before the
  room is made in the ring and anything's bound. Any new own texture drawn with the gun goes there too.
- ONSLAUGHT DIFFICULTY: rows DIFFICULTY, YOUR BEST, WAVES, ENEMY AI, FIRST WAVE, then PRESS HERE TO START (rows::Big: 1.2 times
  the size, 0.6 of a row apart). ARENA is gone from it (locked in on the map before).
- The campaign's level-change sound: 0x11B890 (the LevelSelect command) at 0x11BA0B: bank = [[0x2D0D60]+0xD3C8]+0x38, number
  [0x2F4128]; 0x13E460 (eax number, ecx bank) stops it, then its number as text to 0x1489D0 (eax text, ecx bank) where
  bank+0x254 is set (a stereo pair), else 0x148BF0 (eax text, edi bank). Found with dev_dumpsound: hashes 513E3258 and 5DC110DD on both pages.

## 2026-12-29: the elbows where the body tracking has them (built, simulator only; uncommitted)

- User (Quest): elbow tracking doesn't work well, the elbow stays close; ask for the permission if that's it. It isn't:
  dumpsys has com.oculus.permission.BODY_TRACKING granted, the play's log "body tracking at high fidelity: XR_SUCCESS",
  "elbows tracked".
- Was: xr.cpp needed the TRACKED bit of both elbows (one arm out of sight dropped both; how often was never logged);
  vr_gun.cpp took only the elbow's way off a guessed shoulder's line, how far out coming from the mesh's bones (0.28 m,
  forearm), so a nearly straight arm's elbow lay on the line; the off hand on the gun bent it away again.
- Now: each arm by itself, the VALID bit enough (as blackVR's, MIT), the shoulder read too (LEFT/RIGHT_ARM_UPPER_FB).
  VrPoseArms: forearm from the drawn wrist through the real elbow, upper arm toward the real shoulder, 0.25 s in and out;
  the off hand on the gun: the wrist at most 75 degrees (kSeenWristMax). The upper arm's mesh (its lower half only, a
  ragged end) drawn 2.2 times as long from the elbow (kSleeveOut), tracked arms only.
- Logs every 10 s: "xr: body: N frames, N active (confidence); elbows placed / tracked", "vr arms: left elbow drawn N cm
  off the real one". Control: elbows off | <right elbow xyz> <right shoulder> <left elbow> <left shoulder> from the head.
- Simulator, fed elbows: drawn 1-3 cm off (10 with the off hand on the AK). Real tracking not seen yet.
- Undo: .claude/revert/2026-12-29-before-elbows.patch (the whole uncommitted state before it).
- Confirmed good by the user on the Quest the same evening. That play's log: "placed left 720 right 720, tracked left 0 right 0":
  the runtime never sets the TRACKED bit, so the old check threw every elbow away. That was the fault.

## 2026-12-29: silencer grip, the box's place, Onslaught's end screen (built, simulator only; uncommitted)

- Silencer: its zone was put at kGrips' muzzle (back/down, by eye), 6 to 21 cm behind the game's (0x1D2860): over the
  fore-end, so the off hand's grip took it. Now VrBarrelEnd (vr_gun.cpp, NoteBarrel each frame: that locator through
  VrGunMap, local space; it stays put with the silencer on). Off: 1 cm behind to 7 ahead; on: 3 to 16 ahead; reach 5 cm,
  7 once held (kReachSil, kReachKeep), nearer than the gun's hold, 500 ms (kHoldMs). kGrips left alone. Simulator: M16, AK1,
  SMG, GK1, MP1, PST, P90, ASR: 0.25 s nothing, 8 cm behind nothing, 0.5 s on, 0.5 s off.
- Box: the unreachable one stood on a ledge: ways were looked for *to* the start, and a ledge is only left. Now from the
  start, and ai::PlayerWay: no step over 0.4 m in 20 cm along the floor, shut links only where one can step round.
  Checked on the user's log: 96 places walked all pass, the ledge (-22.7 17.7 350) doesn't.
  It waits for CheckLinks' first round (15 s at most) - before it a box could stand behind a shut door.
- kBoxHouses: the first place picked by hand. 5/7: -25.2 13.2 294.5, the wrecked house by the rusted car, from the user's
  last video (wave 9 cleared at 1028.6 s in the log: they stood at -14.6 13.5 286.5). NOT the house at -35 14 387: a sandbag
  bunker closes it on a fresh map. Walked there in the simulator, bought, opened. All 23 arenas: a place with a way.
- End screen: onslaught::Finishing with a page up = the pause menu's theater screen (VrPausePage), xr::SetHandsAway, the pad
  only up/down, start, A, B, and the trigger as A once let go of. Held till the level goes (3 s at most). Won, lost, restart tried.
- Control: muzzle; onslaught box way[:x:y:z[:step]] / box houses.
- Undo: .claude/revert/2026-12-29-before-silencer-box-end.patch and the folder of that name.

## 2026-12-30: the cards on now, on the holder's lid (built, simulator only; uncommitted)

- User: no card tabs over the off hand; on the lower half of the holder's lid, so a look at the wrist has all of it.
- vr_totest.cpp's DrawPatches and OnslaughtCards are gone (the tip strip there stays: LIFT THE FLAP and the like).
  CardsLook.tabs (effect bits, a partner's shared ones too, 9 at most) -> vr_cards.cpp Tabs: to 4 two a row, else three;
  the lid's buckles only while no card is on. Shown with the wrist hud off too.
- cards.png is 1120 x 3162: from y 2642 a 224 x 52 tab per effect bit, five a row (cards, drawbacks, bad ones). A new card or
  drawback needs its tab there, in its bit's order. dist/*/vr/cards.png must go with the exe.
- Undo: .claude/revert/2026-12-30-before-card-tabs.patch and folder (its cards.png).

## Co-op: a partner's pistol held as one (2026-12-30; undo: .claude/revert/2026-12-30-before-coop-grips)

- The user, of a co-op test between two flat copies: pistols held like rifles. The soldiers have only a rifle's hold: a body made with a pistol (2026-12-04) still has its left hand out where a
  fore-end would be. In vr the sent hands cover it. PartnerArms: with no hand sent and a pistol (kGunFits to 0), the gun is put 42 cm out and 13 cm under the body's eye the way the partner looks,
  the off hand round it; one controller lost the same. Long guns keep the game's pose, which fits them.
- Also: a gun of another level's never came in after a mission's first seconds: 2 dictionary places free by then and EnsurePartnerGunModel kept 2, so the pistol shown was another one, or in mission 6 still
  the rifle. Now 1 is kept (all of ours share one place). Checked in missions 1 and 6: PST, GK1, MGN each shown as themselves. The model's asked for before the body is made again (BodyState::asked).
- The Uzi's second hand (2026-12-28) wasn't known to the partner's body: kGunFits smg now has its fore-end (0.15 to 0.18 ahead).
- Tests: dev_coop_nohands (a partner with no hands sent), with --coop-echo and echohold.

## Onslaught: a wave's sound (2026-12-30)

- The user's `gamestart1.mp3` (a rise, then a deep boom) plays as each wave starts, with its WAVE words: `StartWave` on the
  copy that runs the waves, the host's new wave on a joining one. `VrWaveSound` (vr_magsound.cpp), in both ears, not placed;
  `sound::CueStereo` (mixer.cpp) keeps its two channels. Cut by `tools/make_card_eat.py` -> `assets_audio/wave_start.bin`.

## Onslaught: free cards, dear guns, the box's sounds (2026-12-30)

- The user: too much cash. Their 10-wave run on easy ended with $33338 unspent after about $5400 of cards. Now the cards
  cost nothing, one of the two a deal (every other wave, as before); cash is for the box, its medkit and its grenades.
  `kPayPct` halved (was 125/100/80/100, now 62/50/40/50); the box $1500 + $500 for each bought that run, $5000 at most (was $900
  flat; `BoxPrice`); wave 5's head start $2500 (was 3000). The free turns of HOUSE MONEY don't raise it. The same run would
  bring about $19000: 6 guns or so. The poker pair's $1000 and the hunter's $2000 are as they were.
- The rarities' weights (`kOdds`) are now all that keeps the rare cards rare.
- The grip takes a card (was the trigger): pressed over it and held about a quarter of a second (`Pouch.gripped`). While the hand is
  over a card or has the flap `CardsBusy` is true: that grip takes no grenade and doesn't bring the gun back.
- The box's sounds: the user's openbox1.mp3 and closebox.mp3 (`assets_audio/source/open-box.mp3`, `close-box.mp3`), cut by
  `tools/make_card_eat.py`: 0.13-0.60 s the hand (`box_touch.bin`), 0.70-1.775 s the creak (`box_creak.bin`), the close from its
  first hit (`box_slam.bin`). Played by the lid's own motion on every copy (`BoxTick`): the creak as it passes 5%, the creak backwards as
  it starts to shut by itself, the slam as it lands. The lid shuts by itself in about 0.9 s (was 0.45) so the creak fits.
- Undo: `S:\BlackQuest\.claude\revert\2026-12-30-before-grip-cards-box-sounds` (and `.patch`).
- **Bombed Square had no room for pickups**: the mission's own fill all 64 places (peeked: used bytes [0x2D0D64]+0x5804, 64 of 64 in
  5:7, 39 in 0:1), so "the drop made none": the box's gun was given straight to the hand and its lid fell, no medkit or grenades
  lay beside it, and dead enemies dropped no gun (the headset's log of 2026-12-29 too). `weapons::RackRoom`, each second from
  `BoxTick`: the farthest from the player go (never the box's own, none within 15 m) till 12 are free.
  A record freed and used again at once hung the game: 0x1CE1F0 puts it at the head of the world's list ([world+0x5CB4], next +0xB0),
  and one still in it made the list a ring. 0x1CE270 (esi the pickup, edi the world, one argument 0) takes it out if +0x13B is set, as
  the game's own reuse does at 0x1CE43F; `RackReclaim` now calls it. (Found by reading 0x1CE380, 0x1CE470.)
- The user: the whole creak backwards sounded odd. Shutting is now the hinge's squeak alone (`box_squeak.bin`: open-box 1.445-1.76 s over 5 kHz,
  backwards), then the slam; the lid shuts in 0.45 s.
- Opening, the squeak comes 0.25 s sooner than recorded (0.50 s into the creak, was 0.75): filtered off and laid over it (user).

## 2026-12-30 evening: the feel round (racking, grips, buzzes)
- Undo: `S:\BlackQuest\.claude\revert\2026-12-30-before-feel-round` (the six sources and the lists).
- **blackVR has no underhand hold**: racking lays one fitted grasp a gun (`rack_fit`, weapons.cpp 2071), always from above, whatever the
  hand's turn; palm up only decides whether the fore-end or the handle is taken. Ours (vr_gun.cpp `OwnRack`): at the grab the hand's
  roll about the gun's line (vr_reload.cpp `g_rack_roll`, from the controller; 0 palm inward, 90 palm up); from `kOwnRack` 45 to 170 degrees
  the hand keeps the controller's turn, live, its fist's middle put on the handle (a pistol: the slide's middle, 3 cm under its top, where
  along it it was taken), the fingers wrapped round it. Else the game's grip as before. Tried on the Quest first and dropped: the angle
  between the palms (71..125 degrees at any roll, so always "own") and the palm's way up (the AK grip's 0.51: never "own"). The MP5 has
  no grip of the game's: free as before. Each grab logs its roll.
- Pistol slides: also taken with the fingers within 2.5 cm of the slide's box (vr_reload.cpp `kSlides`; the boxes and the open fingers' place,
  5 cm ahead of the grip, are blackVR's, MIT). The nearer of slide and two-handed hold takes the hand, as on the Uzi.
- A loaded rack: the round is taken off and thrown at 75% of the pull (was at the release, not shown): `VrRoundOut` -> hooks.cpp
  `CylinderCaseTick` -> the game's spawn 0x162FE0 with the held weapon's case data ([[weapon+0xE8]+0x10], as the magnum's), at the port by
  ShellEject. It's the game's spent case model: no bullet in its tip.
- The two-handed aim: `AimShare`, 0.14 s in, 0.12 s out (was one frame); let go, the last turn fades in the gun hand's axes. A grip shut up to
  0.3 s before the grab point takes it; let go after 0.25 s under 0.4 while still there (0.15 s away from it, as before).
- Buzzes: melee 1.0/0.1 s an enemy, 0.6/0.06 s a thing; the box's lid ticks 0.3 (was 0.15), its slam 0.4..0.9 in both hands within 2.5 m;
  the wrist flap ticks 0.2.
- C: ran full (0 bytes) during this. The scratchpad's `quality` and `questmsaa` were moved to `S:\BlackQuest\.claude\scratch-old`.
- Checked on the Quest by script (dev_control `hands`), AK and Glock: rolls -90/0/40 the game's grip, 70/110 the hand's own; a round out each loaded
  rack; a grip shut 0.18 s early takes the gun; 72 fps, no crash. Buzzes and looks: the user's. A test run writes checkpoint.bin (one slot): back it up first.

## 2026-12-30: Onslaught's co-op cards (ons_coop.inc; tested with two flat copies on the PC, not on a headset)

- **Eleven good, four bad, and a rule**, dealt only with a partner in the game: BUDDY SYSTEM (5 m, a quarter less), CROSSFIRE (x2), BLOOD BROTHERS, TAG TEAM (x1.5
  while a partner's magazine is empty), SPOTTER, COMBAT MEDIC, ADRENALINE (10 s), GUARDIAN ANGEL (once a wave), JOINT ACCOUNT, COPYCAT, SPLIT THE DECK; CHAINED (15 m),
  FRIENDLY FIRE, HOT POTATO (20 s), RADIO SILENCE (one wave each). A PAIR: the same card eaten by both after the same wave, twice as strong for both.
- fx bits: 36 cards + 14 drawbacks + 13 bad = 63 of 64. **Protocol 25**: Net has pairs, last card, kills, saves, pay, harm to partners, the one in the sights, the hunted.
- Both players' draws come from one seed (the lower session's, with the wave): 14% SPLIT THE DECK for both, then to 50% one same card for both.
- JOINT ACCOUNT: a kill always paid every player, so it adds the partner's whole pay to one's own. CHAINED and FRIENDLY FIRE stop at 8% health.
- **The game holds its fire on its own side**: the weapon's tick 0x1EEFD0 at 0x1EF625: [weapon+4], what's in the sights, type +0xC4 0 and side +0x39C 0, then no
  shot (its state +0xD8 0). Found by reading the tick for side checks after shots at a partner's body never left. Taken out for the call in FRIENDLY FIRE only.
- Fixed in the test: SPOTTER wrote through an iterator its own insert had moved (a crash); GUARDIAN ANGEL's spent wave started at 0, spent before wave 1.
- ctl: "onslaught coop" (the state), "onslaught dry 0|1", "onslaught eat 25..35", "onslaught event 9..12".
- Undo: .claude/revert/2026-12-30-before-coop-cards has the files before it, but onslaught.cpp/.h, ons_ai.cpp and cheats.cpp only as they are after (after/).

## 2026-12-30 (night): a crash on taking a dropped gun in Onslaught (user's headset, level 3 section 3)

- Tombstone: 0x1B7FF0 (runs the triggers whose ids are in a list) from 0x1E4678, a taken pickup's update 0x1E4580; the list's address, [[pickup+0x158]], was junk (0xBF2B22D1).
- Pickup +0x158 = its linked scripts (ids, a count byte at +4). Set by a mission's setup 0x1DDEF0; a drop's, 0x1DDE90, never writes it. The
  game doesn't use a mission's record again (+0x154 stays 1), but RackReclaim does, so a drop had an unloaded unit's link. New with RackRoom (12 far ones let go).
- Now: RackReclaim clears +0x158 and the id (+8, +0xC); in Onslaught 0x1E4580 clears the link before every update. Undo: .claude/revert/2026-12-30-before-pickup-crash.

## 2026-12-30 (late): the elbows' start, the box refused, one gun, enemies let go (user's play of 22:23, level 3)

- **Elbows**: the runtime gave isActive false for 260 s (none at all in the 85 s run before), then every frame. Its service logs an "Automatic calibration"; the tracker was made at 2.1 s,
  before the session's focus. Now made 0.3 s after focus; silent, it's told the player's height (XR_META_body_tracking_calibration: head over the stage's floor + 0.11 m, 1.72 with none) after 1 s
  and every 5 s, and made anew after 12 s, 5 times. Log: "xr: body live N ms after it was made (calibration N)". Which of the two did it isn't known: read that log.
- **Box**: three tries with $527 to $1147 of $1500, each refused after the touch's sound. No try with the money in the log. Now LidSound Slam at 0.35 and HintNow with what's missing; "box: locked",
  "box: a grip by it at x y z".
- **One gun**: weapons::OnlyHeld (0x1C9B90 frees the other slots' guns; inventory +0..+0x13, a word an ammo kind, to 0 but the held gun's 3 clips), from Start till it takes.
- **Let go, another made**: a stuck (ai::Lost) or far enemy was released and a new kind drawn. Now PlaceAt of the same one at a RandomSpot (else the graph 14-120 m, else a spawner's place, all unseen), ai::Moved; let go only after 12 failed tries (a minute), and then the same kind is made with the health it had (g_again). ctl "onslaught lost".
- Undo: .claude/revert/2026-12-30-before-box-elbows-loadout.

## 2026-12-30 (23:06 play, level 4 section 7, EASY, 5 waves survived): pickups by hand only, grenades back, 75% health, the end page

- The play: elbows live 0 ms after the tracker was made (calibration 2), made at 2.1 s; the box paid and opened; health never under 842 of 1200 in the 10 s log lines. Difficulty 0: enemies' rounds are already x0.65 there (ai::Harm).
- **Pickups**: 0x1EAF40 (the pickups' update, called at 0x1F12E9) clears [0x2D0D64]+0x5848 and each pickup's touch test 0x1EACE0 sets it to a weapon by the feet; VrPickupTouch clears it after, in the headset only.
  VrPickupBefore still sets it to one in a hand's reach, so only a hand takes one; the hud's "pick up" hint (0x1314F6 reads it) shows then too. Ammo, health and the rest go another way in 0x1EACE0 and are as they were.
- **Grenades**: the grip held 150 ms (his accident's was 180 ms from take to let go, at 0.1 m/s), the front band 0.30 across and 0.20 forward (were 0.40, 0.25). Let go within 8 cm of a belt zone at under 1.2 m/s (fastest of 150 ms, in the room): back, none used. Log "put back on the belt" / "let go at|off the belt".
- **Health**: onslaught::Frail 0.75: 0x1ED990 (rounds) and 0x1ED2B0 (blasts) run on that share of health + armor + angel, the rest put back in full's terms. Checked flat: a rifle round 26 -> 35, a blast 134 -> 179.
- **End page**: MissionFailed's Main > Continue at y -88.8, RESTART -63.8, title -160. Its two inner clips moved to -23 and 0.78 (Continue itself placed no longer fades in: invisible); best gun dropped, shorter words.
- Undo: .claude/revert/2026-12-30-before-pickup-grenade-health.

## 2026-12-31 (user: "perfectly difficult"): no map guns or ammo in onslaught, quit without the question

- **The level's own pickups**: 0x1DDEF0 (called once, 0x1E14B2, by the level's pickup setup) marks its record in weapons.cpp's g_mapped; 0x1CE380 (a free record taken, eax) unmarks it. ClearMapPickups each onslaught
  tick takes out the marked ones of kind (+0x140) 1 ammo, 2 gun, 4 suppressor. Left: kind 0 medkits, kind 3 (no touch case; read as the intel items, not checked). Kinds from the jump tables 0x1EAF28 (touch) and 0x1E14E0
  (setup), read from the xbe. Level 0 keeps SHG/SH5/RM1/RM5. Not in the range or the campaign.
- Checked flat: City Street 26 gone, the SPAS at -6.6 -0.3 61.0 and 7 medkits left, a dropped AK stays; Tank Yard (level 3 section 3) 17+4+23 gone over its three units: it has no medkit of its own there.
- **Quit**: 0x124750 is "QuitFromMissionFailed" (registered at 0x12483D), 0x124850 the pause menu's "QuitLevel". On the end page, A on quitButton calls 0x124750 itself. The title menu then goes on by its own ONSLAUGHT button
  with OptionsMenuXbox as its page (arena_select::Again/TakeAgain): a "back" on the title menu is its quit-the-app question, which also met co-op players after a match (TODO's co-op quit): theirs goes by the CO-OP button now.
- Checked flat: quit on City Street and Tank Yard to their difficulty page, B to the arena select; a host alone to the CO-OP page. Restart on that page still asks.
- Undo: .claude/revert/2026-12-31-before-map-pickups-quit.

## 2026-12-31 (00:01 play, River Road, EASY, 5 waves, won): the box's medkit, the blank CONTINUE, the empty SPAS

- **Box medkit and grenades**: RackExtra gave them kind 4, which the touch test 0x1EACE0 does collect (0x1EAEBA, the suppressors): standing by the box took them for nothing, laid again five times, then never. Seen in a flat run
  (silencer line "a suppressor picked up for type 0" at each). Kind 5 now: 0x1EAD59 leaves anything over 4.
- Medkit types (table+0x10, 16 bytes a row, +8 its use): 0 carried (0x1EA6B0, player +0x8E1 to 3), 1 used at once (0x1EA730: health = sqrt(health + 0.25), of 1). Both work flat. River Road places only type 0 (24 of them).
- The play had NO MEDKITS eaten at wave 2 for 4 waves: every medkit taken was put by unsaid. Now said. RackRoom also took far medkits for room: now last of all.
- **Blank top button**: 0x2EC464 (kAllowContinue), set by the arena's sections as checkpoints, made MissionFailed's CONTINUE live: without its text, and it started the level again (0x1240D0). Finish sets it 0.
- **SPAS**: clip 0 and nothing waiting left g_spent on, so pump_need: each grip unlocked the pump (log 335-338 s: opened and shut three times). blackVR's (weapons.cpp, a pump gun not owed a pump is locked) taken as a rule: none owed
  while empty, a pull of 1 m/s past the gun hand's own speed still opens it. The hands' line comes back over 160 ms after a stroke (vr_gun.cpp frozen).
- ENEMY AI row and the onslaught_ai setting gone; ai::On is true but for the dev files.
- Undo: .claude/revert/2026-12-31-before-medkits-continue-spas.
- **Silencer**: hold 500 -> 100 ms; the attach (0x19) and detach (0x1A) clips, 3.0 s, are run to their end 1.75 s in (SuppressorAnimCut, hooks.cpp SkipInspection), the flag set there (the detach's own comes at 2.3 s).

## 2026-12-31: the Quest's late frames, and the resolution's changes

- Four of the user's plays (12-30 22:34 to 12-31 00:02, 29 min of Onslaught, 125,010 frames): median 72 fps, 207 frames late (0.17%). Of 208 "hitch:" lines 65 came within 90 ms of a "dynres:" line; 57 of 75 changes had one, the
  renderer's own cpu then 14-20 ms against 9. "resolution changed (worst 0.0 ms)" missed it: the targets are made at their next draws, two frames running (the game's two front surfaces). Taken to be vkAllocateMemory of the frame's
  pictures (not timed on the headset yet: "targets remade" in a hitch line now has it).
- vulkan.cpp: the frame-sized pictures have memory of their own, big enough for RENDER RESOLUTION, kept through a change (Allocator Keep/GetKept) and taken by the next ones at once; their first barrier waits for all before it
  (Image::reused). Targets of a fixed size (the glow's, the scope's) stay. The shading rate's picture is kept for each of the last resolutions.
- dynamic_resolution.cpp: a step up needs 8 s of measures and fits the worst of them, and goes all that fits at once (was: a step of 5% by the last second).
- dev_dynres (a file, read at the start): the resolution swung every 2 s. PC, flat and in the simulator with the Quest's letters and MSAA 2x, Vulkan validation with sync checks: every picture in kept memory, no errors of it; the eyes' pictures right.
- Undo: .claude/revert/2026-12-31-before-smooth-resolution.

## 2026-12-31: the world's draws neither eye sees, left out
- The game culls through its own wide view (160 x 150 degrees, so a turned head finds everything there); the eyes see about 110. The rest was still
  copied and drawn. native/cull.h + VulkanBackend::OutOfSight (Lean letter 'u', on everywhere): a draw's box (kept by its vertices' address, looked at
  again each frame by two of six sample vertices, whole every ~150 frames; one that changed 3 times is always drawn) through the draw's own vertex program
  (the position's part of the microcode, run for 5 points: if it's no matrix, or it's skinned or reads a relative constant, the draw is drawn) and both
  eyes' EyeMatrix. Not for the gun list, shadows, the hud, the scope, our grenade.
- Measured in the simulator: 140 to 180 of 530 to 770 world draws a frame left out standing or turning (6 to 22 down some streets), up to 290 with the PC's letters;
  1.5 to 3.4 MB a frame not copied. Processor: about even (the check costs what the copying did). On the Quest: below.
- dev files (read at the start): dev_cullcheck (PC: draws them after all and counts their pixels: 0 wrong in every run, each eye alone and both in one
  pass), dev_cullall (with it, Quest's letters: hidden draws and overdraw. In sight, 35 to 40% of draws have no pixel showing; solids cover the picture 1.75
  times, the rest 0.7 to 0.9), dev_culltime (its cost), dev_cullswing (off every other 5 s report: compare "passes:" with and without a "sight:" line, for the Quest).
- Log: "sight:" each 5 s. Undo: .claude/revert/2026-12-31-before-offscreen-cull (vulkan.cpp; native/cull.h is new).

### The Quest: the scripted fight with and without (2026-12-31, .claude/scratch-old/quality/tests: headset_ms2.sh, 85 s, 75%, MSAA 2X, dynamic resolution off)
- gpu ms with 'u': 12.47, 12.03, 12.53, 12.25; without: 12.82, 12.69, 12.91 (a fourth won its arena early: left out). About 0.5 ms saved, all in the world's rendering
  (7.7 -> 8.0 without in the first, 7.1..7.9 against 7.9..8.0). 72 fps either way. The first two of each are the build before the two fixes here.
- A hitch of 20 to 30 ms every 7.12 s (512 frames) with it: the remembered boxes tidied up at once. Now a table of one size (cull::Kept). After: 10 and 8 hitches with, 13 without.
- **A crash, every run, with and without**: SIGSEGV at 0x14B5F0 (+1736) < 0x1780B0 < 0x1F1080, a frame of blasts in which RackRoom let far pickups go. 0x14B5F0 goes through the frame's
  contacts ([0x2D45F4]+0x2980, 0x30 each, the two things at +0x24, +0x28, count [0x2D45F4]+0x8B00) and reads the body (+0xB4) of those of kind (+0xC4) 3, 4 or 7: 0 once 0x1CE270 took the
  pickup out. Found by the tombstone's addresses in the unstripped libmain.so and the recompiled code. Now weapons.cpp overrides 0x1780B0 and leaves such contacts out first.
  After: no crash in four fights, 13 or more clearings in each of the longer ones looked at. Its log line is Info level, so a release log doesn't show it stepping in.
- The test's best score was taken out of onslaught_best.txt again; saves and settings the same as before.

## 2026-12-31: the world's draws hidden behind nearer ones, left out (Lean 'h', off by default everywhere so far)
- vulkan.cpp HideTake: as the world's own rendering ends (both eyes' clear one; before the smoke, the gun) a small pass keeps the farthest depth of each 16x16 pixels, both eyes, and
  copies it out; read when its frame is done (HideLook), as metres, with halves of it (cull::Depths). Hidden: a draw's box, taken to that older frame's eyes, wholly behind
  the farthest of the tiles it covers, in both eyes: 1% and 15 cm to spare, a tile round it, more for how far the eye has moved since and how near what hides it is. Not looked at: the eye 60 cm
  or a third of a view away, what the older frame didn't see, stencil, other depth tests than less/equal.
- Simulator, the Quest's letters: 111 of 565 draws in sight left out standing, 30 to 65 of 220 to 380 walking and turning; with nothing to spare it'd be 206, and 73 to 139.
- Checks: dev_hidecheck (each left out looked at again in its own frame's depth: 0 not sure standing, about 0.1% walking), dev_hideswing (off every other 5 s report): pictures with and
  without differ no more than two of the same do (0.00 to 0.46% against 0.00 to 0.57%, four ways faced). Validation with sync checks: the 8 known messages of the simulator alone.
  A picture taken (dev_eyeshot) ends the world's rendering early: that depth is empty, so nothing's hidden the next frame. An early depth is always farther, never nearer.
- Weak spot: what hides something moving by itself faster than a tile in the frame or two between (a door, a near enemy): shown that much late.
- Undo: .claude/revert/2026-12-31-before-hidden-cull, or take 'h' out of the letters.
- The Quest, first way of reading the depth (fights of 85 s, 75%, MSAA 2X; with, without, without, with, with, without): gpu 13.54, 13.73 with (a third read 7.59: its counter wrong, left out)
  against 12.31, 12.54, 12.32: about 1.2 ms worse, 70.1 to 71.3 fps against 71.9. The skip pays (the scene 9.65 -> 8.35 ms, 126 to 143 of 460 to 550 left out) but the small pass
  cost 2.2 ms ("small" 0.31 -> 2.5). So off, and cheaper ways to try, by dev_hide (letters, read at the start): f all the pixels (that one), q a quarter of them (default),
  1 four a tile (only to see the fixed cost), c by compute straight into the buffer, 3 every third frame. PC: q, qc, qc3 hide as many as f did (110, 111, 111), validation clean.
- Timed on the Quest (75 s fights, same settings; build 4E5926A5), gpu ms (scene + small): q 12.15 (8.92 + 0.84), qc 12.07 and 12.18 (8.83, 8.89 + 0.83), qc3 11.94 and 11.96 (9.00, 9.04 + 0.51),
  1 11.92 (9.05 + 0.42), without 11.81 (9.02 + 0.32; one run, at a lower clock than most). 72 fps in all. No version pays: **left off**. The scene is hardly quicker with about 120 draws fewer, so most of
  the first test's "1.25 ms saved" was likely time counted in the small pass instead. Likely why: hidden pixels were already thrown away by the gpu's own depth test, only their vertices were saved.
  Its TOTEST line is out again. Don't try again unless vertices become the limit.

## 2026-12-31: the Quest's resolution in fights: the rules stay, the gpu's clock on battery
- The user's logged play (2100 s of fights, 85% asked): 74 to 82% on average, 85 -> 70 in one step and back by fives, a change every 20 to 30 s. fps slips from 12.5 ms of gpu up (the compositor
  takes 1.1 to 1.2 more of the 13.9). At best 1 to 2 points more could be had; modelled on those logs (.claude/scratch-old/drgov.py, drgrid.py: 144 sets of rules), none was sharper without more late
  seconds. dynamic_resolution.cpp not changed. The 0.5 ms of the off-screen skip comes back as 1 to 2 points by itself.
- **On battery the gpu runs at 545 MHz, 640 only when charging** (Meta's os-cpu-gpu-levels and po-quest-boost pages: charging lifts the ceiling without the level shown changing; the one unplugged run, xA 2026-12-28,
  85% held: 545 MHz, 50 fps). The user plays, and every other test was run, on a powered strap. Levels (Quest 3/3S): 4 545, 5 599, 6 640. 5 wants "dynamic resolution enabled" or trade_cpu_for_gpu_amount 1; 6 both.
  How a native app says the first isn't written down (XR_META_recommended_layer_resolution, a guess), and the trade takes a level from the cpu, at 9 to 11 ms a frame already: both left out, untried.
- **Instead (user 2026-12-31): on battery a tenth lower.** dynamic_resolution.cpp PowerPoll (main loop, every 5 s, SDL_GetPowerInfo, Quest 3 and 3S alone; two looks alike before it counts) and Base():
  85 -> 75% at most, the floor 80% of that. Only with DYNAMIC RESOLUTION on (the default): off, the player's own number stands. The menu's row says "ON (NOW 75%, BATTERY)".
  dev_battery (1 or 0 in it, read each time) stands in for the battery. PC, simulator with validation: 85 -> 75 -> 85 as told, a 3 s knock ignored, no new messages. Not seen on a headset unplugged yet.
- Undo: .claude/revert/2026-12-31-before-resolution-in-fights.

## 2026-12-31: the card pouch's flap taken from nearby, the chewing shorter
- ons_cards.inc PouchTick: was: a press within 7.5 cm of the flap's free edge (5 open) at that very moment. Now any part of the flap counts, 12 cm off it shut (6.5 open, where a card in reach comes first),
  a press begun up to 0.6 s before getting there too. The drawn gun hand goes onto the edge in 0.1 s as it's near (CardsSnap, vr_gun.cpp right_delta), stays on it through the lift, and isn't drawn back
  until it's been away. The flap goes by how far the hand has moved since (x 1.3) and opens on letting go past 0.5 radians (was 0.7, shut under 1.5, was 1.3): 7 cm up opens it. Near it the grip is no grenade's.
  Log: "the flap in hand, from N cm, N ms after the press". Simulator, hands by dev_control: 11 cm off the edge, 10 to the side, 8 off the hinge, gripped early on the way in: taken first time; 17 cm off: not.
- card_eat.bin: 4.6 -> 3.9 s, faded over its last 2.2 s after the levelling (tools/make_card_eat.py). The other sounds come out the same as before.
- Undo: .claude/revert/2026-12-31-before-flap-snap.
- The chewing's low whoosh (two puffs of breath on the microphone, under 200 Hz, 25 dB up by the levelling): cut below 300 Hz before the levelling; 50 dB down or more under 120 Hz, the chewing as it was. Undo: .claude/revert/2026-12-31-before-chew-whoosh.

## 2026-12-31: a slight buzz for every grab
- Missing: the gun from the back (vr_body.cpp: as the held weapon changes within 2.5 s of a grip over the shoulder, 34 ms in the simulator; none if no switch comes), a gun off the ground by the left hand
  (vr_pickup.cpp: only the right one buzzed; now the hand that took it, a lighter one in the right), the silencer off the ground (vr_silencer.cpp). The rest had theirs: grenades, magazines, shells, slides,
  fore-ends, cards, the flap, the box, medkits and ammo. Undo: .claude/revert/2026-12-31-before-grab-buzz.

## 2026-12-31: rounds going by the head, the hearing dulled by a blast
- The game has its own (found by its tunables' names "BulletBy" and the waves BulletByS0-5 in level_00\Level.awd, 16-bit PCM 20 kHz): an enemy's tracer 0x168E20 (edx the tracers, bl 0; start, end; ret 8; drawn
  4 times in 5, then a second chance; 18 at most) calls 0x151470 (ecx &from, eax &to, [esp+4] the sounds' manager; ret 4): where the line comes nearest a point 0.5 m ahead of the camera (world+0xC0 forward, +0xD0 place),
  within 0x2AB390 (5 m), volume 1 within 0x2AB394 (1 m) then 0x2AB388 (0.5) to 0x2AB384 (0.1), played by 0x14DD50 (&at, volume, &direction). Measured: 15 by, 15 played, on voices with no 3D, volume 0.06 to 0.92.
- Now (bullet_by.cpp, in the headset only): the same six by turns through PlayHost where the round went by the head, 1 within 1 m to 0.25 at 5; none for one stopped before the head; 35 ms apart (pellets). Simulator, the
  mix recorded (new marker dev_mixdump: mix.raw, front pair, float): 8 to 31 dB over the 60 ms before, louder on its side.
- Hearing (mixer.cpp Muffle, asked by vr_lights.cpp's 0x1E0970): two poles, 18 kHz down to 450 Hz, up to 35% quieter; from 0.4 s after the blast (its bang is over by 0.6), held 0.3-1.2 s, open again over 1.2-3.2 s. All of it
  within 2 m, none past 1.5 x the blast's radius (5 to 10 m). Everything heard, a partner's voice too. No ringing.
- Undo: .claude/revert/2026-12-31-before-bullet-cracks (and delete src/game/bullet_by.cpp).

## 2026-12-31: onslaught's enemies stumble; the game's own music through the waves
- **Stumble** (onslaught alone): ons_ai.cpp Stumbles: the harm of the last 0.3 s past 28% of a full health (16% struck under 0.75 m, a leg; twice for the machine
  gunner and the shield): off its balance 0.7 s: no firing, standing, pushed 0.45 to 0.8 m the way it was struck, dying away over 0.5 s, only with 1.2 m free and a
  floor there; then the aim settles anew (0.3 s). Not again for 6 s. The push writes the character's place (+0xA0): the game's own hit reaction holds it still, the
  mover (0x18D4B0) says walking (4) and it goes nowhere. An M16's 26 a round of 125: two quick ones do it, one doesn't. The look: ragdoll.cpp Stumbles, on the
  composed bones: bone 1 about the feet 0.13, the waist 0.42, the head -0.22, the left arm out 0.75, the gun arm down 0.5 rad, up in 0.14 s, swinging back to nothing at
  0.95. Off with the ragdoll option. dev_ons_nostumble. Co-op: the host's go to the partners as a hit reaction with the clip 0xE0 + the way in 16ths (coop_npcs.cpp;
  not tried with two); one a partner's copy runs is seen on that copy alone.
- **The streams' format** (.bks; found by its silence, 0C every 19 bytes, checked by each block running into the next, 0.8% off): 32000 Hz; a channel's pieces of
  0x4000 by turns, left first; a piece 862 blocks of 19 bytes (then 6 over): two int16, the low 4 bits of the first the predictor (0 0, 240 0, 460 -208, 392 -220,
  /256), of the second the shift; both are samples, then 30 of 4 bits, high first: ((n << (20 - shift)) + c0 p1 + c1 p2 + 128) >> 8. The table: 05000000 00400000
  then 01, channels, tracks, 00, 0x2000, 0, and a track: u16 start, u16 length (in 2048s), u32 rate. In the .ssh (+0x0C); a level's Music.bks: in its leveldat.bin.
- **Tracks** (level: seconds): 00: 9, 47; 01: 17, 47, 44, 89, 384 (one of 96 four times), 98; 03: 9, 74, 47, 82, 6; 04: 47, 133, 57, 27; 05: 86, 34, 47, 98; 06: 97, 47, 52, 43;
  07: 47, 57; 08: 93, 55, 17, 47, 27, 80, 27, 139; FEMusic: 631 (the menu's rumble), 185, 134. The 47 is the same in every level.
- **Music volume**: [0x2D45F0]+0x20160, 0 to 1 (SetMusicValue 0x119FE0: the value x 0.01; +0x2015C the sounds'). Ours follows it, 0 is off.
- ons_music.inc ScoreTick: 15 tracks, three louder ones for every fifth wave (kScores: what they open with skipped, evened by their measured loudness); in 3 s after
  the wave's sound, 0.15 + 0.6 x heat (the director's stress, counted here for this player) + 0.25 x the part of it dead: gain 0.25 to 1 of 0.62, a low pass from about 1.3 kHz
  to open. Out in the director's rests, between waves, at the end and paused; another one after a lull. sound/music.cpp keeps it packed (at most 3.4 MB), undone as it
  plays. Measured: about -26 dB in a quiet part against -11 to -15 for gunfire. dev_ons_nomusic. Checked by the logs and levels alone, not by ear.
- Undo: .claude/revert/2026-12-31-before-stumble-music (and delete src/sound/music.cpp, src/game/ons_music.inc).

## 2026-12-31: onslaught: snipers and rocketeers up high, Naszran Town's sniper sound, who's under the ground
- Why they never fired: City Street, two of each: made 91 to 115 m off with no way to a view, and being "far" kinds never moved; 30 s, no shot.
- **Nests** (ons_nests.inc): 12 looks a tick till 3 are known, then 4, at most 8 (one a tick after 5000 for nothing, till the player is 5 m on): a line down
  (0x1DAFF0) 20 to 65 m from a player from 5 to 34 m over them; 2.6 m up or more; on toward the player by 0.9 m steps over the same ground to where head and
  eyes see each other both ways; 0.4 m to stand on each side; a floor to a body too (0x1ADE70 down; a ledge that had none killed one the next frame; one that
  dies within 2.5 s of being put there: that place left out). Then back up to 9 m, seven ways, to where no player sees: made there, out of sight, it
  walks out by itself (the mover straight, 0x18D4B0's flag 1: no walking graph up there). Without one: only made with every player looking elsewhere.
- St::Nest (ons_ai.cpp OnNest): out, two shots (a rocket: one) or a hit or 12 s, back, down 1.4-2.8 s (rocket 4-6.5) and loaded, out again. Nobody in sight
  twice: "dry": put unseen at another nest, after 15 s (a wave's last two: 6) on the ground. On the ground and seeing nobody for 7 s: up to a nest.
  Its error 0.45 -> 0.3 of the skill's. Measured on normal, the player still, 40 m: 5 of 6 hit. dev_ons_nonests; "onslaught nests", "spots", "under", "column x,y,z".
- **The world's faces stop a line from the front alone**: one under a road saw and fired up through it. Sense now looks both ways where one is 1.5 m over the other.
- **Under the ground** (River Road, their run of 00:01: three made at -434.8 4.9 86.0, 5 m under the street, the last one 73 s in a fight 7 m from the player): the graph has
  points in the river's ditch and the culvert. Pit: a point with 60% of the graph within 18 m 2.8 m or more over it; BuriedAt: clear up 30 m, yet ground met first
  from up there. None made at either; one that stays buried and unseen 4 s, falls with no floor, or is unseen in a pit 10 s goes elsewhere, the same one, as hurt.
- SpotOnGraph starts from the graph's main part (the nearest point was joined to nothing at City Street's start: never a place found), and gives up on a side after 25.
- **TRY AGAIN came up in another section** with no enemies (River Road played again: unit 4): a level loaded again starts from unit 2 and it counted on from there. The
  section is the unit: straight to it.
- **Sounds**: a sniper's shot by an AI is "Snpr0" (24 kHz, 1.63 s) in Stg_0001\AIWpns.awd of levels 5 to 8 alone; the others had none. Played from level_05's through PlayHost
  (0x1DB860's override; full to 30 m), its round by the head "SnprIn0-2" of level_05\Level.awd (the game's own "Sniper In").
- By kind: one rifleman in three stays 9 m further off and trades fire from cover; the machine gunner sets up at 27 m and never pushes; shotgunners lie in wait more; commandos go round
  more, elites push more. The last two of a wave come all the same.
- Tried on the PC, a sniper and a rocketeer in nine arenas (0/1 City Street, 1/3 River Road, 3/1, 4/1, 4/3, 5/1, 5/5, 6/1, 7/1): high places in 0/1, 1/3, 4/3, 5/1 (10 m over the street), 6/1, 7/1; none
  in the few seconds looked at 4/1 and 5/5 (indoor, narrow): on the ground there; 3/1's run broke off. One shot off its nest by the player's M16. The mission started again: unit 3, 33 spawners.
- The search's cost: 0.05 to 0.3 ms a tick on a PC, now stopped at 0.15 between looks and one way back a frame (it was up to 3 ms in one; worst since 0.7 to 1.1). Not measured on a Quest.
- **An agent's play on the headset** (Quarry, Prison Yard; q1231play): 72 fps, no stumbling over the frame rate. Found: the wave music went out in the director's rests with the heat at 100: now a rest
  counts only under 35, 10 s of music at least. A drawn gun's first frame had the bones of the one before it, its mesh stretched over them, 18 cm off (M16, 4 of 4): FirstPose (vr_gun.cpp): its own pose, kept from
  the last time it was out (a second before at least), for 9 ms. dev_no_firstpose. Not seen in a headset yet; the first time a gun's out there's none to use.
  Left open: two-handed aim has no limit on the angle between the hands; a riot shield in the Quarry stuck 5 times 47 to 57 m off; a held card stays on the gun as it's drawn; a gun's way back
  from a wall up to 10 cm in a frame.
- Undo: .claude/revert/2026-12-31-before-sniper-nests (and delete src/game/ons_nests.inc).

## 2026-12-31: onslaught: the DUAL WIELD card, an smg in each hand
- cDual (one wave, rank 8). vr_dual.cpp: the left gun's trigger, clip, shots. ons_cards.inc DualTick: an smg in hand is doubled; one in the other slot is brought up; else a silenced one of this
  level's (SMG SM3 MP1 P90) in the other slot's place, that gun given again after the wave (default rounds). The left is there while an smg's held, no grenade, not stowed, the flap down.
- **Its shot is the game's**: 0x1DBD50 (stdcall: the gun, weapon +0xF4) called once more from the held weapon's tick (0x1EEFD0), which is what takes the round. Read
  in the recompiled code: with [[0x2D19B8]+4] not 0 it leaves out 0x1DBE37..0x1DBF4F, the first person's flash at the right gun. VrAimLeft sends VrGunMap/VrGunAim/VrAimShot by the left hand.
  Time between shots: [weapon +0xEC] +0x20. The player's recoil kick (+0x4C4) put back after it. The flash: 0x169960 at the left muzzle, as a partner's (coop_shots.cpp); none silenced, as the right's.
- Its sound: one shot's share of the fire loop off the disc, in turn: bg1_smgLF, sm3LF, mp1LF, p90LF, with "sLF" for the silencer (found by listing the guns' sound files' names); sound::CueShot.
- Drawn: vulkan.cpp Draw sends the gun (and our stock) again with EyeMatrix's arm 2 (VrDualPose: the grip's place mirrored in the gun's middle) and VrPoseDual's bones (its own bolt).
  The left hand: the right one's bones mirrored (MirrorHand; the arms' mesh is its own mirror in x). A second dot: ret2 in the overlay's constants.
- Silver and endless, both (the user: "no reload confusion"): KeepAmmo and OnslaughtSilver while VrDualOn; DualLoaded (vr_reload.cpp) shuts and fills a gun caught mid-reload; A and X do nothing. (First made with a reload, A / X and the chest: a copy in the undo folder, vr_dual_reload.)
- The MP5s' stocks go in (VrShortStock): MP1's bone 87 is the whole stock, found in a dev_dumpgun of its mesh (pad -0.326..-0.281, rods to -0.113; the receiver's back -0.137): 0.143 on along z.
- Not done: partners see one gun (they get both guns' shots); no spent cases from the left. Protocol 26 (a card more in the deck's numbers).
- Dev: "onslaught dual [bits]" (1 left trigger). Checked on the PC in the simulator: SMG, SM3, MP1, P90 seen; the gun back.

## 2026-12-31 (late): the elbows after a restart, GHOST, silver, the music (built; uncommitted; undo: .claude/revert/2026-12-31-elbows-ghost)
- Elbows: the user's run started 3 min after the headset booted: xrLocateBodyJointsFB and the height both XR_ERROR_RUNTIME_FAILURE
  (calibration 3 = invalid) for 447 s, 6 trackers, each made 14 ms after the last went; live as the Meta menu closed. Every earlier
  log on a headset long awake: live within 24 ms. Why it's stuck isn't known. Now: made 1.5 s after focus, a 4 s rest before each
  next one, every other try without high fidelity, every third with xrResetBodyTrackingCalibrationMETA, no end to tries; lost for 8 s
  in play: begun again. The log says which try did it ("xr: body live ... try N, high, reset"). Sure cure meanwhile: Meta menu open, shut.
- GHOST (ons_ai.cpp Known, OnHunt, OnNest, OnWait, Sense): only sight and hearing were cut; those who saw none still walked to the
  nearest player's true place and one's sight was told to all. Now none of that for a body with GHOST: they go round places they can reach, 9-35 m
  from it, 16 s each; a shot heard to 4 m x HearScale (was 9), its place and a hit's 9 m off; a perch guesses within 14 m every 5 s.
- Silver: the pouch, drops and chest magazines drawn inside the gun's draw took its constants: theirs are `dcp` now.
- Music: kScoreMost 0.46 (was 0.62).
  Checked on the PC (Loading Bay's start, 6 enemies, standing still): without it they close to 15-20 m and hit from about 25 s on;
  with it none hit in 40 s, 13-50 m off. The elbows can't be checked on the PC: a restarted headset only.
- The user's run after a restart (2026-12-31 23:48, a minute after boot): the elbows live at once, try 1, so the first tracker 1.5 s after
  focus was enough; the retries weren't needed.
- One-wave cards (Brief(): GHOST, SILVER, ONE SHOT, GOD MODE, DUAL WIELD, JOINT ACCOUNT) go to the flap as the lasting ones do (g_brief, shown
  in the first free place, over the last two with none free) and the pouch shuts 1.5 s later; they take none of the three places and make no
  hands. Music: kScoreMost 0.33. Undo: .claude/revert/2027-01-01-brief-cards.

## 2027-01-01: cards for 1 to 4 waves, our M67s in the grenade crate (built; uncommitted; undo: .claude/revert/2027-01-01-card-waves-grenades)
- Cards: kDeck's waves kAny (every one that had the default 4, and VEST, QUICK HANDS, HARD KNUCKLES, PICKPOCKET, which were for good) is drawn by
  WavesOf as it's dealt: 40/30/20/10% for 1 to 4 (4000 deals: 40/31/19/9). Set ones as they were: GHOST, SILVER, ONE SHOT, GOD MODE, DUAL WIELD,
  JOINT ACCOUNT and the bad ones 1, SILVER STORM 6, BODY ARMOR till spent, SECOND LIFE and COPYCAT at once. Deal::waves holds it; the drawback lasts as long.
  A random one for 1 wave still takes one of the three places and counts for hands (Keeps() goes by the card, not the number).
  Shown by a stamp in the card's corner (cards.png 760,1574, 80 x 80 each), on the flap what's left (WavesLeft). Dev: "onslaught eat <card>,<drawback>,<waves>".
- The silvery grenades weren't the SILVER card's: the game's pickup 4BP1_HGR_AMO is a FRAG crate with three plain grey grenades. Its mesh (dev_dumpworld beside
  the weapon box): stride 24, 418 vertices (10032 bytes), 652 strip indices; the grenades are the vertices from 224 on. vulkan.cpp draws it without them and
  VrM67Crate's four M67s (two in it, two on its lid) with their own texture. Dev: "onslaught box nades" stands the player at it.

## 2027-01-02: spent cards woken by a match (built; uncommitted; undo: .claude/revert/2027-01-02-card-wake)
- Why: cards are dealt after every even wave, so those of 1 and 2 waves were gone before the next deal and the three-card hands hardly ever came.
- ons_cards.inc: Kept::spent, a card run out (CardsWave), does nothing, kept till the next deal's pick. Links(): only those with random waves and a suit
  (not GHOST, SILVER, SILVER STORM, ONE SHOT, GOD MODE, DUAL WIELD, BODY ARMOR, SECOND LIFE, DEAD MAN'S HAND...). Match(): the same suit or rank. Eat() drops the
  spent that don't match, wakes those that do for the new one's waves, adds them to one still on (kWavesMost 8); drawbacks go along. Lost life: all gone.
- The draw: when neither would match by luck, the second card looks for one that does, half the time, its rarity as drawn. By luck alone about a third of
  deals had a match (simulated). "onslaught deals <n>" says how many have one with the flap as it is.
- Look: dark slats and SPENT, rank, suit and drawback left clear; a gold edge round matching ones (CardsLook::gold), stamps 5 to 8: cards.png is 1120 x 4312 now.

## 2027-01-01: the elbow lifted by the hand's turn, without body tracking (built; uncommitted; undo: .claude/revert/2027-01-01-elbow-lift)
- SteamVR/OpenXR 2.19.7 offers no XR_FB_body_tracking (the user's log): on PCVR VrPoseArms always guesses the elbow, and the guess only went down, out or in.
- vr_gun.cpp ElbowLift(): the thumb's turn round the hand's own line from thumb up (local space), 50 to 130 degrees inward, 25 to 90 with the forearm across
  the chest; the pole then blends to out and up. Nothing kept between frames. A tracked elbow still takes the arm over, so the Quest has it only till tracking starts.
- Seen on the PC (dev_elbowlog, which now gives the lift and the elbow's place): looking at the pouch, the elbow 10 cm out and 6 above the shoulder; thumb up, as before.

## 2027-01-01: onslaught: DUAL WIELD's left gun made the game's own (undo: .claude/revert/2027-01-01-dual-fix)
- The [[0x2D19B8]+4] flag set round the left's shot skipped 0x1DBE37..0x1DBF4F of 0x1DBD50, which is the shot's SOUND too (0x1DBE46 -> 0x1502A0 -> 0x14CC10 and 0x14C9E0, two voices a shot,
  seen with a probe on 0xBC860 and dev_dumpsound), not only the flash. The flag's no longer set: the left's sound is the game's, shot by shot. CueShot and the chopped bg1_ loops are gone.
- The flash: a sprite object at [0x2D1990]+0x4E1F0 (0xD0 bytes: 6 corners of 0x20, +0xC0 its roll, +0xC4 the gun's entry, +0xC8 which picture, +0xC9 frames since the shot, 3 over). Started by 0x159CD0
  (esi it, edi the entry), a frame on by 0x15E6C0 (ecx), drawn by 0x16B1E0 (esi; its one caller 0x178CE6). vr_dual.cpp keeps a second one and runs all three for it, drawn with VrAimLeft on.
- The shot's effect (0x169960 from 0x1DBE8E / 0x1DBF4A, locator 5) is left out for the left: on the right it isn't seen in the headset, at the left muzzle it was a glow 10 cm ahead.
- Its pace: the uzi's wait is 0.04 s but the right really fires every 0.068 (31 shots in 2.1 s; the left did 51). The left takes the right's measured pace (VrDualRightShot), 0.068 s at least till then.
- Its way: each barrel is 0.00 degrees off its own controller. (A turn of the left onto the right's way, up to 30 degrees apart, own by 60, was tried the same day and taken out: user: "the left SMG didn't track the controller anymore and when it fired, it went wild".)
- Its little finger (user: "the pinky was messed up", a long spike with the gun turned over): the SMG rig's left little finger is bones 48 and 51 that share no skin (51: 59 vertices), so FindFingers' chain stops at 48 and
  MirrorHand left 51 where the game had it. MirrorHand now lays every bone up to the third of each finger, those past the chain by the right's mirrored, moved on as far as the one before (undo: .claude/revert/2027-01-01-dual-track).
- Measured firing ("onslaught dual" now has the kick in it): the right climbs 2.3..6.6 degrees, the left 1.2..3.4, neither moves the other; shots off the drawn barrel 3.2 degrees on average right, 2.0 left (uzi).

## 2027-01-01: steady guns (undo: .claude/revert/2027-01-01-steady)
- native/xr.cpp SteadyHands, once a frame in ReadControls: each hand's pose follows the controller's, cutoff = (rest Hz + growth x error squared), error in degrees (4 mm of place = 1). LOW 1.6 + 45 e2, HIGH 0.7 + 18 e2,
  x 0.55 with both hands on the gun. Going by the error, not the speed, it lets a quick move through at once (blackVR's AIM SMOOTHING is a One Euro filter by speed; only the idea is theirs).
- xr::Hands gives the steadied pose, so the drawn gun, its dot, its shots and the reload's reaches all agree. vr_gun.cpp sets the level each game frame: 0 with the gun away, the off hand only on the gun or with its own (DUAL WIELD).
- Measured (console: steady <level> <tremble degrees>; 0.4 deg, 1.25 Hz and 8.3 Hz): 5.9 deg/s in, LOW 2.1, HIGH 1.5, both hands 0.9; never more than 0.33 deg behind, in sweeps of 20 and 100 deg/s too.
- Option vr_steady (0, 1, 2; 2 at first), VR SETTINGS, COMFORT, STEADY GUNS.

### Bodies that vanished into walls (2027-01-02; user: "I shoot at an enemy and he disappears")
- ragdoll.cpp. An enemy shot with its back right against a wall sank into it: the sweeps look only at a trunk quicker than 1.2 m/s and parts quicker than 1.8 m/s sideways, and it leaned in
  slower. In the user's recording it was gone in one frame, its hands last, and back 0.5 s later, on the very frame of the log's "thrown into a wall, held off it".
- FindWalls: at the death, 8 rays (0.75 m, pelvis height) from the character's own middle; up to 3 walls kept. Walls: one of them met again a frame, the trunk kept its thickness in front
  of each (kWallWide 0.6 m along it), what it was over at the death let out in 0.15 s; one limb a frame looked at from the pelvis, none left behind a wall higher than it.
- Not the cause, looked at: the corpse's own place moves up to 0.3 m a frame by the game's death animation (0x1F08D0, 0x1DFD90), but the draw (0x1C6150, matrix char+0x70) had the
  same place the bones were written for, every frame.
- dev_ragdoll_wall: one enemy killed, its body set up against the walls round it again and again, each setup without and with the walls held, whole deaths in a tick; sums every 50 pairs.
- Paired runs in the simulator, each setup without and with Walls: arena 0, 100 deaths (two limbs a frame then): gone 988 frames of 15014 -> 8 of 15861; arena 3, 50 deaths (the final code):
  414 of 7599 -> 9 of 7453, in the wall at most 0.75 -> 0.10 m deep. Each arena gave one suitable wall; arena 6 none. Not timed on the Quest.

### Arenas missing from the arena select after a round (2027-01-02, user)
- None left the list (kArenas is fixed): the stick's left and right were dead in every title menu after an Onslaught round, so only up and down worked, each mission's first arena: 8 of 23.
- VrPad (vr_body.cpp) keeps play's buttons and the stick's sides from the end page while onslaught::Finishing() and the world stand; both stay true in the front end, and any page's name renewed
  its 3 s, so it held till the next level or a restart. The user's log: "onslaught's end page up" at 792 s, never "away". Now not in the front end (layout::InFrontEnd, moved from exit_menu.cpp).
- How: the pad's own state after the game's read ([0x2D45E8]+0x518 a pad, 0x16C each; the left stick's x at +0x138/+0x13C, y at +0x144/+0x148; menus read it in 0x1F5030, from 0x118A80).
- The d-pad's sides passed all along ("pad right" in the tests), a stick's did not: menu tests use `stick`. A log line for each step of the arena select stays.
