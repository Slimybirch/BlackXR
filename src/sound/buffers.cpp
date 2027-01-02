// IDirectSoundBuffer
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <set>

#include "app/app.h"
#include "core/log.h"
#include "sound/sound.h"

using namespace kernel;
using namespace sound;

// DSBUFFERDESC: size, flags, bytes, format, mix bins
constexpr uint32_t kBufferDescFlags = 4;
constexpr uint32_t kBufferDescBytes = 8;
constexpr uint32_t kBufferDescFormat = 12;
constexpr uint32_t kBufferDescMixBins = 16;

static uint32_t NewBuffer(uint32_t desc, uint32_t out) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Start();
    uint32_t obj = mem::AllocSystem(0x40);
    std::memset(HostPtr(obj), 0, 0x40);
    Voice& v = g_voices[obj];
    v.obj = obj;
    uint32_t flags = R32(desc + kBufferDescFlags);
    uint32_t bytes = R32(desc + kBufferDescBytes);
    ReadFormat(v, R32(desc + kBufferDescFormat));
    SetBins(v, R32(desc + kBufferDescMixBins));
    v.is3d = flags & kCaps3d;
    v.headroom = DefaultHeadroom(flags);
    if (bytes) {
        v.data = v.owned = mem::AllocContiguous(bytes, 0, 0xFFFFFFFF, 4);
        v.bytes = v.play_len = v.loop_len = bytes;
    }
    W32(out, obj);
    return 0;
}

HLE_STDCALL(DirectSoundCreateBuffer, 2) { return NewBuffer(a[0], a[1]); }
HLE_STDCALL(IDirectSound_CreateSoundBuffer, 4) { return NewBuffer(a[1], a[2]); }

thread_local uint32_t t_esp = 0;  // (dev_dumpsound: the stack's code addresses logged)
#define BUFFER(name, nargs)                                 \
    static uint32_t buf_##name(Voice& v, const Args& a);    \
    HLE_STDCALL(IDirectSoundBuffer_##name, nargs) {         \
        t_esp = ctx.esp;                                    \
        std::lock_guard<std::recursive_mutex> lock(g_lock); \
        Voice* v = Find(a[0]);                              \
        return v ? buf_##name(*v, a) : kErrorFail;          \
    }                                                       \
    static uint32_t buf_##name([[maybe_unused]] Voice& v, [[maybe_unused]] const Args& a)

constexpr uint32_t kInvalidCall = 0x88780032u;  // DSERR_INVALIDCALL

