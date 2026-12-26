#pragma once
#include <cstdint>

namespace gpu {
// until the GPU has drawn present number n, counted from 0; any thread
void WaitGpuFrame(uint64_t n);
// how many presents the game may be ahead of the gpu now, 1 or 2; the game's thread
uint32_t TitleAhead();
void TitleWaited(uint64_t us);  // its wait there, for the log
}  // namespace gpu
