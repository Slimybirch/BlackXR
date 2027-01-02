// Weapons picked up by hand (user 2026-11-20, 2026-12-22): a hand reached to a weapon lying in the world and gripped
// takes it, wherever the player stands. The game takes the pickup in its manager's +0x5848 (the one its own touch test
// 0x1EACE0 found by the player, cleared each tick at 0x1EAF50) when the use button goes down (0x1EC450 -> 0x1C9DD0):
// before that runs, the weapon by a hand is put there, so the game's own pickup, swap and message run for it. The right
// grip is that button already (vr_body.cpp), the left's is made one while it's by a weapon. The gun ends in the gun hand
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>

#include "core/log.h"
#include "game/onslaught.h"
#include "kernel/kernel.h"
#include "xr.h"

namespace game {
bool VrLocalToWorld(const float* local, float* w);  // vr_gun.cpp
bool VrWorldToLocal(const float* w, float* local);  // vr_gun.cpp
bool VrLeftOnGun();                                 // vr_gun.cpp
bool VrGunAway();                                   // vr_grenade.cpp
bool VrMagInHand();                                 // vr_reload.cpp
bool VrRacking();                                   // vr_reload.cpp
bool VrShoulderSwitching();                         // vr_body.cpp
void TestEvent(const std::string& name);            // vr_totest.cpp

namespace {
using kernel::HostPtr;
using kernel::R32;
using kernel::W32;
constexpr uint32_t kManager = 0x2D0D64;
constexpr uint32_t kNear = 0x5848, kNearDist = 0x584C, kUsed = 0x5804, kTable = 0x5844;
constexpr uint32_t kSize = 0x160, kCount = 64;
constexpr uint32_t kPlace = 0xA0, kKind = 0x140, kType = 0x148, kTaken = 0x154;
constexpr uint32_t kKindJumps = 0x1EAF28, kWeaponCase = 0x1EAD69;  // the touch test's switch on the kind
// the grip point this near the weapon's middle (metres), across and in height: the guns are up to a metre long
constexpr float kReach = 0.32f, kReachOver = 0.45f, kReachUnder = 0.25f;  // (over: it lies on the floor)

std::atomic<bool> g_near[2]{};
std::mutex g_lock;
bool g_mark = false;
float g_mark_at[3];
uint32_t g_ours = 0;  // game thread: the pickup put in the manager's this tick

bool Guest(uint32_t p) { return p >= 0x80000000u && p < 0x84000000u; }
uint8_t R8(uint32_t a) { return *static_cast<const uint8_t*>(HostPtr(a)); }

// a weapon the player can take: lying there, and none of its kind carried (the game refuses that one)
bool Takeable(uint32_t pm, uint32_t rec, uint32_t i) {
    if (!R8(pm + kUsed + i) || R8(rec + kTaken)) return false;
    const uint32_t kind = R32(rec + kKind);
    if (kind > 4 || R32(kKindJumps + kind * 4) != kWeaponCase) return false;
    const uint32_t table = R32(pm + kTable), models = table ? R32(table + 8) : 0;
    if (!models) return false;
    const int8_t type = int8_t(R8(models + R8(rec + kType) * 24u + 0x10));
    const uint32_t armoury = R32(0x2D12D0), kinds = armoury ? R32(armoury) : 0;
    return type >= 0 && kinds && type < int(R8(kinds + 1));
}
}  // namespace

// a hand is at a weapon it can take: its grip is the pickup's (vr_body.cpp, vr_gun.cpp)
bool VrPickupNear(int hand) { return g_near[hand].load(std::memory_order_relaxed); }
// render thread: the weapon in reach, in local space (vr_icons.cpp's ring)
bool VrPickupMark(float* local) {
    float w[3];
    {
        std::lock_guard lock(g_lock);
        if (!g_mark) return false;
        std::memcpy(w, g_mark_at, 12);
    }
    return VrWorldToLocal(w, local);
}

// game thread, before the player's controls (hooks.cpp sub_001EC450)
static int g_by = 1;  // whose hand it is
void VrPickupBefore() {
    g_ours = 0;
    bool near_now[2] = {};
    float best = 1e9f, at[3] = {};
    const uint32_t pm = R32(kManager);
    xr::Hand h[2];
    float head[3];
    if (xr::Stereo() && Guest(pm) && xr::Hands(h[0], h[1], head) && !VrShoulderSwitching()) {
        for (int k = 0; k < 2; k++) {
            if (onslaught::LidHand(k)) continue;  // (it lifted the weapon box's lid: let go first)
            if (!h[k].ok || (k == 1 && VrGunAway()) || (k == 0 && (VrLeftOnGun() || VrMagInHand() || VrRacking()))) continue;
            float p[3];
            if (!VrLocalToWorld(h[k].pos, p)) continue;
            for (uint32_t i = 0; i < kCount; i++) {
                const uint32_t rec = pm + i * kSize;
                if (!Takeable(pm, rec, i)) continue;
                float q[3];
                std::memcpy(q, HostPtr(rec + kPlace), 12);
                const float dx = p[0] - q[0], dy = p[1] - q[1], dz = p[2] - q[2];
                if (dx * dx + dz * dz > kReach * kReach || dy > kReachOver || dy < -kReachUnder) continue;
                near_now[k] = true;
                // (the hand that's gripping has the say)
                const float d = dx * dx + dy * dy + dz * dz + (h[k].grip > 0.5f ? 0.0f : 1.0f);
                if (d < best) best = d, g_ours = rec, g_by = k, std::memcpy(at, q, 12);
            }
        }
    }
    for (int k = 0; k < 2; k++) {
        if (near_now[k] && !g_near[k].load(std::memory_order_relaxed)) xr::Pulse(k, 0.25f, 0.03f);
        g_near[k].store(near_now[k], std::memory_order_relaxed);
    }
    {
        std::lock_guard lock(g_lock);
        g_mark = g_ours != 0;
        std::memcpy(g_mark_at, at, 12);
    }
    if (!g_ours) {
        // (the weapon box's gun by a hand in it alone: the game's own reach took it from a step off, a grip still held)
        if (const uint32_t by = Guest(pm) && xr::Stereo() ? R32(pm + kNear) : 0; by >= pm && onslaught::BoxGun(int((by - pm) / kSize))) W32(pm + kNear, 0);
        return;
    }
    W32(pm + kNear, g_ours);
    W32(pm + kNearDist, 0);
}
// after the game's touch test: a weapon by the feet isn't taken by standing there, in the headset a hand must reach it
// (user 2026-12-30: "the only way to do it now"). Its hint goes with it, and shows with a hand in reach
void VrPickupTouch() {
    const uint32_t pm = R32(kManager);
    if (!xr::Stereo() || !Guest(pm) || !R32(pm + kNear)) return;
    W32(pm + kNear, 0);
    static int told = 0;
    if (told++ < 5) LOGR("vr pickup: a weapon by the feet left alone (by hand only)");
}
// and after them
void VrPickupAfter() {
    if (!g_ours || !R8(g_ours + kTaken)) return;
    LOGR("vr pickup: a weapon taken by the %s hand (type %u)", g_by ? "right" : "left", R8(g_ours + kType));
    xr::Pulse(g_by, 0.6f, 0.05f);
    if (!g_by) xr::Pulse(1, 0.3f, 0.03f);  // (the gun's in the right hand then)
    TestEvent("gun_grabbed");
    g_ours = 0;
}
}  // namespace game
