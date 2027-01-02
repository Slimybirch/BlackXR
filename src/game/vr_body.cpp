// blackquest: the player's real height. The view follows the headset up and down (vulkan.cpp, local space); a real
// crouch also crouches the game's player (cover, hit box, speed) by holding its crouch button (left stick click),
// and while that crouch is the headset's, the game's own lowering of the camera is given back so the view drops only
// as far as the player did. The button still crouches the game's way.
#include "game/coop_life.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "app/app.h"
#include "common/menu.h"
#include "game/flash.h"
#include "core/log.h"
#include "core/input.h"
#include "game/layout.h"
#include "game/onslaught.h"
#include "game/coop_control.h"
#include "game/ragdoll.h"
#include "xdk/hle.h"

#include "common/options.h"

#include "xr.h"
namespace d3d {
void VrLookUsed(float yaw, float pitch);
}

using namespace kernel;
using namespace layout;

namespace app {
void SetMenuOpen(bool open);  // src/common/menu.cpp
}

namespace weapons { std::string HeldCode(); uint32_t HeldWeapon(); }  // weapons.cpp
namespace host {
bool UpdateOffer(std::string& tag, std::vector<std::string>& changes);  // native/update.cpp: pcvr's update to offer
bool Updating();
}  // namespace host
namespace game {
bool HudShown();  // hud.cpp: the player's hud drew in the last quarter second (a hint's pause too)
bool VrDevModePress();  // vr_reload.cpp: dev_modeflip's press of the fire-mode button now
void TestEvent(const std::string& name);  // vr_totest.cpp: the test checklist
bool VrM203TriggerTaken();  // vr_reload.cpp: the M203's trigger (the off hand's) kept from the game
bool VrPickupNear(int hand);  // vr_pickup.cpp
bool VrCanStow();  // vr_grenade.cpp
static bool OneGun() { return onslaught::Cursed(onslaught::uOneGun); }  // (its card's drawback: no switching)
void VrStow();
bool VrGunAway();
bool VrGrenadeInHand();   // vr_grenade.cpp
int64_t VrThrownMs();     // vr_grenade.cpp
bool VrGrenadeGrip(bool grip, bool grip_was, const xr::Hand* right, const xr::Hand* left, const float* head, float yaw,
                   bool crouched,
                   input::Pad& pad);  // vr_grenade.cpp
std::atomic<int> g_mode_presses{0};  // the fire-mode button's presses (vr_reload.cpp: the SPAS's own modes)
int VrModePresses() { return g_mode_presses.load(std::memory_order_relaxed); }
std::atomic<bool> g_fire_held{false};  // the game's fire trigger as the pad last gave it (vr_reload.cpp: semi-auto)
bool VrFireHeld() { return g_fire_held.load(std::memory_order_relaxed); }

// the magnum's double action (user 2026-12-09): the trigger's pull draws the hammer back, a full pull drops it and
// fires; let off part way, the next pull draws it again (quick shots). The game gets a press only at the break. The
// hammer's place, 0 down .. 1 cocked, for the renderer (vr_gun.cpp HammerCocked)
std::atomic<float> g_magnum_hammer{0};
float VrMagnumHammer() { return g_magnum_hammer.load(std::memory_order_relaxed); }
void MagnumTrigger(input::Pad& pad) {
    static bool fired = false;
    const std::string code = ::weapons::HeldCode();
    if (code != "MGN" && code != "MG5") {
        fired = false, g_magnum_hammer.store(0, std::memory_order_relaxed);
        return;
    }
    // (it broke at 0.9 and a quick pull that stopped short of it didn't fire: 0.6, user 2026-12-25)
    constexpr float kBreak = 0.6f, kReset = 0.4f, kSlack = 0.08f;  // (the pull's first 8% moves nothing, as a real one)
    const float t = pad.analog[7] / 255.0f;
    if (fired && t < kReset) fired = false;
    else if (!fired && t >= kBreak) fired = true, TestEvent("magnum_double_action");
    pad.analog[7] = fired ? 255 : 0;
    g_magnum_hammer.store(fired ? 0.0f : std::clamp((t - kSlack) / (kBreak - kSlack), 0.0f, 1.0f),
                          std::memory_order_relaxed);
}

namespace {
std::atomic<int64_t> g_shoulder_switch_ms{0};  // when the last weapon switch over the shoulder began (VrShoulderSwitching)

constexpr uint32_t kStance = 0x2E0;    // player: eye height over its position, lower crouched (eye = y + this - 0.2)
constexpr uint16_t kThumbL = 1 << 6;   // pad button: the crouch action's default
constexpr float kCrouchDrop = 0.35f;   // metres under standing height that count as crouching
constexpr float kStandDrop = 0.25f;    // and back over, standing again
constexpr float kStanceSlack = 0.05f;  // the game's stance this near its standing value is standing
constexpr int64_t kTogglePress = 150;  // ms a press is held when the crouch toggles

std::atomic<float> g_lift{0};  // metres the view is raised back, read by the renderer

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

struct Body {
    float top = -1e9f;      // standing head height: the highest seen (local space starts where the session did)
    float stand = 0;        // the game's standing stance, the highest seen
    bool real = false;      // the headset is crouched
    bool ours = false;      // the game's crouch came from the headset
    int64_t press_until = 0;
    // phase 3 look: the game's yaw = body + the head's; the right stick turns the body, the head does the rest
    bool look = false;
    float body = 0;          // degrees
    float written = 0;       // the yaw last written, to find what the game turned since (smooth turning)
    // the game's pitch against the head's, checked on its built view: -1 in every run so far (2026-11-27 logs); it
    // started at 1, so a level began with the look up and down the wrong way till a big enough look turned it
    float pitch_sign = -1;
    float last_pitch = 0;    // the head's pitch last written, radians
    float last_yaw = 0;
    int64_t play_ms = 0;     // the player's view was last built (play, not menus or films)
    bool flicked = false;
    // vr controls in play (user's scheme)
    bool grip_was = false;
    int64_t shoulder_from = 0;     // onslaught: held over the shoulder since (let go soon the next gun, else it's stowed)
    bool grip_switch = false;      // this grip began over the shoulder: a weapon switch, not X
    int64_t switch_until = 0;
    int64_t melee_until = 0, melee_ready = 0;
    bool b_was = false;
    int64_t melee_hide_until = 0;  // the game's melee swing of the gun isn't drawn till then
    int64_t retry_at = 0;   // released standing up: if the game stays down (toggle crouch), one press then
} g;

}  // namespace

// a weapon switch over the shoulder began within the last 1.5 s (hooks.cpp: the weapon on the ground is kept out of
// it, user 2026-12-02: the switch took the gun lying by the player instead of the next one carried)
// over the right shoulder, beside or behind the head: d the hand from the head, yaw the head's
bool VrOverShoulder(const float* d, float yaw) {
    const float right = d[0] * std::cos(yaw) - d[2] * std::sin(yaw), back = d[0] * std::sin(yaw) + d[2] * std::cos(yaw);
    const float e[3] = {right - 0.15f, back - 0.08f, d[1] + 0.08f};
    return e[0] * e[0] + e[1] * e[1] + e[2] * e[2] < 0.12f * 0.12f ||
           (right > 0.02f && back > -0.03f && d[1] > -0.25f && std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) < 0.5f);
}
bool VrShoulderSwitching() {
    const int64_t at = g_shoulder_switch_ms.load(std::memory_order_relaxed);
    return at && NowMs() - at < 1500;
}

