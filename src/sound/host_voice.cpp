// host voices (host_voice.h): a voice made in the mixer's table without a DirectSound buffer behind it, its samples
// in guest memory as the mixer reads every voice's, freed once it has played out
#include "sound/host_voice.h"

#include "sound/sound.h"

using namespace kernel;

namespace sound {

namespace {
std::vector<uint32_t> g_host;  // the voices made here, g_lock held to touch
constexpr size_t kMaxHost = 12;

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
              float volume, float pitch) {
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
    v.p[0] = pos[0], v.p[1] = pos[1], v.p[2] = pos[2];
    v.min_dist = min_dist, v.max_dist = max_dist;
    // the crosstalk bins: a mono 3D voice's two ears feed the left and right pairs (mixer.cpp RowOf)
    v.nbins = 4, v.bin[0] = 6, v.bin[1] = 7, v.bin[2] = 8, v.bin[3] = 9;
    v.volume = volume;
    v.headroom = DefaultHeadroom(kCaps3d);
    v.playing = true;
    g_host.push_back(obj);
    return true;
}

bool Listener(float out[3]) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    for (int i = 0; i < 3; i++) out[i] = g_listener[i];
    return true;
}

}  // namespace sound
