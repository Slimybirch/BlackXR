// phase 6: grenades thrown by hand (user's design: taken by a grip low across the waist, the gun leaving the hand;
// let go while throwing and it flies from the hand with the hand's speed, the game's fuse starting then). Here: a
// throw asked for (the release) and taken by the weapon state machine's wrapper (hooks.cpp), which makes the
// grenade itself through the game's own maker (FUN_001DD000) with the hand's place and speed in the world, the
// count taken as the game's throw takes it. The game's throw animation never runs
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "app/app.h"
#include "core/input.h"
#include "core/log.h"
#include "game/layout.h"
#include "game/onslaught.h"
#include "game/range.h"
#include "game/ragdoll.h"
#include "game/vr_cards.h"
#include "xdk/hle.h"
#include "xr.h"

using namespace kernel;
using namespace layout;

namespace sound {
void CuePcm(const int16_t* p, uint32_t frames, uint32_t rate, float gain, float l = 1, float r = 1);  // mixer.cpp
}
namespace weapons {
bool DiscFile(const std::string& path, std::vector<uint8_t>& out);  // weapons.cpp: a file from the disc
uint32_t HeldWeapon();
}

namespace game {
void TestEvent(const std::string& name);  // vr_totest.cpp
bool VrHandWorld(int hand, float* pos, float* vel);  // vr_gun.cpp: a hand's grip in the game's world, metres

namespace {
// the hand's speed as thrown: 1.5 times up to 4 m/s (a toss), the gain growing 0.25 a m/s past it, at most 40 m/s
// (user 2026-11-26: "I want to really lob grenades"; the game's gravity is about 20 m/s2, twice the earth's, so 1.5
// times a hard 8 m/s throw carried 7 m at most. Now 8 m/s leaves at 20, about 20 m; 10 at 30). The game itself
// keeps a grenade's speed (a 38 m/s test throw flew straight till it hit a wall: logged)
constexpr float kThrowGain = 1.5f, kThrowFrom = 4.0f, kThrowGrow = 0.25f, kThrowMax = 40.0f;
// the throw's speed: the fastest the hand went in this long before it let go (at the release the arm has already
// slowed: user, the throws all went the same way short)
constexpr int64_t kPeakMs = 150;
struct Sample {
    int64_t ms;
    float vel[3];
};
std::mutex g_samples_lock;
std::vector<Sample> g_samples;  // while a grenade's held, the hand's world velocity each poll
std::vector<std::pair<int64_t, float>> g_hand_speeds;  // (the same lock) its speed in the room
std::atomic<int> g_throw_hand{-1};  // a throw asked for, from this hand; -1 none
std::atomic<int64_t> g_thrown_ms{0};
int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
}  // namespace
// steady ms of the last grenade made by hand (vulkan.cpp's dev_drawdiff)
int64_t VrThrownMs() { return g_thrown_ms.load(); }

namespace {
// the throw's sound (user: as the grenade leaves the hand, only then): the game's own, /sound/pcm/GrdPin.dav (a RIFF
// WAVE, 16-bit mono PCM, 48 kHz: the only grenade sound on the disc, which its throw animation played), read once
void PlayThrowSound() {
    static std::vector<uint8_t> wav;
    static bool tried = false;
    if (!tried) {
        tried = true;
        if (!weapons::DiscFile("sound\\pcm\\GrdPin.dav", wav)) LOGR("vr grenade: no GrdPin.dav on the disc");
    }
    // its chunks: fmt (channels, rate, bits), data
    uint32_t rate = 0, channels = 0, bits = 0;
    for (size_t o = 12; o + 8 <= wav.size();) {
        uint32_t len;
        std::memcpy(&len, &wav[o + 4], 4);
        if (!std::memcmp(&wav[o], "fmt ", 4) && o + 24 <= wav.size()) {
            channels = wav[o + 10] | wav[o + 11] << 8;
            std::memcpy(&rate, &wav[o + 12], 4);
            bits = wav[o + 22] | wav[o + 23] << 8;
        } else if (!std::memcmp(&wav[o], "data", 4) && channels == 1 && bits == 16) {
            uint32_t n = uint32_t(std::min<size_t>(len, wav.size() - o - 8) / 2);
            sound::CuePcm(reinterpret_cast<const int16_t*>(&wav[o + 8]), n, rate, 1.0f);
            return;
        }
        o += 8 + len + (len & 1);
    }
}
}  // namespace

// any thread: throw now from this hand (its place and speed when the game thread takes it, within the frame)
void VrRequestThrow(int hand) { g_throw_hand.store(hand); }

// game thread (the player's weapon each frame): a throw asked for, its place and velocity in the world (metres,
// m/s); false: none
bool VrTakeThrow(float* pos, float* vel) {
    int hand = g_throw_hand.exchange(-1);
    if (hand < 0) return false;
    if (!VrHandWorld(hand, pos, vel) && !(ragdoll::DevThrowFrom(pos) && (vel[0] = vel[1] = vel[2] = 0, true))) {
        LOGR("vr grenade: a throw asked for, the hand not known: none");
        return false;
    }
    {
        // the peak of the swing's last kPeakMs, if faster than now
        std::lock_guard lock(g_samples_lock);
        int64_t now = NowMs();
        float best = vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2];
        for (const Sample& s : g_samples) {
            float sp = s.vel[0] * s.vel[0] + s.vel[1] * s.vel[1] + s.vel[2] * s.vel[2];
            if (now - s.ms <= kPeakMs + 50 && sp > best) best = sp, std::memcpy(vel, s.vel, 12);
        }
        g_samples.clear();
    }
    float hand_speed = std::sqrt(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]);
    float gain = kThrowGain + kThrowGrow * std::max(0.0f, hand_speed - kThrowFrom);
    gain = std::min(gain, hand_speed > 1e-3f ? kThrowMax / hand_speed : gain);
    // (user 2026-12-09: 35% faster out of the hand, the cap with it)
    constexpr float kThrowBoost = 1.35f;
    gain = std::min(gain * kThrowBoost, hand_speed > 1e-3f ? kThrowMax * kThrowBoost / hand_speed : gain * kThrowBoost);
    for (int i = 0; i < 3; i++) vel[i] *= gain;
    if (float t[3]; ragdoll::DevTarget(t)) {
        // dev_ragdoll_test: lobbed to land at its target in 0.9 s
        constexpr float kT = 0.9f;
        for (int i = 0; i < 3; i++) vel[i] = (t[i] - pos[i]) / kT;
        vel[1] += 4.9f * kT;
    }
    g_thrown_ms = NowMs();
    PlayThrowSound();
    LOGR("vr grenade: thrown from %.2f %.2f %.2f at %.2f %.2f %.2f m/s (the hand %.1f m/s, x%.2f)", pos[0], pos[1], pos[2],
         vel[0], vel[1], vel[2], hand_speed, gain);
    return true;
}

