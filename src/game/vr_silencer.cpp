// The silencer (user, 2026-11-26: no inventory, icon or hip): a level's suppressor is fitted by the game when
// picked up. Only a gun type that has had its silencer (picked up for it, or on it) has one. By hand (user 2026-12-18,
// as blackVR's, MIT: no game animation): the off hand's grip at the end of the barrel brings it into the hand and it
// glides onto the muzzle and seats (the gun's flag set, a click); a grip on the fitted silencer pulls it off into the
// hand, gone when let go (still the player's). Our model is drawn while it's in the hand; on the gun the game draws its
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <set>
#include <string>
#include <filesystem>
#include <mutex>

#include "app/app.h"
#include "game/layout.h"
#include "xdk/hle.h"

#include "core/log.h"
#include "xr.h"

using namespace kernel;

namespace game {
bool VrGunLocal(float* A, float* muzzle);  // vr_gun.cpp: the gun's axes and its muzzle in local space, as drawn
bool VrOffHandBusy();  // vr_reload.cpp: the off hand at a launcher's tube or holding a round, lately
bool VrLeftOnGun();    // vr_gun.cpp
bool HudShown();  // hud.cpp: the player's hud is up (in play)
void VrTouch(int hand, float amp);  // vr_gun.cpp: a light touch
bool VrWorldToLocal(const float* w, float* local);  // vr_gun.cpp
bool VrPlayerWorld(float* eye, float* fwd, float* floor_y);  // vr_gun.cpp
void TestEvent(const std::string& name);   // vr_totest.cpp
}  // namespace game
namespace sound {
void Cue(int kind);  // mixer.cpp: our clicks (0 a rack's pull, 1 its release)
}
namespace weapons {
uint8_t WeaponType(uint32_t weapon);  // the gun's type (a silencer fits every gun of its type)
int SuppressorHeld(uint32_t& weapon);  // -1 the held gun takes none, 0 off, 1 on; weapon: the held one
bool RequestSuppressorAnim(bool attach);  // the game's own attach (true) or detach animation
void PickupMessage(int kind);              // the game's pickup message (its sound and line), 4 the suppressors
uint32_t HeldAnim();                       // the held gun's animation (+0xD8: 0x17 attach asked, 0x19 running)
bool CancelSuppressorAttach();             // that attach back to idle, the flag off
void SetSuppressorHeld(bool on);           // the flag on the gun in hand
double LevelSeconds();                     // since this level's play began, -1 none
int LevelId();                             // the level in play
int MissionLevel(int m);                   // mission m's level (0..7)
}  // namespace weapons

