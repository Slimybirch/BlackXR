// a clip of the host's own played as a 3D voice of the mixer's, heard through the same ears as the game's (distant
// gunfire, src/game/audible.cpp)
#pragma once
#include <cstdint>

namespace sound {
// pcm: mono 16 bit; pos in the game's world; heard at min_dist / distance, as the game's own 3D voices; volume 1 is
// the clip as it is, pitch a ratio of its rate. false when too many are playing
bool PlayHost(const int16_t* pcm, uint32_t frames, uint32_t rate, const float pos[3], float min_dist, float max_dist,
              float volume, float pitch);
// a looping clip placed relative to the head (DS3D head-relative: x right, y up, z ahead, metres), moved by the
// caller each frame (the interrogation room's hum and fan, native/room.cpp): a handle, 0 when none could start
uint32_t StartLoop(const int16_t* pcm, uint32_t frames, uint32_t rate, float volume);
void SetLoop(uint32_t loop, const float rel[3], float volume);
void StopLoop(uint32_t loop);
// the game's own voices' gain, 1 as they are (the room: the menu music only with the folder up)
void SetGameGain(float gain);
// the listener's place (the game's SetPosition), for a caller that works out distances
bool Listener(float out[3]);
}  // namespace sound