// the right hand: the gun, a grenade (the gun away), or empty after a throw till a grip over the right shoulder
enum Hold { kHoldGun, kHoldGrenade, kHoldEmpty, kHoldCards };
namespace {
std::atomic<int> g_hold{kHoldGun};
std::atomic<int> g_nade_hand{1};  // the hand holding the grenade (0 left: user 2026-12-09, taken at the left hip)
// where the right grip takes a grenade (user): the right hip, and standing also a band across the front of the
// waist under the headset; metres from the head in its yaw frame (right, forward, down). Crouched the hip is nearer
// the head, and the band is off (no grenade taken by a crouch's hand at the knees)
constexpr float kHipRight0 = 0.12f, kHipRight1 = 0.32f, kHipFwd0 = -0.15f, kHipFwd1 = 0.15f;
constexpr float kHipDown0 = 0.55f, kHipDown1 = 0.85f, kHipDownCrouch0 = 0.40f, kHipDownCrouch1 = 0.70f;
// (user 2026-12-30: too easily taken by accident: the band 0.40 -> 0.30 across, 0.25 -> 0.20 forward, and the grip held)
constexpr float kBandRight0 = -0.15f, kBandRight1 = 0.15f, kBandFwd0 = -0.05f, kBandFwd1 = 0.20f;
constexpr int64_t kTakeHold = 150;  // ms the grip is held before a grenade's out (his accident's grip: 180 ms, let go)
// let go at the belt (either zone, this much wider) by a hand slower than this (m/s): back on it, not thrown
constexpr float kBackSlack = 0.08f, kBackSpeed = 1.2f;
constexpr float kBandDown0 = 0.48f, kBandDown1 = 0.75f;
// over the right shoulder (the weapon switch's ball, vr_body.cpp): the gun back
constexpr float kShoulderRight = 0.15f, kShoulderBack = 0.08f, kShoulderUp = -0.08f, kShoulderReach = 0.12f;

bool AtWaist(const float* d, float yaw, bool crouched);
bool AtLeftHip(const float* d, float yaw, bool crouched);
// at the belt, the zones widened by kBackSlack: any of its corners in one
bool AtBelt(const float* d, float yaw, bool crouched) {
    for (int i = 0; i < 27; i++) {
        const float e[3] = {d[0] + float(i % 3 - 1) * kBackSlack, d[1] + float(i / 3 % 3 - 1) * kBackSlack, d[2] + float(i / 9 - 1) * kBackSlack};
        if (AtWaist(e, yaw, crouched) || AtLeftHip(e, yaw, crouched)) return true;
    }
    return false;
}
bool AtWaist(const float* d, float yaw, bool crouched) {
    float right = d[0] * std::cos(yaw) - d[2] * std::sin(yaw), fwd = -(d[0] * std::sin(yaw) + d[2] * std::cos(yaw));
    float down = -d[1];
    bool hip = right > kHipRight0 && right < kHipRight1 && fwd > kHipFwd0 && fwd < kHipFwd1 &&
               down > (crouched ? kHipDownCrouch0 : kHipDown0) && down < (crouched ? kHipDownCrouch1 : kHipDown1);
    bool band = !crouched && right > kBandRight0 && right < kBandRight1 && fwd > kBandFwd0 && fwd < kBandFwd1 &&
                down > kBandDown0 && down < kBandDown1;
    return hip || band;
}
// the left hip: the right one's mirror (not the band: the launchers' rounds are taken low in front by the left hand)
bool AtLeftHip(const float* d, float yaw, bool crouched) {
    float right = d[0] * std::cos(yaw) - d[2] * std::sin(yaw), fwd = -(d[0] * std::sin(yaw) + d[2] * std::cos(yaw));
    float down = -d[1];
    return -right > kHipRight0 && -right < kHipRight1 && fwd > kHipFwd0 && fwd < kHipFwd1 &&
           down > (crouched ? kHipDownCrouch0 : kHipDown0) && down < (crouched ? kHipDownCrouch1 : kHipDown1);
}
bool AtShoulder(const float* d, float yaw) {
    float right = d[0] * std::cos(yaw) - d[2] * std::sin(yaw), back = d[0] * std::sin(yaw) + d[2] * std::cos(yaw);
    float e[3] = {right - kShoulderRight, back - kShoulderBack, d[1] - kShoulderUp};
    return e[0] * e[0] + e[1] * e[1] + e[2] * e[2] < kShoulderReach * kShoulderReach;
}
}  // namespace