namespace game {
namespace {

std::set<uint8_t> g_owned;        // gun types whose silencer the player has: had on (a level's start, a gun picked
                                  // up with one) or picked up for that gun (the suppressor pickup's type). Any gun of
                                  // the type takes it (user 2026-11-28: a newly picked up AK, another object), not
                                  // other types (user 2026-12-06: a silencer is for its own gun)
bool g_grip_was = false;
std::atomic<bool> g_on{false};    // the held gun's silencer is on (for the renderer)
// ours in the off hand (render thread reads, under g_hand_lock): its back end and front, local space
std::mutex g_hand_lock;
bool g_in_hand = false;
float g_hand_rear[3], g_hand_front[3];
constexpr int64_t kGlideMs = 300;  // from the hand onto the muzzle
int state = 0;  // 0 none in the hand, 1 gliding onto the muzzle, 2 pulled off (in the hand till let go)
int64_t g_wait_until = 0;         // the game's own attach or detach runs till then
// a silencer on the ground (the settings' test button lays one 1.2 m ahead, across the way), world space; walked over
// (within 0.7 m across the floor): picked up as a level's
std::atomic<bool> g_lay{false};
std::mutex g_ground_lock;
bool g_ground = false;
float g_ground_at[3], g_ground_dir[3];

constexpr float kGripOn = 0.6f, kGripOff = 0.35f;
constexpr float kSilLength = 0.16f, kSilRadius = 0.016f;
constexpr float kOnReach = 0.07f;      // the off hand this near the silencer's tube grips it (to take it off)
constexpr float kMuzzleReach = 0.07f;  // this near the end of the barrel (to put it on)
// (to put it on: the reach runs from 4 cm behind the muzzle to 10 cm ahead of it, where the silencer goes: user
// 2026-11-29, the AK's hard to make stick)
constexpr float kAttachBack = 0.04f, kAttachAhead = 0.10f;

// mission 2 (user 2026-12-02): it starts with the game's own attach on the pistol (its +0.5 s, the flag set by itself
// again ~7 s on: NOTES 2026-11-24/25). In vr that's called off: the mission starts with the silencer off, a tip says
// to grip the end of the barrel, and that grip runs the same attach
std::atomic<bool> g_m2_tip{false};
int64_t g_m2_keep_off = 0;  // the game's flag taken off again till then (unless our attach asked)

// the game's own in-game hint (its font, size, place in the middle and colour) with our text: what FUN_0012B3C0 does
// for hint N (HINT_INGAME_%d looked up) without the lookup. The hud (*0x2D12E4 +0x0C): +0x22A4 the hint's number
// (only tested against the five that pause the game, 0x28AA80: ours is none of them), +0x2114 its text (UTF-16, 0xC8
// chars), +0x22B0 its colour (the game's: 0.408 0.616 0.459 1); its state machine (0x1315AC) takes it from there.
// Shown only while no hint waits; false if one does
constexpr uint32_t kOurHint = 0x7F00;
bool ShowGameHint(const char* text) {
    uint32_t list = R32(0x2D12E4), hud = list ? R32(list + 0x0C) : 0;
    if (!hud || G<uint16_t>(hud + 0x2114) || !G<uint8_t>(0x2F3B0E)) return false;
    size_t n = std::min<size_t>(std::strlen(text), 0xC7);
    for (size_t i = 0; i < n; i++) G<uint16_t>(hud + 0x2114 + uint32_t(i) * 2) = uint8_t(text[i]);
    G<uint16_t>(hud + 0x2114 + uint32_t(n) * 2) = 0;
    W32(hud + 0x22A4, kOurHint);
    const float colour[4] = {0.40784f, 0.61569f, 0.45882f, 1.0f};
    for (int i = 0; i < 4; i++) G<float>(hud + 0x22B0 + uint32_t(i) * 4) = colour[i];
    return true;
}

// ours taken down: still waiting (+0x22A4 ours), its text cleared; up (+0x2110 ours), the text it draws (+0x1F80,
// copied there by 0x131BDD) emptied, so the rest of its showing draws nothing. Another hint is left alone
void ClearGameHint() {
    uint32_t list = R32(0x2D12E4), hud = list ? R32(list + 0x0C) : 0;
    if (!hud) return;
    if (R32(hud + 0x22A4) == kOurHint) G<uint16_t>(hud + 0x2114) = 0, W32(hud + 0x22A4, ~0u);
    if (R32(hud + 0x2110) == kOurHint) G<uint16_t>(hud + 0x1F80) = 0;
}

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// the distance from p to the segment a..b
float SegDist(const float* p, const float* a, const float* b) {
    float ab[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, ap[3] = {p[0] - a[0], p[1] - a[1], p[2] - a[2]};
    float l2 = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
    float t = l2 > 0 ? std::clamp((ap[0] * ab[0] + ap[1] * ab[1] + ap[2] * ab[2]) / l2, 0.0f, 1.0f) : 0;
    float d[3] = {ap[0] - ab[0] * t, ap[1] - ab[1] * t, ap[2] - ab[2] * t};
    return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

void GroundTick() {
    float eye[3], fwd[3], floor_y;
    if (!HudShown() || !VrPlayerWorld(eye, fwd, &floor_y)) return;
    {
        // dev_spawn_silencer: the test button pressed once, 8 s into play
        static const bool dev = std::filesystem::exists(app::ExeDir() / "dev_spawn_silencer");
        static int64_t first = 0;
        int64_t now = NowMs();
        if (dev && !first) first = now;
        if (dev && first > 0 && now - first > 8000) {
            first = -1;
            g_lay = true;
        }
    }
    std::lock_guard lock(g_ground_lock);
    if (g_lay.exchange(false)) {
        float h = std::sqrt(fwd[0] * fwd[0] + fwd[2] * fwd[2]);
        if (h > 1e-3f) {
            float f[3] = {fwd[0] / h, 0, fwd[2] / h};
            g_ground_at[0] = eye[0] + f[0] * 1.2f, g_ground_at[1] = floor_y + 0.017f, g_ground_at[2] = eye[2] + f[2] * 1.2f;
            g_ground_dir[0] = -f[2], g_ground_dir[1] = 0, g_ground_dir[2] = f[0];
            g_ground = true;
            LOGR("vr silencer: one laid on the ground ahead (%.1f %.1f %.1f)", g_ground_at[0], g_ground_at[1], g_ground_at[2]);
        }
        return;
    }
    if (!g_ground) return;
    float dx = eye[0] - g_ground_at[0], dz = eye[2] - g_ground_at[2], dy = eye[1] - g_ground_at[1];
    if (dx * dx + dz * dz < 0.7f * 0.7f && dy > -0.5f && dy < 2.4f) {
        g_ground = false;
        weapons::PickupMessage(4);
        // as a level's: the game's attach on the gun in hand, if it takes one
        uint32_t weapon = 0;
        if (weapons::SuppressorHeld(weapon) == 0 && weapons::RequestSuppressorAnim(true)) g_owned.insert(weapons::WeaponType(weapon));
        LOGR("vr silencer: picked up from the ground");
        TestEvent("silencer_picked");
    }
}

}  // namespace

// game thread, each tick (weapons.cpp WeaponsTick)
void VrSilencerTick() {
    GroundTick();
    uint32_t weapon = 0;
    int on = weapons::SuppressorHeld(weapon);
    {
        const double t = weapons::LevelSeconds();
        const bool m2 = xr::Active() && t >= 0 && weapons::LevelId() == weapons::MissionLevel(1);
        const int64_t now = NowMs();
        // (a restart of the mission: its clock starts again, the attach comes again)
        static double last_t = -1;
        if (!m2 || t < last_t) g_m2_tip = false, g_m2_keep_off = 0;
        last_t = t;
        // the start's attach (asked or running, not ours: ours sets g_wait_until), in its first 20 s
        const uint32_t anim = weapons::HeldAnim();
        if (m2 && t < 20 && weapon && (anim == 0x17 || anim == 0x19) && now >= g_wait_until && !g_m2_keep_off) {
            weapons::CancelSuppressorAttach();
            g_owned.insert(weapons::WeaponType(weapon));
            g_m2_keep_off = now + 12000;
            g_m2_tip = true;
            LOGR("vr silencer: mission 2's opening attach called off (0x%X at %.1f s): the tip shown", anim, t);
        }
        if (g_m2_keep_off && now < g_m2_keep_off && now >= g_wait_until && weapon &&
            (on == 1 || anim == 0x17 || anim == 0x19)) {
            weapons::CancelSuppressorAttach();
            LOG_FIRST(4, "vr silencer: mission 2: the game's own silencer taken off again");
            on = on == 1 ? 0 : on;
        }
        if (on == 1 && now >= g_wait_until) g_m2_tip = false;  // on: by the grip (or the game's after the window)
        // the tip: the game's hint in the middle of the view (user 2026-12-02: its font and size, no border), once, 1 s
        // after the attach was called off, and gone after 10 s or as soon as the silencer's on, whichever's first; never
        // again once it's been put on (the player isn't pushed to play the mission one way)
        static bool put_on_once = false;
        static int64_t tip_at = 0, shown_at = 0;
        if (on == 1 && g_m2_keep_off == 0 && m2) put_on_once = true;
        if (!g_m2_tip || put_on_once) {
            if (shown_at) ClearGameHint();
            tip_at = shown_at = 0;
            g_m2_tip = false;
        } else if (!tip_at) {
            tip_at = now + 1000;
        } else if (!shown_at && now >= tip_at && on == 0 && HudShown() &&
                   ShowGameHint("Grip the end of the barrel to apply the silencer")) {
            shown_at = now;
            LOGR("vr silencer: mission 2's tip shown");
        } else if (shown_at && (now - shown_at >= 10000 || on == 1)) {
            ClearGameHint();
            g_m2_tip = false;  // (shown_at stays: once a start)
            LOGR("vr silencer: mission 2's tip taken down (%s)", on == 1 ? "the silencer's on" : "10 s up");
        }
    }
    g_on.store(on == 1, std::memory_order_relaxed);
    if (on < 0 || !weapon) {
        // (another gun, or none: what was in the hand is put away)
        if (state) {
            state = 0;
            std::lock_guard lock(g_hand_lock);
            g_in_hand = false;
        }
        return;
    }
    if (on == 1) g_owned.insert(weapons::WeaponType(weapon));
    xr::Hand hand[2];
    float head[3], A[9], muzzle[3];
    if (!xr::Hands(hand[0], hand[1], head) || !hand[0].ok || !VrGunLocal(A, muzzle)) return;
    const xr::Hand& h = hand[0];
    bool grip = g_grip_was ? h.grip > kGripOff : h.grip > kGripOn;
    bool pressed = grip && !g_grip_was;
    g_grip_was = grip;
    int64_t now_ms = NowMs();
    const float fwd[3] = {-A[2], -A[5], -A[8]};  // (the barrel's forward: -z, A's third column)
    auto set_hand = [&](bool in, const float* rear = nullptr, const float* front = nullptr) {
        std::lock_guard lock(g_hand_lock);
        g_in_hand = in;
        if (in) std::memcpy(g_hand_rear, rear, 12), std::memcpy(g_hand_front, front, 12);
    };
    // in the hand: along the controller's pointing, its middle 5 cm ahead of the hand
    auto in_hand = [&](float* rear, float* front) {
        const float* q = h.aim;
        const float v[3] = {0, 0, -1};
        // q v q*: the controller's -z
        const float tx = 2 * (q[1] * v[2] - q[2] * v[1]), ty = 2 * (q[2] * v[0] - q[0] * v[2]), tz = 2 * (q[0] * v[1] - q[1] * v[0]);
        const float d[3] = {v[0] + q[3] * tx + (q[1] * tz - q[2] * ty), v[1] + q[3] * ty + (q[2] * tx - q[0] * tz),
                            v[2] + q[3] * tz + (q[0] * ty - q[1] * tx)};
        for (int i = 0; i < 3; i++) {
            const float mid = h.pos[i] + d[i] * 0.05f;
            rear[i] = mid - d[i] * kSilLength * 0.5f, front[i] = mid + d[i] * kSilLength * 0.5f;
        }
    };
    static int64_t glide_at = 0;
    static float glide_rear[3], glide_front[3];
    if (state == 1) {
        float k = std::clamp(float(now_ms - glide_at) / float(kGlideMs), 0.0f, 1.0f);
        k = k * k * (3 - 2 * k);
        float rear[3], front[3];
        for (int i = 0; i < 3; i++) {
            const float sr = muzzle[i], sf = muzzle[i] + fwd[i] * kSilLength;
            rear[i] = glide_rear[i] + (sr - glide_rear[i]) * k, front[i] = glide_front[i] + (sf - glide_front[i]) * k;
        }
        if (k >= 1) {
            weapons::SetSuppressorHeld(true);
            g_on.store(true, std::memory_order_relaxed);
            set_hand(false);
            state = 0;
            g_m2_keep_off = 0, g_m2_tip = false;
            sound::Cue(1);
            xr::Pulse(0, 0.8f, 0.05f);
            LOGR("vr silencer: seated (no animation)");
            TestEvent("silencer_on");
        } else {
            set_hand(true, rear, front);
        }
        return;
    }
    if (state == 2) {
        if (!grip) {
            set_hand(false);
            state = 0;
            LOGR("vr silencer: let go: put away (still this gun's)");
            return;
        }
        float rear[3], front[3];
        in_hand(rear, front);
        set_hand(true, rear, front);
        return;
    }
    if (!pressed) return;
    // (not while the off hand holds the gun or works the M203's tube, or a round's in it: those grips are theirs)
    if (VrLeftOnGun() || VrOffHandBusy()) {
        LOG_FIRST(6, "vr silencer: a grip left to the gun (on it %d, at the tube or a round %d)", int(VrLeftOnGun()),
                  int(VrOffHandBusy()));
        return;
    }
    float front[3];
    for (int i = 0; i < 3; i++) front[i] = muzzle[i] + fwd[i] * kSilLength;
    float back[3], ahead[3];
    for (int i = 0; i < 3; i++) back[i] = muzzle[i] - fwd[i] * kAttachBack, ahead[i] = muzzle[i] + fwd[i] * kAttachAhead;
    if (on == 1 && SegDist(h.pos, muzzle, front) < kOnReach) {
        weapons::SetSuppressorHeld(false);
        g_on.store(false, std::memory_order_relaxed);
        state = 2;
        float rear[3], fr[3];
        in_hand(rear, fr);
        set_hand(true, rear, fr);
        sound::Cue(0);
        xr::Pulse(0, 0.7f, 0.06f);
        LOGR("vr silencer: gripped: pulled off into the hand (no animation)");
        TestEvent("silencer_off");
    } else if (on == 0 && SegDist(h.pos, back, ahead) < kMuzzleReach && !g_owned.count(weapons::WeaponType(weapon))) {
        LOG_FIRST(6, "vr silencer: the end of the barrel gripped, but no silencer for this gun (type %u)",
                  unsigned(weapons::WeaponType(weapon)));
    } else if (on == 0 && SegDist(h.pos, back, ahead) < kMuzzleReach) {
        in_hand(glide_rear, glide_front);
        glide_at = now_ms;
        state = 1;
        set_hand(true, glide_rear, glide_front);
        xr::Pulse(0, 0.5f, 0.04f);
        LOGR("vr silencer: the end of the barrel gripped: in the hand, gliding on");
    }
}

// any thread: the silencer in the off hand
bool VrSilencerInHand() {
    std::lock_guard lock(g_hand_lock);
    return g_in_hand;
}

// render thread: our silencer's model where it is now (local space): its back end (the thread collar's), its front,
// its radius. Modelled on the user's photo: a matte black tube 16 cm long, 3.2 cm across, a narrower threaded collar
// at the back, two grooves, a vent hole near the front (the filter pass draws it: native/vulkan.cpp Overlay). On the
// muzzle while the held gun's is on, else on the ground if the test laid one
bool VrSilencerPose(float* rear, float* front, float* radius) {
    *radius = kSilRadius;
    {
        std::lock_guard lock(g_hand_lock);
        if (g_in_hand) {
            std::memcpy(rear, g_hand_rear, 12), std::memcpy(front, g_hand_front, 12);
            return true;
        }
    }
    if (!g_on.load(std::memory_order_relaxed)) {
        float at[3], dir[3], wr[3], wf[3];
        {
            std::lock_guard lock(g_ground_lock);
            if (!g_ground) return false;
            std::memcpy(at, g_ground_at, 12);
            std::memcpy(dir, g_ground_dir, 12);
        }
        for (int i = 0; i < 3; i++) wr[i] = at[i] - dir[i] * kSilLength * 0.5f, wf[i] = at[i] + dir[i] * kSilLength * 0.5f;
        return VrWorldToLocal(wr, rear) && VrWorldToLocal(wf, front);
    }
    // on the gun: the game draws its own (user 2026-11-26: ours was a second one on the AK and M16)
    return false;
}

// any thread: a silencer laid on the ground 1.2 m ahead (VR SETTINGS, TESTING, SPAWN A SILENCER: user, for tests):
// walked over, it's picked up as a level's; false if one is lying there already
bool VrSilencerGive() {
    {
        std::lock_guard lock(g_ground_lock);
        if (g_ground) return false;
    }
    g_lay = true;
    return true;
}
// 0 none, 1 on the ground (the button's text)
int VrSilencerWhere() {
    std::lock_guard lock(g_ground_lock);
    return g_ground ? 1 : 0;
}

// the inventory's icon: none now (user)
int VrSilencerIcon() { return -1; }

// game thread: a level's suppressor picked up (its type: the gun it's for, pickup +0x148): that gun's silencer had
void VrSilencerPicked(uint8_t type) {
    uint32_t weapon = 0;
    weapons::SuppressorHeld(weapon);
    g_owned.insert(type);
    LOGR("vr silencer: a suppressor picked up for type %u (the gun in hand's %u)", unsigned(type),
         unsigned(weapons::WeaponType(weapon)));
}

}  // namespace game

// The game's pickup taken (0x1BED90; esi the pickup, its kind at +0x140, 4 a suppressor: NOTES "suppressor pickup
// hunt"): as the game does it (a suppressor fitted with its animation); a light touch in both hands for anything
X86_EXTERN_FUNC(__imp__sub_001BED90);
X86_FUNC(sub_001BED90) {
    uint32_t pickup = ctx.esi;
    const bool suppressor = pickup && (R32(pickup + 0x140) & 0xFF) == 4;  // its kind (4 the suppressors)
    const uint8_t type = pickup ? uint8_t(R32(pickup + 0x148)) : 0;       // the gun it's for
    __imp__sub_001BED90(ctx, base);
    if (suppressor) game::VrSilencerPicked(type);
    if (pickup) {
        game::VrTouch(0, 0.3f);
        game::VrTouch(1, 0.3f);
        game::TestEvent("pickup_felt");
    }
}
