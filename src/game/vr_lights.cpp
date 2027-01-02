// Explosions light the world around them (user 2026-12-17: "light sources give off light and shadows, as well as
// explosions"; explosions first). The game's blast 0x1E0970 (every explosion's damage and push: grenades, rockets,
// barrels, the level's scripted ones) is caught for its place and size; the renderer (vulkan.cpp) lights each
// world pixel near the newest one, its colour warmed and brightened by distance and facing, fading over ~0.7 s.

//
// PCVR and Steam Frame: the lighting pass takes them all (SceneLights: the blasts still burning, the muzzle flashes)
// and the sky's light (SkyLight), each level's own. The Quest keeps the newest blast alone (ExplosionLight).

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>

#include "core/log.h"
#include "game/layout.h"
#include "game/onslaught.h"
#include "game/range_objects.h"
#include "game/range_props.h"
#include "game/vr_lights.h"
#include "sound/host_voice.h"
#include "xdk/hle.h"
#include "xr.h"

namespace game { void TestEvent(const std::string& name); }  // vr_totest.cpp

using namespace kernel;

namespace game {
int SkyLook();                   // onslaught.cpp
bool OnslaughtMoon(float* dir);  // onslaught.cpp
namespace {
using Clock = std::chrono::steady_clock;
std::mutex g_mutex;
float g_pos[3];
float g_radius = 0;
Clock::time_point g_at;
bool g_any = false;
constexpr float kFade = 1.6f;  // seconds until it's gone

// the pass's own list: the blasts and flashes still burning, the oldest place taken by a new one
struct Burning {
    float pos[3] = {};
    float reach = 0, strength = 1;
    float hold = 0;  // (tests) seconds at its brightest
    bool own = false;
    bool on = false;
    Clock::time_point at;
};
Burning g_blasts[4], g_flashes[10];

template <size_t N>
void Light(Burning (&list)[N], const float* pos, float reach, float strength, bool own, float hold = 0) {
    Burning* b = &list[0];
    for (Burning& x : list) {
        // (an automatic's next shot takes its last one's place, not one more light)
        if (x.on && own && x.own) { b = &x; break; }
        if (!x.on) { b = &x; continue; }
        if (b->on && x.at < b->at) b = &x;
    }
    *b = {{pos[0], pos[1], pos[2]}, reach, strength, hold, own, true, Clock::now()};
}

// each level's sky light, by level id (NOTES 2026-12-23): toward it from the shadows baked into its lightmaps (the one
// direction whose shadows, cast through the level's own meshes, match them), its colour from the level's baked light
// probes, its strength by how much the lightmaps brighten where it reaches
struct Sky {
    float el, az;  // degrees up, and round from +z toward +x
    float rgb[3];
    float shade;
};
constexpr Sky kSky[] = {
    {10.8f, 54.1f, {0.50f, 0.36f, 0.22f}, 0.86f},   // 0 Veblensk City Street: a low sun under the clouds
    {31.0f, 315.0f, {0.20f, 0.26f, 0.40f}, 0.88f},  // 1 Treneska Border Crossing: the moon
    {35.0f, 45.0f, {0.35f, 0.34f, 0.32f}, 0.88f},   // 2 (none on the disc)
    {39.5f, 281.1f, {0.46f, 0.41f, 0.33f}, 0.84f},  // 3 Naszran Foundry: hazy sun
    {26.0f, 191.9f, {0.52f, 0.43f, 0.33f}, 0.84f},  // 4 Tivliz Asylum
    {26.0f, 286.2f, {0.48f, 0.42f, 0.33f}, 0.84f},  // 5 Naszran Town: an autumn evening
    {41.2f, 319.3f, {0.26f, 0.29f, 0.36f}, 0.88f},  // 6 Vratska Dockyard: night, a pale moon
    {20.2f, 146.9f, {0.60f, 0.49f, 0.35f}, 0.82f},  // 7 Graznei Bridge
    {46.8f, 16.9f, {0.60f, 0.49f, 0.35f}, 0.82f},   // 8 Spetriniv Gulag
};
constexpr Sky kSkyElse = {35.0f, 45.0f, {0.35f, 0.34f, 0.32f}, 0.88f};  // a level not known: soft, near white

constexpr uint32_t kWorldLevel = 0x5AEC;
std::atomic<float> g_sky_open{1.0f};  // 0..1: the sky's light reaches the player (eased)
}  // namespace

// the newest blast's light now: its place (the game's world), reach (m) and colour times its strength; false when
// none is lit. any thread (the render thread reads it)
bool ExplosionLight(float* pos, float* rgb, float& radius) {
    std::lock_guard lock(g_mutex);
    if (!g_any) return false;
    float t = std::chrono::duration<float>(Clock::now() - g_at).count();
    if (t < 0 || t > kFade) return false;
    // a sharp flash, then the fire's glow dying, with a flicker
    float k = std::exp(-t / 0.4f) * (0.9f + 0.1f * std::sin(t * 61.0f));
    float s = 8.0f * k;
    rgb[0] = 1.0f * s, rgb[1] = 0.58f * s, rgb[2] = 0.24f * s;
    for (int i = 0; i < 3; i++) pos[i] = g_pos[i];
    radius = g_radius;
    return true;
}

int SceneLights(const float* eye, SceneLight* out, int max) {
    struct Pick { SceneLight l; float rank; };
    Pick p[std::size(g_blasts) + std::size(g_flashes)];
    int n = 0;
    const auto now = Clock::now();
    std::lock_guard lock(g_mutex);
    auto add = [&](const Burning& b, const SceneLight& l) {
        float d2 = 0;
        for (int i = 0; i < 3; i++) d2 += (b.pos[i] - eye[i]) * (b.pos[i] - eye[i]);
        // how much of it there is where the player looks from; an own flash first (it lights the hands' own room)
        p[n++] = {l, (l.rgb[0] + l.rgb[1]) * l.reach / (l.reach * 0.5f + std::sqrt(d2)) + (b.own ? 100.0f : 0.0f)};
    };
    for (Burning& b : g_blasts) {
        if (!b.on) continue;
        const float t = std::max(0.0f, std::chrono::duration<float>(now - b.at).count() - b.hold);
        if (t > kFade) { b.on = false; continue; }
        // the flash itself, 60 ms and nearly white, then the fireball's glow dying red with a flicker
        const float flash = std::exp(-t / 0.06f), fire = std::exp(-t / 0.38f) * (0.9f + 0.1f * std::sin(t * 61.0f));
        const float out_ = 1 - std::clamp((t - 1.2f) / 0.4f, 0.0f, 1.0f);  // (to nothing by kFade, no last step)
        const float s = b.strength * out_;
        SceneLight l{{b.pos[0], b.pos[1], b.pos[2]}, b.reach, 2.6f + 0.05f * b.reach,
                     {s * (8.0f * flash + 16.0f * fire), s * (6.2f * flash + 8.8f * fire * (0.75f + 0.25f * fire)),
                      s * (4.0f * flash + 3.2f * fire * (0.6f + 0.4f * fire))},
                     0.25f, true};
        // (it's a ball, not a point on the floor: its light from its middle, or the floor round it is lit edge on)
        l.pos[1] += 0.8f;
        add(b, l);
    }
    for (Burning& b : g_flashes) {
        if (!b.on) continue;
        const float t = std::max(0.0f, std::chrono::duration<float>(now - b.at).count() - b.hold);
        // about 3 frames at 72 Hz: bright for the first two, then gone
        if (t > 0.09f) { b.on = false; continue; }
        const float s = b.strength * (t < 0.025f ? 1.0f : std::exp(-(t - 0.025f) / 0.018f));
        add(b, SceneLight{{b.pos[0], b.pos[1], b.pos[2]}, b.reach, 1.1f, {5.0f * s, 3.4f * s, 1.8f * s}, 0.1f, !b.own});
    }
    std::sort(p, p + n, [](const Pick& a, const Pick& b) { return a.rank > b.rank; });
    n = std::min(n, max);
    for (int i = 0; i < n; i++) out[i] = p[i].l;
    return n;
}

void MuzzleFlash(const float* at, float strength, bool own) {
    if (!std::isfinite(at[0]) || !std::isfinite(at[1]) || !std::isfinite(at[2])) return;
    static uint32_t seed = 0x51F15Eu;
    static int told = 0;
    if (own && told < 3) told++, LOGR("light: the player's flash at %.1f %.1f %.1f", at[0], at[1], at[2]);
    std::lock_guard lock(g_mutex);
    seed = seed * 1664525u + 1013904223u;  // no two shots quite the same
    Light(g_flashes, at, 11.0f, strength * (0.85f + 0.3f * float(seed >> 24) / 255.0f), own);
}
void TestMuzzleFlash(const float* at, float seconds) {
    std::lock_guard lock(g_mutex);
    Light(g_flashes, at, 11.0f, 1.0f, false, seconds);
}
void TestExplosionHold(const float* at, float radius, float seconds) {
    std::lock_guard lock(g_mutex);
    Light(g_blasts, at, std::clamp(radius * 4, 18.0f, 45.0f), 1.0f, false, seconds);
}

static const Sky& LevelSky() {
    const uint32_t world = R32(layout::kWorld);
    const int level = world ? G<int8_t>(world + kWorldLevel) : -1;
    return level >= 0 && level < int(std::size(kSky)) ? kSky[level] : kSkyElse;
}
static void SkyWay(float el, float az, float* dir) {
    const float e = el * 0.01745329f, a = az * 0.01745329f;
    dir[0] = std::cos(e) * std::sin(a), dir[1] = std::sin(e), dir[2] = std::cos(e) * std::cos(a);
}

void SkyLight(float* dir, float* rgb, float& shade) {
    const Sky& sky = LevelSky();
    SkyWay(sky.el, sky.az, dir);
    std::memcpy(rgb, sky.rgb, 12);
    shade = sky.shade;
    if (onslaught::Active()) {
        // onslaught's time of day over the level's own light: its shadows stay where they're baked
        const int look = SkyLook();
        if (look == 0) {
            OnslaughtMoon(dir);  // (from where it's drawn)
            rgb[0] = 0.2f, rgb[1] = 0.26f, rgb[2] = 0.4f, shade = 0.88f;
        } else if (look == 1) {
            rgb[0] = 0.3f, rgb[1] = 0.31f, rgb[2] = 0.33f, shade = 0.88f;  // overcast: weak, grey
        } else if (look == 2 && rgb[2] > rgb[0]) {
            rgb[0] = 0.5f, rgb[1] = 0.43f, rgb[2] = 0.34f, shade = 0.85f;  // an afternoon on a level that's night by itself
        }
    }
    // inside, or behind something big, the walls would all be sunlit: what hides the sky is out of the picture's sight
    const float open = g_sky_open.load(std::memory_order_relaxed);
    for (int i = 0; i < 3; i++) rgb[i] *= 0.3f + 0.7f * open;
    shade = shade + (1 - shade) * 0.6f * (1 - open);
}

// the moon onslaught draws, on the side the level's baked shadows are cast from (not the Quest: its sky is left as it was)
void SkyMoonSide(float* dir) {
    const float a = LevelSky().az * 0.01745329f, flat = std::sqrt(dir[0] * dir[0] + dir[2] * dir[2]);
    dir[0] = flat * std::sin(a), dir[2] = flat * std::cos(a);
}

void SkyLightTick(X86Context& ctx) {
    static Clock::time_point last = Clock::now(), asked;
    static float want = 1, open = 1;
    const auto now = Clock::now();
    const float dt = std::chrono::duration<float>(now - last).count();
    last = now;
    // the game's own line test (0x1DAFF0, the static world alone) toward the light, a few times a second, from round
    // the head: 5 lines, so a post or a window's edge doesn't flip it
    const uint32_t world = R32(0x2D45D4), w = R32(layout::kWorld);
    if (world && w && now - asked > std::chrono::milliseconds(60)) {
        asked = now;
        static int turn = 0;
        static bool hit[5] = {};
        static const uint32_t buf = mem::AllocSystem(256, 16);
        static constexpr float kRound[5][2] = {{0, 0}, {1.2f, 0}, {-1.2f, 0}, {0, 1.2f}, {0, -1.2f}};
        float dir[3];
        SkyWay(LevelSky().el, LevelSky().az, dir);
        const float* eye = &G<float>(w + layout::kWorldPlayer + 0x100);
        float* h = static_cast<float*>(HostPtr(buf));
        std::memset(h, 0, 256);
        turn = (turn + 1) % 5;
        h[0] = eye[0] + kRound[turn][0], h[1] = eye[1] + 0.2f, h[2] = eye[2] + kRound[turn][1], h[3] = h[7] = 1;
        for (int i = 0; i < 3; i++) h[4 + i] = h[i] + dir[i] * 80;
        const uint32_t eax = ctx.eax, ecx = ctx.ecx;
        ctx.eax = buf, ctx.ecx = buf + 16;
        hit[turn] = (CallGuest(ctx, 0x1DAFF0, {world, 1, 0, 0, buf + 32}) & 0xFF) != 0;
        ctx.eax = eax, ctx.ecx = ecx;
        int free = 0;
        for (bool x : hit) free += !x;
        want = float(free) / 5;
        static int told = 0;
        if (static float was = -1; want != was && told < 40) told++, was = want, LOGR("lighting: %d of 5 lines to the sky's light free", free);
    }
    open += (want - open) * std::min(1.0f, dt / 0.8f);  // (walking in or out: eased as eyes would)
    g_sky_open.store(open, std::memory_order_relaxed);
}

// the control's "light": the light alone, without a blast (radius: the damage's, as the game's would be)
void TestExplosionLight(const float* at, float radius) {
    std::lock_guard lock(g_mutex);
    for (int i = 0; i < 3; i++) g_pos[i] = at[i];
    g_radius = std::fmin(45.0f, std::fmax(18.0f, radius * 4));
    g_at = Clock::now();
    g_any = true;
    Light(g_blasts, at, g_radius, 1.0f, false);
}

}  // namespace game