// the gun isn't in the hand (a grenade, or empty): not drawn, not fired, nothing of its reload (hooks.cpp,
// vr_reload.cpp)
bool VrGunAway() { return xr::Active() && g_hold.load(std::memory_order_relaxed) != kHoldGun; }
// onslaught (user 2026-12-29): the grip held over the shoulder puts the gun away, the hand free for the cards; pressed
// there again it's back, and so is one picked up
std::atomic<int> g_after_nade{kHoldGun};
std::atomic<uint32_t> g_stowed_gun{0};
bool VrCanStow() { return onslaught::Active() && !range::Active(); }
bool VrStowed() { return g_hold.load(std::memory_order_relaxed) == kHoldCards; }
void VrStow() {
    if (g_hold != kHoldGun) return;
    g_stowed_gun = weapons::HeldWeapon();
    g_hold = kHoldCards;
    xr::Pulse(1, 0.6f, 0.08f);
    LOGR("vr cards: the gun stowed");
    TestEvent("gun_stowed");
}
void VrUnstow() { g_stowed_gun = 0; }  // (back in the hand at the next pad: a death)
bool VrGrenadeInHand() { return g_hold.load(std::memory_order_relaxed) == kHoldGrenade; }
int VrGrenadeHand() { return g_nade_hand.load(std::memory_order_relaxed); }

