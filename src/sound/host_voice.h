// a clip of the host's own played as a 3D voice of the mixer's, heard through the same ears as the game's (distant
// gunfire, src/game/audible.cpp)
#pragma once
#include <cstdint>

namespace sound {
// pcm: mono 16 bit; pos in the game's world; heard at min_dist / distance, as the game's own 3D voices; volume 1 is
// the clip as it is, pitch a ratio of its rate. false when too many are playing
bool PlayHost(const int16_t* pcm, uint32_t frames, uint32_t rate, const float pos[3], float min_dist, float max_dist,
              float volume, float pitch);
// the listener's place (the game's SetPosition), for a caller that works out distances
bool Listener(float out[3]);
}  // namespace sound
