# Black XR

*Formerly BlackQuest.*

<a href="https://discord.gg/flat2vr"><img src=".github/discord.png" alt="Join the Discord" height="48"></a>

**Black XR has its own channel in the Flat2VR Modding Discord.** For feature requests, issues, praise, criticism, or just
to show off your gameplay!

1. Join the server with the button above.
2. Then go straight to the [Black XR channel](https://discord.com/channels/747967102895390741/1583515858662068396)
   (this link only works once you've joined).

A PCVR, Steam Frame and standalone Meta Quest 3 VR port of *Black* (Criterion, 2006), the original Xbox version. It is
built on [black-android](https://github.com/ranggacasper/black-android): the game's x86 code is statically recompiled to
C++ with [XboxXBE-Recomp](https://github.com/TGP482/XboxXBE-Recomp) and built for arm64 (Quest, Steam Frame) or Windows
(PCVR), with OpenXR for the headset and Vulkan for drawing.

> [!IMPORTANT]
> This repository contains **no game data and no game code**. The game is always built from your own disc of
> *Black* for the original Xbox: on the headset by the published on-headset APK (it holds only the build tools and
> Black XR's own code, checked for game files before each release), or on your PC by the Builder. An APK built on
> your PC contains code recompiled from your disc: keep it to yourself.

Black XR is in development. *Black* is a trademark of its respective owners; this project is not affiliated with
or endorsed by them.

## Features

- **Full stereo VR** at the headset's refresh rate, the view following your head, with the game's own HUD
  kept readable in front of you.
- **The gun in your hand**, held and aimed with the controller; your own hands with fingers that follow the
  controllers' touch sensors; the off hand grips the fore-end for two-handed aim; the gun pulls back instead of
  going through walls.
- **Manual reloads for every gun**: drop the magazine, take a fresh one from your chest, seat it, rack the slide or
  handle. Guns lock open on the last round where the real gun does. Shotguns load a shell at a time and pump,
  the revolver swings out its cylinder for a speed loader, the launchers take a grenade from the waist or a rocket
  from over the left shoulder, the M16's M203 opens and loads by hand.
- **Throw grenades** with your arm, **melee** with a swing (it breaks things too), switch weapons by reaching behind your
  right shoulder, crouch with the right stick, and pick guns up off the ground by hand. Your spare magazines sit on your
  chest.
- **The silencer** goes on and off by hand: hold grip on the very end of the barrel.
- **Ragdoll deaths**: enemies go limp and fall where the shot puts them instead of playing a canned animation. A
  head shot snaps the head back, a shoulder hit turns them that way, a leg shot sweeps the leg out and they pitch
  forward, a shotgun throws them back and a grenade throws them hard. Bodies fall from ledges and over railings,
  stop against walls and lie where they land. Our own lightweight physics, on in VR settings > Enemies.
- **Haptics** tuned per weapon (heavier guns kick harder), light touches as your hands find the magazine, the slide
  and pickups.
- **The game's reticle dot** where the barrel points, in its usual colours (red for enemies, green for friends), in three
  sizes or off. **Health and ammo** on the HUD, or worn on your wrist and gun.
- **Onslaught**: a survival mode with its own place on the title menu, alone or in co-op. Pick one of 23 arenas on the
  satellite map, the difficulty, and 5 to 25 waves (BLACK OPS has no end):
  - enemies that take cover, work as a squad and learn how you play, with snipers and rocketeers up on roofs and ledges;
  - a **card pouch** on your left forearm: every other wave you're dealt two cards, and you eat the one you want. They
    last a few waves, many carry a drawback, sets of them pay off, a matching card wakes a spent one, and a few are bad
    news. DUAL WIELD puts a silver SMG in each hand; some cards only come up with a partner;
  - a **weapon box** to buy a random gun, a medkit or grenades from;
  - the game's own music, building with the fight, and your best wave and score kept for each arena.
- **Checkpoints kept on disk**: CONTINUE MISSION goes on from your last one, and the pause menu has LOAD CHECKPOINT.
- **Steady guns**: the small tremble of a still hand is kept out of the gun, without slowing your aim (off, low or high).
- **The shooting range** on the title menu: every gun on a wall to take by hand, steel targets out to 50 m, bottles, paint
  tins and glass to break, and fuel drums, cars and ammo crates to blow up.
- **Crossplay co-op** between Quest, PCVR and Steam Frame, from black-seamless-coop, with voice chat. See
  [Co-op](#co-op).
- **Comfort**: standing or seated play, smooth or snap turning, a vignette while moving, no screen shake unless you turn
  it on, recoil you can turn off, a first launch setup for stance, height and turning.
- **Graphics options**: MSAA, sharpening (Quest), and on PCVR and Steam Frame lighting with shadows from each level's own
  sun or moon.
- **HD textures**: the *BLACK HD Reimagined* texture pack, if you have it, converted by the Builder or on the headset
  (optional, not included).

## Controls (Touch controllers)

| Action | Control |
| --- | --- |
| Move | Left stick |
| Turn | Right stick left / right (smooth or snap, in the settings) |
| Fire | Right trigger |
| Two-handed aim | Left grip on the gun's fore-end (the Uzi and the pistols too) |
| Fire mode | Right stick up |
| Medpack | Right stick down |
| Pick up a weapon | Reach to it and grip, either hand |
| Use | Right grip |
| Switch weapon | Reach behind your right shoulder and grip |
| Stow your gun (Onslaught) | Hold grip over your shoulder; press it there again to have it back |
| Cards (Onslaught) | Stow your gun, lift the flap on your left forearm, grip a card and bring it to your mouth |
| Throw a grenade | Throw with your arm |
| Melee | Swing a controller |
| Crouch | Click the right stick |
| Drop the magazine | A |
| Take a magazine, shell or round | Left grip at your chest (shells: left trigger; grenades at your waist, rockets over your left shoulder) |
| Rack the slide or handle | Left grip on it, pull back, let go |
| M16's M203 | Left trigger |
| Silencer on / off | Hold left grip on the very end of the barrel |
| Menus | Point with the right controller (a laser), right trigger selects; or the left stick and A |
| Pause / back (Quest) | Menu button: tap to pause, hold for back |
| Pause (PCVR, Steam Frame) | Click both sticks together (SteamVR keeps the menu button for its dashboard; held a second in co-op it's "get me out of here") |
| Recentre | Hold the Meta button |

The settings panel, with the VR settings and cheats, opens beside the game's own menus.

## Co-op

Open **CO-OP** on the title menu, and pick how to connect in its top row, **CONNECTION**:

- **ROOM CODE**: the host presses HOST and gets a code to send; the others type or paste it. No addresses, no router
  setup. It needs a release build (the on-device APK, or the Builder from the release zip); a plain git clone doesn't
  have it.
- **DIRECT IP**: the others type the host's address. On the same Wi-Fi that's all. Over the internet it uses the host's
  public IP, and the host must forward UDP port 45410 (the default; another works too) to the device they host from.
  Only play with those you trust!

Every player needs the same version of Black XR, built from the same game disc (the same region and revision `.iso`):
copies built from different discs refuse each other. Voice chat starts by itself; mute your mic or any player beside the
names on the CO-OP page.

## Building and installing

You need your *Black* disc dumped to an `.iso` (USA or Europe release; region patched dumps are fine;
an XISO or a full disc dump both work, and a dump named `.xiso` only needs renaming to
`.iso`). For the Quest, put the headset in
[developer mode](https://developers.meta.com/horizon/documentation/native/android/mobile-device-setup/). The Builder needs a
Windows PC with about 15 GB free.

| To play on | Use |
| --- | --- |
| Quest, no PC build | [The on-device APK](#quest-on-the-headset-alone) |
| Quest, built on your PC | [Black XR Builder](#quest-with-black-xr-builder) |
| PCVR or Steam Frame | [Black XR Builder](#pcvr-windows-and-steam-frame-linux-arm64) |

### Quest: on the headset alone

No PC build needed: the headset recompiles and compiles the game from your disc itself, at the first launch.

1. Copy your disc image to the headset as `/storage/emulated/0/Black/Black.iso` (the `Black` folder at the top of its
   storage; a `default.xbe` there works too). USA or Europe release. Or keep it in any other folder and pick it with
   **Choose the disc** on the build screen.
2. Install the on-device APK (`BlackXR-<version>-Quest.apk`) and start **Black XR** from the Library's
   **Unknown Sources**.
3. Allow **file access** when asked (the build screen's **File access** button opens the setting).
4. Wait: the build starts by itself and takes about 3 to 5 minutes. The game starts when it's done. You can take
   the headset off meanwhile; the build keeps going. After an update of the APK it builds again the same way.

**HD textures** (optional, and they can be added any time later): copy the *BLACK HD Reimagined* pack's folder
(the one with `SLUS-21376` in it) into `/storage/emulated/0/Black`, or pick it in any other folder, or as its `.zip`, with
**Choose the HD pack**. Open Black XR, tap anywhere on the build screen during its countdown to stay there, and tap
**Convert HD textures** (a minute or so; ticked, *Also convert the HD textures* does it with the first build). Then turn
them on in the game's VR graphics settings: **TEXTURES**, **HD PACK**.

The log of each build and conversion is in `Android/data/com.slimybirch.blackquest/files/logs`. How it works and
how the APK is made: [ondevice/README.md](ondevice/README.md). The Builder below is the other way, building on
your PC.

### Quest: with Black XR Builder

1. Download `BlackXR-<version>.zip` from [Releases](https://github.com/Slimybirch/BlackXR/releases) and unzip
   it to a short path such as `C:\BlackXR`. It holds this source, `BlackQuestBuilder.exe` and the recompiler
   prebuilt in `tools\bin`, so **no Visual Studio is needed**.
2. Start `BlackQuestBuilder.exe`. Pick your disc image (it is also advisable to rename the iso for a PC build as well) and your
   Quest (plugged in by USB with USB debugging allowed, or over Wi-Fi by its address), and the HD texture pack if you have it.
3. Press **BUILD & INSTALL**. It downloads what is missing into a tools folder (Java, the Android SDK, Python, git),
   asking first; builds the game from your disc; installs it; and copies the disc to the headset. The first build
   takes about 10 minutes, later ones are quick.
4. On the headset, start **Black XR** from the Library's **Unknown Sources**.

Your APK is signed with your PC's own Android key (`%USERPROFILE%\.android\debug.keystore`): later builds from the
same PC install over it and keep your settings and saves. A build from another PC must be uninstalled first.

### PCVR (Windows) and Steam Frame (Linux ARM64)

Get the Builder as above. Its **BUILD FOR** list has three targets: **Quest APK (installed on the headset)**, **PCVR
(Windows): BlackXR.exe in dist\pcvr** and **Steam Frame standalone (Linux ARM64): dist\steamframe**. Pick one, choose
your disc image and press the build button. For the desktop targets the Builder asks first, then downloads what is
missing into `Tools\` (or the tools folder you chose), checking each download's hash:

- CMake, Ninja and LLVM (clang, lld);
- PCVR: the OpenXR loader, the Vulkan headers, and, if Visual Studio's C++ tools aren't installed, **llvm-mingw**
  for Windows' C and C++ libraries;
- Steam Frame: the Steam Runtime 4 arm64 sysroot (about 740 MB).

| Target | Output | Run it |
| --- | --- | --- |
| PCVR | `dist\pcvr\BlackXR.exe` with `SDL3.dll` and the C++ runtime DLLs (the OpenXR loader is linked in). Your disc is copied to `%APPDATA%\slimybirch\blackxr\` (settings, saves and `textures_hd` live there too). | Start your OpenXR runtime (such as SteamVR), then run `BlackXR.exe`. |
| Steam Frame | `dist\steamframe\` with `BlackXR`, `BlackXR.sh`, `libSDL3.so*`, `libopenxr_loader.so.1` and your `.iso`. | Copy the folder to the Steam Frame and run `BlackXR.sh` (add it to Steam as a non-Steam game). |

Requirements: Windows 10 1803 or newer, .NET Framework 4.8, your own legal *Black* Xbox `.iso`, and for PCVR an
active OpenXR runtime. `dist\` holds code recompiled from your disc: keep it to yourself.

### Updating

The game checks for a new release when it starts, and says so in the headset. Your settings and saves are kept.

- **Quest, on-device APK**: install the new `BlackXR-<version>-Quest.apk` over the old one and start Black XR; it builds
  the game again.
- **PCVR**: choose **UPDATE NOW** on the main menu: it rebuilds and restarts by itself (the Builder must have built once on
  that PC).
- **Any of them, from the PC**: start `BlackQuestBuilder.exe`. It checks too, shows what's new and offers **UPDATE &
  INSTALL**, which downloads the release over your folder and rebuilds: a few minutes, or longer when the game itself must
  be recompiled. For the Steam Frame, copy the whole new `dist\steamframe` folder over.

A git clone updates with `git pull`.

### By hand

1. Clone this repository and put your disc image in its root folder (or in `assets\` or `iso\`, or set
   `BLACK_ISO` to its path). Git ignores it; never commit it.
2. Tools: Android SDK Platform 34, NDK `28.2.13676358` and CMake `3.31.6`; JDK 17; Python 3; git. To build the
   recompiler yourself, Visual Studio 2022 or 2026 (Build Tools are enough) with the C++ workload, plus Clang 20
   or newer with Visual Studio 2026; or put the release zip's `tools\bin` in place and skip it. A `toolchain\`
   folder in the repository (`toolchain\jdk17`, `toolchain\android-sdk`, `toolchain\llvm`) is used first.
3. Run `build.bat`. It extracts `default.xbe`, builds (or takes) the recompiler, recompiles the game into
   `generated\` and builds `app\build\outputs\apk\release\app-release.apk`.
4. **Europe discs** are turned into the USA one at runtime by black-android's `europe.patch`. It is made from the
   game's bytes, so it is not in this repository: the build fetches it from black-android at a pinned commit and
   checks its SHA-256. Without it the APK accepts only the USA disc.
5. Install and copy the disc:
   ```
   adb install -r app\build\outputs\apk\release\app-release.apk
   adb shell appops set com.slimybirch.blackquest MANAGE_EXTERNAL_STORAGE allow
   adb shell mkdir -p /sdcard/Black
   adb push Black.iso /sdcard/Black/Black.iso
   ```

Settings, saves and logs are in `Android/data/com.slimybirch.blackquest/files` on the headset. The game looks for
the disc there (in `assets`) and in `/storage/emulated/0/Black`.

To build the Builder: `dotnet build builder -c Release`. To pack a release zip: `python -I tools/package.py`.

## Credits

- [black-android](https://github.com/ranggacasper/black-android) by Rangga Casper (MIT): the Android port this is
  built on.
- [XboxXBE-Recomp](https://github.com/TGP482/XboxXBE-Recomp) by TGP482 (MIT): the static recompiler and the
  portable runtime (Xbox kernel, XDK libraries and Direct3D 8), which used [xemu](https://github.com/xemu-project/xemu)
  and [Cxbx-Reloaded](https://github.com/Cxbx-Reloaded/Cxbx-Reloaded) as references.
- [black-xberecomp](https://github.com/TGP482/black-xberecomp) by TGP482 (MIT): the checkpoints kept on disk and LOAD
  CHECKPOINT (`src/game/checkpoints.cpp`, `src/game/load_checkpoint.cpp`, its licence in `src/game/CHECKPOINTS_LICENSE`).
- [black-seamless-coop](https://github.com/MuriloDagustin/black-seamless-coop) by Murilo D'agustin (MIT): the co-op
  (`src/game/coop*`, its licence in `src/game/COOP_LICENSE`).
- Epic Online Services: the room codes.
- [black-pc](https://github.com/Spark198rus/black-pc): its reverse-engineering notes (facts and addresses only,
  no code).
- [SDL](https://github.com/libsdl-org/SDL), [glslang](https://github.com/KhronosGroup/glslang),
  [toml++](https://github.com/marzer/tomlplusplus), [Dear ImGui](https://github.com/ocornut/imgui),
  [Zydis](https://github.com/zyantific/zydis) and the [OpenXR](https://www.khronos.org/openxr/) loader.
- [bagasromadon](https://github.com/bagasromadon): the touch controls' button skin from black-android.
- [Black-2006-Recomp](https://github.com/portingpete/Black-2006-Recomp) by portingpete (MIT): its list of which
  *BLACK HD Reimagined* file replaces which Xbox texture (`tools/hd_map_portingpete.map`, its licence in
  `tools/hd_map_portingpete.LICENSE`), about twice the textures of ours, and the way its key is computed.
- *BLACK HD Reimagined* by HD REIMAGINED: the texture pack (not included).
- [Black-VR](https://github.com/Bassquake/Black-VR) by Bassquake (MIT): the dynamic
  resolution's ideas, its step-up ceiling.
- [blackVR](https://github.com/dpusceddu/blackVR) by dpusceddu (MIT): the AK-47 drawn mirrored (its handle on the right),
  the silencer appearing in the hand, the rack owed after an empty reload, and the arms (the elbow's way, the gun
  arm's bend, body-tracked elbows), the fingers closing on what the hand holds, the two-handed pistol grasps, the pistol slide and M16 T-handle rack grasps, the SPAS-12's folding stock, the Uzi's second hand, steadying the gun in the hand, choosing the disc with
  the headset's file picker, the health and ammunition worn on the wrist and gun, the reticle's colour from the barrel, no hints that stop the game,
  how MSAA is fitted to the game's targets, and both eyes drawn in one pass.

## Licence

MIT, see [LICENSE](LICENSE). The licences of the projects above apply to their parts.