// game thread, each pad poll (vr_body.cpp, before the right grip's own uses): the right grip at the waist takes a
// grenade (the game has one: character +0x286), held while the grip is; let go, thrown; empty, a grip over the right
// shoulder brings the gun back. true: the grip was ours this poll (its other uses skipped)
// the last poll's crouch (vr_icons.cpp's grenade zone: the hip's lower standing)
std::atomic<bool> g_crouched_last{false};
// render thread (vr_icons.cpp): the right hand where a grenade is taken (the grenade icon grows)
bool VrGrenadeZone(const xr::Hand& h, const float* head) {
    float yaw, pitch;
    if (!h.ok || !xr::HeadAngles(yaw, pitch)) return false;
    const float d[3] = {h.pos[0] - head[0], h.pos[1] - head[1], h.pos[2] - head[2]};
    return AtWaist(d, yaw, g_crouched_last.load(std::memory_order_relaxed));
}
bool VrCrouchedLast() { return g_crouched_last.load(std::memory_order_relaxed); }

bool VrOverShoulder(const float* d, float yaw);  // vr_body.cpp
bool VrOffHandBusy();  // vr_reload.cpp: the off hand at a reload
float VrStandTop();    // vr_body.cpp: the standing head height
bool VrMagInHand();
bool VrLeftOnGun();    // vr_gun.cpp

