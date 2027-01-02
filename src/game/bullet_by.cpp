// The rounds that go by the player's head (user 2026-12-31: "bullets cracking"; "use the game's own please").
//
// The game has this: an enemy's round that draws its tracer (0x168E20, bl 0; the player's own don't come here) goes on to
// 0x151470 (ecx &from, eax &to, the sounds' manager; ret 4), which finds where its line comes nearest a point half a metre
// ahead of the camera and within 5 m plays one of the level's six "BulletByS" there (0x14DD50; 1 within 1 m, down to 0.1
// at 5). Measured 2026-12-31: 15 rounds by, 15 played, but on flat voices, from nowhere, most at 0.06 to 0.6. In the headset
// the same sounds are played here instead: from where the round went by the head, through the 3D ears, louder.
#include <chrono>
#include <cmath>
#include <cstring>

#include "app/app.h"
#include "core/log.h"
#include "game/audible.h"
#include "sound/host_voice.h"
#include "xdk/hle.h"
#include "xr.h"

using namespace kernel;

namespace game {
bool VrBulletBySound(const float* at, float volume);  // vr_magsound.cpp
bool VrSniperInSound(const float* at, float volume);
void TestEvent(const std::string& name);              // vr_totest.cpp
}

X86_EXTERN_FUNC(__imp__sub_00151470);
X86_FUNC(sub_00151470) {
    float from[3], to[3], me[3];
    if (!xr::Stereo() || !ctx.ecx || !ctx.eax || !sound::Listener(me)) return __imp__sub_00151470(ctx, base);
    std::memcpy(from, HostPtr(ctx.ecx), 12), std::memcpy(to, HostPtr(ctx.eax), 12);
    float way[3], len = 0, along = 0;
    for (int i = 0; i < 3; i++) way[i] = to[i] - from[i], len += way[i] * way[i];
    len = std::sqrt(len);
    if (std::isfinite(len) && len > 1) {
        for (int i = 0; i < 3; i++) way[i] /= len, along += (me[i] - from[i]) * way[i];
        // (by: not one that stopped before the head, in the player or a wall)
        if (along > 1 && along < len - 0.2f) {
            float at[3], d = 0;
            for (int i = 0; i < 3; i++) at[i] = from[i] + way[i] * along, d += (at[i] - me[i]) * (at[i] - me[i]);
            d = std::sqrt(d);
            constexpr float kFar = 5.0f, kNear = 1.0f;
            // (a shotgun's pellets together are one)
            static int64_t last = 0;
            const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
            if (d < kFar && now - last >= 35) {
                const float volume = d < kNear ? 1.0f : 1.0f - 0.75f * (d - kNear) / (kFar - kNear);
                // (well past the ear: a little out from the head, so its side is plain)
                if (d < 0.3f) for (int i = 0; i < 3; i++) at[i] = me[i] + (d > 0.01f ? (at[i] - me[i]) / d * 0.3f : way[i] * 0.3f);
                if (!(audible::Snipers(from) && game::VrSniperInSound(at, std::min(1.0f, volume * 1.3f))) && !game::VrBulletBySound(at, volume)) return __imp__sub_00151470(ctx, base);
                last = now;
                game::TestEvent("bullet_by");
                static int told = 0;
                if (told++ < 20) LOGR("sound: a round by the head, %.2f m off, fired %.0f m away, volume %.2f", double(d), double(along), double(volume));
            }
        }
    }
    ctx.esp += 8;
}
