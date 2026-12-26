// the shooting range's explosives: the game's own props (its cars and ammo crates, this level's; its oil drum, another's)
#pragma once
#include <string>

#include "xdk/hle.h"

namespace range {
void PropsStart(X86Context& ctx);
void PropsStop();
void LoadWood();  // before the objects start (range_objects.h Wood)
bool PropsTick(X86Context& ctx, double now, double last_shot);  // true: one was hurt since the last
void PropsReset(X86Context& ctx);                               // all back, whole
// a blast where one of the cars stood in the mission (its second one, a trigger's): where the car is now. true: moved
bool PropsBlast(float* at);
std::string PropsState();
}  // namespace range
