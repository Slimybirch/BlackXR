// blackquest: a magazine's sounds off the gun (user 2026-11-23): taken from the chest, the game's ammo pickup
// (PckUpAm0, Level.awd); landing, its dropped weapons' (WEAPONDROP12 / 22, Collide.awd). 16-bit mono PCM, read from the
// disc's first level once a gun is held, on a thread of its own (4 MB); a sound bank (.awd): +8 where its samples begin,
// each entry marked 0x0043CDC0, its rate +4, bytes +0xC, place among the samples +0x40, name +0x60
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "app/app.h"
#include "core/log.h"
#include "game/box_creak.h"
#include "game/box_slam.h"
#include "game/box_squeak.h"
#include "game/box_touch.h"
#include "game/wave_start.h"

namespace weapons {
bool DiscFile(const std::string& path, std::vector<uint8_t>& out);  // weapons.cpp
}
#include "sound/host_voice.h"
namespace sound {
void CuePcm(const int16_t* p, uint32_t frames, uint32_t rate, float gain, float l = 1, float r = 1);  // mixer.cpp
void CueStereo(const int16_t* p, uint32_t frames, uint32_t rate, float gain);
}

namespace game {
namespace {
struct Clip {
    std::vector<int16_t> pcm;
    uint32_t rate = 0;
};
Clip g_take, g_land[2], g_by[6], g_sniper, g_sniper_in[3];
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
        int by = 0;
        for (int i = 0; i < 6; i++) by += Find(level, ("BulletByS" + std::to_string(i)).c_str(), g_by[i]);
        LOGR("sound: %d of the game's 6 bullets going by found", by);
        // the sniper's in Naszran Town's cemetery (user 2026-12-31): its rifle, and its rounds coming in
        const bool r = weapons::DiscFile("levels\\level_05\\Stg_0001\\AIWpns.awd", hits) && Find(hits, "Snpr0", g_sniper);
        int in = 0;
        if (weapons::DiscFile("levels\\level_05\\Level.awd", hits))
            for (int i = 0; i < 3; i++) in += Find(hits, ("SnprIn" + std::to_string(i)).c_str(), g_sniper_in[i]);
        LOGR("sound: Naszran Town's sniper rifle %s, %d of its 3 rounds coming in", r ? "found" : "not found", in);
        const bool b = weapons::DiscFile("levels\\level_00\\Collide.awd", hits) && Find(hits, "WEAPONDROP12", g_land[0]) &&
                       Find(hits, "WEAPONDROP22", g_land[1]);
        LOGR("vr reload: magazine sounds: taken %s, landing %s", a ? "found" : "not found", b ? "found" : "not found");
        g_ready = true;
    }).detach();
}

// a round going by the head (bullet_by.cpp): the game's own sound of it, at the place it went by. false: not here yet
bool VrBulletBySound(const float* at, float volume) {
    VrMagSoundsLoad();
    static std::atomic<uint32_t> turn{0};
    const uint32_t n = turn++;
    const Clip& c = g_by[n % 6];
    if (!g_ready || c.pcm.empty()) return false;
    const float pitch = 1 + 0.06f * (float(n * 7 % 11) / 5 - 1);
    return sound::PlayHost(c.pcm.data(), uint32_t(c.pcm.size()), c.rate, at, 8.0f, 60.0f, volume, pitch);
}

// an enemy sniper's shot from there, and its round by the head. false: not here (yet)
bool VrSniperSound(const float* at, float volume) {
    VrMagSoundsLoad();
    if (!g_ready || g_sniper.pcm.empty()) return false;
    return sound::PlayHost(g_sniper.pcm.data(), uint32_t(g_sniper.pcm.size()), g_sniper.rate, at, 30.0f, 400.0f, volume, 1);
}
bool VrSniperInSound(const float* at, float volume) {
    static std::atomic<uint32_t> turn{0};
    const Clip& c = g_sniper_in[turn++ % 3];
    if (!g_ready || c.pcm.empty()) return false;
    return sound::PlayHost(c.pcm.data(), uint32_t(c.pcm.size()), c.rate, at, 8.0f, 60.0f, volume, 1);
}

void VrMagTakeSound() {
    if (g_ready && !g_take.pcm.empty())
        sound::CuePcm(g_take.pcm.data(), uint32_t(g_take.pcm.size()), g_take.rate * 5 / 4, 0.4f);
}

// a gun's clatter on a hard floor, from a place in the world (onslaught's weapon box: its lid, its gun)
void VrMagSoundAt(const float* at, float pitch, float volume) {
    VrMagSoundsLoad();
    static std::atomic<uint32_t> turn{0};
    const Clip& c = g_land[turn++ & 1];
    if (!g_ready || c.pcm.empty()) return;
    sound::PlayHost(c.pcm.data(), uint32_t(c.pcm.size()), c.rate, at, 4.0f, 60.0f, volume, pitch);
}

// onslaught's weapon box (tools/make_card_eat.py): a hand on it, the lid's creak, the slam, the hinge's squeak as it shuts
enum class BoxClip { Touch, Creak, Slam, Squeak };
void VrBoxSoundAt(const float* at, BoxClip clip, float volume) {
    static const auto pcm = [] {
        std::array<std::vector<int16_t>, 4> v;
        const std::pair<const unsigned char*, size_t> src[4] = {{kBoxTouch, kBoxTouchSize}, {kBoxCreak, kBoxCreakSize}, {kBoxSlam, kBoxSlamSize}, {kBoxSqueak, kBoxSqueakSize}};
        for (int i = 0; i < 4; i++) v[i].resize(src[i].second / 2), std::memcpy(v[i].data(), src[i].first, v[i].size() * 2);
        return v;
    }();
    const auto& c = pcm[size_t(clip)];
    sound::PlayHost(c.data(), uint32_t(c.size()), 22050, at, 4.0f, 60.0f, volume, 1);
}

// an onslaught wave starting (user 2026-12-30: their gamestart1), in both ears wherever the player looks
void VrWaveSound() {
    static const std::vector<int16_t> pcm = [] {
        std::vector<int16_t> v(kWaveStartSize / 2);
        std::memcpy(v.data(), kWaveStart, v.size() * 2);
        return v;
    }();
    sound::CueStereo(pcm.data(), uint32_t(pcm.size() / 2), 22050, 0.8f);
    LOGR("onslaught: the wave's sound");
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
