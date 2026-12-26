// host voices (host_voice.h): a voice made in the mixer's table without a DirectSound buffer behind it, its samples
// in guest memory as the mixer reads every voice's, freed once it has played out
#include <atomic>
#include <cmath>
#include <cstdio>
#include "sound/host_voice.h"

#include "sound/sound.h"

using namespace kernel;

namespace sound {

namespace {
std::vector<uint32_t> g_host;  // the voices made here, g_lock held to touch
constexpr size_t kMaxHost = 12;
float g_eye[3] = {}, g_way[2] = {0, 1};  // the player's eye, the way they look on the level (x, z)
bool g_eared = false;

// its place from the player: to the right, up, ahead (their right facing +z is -x), along the game's listener's axes
void PutPlaced(Voice& v) {
    const float d[3] = {v.world[0] - g_eye[0], v.world[1] - g_eye[1], v.world[2] - g_eye[2]};
    const float rel[3] = {d[2] * g_way[0] - d[0] * g_way[1], d[1], d[0] * g_way[0] + d[2] * g_way[1]};
    const float right[3] = {g_top[1] * g_front[2] - g_top[2] * g_front[1], g_top[2] * g_front[0] - g_top[0] * g_front[2],
                            g_top[0] * g_front[1] - g_top[1] * g_front[0]};
    for (int i = 0; i < 3; i++) v.p[i] = g_listener[i] + right[i] * rel[0] + g_top[i] * rel[1] + g_front[i] * rel[2];
}

// the finished ones given back
void Reap() {
    for (size_t i = 0; i < g_host.size();) {
        Voice* v = Find(g_host[i]);
        if (v && v->playing) { i++; continue; }
        if (v) {
            if (v->owned) mem::FreeContiguous(v->owned);
            g_voices.erase(g_host[i]);
        }
        mem::FreeSystem(g_host[i]);
        g_host.erase(g_host.begin() + long(i));
    }
}
}  // namespace

bool PlayHost(const int16_t* pcm, uint32_t frames, uint32_t rate, const float pos[3], float min_dist, float max_dist,
              float volume, float pitch, uint32_t* id) {
    if (!pcm || !frames) return false;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Start();
    Reap();
    if (g_host.size() >= kMaxHost) return false;
    uint32_t bytes = frames * 2;
    uint32_t data = mem::AllocContiguous(bytes, 0, 0xFFFFFFFF, 4);
    if (!data) return false;
    std::memcpy(HostPtr(data), pcm, bytes);
    uint32_t obj = mem::AllocSystem(0x40);
    std::memset(HostPtr(obj), 0, 0x40);
    Voice& v = g_voices[obj];
    v.obj = obj;
    v.tag = kFormatPcm, v.channels = 1, v.bits = 16, v.align = 2, v.rate = rate;
    v.freq = uint32_t(float(rate) * pitch);
    v.data = v.owned = data;
    v.bytes = v.play_len = v.loop_len = bytes;
    v.is3d = true;
    v.host = true;
    v.placed = true;
    v.world[0] = pos[0], v.world[1] = pos[1], v.world[2] = pos[2];
    PutPlaced(v);
    v.min_dist = min_dist, v.max_dist = max_dist;
    // the crosstalk bins: a mono 3D voice's two ears feed the left and right pairs (mixer.cpp RowOf)
    v.nbins = 4, v.bin[0] = 6, v.bin[1] = 7, v.bin[2] = 8, v.bin[3] = 9;
    v.volume = volume;
    v.headroom = DefaultHeadroom(kCaps3d);
    v.playing = true;
    static uint32_t ids = 0;
    v.id = ++ids;
    if (id) *id = v.id;
    g_host.push_back(obj);
    return true;
}

bool HostPlaying(uint32_t id) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    for (uint32_t h : g_host)
        if (Voice* v = Find(h); v && v->id == id) return v->playing && !v->fade;
    return false;
}

void FadeHost(uint32_t id) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    for (uint32_t h : g_host)
        if (Voice* v = Find(h); v && v->id == id && v->playing && !v->fade) v->fade = 4;  // (10 ms each)
}

uint32_t StartLoop(const int16_t* pcm, uint32_t frames, uint32_t rate, float volume) {
    const float ahead[3] = {0, 0, 1};
    if (!PlayHost(pcm, frames, rate, ahead, 1.0f, 1e9f, volume, 1.0f)) return 0;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    const uint32_t obj = g_host.back();
    Voice* v = Find(obj);
    if (!v) return 0;
    v->looping = true;
    v->placed = false;
    v->p[0] = v->p[1] = 0, v->p[2] = 1;
    v->loop_start = 0;
    v->mode = 1;  // head relative: its place in the listener's own axes
    return obj;
}

void SetLoop(uint32_t loop, const float rel[3], float volume) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (Voice* v = loop ? Find(loop) : nullptr) v->p[0] = rel[0], v->p[1] = rel[1], v->p[2] = rel[2], v->volume = volume;
}

// the game's own voices' gain (1 as they are): the room's menus heard only with the folder up (native/room.cpp)
std::atomic<float> g_game_gain{1.0f};
void SetGameGain(float gain) { g_game_gain.store(gain, std::memory_order_relaxed); }

void StopLoop(uint32_t loop) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (Voice* v = loop ? Find(loop) : nullptr) v->playing = false;
    Reap();
}

bool Listener(float out[3]) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    for (int i = 0; i < 3; i++) out[i] = g_eye[i];
    return g_eared;
}

void Ears(const float eye[3], const float fwd[3]) {
    const float l = std::sqrt(fwd[0] * fwd[0] + fwd[2] * fwd[2]);
    if (!std::isfinite(l + eye[0] + eye[1] + eye[2]) || l < 1e-4f) return;
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    for (int i = 0; i < 3; i++) g_eye[i] = eye[i];
    g_way[0] = fwd[0] / l, g_way[1] = fwd[2] / l, g_eared = true;
    for (uint32_t h : g_host)
        if (Voice* v = Find(h); v && v->placed) PutPlaced(*v);
}

std::string DevVoices() {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    std::string s;
    char b[160];
    for (auto& [obj, v] : g_voices) {
        if (!v.is3d || !v.playing) continue;
        std::snprintf(b, sizeof b, "%08X%s mode %u at %.2f %.2f %.2f near %.1f vol %.2f\n", obj, v.host ? " ours" : "", v.mode, double(v.p[0]),
                      double(v.p[1]), double(v.p[2]), double(v.min_dist), double(v.volume));
        s += b;
    }
    return s.empty() ? "none" : s;
}

}  // namespace sound
