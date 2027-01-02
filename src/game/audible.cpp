// Shots heard from further away (user 2026-12-14: hear shots fired from a lot further away, and the enemies hear the
// player's from further away too; distant-shot.mp3 and distant-shot2.mp3 as what far away gunfire sounds like).
//
// Enemies: the game's hearing (0x1A22B0 -> 0x19FEA0) works a shot's loudness from a table of near and far distances
// by the noise class, 40 bytes a class from 0x289138: normal shots 10 and 100 (full loudness inside the near, none
// past the far), silenced ones 1 and 10, each times a character's own hearing. Both are widened by HearScale().
//
// The player: the game's own gun sounds die out well before that, so a shot from a character too far for them also
// plays one of the distant gunfire clips (assets_audio, tools/make_distant_shots.py) from where it was fired, after
// the time the sound takes to travel (343 m/s), through the mixer's 3D voices (sound/host_voice.cpp).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <fstream>
#include <random>

#include "app/app.h"
#include "core/log.h"
#include "game/audible.h"
#include "game/coop_npcs.h"
#include "game/distant_shots.h"
#include "game/layout.h"
#include "game/ons_ai.h"
#include "game/onslaught.h"
#include "game/vr_lights.h"
#include "sound/host_voice.h"
#include "xdk/hle.h"

namespace game {
bool VrPlayerWorld(float* eye, float* fwd, float* floor_y);  // vr_gun.cpp
bool VrSniperSound(const float* at, float volume);           // vr_magsound.cpp
void TestEvent(const std::string& name);                     // vr_totest.cpp
}
namespace weapons { std::string TypeCode(uint32_t type); }

using namespace kernel;
using layout::kWorld;
using layout::kWorldPlayer;

