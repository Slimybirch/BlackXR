// blackquest phase 5: reloading by hand. In vr with manual reload on (VR SETTINGS), for a gun whose magazine is
// known, the game's own reload never starts (the weapon state machine's reload request is cleared: hooks.cpp); the
// player ejects the magazine with A on the gun hand (or pulls it out with the off hand's grip), takes a fresh one at
// the chest with the off hand's grip and seats it at the magazine well, then racks with the grip at the slide or
// charging handle (the user keeps the off hand's trigger for grenades and the m16's launcher). Seating fills the
// clip from the reserve. The magazine is one of the gun's bones (each gun's own, named in its model: kParts); the
// renderer moves or hides it (vr_gun.cpp VrPoseGun) as this says
#include <fstream>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "game/dev_file.h"
#include "app/app.h"
#include "common/options.h"
#include "core/log.h"
#include "game/coop.h"
#include "game/coop_world.h"
#include "game/layout.h"
#include "xdk/hle.h"

#include "game/vr_chest.h"
#include "xr.h"

using namespace kernel;
using namespace layout;

namespace sound {
void Cue(int kind);  // mixer.cpp: a host sound, the hands' mechanics
uint32_t FindSample(uint32_t len, uint32_t rate);                         // mixer.cpp: a game sample seen played
void CueSample(uint32_t addr, uint32_t len, uint32_t rate, float gain);  // and played by us
void CueAdpcm(const uint8_t* p, uint32_t len, uint32_t rate, float gain);  // one read from the disc
void Mute(uint32_t len, uint32_t rate, int slot);  // a game sample not played (mixer.cpp; two slots)
}
namespace weapons {
uint32_t InvBusy();  // weapons.cpp
std::string HeldCode();  // weapons.cpp
bool GunWaves(const std::string& code, std::vector<uint8_t>& out);  // the gun's .wdd from the disc
bool GunDb(const std::string& code, std::vector<uint8_t>& out);     // its .db
double LevelSeconds();  // since this level's play began, -1 none
uint32_t HeldWeapon();
}

namespace game {
void VrMagSoundsLoad();  // vr_magsound.cpp
void VrMagTakeSound();
bool VrLogicStopped();  // vr_body.cpp: the game's logic paused (a tip's pause, the pause menu)
int64_t VrSinceResumeMs();  // vr_body.cpp: since the logic came back from its last pause

bool VrHandWorld(int hand, float* pos, float* vel);  // vr_gun.cpp: a hand's grip in the game's world, metres
}
#include "game/vr_dual.h"
namespace game {

// co-op: the off hand within reach of a partner's chest (its eye less 0.4 m, within 0.55 m): the magazine is handed
// to that partner (coop_world.cpp SendAmmo); game thread
bool HandOver() {
    if (!coop::Networked()) return false;
    float p[3], v[3];
    if (!VrHandWorld(0, p, v)) return false;
    for (int player = 0; player < coop::kMaxPlayers; player++) {
        if (player == coop::LocalPlayer() || !coop::Connected(player)) continue;
        coop::PartnerScope scope(player);
        float view[4][3];
        if (!coop::PartnerView(view) || coop::PartnerDown()) continue;
        float d[3] = {p[0] - view[3][0], p[1] - (view[3][1] - 0.4f), p[2] - view[3][2]};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < 0.55f * 0.55f) {
            coop::world::SendAmmo(player);
            return true;
        }
    }
    return false;
}
float VrViewLift();                           // vr_body.cpp
int64_t VrGameCycledMs();                     // vr_gun.cpp: the game last cycled the held gun's pump or bolt
int VrModePresses();                          // vr_body.cpp: the fire-mode button's presses
bool VrFireHeld();                            // vr_body.cpp: the fire trigger is held
bool VrLeftOnGun();                           // vr_gun.cpp
float VrLeftFore();                           // vr_gun.cpp: the off hand from the fore-grip (m)
bool VrPinchAt(float* p);  // vr_gun.cpp: a pinched shell's place in the left controller's axes
float VrShellLean();       // vr_gun.cpp: a pinched shell's lean from the controller's top toward its way
float VrPinchIn();         // vr_gun.cpp: its middle past the pinch
bool VrForeAt(float* c);                      // vr_gun.cpp: where the off hand takes the gun (C)
bool VrLeftOnGun();
void VrMagnumCasesOut(int cases);             // hooks.cpp: the cylinder's fired cases fall out of its back
void VrRoundOut();                            // hooks.cpp: a round thrown out of the held gun's port
void VrM203CaseOut();                         // vr_gun.cpp: the m203's spent case falls out
void TestEvent(const std::string& name);      // vr_totest.cpp: the test checklist
bool VrGunAway();                             // vr_grenade.cpp: a grenade in the hand or empty
bool VrLookAngles(float& yaw, float& pitch);  // vr_body.cpp