BUFFER(Release, 1) {
    if (--v.refs > 0) return uint32_t(v.refs);
    uint32_t obj = v.obj;
    if (v.owned) mem::FreeContiguous(v.owned);
    g_voices.erase(obj);
    mem::FreeSystem(obj);
    return 0;
}
BUFFER(Unlock, 5) { return 0; }
BUFFER(SetBufferData, 3) {
    if (a[1] == v.data && a[2] == v.bytes) return 0;
    if (v.owned != a[1]) {
        if (v.owned) mem::FreeContiguous(v.owned);
        v.owned = 0;
    }
    v.data = a[1];
    if (!a[1] && a[2]) v.data = v.owned = mem::AllocContiguous(a[2], 0, 0xFFFFFFFF, 4);  // a size with no data
    v.bytes = v.play_len = v.loop_len = a[2];
    v.play_start = v.loop_start = 0;
    v.pos = 0;
    v.block = -1;
    return 0;
}
// dev_dumpsound in the app folder (blackquest, finding the guns' rack sounds): each buffer the game plays logged
// (its sample's address, length, format and a hash of its first bytes) and each new sample saved once to
// dumps/snd_<hash>.bin (a header: tag, channels, rate, align, bytes; then the sample as it is in memory). The dumps
// are the user's game data: they stay on the headset or in a scratch folder, never in git
static void DumpSound(const Voice& v) {
    static const bool on = std::filesystem::exists(app::ExeDir() / "dev_dumpsound");
    if (!on || !v.data || !v.play_len) return;
    uint32_t start = v.data + v.play_start, len = v.play_len;
    const uint8_t* p = static_cast<const uint8_t*>(HostPtr(start));
    if (!p) return;
    uint32_t h = 2166136261u;  // fnv-1a over its first 256 bytes and its length
    for (uint32_t i = 0; i < std::min<uint32_t>(len, 256); i++) h = (h ^ p[i]) * 16777619u;
    h = (h ^ len) * 16777619u;
    std::string calls;
    for (uint32_t i = 0; t_esp && i < 64 && calls.size() < 80; i++) {
        const uint32_t w = R32(t_esp + i * 4);
        if (w >= 0x11000 && w < 0x290000) {
            char b[12];
            std::snprintf(b, sizeof b, " %06X", w);
            calls += b;
        }
    }
    LOGR("sound: play %08X len %u tag %u ch %u rate %u freq %u loop %d 3d %d hash %08X, stack%s", start, len, v.tag,
         v.channels, v.rate, v.freq, int(v.looping), int(v.is3d), h, calls.c_str());
    static std::set<uint32_t> saved;
    if (!saved.insert(h).second || len > (4u << 20)) return;
    std::filesystem::create_directories(app::ExeDir() / "dumps");
    char name[32];
    std::snprintf(name, sizeof(name), "snd_%08X.bin", h);
    if (FILE* f = std::fopen((app::ExeDir() / "dumps" / name).string().c_str(), "wb")) {
        uint32_t head[5] = {v.tag, v.channels, v.rate, v.align, len};
        std::fwrite(head, 4, 5, f);
        std::fwrite(p, 1, len, f);
        std::fclose(f);
    }
}

namespace game {
bool OnslaughtHush();  // onslaught.cpp
}

