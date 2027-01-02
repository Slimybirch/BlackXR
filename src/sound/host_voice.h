// a clip of the host's own played as a 3D voice of the mixer's, heard through the same ears as the game's (distant
// gunfire, src/game/audible.cpp)
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace sound {
// pcm: mono 16 bit; pos in the game's world; heard at min_dist / distance, as the game's own 3D voices; volume 1 is
// the clip as it is, pitch a ratio of its rate. false when too many are playing
bool PlayHost(const int16_t* pcm, uint32_t frames, uint32_t rate, const float pos[3], float min_dist, float max_dist,
              float volume, float pitch, uint32_t* id = nullptr);  // id: the voice's, for the two below
bool HostPlaying(uint32_t id);  // still sounding and not let go
void FadeHost(uint32_t id);     // let go over 40 ms, no click
// a looping clip placed relative to the head (DS3D head-relative: x right, y up, z ahead, metres), moved by the
// caller each frame (the interrogation room's hum and fan, native/room.cpp): a handle, 0 when none could start
uint32_t StartLoop(const int16_t* pcm, uint32_t frames, uint32_t rate, float volume);
void SetLoop(uint32_t loop, const float rel[3], float volume);
void StopLoop(uint32_t loop);
// the game's own voices' gain, 1 as they are (the room: the menu music only with the folder up)
void SetGameGain(float gain);
// the hearing dulled by a blast, 0 to 1, clearing by itself in 2 to 5 s (mixer.cpp); how much it is now
void Muffle(float much);
float Muffled();
// a track of the game's own music, packed as its streams are on the disc (music.cpp), from its start; null: none
void MusicTrack(std::shared_ptr<const std::vector<uint8_t>> track);
void MusicLevel(float gain, float open);  // each frame, or it goes quiet and waits; open: 0 its deep end alone, 1 all of it
bool MusicDone();                         // played to its end, or none
// the player's eye and the way they look, each frame: the game's own voices come placed from them already (its listener
// stays at 0 0 0 facing +z), so the ones placed in the world here are put that way too
void Ears(const float eye[3], const float fwd[3]);
bool Listener(float out[3]);        // that eye, for a caller that works out distances; false before the first
std::string DevVoices();            // the 3d ones playing and where (tests)
}  // namespace sound