namespace {
// when the hand last pumped or racked (ms), for the test checklist's shot right after
int64_t g_worked_ms = 0;
int64_t NowMsR() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// the weapon controller and its ammo (NOTES, Reload): the ammo object at +0xF4 has the clip (word
// +0x18) and its kind at +0x08 (the clip's size +0x60, the reserve's slot +0x64); the reserves are words at
// [controller +0xFC] by slot
constexpr uint32_t kCtrlAmmo = 0xF4, kCtrlReserves = 0xFC, kCtrlState = 0xD8, kCtrlOwner = 0xF0;
constexpr uint32_t kCtrlAmmo2 = 0xF8;  // the second ammo: the M203's on the M16 (BNS)
// the M203's rounds: its ammo's +0x14 (an int), not the clip word: a shot (0x1EFEED) takes one while its clip word
// (+0x18, 1) isn't 0; pulled empty, the game reloads it at once (state 3, to its kind's +0x98: 3) without touching
// the reserve (its slot 5 never goes down: endless). Ours: one at a time, each from the reserve
constexpr uint32_t kAmmoRounds2 = 0x14;
constexpr uint32_t kCtrlShotClock = 0xDC;  // float: seconds till it may fire again, from the interval down (NOTES)
constexpr uint32_t kAmmoClip = 0x18, kAmmoKind = 0x08, kKindSize = 0x60, kKindSlot = 0x64;

// the guns' moving parts: bones of their own in each gun's model, named there (AssualtRifle_Magazine, Pistol_Slide,
// SMG_Bullets, ...: a gun's .db lists its skeleton from World, a bone's row 3 x its place in that list; this gives
// the AK's 81 and the pistol's 114 and 117 found on the headset: NOTES 2026-11-22). The slide (a pistol's, or a
// rifle's bolt carrier with its handle) goes back along the mesh's -z by its travel. The magazine's middle, up (the
// way it goes into its well) and its top and bottom along up are measured from its vertices in the draw, or are the
// table's (from the same vertices on the disc: its middle, and its long axis where the measure's up, toward its
// highest tenth, isn't the well's)
struct GunParts {
    int mag = -1, slide = -1;
    float travel = 0;
    float mid[3] = {}, up[3] = {0, 1, 0};
    float top = 0.05f, bottom = -0.05f;
    bool measured = false;
    // the rounds on its top, a bone of their own: they go where it goes (-1 none)
    int bullets = -1;
    // where the off hand takes the slide or its handle: a point in the mesh, on this bone (so it follows the slide)
    int rack_bone = -1;
    float rack[3] = {};
    // held in the fist (upright, its top out past the thumb): its middle this far from the grip point along the fist
    // (about 0.6 of its top over its middle)
    float hold = 0.03f;
    // how far its top goes into the gun past the well's mouth (0: all but its base, a pistol's grip)
    float depth = 0;
    // how near the line up the well the held top must come to slide home (0: kSeatReach)
    float seat_reach = 0;
    // the line runs on this much further down out of the well's mouth: the magazine's taken in lower (the pistols'
    // grips: user 2026-12-04, a few inches lower)
    float entry_below = 0;
    // the rack zone runs from the rack point this far along this (mesh) direction, an invisible extension of a knob
    // (the user's: a knob is too small to close a fist on), taken within rack_reach of it (0: kRackReach); a slide
    // taken palm over is the point alone
    float rack_out[3] = {};
    float rack_len = 0, rack_reach = 0;
    // the bolt is worked by hand after every shot (the walther: the user's): a shot's next round waits for a rack
    bool bolt = false;
    // a revolver (the magnum: the user's): mag is the speed loader (its six rounds the bones after it), the cylinder
    // swings out on its crane, loaded from the chest, spun by hand, shut (vr_reload.cpp kCyl..)
    bool revolver = false;
    // fed a shell at a time (the shotguns: the user's): mag is the shell the off hand carries (the gun's own shell
    // bone, its reload's), loaded at its place in the gun after any number of shots up to the game's count; no
    // magazine to drop, no lock on the last shot (each shot waits for the pump, bolt above)
    bool shells = false;
    // a launcher (the user's): one round at a time (mag the rocket or grenade, shells' rules otherwise), taken with
    // the grip at `take`, drawn in the gun on the root bone while loaded. With a slide it's a tube that opens
    // forward (travel negative), worked only after a shot: forward kTubeStroke at kPumpSpeed opens it, the round
    // goes into its back, back again shuts it. Without one (the rpg) the round goes straight in and it's loaded
    bool launcher = false;
    // its action holds open on the last round, as the real gun's (user: the m16, g36, wa2000, pistols and mp5); the rest
    // close on an empty chamber (the ak, p90; the uzi, mac-10 and m249 fire from an open bolt that rides
    // forward), a fresh magazine's rounds then waiting for a rack all the same
    bool hold_open = false;
    // the part the lock shows on, when it isn't the slide (the m16's dust cover, bone 90 Flap_Bone, swung open: its
    // model has no bolt; its charging handle stays home, user); -1 the slide
    int lock_bone = -1;
    int take = 0;  // where it's taken: kTakeChest, kTakeShoulder (over the left), kTakeWaist (low, near the waist)
    int root = -1;  // the gun's root bone (the round's place in the gun when the game has hidden it)
};
constexpr int kTakeChest = 0, kTakeShoulder = 1, kTakeWaist = 2;
// a rifle's handle: the zone 3 cm on from the knob's tip, 3.5 cm round it (user tests 6 and 7). Knobs from each
// slide bone's outermost vertices; mesh +x is the player's side (the game's guns eject to the left). Travels are
// guesses (the game's own reloads would show them); the pistols' frame parts move 3.7 cm against the slide
// (user 2026-11-26: wider and longer, every grab should find it: 6 cm on from the knob, 5 cm round it)
constexpr float kKnobLen = 0.06f, kKnobReach = 0.05f;
// AK-47: magazine 81 (measured on the headset: up 0.94 -0.33), its rounds 87, the bolt carrier 84 with the handle's
// knob at its front on the port side (the vertex dumps that had it painted on held only part of the gun's draw)
const GunParts kAk = {.mag = 81, .slide = 84, .travel = 0.07f, .mid = {0, -0.054f, 0.127f}, .up = {0, 0.94f, -0.33f},
                      .top = 0.100f, .bottom = -0.103f, .measured = true, .bullets = 87, .rack_bone = 84,
                      .rack = {0.031f, 0.065f, 0.132f}, .hold = 0.05f, .depth = 0.04f, .rack_out = {1, 0, 0},
                      .rack_len = kKnobLen, .rack_reach = kKnobReach};
// the pistols' slides are taken anywhere over the top of their back half, or its sides (user): the zone a line 1.4 cm
// over the slide's top from its rear end to its middle, 4 cm round it
constexpr float kSlideReach = 0.05f;
// the pistol's and glock's magazine taken in this much lower under the grip (user 2026-12-04: a few inches)
constexpr float kPistolEntryBelow = 0.075f;
// pistol: magazine 114 in the grip, slide 117 (measured on the headset; z -0.094..0.129, its top y 0.066)
const GunParts kPistol = {.mag = 114, .slide = 117, .travel = 0.037f, .mid = {0, -0.022f, -0.057f},
                          .up = {0, 0.98f, 0.19f}, .top = 0.044f, .bottom = -0.051f, .measured = true, .rack_bone = 117,
                          .rack = {0, 0.080f, -0.094f}, .hold = 0.025f, .entry_below = kPistolEntryBelow,
                          .rack_out = {0, 0, 1}, .rack_len = 0.111f, .rack_reach = kSlideReach, .hold_open = true};
// glock: magazine 117 in the grip, its rounds 114, slide 120 (z -0.090..0.101, its top y 0.060)
const GunParts kGlock = {.mag = 117, .slide = 120, .travel = 0.035f, .mid = {0, -0.012f, -0.047f},
                         .up = {0, 0.95f, 0.31f}, .top = 0.050f, .bottom = -0.078f, .measured = true, .bullets = 114,
                         .rack_bone = 120, .rack = {0, 0.074f, -0.090f}, .hold = 0.03f,
                         .entry_below = kPistolEntryBelow, .rack_out = {0, 0, 1}, .rack_len = 0.096f,
                         .rack_reach = kSlideReach, .hold_open = true};
// g36c: magazine 78, the handle on 81
const GunParts kG36 = {.mag = 78, .slide = 81, .travel = 0.07f, .mid = {0, -0.055f, 0.075f}, .up = {0, 0.99f, -0.14f},
                       .top = 0.069f, .bottom = -0.069f, .rack_bone = 81, .rack = {0.025f, 0.076f, 0.100f},
                       .hold = 0.04f, .depth = 0.03f, .rack_out = {1, 0, 0}, .rack_len = kKnobLen,
                       .rack_reach = kKnobReach, .hold_open = true};
// m16: magazine 78, its rounds 81, the T handle 84 at the receiver's rear: its zone runs back from the T
// (user 2026-11-26: couldn't pull it back: the zone 1.5 cm higher, 10 cm back from the T, 7 cm round it)
const GunParts kM16 = {.mag = 78, .slide = 84, .travel = 0.07f, .mid = {0, -0.010f, 0.077f}, .up = {0, 1, 0},
                       .top = 0.056f, .bottom = -0.085f, .bullets = 81, .rack_bone = 84, .rack = {0, 0.110f, -0.100f},
                       .hold = 0.035f, .depth = 0.05f, .rack_out = {0, 0, -1}, .rack_len = 0.10f,
                       .rack_reach = 0.07f, .hold_open = true, .lock_bone = 90};
GunParts M203() {  // the m16a2 + m203: the m16's, its magazine a little apart
    GunParts p = kM16;
    p.mid[1] = -0.012f, p.mid[2] = 0.078f, p.top = 0.057f, p.bottom = -0.083f;
    return p;
}
// mp5: magazine 78, its rounds 81, the cocking lever 84 on the tube over the handguard
const GunParts kMp5 = {.mag = 78, .slide = 84, .travel = 0.07f, .mid = {0, -0.032f, 0.094f}, .up = {0, 0.94f, -0.34f},
                       .top = 0.084f, .bottom = -0.104f, .bullets = 81, .rack_bone = 84,
                       .rack = {0.030f, 0.097f, 0.208f}, .hold = 0.05f, .depth = 0.035f, .rack_out = {1, 0, 0},
                       .rack_len = kKnobLen, .rack_reach = kKnobReach, .hold_open = true};  // (user 2026-11-29: locks back empty)
// p90: magazine 78 lying on top (it goes down onto the gun), the handle 81 at the front of its rail
// (it lies on top and goes in downward: its way into the gun is mesh -y, its top the face against the receiver)
const GunParts kP90 = {.mag = 78, .slide = 81, .travel = 0.06f, .mid = {0, 0.067f, -0.164f}, .up = {0, -1, 0},
                       .top = 0.015f, .bottom = -0.013f, .rack_bone = 81, .rack = {0.025f, 0.028f, 0.102f},
                       .hold = 0.01f, .depth = 0.03f, .rack_out = {1, 0, 0}, .rack_len = kKnobLen,
                       .rack_reach = kKnobReach};
// uzi: magazine 114 in the grip, the handle 117
const GunParts kUzi = {.mag = 114, .slide = 117, .travel = 0.06f, .mid = {0, -0.070f, -0.028f}, .up = {0, 1, 0},
                       .top = 0.080f, .bottom = -0.080f, .rack_bone = 117, .rack = {0.029f, 0.051f, 0.029f},
                       .hold = 0.05f, .depth = 0.08f, .rack_out = {1, 0, 0}, .rack_len = kKnobLen,
                       .rack_reach = kKnobReach};
// mac-10: magazine 111 in the grip, its rounds 114, the knob 117
const GunParts kMac10 = {.mag = 111, .slide = 117, .travel = 0.06f, .mid = {0, -0.038f, -0.025f}, .up = {0, 1, 0},
                         .top = 0.046f, .bottom = -0.128f, .bullets = 114, .rack_bone = 117,
                         .rack = {0.0365f, 0.0736f, 0}, .hold = 0.03f, .depth = 0.08f, .rack_out = {1, 0, 0},
                         .rack_len = kKnobLen, .rack_reach = kKnobReach};
// walther 2000: magazine 81 (a short box behind the grip), the handle 84
const GunParts kWa2000 = {.mag = 81, .slide = 84, .travel = 0.07f, .mid = {0, -0.002f, 0.092f}, .up = {0, 1, 0},
                          .top = 0.026f, .bottom = -0.045f, .rack_bone = 84, .rack = {0.025f, 0.045f, 0.120f},
                          // (user: it slides home once its top reaches the well's bottom: the mouth 2.6 cm under the
                          // seated top, the line on 2.4 cm past it, 3 cm round it)
                          .hold = 0.02f, .depth = 0.05f, .seat_reach = 0.03f, .rack_out = {1, 0, 0}, .rack_len = kKnobLen,
                          .rack_reach = 0.07f, .bolt = false, .hold_open = true};  // the user's hand 5-6 cm off it (play log 2026-11-23)
// (user 2026-12-09: the walther semi-automatic: racked after a reload only, not after each shot)
// m249: the box 99 at the side under the feed (its belt, bones 102-111, stays in the gun), the handle 114
const GunParts kM249 = {.mag = 99, .slide = 114, .travel = 0.07f, .mid = {0.025f, 0.035f, 0.128f}, .up = {0, 1, 0},
                        .top = 0.031f, .bottom = -0.045f, .rack_bone = 114, .rack = {0.035f, 0.077f, 0.082f},
                        .hold = 0.02f, .depth = 0.03f, .rack_out = {1, 0, 0}, .rack_len = kKnobLen,
                        .rack_reach = kKnobReach};
// the shotguns (user: a shell at a time, pumped after each shot): the shell the hand carries is the gun's own (its
// reload's, lying along the gun at the loading port under the receiver: its up the barrel's way, where it slides
// in), the pump the fore-end's bone, worked back 8 cm along the barrel; taken anywhere along it (a 17 cm zone,
// 5 cm round). SPAS 12: shell 114, pump 111 (z 0.212..0.454 under the barrel)
constexpr float kPumpReach = 0.05f;
// pumping (user): with the off hand holding the fore-end (the fore-grip: two-handed aim), a shot that needs the pump
// puts it in pump mode, the hand locked on the pump: a clear rock back toward the player, at least kPumpStroke and
// at least kPumpSpeed (m/s along the barrel) at some point on the way, works it; forward again (back under a quarter
// of the stroke) chambers and it's aiming again. A slower or shorter pull moves the pump but doesn't count
// (user 2026-12-09: easier: 7 to 5.5 cm, 0.5 to 0.35 m/s, chambered back under 40% instead of 25%)
constexpr float kPumpStroke = 0.055f, kPumpSpeed = 0.35f, kPumpShut = 0.4f;
// (user 2026-12-04: after loading, the pump was slippery, too easy to move; the log had it opened on a live round
// again and again, a shell thrown out each time) a pump nobody needs (the chamber live) starts only at a firmer rock,
// and a locked-on pump doesn't move for the hand's first kPumpSlack back (its jitter while aiming)
constexpr float kPumpLiveSpeed = 1.0f, kPumpSlack = 0.015f;
// a shot's pump is needed if the game starts its own pump within this long after it (the SPAS's semi-auto mode
// doesn't: user)
constexpr int64_t kCycleWait = 700;
const GunParts kSpas = {.mag = 114, .slide = 111, .travel = 0.08f, .mid = {0, 0.046f, 0.153f}, .up = {0, 0, 1},
                        .top = 0.024f, .bottom = -0.024f, .rack_bone = 111, .rack = {0, 0.010f, 0.250f},
                        .hold = 0.02f, .depth = 0.05f, .rack_out = {0, 0, 1}, .rack_len = 0.17f,
                        .rack_reach = kPumpReach, .bolt = true, .shells = true, .root = 108};
// (user 2026-11-26: both shotguns' loading points raised 10 cm, they were still too far under the receiver)
// (and the shell held 9 cm out along its axis, was 5: pinched at its brass, most of it past the fingers as in the
// user's photo; it sat deep in the fist)
// (its root: the game parks its shell bone outside its own reload, so the port's place is the root's: user, the
// entrance was 10-13 cm under the receiver)
// remington 870: shell 120, pump 117 (z 0.229..0.434); its loading gate (111) and ejection cover (114) stay put
// (user 2026-12-04: its entrance still 3-4 in under the receiver: 9 cm up, y 0.082 -> 0.172; then another inch, 0.197)
const GunParts kRemington = {.mag = 120, .slide = 117, .travel = 0.08f, .mid = {0.001f, 0.197f, 0.148f},
                             .up = {0, 0, 1}, .top = 0.029f, .bottom = -0.029f, .rack_bone = 117,
                             .rack = {0, 0.020f, 0.250f}, .hold = 0.02f, .depth = 0.05f, .rack_out = {0, 0, 1},
                             .rack_len = 0.17f, .rack_reach = kPumpReach, .bolt = true, .shells = true};
// the magnum: the speed loader 9 (behind the cylinder, z -0.019..-0.008 round the cylinder's axis x 0.001 y 0.045)
// with its six rounds 12..27 (into the chambers to z 0.028), the cylinder 120, the crane arm 117 before it, the
// hammer 114 (bones from its .db). The loader goes in along the barrel's way, its rounds' tips first
const GunParts kMagnum = {.mag = 9, .travel = 0, .mid = {0.001f, 0.045f, -0.0135f}, .up = {0, 0, 1}, .top = 0.0415f,
                          .bottom = -0.0055f, .bullets = 12, .hold = 0.03f, .depth = 0.02f, .revolver = true};
// the tube opens this far forward (user: farther than a shotgun's pump, the same push)
constexpr float kTubeStroke = 0.10f;
// rpg-7: the rocket 111 out of the tube's front (z 0.132..0.607 on the bore at y 0.056: its back flange at the
// muzzle, the narrow bar behind the warhead z 0.18..0.28, the warhead to 0.36, the nose); root 108. Held by the bar
// (user), its back end out past the thumb, the flange to the muzzle (it goes in backward, mesh -z)
const GunParts kRpg = {.mag = 111, .travel = 0, .mid = {0, 0.056f, 0.23f}, .up = {0, 0, -1}, .top = 0.098f,
                       .bottom = -0.377f, .hold = 0, .depth = 0.04f, .shells = true, .launcher = true,
                       .take = kTakeShoulder, .root = 108};
// the grenade launcher: the shotgun's skeleton (its .db): root 105, the tube Shotgun_Pumpgrip 111 (z 0.074..0.550),
// the grenade Shotgun_Shell 114 (z 0.109..0.199, its tip forward). The tube slides forward to open, the grenade
// goes into its back tip first (mesh +z)
// (its round is our M433, 12.2 cm, on bone 3 (vr_gun.cpp): the tube opens 13 cm for it)
const GunParts kGrl = {.mag = 3, .slide = 111, .travel = -0.13f, .mid = {0, 0.018f, 0.170f},
                       .up = {0, 0, 1}, .top = 0.061f, .bottom = -0.061f, .hold = 0.02f, .depth = 0.05f,
                       .shells = true, .launcher = true, .take = kTakeWaist, .root = 105};
// the M16's M203 (BNS), while it's empty or being loaded (the gun's pseudo code "B203"; the rifle otherwise): its
// barrel G_Slide 93 (z 0.200..0.572 round y 0.0055, r 0.035) slides forward to open; the grenade is ours (its
// GrenadeShell bone 96 has no mesh: vr_gun.cpp MakeM203Grenade, z 0.200..0.300 in the barrel's back), root 75. Its
// ammo is the weapon's second (+0xF8)
// (it opens 13 cm: the round is 12.2 cm long and goes in whole)
const GunParts kM203Tube = {.mag = 96, .slide = 93, .travel = -0.13f, .mid = {0, 0.0055f, 0.261f},
                            .up = {0, 0, 1}, .top = 0.061f, .bottom = -0.061f, .hold = 0.02f, .depth = 0.05f,
                            .shells = true, .launcher = true, .take = kTakeWaist, .root = 75};
// the silver and silenced ones are the same models (their bones checked on the disc)
const std::map<std::string, GunParts> kParts = {
    {"AK1", kAk},     {"AK5", kAk},       {"PST", kPistol}, {"PS5", kPistol}, {"GK1", kGlock}, {"GK5", kGlock},
    {"ASR", kG36},    {"AS5", kG36},      {"M16", kM16},    {"M45", kM16},    {"BNS", M203()}, {"MP1", kMp5},
    {"MP5", kMp5},    {"P90", kP90},      {"P95", kP90},    {"SMG", kUzi},    {"SM5", kUzi},   {"SM3", kMac10},
    {"MC5", kMac10},  {"SNR", kWa2000},   {"SN5", kWa2000}, {"HVY", kM249},   {"HV5", kM249},
    {"MGN", kMagnum}, {"MG5", kMagnum}, {"SHG", kSpas},   {"SH5", kSpas},     {"RM1", kRemington}, {"RM5", kRemington},
    {"RPG", kRpg},    {"GRL", kGrl},      {"B203", kM203Tube},
};
// the user's zones are tight (1-2 cm past where the hand closes on the part), so the fore-grip and the magazine
// don't overlap them; reaches are from the controller's grip point
constexpr float kRackReach = 0.025f;  // metres from the rack point the off hand's grip takes the slide (or handle)
constexpr float kRackPull = 0.06f;    // metres back the hand pulls for a full rack

// the chest: a column under the headset, its top this far below the head's middle, its bottom, its radius, and
// its middle this far ahead of the head's middle
// (user, 2026-11-24: wider, and deeper toward the chest, its front edge where it was: 13 cm ahead)
constexpr float kChestTop = 0.15f, kChestBottom = 0.50f, kChestRadius = 0.13f, kChestAhead = 0.0f;
// pulling the magazine in the gun out: the palm within this far of its body (a line along its axis, from its
// middle this far down to this far up) - about its half thickness plus 2 cm
constexpr float kPullReach = 0.035f, kPullDown = 0.08f, kPullUp = 0.02f;
// the hands' sounds: the game's own, from each gun's wave data (its .wdd, loaded as one block; the game plays them by
// name from its .db's gunaudio triggers). The .db's dictionary gives each sample's place in that block, its length
// and rate (NOTES 2026-11-22). mixer.cpp remembers where every sample the game plays lives, by length and rate; any
// of the gun's own found there gives its block (its draw plays its cock, every shot its fire loop), and a sound is
// played only if its bytes are what the disc has (whole-sample hash: guns share lengths and rates, and the silver
// ones keep the same sounds at other places). A one-piece cock sound is split where it goes quiet between the pull
// and the release (its loudness every 10 ms); long silences before a sound are cut
struct GunSound {
    uint32_t off, len, rate;  // the sample: its place in the block, bytes, Hz (len 0: none)
    uint32_t from, part;      // the part played: bytes from its start, whole adpcm blocks
    uint32_t hash;            // fnv-1a of all its bytes
};
struct WaveRef {
    uint32_t off, len, rate;
};
enum Sound { kPull, kRelease, kUnload, kLoad, kSounds };
struct GunAudio {
    std::array<GunSound, kSounds> sound;
    std::vector<WaveRef> waves;  // all its samples, to find its block by
};
// generated from the disc's dictionaries (pull, release, unload, load; then the samples)
const std::map<std::string, GunAudio> kGunAudio = {
    // AK1: AkCock0 / AkCock1, AkUnld0, AkLd0
    {"AK1", {{{{0x7C00, 3420, 20000, 0, 3420, 0x2E2819F6}, {0x6B00, 4212, 24000, 0, 4212, 0x92805E13}, {0x4000, 3492, 24000, 0, 3492, 0x5D2F0A77}, {0x4E00, 4248, 20000, 0, 4248, 0x50A04752}}},
            {{0x0000, 14076, 16000}, {0x3700, 2088, 16000}, {0x4000, 3492, 24000}, {0x4E00, 4248, 20000}, {0x5F00, 2880, 20000}, {0x6B00, 4212, 24000}, {0x7C00, 3420, 20000}, {0x8A00, 3492, 32000}, {0x9800, 2088, 32000}, {0xA100, 2304, 32000}}}},
    // AK5: AkCock0 / AkCock1, AkUnld0, AkLd0
    {"AK5", {{{{0x7C00, 3420, 20000, 0, 3420, 0x2E2819F6}, {0x6B00, 4212, 24000, 0, 4212, 0x92805E13}, {0x4000, 3492, 24000, 0, 3492, 0x5D2F0A77}, {0x4E00, 4248, 20000, 0, 4248, 0x50A04752}}},
            {{0x0000, 14076, 16000}, {0x3700, 2088, 16000}, {0x4000, 3492, 24000}, {0x4E00, 4248, 20000}, {0x5F00, 2880, 20000}, {0x6B00, 4212, 24000}, {0x7C00, 3420, 20000}, {0x8A00, 3492, 32000}, {0x9800, 2088, 32000}, {0xA100, 2304, 32000}}}},
    // AS5: Cock split, UnLd0, Ld0
    {"AS5", {{{{0x3100, 10080, 32000, 0, 4428, 0xE20062FF}, {0x3100, 10080, 32000, 4428, 5652, 0xE20062FF}, {0x5900, 8028, 32000, 0, 8028, 0x1CD8F19D}, {0x7900, 9468, 32000, 0, 9468, 0x3E04C083}}},
            {{0x0000, 9864, 16000}, {0x2700, 2484, 16000}, {0x3100, 10080, 32000}, {0x5900, 8028, 32000}, {0x7900, 9468, 32000}, {0x9E00, 2304, 32000}}}},
    // ASR: Cock split, UnLd0, Ld0
    {"ASR", {{{{0x3E00, 10080, 32000, 0, 4428, 0xE20062FF}, {0x3E00, 10080, 32000, 4428, 5652, 0xE20062FF}, {0x6600, 8028, 32000, 0, 8028, 0x1CD8F19D}, {0x8600, 9468, 32000, 0, 9468, 0x3E04C083}}},
            {{0x0000, 13212, 16000}, {0x3400, 2484, 16000}, {0x3E00, 10080, 32000}, {0x6600, 8028, 32000}, {0x8600, 9468, 32000}, {0xAB00, 2304, 32000}, {0xB500, 3816, 44100}, {0xC400, 2844, 20000}}}},
    // BNS: M16Cock0 split, M16UnLd0, M16Ld0
    {"BNS", {{{{0x4700, 10584, 24000, 1296, 4284, 0x6E56549C}, {0x4700, 10584, 24000, 6084, 4500, 0x6E56549C}, {0x9C00, 4068, 24000, 0, 4068, 0x0EA608D5}, {0x7100, 5184, 24000, 0, 5184, 0xC3C300CF}}},
            {{0x0000, 14112, 16000}, {0x3800, 3708, 16000}, {0x4700, 10584, 24000}, {0x7100, 5184, 24000}, {0x8600, 5400, 24000}, {0x9C00, 4068, 24000}, {0xAC00, 2304, 32000}, {0xB600, 10944, 20000}}}},
    // GK1: GkCock0 split, GkUnld0, Gkld0
    {"GK1", {{{{0x3400, 4320, 32000, 0, 1584, 0x7F632B14}, {0x3400, 4320, 32000, 1584, 2736, 0x7F632B14}, {0x4500, 4284, 32000, 0, 4284, 0x90B12E78}, {0x5600, 8028, 32000, 0, 8028, 0x5E49EA0B}}},
            {{0x0000, 10332, 16000}, {0x2900, 2628, 16000}, {0x3400, 4320, 32000}, {0x4500, 4284, 32000}, {0x5600, 8028, 32000}, {0x7600, 3564, 44100}}}},
    // GK5: GkCock0 split, GkUnld0, Gkld0
    {"GK5", {{{{0x3400, 4320, 32000, 0, 1584, 0x7F632B14}, {0x3400, 4320, 32000, 1584, 2736, 0x7F632B14}, {0x4500, 4284, 32000, 0, 4284, 0x90B12E78}, {0x5600, 8028, 32000, 0, 8028, 0x5E49EA0B}}},
            {{0x0000, 10332, 16000}, {0x2900, 2628, 16000}, {0x3400, 4320, 32000}, {0x4500, 4284, 32000}, {0x5600, 8028, 32000}, {0x7600, 3564, 44100}}}},
    // HV5: HvMgnCk0 / HvMgnCk1 (from 0.28 s), HvMgnULd0, HvMgnLd0 (its first 0.4 s)
    {"HV5", {{{{0xAC00, 2952, 20000, 0, 2952, 0x3070236B}, {0x9200, 6444, 20000, 3096, 3348, 0x6CDA777D}, {0x7A00, 3276, 20000, 0, 3276, 0x0A7C232F}, {0x3900, 16488, 20000, 0, 4428, 0x97A3F090}}},
            {{0x0000, 10692, 16000}, {0x2A00, 3672, 16000}, {0x3900, 16488, 20000}, {0x7A00, 3276, 20000}, {0x8700, 2664, 20000}, {0x9200, 6444, 20000}, {0xAC00, 2952, 20000}}}},
    // HVY: HvMgnCk0 / HvMgnCk1 (from 0.28 s), HvMgnULd0, HvMgnLd0 (its first 0.4 s)
    {"HVY", {{{{0xAC00, 2952, 20000, 0, 2952, 0x3070236B}, {0x9200, 6444, 20000, 3096, 3348, 0x6CDA777D}, {0x7A00, 3276, 20000, 0, 3276, 0x0A7C232F}, {0x3900, 16488, 20000, 0, 4428, 0x97A3F090}}},
            {{0x0000, 10692, 16000}, {0x2A00, 3672, 16000}, {0x3900, 16488, 20000}, {0x7A00, 3276, 20000}, {0x8700, 2664, 20000}, {0x9200, 6444, 20000}, {0xAC00, 2952, 20000}}}},
    // M16: M16Cock0 split, M16UnLd0, M16Ld0
    {"M16", {{{{0x4700, 10584, 24000, 1296, 4284, 0x6E56549C}, {0x4700, 10584, 24000, 6084, 4500, 0x6E56549C}, {0xA600, 4068, 24000, 0, 4068, 0x0EA608D5}, {0x7B00, 5184, 24000, 0, 5184, 0xC3C300CF}}},
            {{0x0000, 14112, 16000}, {0x3800, 3708, 16000}, {0x4700, 10584, 24000}, {0x7100, 2304, 32000}, {0x7B00, 5184, 24000}, {0x9000, 5400, 24000}, {0xA600, 4068, 24000}}}},
    // M45: M16Cock0 split, M16UnLd0, M16Ld0
    {"M45", {{{{0x4700, 10584, 24000, 1296, 4284, 0x6E56549C}, {0x4700, 10584, 24000, 6084, 4500, 0x6E56549C}, {0xA600, 4068, 24000, 0, 4068, 0x0EA608D5}, {0x7B00, 5184, 24000, 0, 5184, 0xC3C300CF}}},
            {{0x0000, 14112, 16000}, {0x3800, 3708, 16000}, {0x4700, 10584, 24000}, {0x7100, 2304, 32000}, {0x7B00, 5184, 24000}, {0x9000, 5400, 24000}, {0xA600, 4068, 24000}}}},
    // MC5: Cock split, UnLd0, Ld0
    {"MC5", {{{{0x0F00, 10728, 32000, 0, 3528, 0x5A3BB6DF}, {0x0F00, 10728, 32000, 4248, 6480, 0x5A3BB6DF}, {0x5D00, 7632, 32000, 0, 7632, 0x5411B702}, {0x3900, 8964, 32000, 0, 8964, 0xF2D330E7}}},
            {{0x0000, 1620, 16000}, {0x0700, 1800, 16000}, {0x0F00, 10728, 32000}, {0x3900, 8964, 32000}, {0x5D00, 7632, 32000}, {0x7B00, 2304, 32000}}}},
    // MP1: Mp1Cock0 / Mp1Tap0, Mp1Unld0, Mp1Ld0
    {"MP1", {{{{0x2E00, 2448, 24000, 0, 2448, 0xCAF94164}, {0x6500, 1548, 24000, 0, 1548, 0xE35032EB}, {0x3800, 5256, 24000, 0, 5256, 0xD5391FD9}, {0x4D00, 3456, 24000, 0, 3456, 0x29EC2E9A}}},
            {{0x0000, 9252, 16000}, {0x2500, 2124, 16000}, {0x2E00, 2448, 24000}, {0x3800, 5256, 24000}, {0x4D00, 3456, 24000}, {0x5B00, 2304, 32000}, {0x6500, 1548, 24000}}}},
    // MP5: Mp1Cock0 / Mp1Tap0, Mp1Unld0, Mp1Ld0
    {"MP5", {{{{0x2D00, 2448, 24000, 0, 2448, 0xCAF94164}, {0x6400, 1548, 24000, 0, 1548, 0xE35032EB}, {0x3700, 5256, 24000, 0, 5256, 0xD5391FD9}, {0x4C00, 3456, 24000, 0, 3456, 0x29EC2E9A}}},
            {{0x0000, 9252, 16000}, {0x2500, 1800, 16000}, {0x2D00, 2448, 24000}, {0x3700, 5256, 24000}, {0x4C00, 3456, 24000}, {0x5A00, 2304, 32000}, {0x6400, 1548, 24000}}}},
    // P90: P90Cock0 split, P90Unld0, P90Ld0
    {"P90", {{{{0x3D00, 6480, 20000, 0, 2592, 0xCD6D7398}, {0x3D00, 6480, 20000, 2592, 3888, 0xCD6D7398}, {0x2400, 6156, 24000, 0, 6156, 0x7C4C5E61}, {0x6B00, 4068, 24000, 0, 4068, 0xA1327656}}},
            {{0x0000, 7236, 16000}, {0x1D00, 1620, 16000}, {0x2400, 6156, 24000}, {0x3D00, 6480, 20000}, {0x5700, 4932, 24000}, {0x6B00, 4068, 24000}, {0x7B00, 2304, 32000}}}},
    // P95: P90Cock0 split, P90Unld0, P90Ld0
    {"P95", {{{{0x3D00, 6480, 20000, 0, 2592, 0xCD6D7398}, {0x3D00, 6480, 20000, 2592, 3888, 0xCD6D7398}, {0x2400, 6156, 24000, 0, 6156, 0x7C4C5E61}, {0x6B00, 4068, 24000, 0, 4068, 0xA1327656}}},
            {{0x0000, 7236, 16000}, {0x1D00, 1620, 16000}, {0x2400, 6156, 24000}, {0x3D00, 6480, 20000}, {0x5700, 4932, 24000}, {0x6B00, 4068, 24000}, {0x7B00, 2304, 32000}}}},
    // PS5: PstBrch0 / PstBbrch1, PstUnld0, PstLd0
    {"PS5", {{{{0x5E00, 5436, 32000, 0, 5436, 0xE746C894}, {0x4A00, 5112, 32000, 0, 5112, 0x03BF92D7}, {0x7E00, 9036, 32000, 0, 9036, 0x68CE3699}, {0xCF00, 6552, 24000, 0, 6552, 0x9A9A6C24}}},
            {{0x0000, 15264, 16000}, {0x3C00, 3348, 16000}, {0x4A00, 5112, 32000}, {0x5E00, 5436, 32000}, {0x7400, 2484, 24000}, {0x7E00, 9036, 32000}, {0xA200, 5400, 24000}, {0xB800, 5652, 32000}, {0xCF00, 6552, 24000}}}},
    // PST: PstBrch0 / PstBbrch1, PstUnld0, PstLd0
    {"PST", {{{{0x5E00, 5436, 32000, 0, 5436, 0xE746C894}, {0x4A00, 5112, 32000, 0, 5112, 0x03BF92D7}, {0x7400, 9036, 32000, 0, 9036, 0x68CE3699}, {0xC500, 6552, 24000, 0, 6552, 0x9A9A6C24}}},
            {{0x0000, 15264, 16000}, {0x3C00, 3348, 16000}, {0x4A00, 5112, 32000}, {0x5E00, 5436, 32000}, {0x7400, 9036, 32000}, {0x9800, 5400, 24000}, {0xAE00, 5652, 32000}, {0xC500, 6552, 24000}, {0xDF00, 2484, 24000}}}},
    // SM3: Cock split, UnLd0, Ld0
    {"SM3", {{{{0x1700, 10728, 32000, 0, 3528, 0x5A3BB6DF}, {0x1700, 10728, 32000, 4248, 6480, 0x5A3BB6DF}, {0x6500, 7632, 32000, 0, 7632, 0x5411B702}, {0x4100, 8964, 32000, 0, 8964, 0xF2D330E7}}},
            {{0x0000, 3672, 16000}, {0x0F00, 1800, 16000}, {0x1700, 10728, 32000}, {0x4100, 8964, 32000}, {0x6500, 7632, 32000}, {0x8300, 2304, 32000}}}},
    // SM5: Cock split, UnLd0, Ld0
    {"SM5", {{{{0x4F00, 10728, 32000, 0, 3528, 0x5A3BB6DF}, {0x4F00, 10728, 32000, 4248, 6480, 0x5A3BB6DF}, {0x0D00, 7632, 32000, 0, 7632, 0x5411B702}, {0x2B00, 8964, 32000, 0, 8964, 0xF2D330E7}}},
            {{0x0000, 1404, 16000}, {0x0600, 1620, 16000}, {0x0D00, 7632, 32000}, {0x2B00, 8964, 32000}, {0x4F00, 10728, 32000}, {0x7900, 2304, 32000}}}},
    // SMG: Cock split, UnLd0, Ld0
    {"SMG", {{{{0x6D00, 10728, 32000, 0, 3528, 0x5A3BB6DF}, {0x6D00, 10728, 32000, 4248, 6480, 0x5A3BB6DF}, {0x2B00, 7632, 32000, 0, 7632, 0x5411B702}, {0x4900, 8964, 32000, 0, 8964, 0xF2D330E7}}},
            {{0x0000, 9000, 16000}, {0x2400, 1620, 16000}, {0x2B00, 7632, 32000}, {0x4900, 8964, 32000}, {0x6D00, 10728, 32000}, {0x9700, 2304, 32000}}}},
    // RM1: Cock0 / Cock1 (pump back / forward), none, Ld0 (a shell in)
    {"RM1", {{{{0x4600, 5580, 44100, 0, 5580, 0xA9061860}, {0x5C00, 3240, 24000, 0, 3240, 0x053F8787}, {}, {0x6900, 3204, 24000, 0, 3204, 0x803CF044}}},
            {{0x0000, 14076, 16000}, {0x3700, 3672, 16000}, {0x4600, 5580, 44100}, {0x5C00, 3240, 24000}, {0x6900, 3204, 24000}, {0x7600, 3996, 24000}}}},
    // RM5: Cock0 / Cock1 (pump back / forward), none, Ld0 (a shell in)
    {"RM5", {{{{0x4600, 5580, 44100, 0, 5580, 0xA9061860}, {0x5C00, 3240, 24000, 0, 3240, 0x053F8787}, {}, {0x6900, 3204, 24000, 0, 3204, 0x803CF044}}},
            {{0x0000, 14076, 16000}, {0x3700, 3672, 16000}, {0x4600, 5580, 44100}, {0x5C00, 3240, 24000}, {0x6900, 3204, 24000}, {0x7600, 3996, 24000}}}},
    // SH5: Cock0 split (pump back / forward, at 0.23 s), none, Ld1 (a shell in)
    {"SH5", {{{{0x4F00, 7452, 24000, 0, 3024, 0xCEC65153}, {0x4F00, 7452, 24000, 3024, 4428, 0xCEC65153}, {}, {0x6D00, 7560, 20000, 0, 7560, 0x2DDC683F}}},
            {{0x0000, 16380, 16000}, {0x4000, 3672, 16000}, {0x4F00, 7452, 24000}, {0x6D00, 7560, 20000}}}},
    // SHG: Cock0 split (pump back / forward, at 0.23 s), none, Ld1 (a shell in)
    {"SHG", {{{{0x4F00, 7452, 24000, 0, 3024, 0xCEC65153}, {0x4F00, 7452, 24000, 3024, 4428, 0xCEC65153}, {}, {0x6D00, 7560, 20000, 0, 7560, 0x2DDC683F}}},
            {{0x0000, 16380, 16000}, {0x4000, 3672, 16000}, {0x4F00, 7452, 24000}, {0x6D00, 7560, 20000}}}},
    // MG5: none / MgnLd3 (the cylinder shut), MgnUnLd0 (out), MgnLd0 (the rounds in)
    {"MG5", {{{{}, {0xA300, 7740, 44100, 0, 7740, 0xCE16E017}, {0x4B00, 6228, 44100, 0, 6228, 0xB7B25D10}, {0x6400, 6660, 44100, 0, 6660, 0x8A737FA6}}},
            {{0x0000, 15264, 16000}, {0x3C00, 3672, 16000}, {0x4B00, 6228, 44100}, {0x6400, 6660, 44100}, {0x7F00, 4788, 44100}, {0x9200, 4176, 44100}, {0xA300, 7740, 44100}, {0xC200, 5508, 24000}}}},
    // MGN: none / MgnLd3 (the cylinder shut), MgnUnLd0 (out), MgnLd0 (the rounds in)
    {"MGN", {{{{}, {0xA300, 7740, 44100, 0, 7740, 0xCE16E017}, {0x4B00, 6228, 44100, 0, 6228, 0xB7B25D10}, {0x6400, 6660, 44100, 0, 6660, 0x8A737FA6}}},
            {{0x0000, 15264, 16000}, {0x3C00, 3672, 16000}, {0x4B00, 6228, 44100}, {0x6400, 6660, 44100}, {0x7F00, 4788, 44100}, {0x9200, 4176, 44100}, {0xA300, 7740, 44100}, {0xC200, 5508, 24000}}}},
    // SN5: none / Cock0, Unld0 (from 0.3 s), Ld0
    {"SN5", {{{{}, {0x7A00, 6156, 32000, 0, 6156, 0xEC278F45}, {0x5600, 5112, 20000, 3312, 1800, 0x6A6ECB74}, {0x6A00, 3996, 20000, 0, 3996, 0x03DCA205}}},
            {{0x0000, 18036, 16000}, {0x4700, 3672, 16000}, {0x5600, 5112, 20000}, {0x6A00, 3996, 20000}, {0x7A00, 6156, 32000}}}},
    // SNR: none / Cock0, Unld0 (from 0.3 s), Ld0
    {"SNR", {{{{}, {0x7A00, 6156, 32000, 0, 6156, 0xEC278F45}, {0x5600, 5112, 20000, 3312, 1800, 0x6A6ECB74}, {0x6A00, 3996, 20000, 0, 3996, 0x03DCA205}}},
            {{0x0000, 18036, 16000}, {0x4700, 3672, 16000}, {0x5600, 5112, 20000}, {0x6A00, 3996, 20000}, {0x7A00, 6156, 32000}, {0x9300, 3852, 24000}, {0xA300, 4644, 24000}, {0xB600, 4644, 24000}, {0xC900, 3204, 24000}}}},
};
constexpr float kSoundGain = 0.8f;
const char* const kSoundNames[kSounds] = {"pull", "release", "unload", "load"};

uint32_t Fnv(const uint8_t* p, uint32_t n) {
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

// where the gun's sound is now: the sample itself where the game played it, else where any of its samples puts its
// block; 0 if not found
uint32_t FindGunSound(const GunAudio& g, const GunSound& s) {
    auto is = [&](uint32_t at) {
        const uint8_t* p = static_cast<const uint8_t*>(HostPtr(at));
        return p && HostPtr(at + s.len - 1) && Fnv(p, s.len) == s.hash;
    };
    if (uint32_t a = sound::FindSample(s.len, s.rate); a && is(a)) return a;
    for (const WaveRef& w : g.waves)
        if (uint32_t a = sound::FindSample(w.len, w.rate)) {
            uint32_t at = a - w.off + s.off;
            if (is(at)) return at;
        }
    return 0;
}

// a gun's sound by its name in the .db's wave dictionary (entries: u32 0x0043CDC0, rate, 4, length, ..., the sample's
// offset in the .wdd at +0x40, its name at +0x60), played from the .wdd as read from the disc. Both files read once
// a gun. false: no such sound
// (from, part: a slice of it in bytes, whole 36-byte blocks; part 0 the rest of it)
bool FindNamedSound(const std::string& gun, const char* name, const uint8_t*& p, uint32_t& len, uint32_t& rate) {
    const std::string code = gun == "B203" ? "BNS" : gun;  // the M203's sounds are in the M16's files
    struct Files {
        std::vector<uint8_t> db, wdd;
    };
    static std::map<std::string, Files> files;
    auto f = files.find(code);
    if (f == files.end()) {
        Files n;
        if (!weapons::GunDb(code, n.db) || !weapons::GunWaves(code, n.wdd)) n = {};
        f = files.emplace(code, std::move(n)).first;
    }
    const std::vector<uint8_t>& db = f->second.db;
    const std::vector<uint8_t>& wdd = f->second.wdd;
    for (size_t o = 0; o + 0x61 <= db.size(); o += 4) {
        uint32_t magic;
        std::memcpy(&magic, &db[o], 4);
        if (magic != 0x0043CDC0) continue;
        // (the fields before it can hold letters: AK1's FireSelect entry has a 'd'); some carry the gun's prefix
        // ("Rpg-Ld0", "Grdlch-Cock"): the part after its dash
        const char* at = reinterpret_cast<const char*>(&db[o + 0x60]);
        std::string full(at, strnlen(at, std::min<size_t>(32, db.size() - o - 0x60)));
        size_t dash = full.rfind('-');
        if ((dash == std::string::npos ? full : full.substr(dash + 1)) != name) continue;
        uint32_t off;
        std::memcpy(&rate, &db[o + 4], 4);
        std::memcpy(&len, &db[o + 12], 4);
        std::memcpy(&off, &db[o + 0x40], 4);
        len -= len % 36;  // whole adpcm blocks
        if (!len || uint64_t(off) + len > wdd.size()) return false;
        p = wdd.data() + off;
        return true;
    }
    LOG_FIRST(8, "vr reload: %s has no sound %s", code.c_str(), name);
    return false;
}
bool PlayNamedSound(const std::string& gun, const char* name, uint32_t from = 0, uint32_t part = 0,
                    float gain = kSoundGain) {
    const uint8_t* p;
    uint32_t len, rate;
    if (!FindNamedSound(gun, name, p, len, rate) || from >= len) return false;
    len = part ? std::min(part, len - from) : len - from;
    sound::CueAdpcm(p + from, len, rate, gain);
    if (!part) LOGR("vr reload: %s %s from the disc (%u bytes at %u Hz)", gun.c_str(), name, len, rate);
    return true;
}

void PlaySound(const std::string& code, Sound which) {
    auto it = kGunAudio.find(code);
    if (it == kGunAudio.end()) {
        // none tabled (the launchers): the usual names (the grenade launcher's Grdlch-Cock opens, -C0 shuts; the
        // rpg's Rpg-Ld0 loads)
        static const char* const kNames[kSounds][2] = {{"Cock", "Cock0"}, {"C0", "Cock"}, {"UnLd0", "Unld0"},
                                                       {"Ld0", "Attach0"}};
        for (const char* n : kNames[which])
            if (PlayNamedSound(code, n)) return;
    }
    if (it != kGunAudio.end()) {
        const GunSound& s = it->second.sound[which];
        if (!s.len) return;  // none for this part (the walther's whole rack plays on its release)
        if (uint32_t at = FindGunSound(it->second, s)) {
            sound::CueSample(at + s.from, s.part, s.rate, kSoundGain);
            LOGR("vr reload: %s %s: the game's sample at %08X", code.c_str(), kSoundNames[which], at);
            return;
        }
        // none of the gun's samples played yet (a pistol never fired, an Uzi's draw plays nothing): from its .wdd on
        // the disc, read once, the same bytes (checked by the same hash)
        static std::map<std::string, std::vector<uint8_t>> files;
        auto f = files.find(code);
        if (f == files.end()) {
            std::vector<uint8_t> d;
            if (!weapons::GunWaves(code, d)) LOGR("vr reload: %s: no .wdd on the disc", code.c_str());
            f = files.emplace(code, std::move(d)).first;
        }
        const std::vector<uint8_t>& d = f->second;
        if (uint64_t(s.off) + s.len <= d.size() && Fnv(d.data() + s.off, s.len) == s.hash) {
            sound::CueAdpcm(d.data() + s.off + s.from, s.part, s.rate, kSoundGain);
            LOGR("vr reload: %s %s: from the disc's .wdd at +%X", code.c_str(), kSoundNames[which], s.off);
            return;
        }
        LOGR("vr reload: %s %s sound not found (%u bytes at %u Hz)", code.c_str(), kSoundNames[which], s.len, s.rate);
    }
    if (which == kPull || which == kRelease) sound::Cue(which == kRelease ? 1 : 0);  // ours: a rack's clicks
}
void PlayRack(const std::string& code, bool release) { PlaySound(code, release ? kRelease : kPull); }
// seating (the user's rule): the held magazine's top within this far of the well (the line from its mouth up to
// where the top sits seated), whatever angle it's held at; then it slides home along the well in this long
float g_well_low = 0;     // how far out it has been since then
bool g_well_left = true;  // the held magazine has been clear of the well since it was pulled out (game thread)
constexpr float kSeatReach = 0.02f, kSeatTime = 0.1f;
constexpr float kWellReach = 0.045f, kWellAlong = 0.09f, kWellAlongPistol = 0.04f, kWellBelow = 0.04f, kWellOver = 0.05f;
// a magazine's base: what's left out of a well that takes all the rest (a pistol's)
constexpr float kMagBase = 0.015f;
// the fist's axis (little finger to thumb) against the controller's aim: tilted up from its -z toward its +y
constexpr float kRodTilt = 55 * 3.14159265f / 180;
// a shell goes in with its tip within this far of the loading port's line (the user's tight zones are for magazines)
constexpr float kShellReach = 0.03f;
constexpr float kShellBall = 0.08f, kShellAbove = 0.02f;  // the shotguns' loading ball (user: a few inches round)
// knocking the old magazine out with the fresh one: within this far of its well, the hand this fast (m/s)
constexpr float kKnockReach = 0.12f, kKnockSpeed = 0.6f;

std::atomic<uint32_t> g_ctrl{0};  // the weapon in the player's hand (its state machine's controller)
// VrMag: 0 in the gun (hand empty), 1 out (falling, then gone; hand empty), 2 in the off hand (the well empty),
// 3 a fresh one in the off hand with the old one still in the gun (to knock it out with)
std::atomic<int> g_state{0};
// (user 2026-12-18, blackVR's way: MIT) an empty gun given a fresh magazine owes a rack: till it's racked the off
// hand's next grip on the gun is the charging handle (or slide), not the fore-grip, so the step can't be missed. Only
// then: a gun with a round chambered needs nothing. Magazine guns only (not the shotguns, launchers, revolver, M249)
std::atomic<bool> g_rack_owed{false};
std::atomic<float> g_rack_dist{1e9f};
constexpr float kOwedReach = 0.12f;  // the handle taken from this far while owed (blackVR's 12 cm)
std::atomic<bool> g_empty{false};  // the held gun has no round in its magazine or chamber (its rounds not drawn)
std::atomic<bool> g_seat_pin{false};  // a magazine just seated by hand: the hand stays on it (vr_gun.cpp)
std::atomic<bool> g_from_hand{false};  // the magazine falling now left the hand (else it left the gun)
std::atomic<int> g_bone{-1};  // the held gun's magazine bone, -1 none (not drawn moving)
GunParts g_parts;  // the held gun's (game thread writes, render reads: copied under g_lock)
// the slide: locked back when the gun ran dry; a magazine seated then waits for a rack (its rounds pending);
// the off hand's grip near it pulls it (0 forward .. 1 back)
std::atomic<float> g_slide{0};
std::atomic<float> g_handle{0};  // the hand's pull alone (a lock_bone gun's handle: the lock leaves it home)
bool g_locked = false;
uint16_t g_pending = 0;
bool g_spent = false;  // a bolt worked by hand, fired: the chamber empty, the bolt forward (the rounds wait for a rack)
bool g_racking = false;
float g_rack_from = 0;
// each gun's slide while it's put away (a switch mustn't carry one gun's lock or pending rounds to the next)
struct SlideKeep { bool locked = false, spent = false; uint16_t pending = 0; int cases = 0; };
std::map<std::string, SlideKeep> g_kept;
std::atomic<bool> g_manual{false};  // the held gun is reloaded by hand
// the revolver (user): the gun hand's A lets the cylinder go (the latch); it swings out on its crane with the gun
// angled down (the muzzle under kCylDown) or rolled counter-clockwise past kCylRoll; out, a speed loader from the
// chest (grip: thumb and fingers) seats its rounds, the off hand's swipe across it spins it, and a grip on it with the
// off hand, or a clockwise flick of the gun hand, shuts it. Its rounds can't fire while it's out (they wait)
constexpr float kCylDown = -45 * 3.14159265f / 180, kCylRoll = -45 * 3.14159265f / 180;
constexpr float kCylFlick = 6.0f;      // rad/s clockwise roll that shuts it
constexpr float kCylReach = 0.08f;     // the off hand this near it spins or shuts it
constexpr float kCylRadius = 0.02f;    // where a swipe turns it (m): its speed over this is the spin's
std::atomic<float> g_cyl_out{0};       // the cylinder's swing, 0 shut .. 1 out (eased: drawn by vr_gun.cpp)
std::atomic<float> g_cyl_spin{0};      // its turn about its own axis, radians
std::atomic<int> g_cyl_rounds{0};       // chambers with a round or a fired case in them (drawn so)
int g_cyl_cases = 0;  // of them the fired ones: they stay in it till it's swung out, then fall out of its back
bool g_cyl_open = false, g_cyl_latch = false;
float g_cyl_rate = 0;  // spin, rad/s
// reloaded by the game still: launchers (phase 5 later) and the magnum (a revolver's speed loader: the user's, not
// like the pistols)
const char* const kGameReload[] = {"none"};
std::mutex g_lock;
float g_well[3];  // the magazine's middle where it sits in the gun, C (renderer, each gun draw)
float g_axis[3] = {0, 1, 0};  // the way it goes into the gun (its up), C
float g_mag_top = 0.05f, g_mag_bottom = -0.05f;  // its top and bottom from its middle along its up (measured)
// seating: the magazine sliding home from this far out (along the well), since then
bool g_seating = false;
float g_seat_from = 0;
std::chrono::steady_clock::time_point g_seat_at;
float g_throw[3] = {};        // a thrown magazine's velocity, C
std::atomic<float> g_insert{-1};
float g_rack_at[3], g_rack_to[3];  // the rack zone's ends in C (renderer, each gun draw)
std::atomic<float> g_rack_roll{0};
float g_rack_up[3], g_rack_fwd[3];  // the rack part's up and forward (to the muzzle) in C
bool g_rack_ok = false;
std::atomic<bool> g_near_rack{false};  // the off hand at a part or the chest (the fore-grip mustn't take that grip)
// the off hand at a shotgun's pump (its rack zone, 6 cm): the fore-grip takes there too (user 2026-12-02: after
// loading shells no grip on the pump took; the log had the hand 1-4 cm from the pump and 25 cm from the fore-grip's
// point, the game's palm it's measured from gone off with the shell's pose)
std::atomic<bool> g_near_pump{false};
std::atomic<bool> g_rack_held{false};
bool g_rack_back_cued = false;
bool g_well_ok = false;
std::chrono::steady_clock::time_point g_out_at;

uint32_t Player() { return R32(kWorld) + kWorldPlayer; }
bool On() { return xr::Active() && Opt().vr_manual_reload; }

struct Ammo {
    uint32_t ctrl = 0, ammo = 0, reserve = 0;  // reserve: the word's address
    uint32_t size = 0;
    uint32_t clip = kAmmoClip;  // where its rounds are (the M203's: kAmmoRounds2)
};
bool ReadAmmo(Ammo& a, bool second = false) {
    if (!R32(kWorld)) return false;
    a.ctrl = weapons::HeldWeapon();
    if (!a.ctrl) return false;
    a.ammo = R32(a.ctrl + (second ? kCtrlAmmo2 : kCtrlAmmo));
    a.clip = second ? kAmmoRounds2 : kAmmoClip;
    uint32_t kind = a.ammo ? R32(a.ammo + kAmmoKind) : 0, pool = R32(a.ctrl + kCtrlReserves);
    if (!kind || !pool) return false;
    a.size = R32(kind + kKindSize);
    a.reserve = pool + R32(kind + kKindSlot) * 2;
    return a.size > 0 && a.size < 1000;
}


// the chest: a column under the headset, a little ahead of the head's middle, turned with the head's yaw (local
// space)
bool NearChest(const xr::Hand& h, const float* head) {
    float hy, hp;
    if (!xr::HeadAngles(hy, hp)) return false;
    float dx = h.pos[0] - (head[0] - std::sin(hy) * kChestAhead), dz = h.pos[2] - (head[2] - std::cos(hy) * kChestAhead);
    float down = head[1] - h.pos[1];
    return dx * dx + dz * dz < kChestRadius * kChestRadius && down > kChestTop && down < kChestBottom;
}

// over the left shoulder (a rocket: user): a ball just above it, a little behind the headset (the weapon switch's
// over the right, mirrored, a little bigger)
// (user 2026-12-04: further out along the shoulder, a few inches from the side of the head: 15 to 22 cm out from the
// head's middle, the side of the head about 9 cm, and level with it, 8 cm back to 3)
// (user 2026-12-07: more on top of the shoulder, and out along it a few inches further from the head: a stretch along
// the shoulder from 14 to 30 cm out of the head's middle, 15 cm under the eyes, 3 cm back; was a ball 22 cm out, 8 under)
constexpr float kLShoulderNear = -0.14f, kLShoulderFar = -0.30f, kLShoulderBack = 0.03f, kLShoulderUp = -0.15f,
                kLShoulderReach = 0.12f;
bool NearLeftShoulder(const xr::Hand& h, const float* head) {
    float hy, hp;
    if (!xr::HeadAngles(hy, hp)) return false;
    float d[3] = {h.pos[0] - head[0], h.pos[1] - head[1], h.pos[2] - head[2]};
    float right = d[0] * std::cos(hy) - d[2] * std::sin(hy), back = d[0] * std::sin(hy) + d[2] * std::cos(hy);
    const float on = std::clamp(right, kLShoulderFar, kLShoulderNear);  // (left is negative)
    float e[3] = {right - on, back - kLShoulderBack, d[1] - kLShoulderUp};
    return e[0] * e[0] + e[1] * e[1] + e[2] * e[2] < kLShoulderReach * kLShoulderReach;
}
// low by the waist (grenades: user): a column under the chest's, wider
constexpr float kWaistTop = 0.45f, kWaistBottom = 0.85f, kWaistRadius = 0.18f, kWaistAhead = 0.04f;
bool NearWaist(const xr::Hand& h, const float* head) {
    float hy, hp;
    if (!xr::HeadAngles(hy, hp)) return false;
    float dx = h.pos[0] - (head[0] - std::sin(hy) * kWaistAhead), dz = h.pos[2] - (head[2] - std::cos(hy) * kWaistAhead);
    float down = head[1] - h.pos[1];
    return dx * dx + dz * dz < kWaistRadius * kWaistRadius && down > kWaistTop && down < kWaistBottom;
}

// a hand's grip position in C (the head angles the camera was built from)
void PalmInCamera(const xr::Hand& h, float yaw, float pitch, float* c) {
    float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    float U[9] = {cy, sy * sp, sy * cp, 0, cp, -sp, -sy, cy * sp, cy * cp};
    float p[3] = {h.pos[0], h.pos[1] + xr::kEyeRaise + VrViewLift(), h.pos[2]};
    for (int i = 0; i < 3; i++) c[i] = U[i] * p[0] + U[3 + i] * p[1] + U[6 + i] * p[2];
}

// the magazine held in a hand, in C: its middle, its up (the fist's axis, out past the thumb) and its front (the
// controller's forward, square to that). Upright in the fist, as a magazine is carried to a well
}  // namespace
bool VrHeldMagAxes(const float* fl, const float* ul, const float* xl, float* rl, float* frl, float& hold, float& out_x);
namespace {
bool UprightMag() {
    std::lock_guard lock(g_lock);
    return !g_parts.shells && !g_parts.launcher && !g_parts.revolver;
}
bool HeldMagOf(const xr::Hand& h, float yaw, float pitch, float hold, float* mid, float* up, float* front) {
    if (!h.ok || !h.aim_ok) return false;
    float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    float U[9] = {cy, sy * sp, sy * cp, 0, cp, -sp, -sy, cy * sp, cy * cp};
    const float* q = h.aim;
    float fl[3] = {-2 * (q[0] * q[2] + q[3] * q[1]), -2 * (q[1] * q[2] - q[3] * q[0]),
                   -(1 - 2 * (q[0] * q[0] + q[1] * q[1]))};
    float ul[3] = {2 * (q[0] * q[1] - q[3] * q[2]), 1 - 2 * (q[0] * q[0] + q[2] * q[2]), 2 * (q[1] * q[2] + q[3] * q[0])};
    float c = std::cos(kRodTilt), s = std::sin(kRodTilt), rl[3], frl[3];
    for (int i = 0; i < 3; i++) rl[i] = c * fl[i] + s * ul[i], frl[i] = -s * fl[i] + c * ul[i];
    // front: square to the axis, the forward side of the fist (fl rotated on by the same tilt, negated: forward-down)
    for (int i = 0; i < 3; i++) frl[i] = -frl[i];
    // a rifle's or sniper's magazine (user 2026-11-27, a photo): the palm on its flat side, the fingers across it,
    // upright over the thumb (the controller's top), its front forward (the controller's way); shells, rockets and
    // grenades stay in the fist
    if (UprightMag())
        for (int i = 0; i < 3; i++) rl[i] = ul[i], frl[i] = fl[i];
    float p[3];
    PalmInCamera(h, yaw, pitch, p);
    {
        // the P90's magazine and the magnum's speed loader as blackVR holds them (VrHeldMagAxes)
        const float xl[3] = {ul[1] * -fl[2] - ul[2] * -fl[1], ul[2] * -fl[0] - ul[0] * -fl[2], ul[0] * -fl[1] - ul[1] * -fl[0]};
        float out_x = 0;
        if (VrHeldMagAxes(fl, ul, xl, rl, frl, hold, out_x))
            for (int i = 0; i < 3; i++) p[i] += (U[i] * xl[0] + U[3 + i] * xl[1] + U[6 + i] * xl[2]) * out_x;
    }
    // a shell pinched between the thumb and index finger (user 2026-11-27, it sat too far out): along the fingers,
    // its brass at the fingertips' middle as drawn (vr_gun.cpp VrPinchAt, the controller's axes from its grip)
    float pinch[3];
    if (VrPinchAt(pinch)) {
        float xl[3] = {ul[1] * -fl[2] - ul[2] * -fl[1], ul[2] * -fl[0] - ul[0] * -fl[2], ul[0] * -fl[1] - ul[1] * -fl[0]};
        float o[3];
        // (user 2026-12-04, a picture of the game's own hand loading a shotgun: the shell stood up out of the pinch,
        // red end up, the brass in the thumb and index finger, leaning toward the gun: the controller's top leaned
        // kShellLean on toward its way. A shell's length is its up (seen up close, dev_fakeleft_near, 2026-12-04:
        // laid on the front it lay flat under the fist), the front square to it; its middle up the line from the pinch
        float lc = std::cos(VrShellLean()), ls = std::sin(VrShellLean());
        for (int i = 0; i < 3; i++)
            rl[i] = lc * ul[i] + ls * fl[i], frl[i] = ls * ul[i] - lc * fl[i],
            o[i] = xl[i] * pinch[0] + ul[i] * pinch[1] - fl[i] * pinch[2];
        for (int i = 0; i < 3; i++) p[i] += U[i] * o[0] + U[3 + i] * o[1] + U[6 + i] * o[2];
        hold = VrPinchIn();
        for (int i = 0; i < 3; i++) {
            up[i] = U[i] * rl[0] + U[3 + i] * rl[1] + U[6 + i] * rl[2];
            front[i] = U[i] * frl[0] + U[3 + i] * frl[1] + U[6 + i] * frl[2];
            mid[i] = p[i] + up[i] * hold;
        }
        return true;
    }
    for (int i = 0; i < 3; i++) {
        up[i] = U[i] * rl[0] + U[3 + i] * rl[1] + U[6 + i] * rl[2];
        front[i] = U[i] * frl[0] + U[3 + i] * frl[1] + U[6 + i] * frl[2];
    }
    for (int i = 0; i < 3; i++) mid[i] = p[i] + up[i] * hold;
    return true;
}

}  // namespace

// a gun's parts from the table, whether or not ours reloads it now (vr_gun.cpp learns the game's grips with the
// hold-off off, dev_dumpreload): its magazine bone and middle, its rack part and point, shells or a launcher's round
// (user 2026-12-18: "the P90 mag grip and the magnum speedloader grip from blackVR", from its notes, as our axes) the
// held thing's up (rl) and front (frl) in the controller's axes (fl its way, ul its top, xl its +x: the left palm's
// side), how far along its up its middle is from the palm (hold) and how far over to the palm's side (out_x); false:
// the usual hold. The P90's magazine (5 cm wide, 2.8 thick, its up the face against the receiver): palm down on that
// face, its length across the hand toward the thumb, the fingers over its far side. The speed loader (4 cm across): held
// forward, turned 18 degrees into the palm, the fingers round its rear half
bool VrHeldMagAxes(const float* fl, const float* ul, const float* xl, float* rl, float* frl, float& hold, float& out_x) {
    const std::string code = weapons::HeldCode();
    if (code == "P90" || code == "P95") {
        const float c = std::cos(kRodTilt), s = std::sin(kRodTilt);
        for (int i = 0; i < 3; i++) rl[i] = -xl[i], frl[i] = c * fl[i] + s * ul[i];
        hold = 0, out_x = 0.019f;
        return true;
    }
    if (code == "MGN" || code == "MG5") {
        const float c = std::cos(18 * 3.14159265f / 180), s = std::sin(18 * 3.14159265f / 180);
        for (int i = 0; i < 3; i++) rl[i] = c * fl[i] + s * xl[i];
        const float d = ul[0] * rl[0] + ul[1] * rl[1] + ul[2] * rl[2];
        float n = 0;
        for (int i = 0; i < 3; i++) frl[i] = ul[i] - rl[i] * d, n += frl[i] * frl[i];
        n = std::sqrt(n);
        for (int i = 0; i < 3; i++) frl[i] /= n > 1e-5f ? n : 1;
        hold = 0.02f, out_x = 0.02f;
        return true;
    }
    return false;
}
// the speed loader in the hand fresh from the chest: drawn full (user 2026-12-18: blackVR's is; ours showed what the
// reserve could fill), whatever goes in
std::atomic<bool> g_hand_fresh{false};
bool VrHandMagFresh() { return g_hand_fresh.load(std::memory_order_relaxed); }

bool AkMirrored();  // vr_gun.cpp: the AK drawn mirrored, its handle on the right
bool VrSpasTick(const std::string& code, const float* hc, bool grip, bool grip_edge, bool free, float dt);  // vr_spas.cpp
bool VrPartsOf(const std::string& code, int& mag, float* mid, int& rack_bone, float* rack, bool& shells) {
    auto it = kParts.find(code);
    if (it == kParts.end()) return false;
    const GunParts& p = it->second;
    mag = p.mag, rack_bone = p.rack_bone, shells = p.shells || p.launcher;
    std::memcpy(mid, p.mid, 12);
    std::memcpy(rack, p.rack, 12);
    if (AkMirrored() && (code == "AK1" || code == "AK5")) rack[0] = -rack[0];  // (mirrored: the handle on the right)
    return true;
}

// render thread (vr_icons.cpp): the off hand where a magazine or shell is taken at the chest (the ammo icon grows)
bool VrAmmoZone(const xr::Hand& h, const float* head) { return NearChest(h, head) || VrChestReach(h.pos, head); }

void DevModeDump();
// render thread: how far up the fist the held gun's magazine's middle is (vr_gun.cpp draws it there)
float VrMagHold() {
    std::lock_guard lock(g_lock);
    return g_parts.hold;
}
// the fist's axis tilt (vr_gun.cpp's held magazine matches HeldMagOf)
float VrRodTilt() { return kRodTilt; }
bool VrMagUpright() { return UprightMag(); }
bool VrGunEmpty() { return g_empty.load(std::memory_order_relaxed); }
// the rounds in the magazine in the off hand (a fresh one's full, one pulled out what it had) and in the last one to
// leave the gun (ejected or knocked out): its rounds drawn only if it has some (user 2026-12-08, the AK)
std::atomic<int> g_hand_mag_rounds{0}, g_drop_rounds{0};
std::atomic<int> g_reserve_now{0}, g_size_now{30};  // the held gun's reserve and magazine's size, this tick
int VrHandMagRounds() { return g_hand_mag_rounds.load(std::memory_order_relaxed); }
int VrDropRounds() { return g_drop_rounds.load(std::memory_order_relaxed); }
bool VrTakeSeatPin() { return g_seat_pin.exchange(false); }

// any thread: where the held gun's magazine is (VrPoseGun), and its bone (-1: not ours to move)
std::atomic<bool> g_knock{false};
void VrKnockMag() { g_knock = true; }
int VrMagState() { return g_state.load(std::memory_order_relaxed); }
int VrMagBone() { return g_bone.load(std::memory_order_relaxed); }
float VrMagOutSeconds() {
    return std::chrono::duration<float>(std::chrono::steady_clock::now() - g_out_at).count();
}
// render thread: the well this frame (every gun draw, the magazine in it or not: the gun moves with the hand), and
// the magazine's top and bottom from its middle along its up
void VrMagWell(const float* c, const float* axis, float top, float bottom) {
    std::lock_guard lock(g_lock);
    std::memcpy(g_well, c, 12);
    std::memcpy(g_axis, axis, 12);
    g_mag_top = top, g_mag_bottom = bottom;
    g_well_ok = true;
}
// render thread: how far out of the well a seating magazine is (metres), -1 none seating
float VrMagInsert() { return g_insert.load(std::memory_order_relaxed); }
// render thread: the velocity a thrown magazine left the hand with, C (zero when dropped)
void VrMagThrow(float* v) {
    std::lock_guard lock(g_lock);
    std::memcpy(v, g_throw, 12);
}
// the wrist hud (vr_gun.cpp VrHudPlane, ons_hud.cpp): a magazine in the hand to read, its top over its middle; its rounds
// and the reserve less them (one pulled out has gone back to the reserve already); with none in the hand, any
// gun is read off its side (user 2026-12-23: no pulling the magazine to see it)
bool VrHudMagHeld(float& top) {
    std::lock_guard lock(g_lock);
    const int s = g_state.load(std::memory_order_relaxed);
    top = g_parts.top;
    return (s == 2 || s == 3) && !g_parts.shells && !g_parts.launcher && !g_parts.revolver;
}
bool VrHudMagCount(int& rounds, int& rest, int* size) {
    float top;
    if (!VrHudMagHeld(top)) return false;
    if (size) *size = g_size_now.load(std::memory_order_relaxed);
    rounds = VrHandMagRounds(), rest = std::max(0, g_reserve_now.load(std::memory_order_relaxed) - rounds);
    return true;
}
// the off hand holds a magazine (its fingers closed on it, and it can't take the gun meanwhile)
bool VrMagInHand() {
    int s = g_state.load(std::memory_order_relaxed);
    return s == 2 || s == 3;
}
// tests (coop_control.cpp): the cylinder worked without hands; the gun's rounds and the game's state of it
std::atomic<int> g_dev_cyl{0};
void VrDevCylinder(int step) { g_dev_cyl.store(step); }
std::string VrDevRounds() {
    Ammo a;
    if (!ReadAmmo(a)) return "no gun\n";
    char b[200];
    std::snprintf(b, sizeof b, "clip=%u reserve=%u size=%u waiting=%u state=%u anim=%X clock=%.3f cyl=%.2f chambers=%d cases=%d ours=%d\n",
                  G<uint16_t>(a.ammo + a.clip), G<uint16_t>(a.reserve), a.size, g_pending, R32(a.ctrl + kCtrlState),
                  weapons::InvBusy(), G<float>(a.ctrl + kCtrlShotClock), g_cyl_out.load(), g_cyl_rounds.load(), g_cyl_cases, g_state.load());
    return b;
}
// the revolver (vr_gun.cpp draws it): its cylinder's swing (0 shut .. 1 out), its turn, rounds in it
bool VrRevolver() {
    std::lock_guard lock(g_lock);
    return g_parts.revolver;
}
float VrCylOut() { return g_cyl_out.load(std::memory_order_relaxed); }
float VrCylSpin() { return g_cyl_spin.load(std::memory_order_relaxed); }
int VrCylRounds() { return g_cyl_rounds.load(std::memory_order_relaxed); }
// the held gun is fed a shell at a time (vr_gun.cpp: its shell hidden but in the hand, fingers pinching)
bool VrShellGun() {
    std::lock_guard lock(g_lock);
    return g_parts.shells;
}
// the held gun is a launcher (vr_gun.cpp): its root bone (-1 not one), and whether a round is in it (its tube's or
// the rocket on its front)
std::atomic<bool> g_launch_loaded{false};
std::atomic<bool> g_m203_loaded{false};   // the M16's M203 has its grenade in (vr_gun.cpp draws it in the rifle's)
std::atomic<bool> g_m203_trigger{false};  // the off hand's trigger kept from the game (the M203's, off the gun)
// when the off hand last worked a launcher's tube or held a round or shell (steady ms): the silencer's grips wait
// (user 2026-12-04: closing the M203's tube by the muzzle took the silencer off, its 3 s animation each time)
std::atomic<int64_t> g_hand_busy_ms{0};
bool VrM203Loaded() { return g_m203_loaded.load(std::memory_order_relaxed); }
bool VrM203TriggerTaken() { return g_m203_trigger.load(std::memory_order_relaxed); }
// the off hand busy with a launcher's tube or a round in it, now or within the last second (vr_silencer.cpp)
bool VrOffHandBusy() { return NowMsR() - g_hand_busy_ms.load(std::memory_order_relaxed) < 1000; }
int VrLauncherRoot() {
    std::lock_guard lock(g_lock);
    return g_parts.launcher ? g_parts.root : -1;
}
bool VrLauncherLoaded() { return g_launch_loaded.load(std::memory_order_relaxed); }
// the held gun's root bone where its parts give one (its round's or shell's place is the root's), -1 none
int VrPartRoot() {
    std::lock_guard lock(g_lock);
    return g_parts.root;
}
// a hint floating over the off hand (vr_totest.cpp draws it), empty none; game thread writes, render thread reads
std::mutex g_tip_lock;
std::string g_tip;
void SetTip(const char* t) {
    std::lock_guard lock(g_tip_lock);
    g_tip = t;
}
std::string VrTip() {
    std::lock_guard lock(g_tip_lock);
    return g_tip;
}
// the magazine falling now left the hand (VrPoseGun throws it from there)
bool VrMagFromHand() { return g_from_hand.load(std::memory_order_relaxed); }

// game thread, each gun frame: the hands' part of a reload
// the palm (C) that puts a held magazine's top 3 cm down the well's line (HeldMagOf without an aim: up is C's);
// under g_lock
void WellPalm(float* c) {
    for (int i = 0; i < 3; i++) c[i] = g_well[i] + g_axis[i] * (g_mag_top - 0.03f) - (i == 1 ? g_mag_top : 0);
}
std::atomic<int> g_dev_offhand{0};  // (coop_control.cpp "offhand")
namespace { bool M249DevPart(float* at, float* go); }  // the M249's due part and the way it goes (C)
// dev_reload in the app folder (with dev_fakehands; a gun with a magazine, or a shotgun): the off hand's reload
// played through the real code, the hands xr::SetDevHands gives (to the game's pad too): 6 s into the gun and every
// 16 s, A drops the magazine, the left grip takes one at the chest and seats it in the well, the handle is gripped,
// pulled back and let go, then the fore-grip is gripped and held (a shotgun's, every 27 s: below); "vr reload:
// dev_reload" logs each step and whether the fore-grip took
void DevReloadScript(const std::string& code, int state, float yaw, float pitch, const float* head, const float* fwd) {
    static const bool on = std::filesystem::exists(app::ExeDir() / "dev_reload");
    if (!on) return;
    static std::string for_code;
    static auto since = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    if (for_code != code) for_code = code, since = now;
    float hy, hp;
    if (g_parts.revolver || g_parts.launcher || (!g_parts.shells && g_bone < 0) || !xr::HeadAngles(hy, hp)) {
        xr::SetDevHands(nullptr, nullptr);
        return;
    }
    float t = std::chrono::duration<float>(now - since).count() - 6;
    const int by_ctl = g_dev_offhand.load();
    if (t < 0 && !by_ctl) return;
    t = std::fmod(t, g_parts.shells ? 27.0f : 16.0f);
    // the head's turn (the fake hands' frame), and C to local: p = U c, less the eye's raise
    float cy = std::cos(hy), sy = std::sin(hy), cp = std::cos(hp), sp = std::sin(hp);
    const float r[9] = {cy, sy * sp, sy * cp, 0, cp, -sp, -sy, cy * sp, cy * cp};
    float ly = std::cos(yaw), lsy = std::sin(yaw), lp = std::cos(pitch), lsp = std::sin(pitch);
    const float U[9] = {ly, lsy * lsp, lsy * lp, 0, lp, -lsp, -lsy, ly * lsp, ly * lp};
    auto to_local = [&](const float* c, float* p) {
        for (int k = 0; k < 3; k++) p[k] = U[k * 3] * c[0] + U[k * 3 + 1] * c[1] + U[k * 3 + 2] * c[2];
        p[1] -= xr::kEyeRaise + VrViewLift();
    };
    auto ahead = [&](float x, float y, float z, float* p) {
        for (int i = 0; i < 3; i++) p[i] = head[i] + r[i * 3] * x + r[i * 3 + 1] * y + r[i * 3 + 2] * z;
    };
    xr::Hand h[2]{};
    for (int k = 0; k < 2; k++) h[k].ok = true;
    // the right: the fake gun hand's place, aimed as the head (Ry(yaw) Rx(pitch))
    ahead(0.03f, -0.10f, -0.45f, h[1].pos);
    h[1].aim_ok = true;
    {
        float c2 = std::cos(hy / 2), s2 = std::sin(hy / 2), cx = std::cos(hp / 2), sx = std::sin(hp / 2);
        h[1].aim[0] = c2 * sx, h[1].aim[1] = s2 * cx, h[1].aim[2] = -s2 * sx, h[1].aim[3] = c2 * cx;
    }
    // the left (no aim: a held magazine is upright at the palm)
    float c[3];
    int step;
    static bool checked = false;
    // dev_reload_carry: the grip held from the seated magazine straight onto the fore-grip (slid there along the gun
    // over half a second), no rack
    static const bool carry = std::filesystem::exists(app::ExeDir() / "dev_reload_carry");
    if (g_parts.shells) {
        // a shotgun: a shot; the pump taken, worked back at 0.6 m/s and let go open; a shell pinched at the chest,
        // held out (to see it), put in the port; the pump taken open and run forward, held; then the left grip
        // pressed and let go away from the gun, every half second (no gun may come to the hand)
        if (t < 1) step = 0;
        else if (t < 1.15f) step = 20;  // the right trigger: a shot
        else if (t < 2) step = 0;
        else if (t < 2.5f) step = 21;   // at the fore-grip
        else if (t < 3) step = 22;      // gripped
        else if (t < 3.2f) step = 23;   // worked back
        else if (t < 3.7f) step = 24;   // held back
        else if (t < 4.5f) step = 25;   // let go: open
        else if (t < 5) step = 26;      // at the chest
        else if (t < 6) step = 27;      // the trigger: a shell
        else if (t < 12) step = 28;     // held out before the eyes
        else if (t < 13) step = 29;     // at the port: in
        else if (t < 13.5f) step = 0;
        else if (t < 14) step = 30;     // at the open pump
        else if (t < 14.5f) step = 31;  // gripped
        else if (t < 14.7f) step = 32;  // run forward
        else if (t < 17) step = 33;     // held
        else if (t < 18) step = 0;
        else if (t < 19) step = 34;     // away from the gun
        else if (t < 23) step = 35;     // gripping there, on and off
        else step = 0;
        ahead(-0.10f, -0.14f, -0.55f, h[0].pos);
        float fore[3], fl[3];
        const bool fore_ok = VrForeAt(fore);
        for (int k = 0; k < 3; k++) fl[k] = U[k * 3] * fwd[0] + U[k * 3 + 1] * fwd[1] + U[k * 3 + 2] * fwd[2];
        auto at_fore = [&](float along) {
            if (!fore_ok) return;
            for (int i = 0; i < 3; i++) c[i] = fore[i] + fwd[i] * along;
            to_local(c, h[0].pos);
        };
        if (step == 20) h[1].trigger = 1;
        if (step >= 21 && step <= 25) {
            float back = step == 23 ? (t - 3) / 0.2f * 0.12f : step > 23 ? 0.12f : 0;
            at_fore(-back);
            h[0].grip = step >= 22 && step <= 24 ? 1.0f : 0.0f;
            if (step == 23)
                for (int k = 0; k < 3; k++) h[0].vel[k] = -fl[k] * 0.6f;
        }
        if (step == 26 || step == 27) {
            h[0].pos[0] = head[0] - sy * kChestAhead, h[0].pos[2] = head[2] - cy * kChestAhead;
            h[0].pos[1] = head[1] - 0.5f * (kChestTop + kChestBottom);
            h[0].grip = step == 27 ? 1.0f : 0.0f;
        }
        if (step == 28) h[0].grip = 1, ahead(-0.20f, -0.04f, -0.40f, h[0].pos);  // before the eyes, left of the gun
        if (step == 29) {
            std::lock_guard lock(g_lock);
            if (g_well_ok) {
                for (int i = 0; i < 3; i++) c[i] = g_well[i] - g_rack_up[i] * 0.03f;
                to_local(c, h[0].pos);
            }
            h[0].grip = 1;
        }
        if (step >= 30 && step <= 33) {
            float along = step == 32 ? -0.06f + (t - 14.5f) / 0.2f * 0.08f : step == 33 ? 0.02f : -0.06f;
            at_fore(along);
            h[0].grip = step >= 31 ? 1.0f : 0.0f;
            if (step == 32)
                for (int k = 0; k < 3; k++) h[0].vel[k] = fl[k] * 0.4f;
        }
        if (step == 34 || step == 35) {
            ahead(-0.30f, -0.50f, -0.20f, h[0].pos);  // down by the hip
            h[0].grip = step == 35 && std::fmod(t - 19, 1.0f) < 0.5f ? 1.0f : 0.0f;
        }
    } else {
        if (carry && t >= 6.5f) step = t < 7 ? 11 : t < 10 ? 10 : 0;
        else if (t < 1) step = 0;      // at rest
        else if (t < 1.2f) step = 1;   // A: the magazine out
        else if (t < 2) step = 0;
        else if (t < 2.5f) step = 2;   // at the chest
        else if (t < 3.5f) step = 3;   // gripped: one taken
        else if (t < 6.5f) step = 4;   // at the well, held: seats
        else if (t < 7) step = 5;      // let go, still there
        else if (t < 7.5f) step = 6;   // at the handle
        else if (t < 8.5f) step = 7;   // gripped, pulled back
        else if (t < 9) step = 8;      // let go: racked
        else if (t < 9.5f) step = 0;
        else if (t < 10) step = 9;     // at the fore-grip
        else if (t < 13) step = 10;    // gripped
        else step = 0;
        ahead(-0.10f, -0.14f, -0.55f, h[0].pos);
        // dev_reload_pull: the magazine gripped in the gun, drawn 13 cm out, looked at, pushed back (no A, no chest)
        static const bool pull = std::filesystem::exists(app::ExeDir() / "dev_reload_pull");
        if (pull) step = t < 1 ? 0 : t < 1.3f ? 12 : t < 4.5f ? 13 : 0;
        if (step == 12 || step == 13) {
            std::lock_guard lock(g_lock);
            if (g_well_ok) {
                WellPalm(c);
                const float out = t < 1.8f ? 0 : t < 2.4f ? (t - 1.8f) / 0.6f : t < 3.2f ? 1 : std::max(0.0f, 1 - (t - 3.2f) / 0.6f);
                for (int i = 0; i < 3; i++) c[i] += g_axis[i] * (0.03f - 0.13f * out);
                to_local(c, h[0].pos);
            }
            h[0].grip = step == 13 ? 1.0f : 0.0f;
        }
        if (step == 1) h[1].primary = true;
        if (step == 2 || step == 3) {
            h[0].pos[0] = head[0] - sy * kChestAhead, h[0].pos[2] = head[2] - cy * kChestAhead;
            h[0].pos[1] = head[1] - 0.5f * (kChestTop + kChestBottom);
            h[0].grip = step == 3 ? 1.0f : 0.0f;
        }
        if (step == 4 || step == 5) {
            std::lock_guard lock(g_lock);
            if (g_well_ok) {
                WellPalm(c);
                // dev_reload_at: "along side" metres off the well (ahead along the gun, to its side), read each cycle
                static float off[2] = {};
                static int cycle = -1;
                if (const int n = int((std::chrono::duration<float>(now - since).count() - 6) / 16); n != cycle) {
                    cycle = n;
                    off[0] = off[1] = 0;
                    if (std::ifstream f(app::ExeDir() / "dev_reload_at"); f) f >> off[0] >> off[1];
                    LOGR("vr reload: dev_reload at %.2f along, %.2f to the side", off[0], off[1]);
                }
                const float side[3] = {fwd[1] * g_axis[2] - fwd[2] * g_axis[1], fwd[2] * g_axis[0] - fwd[0] * g_axis[2], fwd[0] * g_axis[1] - fwd[1] * g_axis[0]};
                for (int i = 0; i < 3; i++) c[i] += fwd[i] * off[0] + side[i] * off[1];
                to_local(c, h[0].pos);
            }
            h[0].grip = step == 4 ? 1.0f : 0.0f;
            // dev_reload_look: held before the eyes first
            static const bool look = std::filesystem::exists(app::ExeDir() / "dev_reload_look");
            if (look && step == 4 && t < 5.5f) ahead(-0.12f, -0.12f, -0.38f, h[0].pos);
        }
        if (step >= 6 && step <= 8) {
            std::lock_guard lock(g_lock);
            if (g_rack_ok) {
                const float full = kRackPull + 0.02f;
                float back = step == 7 ? std::min((t - 7.5f) / 0.8f, 1.0f) * full : step == 8 ? full : 0;
                for (int i = 0; i < 3; i++) c[i] = g_rack_at[i] - fwd[i] * back;
                to_local(c, h[0].pos);
            }
            h[0].grip = step == 7 ? 1.0f : 0.0f;
        }
        if (step == 11) {
            // from the well toward the fore-grip, the grip held
            float w[3], f[3];
            bool ok;
            {
                std::lock_guard lock(g_lock);
                ok = g_well_ok;
                WellPalm(w);
            }
            if (ok && VrForeAt(f)) {
                float k = std::clamp((t - 6.5f) / 0.5f, 0.0f, 1.0f);
                for (int i = 0; i < 3; i++) c[i] = w[i] + (f[i] - w[i]) * k;
                to_local(c, h[0].pos);
            }
            h[0].grip = 1;
        }
        if ((step == 9 || step == 10) && VrForeAt(c)) {
            to_local(c, h[0].pos);
            h[0].grip = step == 10 ? 1.0f : 0.0f;
        }
    }
    if (by_ctl) {
        // the control channel's "offhand" (tests): the script's hand taken over: 1 ahead at rest, 2 at the fore-grip,
        // 3 by the hip; +10 gripping, +20 the right trigger pulled too
        h[1].trigger = by_ctl / 10 == 2 || by_ctl / 10 == 3 ? 1.0f : 0.0f;
        h[1].primary = false;
        h[0].grip = by_ctl / 10 % 2 ? 1.0f : 0.0f;
        h[0].trigger = 0;
        for (float& v : h[0].vel) v = 0;
        ahead(-0.10f, -0.14f, -0.55f, h[0].pos);
        // (2 where the grab point was when it was asked: it moves as the grip takes; 4 the same, 8 cm on along the barrel)
        static int place = 0;
        static float there[3], stroke_way[3];
        static auto stroke_from = now;
        if (const int pl = by_ctl % 10; pl != place) {
            place = pl;
            if ((pl == 2 || pl == 4 || pl == 6 || pl == 7) && VrForeAt(c)) {
                for (int i = 0; i < 3; i++) c[i] += pl == 4 ? fwd[i] * 0.08f : 0.0f;
                to_local(c, there);
                for (int k = 0; k < 3; k++) stroke_way[k] = U[k * 3] * fwd[0] + U[k * 3 + 1] * fwd[1] + U[k * 3 + 2] * fwd[2];
                stroke_from = now;
            }
        }
        if (place == 2 || place == 4) std::memcpy(h[0].pos, there, sizeof(there));
        // (6: a player's pumping, on a path of its own: taken 8 cm behind the grab point, moved up to it, then every 2 s
        // worked 10 cm back at 1.2 m/s and run forward, ending 5 cm further on, then 5 cm short, by turns)
        if (place == 6) {
            const float s = std::chrono::duration<float>(now - stroke_from).count(), e = 0.083f;
            float at = -0.08f + 0.08f * std::clamp(s - 1.0f, 0.0f, 1.0f);
            if (s > 3) {
                const int n = int((s - 3) / 2);
                const float u = s - 3 - n * 2, a = n ? (n % 2 ? 0.05f : -0.05f) : 0.0f, b = n % 2 ? -0.05f : 0.05f;
                at = u < e ? a - 0.1f * u / e : u < 2 * e ? a - 0.1f + (b - a + 0.1f) * (u / e - 1) : b;
                if (u < e)
                    for (int i = 0; i < 3; i++) h[0].vel[i] = -stroke_way[i] * 1.2f;
            }
            for (int i = 0; i < 3; i++) h[0].pos[i] = there[i] + stroke_way[i] * at;
        }
        // (7: an open pump taken as after loading, 3 cm higher than the hold before, and run forward 12 cm after 1.5 s)
        if (place == 7) {
            const float s = std::chrono::duration<float>(now - stroke_from).count();
            const float at = -0.12f + 0.12f * std::clamp((s - 1.5f) / 0.15f, 0.0f, 1.0f);
            for (int i = 0; i < 3; i++) h[0].pos[i] = there[i] + stroke_way[i] * at;
            h[0].pos[1] += 0.03f;
        }
        // (5: from there swung 8 cm to the sides and 5 cm up and down, on a path of its own: the two handed aim's test)
        if (place == 5) {
            static float swing = 0;
            static auto last = now;
            const float dt = std::chrono::duration<float>(now - last).count();
            swing = dt > 0.5f ? 0 : swing + dt, last = now;
            h[0].pos[0] = there[0] + 0.08f * std::sin(swing * 6.0f);
            h[0].pos[1] = there[1] + 0.05f * std::sin(swing * 9.0f);
            h[0].pos[2] = there[2];
        }
        // (8: 10.5 cm off to the left of the M249's part that's due; 9: from there along its way, 0.6 s)
        if (place == 8 || place == 9) {
            static float off[3], go[3];
            static int was = 0;
            if (place != was) {
                float at[3], g[3];
                if (place == 8 && M249DevPart(at, g)) {
                    at[0] -= 0.105f;
                    const float to[3] = {at[0] + g[0], at[1] + g[1], at[2] + g[2]};
                    to_local(at, off), to_local(to, go);
                }
                stroke_from = now;
            }
            const float s = place == 9 ? std::min(std::chrono::duration<float>(now - stroke_from).count() / 0.6f, 1.0f) : 0;
            for (int i = 0; i < 3; i++) h[0].pos[i] = off[i] + (go[i] - off[i]) * s;
            was = place;
        } else {
            place = by_ctl % 10;
        }
        if (by_ctl % 10 == 3) ahead(-0.30f, -0.50f, -0.20f, h[0].pos);
    }
    // dev_reload_smooth: the off hand carried between the steps' places at 1.2 m/s, not set down at each (dev_handlog's
    // steps then are the drawing's own)
    static const bool smooth = std::filesystem::exists(app::ExeDir() / "dev_reload_smooth");
    if (static auto moved = now; smooth) {
        static float at[3] = {};
        static bool have = false;
        const float most = 1.2f * std::min(std::chrono::duration<float>(now - moved).count(), 0.05f);
        moved = now;
        float d[3] = {h[0].pos[0] - at[0], h[0].pos[1] - at[1], h[0].pos[2] - at[2]};
        const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (have && l > most)
            for (int i = 0; i < 3; i++) h[0].pos[i] = at[i] + d[i] * most / l;
        std::memcpy(at, h[0].pos, sizeof(at)), have = true;
    }
    xr::SetDevHands(&h[0], &h[1]);
    static int was = -1;
    if (step != was) {
        LOGR("vr reload: dev_reload %s t %.1f step %d (state %d, on the gun %d, fore %.3f, near a zone %d, racking %d)",
             code.c_str(), t, step, state, int(VrLeftOnGun()), VrLeftFore(), int(g_near_rack.load()), int(g_racking));
        was = step;
        if (step == 10 || step == 33) checked = false;
    }
    if (((step == 10 && t > (carry ? 9.5f : 12)) || (step == 33 && t > 16.5f)) && !checked) {
        checked = true;
        LOGR("vr reload: dev_reload %s: the fore-grip after the reload %s (fore %.3f, state %d, racking %d, near a "
             "zone %d)", code.c_str(), VrLeftOnGun() ? "TOOK" : "DID NOT TAKE", VrLeftFore(), state, int(g_racking),
             int(g_near_rack.load()));
        if (VrLeftOnGun()) TestEvent("dev_reload_fore");
    }
}

// the M249 by hand (user 2026-12-09: every step on the game's own reload animation, a grip point each): after the box,
// the top cover lifted open by its back, the belt's rounds lifted from the box onto the feed tray, the cover pushed
// shut, the handle racked. The cover and the belt follow the off hand along the poses the disc's reload gives them
// (animgrips.py m249_of: "HVY:cvup", "cvdn", "bt102".."bt111"; vr_gun.cpp M249Parts draws them and sends their grip
// points back each draw: VrM249At), scrubbed by the hand, not played by time. A seated box's rounds, and those in the
// gun when the cover opens, wait (pending) until the cover's shut on a laid belt and the handle's racked
namespace {
constexpr float kM249Reach = 0.06f;    // a grip point within this of the off hand's grip takes its part
// (user 2026-12-23: the reload's grips easier to take) the one the reload waits for is taken from this far, before any other
constexpr float kM249Due = 0.13f, kM249BoxDue = 0.08f;  // (the box: round its middle line)
enum M249Step { kM249None, kM249Cover, kM249Belt, kM249Handle, kM249Box };
constexpr float kM249Open = 0.15f;     // the cover's open (its rounds off the tray) past this much of its swing
constexpr float kM249Falls = 0.35f;    // let go of under this it falls shut, over it it swings open the rest
constexpr float kM249BeltGain = 2.0f;  // the hand goes this much further than the belt (its 4 cm lift a hand's 8)
std::atomic<float> g_m249_cover{0};     // the cover: 0 shut .. 1 open (its place along its poses)
std::atomic<bool> g_m249_down{false};   // on its shutting poses (else its opening ones)
std::atomic<float> g_m249_belt{1};      // the belt: 0 in the box .. 1 laid on the tray
std::atomic<int> g_m249_held{0};        // the off hand on 1 the cover, 2 the belt, 0 neither
std::atomic<bool> g_m249_wait{false};    // a belt laid in a box not yet fed (cover open or the handle not pulled)
float g_m249_carry[3] = {};             // the belt carried: the hand's move since it took it (C; g_lock)
constexpr float kM249Moved = 0.015f;    // the belt held and moved this far: laid
struct M249Line {
    int n = 0;
    float p[24][3];
};
M249Line g_m249_line[3];  // grip points along the cover's opening and shutting poses and the belt's (C; g_lock)
bool IsM249(const std::string& c) { return c == "HVY" || c == "HV5"; }
// a line's point at u (0 its first .. 1 its last)
void LineAt(const M249Line& l, float u, float* o) {
    const float x = std::clamp(u, 0.0f, 1.0f) * float(l.n - 1);
    const int i = std::min(int(x), l.n - 2);
    const float f = x - float(i);
    for (int k = 0; k < 3; k++) o[k] = l.p[i][k] + (l.p[i + 1][k] - l.p[i][k]) * f;
}
// the u of its point nearest q
float LineNearest(const M249Line& l, const float* q) {
    float best = 1e9f, u = 0;
    for (int i = 0; i + 1 < l.n; i++) {
        float a[3], v[3], aa = 0, av = 0, d2 = 0;
        for (int k = 0; k < 3; k++) a[k] = l.p[i + 1][k] - l.p[i][k], v[k] = q[k] - l.p[i][k];
        for (int k = 0; k < 3; k++) aa += a[k] * a[k], av += a[k] * v[k];
        const float t = aa > 1e-10f ? std::clamp(av / aa, 0.0f, 1.0f) : 0.0f;
        for (int k = 0; k < 3; k++) d2 += (v[k] - a[k] * t) * (v[k] - a[k] * t);
        if (d2 < best) best = d2, u = (float(i) + t) / float(l.n - 1);
    }
    return u;
}
float Dist3(const float* a, const float* b) {
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}
// game thread, each tick of a gun reloaded by hand (hc: the off hand's grip in C): the M249's cover and belt. true:
// it took the off hand's grip (nothing else may); near: the hand at one of its grip points
bool M249Work(const std::string& code, int state, const float* hc, bool grip, bool grip_edge, uint16_t& clip,
              bool& near, M249Step& due) {
    due = kM249None;
    static std::string was;
    static float cover = 0, belt = 1, u_from = 0, from[3] = {};
    static float cover_to = 0, belt_to = 1;  // where a part let go of goes
    static bool down = false, open = false;
    static int held = 0;
    // the belt's lift playing (user 2026-12-09: the game's animation once it's grabbed and moved): from the box onto
    // the tray along the disc's poses at the clip's own pace (frames 95-110, 0.5 s), let go or not
    static bool playing = false;

    static std::map<std::string, std::array<float, 2>> keep;  // each M249's cover and belt while put away
    static auto last = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    const float dt = std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.1f);
    last = now;
    near = false;
    if (code != was) {
        if (IsM249(was)) keep[was] = {cover, belt};
        was = code;
        auto k = keep.find(code);
        cover = cover_to = k != keep.end() ? k->second[0] : 0.0f;
        belt = belt_to = k != keep.end() ? k->second[1] : 1.0f;
        open = cover > kM249Open, down = cover >= 0.5f, held = 0, playing = false;
    }
    {
        // a level's start: shut on a laid belt (its slides' waits are dropped then too: VrReloadTick)
        static double level_t = -1;
        const double t = weapons::LevelSeconds();
        if (t >= 0 && (level_t < 0 || t < level_t)) {
            keep.clear();
            cover = cover_to = 0, belt = belt_to = 1, open = down = false, held = 0;
        }
        level_t = t;
    }
    if (!IsM249(code)) {
        g_m249_held = 0;
        return false;
    }
    M249Line up, dn, bt;
    {
        std::lock_guard lock(g_lock);
        up = g_m249_line[0], dn = g_m249_line[1], bt = g_m249_line[2];
    }
    // the box out of the gun: its belt went with it; a fresh one seated has its belt in it. (None of the disc's poses
    // drawn yet, or none on it: an older grips file. The belt then never leaves the tray, the box's rounds wait for
    // the rack alone)
    const bool poses = up.n >= 2 && dn.n >= 2 && bt.n >= 2;
    if (state != 0 && poses) {
        belt = belt_to = 0;
        if (held == 2) held = 0;
        playing = false;
    }
    const M249Line& cl = down ? dn : up;
    float pc[3], pb[3], dc = 1, db = 1;
    const bool cover_ok = cl.n >= 2 && (state == 0 || state == 1);
    const bool belt_ok = bt.n >= 2 && state == 0 && open && cover > 0.9f && belt < 1;
    if (cover_ok) LineAt(cl, cover, pc), dc = Dist3(hc, pc);
    if (belt_ok) LineAt(bt, belt, pb), db = Dist3(hc, pb);
    // what the reload waits for: an empty box to come out; the cover up, the belt laid, the cover down, the handle
    if (state == 0 && poses && !playing) {
        if (clip == 0 && g_pending == 0) due = kM249Box;
        else if (belt < 1) due = open && cover > 0.9f ? kM249Belt : kM249Cover;
        else if (open) due = kM249Cover;
        else if (g_pending > 0) due = kM249Handle;
    }
    const float rc = due == kM249Cover ? kM249Due : kM249Reach, rb = due == kM249Belt ? kM249Due : kM249Reach;
    near = (cover_ok && dc < rc) || (belt_ok && db < rb);
    {
        // a grip that took nothing though a part was due: how far off, to fit the reach by
        if (grip_edge && !held && !near && due != kM249None && due != kM249Handle && (dc < 0.3f || db < 0.3f))
            LOGR("vr reload: %s grip took nothing: %s due, cover %.3f, belt %.3f m off", code.c_str(),
                 due == kM249Belt ? "belt" : due == kM249Box ? "box" : "cover", dc, db);
    }
    {
        static bool near_was = false;
        if (near && !near_was && !held) xr::Pulse(0, 0.12f, 0.015f);  // fingers finding it (user: touch)
        near_was = near;
    }
    bool took = false;
    if (!held && grip_edge && near) {
        // the one that's due; else the belt over the cover when both are in reach (it lies under the open cover's back)
        held = due == kM249Belt && db < rb                                       ? 2
               : due == kM249Cover && cover_ok && dc < rc                        ? 1
               : belt_ok && db < rb && (!cover_ok || dc >= rc || db <= dc + 0.01f) ? 2
                                                                                 : 1;
        // (the cover on the poses it's on mid-swing; at either end the ones for where it goes)
        if (held == 1 && (cover < 0.02f || cover > 0.98f)) down = cover >= 0.5f;
        u_from = held == 1 ? cover : belt;

        std::memcpy(from, hc, 12);
        took = true;
        xr::Pulse(0, 0.4f, 0.03f);
        LOGR("vr reload: %s %s taken (cover %.2f, belt %.2f)", code.c_str(), held == 1 ? "top cover" : "belt", cover, belt);
    }
    float carry[3] = {};
    if (held && !grip) {
        // let go: the cover falls shut low or swings open the rest; a belt not laid falls back into the box
        if (held == 1) cover_to = cover < kM249Falls ? 0.0f : 1.0f;
        if (held == 2 && !playing) belt = belt_to = belt >= 1 ? 1.0f : 0.0f;
        held = 0;
    } else if (held) {
        const M249Line& l = held == 1 ? (down ? dn : up) : bt;
        const float gain = held == 2 ? 1 / kM249BeltGain : 1.0f;
        float q[3];
        LineAt(l, u_from, q);
        for (int i = 0; i < 3; i++) q[i] += (hc[i] - from[i]) * gain;
        const float u = LineNearest(l, q);
        if (held == 1) cover = cover_to = u;
        else if (belt < 1 && !playing && Dist3(hc, from) > kM249Moved) {
            // (user 2026-12-10: the rounds stay where the game starts them while held; moved, they lie across the tray
            // as the game's animation leaves them)
            playing = true;
            LOGR("vr reload: %s belt moved %.3f m: laid on the tray", code.c_str(), Dist3(hc, from));
        }
    }
    if (playing) std::fill(carry, carry + 3, 0.0f);
    {
        std::lock_guard lock(g_lock);
        std::memcpy(g_m249_carry, carry, sizeof carry);
    }
    // (user 2026-12-09: no lift drawn, its poses jumbled the rounds: moved, it's laid across the tray at once)
    if (playing) belt = belt_to = 0.98f;
    if (!held) {
        // a part let go of eases where it goes
        const float k = std::min(dt * 12, 1.0f);
        cover += (cover_to - cover) * k, belt += (belt_to - belt) * k;
        if (std::fabs(cover - cover_to) < 0.01f) cover = cover_to;
        if (std::fabs(belt - belt_to) < 0.01f) belt = belt_to;
    }
    if (!open && cover > kM249Open) {
        // open: the rounds off the tray (none fire with it up), waiting for it to shut and the handle
        open = true;
        g_pending = uint16_t(g_pending + clip);
        clip = 0;
        PlayNamedSound(code, "HvMgnULd1");  // (the game's at the reload's cover up, its trigger at frame 43)
        xr::Pulse(0, 0.35f, 0.03f);
        TestEvent("m249_cover_open");
        LOGR("vr reload: %s top cover open, %u waiting", code.c_str(), g_pending);
    }
    if (open && belt < 1 && belt >= 0.97f && (held == 2 || playing)) {
        belt = belt_to = 1;
        playing = false;
        PlayNamedSound(code, "HvMgnLd0", 4428);  // (the box's load sound past its first 0.4 s: the reload's belt)
        xr::Pulse(0, 0.5f, 0.04f);
        xr::Pulse(1, 0.3f, 0.03f);
        TestEvent("m249_belt_laid");
        LOGR("vr reload: %s belt laid on the tray", code.c_str());
    }
    if (open && cover < 0.02f) {
        cover = cover_to = 0;
        open = false;
        PlayNamedSound(code, "HvMgnULd1");  // (and at its cover down, frame 121)
        xr::Pulse(0, 0.5f, 0.04f);
        xr::Pulse(1, 0.5f, 0.04f);
        TestEvent("m249_cover_shut");
        LOGR("vr reload: %s top cover shut, belt %s, %u waiting for the handle", code.c_str(),
             belt >= 1 ? "laid" : "NOT laid", g_pending);
    }
    if (!open) down = false;
    if (open && cover >= 0.98f && !held) down = true;
    g_m249_cover = cover, g_m249_down = down, g_m249_belt = belt, g_m249_held = held;
    // (user 2026-12-10: the game's own pose of an unfed gun's belt is far under it; ours on the tray till fed)
    g_m249_wait = state == 0 && belt >= 1 && (open || (clip == 0 && g_pending > 0));
    return took;
}
std::atomic<int> g_m249_due{0};
bool M249DevPart(float* at, float* go) {
    std::lock_guard lock(g_lock);
    const int due = g_m249_due.load();
    if (due == kM249Handle || due == kM249Box) {
        const float s = due == kM249Handle ? -0.1f : -0.15f;
        for (int i = 0; i < 3; i++) at[i] = due == kM249Handle ? g_rack_at[i] : g_well[i];
        for (int i = 0; i < 3; i++) go[i] = s * (due == kM249Handle ? g_rack_fwd[i] : g_axis[i]);
        return true;
    }
    if (due == kM249None) return false;
    const M249Line& l = due == kM249Belt ? g_m249_line[2] : g_m249_line[g_m249_down.load() ? 1 : 0];
    if (l.n < 2) return false;
    const float u = due == kM249Belt ? 0.0f : g_m249_cover.load();
    float to[3];
    LineAt(l, u, at), LineAt(l, 1, to);
    if (due == kM249Cover && g_m249_down.load()) LineAt(l, 0, to);
    for (int i = 0; i < 3; i++) go[i] = to[i] - at[i];
    if (due == kM249Belt) go[0] = go[2] = 0, go[1] = 0.05f;
    return true;
}
// the rounds may go from the box into the gun: not an M249, or its cover shut on a laid belt
bool M249Fed(const std::string& code) {
    return !IsM249(code) || (g_m249_cover.load() < 0.01f && g_m249_belt.load() >= 1);
}
}  // namespace
// render thread (vr_gun.cpp M249Parts): the cover's place and which poses, the belt's, the part in the off hand
float VrM249Cover(bool& down) {
    down = g_m249_down.load(std::memory_order_relaxed);
    return g_m249_cover.load(std::memory_order_relaxed);
}
float VrM249Belt() { return g_m249_belt.load(std::memory_order_relaxed); }
int VrM249Held() { return g_m249_held.load(std::memory_order_relaxed); }
bool VrM249Waiting() { return g_m249_wait.load(std::memory_order_relaxed); }
void VrM249Carry(float* c) {
    std::lock_guard lock(g_lock);
    std::memcpy(c, g_m249_carry, sizeof g_m249_carry);
}
// render thread: the grip points along the cover's opening (0) and shutting (1) poses and the belt's (2), in C
void VrM249At(int which, const float* pts, int n) {
    if (which < 0 || which > 2) return;
    std::lock_guard lock(g_lock);
    M249Line& l = g_m249_line[which];
    l.n = std::clamp(n, 0, 24);
    std::memcpy(l.p, pts, size_t(l.n) * 12);
}