bool VrGrenadeGrip(bool grip, bool grip_was, const xr::Hand* right, const xr::Hand* left, const float* head, float yaw,
                   bool crouched, input::Pad& pad) {
    g_crouched_last.store(crouched, std::memory_order_relaxed);
    bool press = grip && !grip_was;
    // the left hand's grip (its button's level, the controller's own): pressed at the left hip, a grenade in it
    static bool lgrip_was = false;
    const bool lgrip = left && left->ok && left->grip >= 0.6f, lpress = lgrip && !lgrip_was;
    lgrip_was = lgrip;
    float d[3] = {};
    if (right && right->ok)
        for (int i = 0; i < 3; i++) d[i] = right->pos[i] - head[i];
    int hold = g_hold.load();
    bool ours = false;
    // onslaught's: stowed
    if (hold == kHoldCards) {
        const bool here = press && right && right->ok && VrOverShoulder(d, yaw) && !CardsBusy();
        if (here || !VrCanStow() || weapons::HeldWeapon() != g_stowed_gun) {
            g_hold = hold = kHoldGun;
            xr::Pulse(1, 0.4f, 0.04f);
            LOGR("vr cards: the gun back in the hand (%s)", here ? "over the shoulder" : "another gun");
            pad.analog[7] = 0;
            return true;
        }
        ours = true;
    }
    float dl[3] = {};
    if (left && left->ok)
        for (int i = 0; i < 3; i++) dl[i] = left->pos[i] - head[i];
    // (user 2026-12-15: a grenade was taken when reaching down for a weapon on the ground: stooping brings the head
    // down too, which put the hand near the floor in the waist zone) no grenade from a hand this near the floor: more
    // than kFloorGuard under the standing head height, about 0.45 m over the floor; the hip stays over it even crouched
    constexpr float kFloorGuard = 1.25f;
    // (user 2026-12-17: pcvr took no grenade, "2.46 m under") the standing top is read in the head's height frame (on
    // pcvr the floor, stage space) but the hands are in local space (steamvr's origin at the head): measure a hand
    // from the head, then put it in the top's frame
    const float top = VrStandTop();
    float head_y = head[1];
    xr::HeadHeight(head_y);
    const auto hand_y = [&](const xr::Hand* h) { return h->pos[1] - head[1] + head_y; };
    const bool low = right && right->ok && top > -1e8f && hand_y(right) < top - kFloorGuard;
    if (press && low && AtWaist(d, yaw, crouched)) LOGR("vr grenade: no take, the hand %.2f m under the standing head (reaching down)", double(top - hand_y(right)));
    const bool right_at = press && right && right->ok && !low && AtWaist(d, yaw, crouched);
    const bool left_low = left && left->ok && top > -1e8f && hand_y(left) < top - kFloorGuard;
    const bool left_at = !right_at && lpress && !left_low && AtLeftHip(dl, yaw, crouched) && !VrOffHandBusy() &&
                           !VrMagInHand() && !VrLeftOnGun();
    // the grip begun there, held kTakeHold: then it's taken, wherever the hand is by now
    static int64_t begun = 0;
    static int begun_by = 1;
    static int64_t polled = 0;  // (not asked for a while, a hand at a weapon: that grip's forgotten)
    if (NowMs() - polled > 100) begun = 0;
    polled = NowMs();
    if (right_at || left_at) begun = NowMs(), begun_by = right_at ? 1 : 0;
    if (begun && (hold == kHoldGrenade || (begun_by == 1 ? !grip : !lgrip))) begun = 0;
    const bool take = begun && NowMs() - begun >= kTakeHold;
    const bool right_take = take && begun_by == 1, left_take = take && begun_by == 0;
    if (begun && begun_by == 1) ours = true;  // (no other use of that grip meanwhile)
    if (take) begun = 0;
    if ((hold == kHoldGun || (hold == kHoldCards && !CardsBusy())) && (right_take || left_take)) {
        uint32_t me = R32(kWorld) ? R32(kWorld) + kWorldPlayer : 0;  // the player
        if (me && G<uint16_t>(me + 0x286) > 0) {
            g_after_nade = hold;
            g_hold = hold = kHoldGrenade;
            g_nade_hand = right_take ? 1 : 0;
            xr::Pulse(right_take ? 1 : 0, 0.5f, 0.04f);
            LOGR("vr grenade: taken at the %s (%u left), the gun away", right_take ? "waist" : "left hip",
                 G<uint16_t>(me + 0x286));
            ours = ours || right_take;
        }
    } else if (hold == kHoldGrenade) {
        const int nh = g_nade_hand.load();
        ours = true;
        float p[3], v[3];
        if (VrHandWorld(nh, p, v)) {
            std::lock_guard lock(g_samples_lock);
            int64_t now = NowMs();
            g_samples.push_back({now, {v[0], v[1], v[2]}});
            while (!g_samples.empty() && now - g_samples.front().ms > kPeakMs) g_samples.erase(g_samples.begin());
        }
        // (the hand's own speed, the player's walk not in it: what tells a throw from putting it back)
        if (const xr::Hand* h = nh == 1 ? right : left; h && h->ok) {
            std::lock_guard lock(g_samples_lock);
            g_hand_speeds.push_back({NowMs(), std::sqrt(h->vel[0] * h->vel[0] + h->vel[1] * h->vel[1] + h->vel[2] * h->vel[2])});
            while (NowMs() - g_hand_speeds.front().first > kPeakMs) g_hand_speeds.erase(g_hand_speeds.begin());
        }
        if (nh == 1 ? !grip : !lgrip) {
            // (user 2026-12-30) put back on the belt: none thrown, none used
            const xr::Hand* h = nh == 1 ? right : left;
            float fast = h ? std::sqrt(h->vel[0] * h->vel[0] + h->vel[1] * h->vel[1] + h->vel[2] * h->vel[2]) : 99.0f;
            const bool belt = h && h->ok && AtBelt(nh == 1 ? d : dl, yaw, crouched);
            {
                std::lock_guard lock(g_samples_lock);
                for (const auto& s : g_hand_speeds) if (NowMs() - s.first <= kPeakMs) fast = std::max(fast, s.second);
                if (belt && fast < kBackSpeed) g_samples.clear();
                g_hand_speeds.clear();
            }
            if (belt && fast < kBackSpeed) {
                xr::Pulse(nh, 0.4f, 0.05f);
                LOGR("vr grenade: put back on the belt (the hand %.1f m/s)", double(fast));
                TestEvent("grenade_back");
            } else {
                // thrown, and the gun's back in the hand at once (user: no second grenade can be thrown with it)
                LOGR("vr grenade: let go %s the belt, the hand %.1f m/s", belt ? "at" : "off", double(fast));
                VrRequestThrow(nh);
            }
            g_hold = hold = g_after_nade.load();  // (stowed: still)
        }
    } else if (hold == kHoldEmpty) {
        ours = true;
        if (press && right && right->ok && AtShoulder(d, yaw)) {
            g_hold = hold = kHoldGun;
            xr::Pulse(1, 0.4f, 0.04f);
            LOGR("vr grenade: the gun back from over the shoulder");
        }
    }
    // dev_throw: a throw every 6 s in play, from the right hand (no grip: to see grenades made without controllers)
    static const bool dev_throw = std::filesystem::exists(app::ExeDir() / "dev_throw");
    static int64_t dev_next = 0;
    if (dev_throw && NowMs() > dev_next) {
        uint32_t me = R32(kWorld) ? R32(kWorld) + kWorldPlayer : 0;
        if (me && !G<uint16_t>(me + 0x286)) G<uint16_t>(me + 0x286) = 3;  // (the first level gives none)
        if (dev_next) VrRequestThrow(1);
        dev_next = NowMs() + 6000;
    }
    if (hold != kHoldGun) pad.analog[7] = 0;  // no gun to fire
    return ours;
}

}  // namespace game