std::atomic<int> g_melee_hand{0};
bool VrMeleeHidden() { return NowMs() < g.melee_hide_until; }

// a hand's melee swing asked for (1 the left, 2 the right), taken once by the game thread
void VrDevSwing(int hand) { g_melee_hand = hand + 1; }  // coop_control.cpp "swing"
int VrTakeMelee() { return g_melee_hand.exchange(0, std::memory_order_relaxed); }
void VrToggleGunFingers();  // vr_gun.cpp

bool VrMenuOverPlay(bool hints = false);
bool CoopPageShown();  // options_menu.cpp: the title menu's CO-OP page is up
std::atomic<bool> g_coop_below{false};
bool VrCoopBelow() { return g_coop_below.load(std::memory_order_relaxed); }  // menu.cpp: the co-op panel under it
extern std::atomic<int64_t> g_logic_ms;  // the weapons' logic last ran (below)
// the head angles (radians) the player's camera was last built from, while in play, and kept while the game pauses over
// it (user 2026-11-27: a hint's pause dropped the arms and the fore-grip: the hands lost the look and let go)
bool VrLookAngles(float& yaw, float& pitch) {
    int64_t logic = g_logic_ms.load(std::memory_order_relaxed);
    bool stopped = logic && NowMs() - logic > 100;  // the game's logic paused (a hint, the pause menu)
    if (!g.look || (NowMs() - g.play_ms > 250 && !stopped)) return false;
    yaw = g.last_yaw;
    pitch = g.last_pitch;
    return true;
}

// (and the player's own view height, VR SETTINGS: both the view and the hands with it; seated, the view raised to
// standing: the standing height (calibrated, or the highest seen) less a sitting head's, 0.45 m at least)
std::atomic<float> g_standing{0};  // 1 once the standing height's been calibrated (the menu's DONE)
std::atomic<bool> g_calibrate{false};
std::atomic<float> g_vignette{0};  // 0..1, the edges' darkening now
constexpr float kSeatedRaise = 0.45f;
float VrViewLift() {
    float seated = Opt().vr_seated ? kSeatedRaise : 0;
    float floor_fix = 0;
    // (issue #2, ALVR, 2026-12-18) the view is the headset's local height added to the game's eye, which took local
    // space's origin at the standing head (the Quest's, steamvr's start). Where the floor's known (stage space) it's
    // the head over the floor less the standing height instead, wherever the runtime puts the origin (ALVR's "local
    // floor" put it on the floor: the view 1.5 m up)
    if (float origin; g.top > 0.5f && g.top < 2.6f && xr::LocalOriginHeight(origin)) floor_fix = origin - g.top;
    return g_lift.load(std::memory_order_relaxed) + seated + floor_fix + (float(Opt().vr_view_height) - 20) * 0.01f;
}
void VrCalibrateHeight() { g_calibrate.store(true); }
float VrStandingHeight() { return g_standing.load(std::memory_order_relaxed); }
// the standing head height (the highest seen, in the hands' space), for the grenade take's floor guard
float VrStandTop() { return g.top; }
float VrVignette() { return g_vignette.load(std::memory_order_relaxed); }

