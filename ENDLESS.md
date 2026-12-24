# Endless mode (ONSLAUGHT, renamed by the user 2026-12-09)

A replayable survival mode on the campaign's maps, its own project inside BlackQuest (user, 2026-11-24; made a
project of its own 2026-11-27). Add ideas under **Ideas** as they come; once one is agreed it moves into **Design**,
and the work goes into **Plan**. It comes after co-op (Phase 9) is solid.

## Ideas (the user's, as given)

- (2026-11-24) Replayability: mission 1's map first, started by a hidden switch in the level or a front-end entry.
- (2026-11-24) 3 lives a player; over when every player is out (each player's own count, a spectate while out).
- (2026-11-24) Waves of enemies at random spawn points, more each wave; the next wave when the last enemy dies.
- (2026-11-24) Random weapon pickups at random points, better weapons as the waves go (a tier table by wave).
- (2026-11-27) For each level: remove the cinematics, triggered events and encounters (an empty map to fill).
- (2026-11-27) An in-game tool to mark where enemies spawn, where weapons spawn and where health packs spawn.
- (2026-11-27) Players spawn, and respawn, at the level's start.
- (2026-11-27) Random weapons and random enemies spawn, more as the waves go on.
- (2026-11-27) Text on screen: game start, each wave, a life counter, and so on.
- (2026-11-27) Co-op: health packs shared. Reach your hand out to your buddy and press the health pack button
  (right stick down): the pack goes to them.

- (2026-12-09) Its name: **Onslaught** (not Firefight: Halo's; not zombies, just waves of enemies). Chosen from the
  front end: after picking a map, STANDARD MISSION or ONSLAUGHT; in co-op the mission reads "Veblensk City Street
  (Onslaught)" (TODO.md Phase 7, the front end plan).

- (2026-12-10) Smarter enemies than the campaign's: they search for the player (where last seen, not straight at
  them), find cover and use it (crouch behind it, lean out to shoot, move cover to cover), and play differently from
  the campaign.

## Design (to agree)

- **Levels**: each campaign level as an arena. Its scripted content off: cinematics, trigger volumes (the type 11
  triggers coop_control.cpp lists), placed encounters and their spawners, objectives and the mission's flow (fail /
  complete requests, coop_world.cpp's in-level state). Doors the script opens stay as they are when the level loads.
- **Spawn markers** (the editor): in a level, a mode from the VR settings panel (EDIT ENDLESS SPAWNS). Point the
  laser at the floor and pull the trigger to place a marker of the selected kind (enemy, weapon, health pack);
  grip on a marker to move it, B to delete it. Markers drawn as coloured posts in the world. Saved per level in the
  app's folder (endless_<level>.toml: kind, position, facing), so a player's own layouts survive updates; shipped
  defaults for each level can come later.
- **Players**: spawn and respawn at the level's start (where the mission begins), not a checkpoint reload. A life
  counter per player; out of lives, spectate (the co-op down player's view) until the next wave or the game ends.
- **Waves**: wave N spawns more enemies (a count curve) of tougher kinds (a table by wave) at random enemy markers,
  out of the players' sight where possible; the next wave when the last enemy dies, after a short break.
- **Pickups**: each wave, random weapons from a tier table (pistols early, rifles, then launchers) at random weapon
  markers; health packs at the health markers, a few per wave.
- **On screen** (the game's own message box and HUD): GAME START, WAVE N, WAVE CLEARED, lives left, enemies left,
  GAME OVER with the wave reached.
- **Co-op health** (every mode, not only endless: TODO.md Phase 9): with a stored health pack, the right stick down while the left hand is reached out within
  10-20 cm of a partner's body gives them the pack (a co-op event, as magazines are handed over: weapons::AddMagazines'
  path); otherwise it heals you as now.

## Needs from the code (research)

- The game's enemy spawn: its actor/spawn function, the kinds (the friendly soldiers' and enemies' models and AI
  types), and how a spawned enemy is given a weapon and woken.
- The pickup spawn for weapons and health packs (the level's placed pickups: NOTES "suppressor pickup hunt" found
  their records and the take step).
- The player's death and respawn without a checkpoint reload (coop_life.cpp already holds a death; the down/revive
  path may serve).
- Turning off a level's scripted content: its trigger list, cinematics (the film player and in-engine cutscenes),
  placed encounters.
- A HUD counter (lives, wave): the hud's message box (0x12B800) or our own text on the hud plane.

### Found (2026-12-09, on mission 1; how each was found is in NOTES "Onslaught (waves mode) on mission 1")