// the held shotgun's in its semi-auto (ours: it cycles itself, its case out at the shot); game thread
std::atomic<bool> g_shotgun_semi{false};
bool VrShotgunSemi() { return g_shotgun_semi.load(std::memory_order_relaxed); }
void VrShotgunCaseOut(bool live);  // hooks.cpp: the case out of the port as the pump opens

void VrDevOffhand(int n) { g_dev_offhand = n; }
// onslaught's DUAL WIELD (user 2026-12-31: "silver SMG's. That way there's no reload confusion"): neither hand is free for a
// magazine and neither gun runs out (hooks.cpp KeepAmmo): whatever the one gun was at is over, it's loaded and shut
static void DualLoaded(const Ammo& a, const std::string& code, uint16_t& clip) {
    xr::TakeLeftTrigger(true);
    SetTip("");
    if (g_state != 0 || g_pending || g_locked || g_spent || clip == 0) {
        LOGR("dual: the %s loaded (state %d, %u in it)", code.c_str(), g_state.load(), clip);
        g_state = 0, g_insert = -1, g_from_hand = false, g_pending = 0;
        g_locked = g_spent = false;
        clip = uint16_t(a.size);
    }
    g_racking = g_seating = false, g_slide = 0;
}

void VrReloadTick() {
    static std::string code;
    // the dev markers' timers and one-shots, from each gun's switch (dev_give cycles guns in one run)
    static auto since = std::chrono::steady_clock::now();
    static bool dev_done = false, fresh_done = false, rs_pull = false, rs_rel = false;
    std::string now_code = weapons::HeldCode();
    // the M16's M203: its own parts and ammo (B203) from when it's empty with grenades to load until it's loaded
    // and shut again, the rifle's the rest of the time
    static bool m203 = false;
    {
        Ammo m;
        bool bns = now_code == "BNS" && ReadAmmo(m, true);
        uint16_t aclip = bns ? G<uint16_t>(m.ammo + m.clip) : 0, ares = bns ? G<uint16_t>(m.reserve) : 0;
        if (bns && aclip > 1 && On()) {
            // one in it at a time: the game's start (3) leaves the rest in the reserve
            G<uint16_t>(m.reserve) = ares = uint16_t(std::min<uint32_t>(ares + aclip - 1, 0xFFFF));
            G<uint16_t>(m.ammo + m.clip) = aclip = 1;
        }
        g_m203_loaded = bns && aclip > 0;
        xr::Hand lh, rh;
        float hd[3];
        const bool hands = xr::Hands(lh, rh, hd);
        // A with the m203 empty and shut: the rifle's magazine drops (user 2026-11-26: it couldn't be, the m203's
        // parts had the gun till loaded); the m203's back once the rifle's reload is done
        static bool a_prev = false, rifle_first = false, rifle_busy = false;
        const bool a_press = hands && rh.primary && !a_prev;
        a_prev = hands && rh.primary;
        if (rifle_first && !m203 && g_state != 0) rifle_busy = true;
        if (rifle_first && rifle_busy && g_state == 0) rifle_first = rifle_busy = false;
        if (!bns) m203 = rifle_first = rifle_busy = false;
        else if (m203 && a_press && g_state == 0 && g_slide < 0.01f) m203 = false, rifle_first = true;
        else if (!m203 && !rifle_first && g_state == 0 && !aclip && ares > 0 && !g_racking) m203 = true;
        else if (m203 && g_state == 0 && aclip > 0 && g_slide < 0.01f) m203 = false;
        if (m203) now_code = "B203";
        // its trigger is the off hand's: it fires only with that hand gripping the gun, the grip held (user: in
        // toggle grip too, where the hand stays on the gun let go)
        bool gripped = VrLeftOnGun() && hands && lh.grip > 0.6f;
        static const bool dev_on = std::filesystem::exists(app::ExeDir() / "dev_lefton");  // dev hands: gripping
        // and never empty (a pull then is the game's own endless reload)
        g_m203_trigger = bns && (!(gripped || dev_on) || !aclip);
        // phase 6: the game's own grenade throw (the off hand's trigger) is off in the headset: grenades are taken at
        // the waist and thrown by hand (vr_grenade.cpp); on the M16+M203 that trigger is the launcher's
        if (!bns && xr::Active()) g_m203_trigger = true;
    }
    if (now_code != code) {
        // a weapon switch: its magazine is in it; the slide as that gun was left
        if (!code.empty()) g_kept[code] = {g_locked, g_spent, g_pending, g_cyl_cases};
        code = now_code;
        SlideKeep k = g_kept.count(code) ? g_kept[code] : SlideKeep{};
        g_locked = k.locked, g_spent = k.spent, g_pending = k.pending, g_cyl_cases = k.cases;
        g_slide = g_locked ? 1.0f : 0.0f;
        g_racking = false;
        g_seating = false;
        g_insert = -1;
        g_state = 0;
        since = std::chrono::steady_clock::now();
        dev_done = fresh_done = rs_pull = rs_rel = false;
        std::lock_guard lock(g_lock);
        g_well_ok = false;
        g_rack_ok = false;
    }
    g_ctrl = weapons::HeldWeapon();
    DevModeDump();
    if (VrGunAway()) {  // phase 6: a grenade in the hand or empty: the gun isn't there to reload
        xr::TakeLeftTrigger(true);
        SetTip("");
        return;
    }
    auto it = kParts.find(code);
    // dev_dumpreload (recording the game's own reload): the game reloads, ours stands aside
    static const bool recording = std::filesystem::exists(app::ExeDir() / "dev_dumpreload");
    bool manual = On() && !code.empty() && !recording;
    for (const char* c : kGameReload)
        if (code == c) manual = false;
    g_manual = manual;
    if (manual) VrMagSoundsLoad();
    g_bone = manual && it != kParts.end() ? it->second.mag : -1;
    {
        std::lock_guard lock(g_lock);
        g_parts = manual && it != kParts.end() ? it->second : GunParts{};
        // the AK drawn mirrored (vr_gun.cpp AkMirrored): its handle on the right (taken as the gun's drawn)
        if (AkMirrored() && (code == "AK1" || code == "AK5")) g_parts.rack[0] = -g_parts.rack[0], g_parts.rack_out[0] = -g_parts.rack_out[0];
    }
    // a bolt or pump worked by hand: the game's own cocking after each shot isn't heard (ours plays with the hand)
    {
        auto au = kGunAudio.find(code);
        // (the walther too: semi-automatic, its cocking after a shot never heard, user 2026-12-09)
        bool mute = manual && it != kParts.end() && (it->second.bolt || code == "SNR" || code == "SN5") &&
                    au != kGunAudio.end();
        const GunSound& rel = mute ? au->second.sound[kRelease] : GunSound{};
        const GunSound& pull = mute ? au->second.sound[kPull] : GunSound{};
        sound::Mute(mute ? rel.len : 0, mute ? rel.rate : 0, 0);
        sound::Mute(mute ? pull.len : 0, mute ? pull.rate : 0, 1);
    }
    if (!manual) {
        g_state = 0;
        VrChestSupply("", ChestKind::kNone, 0, false);
        xr::TakeLeftTrigger(g_m203_trigger);
        SetTip("");
        return;
    }
    Ammo a;
    xr::Hand hand[2];
    float head[3], yaw, pitch;
    if (!ReadAmmo(a, code == "B203") || !xr::Hands(hand[0], hand[1], head) || !VrLookAngles(yaw, pitch)) {
        xr::TakeLeftTrigger(g_m203_trigger);
        return;
    }
    uint16_t& clip = G<uint16_t>(a.ammo + a.clip);  // (the M203's an int never below 0: its low half)
    g_empty.store(!clip && !g_pending, std::memory_order_relaxed);
    uint16_t& reserve = G<uint16_t>(a.reserve);
    g_reserve_now.store(reserve, std::memory_order_relaxed), g_size_now.store(int(a.size), std::memory_order_relaxed);
    // a bolt worked by hand: a shot (the clip down since the last tick, nothing of ours) leaves the rest waiting for
    // a rack, the bolt forward (none left: it locks back below)
    static uint16_t last_clip = 0;
    static std::string last_clip_code;
    if (last_clip_code != code) last_clip_code = code, last_clip = clip;
    {
        // a level's start (user 2026-12-02: mission 1's pistol started empty, the game's own load at the start is a
        // reload, held off here): the slides kept from the last level are dropped, and each gun first held in the
        // level's first 30 s with nothing in it is loaded from its reserve
        static double level_t = -1;
        static std::set<std::string> seen;
        const double t = weapons::LevelSeconds();
        if (t >= 0 && (level_t < 0 || t < level_t)) {
            seen.clear(), g_kept.clear(), g_cyl_cases = 0;
            g_locked = g_spent = false, g_pending = 0, g_slide = 0;
            last_clip = clip;
        }
        level_t = t;
        if (t >= 0 && t < 30 && !seen.count(code)) {
            seen.insert(code);
            // (not a launcher: loaded a round at a time by hand. The M203's parts come in only once it's fired empty,
            // which read as first held empty: refilled under the held trigger it fired twice, 35 ms apart)
            if (!g_parts.launcher && !clip && !g_pending && reserve && g_state == 0 && !g_racking) {
                clip = uint16_t(std::min<uint32_t>(reserve, a.size));
                reserve = uint16_t(reserve - clip);
                g_locked = g_spent = false, g_slide = 0;
                last_clip = clip;
                LOGR("vr reload: %s empty at the level's start (%.1f s): loaded %u from the reserve (%u left)", code.c_str(),
                     t, clip, reserve);
            }
        }
    }
    // the SPAS 12's modes (user): pump (the game's, its only one) and semi-auto, ours, on the fire-mode button: a
    // click and the button's buzz (vr_body.cpp). Kept per gun while it's put away
    static std::map<std::string, bool> semi;
    static int presses = VrModePresses();
    // dev_semi in the app folder: the SPAS starts in semi-auto
    static const bool dev_semi = std::filesystem::exists(app::ExeDir() / "dev_semi");
    if (dev_semi && !semi.count(code)) semi[code] = true;
    // dev_dumpkind: the held gun's ammo kind's words, and its controller's, as floats and hex, once a gun
    if (DevFile("dev_dumpkind")) {
        static std::string dumped;
        if (dumped != code) {
            dumped = code;
            uint32_t kind = R32(a.ammo + kAmmoKind);
            for (int which = 0; which < 3; which++) {
                uint32_t base = which == 0 ? kind : which == 1 ? a.ctrl : a.ammo;
                uint32_t len = which == 1 ? 0x400 : 0x100;
                std::string line;
                for (uint32_t o = 0; o < len; o += 4) {
                    uint32_t w = R32(base + o);
                    float f;
                    std::memcpy(&f, &w, 4);
                    char b[40];
                    if (std::fabs(f) > 1e-3f && std::fabs(f) < 1e4f) std::snprintf(b, sizeof b, " %X=%g", o, f);
                    else std::snprintf(b, sizeof b, " %X:%X", o, w);
                    line += b;
                }
                LOGR("vr reload: dev_dumpkind %s %s %08X:%s", code.c_str(), which == 0 ? "kind" : which == 1 ? "ctrl" : "ammo",
                     base, line.c_str());
            }
        }
    }
    // the SPAS in semi-auto fires as fast as the trigger's pulled (user): the game holds the next shot off on the
    // weapon's own clock at +0xDC, set to the kind's interval at a shot (its +0x20: the SPAS 1.315 s, the
    // remington 1.67) and counting down; the trigger let go, that clock is cleared, so the next pull fires at once
    g_shotgun_semi.store(g_parts.shells && !g_parts.launcher && semi[code], std::memory_order_relaxed);
    if (g_parts.shells && semi[code] && !VrFireHeld() && G<float>(a.ctrl + kCtrlShotClock) > 0) {
        LOG_FIRST(6, "vr reload: %s shot clock %.2f cleared (trigger let go)", code.c_str(), G<float>(a.ctrl + kCtrlShotClock));
        G<float>(a.ctrl + kCtrlShotClock) = 0;
    }
    if (g_parts.shells) {
        static uint32_t last_state = ~0u;
        uint32_t st = R32(a.ctrl + kCtrlState);
        // dev_shotclock: the weapon's state and clocks every 0.1 s (to see what holds the next shot)
        static const bool dev_clock = std::filesystem::exists(app::ExeDir() / "dev_shotclock");
        static int64_t clock_next = 0;
        int64_t clock_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now().time_since_epoch()).count();
        if (dev_clock && clock_ms >= clock_next) {
            clock_next = clock_ms + 100;
            LOGR("vr reload: clock state %u clip %u dc %.3f e0 %.3f e4 %.3f 1ec %.3f 1f0 %.3f 110 %u 1c %.2f", st, clip,
                 G<float>(a.ctrl + 0xDC), G<float>(a.ctrl + 0xE0), G<float>(a.ctrl + 0xE4), G<float>(a.ctrl + 0x1EC),
                 G<float>(a.ctrl + 0x1F0), R32(a.ctrl + 0x110), G<float>(a.ctrl + 0x1C));
        }
        if (st != last_state) {
            last_state = st;
        }
    }
    if (int p = VrModePresses(); p != presses) {
        presses = p;
        if (manual && (code == "SHG" || code == "SH5")) {
            bool& m = semi[code];
            m = !m;
            sound::Cue(m ? 1 : 0);
            if (m) TestEvent("spas_semi");
            LOGR("vr reload: %s mode %s", code.c_str(), m ? "semi-auto" : "pump");
        }
    }
    static int64_t shot_ms = 0;  // a shotgun's shot waiting to see if the game pumps after it
    int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::steady_clock::now().time_since_epoch()).count();
    if (g_state == 0 && !g_racking && clip < last_clip) {
        // a shot (the test checklist): soon after the hand worked the gun, or the spas's semi-auto three quickly
        static int64_t last_shot = 0;
        static int quick = 0;
        if (g_worked_ms && now_ms - g_worked_ms < 3000)
            TestEvent(g_parts.shells ? "fire_after_pump" : "fire_after_rack:" + code);
        g_worked_ms = 0;
        quick = now_ms - last_shot < 800 ? quick + 1 : 1;
        last_shot = now_ms;
        if (semi[code] && quick >= 3) TestEvent("spas_rapid");
    }
    if (g_parts.revolver) {
        if (g_state == 0 && !g_cyl_open && clip < last_clip)
            g_cyl_cases = std::min(g_cyl_cases + int(last_clip - clip), int(a.size));
        if (clip > a.size) {
            // (the game gave it its whole ammunition as one load, 300 in a cylinder of six: the rest to the reserve)
            LOGR("vr reload: %s held %u in its cylinder of %u, the rest to the reserve", code.c_str(), clip, a.size);
            reserve = uint16_t(std::min<uint32_t>(reserve + clip - a.size, 0xFFFF));
            clip = uint16_t(a.size);
        }
    }
    if (g_parts.bolt && g_state == 0 && !g_racking && clip < last_clip) {
        if (g_parts.launcher) {
        } else if (g_parts.shells) {
            shot_ms = semi[code] ? 0 : now_ms;  // semi-auto: the next round's in, whatever the game animates
            if (semi[code]) LOGR("vr reload: %s fired semi-auto, clip %u", code.c_str(), clip);
        } else {
            g_pending = clip;
            clip = 0;
            g_spent = true;
        }
    }
    if (shot_ms && g_parts.shells) {
        if (VrGameCycledMs() >= shot_ms) {
            // the game pumped after it (pump mode): the rest wait for the hand's pump
            g_pending = uint16_t(g_pending + clip);
            clip = 0;
            g_spent = true;
            shot_ms = 0;
            LOGR("vr reload: %s fired, pump to chamber (waiting %u)", code.c_str(), g_pending);
        } else if (now_ms - shot_ms > kCycleWait) {
            shot_ms = 0;  // no pump after it: semi-auto, the next round's in
            LOGR("vr reload: %s fired semi-auto, clip %u", code.c_str(), clip);
        }
    }
    if (!g_parts.shells || g_parts.launcher) shot_ms = 0;
    if (g_parts.launcher) {
        // one round at a time: more in it (the game's start) back to the reserve
        if (g_state == 0 && clip > 1 && !g_pending) {
            reserve = uint16_t(std::min<uint32_t>(reserve + clip - 1, 0xFFFF));
            clip = 1;
        }
        // fired: a tube is open to load only now (the user's), the rocket's front is empty. Empty is fired (the M203's
        // shot was the rifle's code's)
        if (g_state == 0 && !clip && !g_pending && g_parts.slide >= 0 && !g_spent) {
            g_spent = true;
            LOGR("vr reload: %s empty, the tube to open", code.c_str());
        }
    }
    // a kept lock with rounds in the gun is stale (a new level's gun of the same kind): a locked slide means empty
    if (g_locked && clip && !g_racking) g_locked = false, g_pending = 0, g_slide = 0;
    if (g_spent && clip && !g_racking) g_spent = false, g_pending = 0;
    // dev_eject in the app folder: A pressed once, 8 s into this gun (to see the magazine fall without controllers)
    static const bool dev_eject = std::filesystem::exists(app::ExeDir() / "dev_eject");
    if (dev_eject && !dev_done &&
        std::chrono::duration<float>(std::chrono::steady_clock::now() - since).count() > 8) {
        hand[1].primary = true;
        dev_done = true;
    }
    // dev_shells in the app folder (a shotgun's hands without the controllers): from 6 s into this gun, every 6 s
    // a shell is taken (in the hand half a second, then 6 cm out along its slot, to see it), loaded, then the pump worked back
    // (held a second) and forward; with dev_autofire the gun fires between
    static const bool dev_shells = std::filesystem::exists(app::ExeDir() / "dev_shells");
    float dev_t = std::chrono::duration<float>(std::chrono::steady_clock::now() - since).count();
    int dev_phase = dev_shells && g_parts.shells && dev_t > 6 ? int(std::fmod(dev_t - 6, 6.0f) * 2) : -1;  // 0..11
    static bool a_was = false, grab_was = false;
    {
        // after a pause (a tip's: A dismisses it, user 2026-11-27: the magazine dropped as play came back) a button
        // still held isn't a press
        static auto last = std::chrono::steady_clock::now();
        auto now = std::chrono::steady_clock::now();
        if (now - last > std::chrono::milliseconds(200)) a_was = hand[1].primary;
        last = now;
    }
    // a shell is taken and held on the off hand's grip like every other gun's round (user 2026-12-02: the trigger on
    // one weapon was confusing); still drawn pinched between the thumb and index finger
    float take = hand[0].grip;
    bool a_edge = hand[1].primary && !a_was, grab = take > 0.6f, grab_edge = grab && !grab_was;
    if (g_parts.shells) a_edge = false;  // no magazine to drop
    // A while the game's logic is paused (a tip waits for A: user 2026-11-27, it dropped the magazine) is the game's:
    // this tick runs with the gun's draw, paused or not. dev_tipa: A pressed now and then in such a pause (its test)
    // (user 2026-12-04: mission 1's first tip, cleared with A, still dropped the magazine: the game can take the
    // press and play on in the same frame, so this tick saw a fresh A with the logic running. A press starting within
    // kAfterPause of play coming back is the tip's too)
    static auto stopped_at = std::chrono::steady_clock::time_point{};
    constexpr auto kAfterPause = std::chrono::milliseconds(600);
    if (game::VrLogicStopped()) {
        static const bool dev_tipa = std::filesystem::exists(app::ExeDir() / "dev_tipa");
        if (dev_tipa && !a_was) LOGR("vr reload: dev_tipa: A in the paused game"), a_edge = true;
        if (a_edge) LOGR("vr reload: A in the paused game, left to the game");
        a_edge = false;
        a_was = true;
        stopped_at = std::chrono::steady_clock::now();
    } else if (a_edge && ((stopped_at != std::chrono::steady_clock::time_point{} &&
                           std::chrono::steady_clock::now() - stopped_at < kAfterPause) ||
                          game::VrSinceResumeMs() < kAfterPause.count())) {
        LOGR("vr reload: A as play came back from a pause, left to the game");
        a_edge = false;
    } else if (a_edge && weapons::LevelSeconds() < 2.0) {
        // (user 2026-12-09: mission 1's pistol still dropped its magazine as A cleared the level's start message)
        LOGR("vr reload: A in the level's first 2 s (%.2f), left to the game", weapons::LevelSeconds());
        a_edge = false;
    }
    // (BUTTERFINGERS: a hard hit knocks the magazine out, as the release button does)
    const bool knock = g_knock.exchange(false);
    if (knock) LOGR("vr reload: a hit on %s: state %d bone %d rounds %u", code.c_str(), g_state.load(), g_bone.load(), unsigned(clip));
    if (knock && !a_edge && g_state == 0 && g_bone >= 0 && clip > 0 && !g_parts.shells && !g_parts.launcher && !g_parts.revolver && code != "HVY" && code != "HV5") {
        a_edge = true;
        LOGR("vr reload: %s knocked out of the gun by a hit", code.c_str());
        TestEvent("butterfingers");
    }
    if (VrDualOn()) {
        a_was = hand[1].primary, grab_was = grab;
        DualLoaded(a, code, clip);
        last_clip = clip;
        return;
    }
    bool latch_edge = g_parts.revolver && a_edge;  // the revolver's A is its latch, not an eject
    if (g_parts.revolver) a_edge = false;
    a_was = hand[1].primary;
    grab_was = grab;
    int state = g_state;
    // the off hand in C, and the barrel's forward (the gun hand's aim, its -z)
    float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    float U[9] = {cy, sy * sp, sy * cp, 0, cp, -sp, -sy, cy * sp, cy * cp};
    float hc[3], fwd[3];
    PalmInCamera(hand[0], yaw, pitch, hc);
    {
        const float* q = hand[1].aim;
        float fl[3] = {-2 * (q[0] * q[2] + q[3] * q[1]), -2 * (q[1] * q[2] - q[3] * q[0]),
                       -(1 - 2 * (q[0] * q[0] + q[1] * q[1]))};
        for (int i = 0; i < 3; i++) fwd[i] = U[i] * fl[0] + U[3 + i] * fl[1] + U[6 + i] * fl[2];
    }
    float along = hc[0] * fwd[0] + hc[1] * fwd[1] + hc[2] * fwd[2];
    // the rack: the off hand's grip pressed at the slide (or charging handle), the hand empty
    static bool grip_was = false;
    bool grip = hand[0].grip > 0.6f, grip_edge = grip && !grip_was;
    grip_was = grip;
    bool near_rack = false, near_pump = false;
    g_rack_dist.store(1e9f, std::memory_order_relaxed);
    {
        std::lock_guard lock(g_lock);
        if (g_rack_ok) {
            // the hand's distance from the zone's line (a point when its ends meet)
            float a[3], v[3], aa = 0, av = 0, d2 = 0;
            for (int i = 0; i < 3; i++) a[i] = g_rack_to[i] - g_rack_at[i], v[i] = hc[i] - g_rack_at[i];
            for (int i = 0; i < 3; i++) aa += a[i] * a[i], av += a[i] * v[i];
            float t = aa > 1e-8f ? std::clamp(av / aa, 0.0f, 1.0f) : 0.0f;
            for (int i = 0; i < 3; i++) d2 += (v[i] - a[i] * t) * (v[i] - a[i] * t);
            float reach = g_parts.rack_reach > 0 ? g_parts.rack_reach : kRackReach;
            near_rack = d2 < reach * reach;
            if (near_rack) g_rack_dist.store(std::sqrt(d2), std::memory_order_relaxed);
            // a pistol's slide: wherever the fingers touch it (user 2026-12-30), whatever the hand's angle. The slides'
            // boxes and where an open hand's fingers are: blackVR's (MIT, Daniele Pusceddu), in our mesh's axes
            struct SlideBox { const char* gun[2]; float half, lo[2], hi[2]; };  // half its width; y, z
            static constexpr SlideBox kSlides[] = {{{"GK1", "GK5"}, 0.0123f, {0.0275f, -0.0898f}, {0.0630f, 0.1006f}},
                                                   {{"PST", "PS5"}, 0.0170f, {0.0241f, -0.0941f}, {0.0710f, 0.1285f}}};
            for (const SlideBox& s : kSlides) {
                if ((code != s.gun[0] && code != s.gun[1]) || !hand[0].aim_ok) continue;
                const float* q = hand[0].aim;
                const float ax[3] = {1 - 2 * (q[1] * q[1] + q[2] * q[2]), 2 * (q[0] * q[1] + q[3] * q[2]), 2 * (q[0] * q[2] - q[3] * q[1])};
                const float az[3] = {2 * (q[0] * q[2] + q[3] * q[1]), 2 * (q[1] * q[2] - q[3] * q[0]), 1 - 2 * (q[0] * q[0] + q[1] * q[1])};
                float m[3] = {0, g_parts.rack[1], g_parts.rack[2]}, sd[3];
                for (int i = 0; i < 3; i++) sd[i] = g_rack_up[(i + 1) % 3] * g_rack_fwd[(i + 2) % 3] - g_rack_up[(i + 2) % 3] * g_rack_fwd[(i + 1) % 3];
                for (int i = 0; i < 3; i++) {
                    float f = v[i];
                    for (int k = 0; k < 3; k++) f += U[k * 3 + i] * (ax[k] * -0.006f + az[k] * -0.05f);
                    m[0] += f * sd[i], m[1] += f * g_rack_up[i], m[2] += f * g_rack_fwd[i];
                }
                const float o[3] = {std::max(std::fabs(m[0]) - s.half, 0.0f), std::max({s.lo[0] - m[1], m[1] - s.hi[0], 0.0f}),
                                    std::max({s.lo[1] - m[2], m[2] - s.hi[1], 0.0f})};
                const float off = std::sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
                if (off < 0.025f) near_rack = true, g_rack_dist.store(std::min(off, g_rack_dist.load()), std::memory_order_relaxed);
            }
            near_pump = g_parts.shells && !g_parts.launcher && d2 < 0.06f * 0.06f;
            // diagnostic: how close the off hand is twice a second while it's within 12 cm and not racking, and
            // where from the rack point (cm: out along the zone, up, toward the muzzle), to fit the zone by
            static auto told = std::chrono::steady_clock::now();
            auto now = std::chrono::steady_clock::now();
            if (!g_racking && d2 < 0.12f * 0.12f && now - told > std::chrono::milliseconds(500)) {
                told = now;
                float al = std::sqrt(aa), o = 0, u = 0, f = 0;
                for (int i = 0; i < 3; i++) {
                    o += v[i] * (al > 1e-4f ? a[i] / al : 0.0f), u += v[i] * g_rack_up[i], f += v[i] * g_rack_fwd[i];
                }
                LOGR("vr reload: %s off hand %.3f from the rack zone (out %.1f up %.1f fwd %.1f cm; state %d, on the "
                     "gun %d)", code.c_str(), std::sqrt(d2), o * 100, u * 100, f * 100, state, int(VrLeftOnGun()));
            }
        }
    }
    g_near_pump = near_pump && state == 0;
    const bool owed = state == 0 && (g_locked || g_spent) && g_pending > 0 && !g_parts.shells && !g_parts.launcher &&
                      !g_parts.revolver && !IsM249(code) && g_parts.slide >= 0;
    if (owed != g_rack_owed.load(std::memory_order_relaxed)) {
        g_rack_owed.store(owed, std::memory_order_relaxed);
        LOGR("vr reload: %s %s", code.c_str(), owed ? "owes a rack: the next grip on the gun takes its handle" : "no rack owed");
    }
    if (owed && !g_racking) {
        // the handle within kOwedReach, or anywhere along the fore-grip's stretch
        std::lock_guard lock(g_lock);
        if (g_rack_ok) {
            float a[3], v[3], aa = 0, av = 0, d2 = 0;
            for (int i = 0; i < 3; i++) a[i] = g_rack_to[i] - g_rack_at[i], v[i] = hc[i] - g_rack_at[i];
            for (int i = 0; i < 3; i++) aa += a[i] * a[i], av += a[i] * v[i];
            float t = aa > 1e-8f ? std::clamp(av / aa, 0.0f, 1.0f) : 0.0f;
            for (int i = 0; i < 3; i++) d2 += (v[i] - a[i] * t) * (v[i] - a[i] * t);
            near_rack = near_rack || d2 < kOwedReach * kOwedReach || VrLeftFore() < kOwedReach;
        }
    }
    near_rack = near_rack && (state == 0 || state == 1) && !VrLeftOnGun() && !g_parts.shells;
    // at the magazine in the gun (its body, not the gun round it)
    bool near_mag = false;
    // (not a shotgun's: there's nothing to pull; not within the fore-grip's reach, its stretch under the barrel:
    // that's the grip's, user 2026-11-27: the AK's magazine came out at a reach for its fore-end)
    if (state == 0 && g_bone >= 0 && !VrLeftOnGun() && !g_parts.shells && VrLeftFore() > 0.10f) {
        std::lock_guard lock(g_lock);
        if (g_well_ok) {
            float v[3] = {hc[0] - g_well[0], hc[1] - g_well[1], hc[2] - g_well[2]};
            float t = std::clamp(v[0] * g_axis[0] + v[1] * g_axis[1] + v[2] * g_axis[2], -kPullDown, kPullUp);
            float d2 = 0;
            for (int i = 0; i < 3; i++) d2 += (v[i] - g_axis[i] * t) * (v[i] - g_axis[i] * t);
            near_mag = d2 < kPullReach * kPullReach;
        }
    }
    {
        // the off hand reaching the slide or the magazine: a faint tick, as fingers finding it (user: touch)
        static bool rack_was = false, mag_was = false;
        if (near_rack && !rack_was) xr::Pulse(0, 0.12f, 0.015f);
        if (near_mag && !mag_was) xr::Pulse(0, 0.12f, 0.015f);
        rack_was = near_rack, mag_was = near_mag;
    }
    // the SPAS's folding stock (vr_spas.cpp): a grip that takes it is its own, held till let go
    {
        static auto last = std::chrono::steady_clock::now();
        const auto now_t = std::chrono::steady_clock::now();
        const float dt = std::min(std::chrono::duration<float>(now_t - last).count(), 0.1f);
        last = now_t;
        const bool spas_free = state == 0 && !VrLeftOnGun() && !VrMagInHand() && !g_racking;
        if (VrSpasTick(code, hc, grip, grip_edge, spas_free, dt)) grip_edge = grab_edge = false, near_rack = near_mag = false;
    }
    // the M249's top cover and belt: a grip it takes is theirs alone
    bool m249_near = false;
    M249Step m249_due = kM249None;
    if (M249Work(code, state, hc, grip, grip_edge && !g_racking && !VrLeftOnGun(), clip, m249_near, m249_due))
        grip_edge = grab_edge = false;
    g_m249_due = m249_due;
    if (m249_due == kM249Handle || m249_due == kM249Box) {
        std::lock_guard lock(g_lock);
        const float *at = m249_due == kM249Box ? g_well : g_rack_at;
        float line[3], v[3], aa = 0, av = 0, d2 = 0;
        for (int i = 0; i < 3; i++) {
            line[i] = m249_due == kM249Box ? -g_axis[i] * kPullDown : g_rack_to[i] - g_rack_at[i];
            v[i] = hc[i] - at[i], aa += line[i] * line[i], av += line[i] * v[i];
        }
        const float t = aa > 1e-8f ? std::clamp(av / aa, 0.0f, 1.0f) : 0.0f;
        for (int i = 0; i < 3; i++) d2 += (v[i] - line[i] * t) * (v[i] - line[i] * t);
        const bool free = state == 0 && !VrLeftOnGun();
        if (m249_due == kM249Handle && g_rack_ok && free) near_rack = near_rack || d2 < kM249Due * kM249Due;
        if (m249_due == kM249Box && g_well_ok && free && VrLeftFore() > 0.10f)
            near_mag = near_mag || d2 < kM249BoxDue * kM249BoxDue;
    }
    // (reaching for the belt, the cover or the handle pulled the box out again: user's log 2026-12-23)
    if (m249_due == kM249Belt || m249_due == kM249Cover || m249_due == kM249Handle) near_mag = false;
    if (m249_due == kM249Box && near_mag) near_rack = false;
    if (!g_racking && near_rack && grip_edge) {
        // how far the hand's rolled about the gun's line, from palm to the gun's right: 90 palm up, -90 palm down (vr_gun.cpp)
        {
            const float* q = hand[0].aim;
            const float ax[3] = {1 - 2 * (q[1] * q[1] + q[2] * q[2]), 2 * (q[0] * q[1] + q[3] * q[2]), 2 * (q[0] * q[2] - q[3] * q[1])};
            float lu[3] = {}, lf[3] = {}, r = 0, u = 0;
            for (int k = 0; k < 3; k++)
                for (int i = 0; i < 3; i++) lu[k] += U[k * 3 + i] * g_rack_up[i], lf[k] += U[k * 3 + i] * g_rack_fwd[i];
            for (int i = 0; i < 3; i++) {
                r += ax[i] * (lf[(i + 1) % 3] * lu[(i + 2) % 3] - lf[(i + 2) % 3] * lu[(i + 1) % 3]);
                u += ax[i] * lu[i];
            }
            // (a palm along the gun has no roll to go by)
            g_rack_roll.store(hand[0].aim_ok && r * r + u * u > 0.1f ? std::atan2(u, r) * 57.29578f : 0.0f, std::memory_order_relaxed);
        }
        g_racking = true;
        g_rack_from = along;
        g_rack_back_cued = false;
        xr::Pulse(0, 0.4f, 0.03f);
    }
    // a shotgun's pump (the off hand on the fore-end, aiming with it): pump mode, the hand locked on the pump, after
    // a shot that needs it (from where the hand is) or on a clear rock back at any time (to open it). Worked back,
    // the action is open: let go there and it stays open (user: to load shells, which then wait in the tube);
    // taken again it's locked on at the back, and forward chambers. Not worked back yet, letting go puts it forward
    static bool pump_mode = false, pump_counted = false, pump_open = false;
    static std::string pump_code;
    if (pump_code != code) pump_code = code, pump_mode = pump_counted = pump_open = false;
    // (a shotgun with nothing in it owes no pump: held by the fore-end it was unlocked at every grip, opening and shutting
    // as the hands moved, user 2026-12-31. As blackVR's: locked till shells wait in it, or a hard pull opens it)
    const bool pump_empty = g_parts.shells && !g_parts.launcher && !clip && !g_pending;
    bool pump_need = g_parts.shells && (g_spent || (!clip && g_pending)) && state == 0 && !pump_empty;
    // a launcher's tube: forward to open (dir -1), farther; a pump: back
    const bool tube = g_parts.launcher && g_parts.slide >= 0;
    const float dir = tube ? -1.0f : 1.0f, stroke = tube ? -g_parts.travel : kPumpStroke;  // a tube: its own travel
    if (g_parts.launcher && g_parts.slide < 0) pump_need = false;  // the rpg has nothing to work
    static const bool dev_lefton = std::filesystem::exists(app::ExeDir() / "dev_lefton");
    bool on_fore = VrLeftOnGun() || dev_lefton;
    static bool fore_was = false;
    if (VrLeftOnGun() && !fore_was) {
        xr::Pulse(0, 0.22f, 0.02f);  // the hand on the fore-end (user: touch)
        TestEvent("fore_grip:" + code);
        if (g_parts.shells) TestEvent("fore_grip_shotgun");
    }
    fore_was = VrLeftOnGun();
    float pump_speed = 0;  // the off hand's speed back along the barrel (toward the player), m/s
    {
        float v[3];
        for (int i = 0; i < 3; i++) v[i] = U[i] * hand[0].vel[0] + U[3 + i] * hand[0].vel[1] + U[6 + i] * hand[0].vel[2];
        for (int i = 0; i < 3; i++) pump_speed -= v[i] * fwd[i];
    }
    float pump_pull = pump_speed;  // and past the gun hand's own: the gun swung about isn't a pull
    if (hand[1].ok) {
        float v[3];
        for (int i = 0; i < 3; i++) v[i] = U[i] * hand[1].vel[0] + U[3 + i] * hand[1].vel[1] + U[6 + i] * hand[1].vel[2];
        for (int i = 0; i < 3; i++) pump_pull += v[i] * fwd[i];
        pump_pull = std::min(pump_pull, pump_speed);
    }
    if (g_parts.shells && on_fore && !pump_mode) {
        if (pump_open) {
            // taken again open: locked on at the back
            pump_mode = pump_counted = true, pump_open = false;
            g_rack_from = along + dir * stroke;
            xr::Pulse(0, 0.25f, 0.02f);
        } else if (pump_need || (!g_parts.launcher && pump_pull >= (shot_ms && !pump_empty ? kPumpSpeed : kPumpLiveSpeed))) {
            pump_mode = true, pump_counted = false;
            g_rack_from = along + (pump_need ? 0.0f : 0.01f) * dir;
            xr::Pulse(0, 0.25f, 0.02f);
        }
    }
    if (pump_mode && (!on_fore || !g_parts.shells)) {
        pump_mode = false;
        if (pump_counted && g_parts.shells) {
            pump_open = true;  // let go of it back: it stays open
            xr::Pulse(0, 0.2f, 0.02f);
            TestEvent("pump_left_open");
        } else {
            g_slide = 0;  // not worked back: forward it goes, nothing done
        }
    }
    if (pump_open) g_slide = 1;
    g_rack_held = g_racking;
    // the off hand on the gun's fore-grip: its grip is the fore-grip's, nothing of the reload's
    if (VrLeftOnGun() || g_racking) grab_edge = false;
    // entering the chest with a magazine to take: a light buzz
    static bool chest_was = false;
    bool room = !g_parts.shells || uint32_t(clip) + g_pending < a.size;  // a shell: only while the gun has room
    if (g_parts.revolver) room = g_cyl_open;  // a speed loader: into an open cylinder
    const bool tube_open = pump_open || (pump_mode && pump_counted);
    if (g_parts.launcher) room = !clip && !g_pending && (!tube || tube_open);  // one round, a tube open for it
    bool zone = g_parts.take == kTakeShoulder ? NearLeftShoulder(hand[0], head)
                : g_parts.take == kTakeWaist  ? NearWaist(hand[0], head)
                                              : NearChest(hand[0], head) || VrChestReach(hand[0].pos, head);
    bool chest = (state == 0 || state == 1) && reserve > 0 && room && !VrLeftOnGun() && !g_racking && zone &&
                 VrLeftFore() > 0.10f;  // (the fore-grip's reach is the grip's)
    // (user 2026-12-04: shells wanted any time the gun isn't full: a grip in the zone that takes none says why)
    if (g_parts.shells && !g_parts.launcher && grab_edge && zone && !chest)
        LOGR("vr reload: %s no shell taken: clip %u, waiting %u of %u, reserve %u, state %d, on the gun %d, racking %d",
             code.c_str(), clip, g_pending, a.size, reserve, state, int(VrLeftOnGun()), int(g_racking));
    // the launchers' hints over the off hand (user)
    // (user: only until the first round ever goes into a launcher, then never again)
    if (!g_parts.launcher || reserve == 0 || state == 2 || Opt().vr_launcher_tips_done) SetTip("");
    else if (tube && g_spent && !tube_open && !clip && !g_pending) SetTip("Push the tube forward to open it");
    else if (room) SetTip(g_parts.take == kTakeShoulder ? "Grip over your left shoulder for a rocket"
                                                        : "Grip low by your waist for a grenade");
    else SetTip("");
    if (chest && !chest_was) xr::Pulse(0, 0.2f, 0.025f);
    chest_was = chest;
    g_near_rack = near_rack || g_racking || near_mag || chest || m249_near || g_m249_held.load() != 0;
    // dev_magfresh: 8 s into this gun a fresh magazine is in the off hand, the old one still in (to see both)
    if (!fresh_done && state == 0 && DevFile("dev_magfresh") &&
        std::chrono::duration<float>(std::chrono::steady_clock::now() - since).count() > 8)
        fresh_done = true, state = 3, grab_was = true;
    // dev_maghand: 2 s after an eject a magazine is in the off hand (to see it held, and the dropped one land)
    if (state == 1 && VrMagOutSeconds() > 2 && DevFile("dev_maghand")) state = 2;
    // (a shotgun: a shell taken into the hand at once, from the reserve, while the gun has room: to look at the pinch)
    if (state == 0 && g_parts.shells && !g_parts.launcher && reserve > 0 && clip < a.size &&
        DevFile("dev_maghand"))
        state = 2;
    if (state == 2 && DevFile("dev_maghand")) grab = true, grab_was = true;
    // dev_racksound: 10 s into this gun its rack's sounds, pull then release half a second later (to hear them)
    if (DevFile("dev_racksound")) {
        float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - since).count();
        if (!rs_pull && t > 10) rs_pull = true, PlayRack(code, false);
        if (!rs_rel && t > 10.5f) rs_rel = true, PlayRack(code, true);
    }
    // dev_magslide: 2 s after an eject the magazine comes back on the well's line (below)
    if (state == 1 && VrMagOutSeconds() > 2 && DevFile("dev_magslide")) state = 2;
    // no magazine in the gun: no rounds in it either (anything the game refilled goes back to the reserve)
    if (state != 0 && clip && !g_parts.shells && !g_parts.revolver) {
        reserve = uint16_t(std::min<uint32_t>(reserve + clip, 0xFFFF));
        clip = 0;
        LOG_FIRST(8, "vr reload: the game refilled the gun with its magazine out; put back");
    }
    // diagnostic: the ammo and the weapon's state every half second for 12 s after an eject
    static int samples = 0;
    static float next = 0;
    if (samples > 0 && VrMagOutSeconds() > next) {
        samples--, next += 0.5f;
        LOGR("vr reload: +%.1f s: clip %u, reserve %u, weapon state %u, ours %d", VrMagOutSeconds(), clip, reserve,
             R32(a.ctrl + kCtrlState), state);
    }
    bool rev_dev_seat = false;
    if (g_parts.revolver) {
        // the gun hand's angles: its pitch (the muzzle over level) and roll (counter-clockwise negative, looking down
        // the barrel), and the roll's rate
        const float* q = hand[1].aim;
        float fl[3] = {-2 * (q[0] * q[2] + q[3] * q[1]), -2 * (q[1] * q[2] - q[3] * q[0]),
                       -(1 - 2 * (q[0] * q[0] + q[1] * q[1]))};
        float ul[3] = {2 * (q[0] * q[1] - q[3] * q[2]), 1 - 2 * (q[0] * q[0] + q[2] * q[2]), 2 * (q[1] * q[2] + q[3] * q[0])};
        float gun_pitch = std::asin(std::clamp(fl[1], -1.0f, 1.0f));
        float upr[3] = {-fl[1] * fl[0], 1 - fl[1] * fl[1], -fl[1] * fl[2]};  // world up square to the barrel
        float ul2 = std::sqrt(upr[0] * upr[0] + upr[1] * upr[1] + upr[2] * upr[2]);
        float roll = 0;
        if (ul2 > 0.1f) {
            for (float& v : upr) v /= ul2;
            float rt[3] = {fl[1] * upr[2] - fl[2] * upr[1], fl[2] * upr[0] - fl[0] * upr[2], fl[0] * upr[1] - fl[1] * upr[0]};
            roll = std::atan2(ul[0] * rt[0] + ul[1] * rt[1] + ul[2] * rt[2], ul[0] * upr[0] + ul[1] * upr[1] + ul[2] * upr[2]);
        }
        // dev_fakegun (vr_gun.cpp's test hands turned: "pitch roll" degrees): the same angles here, and the swing
        // out waits for them (not forced)
        static float fk[2] = {0, 0};
        static const bool fake_gun = [] {
            FILE* f = std::fopen((app::ExeDir() / "dev_fakegun").string().c_str(), "r");
            if (!f) return false;
            bool ok = std::fscanf(f, "%f %f", &fk[0], &fk[1]) == 2;
            std::fclose(f);
            return ok;
        }();
        if (fake_gun) gun_pitch = fk[0] * 3.14159265f / 180, roll = fk[1] * 3.14159265f / 180;
        static float last_roll = 0;
        static auto last_t = std::chrono::steady_clock::now();
        auto tnow = std::chrono::steady_clock::now();
        float dt = std::clamp(std::chrono::duration<float>(tnow - last_t).count(), 1e-3f, 0.1f);
        float d = roll - last_roll;
        if (d > 3.14159265f) d -= 2 * 3.14159265f;
        if (d < -3.14159265f) d += 2 * 3.14159265f;
        float roll_rate = d / dt;
        last_roll = roll, last_t = tnow;
        // dev_revolver: from 6 s into the gun, every 10 s: the latch, the swing out, a loader in the hand (1.5 s),
        // seated, a spin, then shut
        static const bool dev_rev = std::filesystem::exists(app::ExeDir() / "dev_revolver");
        float rt_dev = std::chrono::duration<float>(tnow - since).count();
        int rph = dev_rev && rt_dev > 6 ? int(std::fmod(rt_dev - 6, 10.0f) * 2) : -1;  // 0..19
        static int rph_last = -1;
        bool dev_open = false, dev_spin = false, dev_shut = false;
        if (rph != rph_last && rph >= 0) {
            rph_last = rph;
            LOGR("vr reload: dev_revolver phase %d (open %d, state %d, clip %u, waiting %u)", rph, int(g_cyl_open), state,
                 clip, g_pending);
            if (rph == 0) latch_edge = true;
            if (rph == 1 && !fake_gun) dev_open = true;
            if (rph == 4 && g_cyl_open && state == 0 && reserve > 0) state = 2, grab_was = true;
            if (rph == 9) dev_spin = true;
            if (rph == 15) dev_shut = true;
        }
        // tests (coop_control.cpp "cylinder"): 1 the latch and out, 2 a loader taken and seated, 3 shut
        static int dev_seat = 0;
        const int dev_cyl = g_dev_cyl.exchange(0);
        if (dev_cyl == 1) latch_edge = dev_open = true;
        if (dev_cyl == 2 && g_cyl_open && state == 0 && reserve > 0) state = 2, grab_was = true, dev_seat = 60;
        if (dev_cyl == 3) dev_shut = true;
        if (dev_seat > 0) dev_seat--, grab = state == 2, rev_dev_seat = state == 2 && dev_seat < 30;
        if (rph >= 4 && rph < 8 && state == 2) grab = true;
        if (latch_edge && !g_cyl_open) {
            g_cyl_latch = true;
            xr::Pulse(1, 0.3f, 0.03f);
            TestEvent("cyl_latch");
            LOGR("vr reload: %s cylinder latch let go", code.c_str());
        }
        // (a big fast roll can pass -180 degrees and wrap before it's seen past kCylRoll: a fast counter-clockwise
        // flick swings it out too, user: small and big motions both)
        static auto opened_at = tnow;
        if (g_cyl_latch && !g_cyl_open &&
            (gun_pitch < kCylDown || roll < kCylRoll || roll_rate < -kCylFlick || dev_open)) {
            // out it swings: its rounds wait (none fire with it out)
            g_cyl_open = true, g_cyl_latch = false;
            opened_at = tnow;
            g_pending = uint16_t(g_pending + clip);
            clip = 0;
            PlaySound(code, kUnload);
            xr::Pulse(1, 0.5f, 0.04f);
            TestEvent(gun_pitch < kCylDown ? "cyl_out_down" : roll < kCylRoll ? "cyl_out_roll" : "cyl_out_dev");
            LOGR("vr reload: %s cylinder out (pitch %.0f, roll %.0f deg), %u in it", code.c_str(), gun_pitch * 57.3f,
                 roll * 57.3f, g_pending);
        }
        if (g_cyl_open) {
            // the off hand near it: a swipe spins it (its speed across, about the cylinder's axis), a grip shuts it
            float c[3], ax[3], dist = 1;
            bool known = false;
            {
                std::lock_guard lock(g_lock);
                if (g_well_ok) {
                    known = true;
                    std::memcpy(ax, g_axis, 12);
                    for (int i = 0; i < 3; i++) c[i] = g_well[i] + g_axis[i] * 0.03f;  // the cylinder's middle
                }
            }
            if (known) {
                float r[3], v[3], rv[3];
                for (int i = 0; i < 3; i++) r[i] = hc[i] - c[i];
                for (int i = 0; i < 3; i++) v[i] = U[i] * hand[0].vel[0] + U[3 + i] * hand[0].vel[1] + U[6 + i] * hand[0].vel[2];
                dist = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
                static bool touching = false;
                bool touch = false;
                if (state == 0 && dist < kCylReach) {
                    rv[0] = r[1] * v[2] - r[2] * v[1], rv[1] = r[2] * v[0] - r[0] * v[2], rv[2] = r[0] * v[1] - r[1] * v[0];
                    float w = (rv[0] * ax[0] + rv[1] * ax[1] + rv[2] * ax[2]) / std::max(dist * dist, kCylRadius * kCylRadius);
                    if (std::fabs(w) > std::fabs(g_cyl_rate) && std::fabs(w) > 3) g_cyl_rate = std::clamp(w, -40.0f, 40.0f);
                    if (std::fabs(w) > 6) TestEvent("cyl_spin");
                    touch = std::fabs(w) > 3;
                }
                // the swiping hand meeting the cylinder: a light buzz in it, a barely felt one in the gun's (user
                // 2026-12-02)
                if (touch && !touching) xr::Pulse(0, 0.25f, 0.03f), xr::Pulse(1, 0.06f, 0.02f);
                touching = touch;
            }
            if (dev_spin) g_cyl_rate = 25;
            const float chamber = 3.14159265f / 3;
            const int was = int(std::floor(g_cyl_spin.load() / chamber));
            g_cyl_spin = std::fmod(g_cyl_spin.load() + g_cyl_rate * dt, 2 * 3.14159265f);
            // its spin heard: the disc has no spin sound for it, so each chamber going past ticks (the cylinder stop
            // dragging over it): MgnLd1's sharp click (its blocks 21-34, ~20 ms), louder the faster, at most 25 a
            // second; a barely felt tick in the gun hand with each
            static auto last_tick = tnow;
            if (int(std::floor(g_cyl_spin.load() / chamber)) != was && std::fabs(g_cyl_rate) > 0.5f &&
                std::chrono::duration<float>(tnow - last_tick).count() > 0.04f) {
                last_tick = tnow;
                PlayNamedSound(code, "MgnLd1", 21 * 36, 14 * 36,
                               kSoundGain * std::clamp(std::fabs(g_cyl_rate) / 30, 0.25f, 0.7f));
                xr::Pulse(1, 0.05f, 0.01f);
            }
            g_cyl_rate *= std::exp(-1.2f * dt);
            if (std::fabs(g_cyl_rate) < 0.5f) {
                // coasting to a stop: it settles on a chamber (sixths)
                float sp = g_cyl_spin, step = 3.14159265f / 3;
                g_cyl_rate = 0;
                g_cyl_spin = sp + (std::round(sp / step) * step - sp) * std::min(dt * 10, 1.0f);
            }
            bool push = state == 0 && grab_edge && dist < kCylReach;
            // (the flick that shuts it not the hand coming back from the roll that swung it out: 0.6 s on)
            bool flick = roll_rate > kCylFlick && std::chrono::duration<float>(tnow - opened_at).count() > 0.6f;
            if (push || flick || dev_shut) {
                g_cyl_open = false;
                clip = uint16_t(clip + g_pending), g_pending = 0;
                g_cyl_rate = 0;
                PlaySound(code, kRelease);
                xr::Pulse(1, 0.6f, 0.05f);
                xr::Pulse(0, 0.3f, 0.03f);
                TestEvent(push ? "cyl_shut_push" : "cyl_shut_flick");  // (dev_shut counted as a flick)
                LOGR("vr reload: %s cylinder shut (%s), clip %u", code.c_str(), push ? "pushed" : "flicked", clip);
                grab_edge = false;
            }
        }
        float out = g_cyl_out, want = g_cyl_open ? 1.0f : 0.0f;
        g_cyl_out = out + (want - out) * std::min(dt * 12, 1.0f);
        if (g_cyl_open && g_cyl_out > 0.9f && g_cyl_cases > 0) {
            // out: the fired cases fall out of its back, what's not fired stays (user 2026-12-25)
            LOGR("vr reload: %s %d fired cases out of the cylinder, %u rounds left in it", code.c_str(), g_cyl_cases, g_pending);
            VrMagnumCasesOut(g_cyl_cases);
            g_cyl_cases = 0;
            TestEvent("cyl_cases_out");
        }
        g_cyl_rounds = std::min(int(clip + g_pending) + g_cyl_cases, int(a.size));
        if (rph >= 6 && rph < 8 && state == 2) rev_dev_seat = true;
    } else {
        g_cyl_open = g_cyl_latch = false, g_cyl_out = 0, g_cyl_rate = 0;
    }
    if (dev_phase >= 0) {
        static int dev_last = -1;
        if (dev_phase != dev_last) {
            dev_last = dev_phase;
            LOGR("vr reload: dev_shells phase %d (state %d, clip %u, waiting %u)", dev_phase, state, clip, g_pending);
            // taken (a launcher's tube: after it's opened, phases 0-2)
            if (dev_phase == (tube ? 3 : 0) && state == 0 && reserve > 0 && room) state = 2, grab = grab_was = true;
            if (dev_phase == 4 && !g_racking && !g_parts.shells) {  // the handle taken, then worked back
                g_racking = true, g_rack_from = along, g_rack_back_cued = false;
            }
        }
        if (state == 2) grab = true;
        if (g_racking) grip = dev_phase >= 4 && dev_phase < 7;
        if (tube) {
            if (dev_phase < 6) along = g_rack_from - dir * stroke;  // the tube forward, open, until loaded
        } else if (dev_phase >= 4 && dev_phase < 7) {
            along = g_rack_from - (g_parts.shells ? kPumpStroke : kRackPull);  // back
        }
    }
    if (state == 0 && a_edge) {
        xr::Pulse(1, 0.35f, 0.03f);  // the release button giving, the magazine dropping free
        samples = 24, next = 0;
        // eject: the rounds left go back to the reserve (none lost with the magazine, nor any waiting for a rack in
        // it), the clip is empty
        g_drop_rounds = int(clip + g_pending);
        reserve = uint16_t(std::min<uint32_t>(reserve + clip + g_pending, 0xFFFF));
        clip = 0, g_pending = 0;
        state = 1;
        g_from_hand = false;
        {
            std::lock_guard lock(g_lock);
            for (float& x : g_throw) x = 0;  // dropped
        }
        g_out_at = std::chrono::steady_clock::now();
        xr::Pulse(1, 0.4f, 0.05f);
        LOGR("vr reload: %s magazine out, reserve %u (ctrl %08X, magazine %08X)", code.c_str(), reserve, a.ctrl, a.ammo);
        PlaySound(code, kUnload);
    } else if ((state == 1 || (state == 0 && (g_parts.shells || g_parts.revolver || code == "AK1" || code == "AK5"))) &&
               grab_edge && chest) {
        // a fresh one from the chest: into an empty well, or to knock the old one out with (a shell: into the hand).
        // The knock (a tactical reload) is the AK's alone (user 2026-11-29): the rest drop the old one first
        state = state == 1 || g_parts.shells || g_parts.revolver ? 2 : 3;
        g_well_left = true;
        g_hand_mag_rounds = int(std::min<uint32_t>(a.size, reserve));  // (a fresh one: full, or what the reserve has)
        g_hand_fresh = true;
        VrChestTaken(hand[0].pos, head);
        xr::Pulse(0, 0.5f, 0.04f);
        VrMagTakeSound();
        if (g_parts.launcher) TestEvent(g_parts.take == kTakeShoulder ? "rocket_taken" : "grenade_taken:" + code);
        else if (g_parts.shells) TestEvent("shell_taken");
        if (g_parts.revolver) TestEvent("loader_taken");
    } else if (state == 3 && !grab && !DevFile("dev_magfresh")) {
        // let go of the fresh one with the old still in: it goes back (nothing taken)
        state = 0;
    } else if (state == 3) {
        // the fresh magazine struck at the old one (near its well, moving fast): the old one is knocked out, ahead
        // of the strike, its rounds back to the reserve; the fresh one is ready to go in
        float pc[3], pu[3], pf[3], d2 = 1, v[3];
        if (!HeldMagOf(hand[0], yaw, pitch, g_parts.hold, pc, pu, pf)) PalmInCamera(hand[0], yaw, pitch, pc);
        for (int i = 0; i < 3; i++) v[i] = U[i] * hand[0].vel[0] + U[3 + i] * hand[0].vel[1] + U[6 + i] * hand[0].vel[2];
        float speed = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        {
            std::lock_guard lock(g_lock);
            if (g_well_ok) {
                d2 = 0;
                for (int i = 0; i < 3; i++) d2 += (pc[i] - g_well[i]) * (pc[i] - g_well[i]);
            }
            if (d2 < kKnockReach * kKnockReach && speed > kKnockSpeed)
                for (int i = 0; i < 3; i++) g_throw[i] = v[i] * 1.2f;
        }
        if (d2 < kKnockReach * kKnockReach && speed > kKnockSpeed) {
            g_drop_rounds = int(clip + g_pending);
            reserve = uint16_t(std::min<uint32_t>(reserve + clip + g_pending, 0xFFFF));
            clip = 0, g_pending = 0;
            state = 2;
            g_from_hand = false;
            g_out_at = std::chrono::steady_clock::now();
            xr::Pulse(0, 0.7f, 0.05f);
            xr::Pulse(1, 0.5f, 0.05f);
            LOGR("vr reload: %s magazine knocked out with the fresh one, reserve %u", code.c_str(), reserve);
            PlaySound(code, kUnload);
        }
    } else if (state == 0 && grab_edge && g_bone >= 0 && !g_parts.shells && !g_parts.revolver) {
        // the off hand's grip at the magazine in the gun (its body, not the gun round it): out it comes into the
        // hand (its rounds back to the reserve, as an eject)
        if (near_mag) {
            g_hand_mag_rounds = int(clip + g_pending);  // (the hand has it, with what it had)
            g_hand_fresh = false;
            reserve = uint16_t(std::min<uint32_t>(reserve + clip + g_pending, 0xFFFF));
            clip = 0, g_pending = 0;
            state = 2;
            g_out_at = std::chrono::steady_clock::now() - std::chrono::seconds(1000);  // it's the hand's now
            g_well_left = false, g_well_low = 0;
            xr::Pulse(0, 0.5f, 0.04f);
            LOGR("vr reload: %s magazine pulled out by hand, reserve %u", code.c_str(), reserve);
            PlaySound(code, kUnload);
        }
    } else if (state == 2 && dev_phase == 0) {
        g_insert = -1;  // dev_shells: in the hand
    } else if (state == 2 && dev_phase == 1) {
        g_insert = 0.06f;  // dev_shells: held out along its slot
    } else if (state == 2 && DevFile("dev_maghand")) {
        g_insert = -1;  // dev_maghand: held, never lined up (the untracked controllers would line it up)
    } else if (state == 2 && DevFile("dev_magslide")) {
        g_insert = 0.06f;  // dev_magslide: held 6 cm out along the well's line (to see the line without hands)
    } else if (state == 2) {
        // the held magazine's top at the well: within kSeatReach of the line from the well's mouth up to where the
        // top sits seated, it slides home along the well and seats (the hand's angle doesn't matter)
        float pc[3], pu[3] = {0, 1, 0}, pf[3];
        if (!HeldMagOf(hand[0], yaw, pitch, g_parts.hold, pc, pu, pf)) PalmInCamera(hand[0], yaw, pitch, pc);
        float dist = 1, below = 0;
        bool known = false;
        const float room = g_parts.entry_below == kPistolEntryBelow ? kWellAlongPistol : kWellAlong;
        {
            std::lock_guard lock(g_lock);
            if (g_well_ok && g_bone >= 0) {
                known = true;
                float depth = g_parts.depth > 0 ? g_parts.depth : g_mag_top - g_mag_bottom - kMagBase;
                float v[3];
                for (int i = 0; i < 3; i++) v[i] = (pc[i] + pu[i] * g_mag_top) - (g_well[i] + g_axis[i] * g_mag_top);
                float s = v[0] * g_axis[0] + v[1] * g_axis[1] + v[2] * g_axis[2];  // < 0: below its seat
                // (user 2026-12-23: a bigger way in, along the gun's length above all: kWellAlong before and behind the
                // well's line for nothing, kWellReach round that, from kWellBelow under it to kWellOver past the seat)
                float t = std::clamp(s, -(depth + g_parts.entry_below + kWellBelow), kWellOver), d2 = 0, e[3], f[3] = {}, fa = 0, along_gun = 0;
                for (int i = 0; i < 3; i++) e[i] = v[i] - g_axis[i] * t;
                if (hand[1].ok && hand[1].aim_ok && !g_parts.shells && !g_parts.launcher && !g_parts.revolver) {
                    const float* q = hand[1].aim;
                    const float w[3] = {-2 * (q[0] * q[2] + q[3] * q[1]), -2 * (q[1] * q[2] - q[3] * q[0]), -(1 - 2 * (q[0] * q[0] + q[1] * q[1]))};
                    for (int i = 0; i < 3; i++) f[i] = U[i] * w[0] + U[3 + i] * w[1] + U[6 + i] * w[2], fa += f[i] * g_axis[i];
                    float n = 0;
                    for (int i = 0; i < 3; i++) f[i] -= g_axis[i] * fa, n += f[i] * f[i];
                    n = std::sqrt(n);
                    for (int i = 0; i < 3 && n > 0.1f; i++) along_gun += e[i] * f[i] / n;
                    const float k = std::clamp(along_gun, -room, room);
                    for (int i = 0; i < 3 && n > 0.1f; i++) e[i] -= f[i] / n * k;
                }
                for (int i = 0; i < 3; i++) d2 += e[i] * e[i];
                dist = std::sqrt(d2);
                below = std::max(-s, 0.0f);
                if (g_parts.shells && !g_parts.launcher) {
                    // a shell (user 2026-11-26): anywhere in a ball round the loading port, kShellBall about it, down
                    // and to the sides as well, but not over the gun's top (kShellAbove up the gun from the port)
                    float e[3] = {pc[0] - g_well[0], pc[1] - g_well[1], pc[2] - g_well[2]};
                    float r = std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
                    float up = e[0] * g_rack_up[0] + e[1] * g_rack_up[1] + e[2] * g_rack_up[2];
                    dist = r < kShellBall && up < kShellAbove ? 0.0f : 1.0f;
                }
            }
        }
        // diagnostic: the held top's distance from the well twice a second while it's within 15 cm
        static auto told = std::chrono::steady_clock::now();
        auto now = std::chrono::steady_clock::now();
        if (known && dist < 0.15f && now - told > std::chrono::milliseconds(500)) {
            told = now;
            LOGR("vr reload: %s held top %.3f from the well, %.3f below its seat", code.c_str(), dist, below);
        }
        // one just pulled out has to come clear of the way in before it goes back (the way in's big: it'd snap home)
        // clear of it, or 5 cm out and on its way back in (drawn half out for a look at its rounds)
        if (!g_well_left && known) {
            g_well_low = std::max(g_well_low, below);
            if (dist > kWellReach + 0.015f || (g_well_low > 0.05f && below < g_well_low - 0.02f)) g_well_left = true;
        }
        if (!g_well_left) dist = 1;
        if (dev_phase >= (tube ? 4 : 2) && dev_phase < (tube ? 6 : 4)) dist = 0;  // dev_shells: at the port
        if (DevFile("dev_maghand")) dist = 1;  // dev_maghand: held, never put in
        if (rev_dev_seat) dist = 0;  // dev_revolver: at the cylinder
        if (!g_seating && known &&
            dist < (g_parts.shells ? kShellReach : g_parts.launcher || g_parts.revolver ? (g_parts.seat_reach > 0 ? g_parts.seat_reach : kSeatReach) : kWellReach)) {
            g_seating = true;
            g_seat_from = std::min(below, 0.1f);
            g_seat_at = now;
            xr::Pulse(0, 0.4f, 0.03f);
        }
        bool home = false;
        if (known) {
            float k = std::chrono::duration<float>(now - g_seat_at).count() / kSeatTime;
            g_insert = g_seating ? g_seat_from * std::max(1 - k, 0.0f) : -1.0f;
            home = g_seating && k >= 1;
        } else {
            // no magazine bone known for this gun yet: home is the gun hand's grip (a pistol's)
            float gc[3], d2 = 0;
            PalmInCamera(hand[1], yaw, pitch, gc);
            for (int i = 0; i < 3; i++) d2 += (pc[i] - gc[i]) * (pc[i] - gc[i]);
            home = d2 < 0.12f * 0.12f;
            g_insert = -1;
        }
        if (home && g_parts.revolver) {
            // the speed loader's rounds into the chambers: what was in them back to the reserve (fired cases out),
            // six (or the reserve's) in, waiting for the cylinder to shut
            reserve = uint16_t(std::min<uint32_t>(reserve + g_pending, 0xFFFF));
            uint32_t n = std::min<uint32_t>(a.size, reserve);
            g_pending = uint16_t(n);
            reserve = uint16_t(reserve - n);
            state = 0;
            g_insert = -1;
            g_seating = false;
            xr::Pulse(0, 0.7f, 0.05f);
            xr::Pulse(1, 0.5f, 0.04f);
            TestEvent("loader_in");
            LOGR("vr reload: %s speed loader in, %u rounds, reserve %u", code.c_str(), n, reserve);
            PlaySound(code, kLoad);
        } else if (home && g_parts.shells) {
            // a shell in: chambered if the chamber's live, else into the tube to wait for the pump
            if (g_locked || g_spent) g_pending++;
            else clip++;
            reserve--;
            state = 0;
            g_insert = -1;
            g_seating = false;
            xr::Pulse(0, 0.6f, 0.04f);
            xr::Pulse(1, 0.4f, 0.03f);
            if (g_parts.launcher) TestEvent(g_parts.take == kTakeShoulder ? "rocket_in" : "grenade_in:" + code);
            if (g_parts.launcher && !Opt().vr_launcher_tips_done) {
                Opt().vr_launcher_tips_done = true;
                app::Save();
                SetTip("");
            }
            else TestEvent("shell_in");
            if (pump_open && !g_parts.launcher) TestEvent("shell_in_open");
            LOGR("vr reload: %s shell in, clip %u, waiting %u, reserve %u", code.c_str(), clip, g_pending, reserve);
            PlaySound(code, kLoad);
        } else if (home) {
            uint32_t n = std::min<uint32_t>(a.size, reserve);
            // a locked slide (or a fired bolt's empty chamber): the rounds wait in the magazine until it's racked
            // (the M249's box: its belt to lay, the cover to shut, then the rack: M249Work)
            if (g_locked || g_spent || IsM249(code)) g_pending = uint16_t(n);
            else clip = uint16_t(n);
            reserve = uint16_t(reserve - n);
            state = 0;
            g_insert = -1;
            g_seating = false;
            xr::Pulse(0, 0.8f, 0.06f);
            xr::Pulse(1, 0.8f, 0.06f);
            TestEvent("mag_in:" + code);
            if (UprightMag()) g_seat_pin.store(true);  // the hand stays on it (user 2026-11-27)
            LOGR("vr reload: %s magazine in, clip %u, reserve %u", code.c_str(), n, reserve);
            PlaySound(code, kLoad);
        } else if (!grab && !g_seating && (g_parts.shells || g_parts.revolver)) {
            state = 0;  // a shell let go of away from the gun: back on the belt (nothing taken)
            g_insert = -1;
        } else if (!grab && !g_seating && reserve >= a.size && HandOver()) {
            // co-op (user): let go of at a partner's chest, it's theirs: one clip off the reserve (its rounds were
            // still counted there), and nothing drops
            reserve = uint16_t(reserve - a.size);
            state = 0;
            g_insert = -1;
            xr::Pulse(0, 0.6f, 0.08f);
            TestEvent("mag_given");
            LOGR("vr reload: %s magazine handed over, reserve %u", code.c_str(), reserve);
        } else if (!grab && !g_seating) {
            // let go of it away from the gun: thrown with the hand's speed (its rounds were never taken)
            {
                std::lock_guard lock(g_lock);
                for (int i = 0; i < 3; i++)
                    g_throw[i] = U[i] * hand[0].vel[0] + U[3 + i] * hand[0].vel[1] + U[6 + i] * hand[0].vel[2];
            }
            state = 1;
            g_insert = -1;
            g_from_hand = true;
            g_out_at = std::chrono::steady_clock::now();
        }
    }
    if (pump_mode) {
        float back_speed = pump_speed;
        static float dev_last_along = 0;
        if (dev_phase >= (tube ? 0 : 4) && dev_phase < (tube ? 3 : 7) && along != dev_last_along)
            back_speed = dir;  // dev: the jump back (a tube: forward)
        dev_last_along = along;
        // locked where it's most forward (a tube: most back)
        if (!pump_counted) g_rack_from = tube ? std::min(g_rack_from, along) : std::max(g_rack_from, along);
        // a pump started and not worked, the hand at rest again: forward it goes under the hand (it stayed part way back
        // till let go, user 2026-12-23)
        {
            static int64_t moved_ms = 0;
            if (tube || pump_counted || std::fabs(pump_speed) > 0.12f || !moved_ms) moved_ms = NowMsR();
            if (NowMsR() - moved_ms > 350) g_rack_from = std::max(along, g_rack_from - 0.005f);
        }
        float pull = std::clamp(dir * (g_rack_from - along) / stroke, 0.0f, 1.0f);
        // (the slack: drawn and counted from past it, a pump's only; once open, back in at once)
        // (a tube doesn't move at all till the shove opens it: user 2026-12-06, it still slid with the hand)
        if (!pump_counted)
            pull = tube ? 0.0f : std::clamp((dir * (g_rack_from - along) - kPumpSlack) / (stroke - kPumpSlack), 0.0f, 1.0f);
        g_slide = pull;
        // an open tube held steady (user 2026-12-07: it wobbled with the hand while the case came out and the round went
        // in): fully open till it's pulled back past half its travel, then shut with the hand
        if (tube && pump_counted) g_slide = pull >= 0.5f ? 1.0f : pull * 2;
        // a tube opens with a pump's push (user 2026-11-26: the m203 took a 13 cm shove): kPumpStroke at kPumpSpeed,
        // then it runs open the rest of its travel
        const bool far_enough = tube ? dir * (g_rack_from - along) >= kPumpStroke : pull >= 1.0f;
        if (!pump_counted && far_enough && dir * back_speed >= kPumpSpeed) {
            // open: a live round in the chamber is thrown out, the rest wait in the tube for it to close
            pump_counted = true;
            // (a shotgun's case out of its port as it opens, not at the shot: user 2026-12-06. The spent one the shot
            // left, or a live shell thrown out)
            if (!tube && g_parts.shells) VrShotgunCaseOut(!shot_ms && !g_spent && clip > 0);
            if (tube) g_rack_from = along + dir * stroke, g_slide = 1, pull = 1.0f;  // the hand's place now its open end
            // (pull 1: open now, not read as shut below in the same tick: user 2026-12-06, it shut at once)
            if (tube && code == "B203") VrM203CaseOut();  // the fired round's case drops out of the tube's back
            // (a shot not yet settled, shot_ms: the game's own pump not seen yet, the chamber's spent all the same.
            // The user's quick pumps after a shot threw out a live shell each, 2026-12-04's log)
            if (shot_ms && !tube) {
                LOGR("vr reload: %s pumped right after a shot: its case out", code.c_str());
                g_pending = uint16_t(g_pending + clip), clip = 0, g_spent = true, shot_ms = 0;
            }
            if (!g_spent && clip > 0) {
                clip--;
                TestEvent("pump_live_out");
                LOGR("vr reload: %s pumped on a live round: thrown out", code.c_str());
            }
            g_pending = uint16_t(g_pending + clip);
            clip = 0;
            g_spent = true;
            PlayRack(code, false);
            xr::Pulse(0, 0.35f, 0.03f);
            TestEvent(tube ? "tube_open:" + code : "pump_open");
            LOGR("vr reload: %s pump open (waiting %u)", code.c_str(), g_pending);
        }
        if (pump_counted && pull < (tube ? 0.25f : kPumpShut)) {
            // forward again: chambered
            if (g_pending) clip = uint16_t(clip + g_pending), g_pending = 0;
            g_spent = clip == 0;
            pump_mode = false;
            g_slide = 0;
            G<float>(a.ctrl + kCtrlShotClock) = 0;  // pumped: it fires at once (not after the game's own pump time)
            PlayRack(code, true);
            xr::Pulse(1, 0.5f, 0.04f);
            xr::Pulse(0, 0.4f, 0.03f);
            TestEvent(tube ? "tube_shut:" + code : "pumped");
            g_worked_ms = NowMsR();
            LOGR("vr reload: %s pumped, clip %u", code.c_str(), clip);
        }
    }
    g_rack_held = g_racking || pump_mode;
    if ((tube && (pump_mode || pump_open)) || state == 2 || state == 3) g_hand_busy_ms = NowMsR();
    // the off hand's trigger: the M203's (a shell is taken on the grip now, user 2026-12-02)
    xr::TakeLeftTrigger(g_m203_trigger);
    g_launch_loaded = g_parts.launcher && (clip > 0 || g_pending > 0);
    // the slide: locks back as the last round goes; the off hand's grip held at the slide (or handle) pulls it back
    // along the barrel (taken above); let go and it runs forward, chambering a round if it was locked or pulled
    // most of the way
    if (state == 0 && clip == 0 && !g_pending && !g_locked && !g_parts.shells && !g_parts.revolver) {
        if (g_parts.hold_open) {
            g_locked = true;
            g_slide = 1;
            LOGR("vr reload: %s empty: its slide (or bolt) locked back", code.c_str());
        } else if (!g_spent) {
            g_spent = true;  // closed on an empty chamber: a magazine's rounds wait for a rack
            LOGR("vr reload: %s empty: its bolt forward on an empty chamber", code.c_str());
        }
    }
    static bool round_out = false;  // this pull threw the chambered round
    if (!g_racking) round_out = false;
    if (g_racking) {
        {
            float pull = std::clamp((g_rack_from - along) / kRackPull, 0.0f, 1.0f);
            g_slide = std::max(pull, g_locked ? 1.0f : 0.0f);  // a locked slide is back already
            g_handle = pull;
            // the pull's sound once it's well on its way back (a locked slide: on the grab); its release waits for
            // the hand to let go (syncing either to the motion: TODO)
            if (!g_rack_back_cued && (pull > 0.4f || g_locked)) {
                g_rack_back_cued = true;
                PlayRack(code, false);
                xr::Pulse(0, 0.3f, 0.03f);
            }
            // a loaded gun's round out as it comes back (user 2026-12-30: seen to fly; it was only counted, on the release)
            if (pull > 0.75f && !round_out && !g_pending && !g_locked && clip > 0) {
                round_out = true;
                clip--;
                VrRoundOut();
                LOGR("vr reload: %s racked loaded: a round out, clip %u", code.c_str(), clip);
            }
            if (!grip) {
                g_racking = false;
                if (pull > 0.7f || g_locked) {
                    // forward it goes, a round chambered: from a magazine seated on the locked slide, or, a round
                    // already in the chamber, that one thrown out (one fewer, as a real gun)
                    // (the M249's wait on its cover open or its belt not laid: the handle works, nothing feeds)
                    if (g_pending && !M249Fed(code)) {
                        LOGR("vr reload: %s racked with its cover open or the belt not laid: %u still waiting",
                             code.c_str(), g_pending);
                    } else if (g_pending) {
                        clip = g_pending, g_pending = 0;
                    }
                    if (clip) g_locked = false;
                    g_spent = g_parts.shells && clip == 0;  // pumped on nothing: the chamber's empty
                    if (g_parts.bolt) G<float>(a.ctrl + kCtrlShotClock) = 0;  // worked: it fires at once
                    PlayRack(code, true);
                    xr::Pulse(1, 0.7f, 0.05f);
                    TestEvent("rack:" + code);
                    g_worked_ms = NowMsR();
                    LOGR("vr reload: %s racked, clip %u", code.c_str(), clip);
                }
                g_slide = g_locked ? 1.0f : 0.0f;
            }
        }
    }
    if (!g_racking) g_handle = 0;
    if (state != 2) g_seating = false;
    g_state = state;
    {
        // the row on the chest (vr_chest.cpp): what's left in the reserve but the one in the hand
        const bool in_hand = state == 3 || (state == 2 && g_hand_fresh);
        const bool each = g_parts.shells || g_parts.launcher;
        const int n = each ? int(reserve) : int((reserve + a.size - 1) / a.size);
        const ChestKind kind = g_parts.launcher ? (g_parts.take == kTakeWaist ? ChestKind::kGrenade : ChestKind::kNone)
                               : g_parts.shells             ? ChestKind::kShell
                               : g_parts.revolver           ? ChestKind::kLoader
                               : code == "P90" || code == "P95" ? ChestKind::kFlat
                               : IsM249(code)               ? ChestKind::kBox
                               : g_bone >= 0                ? ChestKind::kMagazine
                                                            : ChestKind::kNone;
        VrChestSupply(code, kind, n - int(in_hand), in_hand);
    }
    last_clip = clip;
    DevReloadScript(code, state, yaw, pitch, head, fwd);
}