// The user's touch scheme in play: the right stick up/down is the d-pad's (firing mode / health pack), the right grip
// is X (pick up, use), the right grip closed with the hand reached back over the right shoulder switches weapon (the
// d-pad's right), and a hit with either hand (fast, away from the head) is melee (B)
constexpr int16_t kStickPress = 20000;
constexpr uint8_t kGripPress = 128;
constexpr float kMeleeSpeed = 2.5f;    // m/s, away from the head
constexpr int64_t kPulse = 120;        // ms a gesture's button is held
constexpr int64_t kMeleeRearm = 600;
constexpr int64_t kMeleeHide = 650;    // ms: about the game's melee swing
// over the shoulder: the hand in a ball just above the right shoulder, a little behind and right of the headset
// (metres from the head's middle, in the head's yaw frame: right, back, up). Small, so the gun hand's own grip
// presses near the face aren't taken for it
constexpr float kShoulderRight = 0.15f, kShoulderBack = 0.08f, kShoulderUp = -0.08f, kShoulderReach = 0.12f;

// the game paused over play (its pause menu): the weapons' logic, which runs every tick of play, hasn't run for a
// while (the title card and the hud's pages don't stop it). The renderer fixes the hud plane in the room then
// (vulkan.cpp HudMatrix)
std::atomic<int64_t> g_logic_ms{0};
// the game's screen blurs off in the headset (a full view blur there is sickening): post mode 1, the reload's and the
// one as a level's title card fades (2026-11-27 log), and 2, a hint's pause (level 1's tips). Put back as the game's
// own reset does (0x2035DF): mode 0, its values from 0x2AD690. Damage's (3, 7), low health's (8), a zoom's (9) kept
void VrNoBlur() {
    uint32_t post = R32(0x2D1990);
    if (!post || !xr::Active()) return;
    uint32_t mode = R32(post + 0x830D4);
    if (mode != 1 && mode != 2) return;
    W32(post + 0x830D4, 0);
    std::memcpy(HostPtr(post + 0x830A0), HostPtr(0x2AD690), 16);
    G<float>(post + 0x830B0) = 0;
}

// when the logic came back after a pause (a gap over 100 ms: a tip's, the pause menu), for a press that ended it
std::atomic<int64_t> g_resumed_ms{0};
void VrLogicTick() {
    int64_t now = NowMs(), was = g_logic_ms.load(std::memory_order_relaxed);
    // (the first tick too: a level's start message, cleared with A, ran no logic before it either, user 2026-12-09)
    if (!was || now - was > 100) g_resumed_ms.store(now, std::memory_order_relaxed);
    g_logic_ms.store(now, std::memory_order_relaxed);
}
int64_t VrSinceResumeMs() {  // since play came back from the last pause (a large number if none)
    int64_t t = g_resumed_ms.load(std::memory_order_relaxed);
    return t ? NowMs() - t : int64_t(1) << 40;
}
// hints too: the game pauses for some (level 1's "red hit ring indicates attack direction"), its hud still up and no
// menu page; not a menu (no settings panel, the hud kept head-locked) unless asked for
std::atomic<bool> g_page_up{false};  // a menu page is up (VrPad, game thread)
std::atomic<bool> g_end_page{false};    // it's onslaught's end (user 2026-12-29: as the pause menu, nothing working behind it)
std::atomic<bool> g_pause_page{false};  // it's the pause menu's (PauseMenu, PauseMenuOptionXbox)
bool VrLogicStopped() {
    int64_t t = g_logic_ms.load(std::memory_order_relaxed);
    return t && NowMs() - t > 100;
}
bool VrMenuOverPlay(bool hints) {
    int64_t t = g_logic_ms.load(std::memory_order_relaxed);
    return t && NowMs() - t > 300 && (hints || g_page_up.load(std::memory_order_relaxed) || !HudShown());
}
// the pause menu's pages over play: alone on the theater screen, in the dark (user 2026-12-26, as blackVR). Sooner than
// the above: a page up is no hitch. Not the failed page: play goes on behind it, it only flickered
bool VrPausePage() {
    if (g_end_page.load(std::memory_order_relaxed)) return true;
    int64_t t = g_logic_ms.load(std::memory_order_relaxed);
    return t && NowMs() - t > 120 && g_pause_page.load(std::memory_order_relaxed);
}