// the blast (eax its kind, [esp+8] its place, xmm2 its damage radius): noted, then the game's own
X86_EXTERN_FUNC(__imp__sub_001E0970);
X86_FUNC(sub_001E0970) {
    const uint32_t at = R32(ctx.esp + 8);
    const float r = ctx.xmm[2].f[0];
    // (kind 0x0D: the melee's, 0x1E2F2D: no explosion, no light)
    if (ctx.eax == 0x0D) {
        __imp__sub_001E0970(ctx, base);
        return;
    }
    // (the shooting range's cars: the place put back after, it may be the level's own data)
    float was[3];
    if (at) std::memcpy(was, &G<float>(at), sizeof was);
    const bool moved = at && range::PropsBlast(&G<float>(at));
    if (at) range::Blast(&G<float>(at), r);
    if (at) {
        float p[3] = {G<float>(at), G<float>(at + 4), G<float>(at + 8)};
        if (std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2])) {
            std::lock_guard lock(game::g_mutex);
            for (int i = 0; i < 3; i++) game::g_pos[i] = p[i];
            // the light reaches well past the damage: 4x its radius, 18-45 m (user 2026-12-17: 2x was too small to see)
            game::g_radius = std::fmin(45.0f, std::fmax(18.0f, std::isfinite(r) ? r * 4 : 18.0f));
            game::g_at = game::Clock::now();
            game::g_any = true;
            game::Light(game::g_blasts, p, game::g_radius, 1.0f, false);
        }
        // the hearing dulled, close by (user 2026-12-31): all of it within 2 m, none past 5 to 10 by the blast's size
        if (float me[3]; xr::Stereo() && r > 1.5f && sound::Listener(me)) {
            const float d = std::sqrt((p[0] - me[0]) * (p[0] - me[0]) + (p[1] - me[1]) * (p[1] - me[1]) + (p[2] - me[2]) * (p[2] - me[2]));
            const float reach = std::clamp(r * 1.5f, 5.0f, 10.0f), much = std::clamp((reach - d) / (reach - 2), 0.0f, 1.0f);
            if (much > 0.05f) {
                sound::Muffle(much);
                game::TestEvent("hearing_muffled");
                static int said = 0;
                if (said++ < 20) LOGR("sound: hearing dulled %.0f%%: a blast %.1f m off, radius %.1f", double(much) * 100, double(d), double(r));
            }
        }
        static int told = 0;
        if (told < 30) told++, LOGR("light: blast kind %u at %.1f %.1f %.1f, radius %.1f", ctx.eax, p[0], p[1], p[2], r);
    }
    __imp__sub_001E0970(ctx, base);
    if (moved) std::memcpy(&G<float>(at), was, sizeof was);
}

