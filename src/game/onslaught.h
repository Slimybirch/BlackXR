#pragma once
// Onslaught (ENDLESS.md, renamed 2026-12-09): waves of enemies on mission 1's map (Veblensk City Street, level 0)
// at night. The level's own start, loadout and weapon pickups; its triggers, objectives, spawner ticks and level
// complete off; enemies made by the level's own spawners, picked at random; 3 lives, a prize every 3 waves.
// In co-op the host runs the waves (its enemies reach the partner through coop_npcs.cpp's sync). Game thread unless
// said otherwise.
#include <cstdint>
#include <string>

#include "kernel/kernel.h"

namespace onslaught {

// the front end (another session wires it): the next load of mission 1 is onslaught's. Also on with the dev
// marker dev_onslaught in the app's folder. Any thread
void SetRequested(bool on);
bool Requested();
void SetRange();            // the next load is the shooting range's (range.h): on range::Level(), no waves
bool Available(int level);  // the levels it runs on: all (level 0 its own, the rest "anywhere": an arena in a wall)
bool Active();              // requested and that level loaded: any thread
void Status(int& wave, int& left, int& lives, bool& over);  // for co-op's state (coop.cpp): any thread
void Status2(int& score, int& kills);                       // and the team's score and kills
uint8_t OverBits();                 // the state's ons_over: 1 over, 2 won, 4 a joining copy's shop is open
// an enemy of kind `kind` (kKinds) made by spawner s: its class and gun in the spawner's place for the one call; kind -1
// as the spawner is. Both copies make theirs through it: the host's waves, the joining copy's puppets
bool SpawnAs(X86Context& ctx, uint32_t s, int kind);
int KindOf(uint32_t ch);            // the kind of one of the waves' enemies here, -1 none

// hooks in existing wrappers
bool BlockSpawners();               // coop_npcs.cpp 0x1B3070: the level's spawners make nothing of their own
bool BlockScript();                 // coop_world.cpp 0x1C2290 (objective actions), 0x1F45B0 (level complete)
bool NoAllies();                    // 0x1B2BC0: no squad mates made (dev_onslaught_allies keeps them)
bool HoldDeath();                   // coop_life.cpp: no mission failed (the last life's death: the results screen)
bool Finishing();
uint32_t SeenTarget(uint32_t ch);  // coop_npcs.cpp 0x1AD440: an enemy in its burst: the player it sees (this copy's or a partner's body), else 0
void OnDeath(uint32_t ch, uint32_t by, uint32_t from);  // coop_world.cpp 0x205C60: a death, its killer and caller
void KillScored(uint32_t flags);    // 0x1FF640 (the kill's score): its flags, 0x20 a head shot
std::string DevCommand(X86Context& ctx, const std::string& what, const std::string& arg);  // ctl "onslaught ..."
void BeforeLogic(X86Context& ctx, uint32_t mgr);     // coop_world.cpp 0x1E7FF0 before the game: the level's triggers disarmed
void Tick(X86Context& ctx);         // and after it: the waves, lives, prizes
void LevelReset();                  // coop_world.cpp LevelReset: a level (re)loads
int Section();          // onslaught's section, 1-3 (vr_coop.cpp's SECTION row): the level's units stepped on to
void SetSection(int s);
void LearnUnits(int level, int count);  // its count, seen as it loads
bool SectionShut(int level, int s);  // a section with no outdoor start (left out of the picker)
int SectionCount(int level);  // the level's sections (units) once it was loaded here, 0 not known yet
int Look();  // the time of day picked for this level: 0 night, 1 an overcast morning, 2 mid afternoon
uint32_t Text(uint32_t id, uint32_t original);  // prompts.cpp 0x1F3A80: onslaught's words (the caption, the loading
                                                // screen's, the end page), 0 none; original the game's text

}  // namespace onslaught

namespace game {
float OnslaughtNight();       // vulkan.cpp, render thread: the world's light at night (0: not night)
float OnslaughtNightTint();   // how far toward the moonlit colour
bool OnslaughtCardWanted();   // vr_totest.cpp, render thread: the prize card is up
void OnslaughtCardUi();       // in the card's imgui frame
std::string OnslaughtTip();   // the wrist strip's line: wave, enemies, lives (empty: none)
bool OnslaughtScoreWanted();  // render thread: the hud's score strip is up
void OnslaughtScoreLine(std::string& score, std::string& award);  // its line, and the last award (empty: none)
bool OnslaughtGameFont();     // ons_hud.cpp: the banks are in the game's fonts (the strips stand down, the dollar shows)
bool OnslaughtCash();         // this copy has cash (not a joining co-op one)
int OnslaughtLives();         // render thread: the lives left for the hud's strip under the health (-1: none)
}  // namespace game