void VrControls(input::Pad& pad) {
    int64_t now = NowMs();
    // the settings panel open: the right stick scrolls it (menu.cpp), so it's not the d-pad's up and down for the
    // game's menu beside it (user 2026-12-02)
    if (app::MenuOpen()) pad.ry = 0;
    if (pad.ry > kStickPress) pad.buttons |= 1 << 0;
    if (pad.ry < -kStickPress) pad.buttons |= 1 << 1;
    // the fire mode's press (the stick up): a very small buzz in the gun hand (user; the game plays the gun's own
    // sound for it)
    static bool mode_was = false;
    bool mode = pad.ry > kStickPress;
    if (mode && !mode_was) xr::Pulse(1, 0.12f, 0.02f), g_mode_presses++, TestEvent("mode_press");
    mode_was = mode;
    pad.ry = 0;
    xr::Hand hand[2];
    float head[3];
    float yaw, pitch;
    bool poses = xr::Hands(hand[0], hand[1], head) && xr::HeadAngles(yaw, pitch);
    // right grip: the touch mapping put it on the black button (analog 4), unused by the game's controls
    bool grip = pad.analog[4] >= kGripPress;
    pad.analog[4] = 0;
    const bool held = grip;  // (as it is, whoever uses it: one still held is no new press)
    // phase 6: grenades at the waist, the gun away, back over the shoulder (vr_grenade.cpp): its grip, when it's ours
    // (a hand at a weapon lying there: its grip takes it, vr_pickup.cpp, not a grenade nor the next gun)
    const bool at_gun = VrPickupNear(1);
    if (!at_gun && VrGrenadeGrip(grip, g.grip_was, poses ? &hand[1] : nullptr, poses ? &hand[0] : nullptr, head, yaw, g.real, pad)) {
        g.grip_was = grip;
        g.grip_switch = false;
        grip = false;
    }
    if (grip && !g.grip_was) {
        g.grip_switch = false;
        if (poses && hand[1].ok && !at_gun) {
            float d[3] = {hand[1].pos[0] - head[0], hand[1].pos[1] - head[1], hand[1].pos[2] - head[2]};
            float right = d[0] * std::cos(yaw) - d[2] * std::sin(yaw);
            float back = d[0] * std::sin(yaw) + d[2] * std::cos(yaw);
            float e[3] = {right - kShoulderRight, back - kShoulderBack, d[1] - kShoulderUp};
            const bool ball = e[0] * e[0] + e[1] * e[1] + e[2] * e[2] < kShoulderReach * kShoulderReach;
            // or anywhere over the right shoulder, beside or behind the head (user 2026-12-02: a reach up over the
            // shoulder missed the 12 cm ball, and by a pickup its grip took the gun on the ground instead): right of
            // the head's middle, no further forward than the face, from chest height up, within an arm's reach
            const float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            const bool over = right > 0.02f && back > -0.03f && d[1] > -0.25f && dist < 0.5f;
            g.grip_switch = ball || over;
            LOGR("vr body: right grip at right %.2f back %.2f up %.2f from the head: %s", right, back, d[1],
                 g.grip_switch ? "a switch over the shoulder" : "not the shoulder");
            if (g.grip_switch) {
                g_shoulder_switch_ms.store(now, std::memory_order_relaxed);
                if (VrCanStow()) g.shoulder_from = now;
                else if (OneGun()) xr::Pulse(1, 0.4f, 0.12f);
                else g.switch_until = now + kPulse;
            }
        }
        if (!g.grip_switch && !at_gun) VrToggleGunFingers();  // own hands: the grip opens or closes the gun hand
    }
    if (g.shoulder_from) {
        constexpr int64_t kStowHold = 450;
        if (!VrCanStow() || VrGunAway()) g.shoulder_from = 0;
        else if (!grip && OneGun()) g.shoulder_from = 0, xr::Pulse(1, 0.4f, 0.12f), onslaught::Say("ONE GUN: NO SWITCHING");
        else if (!grip) g.shoulder_from = 0, g.switch_until = now + kPulse, g_shoulder_switch_ms.store(now, std::memory_order_relaxed);
        else if (now - g.shoulder_from > kStowHold) g.shoulder_from = 0, VrStow();
    }
    // the gun from the back in the hand: a slight buzz as it comes, not at the press (a switch that isn't one: none)
    // (user 2026-12-31: "a slight buzz in the controller when something is grabbed, a gun from your back")
    static uint32_t gun_was = 0;
    if (const uint32_t gun = weapons::HeldWeapon(); gun && gun != gun_was) {
        const int64_t since = now - g_shoulder_switch_ms.load(std::memory_order_relaxed);
        if (gun_was && since < 2500) {
            xr::Pulse(1, 0.4f, 0.04f);
            LOGR("vr body: the gun from the back in the hand, %d ms after the grip", int(since));
            TestEvent("back_gun_felt");
        }
        gun_was = gun;
    }
    g.grip_was = held;
    if (grip && !g.grip_switch && !onslaught::LidHand(1)) pad.analog[2] = 255;
    if (poses && VrPickupNear(0) && hand[0].grip > 0.5f) pad.analog[2] = 255;
    if (now < g.switch_until) pad.buttons |= 1 << 3;
    // melee: a hand's speed away from the head
    for (int h = 0; h < 2 && poses && now >= g.melee_ready; h++) {
        if (!hand[h].ok) continue;
        // (a grenade's throw isn't a swing: user's log 2026-12-23, 7 of 19)
        if (VrGrenadeInHand() || now - VrThrownMs() < 500) continue;
        const float* v = hand[h].vel;
        float d[3] = {hand[h].pos[0] - head[0], hand[h].pos[1] - head[1], hand[h].pos[2] - head[2]};
        float dl = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (dl < 0.05f) continue;
        float away = (v[0] * d[0] + v[1] * d[1] + v[2] * d[2]) / dl;
        if (away > kMeleeSpeed) {
            // (user 2026-12-15: only the hand's own swing, none of the game's: no B, which plays the gun's melee clip
            // and moved both arms) the hit is made where this hand is, on the game thread (coop_world.cpp HandMelee)
            g_melee_hand.store(h + 1, std::memory_order_relaxed);
            g.melee_ready = now + kMeleeRearm;
        }
    }
    if (now < g.melee_until) pad.analog[1] = 255;
    // any melee press (the gesture's or B): the gun and arms hide for the game's swing
    bool b = pad.analog[1] >= kGripPress;
    if (b && !g.b_was) g.melee_hide_until = now + kMeleeHide;
    g.b_was = b;
}

