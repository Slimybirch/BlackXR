#pragma once
// Onslaught's own enemy brain (user 2026-12-22, stage 1: the rifleman). It takes the place of the game's (0x195A00,
// called by an enemy's think each frame between its perception and mover, 0x1E5DE0, and its motor, 0x1A0BA0) and
// writes the motor's wants itself: facing, aim, crouch, fire, reload; the mover (pathfinding) is the game's. Only the
// enemies onslaught gave it (Add); every other one, and the campaign, keep the game's. Game thread.
#include <cstdint>
#include <string>
#include <vector>

#include "kernel/kernel.h"

namespace onslaught::ai {

bool On();                 // the option (or the co-op host's), dev_onslaught_oldai / dev_onslaught_newai over it
bool Takes(int kind);      // this kind has the new brain, and it's on
void Add(uint32_t ch, uint64_t name, int kind, float power = 1, int gun = 0);  // (power: its gun's rounds, times)
// the shadow (kind 8, user 2026-12-22 "a cool feature I haven't thought of"): fights as the player does
constexpr int kShadowKind = 8, kStepHeavy = 7, kStepShotgun = 8, kStepSniper = 9;  // (onslaught.cpp's kGuns)
uint64_t FavouriteGun();   // the packed name of the gun the player has fought with most, 0 none yet
const char* Style();       // "IT CHARGES LIKE YOU"
bool ShadowTook();         // it has just taken a life (once)
int ShadowLives();         // the lives it's had
float Want(int kind);      // the kinds' weights for the next ones, times, against how the player fights
void Moved(uint32_t ch);   // put elsewhere, the same one: its way and its spots forgotten
void Drop(uint32_t ch);    // dead, let go or run by another copy
bool Runs(uint32_t ch);
uint32_t Target(uint32_t ch);  // the player it's shooting at now, 0 none
bool Lost(uint32_t ch);    // it finds no way to the players: let go, another made
void Reset();
void Tick(X86Context& ctx);  // each frame of an onslaught: the level's ways looked along
std::string Links(const float* at);
std::string Hurts();
std::string Learnt();      // "onslaught learn"
std::string Lines();       // the test channel's "onslaught ai"

// the level's walking graph: a place on it 30-70 m (rmin, rmax) from the player and joined to where the player is
// (aim: the side in radians, below -9 any). False: no graph, or none. The caller's test decides (seen, outdoors)
extern float g_rise;  // PlayerWay's highest step (tests)
bool LinksKnown();  // what's blocked is known (CheckLinks has been round once)
bool OnMain(const float* p);  // by the walking graph's biggest joined part
bool Bounds(const float* at, float* c, float& r);  // the arena's middle and how far its ground goes
// every place of it 'wmin' to 'wmax' metres' walk from there (what comes to the players starts from one: onslaught's director)
bool Clear(X86Context& ctx, const float* a, const float* b);  // a body's width swept there, props and all
struct WayIn { float at[3], walk; };
void WaysTo(const float* pl, float wmin, float wmax, std::vector<WayIn>& out, bool from_it = false);
bool PlayerWay(X86Context& ctx, const float* a, const float* b, bool (*floor)(X86Context&, float, float, float, float&));  // a player can walk there
// up high (user 2026-12-31): its place there and the one it steps back to; nobody in sight from it for a while
void Nest(uint32_t ch, const float* at, const float* back);
bool Nested(uint32_t ch);
bool NestDry(uint32_t ch);
bool Pit(const float* p);  // most of the walking graph round there is well over it: a ditch, a culvert, under a road
void Finish(bool on);  // a wave's last two: they come for the players, no holding back
bool SpotOnGraph(const float* pl, float rmin, float rmax, float aim, bool (*good)(X86Context&, const float*), X86Context& ctx,
                 float* out);

// onslaught.cpp's, for the brain
bool Line(X86Context& ctx, const float* from, const float* to);
bool Floor(X86Context& ctx, float x, float y, float z, float& out);
int Players(uint32_t* chars, float (*eyes)[3]);
int Difficulty();
int Wave();
int Level();
bool Weak(uint32_t player);  // reloading or badly hurt
bool Throw(X86Context& ctx, uint32_t ch, const float* feet);  // a grenade at there

}  // namespace onslaught::ai