// dev_modeflip in the app folder: the fire-mode button pressed for 0.2 s every 6 s, and the held weapon's words
// that differ from 1 s before the press to 1 s after it logged (the controller's first 0x400 bytes, its ammo
// object's 0x100): to find where the mode lives
bool VrDevModePress() {
    static const bool on = std::filesystem::exists(app::ExeDir() / "dev_modeflip");
    if (!on) return false;
    int64_t ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now().time_since_epoch()).count() % 6000;
    return ms < 200;
}
void DevModeDump() {
    // dev_modelog: the post effect's mode (the blurs: 1 the reload's) and the weapon's state as they change, with the
    // time since the fire-mode button's last press
    static const bool dev_log = std::filesystem::exists(app::ExeDir() / "dev_modelog");
    if (dev_log && R32(kWorld)) {
        static uint32_t last_post = ~0u, last_state = ~0u;
        static int last_presses = 0;
        static auto pressed = std::chrono::steady_clock::now();
        if (int p = VrModePresses(); p != last_presses) last_presses = p, pressed = std::chrono::steady_clock::now();
        uint32_t post = R32(0x2D1990) ? R32(R32(0x2D1990) + 0x830D4) : 0;
        uint32_t ctrl = weapons::HeldWeapon(), st = ctrl ? R32(ctrl + 0xD8) : 0;
        // the second ammo (the M203's at +0xF8): its clip, its kind's size and reserve word, as they change
        uint32_t alt = ctrl ? R32(ctrl + 0xF8) : 0, akind = alt ? R32(alt + kAmmoKind) : 0;
        uint32_t pool = ctrl ? R32(ctrl + kCtrlReserves) : 0;
        // (its shots count down +0x14, refilled from the kind's +0x98 in state 3: 0x1EFDBE..0x1EFEED)
        uint32_t aclip = alt ? R32(alt + 0x14) * 1000 + G<uint16_t>(alt + kAmmoClip) : 0;
        uint32_t asize = akind ? R32(akind + 0x98) * 1000 + R32(akind + kKindSize) : 0;
        uint32_t ares = akind && pool ? G<uint16_t>(pool + R32(akind + kKindSlot) * 2) : 0;
        static uint32_t last_alt[3] = {~0u, ~0u, ~0u};
        // the player's hand grenades (character +0x286), as they change
        static uint32_t last_nades = ~0u;
        uint32_t me = ctrl ? R32(ctrl + kCtrlOwner) : 0, nades = me ? G<uint16_t>(me + 0x286) : 0;
        if (nades != last_nades) LOGR("dev_modelog: hand grenades %u", nades), last_nades = nades;
        if (aclip != last_alt[0] || asize != last_alt[1] || ares != last_alt[2]) {
            LOGR("dev_modelog: %s second ammo %08X kind %08X +14/clip %u +98/size %u reserve %u (slot %u), state %u",
                 weapons::HeldCode().c_str(), alt, akind, aclip, asize, ares, akind ? R32(akind + kKindSlot) : 0, st);
            last_alt[0] = aclip, last_alt[1] = asize, last_alt[2] = ares;
        }
        if (post != last_post || st != last_state) {
            LOGR("dev_modelog: %s post %u state %u, %.2f s after the mode press", weapons::HeldCode().c_str(), post, st,
                 std::chrono::duration<float>(std::chrono::steady_clock::now() - pressed).count());
            last_post = post, last_state = st;
        }
    }
    static const bool on = std::filesystem::exists(app::ExeDir() / "dev_modeflip");
    if (!on || !R32(kWorld)) return;
    uint32_t ctrl = weapons::HeldWeapon();
    if (!ctrl) return;
    int64_t ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now().time_since_epoch()).count() % 6000;
    static std::vector<uint32_t> before;
    static uint32_t before_ctrl = 0;
    static bool took = false, told = false;
    uint32_t ammo = R32(ctrl + kCtrlAmmo);
    auto snap = [&] {
        std::vector<uint32_t> v;
        for (uint32_t o = 0; o < 0x400; o += 4) v.push_back(R32(ctrl + o));
        for (uint32_t o = 0; o < 0x100; o += 4) v.push_back(ammo ? R32(ammo + o) : 0);
        return v;
    };
    if (ms >= 5000 && ms < 5200 && !took) before = snap(), before_ctrl = ctrl, took = true, told = false;
    if (ms >= 1000 && ms < 1200 && took && !told) {
        told = true, took = false;
        if (before_ctrl != ctrl) return;
        std::vector<uint32_t> now = snap();
        std::string line;
        for (size_t i = 0; i < now.size(); i++)
            if (now[i] != before[i]) {
                char b[48];
                std::snprintf(b, sizeof b, " %s+%03zX %X>%X", i < 0x100 ? "c" : "a", (i < 0x100 ? i : i - 0x100) * 4,
                              before[i], now[i]);
                line += b;
            }
        LOGR("vr reload: dev_modeflip %s:%s", weapons::HeldCode().c_str(), line.c_str());
    }
}