namespace audible {

namespace {

constexpr uint32_t kNoiseTable = 0x289138;  // + class * 40: near, far
constexpr uint32_t kNoiseClassSize = 40;
constexpr float kSpeedOfSound = 343.0f;

// dev_audible in the app folder: "hear_scale from to min_dist volume" (defaults below)
struct Settings {
    float hear = 3.0f;      // enemies hear shots this many times as far
    float from = 100.0f;    // a shot further than this gets a distant clip too (user 2026-12-16: was 75, heard with
                            // the gun and its flash in sight)...
    float to = 600.0f;      // ...to this
    float min_dist = 45.0f; // heard at this / its distance
    float volume = 1.0f;
};
const Settings& Cfg() {
    static const Settings s = [] {
        Settings v;
        std::ifstream f(app::ExeDir() / "dev_audible");
        float a;
        if (f >> a) v.hear = a;
        if (f >> a) v.from = a;
        if (f >> a) v.to = a;
        if (f >> a) v.min_dist = a;
        if (f >> a) v.volume = a;
        return v;
    }();
    return s;
}

struct Clip {
    const int16_t* pcm;
    uint32_t rate, frames;
};
const std::vector<Clip>& Clips() {
    static const std::vector<Clip> clips = [] {
        std::vector<Clip> v;
        const unsigned char* p = kDistantShots;
        uint32_t n;
        std::memcpy(&n, p, 4);
        size_t at = 4;
        for (uint32_t i = 0; i < n && at + 8 <= kDistantShotsSize; i++) {
            uint32_t rate, frames;
            std::memcpy(&rate, p + at, 4);
            std::memcpy(&frames, p + at + 4, 4);
            at += 8;
            if (at + size_t(frames) * 2 > kDistantShotsSize) break;
            // (the bytes are 2-aligned in the array)
            v.push_back({reinterpret_cast<const int16_t*>(p + at), rate, frames});
            at += size_t(frames) * 2;
        }
        return v;
    }();
    return clips;
}

using Clock = std::chrono::steady_clock;
struct Due {
    Clock::time_point at;
    float pos[3];
    int clip;
    float pitch;
};
std::deque<Due> g_due;
Clock::time_point g_last_queued;

bool g_ranges_done = false;

// the noise table's near and far widened once, only when they hold the disc's own numbers
void WidenRanges() {
    if (g_ranges_done) return;
    g_ranges_done = true;
    const float k = Cfg().hear;
    if (!(k > 1.001f)) return;
    struct { int cls; float near, far; } want[] = {{1, 1, 10}, {2, 10, 100}};
    for (auto& w : want) {
        uint32_t at = kNoiseTable + uint32_t(w.cls) * kNoiseClassSize;
        float near = G<float>(at), far = G<float>(at + 4);
        if (near != w.near || far != w.far) {
            LOGR("audible: noise class %d is %.1f and %.1f, not the disc's %.1f and %.1f: left alone", w.cls, double(near),
                 double(far), double(w.near), double(w.far));
            continue;
        }
        G<float>(at) = near * k;
        G<float>(at + 4) = far * k;
        LOGR("audible: noise class %d: enemies hear shots to %.0f m (was %.0f), full loudness inside %.0f m", w.cls, double(far * k),
             double(far), double(near * k));
    }
}

}  // namespace

void Far(const float* at, int shots) {
    const auto& clips = Clips();
    float me[3];
    if (clips.empty() || !sound::Listener(me)) return;
    static std::mt19937 rng{0xFA5407u};
    const float dist = std::hypot(at[0] - me[0], at[1] - me[1], at[2] - me[2]);
    auto when = Clock::now() + std::chrono::milliseconds(int(std::min(dist / kSpeedOfSound, 3.0f) * 1000));
    const int clip = int(rng() % clips.size());  // (one gun)
    for (int i = 0; i < shots && g_due.size() < 16; i++) {
        when += std::chrono::milliseconds(130 + rng() % 420);
        Due d{when, {at[0], at[1], at[2]}, clip, 0.94f + float(rng() % 1000) / 1000.0f * 0.12f};
        g_due.push_back(d);
    }
    std::stable_sort(g_due.begin(), g_due.end(), [](const Due& a, const Due& b) { return a.at < b.at; });
}

namespace { float g_snipe_at[3] = {}; Clock::time_point g_snipe{}; }
bool Snipers(const float* from) {
    return Clock::now() - g_snipe < std::chrono::milliseconds(250) && std::hypot(from[0] - g_snipe_at[0], from[1] - g_snipe_at[1], from[2] - g_snipe_at[2]) < 4;
}

float HearScale() { return std::max(Cfg().hear, 1.0f); }

void Frame() {
    if (!R32(kWorld)) return;
    // where the player hears from; the head's in vr, else the player's own
    float eye[3], fwd[3], floor;
    if (!::game::VrPlayerWorld(eye, fwd, &floor)) {
        const uint32_t p = R32(kWorld) + kWorldPlayer, c = R32(R32(kWorld) + 0x520);
        const float a = c ? G<float>(c + 0x18) * 0.0174533f : 0;
        std::memcpy(eye, HostPtr(p + 0xA0), 12), eye[1] += 1.6f, fwd[0] = std::sin(a), fwd[1] = 0, fwd[2] = std::cos(a);
    }
    sound::Ears(eye, fwd);
    WidenRanges();
    const auto now = Clock::now();
    while (!g_due.empty() && g_due.front().at <= now) {
        Due d = g_due.front();
        g_due.pop_front();
        const auto& clips = Clips();
        if (d.clip < 0 || size_t(d.clip) >= clips.size()) continue;
        const Clip& c = clips[size_t(d.clip)];
        sound::PlayHost(c.pcm, c.frames, c.rate, d.pos, Cfg().min_dist, 4000.0f, Cfg().volume, d.pitch);
    }
}

}  // namespace audible

