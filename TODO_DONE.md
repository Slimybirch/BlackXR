# TODO: done

The old TODO.md of 2026-12-28, word for word under its old headings, less what is still open. Unticked items that turned
out done or dropped have a line of evidence under them. Items still open are at the end as they were written, with their
number in TODO.md of that day.

## To test by hand
- The user's hand checks live in TOTEST.md (also shown in the headset, one at a time: VR SETTINGS > TEST CHECKLIST).
- [x] the in-game checklist (vr_totest.cpp) installed and in use

## Phase 0
- [x] install the Android toolchain (SDK 34, NDK 28.2.13676358, CMake 3.31.6, JDK 17) → `toolchain/`
- [x] baseline build with `build.bat`, install on the Quest 3 — runs flat (NOTES, "Baseline on the Quest 3")
- [x] baseline play: "played really well, no framerate drops" (user, 3 min session)
- [x] package rename to `com.slimybirch.blackquest` + app name
- [x] UpdateChecker → `Slimybirch/BlackQuest` releases, message says to update through the launcher
- [x] europe.patch out of the repo, fetched at build time
- [x] first commit 9a79952 (2026-11-19)

## Phase 1
- [x] first headset run of the OpenXR build: session, screen, colours, Touch mapping (user: all good)
- [x] exit: events read while paused, session destroyed on quit (checked with Home on the headset)
- [x] commit (user go 2026-11-19)
- [x] Android dialogs (storage, update): before VR shown as a 2D window, the update notice on the panel (Phase 7)

## Later
- [x] touch overlay hidden under XR; the title says PRESS A (Phase 7)
- [x] (2026-11-25) xbe check: normalise the dump tool's region/media cert patch before hashing (game_files.cpp, Builder)
- [x] the fire ray (0x1DB7B0, Phase 4) and the grenade spawn (FUN_001DD000, Phase 6)
- [x] (2026-11-27, built, not run) `EnsureBackend`: tries the renderer's start again for 10 s, then quits with the reason logged

## Phase 2 (design in NOTES, "Phase 2 (true stereo): design"; double replay chosen by the user)
- [x] projection layer + per-eye swapchains (1680x1760), views a frame ahead
- [x] per-eye target sets, each batch replayed for the right eye before it's marked done (deferred while nobody waits)
- [x] per-eye VS matrix `VP·P_eye·V_eye·P_game⁻¹·VP⁻¹` in the VS epilogue, draw-list draws only (`d3d::SceneDraws`)
- [x] frames without world draws on the theater screen
- [x] user, first level test: depth good, 72 fps, menus float; gun off to the left, world culled off the aim,
      hud and effects doubled, view a little low
- [x] effects through the scene's projection stereo; gun hung off the head; hud on a head-locked plane; 160° cull
      fov; view raised 0.15 m
- [x] view follows real height, -10 cm default; real crouch holds the crouch button (vr_body.cpp)
- [x] user: second level test — all good but the flash and far cars
- [x] far cars: the distance view tan kept at the hip view's (ViewTan 0x2034CE / 0x203918); flash moved onto the barrel (headset checklist in the 2026-11-19 second-build notes)
- [ ] if effects still double: the log's `flat z` count (cpu-projected effects) → reproject pretransformed draws
  - (2026-12-28) overtaken: effects go through the scene's own projection; user: "smoke in explosions perfect"; one pass "looked great" (2026-12-27)
- [ ] culling past ~±70° off the aim: the camera follows the head (Phase 3 decoupled view)
  - (2026-12-28) done in Phase 3: the head drives the game's look, so culling follows it
- [ ] hud as a real OpenXR quad layer (option), post passes checked per eye
  - (2026-12-28) overtaken: the hud has its own plane in the world, or sits on the wrist (2026-12-23); post passes run for both eyes at once

## Phase 3 (head tracking, locomotion, comfort)
- [x] head drives the game's look (VrLook 0x1E5FE1), eye matrix turns by the residual; snap/smooth turn (vr_snap_turn); auto-aim off in vr
- [x] user: tests 1-3, closed 2026-11-20
- [x] (built, VR SETTINGS: vignette, turn speed, seated mode) comfort: vignette when moving, turn speed, seated mode
- [x] camera shake (2026-11-27, headset): firing and hits don't move the view (the game's own kick never did: a
      fix of ours had put one in); no explosion shake in the view's build; the CAMERA SHAKE setting removed
- [x] the walk's bob: none (user 2026-11-27)

## Phase 4 (motion-controller aiming, gun in the hand)
- [x] gun list moved to the right controller (K in EyeMatrix), anchor from the muzzle (vr_gun.cpp)
- [x] player bullets from the muzzle along the gun (0x1DB7B0); flash sprite, gun effects, tracers on the barrel
- [x] game rumble → controller haptics
- [x] user test 1: gun too far back, shots from the head, flash random, melee hid the gun, arms together
- [x] fixes: renderware rows (mirror), shot hook keyed on 0x1DC0D6, gun locked to its muzzle frame, handles per
      weapon (kGrips), left arm split to the left controller, melee keeps the gun in the hand
- [x] user test 2: shots from the barrels, haptics felt, near shots right; AK grip 4" too far forward, AK left of
      centre at range and off when aiming in, reload blur unwanted
- [x] fixes: AK grip back 0.10 m, shot direction from the hand's aim (game spread kept), reload blur off in vr
- [x] user test 3: aiming in and range fine; rifle hands off; left arm stuck; melee elbow; no recoil; no rumble
- [x] fixes: arms by index range, left hand takes/lets go of the gun by grip, pistols split, left arm hidden in
      melee, the game's kick on the gun, per-shot buzz, rumble resent, GRIP FORWARD / HEIGHT rows
- [ ] check in the headset (needs light): left arm off and on, recoil per gun, buzz, melee elbow
  - (2026-12-28) closed with Phase 4: user: "hands, melee, pistols, two-handed aim good"
- [x] user test 4: vibration felt; AK grip set by the user (0.68 back, baked in; vr_grips.txt cleared)
- [x] own hands first build: bones posed (IK elbows, shoulders by the head), grips from the game's palms, toggle
      grip, two-handed aim; not yet seen in the headset