// dev testing without the controllers in hand (files in the app's folder): dev_autostart presses A through the
// menus till play; dev_autofire pulls the trigger now and then in play, dev_automelee hits B
std::atomic<int64_t> g_record_until{0};  // dev_dumpreload
void DevPad(input::Pad& pad) {
    static const bool start = std::filesystem::exists(app::ExeDir() / "dev_autostart");
    static const bool fire = std::filesystem::exists(app::ExeDir() / "dev_autofire");
    int64_t now = NowMs();
    bool play = now - g.play_ms < 2000;
    if (start && !play && now % 1500 < 150) pad.analog[0] = 255;
    if (fire && play && now % 3000 < 400) pad.analog[7] = 255;
    // dev_ragdoll_test: pulls of 0.15 s every 0.45 s while it has a target (semi-autos and the magnum's break too)
    if (play && ragdoll::DevFire()) pad.analog[7] = now % 450 < 150 ? 255 : 0;
    // dev_altfire: the off hand's trigger (the M203's) pulled now and then in play, between dev_autofire's, held as
    // many ms as the file says (300 if none), every 6 s
    static const int alt_ms = [] {
        std::ifstream f(app::ExeDir() / "dev_altfire");
        int ms = 0;
        if (!f) return -1;
        f >> ms;
        return ms > 0 ? ms : 300;
    }();
    if (alt_ms > 0 && play && now % 6000 >= 2000 && now % 6000 < 2000 + alt_ms && !VrM203TriggerTaken())
        pad.analog[6] = 255;  // (not while the M203's trigger is held back, as a real one's)
    // dev_firehold: the trigger held down in play (automatic fire, for catching the flash in a screenshot)
    static const bool hold = std::filesystem::exists(app::ExeDir() / "dev_firehold");
    if (hold && play) pad.analog[7] = 255;
    // dev_rapid: the trigger pulled for 0.12 s every 0.3 s in play, and let go between (fast semi-auto)
    static const bool rapid = std::filesystem::exists(app::ExeDir() / "dev_rapid");
    if (rapid && play) pad.analog[7] = now % 300 < 120 ? 255 : 0;  // over the controller's (it may lie pressed)
    static bool dev_mode_was = false;
    bool dev_mode = play && VrDevModePress();
    if (dev_mode) pad.buttons |= 1;  // dev_modeflip: the d-pad's up (the fire mode)
    if (dev_mode && !dev_mode_was) g_mode_presses++;
    dev_mode_was = dev_mode;
    {
        // the page's name, as it changes (the menus' log)
        uint32_t ui = R32(layout::kUi);
        static std::string last_page;
        std::string page;
        if (ui)
            for (int i = 0; i < 32; i++) {
                char ch = char(G<uint8_t>(ui + layout::kPageName + i));
                if (!ch) break;
                page += ch;
            }
        if (page != last_page) LOGR("vr body: page \"%s\" (play %d, input %d)", page.c_str(), play, ui && layout::InputTaken(ui)), last_page = page;
    }
    // dev_menu: the settings panel opens once, 5 s into play (or 20 s after boot without autostart: the title)
    static const bool menu = std::filesystem::exists(app::ExeDir() / "dev_menu");
    static int64_t boot = now, first_play = 0;
    static bool opened = false;
    if (play && !first_play) first_play = now;
    if (menu && !opened && ((first_play && now - first_play > 5000) || (!start && now - boot > 20000))) {
        opened = true;
        if (!app::MenuOpen()) app::ToggleMenu();
    }
    static const bool melee = std::filesystem::exists(app::ExeDir() / "dev_automelee");
    if (melee && play && now % 2000 < 150) pad.analog[1] = 255;
    // dev_dumpreload: A (reload) tapped every 6 s in play, the renderer recording the gun list's bones for 2.5 s
    // after each tap (phase 5: which bones a reload moves)
    static const bool reload = std::filesystem::exists(app::ExeDir() / "dev_dumpreload");
    // (between dev_autofire's bursts: a firing gun doesn't take the reload)
    int64_t phase = now % 6000;
    if (reload && play && first_play && now - first_play > 6000 && phase >= 1500 && phase < 1650) {
        pad.analog[0] = 255;
        g_record_until.store(now + 3000);
    }
}
bool VrRecording() { return NowMs() < g_record_until.load(); }

// game thread, each pad poll of port 0
// the title's menu page now (the front end's page name; "" in play and loading)
std::string PageName() {
    uint32_t ui = R32(layout::kUi);
    std::string page;
    if (ui)
        for (int i = 0; i < 32; i++) {
            char ch = char(G<uint8_t>(ui + layout::kPageName + i));
            if (!ch) break;
            page += ch;
        }
    return page;
}

