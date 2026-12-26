#pragma once
// The shooting range (user 2026-12-24): every gun on a rack, steel, bottles and cans down range, no enemies. It runs on
// a level with onslaught's quiet (its script, triggers, spawners and allies off: onslaught.cpp, Range()); this is
// what's on top of it. Game thread unless said otherwise
#include <string>

#include "kernel/kernel.h"

namespace range {
int Level();    // where it is: the level, and its section
int Section();
bool Feet(float* feet, float& yaw);  // the firing line; false: none set, the level's start
bool Asked();   // any thread: the next load is the range's
void Ask(bool on);
bool Active();  // any thread: asked for, and the level in play with it begun
void Begin(X86Context& ctx, const float* feet, float yaw);  // the section reached: the player to the firing line, the rack and targets out
void Tick(X86Context& ctx);   // each logic tick in play
void End();                   // the level goes
void OnShot();                // the player's gun lost a round
std::string Line();           // any thread: the hud's strip
std::string Command(X86Context& ctx, const std::string& what);  // ctl "range ..."
}  // namespace range
