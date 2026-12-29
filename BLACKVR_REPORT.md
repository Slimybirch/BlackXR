# blackVR on the Quest 3: what to take (2026-12-26)
From the user's session and blackVR's source (6e6f829, MIT, Daniele Pusceddu: credit what's taken).

| What the user liked | Ours today | To do | Size |
|---|---|---|---|
| Pause menu alone in the dark | The menu's plane over the frozen level | Send the paused frame to the theater screen, as the title's menus are | Built 2026-12-26 |
| Smooth, clear, quick head turns | Eyes drawn one after the other, about 11 big renderings a frame | One pass for both eyes, fewer passes, MSAA (agent) | Big |
| Resolution | 67% of the screen's 2208 rows = 1479 an eye | 100% to mean the headset's 1760 rows; chosen by headset | Small |
| No screen shake | On by default | Off by default, an option (agent) | Small |
| Simple menus | VR SETTINGS, CONTROLS, GRAPHICS, GENERAL | Sorted by subject | Medium |
| Melee buzz | None | 0.5 strength, 0.04 s in the hand that struck (theirs) | Small |
| Slide taken from different ways | A point on the slide to be near | The open hand's fingers touching anywhere on the slide take it (their `slides` boxes, src/vr/weapons.cpp), whatever the hand's angle; our own hold drawn | Small to medium |
| Full body | Arms only, elbows tracked | Torso, legs, step cycle, tracked where possible | Big |

## Pause menu
blackVR: with any menu page open its game isn't "immersive" (src/game/vr.cpp: `immersive = playing && page.empty()`), so the frame goes on a flat
3.2 x 1.8 m screen 2.5 m ahead with nothing round it (src/vr/openxr.cpp). Ours has that same screen for the title's menus: Present's `theater`
(native/vulkan.cpp) is taken only when no world was drawn; make it so while the pause page is up too. To settle: the frame behind the menu there
(the game's own, darkened), the laser pointer (works on both already), the cheats panel at its right, co-op (the game goes on behind the
menu), the hand back to play without a jump, hints and objectives pages.

## Resolution
RenderScale takes the percent of Desktop() (the Quest 3's panel, 2208 rows); blackVR's of the eye image the headset recommends (1680x1760). So
their 100% is our 80%, and our 100% shades 1.57 times theirs. Fights are at 11.7-12.3 ms gpu of 13.9 at our 70% (NOTES 2026-12-23): theirs' 100%
needs about 1.3 times the pixels of that. Hence after the one-pass work, or with dynamic resolution holding it down in fights.

## Full body
src/vr/body.h: the game's own character model; hips and torso under the head, two-bone knees, a step cycle by the distance walked, a lean from
Meta's body tracking where there is one, the head and neck shrunk away. We have the elbows from the same tracking. A PC headset without it
gets the worked-out body. On the Quest it's one more character drawn, both eyes.