- [x] Phase 4 committed (cbccf25); user: hands, melee, pistols, two-handed aim good
- [x] free off hand rolled 45°, forearm twist, OFF-HAND GRIP hold/toggle row (built, not yet seen)
- [x] (built 2026-12-22) own hands: an open pose for the free off hand (the game's is closed on a fore-grip): needs a finger pose
      from somewhere (another animation's bones, or curl the finger bones ourselves)
- [x] own hands (user, 2026-11-21): the game's arms mesh posed by our bones (it is GPU-skinned, bones from c-36):
      each hand on its controller, two-bone IK for the elbows, the game's finger poses kept. Grabbing a gun snaps
      the gun hand to its grip and the off hand to the game's own fore-grip hold, wherever the controller is (the
      game's hand bones on the gun give both, so no per-weapon grip table or GRIP rows once this works)
- [x] (dropped, user 2026-12-09: the wrong-side ports are part of the game's charm, left as is) the AK's ejection port and charging handle are modelled on its left (inside) side; real AKs
      have them on the right. Possible: draw the AK mirrored across its barrel's vertical plane (a reflection in
      its K; flip the cull winding for that draw), and send its casings out of the right side. Check which other
      guns are modelled mirrored, and that the sights and markings still read right
- [x] projectiles: RPG and grenade launcher from the gun (launchers by hand, Phase 5)
- [x] the head-locked crosshair hidden (the barrel reticle)
- [x] (dropped, user 2026-12-09: no zoom; ADS isn't feasible, the sights aren't functional) aiming in (LT) in vr
- [x] (built 2026-12-04) arms: forearms trailing the hands: the ARMS option (FULL, SHORT, HANDS ONLY); melee: the game's swing not seen (arms held), its clip 4x fast
- [x] two handed: aiming by the line between the hands (g_two_aim)
- [x] two-handed weapons (key, user 2026-11-20), pistols included (the pistol cup and Uzi/Mac-10: see Phase 7). Long guns (rifles, shotguns, launchers): the
      off hand grips the fore-grip (grip button near it) and the gun aims along the line between the hands (gun
      hand the pivot, its roll kept). Pistols: the off hand cups the gun hand (grip near it); the hands are too
      close for a line to aim by, so the hold steadies the gun instead (less jitter, smoothed aim) and the off
      hand is drawn on the grip. Off the grip: one-handed, as now. Hold/toggle/proximity option; optional
      virtual stock for long guns
- [x] (built 2026-12-22, vr_pickup.cpp) picking weapons up by hand (key, user 2026-11-20): reach to a weapon on the ground or in the world and grip
      it to take it, instead of standing on it and pressing X. Needs the pickups' positions (world weapon list
      / the pickup test behind X) and a grab radius (~20 cm) around the hand; the grab then fires the game's own
      pickup for that item. Highlight in reach. X stays as a fallback
- [x] scope as a lens (Wishlist); recoil kick on the hand model

## VR controls (user, 2026-11-19)
- [x] right stick down → medpack (D-pad down)
- [x] right stick up → D-pad up (firing mode)
- [x] right grip → X (pick up weapons / action)
- [x] reach behind the right shoulder while gripping → switch weapon
- [x] a hitting motion with either controller → melee (presses B for now)
- [x] melee: the game's gun swing hidden 650 ms after a melee press, the hit still the game's (vr_body.cpp, hooks.cpp)
- [x] user: stick up/down, grip, shoulder switch, melee gesture all work; smooth turn preferred (now the default)
- [x] user: smoke in explosions perfect, melee with the gun hidden good; flash sprite wanted back (Phase 4)

## Wishlist (user, 2026-11-20)
- [x] ragdoll deaths (user 2026-12-09: "perfect"): src/game/ragdoll.cpp, NOTES 2026-12-09; in the game, on by
      default (VR settings > ENEMIES > RAGDOLL DEATHS); the test build (gradle -Pragdoll:
      com.slimybirch.blackquest.ragdoll) kept on the headset. Hit places, shotgun and grenade throws, walls held.
      Left: a real window/railing fall seen in play. In co-op each copy runs its own (cosmetic only).
- [x] (built 2026-11-24, not run) silencer by hand (vr_silencer.cpp): a holster on the left hip for a gun whose
      silencer the player has (seen on it, or put on), grip there takes it, within 4 cm of the muzzle along the barrel
      it lines up, one ~60 degree clockwise twist locks it (weapon+0x108 on), grip at the muzzle and the reverse
      twist takes it off into the hand, let go anywhere else: back to the holster
- [x] (user 2026-11-27: our own silencer model is no longer used, only the game's) silencer, with the headset: the
      game's own attach and detach, run by the twist (below)
- [x] (dropped: our model) the user's plan (2026-11-24): our own silencer model (a plain matte tube, from their photo: thread collar at
      the back, two grooves, a vent hole; no markings), a silencer pickup spawned at the start that goes to the
      inventory instead of on the gun, a white silencer icon under the ammo and grenades while carried, and the
      game's own suppressor apply called when the twist locks (its animation and sound). Pickup records and the
      take step found (NOTES "suppressor pickup hunt"); the apply for kind 4 not yet
- [x] (2026-11-24, headset shots) our silencer model (on the muzzle, the hip, the hand) and the white icon under
      the grenades while it's carried off the gun
- [x] (built 2026-12-02, user: mission 2 starts without it) mission 2's opening attach called off in vr, a tip over the
      off hand "Grip the end of the barrel to apply the silencer", the grip there runs the game's attach: the user's test
- [x] (old) the game's attach: mission 2 starts it by itself (busy 0x13 at +0.5 s, the flag at +7.1 s, done +9.5 s):
      find what sets busy there, then start it at the twist (its last part: from ~6 s in?), the pickup spawn and
      "to the inventory instead of applied" after; round 2 (2026-11-25): busy and the weapon's anim id
      (+0xD8, 0x19 attach) are outputs (written by hand, nothing starts); 17 +0xB4 writers ruled out (NOTES); round 3: the request is +0xD8 = 0x17
      (attach) / 0x18 (detach), the gun's state switch (0x1EF08D)
- [x] (2026-11-25, headset) the twist asks for the game's attach (0x17) and the reverse its detach (0x18): both run,
      the flag (and the sound) follow; dev_silencer cycle tests both
- [x] (2026-11-25, headset) the levels' own suppressors go into the inventory instead of onto the gun (the game's
      attach called off, mission 2's start tested); the icon dark without one, glowing with one
- [x] (built 2026-11-24, headset shots with test hands) the WA2000's scope as a lens: a third replay from the
      scope, its picture on the eyepiece with a reticle (NOTES "scopes"). Still: the user's own check that it's
      sharp, aligned and smooth at the eye; the frame rate while scoped; X2/X5 zoom levels (now about 4x)
- [x] scoped weapons (Phase 4, with the gun in the hand): the scope as a lens (the WA2000's, above). The zoomed view is rendered to a
      small target and drawn on the scope's glass, so aiming means bringing the scope up to your eye; never zoom
      the whole headset view. The game's own scope overlay and zoom are off in VR.
- [x] first cut (2026-11-20): left grip + menu opens a panel with the cheats and TURNING, title and play (NOTES)
- [x] user: couldn't move through it (imgui's gamepad nav was never enabled); now also the right controller's
      pointer, trigger clicks
- [ ] user: pointer, stick navigation, panel placement/readability, cheats from the title
  - (2026-12-28) done: VR settings are the game's own menu pages (2026-12-09); the pointer passed on the Quest's checklist
- [x] VR Settings window (Phase 7: the panel beside the menus; render scale and space warp still open; foveation dropped, slower): its own window on the virtual screen,
      opened from the pause menu and from beside the main menu (the same window). Settings that only apply in
      play (cheats, for one) are shown greyed out outside a level. Laser pointer and stick navigation. Pages:
      - cheats: the android port's cheats panel (menu.cpp rows), same options and toml
      - comfort: snap / smooth turn (vr_snap_turn), snap angle, smooth turn speed, vignette, seated mode, head bob
      - hands: weapon hand right / left (mirrors the grip, shoulder switch, sticks and melee)
      - height: "stand straight and press" calibration, view offset (now the fixed -10 cm), real crouch on/off
      - graphics: render scale, refresh rate 72/90/120, fixed foveation (XR_FB_foveation), bloom/filters, draw
        distance, motion smoothing (Application SpaceWarp, XR_FB_space_warp: needs motion vectors per draw, a
        Phase 7+ item; off by default)
      - HD textures on/off and the size cap (Phase 8), applied at the next level load

## Ideas from other VR mods and reviews (2026-11-20)
CoD4 VR (jplakon/CallOfDuty4_VR) is GPL-3.0: design facts only, never its code.
- [x] manual reload (Phase 5), shaped like CoD4 VR's: steps ready → holding the loaded mag → ejected → holding a
      fresh one. Eject by a button or by pulling the mag out (option). The fresh mag comes from a pouch on the off
      hand's hip (option: left / right / off hand). Insert on letting go near the magazine well, or on touching it
      (option, ~15 cm radius). Then a rack/chamber step only when the gun was emptied (Black's empty reload).
      The game's reload runs when the mag goes in, with its animation hidden; the reload button stays as an option
- [x] two-handed aiming: see Phase 4
- [x] haptics: firing by weapon (ShotFeel), the launchers, reload touches, pickups; hits left out (user); a strength slider still open
- [x] gun against walls: pulled back along the barrel (the game's line test), HANDS > GUN AT WALLS: PULLED BACK / THROUGH; user to try
- [x] grenades from a belt (Phase 6): grab one from the chest/hip with the off hand, pull, throw
- [x] grenades (superseded by Phase 6's design), the user's design (2026-11-21): an empty weapon slot to switch to (no gun in the hand); there the
      off hand's trigger at the chest (where the magazines are) takes a grenade, throw it and let go of the
      trigger to release it. The off hand's trigger otherwise fires the M16's under-barrel grenade launcher. The
      grip stays the reload's (magazines, slide, handle)
- [x] first-launch setup (user: stance, height, turning; a panel card each beside the title, skippable, VR SETTINGS > FIRST LAUNCH SETUP: RUN AGAIN); handedness waits on left-handed play

## Phase 5 (manual reloading) — state 2026-11-21
- [x] research: reload is A; every reload start needs reserve rounds (0x1EF4D7, FUN_001BB340); the empty-gun
      refill (state 8); clip `[ammo+0x18]`, size `[[ammo+8]+0x60]`, reserve the inventory word by ammo type
- [x] the game's reloads held off (the state machine wrapper hides the reserve while it runs); RELOAD option
      (BY HAND / BUTTON); every magazine gun but shotguns, launchers and the magnum (SHG SH5 RM1 RM5 RPG GRL MGN
      MG5: the Remington and magnum were added 2026-11-22; they had been on by hand with no parts)
- [x] magazines: AK bone 81, PST 114 (measured middle/axis from the draw); eject on A (drops), pull out with the
      off hand's trigger and throw, take one at the chest with the trigger, guided slide-in along the well
- [x] slides: PST 117 (3.7 cm), locks back on empty, racked by the off hand's grip (AK racks with nothing drawn)
- [x] knock the old magazine out with the fresh one (AK technique), rock-in on the way in; the magazine in hand
      drawn by a second pass of the gun mesh (built 2026-11-21, not yet seen)
- [x] user test 1: a magazine came to the hand on the off hand's trigger almost anywhere (the fore-grip is next to
      the AK's well). Tightened (2026-11-21): no reload trigger while the off hand holds the gun; chest 15 cm, pull
      out 6 cm, lining up 3.5 cm off the axis / 5 cm below; rack on the off hand's trigger held at the slide or
      handle (7 cm); fore-grip 8 cm; weapon switch a 12 cm ball just above the right shoulder, behind the headset
- [x] user test 2: still couldn't rack; the pull-out still too far. Changed (2026-11-21): pull-out within 3.5 cm
      of the magazine's body (a line on its axis), the chest a column under the headset (9 cm radius, 15-50 cm
      down) with a light buzz on entering, the rack back on the off hand's grip within 2.5 cm of the charging
      handle / slide rear, measured from the meshes and placed by the render thread
- [x] user test 3: the AK still couldn't be racked reliably. Changed (2026-11-21): every reload action is the off
      hand's grip (chest, magazine off the gun, slide/handle); the AK's charging handle animated (its 12 vertices
      retagged onto spare bone 3, 7 cm travel); rack sounds (made in the mixer: a click at the back stop, a clack
      run forward) with buzzes; the fingers close on the slide/handle while held
- [x] user test 4: racking worked (log); a held magazine vanished after ~2 s (the hand's draw was built from the
      constants with the dropped one already collapsed); dropped ones never reached the ground; the pistol's never
      seated (lining up used the palm, which on a pistol is inside the gun hand). Fixed 2026-11-21 (NOTES)
- [x] the magazine in the hand held upright in the fist (top past the thumb, front forward); lining up by the held
      magazine's middle and axis; held indefinitely (seen with dev_maghand)
- [x] dropped magazines fall in the world, lie flat on the floor under the player and stay 60 s (a pass of their
      own, so they stay when the next one is seated)
- [x] racking with or without a magazine in; racking a loaded gun throws the chambered round out (clip - 1)
- [x] heard on the headset (user test 5): pistol rack sounds and the AK unload found; neither gun seated
- [x] seating by the held magazine's top within 2 cm of the well (mouth to seat), any angle; the well now follows
      the gun while the magazine is out (it was left where the gun was at the eject: why nothing ever seated)
- [x] the AK's charging handle zone: a line 7 cm out from the knob (pinched from its side), not a point
- [x] user test 6: both guns seat; the AK racks but the zone was missed at ~3 cm
- [x] the AK's zone: an invisible handle extension 3 cm out from the knob, reach 3.5 cm
- [x] the AK's charging handle: the mesh has none; its three rivets there drawn out into a tab that moves back
      with the rack (seen side on with dev_tab/dev_rackheld)
- [x] that tab was wrong: the AK has a real bolt carrier with its handle (bone 84, AssualtRifle_Slide), missed by
      dumps that held part of the draw; the tab is gone, the carrier racks (2026-11-22, built, not seen)
- [x] every rifle and pistol from the disc (the user's: the AK's way for rifles, the pistol's for pistols, not the
      magnum): bones by name from each gun's .db, magazine shapes and knobs from its vertices, the reload sounds
      from its wave dictionary (offsets read from it, each checked by a hash of its bytes; one-piece cock sounds
      split at their quiet gap). NOTES 2026-11-22 "every gun's parts and sounds from the disc"
- [ ] user test 7, every gun (dev_give cycles codes): the handle zones (the log's out/up/fwd), seating (the log's
      "held top ... from the well"), each gun's slide travel and knob (guesses: AK 7 cm), the sounds (the log names
      each sample found or not found), rounds riding with the magazine, the floor height, racking loaded
  - (2026-12-28) done: NOTES "user test 7 (every gun by hand), and the fixes from it", 2026-11-22
- [x] (user, 2026-11-23: now) guns that don't lock back (AK, M16, M249) show their handle held back when empty, as the
      pistol's slide (the real bolt's lock is on the gun's far side, not easily seen)
- [x] (user, 2026-11-25) lock back only where the real gun does (M16, G36, WA2000, MP5 by the user, pistols): built.
      2026-12-02: the M16's bone 90 is Flap_Bone, its dust cover (its .db; the model has no bolt): it swings open on its
      lower edge now instead of sliding 7 cm: the user's test
- [x] the game's own rack sounds: AK AkCock0/AkCock1, pistol PstBrch0/PstBbrch1, found by recording and played
      from where the game's draw played them (NOTES 2026-11-22)
- [x] heard on the headset (user 2026-12-02: the rack sounds play; no complaint on any gun tested)
- [x] the magazine sounds: AkUnld0 / AkLd0, PstUnld0 / PstLd0 on eject (A, by hand, knocked) and seat (built
      2026-11-22, not yet heard)
- [x] (dropped, user 2026-12-02: no gun tested is missing a sound) AkLd1 / PstLd0b / PstCockP1
- [x] (done, user 2026-12-14) later: the rack sound synced to the hand (the pull's part as it goes back, the release's when let go; held
      back longer, the release waits); the AK's is already two sounds (AkCock0, AkCock1)
- [x] (2026-11-27, built) button prompts in the Quest's names: hints (kVrButtons), pickups, the menus' plain labels
      ("(RT/A) CONFIRM", "(B) BACK", no coloured icons). Was: find the prompt text
      and button glyph table, map the pad buttons to our VR controls
- [x] the magazine and slide bones for the other guns: named in each gun's .db (2026-11-22)
- [x] the magnum (MGN/MG5): its speed loader and six rounds by hand (built 2026-11-23: see below)
- [x] shotgun shells one at a time (2026-11-22: the SPAS 12 and Remington 870; built, tested with dev hands)
- [ ] the user's hand test of the shotguns: shells pinched on the off hand's trigger, the open pump, semi-auto's
  speed, no rock after shots (SPAS, Remington, Walther) (user 2026-12-04: the open pump takes shells properly; the shell's hold redone to the game's loading picture, upright in the pinch: fixed and seen on the SPAS 2026-12-04 (dev_fakeleft_near), the Remington the user's to check; semi-auto's speed and the rock not reported)
  - (2026-12-28) to TOTEST.md (Shotguns): only the look of the held shell is open
- [x] the user's check of the Uzi's and Walther's off hand (the M16's angle, at a fore-grip: 2026-11-23) (user 2026-12-04: good but a finger each, below)
- [x] launchers (2026-11-23): the RPG and grenade launcher by hand (built, run with dev hands)
- [x] the M16's M203 (BNS) grenades by hand (2026-11-23, B203, NOTES): run with dev hands; its look is the user's
- [ ] the M433 grenade: the user inspects it in hand from the waist (not seen drawn in dev screenshots: NOTES "Open")
  - (2026-12-28) passed on the Quest's checklist: "it looks like a 40 mm grenade"
- [x] (built 2026-12-22, vr_chest.cpp) magazines at the chest drawn on the body, the held gun's own
- [x] (built 2026-12-07, vr_icons.cpp; user confirmed done 2026-12-22) hovering icons where things are taken (user, 2026-11-23): a bullet icon at the chest for ammo, a grenade icon
  low near the waist for grenades (launcher grenades and thrown ones both taken there, below the chest); the icon
  moves (lifts, grows) when the hand hovers over it, with the buzz
- [x] multi-gun pass on the headset with dev hands (2026-11-22): sounds from the disc when unplayed, the P90's well
  turned down; dev markers removed
- [ ] Make the guns work for AR platforms and physical gun stocks (user, 2026-11-22)
  - (2026-12-28) built: PHYSICAL GUNSTOCK, GUN ANGLE and OFF-HAND HEIGHT; checks in TOTEST.md
- [x] The magnum (built 2026-11-23, to test in TOTEST.md: the swing's side and pivot, the loader in the hand, spin, shut): the cylinder swings out to the side, a speed loader
  (a ring of rounds) from the chest put in, swung back in; the cylinder spun by hand (user)
- [x] (built 2026-11-23: FireModeAnim hook, NOTES) No fire-mode change animation on any gun; the mode still changes on its button (right stick up, the pad's
  d-pad up), and no blur with it (user)

## Polish (user, 2026-11-23: moved here from Phase 5)
- [x] (built 2026-12-18) the P90's magazine is held upright in the fist like the others (it lies flat on the gun: held along the
      forearm would suit it)
- [ ] the M249's belt stays in the gun with the box out
  - (2026-12-28) done with the M249's reload rework: the box takes its belt along (NOTES 2026-12-09); user 2026-12-14: M249 done
- [x] (built 2026-12-02) dropped magazines copied from their gun's draw, drawn whatever gun's in hand, up to 12, gone when
      every player is 15 m off or the level's play starts again (user): the user's test
- [x] (built 2026-12-22) the thumb: rests too flat/broken-looking on the thumb rest, and its twist (curl, kThumbRest,
      kThumbTwist in vr_gun.cpp); every finger wrapping on whatever the hand grips
- [x] (2026-11-27, dev hands) the elbow rolls over counter-clockwise when the hand reaches to the chest (the IK's pole:
      now from the hand's own forearm line); the wrist's twist wrung the forearm (now one piece, user)
- [x] (2026-11-27, the user's photo) the magazine in the hand held vertical (it sat sideways): turn HandMag's pose so its up runs along the
      hand's fingers-to-wrist line, top toward the thumb
- [x] (2026-11-27, headset runs) No blur when objectives or tips come up (user)
- [x] (2026-11-27) Title cards: the text only; the start's pitch sign and the card's look reset fixed (user)
- [x] (2026-11-27) tips: the hands keep their state through a tip's pause; the tips name the Quest's controls

## Phase 6 (grenade throwing; user, 2026-11-23: in pieces, low usage, no test or install without the user's say)
- The user's design: a grip low across the waist (below and in line with the headset; never reached crouching by
  accident) takes a grenade: the gun leaves the hand, the grenade is in it, not armed; let go while throwing: it
  flies from the hand with the hand's speed and the game's fuse starts then. Hands empty after the throw until a grip
  over the right shoulder brings back the last weapon held. The grenade modelled exactly as the user's photos (M67:
  olive sphere, yellow "GRENADE,HAND,FRAG,DELAY / COMB B IP-51-514D" (no "INERT": user); fuze, spoon, ring pin); every
  grenade seen in the game drawn as it, the pickup box kept.
- [x] 1. the spawn, from the code (NOTES 2026-11-23 "Phase 6")
- [x] 2. the throw on our release (built, not run): VrRequestThrow(hand) → the wrapper makes the grenade itself
      (FUN_001DD000) with the hand's place and speed; no animation, no recompile
- [x] 3. (built, not run) the right grip at the right hip (and standing, a band across the waist) takes a grenade,
      the gun hidden (the first-person list: the hands too, till piece 4) and not fired; let go, thrown; empty till a
      grip over the right shoulder. The game's own trigger throw is off in the headset (the M203 keeps it)
- [x] 4. (built, not run) the M67 in the right hand while one is held; the gun's bones collapsed, the arms drawn again
- [x] the throw's sound as the grenade leaves the hand, only then (built, not heard): the game's GrdPin.dav
- [x] 5. (built, not seen) the world's grenade draw (stride 24, 220 vertices, 479 indices: found by a dev throw)
      drawn as the M67 with its texture
- [x] (dropped, user 2026-12-14: ammo is easy to find) co-op (user, 2026-11-23): giving ammo to another player: the magazine taken at the chest can be dropped on the
      ground for them (any time, whatever gun is out); better, handed over: it stays in the hand till their hand
      meets it
- [x] (built 2026-12-22) sounds (user, 2026-11-23): a magazine landing on the ground, and one taken from the chest (from the game's files
      if they have them, else open-source files the user finds)

## From the user's checklist and notes (2026-11-24)
- [x] (built) a grenade's throw: the swing's peak speed (last 100 ms, × 1.5), the gun back at once after
- [x] (built) the chest zone 13 cm round, its middle under the head (deeper toward the chest, its front as before)
- [x] (built) the Walther's fore-grip 6 cm nearer the trigger, the grenade launcher's 8 cm farther out
- [x] (built) the SPAS's shell port placed by the root (its shell bone is parked: the port read 10-13 cm low)
- [x] (built) launcher rounds and the hand grenade held with the fingers wrapped round, not pinched or closed through
- [x] (built) the grenade launcher's round is our M433 (on bone 3, its own texture; the tube opens 13 cm)
- [x] (built) the magnum: a fast counter-clockwise flick swings it out too (a big roll wraps past -180); the
      flick that shuts it waits 0.6 s after it swings out
- [x] (built) the magnum: the game's off hand spinning the cylinder no longer shows (cylinder and crane posed
      from the gun's root, not their own bones); every game animation on it held off once it settles (its root and arms held)
- [x] the M249's right side: its left mirrored (seen on the headset from the right)
- [x] the M249 remodelled as the Para: scrapped (user); the game's M249 back
- [x] the guns' right sides report (NOTES 2026-11-24): every texture shares its left's texels; only the M249 and
      the WA2000 lack right-side geometry
- [x] the M249's para stock: two bars one over the other, an oval butt dished for the shoulder
- [x] the M249's right side: options A and B built and shown (dev_right_b switches to B)
- [x] the user picked A for the M249 (its upper band fixed); B and its dev_right_b switch removed (2026-11-27)
- [x] the WA2000's right side (A: its missing left faces copied across)
- [x] the Walther's rock after a shot (its frame held at rest too), its magazine's catch from the well's bottom, its
      off hand 6 cm nearer the trigger (and the GRL's 8 cm out: both had been moved the wrong way)
- [x] the Walther's off hand's angle on the fore-end: the user's look (test hands cup it from under) (user 2026-12-04: good)
- [x] the WA2000's right side the same way
- [x] the Walther: its magazine's and the off hand's angle; the magazine hard to seat; the rock after a shot (fail)
- [x] the Uzi's and Walther's free off hand still turned (the Uzi is one-handed, no fore-grip: user 2026-11-27) (user 2026-12-04: good)
- [ ] fails to look at: (shells: pinched, 2026-11-27, to confirm); the RPG's rocket in the hand; grenades into the
      GRL's and M203's open tubes and shutting them; the magnum opening by angling down, its speed loader in the
      hand; the M16's magazine and rack; the M16 and M249 stocks' look; the aim at distance; the hand grenade
      pieces (taken, thrown, the M67 in the hand: marked before there were grenades, user)
  - (2026-12-28) worked through since; what's unconfirmed is in TOTEST.md (Shotguns, Launchers, Magnum, Guns)

## Phase 7 (UI; user, 2026-11-24)
- [x] (built) the pause menu fixed in space; the menu after quitting in front of the player; the hud 17% bigger and
      brighter (gain 1.35, saturation +25%)
- [x] (built) the VR settings panel beside the pause and main menus, no combo; gunstock support and its options
- [x] (built) the VR page in sections: comfort (turn speed), hands, height (view height), gunstock, graphics
      (render resolution, draw distance, TEXTURES: original or the HD pack, for Phase 8), testing
- [x] Phase 8: load the HD pack only when TEXTURES is HD PACK (vr_hd_textures): checked 2026-11-27, hd::On() gates every lookup
- [x] (built) the title says PRESS A; the Quest's dialogs (before VR: shown; the update notice: on the panel)
- [x] mission 1 headset-on (the user, 2026-11-24 evening); (user 2026-12-04: mission one can be completed)
      on the page now: vignette, seated mode, height calibration, refresh rate
- [x] (dropped) foveation: tried (VK_EXT_fragment_density_map), 45 fps against 55-59 without, reverted (NOTES "foveated rendering tried")
- [ ] co-op (user, 2026-11-24): the player gets a body, the same model as the AI on the player's side (the friendly
      soldiers); now only the first-person arms are drawn, no body (the game has none for the player in first person)
  - (2026-12-28) done: the partner's body is Naszran Town's squad mate on every level (v0.7.0)
- [x] two-handed holds: the Uzi one-handed as the game's (no fore-grip, user), the Mac-10's spot in kGrips (vr_gun.cpp)
- [x] (dropped, user 2026-12-14: the separate window is needed to type, copy and paste a code) (user 2026-12-09) the front end in the game's own menus, no second window (plan):
  - [ ] the side panel keeps only the cheats usable in a mission; every VR setting moves into the game's options as
        pages of its own (VR SETTINGS, CONTROLS, ENEMIES...), built as options_menu.cpp's pages are (copies of the
        game's button clips, rows from menu.cpp)
    - (2026-12-28) built 2026-12-09: VR settings are pages of the game's options, the side panel only cheats
  - [ ] the title menu: NEW GAME / CONTINUE MISSION become SINGLEPLAYER (a page: CONTINUE MISSION if there's a save,
        else NEW GAME); CO-OP right under it; the rest moved down; CHEATS one up from the bottom (the cheats that
        must be set before a mission: unlocks, black ops, and the like)
    - (2026-12-28) built 2026-12-09: SINGLEPLAYER, CO-OP, CHEATS on the title menu
  - [ ] the CO-OP page in the game's font and colours, every row selectable: today's co-op panel's functions kept
        (the keyboard for the name, the IP address entry, COPY for the code, host/join), a SELECT MISSION button
        that opens the game's own mission select (its choice comes back here, not started), the chosen mission's
        thumbnail, and START MISSION through the same hook that starts a mission now
    - (2026-12-28) built 2026-12-09, but for the mission's thumbnail; the keyboard window stays (user 2026-12-14)
  - [ ] (user 2026-12-09, later) Onslaught: keep going: the enemies that still find no spot in sight and idle;
        remove the two allied squad mates from the Onslaught level (they kill the enemies, not a fair fight); the prize
        screen, lives and game over still untested; the joining copy told the mode in co-op
    - (2026-12-28) done: allies gone, lives, shop, end page and co-op built; the enemies have their own brain since v0.9.0
  - [ ] (2026-12-10, built, run on the ragdoll build) Onslaught score, shop and end page: confirm in the headset (a real
        head shot and melee kill scored as such, the shop card's buttons by hand, the strip's place); the joining
        co-op player has no shop (its cash isn't counted: the host's kills only)
    - (2026-12-28) to TOTEST.md (Onslaught); the joining player's shop built 2026-12-21
  - [x] (built 2026-12-22) (user 2026-12-10) the museum door blown open just before wave 4 (the campaign's trigger), opening the rest of the
        map: the door not found yet (NOTES); needs the user's place in front of it (the 5 s position log + a screenshot)
  - [x] (built 2026-12-22) (user 2026-12-10) a moon in Onslaught's sky lighting the map (mission 2's look): the blue done, the moon not
  - [ ] (user 2026-12-10) watch the user's video (Oculus/VideoShots, com.slimybirch.blackquest-20261210-223457-0.mp4)
        and find why enemies don't always fight the player
    - (2026-12-28) overtaken: Onslaught's own enemy AI (v0.9.0), user 2026-12-23: "so much better"
  - [ ] after choosing a map (single or co-op): STANDARD MISSION or ONSLAUGHT; co-op shows "Veblensk City Street
        (Onslaught)". Onslaught itself is ENDLESS.md (the waves mode, named Onslaught 2026-12-09)
    - (2026-12-28) built: MISSION MODE page and the CO-OP page's MODE row

## Phase 8 (HD textures)
- PAUSED HERE (user, 2026-11-24, for scopes): next is the pack converter, then the coverage report; the dump
  (9ed43ba) and the loader (cd56b71) are done
- [x] the texture dump: DUMP TEXTURES, textures_dump/<hash>.png and index.csv (tested: 177 from level 1's start)
- [x] a dump of every level (2026-11-24, automated: dev_mission + the load-time scan, 8 missions, 1144 textures,
      36 MB, in the scratchpad's texdump_all, never git)
- [x] (built 2026-11-24, not run) the replacement loader: textures_hd/<hash>.ktx2, a loader thread, its own mips,
      1 GB budget (least recently bound out), 8 MB of uploads a frame, only with TEXTURES on HD PACK
- [x] loader run on the headset (2026-11-24): the tinted test pack (150 of mission 1's) replaced the gloves and
      foliage, no errors; ASTC LDR supported on the Quest 3
- [ ] the HD mips only filter when the game's texture had mips (the game's sampler state): check distant HD walls
  - (2026-12-28) done: HD images are always mip-filtered (stages.hd)
- [ ] the pack converter (PC): match the PS2 pack's images to the Xbox dumps, review sheet, ASTC KTX2, size cap
  - (2026-12-28) done: builder/HdPack.cs, 2026-11-24
- [x] (2026-11-24) the converter (builder/HdPack.cs): --match pairs the pack's images (PCSX2 hashes) with the
      Xbox dump by picture (32x32 shape and edges, colour, alpha; mutual best, clear of the runner-up, score <= 0.68
      from review sheets): tools/hd_map.txt, 173 of 895 dump textures. Conversion keeps the pack's DXT and mips
      under a 1024 cap (KTX2 BC1/BC3: the Quest 3 samples BC); mip-less ones and PNGs get a BC3 encode
- [x] HD images always mip-filtered (stages.hd): a 1024 image on a texture the game drew without mips speckled
- [ ] coverage: 419 of 898 (2026-11-26: the CSLS matcher, its new pairs checked by eye); next: sprites and blurred textures out of its picks, then what's left
  - (2026-12-28) overtaken: portingpete's list of 1,161 textures on top of ours (v0.8.3)
- [ ] coverage report per level
  - (2026-12-28) overtaken: as above

## Phase 9 (co-op; user, 2026-11-24: moved up from 11)
- [x] (built 2026-11-24, not run) black-seamless-coop (MIT) ported: src/game/coop*.cpp, BSD sockets (coop_net.cpp),
      its two shared wrappers chained with ours (0x1DB7B0: co-op, VrFireShot, the game; 0x1E74B0: co-op,
      CheatTakeDamage, the game); no EOS in the build (room codes later)
- [x] (built) the panel's CO-OP tab (vr_coop.cpp): HOST shows the internet address (api.ipify.org) and port, COPY
      ADDRESS to the clipboard; JOIN: PASTE / TYPE IT (number pad) / CONNECT, FIND GAMES ON THIS WI-FI; the
      players' names (HOST, YOU); YOUR NAME on a letter pad; PORT
- [x] headset run: hosting at the title, the tab, the address found and copied (needs the user's go-ahead) (user 2026-12-04: hosting works)
- [ ] the first internet test (the user hosts, port 45410 UDP forwarded to the headset)
  - (2026-12-28) done: co-op played with a partner on several nights (logs of 2026-12-03 and 2026-12-23); room codes since v0.8.0
- [x] (built 2026-11-24, not run) VR on the wire: the state carries the gun's barrel (aim, vr_aim); a VR partner's
      body faces its walk (its head's way standing), its torso and weapon its gun's aim and pitch (DriveBody)
- [ ] check which of the controller's angles is body / torso / aim on a real partner; arms posed to the real hands
  - (2026-12-28) done: the partner's aim, arms and body measured and fixed on a real Quest joined to a PC (2026-12-26)
- [x] (built, not run) magazines handed over: a magazine from the chest let go of at a partner's chest (0.55 m of
      its eye less 0.4 m) is theirs: kAmmo event (relayed by the host), one clip off our reserve, one of their gun's
      clips onto theirs (weapons::AddMagazines)
- [x] (built 2026-12-04, not run) the names over teammates in 3D: vr_tags.cpp, a quad over each partner's head
- [ ] the mod's status line in VR; the go-to-teammate (F8 / L3+R3 in the mod) on a VR control; the down player's spectate in VR
  - (2026-12-28) done: both sticks held a second puts you by a partner; the down camera is third person; STATUS is on the CO-OP page
- [x] (v0.8.0, 2026-12-16) room codes (EOS): see NOTES "room codes"; then a ROOM CODE row (create, join by code on the letter pad)
- [ ] the player's body: the friendly soldiers' model (see Phase 7's list)
  - (2026-12-28) done: see the partner's body, v0.7.0; your own body is in TODO.md
- [ ] the partner's body (user 2026-12-04), its parts:
  - (2026-12-28) done: every part below is built
  - [x] (built, not run) the gun in the partner's hand on it (kVrBody's weapon name, the ally's _lod model by 0x1C5CD0)
  - [x] (built 2026-12-04, not run with a partner) the arms' two-bone IK to the real hands (vr_ally_arms.cpp
        PartnerArms); tuning left: kHandDown, kGripToWrist, the elbow's way, the hand's roll (only its line is set)
  - [x] (was) its arms posed to the partner's real hands (kVrBody sends them; PartnerHand). Found and proven on the
        headset (NOTES 2026-12-04, "an ally's bones"; vr_ally_arms.cpp, dev_allyarms): bones made in 0x97410 under
        the anim update 0x1801B0, model space in [[[char+0x328]+0x54]+0x50], model->world char+0x70; shoulder/elbow/
        wrist rt 19/21/23, lt 20/22/24. Left: the two-bone IK on the body's bones in that wrapper, hands to model space
  - [ ] the same model every mission, mission one's (type 1E): only levels 00, 04, 06, 07 have it (StLevel.bin);
        the rest need it loaded from level 00's files (the level format's research; the user put it after the rest)
    - (2026-12-28) done: Naszran Town's squad mate on every level (v0.7.0)
  - [x] (built 2026-12-04, not run) the body's hold by the gun's kind: made with the partner's pistol (BodyTick, IsPistol)
- [x] (dropped, user 2026-12-14: ammo is easy to find) giving ammo to another player (see Phase 6's list); grenades host-synced (NOTES)
- [x] (dropped, user 2026-12-04) a VR-only multiplayer mode: every player is already in VR

## Phase 10 (the launcher / Builder; was 9)
- [x] (built 2026-11-24) BlackQuestBuilder.exe (builder/, C# WinForms on .NET Framework 4.8: one small exe, nothing
      to install): the disc, the HD pack (its converter is Phase 8's next step), the headset (USB or Wi-Fi by
      address), one button BUILD & INSTALL; the tools fetched into toolchain/ when missing (JDK 17, the Android SDK
      parts, Python, MinGit; Visual Studio's C++ build tools through their own installer), build.bat run with its
      stages as progress, adb install, the disc copied to the app's files/assets on the headset
- [x] the user's run (2026-11-24): BlackQuest uninstalled, then the Builder (no window, --build --hd --device) built,
      installed and copied the disc over Wi-Fi in 41 s (the build was already up to date; the disc 28 s at 58 MB/s)
- [x] the disc is copied to the app's folder even when the headset has it in /storage/emulated/0/Black already
      (1.7 GB twice): look there first (adb can read it), or ask
- [x] black window and teal buttons (the game's menu colour): the user's look (user 2026-12-01: good)
- [x] on a clean PC (no toolchain/, no VS): the downloads and the VS installer step (user 2026-12-01: built on a
      clean laptop, about 10 minutes)
- [x] (2026-11-24) the HD pack step: tools\hd_map.txt (173 pairs) converted to out	extures_hd (201 MB), copied to
      the headset through /data/local/tmp and the headset's cp (adb's push into the app's folder fails its chown)
- [x] the headset's files checked first: the disc (the app's folder, then the shared Black folder; asks before
      replacing a different one, or copying when it's only in Black), the HD textures (asks before replacing)
- [x] a tools folder of the player's choice, the download sizes asked first, the downloaded tools removed after
      success (VS's build tools installed into it and uninstalled), the player's own Java and Android SDK
- [x] folders adb makes in the app's folder are the shell user's, closed to the app: opened (chmod), else the game
      found no disc after a fresh install
- [x] HD run (2026-11-24): reinstalled through the Builder, HD on/off shots: no speckle now; the roof panel's match
      to check by eye
- [x] (2026-11-25) the builder ships prebuilt recompiler tools (no VS needed) and the source in the release zip (Phase 11)
- [x] normalise the xbe's cert patch before hashing (Phase 1 note)

## Phase 11 (release prep; was 10)
- [x] (2026-11-25) v0.1.0 released: README and credits (MIT notices kept), the tag, the zip (each player signs their own APK)

## Endless mode
- Its own project: ENDLESS.md (ideas, design, research, plan). Add ideas there.
- [x] (2026-12-09, built, not run) ONSLAUGHT on mission 1: src/game/onslaught.cpp (NOTES "Onslaught (waves mode) on
      mission 1"); dev_onslaught turns it on from mission 1's normal start
- [ ] the front end: after the map, STANDARD MISSION or ONSLAUGHT (onslaught::SetRequested before the load); co-op's
      "Veblensk City Street (Onslaught)", and the joining copy told (it needs the flag too: night, captions, lives)
  - (2026-12-28) done: MISSION MODE page, the CO-OP page's MODE row, the joining copy told
- [ ] first headset run: the enemies' way to the player (alert 4 is all that sends them), the spawners' places, night's
      look (dev_onslaught_night_<pct>), the prize card, a death's respawn at the start
  - (2026-12-28) done: played by the user many times since
- [x] (built 2026-12-21, run on the PC, not in a headset) other missions' enemy classes (SHK, SHD, COM, ELT) loaded into level 0: their type definitions, models and
      animations from another level's StLevel.bin (a loader like weapons.cpp's other-level Guns.bin): research
- [x] (built 2026-12-21) co-op: the waves' count and game over shared with the joining copy (now each copy keeps its own lives)
- [x] (dropped, user 2026-12-14) more maps (Available()), the wave's pickups (random guns, health packs at markers)

## Barrel reticle (user, 2026-11-24)
- [x] (built, not run) a ring and dot 20 m down the barrel in each eye (the filter's Overlay, vr_gun.cpp VrReticle);
      HANDS > RETICLE: ON THE BARREL / OFF
- [x] the game's crosshair: HUD item callback 0xD9480 (hud.cpp kCrosshair), hidden with RETICLE on (headset shot)
- [x] (built 2026-12-04) the pistols' shot and reticle down the barrel as drawn, scatter 0.15 one-handed, none two-handed
- [x] the reticle at what the barrel hits: the game's own line test (0x1DAFF0) down the barrel each tick (headset: 4.0 m on a wall, misses through the roof at 60 m)

## Weapons by hand (user, 2026-11-27)
- [x] (built 2026-12-22) picking up weapons with the hands: reach to a weapon lying in the world and grip it to take it (instead of
      standing on it and pressing the right grip); the pickups' positions, a grab radius round the hand, a highlight
      in reach, the game's own pickup run for that item; the right grip kept as a fallback (Phase 4's "picking
      weapons up by hand" item)

## From the user's test runs (2026-11-27: the in-game checklist's fails)
- [x] M249: lift its top cover by hand to reload (user): the off hand's grip on the cover's back, up to open, the
      belt box out and in, down to shut. User 2026-12-09: every step on the game's own reload animation, a grip point
      each: the box, the top cover, the rounds laid in, the cover shut, the charging handle racked (agent at work)
- [x] M249: its right side still isn't right (checklist fail: receiver wall, plates, slot, port cover, handguard
      against the left); the user may have shots of it
- [ ] the SPAS's and Remington's shell in the hand (failed before the pinch fix of 2026-11-27: check again)
  - (2026-12-28) to TOTEST.md (Shotguns)
- [x] (user 2026-12-09: works) M16+M203: after its shot, pushing the M203's barrel forward quickly doesn't open it; after firing it, the game
      plays its reload animation (user: no animation, the barrel worked by hand only)
- [x] magnum: it can't fire while open (user 2026-12-02: the checklist's fail was mislabelled)
- [x] magnum: taking a speed loader at the chest with the off hand's grip, held between thumb and fingers (fail):
      it shows only the rounds left from the last load (or one); taken at the chest it should be a full loader of six (user).
      User 2026-12-09: the grip at the chest starts the game's hold of the loader from its animation, held till
      the rounds are in the gun, and the loading in on the game's animation too
- [x] magnum: a game animation still takes over the magnum or the hands while it's out (fail): after every shot it
      plays the hammer clicking back; keep the gun's parts moving (and the sound) but not the arms or hands (user).
      2026-12-01: every arm bone frozen as settled (not relative to the gun hand, which the pull turned): test
- [ ] magnum: spinning the cylinder by hand (built 2026-12-02): a light buzz in the swiping hand at contact, a barely felt
      one in the gun's; a tick (MgnLd1's click) per chamber going past, a faint buzz with each: the user's test
  - (2026-12-28) passed on the Quest's checklist

## From the user's run of 2026-11-29 (2026-12-01)
- [ ] (built 2026-12-04) the walther's off hand's middle finger mangled, the uzi's little finger (user): LayOddFinger lays the odd one of middle/ring/little as the most regular; check, and read its "fingers apart" log line
  - (2026-12-28) failed on the Quest's checklist, hands redone since (2026-12-22 and 23): a retest in TOTEST.md
- [x] G36C stock: modelled from the user's photos (tools/g36stock.py), baked from the gun's texture (user: looks good; 12.5% smaller since)
- [x] (user 2026-12-09: done) MP5 fire modes fire alike (user): fixed 2026-12-01 (hooks.cpp keeps single 1, burst 3 a pull): the user's test
- [x] (user 2026-12-09: HD works for the most part) HD on, guns unchanged (user): read the "hd: gun list texture" lines; gun skins with no pack image need pairs
      (the PS2 pack's gun sheets may be laid out differently: match by hand on review sheets)
- [x] (user 2026-12-09: a fence not drawn with HD on; the regular textures dumped since) the invisible fence that blocks the path (HD off; S:\BlackQuest_videos6-12-01\PLAN.md item 4)
- [x] (2026-12-02) magnum's "barrel's end from the muzzle" log: the tip finder took bone 75, the magnum's barrel is 111
      (BarrelRoot shared with LogBarrel): the next log to check
- [x] (built 2026-12-06, hooks.cpp ShellEject) spent shells (user 2026-12-01): ejected from a fixed place now; they should leave each gun's ejection port as
      drawn in the hand, flying out the way the port faces, moving with the gun
- [x] (dropped, user 2026-12-09: the game's charm, left as is) ejection ports on the wrong side (user 2026-12-01): every gun whose port is modelled on the left (the AK's,
      see "later" above; check each gun) mirrored to the right as the real gun has it, with its ejection to match
- [ ] mission 1's pistol started empty (user 2026-12-02): built a load from the reserve for a gun first held empty in a
      level's first 30 s, and the kept slides dropped at a level's start: the user's test (the log says which it was).
      User 2026-12-09: it still drops its magazine when A clears the message at the level's start
  - (2026-12-28) fixed 2026-12-09 (A in a level's first 2 s); the check is in TOTEST.md

## On-device build (2026-12-03, ondevice/, app/build.gradle -Pondevice; NOTES "the game built on the headset")
- [x] compile test on the Quest 3: 191.7 s for recompile + compile + link (6 jobs, with -g)
- [x] host kit (CMake BLACKQUEST_ONDEVICE), the build screen and service, the headset's link, HD conversion; pc checks
- [x] headset: first launch build, play, rebuild after an update, HD conversion (TOTEST.md) (user 2026-12-04: updated and rebuilt on the headset)
- [x] decide with the user: the on-headset apk may be published once check_apk.py finds no game files (2026-12-03)
- [x] release: package.py doesn't include the llvm build; who builds and ships the -Pondevice apk (user 2026-12-04: shipped, v0.5.1-v0.5.4)
- [x] launcher: the build shows no progress bar at all (user, v0.5.3 "Build the game" after the update: check the ProgressBar's style/visibility on the quest and Job.progressTotal per step)
- [x] launcher: a build progress bar for the first build and rebuilds, with a light readout (step, files compiled of 65, time so far and left) (user, 2026-12-03, later; built 2026-12-04: at the top, step, bar, count, time so far and left)
- [x] (built 2026-12-07, not run) grenade launcher's tube (user 2026-12-06, later): the gripping off hand stays on the same spot of the tube as it
      slides forward after a shot (moves with it); let go while open, it can be gripped again at that same (moved)
      spot to close it, the hand riding the tube back. The grab and drawn spots are right now (vr_gun.cpp grl_tube,
      g_grl_take_fwd; the M16+M203's ride, off_back = -0.13 x VrSlide, is the pattern)

## Co-op (user 2026-12-08)
- [x] (done, user 2026-12-14: the right model shows) (user 2026-12-10) a partner's held gun drawn with its real model (the game's world model of the gun it holds, as a dropped gun's): the pistol grip is right but the gun in the partner's hand is flat, without detail
- [x] (v0.7.0) a health bar under each partner's name tag (vr_tags.cpp): small, made of little segments like the game's own
      health bar, colour-coded the same way as the game's (its colours by how much is left); the partner's health
      sent with the tag's data (coop)

## Separate project: PC VR (user 2026-12-07, on hold)
- [x] (v0.6.5) (user 2026-12-11) the Builder builds the PC version too, once a PC version exists (a choice: Quest or PC)
- [x] (v0.6.5/v0.6.6) (user 2026-12-11) a Steam Frame version that plays co-op with Quest players: find what the Frame runs (its OS, CPU,
      OpenXR runtime, whether it takes an Android arm64 APK or needs a Linux arm64 build of the host), then the same
      co-op protocol (kProtocol) and xbe check on both so a Frame and a Quest can join each other; the name decided
      before it ships (BlackQuest is Quest-specific)
- [ ] Venture (the Quest emulator for PC VR): someone else is testing it; the user reports back. First test then: import
      the PC-built game APK with the game files, read its log (storage path, OpenXR extensions, controller bindings).
      The alternative: a native Windows OpenXR build (no emulation).
  - (2026-12-28) dropped: PCVR and the Steam Frame have their own builds since v0.6.5

## From the user's list (2026-12-14)
- [ ] (shipped v0.6.9, untested) co-op: the partner's gun 10 cm lower; distant gunfire and enemies hearing 3x as far
  - (2026-12-28) the "10 cm lower" replaced 2026-12-24 (every gun laid in the partner's hand); user on the far shots: "the gun sounds are great"; the hearing check is in TOTEST.md
- [x] (v0.7.0, by the hand) melee on every gun: only the hand's own movement, with sound and damage where it hits; the Walther's melee animation still plays and its off-hand arm freaks out
- [ ] ejection ports on the wrong side for guns modelled with the port on the left (dropped 2026-12-09, back on the user's list); shells out of the gun's own port
  - (2026-12-28) built: AK-47: HANDLE ON THE RIGHT is an option (off by default); the other guns' ports are on the right; cases leave each gun's own port
- [ ] on the headset: test the first-launch build, the rebuild after an update, the HD conversion
  - (2026-12-28) the update and rebuild passed on the Quest; this version's first build is in TOTEST.md
- [x] (built: coop_world.cpp sends every kind, hand grenades too; untested, TOTEST) co-op: grenades and rockets synced between players
- [x] (built 2026-12-21, run on two PC copies, not in a headset) Onslaught in co-op: player two gets mission 1's tags and friendly AI, and no wrist store; waves, game over and win shared
- [~] (2026-12-16 built twice; second: forced over any target, no rushes over the game's fight; not run) Onslaught AI: some enemies shoot, some don't; hearing and vision more aggressive, converging inside the perimeter, searching, shooting when they find the player(s)
  - (2026-12-28) overtaken: Onslaught's own enemy AI (v0.9.0)
- [x] (built 2026-12-22: streamed speech muted until wave 1; the line itself never started here, to confirm) Onslaught: mission 2's radio talk still plays (user 2026-12-16): not the triggers or streams; next, dump the start's clips (dev_dumpsound) for the user to pick the radio one (NOTES 2026-12-16)
- [x] (built 2026-12-04, vr_tags.cpp; its headset check is in TOTEST) co-op: teammate names in 3D
- [x] (done, user 2026-12-14) M249: lift the top cover by hand to reload; its right side
- [x] (built 2026-12-22: its rest held from the second draw on) magnum: the speed loader at the chest; a game animation still takes over the hands
- [x] (built 2026-12-16, not run: onslaught.cpp "anywhere") Onslaught at a random place on any level: a 100 m invisible wall (smaller on small levels), enemies spawn outside and hunt inward
- [x] (v0.7.0, confirmed by the user 2026-12-16) binaural 3D audio (the TimeSplitters 2 repo; scope it first)
- [x] (v0.7.0, Naszran Town's squad mate) co-op: the same partner body on every level: level 3's co-op body everywhere
- [x] (v0.7.0, PCVR) PCVR / Steam Frame: update from inside VR: the game checks GitHub at launch, and on yes runs the Builder headless (a --build CLI with a desktop target, the tools kept from the first run), shows its progress on the VR panel, then restarts into the new exe; the Builder only run by hand once per device (the Quest already works this way)
- [x] (built 2026-12-22, protocol 20; not in headsets) (user 2026-12-16, big) co-op: shared enemy ownership: each enemy run by the copy of the player nearest it (its AI,
      move, shots sent to all; a puppet elsewhere, as the joining copy's are now), handed over by the host when another
      player is clearly closer (a margin against flipping), its AI state carried over (alert, target, cover, reload);
      every copy puts the partners' bodies in its enemies' squad slots (only the host's does now); hits go to the
      owner, the host settles kills, spawns, waves and level scripts. A new co-op protocol. Smaller step first: the
      partners' positions sent more often with prediction, the host still the only one simulating

## Onslaught's own enemy AI (user 2026-12-22; ons_ai.cpp)
- [~] Stages 1 to 4 (rifleman, squads, the special enemies, difficulty and grenades) and learning over the waves: built, tested
  on the PC on missions 0, 3 and 5 and in co-op; wait for the user's fight in the headset
  - (2026-12-28) shipped in v0.9.0; user 2026-12-23: "fantastically difficult... so much better"
- [~] The player's patterns learned and countered, decisions by worth, guns by the wave (user 2026-12-22): built, tested on the PC
  - (2026-12-28) shipped in v0.9.0; same verdict
- [~] Quicker sight, reflexes (ducks, moves when unwatched, runs from grenades), the player's shadow each 5th wave (user 2026-12-22): built, tested on the PC
  - (2026-12-28) shipped in v0.9.0; same verdict
- [ ] The Quest's speed with it on: not measured (the PC: 3-10 us an enemy a frame)
  - (2026-12-28) measured: about 70 fps through wave 5 (2026-12-23), 71.5 in waves 1-2 (2026-12-24); 10 or more enemies is in TOTEST.md

## From the user's list (2026-12-23)
- [x] wrist hud, reticle, stopping hints, objective text, the magazine well, the HD pack's picker (built; TOTEST)
- [x] Quest speed (user 2026-12-23 "smooth as butter and pretty"): eye-shaped targets, small glow targets, clears as load ops, fewer passes, the right eye's draws
      from the left's, a governor by measured times (built, seen in the simulator; NOTES "The Quest's leaner frame"); measured 2026-12-23: 50 -> 72 fps
- [x] Quest speed: DONT_CARE stores measured, no gain, removed; the headset's own sharpening is in VR GRAPHICS, 0.1 ms (2026-12-23)
- [ ] Quest speed, big: multiview, both eyes in one pass (the right eye's cpu is mostly saved already; the gpu's vertex work would halve)
  - (2026-12-28) done: on by default since 2026-12-27, 68 -> 72 fps

## Seen during the lighting work (2026-12-23)
- [x] the gun arm turned black on the game's muzzle flash frames: fixed 2026-12-23 (NOTES)
- [x] weapons::SuppressorHeld read 4 bytes of a one-byte flag: fixed 2026-12-23 (NOTES)

## From the user's list (2026-12-26)
- [~] MSAA on PCVR and Steam Frame (built 2026-12-26, NOTES; simulator only, wait for the user's headset): 2X / 4X in VR GRAPHICS, ANTI-ALIASING
  - (2026-12-28) built; its checks are in TOTEST.md (PCVR)
- [ ] MSAA on the Quest (big, report: MSAA.md): after multiview and fewer scene passes, 2X first, off by default until measured
  - (2026-12-28) done 2026-12-27: samples in the world's drawing alone; 2X the default on Quest 3 and 3S (user: "Yes, make it default")

## From the user's blackVR session on the Quest 3 (2026-12-26; report: BLACKVR_REPORT.md)
- [x] (built 2026-12-26) screen shake off by default everywhere, an option to turn it back on; NO RECOIL as an option
- [~] Quest: both eyes in one pass: on by default (user 2026-12-27: looked great; 68 -> 72 fps at 85%). MSAA there costs too much (2X 57 fps, 4X 45; blackVR 58 at 4X itself): stays off
  - (2026-12-28) done: on by default, user 2026-12-27: looked great; MSAA made cheap since
- [x] (built 2026-12-26) small to medium: the pause menu alone on a big screen with darkness round it, as the main menu looks, not over the frozen level
- Not to copy (user): guns snapping to the off hand (sat too low), stopping to switch guns, left-hand-only grenades, the big hitbox at walls,
  no tactical reload on the AK

## Still open on 2026-12-28, as first written

Now 21 in TODO.md:
- [ ] pause/resume on headset removal, flat build (user, when convenient)

Now 21 in TODO.md:
- [ ] headset off/on resume (untested: proximity sensor off in dev mode)

Now 27 in TODO.md:
- [ ] world scale (units per metre), render scale option

Now 12 in TODO.md:
- [ ] locomotion relative to the off hand (option), real crouch done in Phase 2

Now 28 in TODO.md:
- [ ] sim step 1/72 or pose-only re-render when the sim drops a frame

Now 17 in TODO.md:
- [ ] cutscene cameras on the theater screen

Now 16 in TODO.md:
- [ ] left-handed option

Now 12 in TODO.md:
- [ ] locomotion: head- or hand-relative, movement hand swappable (left-handed), comfort vignette when moving

Now 25 in TODO.md:
- [ ] HUD editor in the headset: scale, distance, and a wrist or on-gun ammo count (Phase 7)

Now 13 in TODO.md:
- [ ] performance first: reviews of Quest ports punish frame drops more than anything (Black's explosions and
      particles are the worst case); render scale and effect options in VR Settings, measured per level

Now 26 in TODO.md:
- [ ] avoid "press A to interact" where a hand can do it (pickups by grabbing the weapon itself, doors)

Now 11 in TODO.md:
- [ ] a round flying out of the port when racked loaded (a shell/round model to throw: find the game's casing)

Now 16 in TODO.md:
- [ ] left-handed play: the gun in the left hand, the arms and grips mirrored, the shoulder switch, sticks and melee

Now 5 in TODO.md:
  - [ ] co-op Onslaught's end page: Quit (and the host's restart for a player who quit) the same on every copy

Now 29 in TODO.md:
- [ ] dump gaps (the converter's coverage report will show which matter):
      - P8 textures not drawn in the first ~2 min of a mission: the scan skips P8 (its palette is only known when
        drawn), so those come only from the draw-time dump
      - anything loaded later in a mission (mid-level streaming, if any; the run idled at each mission's start)
      - films and render targets are skipped on purpose (rewritten each frame)
      - to fill them: the user plays with DUMP TEXTURES on; new hashes append to the same index

Now 29 in TODO.md:
- [ ] the loader's KTX2 has no supercompression (zstd): the converter writes plain ASTC

Now 29 in TODO.md:
- [ ] (user 2026-11-26: later; HD isn't needed for co-op, each headset draws its own) automate HD for other players:
      tools/upscale_list.txt (hash -> x4plus / anime / skip, from the user's sorted 464) so a player's Builder
      upscales the same set from their own dump; better, the textures read from the disc image on the PC (how the
      game stores them, and whether those bytes hash as in memory), so no dump or play-through is needed

Now 10 in TODO.md:
- [ ] footsteps in co-op (idea from Peterson047/BLACK-XBEMultiplayer, binary only, no source or licence: the idea,
      not code): a partner's steps heard in 3D from the game's own step sounds, walking and running, silent crouched

Now 9 in TODO.md:
- [ ] health packs shared in co-op, every mode (user 2026-11-27): with a stored health pack, the left hand reached
      out to a partner (within 10-20 cm of their body) and the health pack button (right stick down) gives it to them
      (a co-op event, as a magazine is handed over); otherwise it heals you as now

Now 23 in TODO.md:
- [ ] the window's size (user 2026-12-01: a button hidden until maximized): now grows to fit, or opens maximized
      when it can't (MainForm Load): the user's look on the laptop

Now 22 in TODO.md:
- [ ] check it hid nothing else (hit markers, the grenade warning?) in a real fight

Now 29 in TODO.md:
- [ ] the Builder's upscaled textures (textures_upscaled) on the headset: not made there (needs the upscaler)

Now 18 in TODO.md:
- [~] (2026-12-26: Quest joined to a PC host, both logs: pellets, spread, damage and pump alike; the flinch and the throw weren't, fixed, NOTES; the user to say if that was it) co-op: the shotgun behaves differently for the guest

Now 2 in TODO.md:
- [ ] co-op: the AK's 20% harder hits (cheats.cpp kAkDamage) are the host's player's only, a guest's AK lacks them (read in the code 2026-12-26, not measured)

Now 15 in TODO.md:
- [ ] (user 2026-12-17, big) updated lighting (explosions lit 2026-12-17, user: looks good; screen-space sun and moon light, shadows and AO done 2026-12-17 (PCVR); built 2026-12-23, PC simulator only: the sky's light per level, explosions and muzzle flashes in the pass, half to third size by the gpu's own time; next, not started: lamps and fires as real lights (the on/off setting done 2026-12-20: VR GRAPHICS, LIGHTING); bulbs are props but not marked as lights): light sources (lamps, fires, muzzle flashes) and explosions give off real light and cast shadows; ideas from the TimeSplitters 2 VR repo; frame rate first on Quest

Now 19 in TODO.md:
- [ ] a VR-only multiplayer mode

Now 17 in TODO.md:
- [ ] the update room (design: UPDATE_ROOM.md, the interrogation room, also the cutscene theater and the game's menus on its CRT, zoomed in): while an update builds (PCVR, Steam Frame, Quest), the player sits in a 3D room styled after the game's look but made of our own models and textures, no game assets (the game isn't built yet), with the panel showing the progress bar, the current step and the release's What's Changed list

Now 24 in TODO.md:
- [ ] Quest: the G3-like gun's folding stock ends look ragged in a headset picture (mission 8, 2026-12-23): too near the eye, or a real gap?

Now 13 in TODO.md:
- [~] Quest: the 2 ms to blackVR: icons' picture only when it changes: 0.4 ms measured 2026-12-27 (NOTES). Left: the world's own drawing (7.5 of 12.7 ms) and the copy to the eyes (1.8 ms)

Now 1 in TODO.md:
- [ ] small: a little buzz in the hand when a melee lands (ours has none)

Now 3 in TODO.md:
- [ ] small: RENDER RESOLUTION's 100% is 2208 rows an eye on the Quest 3, blackVR's 100% is the headset's own 1760: make ours mean the same

Now 4 in TODO.md:
- [ ] small: first run sets the resolution by headset: Quest 3 / 3S 100% (the new meaning), Quest 2 today's default. After the one-pass work is measured

Now 8 in TODO.md:
- [ ] medium: OPTIONS sorted: GRAPHICS, CONTROLS, COMFORT, GAMEPLAY, GENERAL; no VR SETTINGS page; each setting in one place

Now 7 in TODO.md:
- [ ] small to medium: pistol slides taken wherever the fingers touch them, whatever the hand's angle (blackVR's boxes); our own holds still drawn (user 2026-12-18)

Now 14 in TODO.md:
- [ ] big: a full body (torso, legs, feet) under the player, by the headset's body tracking where it has it; then the belt's icons go: the
      magazines drawn on the body stay, the grenade is drawn where it's taken from
