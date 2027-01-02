// blackquest phase 4: the gun in the hand. The game still poses its first person list (gun, arms) ahead of its
// camera; the renderer moves it by a rigid transform K from the gun's own frame to the right controller
// (vulkan.cpp EyeMatrix). The gun's frame is its muzzle locator's, so whatever the game's animation does to the gun
// (kick, sway, the melee swing) is taken back out and the gun stays put in the hand. The arms are one mesh: split by
// a plane between the hands, the left arm goes to the left controller. The player's bullets, the flash sprite and
// the gun's effects go through the same K.
// frames: C is the game camera's in openxr axes (x right, y up, z back), metres. A local-space point q is
// U^T (q + raise) in C, U = Ry(yaw) Rx(pitch) of the head angles the camera was built from (vr_body.cpp VrLook).
// The game's camera rows (player +0xD0) are renderware's: right row = left on screen, up, at (det +1, user's view)
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "game/dev_file.h"
#include "app/app.h"
#ifndef __ANDROID__
#include <SDL3/SDL_filesystem.h>
#endif
#include "common/options.h"
#include "core/log.h"
#include "d3d/stereo.h"
#include "game/gun_mesh.h"
#include "game/world_guns.h"
#include "game/layout.h"
#include "game/ragdoll.h"
#include "game/stock_bake.h"
#include "game/vr_lights.h"
#include "game/vr_stocks.h"
#include "xdk/hle.h"

#include "game/vr_chest.h"
#include "game/vr_cards.h"
#include "game/vr_dual.h"
#include "game/onslaught.h"
#include "xr.h"

using namespace kernel;
using namespace layout;

namespace d3d {
void VrGunUsed(const float* frame);  // d3d8.cpp: transform slot 4 [5..15]
}
namespace weapons {
std::string HeldCode();  // weapons.cpp
int SuppressorHeld(uint32_t& weapon);  // weapons.cpp: weapon the held gun
uint32_t InvBusy();      // weapons.cpp
double LevelSeconds();   // since this level's play began, -1 none
}
namespace coop {
bool PartnerFeet(float out[3]);  // coop.cpp: the partner's body in this level (game thread)
}

extern char g_player_clip[16];  // hooks.cpp
namespace game { bool VrPickupNear(int hand); }  // vr_pickup.cpp
namespace game {
void VrScopeHeld(const std::string& code);  // (below: scopes)
float VrViewLift();                           // vr_body.cpp
bool VrLookAngles(float& yaw, float& pitch);  // vr_body.cpp
bool VrMeleeHidden();                          // vr_body.cpp
// vr_reload.cpp: the magazine
int VrMagState();
int VrMagBone();
float VrSlide();
int VrLockBone();
float VrHandle();
bool VrGunParts(int& mag, int& slide, float& travel, float* mid, float* up, bool& measure, float& top, float& bottom,
                int& bullets);
bool VrRacking();
bool VrNearPump();  // vr_reload.cpp: the off hand at a shotgun's pump
bool VrPumpAt(float* c);  // vr_reload.cpp: the middle of that pump (C)
bool VrRackHeld();
float VrRackRoll();  // vr_reload.cpp: the hand's roll about the gun as it took the rack, 90 palm up
float VrMagnumHammer();  // vr_body.cpp: the magnum's hammer, 0 down .. 1 cocked, with the trigger
float VrM249Cover(bool& down);  // vr_reload.cpp: the M249's top cover, 0 shut .. 1 open, on its shutting poses or not
float VrM249Belt();             // its belt, 0 in the box .. 1 laid on the tray
int VrM249Held();               // the off hand on 1 the cover, 2 the belt, 0 neither
bool VrM249Waiting();             // vr_reload.cpp: a laid belt not yet fed
void VrM249Carry(float* c);      // the belt carried: the hand's move since it took it (C)
void VrM249At(int which, const float* pts, int n);  // their grip points along their poses (C)
bool VrSlideHeld();
bool VrSilencerSpot();    // vr_silencer.cpp: the off hand at the muzzle, its grip the silencer's
bool VrSilencerInHand();  // vr_silencer.cpp: ours in the off hand
bool VrRackOwed();  // vr_reload.cpp: an empty gun's fresh magazine waits for its rack
bool VrHeldMagAxes(const float* fl, const float* ul, const float* xl, float* rl, float* frl, float& hold, float& out_x);  // vr_reload.cpp
void VrMagLandSound(float right, float dist, float speed);  // vr_magsound.cpp
bool VrHandMagFresh();  // vr_reload.cpp: the speed loader in the hand came fresh from the chest
// vr_spas.cpp: the SPAS's folding stock
bool VrSpasHeld();
bool VrSpasHandFit(float* q, float* palm);
void VrSpasNoteRoot(const float* model_to_c);
bool VrSpasBend(const std::string& code, const uint8_t* vb, uint32_t stride, uint32_t vbytes, const void* indices,
                bool index16, uint32_t count, const uint8_t*& out_v, uint32_t& out_vbytes);
// a tracked elbow (body tracking, xr.cpp), local space: 0 the left, 1 the right; false none
bool VrTrackedElbow(int h, float* elbow, float* shoulder);
float VrMagOutSeconds();
void VrMagWell(const float* c, const float* axis, float top, float bottom);
bool VrRackPart(int& bone, float* pt, float* to);
bool VrPartsOf(const std::string& code, int& mag, float* mid, int& rack_bone, float* rack, bool& shells);  // vr_reload.cpp
void VrRackAt(const float* c, const float* to, const float* up, const float* fwd);
float VrMagInsert();
void VrMagThrow(float* v);
bool VrMenuOverPlay(bool hints = false);  // vr_body.cpp
bool VrMagInHand();
bool VrShellGun();
int VrLauncherRoot();      // vr_reload.cpp: the held launcher's root bone (-1 none)
bool VrM203Loaded();       // the M16's M203 has its grenade in
bool VrGunAway();          // vr_grenade.cpp: a grenade in the hand, or empty
bool VrGrenadeInHand();
int VrGrenadeHand();      // vr_grenade.cpp: the hand holding it (0 left, 1 right)
bool VrLauncherLoaded();   // a round in it
int VrPartRoot();          // vr_reload.cpp: the held gun's root where its parts place by it (-1 none)
bool VrRevolver();
float VrCylOut();
float VrCylSpin();
int VrCylRounds();
void VrReloadTick();
bool VrMagFromHand();
int VrHandMagRounds();  // vr_reload.cpp: the rounds in the magazine in the off hand
int VrDropRounds();     // vr_reload.cpp: in the last one out of the gun
float VrMagHold();
float VrRodTilt();
// a pinched shell's middle past the pinch along its length: the brass between the thumb and index finger, the red
// part standing out of them (2026-12-04: along its length now, its front; before, along its width)
constexpr float kPinchIn = 0.015f;
// a pinched shell stands up out of the pinch (the controller's top), leaning this far toward the controller's way
// (user 2026-12-04, a picture of the game's hand loading a shotgun: upright, its top a little toward the gun)
constexpr float kShellLean = 20 * 3.14159265f / 180;
bool VrMagUpright();   // vr_reload.cpp: the held gun's magazine is held upright on the palm (not a shell or round)
bool VrGunEmpty();     // vr_reload.cpp: no round in the held gun's magazine or chamber
bool VrTakeSeatPin();  // vr_reload.cpp: a magazine was just seated by hand (once)
void TestEvent(const std::string& name);  // vr_totest.cpp: the test checklist

namespace {

constexpr uint32_t kMuzzle = 0x1D2860;    // thiscall, ecx the player: its muzzle matrix to [esp+4]
constexpr uint32_t kPlayerModel = 0x328;  // the muzzle's model; its locators at +0x44, none before it exists
constexpr uint32_t kRows = 0xD0;          // player: camera rows left, up, at, then the eye
constexpr uint32_t kFromPlayerShot = 0x1DC0D6;  // return address of the player's one bullet spawn (0x1DC0D1)
constexpr uint32_t kRecoilKick = 0x4C4;  // player: the view's recoil kick (degrees), each gun's own, dying away
// the kick on the gun in the hand: the barrel turns up about the grip by this many times the game's view kick, and
// comes back toward the shoulder by so much a degree
constexpr float kKickTurn = 1.5f, kKickBack = 0.006f, kKickMax = 20.0f;

// where the hands hold each gun, from its muzzle along the barrel (metres, the viewmodel's size): back to the handle
// and how far under the barrel's line, and back to the fore-grip for the off hand. two: held with both hands, the
// arms split (pistols cup the gun hand: one piece). measured by eye on real guns; tune in the headset
struct Grip {
    float back, down, fore;
    bool two;
};
const std::map<std::string, Grip> kGrips = {
    {"PST", {0.13f, 0.09f, 0.13f, true}}, {"PS5", {0.20f, 0.09f, 0.20f, true}},
    {"GK1", {0.13f, 0.09f, 0.13f, true}}, {"GK5", {0.20f, 0.09f, 0.20f, true}},
    {"MGN", {0.20f, 0.09f, 0.20f, true}}, {"MG5", {0.20f, 0.09f, 0.20f, true}},
    // (the uzi: a second hand under its handguard, kUziFit: user 2026-12-28. One-handed as before without it)
    {"SMG", {0.17f, 0.10f, 0.08f, true}},  {"SM5", {0.17f, 0.10f, 0.08f, true}},
    {"SM3", {0.14f, 0.09f, 0.06f, true}},  {"MC5", {0.14f, 0.09f, 0.06f, true}},
    {"MP1", {0.30f, 0.08f, 0.15f, true}},  {"MP5", {0.36f, 0.08f, 0.20f, true}},
    {"P90", {0.25f, 0.08f, 0.08f, true}},  {"P95", {0.25f, 0.08f, 0.08f, true}},
    {"AK1", {0.68f, 0.08f, 0.25f, true}},  {"AK5", {0.68f, 0.08f, 0.25f, true}},
    {"ASR", {0.38f, 0.08f, 0.20f, true}},  {"AS5", {0.38f, 0.08f, 0.20f, true}},
    {"M16", {0.50f, 0.08f, 0.28f, true}},  {"M45", {0.50f, 0.08f, 0.28f, true}},
    {"BNS", {0.50f, 0.08f, 0.28f, true}},  {"SHG", {0.55f, 0.08f, 0.30f, true}},
    {"SH5", {0.55f, 0.08f, 0.30f, true}},  {"RM1", {0.58f, 0.08f, 0.30f, true}},
    {"RM5", {0.58f, 0.08f, 0.30f, true}},  {"SNR", {0.45f, 0.08f, 0.43f, true}},
    {"SN5", {0.50f, 0.08f, 0.42f, true}},  {"HVY", {0.55f, 0.08f, 0.30f, true}},
    {"HV5", {0.55f, 0.08f, 0.30f, true}},  {"RPG", {0.45f, 0.10f, 0.20f, true}},
    {"GRL", {0.30f, 0.10f, 0.04f, true}},  // (user: the walther's off hand nearer the trigger, 6 cm; the GRL's 8 cm out:
                                           // fore is back from the muzzle, so the walther's up, the GRL's down)
};
constexpr Grip kDefaultGrip = {0.35f, 0.08f, 0.18f, true};
// a fitted hand (blackVR's, MIT): its rotation against the gun (+x into the palm, +y to the thumb, -z along the fingers;
// the gun x right, y up, -z forward: ours turned half about up), its palm from the model's root, the fingers' curls
// (each bone's way from straight, index first) and the thumb's three bones' ways (the wrist's -x along the fingers, -y to
// the thumb, +z into the palm). The SPAS's stock (vr_spas.cpp) uses it; the pistols' and racks' were tried 2026-12-18
// and taken out again (user: ours)
struct PistolFit {
    const char* codes[3];
    float q[4], palm[3], curl[4][3], thumb[3][3];
};
// the uzi's second hand (user 2026-12-28: "blackVR's two handed grip on the Uzi"; its turn, blackVR's support_grasp, MIT):
// the palm up under the handguard, the fingers forward and to the right round its far side, the thumb up its near one. The
// handguard in the model: x -0.023 .. 0.023, y 0.005 .. 0.037, z -0.15 .. -0.05
PistolFit kUziFit = {{"SMG", "SM5", ""}, {-0.2706f, -0.2706f, 0.6533f, 0.6533f}, {-0.004f, -0.014f, -0.100f},
                     {{1.25f, 1.75f, 2.30f}, {1.25f, 1.80f, 2.35f}, {1.30f, 1.85f, 2.40f}, {1.35f, 1.90f, 2.45f}},
                     {{-0.30f, -0.70f, 0.60f}, {-0.65f, -0.65f, 0.40f}, {-0.75f, -0.60f, 0.15f}}};
bool Uzi(const std::string& c) { return c == "SMG" || c == "SM5"; }
// the uzi taken within this of its palm; its hands' line aims it fully from kUziFar apart, not at all by kUziNear (they're
// 12 cm apart on it: a line that short jitters, and the hands may pass each other)
constexpr float kUziReach = 0.085f, kUziNear = 0.08f, kUziFar = 0.12f;
// the Walther's gripping off hand turned back to the right about the gun's up, radians (negative: its fingers away from
// the muzzle; user 2026-12-06: "rotated a few degrees to the left"). 0 was the M16's hold as it came
constexpr float kWaltherHandTurn = -6 * 3.14159265f / 180;
// hands moved on the drawn gun (VrPoseArms, user 2026-12-04), metres: the remington's gripping off hand back along the
// barrel toward the trigger (3 in) and its gun hand down a little; the grenade launcher's gripping off hand back 6 in
// (the user's "M203": the standalone launcher, GRL, not the M16+M203). (12 in, 0.305, sat a few inches behind its
// trigger, user's video 2026-12-06: now a few inches in front of it, on the tube)
constexpr float kRemingtonOffBack = 0.075f, kRemingtonGunDown = 0.015f;
// the grenade launcher's gripping hand on its tube (user 2026-12-06, video 22:47: at 0.155 back it was on the pistol
// grip under the trigger; wanted 3-4 in in front of the trigger, on the tube): back from the game's palm by this along
// the barrel, its palm under the tube (the round's line in the model, y 0.018 on root 105) by kGrlUnderTube
constexpr float kGrlTubeBack = 0.065f, kGrlTubeY = 0.018f, kGrlUnderTube = 0.035f;
// and where the real hand took it (user 2026-12-06, video 22:53: the grip point right, the hand drawn wrong; the log had
// the grips 13-17 cm toward the muzzle from the drawn spot): metres along the barrel from the grab spot, + toward the
// muzzle, set as the hand takes the gun (LeftHold), kept on the tube by kGrlTakeMin..kGrlTakeMax
std::atomic<float> g_grl_take_fwd{0.0f};
constexpr float kGrlTakeMin = -0.10f, kGrlTakeMax = 0.25f;
// the tube's travel forward as it opens (kGrl's -0.13 in vr_reload.cpp, its G_Slide 111): the gripping hand and the grab
// spot ride it (user 2026-12-06: the hand stays on its spot of the tube as it opens; let go open, taken again there to
// shut it, riding it back), x VrSlide (0 shut .. 1 open)
constexpr float kGrlTubeTravel = 0.13f;
// the grenade launcher's grab zone: from where its gripping off hand is drawn (g_grl_grab, VrPoseArms; C before K,
// under g_lock) on this far toward the muzzle (user 2026-12-04: "there and towards the muzzle a few inches")
constexpr float kLauncherGrabAhead = 0.075f;
// the RPG's off hand's zone this much further toward its rocket end (user 2026-12-07: an inch or so)
constexpr float kRpgGrabAhead = 0.025f;
float g_grl_grab[3] = {};
int64_t g_grl_grab_ms = 0;

// the gun's frame this frame, in C: the handle, the barrel's forward and up, the fore-grip's distance ahead of the
// handle, flags (1 valid, 2 two hands). the layout of transform slot 4 [5..15]
struct Frame {
    float grip[3], fwd[3], up[3], fore, flags;
};
static_assert(sizeof(Frame) == 11 * 4);

std::mutex g_lock;
Frame g_frame{};      // the latest, for the game thread's mapping
// what's on the game's own gun (its muzzle, the flash) goes to the hand from that gun's frame as the game has it now:
// the magnum's is held at rest while the game's gun rocks (its bullets started up to 40 deg round from the barrel)
Frame g_frame_live{};
Frame g_frame_now{};  // the game's own, never held (dev_retlog)
// metres the gun is pulled back along its barrel from a wall ahead (VrWallTick), the gun hand's grip
std::atomic<float> g_wall_pull{0};
std::atomic<float> g_kick{0};  // degrees, the game's latest (game thread), read by the render thread too
std::atomic<bool> g_kick_no_turn{false};  // the held gun's kick only pushes back, no tip up (the walther)
std::atomic<int64_t> g_shot_ms{0};  // steady ms of the player's last shot (the held frame, dev_rocklog)
// the left hand on the gun: gripped at the fore-grip (or the gun hand, on a pistol), the left arm drawn where the
// game holds it; off it, the left arm follows the left controller
std::atomic<bool> g_left_on{false};
// a pinched shell's place: the thumb and index finger's middle in the left controller's axes from its grip (render
// thread writes)
std::atomic<float> g_pinch[3] = {0, 0, 0};
std::atomic<int> g_gun_gen{0};  // counts the held gun's switches (render thread)
float g_grab_off[3] = {};  // the off hand from the grab point at the last check, the gun's axes (cm; LeftHold)
std::atomic<bool> g_pinch_ok{false};
std::atomic<float> g_left_fore{1e9f};  // the off hand's distance from the fore-grip (m), for the reload's zones
constexpr float kAkGrabLonger = 0.08f;  // the AK's grab zone runs on this far toward the muzzle
constexpr float kReach = 0.10f;  // metres from where the hand's drawn on the gun a grip press takes hold
std::string g_code = "?";  // the weapon it was made for
// the gun a draw is of, by the frame it came with (its flags' bits from 2 on: a place in this list): the render thread
// runs a frame or two behind the game, and read g_code: at a switch the last gun's draws were posed as the new one, its
// palms taken for the new one's (2026-12-23). Set for the drawing thread by DrawsGun; empty: g_code (the game thread)
std::array<std::string, 64> g_codes;
std::atomic<int> g_codes_n{0};
thread_local std::string t_code;
const std::string& CodeLocked() { return t_code.empty() ? g_code : t_code; }  // under g_lock
int CodeId(const std::string& code) {  // game thread
    const int n = g_codes_n.load(std::memory_order_relaxed);
    for (int i = 0; i < n; i++)
        if (g_codes[i] == code) return i;
    if (n == int(g_codes.size())) return n - 1;
    g_codes[n] = code;
    g_codes_n.store(n + 1, std::memory_order_release);
    return n;
}
void DrawsGun(const float* frame) {  // (Frame's flags, its last)
    if (!(int(frame[10]) & 1)) return;
    const int id = int(frame[10]) >> 2;
    if (id < 0 || id >= g_codes_n.load(std::memory_order_acquire) || t_code == g_codes[id]) return;
    t_code = g_codes[id];
    g_gun_gen.fetch_add(1, std::memory_order_relaxed);
}

uint32_t Player() { return R32(kWorld) + kWorldPlayer; }
const float* Row(int i) { return &G<float>(Player() + kRows + 16 * i); }

// game world → C, a point (with the eye) or a direction; the rows are left, up, at
void ToCamera(const float* p, bool point, float* c) {
    const float* eye = Row(3);
    float d[3];
    for (int i = 0; i < 3; i++) d[i] = p[i] - (point ? eye[i] : 0);
    float v[3];
    for (int r = 0; r < 3; r++) v[r] = d[0] * Row(r)[0] + d[1] * Row(r)[1] + d[2] * Row(r)[2];
    c[0] = -v[0], c[1] = v[1], c[2] = -v[2];
}
void ToWorld(const float* c, bool point, float* p) {
    const float* eye = Row(3);
    for (int i = 0; i < 3; i++)
        p[i] = (point ? eye[i] : 0) - Row(0)[i] * c[0] + Row(1)[i] * c[1] - Row(2)[i] * c[2];
}

void Normalize(float* v) {
    float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-6f)
        for (int i = 0; i < 3; i++) v[i] /= l;
}
void Cross(const float* a, const float* b, float* o) {
    float r[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    std::memcpy(o, r, sizeof(r));
}

float MuzzleAhead(const std::string&) { return 0; }  // (measured: every gun's locator is at its barrel's end)
// the player's muzzle matrix in the game world (renderware rows: left, up, along the barrel, position)
bool Muzzle(X86Context& ctx, float* m) {
    uint32_t model = R32(Player() + kPlayerModel);
    if (!model || !R32(model + 0x50)) return false;
    static uint32_t out = mem::AllocSystem(64, 16);
    uint32_t ecx = ctx.ecx;
    ctx.ecx = Player();
    CallGuest(ctx, kMuzzle, {out});
    ctx.ecx = ecx;
    std::memcpy(m, HostPtr(out), 64);
    for (int i = 0; i < 16; i++)
        if (!std::isfinite(m[i])) return false;
    // a gun whose locator sits back along it from the barrel's end (the Uzi's mid-gun: its shots and flash came from
    // its side, user 2026-11-27): moved on along the barrel; kGrips' back is longer by the same, so the gun stays put
    if (float ahead = MuzzleAhead(weapons::HeldCode()); ahead != 0) {
        float l = std::sqrt(m[8] * m[8] + m[9] * m[9] + m[10] * m[10]);
        if (l > 1e-6f)
            for (int i = 0; i < 3; i++) m[12 + i] += m[8 + i] / l * ahead;
    }
    return true;
}

bool Active() { return stereo::Eyes() == 2 && R32(kWorld); }

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::atomic<bool> g_seat_pinned{false};  // the off hand still on the magazine it seated
std::mutex g_wrist_lock;
float g_wrist_at[3], g_wrist_way[3], g_wrist_palm[3];  // local space (VrPoseArms)
float g_wrist_hand[9], g_wrist_hand_at[3];             // and the left controller's pose then
int64_t g_wrist_ms = 0;

// a hand's aim orientation (3x3, columns its axes in local space) and grip position. dev_fakehands in the app's
// folder holds both hands still ahead of the head, to look at the gun without wearing the controllers
bool HandPose(int h, float* A, float* pos) {
    xr::Hand hand[2];
    float head[3];
    if (!xr::Hands(hand[0], hand[1], head)) return false;
    static const bool fake = std::filesystem::exists(app::ExeDir() / "dev_fakehands");
    if (fake) {
        float yaw, pitch;
        if (!xr::HeadAngles(yaw, pitch)) return false;
        float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
        float r[9] = {cy, sy * sp, sy * cp, 0, cp, -sp, -sy, cy * sp, cy * cp};  // Ry(yaw) Rx(pitch): in view
        std::memcpy(A, r, sizeof(r));
        // dev_fakehands_side: the gun hand turned to point left across the view, the gun seen side on (its left);
        // "r" in it: pointing right, its right side seen
        static const int side = [] {
            // (dev_fakehands_left by name: the app can't read what adb writes in the files)
            if (std::filesystem::exists(app::ExeDir() / "dev_fakehands_left")) return 1;
            if (std::filesystem::exists(app::ExeDir() / "dev_fakehands_right")) return -1;  // (its right side seen)
            std::ifstream f(app::ExeDir() / "dev_fakehands_side");
            if (!f) return 0;
            std::string w;
            f >> w;
            return w == "r" ? -1 : 1;
        }();
        if (side && h == 1) {
            // A · Ry(±90°): x' = -z, z' = x (left); x' = z, z' = -x (right)
            for (int i = 0; i < 3; i++) {
                float x = r[i * 3], z = r[i * 3 + 2];
                A[i * 3] = -z * side, A[i * 3 + 2] = x * side;
            }
        }
        // dev_fakegun in the app folder: "pitch roll" degrees for the gun hand (its muzzle down, rolled: negative
        // counter-clockwise looking down the barrel), to see a gun turned without the controllers
        static float fk_pitch = 0, fk_roll = 0;
        static bool fk_read = false;
        if (!fk_read) {
            fk_read = true;
            if (FILE* fg = std::fopen((app::ExeDir() / "dev_fakegun").string().c_str(), "r")) {
                if (std::fscanf(fg, "%f %f", &fk_pitch, &fk_roll) != 2) fk_pitch = fk_roll = 0;
                std::fclose(fg);
            }
        }
        if (h == 1 && (fk_pitch != 0 || fk_roll != 0)) {
            // A · Rx(pitch) · Rz(-roll) (the aim's -z forward: a counter-clockwise roll seen down it is +z turn)
            float px = fk_pitch * 3.14159265f / 180, rz = -fk_roll * 3.14159265f / 180;
            float cx = std::cos(px), sx = std::sin(px), cz = std::cos(rz), sz = std::sin(rz);
            float Rx[9] = {1, 0, 0, 0, cx, -sx, 0, sx, cx}, Rz[9] = {cz, -sz, 0, sz, cz, 0, 0, 0, 1}, M[9], O[9];
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++) {
                    M[i * 3 + j] = 0;
                    for (int k = 0; k < 3; k++) M[i * 3 + j] += Rx[i * 3 + k] * Rz[k * 3 + j];
                }
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++) {
                    O[i * 3 + j] = 0;
                    for (int k = 0; k < 3; k++) O[i * 3 + j] += A[i * 3 + k] * M[k * 3 + j];
                }
            std::memcpy(A, O, sizeof(O));
        }
        // dev_fakeleft_<roll>_<yaw> in the app folder (its name: the app can't read files adb's shell writes there),
        // degrees for the left controller: rolled clockwise as seen down it (from behind), then turned to its right
        // by yaw (90: pointing right across the view, seen side on): the free off hand's pose without the controllers
        static float fl_roll = 0, fl_yaw = 0;
        static bool fl_read = false;
        if (!fl_read) {
            fl_read = true;
            std::error_code ec;
            for (const auto& e : std::filesystem::directory_iterator(app::ExeDir(), ec)) {
                const std::string n = e.path().filename().string();
                if (n.rfind("dev_fakeleft_", 0) != 0 || n == "dev_fakeleft_low") continue;
                if (std::sscanf(n.c_str() + 13, "%f_%f", &fl_roll, &fl_yaw) < 1) fl_roll = fl_yaw = 0;
                LOGR("vr gun: %s: roll %.0f yaw %.0f", n.c_str(), fl_roll, fl_yaw);
            }
        }
        // dev_fakeleft_live in the app folder: "roll yaw", read again about every second (one run, many angles)
        static const bool fl_live = std::filesystem::exists(app::ExeDir() / "dev_fakeleft_live");
        if (static int fl_n = 0; fl_live && ++fl_n % 200 == 1)
            if (FILE* ff = std::fopen((app::ExeDir() / "dev_fakeleft_live").string().c_str(), "r")) {
                if (std::fscanf(ff, "%f %f", &fl_roll, &fl_yaw) < 1) fl_roll = fl_yaw = 0;
                std::fclose(ff);
            }
        if (h == 0 && fl_yaw != 0) {
            // A · Ry(-yaw): a turn to the right is negative about +y
            float ry = -fl_yaw * 3.14159265f / 180, cy = std::cos(ry), sy = std::sin(ry);
            for (int i = 0; i < 3; i++) {
                float x = A[i * 3], z = A[i * 3 + 2];
                A[i * 3] = x * cy - z * sy, A[i * 3 + 2] = x * sy + z * cy;
            }
        }
        if (h == 0 && fl_roll != 0) {
            // A · Rz(-roll): clockwise down the aim's -z is a negative turn about +z
            float rz = -fl_roll * 3.14159265f / 180, cz = std::cos(rz), sz = std::sin(rz);
            for (int i = 0; i < 3; i++) {
                float x = A[i * 3], y = A[i * 3 + 1];
                A[i * 3] = x * cz + y * sz, A[i * 3 + 1] = -x * sz + y * cz;
            }
        }
        // dev_fakeleft_low: the left hand down by the hip, off the gun
        static const bool low = std::filesystem::exists(app::ExeDir() / "dev_fakeleft_near") ? false
                                : std::filesystem::exists(app::ExeDir() / "dev_fakeleft_low");
        // dev_fakeleft_near: the left hand close and in the middle of the view, 30 cm ahead (with dev_fakeleft_<roll>_
        // <yaw> to turn it, dev_hidearms to clear the forearms): a held shell seen up close (user 2026-12-04)
        static const bool near_view = std::filesystem::exists(app::ExeDir() / "dev_fakeleft_near");
        const float off[2][3] = {{near_view ? 0.0f : low ? -0.30f : -0.10f, near_view ? -0.03f : low ? -0.50f : -0.14f,
                                  near_view ? -0.30f : low ? -0.20f : -0.55f},
                                 {near_view ? 0.30f : side > 0 ? 0.10f : side < 0 ? -0.40f : 0.03f, -0.10f,
                                  side < 0 ? -0.60f : -0.45f}};  // (near: the gun hand out of its way, to the right)
        // (pointing right, dev_fakehands_right: the hand to the left and farther, the gun across the view in frame)
        for (int i = 0; i < 3; i++) pos[i] = head[i] + r[i * 3] * off[h][0] + r[i * 3 + 1] * off[h][1] + r[i * 3 + 2] * off[h][2];
        // dev_reload: the left hand where the script puts it (xr::SetDevHands, vr_reload.cpp)
        static const bool script = std::filesystem::exists(app::ExeDir() / "dev_reload");
        if (script && h == 0 && hand[0].ok) std::memcpy(pos, hand[0].pos, sizeof(hand[0].pos));
        return true;
    }
    const xr::Hand& o = hand[h];
    if (!o.ok || !o.aim_ok) return false;
    const float* q = o.aim;
    float xx = q[0] * q[0], yy = q[1] * q[1], zz = q[2] * q[2];
    float xy = q[0] * q[1], xz = q[0] * q[2], yz = q[1] * q[2], wx = q[3] * q[0], wy = q[3] * q[1], wz = q[3] * q[2];
    float r[9] = {1 - 2 * (yy + zz), 2 * (xy - wz), 2 * (xz + wy),
                  2 * (xy + wz), 1 - 2 * (xx + zz), 2 * (yz - wx),
                  2 * (xz - wy), 2 * (yz + wx), 1 - 2 * (xx + yy)};
    std::memcpy(A, r, sizeof(r));
    std::memcpy(pos, o.pos, sizeof(o.pos));
    return true;
}

// the gun's axes in C as columns: right, up, back
void GunAxes(const Frame& f, float* R) {
    float back[3] = {-f.fwd[0], -f.fwd[1], -f.fwd[2]}, right[3];
    Cross(f.up, back, right);
    for (int i = 0; i < 3; i++) R[i * 3 + 0] = right[i], R[i * 3 + 1] = f.up[i], R[i * 3 + 2] = back[i];
}

// the hands' rests on the gun in C before K (the game's own hand bones on it, VrPoseArms): where the gun hand's
// palm and the off hand's palm are as the game holds the gun. under g_lock
// kept in the gun's own axes (right, up, back from its grip), not C: a palm in C taken in one frame and used in the next
// left the gun off the hand while the game's draw raised it (2026-12-23: the SPAS 15 cm off for 1.2 s)
bool g_rest_ok = false;
float g_rest[2][3];
double g_rest_at = 0, g_rest_last = 0;  // when this gun's was first taken, last eased (s)
std::string g_rest_code;
std::map<std::string, std::array<float, 3>> g_rest_known;  // each gun's settled gun hand palm, for its next first draws
// the off hand aims a long gun along the line from the gun hand to it (set on the game thread)
std::atomic<bool> g_two_aim{false};
// (user 2026-12-30: the grip settles in: the gun swung onto the hands' line in one frame) its share, eased in and out
constexpr float kAimIn = 0.14f, kAimOut = 0.12f;  // s
std::atomic<int64_t> g_aim_since{0};
std::atomic<float> g_aim_from{0};
float AimShare(bool on) {
    const float u = std::clamp(float(NowMs() - g_aim_since.load(std::memory_order_relaxed)) / 1000 / (on ? kAimIn : kAimOut), 0.0f, 1.0f);
    const float from = g_aim_from.load(std::memory_order_relaxed);
    return from + ((on ? 1.0f : 0.0f) - from) * u * u * (3 - 2 * u);
}
void SetTwoAim(bool on) {
    const bool was = g_two_aim.load(std::memory_order_relaxed);
    if (was == on) return;
    g_aim_from.store(AimShare(was), std::memory_order_relaxed);
    g_aim_since.store(NowMs(), std::memory_order_relaxed);
    g_two_aim.store(on);
}
bool g_sg_held = false;  // a shotgun's pump held for the aim: its line at the grab taken (VrGunPose)
// a long gun (a fore-grip to hold) fired with the off hand off it (user 2026-11-26): more kick, the shots wander
std::atomic<bool> g_long_gun{false};
constexpr float kOneHandKick = 2.0f, kOneHandSpread = 4.0f;  // the kick times this; the shots within this (degrees)
// the held gun's fire mode (its ammo record's +0x20: 0 full auto, 1 burst, 2 single; hooks.cpp), for the scatter
std::atomic<int> g_fire_mode{0};
constexpr int kLeanShots = 10;  // the shots' lean, a running mean: of the first shots, then a tenth a shot
// how much of the game's scatter a shot keeps, by gun and fire mode (user 2026-12-04: the long rifles a lot less in
// single shot, a little less in burst, full auto as it was; the magnum far and accurate)
bool IsLongRifle(const std::string& code) {
    return code == "AK1" || code == "AK5" || code == "ASR" || code == "AS5" || code == "M16" || code == "M45" ||
           code == "BNS" || code == "HVY" || code == "HV5";
}
// the long rifles' scatter is ours (user 2026-12-04, still a little right of the reticle at range: the game's own
// scatter carries its recoil's drift, which its running mean didn't take off), by how the player fires, not the mode
// set: a shot on its own (kStringGap since the last) goes down the reticle exactly; the 2nd and 3rd of a quick string
// (a burst, or taps) within kBurstCone; the 4th on (held full auto) within kAutoCone. Even round the line: no drift
constexpr float kStringGap = 0.3f;                    // s
constexpr float kBurstCone = 0.15f, kAutoCone = 0.45f;  // degrees, the most a shot strays
float SpreadScale(const std::string& code, int mode) {
    if (IsLongRifle(code)) return 0.0f;  // (the game's scatter not used: ours, VrAimShot)
    if (code == "MGN" || code == "MG5") return 0.3f;
    return 1.0f;
}
// the pistols (user 2026-12-04: hit the reticle, out of their barrels; hardly any scatter one-handed, none two-handed):
// their shot and reticle along the barrel as drawn (the game tilts its gun model a few degrees toward its crosshair,
// so the hand's own axis ran beside the barrel), their scatter kPistolOneHand of the game's, none held in both hands
constexpr float kPistolOneHand = 0.15f;
bool IsPistolCode(const std::string& c) {
    return c == "PST" || c == "PS5" || c == "GK1" || c == "GK5" || c == "MGN" || c == "MG5";
}

// the minimal rotation taking unit a to unit b, row-major
void RotateOnto(const float* a, const float* b, float* R) {
    float v[3];
    Cross(a, b, v);
    float c = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    if (c < -0.9999f) {  // opposite: half a turn about any axis across a
        float t[3] = {std::fabs(a[0]) < 0.9f ? 1.0f : 0.0f, std::fabs(a[0]) < 0.9f ? 0.0f : 1.0f, 0}, ax[3];
        Cross(a, t, ax);
        Normalize(ax);
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) R[i * 3 + j] = 2 * ax[i] * ax[j] - (i == j ? 1 : 0);
        return;
    }
    float k = 1 / (1 + c);
    float vx[9] = {0, -v[2], v[1], v[2], 0, -v[0], -v[1], v[0], 0};
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) {
            float vv = 0;
            for (int m = 0; m < 3; m++) vv += vx[i * 3 + m] * vx[m * 3 + j];
            R[i * 3 + j] = (i == j ? 1 : 0) + vx[i * 3 + j] + vv * k;
        }
}

// the gun hand's frame in the room (local space: A's columns its axes, -z down the barrel; p the grip) as last
// posed, for the scope
std::mutex g_scope_lock;
float g_scope_a[9], g_scope_p[3];
int64_t g_scope_ms = 0;
// the scope's glass as the gun's drawn (ScopeFromDraw): the eyepiece from the grip in that frame, and the drawn gun's
// turn against it since it settled (user 2026-12-02: the glass wandered around the scope as the drawn gun moved
// in the hand against the controller)
float g_scope_fit[3], g_scope_turn[9];
int64_t g_scope_fit_ms = 0;

// a hand's aim orientation and grip position in C, for the head angles the camera was built from. kick: the gun hand
// with the recoil on it. With the off hand on a long gun, the gun hand's barrel turns to point at it
bool HandInCamera(float yaw, float pitch, int hand, float* AC, float* hc, bool kick = true) {
    float A[9], hp[3];
    if (!HandPose(hand, A, hp)) return false;
    const Options& opt = Opt();
    if (hand == 1 && opt.vr_gun_angle != 45) {
        // the gun's angle on the controller (user: a stock's mount): A · Rx, the barrel (-z) up for a positive angle
        float t = (float(opt.vr_gun_angle) - 45) * 3.14159265f / 180, c = std::cos(t), sn = std::sin(t);
        for (int i = 0; i < 3; i++) {
            float y = A[i * 3 + 1], z = A[i * 3 + 2];
            A[i * 3 + 1] = y * c + z * sn;
            A[i * 3 + 2] = -y * sn + z * c;
        }
    }
    float L[9], lp[3];
    bool stock = false;
    if (hand == 1 && opt.vr_gunstock && HandPose(0, L, lp)) {
        // a physical gunstock (user): both controllers fixed on it, the off one ahead of the gun hand along the
        // barrel (8-90 cm, within 35 degrees of it): aimed at it, no grip. Its height over the barrel's line taken off
        // along the gun's up
        float h = (float(opt.vr_stock_height) - 10) * 0.01f;
        for (int i = 0; i < 3; i++) lp[i] -= A[i * 3 + 1] * h;
        float d[3] = {lp[0] - hp[0], lp[1] - hp[1], lp[2] - hp[2]};
        float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        float along = len > 1e-4f ? -(d[0] * A[2] + d[1] * A[5] + d[2] * A[8]) / len : 0;
        stock = len > 0.08f && len < 0.9f && along > std::cos(35 * 3.14159265f / 180);
    }
    // (dev_fakehands_left: the gun held side on, not turned to the fake off hand)
    static const bool side_view = std::filesystem::exists(app::ExeDir() / "dev_fakehands_left") ||
                                  std::filesystem::exists(app::ExeDir() / "dev_fakehands_right");
    // (on a physical gunstock only the stock's line aims: the off hand's grip aiming as well snapped the gun to the
    // raw off controller whenever the stock's test failed, user 2026-12-04)
    const bool two_aim = !opt.vr_gunstock && g_two_aim.load(std::memory_order_relaxed);
    if (hand == 1 && !two_aim) g_sg_held = false;  // (let go: the next grab takes its own line)
    const float aim_share = opt.vr_gunstock ? 0.0f : AimShare(two_aim);
    static float turned[2][3] = {{0, 0, -1}, {0, 0, -1}};  // the last hold's turn, from and to, in the gun hand's axes
    if (hand == 1 && !side_view && (stock || (two_aim && HandPose(0, L, lp)))) {
        float d0[3] = {-A[2], -A[5], -A[8]}, d1[3] = {lp[0] - hp[0], lp[1] - hp[1], lp[2] - hp[2]};
        float len = std::sqrt(d1[0] * d1[0] + d1[1] * d1[1] + d1[2] * d1[2]);
        // a pump worked (the shotguns): the off hand's stroke isn't an aim (user 2026-12-01: the gun pulled down every
        // pump): the line between the hands as it was before the stroke, in the gun hand's axes
        // (in metres; a pump taken while it's open, after loading, by its own line, not the last hold's: it left the gun
        // tipped once shut, user 2026-12-23)
        static float before[3] = {0, 0, -0.4f}, frozen[3] = {0, 0, -0.4f};
        static int64_t frozen_ms = 0;
        const std::string sg = weapons::HeldCode();
        // (the uzi too: its hand's lower than its barrel's line, which would tip it up as it's taken)
        const bool uzi = !stock && Uzi(sg);
        const bool shotgun = !stock && (sg == "SHG" || sg == "SH5" || sg == "RM1" || sg == "RM5" || uzi);
        if (!stock && VrShellGun() && VrSlide() > 0.02f && (g_sg_held || !shotgun)) {
            for (int i = 0; i < 3; i++) d1[i] = A[i * 3] * before[0] + A[i * 3 + 1] * before[1] + A[i * 3 + 2] * before[2];
            len = std::sqrt(before[0] * before[0] + before[1] * before[1] + before[2] * before[2]);
            std::memcpy(frozen, before, sizeof(frozen)), frozen_ms = NowMs();
        } else if (!stock && len > 0.08f) {
            for (int k = 0; k < 3; k++) before[k] = A[k] * d1[0] + A[3 + k] * d1[1] + A[6 + k] * d1[2];
            // the stroke over: back to the hands' own line over a moment, not at once (the gun jumped in the hands at every
            // pump's end, user 2026-12-31)
            if (const float u = float(NowMs() - frozen_ms) / 160; g_sg_held && u >= 0 && u < 1) {
                const float w = 1 - u * u * (3 - 2 * u);
                for (int i = 0; i < 3; i++)
                    d1[i] += (A[i * 3] * frozen[0] + A[i * 3 + 1] * frozen[1] + A[i * 3 + 2] * frozen[2] - d1[i]) * w;
                len = std::sqrt(d1[0] * d1[0] + d1[1] * d1[1] + d1[2] * d1[2]);
            }
        }
        // the shotguns: the gun kept as it was held when the pump was taken (user 2026-12-09: the grab lifted it, the
        // hands' line isn't the barrel's there): the hand as far off the barrel's line as at the grab, wherever along it
        // it is now (the grab's angle kept instead tipped the gun as the hand ended a pump further along, 2026-12-23)
        static float at_grab[2] = {0, 0};
        if (shotgun && len > 0.08f) {
            if (!g_sg_held)
                for (int k = 0; k < 2; k++) at_grab[k] = A[k] * d1[0] + A[3 + k] * d1[1] + A[6 + k] * d1[2];
            const float off2 = at_grab[0] * at_grab[0] + at_grab[1] * at_grab[1];
            const float on = -std::sqrt(std::max(len * len - off2, 0.25f * len * len));
            for (int i = 0; i < 3; i++) d0[i] = A[i * 3] * at_grab[0] + A[i * 3 + 1] * at_grab[1] + A[i * 3 + 2] * on;
            Normalize(d0);
        }
        g_sg_held = shotgun && len > 0.08f;
        if (len > 0.08f) {
            Normalize(d1);
            if (uzi) {
                const float t = std::clamp((len - kUziNear) / (kUziFar - kUziNear), 0.0f, 1.0f), w = t * t * (3 - 2 * t);
                for (int i = 0; i < 3; i++) d1[i] = d0[i] + (d1[i] - d0[i]) * w;
                Normalize(d1);
            }
            if (!stock) {
                for (int k = 0; k < 3; k++) {
                    turned[0][k] = A[k] * d0[0] + A[3 + k] * d0[1] + A[6 + k] * d0[2];
                    turned[1][k] = A[k] * d1[0] + A[3 + k] * d1[1] + A[6 + k] * d1[2];
                }
                for (int i = 0; i < 3; i++) d1[i] = d0[i] + (d1[i] - d0[i]) * aim_share;
                Normalize(d1);
            }
            float R[9], B[9];
            RotateOnto(d0, d1, R);
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++) B[i * 3 + j] = R[i * 3] * A[j] + R[i * 3 + 1] * A[3 + j] + R[i * 3 + 2] * A[6 + j];
            std::memcpy(A, B, sizeof(B));
        }
    } else if (hand == 1 && !side_view && !two_aim && aim_share > 0.001f) {
        // let go: the hold's turn fades, wherever the off hand's gone
        float d0[3], d1[3], R[9], B[9];
        for (int i = 0; i < 3; i++) {
            d0[i] = A[i * 3] * turned[0][0] + A[i * 3 + 1] * turned[0][1] + A[i * 3 + 2] * turned[0][2];
            d1[i] = A[i * 3] * turned[1][0] + A[i * 3 + 1] * turned[1][1] + A[i * 3 + 2] * turned[1][2];
            d1[i] = d0[i] + (d1[i] - d0[i]) * aim_share;
        }
        Normalize(d0), Normalize(d1);
        RotateOnto(d0, d1, R);
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) B[i * 3 + j] = R[i * 3] * A[j] + R[i * 3 + 1] * A[3 + j] + R[i * 3 + 2] * A[6 + j];
        std::memcpy(A, B, sizeof(B));
    }
    // (a stock holds the gun steady: never the one-handed kick on it)
    const float one_hand = g_long_gun.load(std::memory_order_relaxed) && !g_left_on.load(std::memory_order_relaxed) &&
                                   !opt.vr_gunstock
                               ? kOneHandKick : 1.0f;
    float deg = std::min(std::fabs(g_kick.load(std::memory_order_relaxed)) * one_hand, kKickMax * one_hand);
    // (the walther: still in the hand after a shot, the reticle with it, user 2026-12-09. The magnum kicks as every
    // pistol, user 2026-12-25: it was still with it, and what it seemed to kick by at first was the game's own rock)
    if (const std::string kc = weapons::HeldCode(); kc == "SNR" || kc == "SN5") deg = 0;
    if (kick && hand == 1 && deg > 0.01f) {
        // (the walther: its kick is the game's biggest, and tipping it up read as the gun rocking in the hand, user)
        const bool turn = !g_kick_no_turn.load(std::memory_order_relaxed);
        // A · Rx(θ): the barrel (−z) up toward +y about the grip, then back along the barrel
        float t = turn ? deg * kKickTurn * 3.14159265f / 180 : 0, c = std::cos(t), sn = std::sin(t);
        for (int i = 0; i < 3; i++) {
            float y = A[i * 3 + 1], z = A[i * 3 + 2];
            A[i * 3 + 1] = y * c + z * sn;
            A[i * 3 + 2] = -y * sn + z * c;
        }
        const float back = turn ? deg * kKickBack : std::min(deg * kKickBack, 0.02f);  // (the walther: 2 cm at most)
        for (int i = 0; i < 3; i++) hp[i] += A[i * 3 + 2] * back;
    }
    if (hand == 1) {
        // out of a wall ahead (VrWallTick): the whole gun back along its barrel, the shot from where it's drawn
        float pull = g_wall_pull.load(std::memory_order_relaxed);
        if (pull > 0.001f)
            for (int i = 0; i < 3; i++) hp[i] += A[i * 3 + 2] * pull;
    }
    if (kick && hand == 1) {
        // the gun's frame in the room as posed (the scope's place, below)
        std::lock_guard lock(g_scope_lock);
        std::memcpy(g_scope_a, A, sizeof(g_scope_a));
        std::memcpy(g_scope_p, hp, sizeof(g_scope_p));
        g_scope_ms = NowMs();
    }
    float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    float U[9] = {cy, sy * sp, sy * cp, 0, cp, -sp, -sy, cy * sp, cy * cp};
    hp[1] += xr::kEyeRaise + VrViewLift();
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < 3; k++) AC[i * 3 + k] = U[0 * 3 + i] * A[0 * 3 + k] + U[1 * 3 + i] * A[1 * 3 + k] + U[2 * 3 + i] * A[2 * 3 + k];
        hc[i] = U[0 * 3 + i] * hp[0] + U[1 * 3 + i] * hp[1] + U[2 * 3 + i] * hp[2];
    }
    return true;
}

// where a hand rests on the gun (C before K): the game's palm on it once the arms have been drawn, else kGrips
void Rest(const Frame& f, int hand, float* rest) {
    {
        std::lock_guard lock(g_lock);
        if (g_rest_ok && g_rest_code == CodeLocked()) {
            float R[9];
            GunAxes(f, R);
            const float* l = g_rest[hand];
            for (int i = 0; i < 3; i++) rest[i] = f.grip[i] + R[i * 3] * l[0] + R[i * 3 + 1] * l[1] + R[i * 3 + 2] * l[2];
            return;
        }
        if (auto k = g_rest_known.find(CodeLocked()); hand == 1 && k != g_rest_known.end()) {
            float R[9];
            GunAxes(f, R);
            const auto& l = k->second;
            for (int i = 0; i < 3; i++) rest[i] = f.grip[i] + R[i * 3] * l[0] + R[i * 3 + 1] * l[1] + R[i * 3 + 2] * l[2];
            return;
        }
    }
    for (int i = 0; i < 3; i++) rest[i] = f.grip[i] + (hand == 0 ? f.fwd[i] * f.fore : 0);
}
// the off hand on a shotgun's fore-end goes back with its pump (user: the hold locked on it), metres
// the slide, handle or pump as drawn: g_slide's jumps (let go of, a lock, a pump run home) run at a spring's speed, 40 ms
// for the whole travel, the same for the part and the hand on it: moved on once a frame (the two are separate draws)
float DrawnSlide(bool handle = false) {
    static float at[2] = {};
    static double last[2] = {};
    static int gen = -1;
    if (const int g = g_gun_gen.load(std::memory_order_relaxed); g != gen) gen = g, last[0] = last[1] = 0;
    const float want = handle ? VrHandle() : VrSlide();
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(),
                 dt = now - last[handle];
    if (dt < 0.004) return at[handle];
    const float most = float(dt) / 0.040f;
    at[handle] = dt > 0.2 ? want : std::clamp(want, at[handle] - most, at[handle] + most);
    last[handle] = now;
    return at[handle];
}
float PumpBack() {
    int bone, slide, bullets;
    float travel, mid[3], up[3], top, bottom;
    bool measure;
    if (!VrShellGun() || !VrGunParts(bone, slide, travel, mid, up, measure, top, bottom, bullets)) return 0;
    return travel * DrawnSlide();
}

// ---- own hands: the game's arms mesh, posed by our bones. Its bones are 4x3 rows from c-36 (a vertex's index
// shorts are register offsets), mapping the mesh to the game's view space G: x left (the shader's projection has
// x negative, the d3d projection transform positive), so C is G with x and z flipped. AK and pistol arms share
// one rig (dumps, NOTES 2026-11-21): per arm the upper arm, the forearm (two bones on the left: the second
// twists), the hand, then the fingers; the mesh's +x arm is the left one. pivots in the mesh's own space from vertices weighted to both
// bones: the elbow and the wrist; the palm is the hand's middle
// twist: how much of the hand's roll about the forearm each forearm bone takes (the wrist end takes most)
struct ArmRig {
    int upper, fore[2], hand, finger_lo, finger_hi;
    float elbow[3], wrist[3], palm[3], side, twist[2];
};
// (user 2026-11-27: a share on each bone, 0.3 and 0.8, wrung the forearm's skin like a towel as the wrist turned:
// the whole forearm turns with the hand now, as one piece)
const ArmRig kRig[2] = {
    {9, {12, 15}, 18, 21, 63, {0.128f, -0.004f, -0.107f}, {0.116f, 0.005f, 0.137f}, {0.117f, -0.003f, 0.204f}, -1,
     {1, 1}},
    {66, {69, -1}, 72, 75, 129, {-0.128f, -0.004f, -0.107f}, {-0.118f, -0.015f, 0.145f}, {-0.118f, -0.003f, 0.205f}, 1,
     {1, 0}},
};
// the arms' bone rows by gun (each gun's .db names its skeleton from World: row = 3 x its place). Most are the
// table's; the uzi's lacks the left hand's last fingertip (its right arm is a row early), the m249's the left
// wrist's twist joint and that fingertip, and the magnum's speed loader comes first (both arms seven rows on)
ArmRig RigOf(const std::string& code, int h) {
    ArmRig a = kRig[h];
    auto set = [&](int upper, int f0, int f1, int hand, int lo, int hi) {
        a.upper = upper, a.fore[0] = f0, a.fore[1] = f1, a.hand = hand, a.finger_lo = lo, a.finger_hi = hi;
    };
    if (code == "SMG") {
        if (h == 0) a.finger_hi = 60;
        else set(63, 66, -1, 69, 72, 129);
    } else if (code == "HVY" || code == "HV5") {
        if (h == 0) set(9, 12, -1, 15, 18, 60), a.twist[0] = 1, a.twist[1] = 0;  // the forearm takes the twist
        else set(63, 66, -1, 69, 72, 123);
    } else if (code == "MGN" || code == "MG5") {
        if (h == 0) set(30, 33, 36, 39, 42, 84);
        else set(87, 90, -1, 93, 96, 129);
    }
    return a;
}
// the free off hand's roll about its controller's pointing axis, clockwise as seen down the arm (user: 45°; then
// 2026-11-26, the thumb down on an upright controller: dev_fakehands measured it 72° below the controller's right,
// and the user's check, the controller turned 90° clockwise showing the thumb on top and the fingers out to the
// right, puts it on the controller's left side: 108° more). 2026-11-27, the user's controller held normally (their
// screenshots): the thumb out to the left, flat, the fingers curled up like an open palm: the thumb belongs on the
// controller's top (+90° about the axis, from -180° now: the roll moves the thumb one for one, -45 gave -72): 270°
// round from here, -243 = +117
constexpr float kFreeHandRoll = 117.0f * 3.14159265f / 180;
constexpr int kBone0 = 96 - 36;     // the constant (hardware order) of bone offset 0
constexpr float kUpperArm = 0.28f;  // shoulder to elbow (the mesh only has the lower half of the upper arm)
constexpr float kShortFore = 0.5f;  // the ARMS option's SHORT: this much of the forearm, from the wrist
// the elbow's way (VrPoseArms): the hand's own forearm line counts fully from kElbowFar from the shoulder, not at all
// by kElbowNear (folded at the chest), at most kElbowHandWeight against the body's down-and-out; eased over this long
constexpr float kElbowNear = 0.22f, kElbowFar = 0.42f, kElbowHandWeight = 1.6f, kElbowEaseMs = 70.0f;
constexpr float kElbowRoll = 0.7f;  // the away-from-thumb way's weight against down-and-out (blackVR's kElbowFollow)
// (user 2027-01-01, without body tracking: a look at the card holder had the elbow fall inward) the hand turned over, its thumb
// inward and down: the elbow up and out, from kLiftFrom degrees past thumb up, all of it at kLiftAll; with the forearm across
// the chest that much sooner
constexpr float kLiftFrom = 50, kLiftAll = 130, kLiftFromAcross = 25, kLiftAllAcross = 40;
// 0 to 1: the thumb's and the hand's own way (local space: y up), side -1 the left. Nothing where the hand points straight up or down
float ElbowLift(const float* thumb, const float* fwd, const float* right, float side) {
    const float flat = std::sqrt(std::max(0.0f, 1 - fwd[1] * fwd[1]));
    if (flat < 1e-3f) return 0;
    auto step = [](float v, float lo, float hi) { v = std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f); return v * v * (3 - 2 * v); };
    // the thumb round the hand's line: up, and across it to the body's side
    const float up[3] = {-fwd[1] * fwd[0] / flat, flat, -fwd[1] * fwd[2] / flat};
    const float in[3] = {side * (fwd[1] * up[2] - fwd[2] * up[1]), side * (fwd[2] * up[0] - fwd[0] * up[2]), side * (fwd[0] * up[1] - fwd[1] * up[0])};
    float turn = std::atan2(-(thumb[0] * in[0] + thumb[1] * in[1] + thumb[2] * in[2]), thumb[0] * up[0] + thumb[1] * up[1] + thumb[2] * up[2]) * 57.29578f;
    if (turn < -110) turn += 360;  // (thumb down and on: still turned over)
    const float across = std::clamp(-side * (fwd[0] * right[0] + fwd[2] * right[2]), 0.0f, 1.0f);
    return step(turn, kLiftFrom - kLiftFromAcross * across, kLiftAll - kLiftAllAcross * across) * (1 - step(turn, 200, 245)) * step(flat, 0.15f, 0.45f);
}
constexpr float kGraspWristMax = 0.96f;   // and its wrist bent toward the arm's own way to the shoulder, at most 55 degrees
constexpr float kSleeveOut = 2.2f;       // with the elbow tracked, the upper arm's half drawn this much longer
constexpr float kSeenWristMax = 1.3f;     // the same with the elbow tracked, the arm being the player's own: 75 degrees
constexpr float kGraspBendMax = 1.1345f;  // the off hand on the gun: the upper arm at most 65 degrees off its forearm
constexpr float kShoulderOut = 0.17f, kShoulderDown = 0.24f, kShoulderBack = 0.06f;  // from the head's middle

// affine 3x4, row-major [R | t]
struct Aff {
    float m[12];
};
constexpr Aff kIdentityAff{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}};
Aff Compose(const Aff& a, const Aff& b) {  // a ∘ b
    Aff o{};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) o.m[i * 4 + j] = a.m[i * 4] * b.m[j] + a.m[i * 4 + 1] * b.m[4 + j] + a.m[i * 4 + 2] * b.m[8 + j];
        o.m[i * 4 + 3] = a.m[i * 4] * b.m[3] + a.m[i * 4 + 1] * b.m[7] + a.m[i * 4 + 2] * b.m[11] + a.m[i * 4 + 3];
    }
    return o;
}
void Apply(const Aff& a, const float* p, float* o) {
    float r[3];
    for (int i = 0; i < 3; i++) r[i] = a.m[i * 4] * p[0] + a.m[i * 4 + 1] * p[1] + a.m[i * 4 + 2] * p[2] + a.m[i * 4 + 3];
    std::memcpy(o, r, 12);
}
Aff FromRotPos(const float* R, const float* t) {
    Aff o{};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) o.m[i * 4 + j] = R[i * 3 + j];
        o.m[i * 4 + 3] = t[i];
    }
    return o;
}
Aff Inverse(const Aff& a) {  // rotation and translation only (K and the z flip)
    float R[9], t[3];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) R[i * 3 + j] = a.m[j * 4 + i];
    for (int i = 0; i < 3; i++) t[i] = -(R[i * 3] * a.m[3] + R[i * 3 + 1] * a.m[7] + R[i * 3 + 2] * a.m[11]);
    return FromRotPos(R, t);
}
// x → R(x − from) + to
Aff Pivot(const float* R, const float* from, const float* to) {
    float t[3];
    for (int i = 0; i < 3; i++) t[i] = to[i] - (R[i * 3] * from[0] + R[i * 3 + 1] * from[1] + R[i * 3 + 2] * from[2]);
    return FromRotPos(R, t);
}
Aff Bone(const float (*c)[4], int off) {
    Aff o;
    for (int r = 0; r < 3; r++) std::memcpy(&o.m[r * 4], c[kBone0 + off + r], 16);
    return o;
}
void SetBone(float (*c)[4], int off, const Aff& a) {
    for (int r = 0; r < 3; r++) std::memcpy(c[kBone0 + off + r], &a.m[r * 4], 16);
}
// the walther's bolt and the shotguns' pumps are the player's (user): the game's cycling after each shot (the part
// back and forward, a hand on it) isn't drawn. While that part's bone is off its rest (on the gun's root, as every
// gun part at rest) it's put back on the root, and the arms keep their last pose on the gun (relative to its root)
bool WorkedGun(const std::string& code, int& root, int& slide) {
    if (code == "SNR" || code == "SN5") return root = 75, slide = 84, true;
    if (code == "SHG" || code == "SH5") return root = 108, slide = 111, true;
    if (code == "RM1" || code == "RM5") return root = 108, slide = 117, true;
    // the magnum: none of the game's animations on it (user: one took over at times): its root held at rest, the
    // cylinder (120) on it (vr_reload.cpp turns it); its arms held apart (VrPoseArms)
    if (code == "MGN" || code == "MG5") return root = 111, slide = 120, true;
    return false;
}
std::atomic<int64_t> g_cycled_ms{0};  // steady ms the game last had a worked gun's part off its rest
// a worked gun's root as it rests (user: the game's rock back after a shot, and every other move of the gun in the
// hand, isn't drawn; the player works the gun and the hand holds it): taken once a gun is out and settled (1.5 s
// after it's first drawn, not cycling), then the root is held there in every draw of it, gun and arms
struct RootRest {
    std::string code;
    int64_t since = 0;
    bool ok = false;
    Aff root;
};
RootRest g_root_rest;
std::mutex g_root_lock;
// the magnum's rest kept for the session (user: a game animation still took over the hands: each time it came out, its
// arms, root and muzzle were the game's own for the 1.5 s before they were held): on from its next first draw.
// (user 2026-12-25: the root, the arms and the muzzle's frame were each taken on their own clock, up to 5 s apart, with
// the game's fire animation going between them: the gun was left 11 deg down and 24 rolled in the hand for good. Now
// all of one draw: the root and the arms on it with the gun idle, the frame worked out from that root)
struct MagnumRest {
    bool root_ok = false, arms_ok = false;
    Aff root{}, arms[44]{};  // the arms against the root
};
std::map<std::string, MagnumRest> g_magnum_rest;  // by code; g_root_lock
bool Magnum(const std::string& code) { return code == "MGN" || code == "MG5"; }
// where the frame's grip (kGrips back and down from the game's muzzle) is on the magnum's root, its own axes (measured
// at rest, the same each time: the muzzle's locator is fixed to the root)
constexpr float kMagnumGrip[3] = {0.0f, -0.0369f, 0.0174f};
// and the shotguns' (dev_retlog, 2026-12-28; the same to half a millimetre idle, their locators fixed to the root too)
constexpr float kSpasGrip[3] = {0.0f, -0.0465f, 0.0607f}, kRemingtonGrip[3] = {0.0f, -0.0213f, 0.2099f};
// a worked gun whose held frame comes from its held root, null for the walther. (user 2026-12-28: "the shotgun reticle is
// off again, off to the side": the shotguns' frame and root were each held on their own clock, the game's gun swaying or
// kicking between them, and its muzzle, still moving, was put on the held frame: the reticle wandered about the barrel)
const float* RootGrip(const std::string& code) {
    static const bool old = std::filesystem::exists(app::ExeDir() / "dev_retold");
    if (Magnum(code)) return kMagnumGrip;
    if (old) return nullptr;
    if (code == "SHG" || code == "SH5") return kSpasGrip;
    return code == "RM1" || code == "RM5" ? kRemingtonGrip : nullptr;
}
int64_t SteadyMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
// each gun's root bone (its .db: the rifles' 75, the pistols', smgs' and shotguns' 108, ...: as LogBarrel)
int GunRoot(const std::string& code) {
    static const std::set<std::string> k108 = {"PST", "PS5", "GK1", "GK5", "SMG", "SM5", "SM3", "MC5",
                                               "RM1", "RM5", "SHG", "SH5", "RPG"};
    if (k108.count(code)) return 108;
    return code == "HVY" || code == "HV5" ? 90 : code == "MGN" || code == "MG5" ? 111 : code == "GRL" ? 105 : 75;
}
bool Cycling(const float (*c)[4], int root, int slide) {
    Aff r = Bone(c, root), sl = Bone(c, slide);
    float d = 0;
    for (int i = 0; i < 12; i++) d = std::max(d, std::fabs(r.m[i] - sl.m[i]));
    return d > 1e-3f;
}
std::string HeldGunCode() {
    if (!t_code.empty()) return t_code;
    std::lock_guard lock(g_lock);
    return g_code;
}

// rotation by angle about a unit axis, row-major
void AxisAngle(const float* u, float t, float* R) {
    float c = std::cos(t), s = std::sin(t), k = 1 - c;
    float m[9] = {c + u[0] * u[0] * k,        u[0] * u[1] * k - u[2] * s, u[0] * u[2] * k + u[1] * s,
                  u[1] * u[0] * k + u[2] * s, c + u[1] * u[1] * k,        u[1] * u[2] * k - u[0] * s,
                  u[2] * u[0] * k - u[1] * s, u[2] * u[1] * k + u[0] * s, c + u[2] * u[2] * k};
    std::memcpy(R, m, sizeof(m));
}
// the angle about axis from the forearm bone's y axis (turned by R, if given) to the hand bone's, both laid flat
// across the axis: how far the hand is rolled against the forearm
float HandRoll(const Aff& fore, const Aff& hand, const float* R, const float* axis) {
    float fy[3] = {fore.m[1], fore.m[5], fore.m[9]}, hy[3] = {hand.m[1], hand.m[5], hand.m[9]};
    if (R) {
        float t[3];
        for (int i = 0; i < 3; i++) t[i] = R[i * 3] * fy[0] + R[i * 3 + 1] * fy[1] + R[i * 3 + 2] * fy[2];
        std::memcpy(fy, t, sizeof(t));
    }
    for (float* v : {fy, hy}) {
        float d = v[0] * axis[0] + v[1] * axis[1] + v[2] * axis[2];
        for (int i = 0; i < 3; i++) v[i] -= axis[i] * d;
    }
    float x[3];
    Cross(fy, hy, x);
    return std::atan2(x[0] * axis[0] + x[1] * axis[1] + x[2] * axis[2], fy[0] * hy[0] + fy[1] * hy[1] + fy[2] * hy[2]);
}
float Dist(const float* a, const float* b) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

// ---- fingers: the game's finger bones curled by the controllers. A hand's fingers are found once per arms mesh
// from its vertices (bones sharing vertices are joined; the pivot between two is where they share), then each
// frame every joint is turned about the knuckle line from the game's pose to an angle between open and closed:
// the grip closes the middle, ring and little fingers, the trigger the index (resting on it: half), the thumb
// comes down when it touches the rest, the stick or a face button. Closed is the game's own pose on the gun when
// the hand holds it, a fist when it's free
struct Finger {
    int n = 0;
    int bone[3];
    float pivot[3][3];  // mesh space: where each bone meets its parent
    float dir[3][3];    // mesh space: each bone's direction (to the next pivot; the last to its own middle)
};
struct HandFingers {
    bool ok = false;
    Finger f[5];  // thumb, index, middle, ring, little
};
// by the gun (its rig) and the arms mesh's index count (render thread)
std::map<std::pair<std::string, uint32_t>, std::array<HandFingers, 2>> g_fingers;

constexpr float kDeg = 3.14159265f / 180;
// open: a relaxed hand; fist: closed when free (flex at the knuckle, middle and end joints)
constexpr float kOpenFlex[3] = {6 * kDeg, 8 * kDeg, 5 * kDeg};
constexpr float kFistFlex[3] = {80 * kDeg, 95 * kDeg, 55 * kDeg};
constexpr float kThumbOut = 40 * kDeg;  // the thumb lifted off when nothing touches it
// the game's thumb sits twisted on the mesh: turned back about its own line (user: 10-15° clockwise; mirrored
// between the hands)
constexpr float kThumbTwist = 12 * kDeg;
constexpr float kThumbRest = 0.6f;  // how far a free hand's thumb comes down when it touches (1: the game's pose)
// a free off hand (user: an open pose while it grips nothing, and a thumb that isn't flat): its bones laid by their ways
// in the hand itself, not bent on from the game's grip on a gun, whose splay and thumb it had kept. Each finger bone's
// way from straight, open and closed (knuckle, middle, end), the fingers' spread (to the thumb's side, index to little;
// gone in a fist); the thumb's ways (-fingers, -thumb's side, +palm, as thumb_ways): lifted, resting on the controller,
// closed over a fist
constexpr float kFreeOpen[4][3] = {{9, 22, 33}, {13, 29, 42}, {16, 34, 48}, {17, 36, 50}};  // degrees
constexpr float kFreeFist[3] = {78, 172, 228};
constexpr float kFreeSpread[4] = {7, 1.5f, -4, -11};
constexpr float kFreeThumb[3][3][3] = {
    {{-0.62f, -0.70f, 0.36f}, {-0.80f, -0.50f, 0.33f}, {-0.90f, -0.32f, 0.30f}},
    {{-0.66f, -0.52f, 0.54f}, {-0.88f, -0.18f, 0.44f}, {-0.93f, 0.05f, 0.36f}},
    {{-0.62f, -0.40f, 0.68f}, {-0.72f, 0.28f, 0.64f}, {-0.50f, 0.74f, 0.45f}},
};
// the gun hand's middle, ring and little fingers: closed on the gun, a grip press (not over the shoulder) opens or
// closes them (vr_body.cpp); closed again with each weapon
std::atomic<bool> g_gun_fingers_open{false};

void FindFingers(const std::string& code, const uint8_t* vb, uint32_t stride, const void* indices, bool index16,
                 uint32_t count, int32_t base, std::array<HandFingers, 2>& out) {
    // pivots between bone pairs from vertices weighted to both (the second weight over a quarter), and centroids
    std::map<std::pair<int, int>, std::array<double, 4>> pair;
    std::map<int, std::array<double, 4>> cent;
    std::vector<bool> seen;
    for (uint32_t i = 0; i < count; i++) {
        int64_t v = int64_t(index16 ? static_cast<const uint16_t*>(indices)[i] : static_cast<const uint32_t*>(indices)[i]) + base;
        if (v < 0) continue;
        if (size_t(v) >= seen.size()) seen.resize(size_t(v) + 1);
        if (seen[size_t(v)]) continue;
        seen[size_t(v)] = true;
        const uint8_t* p = vb + size_t(v) * stride;
        float pos[3];
        std::memcpy(pos, p, 12);
        const uint8_t* w = p + 12;
        int16_t ix[4];
        std::memcpy(ix, p + 16, 8);
        int a = -1, b = -1;
        for (int k = 0; k < 4; k++) {
            if (!w[k]) continue;
            auto& c = cent[ix[k]];
            for (int j = 0; j < 3; j++) c[j] += pos[j] * w[k];
            c[3] += w[k];
            if (a < 0 || w[k] > w[a]) b = a, a = k;
            else if (b < 0 || w[k] > w[b]) b = k;
        }
        if (a >= 0 && b >= 0 && w[b] > 60 && ix[a] != ix[b]) {
            auto& c = pair[{std::min(ix[a], ix[b]), std::max(ix[a], ix[b])}];
            for (int j = 0; j < 3; j++) c[j] += pos[j];
            c[3] += 1;
        }
    }
    auto pivot = [&](int x, int y, float* o) {
        auto it = pair.find({std::min(x, y), std::max(x, y)});
        if (it == pair.end() || it->second[3] < 2) return false;
        if (o)
            for (int j = 0; j < 3; j++) o[j] = float(it->second[j] / it->second[3]);
        return true;
    };
    for (int h = 0; h < 2; h++) {
        const ArmRig a = RigOf(code, h);
        HandFingers hf;
        std::vector<Finger> chains;
        std::set<int> used;
        // (the table's finger rows first; none found there (the shotguns' arms, 2026-11-27: 0 chains), any bone sharing
        // skin with the hand)
        int lo = a.finger_lo, hi = a.finger_hi;
        bool any = false;
        for (int root = lo; root <= hi && !any; root += 3) any = pivot(a.hand, root, nullptr);
        if (!any) lo = 0, hi = 129;
        for (int root = lo; root <= hi; root += 3) {
            Finger f;
            if (root == a.hand || root == a.upper || root == a.fore[0] || root == a.fore[1]) continue;
            if (used.count(root) || !pivot(a.hand, root, f.pivot[0])) continue;
            f.bone[0] = root, f.n = 1;
            used.insert(root);
            // down the finger: the next bone sharing vertices with this one, higher in the list
            while (f.n < 3) {
                int next = -1;
                for (int b = f.bone[f.n - 1] + 3; b <= hi && next < 0; b += 3)
                    if (!used.count(b) && pivot(f.bone[f.n - 1], b, f.pivot[f.n])) next = b;
                if (next < 0) break;
                f.bone[f.n++] = next;
                used.insert(next);
            }
            for (int k = 0; k < f.n; k++) {
                float to[3];
                if (k + 1 < f.n) {
                    std::memcpy(to, f.pivot[k + 1], 12);
                } else {
                    auto& c = cent[f.bone[k]];
                    for (int j = 0; j < 3; j++) to[j] = float(c[j] / std::max(c[3], 1.0));
                }
                for (int j = 0; j < 3; j++) f.dir[k][j] = to[j] - f.pivot[k][j];
                Normalize(f.dir[k]);
            }
            chains.push_back(f);
        }
        if (chains.size() < 5) {
            std::string near_hand;  // (what shares skin with the hand, for a rig of another make)
            for (const auto& [k, v] : pair)
                if ((k.first == a.hand || k.second == a.hand) && near_hand.size() < 80)
                    near_hand += " " + std::to_string(k.first == a.hand ? k.second : k.first) + "x" + std::to_string(int(v[3]));
            LOGR("vr arms: %s %s hand: %zu finger chains (5 wanted), bones %d..%d, hand %d; mesh %u, %zu bones, by the "
                 "hand:%s", code.c_str(), h ? "right" : "left", chains.size(), lo, hi, a.hand, count, cent.size(),
                 near_hand.c_str());
            out[h] = hf;
            continue;
        }
        // the thumb: the chain rooted nearest the wrist; then index to little by distance from the thumb's root
        auto wrist_dist = [&](const Finger& f) { return Dist(f.pivot[0], a.wrist); };
        std::sort(chains.begin(), chains.end(), [&](const Finger& x, const Finger& y) { return wrist_dist(x) < wrist_dist(y); });
        hf.f[0] = chains[0];
        std::vector<Finger> rest(chains.begin() + 1, chains.end());
        std::sort(rest.begin(), rest.end(), [&](const Finger& x, const Finger& y) {
            return Dist(x.pivot[0], hf.f[0].pivot[0]) < Dist(y.pivot[0], hf.f[0].pivot[0]);
        });
        // (the index the nearest; then the others by distance from the index's root, in a row along the knuckles:
        // from the thumb's root the middle and ring are about as far, and the walther's came swapped, 2026-12-04)
        std::sort(rest.begin() + 1, rest.end(), [&](const Finger& x, const Finger& y) {
            return Dist(x.pivot[0], rest[0].pivot[0]) < Dist(y.pivot[0], rest[0].pivot[0]);
        });
        for (int i = 0; i < 4; i++) hf.f[i + 1] = rest[i];
        hf.ok = true;
        out[h] = hf;
        LOGR("vr arms: %s hand fingers: thumb %d, index %d, middle %d, ring %d, little %d (%zu chains)",
             h ? "right" : "left", hf.f[0].bone[0], hf.f[1].bone[0], hf.f[2].bone[0], hf.f[3].bone[0],
             hf.f[4].bone[0], chains.size());
    }
}

void RotOf(const Aff& a, const float* v, float* o) {
    for (int i = 0; i < 3; i++) o[i] = a.m[i * 4] * v[0] + a.m[i * 4 + 1] * v[1] + a.m[i * 4 + 2] * v[2];
}
float SignedAngle(const float* a, const float* b, const float* axis) {
    float x[3];
    Cross(a, b, x);
    return std::atan2(x[0] * axis[0] + x[1] * axis[1] + x[2] * axis[2], a[0] * b[0] + a[1] * b[1] + a[2] * b[2]);
}

// the borrowed off hands' odd finger (user 2026-12-04: the walther's middle finger mangled, the uzi's little one):
// their game left hand isn't a real pose (the uzi's clenched and hidden, the walther's turned at the stock), and the
// curl only bends a finger about the knuckle line, so a finger the game left twisted or splayed stays so. Of the
// middle, ring and little, the one whose bones turn furthest from the other two's (kOddFinger on average) is laid
// as the one nearest the others: each bone given that finger's turn, put on at its own joints (the fingers lie side
// by side in the mesh, so the same turn reads as the same shape). Before the curl, which then bends it as the rest
float TurnAngle(const Aff& a, const Aff& b) {  // between two bones' turns
    float tr = 0;
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 3; k++) tr += a.m[k * 4 + i] * b.m[k * 4 + i];
    return std::acos(std::clamp((tr - 1) / 2, -1.0f, 1.0f));
}
constexpr float kOddFinger = 25 * 3.14159265f / 180;
void LayOddFinger(float (*c)[4], const ArmRig& a, const HandFingers& hf, const std::string& code) {
    float apart[5] = {};
    for (int i = 2; i < 5; i++)
        for (int j = 2; j < 5; j++) {
            if (i == j) continue;
            int n = std::min(hf.f[i].n, hf.f[j].n);
            for (int k = 0; k < n; k++)
                apart[i] += TurnAngle(Bone(c, hf.f[i].bone[k]), Bone(c, hf.f[j].bone[k])) / float(n * 2);
        }
    int best = 2, odd = 2;
    for (int i = 3; i < 5; i++) {
        if (apart[i] < apart[best]) best = i;
        if (apart[i] > apart[odd]) odd = i;
    }
    static std::set<std::string> told;
    if (told.insert(code).second)
        LOGR("vr arms: %s off hand's fingers apart: middle %.0f, ring %.0f, little %.0f deg; %s laid as %s", code.c_str(),
             double(apart[2] / kDeg), double(apart[3] / kDeg), double(apart[4] / kDeg),
             apart[odd] > kOddFinger && odd != best ? (odd == 2 ? "middle" : odd == 3 ? "ring" : "little") : "none",
             best == 2 ? "middle" : best == 3 ? "ring" : "little");
    if (odd == best || apart[odd] <= kOddFinger) return;
    const Finger& from = hf.f[best];
    const Finger& to = hf.f[odd];
    Aff hand = Bone(c, a.hand);
    float at[3];
    Apply(hand, to.pivot[0], at);  // its knuckle where the hand has it
    for (int k = 0; k < to.n; k++) {
        Aff b = Bone(c, from.bone[std::min(k, from.n - 1)]);
        if (k > 0) Apply(Bone(c, to.bone[k - 1]), to.pivot[k], at);  // its joint where the bone above now ends
        float p[3];
        Apply(b, to.pivot[k], p);
        for (int i = 0; i < 3; i++) b.m[i * 4 + 3] += at[i] - p[i];
        SetBone(c, to.bone[k], b);
    }
}

// one hand's fingers curled in G (before the hand is moved): curl 0 open .. 1 closed per finger (thumb: down)
// geo: the curl's direction from the mesh's own hand (toward the thumb's side of the palm), not from the game's pose:
// a gun whose game left hand isn't a real pose (the uzi's clenched and hidden, the walther's turned) read it backward
// and "open" bent the fingers further into a fist (user, 2026-11-25: point with the off hand)
// (user 2026-12-18, blackVR's WrapFingers: MIT) a held thing the fingers close on rather than to a set curl: a cylinder
// along the fist's axis (the knuckle line) or a ball, its middle kWrapAlong of the way from the wrist to the knuckles and
// kWrapPalm plus its radius out from the palm. Each joint of the four fingers bends from open, joint by joint, till its
// bone's end comes kWrapFinger off the surface (or as far as a fist where it misses); the thumb as before
// a hand's own axes in its mesh (blackVR's hand frame): F along the fingers (the wrist to the middle knuckle), T to the
// thumb's side (the knuckle line, little to index, square to F), P into the palm (the thumb's root's side of the
// fingers' plane), and the palm: the wrist and middle knuckle's midpoint
void HandAxes(const ArmRig& a, const HandFingers& hf, float* F, float* T, float* P, float* palm) {
    const float* K = hf.f[2].pivot[0];
    for (int j = 0; j < 3; j++) F[j] = K[j] - a.wrist[j], palm[j] = (K[j] + a.wrist[j]) * 0.5f;
    Normalize(F);
    float lat[3], mid[3] = {}, th[3];
    for (int j = 0; j < 3; j++) lat[j] = hf.f[1].pivot[0][j] - hf.f[4].pivot[0][j];
    const float lf = lat[0] * F[0] + lat[1] * F[1] + lat[2] * F[2];
    for (int j = 0; j < 3; j++) T[j] = lat[j] - F[j] * lf;
    Normalize(T);
    Cross(T, F, P);
    for (int i = 1; i < 5; i++)
        for (int j = 0; j < 3; j++) mid[j] += hf.f[i].pivot[0][j] * 0.25f;
    for (int j = 0; j < 3; j++) th[j] = hf.f[0].pivot[0][j] - mid[j];
    if (P[0] * th[0] + P[1] * th[1] + P[2] * th[2] < 0)
        for (int j = 0; j < 3; j++) P[j] = -P[j];
}

struct Wrap {
    float radius = 0;  // 0: none
    bool ball = false;
};
constexpr float kWrapAlong = 0.85f, kWrapPalm = 0.012f, kWrapFinger = 0.009f;

void CurlFingers(float (*c)[4], const ArmRig& a, const HandFingers& hf, const float* curl, bool on_gun, bool geo = false,
                 const std::string& code = {}, Wrap wrap = {}, const float (*grasp)[3] = nullptr,
                 const float (*thumb_ways)[3] = nullptr, bool free_hand = false) {
    Aff hb = Bone(c, a.hand);
    float free_thumb[3][3];
    if (free_hand) {
        // (closed over the fist only as far as the fingers are, and only while it's down)
        const float down = std::clamp(curl[0], 0.0f, 1.0f), fist = down * std::clamp(curl[2] * 1.25f - 0.25f, 0.0f, 1.0f);
        for (int k = 0; k < 3; k++)
            for (int j = 0; j < 3; j++) {
                const float rest = kFreeThumb[0][k][j] + (kFreeThumb[1][k][j] - kFreeThumb[0][k][j]) * down;
                free_thumb[k][j] = rest + (kFreeThumb[2][k][j] - rest) * fist;
            }
        thumb_ways = free_thumb;
    }
    // the knuckle line, across the hand from the little finger to the index, in G
    float lat_m[3], lat[3];
    for (int j = 0; j < 3; j++) lat_m[j] = hf.f[1].pivot[0][j] - hf.f[4].pivot[0][j];
    Normalize(lat_m);
    RotOf(hb, lat_m, lat);
    Normalize(lat);
    // flexing curls toward the palm: the axis turned so the game's grip (curled) reads positive
    float sum = 0;
    for (int i = 1; i < 5; i++) {
        float hd[3], d[3], wr[3];
        for (int j = 0; j < 3; j++) wr[j] = hf.f[i].pivot[0][j] - a.wrist[j];
        Normalize(wr);
        RotOf(hb, wr, hd);
        RotOf(Bone(c, hf.f[i].bone[0]), hf.f[i].dir[0], d);
        sum += SignedAngle(hd, d, lat);
    }
    bool flip = sum < 0;
    {
        // the mesh's palm side: the thumb's root off the plane of the knuckles and the wrist; a curl (+ about the
        // knuckle line, little to index) carries a finger toward it
        float mid[3] = {}, v[3], pn[3], th[3];
        for (int i = 1; i < 5; i++)
            for (int j = 0; j < 3; j++) mid[j] += hf.f[i].pivot[0][j] * 0.25f;
        for (int j = 0; j < 3; j++) v[j] = mid[j] - a.wrist[j], th[j] = hf.f[0].pivot[0][j] - mid[j];
        Cross(lat_m, v, pn);
        bool geo_flip = pn[0] * th[0] + pn[1] * th[1] + pn[2] * th[2] < 0;
        static std::set<std::string> told;
        if (!code.empty() && told.insert(code + (a.side < 0 ? "L" : "R")).second)
            LOGR("vr arms: %s %s hand's curl: from its pose %s, from the mesh %s%s", code.c_str(), a.side < 0 ? "left" : "right",
                 flip ? "flipped" : "kept", geo_flip ? "flipped" : "kept", geo ? " (the mesh's used)" : "");
        if (geo) flip = geo_flip;
    }
    if (flip)
        for (float& v : lat) v = -v;
    // the held thing in G (wrap): its middle and how far a point stands outside it
    float w_mid[3] = {};
    if (wrap.radius > 0) {
        float W[3], K[3] = {}, kp[3];
        Apply(hb, a.wrist, W);
        for (int i = 1; i < 5; i++) {
            Apply(hb, hf.f[i].pivot[0], kp);
            for (int j = 0; j < 3; j++) K[j] += kp[j] * 0.25f;
        }
        float v[3] = {K[0] - W[0], K[1] - W[1], K[2] - W[2]}, n[3];
        Cross(lat, v, n);  // a curl (+ about lat) carries a finger this way: the palm's side
        Normalize(n);
        for (int j = 0; j < 3; j++) w_mid[j] = W[j] + v[j] * kWrapAlong + n[j] * (kWrapPalm + wrap.radius);
    }
    auto outside = [&](const float* q) {
        float d[3] = {q[0] - w_mid[0], q[1] - w_mid[1], q[2] - w_mid[2]};
        if (!wrap.ball) {
            const float al = d[0] * lat[0] + d[1] * lat[1] + d[2] * lat[2];
            for (int j = 0; j < 3; j++) d[j] -= lat[j] * al;
        }
        return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) - wrap.radius - kWrapFinger;
    };
    for (int i = 0; i < 5; i++) {
        const Finger& f = hf.f[i];
        Aff acc = kIdentityAff;  // what the joints above did, in G
        float prev[3];
        {
            float wr[3];
            for (int j = 0; j < 3; j++) wr[j] = f.pivot[0][j] - a.wrist[j];
            Normalize(wr);
            RotOf(hb, wr, prev);
        }
        for (int k = 0; k < f.n; k++) {
            Aff b = Bone(c, f.bone[k]);
            float d[3], p[3];
            RotOf(b, f.dir[k], d);
            Normalize(d);
            Apply(b, f.pivot[k], p);
            if ((i == 0 && thumb_ways) || free_hand) {
                // a fitted thumb (blackVR's): each bone turned onto its way in the hand (HandAxes, G)
                float F[3], T[3], P[3], pm[3], Fg[3], Tg[3], Pg[3], want_d[3], pre[3], R[9];
                HandAxes(a, hf, F, T, P, pm);
                RotOf(hb, F, Fg), RotOf(hb, T, Tg), RotOf(hb, P, Pg);
                float fw[3];
                if (i > 0) {
                    const int kk = std::min(k, 2);
                    const float shut = std::clamp(curl[i], 0.0f, 1.0f);
                    const float bend = (kFreeOpen[i - 1][kk] + (kFreeFist[kk] - kFreeOpen[i - 1][kk]) * shut) * kDeg;
                    const float side = kFreeSpread[i - 1] * (1 - shut) * kDeg;
                    fw[0] = -std::cos(bend) * std::cos(side), fw[1] = -std::sin(side), fw[2] = std::sin(bend) * std::cos(side);
                }
                const float* w = i > 0 ? fw : thumb_ways[std::min(k, 2)];
                for (int j = 0; j < 3; j++) want_d[j] = -w[0] * Fg[j] - w[1] * Tg[j] + w[2] * Pg[j];
                Normalize(want_d);
                RotOf(Inverse(acc), want_d, pre);
                RotateOnto(d, pre, R);
                acc = Compose(acc, Pivot(R, p, p));
                SetBone(c, f.bone[k], Compose(acc, b));
                continue;
            }
            if (i == 0 && k == 0) {
                // the thumb's twist, about its own line at its root
                float T[9];
                AxisAngle(d, kThumbTwist * a.side, T);
                acc = Pivot(T, p, p);
            }
            float flex = SignedAngle(prev, d, lat), want;
            if (i == 0) {
                // the thumb, lifted at its root away from the palm (the other way about the knuckle line from the
                // fingers' curl) with the joints above eased straight. Down on the gun is the game's own pose; on a
                // free hand it rests partway, the game's free pose lies flat and looks broken (user)
                float lift = on_gun ? 1 - curl[0] : 1 - curl[0] * kThumbRest;
                want = flex + (k == 0 ? kThumbOut : -flex * 0.7f) * lift;
            } else if (grasp) {
                // a fitted grasp (blackVR's curls: each bone's way from straight, so a joint's bend is its bone's less
                // the one before's), closed from open by curl
                const int kk = std::min(k, 2);
                const float rel = grasp[i - 1][kk] - (kk ? grasp[i - 1][kk - 1] : 0.0f);
                want = kOpenFlex[kk] + (rel - kOpenFlex[kk]) * curl[i];
            } else if (wrap.radius > 0) {
                // bent from open till the bone's end meets the held thing (its end: the next joint, or the tip's 80%
                // of the bone before), the joint above's bend carried
                const int kk = std::min(k, 2);
                float pa[3], da[3];
                Apply(acc, p, pa);
                RotOf(acc, d, da);
                float len;
                if (k + 1 < f.n) {
                    float e[3] = {f.pivot[k + 1][0] - f.pivot[k][0], f.pivot[k + 1][1] - f.pivot[k][1], f.pivot[k + 1][2] - f.pivot[k][2]};
                    len = std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
                } else if (k > 0) {
                    float e[3] = {f.pivot[k][0] - f.pivot[k - 1][0], f.pivot[k][1] - f.pivot[k - 1][1], f.pivot[k][2] - f.pivot[k - 1][2]};
                    len = 0.8f * std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
                } else {
                    len = 0.03f;
                }
                auto clear = [&](float ang) {
                    float R[9], dd[3], end[3];
                    AxisAngle(lat, ang - flex, R);
                    for (int j = 0; j < 3; j++) dd[j] = R[j * 3] * da[0] + R[j * 3 + 1] * da[1] + R[j * 3 + 2] * da[2];
                    for (int j = 0; j < 3; j++) end[j] = pa[j] + dd[j] * len;
                    return outside(end) > 0;
                };
                const float lo = kOpenFlex[kk], hi = std::max(kFistFlex[kk], lo);  // (relative bends: none back)
                float touch = hi;
                constexpr int kSteps = 48;
                for (int st = 1; st <= kSteps; st++) {
                    const float ang = lo + (hi - lo) * float(st) / kSteps;
                    if (clear(ang)) continue;
                    float x0 = lo + (hi - lo) * float(st - 1) / kSteps, x1 = ang;
                    for (int b = 0; b < 8; b++) {
                        const float m = (x0 + x1) * 0.5f;
                        (clear(m) ? x0 : x1) = m;
                    }
                    touch = x0;
                    break;
                }
                want = kOpenFlex[kk] + (touch - kOpenFlex[kk]) * curl[i];
            } else {
                float closed = on_gun ? flex : std::max(flex, kFistFlex[std::min(k, 2)]);
                want = kOpenFlex[std::min(k, 2)] + (closed - kOpenFlex[std::min(k, 2)]) * curl[i];
            }
            float R[9];
            AxisAngle(lat, want - flex, R);
            Aff turn = Pivot(R, p, p);
            acc = Compose(acc, turn);
            SetBone(c, f.bone[k], Compose(acc, b));
            std::memcpy(prev, d, sizeof(d));
        }
    }
}

// the AK's gun hand (user 2026-12-08, video 22:35: its game pose's fingers splayed and messy round the grip): the
// fingers of a like rifle's grip instead (the M16's, else the G36's). The arms are one skeleton in every gun (kRig),
// so a finger bone's turn from the hand's carries over: recorded when one of those is held (kept in the app's folder,
// vr_grip_right.bin, so one hold does it for good) and laid on the AK's hand at its own joints, before the curl
struct GripDonor {
    bool ok = false;
    int rank = 9;      // 0 the M16's, 1 the G36's (the better one kept)
    float r[5][3][9];  // each finger bone's turn from the hand's
};
GripDonor g_grip_donor;
int DonorRank(const std::string& code) {
    return code == "M16" || code == "M45" ? 0 : code == "ASR" || code == "AS5" ? 1 : 9;
}
std::filesystem::path DonorFile() { return app::ExeDir() / "vr_grip_right.bin"; }
void LoadDonor() {
    static bool tried = false;
    if (tried) return;
    tried = true;
    if (FILE* f = std::fopen(DonorFile().string().c_str(), "rb")) {
        GripDonor d;
        d.ok = std::fread(&d.rank, sizeof(d.rank), 1, f) == 1 && std::fread(d.r, sizeof(d.r), 1, f) == 1;
        std::fclose(f);
        if (d.ok && d.rank < g_grip_donor.rank) g_grip_donor = d;
        LOGR("vr arms: right grip for the AK %s (rank %d)", d.ok ? "loaded" : "unreadable", d.rank);
    }
}
void CaptureGrip(const float (*c)[4], const ArmRig& a, const HandFingers& hf, const std::string& code) {
    LoadDonor();
    int rank = DonorRank(code);
    if (rank > g_grip_donor.rank || (rank == g_grip_donor.rank && g_grip_donor.ok)) return;  // (once a session)
    GripDonor d;
    d.ok = true, d.rank = rank;
    Aff hi = Inverse(Bone(c, a.hand));
    for (int i = 0; i < 5; i++)
        for (int k = 0; k < 3; k++) {
            Aff rel = Compose(hi, Bone(c, hf.f[i].bone[std::min(k, std::max(hf.f[i].n - 1, 0))]));
            for (int x = 0; x < 3; x++)
                for (int y = 0; y < 3; y++) d.r[i][k][x * 3 + y] = rel.m[x * 4 + y];
        }
    g_grip_donor = d;
    if (FILE* f = std::fopen(DonorFile().string().c_str(), "wb")) {
        std::fwrite(&d.rank, sizeof(d.rank), 1, f);
        std::fwrite(d.r, sizeof(d.r), 1, f);
        std::fclose(f);
    }
    LOGR("vr arms: right grip recorded from the %s for the AK", code.c_str());
}
bool LayDonorGrip(float (*c)[4], const ArmRig& a, const HandFingers& hf) {
    LoadDonor();
    if (!g_grip_donor.ok) return false;
    Aff hand = Bone(c, a.hand);
    for (int i = 0; i < 5; i++) {
        const Finger& f = hf.f[i];
        float at[3];
        Apply(hand, f.pivot[0], at);  // its knuckle where the hand has it
        for (int k = 0; k < f.n; k++) {
            if (k > 0) Apply(Bone(c, f.bone[k - 1]), f.pivot[k], at);  // where the bone above now ends
            float t[3] = {};
            Aff b = Compose(hand, FromRotPos(g_grip_donor.r[i][k], t));
            float p[3];
            Apply(b, f.pivot[k], p);
            for (int j = 0; j < 3; j++) b.m[j * 4 + 3] += at[j] - p[j];
            SetBone(c, f.bone[k], b);
        }
    }
    return true;
}

// ---- the game's own grips (user 2026-12-08: "use bits of the game's own animations for things our hands will do";
// then: learn every gun's from the game's own reloads, run on the headset with the hold-off off): while the off hand
// holds a gun's magazine (the magnum's speed loader) or its slide or charging handle, the hand and its fingers as
// the game's own animation has them on that part, for as long as it's held. Not the shotguns' shells nor the
// launchers' rounds (their pinch and wrap stay: user). Learned whenever the game's animation moves a part off the
// gun's root (the parts are rigid with it at rest): the frame its off hand's palm is nearest the part, every left
// hand bone relative to the part (a magazine: 2 cm or more out of the gun; a slide or handle: 1.2 cm back). The
// game's own reloads (dev_dumpreload) show the magazines; its draws and cycles the slides. And the magnum's hammer:
// its turn furthest from the root (cocked), held there always (user: no rock after a shot, locked back). Saved in
// the app's folder (vr_grips.bin), the silver guns sharing their plain twins'. The gun's bones and the arms' are
// separate draws (their bone sets differ): each leaves its raw pose here, the second of a frame's pair learns
constexpr int kGripBones = 24;
struct GunRaw {
    std::string code;
    int64_t ms = 0;
    Aff root{}, rack{}, mag{}, hammer{};
    bool rack_ok = false, mag_ok = false, hammer_ok = false, shells = false;
    float rack_pt[3] = {}, mag_mid[3] = {};
};
struct ArmsRaw {
    std::string code;
    int64_t ms = 0;
    int n = 0;
    int bone[kGripBones];
    Aff b[kGripBones];
    float palm[3] = {};
};
GunRaw g_gun_raw;
ArmsRaw g_arms_raw;
int64_t g_learned_pair = 0;  // the pair last learned from (once a pair)
struct Drawn {             // a part as last drawn (C), for the hand to ride
    std::string code;
    Aff c{};
    int64_t ms = 0;
};
Drawn g_drawn_rack, g_drawn_mag;
// (user 2026-12-30: "if I go under handed racking the AK, will my hand show that way?") a slide or handle taken with the
// palm turned up, from under the gun: the player's own turn kept, the fist closed on the part. By the roll about the gun:
// the game's grips lie along it, so the palms' angle told nothing (71 to 125 degrees whatever the roll, 2026-12-30)
constexpr float kOwnRack = 45.0f, kOwnRackEnd = 170.0f;  // degrees
struct OwnRack {
    bool held = false, own = false;
    float radius = 0, along = 0;  // what the fingers close on, m; how far along a pistol's slide
};
OwnRack g_own_rack;  // render thread
// the free off hand's bone against the gun hand's K (arms draw: Inverse(K) · D · hand), for the speed loader to be put
// where the game's own reload holds it in that hand (VrHandMag)
std::mutex g_free_left_lock;
Aff g_free_left{};
std::string g_free_left_code;
int64_t g_free_left_ms = 0;
struct RackGrip {
    float dist = 1e9f;     // its palm from the part when taken (the hammer: minus its turn)
    int n = 0;
    int bone[kGripBones];
    Aff rel[kGripBones];   // each left hand bone from the part (the hammer: its bone from the root)
};
std::map<std::string, RackGrip> g_rack_grips;  // "<code>:rack", ":mag", ":hammer"
const char* const kSilverTwins[][2] = {{"AK5", "AK1"}, {"PS5", "PST"}, {"GK5", "GK1"}, {"AS5", "ASR"}, {"M45", "M16"},
                                       {"MP5", "MP1"}, {"P95", "P90"}, {"SM5", "SMG"}, {"MC5", "SM3"}, {"SN5", "SNR"},
                                       {"HV5", "HVY"}, {"MG5", "MGN"}, {"SH5", "SHG"}, {"RM5", "RM1"}};
std::string GripCode(const std::string& code) {
    for (const auto& t : kSilverTwins)
        if (code == t[0]) return t[1];
    return code;
}
std::filesystem::path RackGripFile() { return app::ExeDir() / "vr_grips.bin"; }
void LoadRackGrips() {
    static bool tried = false;
    if (tried) return;
    tried = true;
    FILE* f = std::fopen(RackGripFile().string().c_str(), "rb");
    if (!f) return;
    char key[16];
    RackGrip g;
    while (std::fread(key, 16, 1, f) == 1 && std::fread(&g, sizeof(g), 1, f) == 1)
        if (g.n > 0 && g.n <= kGripBones) key[15] = 0, g_rack_grips[key] = g;
    std::fclose(f);
    LOGR("vr arms: %zu grips loaded (the game's own)", g_rack_grips.size());
}
void SaveRackGrips() {
    FILE* f = std::fopen(RackGripFile().string().c_str(), "wb");
    if (!f) return;
    for (const auto& [k, g] : g_rack_grips) {
        char key[16] = {};
        std::strncpy(key, k.c_str(), 15);
        std::fwrite(key, 16, 1, f);
        std::fwrite(&g, sizeof(g), 1, f);
    }
    std::fclose(f);
}
// the grips the headset build read from the disc's animations (ondevice GripExtractor, tools/animgrips.py: the
// clips' own frames, not the play's blends), preferred to the learned ones; none, or a gun it found none for: those.
// To take it out: this and the build's step (GripExtractor and its call in GameBuilder)
std::map<std::string, RackGrip> g_disc_grips;
void ReadDiscGrips() {
    std::filesystem::path path = app::ExeDir() / "vr_grips_disc.bin";
#ifndef __ANDROID__
    // pcvr / steam frame: the game's folder (the builder writes it there), else beside the exe (dist\pcvr), where the
    // disc is looked for too (game_files.cpp); a missing file said, not silent (it was: no grips, nothing in the log)
    if (!std::filesystem::exists(path))
        if (const char* base = SDL_GetBasePath()) path = std::filesystem::path(base) / "vr_grips_disc.bin";
#endif
    FILE* f = std::fopen(path.string().c_str(), "rb");
    if (!f) {
#ifndef __ANDROID__
        LOGR("vr arms: no grips from the disc's animations (%s missing: run the Builder)", path.string().c_str());
#endif
        return;
    }
    char key[16];
    RackGrip g;
    while (std::fread(key, 16, 1, f) == 1 && std::fread(&g, sizeof(g), 1, f) == 1)
        if (g.n > 0 && g.n <= kGripBones) key[15] = 0, g_disc_grips[key] = g;
    std::fclose(f);
    LOGR("vr arms: %zu grips from the disc's animations (%s)", g_disc_grips.size(), path.string().c_str());
}
// once, whichever thread asks first (desktop asks at the first weapon too, so the log shows it from the start)
void LoadDiscGrips() {
    static std::once_flag once;
    std::call_once(once, ReadDiscGrips);
}
const RackGrip* FindGripFor(const std::string& code, const char* part);
// (user 2026-12-09) the MP5's handle grip (the disc's came from a fire clip) and the P90's magazine grip (it turned the
// hand round) are left to the hand as before; the walther racks with the G36's grip
const RackGrip* FindGrip(const std::string& code, const char* part) {
    const std::string g = GripCode(code);
    if ((g == "MP1" && std::strcmp(part, "rack") == 0) || (g == "P90" && std::strcmp(part, "mag") == 0)) return nullptr;
    if (g == "SNR" && std::strcmp(part, "rack") == 0) return FindGripFor("ASR", part);
    return FindGripFor(code, part);
}
const RackGrip* FindGripFor(const std::string& code, const char* part) {
    LoadDiscGrips();
    if (auto d = g_disc_grips.find(GripCode(code) + ":" + part); d != g_disc_grips.end() && d->second.n) {
        static std::set<std::string> told;
        if (told.insert(d->first).second) LOGR("vr arms: %s grip from the disc", d->first.c_str());
        return &d->second;
    }
    LoadRackGrips();
    auto it = g_rack_grips.find(GripCode(code) + ":" + part);
    return it != g_rack_grips.end() && it->second.n ? &it->second : nullptr;
}
float TurnOf(const Aff& a) {  // a rotation's angle
    return std::acos(std::clamp((a.m[0] + a.m[5] + a.m[10] - 1) / 2, -1.0f, 1.0f));
}
// both raw poses of one frame: learn what they show
void LearnGrips() {
    const GunRaw& g = g_gun_raw;
    const ArmsRaw& a = g_arms_raw;
    if (g.code.empty() || g.code != a.code || std::abs(g.ms - a.ms) > 3 || g_learned_pair == g.ms * 3 + a.ms) return;
    g_learned_pair = g.ms * 3 + a.ms;
    if (VrMeleeHidden()) return;
    LoadRackGrips();
    const std::string key = GripCode(g.code);
    bool changed = false;
    auto take = [&](const char* part, const Aff& at, float d, float moved) {
        RackGrip& best = g_rack_grips[key + ":" + part];
        if (d > best.dist - 0.003f) return;
        const bool first = best.n == 0;
        RackGrip n;
        n.dist = d;
        Aff inv = Inverse(at);
        for (int i = 0; i < a.n; i++) n.bone[n.n] = a.bone[i], n.rel[n.n++] = Compose(inv, a.b[i]);
        best = n;
        changed = true;
        if (first) LOGR("vr arms: %s %s grip learned from the game's animation, palm %.1f cm from it (moved %.1f cm)",
                        key.c_str(), part, d * 100, moved * 100);
    };
    if (g.rack_ok) {
        float on[3], rest[3];
        Apply(g.rack, g.rack_pt, on);
        Apply(g.root, g.rack_pt, rest);
        const float moved = Dist(on, rest), d = Dist(a.palm, on);
        if (moved >= 0.012f && d < 0.09f) take("rack", g.rack, d, moved);
    }
    if (g.mag_ok) {
        float on[3], rest[3];
        Apply(g.mag, g.mag_mid, on);
        Apply(g.root, g.mag_mid, rest);
        const float moved = Dist(on, rest), d = Dist(a.palm, on);
        if (moved >= 0.02f && d < 0.12f) take("mag", g.mag, d, moved);
    }
    if (g.hammer_ok) {
        const Aff rel = Compose(Inverse(g.root), g.hammer);
        const float turn = TurnOf(rel);
        RackGrip& best = g_rack_grips[key + ":hammer"];
        if (turn > 4 * kDeg && -turn < best.dist - 0.5f * kDeg) {
            const bool first = best.n == 0;
            best.dist = -turn, best.n = 1, best.bone[0] = 114, best.rel[0] = rel;
            changed = true;
            if (first) LOGR("vr arms: %s hammer's cocked turn learned: %.0f deg", key.c_str(), turn / kDeg);
        }
    }
    // saved at most twice a second (a pair a frame may better one many times in a row), the last change too
    static bool dirty = false;
    static int64_t saved = 0;
    dirty |= changed;
    if (dirty && SteadyMs() - saved > 500) saved = SteadyMs(), dirty = false, SaveRackGrips();
}
// the gun's draw: its parts, raw, before anything of ours moves them
void NoteGunRaw(const float (*c)[4], const std::string& code) {
    GunRaw& r = g_gun_raw;
    r = GunRaw{};
    r.code = code, r.ms = SteadyMs();
    r.root = Bone(c, GunRoot(code));
    int bone, rb;
    if (!VrPartsOf(code, bone, r.mag_mid, rb, r.rack_pt, r.shells)) r.shells = true;  // (none known: nothing learned)
    r.rack_ok = !r.shells && rb >= 0 && rb < 132;
    if (r.rack_ok) r.rack = Bone(c, rb);
    r.mag_ok = !r.shells && bone >= 0 && bone < 132;
    if (r.mag_ok) r.mag = Bone(c, bone);
    if (GripCode(code) == "MGN") r.hammer_ok = true, r.hammer = Bone(c, 114);
    LearnGrips();
}
// the arms' draw: the game's off hand, raw
void NoteArmsRaw(const float (*c)[4], const ArmRig& a, const std::string& code) {
    ArmsRaw& r = g_arms_raw;
    r.code = code, r.ms = SteadyMs(), r.n = 0;
    for (int b = a.hand; b <= a.finger_hi && r.n < kGripBones; b += 3) r.bone[r.n] = b, r.b[r.n++] = Bone(c, b);
    Apply(Bone(c, a.hand), a.palm, r.palm);
    LearnGrips();
}
void NoteDrawn(Drawn& d, const Aff& c_pose) { d.code = HeldGunCode(), d.c = c_pose, d.ms = SteadyMs(); }
// the off hand on a part: the game's grip, on the part where it's drawn. false: none learned for this gun
bool LayGrip(float (*c)[4], const Aff& Dinv, const std::string& code, const char* part, const Drawn& d) {
    const RackGrip* g = FindGrip(code, part);
    if (!g || d.code != code || SteadyMs() - d.ms > 100) return false;
    const Aff at = Compose(Dinv, d.c);  // (the other draw's C into this draw's G)
    for (int i = 0; i < g->n; i++) SetBone(c, g->bone[i], Compose(at, g->rel[i]));
    return true;
}
// the magnum's hammer, double action (user 2026-12-09): drawn back with the trigger's pull, down at the shot
// (VrMagnumHammer, vr_body.cpp), between its rest and the learned cocked turn, on the posed root. Its rest is the
// game's own, taken when it has the hammer down (under 1 deg from the root); till then the cocked turn's place, unturned
void HammerCocked(float (*c)[4], const std::string& code) {
    if (GripCode(code) != "MGN") return;
    const RackGrip* g = FindGrip(code, "hammer");
    if (!g) return;
    static Aff rest{};
    static bool have_rest = false;
    if (!have_rest) {
        rest = g->rel[0];
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) rest.m[i * 4 + j] = i == j ? 1.0f : 0.0f;
    }
    if (const Aff now = Compose(Inverse(Bone(c, 111)), Bone(c, 114)); TurnOf(now) < 1 * kDeg) {
        if (!have_rest) LOGR("vr gun: %s hammer's rest taken from the game's", code.c_str());
        rest = now, have_rest = true;
    }
    // (user 2026-12-09, a screenshot: the hammer sat up at rest: the game's unturned pose is the cocked one, the
    // learned turn the hammer down. Down at rest, up with the pull, down again at the shot)
    const float t = 1.0f - std::clamp(VrMagnumHammer(), 0.0f, 1.0f);
    // the cocked turn from the rest, as an axis and angle, a part of it taken
    const Aff d = Compose(Inverse(rest), g->rel[0]);
    const float* m = d.m;
    const float ang = std::acos(std::clamp((m[0] + m[5] + m[10] - 1) / 2, -1.0f, 1.0f));
    float u[3] = {m[9] - m[6], m[2] - m[8], m[4] - m[1]};
    const float l = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    Aff part{};
    if (l > 1e-6f) {
        for (float& x : u) x /= l;
        float R[9];
        AxisAngle(u, t * ang, R);
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) part.m[i * 4 + j] = R[i * 3 + j];
    } else {
        for (int i = 0; i < 3; i++) part.m[i * 4 + i] = 1;
    }
    for (int i = 0; i < 3; i++) part.m[i * 4 + 3] = t * m[i * 4 + 3];
    SetBone(c, 114, Compose(Bone(c, 111), Compose(rest, part)));
}

// the M249 by hand (user 2026-12-09; vr_reload.cpp M249Work): its top cover and belt drawn on the poses the disc's
// reload gives them, where the off hand has them (M249Parts, below VrPoseGun's), the hand on the game's own grip there
Drawn g_drawn_cover, g_drawn_belt;
constexpr int kM249Root = 90, kM249Cover = 93, kM249Clip = 96, kM249Box = 99;
constexpr int kM249Rounds[4] = {102, 105, 108, 111};
// a pose part way along a run of the disc's frames (0 its first .. 1 its last): the two about it lerped, the
// rotation squared up again (frames 1/30 s apart turn the cover at most 12 degrees)
Aff CurveAt(const RackGrip& g, float u) {
    if (g.n < 2) return g.rel[0];
    const float x = std::clamp(u, 0.0f, 1.0f) * float(g.n - 1);
    const int i = std::min(int(x), g.n - 2);
    const float f = x - float(i);
    Aff o;
    for (int k = 0; k < 12; k++) o.m[k] = g.rel[i].m[k] + (g.rel[i + 1].m[k] - g.rel[i].m[k]) * f;
    float c0[3] = {o.m[0], o.m[4], o.m[8]}, c1[3] = {o.m[1], o.m[5], o.m[9]}, c2[3];
    Normalize(c0);
    const float d = c0[0] * c1[0] + c0[1] * c1[1] + c0[2] * c1[2];
    for (int k = 0; k < 3; k++) c1[k] -= d * c0[k];
    Normalize(c1);
    Cross(c0, c1, c2);
    if (c2[0] * o.m[2] + c2[1] * o.m[6] + c2[2] * o.m[10] < 0)
        for (float& v : c2) v = -v;
    for (int k = 0; k < 3; k++) o.m[k * 4] = c0[k], o.m[k * 4 + 1] = c1[k], o.m[k * 4 + 2] = c2[k];
    return o;
}
// the arms' draw: the off hand on the cover or the belt it holds, the game's grip there (its lifting grip, or its
// shutting one, on the cover's poses)
bool M249Grip(float (*c)[4], const Aff& Dinv, const std::string& code) {
    const int held = VrM249Held();
    if (GripCode(code) != "HVY" || !held) return false;
    bool down;
    VrM249Cover(down);
    // (not the belt's: the hand pulled onto its rounds at the box dragged it under the gun, user 2026-12-10; the
    // rounds stay put and lie on the tray once it moves)
    return held == 1 && LayGrip(c, Dinv, code, down ? "coverdn" : "cover", g_drawn_cover);
}

// a shell pinched (user 2026-12-04, the game's loading picture: the thumb's pad pressed on the shell, against the
// index finger's tip): after the curl the thumb, whole, turned about its root till its tip points at the index
// finger's tip, short of it by the shell's width. Aimed, not bent by an axis: the thumb's flex axis is the knuckle
// line's, which doesn't carry it across the palm (its curl left it standing up, the run's screenshot)
constexpr float kPinchGap = 0.019f;    // the shell's width between the tips
constexpr float kFingerTip = 0.022f;   // a last joint to its tip, along the bone
void PinchThumb(float (*c)[4], const HandFingers& hf) {
    const Finger &th = hf.f[0], &ix = hf.f[1];
    if (th.n < 1 || ix.n < 1) return;
    auto tip = [&](const Finger& f, float* o) {
        float m[3];
        for (int j = 0; j < 3; j++) m[j] = f.pivot[f.n - 1][j] + f.dir[f.n - 1][j] * kFingerTip;
        Apply(Bone(c, f.bone[f.n - 1]), m, o);
    };
    float root[3], t[3], i[3];
    Apply(Bone(c, th.bone[0]), th.pivot[0], root);
    tip(th, t);
    tip(ix, i);
    float a[3] = {t[0] - root[0], t[1] - root[1], t[2] - root[2]}, b[3] = {i[0] - root[0], i[1] - root[1], i[2] - root[2]};
    float lb = std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
    Normalize(a);
    Normalize(b);
    float axis[3];
    Cross(a, b, axis);
    float sn = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    if (sn < 1e-4f || lb < 1e-3f) return;
    for (float& v : axis) v /= sn;
    float angle = std::atan2(sn, a[0] * b[0] + a[1] * b[1] + a[2] * b[2]) - std::atan2(kPinchGap, lb);
    if (angle <= 0) return;
    float R[9];
    AxisAngle(axis, angle, R);
    Aff turn = Pivot(R, root, root);
    for (int k = 0; k < th.n; k++) SetBone(c, th.bone[k], Compose(turn, Bone(c, th.bone[k])));
}

void QuatOf(const Aff& a, float* q) {  // x y z w
    const float* m = a.m;
    const float t = m[0] + m[5] + m[10];
    if (t > 0) {
        const float s = std::sqrt(t + 1) * 2;
        q[3] = s / 4, q[0] = (m[9] - m[6]) / s, q[1] = (m[2] - m[8]) / s, q[2] = (m[4] - m[1]) / s;
    } else {
        const int i = m[0] > m[5] && m[0] > m[10] ? 0 : m[5] > m[10] ? 1 : 2, j = (i + 1) % 3, k = (i + 2) % 3;
        const float s = std::sqrt(std::max(1 + m[i * 5] - m[j * 5] - m[k * 5], 1e-9f)) * 2;
        q[i] = s / 4, q[3] = (m[k * 4 + j] - m[j * 4 + k]) / s;
        q[j] = (m[j * 4 + i] + m[i * 4 + j]) / s, q[k] = (m[k * 4 + i] + m[i * 4 + k]) / s;
    }
}
Aff FromQuat(const float* q) {
    Aff o{};
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float R[9] = {1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y), 2 * (x * y + w * z), 1 - 2 * (x * x + z * z),
                        2 * (y * z - w * x), 2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)};
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) o.m[i * 4 + j] = R[i * 3 + j];
    return o;
}
// w of a move (1 all of it, 0 none): its turn the short way round about a point p, p itself on the straight line
Aff PartOf(const Aff& a, const float* p, float w) {
    float q[4], to[3];
    QuatOf(a, q);
    if (q[3] < 0)
        for (float& v : q) v = -v;
    const float half = std::acos(std::clamp(q[3], -1.0f, 1.0f)), sn = std::sin(half);
    const float k = sn > 1e-4f ? std::sin(half * w) / sn : w;
    for (int i = 0; i < 3; i++) q[i] *= k;
    q[3] = std::cos(half * w);
    Apply(a, p, to);
    Aff o = FromQuat(q);
    for (int i = 0; i < 3; i++)
        o.m[i * 4 + 3] = p[i] + (to[i] - p[i]) * w - (o.m[i * 4] * p[0] + o.m[i * 4 + 1] * p[1] + o.m[i * 4 + 2] * p[2]);
    return o;
}

// where the game's own off hand holds each gun once it's out and still: its palm on the gun's root and its turn (x y z w),
// read with dev_handlog, 2026-12-23. The gripping hand is laid there, not where the game's hand is that moment (its draw,
// loading and fire poses) nor from a snapshot (the shotguns': it could be our free hand's, palm down). The guns not here
// have a hold of ours (uzi, glock, magnum, walther, grenade launcher)
struct HoldAt {
    const char* code;
    float palm[3], q[4];
};
constexpr HoldAt kHolds[] = {
    {"SHG", {0.0024f, -0.0249f, 0.2245f}, {0.3079f, -0.3546f, -0.5044f, 0.7246f}},
    {"RM1", {0.0151f, -0.0181f, 0.2982f}, {0.3106f, -0.6029f, -0.5172f, 0.5221f}},
    {"AK1", {-0.0054f, 0.0088f, 0.1800f}, {0.3242f, -0.4429f, -0.5350f, 0.6422f}},
    {"M16", {0.0035f, 0.0345f, 0.1667f}, {0.2754f, -0.4017f, -0.5666f, 0.6646f}},
    {"BNS", {0.0026f, -0.0409f, 0.2243f}, {0.2756f, -0.4016f, -0.5667f, 0.6645f}},
    {"ASR", {-0.0039f, 0.0039f, 0.1661f}, {0.2754f, -0.4017f, -0.5666f, 0.6646f}},
    {"SM3", {0.0019f, -0.0251f, 0.0522f}, {0.2417f, -0.4925f, -0.4593f, 0.6986f}},
    {"MP1", {0.0043f, 0.0160f, 0.1344f}, {0.2692f, -0.3430f, -0.6198f, 0.6525f}},
    {"P90", {0.0187f, -0.0475f, 0.0536f}, {0.0490f, -0.0979f, 0.0092f, 0.9939f}},
    {"HVY", {0.0130f, 0.0104f, 0.2147f}, {-0.3350f, 0.5194f, 0.6167f, -0.4875f}},
    {"RPG", {0.0266f, -0.0226f, 0.0782f}, {-0.3161f, -0.1233f, 0.0409f, 0.9398f}},
    {"SNR", {0.0137f, -0.0212f, 0.1913f}, {0.3151f, -0.4640f, -0.4681f, 0.6828f}},
    {"PST", {0.0081f, -0.0843f, -0.0823f}, {0.3152f, -0.2938f, -0.5643f, 0.7042f}},
};
const HoldAt* HoldOf(const std::string& code) {
    const std::string g = GripCode(code);
    for (const HoldAt& h : kHolds)
        if (g == h.code) return &h;
    return nullptr;
}
// the shotguns' pumps run on ahead of that palm (it's at their back end: the SPAS's 0.212 to 0.454 on the root, the
// remington's 0.229 to 0.434): the hand is drawn where it took hold, up to a palm's half width from the front
float PumpAhead(const std::string& code) {
    const std::string g = GripCode(code);
    return g == "SHG" ? 0.18f : g == "RM1" ? 0.16f : 0.0f;
}

// ---- a hand's changes of hold, eased (user 2026-12-23): what it's on (free, the gun, a handle, a magazine, another
// gun) changes in one frame; from the last hand drawn to the new place in kEaseMin..kEaseMax s. Only the difference
// between the two is eased, in the hand's own space: the controller's motion shows at once all the while
constexpr float kEaseMin = 0.09f, kEaseMax = 0.15f, kEasePerMetre = 0.4f, kEaseFar = 0.6f;
double SecondsNow() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
float EaseLeft(double start, float time, double now) {  // 1 at the start .. 0 done
    const float u = time > 0 ? std::clamp(float((now - start) / time), 0.0f, 1.0f) : 1.0f;
    return 1 - u * u * (3 - 2 * u);
}
struct FingerEase {
    int mode = -1;
    double start = 0, last = 0;
    bool have = false, easing = false, froze = false;
    Aff drawn[5][3], from[5][3];  // each finger bone on the one before it (the first on the hand)
};
FingerEase g_finger_ease[2];
// the fingers just posed (c): eased from the last drawn when mode changed. frozen: kept as they were
void EaseFingers(float (*c)[4], const ArmRig& a, const HandFingers& hf, int hand, int mode, bool frozen) {
    FingerEase& s = g_finger_ease[hand];
    const double now = SecondsNow();
    if (!s.have || now - s.last > 0.1) s.easing = false, s.mode = mode;
    if (mode != s.mode) {
        s.mode = mode, s.start = s.last, s.easing = true;
        std::memcpy(s.from, s.drawn, sizeof(s.from));
    }
    if (frozen && s.have) {
        if (!s.froze) std::memcpy(s.from, s.drawn, sizeof(s.from));
        s.start = now, s.easing = true;
    }
    s.froze = frozen;
    const float w = s.easing ? EaseLeft(s.start, 0.12f, now) : 0.0f;
    if (w <= 0) s.easing = false;
    for (int i = 0; i < 5; i++) {
        Aff was = Bone(c, a.hand), is = was;  // the bone before: as posed, as drawn
        for (int k = 0; k < hf.f[i].n; k++) {
            const Aff b = Bone(c, hf.f[i].bone[k]);
            Aff on = Compose(Inverse(was), b);
            if (w > 0) {
                on = Compose(on, PartOf(Compose(Inverse(on), s.from[i][k]), hf.f[i].pivot[k], w));
                was = b, is = Compose(is, on);
                SetBone(c, hf.f[i].bone[k], is);
            } else {
                was = b;
            }
            s.drawn[i][k] = on;
        }
    }
    s.have = true, s.last = now;
}
struct HandEase {
    int mode = -1;
    double start = 0, last = 0;
    float time = 0;
    bool have = false, easing = false, pinned = false;
    Aff drawn{}, from{}, on{}, pin{};  // drawn: local space; from: the last drawn in the new one's space; on: on its anchor
    float fore[3] = {}, up[3] = {};    // the forearm's and upper arm's ways as drawn (local)
    float fore0[3] = {}, up0[3] = {};
};
HandEase g_hand_ease;
// the off hand's place (local space) eased. anchor: what it's on (the gun, or its controller; local): a jump on that with
// no change of hold is eased too
Aff EaseHand(const Aff& want, const Aff& anchor, const float* palm, int mode) {
    HandEase& s = g_hand_ease;
    const double now = SecondsNow();
    const Aff on = Compose(Inverse(anchor), want);
    if (!s.have || now - s.last > 0.1) s.easing = false, s.mode = mode, s.on = on;
    bool jump = mode != s.mode;
    if (!jump) {
        float p0[3], p1[3];
        Apply(s.on, palm, p0), Apply(on, palm, p1);
        jump = Dist(p0, p1) > 0.04f || TurnOf(Compose(Inverse(s.on), on)) > 20 * kDeg;
    }
    s.mode = mode, s.on = on;
    if (jump) {
        float p0[3], p1[3];
        Apply(s.drawn, palm, p0), Apply(want, palm, p1);
        const float far = Dist(p0, p1);
        s.easing = far < kEaseFar;  // (farther: a hand lost and found, not a grip)
        s.start = s.last, s.time = std::clamp(kEaseMin + far * kEasePerMetre, kEaseMin, kEaseMax);
        s.from = Compose(Inverse(want), s.drawn);
        std::memcpy(s.fore0, s.fore, 12), std::memcpy(s.up0, s.up, 12);
    }
    const float w = s.easing ? EaseLeft(s.start, s.time, now) : 0.0f;
    if (w <= 0) s.easing = false;
    s.drawn = w > 0 ? Compose(want, PartOf(s.from, palm, w)) : want;
    s.have = true, s.last = now;
    return s.drawn;
}

// dev_handlog in the app folder: every arms draw a line in handlog.csv beside it: the game's raw off hand on the gun's
// root, both hands as drawn and the left controller (C), the fingertips in the hand: a pop shows as a number
bool HandLogOn() {
    static const bool on = std::filesystem::exists(app::ExeDir() / "dev_handlog");
    return on;
}
struct HandLog {
    Aff raw{}, left{}, right{}, ctrl{};  // hand bones: raw on the root, the others in C
    float raw_palm[3] = {}, palm[3] = {}, rpalm[3] = {}, tips[5][3] = {}, elbow[3] = {};
    int free = 0, mag = 0, rack = 0;
    float slide = 0, off = 0;  // off: a worked gun's root from its rest
    Aff right_raw{};           // the game's gun hand on the root
    int snap = 0;              // its arms: 0 the game's, 1 a shell's settling, 2 the snapshot
};
Aff g_log_root{};  // the gun's root as its own draw has it (C)
void HandLogWrite(const HandLog& l, const std::string& code) {
    static FILE* f = std::fopen((app::ExeDir() / "handlog.csv").string().c_str(), "w");
    if (!f) return;
    float q[4][4];
    QuatOf(l.raw, q[0]), QuatOf(l.left, q[1]), QuatOf(l.right, q[2]), QuatOf(l.ctrl, q[3]);
    std::fprintf(f, "%lld %s %s %d %d %d %.3f", (long long)SteadyMs(), code.c_str(), g_player_clip[0] ? g_player_clip : "-", l.free, l.mag, l.rack, l.slide);
    const float ctrl[3] = {l.ctrl.m[3], l.ctrl.m[7], l.ctrl.m[11]};
    const float* p[4] = {l.raw_palm, l.palm, l.rpalm, ctrl};
    for (int i = 0; i < 4; i++)
        std::fprintf(f, " %.4f %.4f %.4f %.4f %.4f %.4f %.4f", p[i][0], p[i][1], p[i][2], q[i][0], q[i][1], q[i][2], q[i][3]);
    for (const auto& t : l.tips) std::fprintf(f, " %.4f %.4f %.4f", t[0], t[1], t[2]);
    std::fprintf(f, " %.4f %.4f %.4f %d %.5f", l.elbow[0], l.elbow[1], l.elbow[2], l.snap, l.off);
    for (const Aff* a : {const_cast<const Aff*>(&g_log_root), &l.right_raw}) {
        QuatOf(*a, q[0]);
        std::fprintf(f, " %.4f %.4f %.4f %.4f %.4f %.4f %.4f", a->m[3], a->m[7], a->m[11], q[0][0], q[0][1], q[0][2], q[0][3]);
    }
    std::fputc('\n', f);
    static int n = 0;
    if (++n % 64 == 0) std::fflush(f);
}

}  // namespace
Aff Frame3(const float* x, const float* up, const float* front, const float* t);  // (below: the pistol grasp)

// K in C for the head angles the camera was built from, for a hand (1 right: the gun, 0 left: the left arm):
// v → rot·v + pos (row-major rot). frame: transform slot 4 [5..15]. render or game thread
bool VrGunPose(float yaw, float pitch, const float* frame, int hand, float* rot, float* pos) {
    Frame f;
    std::memcpy(&f, frame, sizeof(f));
    if (!(int(f.flags) & 1)) return false;
    // the left hand on the gun goes with the gun hand, as the game holds it (not on a physical gunstock: the hand
    // stays on its controller, which is on the stock, rather than snapping onto the gun, user 2026-12-04)
    bool on = hand == 0 && g_left_on.load(std::memory_order_relaxed) && !Opt().vr_gunstock;
    float AC[9], hc[3];
    if (!HandInCamera(yaw, pitch, on ? 1 : hand, AC, hc)) return false;
    if (hand == 0 && !on) {
        // the free off hand rolled about the controller's pointing axis: AC · Rz
        float c = std::cos(kFreeHandRoll), s = std::sin(kFreeHandRoll);
        for (int i = 0; i < 3; i++) {
            float x = AC[i * 3], y = AC[i * 3 + 1];
            AC[i * 3] = x * c + y * s;
            AC[i * 3 + 1] = -x * s + y * c;
        }
    }
    float G[9];
    GunAxes(f, G);
    // rot = AC · Gᵀ, the hand's rest on the gun put on its controller
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 3; k++) rot[i * 3 + k] = AC[i * 3 + 0] * G[k * 3 + 0] + AC[i * 3 + 1] * G[k * 3 + 1] + AC[i * 3 + 2] * G[k * 3 + 2];
    float rest[3];
    Rest(f, on ? 1 : hand, rest);
    for (int i = 0; i < 3; i++) pos[i] = hc[i] - (rot[i * 3] * rest[0] + rot[i * 3 + 1] * rest[1] + rot[i * 3 + 2] * rest[2]);
    if (hand == 0 && !on) {
        // a magazine seated by hand: the hand stays on it, held to the gun where it was as it went in (user
        // 2026-11-27), till the grip lets go or the controller goes 12 cm from there
        static std::mutex pin_lock;
        static bool pinned = false;
        static float rel_r[9], rel_p[3];
        float gr[9], gp[3];
        xr::Hand l, rh;
        float head[3];
        if (VrGunPose(yaw, pitch, frame, 1, gr, gp) && xr::Hands(l, rh, head)) {
            std::lock_guard lock(pin_lock);
            if (VrTakeSeatPin()) {
                pinned = true;
                for (int i = 0; i < 3; i++) {
                    rel_p[i] = 0;
                    for (int k = 0; k < 3; k++) {
                        rel_p[i] += gr[k * 3 + i] * (pos[k] - gp[k]);
                        rel_r[i * 3 + k] = gr[i] * rot[k] + gr[3 + i] * rot[3 + k] + gr[6 + i] * rot[6 + k];
                    }
                }
            }
            if (pinned) {
                float pr[9], pp[3], d2 = 0;
                for (int i = 0; i < 3; i++) {
                    pp[i] = gp[i];
                    for (int k = 0; k < 3; k++) {
                        pp[i] += gr[i * 3 + k] * rel_p[k];
                        pr[i * 3 + k] = gr[i * 3] * rel_r[k] + gr[i * 3 + 1] * rel_r[3 + k] + gr[i * 3 + 2] * rel_r[6 + k];
                    }
                    d2 += (pp[i] - pos[i]) * (pp[i] - pos[i]);
                }
                if (l.grip < 0.4f || d2 > 0.12f * 0.12f) pinned = false;
                else std::memcpy(rot, pr, sizeof pr), std::memcpy(pos, pp, sizeof pp);
            }
            g_seat_pinned.store(pinned, std::memory_order_relaxed);
        }
    }
    return true;
}

// ---- onslaught's DUAL WIELD (vr_dual.h): the same gun in the left hand
namespace {
// the left controller as the gun has it, local space: the gun's angle on it, its own kick
bool DualHand(float* A, float* hp, bool kick) {
    if (!HandPose(0, A, hp)) return false;
    auto tip = [&](float t) {  // the barrel up, about the grip
        const float c = std::cos(t), sn = std::sin(t);
        for (int i = 0; i < 3; i++) {
            const float y = A[i * 3 + 1], z = A[i * 3 + 2];
            A[i * 3 + 1] = y * c + z * sn, A[i * 3 + 2] = -y * sn + z * c;
        }
    };
    if (Opt().vr_gun_angle != 45) tip((float(Opt().vr_gun_angle) - 45) * kDeg);
    if (const float deg = kick && !Opt().no_recoil && !onslaught::Fx(onslaught::cStraight) ? VrDualKick() : 0; deg > 0.01f) {
        tip(deg * kKickTurn * kDeg);
        for (int i = 0; i < 3; i++) hp[i] += A[i * 3 + 2] * deg * kKickBack;
    }
    return true;
}
bool DualInCamera(float yaw, float pitch, float* AC, float* hc, bool kick = true) {
    float A[9], hp[3];
    if (!DualHand(A, hp, kick)) return false;
    const float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    const float U[9] = {cy, sy * sp, sy * cp, 0, cp, -sp, -sy, cy * sp, cy * cp};
    hp[1] += xr::kEyeRaise + VrViewLift();
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < 3; k++) AC[i * 3 + k] = U[i] * A[k] + U[3 + i] * A[3 + k] + U[6 + i] * A[6 + k];
        hc[i] = U[i] * hp[0] + U[3 + i] * hp[1] + U[6 + i] * hp[2];
    }
    return true;
}
}  // namespace
// its K (as VrGunPose's): the left palm where the right one is on the gun, on the grip's other side
bool VrDualPose(float yaw, float pitch, const float* frame, float* rot, float* pos) {
    Frame f;
    std::memcpy(&f, frame, sizeof(f));
    float AC[9], hc[3], G[9], rest[3], l[3];
    if (!(int(f.flags) & 1) || !DualInCamera(yaw, pitch, AC, hc)) return false;
    GunAxes(f, G);
    Rest(f, 1, rest);
    for (int k = 0; k < 3; k++) l[k] = G[k] * (rest[0] - f.grip[0]) + G[3 + k] * (rest[1] - f.grip[1]) + G[6 + k] * (rest[2] - f.grip[2]);
    l[0] = -l[0];
    for (int i = 0; i < 3; i++) rest[i] = f.grip[i] + G[i * 3] * l[0] + G[i * 3 + 1] * l[1] + G[i * 3 + 2] * l[2];
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 3; k++) rot[i * 3 + k] = AC[i * 3] * G[k * 3] + AC[i * 3 + 1] * G[k * 3 + 1] + AC[i * 3 + 2] * G[k * 3 + 2];
    for (int i = 0; i < 3; i++) pos[i] = hc[i] - (rot[i * 3] * rest[0] + rot[i * 3 + 1] * rest[1] + rot[i * 3 + 2] * rest[2]);
    return true;
}
namespace {
// the left hand on the gun as the right one is, mirrored in the gun's middle plane (and the mesh's own: its arms are each
// other's mirror, x for -x), the palm and each joint kept whole
void MirrorHand(float (*c)[4], const ArmRig* rig, const std::array<HandFingers, 2>& hf, const Frame& f) {
    float R[9];
    GunAxes(f, R);
    const float n[3] = {-R[0], R[3], -R[6]}, g[3] = {-f.grip[0], f.grip[1], -f.grip[2]};  // (C into the game's: x and z flipped)
    auto point = [&](float* p) {
        const float d = 2 * ((p[0] - g[0]) * n[0] + (p[1] - g[1]) * n[1] + (p[2] - g[2]) * n[2]);
        for (int i = 0; i < 3; i++) p[i] -= d * n[i];
    };
    auto mirrored = [&](const Aff& b) {
        Aff o;
        for (int j = 0; j < 3; j++) {
            const float d = 2 * (b.m[j] * n[0] + b.m[4 + j] * n[1] + b.m[8 + j] * n[2]);
            for (int i = 0; i < 3; i++) o.m[i * 4 + j] = (b.m[i * 4 + j] - d * n[i]) * (j == 0 ? -1.0f : 1.0f);
        }
        float t[3] = {b.m[3], b.m[7], b.m[11]};
        point(t);
        for (int i = 0; i < 3; i++) o.m[i * 4 + 3] = t[i];
        return o;
    };
    auto pin = [](Aff& b, const float* m, const float* at) {
        float p[3];
        Apply(b, m, p);
        for (int i = 0; i < 3; i++) b.m[i * 4 + 3] += at[i] - p[i];
    };
    auto chained = [&](int h, int bone) {
        for (const Finger& f : hf[h].f)
            for (int k = 0; k < f.n; k++) if (f.bone[k] == bone) return true;
        return false;
    };
    float palm[3];
    Apply(Bone(c, rig[1].hand), rig[1].palm, palm);
    point(palm);
    Aff hand = mirrored(Bone(c, rig[1].hand));
    pin(hand, rig[0].palm, palm);
    SetBone(c, rig[0].hand, hand);
    for (int i = 0; i < 5; i++) {
        const Finger &l = hf[0].f[i], &r = hf[1].f[i];
        Aff last = hand;
        for (int k = 0; k < l.n; k++) {
            Aff b = k < r.n ? mirrored(Bone(c, r.bone[k])) : last;
            float at[3];
            Apply(last, l.pivot[k], at);
            pin(b, l.pivot[k], at);
            SetBone(c, l.bone[k], b);
            last = b;
        }
        // a finger's bone that shares no skin with the one before it isn't in its chain (FindFingers: the uzi's left little
        // finger, 51 after 48): left where the game had it, it drew the finger out to a spike (user 2027-01-01: "the pinky
        // was messed up"). The right one's mirrored too, moved on as far as the bone before it was
        if (!l.n || !r.n) continue;
        const int prev = l.n - 1;
        const Aff was = prev < r.n ? mirrored(Bone(c, r.bone[prev])) : last;
        for (int k = l.n; k < 3; k++) {
            const int lb = l.bone[prev] + 3 * (k - prev), rb = k < r.n ? r.bone[k] : r.bone[r.n - 1] + 3 * (k - r.n + 1);
            if (lb > rig[0].finger_hi || rb > rig[1].finger_hi || chained(0, lb) || (k >= r.n && chained(1, rb))) break;
            Aff b = mirrored(Bone(c, rb));
            for (int j = 0; j < 3; j++) b.m[j * 4 + 3] += last.m[j * 4 + 3] - was.m[j * 4 + 3];
            SetBone(c, lb, b);
        }
    }
}
}  // namespace

// render thread, the arms' draw: their bones (the 192 vertex constants, hardware order) rewritten so each hand is on
// its controller (the gun hand on the gun's grip; the off hand on the gun where the game holds it, or on its own
// controller), the shoulders by the head, the elbows bent between (two bones, elbows down and out). The draw keeps
// the gun's K, so a bone B becomes D⁻¹ Δ D B, D the gun's drawing (G → C: x and z flipped, then K), Δ the change in C
// mesh: the arms' vertices and indices as drawn, to find the fingers from (once per mesh)
// the walther's off hand cradling the fore-end (user 2026-12-01), its turn in the gun's axes (GunAxes: x right, y
// up, z back) from the hand's mesh: the palm's side is the side of the knuckles' and wrist's plane the thumb's root is
// on (as CurlFingers' geo), the thumb's side the line from the little finger's knuckle to the index's. The bone takes
// B = F R Q F, so a mesh vector n lands in the gun's axes as Q F n: Q = D Mᵀ, M the mesh's (palm, thumb side, their
// cross) put through F, D the wanted (up, forward, their cross). Palm up, thumb side forward, the fingers then across
// to the right, curling up round its right side
bool WaltherCradle(const ArmRig& a, const HandFingers& hf, float* Q) {
    float lat[3], mid[3] = {}, v[3], pn[3], th[3];
    for (int j = 0; j < 3; j++) lat[j] = hf.f[1].pivot[0][j] - hf.f[4].pivot[0][j];
    for (int i = 1; i < 5; i++)
        for (int j = 0; j < 3; j++) mid[j] += hf.f[i].pivot[0][j] * 0.25f;
    for (int j = 0; j < 3; j++) v[j] = mid[j] - a.wrist[j], th[j] = hf.f[0].pivot[0][j] - mid[j];
    // the palm's side by a left hand's make: palm = fingers × thumb side (palm down, fingers forward, thumb right).
    // (The photo's turn gave the palm's up -0.09 on the user's run: it can't tell; the thumb's root, logged, disagreed
    // with it. The AK's own left hand, read so, cradles its handguard palm up, fingers right, as a real one does)
    Cross(v, lat, pn);
    const bool thumb_side = pn[0] * th[0] + pn[1] * th[1] + pn[2] * th[2] >= 0;
    // checked against the AK's own left hand on its handguard (kAkInGun, measured: the game draws it palm up there):
    // the palm through F, put through it, must come out with y > 0, else the coordinates are mirrored to the make
    // above and the palm's the other side
    const float ak[9] = {0.0351f, -0.4000f, -0.9158f, 0.9743f, 0.2173f, -0.0576f, 0.2220f, -0.8903f, 0.3974f};
    const float ak_up = ak[3] * -pn[0] + ak[4] * pn[1] + ak[5] * -pn[2];
    if (ak_up < 0)
        for (float& x : pn) x = -x;
    // through F (x and z flipped), then an orthonormal (palm, thumb side, palm × thumb side)
    float m0[3] = {-pn[0], pn[1], -pn[2]}, m1[3] = {-lat[0], lat[1], -lat[2]}, m2[3];
    float n0 = std::sqrt(m0[0] * m0[0] + m0[1] * m0[1] + m0[2] * m0[2]);
    if (n0 < 1e-6f) return false;
    for (float& x : m0) x /= n0;
    float d = m1[0] * m0[0] + m1[1] * m0[1] + m1[2] * m0[2];
    for (int j = 0; j < 3; j++) m1[j] -= m0[j] * d;
    float n1 = std::sqrt(m1[0] * m1[0] + m1[1] * m1[1] + m1[2] * m1[2]);
    if (n1 < 1e-6f) return false;
    for (float& x : m1) x /= n1;
    Cross(m0, m1, m2);
    // wanted: the palm (as the make reads it) DOWN (0 -1 0), thumb side forward (0 0 -1), their cross (1 0 0). Drawn
    // with it up (logged so: "walther off hand drawn", palm 0 1 0) the hand showed its back to the wood, knuckles up,
    // in the user's runs and a side-on test shot: the mesh's coordinates are mirrored to a real left hand's make, so
    // the numbers' "down" is the real palm up. Half a turn about the barrel from that
    const float D[3][3] = {{0, -1, 0}, {0, 0, -1}, {1, 0, 0}};  // columns: D[k] is column k
    const float* M[3] = {m0, m1, m2};
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) Q[i * 3 + j] = D[0][i] * M[0][j] + D[1][i] * M[1][j] + D[2][i] * M[2][j];
    static bool told = false;
    if (!told) {
        told = true;
        float up = 0;
        for (int j = 0; j < 3; j++) up += Q[3 + j] * m0[j];  // the palm's y in the gun's axes: 1 when up
        // (the photo's turn gives the palm's up -m0.y: near -1 is a clear read; near 0 the photo can't tell)
        LOGR("vr arms: walther cradle check: the make's palm on the AK %s (%.2f); the photo's turn gives the palm's up "
             "%.2f; the thumb's root %s", ak_up < 0 ? "down: flipped" : "up", ak_up, -m0[1],
             thumb_side == (ak_up >= 0) ? "agrees" : "disagrees");
        LOGR("vr arms: walther cradle: palm %.2f %.2f %.2f, thumb side %.2f %.2f %.2f (mesh, through F); the palm's up "
             "in the gun %.2f; Q %.3f %.3f %.3f | %.3f %.3f %.3f | %.3f %.3f %.3f", m0[0], m0[1], m0[2], m1[0], m1[1],
             m1[2], up, Q[0], Q[1], Q[2], Q[3], Q[4], Q[5], Q[6], Q[7], Q[8]);
    }
    return true;
}

// tests (coop_control.cpp gunstate): the gun and its hand as last drawn, in the gun controller's axes (x right, y up, z
// back; no kick on them): the gun's root's turn and place, the hand bone's turn and its palm, the kick's angle (render thread)
std::mutex g_dev_drawn_lock;
float g_dev_gun[12], g_dev_hand[12], g_dev_palm[3];
void NoteDrawnFor(float yaw, float pitch, const Aff& a, float* out, const float* at = nullptr, float* at_out = nullptr) {
    float AC[9], hc[3];
    if (!HandInCamera(yaw, pitch, 1, AC, hc, false)) return;
    const Aff o = Compose(Inverse(FromRotPos(AC, hc)), a);
    std::lock_guard lock(g_dev_drawn_lock);
    std::memcpy(out, o.m, sizeof(o.m));
    if (at) Apply(o, at, at_out);
}

// a gun just drawn: its first frame still has the bones of the one before it, its own shape stretched over them, 18 cm
// off (4 of 4 draws of the M16, 4 cm the SMG's; the headset, 2026-12-31): its own pose from the last time it was out,
// that frame. By mesh (the arms, the gun's pieces). One second old at least when it's kept: not one on its way down
void FirstPose(const std::string& code, uint32_t mesh, float (*c)[4]) {
    struct Kept { float next[132][4], good[132][4]; int64_t at = 0; bool has_next = false, has = false; };
    static std::map<std::pair<std::string, uint32_t>, Kept> kept;
    static std::string last;
    static int64_t since = 0;
    static const bool off = DevFile("dev_no_firstpose");
    const int64_t now = SteadyMs();
    if (code != last) last = code, since = now;
    if (off || code.empty() || code == "?") return;
    if (now - since < 9) {  // (the one frame, both its draws)
        const auto k = kept.find({code, mesh});
        if (k == kept.end() || !k->second.has) return;
        std::memcpy(c[kBone0], k->second.good, sizeof(k->second.good));
        static int told = 0;
        if (told++ < 12) LOGR("vr gun: %s drawn in its own pose for its first frame (%u)", code.c_str(), mesh);
        return;
    }
    if (now - since < 1000 || VrMeleeHidden() || (kept.size() > 96 && !kept.count({code, mesh}))) return;
    Kept& k = kept[{code, mesh}];
    if (now - k.at < 1000) return;
    // (what was kept a second ago is good now that the gun's still out)
    if (k.has_next && now - k.at < 1500) std::memcpy(k.good, k.next, sizeof(k.good)), k.has = true;
    std::memcpy(k.next, c[kBone0], sizeof(k.next)), k.has_next = true, k.at = now;
}
bool VrPoseArms(float yaw, float pitch, const float* frame, float (*c)[4], const uint8_t* vb, uint32_t stride,
                const void* indices, bool index16, uint32_t index_count, int32_t base_vertex) {
    float kr[9], kp[3];
    DrawsGun(frame);
    const std::string code = HeldGunCode();
    FirstPose(code, index_count, c);
    const ArmRig rig[2] = {RigOf(code, 0), RigOf(code, 1)};
    {
        // a gun out for the first time: its gun hand's palm from this draw, before the gun's placed by it (kGrips' guess
        // stood in for one draw, up to 30 cm off)
        std::lock_guard lock(g_lock);
        if ((!g_rest_ok || g_rest_code != code) && !g_rest_known.count(code)) {
            Frame f;
            std::memcpy(&f, frame, sizeof(f));
            float R[9], p[3];
            GunAxes(f, R);
            Apply(Bone(c, rig[1].hand), rig[1].palm, p);
            p[0] = -p[0], p[2] = -p[2];
            auto& k = g_rest_known[code];
            for (int i = 0; i < 3; i++) k[i] = R[i] * (p[0] - f.grip[0]) + R[3 + i] * (p[1] - f.grip[1]) + R[6 + i] * (p[2] - f.grip[2]);
        }
    }
    if (!VrGunPose(yaw, pitch, frame, 1, kr, kp)) return false;
    {
        // a melee (user 2026-12-04: none of the game's swing to be seen, the off hand letting go in it): the game's
        // arms as they were the frame before the swing, while it plays (the hit and its sound are still the game's)
        static float held[132][4];
        static bool have = false;
        static std::string held_code;
        if (held_code != code) have = false, held_code = code;
        if (VrMeleeHidden()) {
            if (have) std::memcpy(c[kBone0], held, sizeof(held));
        } else {
            std::memcpy(held, c[kBone0], sizeof(held));
            have = true;
        }
    }
    NoteArmsRaw(c, rig[0], code);  // (raw: the game's own pose, to learn its grips from)
    // the game's root and off hand as they came, before any of ours (kHolds, below)
    const Aff raw_root = Bone(c, GunRoot(code));
    Aff raw_hand[kGripBones];
    for (int b = rig[0].hand, i = 0; b <= rig[0].finger_hi && i < kGripBones; b += 3, i++) raw_hand[i] = Bone(c, b);
    HandLog hand_log;
    if (HandLogOn()) {
        hand_log.raw = Compose(Inverse(Bone(c, GunRoot(code))), Bone(c, rig[0].hand));
        Apply(hand_log.raw, rig[0].palm, hand_log.raw_palm);
        hand_log.right_raw = Compose(Inverse(Bone(c, GunRoot(code))), Bone(c, rig[1].hand));
    }
    // dev_lefthand: the game's left hand on each gun, relative to the gun's root (once a gun, 2 s after it's out)
    if (DevFile("dev_lefthand")) {
        static std::map<std::string, int64_t> first;
        static std::set<std::string> told;
        if (!first.count(code)) first[code] = SteadyMs();
        if (!told.count(code) && SteadyMs() - first[code] > 2000) {
            told.insert(code);
            Aff rel = Compose(Inverse(Bone(c, GunRoot(code))), Bone(c, rig[0].hand));
            float palm[3];
            Apply(rel, rig[0].palm, palm);
            LOGR("vr arms: %s left hand on root %d: %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f | %.4f %.4f %.4f %.4f; "
                 "palm %.3f %.3f %.3f", code.c_str(), GunRoot(code), rel.m[0], rel.m[1], rel.m[2], rel.m[3], rel.m[4],
                 rel.m[5], rel.m[6], rel.m[7], rel.m[8], rel.m[9], rel.m[10], rel.m[11], palm[0], palm[1], palm[2]);
            // and the left hand's turn in the gun's own axes (GunAxes, C: the bone's G with x and z flipped), which
            // the free off hand is posed against: Q = Rᵀ F B F
            Frame fr;
            std::memcpy(&fr, frame, sizeof(fr));
            float R[9], Q[9];
            GunAxes(fr, R);
            Aff h = Bone(c, rig[0].hand);
            const float F[3] = {-1, 1, -1};
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++) {
                    float v = 0;
                    for (int k = 0; k < 3; k++) v += R[k * 3 + i] * F[k] * h.m[k * 4 + j] * F[j];
                    Q[i * 3 + j] = v;
                }
            LOGR("vr arms: %s left hand in the gun's axes: %.4f %.4f %.4f | %.4f %.4f %.4f | %.4f %.4f %.4f", code.c_str(),
                 Q[0], Q[1], Q[2], Q[3], Q[4], Q[5], Q[6], Q[7], Q[8]);
        }
    }
    // the uzi's and walther's game left hand isn't on the gun (the uzi's hidden half a metre off, the walther's
    // turned at the stock's side: dev_lefthand, NOTES 2026-11-23), and the free off hand and the fore-grip take
    // theirs from it (user: turned, and neither could be held): the M16's left hand there instead, its angle to the
    // gun's root (measured, the AK's and SPAS's within a few degrees), its palm at the gun's fore-grip (kGrips)
    // every gun's free off hand (user 2026-11-26): the pistol's, level, thumb on top, at rest; the gun's own hold
    // only while the hand grips the gun
    // (on a physical gunstock the off hand is always drawn free, on its controller: VrGunPose)
    const bool free_left = !g_left_on.load(std::memory_order_relaxed) || Opt().vr_gunstock;
    // the glock's gripping off hand under its grip; the magnum's the same (user 2026-12-04: "the same as the other
    // pistol off hand", its game hand was wrong)
    const bool glock = code == "GK1" || code == "GK5" || code == "MGN" || code == "MG5";
    // (the walther gripped: the game's own left hand on it, user 2026-12-02 "why not use this gun's original grip";
    // ours, WaltherCradle, never looked right to the user. Free, it's the pistol's like every gun's)
    // (user 2026-12-02, after the game's own: "use the M16 off hand grip for the walther": the M16's left hand at its
    // angle to the gun's root, kM16Left, on the walther's root, the palm at its fore-grip)
    const bool walther_m16 = (code == "SNR" || code == "SN5") && !free_left;
    if (code == "GRL") {
        // the grenade launcher's grab point is where its gripping off hand is drawn (user 2026-12-04): on its tube, from
        // the game's palm (before the free hand replaces it) as grl_tube places it below, C before K
        const Aff gr = Bone(c, GunRoot(code));
        const float zf[3] = {0, 0, 1}, line_m[3] = {0, kGrlTubeY - kGrlUnderTube, 0};
        float gf[3], line[3], p[3], gp[3];
        RotOf(gr, zf, gf);
        Normalize(gf);
        Apply(gr, line_m, line);
        Apply(Bone(c, rig[0].hand), rig[0].palm, p);
        float along = 0;
        for (int i = 0; i < 3; i++) along += (p[i] - line[i]) * gf[i];
        const float ride = kGrlTubeTravel * DrawnSlide();  // (on the tube as it's open)
        for (int i = 0; i < 3; i++) gp[i] = line[i] + gf[i] * (along - kGrlTubeBack + ride);
        gp[0] = -gp[0], gp[2] = -gp[2];  // G into C before K
        std::lock_guard lock(g_lock);
        std::memcpy(g_grl_grab, gp, sizeof(gp));
        g_grl_grab_ms = SteadyMs();
    }
    // the grenade launcher gripped (user 2026-12-06: its hand took the front grip like a pistol's): along its tube, the
    // AK's fore-end hold (kAkInGun) on its tube (kGrlTubeBack, kGrlUnderTube)
    const bool grl_tube = code == "GRL" && !free_left;
    if (code == "SMG" || code == "SM5" || glock || free_left || walther_m16 || grl_tube) {
        static const float kM16Left[9] = {0.0351f, 0.5319f, -0.8461f, -0.9744f, 0.2062f, 0.0892f,
                                          0.2219f, 0.8213f, 0.5255f};
        // the uzi (one-handed, user 2026-11-25): its free off hand as the pistol's, the pistol's left hand in the gun's
        // own axes (dev_lefthand: PST, Q = Rᵀ F B F) put on the uzi's (the root's own turn differs gun to gun: the
        // M16's hand on the uzi's root came palm up toward the gun)
        static const float kPstInGun[9] = {-0.0365f, 0.9956f, -0.0641f, -0.9940f, -0.0423f, -0.0869f,
                                           -0.0878f, 0.0615f, 0.9937f};
        // the walther (user, 2026-11-25): on its fore-end the AK's left hand in the gun's axes (a rifle's fore-grip,
        // the game's own; the walther's is turned at the stock's side, the M16's borrowed cupped it from under), free
        // the pistol's, as the uzi's
        static const float kAkInGun[9] = {0.0351f, -0.4000f, -0.9158f, 0.9743f, 0.2173f, -0.0576f,
                                          0.2220f, -0.8903f, 0.3974f};
        const bool uzi = code == "SMG" || code == "SM5";
        // the walther's and the glock's gripping hand under the gun, palm up (user 2026-12-01): the AK's (its hand's
        // x, the palm's normal, 0.97 up the gun's y; the AK turned half round and the M16's both had it 0.97 down:
        // under the gun, palm down, as the user saw)
        // the walther's (user 2026-12-01, a photo of it in game): {-0.34 0 -0.94 | 0 -1 0 | -0.94 0 0.34} put the back
        // of the hand on the gun's underside, palm down, fingers forward; so the hand's -x is its fingers, +y its palm.
        // Turned half round the barrel: palm up under the fore-end, fingers forward
        // (user 2026-12-01 late: still wrong, a fist under the wood, fingers forward.) A left hand's thumb is +z (-x the
        // fingers, +y the palm; the photo's thumb was on the gun's right, its -x). The fore-end in the palm: palm up,
        // fingers across to the right (gun -x) 15° forward, wrapping up its right side, the thumb forward along its left
        static const float kWaInGun[9] = {0.966f, 0.0f, 0.259f, 0.0f, 1.0f, 0.0f, -0.259f, 0.0f, 0.966f};
        const bool walther = code == "SNR" || code == "SN5";
        const float* in_gun = uzi || free_left ? kPstInGun : walther ? kWaInGun : kAkInGun;
        // (user 2026-12-01, the fourth try: still palm down. The bone's axes can't be read off the game's poses; the
        // turn comes from the hand's mesh instead, WaltherCradle: its palm up, its thumb's side forward)

        const float* left = kM16Left;
        Frame fr;
        std::memcpy(&fr, frame, sizeof(fr));
        Aff root = Bone(c, GunRoot(code)), old_hand = Bone(c, rig[0].hand), hand = kIdentityAff;
        // the rotation: root's · the M16's
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) {
                float v = 0;
                for (int k = 0; k < 3; k++) v += root.m[i * 4 + k] * left[k * 3 + j];
                hand.m[i * 4 + j] = v;
            }
        if (walther_m16) {
            // turned back to the right about the gun's up (user 2026-12-06: "rotated a few degrees to the left"): its
            // fingers 24 deg toward the muzzle from straight across (the log) to 18. In the gun's axes (x right, y up,
            // z back) a turn about y; in G that's M = F R Rq Rᵀ F, before the hand's turn
            float R[9];
            GunAxes(fr, R);
            const float F[3] = {-1, 1, -1};
            const float cq = std::cos(kWaltherHandTurn), sq = std::sin(kWaltherHandTurn);
            const float Rq[9] = {cq, 0, sq, 0, 1, 0, -sq, 0, cq};
            float RRq[9], M[9], H[9];
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++) {
                    RRq[i * 3 + j] = 0;
                    for (int k = 0; k < 3; k++) RRq[i * 3 + j] += R[i * 3 + k] * Rq[k * 3 + j];
                }
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++) {
                    float v = 0;
                    for (int k = 0; k < 3; k++) v += RRq[i * 3 + k] * R[j * 3 + k];  // · Rᵀ
                    M[i * 3 + j] = F[i] * v * F[j];
                }
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++) {
                    H[i * 3 + j] = 0;
                    for (int k = 0; k < 3; k++) H[i * 3 + j] += M[i * 3 + k] * hand.m[k * 4 + j];
                }
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++) hand.m[i * 4 + j] = H[i * 3 + j];
        }
        if (!walther_m16) {
            // B = F R Q F (G: x and z flipped from C)
            float R[9];
            GunAxes(fr, R);
            const float F[3] = {-1, 1, -1};
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++) {
                    float v = 0;
                    for (int k = 0; k < 3; k++) v += R[i * 3 + k] * in_gun[k * 3 + j];
                    hand.m[i * 4 + j] = F[i] * v * F[j];
                }
        }
        // the palm at the fore-grip (C before K, x and z flipped into G)
        float want[3], at[3];
        // (the glock's under its grip, its magazine's base on the palm: 3.5 cm down from the handle; 6.5 left a gap,
        // user 2026-12-01)
        const float under = glock && !free_left ? 0.035f : 0.0f;
        // (and 4 cm back toward the player: user 2026-12-01 late, 1-2 inches; the frame's fore is ahead of the grip)
        const float back = glock && !free_left ? 0.04f : 0.0f;
        for (int i = 0; i < 3; i++) want[i] = fr.grip[i] + fr.fwd[i] * (fr.fore - back) - fr.up[i] * under;
        want[0] = -want[0], want[2] = -want[2];
        if (uzi) {
            // under its handguard, gripped or free: the grab point's where the hand will be (kUziFit)
            const float at_m[3] = {-kUziFit.palm[0], kUziFit.palm[1], -kUziFit.palm[2]};
            Apply(root, at_m, want);
        }
        if (grl_tube) {
            // (G already) along the barrel: the game's palm moved back kGrlTubeBack; across and up: under the tube's line
            const Aff gr = Bone(c, GunRoot(code));
            const float zf[3] = {0, 0, 1}, yu[3] = {0, 1, 0}, line_m[3] = {0, kGrlTubeY - kGrlUnderTube, 0};
            float gf[3], gu[3], line[3], p[3];
            RotOf(gr, zf, gf), RotOf(gr, yu, gu);
            Normalize(gf), Normalize(gu);
            Apply(gr, line_m, line);
            Apply(old_hand, rig[0].palm, p);
            float along = 0;
            for (int i = 0; i < 3; i++) along += (p[i] - line[i]) * gf[i];
            const float took = g_grl_take_fwd.load(std::memory_order_relaxed);  // where the real hand took it
            const float ride = kGrlTubeTravel * DrawnSlide();  // riding the tube as it opens and shuts
            for (int i = 0; i < 3; i++) want[i] = line[i] + gf[i] * (along - kGrlTubeBack + took + ride);
        }
        Apply(hand, rig[0].palm, at);
        for (int i = 0; i < 3; i++) hand.m[i * 4 + 3] = want[i] - at[i];
        Aff delta = Compose(hand, Inverse(old_hand));
        for (int k = rig[0].hand; k <= rig[0].finger_hi; k += 3) SetBone(c, k, Compose(delta, Bone(c, k)));
    }
    // the walther or a shotgun cycling: its arms as they last were on the gun (bones 9 on, relative to the gun's root)
    int worked_root, worked_slide;
    const bool magnum = code == "MGN" || code == "MG5";
    if (magnum) {
        // the magnum (user: a game animation took over at times, the off hand spinning the cylinder, the gun brought
        // up): its arms as they were with the gun idle, against its root, always
        // (every bone as it was, the gun hand's too: the shot's hammer pull turned the gun hand, and the arms went with
        // it, user 2026-11-29. The hammer's own bone, the gun's, still moves, and its sound plays)
        const Aff root = Bone(c, 111), inv = Inverse(root);
        Aff on = root;
        Aff arms[44];
        bool have;
        {
            std::lock_guard lock(g_root_lock);
            MagnumRest& m = g_magnum_rest[code];
            if (!m.arms_ok) {
                // taken with the game's idle on, no shot in the last 1.5 s, once the gun hand has sat still on the root
                // for 0.12 s; root and arms of this one draw
                static Aff was{};
                static int64_t still = 0;
                static std::string of;
                const Aff now = Compose(inv, Bone(c, rig[1].hand));
                float off = 0;
                for (int i = 0; i < 12; i++) off = std::max(off, std::fabs(now.m[i] - was.m[i]));
                const int64_t t = SteadyMs();
                // (001 the idle of every gun, whatever the silver one's is called)
                const std::string clip = g_player_clip;
                const bool idle = clip.ends_with("_S_001") && t - g_shot_ms.load() > 1500;
                if (of != code || off > 1e-3f || !idle) was = now, still = t, of = code;
                if (t - still > 120) {
                    for (int k = 3; k < 44; k++) m.arms[k] = Compose(inv, Bone(c, 3 * k));
                    m.root = root, m.arms_ok = m.root_ok = true;
                    Frame f;
                    std::memcpy(&f, frame, sizeof(f));
                    float g[3], fw[3], y[3], z[3];
                    const float o[3] = {-f.grip[0], f.grip[1], -f.grip[2]};  // C before K into G
                    Apply(inv, o, g);
                    const float yu[3] = {0, 1, 0}, zf[3] = {0, 0, 1};
                    RotOf(root, zf, z), RotOf(root, yu, y);
                    fw[0] = -f.fwd[0] * z[0] + f.fwd[1] * z[1] - f.fwd[2] * z[2];
                    LOGR("vr gun: %s rest taken: root and arms of one draw; the grip on the root %.4f %.4f %.4f, forwards' "
                         "dot %.5f, ups' %.5f", code.c_str(), g[0], g[1], g[2], fw[0],
                         -f.up[0] * y[0] + f.up[1] * y[1] - f.up[2] * y[2]);
                }
            }
            have = m.arms_ok;
            if (g_root_rest.ok && g_root_rest.code == code) on = m.root;  // (where the gun's draws have it)
            if (have) std::copy(m.arms, m.arms + 44, arms);
        }
        if (have)
            // (not the off hand: it's ours, the glock's hold or the free hand, set above)
            for (int k = 3; k < 44; k++) {
                if (3 * k >= rig[0].hand && 3 * k <= rig[0].finger_hi) continue;
                SetBone(c, 3 * k, Compose(on, arms[k]));
            }
    } else if (WorkedGun(code, worked_root, worked_slide)) {
        static Aff rel[44];
        static bool have = false;
        static int for_gen = -1;
        if (for_gen != g_gun_gen.load(std::memory_order_relaxed)) have = false, for_gen = g_gun_gen.load();
        Aff root = Bone(c, worked_root), hold = root;
        bool held = false;
        {
            std::lock_guard lock(g_root_lock);
            if (g_root_rest.ok && g_root_rest.code == code) hold = g_root_rest.root, held = true;
        }
        // the game's arms move with its rock: theirs kept from when the gun was at rest (its root where it's held),
        // put on the held root
        float off = 0;
        for (int i = 0; i < 12; i++) off = std::max(off, std::fabs(root.m[i] - hold.m[i]));
        hand_log.off = off;
        if (!Cycling(c, worked_root, worked_slide) && (!held || off < 1e-3f)) {
            // (not the free off hand's, once there's one on the gun: user 2026-12-04, after loading shells the hand
            // back on the pump was the shell's, palm down and curled with the gun on it, until the root next sat
            // still; the snapshot had taken the free hand)
            static bool left_have = false;
            if (!have) left_have = false;
            // (a shotgun's gripping hand isn't from here any more: kHolds, below. It was: our free hand's pose, palm down,
            // went onto the pump when the first grip after a switch met the root off its rest, 2026-12-23)
            Aff inv = Inverse(root);
            for (int k = 3; k < 44; k++) {
                const bool left_hand = 3 * k >= rig[0].hand && 3 * k <= rig[0].finger_hi;
                if (left_hand && free_left && left_have) continue;
                rel[k] = Compose(inv, Bone(c, 3 * k));
            }
            if (!free_left) left_have = true;
            have = true;
        } else if (have) {
            hand_log.snap = 2;
            // the free off hand keeps its own rest (user 2026-11-26: a shell taken, the hand turned 90°: the
            // snapshot held it as it was on the fore-end)
            // the gripping off hand, too, while the gun isn't cycling: the root's idle sway (off >= 1e-3) kept the
            // snapshot on, and it put back whatever turn the hand had when it was taken, so no turn of ours for the
            // walther's off hand ever showed (user 2026-12-01: "the same as before", four times). Its snapshot is
            // kept fresh instead, for the cycles
            // (and while it cycles too: the user's run logged the hand a quarter turn off ours, the snapshot's, the
            // gun counted as cycling. The walther's hold is ours, set from the gun's frame, not its rocking root: it
            // needs none. A shotgun's gripping hand is the game's own on the pump and keeps it)
            // (the walther's gripping hand: the M16's on its root again, 2026-12-02 late: ours, set each draw)
            const bool our_hold = code == "SNR" || code == "SN5";
            for (int k = 3; k < 44; k++) {
                const bool left_hand = 3 * k >= rig[0].hand && 3 * k <= rig[0].finger_hi;
                if (left_hand && (free_left || our_hold)) continue;
                SetBone(c, 3 * k, Compose(hold, rel[k]));
            }
        }
    }
    // the gripping hand on its gun's known hold (kHolds), on the root as the gun's drawn: at rest it's the game's own to
    // the millimetre, in the game's draws, reloads and fire it stays. Its fingers are the game's as last seen there (their
    // pose is what a closed hand closes to). Not in the silencer's attach and detach (busy 0x13, 0x18): the game's own
    if (const HoldAt* hold = HoldOf(code)) {
        static std::string for_code;
        static bool have = false;
        static Aff fingers[kGripBones];
        if (for_code != code) have = false, for_code = code;
        Aff root = Bone(c, GunRoot(code));
        const Aff raw = Compose(Inverse(raw_root), raw_hand[0]);
        const Aff turn = FromQuat(hold->q);
        float at[3], tp[3];
        Apply(raw, rig[0].palm, at);
        if (Dist(at, hold->palm) < 0.01f && TurnOf(Compose(Inverse(turn), raw)) < 6 * kDeg) {
            const Aff inv = Inverse(raw_hand[0]);
            for (int b = rig[0].finger_lo, i = 1; b <= rig[0].finger_hi && i < kGripBones; b += 3, i++) fingers[i] = Compose(inv, raw_hand[i]);
            have = true;
        }
        const uint32_t busy = free_left ? 0 : weapons::InvBusy();
        if (!free_left && busy != 0x13 && busy != 0x18) {
            if (int wr, ws; WorkedGun(code, wr, ws)) {
                std::lock_guard lock(g_root_lock);
                if (g_root_rest.ok && g_root_rest.code == code) root = g_root_rest.root;
            }
            Aff on = turn;
            RotOf(turn, rig[0].palm, tp);
            for (int i = 0; i < 3; i++) on.m[i * 4 + 3] = hold->palm[i] - tp[i];
            const Aff hand = Compose(root, on), was = Inverse(raw_hand[0]);
            SetBone(c, rig[0].hand, hand);
            for (int b = rig[0].finger_lo, i = 1; b <= rig[0].finger_hi && i < kGripBones; b += 3, i++)
                SetBone(c, b, Compose(hand, have ? fingers[i] : Compose(was, raw_hand[i])));
        }
    }
    // hands moved on the gun (user 2026-12-04): the remington's gripping off hand back toward the trigger and its gun
    // hand down a little; the grenade launcher's gripping off hand back 12 in. Moved with their fingers, so the palms
    // the gun is held by (the rests, below) move too
    {
        const bool remington = code == "RM1" || code == "RM5";
        // (the grenade launcher's gripping hand is placed on its tube above: grl_tube)
        float off_back = free_left ? 0.0f : remington ? kRemingtonOffBack : 0.0f;
        // the M16+M203's gripping hand rides its tube as it opens (user 2026-12-04): forward with it, its 13 cm
        if (code == "BNS" && !free_left && VrLauncherRoot() >= 0) off_back = -0.13f * DrawnSlide();
        const float gun_down = remington ? kRemingtonGunDown : 0.0f;
        Frame fr;
        std::memcpy(&fr, frame, sizeof(fr));
        auto shift = [&](const ArmRig& a, float back, float down) {
            if (back == 0 && down == 0) return;
            float t[3];
            for (int i = 0; i < 3; i++) t[i] = -fr.fwd[i] * back - fr.up[i] * down;
            t[0] = -t[0], t[2] = -t[2];  // C before K into G
            for (int b = a.hand; b <= a.finger_hi; b += 3) {
                Aff m = Bone(c, b);
                for (int i = 0; i < 3; i++) m.m[i * 4 + 3] += t[i];
                SetBone(c, b, m);
            }
        };
        shift(rig[0], off_back, 0);
        shift(rig[1], 0, gun_down);
    }
    // the fingers, from the controllers, before anything moves the hands
    // (a draw without the arms' hands, the shotguns' own mesh, 2026-11-27: kept apart, not cached as the arms':
    // their fingers came from the arms' draw never)
    auto found = g_fingers.find({code, index_count});
    static std::set<std::pair<std::string, uint32_t>> no_hands;
    if (found == g_fingers.end() && vb && indices && !no_hands.count({code, index_count})) {
        std::array<HandFingers, 2> hf;
        FindFingers(code, vb, stride, indices, index16, index_count, base_vertex, hf);
        if (hf[0].ok || hf[1].ok) found = g_fingers.emplace(std::make_pair(code, index_count), hf).first;
        else no_hands.insert({code, index_count});
    }
    // its arms' draw not seen by us (the shotguns'): another gun's with the same arm rows (the table's: not the uzi,
    // m249 or magnum, RigOf), the same arms mesh
    auto standard = [](const std::string& g) {
        return g != "SMG" && g != "HVY" && g != "HV5" && g != "MGN" && g != "MG5";
    };
    // (the shotguns only: the RPG's borrowed the pistol's and its hand came out mangled, user 2026-11-27)
    const bool shotgun = code == "SHG" || code == "SH5" || code == "RM1" || code == "RM5";
    if (found == g_fingers.end() && shotgun && standard(code))
        for (auto it = g_fingers.begin(); it != g_fingers.end(); ++it)
            if (standard(it->first.first) && it->second[0].ok && it->second[1].ok) {
                found = it;
                break;
            }
    int finger_mode[2] = {0, 0};  // what each hand's fingers are on (EaseFingers)
    {
        xr::Hand in[2];
        float head_unused[3];
        if (found != g_fingers.end() && xr::Hands(in[0], in[1], head_unused)) {
            // dev_curl in the app folder: "grip trigger thumb" (0..1) for both hands, to see the fingers without
            // the controllers
            static float fake[3] = {-1, -1, -1};
            static bool read = false, live = false;
            static int again = 0;
            if (!read || (live && ++again % 60 == 0)) {
                read = true;
                if (FILE* fc = std::fopen((app::ExeDir() / "dev_curl").string().c_str(), "r")) {
                    live = true;
                    if (std::fscanf(fc, "%f %f %f", &fake[0], &fake[1], &fake[2]) != 3) fake[0] = -1;
                    std::fclose(fc);
                }
            }
            static float eased[2][5] = {};
            static auto last = std::chrono::steady_clock::now();
            auto now = std::chrono::steady_clock::now();
            float dt = std::min(std::chrono::duration<float>(now - last).count(), 0.1f);
            last = now;
            // (a spring just damped, started and stopped softly; it was 1 - e^-18t, off at full speed: the fingertips 5 cm
            // in a frame. The same 0.11 s to nine tenths)
            static float curl_v[2][5] = {};
            constexpr float kCurlRate = 35.0f;
            const float fall = std::exp(-kCurlRate * dt);
            for (int h = 0; h < 2; h++) {
                if (!found->second[h].ok) continue;
                float g = in[h].grip, t = in[h].trigger, th = in[h].thumb_touch ? 1.0f : 0.0f;
                if (fake[0] >= 0) g = fake[0], t = fake[1], th = fake[2];
                float idx = std::max(t, in[h].trigger_touch ? 0.35f : 0.0f);
                // a hand gripping the gun closes every finger on it, whatever else is pressed (the gun hand by its
                // toggle, the off hand while it holds); otherwise the fingers follow the controller
                // a shell is pinched between the thumb and index finger (user), the others loosely curled
                // (a launcher's round: wrapped round, user)
                bool pinch = h == 0 && VrMagInHand() && VrShellGun() && VrLauncherRoot() < 0;
                bool held = h == 1 ? !g_gun_fingers_open.load(std::memory_order_relaxed)
                                   : g_left_on.load(std::memory_order_relaxed) || (VrMagInHand() && !pinch) ||
                                         VrRackHeld();
                if (fake[0] >= 0) held = false;
                float want[5] = {th, idx, g, g, g};
                if (held) std::fill(want, want + 5, 1.0f);
                if (pinch) {
                    // (user 2026-12-04, the picture: the thumb's pad and the index finger's tip on the shell's brass,
                    // the other three closed into the fist under it; was 0.35-0.45, loosely curled)
                    const float p[5] = {0.8f, 0.75f, 0.9f, 0.95f, 1.0f};
                    std::copy(p, p + 5, want);
                }
                const bool nade = VrGrenadeInHand() && h == VrGrenadeHand();
                if ((h == 0 && !nade && VrMagInHand() && VrShellGun() && VrLauncherRoot() >= 0) || nade) {
                    // a launcher's round (a rocket's bar, a 40 mm grenade) or the hand grenade: the fingers wrapped
                    // round it (user), not closed through it
                    // (the hand grenade, bigger, 2026-12-08: the fingers less curled, round its outside, not into it)
                    const float p[5] = {0.65f, 0.6f, 0.6f, 0.6f, 0.55f}, gp[5] = {0.5f, 0.38f, 0.38f, 0.38f, 0.35f};
                    std::copy(nade ? gp : p, (nade ? gp : p) + 5, want);
                    held = false;
                }
                if (h == 0 && VrMagInHand() && VrRevolver()) {
                    // a speed loader: held between the thumb and the fingers (user), round it
                    const float p[5] = {0.7f, 0.55f, 0.6f, 0.6f, 0.55f};
                    std::copy(p, p + 5, want);
                    held = false;
                }
                // (user 2026-12-18) what the off hand holds, the fingers closed on it (Wrap): a magazine, the
                // silencer, a launcher's round or the speed loader round the fist's axis, the grenade a ball
                Wrap wrap;
                if (h == 0 || nade) {
                    const bool pistol = code == "PST" || code == "PS5" || code == "GK1" || code == "GK5";
                    if (nade) wrap.radius = 0.030f, wrap.ball = true;
                    else if (VrSilencerInHand()) wrap.radius = 0.016f;
                    else if (VrMagInHand() && VrRevolver()) wrap.radius = 0.019f;
                    else if (VrMagInHand() && VrShellGun() && VrLauncherRoot() >= 0) wrap.radius = 0.020f;
                    else if (VrMagInHand() && !pinch && !VrShellGun())
                        wrap.radius = pistol ? 0.013f : (code == "P90" || code == "P95") ? 0.014f : 0.020f;
                    if (h == 0 && free_left && g_own_rack.own && VrRackHeld()) wrap.radius = g_own_rack.radius;
                    if (wrap.radius > 0) {
                        for (int i = 1; i < 5; i++) want[i] = 1.0f;  // (closed onto it)
                        if (!nade) want[0] = 1.0f, held = true;
                    }
                }
                for (int i = 0; i < 5; i++) {
                    const float off = eased[h][i] - want[i], go = (curl_v[h][i] + kCurlRate * off) * dt;
                    eased[h][i] = std::clamp(want[i] + (off + go) * fall, 0.0f, 1.0f);
                    curl_v[h][i] = (curl_v[h][i] - kCurlRate * go) * fall;
                }
                // the guns whose game left hand is borrowed (uzi, walther): the curl's direction from the mesh
                // (the walther gripped: its own hand again, 2026-12-02: its pose's curl; free, the pistol's pose: the mesh's)
                // (gripped: the M16's on its root again, 2026-12-02 late: the mesh's curl too)
                const bool borrowed = h == 0 && (code == "SMG" || code == "SM5" || code == "SNR" || code == "SN5");
                if (borrowed) LayOddFinger(c, rig[h], found->second[h], code);
                // the AK's gun hand: a like rifle's fingers (GripDonor), the game's pose of theirs kept for it
                if (h == 1 && held && DonorRank(code) < 9) CaptureGrip(c, rig[h], found->second[h], code);
                if (h == 1 && held && (code == "AK1" || code == "AK5")) LayDonorGrip(c, rig[h], found->second[h]);
                // (user 2026-12-18: blackVR's pistol and rack grasps tried and taken out again: ours, the game's laid grips)
                const PistolFit* pfit = nullptr;
                // the SPAS's stock in the hand: blackVR's overhand grasp on it (thumb along the near rail)
                static PistolFit stock_fit = {{"", "", ""}, {0, 0, 0, 1}, {0, 0, 0},
                    {{1.20f, 2.43f, 2.43f}, {1.22f, 2.32f, 2.32f}, {1.34f, 2.04f, 2.04f}, {1.112f, 1.923f, 1.927f}},
                    {{.3821f, -.7983f, .4653f}, {.2098f, -.8976f, .3873f}, {.1474f, -.9720f, .1823f}}};
                if (h == 0 && !pfit && VrSpasHeld() && VrSpasHandFit(stock_fit.q, stock_fit.palm)) {
                    held = true;
                    std::fill(eased[h], eased[h] + 5, 1.0f);
                    pfit = &stock_fit;
                }
                if (h == 0 && !pfit && !free_left && Uzi(code)) {
                    held = true;
                    std::fill(eased[h], eased[h] + 5, 1.0f);
                    pfit = &kUziFit;
                }
                // onslaught's cards: the gun hand empty, resting loosely open; the thumb and fingers closing on a card's edge
                if (float sq = 0; h == 1 && CardsHand(sq)) {
                    const float loose[5] = {0.30f, 0.20f, 0.30f, 0.36f, 0.42f}, tight[5] = {0.85f, 0.46f, 0.52f, 0.58f, 0.64f};
                    float v[5];
                    for (int i = 0; i < 5; i++) v[i] = loose[i] + (tight[i] - loose[i]) * sq;
                    CurlFingers(c, rig[h], found->second[h], v, false, false, code, {}, nullptr, nullptr, true);
                    if (sq > 0.5f) PinchThumb(c, found->second[h]);
                    finger_mode[h] = 512;
                    continue;
                }
                CurlFingers(c, rig[h], found->second[h], eased[h], held || h == 1, borrowed, code, wrap,
                            pfit ? pfit->curl : nullptr, pfit ? pfit->thumb : nullptr,
                            h == 0 && free_left && !held && !pinch && !nade && !pfit && wrap.radius <= 0);
                {
                    static float told_r[2] = {-1, -1};
                    if (wrap.radius != told_r[h]) {
                        told_r[h] = wrap.radius;
                        if (wrap.radius > 0) LOGR("vr fingers: %s hand closed on a %s %.1f cm round", h ? "gun" : "off",
                                                  wrap.ball ? "ball" : "cylinder", wrap.radius * 200);
                    }
                }
                if (pinch) PinchThumb(c, found->second[h]);
                finger_mode[h] = 1 + held * 2 + pinch * 4 + nade * 8 + (wrap.radius > 0) * 16 + (pfit != nullptr) * 32 + (h == 0 && free_left) * 64;
            }
        }
    }
    // (the left hand with a gun of its own: on it as the right is on its own, both of them moved to it below)
    const bool dual = free_left && VrDualOn() && found != g_fingers.end() && found->second[0].ok && found->second[1].ok;
    if (dual) {
        Frame f;
        std::memcpy(&f, frame, sizeof(f));
        MirrorHand(c, rig, found->second, f);
        finger_mode[0] = 1024;
    }
    float krs[9];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) krs[i * 3 + j] = kr[i * 3 + j] * (j == 1 ? 1.0f : -1.0f);  // K · S, S = (-1, 1, -1)
    Aff D = FromRotPos(krs, kp), Dinv = Inverse(D);
    if (free_left && !dual) {
        std::lock_guard lock(g_free_left_lock);
        g_free_left = Compose(Inverse(FromRotPos(kr, kp)), Compose(D, Bone(c, rig[0].hand)));
        g_free_left_code = code, g_free_left_ms = SteadyMs();
    }
    // the game's palms on the gun (C before K: S·B·palm) for the next frames' rests, eased; held through a melee
    // swing, when the game's hands leave the gun
    if (!VrMeleeHidden()) {
        float rest[2][3];
        for (int h = 0; h < 2; h++) {
            Apply(Bone(c, rig[h].hand), rig[h].palm, rest[h]);
            rest[h][0] = -rest[h][0], rest[h][2] = -rest[h][2];
        }
        Frame f;
        std::memcpy(&f, frame, sizeof(f));
        float R[9];
        GunAxes(f, R);
        std::lock_guard lock(g_lock);
        bool fresh = !g_rest_ok || g_rest_code != code;
        const double now = SecondsNow();
        if (fresh) g_rest_at = now;
        // (the gun hand's eased by time, taken as it is for a gun's first 0.1 s; the off hand's always as it is: its
        // changes of hold are eased where it's drawn, EaseHand, and lagging here drew the free hand off its controller)
        // (a gun out before: from where its palm settled then, its first frames' poses left out)
        static std::set<std::string> out_before;  // (g_rest_known has a new gun's first draw too: not to be kept to)
        const auto known = now - g_rest_at < 0.1 && out_before.count(code) ? g_rest_known.find(code) : g_rest_known.end();
        const bool settled = now - g_rest_at > 1.0;
        const float k = now - g_rest_at < 0.1 ? 1.0f : 1 - std::exp(-float(now - g_rest_last) / 0.06f);
        g_rest_last = now;
        for (int h = 0; h < 2; h++)
            for (int i = 0; i < 3; i++) {
                float l = 0;
                for (int j = 0; j < 3; j++) l += R[j * 3 + i] * (rest[h][j] - f.grip[j]);
                g_rest[h][i] = h == 0 ? l : known != g_rest_known.end() ? known->second[i] : g_rest[h][i] + (l - g_rest[h][i]) * k;
            }
        static double noted = 0;
        if (settled && now - noted > 1.0) noted = now, out_before.insert(code), g_rest_known[code] = {g_rest[1][0], g_rest[1][1], g_rest[1][2]};
        if (fresh) {
            LOGR("vr arms: %s palms right %.3f %.3f %.3f left %.3f %.3f %.3f; kGrips handle %.3f %.3f %.3f",
                 code.c_str(), rest[1][0], rest[1][1], rest[1][2], rest[0][0], rest[0][1], rest[0][2], f.grip[0],
                 f.grip[1], f.grip[2]);
        }
        g_rest_ok = true;
        g_rest_code = code;
    }
    // the off hand holding the slide or charging handle, or a magazine (the magnum's loader): the game's own grip on
    // it, on the part as drawn, while it's held (not the controller's turn: the hand rides the part, which follows
    // the controller). Not the shells' or launchers' rounds (their own pinch and wrap)
    Aff own_delta = kIdentityAff;
    bool own_rack = false;
    if (OwnRack& o = g_own_rack; !free_left || VrShellGun() || !VrRackHeld()) {
        o = OwnRack{};
    } else if (float lr[9], lp[3]; found != g_fingers.end() && found->second[0].ok && g_drawn_rack.code == code &&
                                   SteadyMs() - g_drawn_rack.ms <= 100 && VrGunPose(yaw, pitch, frame, 0, lr, lp)) {
        const HandFingers& hf = found->second[0];
        const Aff loose = Compose(FromRotPos(lr, lp), Inverse(FromRotPos(kr, kp)));
        const Aff hand_c = Compose(loose, Compose(D, Bone(c, rig[0].hand)));
        const bool pistol = IsPistolCode(code);
        float F[3], T[3], P[3], pm[3], at_m[3], to_m[3], at[3], to[3];
        HandAxes(rig[0], hf, F, T, P, pm);
        int bone;
        if (VrRackPart(bone, at_m, to_m)) {
            if (pistol) at_m[1] -= 0.03f, to_m[1] -= 0.03f;  // (the slide's middle, from its top)
            Apply(g_drawn_rack.c, at_m, at);
            Apply(g_drawn_rack.c, to_m, to);
            const float radius = pistol ? 0.016f : 0.009f;
            // where a fist round that closes, on the hand (CurlFingers' wrap)
            float hold_m[3], hold[3];
            for (int j = 0; j < 3; j++) {
                float k = 0;
                for (int i = 1; i < 5; i++) k += hf.f[i].pivot[0][j] * 0.25f;
                hold_m[j] = rig[0].wrist[j] + (k - rig[0].wrist[j]) * kWrapAlong + P[j] * (kWrapPalm + radius);
            }
            Apply(hand_c, hold_m, hold);
            if (!o.held) {
                o.held = true, o.radius = radius;
                const float roll = VrRackRoll();
                o.own = roll > kOwnRack && roll < kOwnRackEnd;
                float aa = 0, av = 0;
                for (int i = 0; i < 3; i++) aa += (to[i] - at[i]) * (to[i] - at[i]), av += (to[i] - at[i]) * (hold[i] - at[i]);
                o.along = pistol && aa > 1e-8f ? std::clamp(av / aa, 0.0f, 1.0f) : 0.0f;
                LOGR("vr arms: %s taken with the hand rolled %.0f deg (90 palm up): %s", code.c_str(), roll,
                     o.own ? "the hand's own way" : "the game's");
                if (o.own) TestEvent("rack_own_way");
            }
            if (o.own) {
                own_rack = true, own_delta = loose;
                for (int i = 0; i < 3; i++) own_delta.m[i * 4 + 3] += at[i] + (to[i] - at[i]) * o.along - hold[i];
            }
        }
    }
    const bool rack_grip = free_left && !own_rack && !VrShellGun() &&
                           ((VrRackHeld() && LayGrip(c, Dinv, code, "rack", g_drawn_rack)) ||
                            (VrMagInHand() && !VrRevolver() && LayGrip(c, Dinv, code, "mag", g_drawn_mag)) ||
                            M249Grip(c, Dinv, code));  // (the M249's cover or belt)
    {
        static bool was = false;
        if (rack_grip != was) {
            was = rack_grip;
            static int told = 0;
            if (told++ < 20) LOGR("vr arms: %s the game's grip %s", code.c_str(), rack_grip ? "on" : "off");
            if (rack_grip) TestEvent("rack_grip");
        }
    }
    // the shoulders: from the head's middle, turned with the head's yaw (local space), into C
    xr::Hand hand[2];
    float head[3], hy, hpitch;
    if (!xr::Hands(hand[0], hand[1], head) || !xr::HeadAngles(hy, hpitch)) return false;
    float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    float U[9] = {cy, sy * sp, sy * cp, 0, cp, -sp, -sy, cy * sp, cy * cp};
    float right[3] = {std::cos(hy), 0, -std::sin(hy)}, back[3] = {std::sin(hy), 0, std::cos(hy)};
    // the off hand: on the gun, as the game holds it; off it, its own controller (that hand's K over the gun's)
    Aff left_delta = kIdentityAff;
    float barrel[3];  // the gun's forward as drawn (C)
    {
        Frame f;
        std::memcpy(&f, frame, sizeof(f));
        for (int i = 0; i < 3; i++) barrel[i] = kr[i * 3] * f.fwd[0] + kr[i * 3 + 1] * f.fwd[1] + kr[i * 3 + 2] * f.fwd[2];
    }
    // the hand frame (HandAxes) moved from the game's pose onto a blackVR fit, from an anchor bone (the model's root,
    // or the slide or handle's own); false: not placed
    auto place_fit = [&](const PistolFit* pf, int anchor_row, const char* what) {
        if (!pf || found == g_fingers.end() || !found->second[0].ok || anchor_row < 0) return false;
        float F[3], T[3], P[3], pm[3];
        HandAxes(rig[0], found->second[0], F, T, P, pm);
        const Aff cur = Compose(D, Bone(c, rig[0].hand)), root = Compose(D, Bone(c, anchor_row));
        float cx[3], cyv[3], cz[3], co[3], nF[3] = {-F[0], -F[1], -F[2]};
        RotOf(cur, P, cx), RotOf(cur, T, cyv), RotOf(cur, nF, cz), Apply(cur, pm, co);
        const float* q = pf->q;
        const float R[9] = {1 - 2 * (q[1] * q[1] + q[2] * q[2]), 2 * (q[0] * q[1] - q[3] * q[2]), 2 * (q[0] * q[2] + q[3] * q[1]),
                            2 * (q[0] * q[1] + q[3] * q[2]), 1 - 2 * (q[0] * q[0] + q[2] * q[2]), 2 * (q[1] * q[2] - q[3] * q[0]),
                            2 * (q[0] * q[2] - q[3] * q[1]), 2 * (q[1] * q[2] + q[3] * q[0]), 1 - 2 * (q[0] * q[0] + q[1] * q[1])};
        float ax[3][3], tx[3], ty[3], tz[3], to[3];
        for (int col = 0; col < 3; col++) ax[col][0] = -R[col], ax[col][1] = R[3 + col], ax[col][2] = -R[6 + col];
        const float pmesh[3] = {-pf->palm[0], pf->palm[1], -pf->palm[2]};
        RotOf(root, ax[0], tx), RotOf(root, ax[1], ty), RotOf(root, ax[2], tz), Apply(root, pmesh, to);
        if (!std::isfinite(to[0]) || !std::isfinite(to[1]) || !std::isfinite(to[2])) return false;
        left_delta = Compose(Frame3(tx, ty, tz, to), Inverse(Frame3(cx, cyv, cz, co)));
        static std::set<std::string> told;
        if (told.insert(code + what).second)
            LOGR("vr arms: %s off hand on blackVR's %s (palm moved %.1f cm)", code.c_str(), what, Dist(to, co) * 100);
        return true;
    };
    PistolFit spas_fit = {{"", "", ""}, {0, 0, 0, 1}, {0, 0, 0}, {}, {}};
    const bool spas_stock = free_left && VrSpasHeld() && VrSpasHandFit(spas_fit.q, spas_fit.palm) &&
                            place_fit(&spas_fit, 108, "SPAS stock");
    static const bool uzi_live = std::filesystem::exists(app::ExeDir() / "dev_uzifit");
    if (static int n = 0; uzi_live && ++n % 30 == 1)
        if (FILE* f = std::fopen((app::ExeDir() / "dev_uzifit").string().c_str(), "r")) {
            float* v = kUziFit.q;  // q, palm, curl, thumb: 28 numbers
            for (int i = 0; i < 28; i++)
                if (std::fscanf(f, "%f", v + i) != 1) break;
            std::fclose(f);
        }
    const bool uzi_two = !free_left && !spas_stock && Uzi(code) && place_fit(&kUziFit, GunRoot(code), "uzi support");
    if (spas_stock || uzi_two) {
        // (placed above)
    } else if (float lr[9], lp[3]; dual && VrDualPose(yaw, pitch, frame, lr, lp)) {
        left_delta = Compose(FromRotPos(lr, lp), Inverse(FromRotPos(kr, kp)));
    } else if (own_rack) {
        left_delta = own_delta;
    } else if (free_left && !rack_grip) {
        float lr[9], lp[3];
        if (VrGunPose(yaw, pitch, frame, 0, lr, lp)) left_delta = Compose(FromRotPos(lr, lp), Inverse(FromRotPos(kr, kp)));
    } else if (float pb = PumpBack(); pb != 0) {
        // on a shotgun's fore-end: back with the pump (a launcher's tube: forward with it)
        // (along the barrel as drawn, kr's turn on it: along the game's, before the hand's turn, the hand left the pump
        // for as far as the gun was turned from the view: 4.4 cm up off it in a level test, 2026-12-23)
        for (int i = 0; i < 3; i++) left_delta.m[i * 4 + 3] = barrel[i] * -pb;
    }
    {
        // a shotgun's pump taken: the hand drawn as far along it as it took hold (user 2026-12-23: "locked in behind
        // where the player grips the gun": the game's palm is at its back end, the user's grips 4 to 11 cm ahead)
        static bool on = false;
        static float ahead = 0;
        // (and along it with the hand once a stroke is over: set at the grab alone, a pump ended further on or short of
        // there left the hand drawn 7 to 11 cm behind the player's: "it would stay down lower than where I was holding
        // it", user 2026-12-23. Still on the pump through the stroke)
        static float seen = 0, speed = 0;
        static bool sliding = false;
        static double last = 0, busy = 0;
        const double tick = SecondsNow();
        const float dt = float(std::clamp(tick - last, 0.0, 0.05));
        const float most = PumpAhead(code);
        const bool now_on = !free_left && most > 0;
        float AC[9], hc[3];
        if (now_on && !on && HandInCamera(yaw, pitch, 0, AC, hc, false)) {
            float p[3];
            Apply(Compose(left_delta, Compose(D, Bone(c, rig[0].hand))), rig[0].palm, p);
            ahead = 0;
            for (int i = 0; i < 3; i++) ahead += (hc[i] - p[i]) * barrel[i];
            LOGR("vr arms: %s pump taken %.1f cm ahead of its back end's hold", code.c_str(), ahead * 100);
            ahead = std::clamp(ahead, 0.0f, most);
            sliding = false, speed = 0, busy = last = tick;
            seen = ahead;
        } else if (now_on && tick - last > 0.004 && HandInCamera(yaw, pitch, 0, AC, hc, false)) {
            last = tick;
            float p[3], along = 0;
            Apply(Compose(left_delta, Compose(D, Bone(c, rig[0].hand))), rig[0].palm, p);
            for (int i = 0; i < 3; i++) along += (hc[i] - p[i]) * barrel[i];
            speed += ((along - seen) / std::max(dt, 0.004f) - speed) * (1 - std::exp(-dt / 0.03f));
            seen = along;
            const float slide = VrSlide(), drawn = DrawnSlide(), want = std::clamp(along, 0.0f, most);
            if ((slide > 0.02f && slide < 0.98f) || std::fabs(drawn - slide) > 0.01f || std::fabs(speed) > 0.25f) busy = tick;
            if (std::fabs(want - ahead) > 0.012f) sliding = true;  // (a hand's jitter doesn't slip it)
            if (std::fabs(want - ahead) < 0.002f) sliding = false;
            if (sliding && tick - busy > 0.06) ahead += (want - ahead) * (1 - std::exp(-dt / 0.08f));
        }
        on = now_on;
        if (on)
            for (int i = 0; i < 3; i++) left_delta.m[i * 4 + 3] += barrel[i] * ahead;
    }
    {
        // the change of hold eased (EaseHand), in local space: the head's own turn is no move of the hand
        const float raise[3] = {0, xr::kEyeRaise + VrViewLift(), 0};
        Aff to_local = FromRotPos(U, raise);
        for (int i = 0; i < 3; i++) to_local.m[i * 4 + 3] = -raise[i];
        const Aff from_local = Inverse(to_local);
        const Aff hd = Compose(D, Bone(c, rig[0].hand));
        const bool pinned = free_left && g_seat_pinned.load(std::memory_order_relaxed);
        Aff want = Compose(to_local, Compose(left_delta, hd));
        Aff anchor = Compose(to_local, Compose(D, Bone(c, GunRoot(code))));
        // (a magazine just seated: the hand kept on it as it put it in, not turned back to the free hand's pose)
        HandEase& s = g_hand_ease;
        if (pinned && s.have) {
            if (!s.pinned) s.pin = Compose(Inverse(anchor), s.drawn);
            want = Compose(anchor, s.pin);
        }
        s.pinned = pinned;
        float AC[9], hc[3];
        const bool by_hand = free_left && !rack_grip && !own_rack && !spas_stock && !pinned;
        if (by_hand && HandInCamera(yaw, pitch, 0, AC, hc, false)) anchor = Compose(to_local, FromRotPos(AC, hc));
        const int hold = (free_left ? 0 : 1) + (rack_grip || own_rack) * 2 + spas_stock * 4 + pinned * 8;
        const int mode = hold + (dual ? 1 << 24 : 0) + 16 * (by_hand ? 0 : g_gun_gen.load(std::memory_order_relaxed) + 1);
        const Aff drawn = EaseHand(want, anchor, rig[0].palm, mode);
        if (s.easing || pinned) left_delta = Compose(Compose(from_local, drawn), Inverse(hd));
        if (found != g_fingers.end())
            for (int h = 0; h < 2; h++)
                if (found->second[h].ok)
                    EaseFingers(c, rig[h], found->second[h], h, finger_mode[h] + (h == 0 && (rack_grip || own_rack) ? 128 : 0) +
                                256 * (h == 0 && by_hand ? 0 : g_gun_gen.load(std::memory_order_relaxed) + 1), h == 0 && pinned);
    }
    // onslaught's cards: the gun hand off the gun, on its controller: the fingers ahead, the thumb up, the palm to the left
    Aff right_delta = kIdentityAff;
    if (float sq, A[9], hp[3]; CardsHand(sq) && found != g_fingers.end() && found->second[1].ok && HandPose(1, A, hp)) {
        float F[3], T[3], P[3], pm[3], cx[3], cyv[3], cz[3], co[3], tx[3], ty[3], tz[3], to[3];
        HandAxes(rig[1], found->second[1], F, T, P, pm);
        const Aff cur = Compose(D, Bone(c, rig[1].hand));
        const float nF[3] = {-F[0], -F[1], -F[2]};
        RotOf(cur, P, cx), RotOf(cur, T, cyv), RotOf(cur, nF, cz), Apply(cur, pm, co);
        // (the hand turned up a little at the wrist, as one holding a card out)
        constexpr float kUp = 0.25f;
        const float cu = std::cos(kUp), su = std::sin(kUp);
        float lx[3], ly[3], lz[3], lp[3], snap[3] = {};
        CardsSnap(snap);  // (by the pouch's flap: on it)
        for (int i = 0; i < 3; i++) {
            lx[i] = -A[i * 3], ly[i] = A[i * 3 + 1] * cu + A[i * 3 + 2] * su, lz[i] = A[i * 3 + 2] * cu - A[i * 3 + 1] * su;
            lp[i] = hp[i] + A[i * 3] * 0.018f - A[i * 3 + 1] * 0.012f + (i == 1 ? xr::kEyeRaise + VrViewLift() : 0) + snap[i];
        }
        for (int i = 0; i < 3; i++) {
            tx[i] = U[i] * lx[0] + U[3 + i] * lx[1] + U[6 + i] * lx[2], ty[i] = U[i] * ly[0] + U[3 + i] * ly[1] + U[6 + i] * ly[2];
            tz[i] = U[i] * lz[0] + U[3 + i] * lz[1] + U[6 + i] * lz[2], to[i] = U[i] * lp[0] + U[3 + i] * lp[1] + U[6 + i] * lp[2];
        }
        right_delta = Compose(Frame3(tx, ty, tz, to), Inverse(Frame3(cx, cyv, cz, co)));
    }
    for (int h = 0; h < 2; h++) {
        const ArmRig& a = rig[h];
        Aff hand_delta = h == 0 ? left_delta : right_delta;
        // the game's pose as drawn: shoulder (the elbow back up the bind arm), elbow, wrist
        float sh_m[3] = {a.elbow[0], a.elbow[1], a.elbow[2] - kUpperArm};
        Aff up = Compose(D, Bone(c, a.upper)), hd = Compose(D, Bone(c, a.hand));
        float s0[3], e0[3], w0[3], w1[3];
        Apply(up, sh_m, s0);
        Apply(up, a.elbow, e0);
        Apply(hd, a.wrist, w0);
        Apply(hand_delta, w0, w1);
        float local[3], s1[3];
        for (int i = 0; i < 3; i++)
            local[i] = head[i] + right[i] * a.side * kShoulderOut + back[i] * kShoulderBack - (i == 1 ? kShoulderDown : 0);
        local[1] += xr::kEyeRaise + VrViewLift();
        for (int i = 0; i < 3; i++) s1[i] = U[i] * local[0] + U[3 + i] * local[1] + U[6 + i] * local[2];  // Uᵀ
        // two bones; out of reach, the shoulder comes to the hand
        float L1 = kUpperArm, L2 = Dist(a.elbow, a.wrist);
        float d[3] = {w1[0] - s1[0], w1[1] - s1[1], w1[2] - s1[2]};
        float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (dist < 1e-4f) continue;
        for (int i = 0; i < 3; i++) d[i] /= dist;
        float reach = L1 + L2 - 0.002f;
        if (dist > reach) {
            for (int i = 0; i < 3; i++) s1[i] = w1[i] - d[i] * reach;
            dist = reach;
        }
        dist = std::max(dist, std::fabs(L1 - L2) + 0.002f);
        float along = (L1 * L1 - L2 * L2 + dist * dist) / (2 * dist);
        float out = std::sqrt(std::max(L1 * L1 - along * along, 0.0f));
        // the elbow's way (user 2026-12-18: blackVR's arms, MIT): down and out from the shoulder, turned toward the
        // side away from the thumb at kElbowRoll (the elbow drops as the palm turns down, tucks in as it turns up),
        // both taken square to the shoulder-to-wrist line. Nothing kept between frames: at that weight the sum never
        // vanishes, so the elbow can't roll over (ours before: three ways weighed and eased, still wandering at the
        // chest). A tracked elbow (body tracking) takes the arm over below
        Aff hand_now = Compose(hand_delta, hd);
        float he[3], hw[3];
        Apply(hand_now, a.elbow, he);  // the drawn elbow carried with the hand: the straight wrist's
        Apply(hand_now, a.wrist, hw);
        auto square = [&](const float* v, float* out_v) {
            float vd = v[0] * d[0] + v[1] * d[1] + v[2] * d[2];
            for (int i = 0; i < 3; i++) out_v[i] = v[i] - d[i] * vd;
            float l = std::sqrt(out_v[0] * out_v[0] + out_v[1] * out_v[1] + out_v[2] * out_v[2]);
            if (l > 1e-5f)
                for (int i = 0; i < 3; i++) out_v[i] /= l;
            return l;
        };
        float fixed[3] = {a.side * 0.6f, -1, 0.3f}, base_way[3], outward_way[3];
        Normalize(fixed);
        const float outward[3] = {a.side, 0, 0.2f};
        square(outward, outward_way);
        if (square(fixed, base_way) < 1e-4f) std::memcpy(base_way, outward_way, sizeof base_way);
        // the thumb: the controller's top (+y), local to C (Uᵀ)
        float away[3] = {}, away_way[3] = {}, lift = 0;
        if (hand[h].ok && hand[h].aim_ok) {
            const float* q = hand[h].aim;
            const float ty[3] = {2 * (q[0] * q[1] - q[3] * q[2]), 1 - 2 * (q[0] * q[0] + q[2] * q[2]), 2 * (q[1] * q[2] + q[3] * q[0])};
            for (int i = 0; i < 3; i++) away[i] = -(U[i] * ty[0] + U[3 + i] * ty[1] + U[6 + i] * ty[2]);
            const float fw[3] = {-2 * (q[0] * q[2] + q[3] * q[1]), -2 * (q[1] * q[2] - q[3] * q[0]), -(1 - 2 * (q[0] * q[0] + q[1] * q[1]))};
            lift = ElbowLift(ty, fw, right, a.side);
        }
        const float away_k = square(away, away_way) > 1e-4f ? kElbowRoll : 0.0f;
        float pole[3];
        for (int i = 0; i < 3; i++) pole[i] = base_way[i] + away_way[i] * away_k;
        square(pole, pole);
        if (pole[0] * pole[0] + pole[1] * pole[1] + pole[2] * pole[2] < 1e-6f) std::memcpy(pole, outward_way, sizeof pole);
        if (lift > 0) {
            float high[3], high_way[3], wide[3];
            for (int i = 0; i < 3; i++) high[i] = right[i] * a.side + back[i] * 0.15f + (i == 1 ? 0.45f : 0.0f);
            for (int i = 0; i < 3; i++) wide[i] = U[i] * high[0] + U[3 + i] * high[1] + U[6 + i] * high[2];
            if (square(wide, high_way) > 1e-3f) {
                for (int i = 0; i < 3; i++) pole[i] += (high_way[i] - pole[i]) * lift;
                if (square(pole, pole) < 1e-3f) std::memcpy(pole, high_way, sizeof pole);
            }
        }
        float e1[3];
        for (int i = 0; i < 3; i++) e1[i] = s1[i] + d[i] * along + pole[i] * out;
        if (h == 0 && !free_left && !rack_grip) {
            // the off hand on the gun (blackVR's grasp arm): the forearm comes straight in along the hand's own line,
            // the upper arm at most kGraspBendMax off it, the shoulder moved as far as that needs (the mesh has no
            // shoulder to show it); the grip stays exact and neither bone stretches
            float fwd_f[3] = {hw[0] - he[0], hw[1] - he[1], hw[2] - he[2]};
            Normalize(fwd_f);
            // (straight in left the arm out sideways on the long guns, its shoulder end open in the view, 2026-12-23: the
            // wrist bends to the arm hanging from the real shoulder as far as a wrist does)
            float own[3] = {w1[0] - e1[0], w1[1] - e1[1], w1[2] - e1[2]};
            Normalize(own);
            const float cw = std::clamp(own[0] * fwd_f[0] + own[1] * fwd_f[1] + own[2] * fwd_f[2], -1.0f, 1.0f), bend = std::acos(cw);
            if (static int64_t told = 0; HandLogOn() && SteadyMs() > told) {
                told = SteadyMs() + 1000;
                LOGR("vr arms: %s grasp: the hand's line %.0f degrees off the arm's own", code.c_str(), bend / kDeg);
            }
            if (bend <= kGraspWristMax) {
                std::memcpy(fwd_f, own, sizeof fwd_f);
            } else if (float over[3] = {own[0] - fwd_f[0] * cw, own[1] - fwd_f[1] * cw, own[2] - fwd_f[2] * cw};
                       over[0] * over[0] + over[1] * over[1] + over[2] * over[2] > 1e-6f) {
                Normalize(over);
                for (int i = 0; i < 3; i++) fwd_f[i] = fwd_f[i] * std::cos(kGraspWristMax) + over[i] * std::sin(kGraspWristMax);
            }
            for (int i = 0; i < 3; i++) e1[i] = w1[i] - fwd_f[i] * L2;
            float ua[3] = {e1[0] - s1[0], e1[1] - s1[1], e1[2] - s1[2]};
            if (ua[0] * ua[0] + ua[1] * ua[1] + ua[2] * ua[2] < 1e-8f) ua[0] = 0, ua[1] = -1, ua[2] = 0;
            Normalize(ua);
            const float cmax = std::cos(kGraspBendMax), al = ua[0] * fwd_f[0] + ua[1] * fwd_f[1] + ua[2] * fwd_f[2];
            if (al < cmax) {
                float side[3] = {ua[0] - fwd_f[0] * al, ua[1] - fwd_f[1] * al, ua[2] - fwd_f[2] * al};
                if (side[0] * side[0] + side[1] * side[1] + side[2] * side[2] < 1e-8f) std::memcpy(side, pole, sizeof side);
                Normalize(side);
                const float smax = std::sin(kGraspBendMax);
                for (int i = 0; i < 3; i++) ua[i] = fwd_f[i] * cmax + side[i] * smax;
            }
            for (int i = 0; i < 3; i++) s1[i] = e1[i] - ua[i] * L1;
        }
        float seen_w = 0;
        {
            // the arm as the headset's body tracking sees it (user 2026-12-29: the elbow stayed close): the forearm from
            // the drawn wrist through the real elbow, the upper arm from there toward the real shoulder. (Before, only
            // the elbow's way off a guessed shoulder's line was taken, how far out left to the mesh's bone lengths, and the
            // off hand on the gun dropped even that.) Tracking lost or back: over a quarter of a second
            struct Seen { float e[3], s[3], w = 0; int64_t at = 0; };
            static Seen seen[2];
            Seen& t = seen[h];
            const int64_t now = SteadyMs();
            const float dt = t.at ? std::min(float(now - t.at) / 1000, 0.1f) : 0.1f;
            t.at = now;
            float te[3], ts[3], ec[3], sc[3];
            auto to_c = [&](const float* v, float* o) {
                const float y = v[1] + xr::kEyeRaise + VrViewLift();  // (as the shoulder's local place is raised)
                for (int i = 0; i < 3; i++) o[i] = U[i] * v[0] + U[3 + i] * y + U[6 + i] * v[2];
            };
            bool on = VrTrackedElbow(h, te, ts);
            if (on) {
                // (an elbow on the hand or an arm's length off it, a shoulder far from the head: not this arm's)
                to_c(te, ec);
                const float fore = Dist(ec, w1);
                on = fore > 0.08f && fore < 0.55f && Dist(ts, head) < 0.5f && Dist(te, ts) > 0.08f;
            }
            if (on) std::memcpy(t.e, te, 12), std::memcpy(t.s, ts, 12);
            t.w = std::clamp(t.w + (on ? dt : -dt) / 0.25f, 0.0f, 1.0f);
            if (t.w > 0) {
                to_c(t.e, ec), to_c(t.s, sc);
                float f[3] = {w1[0] - ec[0], w1[1] - ec[1], w1[2] - ec[2]};
                Normalize(f);
                if (h == 0 && !free_left && !rack_grip) {
                    // the hand kept on the gun, turned as the gun has it: the wrist bends no further than one can
                    float line[3] = {hw[0] - he[0], hw[1] - he[1], hw[2] - he[2]};
                    Normalize(line);
                    const float cw = f[0] * line[0] + f[1] * line[1] + f[2] * line[2], cm = std::cos(kSeenWristMax);
                    float over[3] = {f[0] - line[0] * cw, f[1] - line[1] * cw, f[2] - line[2] * cw};
                    if (cw < cm && over[0] * over[0] + over[1] * over[1] + over[2] * over[2] > 1e-6f) {
                        Normalize(over);
                        for (int i = 0; i < 3; i++) f[i] = line[i] * cm + over[i] * std::sin(kSeenWristMax);
                    }
                }
                float ne[3], ua[3];
                for (int i = 0; i < 3; i++) ne[i] = w1[i] - f[i] * L2, ua[i] = ne[i] - sc[i];
                Normalize(ua);
                // the two arms' own ways blended, each bone its own length still
                float bf[3], bu[3];
                const float k = seen_w = t.w * t.w * (3 - 2 * t.w);
                for (int i = 0; i < 3; i++) {
                    bf[i] = (w1[i] - e1[i]) / L2 * (1 - k) + f[i] * k;
                    bu[i] = (e1[i] - s1[i]) / L1 * (1 - k) + ua[i] * k;
                }
                Normalize(bf), Normalize(bu);
                for (int i = 0; i < 3; i++) e1[i] = w1[i] - bf[i] * L2;
                for (int i = 0; i < 3; i++) s1[i] = e1[i] - bu[i] * L1;
            }
            // how far the drawn elbow is from the real one, every 10 s
            static float worst[2] = {}, sum[2] = {};
            static int n[2] = {}, lost[2] = {};
            static int64_t next[2] = {};
            if (on) {
                const float off = Dist(e1, ec);
                worst[h] = std::max(worst[h], off), sum[h] += off, n[h]++;
            } else {
                lost[h]++;
            }
            if (now >= next[h]) {
                if (n[h])
                    LOGR("vr arms: %s elbow drawn %.0f cm off the real one (worst %.0f), %d frames, %d without", h ? "right" : "left",
                         sum[h] / n[h] * 100, worst[h] * 100, n[h], lost[h]);
                next[h] = now + 10000, worst[h] = sum[h] = 0, n[h] = lost[h] = 0;
            }
        }
        if (h == 0) {
            // the arm's own ways (straight in on the gun, hanging from the shoulder off it) eased with the hand
            HandEase& s = g_hand_ease;
            float fw[3] = {e1[0] - w1[0], e1[1] - w1[1], e1[2] - w1[2]}, ua[3] = {s1[0] - e1[0], s1[1] - e1[1], s1[2] - e1[2]};
            Normalize(fw), Normalize(ua);
            float fl[3], ul[3];
            for (int i = 0; i < 3; i++) {
                fl[i] = U[i * 3] * fw[0] + U[i * 3 + 1] * fw[1] + U[i * 3 + 2] * fw[2];
                ul[i] = U[i * 3] * ua[0] + U[i * 3 + 1] * ua[1] + U[i * 3 + 2] * ua[2];
            }
            if (s.easing) {
                const float w = EaseLeft(s.start, s.time, s.last);
                for (int i = 0; i < 3; i++) fl[i] += (s.fore0[i] - fl[i]) * w, ul[i] += (s.up0[i] - ul[i]) * w;
                Normalize(fl), Normalize(ul);
                for (int i = 0; i < 3; i++) e1[i] = w1[i] + (U[i] * fl[0] + U[3 + i] * fl[1] + U[6 + i] * fl[2]) * L2;
                for (int i = 0; i < 3; i++) s1[i] = e1[i] + (U[i] * ul[0] + U[3 + i] * ul[1] + U[6 + i] * ul[2]) * L1;
            }
            std::memcpy(s.fore, fl, 12), std::memcpy(s.up, ul, 12);
        }
        {
            // dev_elbowlog: the left elbow's way from the shoulder-to-wrist line and the wrist from the shoulder
            // (C: x right, y up, z back), 4 a second: a roll-over shows as the way swinging round
            static const bool elog = std::filesystem::exists(app::ExeDir() / "dev_elbowlog");
            static int64_t next = 0;
            if (elog && h == 0 && SteadyMs() >= next) {
                next = SteadyMs() + 250;
                float ev[3];
                for (int i = 0; i < 3; i++) ev[i] = U[i * 3] * (e1[0] - s1[0]) + U[i * 3 + 1] * (e1[1] - s1[1]) + U[i * 3 + 2] * (e1[2] - s1[2]);
                LOGR("dev_elbowlog: lift %.2f, elbow from the shoulder out %.0f up %.0f back %.0f cm, wrist from the shoulder %.2f %.2f %.2f", lift,
                     (ev[0] * right[0] + ev[1] * right[1] + ev[2] * right[2]) * a.side * 100, ev[1] * 100, (ev[0] * back[0] + ev[1] * back[1] + ev[2] * back[2]) * 100, w1[0] - s1[0], w1[1] - s1[1], w1[2] - s1[2]);
            }
        }
        if (h == 0) {
            // the wrist hud's place (VrHudPlane): the drawn wrist, the forearm's way to the hand, the palm's side
            float AC[9], hc[3];
            if (HandInCamera(yaw, pitch, 0, AC, hc, false)) {
                float way[3] = {w1[0] - e1[0], w1[1] - e1[1], w1[2] - e1[2]};
                Normalize(way);
                std::lock_guard lock(g_wrist_lock);
                for (int i = 0; i < 3; i++) {
                    g_wrist_at[i] = U[i * 3] * w1[0] + U[i * 3 + 1] * w1[1] + U[i * 3 + 2] * w1[2] - (i == 1 ? xr::kEyeRaise + VrViewLift() : 0);
                    g_wrist_way[i] = U[i * 3] * way[0] + U[i * 3 + 1] * way[1] + U[i * 3 + 2] * way[2];
                    g_wrist_palm[i] = U[i * 3] * AC[0] + U[i * 3 + 1] * AC[3] + U[i * 3 + 2] * AC[6];
                }
                g_wrist_ms = NowMs();
                float H[9], hp[3];
                if (HandPose(0, H, hp)) std::memcpy(g_wrist_hand, H, sizeof H), std::memcpy(g_wrist_hand_at, hp, 12);
            }
        }
        // upper arm: turned from its drawn line onto shoulder → elbow, moved to the shoulder
        float u0[3] = {e0[0] - s0[0], e0[1] - s0[1], e0[2] - s0[2]}, u1[3] = {e1[0] - s1[0], e1[1] - s1[1], e1[2] - s1[2]};
        Normalize(u0);
        Normalize(u1);
        float R[9];
        RotateOnto(u0, u1, R);
        Aff upper = Compose(Pivot(R, s0, s1), up);
        if (seen_w > 0) {
            // a real elbow out wide brings the mesh's ragged end (half an upper arm) into view: the sleeve drawn out
            // along the arm from the elbow, to the shoulder
            const float more = (kSleeveOut - 1) * seen_w;
            Aff longer = kIdentityAff;
            const float eu = e1[0] * u1[0] + e1[1] * u1[1] + e1[2] * u1[2];
            for (int i = 0; i < 3; i++) {
                for (int j = 0; j < 3; j++) longer.m[i * 4 + j] += more * u1[i] * u1[j];
                longer.m[i * 4 + 3] = -more * eu * u1[i];
            }
            upper = Compose(longer, upper);
        }
        SetBone(c, a.upper, Compose(Dinv, upper));
        // forearm bones: each from its own drawn elbow → wrist onto elbow → wrist, then twisted about that line by a
        // share of how much more the hand rolled about the forearm than in the game's pose
        Aff hand_new = Compose(hand_delta, hd);
        for (int k = 0; k < 2; k++) {
            int fb = a.fore[k];
            if (fb < 0) continue;
            Aff fa = Compose(D, Bone(c, fb));
            float fe[3], fw[3];
            Apply(fa, a.elbow, fe);
            Apply(fa, a.wrist, fw);
            float f0[3] = {fw[0] - fe[0], fw[1] - fe[1], fw[2] - fe[2]}, f1[3] = {w1[0] - e1[0], w1[1] - e1[1], w1[2] - e1[2]};
            Normalize(f0);
            Normalize(f1);
            RotateOnto(f0, f1, R);
            float roll = HandRoll(fa, hand_new, R, f1) - HandRoll(fa, hd, nullptr, f0);
            roll = std::remainder(roll, 2 * 3.14159265f);
            float T[9], RT[9];
            AxisAngle(f1, roll * a.twist[k], T);
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++) RT[i * 3 + j] = T[i * 3] * R[j] + T[i * 3 + 1] * R[3 + j] + T[i * 3 + 2] * R[6 + j];
            SetBone(c, fb, Compose(Dinv, Compose(Pivot(RT, fe, e1), fa)));
        }
        // the hand and its fingers, moved together
        Aff hand_b = Compose(Dinv, hand_delta);
        SetBone(c, a.hand, Compose(hand_b, hd));
        for (int fb = a.finger_lo; fb <= a.finger_hi; fb += 3) SetBone(c, fb, Compose(hand_b, Compose(D, Bone(c, fb))));
    }
    NoteDrawnFor(yaw, pitch, Compose(D, Bone(c, rig[1].hand)), g_dev_hand, rig[1].palm, g_dev_palm);
    if (HandLogOn()) {
        hand_log.left = Compose(D, Bone(c, rig[0].hand)), hand_log.right = Compose(D, Bone(c, rig[1].hand));
        Apply(hand_log.left, rig[0].palm, hand_log.palm);
        Apply(hand_log.right, rig[1].palm, hand_log.rpalm);
        Apply(Compose(D, Bone(c, rig[0].upper)), rig[0].elbow, hand_log.elbow);
        float AC[9], hc[3];
        if (HandInCamera(yaw, pitch, 0, AC, hc, false)) hand_log.ctrl = FromRotPos(AC, hc);
        if (found != g_fingers.end() && found->second[0].ok)
            for (int i = 0; i < 5; i++) {
                const Finger& fg = found->second[0].f[i];
                float m[3];
                for (int j = 0; j < 3; j++) m[j] = fg.pivot[fg.n - 1][j] + fg.dir[fg.n - 1][j] * kFingerTip;
                Apply(Compose(Inverse(Bone(c, rig[0].hand)), Bone(c, fg.bone[fg.n - 1])), m, hand_log.tips[i]);
            }
        hand_log.free = free_left, hand_log.mag = VrMagInHand(), hand_log.rack = VrRackHeld() + 2 * VrSlideHeld();
        hand_log.slide = VrSlide();
        HandLogWrite(hand_log, code);
    }
    // a shell pinched (user 2026-11-27: it sat too far out): the thumb's and index finger's last joints' middle, in
    // the left controller's axes from its grip, for both the drawn shell and the reload's (VrPinchAt)
    if (VrMagInHand() && VrShellGun() && VrLauncherRoot() < 0 && found != g_fingers.end() && found->second[0].ok) {
        float AC[9], hc[3];
        if (HandInCamera(yaw, pitch, 0, AC, hc, false)) {
            const Finger &th = found->second[0].f[0], &ix = found->second[0].f[1];
            float t[3], x[3];
            Apply(Compose(D, Bone(c, th.bone[th.n - 1])), th.pivot[th.n - 1], t);
            Apply(Compose(D, Bone(c, ix.bone[ix.n - 1])), ix.pivot[ix.n - 1], x);
            for (int k = 0; k < 3; k++) {
                float v = 0;
                for (int i = 0; i < 3; i++) v += AC[i * 3 + k] * ((t[i] + x[i]) / 2 - hc[i]);
                g_pinch[k].store(v, std::memory_order_relaxed);
            }
            g_pinch_ok.store(true, std::memory_order_relaxed);
        }
    }
    // the walther gripped: the off hand as finally drawn, in the gun's axes (x right, y up, z back), every 3 s: its
    // palm, thumb side and fingers from the mesh (the cradle's check, from the user's own runs)
    if (g_left_on.load(std::memory_order_relaxed) && (code == "SNR" || code == "SN5") &&
        found != g_fingers.end() && found->second[0].ok) {
        static int64_t next = 0;
        if (SteadyMs() >= next) {
            next = SteadyMs() + 3000;
            const HandFingers& hf = found->second[0];
            const ArmRig& a = rig[0];
            float lat[3], mid[3] = {}, v[3], pn[3];
            for (int j = 0; j < 3; j++) lat[j] = hf.f[1].pivot[0][j] - hf.f[4].pivot[0][j];
            for (int i = 1; i < 5; i++)
                for (int j = 0; j < 3; j++) mid[j] += hf.f[i].pivot[0][j] * 0.25f;
            for (int j = 0; j < 3; j++) v[j] = mid[j] - a.wrist[j];
            Cross(v, lat, pn);
            Frame fr;
            std::memcpy(&fr, frame, sizeof(fr));
            float R[9];
            GunAxes(fr, R);
            Aff h = Bone(c, a.hand);
            const float F[3] = {-1, 1, -1};
            auto in_gun = [&](const float* m, float* o) {  // Rᵀ F B m
                float b[3];
                for (int i = 0; i < 3; i++) b[i] = F[i] * (h.m[i * 4] * m[0] + h.m[i * 4 + 1] * m[1] + h.m[i * 4 + 2] * m[2]);
                for (int k = 0; k < 3; k++) o[k] = R[k] * b[0] + R[3 + k] * b[1] + R[6 + k] * b[2];
                Normalize(o);
            };
            float gp[3], gt[3], gf[3];
            in_gun(pn, gp);
            in_gun(lat, gt);
            in_gun(v, gf);
            LOGR("vr arms: walther off hand drawn, in the gun (x right, y up, z back): palm (fingers x thumb side) %.2f %.2f "
                 "%.2f, thumb side %.2f %.2f %.2f, fingers %.2f %.2f %.2f", gp[0], gp[1], gp[2], gt[0], gt[1], gt[2], gf[0],
                 gf[1], gf[2]);
        }
    }
    // the ARMS option (user 2026-12-04: the forearms trailing the hands looked odd): HANDS ONLY (and dev_hidearms, by
    // name, for test shots): the upper arms and forearms shrunk to nothing at the wrists; SHORT: each forearm bone
    // squeezed along the forearm's line to kShortFore of its length from the wrist, the upper arm onto that end
    static const bool hide_arms = std::filesystem::exists(app::ExeDir() / "dev_hidearms");
    const uint32_t arms = hide_arms ? 2 : Opt().vr_arms % 3;
    if (arms)
        for (int h = 0; h < 2; h++) {
            const ArmRig& a = rig[h];
            float w[3], e[3];
            Apply(Bone(c, a.hand), a.wrist, w);
            Aff z = kIdentityAff;
            for (int i = 0; i < 3; i++) {
                for (int j = 0; j < 3; j++) z.m[i * 4 + j] = 0;
                z.m[i * 4 + 3] = w[i];
            }
            if (arms == 2 || a.fore[0] < 0) {
                SetBone(c, a.upper, z);
                for (int k = 0; k < 2; k++)
                    if (a.fore[k] >= 0) SetBone(c, a.fore[k], z);
                continue;
            }
            Apply(Bone(c, a.fore[0]), a.elbow, e);
            float ax[3] = {e[0] - w[0], e[1] - w[1], e[2] - w[2]};
            Normalize(ax);
            // x -> w + (I - (1 - s) ax axᵀ)(x - w): lengths along the forearm cut, its girth kept
            float S[9];
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++) S[i * 3 + j] = (i == j ? 1.0f : 0.0f) - (1 - kShortFore) * ax[i] * ax[j];
            Aff squeeze = Pivot(S, w, w);
            for (int k = 0; k < 2; k++)
                if (a.fore[k] >= 0) SetBone(c, a.fore[k], Compose(squeeze, Bone(c, a.fore[k])));
            for (int i = 0; i < 3; i++) z.m[i * 4 + 3] = w[i] + (e[i] - w[i]) * kShortFore;
            SetBone(c, a.upper, z);
        }
    // dev_fakehands: the free off hand's thumb and fingers in its controller's axes (x right, y its top, z back),
    // the wrist to the thumb's last joint and to the middle finger's knuckle: to set its roll by
    static const bool dev_hands = std::filesystem::exists(app::ExeDir() / "dev_fakehands");
    static int64_t told_ms = 0;
    if (dev_hands && !g_left_on.load(std::memory_order_relaxed) && found != g_fingers.end() && found->second[0].ok &&
        SteadyMs() - told_ms > 3000) {
        told_ms = SteadyMs();
        float AC[9], hc[3];
        if (HandInCamera(yaw, pitch, 0, AC, hc, false)) {
            const HandFingers& hf = found->second[0];
            const Finger &th = hf.f[0], &mid = hf.f[2];
            float w[3], t[3], m[3];
            Apply(Compose(D, Bone(c, rig[0].hand)), rig[0].wrist, w);
            Apply(Compose(D, Bone(c, th.bone[th.n - 1])), th.pivot[th.n - 1], t);
            Apply(Compose(D, Bone(c, mid.bone[0])), mid.pivot[0], m);
            float tc[3], mc[3];
            for (int j = 0; j < 3; j++) {
                tc[j] = mc[j] = 0;
                for (int i = 0; i < 3; i++) tc[j] += AC[i * 3 + j] * (t[i] - w[i]), mc[j] += AC[i * 3 + j] * (m[i] - w[i]);
            }
            Normalize(tc);
            Normalize(mc);
            float tv[3] = {t[0] - w[0], t[1] - w[1], t[2] - w[2]};  // in the view (x right, y up, z back)
            Normalize(tv);
            LOGR("vr arms: free left in its controller: thumb %.2f %.2f %.2f, fingers %.2f %.2f %.2f; thumb in the "
                 "view %.2f %.2f %.2f", tc[0], tc[1], tc[2], mc[0], mc[1], mc[2], tv[0], tv[1], tv[2]);
        }
    }
    return true;
}

// the magazine's middle and its up (the way it goes into the well) in its mesh, measured once per mesh from the
// vertices drawn: those weighted most to its bone. up: from the middle to the middle of its top tenth
struct MagShape {
    bool ok = false;
    float mid[3], up[3];
    float top = 0.05f, bottom = -0.05f;  // its farthest vertices from the middle along up (the seating test uses its top)
    float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};  // its box in the mesh (dev logs)
};
std::map<uint64_t, MagShape> g_mag_shapes;  // by index count and bone (render thread)

// a flap's hinge (the m16's dust cover): its vertices' lowest y and their middle in x and z, the side it's on (its x),
// per mesh; false if this draw hasn't the bone
bool FlapHinge(int bone, const uint8_t* vb, uint32_t stride, uint32_t vbytes, const void* indices, bool index16,
               uint32_t count, int32_t base, float* hinge, float& side) {
    static std::map<uint64_t, std::array<float, 4>> known;  // render thread
    uint64_t key = uint64_t(count) << 16 | uint32_t(bone);
    auto it = known.find(key);
    if (it == known.end()) {
        std::array<float, 4> h{0, 0, 0, 0};
        float lo = 1e9f, sx = 0, sz = 0;
        int n = 0;
        std::set<int64_t> seen;
        for (uint32_t i = 0; vb && indices && i < count; i++) {
            int64_t v = int64_t(index16 ? static_cast<const uint16_t*>(indices)[i] : static_cast<const uint32_t*>(indices)[i]) + base;
            if (v < 0 || (uint64_t(v) + 1) * stride > vbytes || !seen.insert(v).second) continue;
            const uint8_t* p = vb + size_t(v) * stride;
            int16_t ix[4];
            std::memcpy(ix, p + 16, 8);
            int top = 0;
            for (int k = 1; k < 4; k++)
                if (p[12 + k] > p[12 + top]) top = k;
            if (ix[top] != bone || p[12 + top] < 128) continue;
            float q[3];
            std::memcpy(q, p, 12);
            lo = std::min(lo, q[1]), sx += q[0], sz += q[2], n++;
        }
        if (n >= 4) h = {sx / n, lo, sz / n, 1};
        it = known.emplace(key, h).first;
        if (n) LOGR("vr reload: flap bone %d of mesh %u: %d vertices, hinge x %.3f y %.3f (z mid %.3f)", bone, count, n,
                    h[0], h[1], h[2]);
    }
    if (it->second[3] == 0) return false;
    hinge[0] = it->second[0], hinge[1] = it->second[1], hinge[2] = it->second[2], side = it->second[0];
    return true;
}

const MagShape& MeasureMag(int bone, const uint8_t* vb, uint32_t stride, uint32_t vbytes, const void* indices,
                           bool index16, uint32_t count, int32_t base) {
    uint64_t key = uint64_t(count) << 16 | uint32_t(bone);
    auto it = g_mag_shapes.find(key);
    if (it != g_mag_shapes.end()) return it->second;
    MagShape m;
    std::vector<std::array<float, 3>> pts;
    std::set<int64_t> seen;
    for (uint32_t i = 0; vb && indices && i < count; i++) {
        int64_t v = int64_t(index16 ? static_cast<const uint16_t*>(indices)[i] : static_cast<const uint32_t*>(indices)[i]) + base;
        if (v < 0 || (uint64_t(v) + 1) * stride > vbytes || !seen.insert(v).second) continue;
        const uint8_t* p = vb + size_t(v) * stride;
        const uint8_t* w = p + 12;
        int16_t ix[4];
        std::memcpy(ix, p + 16, 8);
        int top = 0;
        for (int k = 1; k < 4; k++)
            if (w[k] > w[top]) top = k;
        if (ix[top] != bone || w[top] < 128) continue;
        std::array<float, 3> q;
        std::memcpy(q.data(), p, 12);
        pts.push_back(q);
    }
    if (pts.size() >= 8) {
        for (int j = 0; j < 3; j++) {
            double s = 0;
            for (auto& q : pts) s += q[j];
            m.mid[j] = float(s / pts.size());
        }
        // its top: the tenth of its points highest in the mesh's y (a magazine goes up into its well)
        std::vector<std::array<float, 3>> by = pts;
        std::sort(by.begin(), by.end(), [](auto& a, auto& b) { return a[1] > b[1]; });
        size_t n = std::max<size_t>(1, by.size() / 10);
        float topm[3] = {};
        for (size_t i = 0; i < n; i++)
            for (int j = 0; j < 3; j++) topm[j] += by[i][j] / float(n);
        for (int j = 0; j < 3; j++) m.up[j] = topm[j] - m.mid[j];
        Normalize(m.up);
        m.top = -1, m.bottom = 1;
        for (int j = 0; j < 3; j++) m.lo[j] = 1e9f, m.hi[j] = -1e9f;
        for (auto& q : pts)
            for (int j = 0; j < 3; j++) m.lo[j] = std::min(m.lo[j], q[j]), m.hi[j] = std::max(m.hi[j], q[j]);
        for (auto& q : pts) {
            float d = (q[0] - m.mid[0]) * m.up[0] + (q[1] - m.mid[1]) * m.up[1] + (q[2] - m.mid[2]) * m.up[2];
            m.top = std::max(m.top, d), m.bottom = std::min(m.bottom, d);
        }
        m.ok = true;
        LOGR("vr reload: magazine bone %d of mesh %u: %zu vertices, middle %.3f %.3f %.3f, up %.2f %.2f %.2f, top %.3f "
             "bottom %.3f; box %.3f..%.3f %.3f..%.3f %.3f..%.3f", bone, count, pts.size(), m.mid[0], m.mid[1], m.mid[2],
             m.up[0], m.up[1], m.up[2], m.top, m.bottom, m.lo[0], m.hi[0], m.lo[1], m.hi[1], m.lo[2], m.hi[2]);
    } else {
        LOGR("vr reload: magazine bone %d of mesh %u: only %zu vertices; the table's middle used", bone, count,
             pts.size());
    }
    return g_mag_shapes.emplace(key, m).first->second;
}

float g_mag_mid_m[3] = {0, -0.03f, 0.12f};  // the held gun's magazine's middle in its mesh (render thread)
float g_mag_up_m[3] = {0, 1, 0};            // and its up
// a held part's own middle as measured from its vertices (the table's middle may not be on it: the SPAS's shell sat
// 10 cm off the pinch, 2026-12-04, its box logged), for drawing a pinched shell in the hand
float g_held_mid_m[3] = {0, 0, 0};
bool g_held_mid_ok = false;

// the camera in the game world (game thread writes each gun frame): rows left, up, at, eye; the floor under the
// player (eye height over its position: vr_body.cpp's kStance)
constexpr uint32_t kStance = 0x2E0;
struct CamSnap {
    float rows[4][3];
    float feet;
    bool ok;
};
std::mutex g_cam_lock;
CamSnap g_cam{};
// C → world as an affine (the rows: C's x is -left, y up, z -at), and back
Aff CamToWorld(const CamSnap& s) {
    Aff a{};
    for (int i = 0; i < 3; i++) {
        a.m[i * 4 + 0] = -s.rows[0][i];
        a.m[i * 4 + 1] = s.rows[1][i];
        a.m[i * 4 + 2] = -s.rows[2][i];
        a.m[i * 4 + 3] = s.rows[3][i];
    }
    return a;
}
// a basis's frame: columns x, up, front, and its translation
Aff Frame3(const float* x, const float* up, const float* front, const float* t) {
    Aff a{};
    for (int i = 0; i < 3; i++) {
        a.m[i * 4 + 0] = x[i], a.m[i * 4 + 1] = up[i], a.m[i * 4 + 2] = front[i], a.m[i * 4 + 3] = t[i];
    }
    return a;
}
// a magazine's own frame in its mesh: its middle, its up, its front (the mesh's +z, toward the muzzle, square to up)
Aff MagFrame(const float* mid, const float* up_in) {
    float up[3] = {up_in[0], up_in[1], up_in[2]}, f[3] = {0, 0, 1}, x[3];
    Normalize(up);
    // a part that goes in along the barrel (a shell, a rocket, a grenade): its front is the mesh's top instead (the
    // barrel's way would leave no front square to it, and the frame flat)
    if (std::fabs(up[2]) > 0.9f) f[1] = 1, f[2] = 0;
    float d = f[2] * up[2] + f[1] * up[1] + f[0] * up[0];
    for (int i = 0; i < 3; i++) f[i] -= up[i] * d;
    Normalize(f);
    Cross(up, f, x);
    return Frame3(x, up, f, mid);
}

constexpr float kRockIn = 15 * 3.14159265f / 180;  // a magazine going in, at its farthest still lined up

// the off hand's magazine in C: its middle, up (the fist's axis, out past the thumb) and front (forward, square to
// it). The same as vr_reload.cpp's HeldMagOf, from HandPose (so dev_fakehands holds one too)
float VrPinchIn() { return kPinchIn; }
float VrShellLean() { return kShellLean; }
// any thread: a pinched shell's place (the left controller's axes from its grip), while one's pinched
bool VrPinchAt(float* p) {
    if (!(VrMagInHand() && VrShellGun() && VrLauncherRoot() < 0) || !g_pinch_ok.load(std::memory_order_relaxed))
        return false;
    for (int k = 0; k < 3; k++) p[k] = g_pinch[k].load(std::memory_order_relaxed);
    return true;
}
bool VrHeldMag(float yaw, float pitch, float* mid, float* up, float* front) {
    float A[9], hp[3];
    if (!HandPose(0, A, hp)) return false;
    float fl[3] = {-A[2], -A[5], -A[8]}, ul[3] = {A[1], A[4], A[7]};
    float c = std::cos(VrRodTilt()), s = std::sin(VrRodTilt()), rl[3], frl[3];
    for (int i = 0; i < 3; i++) rl[i] = c * fl[i] + s * ul[i], frl[i] = s * fl[i] - c * ul[i];
    if (VrMagUpright())  // a rifle's magazine on the palm, upright, its front forward (vr_reload.cpp HeldMagOf)
        for (int i = 0; i < 3; i++) rl[i] = ul[i], frl[i] = fl[i];
    // the P90's magazine and the magnum's speed loader as blackVR holds them (vr_reload.cpp VrHeldMagAxes)
    float special_hold = -1;
    {
        const float xl[3] = {A[0], A[3], A[6]};
        float h = 0, out_x = 0;
        if (VrHeldMagAxes(fl, ul, xl, rl, frl, h, out_x)) {
            for (int i = 0; i < 3; i++) hp[i] += xl[i] * out_x;
            special_hold = h;
        }
    }
    float pinch[3];
    const bool pinched = VrPinchAt(pinch);
    if (pinched) {  // a shell: up out of the pinch, its brass in it, leaning toward the gun (vr_reload.cpp HeldMagOf)
        // (its length is its up: vr_reload.cpp HeldMagOf)
        float lc = std::cos(kShellLean), ls = std::sin(kShellLean);
        for (int i = 0; i < 3; i++)
            rl[i] = lc * ul[i] + ls * fl[i], frl[i] = ls * ul[i] - lc * fl[i],
            hp[i] += A[i * 3] * pinch[0] + A[i * 3 + 1] * pinch[1] + A[i * 3 + 2] * pinch[2];
    }
    float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    float U[9] = {cy, sy * sp, sy * cp, 0, cp, -sp, -sy, cy * sp, cy * cp};
    hp[1] += xr::kEyeRaise + VrViewLift();
    float hold = pinched ? kPinchIn : special_hold >= 0 ? special_hold : VrMagHold();
    for (int i = 0; i < 3; i++) {
        up[i] = U[i] * rl[0] + U[3 + i] * rl[1] + U[6 + i] * rl[2];
        front[i] = U[i] * frl[0] + U[3 + i] * frl[1] + U[6 + i] * frl[2];
        mid[i] = U[i] * hp[0] + U[3 + i] * hp[1] + U[6 + i] * hp[2];
    }
    for (int i = 0; i < 3; i++) mid[i] += up[i] * hold;
    return true;
}

// the magazine in the off hand, mesh → C: upright in the fist (its up along the fist's axis, its top out past the
// thumb, its front forward), fingers round it (vr_reload.cpp HeldMagOf)
Aff HandMag(float yaw, float pitch, const Aff& rest) {
    float mid[3], up[3], front[3], x[3];
    if (!VrHeldMag(yaw, pitch, mid, up, front)) return rest;
    Cross(up, front, x);
    float pinch[3];
    const bool shell = VrPinchAt(pinch) && g_held_mid_ok;  // a pinched shell: its own middle on the pinch
    return Compose(Frame3(x, up, front, mid), Inverse(MagFrame(shell ? g_held_mid_m : g_mag_mid_m, g_mag_up_m)));
}

// a magazine out of the gun (dropped, knocked, thrown): it falls in the world (so it stays where it fell as the
// player moves), turning to lie flat as it lands on the floor under the player. Each is copied once from its gun's
// draw (vulkan.cpp: its triangles, vertices and texture) and then drawn in any gun's draw, so it stays through a
// weapon switch, till every player is kDropGone from it (user 2026-12-02), or the level ends
struct Drop {
    uint32_t id = 0;
    std::string code;  // its gun
    int rows[8];       // the bones its triangles are on (the magazine, its rounds, a speed loader's six)
    int nrows = 0;
    std::chrono::steady_clock::time_point at;  // when it left
    bool captured = false;
    Aff w0;           // mesh → world as it left
    float v[3];       // world, m/s
    float land;       // seconds to the floor
    float axis[3];    // world: the turn that lays it flat
    float angle;
    float mid_w0[3];  // its middle as it left (world)
    float rest[3];    // where it lies (world)
    bool landed = false;  // its landing heard
    int rounds = 1;   // the rounds it holds (an AK's: its rounds drawn only if some)
};
std::vector<Drop> g_drops;  // render thread
uint32_t g_drop_ids = 0;
constexpr size_t kDropsKept = 12;  // the oldest goes past this many
constexpr float kDropGone = 15;    // m
// the partner's feet for the drops' distance (coop's state is the game thread's): sampled there (VrReticleTick)
std::mutex g_partner_lock;
bool g_partner_ok = false;
float g_partner_feet[3];

// game thread: a hand's grip point and its velocity in the game's world (metres, m/s), for a throw (vr_grenade.cpp)
bool VrHandWorld(int hand, float* pos, float* vel) {
    float yaw, pitch, AC[9], hc[3], head[3];
    xr::Hand h[2];
    CamSnap cam;
    {
        std::lock_guard lock(g_cam_lock);
        cam = g_cam;
    }
    if (!cam.ok) return false;
    if (!VrLookAngles(yaw, pitch) || !xr::Hands(h[0], h[1], head) || !h[hand].ok ||
        !HandInCamera(yaw, pitch, hand, AC, hc, false)) {
        // dev_throw with the controllers asleep on the desk: from half a metre ahead of the eyes, 8 m/s on and up
        if (!DevFile("dev_throw")) return false;
        // (its content a speed, m/s, to try harder throws: 8 when empty)
        static const float speed = [] {
            std::ifstream f(app::ExeDir() / "dev_throw");
            float s = 0;
            f >> s;
            return s > 0 ? s : 8.0f;
        }();
        const float at[3] = {0, 0, -0.5f}, v[3] = {0, speed * 0.25f, -speed};
        Aff c2w = CamToWorld(cam);
        Apply(c2w, at, pos);
        RotOf(c2w, v, vel);
        return true;
    }
    // the velocity into C as the hand's place is (the head's yaw and pitch the camera was built from)
    float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    float U[9] = {cy, sy * sp, sy * cp, 0, cp, -sp, -sy, cy * sp, cy * cp}, vc[3];
    for (int i = 0; i < 3; i++) vc[i] = U[i] * h[hand].vel[0] + U[3 + i] * h[hand].vel[1] + U[6 + i] * h[hand].vel[2];
    Aff c2w = CamToWorld(cam);
    Apply(c2w, hc, pos);
    RotOf(c2w, vc, vel);
    return true;
}

// game thread: a real hand's grip point and its controller's pointing way (-z) and top (+y) in the game's world, for
// the co-op partner's body (coop.cpp kVrBody); false without tracked hands (no dev stand-in)
bool VrHandFrameWorld(int hand, float* pos, float* fwd, float* up) {
    float yaw, pitch, AC[9], hc[3], head[3];
    xr::Hand h[2];
    CamSnap cam;
    {
        std::lock_guard lock(g_cam_lock);
        cam = g_cam;
    }
    if (!cam.ok || !VrLookAngles(yaw, pitch) || !xr::Hands(h[0], h[1], head) || !h[hand].ok ||
        !HandInCamera(yaw, pitch, hand, AC, hc, false))
        return false;
    Aff c2w = CamToWorld(cam);
    const float f[3] = {-AC[2], -AC[5], -AC[8]}, u[3] = {AC[1], AC[4], AC[7]};
    Apply(c2w, hc, pos);
    RotOf(c2w, f, fwd);
    RotOf(c2w, u, up);
    return true;
}

// game thread: a real hand's grip point and its controller's right (+x), top (+y) and pointing way (-z) in the game's
// world (the spent cases' port, hooks.cpp ShellEject); false without a tracked hand
bool VrHandAxesWorld(int hand, float* pos, float* right, float* up, float* fwd) {
    float yaw, pitch, AC[9], hc[3];
    CamSnap cam;
    {
        std::lock_guard lock(g_cam_lock);
        cam = g_cam;
    }
    // (HandInCamera has the hand's pose, dev_fakehands' too)
    if (!cam.ok || !VrLookAngles(yaw, pitch) || !HandInCamera(yaw, pitch, hand, AC, hc, false)) return false;
    Aff c2w = CamToWorld(cam);
    const float r[3] = {AC[0], AC[3], AC[6]}, u[3] = {AC[1], AC[4], AC[7]}, f[3] = {-AC[2], -AC[5], -AC[8]};
    Apply(c2w, hc, pos);
    RotOf(c2w, r, right);
    RotOf(c2w, u, up);
    RotOf(c2w, f, fwd);
    return true;
}

// a point of the game's world in local space (the inverse of VrHandWorld's way: world -> C -> local), for things
// drawn in the room that sit in the world (the silencer on the ground); any thread
bool VrWorldToLocal(const float* w, float* local) {
    float yaw, pitch;
    CamSnap cam;
    {
        std::lock_guard lock(g_cam_lock);
        cam = g_cam;
    }
    if (!cam.ok || !VrLookAngles(yaw, pitch)) return false;
    Aff c2w = CamToWorld(cam);
    float d[3] = {w[0] - c2w.m[3], w[1] - c2w.m[7], w[2] - c2w.m[11]}, c[3];
    for (int j = 0; j < 3; j++) c[j] = c2w.m[0 * 4 + j] * d[0] + c2w.m[1 * 4 + j] * d[1] + c2w.m[2 * 4 + j] * d[2];
    float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    float U[9] = {cy, sy * sp, sy * cp, 0, cp, -sp, -sy, cy * sp, cy * cp};
    for (int i = 0; i < 3; i++) local[i] = U[i * 3] * c[0] + U[i * 3 + 1] * c[1] + U[i * 3 + 2] * c[2];
    local[1] -= xr::kEyeRaise + VrViewLift();
    return true;
}

// a point in local space in the game's world (VrWorldToLocal backwards: local -> C -> world); any thread
bool VrLocalToWorld(const float* local, float* w) {
    float yaw, pitch;
    CamSnap cam;
    {
        std::lock_guard lock(g_cam_lock);
        cam = g_cam;
    }
    if (!cam.ok || !VrLookAngles(yaw, pitch)) return false;
    Aff c2w = CamToWorld(cam);
    float l[3] = {local[0], local[1] + xr::kEyeRaise + VrViewLift(), local[2]}, c[3];
    float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    float U[9] = {cy, sy * sp, sy * cp, 0, cp, -sp, -sy, cy * sp, cy * cp};
    for (int j = 0; j < 3; j++) c[j] = U[0 * 3 + j] * l[0] + U[1 * 3 + j] * l[1] + U[2 * 3 + j] * l[2];
    for (int i = 0; i < 3; i++)
        w[i] = c2w.m[i * 4 + 0] * c[0] + c2w.m[i * 4 + 1] * c[1] + c2w.m[i * 4 + 2] * c[2];
    w[0] += c2w.m[3], w[1] += c2w.m[7], w[2] += c2w.m[11];
    return true;
}

// the player in the game's world: the eye, its forward, the floor under it; any thread
bool VrPlayerWorld(float* eye, float* fwd, float* floor_y) {
    std::lock_guard lock(g_cam_lock);
    if (!g_cam.ok) return false;
    std::memcpy(eye, g_cam.rows[3], 12);
    std::memcpy(fwd, g_cam.rows[2], 12);
    *floor_y = g_cam.feet;
    return true;
}

void StartDrop(const Aff& from_c, const float* v_c, int bone, int bullets) {
    CamSnap cam;
    {
        std::lock_guard lock(g_cam_lock);
        cam = g_cam;
    }
    if (!cam.ok) {
        LOGR("vr reload: magazine dropped, no camera yet");
        return;
    }
    Aff c2w = CamToWorld(cam);
    Drop d;
    d.id = ++g_drop_ids;
    d.code = HeldGunCode();
    d.rounds = VrMagFromHand() ? VrHandMagRounds() : VrDropRounds();
    d.at = std::chrono::steady_clock::now();
    d.rows[d.nrows++] = bone;
    if (bullets >= 0) d.rows[d.nrows++] = bullets;
    if (VrRevolver())  // the speed loader's six rounds go with it
        for (int k = 12; k <= 27 && d.nrows < 8; k += 3) d.rows[d.nrows++] = k;
    d.w0 = Compose(c2w, from_c);
    float vr[3];
    RotOf(c2w, v_c, vr);
    std::memcpy(d.v, vr, 12);
    Apply(d.w0, g_mag_mid_m, d.mid_w0);
    float up[3];
    RotOf(d.w0, g_mag_up_m, up);
    Normalize(up);
    // y(t) = y0 + vy t - 4.9 t^2 = the floor (plus its half thickness)
    float h = d.mid_w0[1] - (cam.feet + 0.015f);
    d.land = h > 0 ? (d.v[1] + std::sqrt(d.v[1] * d.v[1] + 19.6f * h)) / 9.8f : 0.0f;
    float Y[3] = {0, 1, 0};
    Cross(up, Y, d.axis);
    float al = std::sqrt(d.axis[0] * d.axis[0] + d.axis[1] * d.axis[1] + d.axis[2] * d.axis[2]);
    if (al > 1e-4f) {
        for (float& x : d.axis) x /= al;
        d.angle = -std::asin(std::clamp(up[1], -1.0f, 1.0f));
    } else {
        d.axis[0] = 1, d.axis[1] = 0, d.axis[2] = 0;
        d.angle = 1.5707963f;
    }
    for (int i = 0; i < 3; i++) d.rest[i] = d.mid_w0[i] + d.v[i] * d.land - (i == 1 ? 4.9f * d.land * d.land : 0);
    g_drops.push_back(d);
    if (g_drops.size() > kDropsKept) g_drops.erase(g_drops.begin());
    LOGR("vr reload: magazine %u (%s) dropped from %.2f %.2f %.2f (world), feet %.2f, lands in %.2f s (%zu lying)", d.id,
         d.code.c_str(), d.mid_w0[0], d.mid_w0[1], d.mid_w0[2], cam.feet, d.land, g_drops.size());
}

// mesh → world of a dropped magazine now: falling, turning flat as it lands, then lying there
Aff DropWorld(const Drop& d) {
    float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - d.at).count();
    float tf = std::min(t, d.land), k = d.land > 0 ? tf / d.land : 1.0f;
    float R[9], to[3];
    AxisAngle(d.axis, d.angle * k, R);
    for (int i = 0; i < 3; i++) to[i] = d.mid_w0[i] + d.v[i] * tf - (i == 1 ? 4.9f * tf * tf : 0);
    return Compose(Pivot(R, d.mid_w0, to), d.w0);
}

// render thread, a gun list draw (the gun's, and the arms', which draw the magazine too): the magazine bone
// (vr_reload.cpp) in the gun, in the off hand (sliding into the well once lined up with it), or out (falling or
// thrown, then gone); the slide held back. The well and its axis go back to the reload. vb..base: the draw's
// vertices and indices, to measure the magazine by
// the magazine's bone set to b, and the rounds on its top (a bone of their own: -1 none) with it
// (the AK's rounds sit 1.4-2.6 cm over its magazine's lips in the mesh, hidden by the receiver in the gun: out of
// it they floated over the top, user 2026-11-26; sunk 2 cm down the magazine's axis there; 2 inches more, user
// 2026-11-27)
// (user 2026-12-08: out of the gun the rounds seen right on the magazine's top, not sunk out of sight: 0.012 sits the
// mesh's rounds, 1.4 cm over the lips, just into them; was 0.071, 2 inches down)
constexpr float kAkRoundsSink = 0.025f;  // (half an inch more, user 2026-12-08: into the top of the magazine; was 0.012)
float RoundsSink() { return HeldGunCode().rfind("AK", 0) == 0 ? kAkRoundsSink : 0.0f; }
void SetMag(float (*c)[4], int bone, int bullets, const Aff& b) {
    SetBone(c, bone, b);
    if (bullets < 0) return;
    float sink = RoundsSink();
    if (sink <= 0) {
        SetBone(c, bullets, b);
        return;
    }
    float up[3] = {g_mag_up_m[0], g_mag_up_m[1], g_mag_up_m[2]};
    Normalize(up);
    Aff down = kIdentityAff;
    for (int i = 0; i < 3; i++) down.m[i * 4 + 3] = -up[i] * sink;
    SetBone(c, bullets, Compose(b, down));
}

// the magazines' shapes measured in the held gun's draws, by bone (render thread)
std::map<int, MagShape> g_shapes;
// render thread: another gun in hand (its parts differ): guns share bone numbers (AK and WA2000 81, pistol and Uzi
// 114), so the last one's measured shapes go, and its dropped magazine (drawn from the held gun's mesh) with them
void NoteGun(int bone, int slide, float travel, const float* mid, const float* up, float top, float bottom,
             int bullets) {
    static float last[13] = {};
    float now[13] = {float(bone), float(slide), travel, mid[0], mid[1], mid[2], up[0], up[1], up[2], top, bottom,
                     float(bullets), 1};
    if (std::memcmp(now, last, sizeof now) == 0) return;
    std::memcpy(last, now, sizeof now);
    g_shapes.clear();
}

// ---- stocks: the viewmodels of the M16 (and its M203 and silver ones) and the M249 end at the receiver, a first
// person gun never showing its stock; in vr it's in view, so one is added: the M16 a carbine's 6-position stock on
// its buffer tube, the M249 its para stock (vr_stocks.h, modelled by tools/stocks.py and tools/m249stock.py), real
// size in the gun's mesh, on its root bone, with a texture of its own painted from the gun's (VrStockBake). Drawn as a second draw of the
// gun's, both windings (the gun draw's culling either way; vulkan.cpp turns it into a strip when the gun's is one)
struct StockMesh {
    std::vector<uint8_t> verts;  // 36 bytes each, as the gun's: position, weights, bones, normal, uv
    std::vector<uint16_t> idx;
};
uint32_t PackNormal(const float* n) {
    auto q = [](float v, int bits) {
        int m = (1 << (bits - 1)) - 1;
        return uint32_t(int(std::lround(std::clamp(v, -1.0f, 1.0f) * m))) & ((1u << bits) - 1);
    };
    return q(n[0], 11) | q(n[1], 11) << 11 | q(n[2], 10) << 22;
}
StockMesh MakeStock(const float* pos, const float* nrm, const float* uvs, size_t nverts, const uint16_t* idx,
                    size_t nidx, int bone) {
    StockMesh m;
    m.verts.resize(nverts * 36);
    for (size_t i = 0; i < nverts; i++) {
        uint8_t* b = &m.verts[i * 36];
        std::memcpy(b, pos + i * 3, 12);
        b[12] = 255;
        int16_t ix[4] = {int16_t(bone), 0, 0, 0};
        std::memcpy(b + 16, ix, 8);
        uint32_t pn = PackNormal(nrm + i * 3);
        std::memcpy(b + 24, &pn, 4);
        std::memcpy(b + 28, uvs + i * 2, 8);
    }
    m.idx.assign(idx, idx + nidx);
    for (size_t i = 0; i + 2 < nidx; i += 3) m.idx.insert(m.idx.end(), {idx[i], idx[i + 2], idx[i + 1]});
    return m;
}
// as MakeStock, each triangle on its own bone (tools/stocks.py's atlas: three vertices a triangle, in order)
StockMesh MakeParts(const float* pos, const float* nrm, const float* uvs, size_t nverts, const uint16_t* idx,
                    size_t nidx, const uint8_t* tri_bone) {
    StockMesh m = MakeStock(pos, nrm, uvs, nverts, idx, nidx, 0);
    for (size_t i = 0; i < nverts; i++) {
        int16_t b = tri_bone[i / 3];
        std::memcpy(&m.verts[i * 36 + 16], &b, 2);
    }
    return m;
}
// the SPAS 12's shell: its own is a mesh of its own the game draws only in its reload (which no longer runs), so
// one of ours on its shell bone (114), the same size and place (z 0.129..0.177, round y -0.054, 7.5 mm): a brass
// base 13 mm long and the hull, textured where the game's shell is in the gun's texture (u 0.947..1.0 round it; the
// hull v -0.067 at its base to -0.225 at its tip, the brass v -0.001..-0.067)
StockMesh MakeSpasShell() {
    constexpr int kSides = 16;
    constexpr float kY = -0.054f, kR = 0.0075f, kRb = 0.0079f, kZ0 = 0.129f, kZb = 0.142f, kZ1 = 0.177f;
    std::vector<float> pos, nrm, uv;
    std::vector<uint16_t> idx;
    auto vert = [&](float x, float y, float z, float nx, float ny, float nz, float u, float v) {
        pos.insert(pos.end(), {x, y, z});
        nrm.insert(nrm.end(), {nx, ny, nz});
        uv.insert(uv.end(), {u, v});
        return uint16_t(pos.size() / 3 - 1);
    };
    // the sides: rings at the base, the brass's end (both radii), the tip
    const float zs[4] = {kZ0, kZb, kZb, kZ1}, rs[4] = {kRb, kRb, kR, kR}, vs[4] = {-0.001f, -0.067f, -0.067f, -0.225f};
    for (int seg = 0; seg < 3; seg += 2) {
        uint16_t base = uint16_t(pos.size() / 3);
        for (int r = 0; r < 2; r++)
            for (int k = 0; k <= kSides; k++) {
                float a = 2 * 3.14159265f * k / kSides, c = std::cos(a), sn = std::sin(a);
                float t = float(k) / kSides, u = 0.947f + 0.053f * (t < 0.5f ? 2 * t : 2 - 2 * t);
                int i = seg + r;
                vert(rs[i] * c, kY + rs[i] * sn, zs[i], c, sn, 0, u, vs[i]);
            }
        for (int k = 0; k < kSides; k++) {
            uint16_t a0 = uint16_t(base + k), a1 = uint16_t(a0 + 1), b0 = uint16_t(base + kSides + 1 + k),
                     b1 = uint16_t(b0 + 1);
            idx.insert(idx.end(), {a0, b0, a1, a1, b0, b1});
        }
    }
    // the brass's step, and the two ends
    auto disc = [&](float z, float r0, float r1, float nz, float u, float v) {
        uint16_t base = uint16_t(pos.size() / 3);
        for (int k = 0; k <= kSides; k++) {
            float a = 2 * 3.14159265f * k / kSides, c = std::cos(a), sn = std::sin(a);
            vert(r0 * c, kY + r0 * sn, z, 0, 0, nz, u, v);
            vert(r1 * c, kY + r1 * sn, z, 0, 0, nz, u, v);
        }
        for (int k = 0; k < kSides; k++) {
            uint16_t a0 = uint16_t(base + 2 * k), a1 = uint16_t(a0 + 1), b0 = uint16_t(a0 + 2), b1 = uint16_t(a0 + 3);
            idx.insert(idx.end(), {a0, b0, a1, a1, b0, b1});
        }
    };
    disc(kZb, kR, kRb, 1, 0.975f, -0.03f);
    disc(kZ0, 0, kRb, -1, 0.975f, -0.03f);
    disc(kZ1, 0, kR, 1, 0.975f, -0.225f);
    return MakeStock(pos.data(), nrm.data(), uv.data(), pos.size() / 3, idx.data(), idx.size(), 114);
}
// the M203's 40 mm grenade (the game has none: its GrenadeShell bone 96 has no mesh): an M433 HEDP as the user's
// photo has it, 40 mm across (its sides measured at 0.164 mm a pixel): the rim (dark green, 7.4 mm, chamfered),
// the case (olive, to 60 mm), a dark joint, the projectile's silver body (61..93 mm), the gold ogive (a dome 28 mm
// high) and the fuze's pin; 121.5 mm long. On its bone,
// seated in the barrel's back from z 0.200 round y 0.0055, its tip forward. Painted (PaintM433) in a strip of its own
// below the stock's atlas: u round it (half the atlas's width), v from its base up
constexpr float kM433Len = 0.1215f, kM433Z0 = 0.200f;
constexpr int kM203CaseBone = 126;  // the spent case's (the BNS's skeleton ends at TopLead 102)
// our M203 round's own bone: the game's GrenadeShell (96) carries its own grenade, 131 vertices whose rest is 24 cm
// under the gun (log 2026-12-06: "magazine bone 96 of mesh 6966: 131 vertices, middle 0.001 -0.239 0.029"), drawn
// there whenever 96 was put in the barrel for ours (user: a round under the gun while the M203's loaded). Ours takes
// 96's pose on 123; 96 is hidden (M203Bones)
constexpr int kM203RoundBone = 123;
std::atomic<int64_t> g_case_out_ms{0};  // when the m203's tube opened on a fired round
constexpr uint32_t kM433TexW = 512, kM433TexH = 512;  // texels: round it, along it
StockMesh MakeM203Grenade(float u_span, float v0, float v1, float z0 = kM433Z0, float kY = 0.0055f, int bone = 96,
                          bool case_only = false) {
    constexpr int kSides = 24;
    // the profile from the rim's back to the fuze's pin, millimetres: along it, radius
    std::vector<float> zs = {0, 0.8f, 6.6f, 7.4f, 7.4f, 60.0f, 60.0f, 61.0f, 61.0f, 93.0f, 93.0f};
    std::vector<float> rs = {20.3f, 20.8f, 20.8f, 20.2f, 20.0f, 20.0f, 19.2f, 19.2f, 19.6f, 19.6f, 19.4f};
    if (case_only) {
        // the fired round's case alone (user: its brass half drops out of the tube): to 60 mm, its mouth shut dark
        zs = {0, 0.8f, 6.6f, 7.4f, 7.4f, 60.0f, 60.0f};
        rs = {20.3f, 20.8f, 20.8f, 20.2f, 20.0f, 20.0f, 0};
    } else {
        // the ogive: a half ellipse 19.4 round, 28 up (its top a little flattened, as the photo's)
        for (int i = 1; i <= 10; i++) {
            float t = float(i) / 10 * 3.14159265f / 2;
            zs.push_back(93.0f + 28.0f * std::sin(t));
            rs.push_back(19.4f * std::cos(t) + (i == 10 ? 0.8f : 0.0f));
        }
        zs.insert(zs.end(), {121.0f, 121.5f, 121.5f});  // the fuze's pin
        rs.insert(rs.end(), {0.5f, 0.5f, 0});
    }
    const int rings = int(zs.size());
    std::vector<float> pos, nrm, uv;
    std::vector<uint16_t> idx;
    auto vat = [&](float z_mm) { return v0 + (v1 - v0) * z_mm / (kM433Len * 1000); };
    for (int r = 0; r < rings; r++)
        for (int k = 0; k <= kSides; k++) {
            float a = 2 * 3.14159265f * k / kSides, c = std::cos(a), sn = std::sin(a);
            // the side's normal from its neighbours' slope (a step: square to it)
            int r0 = std::max(r - 1, 0), r1 = std::min(r + 1, rings - 1);
            float dz = zs[r1] - zs[r0], dr = rs[r0] - rs[r1], l = std::max(std::hypot(dz, dr), 1e-6f);
            float nr = dz / l, nz = dr / l;
            pos.insert(pos.end(), {rs[r] / 1000 * c, kY + rs[r] / 1000 * sn, z0 + zs[r] / 1000});
            nrm.insert(nrm.end(), {nr * c, nr * sn, nz});
            uv.insert(uv.end(), {u_span * k / kSides, vat(zs[r])});
        }
    for (int r = 0; r + 1 < rings; r++)
        for (int k = 0; k < kSides; k++) {
            uint16_t a0 = uint16_t(r * (kSides + 1) + k), a1 = uint16_t(a0 + 1), b0 = uint16_t(a0 + kSides + 1),
                     b1 = uint16_t(b0 + 1);
            idx.insert(idx.end(), {a0, b0, a1, a1, b0, b1});
        }
    // the rim's back: a disc
    uint16_t mid = uint16_t(pos.size() / 3);
    pos.insert(pos.end(), {0, kY, z0});
    nrm.insert(nrm.end(), {0, 0, -1});
    uv.insert(uv.end(), {u_span * 0.5f, vat(0.3f)});
    for (int k = 0; k < kSides; k++) idx.insert(idx.end(), {mid, uint16_t(k + 1), uint16_t(k)});
    return MakeStock(pos.data(), nrm.data(), uv.data(), pos.size() / 3, idx.data(), idx.size(), bone);
}
// the letters painted on our models: 5 x 7, each row's 5 bits left to right (only the ones they carry)
const std::map<char, std::array<uint8_t, 7>>& Font5x7() {
    static const std::map<char, std::array<uint8_t, 7>> kFont = {
        {'A', {14, 17, 17, 31, 17, 17, 17}}, {'B', {30, 17, 17, 30, 17, 17, 30}}, {'C', {14, 17, 16, 16, 16, 17, 14}},
        {'D', {30, 17, 17, 17, 17, 17, 30}}, {'E', {31, 16, 16, 30, 16, 16, 31}}, {'F', {31, 16, 16, 30, 16, 16, 16}},
        {'G', {14, 17, 16, 23, 17, 17, 15}}, {'H', {17, 17, 17, 31, 17, 17, 17}}, {'I', {14, 4, 4, 4, 4, 4, 14}},
        {'J', {7, 2, 2, 2, 2, 18, 12}},      {'L', {16, 16, 16, 16, 16, 16, 31}}, {'M', {17, 27, 21, 21, 17, 17, 17}},
        {'O', {14, 17, 17, 17, 17, 17, 14}}, {'P', {30, 17, 17, 30, 16, 16, 16}}, {'R', {30, 17, 17, 30, 20, 18, 17}},
        {'S', {15, 16, 16, 14, 1, 1, 30}},   {'T', {31, 4, 4, 4, 4, 4, 4}},       {'U', {17, 17, 17, 17, 17, 17, 14}},
        {'W', {17, 17, 17, 21, 21, 21, 10}}, {'Z', {31, 1, 2, 4, 8, 16, 31}},     {'0', {14, 17, 19, 21, 25, 17, 14}},
        {'1', {4, 12, 4, 4, 4, 4, 14}},      {'2', {14, 17, 1, 2, 4, 8, 31}},     {'3', {31, 2, 4, 2, 1, 17, 14}},
        {'4', {2, 6, 10, 18, 31, 2, 2}},     {'5', {31, 16, 30, 1, 1, 17, 14}},   {',', {0, 0, 0, 0, 12, 4, 8}},
        {'-', {0, 0, 0, 31, 0, 0, 0}},       {' ', {0, 0, 0, 0, 0, 0, 0}},
        {'N', {17, 25, 21, 19, 17, 17, 17}}, {'Y', {17, 17, 10, 4, 4, 4, 4}}};
    return kFont;
}
// its paint, BGRA, into the rows from y0 (kM433TexH of them: row 0 the rim's back) of an image ow wide (the first
// kM433TexW columns round it): the colours of the photo's, and its printing (5 x 7 letters)
void PaintM433(uint8_t* out, uint32_t ow, uint32_t y0) {
    struct Rgb {
        float r, g, b;
    };
    const Rgb kRim{38, 44, 34}, kCase{58, 66, 50}, kSilver{196, 199, 203}, kGroove{120, 122, 126},
        kGold{196, 152, 44}, kInk{18, 18, 18}, kEmboss{40, 46, 35};
    const float px_mm = kM433TexH / (kM433Len * 1000);
    auto put = [&](int x, int y, Rgb c) {
        if (y < 0 || y >= int(kM433TexH)) return;
        x = ((x % int(kM433TexW)) + int(kM433TexW)) % int(kM433TexW);
        uint8_t* o = out + (size_t(y0 + uint32_t(y)) * ow + uint32_t(x)) * 4;
        o[0] = uint8_t(std::clamp(c.b, 0.0f, 255.0f));
        o[1] = uint8_t(std::clamp(c.g, 0.0f, 255.0f));
        o[2] = uint8_t(std::clamp(c.r, 0.0f, 255.0f));
        o[3] = 255;
    };
    for (int y = 0; y < int(kM433TexH); y++) {
        float z = (y + 0.5f) / px_mm;
        Rgb c = z < 7.4f ? kRim : z < 60 ? kCase : z < 61 ? kGroove : z < 93 ? kSilver : kGold;
        // a little of the metal's sheen and grain along it (the light does the rest)
        for (int x = 0; x < int(kM433TexW); x++) {
            float n = float((x * 7919 + y * 104729) % 97) / 97.0f - 0.5f;
            float g = z < 60 ? 3 : 6;
            put(x, y, {c.r + n * g, c.g + n * g, c.b + n * g});
        }
    }
    const auto& kFont = Font5x7();
    // a line centred round the front (u 0: the mesh's +x, the side the player sees), its letters' tops toward the
    // nose; dot: texels a dot, at mm up its baseline
    auto line = [&](const char* text, float mm, int dot, Rgb ink) {
        int n = int(std::strlen(text)), w = n * 6 * dot - dot;
        int x0 = -w / 2, ybase = int(mm * px_mm);
        for (int i = 0; i < n; i++) {
            auto g = kFont.find(text[i]);
            if (g == kFont.end()) continue;
            for (int row = 0; row < 7; row++)
                for (int col = 0; col < 5; col++)
                    if (g->second[row] >> (4 - col) & 1)
                        for (int dy = 0; dy < dot; dy++)
                            for (int dx = 0; dx < dot; dx++)
                                put(x0 + (i * 6 + col) * dot + dx, ybase + (6 - row) * dot + dy, ink);
        }
    };
    // (baselines from the photo's front, against the nearest band's edge there: the camera looks down on them)
    line("FUZE, PIBD, M550", 97.6f, 2, kInk);
    line("LOT 2213425", 93.9f, 2, kInk);
    line("PROJ  40MM", 73.3f, 3, kInk);
    line("M433  HEDP", 64.3f, 3, kInk);
    line("CTG40MM HEDP", 28.7f, 2, kEmboss);
    line("AMMLOT GA-WS-14-1", 24.1f, 2, kEmboss);
}
// the hand grenade (user's photos: an M67; its "INERT" left off, user): its body a ball 64 mm across, the fuze's body on top, the spoon
// down its side (mesh +x), the ring pin on the other side. Ours, drawn in the right hand while one's held (the gun's
// extra mesh on bone 3, "Extra", which the guns' own meshes don't use), with its own texture (PaintM67): the body
// round its left 384 columns, the metal parts' colours at u 0.875 (v: fuze 1/8, spoon 3/8, ring 5/8)
constexpr int kM67Bone = 3;
constexpr uint32_t kM67TexW = 512, kM67TexH = 256;
// drawn bigger than the real 64 mm (user 2026-12-08, a photo of one in a hand: it fills the palm, ours looked small in
// the game's bigger hand)
constexpr float kM67Scale = 1.2f;  // (1.3 was 8% too big, user)
StockMesh MakeM67() {
    std::vector<float> pos, nrm, uv;
    std::vector<uint16_t> idx;
    auto vert = [&](float x, float y, float z, float nx, float ny, float nz, float u, float v) {
        pos.insert(pos.end(), {x * kM67Scale / 1000, y * kM67Scale / 1000, z * kM67Scale / 1000});
        nrm.insert(nrm.end(), {nx, ny, nz});
        uv.insert(uv.end(), {u, v});
        return uint16_t(pos.size() / 3 - 1);
    };
    auto grid = [&](uint16_t first, int rows, int cols) {  // (rows + 1) x (cols + 1) vertices
        for (int r = 0; r < rows; r++)
            for (int k = 0; k < cols; k++) {
                uint16_t a0 = uint16_t(first + r * (cols + 1) + k), a1 = uint16_t(a0 + 1),
                         b0 = uint16_t(a0 + cols + 1), b1 = uint16_t(b0 + 1);
                idx.insert(idx.end(), {a0, b0, a1, a1, b0, b1});
            }
    };
    constexpr float kPi = 3.14159265f, kR = 32;
    constexpr float kBodyU = 384.0f / kM67TexW;
    // the body: a ball, open at the top under the fuze (latitudes -90..72 degrees)
    {
        constexpr int kLat = 18, kLon = 32;
        uint16_t first = uint16_t(pos.size() / 3);
        for (int i = 0; i <= kLat; i++) {
            float lat = (-90 + 162.0f * i / kLat) * kPi / 180;
            for (int k = 0; k <= kLon; k++) {
                float lon = 2 * kPi * k / kLon;
                float nx = std::cos(lat) * std::cos(lon), ny = std::sin(lat), nz = std::cos(lat) * std::sin(lon);
                vert(kR * nx, kR * ny, kR * nz, nx, ny, nz, kBodyU * k / kLon, float(i) / kLat);
            }
        }
        grid(first, kLat, kLon);
    }
    // the fuze's body: a cylinder r 10 from inside the ball to 50 mm up, and its top
    const float fu = 0.875f, fv = 1.0f / 8, su = 0.875f, sv = 3.0f / 8, ru = 0.875f, rv = 5.0f / 8;
    {
        constexpr int kSides = 16;
        uint16_t first = uint16_t(pos.size() / 3);
        for (float y : {28.0f, 50.0f})
            for (int k = 0; k <= kSides; k++) {
                float a = 2 * kPi * k / kSides;
                vert(10 * std::cos(a), y, 10 * std::sin(a), std::cos(a), 0, std::sin(a), fu, fv);
            }
        grid(first, 1, kSides);
        uint16_t mid = vert(0, 50, 0, 0, 1, 0, fu, fv);
        uint16_t ring = uint16_t(pos.size() / 3);
        for (int k = 0; k <= kSides; k++) {
            float a = 2 * kPi * k / kSides;
            vert(10 * std::cos(a), 50, 10 * std::sin(a), 0, 1, 0, fu, fv);
        }
        for (int k = 0; k < kSides; k++) idx.insert(idx.end(), {mid, uint16_t(ring + k + 1), uint16_t(ring + k)});
    }
    // the spoon: a strip 14 mm wide over the fuze's top, out and down the ball's side (+x) to 45 degrees under its
    // middle, 1.5 mm off the ball
    {
        std::vector<std::array<float, 2>> path = {{-6, 52}, {8, 52}, {14, 49}, {18, 44}};
        for (int i = 0; i <= 10; i++) {
            float t = (55 - 100.0f * i / 10) * kPi / 180;
            path.push_back({33.5f * std::cos(t), 33.5f * std::sin(t)});
        }
        uint16_t first = uint16_t(pos.size() / 3);
        for (size_t i = 0; i < path.size(); i++) {
            size_t i0 = i ? i - 1 : 0, i1 = std::min(i + 1, path.size() - 1);
            float tx = path[i1][0] - path[i0][0], ty = path[i1][1] - path[i0][1], l = std::max(std::hypot(tx, ty), 1e-6f);
            float nx = ty / l, ny = -tx / l;  // out from the ball
            if (nx * path[i][0] + ny * (path[i][1]) < 0) nx = -nx, ny = -ny;
            for (float z : {-7.0f, 7.0f}) vert(path[i][0], path[i][1], z, nx, ny, 0, su, sv);
        }
        grid(first, int(path.size()) - 1, 1);
    }
    // the ring pin: a ring 26 mm across of 3 mm wire on the fuze's other side, upright
    {
        constexpr int kMajor = 20, kMinor = 6;
        const float cx = -20, cy = 44, rm = 13, rw = 1.6f;
        uint16_t first = uint16_t(pos.size() / 3);
        for (int i = 0; i <= kMajor; i++) {
            float a = 2 * kPi * i / kMajor;
            for (int k = 0; k <= kMinor; k++) {
                float b = 2 * kPi * k / kMinor;
                float nx = std::cos(b) * std::cos(a), ny = std::cos(b) * std::sin(a), nz = std::sin(b);
                vert(cx + (rm + rw * std::cos(b)) * std::cos(a), cy + (rm + rw * std::cos(b)) * std::sin(a), rw * nz, nx,
                     ny, nz, ru, rv);
            }
        }
        grid(first, kMajor, kMinor);
    }
    return MakeStock(pos.data(), nrm.data(), uv.data(), pos.size() / 3, idx.data(), idx.size(), kM67Bone);
}
// its texture, BGRA (the photo's colours): the body olive with its yellow printing (no "INERT": user) (its lines centred on the
// side facing the player, mesh -z: away from the spoon), the metal parts' patches
void PaintM67(std::vector<uint8_t>& out) {
    out.assign(size_t(kM67TexW) * kM67TexH * 4, 255);
    auto put = [&](int x, int y, int r, int g, int b) {
        if (y < 0 || y >= int(kM67TexH)) return;
        x = ((x % 384) + 384) % 384;  // round the body
        uint8_t* o = &out[(size_t(y) * kM67TexW + uint32_t(x)) * 4];
        o[0] = uint8_t(std::clamp(b, 0, 255)), o[1] = uint8_t(std::clamp(g, 0, 255)), o[2] = uint8_t(std::clamp(r, 0, 255));
    };
    for (int y = 0; y < int(kM67TexH); y++)
        for (int x = 0; x < int(kM67TexW); x++) {
            int n = (x * 7919 + y * 104729) % 9 - 4;
            uint8_t* o = &out[(size_t(y) * kM67TexW + uint32_t(x)) * 4];
            int r = 62, g = 70, b = 50;  // olive drab
            if (x >= 384) {
                int part = y * 4 / int(kM67TexH);  // fuze, spoon, ring, (spare)
                r = part == 0 ? 78 : part == 1 ? 58 : 92, g = part == 0 ? 82 : part == 1 ? 62 : 92,
                b = part == 0 ? 70 : part == 1 ? 56 : 62;
            }
            o[0] = uint8_t(b + n), o[1] = uint8_t(g + n), o[2] = uint8_t(r + n);
            // its alpha is its shine (the guns' shader): the painted body matte, the fuze, spoon and ring metal
            // (user 2026-12-08: all of it shone like chrome at 255)
            o[3] = x < 384 ? 18 : (y * 4 / int(kM67TexH) == 0 ? 120 : 190);
        }
    const auto& font = Font5x7();
    // centred at longitude 270 degrees (mesh -z), its letters' tops toward the fuze; at latitude lat
    auto line = [&](const char* text, float lat, int dot, int r, int g, int b) {
        int n = int(std::strlen(text)), w = n * 6 * dot - dot;
        int xc = 384 * 3 / 4, ybase = int((lat + 90) / 162.0f * kM67TexH);
        for (int i = 0; i < n; i++) {
            auto f = font.find(text[i]);
            if (f == font.end()) continue;
            for (int row = 0; row < 7; row++)
                for (int col = 0; col < 5; col++)
                    if (f->second[row] >> (4 - col) & 1)
                        for (int dy = 0; dy < dot; dy++)
                            for (int dx = 0; dx < dot; dx++)
                                // (right to left in u: the body's u runs the other way round from how it's seen,
                                // the text read mirrored, user 2026-12-08)
                                put(xc + w / 2 - 1 - ((i * 6 + col) * dot + dx), ybase + (6 - row) * dot + dy, r, g, b);
        }
    };
    line("GRENADE,HAND,FRAG,DELAY", 6, 2, 205, 196, 70);
    line("COMB B IP-51-514D", -12, 2, 205, 196, 70);
}
// render thread: M67s for the grenade pickup's crate (4BP1_HGR_AMO) in place of the game's plain grey ones: two standing
// in it, where they were, and two lying on its lid, which hides those, in the crate's own metres (vulkan.cpp draws the crate without its own; user 2027-01-01)
bool VrM67Crate(const uint8_t*& verts, uint32_t& bytes, const uint16_t*& idx, uint32_t& count) {
    static const StockMesh m = [] {
        const StockMesh s = MakeM67();
        StockMesh w;
        const size_t n = s.verts.size() / 36;
        constexpr float kSize = 1.3f;  // (the crate's own are bigger than a hand's)
        // where its middle is, its spoon's way (mesh +x) and its fuze's (+y)
        struct Put { float at[3], x[3], y[3]; };
        static constexpr Put kPut[4] = {{{-0.158f, 0.082f, 0.236f}, {-0.8f, 0, 0.6f}, {0, 1, 0}},
                                        {{-0.158f, 0.082f, 0.068f}, {-0.6f, 0, -0.8f}, {0, 1, 0}},
                                        {{0.030f, 0.297f, 0.110f}, {0.25f, 0.9367f, -0.2453f}, {-0.70f, 0, -0.7141f}},
                                        {{0.060f, 0.297f, -0.085f}, {-0.2f, 0.9539f, 0.2237f}, {0.7454f, 0, 0.6666f}}};
        for (const Put& p : kPut) {
            const float z[3] = {p.x[1] * p.y[2] - p.x[2] * p.y[1], p.x[2] * p.y[0] - p.x[0] * p.y[2], p.x[0] * p.y[1] - p.x[1] * p.y[0]};
            const uint16_t first = uint16_t(w.verts.size() / 24);
            for (size_t i = 0; i < n; i++) {
                const uint8_t* b = &s.verts[i * 36];
                float v[3], q[3], o[3], k[3];
                uint32_t pn;
                std::memcpy(v, b, 12), std::memcpy(&pn, b + 24, 4);
                q[0] = float(int32_t(pn << 21) >> 21) / 1023, q[1] = float(int32_t(pn << 10) >> 21) / 1023, q[2] = float(int32_t(pn) >> 22) / 511;
                for (int c = 0; c < 3; c++) {
                    o[c] = p.at[c] + kSize * (p.x[c] * v[0] + p.y[c] * v[1] + z[c] * v[2]);
                    k[c] = p.x[c] * q[0] + p.y[c] * q[1] + z[c] * q[2];
                }
                pn = PackNormal(k);
                uint8_t out[24];
                std::memcpy(out, o, 12), std::memcpy(out + 12, &pn, 4), std::memcpy(out + 16, b + 28, 8);
                w.verts.insert(w.verts.end(), out, out + 24);
            }
            for (uint16_t i : s.idx) w.idx.push_back(uint16_t(first + i));
        }
        return w;
    }();
    verts = m.verts.data(), bytes = uint32_t(m.verts.size()), idx = m.idx.data(), count = uint32_t(m.idx.size());
    return count != 0;
}
// render thread: the M67 for the world's grenades (vulkan.cpp swaps their draw): its vertices as theirs (24 bytes:
// position, packed normal, uv: the guns' 36 less their bone words), its indices (both windings)
bool VrM67World(const uint8_t*& verts, uint32_t& bytes, const uint16_t*& idx, uint32_t& count) {
    static const StockMesh m = [] {
        StockMesh s = MakeM67(), w;
        size_t n = s.verts.size() / 36;
        w.verts.resize(n * 24);
        for (size_t i = 0; i < n; i++) {
            std::memcpy(&w.verts[i * 24], &s.verts[i * 36], 12);
            std::memcpy(&w.verts[i * 24 + 12], &s.verts[i * 36 + 24], 12);
        }
        w.idx = s.idx;
        return w;
    }();
    verts = m.verts.data(), bytes = uint32_t(m.verts.size());
    idx = m.idx.data(), count = uint32_t(m.idx.size());
    return true;
}
// render thread, once each: an extra mesh's own texture (vulkan.cpp makes its image): 1 the M67, 2 the M433
// the AK's rounds over its magazine (user 2026-12-07, a photo of a 7.62x39 round: drawn as it is, the same size as the
// game's): ours, a lathe of the photo's outline (its silhouette's half width along it, from the rim's back to the tip;
// the extractor groove put in by hand) fitted to the box of the game's rounds (bone 87, measured in the gun's draw),
// one or two side by side as that box is wide, tip forward, wrapped in the photo unwrapped round its axis (app asset
// vr/ak_round.png, 64 round x 256 along; vulkan.cpp loads it as own texture 3). On a bone of its own (kAkRoundBone)
// taking 87's pose; 87, the game's, collapsed (AkRoundBones)
constexpr float kAkRoundProfile[][2] = {{0.000f, 0.352f}, {0.036f, 0.960f}, {0.045f, 0.800f}, {0.062f, 0.800f}, {0.071f, 0.979f}, {0.107f, 0.979f}, {0.143f, 0.989f}, {0.179f, 0.979f}, {0.214f, 0.979f}, {0.250f, 0.970f}, {0.286f, 0.970f}, {0.321f, 0.959f}, {0.357f, 0.951f}, {0.393f, 0.960f}, {0.429f, 0.941f}, {0.464f, 0.940f}, {0.500f, 0.940f}, {0.536f, 0.932f}, {0.571f, 0.892f}, {0.607f, 0.794f}, {0.643f, 0.794f}, {0.679f, 0.794f}, {0.714f, 0.724f}, {0.750f, 0.714f}, {0.786f, 0.675f}, {0.821f, 0.636f}, {0.857f, 0.549f}, {0.893f, 0.490f}, {0.929f, 0.364f}, {0.964f, 0.235f}, {1.000f, 0.000f}};
constexpr int kAkRoundBone = 123;
MagShape g_ak_round_box;  // render thread: the game's rounds' box in the AK's mesh (ok once measured)
StockMesh MakeAkRounds(const MagShape& box) {
    constexpr int kSides = 20;
    const int rings = int(std::size(kAkRoundProfile));
    const float d = box.hi[1] - box.lo[1], len = box.hi[2] - box.lo[2], yc = (box.lo[1] + box.hi[1]) / 2;
    const float width = box.hi[0] - box.lo[0];
    std::vector<float> xs;
    if (width > 1.5f * d) xs = {box.lo[0] + d / 2, box.hi[0] - d / 2};
    else xs = {(box.lo[0] + box.hi[0]) / 2};
    std::vector<float> pos, nrm, uv;
    std::vector<uint16_t> idx;
    for (float xc : xs) {
        const uint16_t first = uint16_t(pos.size() / 3);
        for (int r = 0; r < rings; r++)
            for (int k = 0; k <= kSides; k++) {
                const float a = 2 * 3.14159265f * k / kSides, c = std::cos(a), sn = std::sin(a);
                const float f = kAkRoundProfile[r][0], rr = kAkRoundProfile[r][1] * d / 2;
                const int r0 = std::max(r - 1, 0), r1 = std::min(r + 1, rings - 1);
                float dz = (kAkRoundProfile[r1][0] - kAkRoundProfile[r0][0]) * len,
                      dr = (kAkRoundProfile[r0][1] - kAkRoundProfile[r1][1]) * d / 2, l = std::max(std::hypot(dz, dr), 1e-6f);
                pos.insert(pos.end(), {xc + rr * sn, yc + rr * c, box.lo[2] + f * len});
                nrm.insert(nrm.end(), {dz / l * sn, dz / l * c, dr / l});
                // (u round it from the top, as the photo was unwrapped from its silhouette's top; v from the rim's back)
                uv.insert(uv.end(), {float(k) / kSides, std::clamp(f, 0.002f, 0.998f)});
            }
        for (int r = 0; r + 1 < rings; r++)
            for (int k = 0; k < kSides; k++) {
                const uint16_t a0 = uint16_t(first + r * (kSides + 1) + k), a1 = uint16_t(a0 + 1),
                               b0 = uint16_t(a0 + kSides + 1), b1 = uint16_t(b0 + 1);
                idx.insert(idx.end(), {a0, b0, a1, a1, b0, b1});
            }
        // the rim's back: a disc
        const uint16_t mid = uint16_t(pos.size() / 3);
        pos.insert(pos.end(), {xc, yc, box.lo[2]});
        nrm.insert(nrm.end(), {0, 0, -1});
        uv.insert(uv.end(), {0.5f, 0.004f});
        for (int k = 0; k < kSides; k++) idx.insert(idx.end(), {mid, uint16_t(first + k + 1), uint16_t(first + k)});
    }
    LOGR("vr gun: the AK's rounds ours: %zu across, %.1f mm long, %.1f mm round (the game's box x %.3f..%.3f y %.3f..%.3f "
         "z %.3f..%.3f)", xs.size(), len * 1000, d * 1000, box.lo[0], box.hi[0], box.lo[1], box.hi[1], box.lo[2], box.hi[2]);
    return MakeStock(pos.data(), nrm.data(), uv.data(), pos.size() / 3, idx.data(), idx.size(), kAkRoundBone);
}
bool IsAk(const std::string& code) { return code == "AK1" || code == "AK5"; }
// the AK's: ours on 87's pose, the game's 87 collapsed
void AkRoundBones(float (*c)[4]) {
    if (!IsAk(HeldGunCode()) || !g_ak_round_box.ok) return;
    SetBone(c, kAkRoundBone, Bone(c, 87));
    Aff gone{};
    for (int i = 0; i < 3; i++) gone.m[i * 4 + 3] = Bone(c, 87).m[i * 4 + 3];
    SetBone(c, 87, gone);
}

// an AK magazine out of the gun with no rounds: its rounds (87, ours on 123) collapsed
void AkRoundsGone(float (*c)[4]) {
    for (int k : {87, kAkRoundBone}) {
        Aff gone{};
        for (int i = 0; i < 3; i++) gone.m[i * 4 + 3] = Bone(c, k).m[i * 4 + 3];
        SetBone(c, k, gone);
    }
}

bool VrOwnTexture(int id, std::vector<uint8_t>& px, uint32_t& w, uint32_t& h) {
    if (id == 1) {
        PaintM67(px);
        w = kM67TexW, h = kM67TexH;
        return true;
    }
    if (id == 2) {
        px.assign(size_t(kM433TexW) * kM433TexH * 4, 255);
        PaintM433(px.data(), kM433TexW, 0);
        w = kM433TexW, h = kM433TexH;
        return true;
    }
    return false;
}
// render thread: which own texture the held gun's extra mesh takes now (0: its stock's bake, or the gun's)
int VrExtraOwn() {
    if (VrGrenadeInHand()) return 1;
    if (IsAk(HeldGunCode())) return 3;  // its rounds: the photo (vulkan.cpp loads vr/ak_round.png)
    return HeldGunCode() == "GRL" ? 2 : 0;
}
// one extra mesh of two (each of its own bone)
StockMesh Merge(const StockMesh& a, const StockMesh& b) {
    StockMesh m = a;
    uint16_t base = uint16_t(a.verts.size() / 36);
    m.verts.insert(m.verts.end(), b.verts.begin(), b.verts.end());
    for (uint16_t i : b.idx) m.idx.push_back(uint16_t(i + base));
    return m;
}
const StockMesh* StockOf(const std::string& code) {
    // (the M16's is modelled at its size in the hand on the game's own buffer tube: tools/stocks.py)
    static const StockMesh m16 = MakeStock(kM16StockPos, kM16StockNrm, kM16StockUv, std::size(kM16StockPos) / 3,
                                           kM16StockIdx, std::size(kM16StockIdx), 75);
    // the M249's para stock, at its size on the gun too (tools/m249stock.py)
    static const StockMesh m249 = MakeStock(kM249StockPos, kM249StockNrm, kM249StockUv, std::size(kM249StockPos) / 3,
                                            kM249StockIdx, std::size(kM249StockIdx), 90);
    // the M16+M203: its stock and the grenade, the stock's atlas with the grenade's strip below it (BakeStock)
    static const StockMesh bns = [] {
        const float h = float(kM16StockAtlas[1]), all = h + kM433TexH;
        std::vector<float> uv(kM16StockUv, kM16StockUv + std::size(kM16StockUv));
        for (size_t i = 1; i < uv.size(); i += 2) uv[i] *= h / all;
        StockMesh stock = MakeStock(kM16StockPos, kM16StockNrm, uv.data(), std::size(kM16StockPos) / 3, kM16StockIdx,
                                    std::size(kM16StockIdx), 75);
        StockMesh round = Merge(stock, MakeM203Grenade(float(kM433TexW) / kM16StockAtlas[0], h / all, 1.0f, kM433Z0,
                                                       0.0055f, kM203RoundBone));
        // the spent case (VrM203CaseOut) on a bone the m16's skeleton doesn't use
        return Merge(round, MakeM203Grenade(float(kM433TexW) / kM16StockAtlas[0], h / all, 1.0f, kM433Z0, 0.0055f,
                                            kM203CaseBone, true));
    }();
    if (code == "BNS") return &bns;
    if (IsAk(code)) {
        static StockMesh ak;
        static bool built = false;
        if (!built && g_ak_round_box.ok) ak = MakeAkRounds(g_ak_round_box), built = true;
        return built ? &ak : nullptr;
    }
    // the grenade launcher's round: the M433 too (user), where its shell sits (its back at z 0.109 round y 0.018), on
    // bone 3 ("Extra": the game's own, wider, on 114 is kept collapsed), textured by its own image (VrOwnTexture 2)
    static const StockMesh grl = MakeM203Grenade(1.0f, 0.0f, 1.0f, 0.109f, 0.018f, 3);
    if (code == "GRL") return &grl;
    if (code == "M16" || code == "M45") return &m16;
    if (code == "HVY" || code == "HV5") return &m249;
    // the G36C's skeleton stock (tools/g36stock.py: the game's held one has none, user 2026-12-01), on its root
    static const StockMesh g36 = MakeStock(kG36StockPos, kG36StockNrm, kG36StockUv, std::size(kG36StockPos) / 3,
                                           kG36StockIdx, std::size(kG36StockIdx), 75);
    if (code == "ASR" || code == "AS5") return &g36;
    static const StockMesh spas_shell = MakeSpasShell();
    if (code == "SHG" || code == "SH5") return &spas_shell;
    return nullptr;
}
// steady ms the game last cycled the held gun's bolt or pump (after a shot, in a mode that does: vr_reload.cpp)
int64_t VrGameCycledMs() { return g_cycled_ms.load(std::memory_order_relaxed); }
// the held gun's extra mesh is its shell (vulkan.cpp draws it in the hand too)
bool VrStockShell() {
    std::string code = HeldGunCode();
    if (IsAk(code)) return true;  // its rounds (ours) on the magazine in the hand
    return code == "SHG" || code == "SH5" || code == "BNS" || code == "GRL";  // the M203's grenade (its stock is folded away there)
}

// the gun's barrel bone (its root in the gun list): 108 the pistols, smgs, shotguns and rpg, the magnum's 111, the
// m249's 90, the grenade launcher's 105, the rest 75 (the tip finder took 75 for the magnum: its log read 0.54 m off)
int BarrelRoot(const std::string& code) {
    static const std::set<std::string> k108 = {"PST", "PS5", "GK1", "GK5", "SMG", "SM5", "SM3", "MC5",
                                               "RM1", "RM5", "SHG", "SH5", "RPG"};
    if (k108.count(code)) return 108;
    return code == "HVY" || code == "HV5" ? 90 : code == "MGN" || code == "MG5" ? 111 : code == "GRL" ? 105 : 75;
}

// diagnostic, once per gun: the angle between its barrel in the mesh (its root bone's +z, the muzzle's way) and the
// muzzle locator the hand aims by (the frame's forward), both in C before K (S·B, as the arms' palms)
void LogBarrel(const float* frame, float (*c)[4], uint32_t count) {
    if (count >= 2880 && count <= 2970) return;  // the arms
    std::string code;
    {
        std::lock_guard lock(g_lock);
        code = g_code;
    }
    static std::set<std::string> told;
    if (told.count(code)) return;
    const int root = BarrelRoot(code);
    told.insert(code);
    Frame f;
    std::memcpy(&f, frame, sizeof(f));
    const float z[3] = {0, 0, 1};
    float b[3];
    RotOf(Bone(c, root), z, b);
    b[0] = -b[0], b[2] = -b[2];  // S
    Normalize(b);
    float right[3];
    Cross(f.fwd, f.up, right);
    float fw = b[0] * f.fwd[0] + b[1] * f.fwd[1] + b[2] * f.fwd[2];
    float up = b[0] * f.up[0] + b[1] * f.up[1] + b[2] * f.up[2];
    float rt = b[0] * right[0] + b[1] * right[1] + b[2] * right[2];
    constexpr float kD = 180 / 3.14159265f;
    LOGR("vr gun: %s barrel (bone %d +z) against the muzzle's forward: along %.3f, up %.2f deg, right %.2f deg "
         "(mesh %u)", code.c_str(), root, fw, std::asin(std::clamp(up, -1.0f, 1.0f)) * kD,
         std::asin(std::clamp(rt, -1.0f, 1.0f)) * kD, count);
}

// diagnostic, once per gun: the mesh's frontmost vertex along the barrel (its root bone's +z) against the muzzle
// the shots and flash leave from, in C before K (the Uzi's came from mid-gun, user 2026-11-27): metres along the
// barrel, up, right
void LogMuzzleTip(const float* frame, float (*c)[4], const uint8_t* vb, uint32_t stride, uint32_t vbytes,
                  const void* indices, bool index16, uint32_t count, int32_t base) {
    if (count >= 2880 && count <= 2970) return;  // the arms
    std::string code = HeldGunCode();
    static std::set<std::string> told;
    if (!vb || !indices || told.count(code)) return;
    told.insert(code);
    const int root = BarrelRoot(code);
    float tip[3] = {0, 0, -1e9f};
    for (uint32_t i = 0; i < count; i++) {
        int64_t v = int64_t(index16 ? static_cast<const uint16_t*>(indices)[i] : static_cast<const uint32_t*>(indices)[i]) + base;
        if (v < 0 || (uint64_t(v) + 1) * stride > vbytes) continue;
        float p[3];
        std::memcpy(p, vb + size_t(v) * stride, 12);
        if (p[2] > tip[2]) std::memcpy(tip, p, 12);
    }
    Frame f;
    std::memcpy(&f, frame, sizeof(f));
    auto it = kGrips.find(code);
    const Grip& g = it == kGrips.end() ? kDefaultGrip : it->second;
    float t[3], mc[3], right[3], d[3];
    Apply(Bone(c, root), tip, t);
    t[0] = -t[0], t[2] = -t[2];  // S
    for (int i = 0; i < 3; i++) mc[i] = f.grip[i] + f.fwd[i] * g.back + f.up[i] * g.down, d[i] = t[i] - mc[i];
    Cross(f.fwd, f.up, right);
    LOGR("vr gun: %s barrel's end from the muzzle: along %.3f up %.3f right %.3f m (mesh %u)", code.c_str(),
         d[0] * f.fwd[0] + d[1] * f.fwd[1] + d[2] * f.fwd[2], d[0] * f.up[0] + d[1] * f.up[1] + d[2] * f.up[2],
         d[0] * right[0] + d[1] * right[1] + d[2] * right[2], count);
}

float VrDevReticleOff(const float* frame, const float* barrel, float* off);  // below
bool PoseGunInner(float yaw, float pitch, const float* frame, float (*c)[4], const uint8_t* vb, uint32_t stride,
                  uint32_t vbytes, const void* indices, bool index16, uint32_t count, int32_t base) {
    {
        // any switch of guns: a worked gun's held rest and arms start over (user 2026-11-27: the walther switched back
        // to from the M249, not a worked gun, kept the rest and arms from before; its right hand came out turned)
        static std::string last;
        DrawsGun(frame);
        if (std::string now = HeldGunCode(); now != last) {
            last = now;
            std::lock_guard lock(g_root_lock);
            g_root_rest = RootRest{};
        }
    }
    // the parts as the game has them (LearnGrips), before ours moves anything
    if (count < 2880 || count > 2970) NoteGunRaw(c, HeldGunCode());
    LogBarrel(frame, c, count);
    LogMuzzleTip(frame, c, vb, stride, vbytes, indices, index16, count, base);
    if (VrGunAway()) {
        // phase 6 (vr_grenade.cpp): every bone of the gun's collapsed to a point (not seen); a grenade held: the M67
        // on bone 3 at the right palm, its fuze up the controller's top, its spoon against the palm (mesh +x to the
        // controller's -x), its middle 3 cm ahead of the grip point
        float kr[9], kp[3];
        if (!VrGunPose(yaw, pitch, frame, 1, kr, kp)) return false;
        float krs[9];
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) krs[i * 3 + j] = kr[i * 3 + j] * (j == 1 ? 1.0f : -1.0f);  // K · S
        Aff Dinv = Inverse(FromRotPos(krs, kp));
        Aff point{};
        for (int i = 0; i < 3; i++) point.m[i * 4 + 3] = Bone(c, 0).m[i * 4 + 3];
        for (int k = 0; k + 2 < 132; k += 3) SetBone(c, k, point);
        constexpr float kM67Palm = 0.025f;
        float AC[9], hc[3];
        const int nh = VrGrenadeHand();
        if (VrGrenadeInHand() && HandInCamera(yaw, pitch, nh, AC, hc, false)) {
            float R[9], at[3];
            // the left hand: the right's mirror (the spoon to the controller's +x, its palm; turned, not flipped)
            const float sx = nh == 1 ? -1.0f : 1.0f;
            for (int i = 0; i < 3; i++) {
                R[i * 3 + 0] = sx * AC[i * 3 + 0], R[i * 3 + 1] = AC[i * 3 + 1], R[i * 3 + 2] = sx * AC[i * 3 + 2];
                // (2.5 cm to the controller's left, into the palm: user 2026-12-08, video 16:04 it sat out past the
                // knuckles on the thumb's side)
                at[i] = hc[i] - AC[i * 3 + 2] * 0.03f + sx * AC[i * 3 + 0] * kM67Palm;
            }
            SetBone(c, kM67Bone, Compose(Dinv, FromRotPos(R, at)));
        }
        return true;
    }
    int worked_root, worked_slide;
    if (std::string wc = HeldGunCode(); WorkedGun(wc, worked_root, worked_slide)) {
        bool cycling = Cycling(c, worked_root, worked_slide);
        if (cycling) g_cycled_ms.store(SteadyMs(), std::memory_order_relaxed);
        Aff hold;
        bool held = false;
        {
            std::lock_guard lock(g_root_lock);
            RootRest& r = g_root_rest;
            if (r.code != wc) r = RootRest{wc, SteadyMs(), false, {}};
            if (Magnum(wc))
                if (auto m = g_magnum_rest.find(wc); !r.ok && m != g_magnum_rest.end() && m->second.root_ok && m->second.arms_ok) {
                    r.root = m->second.root, r.ok = true;
                    LOGR("vr gun: %s held at its rest", wc.c_str());
                }
            // (the walther's handle never sits on its root even at rest: settled by time alone after 3 s)
            int64_t out = SteadyMs() - r.since;
            if (!r.ok && !Magnum(wc) && ((!cycling && out > 1500) || out > 3000)) {
                r.root = Bone(c, worked_root), r.ok = true;
                LOGR("vr gun: %s root held at rest", wc.c_str());
            }
            if (r.ok) hold = r.root, held = true;
        }
        // the part on the root (its own cycling not drawn), the root at rest (no rock): the whole gun turned back
        // with it, every bone (user: the walther still rocked, its magazine, handle and the rest are bones of their
        // own the game rocks with the root)
        // dev_rocklog: for 1.5 s after a shot, each gun draw: the game's root against the held one (the largest
        // difference in its rotation), the handle against the root, the kick, the gun's forward in the camera
        static const bool rocklog = std::filesystem::exists(app::ExeDir() / "dev_rocklog");
        if (rocklog && SteadyMs() - g_shot_ms.load() < 1500) {
            Aff r = Bone(c, worked_root);
            float dr = 0;
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++) dr = std::max(dr, std::fabs(r.m[i * 4 + j] - hold.m[i * 4 + j]));
            float kr[9], kp[3];
            bool p = VrGunPose(yaw, pitch, frame, 1, kr, kp);
            float hy = 0, hpch = 0;
            xr::HeadAngles(hy, hpch);
            LOGR("dev_rocklog: +%lld ms held %d root off %.4f cycling %d kick %.2f fwd %.3f %.3f %.3f at %.3f %.3f %.3f "
                 "cam yaw %.2f pitch %.2f head yaw %.2f pitch %.2f",
                 (long long)(SteadyMs() - g_shot_ms.load()), held, dr, cycling, g_kick.load(), p ? kr[2] : 0,
                 p ? kr[5] : 0, p ? kr[8] : 0, kp[0], kp[1], kp[2], yaw * 57.3f, pitch * 57.3f, hy * 57.3f, hpch * 57.3f);
        }
        // dev_retlog: the reticle's way (the game's muzzle now) against the barrel as drawn (the held root's), and where the
        // frame's grip is on the game's root
        static const bool retlog = std::filesystem::exists(app::ExeDir() / "dev_retlog");
        if (static int64_t at = 0; retlog && SteadyMs() - at > 200) {
            at = SteadyMs();
            Frame n;
            {
                std::lock_guard lock(g_lock);
                n = g_frame_now;
            }
            const float zf[3] = {0, 0, 1};
            float hz[3], rz[3], g[3] = {-n.grip[0], n.grip[1], -n.grip[2]}, gl[3];
            RotOf(held ? hold : Bone(c, worked_root), zf, hz), RotOf(Bone(c, worked_root), zf, rz);
            const float hl = std::sqrt(hz[0] * hz[0] + hz[1] * hz[1] + hz[2] * hz[2]);
            Normalize(hz), Normalize(rz);
            Apply(Inverse(Bone(c, worked_root)), g, gl);
            auto deg = [](const float* a, const float* b) {
                return std::acos(std::clamp(-a[0] * b[0] + a[1] * b[1] - a[2] * b[2], -1.0f, 1.0f)) * 57.2958f;
            };
            float off[3];
            const float turn = VrDevReticleOff(frame, hz, off);
            LOGR("dev_retlog: %s (length %.6f) held %d shot %lld ms: reticle off the drawn barrel %.2f deg, its line from %.3f %.3f %.3f of the hand; drawn barrel to the game's %.2f deg, to the frame's %.2f; the game's root to its muzzle %.2f; grip on the root %.4f %.4f %.4f",
                 wc.c_str(), hl, held, (long long)(SteadyMs() - g_shot_ms.load()), turn, off[0], off[1], off[2], deg(hz, n.fwd), deg(hz, frame + 3), deg(rz, n.fwd), gl[0], gl[1], gl[2]);
        }
        if (held) {
            Aff delta = Compose(hold, Inverse(Bone(c, worked_root)));
            for (int k = 0; kBone0 + k + 2 < 192; k += 3) SetBone(c, k, Compose(delta, Bone(c, k)));
        }
        SetBone(c, worked_slide, Bone(c, worked_root));
    }
    int bone, slide, bullets;
    float travel, mag_mid[3], mag_up[3], mag_top, mag_bottom;
    bool measure;
    {
        // (the reload's parts are already the next gun's while the last one's final frame is drawn: as the game has it)
        std::lock_guard lock(g_lock);
        if (g_code != t_code) return false;
    }
    if (!VrGunParts(bone, slide, travel, mag_mid, mag_up, measure, mag_top, mag_bottom, bullets)) return false;
    NoteGun(bone, slide, travel, mag_mid, mag_up, mag_top, mag_bottom, bullets);
    float kr[9], kp[3];
    if (!VrGunPose(yaw, pitch, frame, 1, kr, kp)) return false;
    float krs[9];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) krs[i * 3 + j] = kr[i * 3 + j] * (j == 1 ? 1.0f : -1.0f);  // K · S
    Aff D = FromRotPos(krs, kp), Dinv = Inverse(D);
    if (count < 2880 || count > 2970) NoteDrawnFor(yaw, pitch, Compose(D, Bone(c, GunRoot(HeldGunCode()))), g_dev_gun);
    if (HandLogOn() && (count < 2880 || count > 2970)) {
        g_log_root = Compose(D, Bone(c, GunRoot(HeldGunCode())));
        if (slide >= 0) MeasureMag(slide, vb, stride, vbytes, indices, index16, count, base);  // (its box in the log)
    }
    if (VrRevolver()) {
        // the magnum (vr_reload.cpp): the cylinder (120) and its crane (117) swing out to the player's left on the crane's
        // pin under the cylinder's front (a turn about the barrel's way: 80 degrees out), the cylinder turning on its
        // own axis as it's spun; its rounds (12..27) in its chambers while it has rounds; the speed loader (9, its
        // rounds with it) only in the hand (the hand pass) or going in behind the swung-out cylinder
        constexpr int kCyl = 120, kCrane = 117;
        constexpr float kSwing = 80 * 3.14159265f / 180;
        // (the mesh's +x is the player's left, C's -x: measured, the cylinder swung on the headset)
        const float z3[3] = {0, 0, 1}, pin[3] = {0.002f, 0.018f, 0}, axis_at[3] = {0.001f, 0.045f, 0};
        float R1[9], R2[9];
        AxisAngle(z3, -VrCylOut() * kSwing, R1);  // out to the left
        AxisAngle(z3, VrCylSpin(), R2);
        Aff S = Pivot(R1, pin, pin), SSp = Compose(S, Pivot(R2, axis_at, axis_at));
        int state = VrMagState();
        float along = VrMagInsert();
        // the game keeps the loader and its rounds' bones parked out of view but in its reload; in the mesh they sit
        // in the cylinder's chambers, so they're drawn on the cylinder's bone
        // (the cylinder and crane from the gun's root, not their own bones: the game's animations turn them, the off
        // hand spinning the cylinder (user: only ours)); at rest both sit as the root does
        const Aff cyl = Bone(c, 111);
        Aff loader_rest = Compose(D, Compose(cyl, S));  // the loader seated in the swung cylinder, in C
        float mid[3], up[3];
        Apply(loader_rest, mag_mid, mid);
        RotOf(loader_rest, mag_up, up);
        Normalize(up);
        std::memcpy(g_mag_mid_m, mag_mid, 12);
        std::memcpy(g_mag_up_m, mag_up, 12);
        VrMagWell(mid, up, mag_top, mag_bottom);
        auto gone = [&](int k) {
            Aff g{};
            for (int i = 0; i < 3; i++) g.m[i * 4 + 3] = Bone(c, k).m[i * 4 + 3];
            SetBone(c, k, g);
        };
        {
            // diagnostic: where the cylinder's middle is, swung, against where it sits shut (C: x right, y up), once
            // it's well out
            static bool told = false;
            if (!told && VrCylOut() > 0.95f) {
                told = true;
                float m0[3], m1[3];
                const float mid_cyl[3] = {0.001f, 0.045f, 0.006f};
                Aff shut = Compose(D, cyl), open = Compose(D, Compose(cyl, S));
                Apply(shut, mid_cyl, m0);
                Apply(open, mid_cyl, m1);
                float right[3], upv[3];
                const float xm[3] = {1, 0, 0}, ym[3] = {0, 1, 0};
                RotOf(shut, xm, right);
                RotOf(shut, ym, upv);
                LOGR("vr gun: cylinder swung %.3f %.3f %.3f (C) from %.3f %.3f %.3f; mesh +x is C %.2f %.2f %.2f, +y %.2f "
                     "%.2f %.2f", m1[0] - m0[0], m1[1] - m0[1], m1[2] - m0[2], m0[0], m0[1], m0[2], right[0], right[1],
                     right[2], upv[0], upv[1], upv[2]);
            }
        }
        SetBone(c, kCyl, Compose(cyl, SSp));
        SetBone(c, kCrane, Compose(cyl, S));
        if (state == 2 && along >= 0) {
            // the loader going in: on the chambers' line, from where it was
            Aff out = kIdentityAff;
            for (int i = 0; i < 3; i++) out.m[i * 4 + 3] = -up[i] * along;
            Aff L = Compose(Dinv, Compose(out, loader_rest));
            SetBone(c, bone, L);
            // (the hand rides it in with the game's grip on the loader, user 2026-12-09: it let go as it went in)
            NoteDrawn(g_drawn_mag, Compose(out, loader_rest));
            // its rounds with it (one piece in the mesh), as many as it holds (a fresh one full, as in the hand)
            const int n = VrHandMagFresh() ? 6 : VrHandMagRounds();
            for (int k = 12, i = 0; k <= 27; k += 3, i++)
                if (i < n) SetBone(c, k, L);
                else gone(k);
        } else {
            gone(bone);
            for (int k = 12; k <= 27; k += 3) {
                if ((k - 12) / 3 < VrCylRounds() && state != 2) SetBone(c, k, Compose(cyl, SSp));
                else gone(k);
            }
        }
        return true;
    }
    // the slide, held back by a lock or a hand: its bone back along the mesh's -z. A gun whose lock shows on another
    // part moves its handle with the hand only
    const int lock_bone = VrLockBone();
    const float handle = DrawnSlide(lock_bone >= 0);
    if (slide >= 0 && handle > 0.001f) {
        Aff back = kIdentityAff;
        back.m[11] = -travel * handle;
        SetBone(c, slide, Compose(Bone(c, slide), back));
    }
    // that part: the m16's bone 90 is its dust cover (Flap_Bone in its .db, 2026-12-02: the model has no bolt; it slid
    // back 7 cm as one), so it swings open on its lower edge, along the barrel, outward and down as the real one does
    // when the bolt locks back (the edge measured from its vertices)
    if (const float lock = lock_bone >= 0 ? DrawnSlide() : 0; lock > 0.001f) {
        float hinge[3], side;
        if (FlapHinge(lock_bone, vb, stride, vbytes, indices, index16, count, base, hinge, side)) {
            const float a = 1.83f * lock * (side < 0 ? 1.0f : -1.0f);  // 105 degrees, its top edge outward
            const float R[9] = {std::cos(a), -std::sin(a), 0, std::sin(a), std::cos(a), 0, 0, 0, 1};
            SetBone(c, lock_bone, Compose(Bone(c, lock_bone), Pivot(R, hinge, hinge)));
        }
    }
    // the rack point where the gun's own draw has it (not the arms', whose bones are another set)
    int rack_bone;
    float rack_m[3], rack_to_m[3];
    if ((count < 2880 || count > 2970) && VrRackPart(rack_bone, rack_m, rack_to_m)) {
        float at[3], to[3], up[3], fwd[3];
        const float um[3] = {0, 1, 0}, fm[3] = {0, 0, 1};
        Aff rb = Compose(D, Bone(c, rack_bone));
        NoteDrawn(g_drawn_rack, rb);
        Apply(rb, rack_m, at);
        Apply(rb, rack_to_m, to);
        RotOf(rb, um, up);
        RotOf(rb, fm, fwd);
        Normalize(up);
        Normalize(fwd);
        VrRackAt(at, to, up, fwd);
    }
    // the SPAS: its root (row 108, the stock's) model -> C for the stock's hand (vr_spas.cpp)
    if ((count < 2880 || count > 2970) && (HeldGunCode() == "SHG" || HeldGunCode() == "SH5")) {
        const Aff rootc = Compose(D, Bone(c, 108));
        VrSpasNoteRoot(rootc.m);
    }
    // the magazine's shape: measured where this draw has it (the other draw of the pair may not)
    const MagShape& measured = MeasureMag(bone, vb, stride, vbytes, indices, index16, count, base);
    if (measured.ok) g_shapes[bone] = measured;  // from whichever draw of the pair has it
    // (the AK's rounds' box, once: ours are made to it, AkRoundBones)
    if (!g_ak_round_box.ok && bullets >= 0 && IsAk(HeldGunCode())) {
        const MagShape& rounds = MeasureMag(bullets, vb, stride, vbytes, indices, index16, count, base);
        if (rounds.ok) g_ak_round_box = rounds;
    }
    const MagShape& shape = g_shapes[bone];
    bool use = measure && shape.ok;
    float mid_m[3], up_m[3];
    std::memcpy(mid_m, use ? shape.mid : mag_mid, 12);
    std::memcpy(g_mag_mid_m, mid_m, 12);
    g_held_mid_ok = shape.ok;
    if (shape.ok) std::memcpy(g_held_mid_m, shape.mid, 12);
    std::memcpy(up_m, use ? shape.up : mag_up, 12);
    std::memcpy(g_mag_up_m, up_m, 12);
    Aff rest = Compose(D, Bone(c, bone));  // the magazine as the game has it (in the gun), in C
    // the M16's M203 while it's the rifle's turn (B203's is below): its grenade (ours) in it while loaded, the barrel
    // shut
    const int launch_root = VrLauncherRoot();
    if (HeldGunCode() == "BNS") {
        // the m203's spent case: out of the opened barrel's back, falling (the gun's down), gone in half a second
        constexpr int kRoot = 75;
        float t = float(SteadyMs() - g_case_out_ms.load(std::memory_order_relaxed)) / 1000;
        Aff at{};
        for (int i = 0; i < 3; i++) at.m[i * 4 + 3] = Bone(c, kRoot).m[i * 4 + 3];
        if (t >= 0 && t < 0.5f) {
            Aff fall = kIdentityAff;
            fall.m[3] = 0.04f * t;                                // a little aside
            fall.m[7] = -4.9f * t * t;                            // down
            fall.m[11] = 0.13f - 0.6f * t;  // from the open barrel's back, rearward
            at = Compose(Bone(c, kRoot), fall);
        }
        SetBone(c, kM203CaseBone, at);
    }
    if (launch_root < 0 && HeldGunCode() == "BNS") {
        constexpr int kGrenade = 96, kRoot = 75;
        if (VrM203Loaded()) {
            SetBone(c, kGrenade, Bone(c, kRoot));
        } else {
            Aff gone{};
            for (int i = 0; i < 3; i++) gone.m[i * 4 + 3] = Bone(c, kRoot).m[i * 4 + 3];
            SetBone(c, kGrenade, gone);
        }
    }
    // a launcher's round: on the root (the game hides it when empty), in its tube where the tube is (open: forward)
    if (launch_root >= 0) {
        Aff tube = kIdentityAff;
        if (slide >= 0) tube.m[11] = -travel * DrawnSlide();
        rest = Compose(D, Compose(Bone(c, launch_root), tube));
    } else if (int part_root = VrPartRoot(); part_root >= 0) {
        rest = Compose(D, Bone(c, part_root));  // (the SPAS's shell: its bone parked by the game)
    }
    float mid[3], up[3];
    Apply(rest, mid_m, mid);
    RotOf(rest, up_m, up);
    Normalize(up);
    static Aff last_gun = kIdentityAff;  // the gun's magazine where it was last drawn (in the gun, or sliding in)
    // the well where the gun is now (the game still has the magazine in it), in or out of it
    VrMagWell(mid, up, use ? shape.top : mag_top, use ? shape.bottom : mag_bottom);
    int state = VrMagState();
    const bool shells = VrShellGun();  // a shotgun's shell: only ever seen in the hand or going in
    if (launch_root >= 0 && HeldGunCode() == "GRL") {
        Aff gone{};  // the grenade launcher's own round (wider than our M433, on bone 3): never seen
        for (int i = 0; i < 3; i++) gone.m[i * 4 + 3] = Bone(c, launch_root).m[i * 4 + 3];
        SetBone(c, 114, gone);
    }
    if (launch_root >= 0 && state != 2) {
        // in the gun while loaded (the rocket on its front, the grenade in its tube), else nowhere
        if (VrLauncherLoaded()) {
            last_gun = rest;
            SetMag(c, bone, bullets, Compose(Dinv, rest));
        } else {
            Aff gone{};
            for (int i = 0; i < 3; i++) gone.m[i * 4 + 3] = Bone(c, launch_root).m[i * 4 + 3];
            SetMag(c, bone, bullets, gone);
        }
        return true;
    }
    if ((state == 0 || state == 3) && !shells) {
        last_gun = rest;
        // the rounds on its top show in the open action while there are any (in it or the chamber), not once the
        // gun's empty (user 2026-11-27)
        if (bullets >= 0 && VrGunEmpty()) {
            Aff none{};
            for (int i = 0; i < 3; i++) none.m[i * 4 + 3] = Bone(c, bullets).m[i * 4 + 3];
            SetBone(c, bullets, none);
        }
        return true;  // the game's own
    }
    float along = VrMagInsert();
    if (state == 2 && along >= 0) {
        // seating (its top reached the well): on its axis, sliding home from where it was; rocked forward the more it's
        // out (the AK's goes in front first and swings back to seat)
        Aff out = kIdentityAff;
        for (int i = 0; i < 3; i++) out.m[i * 4 + 3] = -up[i] * along;
        float fwd[3], side[3], R[9];
        float fm[3] = {0, 0, 1};
        RotOf(rest, fm, fwd);
        Cross(up, fwd, side);
        Normalize(side);
        AxisAngle(side, shells ? 0.0f : -kRockIn * std::clamp(along / 0.06f, 0.0f, 1.0f), R);
        float pivot[3];
        for (int i = 0; i < 3; i++) pivot[i] = mid[i] + up[i] * 0.05f + fwd[i] * 0.02f;
        last_gun = Compose(out, Compose(Pivot(R, pivot, pivot), rest));
        SetMag(c, bone, bullets, Compose(Dinv, last_gun));
        NoteDrawn(g_drawn_mag, last_gun);  // (the hand rides it in: LayGrip)
        // (the AK's going in empty: no rounds on it)
        if (bullets >= 0 && IsAk(HeldGunCode()) && VrHandMagRounds() <= 0) {
            Aff none{};
            for (int i = 0; i < 3; i++) none.m[i * 4 + 3] = Bone(c, bullets).m[i * 4 + 3];
            SetBone(c, bullets, none);
        }
        return true;
    }
    // out of the gun: a new drop (dropped, knocked or thrown, from the gun or the hand) starts falling in the world,
    // drawn by its own pass (VrDropMag); the gun's own is hidden: collapsed to a point where it sat (vertices only
    // partly weighted to it barely move)
    static float last_t = 1e9f;
    float t = VrMagOutSeconds();
    if (t < last_t && t < 0.5f) {
        float v[3];
        VrMagThrow(v);
        StartDrop(VrMagFromHand() ? HandMag(yaw, pitch, rest) : last_gun, v, bone, bullets);
    }
    last_t = t;
    Aff gone{};
    for (int i = 0; i < 3; i++) gone.m[i * 4 + 3] = Bone(c, bone).m[i * 4 + 3];
    SetMag(c, bone, bullets, gone);
    return true;
}

// once per gun texture: the stock's own texture (vulkan.cpp uploads it and binds it for the stock's draw alone), painted
// the way the game's guns are (user: shadows in the crevices, darkened edges) by stock_bake.h, from the game's texture
// at run time: no texel of it is kept in the source
// the M16's, the G36C's and the M249's (stock_bake.h): polymer, metal, rubber, dark, each {the patch, the tone's part,
// the worn edges' part (texels of the gun's texture, read off dumps), texels a metre, gain, grain, wear}
const stockbake::Look kM16Look[] = {
    {{292, 6, 337, 30}, {60, 108, 95, 140}, {240, 120, 460, 250}, 1000, 0.95f, 1.0f, 0.45f},
    {{292, 6, 337, 30}, {300, 100, 400, 112}, {240, 120, 460, 250}, 1000, 0.9f, 1.0f, 0.6f},
    {{292, 6, 337, 30}, {60, 108, 95, 140}, {240, 120, 460, 250}, 1000, 0.75f, 1.0f, 0},
    {{292, 6, 337, 30}, {60, 108, 95, 140}, {240, 120, 460, 250}, 1000, 0.3f, 0.4f, 0}};
// (the M16+M203's texture: 256 x 256, the rifle's at half the size)
const stockbake::Look kBnsLook[] = {
    {{50, 10, 75, 30}, {34, 108, 44, 130}, {110, 165, 235, 250}, 500, 0.95f, 1.0f, 0.3f},
    {{180, 198, 208, 208}, {180, 198, 208, 208}, {110, 165, 235, 250}, 500, 1.0f, 1.0f, 0.4f},
    {{50, 10, 75, 30}, {34, 108, 44, 130}, {110, 165, 235, 250}, 500, 0.75f, 1.0f, 0},
    {{50, 10, 75, 30}, {34, 108, 44, 130}, {110, 165, 235, 250}, 500, 0.3f, 0.4f, 0}};
const stockbake::Look kG36Look[] = {
    {{112, 60, 196, 128}, {112, 60, 196, 128}, {0, 46, 90, 175}, 1000, 1.0f, 1.0f, 0.75f},
    {{112, 60, 196, 128}, {10, 52, 85, 86}, {0, 46, 90, 175}, 1000, 1.0f, 1.0f, 1.0f},
    {{112, 60, 196, 128}, {112, 60, 196, 128}, {0, 46, 90, 175}, 1000, 0.7f, 0.8f, 0},
    {{112, 60, 196, 128}, {112, 60, 196, 128}, {0, 46, 90, 175}, 1000, 0.3f, 0.4f, 0}};
// (the M249's steel is its receiver's, the flat at the back of it, worn as its long edges are; its first is that steel,
// its second the darker one of its tubes, its third the pistol grip's)
const stockbake::Look kM249Look[] = {
    {{132, 74, 222, 102}, {132, 74, 222, 102}, {0, 70, 390, 112}, 1000, 0.95f, 1.0f, 0.5f},
    {{132, 74, 222, 102}, {132, 74, 222, 102}, {0, 70, 390, 112}, 1000, 0.72f, 1.0f, 0.3f},
    {{245, 175, 280, 195}, {245, 175, 280, 230}, {0, 70, 390, 112}, 1000, 0.95f, 1.0f, 0},
    {{132, 74, 222, 102}, {132, 74, 222, 102}, {0, 70, 390, 112}, 1000, 0.3f, 0.4f, 0}};
struct StockPaint {
    stockbake::Model m;
    const stockbake::Look* looks;
    uint32_t tw, th;  // the game's texture's size (the pack's: a whole number of times that)
};
const StockPaint* StockPaintOf(const std::string& code) {
    static const stockbake::Model m16 = {kM16StockPos, kM16StockNrm, kM16StockUv, kM16StockIdx, kM16StockMat,
                                         std::size(kM16StockMat), kM16StockEdge, std::size(kM16StockEdge) / 7,
                                         kM16StockAtlas[0], kM16StockAtlas[1], kM16StockPxPerM};
    static const stockbake::Model g36 = {kG36StockPos, kG36StockNrm, kG36StockUv, kG36StockIdx, kG36StockMat,
                                         std::size(kG36StockMat), kG36StockEdge, std::size(kG36StockEdge) / 7,
                                         kG36StockAtlas[0], kG36StockAtlas[1], kG36StockPxPerM};
    static const stockbake::Model m249 = {kM249StockPos, kM249StockNrm, kM249StockUv, kM249StockIdx, kM249StockMat,
                                          std::size(kM249StockMat), kM249StockEdge, std::size(kM249StockEdge) / 7,
                                          kM249StockAtlas[0], kM249StockAtlas[1], kM249StockPxPerM};
    static const StockPaint rifle = {m16, kM16Look, 512, 256}, launcher = {m16, kBnsLook, 256, 256}, g36c = {g36, kG36Look, 512, 256},
                            para = {m249, kM249Look, 512, 256};
    if (code == "M16" || code == "M45") return &rifle;
    if (code == "BNS") return &launcher;
    if (code == "ASR" || code == "AS5") return &g36c;
    if (code == "HVY" || code == "HV5") return &para;
    return nullptr;
}
bool PaintStock(const std::string& code, const StockPaint& s, const uint8_t* tex, uint32_t pitch, uint32_t tw, uint32_t th,
                std::vector<uint8_t>& out, uint32_t& ow, uint32_t& oh) {
    if (tw < s.tw || uint64_t(tw) * s.th != uint64_t(th) * s.tw) {
        LOGR("vr gun: no stock bake for %s (its texture %ux%u)", code.c_str(), tw, th);
        return false;
    }
    const auto started = std::chrono::steady_clock::now();
    const bool m433 = code == "BNS";  // the M203's grenade painted below the stock (its uvs are scaled for it)
    ow = s.m.w, oh = s.m.h + (m433 ? kM433TexH : 0);
    out.assign(size_t(ow) * oh * 4, 0);
    stockbake::Bake(s.m, s.looks, 4, tex, pitch, float(tw) / float(s.tw), out.data(), ow);
    if (m433) PaintM433(out.data(), ow, s.m.h);
    LOGR("vr gun: %s stock painted, %ux%u, from its texture at %ux%u, in %.0f ms", code.c_str(), ow, oh, tw, th,
         std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
    return true;
}
bool BakeStock(const std::string& code, const uint8_t* tex, uint32_t pitch, uint32_t tw, uint32_t th,
               std::vector<uint8_t>& out, uint32_t& ow, uint32_t& oh) {
    // dev_dumptex: the gun's texture saved (BGRA rows, tw x th) to pick its patches from
    if (std::filesystem::exists(app::ExeDir() / "dev_dumptex")) {
        std::ofstream f(app::ExeDir() / ("tex_" + code + ".bgra"), std::ios::binary);
        for (uint32_t y = 0; y < th; y++) f.write(reinterpret_cast<const char*>(tex + size_t(y) * pitch), tw * 4);
    }
    const StockPaint* p = StockPaintOf(code);
    return p && PaintStock(code, *p, tex, pitch, tw, th, out, ow, oh);
}

// the bake on a thread of its own (a second or so on the headset: the render thread never waits for it). Start: the
// gun's texture (BGRA) for the held gun, once per key; take: 0 still baking, 1 done (out
// filled, once), -1 none for this gun. Render thread
struct StockBakeJob {
    std::atomic<int> state{0};
    std::vector<uint8_t> out;
    uint32_t w = 0, h = 0;
    std::string code;
};
std::set<std::string> g_baked;  // guns whose bake the renderer has taken (render thread)
std::map<uint64_t, std::shared_ptr<StockBakeJob>> g_bakes;
// a bake's key: the texture's content and the held gun (0: the gun alone). Not its address: every gun's texture loads at
// one address in turn, and one gun's at several
uint64_t VrStockKey(uint64_t content) {
    return (uint64_t(uint32_t(std::hash<std::string>{}(HeldGunCode()))) << 32 | 1) ^ content * 0x9E3779B97F4A7C15ull;
}
// the held gun's stock is painted from the texture it's drawn with, the HD pack's too
bool VrStockFromPack() { return StockPaintOf(HeldGunCode()) != nullptr; }
void VrStockBakeStart(uint64_t key, std::vector<uint8_t> tex, uint32_t pitch, uint32_t tw, uint32_t th) {
    if (g_bakes.count(key)) return;
    auto job = std::make_shared<StockBakeJob>();
    g_bakes[key] = job;
    std::string code = HeldGunCode();
    job->code = code;
    std::thread([job, code, tex = std::move(tex), pitch, tw, th] {
        perf::Background();
        bool ok = BakeStock(code, tex.data(), pitch, tw, th, job->out, job->w, job->h);
        if (ok) TestEvent("stock:" + code);
        job->state = ok ? 1 : -1;
    }).detach();
}
int VrStockBakeTake(uint64_t key, std::vector<uint8_t>& out, uint32_t& w, uint32_t& h) {
    auto it = g_bakes.find(key);
    if (it == g_bakes.end()) return -1;
    int st = it->second->state;
    if (st == 1) {
        out.swap(it->second->out);
        w = it->second->w, h = it->second->h;
        it->second->state = 2;  // taken
        g_baked.insert(it->second->code);
    }
    return st == 2 ? -1 : st;
}

// render thread: the stock drawn with this gun draw, if the held gun gets one and this is the draw its pistol grip is
// in (the stock takes that texture's black): vertices as the gun's (36 bytes), 16 bit indices
bool VrStock(const uint8_t* vb, uint32_t stride, uint32_t vbytes, const void* indices, bool index16, uint32_t count,
             int32_t base, bool strip, const uint8_t*& verts, uint32_t& vbytes_out, const uint16_t*& idx,
             uint32_t& icount) {
    if (stride != 36 || !vb || !indices) return false;
    std::string code = HeldGunCode();
    if (VrGunAway()) {
        // phase 6: the gun away: a grenade in the hand (the M67, on the gun's biggest draw), or nothing
        static std::map<std::string, uint32_t> biggest;
        uint32_t& big = biggest[code];
        big = std::max(big, count);
        if (!VrGrenadeInHand() || count != big) return false;
        static const StockMesh m67 = MakeM67();
        verts = m67.verts.data(), vbytes_out = uint32_t(m67.verts.size());
        idx = m67.idx.data(), icount = uint32_t(m67.idx.size());
        return true;
    }
    const StockMesh* m = StockOf(code);
    if (!m) return false;
    static std::map<std::pair<std::string, uint32_t>, bool> has_grip;
    auto key = std::make_pair(code, count);
    auto it = has_grip.find(key);
    if (it == has_grip.end()) {
        int root = GunRoot(code);
        bool found = false;
        for (uint32_t i = 0; i < count && !found; i++) {
            int64_t v = int64_t(index16 ? static_cast<const uint16_t*>(indices)[i] : static_cast<const uint32_t*>(indices)[i]) + base;
            if (v < 0 || (uint64_t(v) + 1) * stride > vbytes) continue;
            const uint8_t* p = vb + size_t(v) * stride;
            float pos[3];
            int16_t ix;
            std::memcpy(pos, p, 12);
            std::memcpy(&ix, p + 16, 2);
            found = ix == root && p[12] > 250 && pos[1] < -0.05f && pos[2] > -0.12f && pos[2] < 0;
        }
        it = has_grip.emplace(key, found).first;
        LOGR("vr gun: %s stock %s the draw of %u indices", code.c_str(), found ? "with" : "not with", count);
    }
    if (!it->second) return false;
    verts = m->verts.data(), vbytes_out = uint32_t(m->verts.size());
    idx = m->idx.data(), icount = uint32_t(m->idx.size());
    // dev_stockcut in the app folder: index ranges "from to" (fractions of the stock's triangles, both windings
    // kept), each drawn alone in turn for 3 s, to find a part by
    static const std::vector<std::array<float, 2>> dev_cut = [] {
        std::vector<std::array<float, 2>> v;
        std::ifstream f(app::ExeDir() / "dev_stockcut");
        for (float a, b; f >> a >> b;) v.push_back({a, b});
        return v;
    }();
    if (!dev_cut.empty()) {
        static const auto t0 = std::chrono::steady_clock::now();
        size_t i = size_t(std::chrono::duration<float>(std::chrono::steady_clock::now() - t0).count() / 3) % dev_cut.size();
        static std::map<std::pair<const StockMesh*, size_t>, std::vector<uint16_t>> cut;
        auto k = std::make_pair(m, i);
        if (!cut.count(k)) {
            size_t tris = m->idx.size() / 6, a = size_t(dev_cut[i][0] * tris), b = size_t(dev_cut[i][1] * tris);
            auto& v = cut[k];
            v.assign(m->idx.begin() + a * 3, m->idx.begin() + b * 3);
            v.insert(v.end(), m->idx.begin() + (tris + a) * 3, m->idx.begin() + (tris + b) * 3);
        }
        static size_t told = SIZE_MAX;
        if (told != i) told = i, LOGR("vr gun: dev_stockcut %.3f %.3f", dev_cut[i][0], dev_cut[i][1]);
        idx = cut[k].data(), icount = uint32_t(cut[k].size());
    }
    return true;
}

// render thread: a gun draw's texture (BGRA rows) saved for dev_dumpgun (dumps/tex_<code>_<key>_<w>x<h>.bgra)
void VrDumpGunTexture(uint32_t key, const uint8_t* px, uint32_t pitch, uint32_t w, uint32_t h) {
    std::filesystem::create_directories(app::ExeDir() / "dumps");
    char name[96];
    std::snprintf(name, sizeof(name), "tex_%s_%08X_%ux%u.bgra", HeldGunCode().c_str(), key, w, h);
    std::ofstream f(app::ExeDir() / "dumps" / name, std::ios::binary);
    for (uint32_t y = 0; y < h; y++) f.write(reinterpret_cast<const char*>(px + size_t(y) * pitch), w * 4);
    LOGR("vr gun: dev_dumpgun texture %s", name);
}
// render thread, the gun's draw (any gun): dev_dumpgun saves it once a gun and draw (dumps/gun_<code>_<count>.bin:
// vertex count, index count, 16-bit, base, strip; the vertices; the indices) to model from. A draw swapped for
// another (none now: the M249 Para was scrapped, user); false: as it is
// (user 2026-12-18) the AK as the real rifle: blackVR's way (MIT), the gun drawn mirrored across its bore (x 0: the
// mesh's +x is the player's left), its charging handle and port on the right. VR SETTINGS, WEAPONS, AK-47: ORIGINAL
// GAME DESIGN keeps the game's. Its rack and port (vr_reload.cpp, PortOf) go across with it
// any thread: hand h's elbow from the headset's body tracking (local space); false none (xr.cpp)
bool VrTrackedElbow(int h, float* elbow, float* shoulder) { return xr::Active() && xr::Elbow(h, elbow, shoulder); }
bool AkMirrored() { return xr::Active() && IsAk(HeldGunCode()) && !Opt().vr_ak_original; }

// the AK draw's mirrored copy: x and the packed normal's x turned (offset 24, 11 bits), the same index format and
// topology with the winding turned (a list's second and third swapped; a strip led by its first index again, each
// triangle's place in it one on). Kept per draw (its counts), the game's vertices being the bind pose
bool MirrorAk(const uint8_t* vb, uint32_t stride, uint32_t vbytes, const void* indices, bool index16, uint32_t count,
              bool strip, const uint8_t*& out_v, uint32_t& out_vbytes, const void*& out_i, uint32_t& out_icount) {
    struct Copy { std::vector<uint8_t> v, i; uint32_t icount; uint64_t sig; };
    static std::map<std::pair<uint32_t, uint32_t>, Copy> copies;
    uint64_t sig = 1469598103934665603ull;
    for (uint32_t k = 0; k < std::min<uint32_t>(vbytes, 4096); k++) sig = (sig ^ vb[k]) * 1099511628211ull;
    Copy& c = copies[{vbytes, count}];
    if (c.sig != sig || c.v.empty()) {
        c.sig = sig;
        c.v.assign(vb, vb + vbytes);
        for (size_t o = 0; o + 36 <= c.v.size(); o += stride) {
            float x;
            std::memcpy(&x, &c.v[o], 4), x = -x, std::memcpy(&c.v[o], &x, 4);
            uint32_t pn;
            std::memcpy(&pn, &c.v[o + 24], 4);
            pn = (pn & ~0x7FFu) | (uint32_t(-int32_t(pn & 0x7FF)) & 0x7FF);
            std::memcpy(&c.v[o + 24], &pn, 4);
        }
        const size_t isz = index16 ? 2 : 4;
        const uint8_t* ib = static_cast<const uint8_t*>(indices);
        if (strip) {
            c.i.assign(ib, ib + isz);  // (the first again: a degenerate one ahead, every triangle's parity turned)
            c.i.insert(c.i.end(), ib, ib + size_t(count) * isz);
            c.icount = count + 1;
        } else {
            c.i.assign(ib, ib + size_t(count) * isz);
            for (uint32_t t = 0; t + 2 < count; t += 3)
                std::swap_ranges(c.i.begin() + (t + 1) * isz, c.i.begin() + (t + 2) * isz, c.i.begin() + (t + 2) * isz);
            c.icount = count;
        }
        static int told = 0;
        if (told++ < 8) LOGR("vr gun: the AK mirrored (a draw of %u indices, %s)", count, strip ? "strip" : "list");
    }
    out_v = c.v.data(), out_vbytes = uint32_t(c.v.size()), out_i = c.i.data(), out_icount = c.icount;
    return true;
}

// our stocks' shapes, for the guns others hold (weapons.cpp WorldGuns)
bool VrWorldStock(const std::string& code, worldguns::Stock& s) {
    if (code == "M16" || code == "BNS") s = {kM16StockPos, kM16StockNrm, kM16StockIdx, std::size(kM16StockPos) / 3, std::size(kM16StockIdx)};
    else if (code == "ASR") s = {kG36StockPos, kG36StockNrm, kG36StockIdx, std::size(kG36StockPos) / 3, std::size(kG36StockIdx)};
    else return false;
    return true;
}

// the held gun's draw with what the game left out or put in our stock's way (gun_mesh.h), kept per gun and draw: the
// M249's and the WA2000's right sides from their left's faces, and the G36C's own bar (32 triangles, its stock folded)
// taken away, which stood in our stock's windows
bool MendGun(const std::string& code, const uint8_t* vb, uint32_t vbytes, const void* indices, bool index16, uint32_t count,
             int32_t base, bool strip, const uint8_t*& out_v, uint32_t& out_vbytes, const void*& out_i,
             uint32_t& out_icount) {
    const bool m249 = code == "HVY" || code == "HV5", wa = code == "SNR" || code == "SN5", g36 = code == "ASR" || code == "AS5";
    if ((!m249 && !wa && !g36) || count < 3000) return false;
    struct Mended {
        uint64_t sig = 0;
        bool ok = false;
        gunmesh::Added a;
    };
    static std::map<std::tuple<std::string, uint32_t, uint32_t>, Mended> kept;
    // (the code runs a few frames ahead of the gun drawn: another gun's mesh is another entry, or another sig, and left
    // alone: far fewer triangles found on it, 0 to 590 where the WA2000 has 1597, the M249 637, the G36C 32)
    uint64_t sig = 1469598103934665603ull;
    for (uint32_t k = 0; k < std::min<uint32_t>(vbytes, 4096); k++) sig = (sig ^ vb[k]) * 1099511628211ull;
    Mended& m = kept[{code, vbytes, count}];
    if (m.sig != sig) {
        m = {}, m.sig = sig;
        size_t n = 0;
        if (g36) {
            const float lo[3] = {-0.0135f, 0.031f, -0.26f}, hi[3] = {0.0135f, 0.0695f, -0.1105f};
            m.a.v.assign(vb, vb + vbytes);
            n = gunmesh::Fold(m.a.v, indices, index16, count, base, strip, 75, lo, hi);
            m.ok = n >= 20;
        } else {
            // the WA2000's writing: its receiver's plate, its fore-end's carving
            static const gunmesh::Writing kWa[] = {{-0.0340f, 0.0297f, 0.0139f, 0.0365f}, {0.1375f, 0.0080f, 0.1835f, 0.0232f}};
            // the M249's gun and its cover; the WA2000's gun, and its ejection port's rim but not the bolt's handle
            m.ok = gunmesh::Fill(vb, vbytes, indices, index16, count, base, strip, [&](int bone, const float* c) {
                return m249 ? bone == 90 || bone == 93 : bone == 75 || (bone == 84 && c[0] < 0.0135f);
            }, m.a, kWa, wa ? 2 : 0);
            n = m.a.filled, m.ok = m.ok && n >= (wa ? 1000 : 300);
        }
        LOGR("vr gun: %s mended (a draw of %u indices, %s): %zu triangles %s%s", code.c_str(), count, strip ? "strip" : "list",
             n, g36 ? "of its folded bar gone" : "copied across", m.ok ? "" : ": not this gun's, left as it is");
    }
    if (!m.ok) return false;
    out_v = m.a.v.data(), out_vbytes = uint32_t(m.a.v.size());
    if (g36) out_i = indices, out_icount = count;
    else out_i = m.a.i.data(), out_icount = m.a.icount;
    return true;
}

bool VrMirror(const uint8_t* vb, uint32_t stride, uint32_t vbytes, const void* indices, bool index16, uint32_t count,
              int32_t base, bool strip, const uint8_t*& out_v, uint32_t& out_vbytes, const void*& out_i,
              uint32_t& out_icount) {
    if (stride != 36 || !vb || !indices || !count) return false;
    if (AkMirrored()) return MirrorAk(vb, stride, vbytes, indices, index16, count, strip, out_v, out_vbytes, out_i, out_icount);
    // the SPAS's stock bent open (vr_spas.cpp): its vertices only, the indices as drawn
    if (VrSpasBend(HeldGunCode(), vb, stride, vbytes, indices, index16, count, out_v, out_vbytes)) {
        out_i = indices, out_icount = count;
        return true;
    }
    static const bool dump = std::filesystem::exists(app::ExeDir() / "dev_dumpgun");
    const std::string code = HeldGunCode();
    static std::set<std::pair<std::string, uint32_t>> dumped;
    if (dump && dumped.insert({code, count}).second) {
        std::filesystem::create_directories(app::ExeDir() / "dumps");
        std::ofstream f(app::ExeDir() / "dumps" / ("gun_" + code + "_" + std::to_string(count) + ".bin"),
                        std::ios::binary);
        int32_t head[5] = {int32_t(vbytes / stride), int32_t(count), index16, base, strip};
        f.write(reinterpret_cast<const char*>(head), sizeof(head));
        f.write(reinterpret_cast<const char*>(vb), std::streamsize(vbytes / stride) * stride);
        f.write(static_cast<const char*>(indices), std::streamsize(count) * (index16 ? 2 : 4));
        LOGR("vr gun: dev_dumpgun %s draw of %u indices", code.c_str(), count);
    }
    return MendGun(code, vb, vbytes, indices, index16, count, base, strip, out_v, out_vbytes, out_i, out_icount);
}

// render thread, each gun draw: the held gun's parts noted (a new gun's measured shapes start again)
void VrNoteHeldGun() {
    int bone, slide, bullets;
    float travel, mag_mid[3], mag_up[3], mag_top, mag_bottom;
    bool measure;
    if (VrGunParts(bone, slide, travel, mag_mid, mag_up, measure, mag_top, mag_bottom, bullets))
        NoteGun(bone, slide, travel, mag_mid, mag_up, mag_top, mag_bottom, bullets);
}

// render thread: a drop waiting to be copied from the held gun's draw (vulkan.cpp): its id and the bones its
// triangles are on. One not copied within 3 s (its gun put away at once) goes
bool VrDropToCapture(uint32_t& id, int* rows, int& nrows) {
    const std::string code = HeldGunCode();
    const auto now = std::chrono::steady_clock::now();
    for (auto it = g_drops.begin(); it != g_drops.end();) {
        if (!it->captured && now - it->at > std::chrono::seconds(3)) {
            LOGR("vr reload: magazine %u never seen in its gun's draw: gone", it->id);
            it = g_drops.erase(it);
            continue;
        }
        if (!it->captured && it->code == code) {
            id = it->id, nrows = it->nrows;
            std::memcpy(rows, it->rows, sizeof(int) * size_t(it->nrows));
            return true;
        }
        ++it;
    }
    return false;
}
void VrDropCaptured(uint32_t id, bool ok) {
    for (auto it = g_drops.begin(); it != g_drops.end(); ++it)
        if (it->id == id) {
            if (ok) it->captured = true;
            else g_drops.erase(it);
            return;
        }
}

// render thread: the drops to draw, by id (their copies vulkan.cpp keeps; ids it has that aren't listed it frees).
// A drop goes when every player is kDropGone from where it lies (the partner's feet when one's in this level), or
// when the level's play starts again
int VrDropsLive(uint32_t* ids, int max) {
    static double last_t = -1;
    const double lt = weapons::LevelSeconds();
    if (lt < last_t && !g_drops.empty()) {
        LOGR("vr reload: a new level's play: %zu dropped magazines gone", g_drops.size());
        g_drops.clear();
    }
    last_t = lt;
    float eye[3], partner[3], side[3] = {};
    bool have_eye, have_partner;
    {
        std::lock_guard lock(g_cam_lock);
        have_eye = g_cam.ok;
        if (have_eye) std::memcpy(eye, g_cam.rows[3], 12), std::memcpy(side, g_cam.rows[0], 12);
    }
    {
        std::lock_guard lock(g_partner_lock);
        have_partner = g_partner_ok;
        if (have_partner) std::memcpy(partner, g_partner_feet, 12);
    }
    auto far = [](const float* a, const float* b) {
        const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
        return d[0] * d[0] + d[1] * d[1] + d[2] * d[2] >= kDropGone * kDropGone;
    };
    int n = 0;
    for (auto it = g_drops.begin(); it != g_drops.end();) {
        if (have_eye && far(eye, it->rest) && (!have_partner || far(partner, it->rest))) {
            LOGR("vr reload: magazine %u (%s): every player %.0f m off, gone", it->id, it->code.c_str(), kDropGone);
            it = g_drops.erase(it);
            continue;
        }
        if (it->captured && n < max) ids[n++] = it->id;
        const float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - it->at).count();
        if (have_eye && !it->landed && t >= it->land) {
            it->landed = true;
            float d[3], right = 0;
            for (int i = 0; i < 3; i++) d[i] = it->rest[i] - eye[i], right -= d[i] * side[i];  // (the camera's row 0 points left)
            const float vy = it->v[1] - 9.8f * it->land;
            if (t < it->land + 0.5f && it->land > 0.05f)  // (not one that lay there as the game was stopped)
                VrMagLandSound(right, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), std::fabs(vy)), TestEvent("mag_landed");
        }
        ++it;
    }
    return n;
}

// render thread: a drop's bone matrices in a gun draw's constants (every bone row on it: only its own triangles are
// drawn), against this draw's gun pose
bool VrDropBones(uint32_t id, float yaw, float pitch, const float* frame, float (*c)[4]) {
    const Drop* d = nullptr;
    for (const Drop& x : g_drops)
        if (x.id == id) d = &x;
    if (!d) return false;
    CamSnap cam;
    {
        std::lock_guard lock(g_cam_lock);
        cam = g_cam;
    }
    float kr[9], kp[3];
    if (!cam.ok || !VrGunPose(yaw, pitch, frame, 1, kr, kp)) return false;
    float krs[9];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) krs[i * 3 + j] = kr[i * 3 + j] * (j == 1 ? 1.0f : -1.0f);  // K · S
    Aff Dinv = Inverse(FromRotPos(krs, kp));
    Aff b = Compose(Dinv, Compose(Inverse(CamToWorld(cam)), DropWorld(*d)));
    for (int k = 0; k + 2 < 132; k += 3) SetBone(c, k, b);
    // the M249's belt in its dropped box, where the disc's reload has it in the box ("bt102".. first pose); none, gone
    // (user 2026-12-09, video: on the box's pose alone its rounds lay where the tray is, apart from the box, on the floor)
    if (GripCode(d->code) == "HVY")
        for (int k = 0; k < 4; k++) {
            const RackGrip* g = FindGrip(d->code, ("bt" + std::to_string(kM249Rounds[k])).c_str());
            Aff gone{};
            for (int i = 0; i < 3; i++) gone.m[i * 4 + 3] = b.m[i * 4 + 3];
            // (user 2026-12-09 again: the drop's copy has the rounds alone, 175 triangles, its box is in another part
            // of the mesh: they fell to the floor by themselves. Never drawn in a drop)
            (void)g;
            SetBone(c, kM249Rounds[k], gone);
        }
    // (an AK's rounds sunk into the dropped magazine as into a held one: user 2026-12-07)
    if (IsAk(d->code)) {
        float up[3] = {0, 0.94f, -0.33f};  // (kAk's up, vr_reload.cpp)
        Normalize(up);
        Aff down = kIdentityAff;
        for (int i = 0; i < 3; i++) down.m[i * 4 + 3] = -up[i] * kAkRoundsSink;
        // ours (VrDropAkRounds, drawn with the drop) where the game's would be; the game's in the copy hidden
        SetBone(c, kAkRoundBone, Compose(b, down));
        if (d->rounds <= 0) AkRoundsGone(c);
        Aff gone{};
        for (int i = 0; i < 3; i++) gone.m[i * 4 + 3] = b.m[i * 4 + 3];
        SetBone(c, 87, gone);
    }
    return true;
}

// render thread: a dropped AK magazine's rounds, ours (user 2026-12-08: the same rounds as in the hand), drawn with the
// drop's bones (VrDropBones: on kAkRoundBone); false: not an AK's, or ours not made yet
bool VrDropAkRounds(uint32_t id, const uint8_t*& verts, uint32_t& vbytes, const uint16_t*& idx, uint32_t& count) {
    const Drop* d = nullptr;
    for (const Drop& x : g_drops)
        if (x.id == id) d = &x;
    if (!d || !IsAk(d->code) || d->rounds <= 0) return false;
    const StockMesh* m = StockOf(d->code);
    if (!m || m->idx.empty()) return false;
    verts = m->verts.data(), vbytes = uint32_t(m->verts.size()), idx = m->idx.data(), count = uint32_t(m->idx.size());
    return true;
}

// ---- the magazines on the chest (vr_chest.cpp) ---------------------------------------------------------------------
// render thread, the held gun's draw: where its row's model comes from. rows: the bones its triangles are on in this
// draw (0: ours instead, verts..count), own: the own texture it takes (0 the gun's). false: not this gun's
bool VrChestModel(const ChestRow& r, int* rows, int& nrows, const uint8_t*& verts, uint32_t& vbytes, const uint16_t*& idx,
                  uint32_t& count, int& own) {
    const std::string code = HeldGunCode();
    nrows = 0, own = 0, verts = nullptr;
    if (code.empty() || (r.code != code && !(r.code == "B203" && code == "BNS"))) return false;
    const bool nade = r.kind == ChestKind::kGrenade;
    if (nade || (r.kind == ChestKind::kShell && (code == "SHG" || code == "SH5"))) {
        const StockMesh* m = StockOf(nade ? "GRL" : code);
        if (!m || m->idx.empty()) return false;
        verts = m->verts.data(), vbytes = uint32_t(m->verts.size()), idx = m->idx.data(), count = uint32_t(m->idx.size());
        own = nade ? 2 : 0;
        return true;
    }
    int bone, slide, bullets;
    float travel, mid[3], up[3], top, bottom;
    bool measure;
    if (!VrGunParts(bone, slide, travel, mid, up, measure, top, bottom, bullets) || bone < 0) return false;
    rows[nrows++] = bone;
    if (r.kind == ChestKind::kLoader)
        for (int k = 12; k <= 27 && nrows < 8; k += 3) rows[nrows++] = k;
    else if (bullets >= 0 && !IsAk(code)) rows[nrows++] = bullets;  // (the AK's are ours: VrChestAkRounds)
    return true;
}
// a copied model's frame in its mesh: its up (the well's way), its box's middle, its width across the row
void VrChestMeasure(ChestKind kind, const uint8_t* v, uint32_t stride, uint32_t bytes, float* mid, float* up) {
    up[0] = 0, up[1] = 0, up[2] = 1;  // shells, loaders and grenades lie along the barrel
    if (kind == ChestKind::kMagazine || kind == ChestKind::kFlat || kind == ChestKind::kBox) {
        int bone, slide, bullets;
        float travel, m[3], top, bottom;
        bool measure;
        if (!VrGunParts(bone, slide, travel, m, up, measure, top, bottom, bullets)) up[0] = 0, up[1] = 1, up[2] = 0;
    }
    const float zero[3] = {};
    const Aff f = MagFrame(zero, up);
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    for (uint32_t o = 0; o + stride <= bytes; o += stride) {
        float p[3];
        std::memcpy(p, v + o, 12);
        for (int j = 0; j < 3; j++) {
            const float a = f.m[j] * p[0] + f.m[4 + j] * p[1] + f.m[8 + j] * p[2];
            lo[j] = std::min(lo[j], a), hi[j] = std::max(hi[j], a);
        }
    }
    for (int i = 0; i < 3; i++) {
        mid[i] = 0;
        for (int j = 0; j < 3; j++) mid[i] += f.m[i * 4 + j] * (lo[j] + hi[j]) / 2;
    }
    VrChestWidth(kind == ChestKind::kFlat ? hi[0] - lo[0] : hi[2] - lo[2]);
    LOGR("vr chest: %s, %.3f x %.3f x %.3f m (across, up, front)", HeldGunCode().c_str(), hi[0] - lo[0], hi[1] - lo[1],
         hi[2] - lo[2]);
}
bool VrHandPose(int h, float* A, float* pos) { return HandPose(h, A, pos); }
// the left arm as last drawn (its wrist, its way to the hand, the palm's), carried on with its controller since: any thread
bool VrPouchArm(float* wrist, float* way, float* palm) {
    float w[3], v[3], p[3], H0[9], h0[3], H[9], h[3];
    {
        std::lock_guard lock(g_wrist_lock);
        if (NowMs() - g_wrist_ms > 400) return false;
        std::memcpy(w, g_wrist_at, 12), std::memcpy(v, g_wrist_way, 12), std::memcpy(p, g_wrist_palm, 12);
        std::memcpy(H0, g_wrist_hand, sizeof H0), std::memcpy(h0, g_wrist_hand_at, 12);
    }
    if (!HandPose(0, H, h)) return false;
    auto carry = [&](const float* a, float* o) {  // H H0ᵀ a
        float l[3];
        for (int i = 0; i < 3; i++) l[i] = H0[i] * a[0] + H0[3 + i] * a[1] + H0[6 + i] * a[2];
        for (int i = 0; i < 3; i++) o[i] = H[i * 3] * l[0] + H[i * 3 + 1] * l[1] + H[i * 3 + 2] * l[2];
    };
    const float off[3] = {w[0] - h0[0], w[1] - h0[1], w[2] - h0[2]};
    carry(off, wrist), carry(v, way), carry(p, palm);
    for (int i = 0; i < 3; i++) wrist[i] += h[i];
    return true;
}
// the cards' pouch (vr_cards.cpp): its parts' bones in this gun draw's constants
bool VrCardsBones(float yaw, float pitch, const float* frame, float (*c)[4]) {
    float m[kCardParts][12], kr[9], kp[3];
    if (!CardsParts(m) || !VrGunPose(yaw, pitch, frame, 1, kr, kp)) return false;
    float krs[9];
    for (int a = 0; a < 3; a++)
        for (int j = 0; j < 3; j++) krs[a * 3 + j] = kr[a * 3 + j] * (j == 1 ? 1.0f : -1.0f);  // K · S
    const Aff Dinv = Inverse(FromRotPos(krs, kp));
    const float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    const float U[9] = {cy, sy * sp, sy * cp, 0, cp, -sp, -sy, cy * sp, cy * cp};
    for (int k = 0; k < 44; k++) {
        const float* p = m[std::min(k, kCardParts - 1)];
        Aff b;
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 4; j++) b.m[i * 4 + j] = U[i] * p[j] + U[3 + i] * (p[4 + j] + (j == 3 ? xr::kEyeRaise + VrViewLift() : 0)) + U[6 + i] * p[8 + j];
        SetBone(c, k * 3, Compose(Dinv, b));
    }
    return true;
}
// one of the row's bone matrices in this gun draw's constants: standing upright, its flat side to the chest and its
// front to the player's right, as the left hand takes it (the P90's long one on end, its marked face to
// the player, the feeding face's bare)
bool VrChestBones(const ChestRow& r, int i, const float* mid_m, const float* up_m, float yaw, float pitch,
                  const float* frame, float (*c)[4]) {
    float kr[9], kp[3];
    if (!VrGunPose(yaw, pitch, frame, 1, kr, kp)) return false;
    float krs[9];
    for (int a = 0; a < 3; a++)
        for (int j = 0; j < 3; j++) krs[a * 3 + j] = kr[a * 3 + j] * (j == 1 ? 1.0f : -1.0f);  // K · S
    const Aff Dinv = Inverse(FromRotPos(krs, kp));
    const float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    const float U[9] = {cy, sy * sp, sy * cp, 0, cp, -sp, -sy, cy * sp, cy * cp};
    const float right[3] = {std::cos(r.yaw), 0, -std::sin(r.yaw)}, ahead[3] = {-std::sin(r.yaw), 0, -std::cos(r.yaw)};
    const float top[3] = {0, 1, 0};
    const float* ul = r.kind == ChestKind::kFlat ? ahead : top;
    const float* fl = r.kind == ChestKind::kFlat ? top : right;
    const float pl[3] = {r.at[i][0], r.at[i][1] + xr::kEyeRaise + VrViewLift(), r.at[i][2]};
    float up[3], front[3], mid[3], x[3];
    for (int k = 0; k < 3; k++) {
        up[k] = U[k] * ul[0] + U[3 + k] * ul[1] + U[6 + k] * ul[2];
        front[k] = U[k] * fl[0] + U[3 + k] * fl[1] + U[6 + k] * fl[2];
        mid[k] = U[k] * pl[0] + U[3 + k] * pl[1] + U[6 + k] * pl[2];
    }
    Cross(up, front, x);
    const Aff b = Compose(Dinv, Compose(Frame3(x, up, front, mid), Inverse(MagFrame(mid_m, up_m))));
    for (int k = 0; k + 2 < 132; k += 3) SetBone(c, k, b);
    if (IsAk(r.code)) {  // our rounds on it, sunk as in the hand
        float u[3] = {up_m[0], up_m[1], up_m[2]};
        Normalize(u);
        Aff down = kIdentityAff;
        for (int k = 0; k < 3; k++) down.m[k * 4 + 3] = -u[k] * kAkRoundsSink;
        SetBone(c, kAkRoundBone, Compose(b, down));
    }
    return true;
}
bool VrChestAkRounds(const ChestRow& r, const uint8_t*& verts, uint32_t& vbytes, const uint16_t*& idx, uint32_t& count) {
    if (!IsAk(r.code)) return false;
    const StockMesh* m = StockOf(r.code);
    if (!m || m->idx.empty()) return false;
    verts = m->verts.data(), vbytes = uint32_t(m->verts.size()), idx = m->idx.data(), count = uint32_t(m->idx.size());
    return true;
}

// render thread, the gun's draw drawn again for the magazine in the off hand (while the gun's own is in the gun,
// falling, or gone): every bone collapsed but the magazine's, which is put on the palm. false: no second draw
void M203Bones(float (*c)[4]);  // below: our M203 round on its own bone, the game's hidden
bool VrHandMag(float yaw, float pitch, const float* frame, float (*c)[4]) {
    int state = VrMagState();
    if (!(state == 3 || (state == 2 && VrMagInsert() < 0))) return false;
    int bone, slide, bullets;
    float travel, mag_mid[3], mag_up[3], mag_top, mag_bottom;
    bool measure;
    if (!VrGunParts(bone, slide, travel, mag_mid, mag_up, measure, mag_top, mag_bottom, bullets)) return false;
    float kr[9], kp[3];
    if (!VrGunPose(yaw, pitch, frame, 1, kr, kp)) return false;
    float krs[9];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) krs[i * 3 + j] = kr[i * 3 + j] * (j == 1 ? 1.0f : -1.0f);  // K · S
    Aff D = FromRotPos(krs, kp), Dinv = Inverse(D);
    const int part_root = VrPartRoot();  // a launcher's round, the SPAS's shell: the game may have hidden its bone
    Aff rest = Compose(D, Bone(c, part_root >= 0 ? part_root : bone));
    Aff b = Compose(Dinv, HandMag(yaw, pitch, rest));
    if (VrRevolver() && false) {  // (user 2026-12-18: blackVR's hold instead, HandMag; the game's grip kept for a while)
        // the speed loader as the game's own reload holds it (user 2026-12-09): the off hand where its controller has
        // it, the loader where the learned grip ("MGN:mag") has it against that hand (LayGrip then lays the hand's
        // fingers round it, the hand itself unmoved)
        const std::string code = HeldGunCode();
        const RackGrip* g = FindGrip(code, "mag");
        const int hand_bone = RigOf(code, 0).hand;
        Aff s{};
        bool fresh = false;
        {
            std::lock_guard lock(g_free_left_lock);
            fresh = g_free_left_code == code && SteadyMs() - g_free_left_ms < 200;
            s = g_free_left;
        }
        float lr[9], lp[3];
        if (g && fresh && VrGunPose(yaw, pitch, frame, 0, lr, lp))
            for (int i = 0; i < g->n; i++)
                if (g->bone[i] == hand_bone) {
                    const Aff hand = Compose(FromRotPos(lr, lp), s);  // C
                    b = Compose(Dinv, Compose(hand, Inverse(g->rel[i])));
                    static int told = 0;
                    if (told++ < 3) LOGR("vr reload: %s speed loader held as the game's reload holds it", code.c_str());
                    break;
                }
    }
    NoteDrawn(g_drawn_mag, Compose(D, b));  // (the hand rides it: LayGrip)
    // the rest collapsed onto the held part's own middle: a triangle partly on its bone stays on it (user
    // 2026-11-27: on the SPAS, collapsed to the shell bone's place, which the game parks off the gun, they reached
    // from the off hand across the view, a gun-like shape in the hand)
    Aff point{};
    float mid[3];
    Apply(b, mag_mid, mid);
    for (int i = 0; i < 3; i++) point.m[i * 4 + 3] = mid[i];
    {
        static int64_t told = 0;
        static const bool dev_hands = std::filesystem::exists(app::ExeDir() / "dev_fakehands");
        if (dev_hands && NowMs() - told > 2000) {
            told = NowMs();
            float d = 0, e = 0, mc[3], AC[9], hc[3];
            for (int i = 0; i < 3; i++) d += std::pow(point.m[i * 4 + 3] - Bone(c, bone).m[i * 4 + 3], 2.0f);
            Apply(D, mid, mc);  // (G to C)
            if (HandInCamera(yaw, pitch, 0, AC, hc, false))
                for (int i = 0; i < 3; i++) e += (mc[i] - hc[i]) * (mc[i] - hc[i]);
            float pp[3] = {};
            bool pin = VrPinchAt(pp);
            LOGR("vr gun: the held part's middle %.3f m from its bone's place, %.3f m from the palm; pinch %d %.3f %.3f "
                 "%.3f (ok %d)", std::sqrt(d), std::sqrt(e), int(pin), pp[0], pp[1], pp[2], int(g_pinch_ok.load()));
            // where the held part's box is drawn, in the left controller's axes from its grip (x right, y up, z back):
            // its middle (the measured one) and the ends of its box along the mesh's x, y and z, to set against the pinch
            for (const auto& [key, shape] : g_mag_shapes) {
                if (int(key & 0xFFFF) != bone || !shape.ok) continue;
                auto ctl = [&](const float* m, float* o) {
                    float g[3], cc[3];
                    Apply(b, m, g);
                    Apply(D, g, cc);
                    for (int k = 0; k < 3; k++) {
                        o[k] = 0;
                        for (int i = 0; i < 3; i++) o[k] += AC[i * 3 + k] * (cc[i] - hc[i]);
                    }
                };
                float o[7][3], m[3];
                ctl(shape.mid, o[0]);
                for (int j = 0; j < 3; j++) {
                    std::memcpy(m, shape.mid, 12), m[j] = shape.lo[j], ctl(m, o[1 + j * 2]);
                    std::memcpy(m, shape.mid, 12), m[j] = shape.hi[j], ctl(m, o[2 + j * 2]);
                }
                LOGR("vr gun: held part in the left controller: mid %.3f %.3f %.3f; x ends %.3f %.3f %.3f / %.3f %.3f %.3f; "
                     "y ends %.3f %.3f %.3f / %.3f %.3f %.3f; z ends %.3f %.3f %.3f / %.3f %.3f %.3f (mesh %u)",
                     o[0][0], o[0][1], o[0][2], o[1][0], o[1][1], o[1][2], o[2][0], o[2][1], o[2][2], o[3][0], o[3][1],
                     o[3][2], o[4][0], o[4][1], o[4][2], o[5][0], o[5][1], o[5][2], o[6][0], o[6][1], o[6][2],
                     uint32_t(key >> 16));
            }
        }
    }
    for (int k = 0; k + 2 < 132; k += 3) SetBone(c, k, k == bone || k == bullets ? b : point);
    // (its rounds sunk into it as anywhere out of the gun: in the hand they stood over its lips, user 2026-12-07)
    if (bullets >= 0 && !VrRevolver()) SetMag(c, bone, bullets, b);
    if (VrRevolver()) {
        // the speed loader's six rounds (12..27, one piece with it in the mesh) all on it, as many as it holds: only
        // the first was, the rest collapsed (user: one round, or the last load's, in a loader from the chest)
        const int n = VrHandMagFresh() ? 6 : VrHandMagRounds();  // (a fresh one drawn full: blackVR's)
        for (int k = 12, i = 0; k <= 27; k += 3, i++) SetBone(c, k, i < n ? b : point);
    }
    if (GripCode(HeldGunCode()) == "HVY" && bone == kM249Box && VrHandMagRounds() > 0) {
        // the M249's belt on a box in the hand that has rounds (one from the chest, or pulled from the gun loaded:
        // user 2026-12-09), its four rounds where the disc's reload has them in the box (frame 95, "bt102".. first)
        for (int k = 0; k < 4; k++)
            if (const RackGrip* g = FindGrip(HeldGunCode(), ("bt" + std::to_string(kM249Rounds[k])).c_str()))
                SetBone(c, kM249Rounds[k], Compose(b, g->rel[0]));
    }
    M203Bones(c);
    AkRoundBones(c);  // (the AK's: ours on the held magazine too, the same as in the gun)
    if (IsAk(HeldGunCode()) && VrHandMagRounds() <= 0) AkRoundsGone(c);  // (an empty one: none)
    return true;
}

// game thread: take or let go of the gun with the off hand: a grip press within reach of where it holds the gun
// takes hold; letting go of the grip lets go, or with toggle grip the next press. On a long gun, holding it aims the
// barrel along the line between the hands
float g_fore_at[3];  // where the off hand takes the gun, C (game thread; dev_reload goes there)
bool g_fore_ok = false;
static int64_t g_pose_lost = 0;  // when the poses LeftHold needs were first missed (0: they're there)
float VrRackDistance();  // vr_reload.cpp
void LeftHold(const Frame& f) {
    float yaw, pitch, rot[9], pos[3], AC[9], hc[3];
    xr::Hand hand[2];
    float head[3];
    static bool was = false;
    bool on = g_left_on.load();
    bool near = false;
    if ((int(f.flags) & 3) == 3 && VrLookAngles(yaw, pitch) && xr::Hands(hand[0], hand[1], head) &&
        VrGunPose(yaw, pitch, &f.grip[0], 1, rot, pos) && HandInCamera(yaw, pitch, 0, AC, hc, false)) {
        float fore[3], d2 = 0;
        Rest(f, 0, fore);
        const bool grl = HeldGunCode() == "GRL";
        if (grl) {
            // (the grenade launcher: where its gripping hand is drawn, not the free hand's spot)
            std::lock_guard lock(g_lock);
            if (SteadyMs() - g_grl_grab_ms < 500) std::memcpy(fore, g_grl_grab, sizeof(fore));
        }
        for (int i = 0; i < 3; i++)
            g_fore_at[i] = rot[i * 3] * fore[0] + rot[i * 3 + 1] * fore[1] + rot[i * 3 + 2] * fore[2] + pos[i];
        // the grab point is where the hand is drawn on the gun, the game's palm there, on every gun (user
        // 2026-11-27: a stretch along the barrel, then the AK's moved back, both missed it)
        // (the AK's 10 cm ahead of the drawn hold along the barrel: the user's grips, logged in the gun's axes, landed
        // 9-29 cm along it from 10 cm behind, 2026-11-27; the drawn free palm is the controller's grip itself)
        float back = HeldGunCode().rfind("AK", 0) == 0 ? -0.10f : 0.0f, gv[3];
        for (int i = 0; i < 3; i++) {
            g_fore_at[i] -= rot[i * 3 + 2] * back;  // (the mesh's +z: along the barrel)
            gv[i] = hc[i] - g_fore_at[i];
        }
        // the remington's: its pump's middle. The game's free off hand waits 16 cm ahead of there on it, and the
        // grab point went there: gripping air took the pump, the hand drawn 11 cm behind (seen 2026-12-23)
        if (float pump[3]; GripCode(HeldGunCode()) == "RM1" && VrPumpAt(pump))
            for (int i = 0; i < 3; i++) g_fore_at[i] = pump[i], gv[i] = hc[i] - pump[i];
        // the AK's zone a little longer toward the muzzle, not moved (user 2026-11-27): a line from the point on
        // along the barrel, the hand measured from its nearest place on it
        // the M16's along its handguard (user 2026-12-01: grip it anywhere on it), an M4's long (18 cm, 7 in). "along"
        // is on rot's z, GunAxes' BACK: + toward the player. From 8 cm ahead of the drawn hold (its fore-grip 0.28 m
        // back from the muzzle) to 10 cm behind it: the 0..18 cm ahead the user found too far forward, moved 10 cm
        // (4 in) toward the player (user: "the whole grip point"; the last try went the wrong way, to 10-28 ahead)
        const std::string held = HeldGunCode();
        const bool m16 = held == "M16" || held == "M45";
        // the M249's from its point to 5 cm (2 in) back toward the trigger (user 2026-12-02)
        const bool m249 = held == "HVY" || held == "HV5";
        // (the grenade launcher's from its drawn hold on toward the muzzle: along's negative that way)
        const float longer = back < 0 ? kAkGrabLonger : m16 ? 0.10f : m249 ? 0.05f : 0,
                    shorter = m16 ? -0.08f : grl ? -kLauncherGrabAhead : held == "RPG" ? -kRpgGrabAhead : 0;
        float along = std::clamp(gv[0] * rot[2] + gv[1] * rot[5] + gv[2] * rot[8], shorter, longer);
        for (int i = 0; i < 3; i++) d2 += (gv[i] - rot[i * 3 + 2] * along) * (gv[i] - rot[i * 3 + 2] * along);
        // the hand from the grab point in the gun's axes (cm: x side, y up, z along the barrel), for each press
        for (int k = 0; k < 3; k++) g_grab_off[k] = 100 * (rot[k] * gv[0] + rot[3 + k] * gv[1] + rot[6 + k] * gv[2]);
        g_fore_ok = true;
        // (a shotgun's: at its pump too, wherever the game's palm has gone, user 2026-12-02)
        const bool at_pump = VrNearPump();
        const float reach = Uzi(held) ? kUziReach : kReach;
        near = d2 < reach * reach || at_pump;
        // (the uzi's bolt is 8 cm from its grab point: the nearer of the two takes the hand)
        // (a pistol's slide the same, taken by the fingers on it, 2026-12-30)
        if (!on && (Uzi(held) || IsPistolCode(held)) && VrRackDistance() < std::sqrt(d2)) near = false;
        g_left_fore.store(at_pump ? 0.0f : std::sqrt(d2), std::memory_order_relaxed);
        float g = hand[0].grip;
        bool press = g > 0.6f && !was;
        was = g > 0.6f;
        // every grip press near the gun, for the next miss: how far from the fore-grip's stretch
        if (press && d2 < 0.3f * 0.3f)
            LOGR("vr gun: off hand grip %.1f cm from the fore-grip (side %.1f up %.1f along %.1f; reach %.0f), on %d, "
                 "mag %d, slide %d, racking %d, at the pump %d", std::sqrt(d2) * 100, g_grab_off[0], g_grab_off[1],
                 g_grab_off[2], kReach * 100, int(on), int(VrMagInHand()), int(VrSlideHeld()), int(VrRacking()),
                 int(at_pump));
        // a grip still held from a magazine seated or a handle let go of takes the fore-grip as the hand gets there
        // (user 2026-11-26: after a load the off hand couldn't grip; it took a fresh press)
        static bool carry = false;
        if (g < 0.4f) carry = false;
        else if (VrMagInHand() || VrSlideHeld()) carry = true;
        // (user 2026-12-23: a magazine going in never turns into a grip on the gun: not till the hand's off it, 0.4 s)
        static int64_t mag_until = 0;
        if (VrMagInHand() || g_seat_pinned.load(std::memory_order_relaxed)) mag_until = NowMs() + 400;
        const bool on_mag = NowMs() < mag_until;
        static const bool no_carry = std::filesystem::exists(app::ExeDir() / "dev_nocarry");  // (the fix's test)
        // (user 2026-12-30: forgiving) a hand shut up to 0.3 s before it gets there takes it, unless it took something else
        static int64_t early_at = 0;
        if (press) early_at = near ? 0 : NowMs();
        if (g < 0.5f || VrMagInHand() || VrSlideHeld() || VrRacking() || VrGrenadeInHand() || VrSilencerInHand() || VrPickupNear(0)) early_at = 0;
        const bool early = early_at && NowMs() - early_at < 300 && !on_mag;
        if (early && near && !on) LOG_FIRST(12, "vr gun: a grip shut %lld ms early takes the gun", (long long)(NowMs() - early_at));
        const bool take = press || early || (carry && !no_carry && !on_mag && !VrMagInHand() && !VrSlideHeld());
        // hold (the default): held while the grip is; toggle (VR settings): the next press lets go
        // (a grip held all along let go of the walther after 1-2 s, user 2026-12-01: let go only once the grip's been
        // under 0.4 for 0.15 s, and say why)
        bool toggle = Opt().vr_grip_toggle;
        static int64_t low_since = 0;
        if (g >= 0.4f) low_since = 0;
        else if (!low_since) low_since = NowMs();
        const bool released = toggle ? press : low_since && NowMs() - low_since >= (near ? 250 : 150);  // (longer with the hand still there: a loosened one)
        static const bool held_on = std::filesystem::exists(app::ExeDir() / "dev_lefton");  // (test hands: no let go)
        if (on && released && !held_on) {
            on = false;
            LOGR("vr gun: off hand let go: grip %.2f%s", g, toggle ? " (toggle press)" : "");
        } else if (!on && take && near && VrSpasHeld()) {
            carry = false;  // (the SPAS's stock in the hand: vr_spas.cpp)
        } else if (!on && take && near && VrSilencerSpot()) {
            carry = true;  // (let go of before its half second, the hand still shut and back at the hold: that)
        } else if (!on && take && near && VrRackOwed()) {
            // (user 2026-12-18) a rack owed: this grip is the handle's (vr_reload.cpp), not the fore-grip's
            carry = false;
            LOG_FIRST(6, "vr gun: off hand grip left to the owed rack");
        } else if (!on && take && near) {
            on = true, carry = false;
            xr::Pulse(0, 0.5f, 0.04f);
            if (grl) {
                // (the hand drawn where it took the tube: g_grab_off's along is + toward the player)
                const float took = std::clamp(-g_grab_off[2] / 100, kGrlTakeMin, kGrlTakeMax);
                g_grl_take_fwd.store(took, std::memory_order_relaxed);
                LOGR("vr gun: grenade launcher taken %.1f cm along the tube from its grab spot: drawn there", took * 100);
            }
        }
        static const bool fake_on = std::filesystem::exists(app::ExeDir() / "dev_lefton");  // held on, no hands
        if (fake_on) on = true;
        g_pose_lost = 0;
    } else {
        // a pose missed for a frame or two (the look angles, the hands, the gun's pose) doesn't let go: 0.3 s does
        if (!g_pose_lost) g_pose_lost = NowMs();
        if (on && NowMs() - g_pose_lost >= 300) {
            on = false;
            LOGR("vr gun: off hand let go: no pose for 0.3 s (flags %d)", int(f.flags));
        }
        g_left_fore.store(1e9f, std::memory_order_relaxed);
    }
    // a magazine in the off hand, or the slide in it: it can't hold the gun as well. The reload's zones (the magazine,
    // the chest) give way to the fore-grip within its reach (user 2026-11-26: after a reload, the magazine's zone took
    // every grip at the AK's and shotguns' fore-ends). A pump or the M203's tube is worked from the fore-grip, held:
    // only the slide or handle in the hand counts (user 2026-11-26: VrRackHeld, the pump's too, let go of every
    // fore-grip taken on a shotgun waiting for its pump, after any shot or a shell loaded)
    const bool was_on = on;
    const char* why = VrMagInHand() ? "a magazine or round in the hand" : VrSlideHeld() ? "the slide in the hand"
                                                                        : VrRacking() && !near ? "a reload zone" : nullptr;
    if (why) on = false, near = false;
    {
        static bool told_on = false;
        if (on != told_on) LOGR("vr gun: off hand %s the gun%s%s", on ? "on" : "off", why && was_on ? ": " : "",
                                why && was_on ? why : "");
        told_on = on;
    }
    g_left_on.store(on);
    // (the walther's drawn hold is 2 cm ahead of its handle since it moved back, user 2026-12-01: it lost its aim by
    // the off hand; the line is the controllers', far enough apart)
    const std::string aim_code = HeldGunCode();
    const bool walther = aim_code == "SNR" || aim_code == "SN5";
    SetTwoAim(on && (f.fore >= 0.05f || walther));  // a pistol's hands are too close to aim by
    // the left grip isn't the game's white button while it holds or is about to take something
    xr::TakeLeftGrip(on || near || VrPickupNear(0) || VrRacking() || VrMagInHand() || (VrGrenadeInHand() && VrGrenadeHand() == 0));
}

// game thread, the gun list about to be drawn: the gun's frame from this frame's muzzle, for the renderer
void NoteBarrel(X86Context& ctx);  // (below)
void VrGunFrame(X86Context& ctx) {
    float m[16];
    if (!Active() || !Muzzle(ctx, m)) {
        d3d::VrGunUsed(nullptr);
        g_left_on.store(false);
        xr::TakeLeftGrip(false);
        return;
    }
    {
        // the camera in the world, for a dropped magazine to stay where it fell (the renderer's latest)
        std::lock_guard lock(g_cam_lock);
        for (int r = 0; r < 4; r++) std::memcpy(g_cam.rows[r], Row(r), 12);
        g_cam.feet = Row(3)[1] - (G<float>(Player() + kStance) - 0.2f);
        g_cam.ok = true;
    }
    NoteBarrel(ctx);
    Frame f{}, live;
    float mc[3], left[3];
    ToCamera(m + 12, true, mc);
    ToCamera(m + 0, false, left);
    ToCamera(m + 4, false, f.up);
    ToCamera(m + 8, false, f.fwd);
    // the locator may carry a scale or a little shear: square it, the barrel kept
    Normalize(f.fwd);
    float right[3] = {-left[0], -left[1], -left[2]};
    Cross(right, f.fwd, f.up);  // up = right × fwd in a right handed frame (x right, y up, z back)
    Normalize(f.up);
    std::string code = weapons::HeldCode();
    VrScopeHeld(code);
    auto it = kGrips.find(code);
    const Grip& g = it == kGrips.end() ? kDefaultGrip : it->second;
    for (int i = 0; i < 3; i++) f.grip[i] = mc[i] - f.fwd[i] * g.back - f.up[i] * g.down;
    f.fore = g.back - g.fore;
    static const bool dev_two = std::filesystem::exists(app::ExeDir() / "dev_twohand");  // split any gun's arms
    f.flags = 1 + (g.two || dev_two ? 2 : 0) + 4 * CodeId(code);
    live = f;
    {
        // a worked gun once it's settled (its root held, g_root_rest): its frame as it was then, away from a shot.
        // The frame is the game's muzzle, which the game rocks with the gun after each shot; holding the gun's bones
        // alone left the gun turning in the hand with it (user: the walther still rocked; logged, its root 0.74 off
        // its rest for a second after a shot)
        static std::string held_code;
        static Frame held{};
        static bool have = false;
        static int64_t came_ms = 0;
        int wr, ws;
        if (code != held_code) have = false, held_code = code, came_ms = SteadyMs();
        if (WorkedGun(code, wr, ws)) {
            bool settled;
            {
                std::lock_guard rl(g_root_lock);
                settled = g_root_rest.ok && g_root_rest.code == code;
            }
            // (and not before the game's raise animation is done: a gun switched back to had its root's rest from
            // before, so the frame was held mid-raise, 45 degrees up for good, user 2026-11-26)
            if (const float* grip = RootGrip(code)) {
                // (the magnum's and the shotguns' worked out from the held root: the two can't differ)
                std::lock_guard rl(g_root_lock);
                if (!have && settled && g_root_rest.ok && g_root_rest.code == code) {
                    const Aff r = g_root_rest.root;
                    const float zf[3] = {0, 0, 1}, yu[3] = {0, 1, 0};
                    held = f, have = true;
                    Apply(r, grip, held.grip), RotOf(r, zf, held.fwd), RotOf(r, yu, held.up);
                    for (float* v : {held.grip, held.fwd, held.up}) v[0] = -v[0], v[2] = -v[2];  // G into C before K
                    Normalize(held.fwd), Normalize(held.up);
                    LOGR("vr gun: %s frame held at rest", code.c_str());
                }
            } else if (!have && settled && SteadyMs() - g_shot_ms.load() > 1500 && SteadyMs() - came_ms > 2000) {
                held = f, have = true;
                LOGR("vr gun: %s frame held at rest", code.c_str());
            }
            if (have) {
                std::memcpy(f.grip, held.grip, 12);
                std::memcpy(f.fwd, held.fwd, 12);
                std::memcpy(f.up, held.up, 12);
            }
        }
    }
    {
        std::lock_guard lock(g_lock);
        g_frame = f, g_frame_now = live;
        g_frame_live = RootGrip(code) ? live : f;
        if (code != g_code) {
            g_code = code;
            g_gun_fingers_open.store(false);  // a new weapon comes out held
            LOGR("vr gun: weapon %s, grip %.2f back %.2f down, fore-grip %.2f%s", code.c_str(), g.back, g.down, g.fore,
                 it == kGrips.end() ? " (default)" : "");
#ifndef __ANDROID__
            LoadDiscGrips();
#endif
        }
    }
    {
        float A[9], p[3];
        VrDualFrame(code, HandPose(0, A, p));
    }
    if (VrDualOn()) {
        // (the off hand has its own gun: nothing of this one's to hold)
        g_left_on.store(false), SetTwoAim(false), g_fore_ok = false;
        g_left_fore.store(1e9f, std::memory_order_relaxed);
        xr::TakeLeftGrip(true);
    } else {
        LeftHold(f);
    }
    {
        // STEADY GUNS: the hands with a gun in them (both on the one: firmer; the off hand alone: as it is)
        const int level = VrGunAway() ? 0 : int(Opt().vr_steady);
        const bool both = !VrDualOn() && g_left_on.load(std::memory_order_relaxed);
        xr::SetSteady(1, level, both);
        xr::SetSteady(0, both || VrDualOn() ? level : 0, both);
    }
    g_long_gun.store(!VrDualOn() && f.fore >= 0.05f && code != "SMG" && code != "SM5");  // (the uzi's one-handed: user)
    VrReloadTick();
    // the recoil, and its strongest per gun in the log for tuning
    float kick = G<float>(Player() + kRecoilKick);
    if (!std::isfinite(kick) || Opt().no_recoil || onslaught::Fx(onslaught::cStraight)) kick = 0;  // (a shot's lasts a frame there: hooks.cpp RecoilDecay)
    g_kick.store(kick, std::memory_order_relaxed);
    g_kick_no_turn.store(code == "SNR" || code == "SN5", std::memory_order_relaxed);
    static float most = 0;
    static std::string most_code;
    if (code != most_code) {
        if (most > 0) LOGR("vr gun: %s kicked up to %.2f degrees", most_code.c_str(), most);
        most = 0, most_code = code;
    }
    most = std::max(most, std::fabs(kick));
    d3d::VrGunUsed(&f.grip[0]);
}

// the gun is drawn in the hand (else head-locked as the game has it, and the melee swing hidden)
bool VrGunInHand() {
    if (!Active()) return false;
    float A[9], p[3];
    std::lock_guard lock(g_lock);
    return (int(g_frame.flags) & 1) && HandPose(1, A, p);
}

// game thread: a game-world matrix (d3d rows: axes, then the position) of something on the player's gun, moved with
// the gun to the hand. false (unmoved) when there is no hand or no frame yet
static bool g_aim_left = false;  // the shot being made is the left gun's (vr_dual.cpp)
void VrAimLeft(bool left) { g_aim_left = left; }
bool VrGunMap(float* m, bool axes) {
    float yaw, pitch, rot[9], pos[3];
    if (!Active() || !VrLookAngles(yaw, pitch)) return false;
    Frame f;
    {
        std::lock_guard lock(g_lock);
        f = g_frame_live;
    }
    if (!(g_aim_left ? VrDualPose(yaw, pitch, &f.grip[0], rot, pos) : VrGunPose(yaw, pitch, &f.grip[0], 1, rot, pos))) return false;
    for (int r = axes ? 0 : 3; r < 4; r++) {
        bool point = r == 3;
        float c[3], k[3];
        ToCamera(m + 4 * r, point, c);
        for (int i = 0; i < 3; i++)
            k[i] = rot[i * 3] * c[0] + rot[i * 3 + 1] * c[1] + rot[i * 3 + 2] * c[2] + (point ? pos[i] : 0);
        ToWorld(k, point, m + 4 * r);
    }
    return true;
}

// game thread: a grip press of the gun hand that wasn't a weapon switch opens or closes its fingers on the gun
void VrToggleGunFingers() { g_gun_fingers_open.store(!g_gun_fingers_open.load()); }

// the left hand holds the gun (any thread)
bool VrLeftOnGun() { return g_left_on.load(std::memory_order_relaxed); }
// game thread (hooks.cpp, the player's weapon update): the held gun's fire mode, 0 full auto, 1 burst, 2 single
void VrFireMode(int mode) { g_fire_mode.store(mode, std::memory_order_relaxed); }
float VrLeftFore() { return g_left_fore.load(std::memory_order_relaxed); }
// game thread: where the off hand takes the gun (C); false before the first gun frame
bool VrForeAt(float* c) {
    std::memcpy(c, g_fore_at, sizeof(g_fore_at));
    return g_fore_ok;
}
// game thread: the m203's tube opened on a fired round: its case drops out (vr_reload.cpp)
void VrM203CaseOut() {
    g_case_out_ms.store(SteadyMs());
    LOGR("vr gun: the m203's spent case out");
}

// a shot's buzz by gun: the light quick ones short and soft, the heavy ones long and hard (user: firing per weapon)
struct Feel {
    float amp, secs;
};
Feel ShotFeel(const std::string& code) {
    static const std::map<std::string, Feel> kFeel = {
        {"PST", {0.42f, 0.035f}}, {"PS5", {0.42f, 0.035f}},  // pistols
        {"GK1", {0.4f, 0.03f}},   {"GK5", {0.4f, 0.03f}},    // glock: lighter, quicker
        {"MGN", {0.85f, 0.08f}},  {"MG5", {0.85f, 0.08f}},   // the magnum: a slam
        {"SMG", {0.32f, 0.025f}}, {"SM5", {0.32f, 0.025f}},  // uzi: fast, a light rattle
        {"SM3", {0.3f, 0.022f}},  {"MC5", {0.3f, 0.022f}},   // mac-10: faster still
        {"MP1", {0.36f, 0.03f}},  {"MP5", {0.36f, 0.03f}},   // mp5
        {"P90", {0.34f, 0.028f}}, {"P95", {0.34f, 0.028f}},  // p90
        {"AK1", {0.62f, 0.05f}},  {"AK5", {0.62f, 0.05f}},   // ak-47: the heavier rifle round
        {"M16", {0.52f, 0.042f}}, {"M45", {0.52f, 0.042f}},  // m16
        {"BNS", {0.52f, 0.042f}},                            // m16 with the m203
        {"ASR", {0.5f, 0.04f}},   {"AS5", {0.5f, 0.04f}},    // g36
        {"HVY", {0.66f, 0.05f}},  {"HV5", {0.66f, 0.05f}},   // m249: heavy, sustained
        {"SNR", {0.9f, 0.09f}},   {"SN5", {0.9f, 0.09f}},    // wa2000
        {"SHG", {0.95f, 0.1f}},   {"SH5", {0.95f, 0.1f}},    // spas-12
        {"RM1", {0.95f, 0.11f}},  {"RM5", {0.95f, 0.11f}},   // remington 870
    };
    auto it = kFeel.find(code);
    return it == kFeel.end() ? Feel{0.5f, 0.05f} : it->second;
}

// game thread: a launcher's shot (coop_world.cpp's wraps of the player's rocket and launched grenade): a big shove,
// the rpg's the biggest, through both hands when the off hand's on it (user: bigger guns more)
void VrLauncherKick(bool rocket) {
    float amp = rocket ? 1.0f : 0.85f, secs = rocket ? 0.2f : 0.12f;
    xr::Pulse(1, amp, secs);
    if (VrLeftOnGun() || rocket) xr::Pulse(0, amp * 0.8f, secs);
    TestEvent(rocket ? "rocket_kick" : "grenade_kick");
}

// a light touch on a hand (reloading's steps, pickups: user, a sensation of touch); any thread
void VrTouch(int hand, float amp) { xr::Pulse(hand, amp, 0.018f); }

// game thread: the game's shot direction (from the camera along its view, spread added) turned from the head's view
// to the gun hand's: the drawn barrel is the hand's forward, so the shot follows it at any range. Mapping it with K
// instead carried the viewmodel's toe-in, a constant angle off the barrel that grew into a miss with distance
bool VrGunAim(float* dir) {
    float yaw, pitch, AC[9], hc[3];
    // kicked, as drawn: the game's direction doesn't carry its kick (logged against its camera: the M249 0.9 deg up
    // at no kick, 0.8 at 3.5), so the unkicked hand put sustained fire under the rising barrel (user: low at range)
    if (!Active() || !VrLookAngles(yaw, pitch) || !(g_aim_left ? DualInCamera(yaw, pitch, AC, hc) : HandInCamera(yaw, pitch, 1, AC, hc, true))) return false;
    float c[3], k[3];
    ToCamera(dir, false, c);
    for (int i = 0; i < 3; i++) k[i] = AC[i * 3] * c[0] + AC[i * 3 + 1] * c[1] + AC[i * 3 + 2] * c[2];
    ToWorld(k, false, dir);
    return true;
}

// game thread: the player's rocket (0x1E35F0's &matrix and &velocity, coop_world.cpp) out of the tube in the hand
// along its barrel (user: rockets didn't leave the tube): the matrix moved with the gun to the hand, the velocity
// turned onto the barrel, its speed kept. Copies in our own buffer (the game's may be its own live matrix), the
// arguments pointed there; false leaves them
bool VrLauncherAim(uint32_t& matrix, uint32_t& vel) {
    if (!matrix || !vel) return false;
    float m[16], v[3];
    std::memcpy(m, HostPtr(matrix), sizeof(m));
    std::memcpy(v, HostPtr(vel), sizeof(v));
    float speed = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (speed < 1e-3f || !VrGunMap(m, true)) return false;
    float d[3] = {v[0] / speed, v[1] / speed, v[2] / speed};
    if (!VrGunAim(d)) return false;
    if (float t[3]; ragdoll::DevTarget(t)) {  // dev_ragdoll_test: at its target
        for (int i = 0; i < 3; i++) d[i] = t[i] - m[12 + i];
        Normalize(d);
    }
    static const uint32_t buf = mem::AllocSystem(96, 16);
    float* h = static_cast<float*>(HostPtr(buf));
    std::memcpy(h, m, sizeof(m));
    for (int i = 0; i < 3; i++) h[16 + i] = d[i] * speed;
    matrix = buf, vel = buf + 64;
    static int logged = 0;
    if (logged++ < 4) LOGR("vr gun: rocket from the tube at %.2f %.2f %.2f, along %.2f %.2f %.2f", m[12], m[13], m[14], d[0], d[1], d[2]);
    return true;
}

// game thread: the player's launched grenade (0x1DCE60's &matrix and &velocity, coop_world.cpp: the grenade
// launcher's and the M16+M203's) out of the barrel in the hand, as the rocket (user 2026-12-04: neither came from its
// barrel): its place the muzzle as drawn, the M203's under the rifle's and back along it (its bore 6.6 cm under the
// rifle's in the mesh, y 0.0055 to 0.0715; its muzzle about 17 cm back); its velocity turned with the hand, its speed
// and lob kept. Copies in our own buffer; false leaves them
constexpr float kM203MuzzleBack = 0.17f, kM203MuzzleDown = 0.066f;
bool VrGrenadeAim(X86Context& ctx, uint32_t& matrix, uint32_t& vel) {
    const std::string held = weapons::HeldCode();
    if (!matrix || !vel || (held != "GRL" && held != "BNS")) return false;
    float m[16], v[4], mz[16];
    std::memcpy(m, HostPtr(matrix), sizeof(m));
    std::memcpy(v, HostPtr(vel), sizeof(v));
    const float speed = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (speed < 1e-3f) return false;
    const uint32_t eax = ctx.eax, edx = ctx.edx;
    const bool muzzle = Muzzle(ctx, mz);
    ctx.eax = eax, ctx.edx = edx;
    if (!muzzle || !VrGunMap(m, true) || !VrGunMap(mz, false)) return false;
    float d[3] = {v[0] / speed, v[1] / speed, v[2] / speed}, b[3], u[3];
    std::memcpy(b, Row(2), 12), std::memcpy(u, Row(1), 12);
    if (!VrGunAim(d) || !VrGunAim(b) || !VrGunAim(u)) return false;
    Normalize(b), Normalize(u);
    const bool m203 = held == "BNS";
    for (int i = 0; i < 3; i++)
        m[12 + i] = mz[12 + i] - (m203 ? b[i] * kM203MuzzleBack + u[i] * kM203MuzzleDown : 0.0f);
    if (float t[3]; ragdoll::DevTarget(t)) {  // dev_ragdoll_test: at its target
        for (int i = 0; i < 3; i++) d[i] = t[i] - m[12 + i];
        Normalize(d);
    }
    static const uint32_t buf = mem::AllocSystem(96, 16);
    float* h = static_cast<float*>(HostPtr(buf));
    std::memcpy(h, m, sizeof(m));
    for (int i = 0; i < 3; i++) h[16 + i] = d[i] * speed;
    h[19] = v[3];
    matrix = buf, vel = buf + 64;
    static int logged = 0;
    if (logged++ < 4)
        LOGR("vr gun: grenade from the %s at %.2f %.2f %.2f, along %.2f %.2f %.2f", m203 ? "m203" : "launcher", m[12],
             m[13], m[14], d[0], d[1], d[2]);
    return true;
}

bool VrScopeAimPoint(float dist, float* world);  // below: the scope's line this far out, in the world
bool VrReticleWay(float* w);                       // below: the reticle's line's way, in the world
bool VrScopeAtEye();                               // below: the scope's eyepiece at an eye (aiming through it)

// tests (coop_control.cpp gunstate): this player's gun as it's really held: its code, the eye, the feet, the gun hand's
// grip and axes (right, up, ahead), the muzzle as drawn, both controllers and whether the off hand's on the gun
std::string VrDevGunTrue(X86Context& ctx) {
    float m[16] = {}, p[3] = {}, r[3] = {}, u[3] = {}, f[3] = {}, l[3] = {}, lr[3] = {}, lu[3] = {}, lf[3] = {};
    const bool ok = Muzzle(ctx, m) && VrGunMap(m, true) && VrHandAxesWorld(1, p, r, u, f);
    VrHandAxesWorld(0, l, lr, lu, lf);
    float fc[3] = {}, fw[3] = {};
    if (VrForeAt(fc)) ToWorld(fc, true, fw);  // where the off hand takes it
    char b[900];
    const float *e = Row(3), *t = &G<float>(Player() + 0xA0);
    std::snprintf(b, sizeof b, "true ok=%d code=%s on=%d eye=%.4f,%.4f,%.4f feet=%.4f,%.4f,%.4f grip=%.4f,%.4f,%.4f right=%.4f,%.4f,%.4f "
                  "up=%.4f,%.4f,%.4f fwd=%.4f,%.4f,%.4f muzzle=%.4f,%.4f,%.4f mfwd=%.4f,%.4f,%.4f mup=%.4f,%.4f,%.4f left=%.4f,%.4f,%.4f fore=%.4f,%.4f,%.4f\n", ok, weapons::HeldCode().c_str(),
                  int(VrLeftOnGun()), e[0], e[1], e[2], t[0], t[1], t[2], p[0], p[1], p[2], r[0], r[1], r[2], u[0], u[1], u[2],
                  f[0], f[1], f[2], m[12], m[13], m[14], m[8], m[9], m[10], m[4], m[5], m[6], l[0], l[1], l[2], fw[0], fw[1], fw[2]);
    std::string s = b;
    {
        std::lock_guard lock(g_dev_drawn_lock);
        auto put = [&](const char* name, const float* v, int n) {
            s += name;
            for (int i = 0; i < n; i++) std::snprintf(b, sizeof b, "%s%.4f", i ? "," : "", v[i]), s += b;
        };
        put("drawn gun=", g_dev_gun, 12), put(" hand=", g_dev_hand, 12), put(" palm=", g_dev_palm, 3);
    }
    std::snprintf(b, sizeof b, " kick=%.3f shot_ms=%lld clip=%.15s\n", g_kick.load(), (long long)(SteadyMs() - g_shot_ms.load()), g_player_clip);
    return s + b;
}

}  // namespace game

// The player's bullet (0x1DB7B0; ecx its origin, stack: the gun, the direction, range, speed, flags; its one call
// for the player at 0x1DC0D1, black-seamless-coop's notes): in vr it leaves the muzzle as drawn in the hand, along
// the hand's aim, the game's spread kept. Other callers (co-op's ghosts) are left alone
// (coop_shots.cpp wraps 0x1DB7B0: this turns its origin and direction (ecx, [esp+8]) onto the hand first, then co-op
// takes the shot as aimed (user 2026-12-04: a partner's shots went where its head looked, taken before this, and missed
// on the host), then the game's)
void VrAimShot(X86Context& ctx) {
    using namespace game;
    uint32_t dir = R32(ctx.esp + 8);
    float m[16];
    if (Active() && R32(ctx.esp) == kFromPlayerShot && dir && Muzzle(ctx, m)) {
        float d[16] = {};
        std::memcpy(d, HostPtr(dir), 12);  // the muzzle as the position (moved with the gun), the direction aimed
        std::memcpy(d + 12, m + 12, 12);
        if (VrGunMap(d, false) && VrGunAim(d)) {
            {
                // every gun (user 2026-11-27/28: the AK left, the Uzi high and right, the WA2000 right): the game aims
                // from its flat gun toward its flat crosshair, a lean that lands differently per gun in the hand. The
                // shot is the barrel as drawn plus only the game's scatter: its direction against the game camera's
                // straight ahead, put on the barrel's own axes
                // (user 2026-12-04: the reticle still off the shots. The barrel is the hand's own axes (the reticle's,
                // VrReticle), not the game's muzzle mapped, which a worked gun's held frame turned off it; the scatter's
                // steady part, the lean, is taken off as its running mean per gun; and the long rifles' scatter is
                // a lot less in single shot, a little less in burst, as it was in full auto, the magnum's a lot less)
                float g[3];
                std::memcpy(g, HostPtr(dir), 12);
                Normalize(g);
                float cx[3], cy[3];
                std::memcpy(cx, Row(0), 12), std::memcpy(cy, Row(1), 12);
                Normalize(cx), Normalize(cy);
                float sx = g[0] * cx[0] + g[1] * cx[1] + g[2] * cx[2], sy = g[0] * cy[0] + g[1] * cy[1] + g[2] * cy[2];
                const std::string held = weapons::HeldCode();
                static std::string lean_code;
                static float lean[2] = {};
                static int lean_n = 0;
                if (held != lean_code) lean_code = held, lean[0] = lean[1] = 0, lean_n = 0;
                lean_n = std::min(lean_n + 1, kLeanShots);
                lean[0] += (sx - lean[0]) / float(lean_n), lean[1] += (sy - lean[1]) / float(lean_n);
                const bool pistol = IsPistolCode(held);
                float spread = SpreadScale(held, g_fire_mode.load(std::memory_order_relaxed));
                if (pistol) spread = VrLeftOnGun() ? 0.0f : kPistolOneHand;
                if (Uzi(held) && VrLeftOnGun()) spread *= 0.5f;  // (the second hand steadies it, as a pistol's)
                // (onslaught's DEAD STRAIGHT: none; a shotgun's pellets a third of theirs)
                const bool straight = onslaught::Fx(onslaught::cStraight);
                if (straight) spread = VrShellGun() ? 0.33f : 0.0f;
                sx = (sx - lean[0]) * spread, sy = (sy - lean[1]) * spread;
                // the hand's barrel, left and up in the world: the camera's own axes turned onto the hand (VrGunAim)
                float b[3], l[3], u[3];
                std::memcpy(b, Row(2), 12), std::memcpy(l, Row(0), 12), std::memcpy(u, Row(1), 12);
                if (VrGunAim(b) && VrGunAim(l) && VrGunAim(u)) {
                    Normalize(b), Normalize(l), Normalize(u);
                    // (the flash's light on the gun and arms: its way in the camera's own axes, left, up, forward)
                    VrFlashWay(Row(0)[0] * b[0] + Row(0)[1] * b[1] + Row(0)[2] * b[2],
                               Row(1)[0] * b[0] + Row(1)[1] * b[1] + Row(1)[2] * b[2],
                               Row(2)[0] * b[0] + Row(2)[1] * b[1] + Row(2)[2] * b[2]);
                    // every gun down the reticle's own line (a pistol's: its barrel as drawn), its scatter about it
                    // (user 2026-12-04: the rifles hit a few degrees right of the reticle at range)
                    float w[3];
                    const float bb[3] = {b[0], b[1], b[2]};
                    if (!g_aim_left && VrReticleWay(w) && w[0] * b[0] + w[1] * b[1] + w[2] * b[2] > 0.9f) {
                        std::memcpy(b, w, 12);
                        static int told_way = 0;
                        if (told_way < 6) {
                            told_way++;
                            float dot = std::clamp(w[0] * bb[0] + w[1] * bb[1] + w[2] * bb[2], -1.0f, 1.0f);
                            LOGR("vr gun: %s shot down the reticle's line, %.2f deg off the hand's", held.c_str(),
                                 std::acos(dot) * 57.2958f);
                        }
                    } else if (pistol) {
                        float bm[16];
                        std::memcpy(bm, m, sizeof(bm));
                        if (VrGunMap(bm, true)) {
                            float pw[3] = {bm[8], bm[9], bm[10]};
                            Normalize(pw);
                            if (pw[0] * b[0] + pw[1] * b[1] + pw[2] * b[2] > 0.9f) std::memcpy(b, pw, 12);
                        }
                    }
                    for (int i = 0; i < 3; i++) d[i] = b[i] + l[i] * sx + u[i] * sy;
                    if (IsLongRifle(held)) {
                        // the rifles' own scatter: by the shot's place in a quick string (kStringGap)
                        static int64_t last_ms = 0;
                        static int in_string = 0;
                        const int64_t now = SteadyMs();
                        in_string = now - last_ms > int64_t(kStringGap * 1000) ? 1 : in_string + 1;
                        last_ms = now;
                        const float cone = in_string == 1 || straight ? 0.0f : in_string <= 3 ? kBurstCone : kAutoCone;
                        if (cone > 0) {
                            static uint32_t seed = 0x2468ACE1u;
                            auto rnd = [] { seed = seed * 1664525u + 1013904223u; return float(seed >> 8) / float(1 << 24); };
                            const float a = rnd() * 6.2831853f, r = std::tan(std::sqrt(rnd()) * cone * 3.14159265f / 180);
                            for (int i = 0; i < 3; i++) d[i] += (l[i] * std::cos(a) + u[i] * std::sin(a)) * r;
                        }
                        static int told_string = 0;
                        if (told_string < 30) told_string++, LOGR("vr gun: %s shot %d of a string, within %.2f deg", held.c_str(), in_string, cone);
                    }
                }
                Normalize(d);
                static int told = 0;
                if (told < 20 && SteadyMs() - g_shot_ms.load() > 2000) {
                    told++;
                    LOGR("vr gun: %s shot, mode %d, scatter %.4f %.4f (x%.2f), lean %.4f %.4f", held.c_str(),
                         g_fire_mode.load(), sx, sy, spread, lean[0], lean[1]);
                }
            }
            // (only with the scope at the eye, user 2026-12-04: every gun's shots on its reticle; held off the eye, the
            // walther's go down the barrel's reticle like the rest)
            bool scoped = false;
            if (std::string code = weapons::HeldCode(); code == "SNR" || code == "SN5") {
                // the WA2000: down the scope's own line, from the scope, no scatter: on its reticle at any distance
                // (user 2026-12-09: it stopped hitting where the scope pointed; a point 40 m out was right only there,
                // and only with the scope at an eye)
                float o[3], t[3];
                if (VrScopeAimPoint(0.0f, o) && VrScopeAimPoint(100.0f, t)) {
                    for (int i = 0; i < 3; i++) d[12 + i] = o[i], d[i] = t[i] - o[i];
                    Normalize(d);
                    scoped = true;
                }
            }
            if (!scoped && !onslaught::Fx(onslaught::cStraight) && g_long_gun.load() && !VrLeftOnGun() && !Opt().vr_gunstock) {  // (a stock holds it steady)
                // one-handed: the shot off the barrel's line, anywhere within kOneHandSpread, more toward the middle
                static uint32_t seed = 12345;
                auto rnd = [] { seed = seed * 1664525u + 1013904223u; return float(seed >> 8) / float(1 << 24); };
                float a = rnd() * 6.2831853f, r = std::sqrt(rnd()) * kOneHandSpread * 3.14159265f / 180;
                float up[3] = {0, 1, 0}, s1[3], s2[3];
                if (std::fabs(d[1]) > 0.9f) up[0] = 1, up[1] = 0;
                s1[0] = d[1] * up[2] - d[2] * up[1], s1[1] = d[2] * up[0] - d[0] * up[2], s1[2] = d[0] * up[1] - d[1] * up[0];
                Normalize(s1);
                s2[0] = d[1] * s1[2] - d[2] * s1[1], s2[1] = d[2] * s1[0] - d[0] * s1[2], s2[2] = d[0] * s1[1] - d[1] * s1[0];
                float ca = std::cos(a) * std::sin(r), sa = std::sin(a) * std::sin(r), cr = std::cos(r);
                for (int i = 0; i < 3; i++) d[i] = d[i] * cr + s1[i] * ca + s2[i] * sa;
                Normalize(d);
            }
            if (float t[3]; ragdoll::DevTarget(t)) {  // dev_ragdoll_test: every shot at its target
                for (int i = 0; i < 3; i++) d[i] = t[i] - d[12 + i];
                Normalize(d);
            }
            static uint32_t buf = mem::AllocSystem(32, 16);
            float o[8] = {d[12], d[13], d[14], G<float>(ctx.ecx + 12), d[0], d[1], d[2], G<float>(dir + 12)};
            std::memcpy(HostPtr(buf), o, sizeof(o));
            ctx.ecx = buf;
            W32(ctx.esp + 8, buf + 16);
#if !defined(__ANDROID__)
            // its flash's light (vr_lights.cpp), a little ahead of the muzzle as drawn; none through a silencer
            // (the byte: +0x109 beside it is 1 through a burst)
            if (uint32_t weapon = 0; weapons::SuppressorHeld(weapon), !weapon || !G<uint8_t>(weapon + 0x108)) {
                const float at[3] = {o[0] + o[4] * 0.12f, o[1] + o[5] * 0.12f, o[2] + o[6] * 0.12f};
                MuzzleFlash(at, 1.0f, true);
            }
#endif
            // the kick in the hands, by gun (user: each its own, bigger guns more): its strength and length, a
            // little more as the game's kick builds in sustained fire; the off hand on the gun feels most of it
            Feel f = ShotFeel(weapons::HeldCode());
            float amp = std::min(f.amp + std::fabs(g_kick.load()) * 0.02f, 1.0f);
            xr::Pulse(g_aim_left ? 0 : 1, amp, f.secs);
            if (VrLeftOnGun()) xr::Pulse(0, amp * 0.75f, f.secs);
            if (!g_aim_left) g_shot_ms.store(SteadyMs());
            static int shots = 0;
            if (shots++ % 50 == 0) LOGR("vr gun: shot from the hand, direction %.2f %.2f %.2f", o[4], o[5], o[6]);

        }
    }
}

// ---- scopes (user, the design of 2026-11-20): the scope as a lens. Its view is drawn by a third replay of the frame
// (render_thread.cpp, vulkan.cpp: stereo::kScopeEye) from a camera at its eyepiece down the barrel, a narrow field,
// and each eye draws that picture inside the eyepiece's circle (the eyes' filter pass), turned level with the eye,
// a reticle over it, dark when the eye is off the scope's axis. So aiming is bringing the scope to the eye; the
// headset's view never zooms, and the game's own scope (its aim-in zoom and overlay) isn't used in VR. The
// Walther WA2000 (SNR, SN5) is the game's one scoped gun. dev_scope "up back radius [side]" (metres) moves the eyepiece
// for tuning; dev_scope_any draws the lens with the eye off its axis too (tests with dev_fakehands)
namespace game {
namespace {
// the eyepiece's centre from the grip, in the gun's frame: up its y, back along +z, right along x; its glass's
// radius (fitted to the WA2000 in the hand from headset shots, 2026-11-24; doubled, 2.2 to 4.4 cm, user 2026-12-04:
// it had to be held too close to the eye; then 70% smaller, 1.3 cm, user 2026-12-04: too big, unseen until far out;
// then back to the first 2.2 cm, user: too small. Seen right up at the eye either way: VrScopeLens's kLensNear)
struct ScopeFit {
    float up = 0.149f, back = -0.014f, radius = 0.022f, side = -0.029f;  // (kScopeMesh there, 2026-12-24; till a draw gives it)
};
const ScopeFit& Fit() {
    static const ScopeFit f = [] {
        ScopeFit s;
        std::ifstream in(app::ExeDir() / "dev_scope");
        float u, b, r, x;
        if (in >> u >> b >> r) s.up = u, s.back = b, s.radius = r;
        if (in >> x) s.side = x;
        return s;
    }();
    return f;
}
// the eyepiece's middle on the WA2000's own mesh (root 75: x the player's left, y up, z forward), measured on it: the
// ocular's rim is a ring of 32 vertices, x -0.0167..0.0180, y 0.0992..0.1339, at z -0.044 (user 2026-12-24: the glass
// sat down and to the right of the scope, and the shots off by as much: the fitted spot is 6.5 mm right and 9 mm under
// the tube's middle, and it came out up to 1.5 mm apart from one start to the next)
constexpr float kScopeMesh[3] = {0.0006f, 0.1165f, -0.0440f};
constexpr float kScopeHalfTan = 0.06f;  // the view's half height (about 3.4 degrees: some 4x in the glass)
std::atomic<bool> g_scoped{false};      // a scoped gun in the hand (from the gun's per-frame update)

bool ScopeFrame(float* A, float* eyepiece) {
    if (!g_scoped.load(std::memory_order_relaxed)) return false;
    float p[3];
    {
        std::lock_guard lock(g_scope_lock);
        if (NowMs() - g_scope_ms > 250) return false;
        std::memcpy(A, g_scope_a, sizeof(g_scope_a));
        std::memcpy(p, g_scope_p, sizeof(p));
    }
    const ScopeFit& f = Fit();
    float fit[3] = {f.side, f.up, f.back}, turn[9];
    bool drawn;
    {
        std::lock_guard lock(g_scope_lock);
        drawn = NowMs() - g_scope_fit_ms <= 250;
        if (drawn) std::memcpy(fit, g_scope_fit, sizeof(fit)), std::memcpy(turn, g_scope_turn, sizeof(turn));
    }
    for (int i = 0; i < 3; i++) eyepiece[i] = p[i] + A[i * 3] * fit[0] + A[i * 3 + 1] * fit[1] + A[i * 3 + 2] * fit[2];
    if (drawn) {
        // the scope looks down the gun as drawn: A · turn
        float B[9];
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) B[i * 3 + j] = A[i * 3] * turn[j] + A[i * 3 + 1] * turn[3 + j] + A[i * 3 + 2] * turn[6 + j];
        std::memcpy(A, B, sizeof(B));
    }
    return true;
}

}  // namespace

bool VrScopeAimPoint(float dist, float* world) {
    float A[9], e[3], p[3];
    if (!ScopeFrame(A, e)) return false;
    for (int i = 0; i < 3; i++) p[i] = e[i] - A[i * 3 + 2] * dist;
    return VrLocalToWorld(p, world);
}

namespace {
void QuatOf(const float* m, float* q) {
    // a rotation matrix (rows) to x, y, z, w
    float t = m[0] + m[4] + m[8];
    if (t > 0) {
        float s = std::sqrt(t + 1) * 2;
        q[3] = 0.25f * s, q[0] = (m[7] - m[5]) / s, q[1] = (m[2] - m[6]) / s, q[2] = (m[3] - m[1]) / s;
    } else if (m[0] > m[4] && m[0] > m[8]) {
        float s = std::sqrt(1 + m[0] - m[4] - m[8]) * 2;
        q[3] = (m[7] - m[5]) / s, q[0] = 0.25f * s, q[1] = (m[1] + m[3]) / s, q[2] = (m[2] + m[6]) / s;
    } else if (m[4] > m[8]) {
        float s = std::sqrt(1 + m[4] - m[0] - m[8]) * 2;
        q[3] = (m[2] - m[6]) / s, q[0] = (m[1] + m[3]) / s, q[1] = 0.25f * s, q[2] = (m[5] + m[7]) / s;
    } else {
        float s = std::sqrt(1 + m[8] - m[0] - m[4]) * 2;
        q[3] = (m[3] - m[1]) / s, q[0] = (m[2] + m[6]) / s, q[1] = (m[5] + m[7]) / s, q[2] = 0.25f * s;
    }
}
}  // namespace

// the barrel's end as drawn, local space: the game's own locator (kGrips' numbers, measured by eye, are 6 to 21 cm behind
// it: 2026-12-29), kept from the last frame of the gun (VrGunFrame)
static float g_muzzle_end_at[3], g_muzzle_end_way[3];
static int64_t g_muzzle_end_ms = 0;
void NoteBarrel(X86Context& ctx) {
    float m[16];
    if (!Muzzle(ctx, m) || !VrGunMap(m, true)) return;
    const float on[3] = {m[12] + m[8], m[13] + m[9], m[14] + m[10]}, at[3] = {m[12], m[13], m[14]};
    float a[3], b[3];
    if (!VrWorldToLocal(at, a) || !VrWorldToLocal(on, b)) return;
    for (int i = 0; i < 3; i++) g_muzzle_end_at[i] = a[i], g_muzzle_end_way[i] = b[i] - a[i];
    Normalize(g_muzzle_end_way);
    g_muzzle_end_ms = SteadyMs();
}
bool VrBarrelEnd(float* at, float* way) {
    if (SteadyMs() - g_muzzle_end_ms > 250) return false;
    std::memcpy(at, g_muzzle_end_at, 12), std::memcpy(way, g_muzzle_end_way, 12);
    return true;
}

// the gun's axes (A: columns, -z down the barrel) and its muzzle in local space, as last posed (the silencer)
bool VrGunLocal(float* A, float* muzzle) {
    float p[3];
    {
        std::lock_guard lock(g_scope_lock);
        if (NowMs() - g_scope_ms > 250) return false;
        std::memcpy(A, g_scope_a, sizeof(g_scope_a));
        std::memcpy(p, g_scope_p, sizeof(p));
    }
    auto it = kGrips.find(weapons::HeldCode());
    const Grip& g = it == kGrips.end() ? kDefaultGrip : it->second;
    // the grip sits back and down from the muzzle by kGrips' back and down
    for (int i = 0; i < 3; i++) muzzle[i] = p[i] - A[i * 3 + 2] * g.back + A[i * 3 + 1] * g.down;
    return true;
}

// Each gun's ejection port, in its own model (mesh) space on its root bone (BarrelRoot): where the spent case
// leaves, and the way it goes (the mesh's +x is the player's left, +y up, +z forward). From the models: the M16's
// dust cover is bone 90 on its -x side (y 0.074..0.093, z 0.028..0.111); the AK's carrier and handle are on its
// +x side (rack 0.031 0.065 0.132), its port there with them, as the game models it; the pistols' slides top out at
// y 0.066-0.071 (Beretta, z -0.094..0.129) and 0.060 (Glock, z -0.090..0.101), their cases out of the top; the
// P90 throws its cases down behind the grip; our M249 right side has its port cover at x -0.020, y 0.032..0.046,
// z 0.040..0.112; the rest out of the right side of the receiver over the magazine (user 2026-12-06: the AK's on
// the left, the M16's at the dust cover, a pistol's out of the top)
struct EjectPort {
    float at[3], way[3];
};
const EjectPort* PortOf(const std::string& code) {
    static const EjectPort kLeft = {{0.016f, 0.062f, 0.105f}, {0.85f, 0.45f, -0.25f}};       // AK
    static const EjectPort kM16Port = {{-0.014f, 0.083f, 0.070f}, {-0.85f, 0.45f, -0.25f}};  // M16, M16+M203
    static const EjectPort kBeretta = {{-0.004f, 0.069f, 0.035f}, {-0.35f, 1.0f, -0.20f}};
    static const EjectPort kGlockPort = {{-0.004f, 0.059f, 0.025f}, {-0.35f, 1.0f, -0.20f}};
    static const EjectPort kG36Port = {{-0.016f, 0.058f, 0.090f}, {-0.85f, 0.45f, -0.25f}};
    static const EjectPort kMp5Port = {{-0.016f, 0.075f, 0.080f}, {-0.85f, 0.45f, -0.25f}};
    static const EjectPort kP90Port = {{0.0f, -0.035f, -0.100f}, {0.0f, -1.0f, -0.15f}};
    static const EjectPort kUziPort = {{-0.018f, 0.040f, 0.010f}, {-0.85f, 0.45f, -0.25f}};
    static const EjectPort kMac10Port = {{-0.022f, 0.045f, 0.010f}, {-0.85f, 0.45f, -0.25f}};
    static const EjectPort kWaPort = {{0.016f, 0.045f, 0.110f}, {0.85f, 0.45f, -0.25f}};  // its bolt's side (+x)
    static const EjectPort kM249Port = {{-0.021f, 0.040f, 0.076f}, {-0.85f, -0.20f, -0.25f}};
    static const EjectPort kSpasPort = {{-0.020f, 0.060f, 0.150f}, {-0.85f, 0.45f, -0.25f}};
    static const EjectPort kRemPort = {{-0.020f, 0.070f, 0.150f}, {-0.85f, 0.45f, -0.25f}};
    // the magnum's cylinder's back, its middle (a chamber's place about it: hooks.cpp), on the swung-out cylinder
    static const EjectPort kCylPort = {{0.001f, 0.045f, -0.012f}, {0.0f, 0.0f, -1.0f}};
    static const std::map<std::string, const EjectPort*> kPorts = {
        {"AK1", &kLeft},     {"AK5", &kLeft},     {"M16", &kM16Port},  {"M45", &kM16Port},  {"BNS", &kM16Port},
        {"PST", &kBeretta},  {"PS5", &kBeretta},  {"GK1", &kGlockPort}, {"GK5", &kGlockPort}, {"ASR", &kG36Port},
        {"AS5", &kG36Port},  {"MP1", &kMp5Port},  {"MP5", &kMp5Port},  {"P90", &kP90Port},  {"P95", &kP90Port},
        {"SMG", &kUziPort},  {"SM5", &kUziPort},  {"SM3", &kMac10Port}, {"MC5", &kMac10Port}, {"SNR", &kWaPort},
        {"SN5", &kWaPort},   {"HVY", &kM249Port}, {"HV5", &kM249Port}, {"SHG", &kSpasPort}, {"SH5", &kSpasPort},
        {"RM1", &kRemPort},  {"RM5", &kRemPort},  {"MGN", &kCylPort},  {"MG5", &kCylPort}};
    auto it = kPorts.find(code);
    if (it == kPorts.end()) return nullptr;
    if (IsAk(code) && AkMirrored()) {
        // mirrored: its port on the right (-x)
        static const EjectPort kAkRight = {{-kLeft.at[0], kLeft.at[1], kLeft.at[2]}, {-kLeft.way[0], kLeft.way[1], kLeft.way[2]}};
        return &kAkRight;
    }
    return it->second;
}

// the port as last drawn (render thread, VrPoseGun): its place, way and the gun's mesh axes in the gun hand's own
// axes from its grip (x right, y up, z back), so the game thread puts it where that hand is now
std::mutex g_port_lock;
float g_port_h[3], g_port_way_h[3], g_port_ax_h[9];
std::string g_port_code;
int64_t g_port_ms = 0;
void NotePort(float yaw, float pitch, const float* frame, float (*c)[4]) {
    const std::string code = HeldGunCode();
    const EjectPort* port = PortOf(code);
    float kr[9], kp[3], AC[9], hc[3];
    if (!port || !VrGunPose(yaw, pitch, frame, 1, kr, kp) || !HandInCamera(yaw, pitch, 1, AC, hc, false)) return;
    float krs[9];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) krs[i * 3 + j] = kr[i * 3 + j] * (j == 1 ? 1.0f : -1.0f);  // K · S
    Aff G = Compose(FromRotPos(krs, kp), Bone(c, BarrelRoot(code)));  // the mesh to C, as drawn
    if (Magnum(code)) G = Compose(FromRotPos(krs, kp), Bone(c, 120));  // (its cylinder, swung and turned)
    float pc[3], wc[3], ax[3][3];
    Apply(G, port->at, pc);
    RotOf(G, port->way, wc);
    const float e[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int k = 0; k < 3; k++) RotOf(G, e[k], ax[k]);
    auto to_hand = [&](const float* v, bool point, float* h) {
        for (int k = 0; k < 3; k++) {
            h[k] = 0;
            for (int i = 0; i < 3; i++) h[k] += AC[i * 3 + k] * (v[i] - (point ? hc[i] : 0.0f));
        }
    };
    float ph[3], wh[3], axh[9];
    to_hand(pc, true, ph);
    to_hand(wc, false, wh);
    for (int k = 0; k < 3; k++) to_hand(ax[k], false, axh + k * 3);
    std::lock_guard lock(g_port_lock);
    std::memcpy(g_port_h, ph, 12), std::memcpy(g_port_way_h, wh, 12), std::memcpy(g_port_ax_h, axh, 36);
    g_port_code = code, g_port_ms = SteadyMs();
}

// game thread: where the held gun's spent case comes out, in the game's world (hooks.cpp ShellEject): pos its port,
// axes the gun's mesh x, y, z (d3d rows, the case's frame as the game's locator gave it), out the way it leaves.
// False: no gun drawn lately, or one with no port (the magnum, the launchers)
bool VrShellPort(float* pos, float* axes, float* out) {
    float ph[3], wh[3], axh[9];
    {
        std::lock_guard lock(g_port_lock);
        if (SteadyMs() - g_port_ms > 300 || g_port_code != HeldGunCode()) {
            static int told = 0;
            if (told++ < 6)
                LOGR("vr gun: no port: last drawn %lld ms ago for %s (held %s)", (long long)(SteadyMs() - g_port_ms),
                     g_port_code.c_str(), HeldGunCode().c_str());
            return false;
        }
        std::memcpy(ph, g_port_h, 12), std::memcpy(wh, g_port_way_h, 12), std::memcpy(axh, g_port_ax_h, 36);
    }
    float grip[3], r[3], u[3], f[3];
    if (!VrHandAxesWorld(1, grip, r, u, f)) {
        static int told = 0;
        if (told++ < 6) LOGR("vr gun: no port: the gun hand's place in the world not found");
        return false;
    }
    Normalize(r), Normalize(u), Normalize(f);
    auto world = [&](const float* h, float* w) {
        for (int i = 0; i < 3; i++) w[i] = r[i] * h[0] + u[i] * h[1] - f[i] * h[2];  // (the hand's z is back: -f)
    };
    float d[3];
    world(ph, d);
    for (int i = 0; i < 3; i++) pos[i] = grip[i] + d[i];
    world(wh, out);
    Normalize(out);
    for (int k = 0; k < 3; k++) world(axh + k * 3, axes + k * 4);
    return true;
}

// the reticle's distance down the barrel: what the game's own ray hits there (VrReticleTick), kReticleFar if nothing
// the wrist hud: how far up the forearm from the wrist, the radius it's bent to, metres a pixel; the rounds' metres a pixel
constexpr float kWristBack = 0.035f, kWristRadius = 0.038f, kWristPixel = 0.00055f, kAmmoPixel = 0.0007f;
bool VrHudMagHeld(float& top);  // vr_reload.cpp: a magazine in the hand to read, how far its top's over its middle
constexpr float kReticleFar = 100.0f, kReticleUp = 0.06f;
void VrBarrelColour(uint32_t rgb);  // hud.cpp
// the reticle's colour by what the barrel's on, as the game's crosshair takes it (0x1DCCFB, 0x139E14; blackVR's reading
// of them, MIT, Daniele Pusceddu): red an enemy, green a friend, black what burns or breaks, blue an objective, else
// the hud's grey. (user 2026-12-23: ours took the crosshair's, what the head looks at)
uint32_t ReticleColour(X86Context ctx, uint32_t target) {
    constexpr uint32_t kGrey = 0xC6C6C6;
    if (!target) return kGrey;
    const uint32_t type = R32(target + 0xC4);
    if (type == 1) return R32(target + 0x39C) ? 0xE01010 : 0x10C010;
    if (type != 3 && type != 4) return kGrey;
    const uint8_t flags = G<uint8_t>(target + 0xD0);
    if (!(flags & 0x46)) return kGrey;
    // (whether it can still be broken, the game's own checks)
    if (type == 3) ctx.ecx = target;
    else ctx.esi = target;
    if (!(CallGuest(ctx, type == 3 ? 0x1BB670 : 0x1BC440, {}) & 0xFF)) return kGrey;
    return (flags & 0x42) ? 0x000000 : 0x2050E0;
}
std::atomic<float> g_ret_range{20.0f};
// the muzzle as drawn, in the gun hand's axes from its grip (VrReticleTick): the reticle's line starts there, the
// shots' own (user 2026-12-04: the reticle off the shots; it ran from 6 cm over the grip, a few cm off the barrel
// wherever the game's palm sits on the gun)
std::mutex g_ret_lock;
float g_ret_off[3] = {0, kReticleUp, 0};
float g_ret_dir[3] = {0, 0, -1};  // and its way in the hand's axes: the barrel as drawn for a pistol, else the hand's -z
int64_t g_ret_ms = 0;

// dev_retlog: the reticle's way as drawn against the barrel as drawn (G's axes, on the frame put in the hand), degrees
float VrDevReticleOff(const float* frame, const float* barrel, float* off) {
    const float b[3] = {-barrel[0], barrel[1], -barrel[2]}, *f = frame + 3, *u = frame + 6;
    const float r[3] = {f[1] * u[2] - f[2] * u[1], f[2] * u[0] - f[0] * u[2], f[0] * u[1] - f[1] * u[0]};
    const float w[3] = {b[0] * r[0] + b[1] * r[1] + b[2] * r[2], b[0] * u[0] + b[1] * u[1] + b[2] * u[2],
                        -(b[0] * f[0] + b[1] * f[1] + b[2] * f[2])};
    std::lock_guard lock(g_ret_lock);
    std::memcpy(off, g_ret_off, 12);
    return std::acos(std::clamp(w[0] * g_ret_dir[0] + w[1] * g_ret_dir[1] + w[2] * g_ret_dir[2], -1.0f, 1.0f)) * 57.2958f;
}

// game thread: the reticle's line's way in the world, as VrReticleTick last drew it (false: none lately). The shots
// take it (VrAimShot): every rifle hit a few degrees right of the reticle at range (user 2026-12-04), the shot down
// the camera's axes turned onto the hand, the reticle down the posed gun's frame
bool VrReticleWay(float* w) {
    float A[9], p[3], off[3], way[3];
    {
        std::lock_guard lock(g_scope_lock);
        if (NowMs() - g_scope_ms > 250) return false;
        std::memcpy(A, g_scope_a, sizeof(A));
        std::memcpy(p, g_scope_p, sizeof(p));
    }
    {
        std::lock_guard lock(g_ret_lock);
        if (NowMs() - g_ret_ms > 250) return false;
        std::memcpy(off, g_ret_off, sizeof(off));
        std::memcpy(way, g_ret_dir, sizeof(way));
    }
    float a[3], b[3], wa[3], wb[3];
    for (int i = 0; i < 3; i++) {
        a[i] = p[i] + A[i * 3] * off[0] + A[i * 3 + 1] * off[1] + A[i * 3 + 2] * off[2];
        b[i] = a[i] + (A[i * 3] * way[0] + A[i * 3 + 1] * way[1] + A[i * 3 + 2] * way[2]) * 10.0f;
    }
    if (!VrLocalToWorld(a, wa) || !VrLocalToWorld(b, wb)) return false;
    for (int i = 0; i < 3; i++) w[i] = wb[i] - wa[i];
    float l = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
    if (l < 1e-4f) return false;
    for (int i = 0; i < 3; i++) w[i] /= l;
    return true;
}

// game thread, each tick: the barrel's line (from the gun, kReticleFar out) through the game's line test, the one
// that keeps the gun out of walls (0x1DAFF0: eax &from, ecx &to; the world *0x2D45D4, flags, an entity it passes
// through, 0, &result; al set on a hit, the point first in the result, as 0xB7489 reads it). The reticle then sits
// on the wall or floor the shot would hit, at its depth in both eyes (user: the reticle at what the barrel hits)
static std::atomic<float> g_dual_range{5};
void VrReticleTick(X86Context& ctx) {
    {
        // the partner's feet for the dropped magazines (VrDropsLive): coop's state is read here, on its thread
        float f[3];
        const bool ok = coop::PartnerFeet(f);
        std::lock_guard lock(g_partner_lock);
        g_partner_ok = ok;
        if (ok) std::memcpy(g_partner_feet, f, 12);
    }
    if (!Opt().vr_reticle || onslaught::Cursed(onslaught::uNoReticle)) return;
    float A[9], p[3];
    {
        std::lock_guard lock(g_scope_lock);
        if (NowMs() - g_scope_ms > 250) return;
        std::memcpy(A, g_scope_a, sizeof(A));
        std::memcpy(p, g_scope_p, sizeof(p));
    }
    uint32_t world = R32(0x2D45D4);
    if (!world) return;
    float off[3] = {0, kReticleUp, 0}, way[3] = {0, 0, -1};
    {
        // the muzzle as drawn (the shot's start: VrAimShot), in the hand's axes; a pistol's barrel's way too
        float m[16], ml[3], mf[3];
        // (a pistol's and a shotgun's reticle down the barrel as drawn: the SPAS is turned on the hand, its reticle sat off
        // its barrel, user 2026-12-07; the shots follow the reticle)
        const std::string held_code = weapons::HeldCode();
        const bool pistol = IsPistolCode(held_code) || held_code == "SHG" || held_code == "SH5" || held_code == "RM1" ||
                            held_code == "RM5";
        if (Muzzle(ctx, m) && VrGunMap(m, pistol) && VrWorldToLocal(m + 12, ml)) {
            for (int k = 0; k < 3; k++)
                off[k] = A[k] * (ml[0] - p[0]) + A[3 + k] * (ml[1] - p[1]) + A[6 + k] * (ml[2] - p[2]);
            // (a muzzle further than a metre from the grip is a frame from before the hand: not used)
            if (off[0] * off[0] + off[1] * off[1] + off[2] * off[2] > 1.0f) off[0] = 0, off[1] = kReticleUp, off[2] = 0;
            float ahead[3];
            for (int i = 0; i < 3; i++) ahead[i] = m[12 + i] + m[8 + i];
            if (pistol && VrWorldToLocal(ahead, mf)) {
                float w[3];
                for (int k = 0; k < 3; k++)
                    w[k] = A[k] * (mf[0] - ml[0]) + A[3 + k] * (mf[1] - ml[1]) + A[6 + k] * (mf[2] - ml[2]);
                float l = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
                // (taken only near the hand's own way: a frame from before the gun was in the hand is not)
                if (l > 1e-4f && -w[2] / l > 0.9f)
                    for (int k = 0; k < 3; k++) way[k] = w[k] / l;
            }
            std::lock_guard lock(g_ret_lock);
            std::memcpy(g_ret_off, off, sizeof(off));
            std::memcpy(g_ret_dir, way, sizeof(way));
            g_ret_ms = NowMs();
        }
    }
    float a[3], b[3], wa[3], wb[3];
    for (int i = 0; i < 3; i++) {
        a[i] = p[i] + A[i * 3] * off[0] + A[i * 3 + 1] * off[1] + A[i * 3 + 2] * off[2];
        b[i] = a[i] + (A[i * 3] * way[0] + A[i * 3 + 1] * way[1] + A[i * 3 + 2] * way[2]) * kReticleFar;
    }
    if (!VrLocalToWorld(a, wa) || !VrLocalToWorld(b, wb)) return;
    static const uint32_t buf = mem::AllocSystem(256, 16);
    float* h = static_cast<float*>(HostPtr(buf));
    std::memset(h, 0, 256);
    std::memcpy(h, wa, 12);
    std::memcpy(h + 4, wb, 12);
    h[3] = h[7] = 1;
    uint32_t eax = ctx.eax, ecx = ctx.ecx;
    ctx.eax = buf, ctx.ecx = buf + 16;
    // (people and props too, not the player: 0x47, blackVR's mask, the game's own shots' less the bit that marks)
    uint32_t hit = CallGuest(ctx, 0x1DAFF0, {world, 0x47, Player(), 1, buf + 32}) & 0xFF;
    ctx.eax = eax, ctx.ecx = ecx;
    const uint32_t colour = ReticleColour(ctx, hit ? R32(buf + 32 + 0x24) : 0);
    VrBarrelColour(colour);
    static const bool told_all = std::filesystem::exists(app::ExeDir() / "dev_reticlelog");  // each colour change
    static int64_t told_at = 0;
    if (static uint32_t was = 1; told_all && (colour != was || NowMs() - told_at > 1000)) {
        was = colour, told_at = NowMs();
        const uint32_t e = hit ? R32(buf + 32 + 0x24) : 0;
        LOGR("vr reticle: from %.1f %.1f %.1f to %.1f %.1f %.1f: %06X, on %08X type %u flags %02X at %.1f m", wa[0], wa[1], wa[2], wb[0], wb[1], wb[2], colour, e, e ? R32(e + 0xC4) : 0, e ? G<uint8_t>(e + 0xD0) : 0,
             hit ? double(G<float>(buf + 32 + 0x20) * kReticleFar) : -1.0);
    }
    float range = kReticleFar;
    if (hit) {
        float lp[3];
        if (VrWorldToLocal(h + 8, lp)) {
            float d[3] = {lp[0] - a[0], lp[1] - a[1], lp[2] - a[2]};
            range = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        }
    }
    g_ret_range.store(std::clamp(range, 0.3f, kReticleFar), std::memory_order_relaxed);
    // the left gun's (DUAL WIELD): down its own line, from the same place on it, the other side of the hand
    if (float LA[9], lp[3]; VrDualOn() && DualHand(LA, lp, true)) {
        float la[3], lb[3];
        for (int i = 0; i < 3; i++) {
            la[i] = lp[i] - LA[i * 3] * off[0] + LA[i * 3 + 1] * off[1] + LA[i * 3 + 2] * off[2];
            lb[i] = la[i] - LA[i * 3 + 2] * kReticleFar;
        }
        if (VrLocalToWorld(la, wa) && VrLocalToWorld(lb, wb)) {
            std::memset(h, 0, 256);
            std::memcpy(h, wa, 12), std::memcpy(h + 4, wb, 12);
            h[3] = h[7] = 1;
            eax = ctx.eax, ecx = ctx.ecx;
            ctx.eax = buf, ctx.ecx = buf + 16;
            const bool on = CallGuest(ctx, 0x1DAFF0, {world, 0x47, Player(), 1, buf + 32}) & 0xFF;
            ctx.eax = eax, ctx.ecx = ecx;
            float at[3], far = kReticleFar;
            if (on && VrWorldToLocal(h + 8, at)) far = Dist(at, la);
            g_dual_range.store(std::clamp(far, 0.3f, kReticleFar), std::memory_order_relaxed);
        }
    }
    static const bool down = std::filesystem::exists(app::ExeDir() / "dev_raydown");
    if (down && NowMs() % 4000 < 40) {
        // dev_raydown: the same ray straight down 5 m from the gun (the floor must hit), the line test checked
        std::memset(h, 0, 256);
        std::memcpy(h, wa, 12);
        std::memcpy(h + 4, wa, 12);
        h[5] -= 5;
        ctx.eax = buf, ctx.ecx = buf + 16;
        uint32_t dh = CallGuest(ctx, 0x1DAFF0, {world, 1, 0, 0, buf + 32}) & 0xFF;
        ctx.eax = eax, ctx.ecx = ecx;
        LOGR("vr reticle: down ray %s, result %.2f %.2f %.2f %.2f %.2f %.2f", dh ? "hits" : "misses", h[8], h[9], h[10],
             h[11], h[12], h[13]);
    }
    static int logged = 0;
    if (logged < 6 && NowMs() % 4000 < 40) {
        logged++;
        LOGR("vr reticle: the ray %s at %.1f m (from %.1f %.1f %.1f, result %.1f %.1f %.1f)", hit ? "hits" : "misses",
             range, wa[0], wa[1], wa[2], h[8], h[9], h[10]);
    }
}

// game thread, each tick: how far the gun goes into a wall (user: it pushed through them). The game's line test from
// 30 cm behind the grip (by the chest, outside the wall) to 3 cm past the muzzle; where it hits short of that end,
// the gun is pulled back by what's left, eased so it slides rather than jumps; nothing hit, it eases back out
void VrWallTick(X86Context& ctx) {
    float pull = g_wall_pull.load(std::memory_order_relaxed);
    float A[9], p[3];
    bool posed = false;
    {
        std::lock_guard lock(g_scope_lock);
        posed = NowMs() - g_scope_ms <= 250;
        std::memcpy(A, g_scope_a, sizeof(A));
        std::memcpy(p, g_scope_p, sizeof(p));
    }
    uint32_t world = R32(0x2D45D4);
    if (!Opt().vr_wall_pull || !posed || !world || VrMeleeHidden()) {
        g_wall_pull.store(pull * 0.8f < 0.002f ? 0.0f : pull * 0.8f, std::memory_order_relaxed);
        return;
    }
    auto it = kGrips.find(weapons::HeldCode());
    const Grip& g = it == kGrips.end() ? kDefaultGrip : it->second;
    constexpr float kBehind = 0.3f, kPast = 0.03f;
    float s[3], e[3], ws[3], we[3];
    for (int i = 0; i < 3; i++) {
        float raw = p[i] - A[i * 3 + 2] * pull;  // the grip as the hand holds it, before this pull
        s[i] = raw + A[i * 3 + 2] * kBehind;
        e[i] = raw - A[i * 3 + 2] * (g.back + kPast);
    }
    if (!VrLocalToWorld(s, ws) || !VrLocalToWorld(e, we)) return;
    static const uint32_t buf = mem::AllocSystem(256, 16);
    float* h = static_cast<float*>(HostPtr(buf));
    std::memset(h, 0, 256);
    std::memcpy(h, ws, 12);
    std::memcpy(h + 4, we, 12);
    uint32_t eax = ctx.eax, ecx = ctx.ecx;
    ctx.eax = buf, ctx.ecx = buf + 16;
    bool hit = CallGuest(ctx, 0x1DAFF0, {world, 1, 0, 0, buf + 32}) & 0xFF;
    ctx.eax = eax, ctx.ecx = ecx;
    float want = 0;
    if (hit) {
        float lp[3];
        if (VrWorldToLocal(h + 8, lp)) {
            float d[3] = {lp[0] - s[0], lp[1] - s[1], lp[2] - s[2]};
            float at = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            want = std::clamp(kBehind + g.back + kPast - at, 0.0f, g.back + kPast);
        }
    }
    // in quickly (no frame through the wall), out slowly
    // (by time: 0.6 and 0.25 of the way a frame at 72 Hz, as it was)
    static double last_pull = 0;
    const double now_pull = SecondsNow();
    const float dt_pull = float(std::min(now_pull - last_pull, 0.1));
    last_pull = now_pull;
    float next = pull + (want - pull) * (1 - std::exp(-dt_pull / (want > pull ? 0.015f : 0.048f)));
    if (next < 0.002f) next = 0;
    g_wall_pull.store(next, std::memory_order_relaxed);
    static bool was = false;
    if ((next > 0.02f) != was) {
        was = next > 0.02f;
        if (was) {
            xr::Pulse(1, 0.2f, 0.02f);  // the gun touching the wall
            TestEvent("wall_pull");
        }
        LOGR("vr gun: %s a wall (%.2f m back)", was ? "pulled back from" : "clear of", next);
    }
}

// render thread: the wrist hud's planes (hud.cpp SetPlace), local space: at, its axes (columns: right, up, out to the
// reader), metres a pixel of the game's 640x480, and for the wrist the radius it's bent to about `at` (0 flat). False:
// not looked at now. 1: the health, on the inside of the left wrist. 2: the rounds, over a magazine in the hand; else on
// the side of any gun turned to be looked at (user 2026-12-23)
bool VrHudPlane(int place, float* at, float* axes, float& per, float& radius) {
    xr::EyeView e0, e1;
    if (VrMenuOverPlay() || onslaught::Cursed(onslaught::uBlind) || !xr::RenderEye(0, e0) || !xr::RenderEye(1, e1)) return false;
    float head[3], look[3];
    for (int i = 0; i < 3; i++) head[i] = (e0.pos[i] + e1.pos[i]) * 0.5f;
    {
        const float* q = e0.quat;
        look[0] = -2 * (q[0] * q[2] + q[3] * q[1]), look[1] = -2 * (q[1] * q[2] - q[3] * q[0]), look[2] = -(1 - 2 * (q[0] * q[0] + q[1] * q[1]));
    }
    auto frame = [&](const float* up, const float* out) {  // up x out: the reader's right
        float x[3];
        Cross(up, out, x);
        Normalize(x);
        for (int i = 0; i < 3; i++) axes[i * 3] = x[i], axes[i * 3 + 1] = up[i], axes[i * 3 + 2] = out[i];
    };
    // turned to the eyes and near the middle of the view (blackVR's angles: 40 and 30 degrees to show, 55 and 40 to stay)
    auto glanced = [&](const float* p, const float* out, bool was) {
        float to[3] = {head[0] - p[0], head[1] - p[1], head[2] - p[2]};
        Normalize(to);
        const float facing = to[0] * out[0] + to[1] * out[1] + to[2] * out[2], centred = -(to[0] * look[0] + to[1] * look[1] + to[2] * look[2]);
        return facing > (was ? 0.574f : 0.766f) && centred > (was ? 0.766f : 0.866f);
    };
    static const bool always = std::filesystem::exists(app::ExeDir() / "dev_wristhud");  // (test hands can't turn)
    static bool shown[2] = {};
    if (place == 1) {
        float w[3], way[3], out[3];
        {
            std::lock_guard lock(g_wrist_lock);
            if (NowMs() - g_wrist_ms > 250) return false;
            std::memcpy(w, g_wrist_at, 12), std::memcpy(way, g_wrist_way, 12), std::memcpy(out, g_wrist_palm, 12);
        }
        const float d = out[0] * way[0] + out[1] * way[1] + out[2] * way[2];
        for (int i = 0; i < 3; i++) out[i] -= way[i] * d;
        Normalize(out);
        radius = kWristRadius, per = kWristPixel;
        float face[3];
        for (int i = 0; i < 3; i++) at[i] = w[i] - way[i] * kWristBack, face[i] = at[i] + out[i] * radius;
        shown[0] = glanced(face, out, shown[0]);
        frame(way, out);
        if (shown[0]) TestEvent("wrist_health");
        return shown[0] || always;
    }
    radius = 0, per = kAmmoPixel;
    const float eye_up[3] = {2 * (e0.quat[0] * e0.quat[1] - e0.quat[3] * e0.quat[2]), 1 - 2 * (e0.quat[0] * e0.quat[0] + e0.quat[2] * e0.quat[2]),
                             2 * (e0.quat[1] * e0.quat[2] + e0.quat[3] * e0.quat[0])};
    float yaw, pitch, mid[3], up[3], front[3], top = 0;
    if (VrHudMagHeld(top) && VrLookAngles(yaw, pitch) && VrHeldMag(yaw, pitch, mid, up, front)) {
        const float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
        const float U[9] = {cy, sy * sp, sy * cp, 0, cp, -sp, -sy, cy * sp, cy * cp};
        for (int i = 0; i < 3; i++) mid[i] += up[i] * (top + 0.03f);
        for (int i = 0; i < 3; i++) at[i] = U[i * 3] * mid[0] + U[i * 3 + 1] * mid[1] + U[i * 3 + 2] * mid[2] - (i == 1 ? xr::kEyeRaise + VrViewLift() : 0);
        // facing the eyes, upright to them
        float out[3] = {head[0] - at[0], head[1] - at[1], head[2] - at[2]}, u[3];
        Normalize(out);
        const float d = out[0] * eye_up[0] + out[1] * eye_up[1] + out[2] * eye_up[2];
        for (int i = 0; i < 3; i++) u[i] = eye_up[i] - out[i] * d;
        Normalize(u);
        frame(u, out);
        TestEvent("mag_checked");
        return true;
    }
    if (VrGunAway()) return shown[1] = false;
    float A[9], p[3];
    {
        std::lock_guard lock(g_scope_lock);
        if (NowMs() - g_scope_ms > 250) return shown[1] = false;
        std::memcpy(A, g_scope_a, sizeof(A)), std::memcpy(p, g_scope_p, sizeof(p));
    }
    float to = 0, out[3], u[3];
    for (int i = 0; i < 3; i++) to += (head[i] - p[i]) * A[i * 3];
    const float side = to < 0 ? -1.0f : 1.0f;
    for (int i = 0; i < 3; i++) {
        out[i] = A[i * 3] * side, u[i] = A[i * 3 + 1];
        at[i] = p[i] + A[i * 3 + 1] * 0.055f - A[i * 3 + 2] * 0.09f + out[i] * 0.045f;
    }
    shown[1] = glanced(at, out, shown[1]);
    frame(u, out);
    if (shown[1]) TestEvent("side_ammo");
    return shown[1] || always;
}

// the barrel's reticle (user): where the barrel's line meets the world (VrReticleTick), in each eye; off with no gun
// in the hand, a melee swing on, or RETICLE off
// (left: the left gun's, DUAL WIELD)
bool VrReticle(int eye, float* ret, bool left) {
    if (!Opt().vr_reticle || onslaught::Cursed(onslaught::uNoReticle) || VrMeleeHidden()) return false;
    {
        // not with the sniper rifle: its scope has its own reticle, and the dot sat in the scope's view (user 2026-12-02)
        std::lock_guard lock(g_lock);
        if (g_code == "SNR" || g_code == "SN5") return false;
    }
    float A[9], p[3];
    if (left) {
        if (!VrDualOn() || VrGunAway() || !DualHand(A, p, true)) return false;
    } else {
        std::lock_guard lock(g_scope_lock);
        if (NowMs() - g_scope_ms > 250) return false;
        std::memcpy(A, g_scope_a, sizeof(A));
        std::memcpy(p, g_scope_p, sizeof(p));
    }
    xr::EyeView ev;
    if (!xr::RenderEye(eye, ev)) return false;
    const float kRange = (left ? g_dual_range : g_ret_range).load(std::memory_order_relaxed);
    // tan of the dot's radius by its size (user 2026-12-23: too big, it was 0.0041), the glow's edge past it
    constexpr float kDot[] = {0.0012f, 0.0018f, 0.0028f};
    const float kRadius = kDot[std::min(Opt().vr_reticle_size, 2u)] / 0.43f;
    float off[3] = {0, kReticleUp, 0}, way[3] = {0, 0, -1};
    {
        std::lock_guard lock(g_ret_lock);
        if (NowMs() - g_ret_ms <= 250) std::memcpy(off, g_ret_off, sizeof(off)), std::memcpy(way, g_ret_dir, sizeof(way));
    }
    if (left) off[0] = -off[0], way[0] = way[1] = 0, way[2] = -1;
    // from the muzzle as drawn, down the barrel: where the shot goes
    float pt[3];
    for (int i = 0; i < 3; i++)
        pt[i] = p[i] + A[i * 3] * off[0] + A[i * 3 + 1] * off[1] + A[i * 3 + 2] * off[2] +
                (A[i * 3] * way[0] + A[i * 3 + 1] * way[1] + A[i * 3 + 2] * way[2]) * kRange;
    const float* q = ev.quat;
    float xx = q[0] * q[0], yy = q[1] * q[1], zz = q[2] * q[2];
    float xy = q[0] * q[1], xz = q[0] * q[2], yz = q[1] * q[2], wx = q[3] * q[0], wy = q[3] * q[1], wz = q[3] * q[2];
    float R[9] = {1 - 2 * (yy + zz), 2 * (xy - wz), 2 * (xz + wy), 2 * (xy + wz), 1 - 2 * (xx + zz), 2 * (yz - wx),
                  2 * (xz - wy), 2 * (yz + wx), 1 - 2 * (xx + yy)};
    float d[3] = {pt[0] - ev.pos[0], pt[1] - ev.pos[1], pt[2] - ev.pos[2]}, c[3];
    for (int i = 0; i < 3; i++) c[i] = R[0 * 3 + i] * d[0] + R[1 * 3 + i] * d[1] + R[2 * 3 + i] * d[2];
    if (c[2] > -0.2f) return false;
    float tx = c[0] / -c[2], ty = c[1] / -c[2];
    float l = ev.tan[0], r = ev.tan[1], u = ev.tan[2], dn = ev.tan[3];
    ret[0] = (tx - l) / (r - l);
    ret[1] = (u - ty) / (u - dn);
    ret[2] = kRadius / (r - l);
    ret[3] = kRadius / (u - dn);
    return ret[0] > -0.1f && ret[0] < 1.1f && ret[1] > -0.1f && ret[1] < 1.1f;
}

void VrScopeHeld(const std::string& code) { g_scoped.store(code == "SNR" || code == "SN5", std::memory_order_relaxed); }

bool VrScopeWanted() {
    float A[9], e[3];
    xr::EyeView ev;
    if (!ScopeFrame(A, e) || !xr::RenderEye(0, ev)) return false;
    float d[3] = {e[0] - ev.pos[0], e[1] - ev.pos[1], e[2] - ev.pos[2]};
    return d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < 0.5f * 0.5f;  // (within half a metre of the head)
}

// the eyepiece within 15 cm of the nearer eye: aimed through the scope (its shots on its crosshair, VrAimShot)
bool VrScopeAtEye() {
    float A[9], e[3];
    if (!ScopeFrame(A, e)) return false;
    for (int eye = 0; eye < 2; eye++) {
        xr::EyeView ev;
        if (!xr::RenderEye(eye, ev)) continue;
        float d[3] = {e[0] - ev.pos[0], e[1] - ev.pos[1], e[2] - ev.pos[2]};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < 0.15f * 0.15f) return true;
    }
    return false;
}

bool VrScopeEye(xr::EyeView& ev) {
    float A[9], e[3];
    if (!ScopeFrame(A, e)) return false;
    std::memcpy(ev.pos, e, sizeof(e));
    QuatOf(A, ev.quat);
    // the game's frame is 4:3: as wide again by that, square pixels (the glass uses its middle square)
    ev.tan[0] = -kScopeHalfTan * 4 / 3, ev.tan[1] = kScopeHalfTan * 4 / 3;
    ev.tan[2] = kScopeHalfTan, ev.tan[3] = -kScopeHalfTan;
    return true;
}

bool VrScopeLens(int eye, float* lens) {
    float A[9], e[3];
    xr::EyeView ev;
    if (!ScopeFrame(A, e) || !xr::RenderEye(eye, ev)) return false;
    // the eye's axes (columns), the eyepiece in them
    const float* q = ev.quat;
    float xx = q[0] * q[0], yy = q[1] * q[1], zz = q[2] * q[2];
    float xy = q[0] * q[1], xz = q[0] * q[2], yz = q[1] * q[2], wx = q[3] * q[0], wy = q[3] * q[1], wz = q[3] * q[2];
    float R[9] = {1 - 2 * (yy + zz), 2 * (xy - wz), 2 * (xz + wy), 2 * (xy + wz), 1 - 2 * (xx + zz), 2 * (yz - wx),
                  2 * (xz - wy), 2 * (yz + wx), 1 - 2 * (xx + yy)};
    float d[3] = {e[0] - ev.pos[0], e[1] - ev.pos[1], e[2] - ev.pos[2]}, c[3];
    for (int i = 0; i < 3; i++) c[i] = R[0 * 3 + i] * d[0] + R[1 * 3 + i] * d[1] + R[2 * 3 + i] * d[2];
    // the eyepiece at the eye or past it (user 2026-12-04: unseen until held far out, with the physical stock or
    // without: on the shoulder the eyepiece sits at the eye): the glass is taken on down the scope's line to
    // kLensNear in front of the eye, where it's drawn, as big as it would be there
    constexpr float kLensNear = 0.04f;
    float f[3];  // the scope's forward (its -z) in the eye's axes
    for (int i = 0; i < 3; i++) f[i] = -(R[0 * 3 + i] * A[2] + R[1 * 3 + i] * A[5] + R[2 * 3 + i] * A[8]);
    if (c[2] > -kLensNear) {
        if (f[2] > -0.3f) return false;  // the scope not looking away from the eye
        float s = (kLensNear + c[2]) / -f[2];
        if (s > 0.25f) return false;  // well behind the eye
        for (int i = 0; i < 3; i++) c[i] += f[i] * s;
        static int told = 0;
        if (told < 3) told++, LOGR("vr scope: eyepiece %.3f m before the eye's plane, the glass drawn %.2f m on", -(c[2] - f[2] * s), s);
    }
    float tx = c[0] / -c[2], ty = c[1] / -c[2], tr = Fit().radius / -c[2];
    float l = ev.tan[0], r = ev.tan[1], u = ev.tan[2], dn = ev.tan[3];
    lens[0] = (tx - l) / (r - l);
    lens[1] = (u - ty) / (u - dn);
    lens[2] = tr / (r - l);
    lens[3] = tr / (u - dn);
    // off the axis: the eye seen from the glass against the scope's back (+z), dark past about 12 degrees (from the
    // glass as drawn: an eyepiece behind the eye read as fully off)
    float len = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
    float along = (c[0] * f[0] + c[1] * f[1] + c[2] * f[2]) / len;
    static const bool any = std::filesystem::exists(app::ExeDir() / "dev_scope_any");
    float off = std::acos(std::clamp(along, -1.0f, 1.0f)) * 180 / 3.14159265f;
    lens[4] = any ? 0.0f : std::clamp((off - 5) / 7, 0.0f, 1.0f);
    // the gun's x axis in the eye: its roll against the eye's
    float gx[3];
    for (int i = 0; i < 3; i++) gx[i] = R[0 * 3 + i] * A[0] + R[1 * 3 + i] * A[3] + R[2 * 3 + i] * A[6];
    float roll = std::atan2(gx[1], gx[0]);
    lens[6] = std::cos(roll), lens[7] = std::sin(roll);
    return true;
}
// the scope's glass on the gun as drawn (user 2026-12-02: it wandered around the scope): each draw carries the eyepiece's
// middle on the mesh (kScopeMesh) and the tube's way from the posed root (K and the bone) into the gun hand's frame
namespace {
void ScopeFromDraw(float yaw, float pitch, const float* frame, const float (*c)[4]) {
    const std::string code = HeldGunCode();
    int root, slide;
    if (!WorkedGun(code, root, slide)) return;
    float kr[9], kp[3], AC[9], hc[3];
    if (!VrGunPose(yaw, pitch, frame, 1, kr, kp) || !HandInCamera(yaw, pitch, 1, AC, hc)) return;
    float krs[9];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) krs[i * 3 + j] = kr[i * 3 + j] * (j == 1 ? 1.0f : -1.0f);  // K · S
    const Aff D = Compose(FromRotPos(krs, kp), Bone(c, root));  // the root's mesh to the camera's frame (metres)
    // Q: the drawn gun's axes in the hand's (ACᵀ · D's 3x3)
    float Q[9];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            Q[i * 3 + j] = AC[0 * 3 + i] * D.m[0 * 4 + j] + AC[1 * 3 + i] * D.m[1 * 4 + j] + AC[2 * 3 + i] * D.m[2 * 4 + j];
    float e[3], fit[3], turn[9];
    Apply(D, kScopeMesh, e);
    for (int i = 0; i < 3; i++) {
        float d[3] = {e[0] - hc[0], e[1] - hc[1], e[2] - hc[2]};
        fit[i] = AC[0 * 3 + i] * d[0] + AC[1 * 3 + i] * d[1] + AC[2 * 3 + i] * d[2];
    }
    // the tube's own way: the drawn mesh's axes in the hand's (Q), its z the way it looks, x turned to the right (it was
    // the hand's -z with only the turn since the gun settled, so whatever the drawn gun was off the hand then was lost)
    float up[3], bk[3], rt[3];
    for (int i = 0; i < 3; i++) up[i] = Q[i * 3 + 1], bk[i] = -Q[i * 3 + 2];
    Normalize(bk);
    Cross(up, bk, rt);
    Normalize(rt);
    Cross(bk, rt, up);
    for (int i = 0; i < 3; i++) turn[i * 3] = rt[i], turn[i * 3 + 1] = up[i], turn[i * 3 + 2] = bk[i];
    {
        std::lock_guard lock(g_scope_lock);
        std::memcpy(g_scope_fit, fit, sizeof(fit));
        std::memcpy(g_scope_turn, turn, sizeof(turn));
        g_scope_fit_ms = NowMs();
    }
    static int64_t logged = 0;
    if (NowMs() - logged > 3000) {
        logged = NowMs();
        const ScopeFit& f = Fit();
        float dx = fit[0] - f.side, dy = fit[1] - f.up, dz = fit[2] - f.back;
        float ang = std::acos(std::clamp((turn[0] + turn[4] + turn[8] - 1) / 2, -1.0f, 1.0f)) * 57.3f;
        LOGR("vr gun: %s scope glass off the fitted spot %.1f %.1f %.1f mm (right up back), turned %.2f deg", code.c_str(),
             dx * 1000, dy * 1000, dz * 1000, ang);
    }
}
}  // namespace

// the M249 by hand (vr_reload.cpp M249Work): on the gun's draw, its top cover (93, the feed tray's clip 96 carried with
// it) on the disc's opening or shutting poses ("HVY:cvup" / "cvdn", from the root) where the hand has it, and the belt's
// rounds (102-111) on theirs from the box ("bt102".."bt111") till laid, then the game's own. The game's palm on each
// (from its grip: "cover", "coverdn", "belt") traced along those poses goes back as their grip points (C). Nothing
// for a gun without them on the disc (the grips file from the headset build's step)
void M249Parts(float yaw, float pitch, const float* frame, float (*c)[4], uint32_t count) {
    const std::string code = HeldGunCode();
    if (GripCode(code) != "HVY" || VrMagBone() < 0 || VrGunAway()) return;
    float kr[9], kp[3];
    if (!VrGunPose(yaw, pitch, frame, 1, kr, kp)) return;
    float krs[9];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) krs[i * 3 + j] = kr[i * 3 + j] * (j == 1 ? 1.0f : -1.0f);  // K · S
    const Aff D = FromRotPos(krs, kp);
    const bool pair = count < 2880 || count > 2970;  // (the gun's own draw of the pair, as the rack point's)
    const ArmRig rig = RigOf(code, 0);
    // the game's palm on a part, in the part's own frame (from its grip's hand bone)
    auto palm_on = [&](const RackGrip* g, float* p) {
        for (int i = 0; g && i < g->n; i++)
            if (g->bone[i] == rig.hand) return Apply(g->rel[i], rig.palm, p), true;
        return false;
    };
    bool down;
    const float cover = VrM249Cover(down);
    const RackGrip *up = FindGrip(code, "cvup"), *dn = FindGrip(code, "cvdn");
    if (up && dn) {
        if (cover > 0.001f) {
            const Aff old = Bone(c, kM249Cover), now = Compose(Bone(c, kM249Root), CurveAt(down ? *dn : *up, cover));
            SetBone(c, kM249Clip, Compose(now, Compose(Inverse(old), Bone(c, kM249Clip))));
            SetBone(c, kM249Cover, now);
        }
        if (pair) {
            NoteDrawn(g_drawn_cover, Compose(D, Bone(c, kM249Cover)));
            for (int w = 0; w < 2; w++) {
                const RackGrip& g = w ? *dn : *up;
                float p[3], pts[24][3];
                if (!palm_on(FindGrip(code, w ? "coverdn" : "cover"), p)) continue;
                for (int k = 0; k < g.n; k++) Apply(Compose(D, Compose(Bone(c, kM249Root), g.rel[k])), p, pts[k]);
                VrM249At(w, &pts[0][0], g.n);
            }
        }
    }
    const RackGrip* rounds[4];
    for (int k = 0; k < 4; k++) rounds[k] = FindGrip(code, ("bt" + std::to_string(kM249Rounds[k])).c_str());
    if (!rounds[0] || !rounds[1] || !rounds[2] || !rounds[3]) return;
    const float belt = VrM249Belt();
    // (user 2026-12-10: on the box where the game puts them at the start, the disc's first pose; held, carried with
    // the hand, its grip point with them, from the gun's left over the tray, where they're laid: VrM249Carry, the hand's
    // move since it took them, in C)
    Aff carry = kIdentityAff;
    {
        float mv[3];
        VrM249Carry(mv);
        for (int i = 0; i < 3; i++) carry.m[i * 4 + 3] = mv[i];
        carry = Compose(Inverse(D), Compose(carry, D));
    }
    const bool waiting = belt >= 1 && VrM249Waiting() && VrMagState() == 0;
    {
        // (where the game itself has them while waiting: logged before ours replaces it)
        static int64_t told = 0;
        if (pair && waiting && SteadyMs() - told > 1000) {
            told = SteadyMs();
            const Aff root_inv = Inverse(Bone(c, kM249Root));
            const float tray[3] = {0.0f, 0.12f, 0.15f};
            float r[3];
            Apply(Compose(root_inv, Bone(c, kM249Rounds[0])), tray, r);
            LOGR("vr gun: M249 belt laid, not fed: the game's tray round at %.3f %.3f %.3f, ours on the tray", r[0], r[1],
                 r[2]);
        }
    }
    if (belt < 1)
        for (int k = 0; k < 4; k++)
            SetBone(c, kM249Rounds[k], Compose(carry, Compose(Bone(c, kM249Box), rounds[k]->rel[0])));
    else if (waiting)
        // (user 2026-12-10: laid and not fed yet, the game's unfed pose put them under the gun: the disc's last pose,
        // laid on the tray, from the box, till the handle feeds them and the game's own takes over)
        for (int k = 0; k < 4; k++)
            SetBone(c, kM249Rounds[k], Compose(Bone(c, kM249Box), rounds[k]->rel[rounds[k]->n - 1]));
    {
        // (user 2026-12-09: after a new box went in the rounds were drawn under it; where they are, in the root's mesh
        // (y up, z back): the laid round (the bind) as each pose moves it, the box's middle, the box's move from its bind)
        static int64_t told = 0;
        if (pair && belt < 1 && VrMagState() == 0 && SteadyMs() - told > 1000) {
            told = SteadyMs();
            const Aff root_inv = Inverse(Bone(c, kM249Root));
            const float tray[3] = {0.0f, 0.12f, 0.15f}, box_mid[3] = {0.025f, 0.035f, 0.128f};
            float r[3], bm[3], bo[3], o0[3] = {0, 0, 0};
            Apply(Compose(root_inv, Bone(c, kM249Rounds[0])), tray, r);
            Apply(Compose(root_inv, Bone(c, kM249Box)), box_mid, bm);
            Apply(Compose(root_inv, Bone(c, kM249Box)), o0, bo);
            LOGR("vr gun: M249 belt %.2f (state 0): the tray's round drawn at %.3f %.3f %.3f, the box's middle %.3f %.3f "
                 "%.3f (its bind 0.025 0.035 0.128), the box's origin moved to %.3f %.3f %.3f", belt, r[0], r[1], r[2],
                 bm[0], bm[1], bm[2], bo[0], bo[1], bo[2]);
        }
    }
    // the round the game's hand lifts the belt by (the belt grip's dist names it)
    const RackGrip* bg = FindGrip(code, "belt");
    const int row = bg ? int(bg->dist + 0.5f) : -1;
    float p[3], pts[24][3];
    for (int k = 0; k < 4 && pair; k++)
        if (kM249Rounds[k] == row && palm_on(bg, p)) {
            NoteDrawn(g_drawn_belt, Compose(D, Bone(c, row)));
            // (the grab point at the start, and the last where it's laid)
            for (int f = 0; f < rounds[k]->n; f++)
                Apply(Compose(D, Compose(Bone(c, kM249Box), rounds[k]->rel[f])), p, pts[f]);
            VrM249At(2, &pts[0][0], rounds[k]->n);
        }
}

// the M16+M203: our round takes the pose 96 was given; the game's own grenade on 96 is never seen
void M203Bones(float (*c)[4]) {
    if (HeldGunCode() != "BNS") return;
    SetBone(c, kM203RoundBone, Bone(c, 96));
    Aff gone{};
    for (int i = 0; i < 3; i++) gone.m[i * 4 + 3] = Bone(c, 96).m[i * 4 + 3];
    SetBone(c, 96, gone);
}

// render thread: an MP5 in each hand: their stocks pushed all the way in (user 2026-12-31). The stock is a bone of its own,
// 87: its pad -0.281 at the front, the receiver's back -0.137. In and out over a fifth of a second
bool VrShortStock(float (*c)[4]) {
    static int64_t last = 0;
    static float in = 0;
    const int64_t now = SteadyMs();
    const std::string code = HeldGunCode();
    const bool mp5 = code == "MP1" || code == "MP5";
    const float step = float(std::clamp<int64_t>(now - last, 0, 50)) / 200;
    last = now;
    in = !mp5 ? 0 : VrDualOn() ? std::min(1.0f, in + step) : std::max(0.0f, in - step);
    if (in <= 0) return false;
    Aff push = kIdentityAff;
    push.m[11] = 0.143f * in * in * (3 - 2 * in);
    SetBone(c, 87, Compose(Bone(c, 87), push));
    return true;
}

// (tests: each drawn barrel's yaw and pitch off its own controller's way, right then left, its kick in it)
std::atomic<float> g_ways[4], g_barrel[2][3];
std::string VrDualWays() {
    char b[96];
    std::snprintf(b, sizeof b, " barrel off hand: right %.2f %.2f left %.2f %.2f, apart %.2f", double(g_ways[0]), double(g_ways[1]), double(g_ways[2]), double(g_ways[3]),
                  double(std::acos(std::clamp(g_barrel[0][0] * g_barrel[1][0] + g_barrel[0][1] * g_barrel[1][1] + g_barrel[0][2] * g_barrel[1][2], -1.0f, 1.0f)) * 57.2958f));
    return b;
}
static void NoteWay(float yaw, float pitch, const float* frame, const float (*c)[4], bool left) {
    float kr[9], kp[3], AC[9], hc[3];
    if (!(left ? VrDualPose(yaw, pitch, frame, kr, kp) && DualInCamera(yaw, pitch, AC, hc, false) : VrGunPose(yaw, pitch, frame, 1, kr, kp) && HandInCamera(yaw, pitch, 1, AC, hc, false))) return;
    const float zf[3] = {0, 0, 1};
    float z[3], w[3], h[3];
    RotOf(Bone(c, GunRoot(HeldGunCode())), zf, z);
    for (int i = 0; i < 3; i++) w[i] = -kr[i * 3] * z[0] + kr[i * 3 + 1] * z[1] - kr[i * 3 + 2] * z[2];
    Normalize(w);
    for (int i = 0; i < 3; i++) g_barrel[left][i] = w[i];
    for (int k = 0; k < 3; k++) h[k] = AC[k] * w[0] + AC[3 + k] * w[1] + AC[6 + k] * w[2];
    Normalize(h);
    g_ways[left ? 2 : 0] = std::atan2(h[0], -h[2]) * 57.2958f, g_ways[left ? 3 : 1] = std::asin(std::clamp(h[1], -1.0f, 1.0f)) * 57.2958f;
}

// render thread: the left gun's bones, from the game's own (c: the right's as they came): its bolt by its
// own shots (the game runs the right's)
bool VrPoseDual(float yaw, float pitch, const float* frame, float (*c)[4], uint32_t count) {
    float kr[9], kp[3];
    if (!VrDualOn() || !VrDualPose(yaw, pitch, frame, kr, kp)) return false;
    const std::string code = HeldGunCode();
    FirstPose(code, count, c);
    NoteWay(yaw, pitch, frame, c, true);
    int bone, slide, bullets;
    float travel, mid[3], up[3], top, bottom;
    bool measure;
    if (!VrGunParts(bone, slide, travel, mid, up, measure, top, bottom, bullets) || bone < 0) return true;
    if (slide >= 0) {
        static std::map<std::pair<std::string, uint32_t>, Aff> shut;  // the bolt on the gun, forward
        const int root = GunRoot(code);
        auto& at = shut.emplace(std::make_pair(code, count), Compose(Inverse(Bone(c, root)), Bone(c, slide))).first->second;
        if (SteadyMs() - g_shot_ms.load() > 500 && !VrMeleeHidden()) at = Compose(Inverse(Bone(c, root)), Bone(c, slide));
        Aff back = kIdentityAff;
        back.m[11] = -travel * 0.8f * VrDualBolt();
        SetBone(c, slide, Compose(Compose(Bone(c, root), at), back));
    }
    return true;
}

bool VrPoseGun(float yaw, float pitch, const float* frame, float (*c)[4], const uint8_t* vb, uint32_t stride,
               uint32_t vbytes, const void* indices, bool index16, uint32_t count, int32_t base) {
    FirstPose(HeldGunCode(), count, c);
    bool ok = PoseGunInner(yaw, pitch, frame, c, vb, stride, vbytes, indices, index16, count, base);
    if (ok && VrDualOn()) NoteWay(yaw, pitch, frame, c, false);
    if (ok) M203Bones(c);
    if (ok) AkRoundBones(c);
    if (ok) HammerCocked(c, HeldGunCode());
    if (ok) M249Parts(yaw, pitch, frame, c, count);
    if (ok && !VrGunAway()) NotePort(yaw, pitch, frame, c);
    if (ok && g_scoped.load(std::memory_order_relaxed) && !VrGunAway()) ScopeFromDraw(yaw, pitch, frame, c);
    return ok;
}

}  // namespace game
