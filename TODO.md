# TODO

What is open, sorted by size. Done and dropped items, word for word, are in TODO_DONE.md. What waits for a check in the
headset is in TOTEST.md. Onslaught's ideas are in ENDLESS.md.

## Small

1. [x] (built 2026-12-30, to test) A small buzz in the hand when a melee lands (ours has none).
2. [ ] A guest's AK-47 gets the same 20% harder hits as the host's (cheats.cpp kAkDamage; only the host's own player
   has it).
3. [ ] RENDER RESOLUTION: make 100% the headset's own size (1760 rows on the Quest 3, as blackVR's; ours is 2208).
4. [ ] First run sets the resolution by headset: Quest 3 and 3S 100% (the new meaning), Quest 2 today's default. After
   the one above.
5. [ ] Co-op Onslaught's end page: Quit does the same on every copy. Restart already does. Check first.
6. [ ] Mission 2's silencer hint ("Grip the end of the barrel...") failed on the Quest's checklist, and no fix is on
   record. Check: see what it does now.

## Medium

7. [x] (built 2026-12-30, to test) Pistol slides taken wherever the fingers touch them, whatever the hand's angle (blackVR's boxes); our own holds
   still drawn.
8. [ ] OPTIONS sorted into GRAPHICS, CONTROLS, COMFORT, GAMEPLAY and GENERAL: no VR SETTINGS page, each setting in one
   place.
9. [ ] Co-op: share a health pack. Left hand within 10-20 cm of a partner plus the health pack button gives it to
   them; otherwise it heals you.
10. [ ] Co-op: hear a partner's footsteps in 3D from the game's own step sounds; walking and running, silent when
   crouched.
11. [x] (built 2026-12-30, to test) Racking a loaded gun throws a real round out of the port (the round is counted, nothing is seen to fly).
12. [ ] Walking by the off hand's direction as an option, besides the head's.

## Big

13. [ ] Quest picture and speed: a first round is in v0.11.0 (71.7 fps, resolution 78% on average). Next: hold it higher.
   What costs most: the world's drawing (about 8.5 of 11.6 ms). A Quest 2 and 3S were never measured.
14. [ ] Your own full body with IK (torso, legs, feet; asked again 2026-12-28), from body tracking where the headset has it. Then the belt icons go:
   the chest magazines stay, the grenade is drawn where you take it.
15. [ ] PCVR lighting: lamps and fires as real lights with shadows. The game doesn't mark its bulbs as lights. Sun,
   moon, blasts and muzzle flashes are done; Quest only if nearly free.
16. [ ] Left-handed play: the gun in the left hand; arms, grips, shoulder switch, sticks and melee mirrored.
17. [ ] The update room (UPDATE_ROOM.md): a 3D room to sit in while an update builds, with the menus and films on its
   TV. Works in a test copy on the PC (worktree room), not merged; PCVR first, then Quest.

## Waiting on the user

18. [ ] Co-op shotgun: does the guest's now flinch and throw enemies as the host's does (fixed 2026-12-26)? Say if
   that was it.
19. [ ] A VR-only multiplayer mode: you dropped it on 2026-12-04, then listed it again on 2026-12-14. Still wanted?
20. [ ] The update room: try it on PCVR (dist-room\Play room test.bat in the room worktree) and say when it ships.
21. [ ] Take the headset off and put it back on in play: does the game pause and come back?
22. [ ] Does RETICLE ON hide anything else in a real fight, such as hit markers or the grenade warning?
23. [ ] The Builder's window on your laptop: every button in sight without maximizing?
24. [ ] Mission 8, Quest: the folding stock of the G3-like gun had ragged ends (seen 2026-12-23; the G36C's was remade
   the day after). Still there?

## Later, ideas

25. [ ] HUD editor in the headset: size and distance (ammo on the wrist and gun is done).
26. [ ] Doors opened by hand instead of a button.
27. [ ] World scale setting.
28. [ ] A late game frame redrawn from the new head pose, so a drop shows less.
29. [ ] HD textures: the 275 upscaled ones for other players too, made by the Builder or on the headset (they need the
   upscaler); fill the dump's gaps; smaller files (zstd).

30. [ ] Onslaught stage 3 (.claude/onslaught-research/PLAN.md): objectives and the rest. Stages 1, 2 and the buff cards are built (2026-12-29),
   waiting for their test. The user decides what goes in.

## Decided against (don't build again)

- Ammo given to partners: ammo is easy to find (the chest magazine handover that was built stays). More Onslaught maps and
  wave pickups: dropped.
- Zoom when aiming in: the guns' sights don't work; scopes are lenses instead.
- The guns' left-side ports: the game's charm. The AK's right-side handle is only an option.
- Our own silencer model, icon and twist: the game's silencer and its animation are used. blackVR's silencer without
  the animation, its two-handed pistol and slide holds, and the SPAS's stock on the shoulder were tried and taken out.
- A remodelled M249 receiver.
- From blackVR: guns snapping to the off hand (sat too low), stopping to switch guns, left-hand-only grenades, the big
  hitbox at walls, no tactical reload on the AK.
- The interrogation room in the normal build until the user says so. Texts that stop the game in play. Screen shake on
  by default.
- The co-op and name window gone from the menus: it's needed to type, copy and paste a code.
- Quest speed, tried with no gain or worse: foveation (45 fps against 55-59), eyes drawn in turns (flicker, under 1 fps),
  not storing depth. The PCVR lighting pass stays off the Quest.