// any thread: the slide's pull, 0 forward .. 1 back. dev_rackheld in the app folder: held back (to see it move)
float VrSlide() {
    static const bool held = std::filesystem::exists(app::ExeDir() / "dev_rackheld");
    return held ? 1.0f : g_slide.load(std::memory_order_relaxed);
}
// render thread: the part an empty lock holds back if not the slide (-1), and the handle's pull by hand alone
int VrLockBone() {
    std::lock_guard lock(g_lock);
    return g_parts.lock_bone;
}
float VrHandle() {
    static const bool held = std::filesystem::exists(app::ExeDir() / "dev_rackheld");
    return held ? 1.0f : g_handle.load(std::memory_order_relaxed);
}
// render thread: the held gun's parts (the magazine's top and bottom: the table's, used when not measured)
bool VrGunParts(int& mag, int& slide, float& travel, float* mid, float* up, bool& measure, float& top, float& bottom,
                int& bullets) {
    std::lock_guard lock(g_lock);
    mag = g_parts.mag, slide = g_parts.slide, travel = g_parts.travel;
    std::memcpy(mid, g_parts.mid, 12);
    std::memcpy(up, g_parts.up, 12);
    measure = g_parts.measured;
    top = g_parts.top, bottom = g_parts.bottom, bullets = g_parts.bullets;
    return mag >= 0;
}
// the off hand is racking, or at a part or the chest (its grip is the reload's, not the fore-grip's)
bool VrRacking() { return g_near_rack.load(std::memory_order_relaxed); }
bool VrNearPump() { return g_near_pump.load(std::memory_order_relaxed); }
// the middle of the held shotgun's pump as last drawn (C); false without one
bool VrPumpAt(float* c) {
    std::lock_guard lock(g_lock);
    if (!g_rack_ok || !g_parts.shells || g_parts.launcher) return false;
    for (int i = 0; i < 3; i++) c[i] = 0.5f * (g_rack_at[i] + g_rack_to[i]);
    return true;
}
// the off hand holds the slide or handle (its fingers close on it)
float VrRackRoll() { return g_rack_roll.load(std::memory_order_relaxed); }
bool VrRackHeld() { return g_rack_held.load(std::memory_order_relaxed); }
// game thread: the slide or handle in the off hand (not a pump or tube: those are worked from the fore-grip)
bool VrSlideHeld() { return g_racking; }
// any thread: an empty gun given a fresh magazine waits for its rack (vr_gun.cpp: the fore-grip held off)
// the off hand from the held gun's rack zone, m; a lot while it's out of its reach
float VrRackDistance() { return g_rack_dist.load(std::memory_order_relaxed); }
bool VrRackOwed() { return g_rack_owed.load(std::memory_order_relaxed); }
// render thread: the held gun's rack point (a bone and a point in the mesh), and where it is this frame (C)
bool VrRackPart(int& bone, float* pt, float* to) {
    std::lock_guard lock(g_lock);
    bone = g_parts.rack_bone;
    std::memcpy(pt, g_parts.rack, 12);
    for (int i = 0; i < 3; i++) to[i] = g_parts.rack[i] + g_parts.rack_out[i] * g_parts.rack_len;
    return bone >= 0;
}
void VrRackAt(const float* c, const float* to, const float* up, const float* fwd) {
    std::lock_guard lock(g_lock);
    std::memcpy(g_rack_at, c, 12);
    std::memcpy(g_rack_to, to, 12);
    std::memcpy(g_rack_up, up, 12);
    std::memcpy(g_rack_fwd, fwd, 12);
    g_rack_ok = true;
}

