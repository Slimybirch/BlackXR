#pragma once
// the campaign's save (checkpoints.cpp) and the pause menu's LOAD CHECKPOINT (load_checkpoint.cpp)
#include <cstdint>

struct X86Context;

namespace game {
bool CheckpointsOff();    // onslaught, the range or a partner's guest: nothing kept, no button
void MissionRestarted();  // from the pause menu: the save is the mission's start again
void CheckpointButton(X86Context& ctx, uint32_t ui);  // each front end tick, after the cursor's input
uint32_t CheckpointText(uint32_t id);  // prompts.cpp's string lookup, 0 for any other
uint32_t MissionText(uint32_t id);
bool OpenByCheat(uint32_t difficulty, uint32_t mission);  // difficulty.cpp
}  // namespace game