void VrPad(input::Pad& pad) {
    DevPad(pad);
    coop::control::Merge(pad);
    if (coop::life::PadCam(pad.lx, pad.ly, pad.rx)) pad.lx = pad.ly = pad.rx = pad.ry = 0;  // down: the camera's
    // the settings panel beside the game's own menus (user: no button combo): the paused game's (its logic stopped,
    // the world still drawn), or a title menu page (on the theater screen; not a film, the boot's or loading)
    if (xr::Active()) {
        static const std::string kNotMenus[] = {"", "FMVPlayer", "BootSequence", "IntroCredits", "BlackIntroSequence",
                                                "memcardmessage"};
        std::string page = PageName();
        g_page_up.store(!page.empty(), std::memory_order_relaxed);
        // (and what it opens, till all are away: ConfirmWarning, asked before RESTART and QUIT)
        g_pause_page.store(page.rfind("PauseMenu", 0) == 0 || (g_pause_page.load(std::memory_order_relaxed) &&
                                                               !page.empty() && page != "MissionFailed"),
                           std::memory_order_relaxed);
        // (and till what's picked there takes the level away: not a look at it between, 3 s at most)
        static int64_t end_seen = 0;
        // (not once the front end's menus are up: the run still counts as ending there, and the stick's left and right
        // were kept from them till the next level: most of the arenas out of reach, user 2027-01-02)
        const bool ending = onslaught::Finishing() && R32(kWorld) && !layout::InFrontEnd();
        if (ending && !page.empty()) end_seen = NowMs();
        const bool end = ending && end_seen && NowMs() - end_seen < 3000;
        if (end != g_end_page.exchange(end)) LOGR("vr body: onslaught's end page %s", end ? "up, alone in the dark: play's buttons and hands off" : "away");
        xr::SetHandsAway(end);
        static bool g_end_trigger = false;
        if (!end) g_end_trigger = false;
        const bool dark = xr::PauseScreen();  // the pause menu on the theater screen: no title menu
        bool title_menu = xr::LastTheater() && !dark && std::find(std::begin(kNotMenus), std::end(kNotMenus), page) ==
                                                   std::end(kNotMenus);
        bool paused = !end && VrMenuOverPlay() && (dark || !xr::LastTheater());
        // (user 2026-12-09: the front end needs no second window: the title menu's own CO-OP and CHEATS pages, the
        // VR settings in its options. The panel shows beside the pause menu, its cheats, and for the first launch's setup)
        // (user 2026-12-09: none on the main menu, but the first launch's setup there before the game, as at first,
        // and again when VR SETTINGS' FIRST LAUNCH SETUP asks)
        // (and under the title menu's CO-OP page, its keyboard, address and players: user 2026-12-09)
        const bool coop_page = title_menu && page.rfind("OptionsMenuXbox", 0) == 0 && CoopPageShown();
        g_coop_below.store(coop_page && Opt().vr_setup_done, std::memory_order_relaxed);
        // (user 2026-12-09: on the right, where the VR settings window was, not under the menu)
        xr::SetPanelBelow(false);
        // (user 2026-12-18) and on the title menus while an update is offered or under way (pcvr: its prompt, in front)
        static std::vector<std::string> unused;
        std::string tag_unused;
        const bool update_up = title_menu && (host::UpdateOffer(tag_unused, unused) || host::Updating());
        bool show = paused || (title_menu && !Opt().vr_setup_done) || coop_page || update_up;
        static bool shown = false;
        if (show != shown) LOGR("vr body: the settings panel %s (page \"%s\")", show ? "beside the menu" : "away", page.c_str()), shown = show;
        app::SetMenuOpen(show);
        if (end) {
            // the menu's buttons alone: the arrows (the left stick too), A, B and start; the game goes on behind it
            // (the trigger is A there, as the page says: once it's been let go of, not one still held from the fight)
            constexpr int kPush = 20000;
            if (pad.analog[7] < 64) g_end_trigger = true;
            else if (g_end_trigger && pad.analog[7] > 128) pad.analog[0] = 255;
            if (pad.ly > kPush) pad.buttons |= 1 << 0;
            if (pad.ly < -kPush) pad.buttons |= 1 << 1;
            pad.buttons &= 0x1F;
            for (int i = 2; i < 8; i++) pad.analog[i] = 0;
            pad.lx = pad.ly = pad.rx = pad.ry = 0;
            g_fire_held.store(false, std::memory_order_relaxed);
            return;
        }
    }
    // in play the head looks up and down; the right stick turns the body, a flick a step (or smoothly: the game's)
    if (NowMs() - g.play_ms < 250) {
        uint32_t snap = Opt().vr_snap_turn;
        if (snap) {
            int x = pad.rx;
            if (!g.flicked && (x > 22000 || x < -22000)) {
                g.flicked = true;
                g.body += x > 0 ? -float(snap) : float(snap);  // yaw grows turning left
            } else if (g.flicked && x < 10000 && x > -10000) {
                g.flicked = false;
            }
            pad.rx = 0;
        } else if (Opt().vr_turn_speed != 100) {
            // the smooth turn's speed (VR SETTINGS): slower, the stick's push scaled down; faster, the game's full
            // turn and the body turned on by the rest (about 90 degrees a second at full push per 100%)
            float k = float(Opt().vr_turn_speed) / 100, x = float(pad.rx) / 32767;
            static int64_t last = NowMs();
            int64_t now = NowMs();
            float dt = std::min(float(now - last) / 1000, 0.1f);
            last = now;
            if (k < 1) pad.rx = int16_t(std::clamp(x * k, -1.0f, 1.0f) * 32767);
            else g.body -= x * (k - 1) * 90.0f * dt;  // yaw grows turning left
        }
    }
    {
        // the comfort vignette: how much the sticks move or (smooth) turn the player, eased
        float want = 0;
        if (Opt().vr_vignette && NowMs() - g.play_ms < 250) {
            float mx = float(pad.lx) / 32767, my = float(pad.ly) / 32767, tx = float(pad.rx) / 32767;
            float move = std::min(1.0f, std::sqrt(mx * mx + my * my));
            float turn = Opt().vr_snap_turn ? 0.0f : std::fabs(tx);
            constexpr float kStrength[] = {0, 0.35f, 0.55f, 0.75f};
            want = std::min(1.0f, std::max(move, turn)) * kStrength[std::min(Opt().vr_vignette, 3u)];
        }
        float v = g_vignette.load(std::memory_order_relaxed);
        g_vignette.store(v + (want - v) * (want > v ? 0.25f : 0.1f), std::memory_order_relaxed);
    }
    if (NowMs() - g.play_ms < 250) VrControls(pad), MagnumTrigger(pad);
    {
        bool held = pad.analog[7] > 64;
        static int flips = 0;
        if (held != g_fire_held.load(std::memory_order_relaxed) && flips < 12)
            flips++, LOGR("vr body: fire trigger %s (pad poll)", held ? "down" : "up");
        g_fire_held.store(held, std::memory_order_relaxed);
    }
    float head;
    uint32_t world = R32(kWorld);
    if (!world || !xr::HeadHeight(head)) {
        g_lift.store(0, std::memory_order_relaxed);
        return;
    }
    float stance = G<float>(world + kWorldPlayer + kStance);
    if (!(stance > 0.3f && stance < 3.0f)) {
        g_lift.store(0, std::memory_order_relaxed);
        return;
    }
    int64_t now = NowMs();
    if (xr::HeightRebased()) g.top = head, g.real = false;  // a recentre: the old standing height means nothing now
    {
        // (issue #2: ALVR's recentre moved the floor with no event, the standing height stale: crouched for good) a
        // head 40 cm off in one tick is the floor moved, not the player: standing taken again from here
        static float last = -1e9f;
        if (last > -1e8f && std::fabs(head - last) > 0.4f) {
            LOGR("vr body: the head's height jumped %.2f -> %.2f m: the floor moved, standing height taken again", last, head);
            g.top = head, g.real = false;
        }
        last = head;
    }
    if (g_calibrate.exchange(false)) {
        g.top = head;  // stood straight: this is standing (not the highest the head was ever lifted)
        g_standing.store(1, std::memory_order_relaxed);
        LOGR("vr body: standing height calibrated, %.2f m", head);
    }
    g.top = std::max(g.top, head);
    g.stand = std::max(g.stand, stance);
    bool game_down = stance < g.stand - kStanceSlack;
    bool was = g.real;
    g.real = !Opt().vr_seated && head < g.top - (g.real ? kStandDrop : kCrouchDrop);
    if (g.real && !was && !game_down) {
        g.ours = true;
        g.retry_at = 0;
    }
    if (!g.real && was && g.ours) g.retry_at = now + 600;
    // held while really crouched: a hold-to-crouch game stays down, a toggle one went down on the press
    bool hold = g.real && g.ours;
    if (g.retry_at && now >= g.retry_at) {
        g.retry_at = 0;
        if (game_down) g.press_until = now + kTogglePress;
    }
    if (hold || now < g.press_until) pad.buttons |= kThumbL;
    if (!g.real && !game_down && now >= g.press_until) g.ours = false;
    g_lift.store(g.ours ? std::max(0.0f, g.stand - stance) : 0.0f, std::memory_order_relaxed);
    static int64_t logged = 0;
    if (now - logged > 5000) {
        logged = now;
        LOGR("vr body: head %.2f top %.2f, stance %.2f stand %.2f, crouch real %d ours %d, lift %.2f", head, g.top,
             stance, g.stand, g.real, g.ours, g_lift.load());
    }
}

