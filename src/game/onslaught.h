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

// each copy's own part of the co-op state (coop.cpp State): packed, on the wire: a change is a new protocol number
#pragma pack(push, 1)
struct Net {
    uint8_t card;               // the host's: the wave's card (kCards)
    uint8_t flags;              // 1 its quick reload's rounds are flying, 2 down, still to be got up, 4 BIG GAME's shot, 8 three of a suit,
                                // 16 its magazine is empty, 32 its GUARDIAN ANGEL is ready, 64 it has one in its sights (spot)
    uint8_t hp;                 // its health, percent + 1 (0 unknown)
    uint8_t box_on;             // the host's: the weapon box stands at box_at
    float box_at[3], box_yaw;
    uint8_t box_seq, box_state;  // this copy's turn at it: which, 0 none, 1 the lid in hand, 2 open with the gun in it
    uint8_t box_gun, box_lid;    // the gun (kBoxGuns), the lid 0 shut .. 255 open
    uint8_t took_seq;            // the partner's gun this copy took out: its turn, and whose
    uint32_t took;
    uint32_t help;               // the partner this one is getting up, 0 none
    uint8_t help_pct;
    uint64_t fx;                 // its cards on now (Buff), and their drawbacks from bit kDeckCards (Curse)
    uint8_t waves;               // the host's: the waves to win, 0 no end
    // the co-op cards' (ons_coop.inc). kills, earned, ff_sum and saved_seq only ever go up, round past their end
    uint64_t pairs;              // those it ate as a partner did: twice as strong
    uint8_t last, last_wave;     // the last good card it ate (+ 1), and after which wave
    uint8_t kills, saved_seq;    // its kills; its lives saved by an angel, and whose
    uint32_t saved_by;
    uint16_t earned, ff_sum;     // its pay; its harm to partners (FRIENDLY FIRE), thousandths of a full health
    uint32_t ff_who;             // and to whom
    float spot[3];               // SPOTTER: where the enemy in its sights stands
    uint32_t hot;                // the host's: who has the HOT POTATO
};
#pragma pack(pop)
void FillNet(Net& n);
bool BoxGun(int pickup);            // game thread: that pickup is the gun in the weapon box
bool LidHand(int hand);             // this hand has lifted the box's lid and not let go since: its grip takes no gun
// the buff cards (ons_cards.inc) and what each may cost
enum Buff { cArmor, cVest, cQuick, cKnuckles, cBounty, cStraight, cGhost, cMedic, cSoft, cRadar, cSilver, cOneShot, cStorm, cFrags, cLife, cGod,
            cVampire, cLast, cChain, cScav, cSlow, cBig, cPick, cHouse, cDead, cDual,
            // co-op's (user 2026-12-30, ons_coop.inc): dealt with a partner in the game
            cBuddy, cCross, cBlood, cTag, cSpot, cRescue, cAdren, cAngel, cJoint, cCopy, cSplit, kDeckCards };
enum Curse { uHeads, uGlass, uNoMedkits, uHalfPay, uLoud, uCrowd, uNoGrenades, uNoReticle,
             uButter, uOneGun, uBleeder, uTaxes, uBlind, uRecession, kCurses };
// the bad ones that go to the flap by themselves (user 2026-12-29), for one wave; as a card kDeckCards + Event
enum Event { eShadow, eGrenades, eAim, eRockets, eGunners, eLights, eHunter, eMartyrs, eSilent,
             eChained, eFriendly, eHot, eRadio, kEvents };
constexpr int kEventBit = kDeckCards + kCurses;  // (their bits; all 64 of them)
bool Shared(int bit);               // one that works on the enemies, on for any player: any thread
bool Fx(int buff);                  // the player's, on now; any thread
bool Cursed(int curse);
bool CharFx(uint32_t ch, int bit);  // a player's body with it on (Buff, or kDeckCards + Curse); game thread
bool EndPage();  // the run's end page is up or coming
float Frail();  // how much of the health the player really has: the hits are taken on that share, the hud shows it full
bool ShooterFx(uint32_t by, int bit);  // the bullet's, as TakeDamage has its attacker
float HitFactor(uint32_t by, uint32_t on = 0);  // and what its hits are times (on that one)
void Touched(uint32_t ch, int who);  // CROSSFIRE: hit by this player (0) or a partner (its slot + 1)
void FriendHit(int player, float worth);  // this player's bullet on a partner
bool MayShoot(uint32_t ch);  // FRIENDLY FIRE on, and that one a partner's body
float Angel();                      // GUARDIAN ANGEL: health lent for the hit, 0 none; AngelSaved: it was needed
void AngelSaved();
float FullHealth();                 // the player's, this run's
bool Adrenaline();                  // no round leaves the magazine; any thread
float Vest();                       // what the player's harm is times
float Armor();                      // BODY ARMOR's health left, on top of the player's
void ArmorTook(float harm);         // the player took this much, off the armor first
void MeleeHit(uint32_t ch);         // a joining copy: its own melee hit on one of the host's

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
int StartWaveAt();                  // the wave a run starts at: 1, or 5 where it's been passed (vr_coop.cpp's row)
void SetStartWave(int w);
bool PassedFive(int level, int section);
int KindOf(uint32_t ch);            // the kind of one of the waves' enemies here, -1 none

