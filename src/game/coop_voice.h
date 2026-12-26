#pragma once
// Co-op voice chat: the microphone while a partner is connected, 16 kHz adpcm in the co-op's own packets, each
// partner played over the game's sound (coop_voice.cpp). Older versions pass over the packets (an unknown type)
#include <cstdint>
#include <string>

namespace coop::voice {

// what this copy's microphone is doing, for the CO-OP page
enum class Mic { Off, Starting, Live, Talking, Muted, Asking, Refused, None, Away };
enum class Peer { NoVoice, Quiet, Talking, Muted, MicOff };

// the game thread, each frame of the co-op: who is connected (a session a player, 0 none); none: the mic let go
void Frame(const uint32_t* sessions, const std::string* names, int local, uint64_t now);
// the packet for this player, after the common header: 0 none (more). called till it gives 0
int Outgoing(int player, uint8_t* out, int cap, uint64_t now);
void Incoming(int player, const uint8_t* data, int bytes, uint64_t now);

// the audio thread: the partners over the game's folded stereo, no lock and no allocation
void Mix(float* stereo, uint32_t frames, uint32_t rate);

// any thread
Mic MicState();
Peer PeerState(int player);
void PressMic();  // the player's own button: mutes, unmutes, or asks for the mic again when it was refused
void SetPeerMuted(int player, bool muted);
bool PeerMuted(int player);
const char* MicText(Mic m);

std::string Dev(const std::string& what, const std::string& a, const std::string& b);  // the test channel

}  // namespace coop::voice