// the next look turned to face that way (degrees, the game's yaw), whichever way the head is (onslaught.cpp)
std::atomic<float> g_face{1e9f};
void VrFace(float yaw) { g_face = yaw; }
}  // namespace game

// the player's look before the game builds its view from it (0x1E5FE1 in FUN_001E5FA0; ebx the character, its
// look angles at [+0x324] +0x18 yaw / +0x1C pitch, degrees). The view, the aim and the walking direction follow
// the head; the renderer turns each eye by what the head did since (vulkan.cpp EyeMatrix)
void VrLook(X86Context& ctx, uint8_t*) {
    using namespace game;
    float yaw, pitch;
    uint32_t world = R32(kWorld);
    if (!world || ctx.ebx != world + kWorldPlayer || !xr::HeadAngles(yaw, pitch)) {
        g.look = false;
        return;
    }
    constexpr float kDeg = 57.2957795f;
    constexpr uint32_t kLook = 0x324, kYaw = 0x18, kPitch = 0x1C, kForward = 0xF0;
    uint32_t look = R32(ctx.ebx + kLook);
    if (!look) return;
    float& game_yaw = G<float>(look + kYaw);
    float& game_pitch = G<float>(look + kPitch);
    VrNoBlur();
    // dev_headsweep: the head's yaw swept ±20° every 4 s for the game (the eyes cancel it), logged (dev_looklog's
    // lines): what the game does to the look at a level's start
    static const bool sweep = std::filesystem::exists(app::ExeDir() / "dev_headsweep");
    if (sweep) yaw += 0.35f * std::sin(float(NowMs() % 4000) * 6.2831853f / 4000.0f);
    if (sweep && g.look) {
        static int64_t next = 0;
        float d = game_yaw - g.written;
        if (NowMs() >= next || std::fabs(d) > 0.5f) {
            next = NowMs() + 250;
            LOGR("dev_looklog: head %.1f, the game's %.1f written %.1f (its own turn %.2f), body %.1f", yaw * kDeg,
                 game_yaw, g.written, d, g.body);
        }
    }
    if (!g.look) {
        g.body = game_yaw - yaw * kDeg;
        g.look = true;
    } else {
        // the game's own turn since the last write (smooth turning, scripted turns), wrapped. Not a jump of more than
        // kLookReset in a frame: the game setting the look outright (as a level's title card ends it goes back to
        // the level's start, 24° in a 2026-11-27 log): taken, the view snapped round so the way the head faced became
        // the start's (user: disorienting at the start). Smooth turning is a few degrees a frame
        constexpr float kLookReset = 10.0f;
        float d = game_yaw - g.written;
        d -= 360.0f * std::floor((d + 180.0f) / 360.0f);
        static int told = 0;
        if (std::fabs(d) <= kLookReset) g.body += d;
        else if (told++ < 8) LOGR("vr look: the game set its look %.1f degrees round, not taken", d);
    }
    // the sign of the game's pitch, from the view it built last time: its forward row's height against the head's
    float fy = G<float>(ctx.ebx + kForward + 4);
    // (for half a second on end: a death's camera turns on its own, and flipped the sign every frame)
    static int against = 0;
    if (std::fabs(g.last_pitch) > 0.25f && std::fabs(fy) > 0.15f && (fy > 0) != (g.last_pitch > 0)) against++;
    else against = 0;
    if (against > 36) {
        against = 0;
        g.pitch_sign = -g.pitch_sign;
        LOGR("vr look: the game's pitch runs the other way, sign %.0f", g.pitch_sign);
    }
    // (the shooting range puts the player facing down range: the way the head faces now is that one)
    if (const float face = g_face.exchange(1e9f); face < 1e8f) g.body = face - yaw * kDeg;
    game_yaw = g.body + yaw * kDeg;
    // (the shot's view kick, player +0x4C4: the game takes it off the pitch before this hook and puts it back after
    // (0x1E5FCD / 0x1E5FF1), so writing the head's pitch here leaves the view without it. 2026-11-27: taking it off
    // here as well put a full kick into the view, the other way round (dev_camlog); the gun in the hand keeps it)
    constexpr uint32_t kViewKick = 0x4C4;
    game_pitch = g.pitch_sign * pitch * kDeg;
    // dev_camlog: the look's other angles (+0xCC roll, +0xDC), its eye against the feet, the kick, as they change:
    // where the game's shakes and bob are
    static const bool camlog = std::filesystem::exists(app::ExeDir() / "dev_camlog");
    if (camlog) {
        // the view built last frame (rows +0xD0.., its position +0x100) against the look written then and the feet
        const float fx = G<float>(ctx.ebx + kForward), fy = G<float>(ctx.ebx + kForward + 4),
                    fz = G<float>(ctx.ebx + kForward + 8);
        const float ry = G<float>(ctx.ebx + 0xD0 + 4);  // the right row's height: a roll
        float now[6] = {std::atan2(fx, fz) * kDeg - g.written, std::asin(std::clamp(fy, -1.0f, 1.0f)) * kDeg,
                        ry, G<float>(ctx.ebx + 0x104) - G<float>(ctx.ebx + 0xA4),
                        std::hypot(G<float>(ctx.ebx + 0x100) - G<float>(ctx.ebx + 0xA0),
                                   G<float>(ctx.ebx + 0x108) - G<float>(ctx.ebx + 0xA8)),
                        G<float>(ctx.ebx + kViewKick)};
        static float last[6] = {};
        bool moved = false;
        for (int i = 0; i < 6; i++) moved |= std::fabs(now[i] - last[i]) > 0.01f, last[i] = now[i];
        static int64_t next = 0;
        if (moved || NowMs() >= next)
            LOGR("dev_camlog: built yaw off %.2f pitch %.2f roll row %.3f, eye over feet %.3f out %.3f, kick %.2f",
                 now[0], now[1], now[2], now[3], now[4], now[5]), next = NowMs() + 1000;
    }
    g.written = game_yaw;
    g.last_pitch = pitch;
    g.last_yaw = yaw;
    g.play_ms = NowMs();
    d3d::VrLookUsed(yaw, pitch);
}