- **Spawners** (the logic manager *0x2D45D0: arrays +0x78/+0x7C, counts u16 +0x18/+0x1A). A spawner: +0x08 its name
  (the name of every character it makes), +0x18 its descriptor ([+0] the kind, 0-9), +0x24 its last character, +0x28
  on (the script sets it), +0x2C spawns left (-1 endless), +0x30/+0x34 its timer and interval, +0x40/+0x44 a weapon
  name over the descriptor's own (0: the descriptor's +0x20/+0x24). Its tick 0x1B3070 (eax it) spawns through
  0x1B3030 (esi it; al made, the character at +0x24) -> 0x1B2BC0, which jumps by the kind (table 0x1B2D00): 0-2 the
  squad mates CAE TOM MAT (types 0x1F 0x1E 0x1D), 3-9 the enemy classes REG SOL SHK LRG SHD COM ELT (types 0x24-0x2A,
  0x1B2970 ... 0x1B2750, each through 0x1B2640 -> 0x1AF880 with its type; the type names at 0x288A10).
- **Which classes each level carries** (their packed names in Levels\Level_NN\stg_0001\StLevel.bin): level 0 SOL,
  LRG; 1 REG SOL SHK LRG; 3 SOL SHK LRG; 4 SHD COM; 5 SOL LRG COM; 6 SOL ELT; 7 SHK ELT; 8 SHK SHD COM ELT. So
  mission 1 has two enemy classes. Another level's class (the shotgun heavies SHK, the riot shields SHD) would need
  its type definition, model, textures and animations loaded from that level's StLevel.bin into level 0's
  resources, as weapons.cpp loads another level's Guns.bin for world models: not done; a type not in the level's
  resources makes 0x1AF880 fail (MakeBody's check, coop_npcs.cpp). Stand-ins: the two classes with other guns
  (through +0x40/+0x44) and more health.
- **Waking an enemy**: 0x1BE350 (eax the character; a level, ret 4) raises its AI's alert ([controller+0x648]+0x60)
  to the level; the game's hits use 2-4. Nothing else sends a spawned enemy to the player (unverified that it does).
- **Any gun in any level** already works (weapons.cpp: every level's table holds all 17; the bank from another
  level's folder, the world model from another level's Guns.bin): the prize's guns are the ones mission 1 lacks.
- **The player's death and respawn**: coop_life.cpp's hold (0x1BD360, 0x1C6410, 0x1F45C0) and Revive, then the
  player put at the start (feet +0xA0, world+0x1C0, the controller's yaw world+0x520+0x18).
- **The script off**: the logic tick's trigger lists (mgr +0x48/+0x4C, counts u16 +0/+2), each tested through its
  vtable's +0x48 when armed (+0x11C); objective actions 0x1C2290; level complete 0x1F45B0.
- **The caption**: strings by id through 0x1F3A80 (prompts.cpp): "4 days earlier" 0x13578A67, "veblensk city
  street" 0xCF4A7AD1, "07:36hrs" 0x3B12312A, "new primary objective" 0x2A4A8C90, "find the shotgun" 0x06DD643B.
- **Night**: the game has no time of day; a level's look is its textures, prelit colours, fog and the trigger zones
  of types 31/32 (world+0x5C90/0x5C98). The full screen colour filter ([0x2D1990]+0x830A0, modes' colours at
  0x2AD690, run by 0x15E260) is the damage/low health tint and fights them. Night is the renderer's: every world and
  gun draw's colour darkened and turned moonlit in its pixel shader (vulkan.cpp, DrawConstants ext.z/w), additive
  draws (flashes, fire, explosions, tracers) left bright, the hud untouched.
- **Caps**: the pool's living list holds 16 (0x1E6860 culls one to make room), the AI's behaviour slots 16
  ([0x2D1988]+0x22C48+0x7C); Onslaught keeps at most 10 alive at once and 2 slots free.

## Plan

- [x] (2026-12-09, built, not run) Onslaught on mission 1 (src/game/onslaught.cpp): the user chose the level's own
  start, loadout, pickups and spawners (no marker editor), random spawners per enemy, night, the caption, waves with
  stand-ins, a prize every 3 waves on the wrist card, 3 lives. Switched on by onslaught::SetRequested (the front end,
  to wire) or dev_onslaught.
- [ ] Headset run: enemies' way to the player, the spawners' places, night's strength, the prize, respawn.
- [ ] The front end's choice and co-op's label; the joining copy told; the waves shared in co-op.
- [x] (built 2026-12-21) Other missions' enemy classes loaded into level 0 (research above).
- [ ] More maps; the waves' pickups.
- [ ] (2026-12-10) Onslaught's own AI (onslaught.cpp Think, behind dev_onslaught_ai): roles, search, cover, flank,
  rush are written and enemies now move where it sends them (NOTES, 2026-12-10 "Moving an enemy, solved"); next:
  tune it in play (on by default since 2026-12-10).