// the M203's reserve word too (BNS), 0 none
uint32_t VrHideReserve2(uint32_t ctrl) {
    if (!g_manual.load(std::memory_order_relaxed) || !R32(kWorld) || !ctrl) return 0;
    if (R32(ctrl + kCtrlOwner) != Player() || ctrl != g_ctrl.load(std::memory_order_relaxed)) return 0;
    if (weapons::HeldCode() != "BNS") return 0;
    static const bool dev_off = std::filesystem::exists(app::ExeDir() / "dev_nohide2");  // to see the game's own
    if (dev_off) return 0;
    Ammo a;
    return ReadAmmo(a, true) ? a.reserve : 0;
}
// the weapon's own ammo kind's reserve word (the controller's data +0xEC, its +0x64), when it isn't the ammo record's:
// FUN_001BB340's reload start (0x1BB35E) reads that one, 0x1EF4D7 the record's. With the silver guns (Black Ops'
// unlimited ammo, world +0x5CB1) the record's kind is the silver ammo's (0x1DEE54), so the two differ and the game's
// reload ran past the hidden one (user 2026-12-08, a Black Ops mission); 0 none
uint32_t VrHideReserve3(uint32_t ctrl) {
    if (!g_manual.load(std::memory_order_relaxed) || !R32(kWorld) || !ctrl) return 0;
    if (R32(ctrl + kCtrlOwner) != Player() || ctrl != g_ctrl.load(std::memory_order_relaxed)) return 0;
    uint32_t data = R32(ctrl + 0xEC), pool = R32(ctrl + kCtrlReserves);
    if (!data || !pool) return 0;
    Ammo a;
    uint32_t at = pool + R32(data + kKindSlot) * 2;
    if (ReadAmmo(a) && at == a.reserve) return 0;
    static bool told = false;
    if (!told) told = true, LOGR("vr reload: the gun's own reserve word hidden too (%08X, the record's %08X)", at, a.reserve);
    return at;
}
// the weapon state machine's wrapper (hooks.cpp): the reserve word to show the game as empty while it runs, the
// player's gun in hand being reloaded by hand; 0 for any other
uint32_t VrHideReserve(uint32_t ctrl) {
    if (!g_manual.load(std::memory_order_relaxed) || !R32(kWorld) || !ctrl) return 0;
    if (R32(ctrl + kCtrlOwner) != Player() || ctrl != g_ctrl.load(std::memory_order_relaxed)) return 0;
    if (DevFile("dev_dumpreload")) return 0;  // recording the game's own reload
    Ammo a;
    if (!ReadAmmo(a)) return 0;  // the rifle's (VrHideReserve2: the M203's)
    static bool told = false;
    if (!told) told = true, LOGR("vr reload: the game's reloads held off for the player's gun");
    return a.reserve;
}

}  // namespace game

// the fire mode's change (config/game.toml at 0x1BB3DB, in FUN_001BB3C0, esi the weapon's controller): the mode has
// advanced already (FUN_001BAE70: the ammo's +0x20, 0..2); next the game would set state 30, which asks for the
// mode animation (FP_<gun>_S_105, request 8) and holds the gun in state 31 for its 2 s, the gun pulled up to the face.
// In the headset (user) none: the player's gun stays idle and ready, the gun's own FireSelect click is played here
// (the animation's trigger played it). false skips the state
bool FireModeAnim(X86Context& ctx, uint8_t*) {
    if (!xr::Active() || ctx.esi != weapons::HeldWeapon()) return true;
    game::PlayNamedSound(weapons::HeldCode(), "FireSelect");
    game::TestEvent("mode_no_anim");
    return false;
}