// A gun's fire effect, once a pull of the trigger for any character (eax the gun: [+4] its weapon, whose [+0xF0] is
// the owner): a shooter too far for the game's own gun sounds gets a distant clip, from the shooter's place
X86_EXTERN_FUNC(__imp__sub_001DB860);
X86_FUNC(sub_001DB860) {
    uint32_t gun = ctx.eax;
    if (const uint32_t w = gun ? R32(gun + 4) : 0, who = w ? R32(w + 0xF0) : 0; who && who != R32(kWorld) + kWorldPlayer) onslaught::Flash(who);
    __imp__sub_001DB860(ctx, base);
    uint32_t world = R32(kWorld);
    uint32_t weapon = gun ? R32(gun + 4) : 0;
    uint32_t owner = weapon ? R32(weapon + 0xF0) : 0;
#if !defined(__ANDROID__)
    // the flash's light on what's round it (vr_lights.cpp), an enemy's or a squad mate's; the player's own from its shot
    // (vr_gun.cpp VrAimShot). Its muzzle: about, by its body's matrix (+0x70, forward its third row, feet the last)
    if (world && owner && owner != world + kWorldPlayer && !G<uint8_t>(weapon + 0x108)) {
        const float* m = &G<float>(owner + 0x70);
        const float at[3] = {m[12] + m[8] * 0.75f, m[13] + 1.4f, m[14] + m[10] * 0.75f};
        ::game::MuzzleFlash(at, 1.0f, false);
        static int told = 0;
        if (told < 4)
            told++, LOGR("light: a character's flash at %.1f %.1f %.1f, its forward %.2f %.2f %.2f", at[0], at[1], at[2], m[8], m[9], m[10]);
    }
#endif
    if (!world || !owner || owner == world + kWorldPlayer) return;
    // an onslaught sniper's (user 2026-12-31): Naszran Town's cemetery sniper's own sound; levels 5 to 8 have it themselves
    const bool quiet = onslaught::Shared(onslaught::kEventBit + onslaught::eSilent);
    if (onslaught::Active() && weapons::TypeCode(uint32_t(G<int8_t>(weapon))) == "SNR") {
        std::memcpy(audible::g_snipe_at, HostPtr(owner + 0xA0), 12), audible::g_snipe_at[1] += 1.5f;
        audible::g_snipe = audible::Clock::now();
        const int l = onslaught::ai::Level();
        const bool own = l >= 5 && l <= 8;
        const bool played = !quiet && !own && ::game::VrSniperSound(audible::g_snipe_at, 1.0f);
        static int told = 0;
        if (told++ < 20) LOGR("sound: a sniper's shot from %.1f %.1f %.1f: %s", double(audible::g_snipe_at[0]), double(audible::g_snipe_at[1]), double(audible::g_snipe_at[2]),
                              played ? "Naszran Town's" : quiet ? "silenced" : own ? "the level's own" : "not played");
        if (played) return ::game::TestEvent("onslaught_sniper_shot");
    }
    if (coop::npcs::IsBody(owner) || quiet) return;
    const audible::Settings& cfg = audible::Cfg();
    float me[3];
    if (!sound::Listener(me)) return;
    float at[3];
    std::memcpy(at, HostPtr(owner + 0xA0), 12);
    float d[3] = {at[0] - me[0], at[1] - me[1], at[2] - me[2]};
    float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!std::isfinite(dist) || dist < cfg.from || dist > cfg.to) return;
    const auto now = audible::Clock::now();
    if (now - audible::g_last_queued < std::chrono::milliseconds(110) || audible::g_due.size() >= 16) return;
    audible::g_last_queued = now;
    const auto& clips = audible::Clips();
    if (clips.empty()) return;
    static std::mt19937 rng{0xD15A57u};
    audible::Due due;
    due.at = now + std::chrono::milliseconds(int(std::min(dist / audible::kSpeedOfSound, 3.0f) * 1000));
    std::memcpy(due.pos, at, 12);
    due.clip = int(rng() % clips.size());
    due.pitch = 0.94f + float(rng() % 1000) / 1000.0f * 0.12f;
    audible::g_due.push_back(due);
    static int told = 0;
    if (told++ < 12) LOGR("audible: a shot %.0f m away: distant clip %d in %.2f s", double(dist), due.clip, double(dist / audible::kSpeedOfSound));
}
