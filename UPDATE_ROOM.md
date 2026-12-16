# The interrogation room (update room and cutscene theater)

The user's idea (2026-12-14). One 3D room serves two purposes: the player sits in it while an update builds, and the
game's cutscenes play there. It is styled after the interrogation room from the game's cutscenes, but every model,
texture and sound is our own: no game assets, because the update room has to work before the game is built.

## The room
- Mostly dark. One overhead lamp lights only the table, with a ceiling fan turning above it; its blades' shadows
  sweep across the table.
- The table: an ashtray full of butts with a lit cigarette (a thin smoke ribbon), documents scattered all over it, a
  tape recorder, chains and handcuffs.
- An empty chair across from the player.
- A door that is only bars, with a sickly orange glow beyond it.
- A CRT television on a rolling TV cart beside the table.

## The CRT
- During an update it shows the progress bar, the current step (e.g. "Recompiling 23 of 64"), a time estimate from
  the last build on that device, and the release's What's Changed list, scrolled slowly or paged with the stick.
- During the game it is the cutscene theater (TODO: "cutscene cameras on the theater screen"): the game's FMV plays on
  the CRT instead of a flat panel floating in space. A CRT look (scanlines, slight curve, glow) is optional.

## Ideas for later
- The tape recorder's reels turn while the build runs, and stop when it's done.
- The fan's hum, a faint electrical buzz from the lamp, distant muffled sounds beyond the door.
- The cigarette burns down over the build's length (a progress hint).
- Done: the CRT says "READY", the lamp flickers, and the room fades into the game.
- The same room for the Quest's on-headset build, PCVR and Steam Frame.
- Seated by default; the chair's height follows the player's real height.

## Feasibility
Possible: a small static scene (a few low-poly models, baked lighting with one dynamic lamp) drawn by our own
renderer before the game runs. The Quest needs it to stay light (72 fps): baked textures, one shadow at most. The
models have to be made (by hand or by a modelling tool) and shipped in the repo, under its own licence.

## Reminder (before starting this)
The user will put together a video of all the game's cutscenes. Take stills from it of the interrogation room and the
table (layout, props, lighting, colours) as the reference to model from. Ask the user for the video before any modelling.
The stills are reference only: they stay out of git and are never shipped.

## The game's menus in the room too (user 2026-12-15)
The front end and its menus also live in the interrogation room: the menu is shown on the CRT, and the view is zoomed
into the screen while it's in use (pulled back to the room when idle or between pages). One room then holds the
menus, the cutscenes and the update screen.

## The user's design (2026-12-15) and the prototype
Prototype (WebXR, three.js, PCVR through Edge and SteamVR): `S:\BlackQuest\out\room` (gitignored; `start.bat`; all
numbers in room.js's CONFIG). The user's design, as built there:
- Barren concrete floor, cinder-block walls, harsh light from a bare bulb in a round ceiling lamp.
- The fan high up in an open duct over the table, turning as in the cutscenes: 3 blades, a blade every 2.07 s
  (measured from the fan shots' light), 9.7 RPM; the duct's own light throws the blades' shadows on the table.
- A metal table. On it: stills from the cutscenes as photos and dossier pages, overlapping; right (the player's
  view): an ashtray, a lit cigarette smoking, butts and ash in and around it; far left: the voice recorder, papers
  under and around it; in front: small chains and handcuffs.
- Across the table an empty chair, beyond it a dark door with a small barred window, a sickly orange glow behind.
- Smoke in the air. Right of the opposite chair a TV cart (CRT, VCR) showing the cutscenes, the sound from the TV.
- The menu on the folder's left page; the folder lifts toward the player when pointed at; CO-OP shows its page on
  the right; otherwise the right shows TOP SECRET EYES ONLY with stamps (our own lettering; the user's folder photo
  is licensed: reference only). The game's opening credits skipped.
- Prototype only: the CRT is selectable to play a cutscene clip; the room darkens to the screen's light.
- In the game: the stills, the clip and the fan's timing come from the player's own disc at build time (the build
  step), never shipped.
- (user 2026-12-15) The folder lies flat until picked up; then its right page turns toward the player. While a
  cutscene plays nothing works but skipping it. The prototype lets the player stop it and go back; **in the game,
  once a game starts there is no going back**: its cutscene plays on the TV (or is skipped) and the level loads.
- Sounds: the fan from the cutscenes' 8:39-8:40, looped slow and quiet overhead; the bulb's buzz and the room's hum
  (the user's lightsound.mp3); the menu music only while the folder is picked up; the TV's own sound.
- The door: a grey steel cell door in a wide concrete frame, a barred window high in the middle, a lever handle and
  keyhole plate on the left, three hinges on the right (the user's reference, modelled, not copied).
