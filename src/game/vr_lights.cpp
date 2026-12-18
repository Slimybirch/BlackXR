// Explosions light the world around them (user 2026-12-17: "light sources give off light and shadows, as well as
// explosions"; explosions first). The game's blast 0x1E0970 (every explosion's damage and push: grenades, rockets,
// barrels, the level's scripted ones) is caught for its place and size; the renderer (vulkan.cpp) lights each
// world pixel near the newest one, its colour warmed and brightened by distance and facing, fading over ~0.7 s.

#include <chrono>
#include <cmath>
#include <mutex>

#include "core/log.h"
#include "xdk/hle.h"

using namespace kernel;

namespace game {
namespace {
using Clock = std::chrono::steady_clock;
std::mutex g_mutex;
float g_pos[3];
float g_radius = 0;
Clock::time_point g_at;
bool g_any = false;
constexpr float kFade = 1.6f;  // seconds until it's gone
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

// the control's "light": the light alone, without a blast (radius: the damage's, as the game's would be)
void TestExplosionLight(const float* at, float radius) {
    std::lock_guard lock(g_mutex);
    for (int i = 0; i < 3; i++) g_pos[i] = at[i];
    g_radius = std::fmin(45.0f, std::fmax(18.0f, radius * 4));
    g_at = Clock::now();
    g_any = true;
}

}  // namespace game

// the blast (eax its kind, [esp+8] its place, xmm2 its damage radius): noted, then the game's own
X86_EXTERN_FUNC(__imp__sub_001E0970);
X86_FUNC(sub_001E0970) {
    const uint32_t at = R32(ctx.esp + 8);
    const float r = ctx.xmm[2].f[0];
    if (at) {
        float p[3] = {G<float>(at), G<float>(at + 4), G<float>(at + 8)};
        if (std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2])) {
            std::lock_guard lock(game::g_mutex);
            for (int i = 0; i < 3; i++) game::g_pos[i] = p[i];
            // the light reaches well past the damage: 4x its radius, 18-45 m (user 2026-12-17: 2x was too small to see)
            game::g_radius = std::fmin(45.0f, std::fmax(18.0f, std::isfinite(r) ? r * 4 : 18.0f));
            game::g_at = game::Clock::now();
            game::g_any = true;
        }
        static int told = 0;
        if (told < 30) told++, LOGR("light: blast kind %u at %.1f %.1f %.1f, radius %.1f", ctx.eax, p[0], p[1], p[2], r);
    }
    __imp__sub_001E0970(ctx, base);
}