BUFFER(Play, 4) {
    DumpSound(v);
    // (user 2026-12-16: mission 2's radio talk at onslaught's start: a line streamed 6 s into play, before any enemy) a
    // stream's buffer is 110336 bytes, one a channel; all the disc's speech (Speech.ssh, spch_EN.ssh) is 32000 Hz, no
    // level's ambience quite is (32001 to 32059)
    v.hushed = v.tag == kFormatPcm && v.channels == 1 && v.rate == 32000 && v.play_len == 110336 &&
               ::game::OnslaughtHush();
    if (v.hushed) LOGR("onslaught: a line of the mission's speech hushed (%u Hz)", v.rate);
    if (v.tag == kFormatXboxAdpcm && v.channels == 1) {
        Seen(v.data + v.play_start, v.play_len, v.rate);
        if (Muted(v.play_len, v.rate)) return 0;  // a gun sound the player's hands make now (left stopped: done)
    }
    v.began = uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    v.playing = true;
    v.looping = a[3] & 1;
    if (a[3] & 2) v.pos = 0;
    v.sync = a[3] & 4;
    return 0;
}
BUFFER(Stop, 1) {
    v.playing = false;
    return 0;
}
// (this, time low, time high, flags): stops now, the release envelope is not reproduced
BUFFER(StopEx, 4) {
    v.playing = false;
    return 0;
}
// (this, start, length) in bytes, 0 length plays to the end. The loop becomes the whole region.
BUFFER(SetPlayRegion, 3) {
    if (a[1] > v.bytes || a[2] > v.bytes - a[1]) return kInvalidCall;
    v.play_start = a[1];
    v.play_len = v.loop_len = a[2] ? a[2] : v.bytes - a[1];
    v.loop_start = 0;
    v.pos = 0;
    v.block = -1;
    return 0;
}
BUFFER(SetLoopRegion, 3) {
    if (a[1] > v.play_len || a[2] > v.play_len - a[1]) return kInvalidCall;
    v.loop_start = a[1];
    v.loop_len = a[2] ? a[2] : v.play_len - a[1];
    return 0;
}
BUFFER(GetStatus, 2) {
    constexpr uint32_t kStatusPlaying = 1;  // DSBSTATUS_PLAYING
    constexpr uint32_t kStatusLooping = 4;  // DSBSTATUS_LOOPING
    uint32_t status = 0;
    if (v.playing) status |= kStatusPlaying;
    if (v.playing && v.looping) status |= kStatusLooping;
    W32(a[1], status);
    return 0;
}
BUFFER(GetCurrentPosition, 3) {
    uint32_t p = BytesOf(v, uint32_t(v.pos));
    if (a[1]) W32(a[1], p);
    if (a[2]) W32(a[2], v.play_len ? (p + BytesOf(v, 64 * 4)) % v.play_len : 0);
    return 0;
}
BUFFER(SetCurrentPosition, 2) {
    v.pos = FramesOf(v, a[1]);
    return 0;
}
BUFFER(Lock, 8) {
    uint32_t off = a[1];
    uint32_t n = a[2];
    if (a[7] & 1) n = v.bytes;  // DSBLOCK_ENTIREBUFFER
    if (!v.bytes) return kErrorFail;
    off %= v.bytes;
    uint32_t first = std::min(n, v.bytes - off);
    W32(a[3], v.data + off);
    W32(a[4], first);
    if (a[5]) W32(a[5], n > first ? v.data : 0);
    if (a[6]) W32(a[6], n > first ? n - first : 0);
    return 0;
}
BUFFER(SetVolume, 2) {
    v.volume = Db(int32_t(a[1]));
    return 0;
}
BUFFER(SetFrequency, 2) {
    v.freq = a[1];
    return 0;
}
BUFFER(SetFilter, 2) { return 0; }
BUFFER(SetHeadroom, 2) {
    v.headroom = Db(-int32_t(a[1]));
    return 0;
}
BUFFER(SetMixBinVolumes, 2) {
    SetBinVolumes(v, a[1]);
    return 0;
}
BUFFER(SetMixBins, 2) {
    SetBins(v, a[1]);
    return 0;
}
BUFFER(SetMaxDistance, 3) {
    v.max_dist = F32(a[1]);
    return 0;
}
BUFFER(SetMinDistance, 3) {
    v.min_dist = F32(a[1]);
    return 0;
}
BUFFER(SetPosition, 5) {
    for (int i = 0; i < 3; i++) v.p[i] = F32(a[1 + i]);
    return 0;
}
BUFFER(SetVelocity, 5) { return 0; }
BUFFER(SetI3DL2Source, 3) { return 0; }
// DS3DBUFFER
constexpr uint32_t k3dBufferPosition = 4;
constexpr uint32_t k3dBufferMinDistance = 0x34;
constexpr uint32_t k3dBufferMaxDistance = 0x38;
constexpr uint32_t k3dBufferMode = 0x3C;

// (this, DS3DBUFFER, apply)
BUFFER(SetAllParameters, 3) {
    for (int i = 0; i < 3; i++) v.p[i] = F32(R32(a[1] + k3dBufferPosition + i * 4));
    v.min_dist = F32(R32(a[1] + k3dBufferMinDistance));
    v.max_dist = F32(R32(a[1] + k3dBufferMaxDistance));
    v.mode = R32(a[1] + k3dBufferMode);
    return 0;
}
// (this, points, count, apply)
BUFFER(SetRolloffCurve, 4) {
    v.curve.clear();
    for (uint32_t i = 0; a[1] && i < std::min<uint32_t>(a[2], 64); i++) v.curve.push_back(F32(R32(a[1] + i * 4)));
    return 0;
}
BUFFER(SetOutputBuffer, 2) { return 0; }  // the voice keeps its own mix bins
BUFFER(SetFormat, 2) {
    ReadFormat(v, a[1]);
    v.freq = 0;
    v.block = -1;
    return 0;
}
