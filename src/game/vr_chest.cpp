// The magazines on the chest (user 2026-12-22: "different magazines depending on which gun the player holds"): a row
// of the held gun's own at the spot the off hand takes them from (vr_reload.cpp NearChest), as many as the reserve
// fills up to what fits: a rifle's or pistol's three, six of a shotgun's shells, three speed loaders, two of the M249's
// boxes; the launchers' grenades at the waist, where those are taken. The one nearest the hand goes as it's taken.
// The models: the magazine's own triangles copied out of its gun's draw (vulkan.cpp, as a dropped one's), or our mesh
// where the hand holds ours (the SPAS's shell, the M433); vr_gun.cpp VrChestBones puts each on its place.
// The row stays with the body: it turns after the head only once the head is well off it
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>

#include "app/app.h"
#include "core/log.h"
#include "game/vr_chest.h"
#include "xr.h"

namespace game {
namespace {
constexpr float kDown = 0.33f, kAhead = 0.095f;            // from the head's middle (metres): the ammo icon's place
constexpr float kWaistDown = 0.62f, kWaistAhead = 0.13f;  // the grenades', in vr_reload.cpp NearWaist's
constexpr float kTurnFree = 0.6f;                         // rad the head turns before the body follows
constexpr float kLift = 0.02f;                            // the one the hand is at stands out this much

struct Supply {
    std::string code;  // the gun's (B203: the M16's M203)
    ChestKind kind = ChestKind::kNone;
    int want = 0;
    bool filled[kChestSlots] = {};
};
std::mutex g_lock;
Supply g_s;
float g_gap = 0.05f;       // between two, from the model's width (render thread sets it)
float g_yaw = 0;           // the body's, local space
bool g_yaw_ok = false;
int64_t g_drawn_ms = 0;

int64_t Now() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
int Cap(ChestKind k) {
    switch (k) {
        case ChestKind::kShell: return 6;
        case ChestKind::kBox: return 2;
        case ChestKind::kNone: return 0;
        default: return 3;
    }
}
// the body's yaw: the head's once it's kTurnFree off
void Turn() {
    float y, p;
    if (!xr::HeadAngles(y, p)) return;
    float d = std::remainder(y - g_yaw, 6.2831853f);
    // (by time, 62 ms: a fifth a frame at 72 Hz, as it was, and no quicker at 120)
    static auto last = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    const float k = 1 - std::exp(-std::min(std::chrono::duration<float>(now - last).count(), 0.1f) / 0.062f);
    last = now;
    if (!g_yaw_ok || std::fabs(d) > 2.0f) g_yaw = y, g_yaw_ok = true;
    else if (std::fabs(d) > kTurnFree) g_yaw += (d - std::copysign(kTurnFree, d)) * k;
}
// a slot's place in local space (g_lock held)
void Place(int i, const float* head, float* p) {
    const int cap = Cap(g_s.kind);
    const float right = (float(i) - float(cap - 1) / 2) * g_gap;
    const bool waist = g_s.kind == ChestKind::kGrenade;
    float ahead = waist ? kWaistAhead : kAhead, down = waist ? kWaistDown : kDown;
    // (the row bends round the body)
    ahead -= right * right * 1.5f;
    // dev_chest_view "ahead down": the row held out in view (test pictures)
    static const bool dev = std::filesystem::exists(app::ExeDir() / "dev_chest_view");
    if (dev) {
        static float a = 0.5f, d = 0.1f;
        static const bool read = [] { std::ifstream f(app::ExeDir() / "dev_chest_view"); float x, y; if (f >> x >> y) a = x, d = y; return true; }();
        (void)read;
        ahead = a, down = d;
    }
    const float rx = std::cos(g_yaw), rz = -std::sin(g_yaw), fx = -std::sin(g_yaw), fz = -std::cos(g_yaw);
    p[0] = head[0] + rx * right + fx * ahead;
    p[1] = head[1] - down;
    p[2] = head[2] + rz * right + fz * ahead;
}
int Nearest(const float* hand, const float* head, float& dist) {
    int best = -1;
    dist = 1e9f;
    for (int i = 0; i < Cap(g_s.kind); i++) {
        if (!g_s.filled[i]) continue;
        float p[3];
        Place(i, head, p);
        const float d = std::sqrt((hand[0] - p[0]) * (hand[0] - p[0]) + (hand[1] - p[1]) * (hand[1] - p[1]) * 0.1f +
                                  (hand[2] - p[2]) * (hand[2] - p[2]));  // (their height counts less: they're tall)
        if (d < dist) dist = d, best = i;
    }
    return best;
}
}  // namespace

// game thread, each reload tick: the held gun's (kNone: none shown), how many the reserve still fills, and whether one
// is in the hand (the row isn't filled up meanwhile)
void VrChestSupply(const std::string& code, ChestKind kind, int left, bool in_hand) {
    std::lock_guard lock(g_lock);
    const int cap = Cap(kind), want = std::clamp(left, 0, cap);
    if (g_s.code != code || g_s.kind != kind) {
        g_s = Supply{};
        g_s.code = code, g_s.kind = kind;
        in_hand = false;  // a new gun's row is laid out whole
    }
    g_s.want = want;
    int n = 0;
    for (bool f : g_s.filled) n += f;
    // from the middle out
    auto order = [&](int k) { return cap / 2 + ((k & 1) ? -(k + 1) / 2 : k / 2); };
    for (int k = 0; k < cap && n < want && !in_hand; k++) {
        const int i = order(k);
        if (i >= 0 && i < cap && !g_s.filled[i]) g_s.filled[i] = true, n++;
    }
    for (int i = 0; i < cap && n < want && !in_hand; i++)
        if (!g_s.filled[i]) g_s.filled[i] = true, n++;
    for (int k = cap; k-- > 0 && n > want;) {
        const int i = order(k);
        if (i >= 0 && i < cap && g_s.filled[i]) g_s.filled[i] = false, n--;
    }
    for (int i = 0; i < cap && n > want; i++)
        if (g_s.filled[i]) g_s.filled[i] = false, n--;
}
// game thread: the hand (local space) took one
void VrChestTaken(const float* hand, const float* head) {
    std::lock_guard lock(g_lock);
    float d;
    const int i = Nearest(hand, head, d);
    if (i >= 0) g_s.filled[i] = false;
}
// a hand beside the row's outer magazines, past the round zone (vr_reload.cpp NearChest)
bool VrChestReach(const float* hand, const float* head) {
    std::lock_guard lock(g_lock);
    if (g_s.kind == ChestKind::kNone || g_s.kind == ChestKind::kGrenade || Now() - g_drawn_ms > 300) return false;
    float d;
    const float down = head[1] - hand[1];
    return Nearest(hand, head, d) >= 0 && d < 0.07f && down > 0.15f && down < 0.50f;
}
// the row was drawn just now (vr_icons.cpp: the ammo icon stands down)
bool VrChestShown() {
    std::lock_guard lock(g_lock);
    return Now() - g_drawn_ms < 300;
}
// render thread: what to draw now, each one's place in local space
ChestRow VrChestRow() {
    ChestRow r;
    xr::Hand left{}, right{};
    float head[3];
    if (!xr::Hands(left, right, head)) return r;
    std::lock_guard lock(g_lock);
    Turn();
    r.code = g_s.code, r.kind = g_s.kind, r.yaw = g_yaw;
    float d = 1e9f;
    const int near_i = left.ok ? Nearest(left.pos, head, d) : -1;
    for (int i = 0; i < Cap(g_s.kind); i++) {
        if (!g_s.filled[i]) continue;
        float* p = r.at[r.n++];
        Place(i, head, p);
        if (i == near_i && d < 0.12f) p[1] += kLift;
    }
    if (r.n) g_drawn_ms = Now();
    return r;
}
// render thread: the model's width across the row
void VrChestWidth(float w) {
    std::lock_guard lock(g_lock);
    g_gap = std::clamp(w + 0.008f, 0.02f, 0.085f);
}
}  // namespace game