// hooks in existing wrappers
bool BlockSpawners();               // coop_npcs.cpp 0x1B3070: the level's spawners make nothing of their own
bool BlockScript();                 // coop_world.cpp 0x1C2290 (objective actions), 0x1F45B0 (level complete)
bool NoAllies();                    // 0x1B2BC0: no squad mates made (dev_onslaught_allies keeps them)
bool HoldDeath();                   // coop_life.cpp: no mission failed (the last life's death: the results screen)
bool Finishing();
uint32_t SeenTarget(uint32_t ch);  // coop_npcs.cpp 0x1AD440: an enemy in its burst: the player it sees (this copy's or a partner's body), else 0
void OnDeath(uint32_t ch, uint32_t by, uint32_t from, int part);  // coop_world.cpp 0x205C60: a death, its killer and caller, where it was hit
void MyHit(uint32_t ch, int part);          // a joining copy: its own bullet's hit on one of the host's
void Hurt(uint32_t by, float lost, bool killed);  // the player took harm
float Slow();                       // SLOW BLOOD: the game's speed, times; any thread
bool MayTarget(uint32_t ch, uint32_t player);  // the BOUNTY HUNTER sees only who drew it
bool Hunts(uint32_t ch);
void Flash(uint32_t by);            // a gun's flash (LIGHTS OUT), 0 the player's; and SILENT NIGHT's shot
void Say(const char* text);         // a hint, now (not twice in 3 s)
bool Boom();                        // CHAIN REACTION's blast is on: no harm to the players
int DropRounds(int& type, int rounds);  // weapons.cpp 0x1E0EB0: what a dead enemy leaves (type may change)
void KillScored(uint32_t flags);    // 0x1FF640 (the kill's score): its flags, 0x20 a head shot
std::string DevCommand(X86Context& ctx, const std::string& what, const std::string& arg);  // ctl "onslaught ..."
void BeforeLogic(X86Context& ctx, uint32_t mgr);     // coop_world.cpp 0x1E7FF0 before the game: the level's triggers disarmed
void Tick(X86Context& ctx);         // and after it: the waves, lives, prizes
void LevelReset();                  // coop_world.cpp LevelReset: a level (re)loads
int Section();          // onslaught's section (vr_coop.cpp's ARENA row): the level's units stepped on to
void SetSection(int s);
const char* ArenaName(int level, int section);        // a section worth a fight: its name; nullptr: not one
struct ArenaSpot { int level, section; const char* name; const char* mission; float x, y; };  // x, y: on the satellite picture
int Arenas();
ArenaSpot ArenaAt(int i);                            // in the missions' order
int StepArena(int level, int section, int step);      // the arena `step` on from it, round; its first if it's not one
bool BestOf(int level, int section, int difficulty, int& wave, int& score);  // the best there; any thread
bool CheatsOff();                   // the cheats count for nothing now (not on the range); any thread
bool Shielded();                    // the player just back up: no harm taken
void OnShot();                      // the player's gun lost a round
int Look();  // the time of day picked for this level: 0 night, 1 an overcast morning, 2 mid afternoon
uint32_t Text(uint32_t id, uint32_t original);  // prompts.cpp 0x1F3A80: onslaught's words (the caption, the loading
                                                // screen's, the end page), 0 none; original the game's text

}  // namespace onslaught

namespace game {
float OnslaughtNight();       // vulkan.cpp, render thread: the world's light at night (0: not night)
float OnslaughtNightTint();   // how far toward the moonlit colour
std::string OnslaughtTip();   // the wrist strip's line: wave, enemies, lives (empty: none)
bool OnslaughtScoreWanted();  // render thread: the hud's score strip is up
void OnslaughtScoreLine(std::string& score, std::string& award);  // its line, and the last award (empty: none)
bool OnslaughtGameFont();     // ons_hud.cpp: the banks are in the game's fonts (the strips stand down)
bool OnslaughtBox(float* at, float& distance, int& price);  // render thread: the weapon box's tag
int OnslaughtLives();         // render thread: the lives left for the hud's strip under the health (-1: none)
}  // namespace game