// The gun and arms while the game's muzzle flash shows (0x2F3C44, set round the gun list's draw for the first 3 frames
// of a shot: 0x1EE976, 0x1EEB26). Its three light setups (0x16EF20, 0x16F070, 0x16F2D0) add a light straight ahead of
// the camera to the probe's harmonics (x +0.5, z +1.25, xz +1.25), which takes as much from what faces the player: the
// gun arm and the stock went black with every shot (user 2026-12-23). Here: a light from the muzzle that only adds,
// k ((1 + n.d) / 2)^2. The setups' own additions are taken off beforehand, where they get the probe (0x164250)
namespace {
std::atomic<float> g_flash_way[3] = {0.0f, 0.0f, 1.0f};
thread_local bool g_flash_setup = false;
constexpr float kFlashOnGun = 1.2f;
}  // namespace
namespace game {
void VrFlashWay(float left, float up, float forward) { g_flash_way[0] = left, g_flash_way[1] = up, g_flash_way[2] = forward; }
}  // namespace game

X86_EXTERN_FUNC(__imp__sub_00164250);
X86_FUNC(sub_00164250) {
    // the harmonics out: the stack's argument xx yy xy, edi xz yz 1, esi x y z
    const uint32_t quad = R32(ctx.esp + 4), mixed = ctx.edi, linear = ctx.esi;
    __imp__sub_00164250(ctx, base);
    if (!g_flash_setup || !G<uint8_t>(0x2F3C44)) return;
    const float x = g_flash_way[0], y = g_flash_way[1], z = g_flash_way[2], k = kFlashOnGun / 4;
    float *q = &G<float>(quad), *m = &G<float>(mixed), *l = &G<float>(linear);
    q[0] += k * (x * x - z * z), q[1] += k * (y * y - z * z), q[2] += 2 * k * x * y;
    m[0] += 2 * k * x * z - 1.25f, m[1] += 2 * k * y * z, m[2] += k * (1 + z * z);
    l[0] += 2 * k * x - 0.5f, l[1] += 2 * k * y, l[2] += 2 * k * z - 1.25f;
}
#define FLASH_SETUP(f)              \
    X86_EXTERN_FUNC(__imp__##f);    \
    X86_FUNC(f) {                   \
        g_flash_setup = true;       \
        __imp__##f(ctx, base);      \
        g_flash_setup = false;      \
    }
FLASH_SETUP(sub_0016EF20)
FLASH_SETUP(sub_0016F070)
FLASH_SETUP(sub_0016F2D0)
