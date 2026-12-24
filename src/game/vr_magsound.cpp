// blackquest: a magazine's sounds off the gun (user 2026-11-23): taken from the chest, the game's ammo pickup
// (PckUpAm0, Level.awd); landing, its dropped weapons' (WEAPONDROP12 / 22, Collide.awd). 16-bit mono PCM, read from the
// disc's first level once a gun is held, on a thread of its own (4 MB); a sound bank (.awd): +8 where its samples begin,
// each entry marked 0x0043CDC0, its rate +4, bytes +0xC, place among the samples +0x40, name +0x60
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "app/app.h"
#include "core/log.h"

namespace weapons {
bool DiscFile(const std::string& path, std::vector<uint8_t>& out);  // weapons.cpp
}
namespace sound {
void CuePcm(const int16_t* p, uint32_t frames, uint32_t rate, float gain, float l = 1, float r = 1);  // mixer.cpp
}

namespace game {
namespace {
struct Clip {
    std::vector<int16_t> pcm;
    uint32_t rate = 0;
};
Clip g_take, g_land[2];
std::atomic<bool> g_ready{false};

bool Find(const std::vector<uint8_t>& d, const char* name, Clip& c) {
    auto u32 = [&](size_t o) {
        uint32_t v;
        std::memcpy(&v, &d[o], 4);
        return v;
    };
    if (d.size() < 0x100) return false;
    const uint32_t samples = u32(8);
    for (size_t o = 0; o + 0x80 <= d.size() && o < samples; o += 4) {
        if (u32(o) != 0x0043CDC0 || std::strncmp(reinterpret_cast<const char*>(&d[o + 0x60]), name, 32) != 0) continue;
        const uint32_t rate = u32(o + 4), len = u32(o + 12);
        const uint64_t at = uint64_t(samples) + u32(o + 0x40);
        if (rate < 8000 || rate > 48000 || len < 64 || at + len > d.size()) return false;
        c.pcm.resize(len / 2);
        std::memcpy(c.pcm.data(), &d[size_t(at)], c.pcm.size() * 2);
        c.rate = rate;
        return true;
    }
    return false;
}
}  // namespace

// any thread, each frame a gun's reloaded by hand: the clips read, once
void VrMagSoundsLoad() {
    static std::atomic<bool> asked{false};
    if (asked.exchange(true)) return;
    std::thread([] {
        std::vector<uint8_t> level, hits;
        const bool a = weapons::DiscFile("levels\\level_00\\Level.awd", level) && Find(level, "PckUpAm0", g_take);
        const bool b = weapons::DiscFile("levels\\level_00\\Collide.awd", hits) && Find(hits, "WEAPONDROP12", g_land[0]) &&
                       Find(hits, "WEAPONDROP22", g_land[1]);
        LOGR("vr reload: magazine sounds: taken %s, landing %s", a ? "found" : "not found", b ? "found" : "not found");
        g_ready = true;
    }).detach();
}

void VrMagTakeSound() {
    if (g_ready && !g_take.pcm.empty())
        sound::CuePcm(g_take.pcm.data(), uint32_t(g_take.pcm.size()), g_take.rate * 5 / 4, 0.4f);
}

// metres: to the right of the ears and how far in all; speed as it lands (m/s)
void VrMagLandSound(float right, float dist, float speed) {
    static std::atomic<uint32_t> turn{0};
    const Clip& c = g_land[turn++ & 1];
    static std::atomic<int> told{0};
    if (told++ < 6) LOGR("vr reload: a magazine lands %.1f m away, %.1f m to the right, %.1f m/s", double(dist), double(right), double(speed));
    if (!g_ready || c.pcm.empty()) return;
    // (a magazine's lighter than the guns these are of: a third higher, so shorter too)
    const float gain = 0.55f * std::fmin(1.0f, 0.4f + speed / 8) / (1 + dist * dist * 0.08f);
    const float pan = dist > 0.1f ? std::fmax(-1.0f, std::fmin(1.0f, right / dist)) * 0.7f : 0.0f;
    sound::CuePcm(c.pcm.data(), uint32_t(c.pcm.size()), c.rate * 4 / 3, gain, std::fmin(1.0f, 1 - pan),
                  std::fmin(1.0f, 1 + pan));
}
}  // namespace game
