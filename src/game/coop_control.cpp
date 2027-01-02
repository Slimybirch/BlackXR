// The test control channel. One command a datagram, one reply each:
//   ping                          pong and the frame
//   state                         key=value: frame, level, unit, play, page, feet, eye, fwd, yaw, pitch, hp, coop
//   npcs                          the live characters, one a line
//   triggers [all]                the armed (or all) type 11 triggers: id, mode, action, where
//   props [n]                     the n (12) nearest props of the loaded units: id, kind, state, health, where
//   stand <list.index|id> [n]     the body in that trigger's centre as the triggers are tested, n frames (12)
//   page                          the menu page's name
//   pad <a,b,x,y,black,white,lt,rt,up,down,left,right,start,back,ls,rs> [ms]   press for ms (150)
//   hold <names>                  pressed until release
//   stick <lx> <ly> <rx> <ry> [ms]  -1..1, for ms (500)
//   release                       the pad at rest
//   yaw <deg> / pitch <deg>       the view's angles, absolute; turn <deg>: relative yaw
//   aim <x> <y> <z> / aim nearest the view on a point (a living enemy's chest, followed), until aim off
//   teleport <x> <y> <z> / teleport partner   the body there, or a step behind the partner
//   rocket [speed]                an RPG round of the player's from the eye along the view (0x1E35F0, side 3)
//   log <text>                    a line in this copy's log
//   peek / peekf <addr> [n]       n dwords, hex or floats; addr hex, or @player+hex, @world+hex
//   pokef <addr> <f>...           floats written there
//   rangeobjects start [x y z yaw] | stop | reset | state | hits   the shooting range's objects (range_objects.cpp)
//   mission <level> <difficulty> native asynchronous mission load (difficulty 0..3)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <mutex>
#include <string>
#include <vector>

#include "game/range.h"
#include "core/input.h"
#include "core/log.h"
#include "game/coop.h"
#include "game/coop_control.h"
#include "game/onslaught.h"
#include "game/coop_life.h"
#include "game/coop_net.h"
#include "game/coop_npcs.h"
#include "game/coop_shots.h"
#include "game/coop_voice.h"
#include "game/coop_world.h"
#include "game/flash.h"
#include "game/layout.h"
#include "game/range_objects.h"
#include "xdk/hle.h"
#include "xr.h"
#include "common/options.h"
#include "game/vr_lights.h"
namespace game {
bool VrBarrelEnd(float* at, float* way);  // vr_gun.cpp
float VrLeftFore(); void TestExplosionLight(const float* at, float radius); }  // vr_lights.cpp

using namespace kernel;

using layout::kWorld;
using layout::kWorldPlayer;

std::string DevDropPickup(X86Context& ctx, const std::string& want);  // weapons.cpp (dev)
namespace weapons {
std::string HeldCode();
bool GiveCode(X86Context& ctx, const std::string& code);  // weapons.cpp
bool DevSwap();                                           // weapons.cpp
}
namespace game {
void VrSpasDevSet(bool open);  // vr_spas.cpp
void VrDevOffhand(int n);      // vr_reload.cpp
void VrDevCylinder(int step);  // vr_reload.cpp
std::string VrDevRounds();     // vr_reload.cpp
void VrDevSwing(int hand);     // vr_body.cpp
bool VrPlayerWorld(float* eye, float* fwd, float* floor_y);  // vr_gun.cpp
bool VrWorldToLocal(const float* w, float* local);           // vr_gun.cpp
bool VrPickupNear(int hand);                                 // vr_pickup.cpp
std::string VrDevGunTrue(X86Context& ctx);                   // vr_gun.cpp
std::string DevPartnerGun();                                 // vr_ally_arms.cpp
}
namespace host {
bool CanUpdateHere();  // native/update.cpp
void StartUpdate();
}

namespace coop::control {

namespace {

int g_next_level = -1;  // a test's level for the next load

constexpr uint32_t kFrameCount = 0x2F4368;
constexpr uint32_t kWorldLevel = 0x5AEC;
constexpr uint32_t kWorldUnit = 0x5AF0;
constexpr uint32_t kWorldController = 0x520;
constexpr uint32_t kControllerYaw = 0x18;    // degrees, positive left (mouse.cpp)
constexpr uint32_t kControllerPitch = 0x1C;  // positive down
constexpr uint32_t kPlayerFeet = 0xA0;
constexpr uint32_t kWorldLastPos = 0x1C0;  // the player's position a frame ago
constexpr uint32_t kWorldHeight = 0x310;   // the player's height, float
constexpr uint32_t kPlayerForward = 0xF0;
constexpr uint32_t kPlayerEye = 0x100;
constexpr uint32_t kCharHealth = 0x2F0;
constexpr uint32_t kPool = 0x2D1980;
constexpr uint32_t kPoolChars = 0xA0;
constexpr uint32_t kCharSize = 0x3C0;
constexpr int kChars = 32;
constexpr uint32_t kCharName = 0x08;
constexpr uint32_t kCharPos = 0xA0;
constexpr uint32_t kCharState = 0x384;
constexpr uint32_t kCharType = 0x394;
constexpr uint32_t kCharTeam = 0x39C;
constexpr float kChest = 1.3f;  // above the feet, world units
constexpr uint32_t kLogic = 0x2D45D0;          // the logic manager: trigger lists at +0x48/+0x4C, counts u16 +0/+2
constexpr uint32_t kTriggerVtable = 0x28EF88;  // type 11
constexpr float kPi = 3.14159265f;

bool g_enabled = false;
X86Context* g_ctx = nullptr;  // the game thread's, while Poll runs the commands

// stand: the player put in a trigger's centre for some frames, after its own update and before the triggers are
// tested (and before this copy's state goes to the partner), the trigger's box holding the body as it is tested
struct Stand {
    uint32_t id_lo = 0, id_hi = 0;  // the trigger, found again each frame: a unit unloaded takes it away
    int frames = 0;
} g_stand;

// the pad, from the game thread to the pad thread
struct Injected {
    uint64_t buttons_until = 0, sticks_until = 0;
    bool held = false;
    uint16_t buttons = 0;
    uint8_t analog[8] = {};
    int16_t lx = 0, ly = 0, rx = 0, ry = 0;
};
std::mutex g_pad_lock;
Injected g_pad;

// aiming: each frame the view's angles are set on the target, a living enemy followed while it lives.
// The yaw is the forward row's heading atan2(x, z) in degrees, the pitch its elevation negated (positive down).
struct Aim {
    bool on = false;
    bool nearest = false;
    float target[3] = {};
    int frames = 0;
    float error = 0;  // degrees between the forward row and the target, last measured
} g_aim;

uint64_t NowMs() {
    using namespace std::chrono;
    return uint64_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

uint32_t Player() { return R32(kWorld) + kWorldPlayer; }

std::vector<std::string> Split(const std::string& s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++;
        size_t j = i;
        while (j < s.size() && s[j] != ' ' && s[j] != '\t' && s[j] != '\r' && s[j] != '\n') j++;
        if (j > i) out.push_back(s.substr(i, j - i));
        i = j;
    }
    return out;
}

// names to the pad: buttons bits and analog indices
bool AddButtons(const std::string& list, uint16_t& buttons, uint8_t analog[8]) {
    static const char* kAnalog[] = {"a", "b", "x", "y", "black", "white", "lt", "rt"};
    static const char* kBits[] = {"up", "down", "left", "right", "start", "back", "ls", "rs"};
    size_t i = 0;
    while (i <= list.size()) {
        size_t j = list.find(',', i);
        if (j == std::string::npos) j = list.size();
        std::string name = list.substr(i, j - i);
        bool found = false;
        for (int k = 0; k < 8; k++)
            if (name == kAnalog[k]) analog[k] = 0xFF, found = true;
        for (int k = 0; k < 8; k++)
            if (name == kBits[k]) buttons |= uint16_t(1 << k), found = true;
        if (!found) return false;
        i = j + 1;
    }
    return true;
}

int16_t Axis(const std::string& s) {
    float f = std::clamp(float(std::atof(s.c_str())), -1.0f, 1.0f);
    return int16_t(f * 32767);
}

void Vec(char* out, size_t n, const char* key, const float* v) {
    std::snprintf(out, n, " %s=%.2f,%.2f,%.2f", key, double(v[0]), double(v[1]), double(v[2]));
}

std::string PageName() {
    uint32_t ui = R32(layout::kUi);
    if (!ui) return "-";
    const char* name = static_cast<const char*>(HostPtr(ui + layout::kPageName));
    std::string s;
    for (int i = 0; i < 48 && name[i]; i++) s += name[i];
    return s.empty() ? "-" : s;
}

bool InPlay() {
    uint32_t world = R32(kWorld);
    return world && coop::InPlay();
}

std::string State() {
    char buf[1024];
    std::string s;
    uint32_t world = R32(kWorld);
    std::snprintf(buf, sizeof buf, "frame=%u level=%d unit=%d play=%d page=%s", R32(kFrameCount),
                  world ? int(G<int8_t>(world + kWorldLevel)) : -1, world ? int(R32(world + kWorldUnit)) : -1,
                  InPlay() ? 1 : 0, PageName().c_str());
    s += buf;
    uint32_t game = R32(0x2D45F0);
    std::snprintf(buf, sizeof buf, " difficulty=%u load=%u joining=%d", game ? R32(game + 0x2014C) : 0,
                  world::Load(), coop::JoiningMission() ? 1 : 0);
    s += buf;
    if (world) {
        uint32_t p = Player();
        Vec(buf, sizeof buf, "feet", &G<float>(p + kPlayerFeet));
        s += buf;
        Vec(buf, sizeof buf, "eye", &G<float>(p + kPlayerEye));
        s += buf;
        Vec(buf, sizeof buf, "fwd", &G<float>(p + kPlayerForward));
        s += buf;
        uint32_t c = world + kWorldController;
        std::snprintf(buf, sizeof buf, " yaw=%.1f pitch=%.1f hp=%.1f", double(G<float>(c + kControllerYaw)),
                      double(G<float>(c + kControllerPitch)), double(G<float>(p + kCharHealth)));
        s += buf;
    }
    if (g_aim.on || g_aim.frames) {
        std::snprintf(buf, sizeof buf, " aim=%s err=%.1f", g_aim.on ? "on" : "done", double(g_aim.error));
        s += buf;
    }
    const shots::Counters& sc = shots::Count();
    const world::Counters& wc = world::Count();
    uint32_t slot, sound, sstate;
    shots::Gunshot(slot, sound, sstate);
    const npcs::Counters& nc = npcs::Count();
    std::snprintf(buf, sizeof buf,
                  " shots=%u/%u/%u/%u flash=%u gunshot=%u heard=%u slot=%08X sound=%08X sstate=%u world=%u/%u/%u/%u/%u/%u/%u"
                  " props=%u proj=%u npcs=%u/%u/%u/%u/%u body=%08X/%u seen=%u targeted=%u rescues=%u coop=\"%s\"",
                  sc.sent, sc.taken, sc.fired, sc.dropped, sc.flashes, sc.gunshots, sc.heard, slot, sound, sstate, wc.sent, wc.taken,
                  wc.applied, wc.waiting, wc.lost, wc.stale, wc.triggers, wc.props, wc.projectiles, nc.snapshots, nc.made,
                  nc.let_go, nc.driven, nc.refused, npcs::Body(), nc.bodies, nc.seen, nc.targeted, coop::Rescues(),
                  coop::Status());
    s += buf;
    return s;
}

// a living enemy's chest, the nearest to the eye; false when none
bool Nearest(float out[3], float* distance = nullptr) {
    uint32_t pool = R32(kPool);
    if (!pool || !R32(kWorld)) return false;
    const float* eye = &G<float>(Player() + kPlayerEye);
    float best = 1e30f;
    bool found = false;
    for (int i = 0; i < kChars; i++) {
        uint32_t ch = pool + kPoolChars + uint32_t(i) * kCharSize;
        if (R32(ch + kCharState) != 0 || !R32(ch + kCharTeam) || !(R32(ch + kCharName) | R32(ch + kCharName + 4)))
            continue;
        const float* pos = &G<float>(ch + kCharPos);
        float d[3] = {pos[0] - eye[0], pos[1] + kChest - eye[1], pos[2] - eye[2]};
        float dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (dd < best) {
            best = dd;
            out[0] = pos[0], out[1] = pos[1] + kChest, out[2] = pos[2];
            found = true;
        }
    }
    if (found && distance) *distance = std::sqrt(best);
    return found;
}

std::string Npcs() {
    uint32_t pool = R32(kPool);
    if (!pool || !R32(kWorld)) return "none";
    const float* eye = &G<float>(Player() + kPlayerEye);
    std::string s;
    char buf[192];
    for (int i = 0; i < kChars; i++) {
        uint32_t ch = pool + kPoolChars + uint32_t(i) * kCharSize;
        uint32_t state = R32(ch + kCharState);
        if (state != 0 || !R32(ch + kCharType)) continue;  // a slot never used is all 0
        const float* pos = &G<float>(ch + kCharPos);
        float d[3] = {pos[0] - eye[0], pos[1] - eye[1], pos[2] - eye[2]};
        std::snprintf(buf, sizeof buf, "s%d %08X%08X team=%u type=%u hp=%.0f at=%.1f,%.1f,%.1f d=%.1f\n", i,
                      R32(ch + kCharName + 4), R32(ch + kCharName), R32(ch + kCharTeam), R32(ch + kCharType),
                      double(G<float>(ch + kCharHealth)), double(pos[0]), double(pos[1]), double(pos[2]),
                      double(std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2])));
        s += buf;
    }
    return s.empty() ? "none" : s;
}

// A trigger's +0x70..+0xAF is world to its box (0x1BF4E0 applies it to the player with 0x12600, p.x r0 + p.y r1 +
// p.z r2 + r3): the box's centre in the world is where that gives 0, -(r_j . r3) on each axis j
void TriggerCentre(uint32_t t, float out[3]) {
    const float* r3 = &G<float>(t + 0xA0);
    for (int j = 0; j < 3; j++) {
        const float* r = &G<float>(t + 0x70 + uint32_t(j) * 16);
        out[j] = -(r[0] * r3[0] + r[1] * r3[1] + r[2] * r3[2]);
    }
}

// the logic manager's type 11 triggers: list, id, armed, mode, action, the box's centre and half sizes
std::string Triggers(bool all, bool units = false) {
    uint32_t mgr = R32(kLogic);
    if (!mgr || !R32(kWorld)) return "none";
    const float* eye = &G<float>(Player() + kPlayerEye);
    std::string s;
    char buf[160];
    for (uint32_t list = 0; list < 2; list++) {
        uint32_t n = G<uint16_t>(mgr + list * 2);
        uint32_t triggers = R32(mgr + 0x48 + list * 4);
        for (uint32_t i = 0; triggers && i < n && s.size() < 7800; i++) {
            uint32_t t = R32(triggers + i * 4);
            if (!t || R32(t) != kTriggerVtable) continue;
            bool armed = G<uint8_t>(t + 0x11C);
            if (!all && !armed) continue;
            if (units && R32(t + 0x124) == 0) continue;  // only the unit triggers (actions 1, 2)
            float p[3];
            TriggerCentre(t, p);
            const float* half = &G<float>(t + 0x130);
            float d[3] = {p[0] - eye[0], p[1] - eye[1], p[2] - eye[2]};
            std::snprintf(buf, sizeof buf, "%u.%u %08X%08X armed=%d mode=%u action=%u at=%.1f,%.1f,%.1f half=%.1f,%.1f,%.1f d=%.1f\n",
                          list, i, R32(t + 0x0C), R32(t + 0x08), armed ? 1 : 0, R32(t + 0x120), R32(t + 0x124),
                          double(p[0]), double(p[1]), double(p[2]), double(half[0]), double(half[1]), double(half[2]),
                          double(std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2])));
            s += buf;
        }
    }
    return s.empty() ? "none" : s;
}

// the loaded units' kind 3 and kind 4 props nearest the eye: id, kind, state, health, where (their matrix row +0xA0)
std::string Props(int max, bool shot) {  // (shot: only what the player's bullets break, its state's rules 8 and 1)
    uint32_t world = R32(kWorld);
    if (!world) return "none";
    const float* eye = &G<float>(Player() + kPlayerEye);
    struct Row {
        float d;
        std::string text;
    };
    std::vector<Row> rows;
    char buf[160];
    for (uint32_t slot = 0; slot < 2; slot++) {
        uint32_t s = world + 0x49D0 + slot * 0x880;
        for (uint32_t kind = 3; kind <= 4; kind++) {
            uint32_t array = R32(s + (kind == 3 ? 0x18 : 0x1C));
            uint32_t n = R32(s + (kind == 3 ? 0x30 : 0x34));
            uint32_t stride = kind == 3 ? 0x1D0 : 0x200;
            if (!array || n > 4096) continue;
            for (uint32_t i = 0; i < n; i++) {
                uint32_t p = array + i * stride;
                const float* pos = &G<float>(p + 0xA0);
                float d[3] = {pos[0] - eye[0], pos[1] - eye[1], pos[2] - eye[2]};
                float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                int state = kind == 3 ? int(int32_t(R32(p + 0x1A4))) : int(int32_t(R32(R32(p + 0x1A0) + 4)));
                const uint32_t data = R32(p + 0x118);
                const uint16_t rules = state >= 0 && data ? G<uint16_t>(R32(data + 0x48) + uint32_t(state) * 0xD0 + 0x58) : 0;
                if (shot && (rules & 9) != 9) continue;
                float hp = kind == 3 ? G<float>(p + 0x1A0) : G<float>(R32(p + 0x1A0));
                std::snprintf(buf, sizeof buf, "%08X%08X k%u u%u state=%d hp=%.0f at=%.1f,%.1f,%.1f d=%.1f\n", R32(p + 0x0C),
                              R32(p + 0x08), kind, slot, state, double(hp), double(pos[0]), double(pos[1]),
                              double(pos[2]), double(dist));
                rows.push_back({dist, buf});
            }
        }
    }
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.d < b.d; });
    std::string out;
    for (int i = 0; i < int(rows.size()) && i < max; i++) out += rows[size_t(i)].text;
    return out.empty() ? "none" : out;
}

// a type 11 trigger by "list.index" or by its id in hex
uint32_t FindTrigger(const std::string& key) {
    uint32_t mgr = R32(kLogic);
    if (!mgr) return 0;
    size_t dot = key.find('.');
    for (uint32_t list = 0; list < 2; list++) {
        uint32_t n = G<uint16_t>(mgr + list * 2);
        uint32_t triggers = R32(mgr + 0x48 + list * 4);
        for (uint32_t i = 0; triggers && i < n; i++) {
            uint32_t t = R32(triggers + i * 4);
            if (!t || R32(t) != kTriggerVtable) continue;
            bool match;
            if (dot != std::string::npos && key.size() < 8)
                match = std::to_string(list) + "." + std::to_string(i) == key;
            else {
                char id[20];
                std::snprintf(id, sizeof id, "%08X%08X", R32(t + 0x0C), R32(t + 0x08));
                match = strcasecmp(id, key.c_str()) == 0;
            }
            if (match) return t;
        }
    }
    return 0;
}

// the view's errors to the target, degrees: heading around the up axis (y), elevation
bool AimErrors(float& yaw_err, float& pitch_err) {
    uint32_t p = Player();
    const float* eye = &G<float>(p + kPlayerEye);
    const float* f = &G<float>(p + kPlayerForward);
    float t[3] = {g_aim.target[0] - eye[0], g_aim.target[1] - eye[1], g_aim.target[2] - eye[2]};
    float th = std::sqrt(t[0] * t[0] + t[2] * t[2]);
    float fh = std::sqrt(f[0] * f[0] + f[2] * f[2]);
    if (th < 0.01f || fh < 0.01f) return false;
    float heading_f = std::atan2(f[0], f[2]);
    float heading_t = std::atan2(t[0], t[2]);
    yaw_err = std::remainder(heading_t - heading_f, 2 * kPi) * 180 / kPi;
    pitch_err = (std::atan2(t[1], th) - std::atan2(f[1], fh)) * 180 / kPi;
    return true;
}

// a frame of the aim: the angles on the target
void AimStep() {
    if (!g_aim.on) return;
    uint32_t world = R32(kWorld);
    if (!world || (g_aim.nearest && !Nearest(g_aim.target))) {
        g_aim.on = false;
        return;
    }
    g_aim.frames++;
    float ye, pe;
    if (AimErrors(ye, pe)) g_aim.error = std::sqrt(ye * ye + pe * pe);
    const float* eye = &G<float>(Player() + kPlayerEye);
    float t[3] = {g_aim.target[0] - eye[0], g_aim.target[1] - eye[1], g_aim.target[2] - eye[2]};
    float th = std::sqrt(t[0] * t[0] + t[2] * t[2]);
    if (th < 0.01f) return;
    uint32_t c = world + kWorldController;
    float& yaw = G<float>(c + kControllerYaw);
    float heading = std::atan2(t[0], t[2]) * 180 / kPi;
    yaw += std::remainder(heading - yaw, 360.0f);
    G<float>(c + kControllerPitch) = -std::atan2(t[1], th) * 180 / kPi;
}

// the player's body there: its matrix's position row is where the character controller takes it from, and the
// position a frame ago goes with it, so no trigger sweeps the way between
// walk: the position a frame ago kept, as a step there would leave it (the triggers sweep from it)
void Teleport(const float to[3], bool walk = false) {
    uint32_t world = R32(kWorld);
    float* feet = &G<float>(Player() + kPlayerFeet);
    float* last = &G<float>(world + kWorldLastPos);
    for (int i = 0; i < 3; i++) feet[i] = to[i], last[i] = walk ? last[i] : to[i];
}

// hex, or @player+hex / @world+hex
uint32_t Address(const std::string& s) {
    uint32_t base = 0;
    std::string rest = s;
    if (s.rfind("@player", 0) == 0) base = R32(kWorld) ? Player() : 0, rest = s.substr(7);
    else if (s.rfind("@world", 0) == 0) base = R32(kWorld), rest = s.substr(6);
    if (s[0] == '@' && !base) return 0;
    if (!rest.empty() && rest[0] == '+') rest = rest.substr(1);
    uint32_t off = rest.empty() ? 0 : uint32_t(std::strtoul(rest.c_str(), nullptr, 16));
    return base + off;
}

std::string Run(const std::string& line) {
    std::vector<std::string> a = Split(line);
    if (a.empty()) return "error empty";
    const std::string& c = a[0];
    uint64_t now = NowMs();
    if (c == "ping") return "pong frame=" + std::to_string(R32(kFrameCount));
    if (c == "state") return State();
    if (c == "players") return coop::Players();
    if (c == "voice")  // voice chat: its state; "voice mic" the own mic's button, "voice mute <player> <0|1>"
        return coop::voice::Dev(a.size() > 1 ? a[1] : "", a.size() > 2 ? a[2] : "", a.size() > 3 ? a[3] : "");
    if (c == "motion") return coop::MotionLine();  // how far behind each player is shown, its link's jitter
    if (c == "nick") {
        if (line.size() > 5) coop::RequestNickname(line.substr(5));
        return coop::GetSession().nickname;
    }
    if (c == "markers") {
        std::string result;
        for (int player = 0; player < coop::kMaxPlayers; player++) if (coop::Connected(player)) {
            coop::PartnerScope scope(player);
            coop::Marker marker;
            if (coop::RemoteMarker(marker)) result += std::string(marker.text) + "\n";
        }
        return result.empty() ? "none" : result;
    }
    if (c == "coop") {
        if (a.size() > 1 && a[1] == "stop") coop::RequestStop();
        else if (a.size() > 1 && a[1] == "online") {
            if (a.size() == 3 && a[2] == "host") coop::RequestOnline(coop::Role::Host);
            else if (a.size() == 4 && a[2] == "join") coop::RequestOnline(coop::Role::Join, a[3]);
            else return "error coop online host|join <code>";
        }
        else if (a.size() > 1 && a[1] == "search")
            coop::RequestSearch(uint16_t(std::clamp(a.size() > 2 ? std::atoi(a[2].c_str()) : 45410, 1, 65535)));
        else if (a.size() > 1 && (a[1] == "host" || a[1] == "join")) {
            if (a[1] == "join" && a.size() < 3) return "error coop join <host> [port]";
            int port_arg = a[1] == "host" ? 2 : 3;
            int port = a.size() > size_t(port_arg) ? std::atoi(a[size_t(port_arg)].c_str()) : 45410;
            if (port < 1 || port > 65535) return "error invalid port";
            coop::RequestStart(a[1] == "host" ? coop::Role::Host : coop::Role::Join,
                               a[1] == "join" ? a[2] : "", uint16_t(port));
        } else if (a.size() > 1) return "error coop [host <port>|join <host> <port>|search <port>|stop]";
        coop::Session session = coop::GetSession();
        std::string result = session.status + " running=" + std::to_string(session.running) +
                             " pending=" + std::to_string(session.pending) + " error=" + session.error;
        result += " online=" + std::to_string(session.online) +
                  " available=" + std::to_string(session.online_available) + " code=" + session.room_code;
        for (const auto& server : session.servers)
            result += "\n" + server.address + ":" + std::to_string(server.port) + " " + server.name +
                      (server.busy ? " full" : " available");
        return result;
    }
    if (c == "npcs") return Npcs();
    if (c == "owners") return coop::npcs::OwnerLines();  // whose copy runs each enemy
    if (c == "kill" && a.size() == 2) {  // kill <name hex>: that character killed here, as this copy's player would
        const uint32_t ch = coop::world::LiveCharacter(std::strtoull(a[1].c_str(), nullptr, 16));
        const float dir[4] = {0, 0, 1, 0};
        return ch && coop::world::DevKill(*g_ctx, ch, dir) ? "killed" : "not here";
    }
    if (c == "room") return coop::npcs::RoomLines();  // the characters' slots, who holds them
    if (c == "attacker") {  // attacker 0|1: a partner's bullet's hit is its body's (1, default) or this player's
        coop::npcs::SetAttackerFix(a.size() > 1 && a[1] == "1");
        return "ok";
    }
    if (c == "npchp" && a.size() == 3) {  // npchp <name hex> <health>: a character's health, by its name
        uint64_t name = std::strtoull(a[1].c_str(), nullptr, 16);
        uint32_t pool = R32(kPool);
        for (int i = 0; pool && i < kChars; i++) {
            uint32_t ch = pool + kPoolChars + uint32_t(i) * kCharSize;
            if (R32(ch + kCharState) != 0 || (uint64_t(R32(ch + kCharName + 4)) << 32 | R32(ch + kCharName)) != name) continue;
            G<float>(ch + kCharHealth) = float(std::atof(a[2].c_str()));
            return "ok s" + std::to_string(i);
        }
        return "error no such character";
    }
    if (c == "faultprobe" && a.size() == 2 && a[1] == "guest-read") {
        LOGR("ctl: intentional guest fault for diagnostic regression");
        return std::to_string(R32(0x20));  // only available with --coop-control
    }
    if (c == "formationprobe") {
        // A copied formation record, never a live AI's data. Reproduce the null
        // anchor at 0x1A0086 recorded in Windows Error Reporting.
        if (a.size() != 2 || (a[1] != "valid" && a[1] != "missing-anchor" && a[1] != "missing-group"))
            return "error formationprobe valid|missing-anchor|missing-group";
        uint32_t world = R32(kWorld), pool = R32(kPool), ctl = 0;
        if (!world || !pool) return "error no world";
        for (int i = 0; i < kChars && !ctl; i++) {
            uint32_t ch = pool + kPoolChars + uint32_t(i) * kCharSize;
            if (R32(ch + kCharState) == 0) ctl = R32(ch + 0x324);
        }
        if (!ctl) return "error no character";
        static uint32_t scratch = mem::AllocSystem(0x100, 16);
        std::memset(HostPtr(scratch), 0, 0x100);
        uint32_t record = scratch, group = scratch + 0x40, out = scratch + 0x90;
        W32(record, ctl);
        W32(record + 0x10, a[1] == "missing-anchor" ? 0 : Player());
        W32(record + 0x30, a[1] == "missing-group" ? 0 : group);
        W32(group + 0x10, Player());
        std::memcpy(HostPtr(group), HostPtr(Player() + kPlayerFeet), 16);
        G<float>(group) += 1.0f;
        std::memcpy(HostPtr(group + 0x30), HostPtr(Player() + kPlayerFeet), 16);
        kernel::CallGuest(*g_ctx, 0x1A0050, {record, out});
        char result[128];
        std::snprintf(result, sizeof result, "position=%.5f,%.5f,%.5f anchor=%08X group=%08X",
                      double(G<float>(out)), double(G<float>(out + 4)), double(G<float>(out + 8)),
                      R32(record + 0x10), R32(record + 0x30));
        return result;
    }
    if (c == "objectives" || c == "objective") {
        uint32_t world = R32(kWorld), mgr = R32(kLogic);
        if (!world || !mgr) return "error no world";
        uint32_t rows = R32(world + 0x930), count = std::min(R32(world + 0x934), 4096u);
        std::string result;
        char row[192];
        for (uint32_t list = 0; list < 32; list++) {
            uint32_t array = R32(mgr + 0x48 + list * 4);
            // The actor/action arrays 16/17 and 22/23 exchange count slots.
            uint32_t index = list == 16 || list == 17 ? list + 6 : list == 22 || list == 23 ? list - 6 : list;
            uint32_t n = std::min(uint32_t(G<uint16_t>(mgr + index * 2)), 4096u);
            for (uint32_t i = 0; array && i < n; i++) {
                uint32_t action = R32(array + i * 4);
                if (!action || R32(action) != 0x28EB2C) continue;
                uint32_t data = R32(action + 0x20);
                if (!data || G<uint8_t>(data + 12) != 1) continue;
                for (uint32_t j = 0; rows && j < count; j++) {
                    uint32_t objective = rows + j * 12, def = R32(objective);
                    if (!def || R32(def) != R32(data) || R32(def + 4) != R32(data + 4)) continue;
                    uint8_t flags = G<uint8_t>(def + 0x15);
                    if (!(flags & 0x3C)) continue;
                    char id[20];
                    std::snprintf(id, sizeof id, "%08X%08X", R32(action + 12), R32(action + 8));
                    if (c == "objective" && a.size() == 2 && strcasecmp(id, a[1].c_str()) == 0) {
                        static constexpr hle::Map kAction = hle::Make({hle::ecx, hle::stack});
                        hle::Call(*g_ctx, 0x1C2290, kAction, {action, Player()});
                        return "asked " + std::string(id);
                    }
                    std::snprintf(row, sizeof row, "%s flags=%u progress=%u state=%u target=%u\n", id, flags,
                                  R32(objective + 8) == 3 ? G<uint8_t>(def + 0x14) : R32(objective + 4) - 1,
                                  R32(objective + 8), G<uint8_t>(def + 0x14));
                    result += row;
                }
            }
        }
        if (c == "objective") return "error objective <secondary action id from objectives>";
        return result.empty() ? "none" : result;
    }
    if (c == "triggers") return Triggers(a.size() > 1 && (a[1] == "all" || a[1] == "units"), a.size() > 1 && a[1] == "units");
    if (c == "props") return Props(std::clamp(a.size() > 1 ? std::atoi(a[1].c_str()) : 12, 1, 60), a.size() > 2 && a[2] == "shot");
    if (c == "stand") {
        // stand <list.index | id hex> [frames]
        if (a.size() < 2) return "error stand <list.index|id> [frames]";
        uint32_t t = FindTrigger(a[1]);
        if (!t) return "error no such trigger";
        g_stand = {R32(t + 0x08), R32(t + 0x0C), std::clamp(a.size() > 2 ? std::atoi(a[2].c_str()) : 12, 1, 600)};
        char buf[64];
        std::snprintf(buf, sizeof buf, "standing in %08X%08X", R32(t + 0x0C), R32(t + 0x08));
        LOGR("ctl: %s", buf);
        return buf;
    }
    if (c == "trigger") {  // trigger <list.index | id hex>: its world to local (+0x70, rows), +0xA0, half sizes +0x130
        if (a.size() < 2) return "error trigger <list.index|id>";
        uint32_t t = FindTrigger(a[1]);
        if (!t) return "error no such trigger";
        std::string r = "armed=" + std::to_string(G<uint8_t>(t + 0x11C));
        char buf[64];
        for (uint32_t i = 0; i < 16; i++) {
            std::snprintf(buf, sizeof buf, " %.4f", double(G<float>(t + 0x70 + i * 4)));
            r += buf;
        }
        for (uint32_t i = 0; i < 3; i++) {
            std::snprintf(buf, sizeof buf, " h%.3f", double(G<float>(t + 0x130 + i * 4)));
            r += buf;
        }
        return r;
    }
    if (c == "sprint") {  // sprint 0|1: the sprint key held, as Shift is
        (void)a;  // (blackquest: no sprint key in this port)
        return "ok";
    }
    if (c == "page") return PageName();
    if (c == "clips") {
        // clips [depth] [level]: the page's clip tree: name type x,y scale frame; "clips set <address> <x> <y> <sx> <sy>"
        if (a.size() > 6 && a[1] == "set") {
            const uint32_t at = uint32_t(std::strtoul(a[2].c_str(), nullptr, 16));
            G<float>(at + flash::kClipX) = float(std::atof(a[3].c_str())), G<float>(at + flash::kClipY) = float(std::atof(a[4].c_str()));
            G<float>(at + flash::kClipScaleX) = float(std::atof(a[5].c_str())), G<float>(at + flash::kClipScaleY) = float(std::atof(a[6].c_str()));
            return "set";
        }
        const int deep = a.size() > 1 ? std::atoi(a[1].c_str()) : 4, level = a.size() > 2 ? std::atoi(a[2].c_str()) : flash::kMenuLevel;
        std::string out;
        auto walk = [&](auto&& self, uint32_t clip, int d) -> void {
            for (int n = 0; clip && n < 200 && out.size() < 60000; clip = R32(clip + flash::kClipNext), n++) {
                const uint32_t type = flash::Type(clip), data = R32(clip + flash::kClipData);
                const bool sprite = type == flash::kSprite && data && data != flash::kNoData;
                char row[260];
                std::snprintf(row, sizeof row, "%*s%s %08X t%u d%d at %.1f,%.1f s %.3f,%.3f f%d fl %08X char %08X%s%s\n", d * 2, "",
                              R32(clip + flash::kClipName) ? flash::Name(clip) : "-", clip, type, flash::Depth(clip), double(G<float>(clip + flash::kClipX)),
                              double(G<float>(clip + flash::kClipY)), double(G<float>(clip + flash::kClipScaleX)), double(G<float>(clip + flash::kClipScaleY)),
                              sprite ? int(R32(data + flash::kDataFrame)) : 0, R32(clip + flash::kClipFlags), sprite ? R32(data + flash::kDataCharacter) : data,
                              type == flash::kTextField && data ? " " : "", type == flash::kTextField && data ? flash::NameText(R32(data + flash::kFieldString)) : "");
                out += row;
                if (sprite && d < deep) self(self, flash::FirstChild(clip), d + 1);
            }
        };
        const uint32_t root = flash::Level(level);
        if (!root) return "none";
        walk(walk, flash::FirstChild(root), 0);
        return out;
    }
    if (c == "die") {  // the player killed: its controller's event 5 (0x1D54C0), as a fatal hit sends it
        uint32_t world = R32(kWorld);
        if (!world || R32(world + kWorldPlayer + 0x384)) return "not alive";
        G<float>(world + kWorldPlayer + 0x2F0) = 0;
        static constexpr hle::Map kEvent = hle::Make({hle::ecx, hle::stack, hle::stack, hle::stack, hle::stack});
        hle::Call(*g_ctx, 0x1D54C0, kEvent, {world + 0x520, 5, 0, 0, 0});
        return "died";
    }
    if (c == "watch") {  // watch [next]: the partner this copy shows while down
        if (a.size() > 1 && a[1] == "next") coop::life::WatchNext();
        if (a.size() > 2 && a[1] == "behind") coop::life::WatchBehind(float(std::atof(a[2].c_str())));
        return "watching " + std::to_string(coop::life::Watching());
    }
    if (c == "revive") return coop::life::Revive(*g_ctx, "asked") ? "revived" : "not down";
    if (c == "down") return coop::life::Down() ? (coop::life::HoldDeath() ? "down, held" : "down, last") : "alive";
    if (c == "rescue") {  // the players' "get me out of here", as F8 asks it
        coop::AskRescue();
        return "asked";
    }
    if (c == "flow") {  // the in-level state's request as the game makes it: fail (vf5, a death) or complete (vf6)
        uint32_t game = R32(0x2D45F0);
        if (!game || a.size() < 2 || (a[1] != "fail" && a[1] != "complete")) return "error flow fail|complete";
        static constexpr hle::Map kOne = hle::Make({hle::ecx, hle::stack});
        hle::Call(*g_ctx, a[1] == "fail" ? 0x1F45C0 : 0x1F45B0, kOne, {game + 0x20F78, 0});
        LOGR("ctl: flow %s", a[1].c_str());
        return "asked " + a[1];
    }
    if (c == "view") {  // view <yaw deg> <pitch deg> | off: the headset's look overridden (a headset on a desk)
        if (a.size() > 1 && a[1] == "off") return xr::SetDevView(false), "view off";
        if (a.size() < 3) return "error view <yaw> <pitch> | off";
        xr::SetDevView(true, float(std::atof(a[1].c_str())) * 0.0174533f, float(std::atof(a[2].c_str())) * 0.0174533f);
        return "view set";
    }
    if (c == "hands") {  // hands off | <right x y z pitch yaw roll> <left ...> [left grip [right grip [right trigger]]]: the controllers held there
        // (from the head, metres and degrees, local space: x right, y up, -z ahead; the partner's gun tests)
        if (a.size() < 13) return xr::SetDevHands(nullptr, nullptr), "hands off";
        float head[3] = {}, v[12];
        xr::Hand h[2] = {}, was[2];
        xr::Hands(was[0], was[1], head);
        for (int i = 0; i < 12; i++) v[i] = float(std::atof(a[size_t(i) + 1].c_str()));
        for (int side = 0; side < 2; side++) {
            const float* p = v + (side ? 0 : 6);
            xr::Hand& o = h[side];
            o.ok = o.aim_ok = o.trigger_touch = o.thumb_touch = true;
            for (int i = 0; i < 3; i++) o.pos[i] = head[i] + p[i];
            const float hp = p[3] * 0.00872665f, hy = p[4] * 0.00872665f, hr = p[5] * 0.00872665f;
            const float cp = std::cos(hp), sp = std::sin(hp), cy = std::cos(hy), sy = std::sin(hy), cr = std::cos(hr), sr = std::sin(hr);
            // Ry Rx Rz
            const float x = cy * sp, y = sy * cp, z = -sy * sp, w = cy * cp;
            o.aim[0] = x * cr + y * sr, o.aim[1] = y * cr - x * sr, o.aim[2] = z * cr + w * sr, o.aim[3] = w * cr - z * sr;
        }
        h[1].grip = a.size() > 14 ? float(std::atof(a[14].c_str())) : 1;
        h[1].trigger = a.size() > 15 ? float(std::atof(a[15].c_str())) : 0;
        h[0].grip = a.size() > 13 ? float(std::atof(a[13].c_str())) : 0;
        xr::SetDevHands(&h[0], &h[1]);
        return "hands set";
    }
    if (c == "muzzle") {  // the silencer's end of the barrel, from the head (as hands), and the barrel's way
        float w[3], m[3], head[3] = {};
        xr::Hand h[2];
        xr::Hands(h[0], h[1], head);
        if (!::game::VrBarrelEnd(m, w)) return "none";
        char t[160];
        std::snprintf(t, sizeof t, "at=%.4f,%.4f,%.4f way=%.4f,%.4f,%.4f fore=%.1f", double(m[0] - head[0]), double(m[1] - head[1]), double(m[2] - head[2]),
                      double(w[0]), double(w[1]), double(w[2]), double(::game::VrLeftFore() * 100));
        return t;
    }
    if (c == "elbows") {  // elbows off | <right elbow x y z> <right shoulder> <left elbow> <left shoulder>: a tracked body's (as hands)
        if (a.size() < 13) return xr::DevElbows(nullptr), "elbows off";
        float head[3] = {}, v[12];
        xr::Hand was[2];
        xr::Hands(was[0], was[1], head);
        for (int i = 0; i < 12; i++) v[(i + 6) % 12] = head[i % 3] + float(std::atof(a[size_t(i) + 1].c_str()));
        xr::DevElbows(v);
        return "elbows set";
    }
    if (c == "echohold" && a.size() == 2) return coop::EchoHold(a[1] == "1"), "ok";  // the echo kept as it last was
    if (c == "gunstate") return ::game::VrDevGunTrue(*g_ctx) + ::game::DevPartnerGun();  // the real gun, the partner's as drawn
    if (c == "fire") {  // fire <trigger id hex>: armed and fired as if stood in
        if (a.size() < 2) return "error fire <id>";
        return FireTrigger(*g_ctx, std::strtoull(a[1].c_str(), nullptr, 16)) ? "fired" : "not fired";
    }
    if (c == "light" && a.size() >= 4) {  // light <x> <y> <z> [radius]: an explosion's light alone there (vr_lights.cpp)
        const float at[3] = {float(std::atof(a[1].c_str())), float(std::atof(a[2].c_str())), float(std::atof(a[3].c_str()))};
        ::game::TestExplosionLight(at, a.size() > 4 ? float(std::atof(a[4].c_str())) : 6.0f);
        return "lit";
    }
    if (c == "lighting" && a.size() == 2) {  // lighting <0|1>: VR GRAPHICS' LIGHTING, not saved (the same view, both ways)
        ::game::Opt().vr_lighting = a[1] != "0";
        return "ok";
    }
    if (c == "recoil" && a.size() == 2) return (::game::Opt().no_recoil = a[1] == "0") ? "off" : "on";  // recoil <0|1>, not saved
    if (c == "steady") {  // steady [level [tremble, degrees]]: STEADY GUNS, not saved; the right hand's jitter since last asked
        if (a.size() > 1) ::game::Opt().vr_steady = uint32_t(std::atoi(a[1].c_str()));
        return xr::SteadyReport(a.size() > 2 ? float(std::atof(a[2].c_str())) : 0.0f);
    }
    if (c == "shake" && a.size() == 2) return (::game::Opt().vr_screen_shake = a[1] == "1") ? "on" : "off";  // shake <0|1>, not saved
    if (c == "aa" && a.size() == 2) {  // aa <n>: ANTI-ALIASING's number (options.h), not saved
        ::game::Opt().anti_aliasing = uint32_t(std::atoi(a[1].c_str()));
        return "ok";
    }
    if ((c == "flash" || c == "lighthold") && a.size() >= 4) {  // flash <x> <y> <z> [s] / lighthold <x> <y> <z> [s]: a muzzle
        // flash's light, or an explosion's, held at its brightest (tests)
        const float at[3] = {float(std::atof(a[1].c_str())), float(std::atof(a[2].c_str())), float(std::atof(a[3].c_str()))};
        const float s = a.size() > 4 ? float(std::atof(a[4].c_str())) : 5.0f;
        if (c == "flash") ::game::TestMuzzleFlash(at, s);
        else ::game::TestExplosionHold(at, 6.0f, s);
        return "lit";
    }
    if (c == "menuvideos" && a.size() == 2) return (::game::Opt().menu_videos = a[1] == "1") ? "on" : "off";  // (tests)
    if (c == "breakprop" && a.size() == 2 && a[1].size() == 16)  // breakprop <id hex>
        return coop::world::BreakProp(*g_ctx, uint32_t(std::stoul(a[1].substr(0, 8), nullptr, 16)),
                                      uint32_t(std::stoul(a[1].substr(8), nullptr, 16))) ? "broken" : "not broken";
    if (c == "rangeobjects") return range::DevCommand(*g_ctx, a.data() + 1, int(a.size()) - 1);  // (range_objects.cpp)
    if (c == "explode") {  // explode <x> <y> <z>: the level's own blast there
        if (a.size() < 4) return "error explode <x> <y> <z>";
        const float at[3] = {float(std::atof(a[1].c_str())), float(std::atof(a[2].c_str())), float(std::atof(a[3].c_str()))};
        return Explode(*g_ctx, at) ? "boom" : "no blast in this level";
    }
    if (c == "onslaught") {  // onslaught spawn | kill [head|melee] | end win|fail | score (blackquest: the score's tests)
        return onslaught::DevCommand(*g_ctx, a.size() > 1 ? a[1] : "score", a.size() > 2 ? a[2] : "");
    }
    if (c == "mission") {
        if (a.size() != 3) return "error mission <level> <difficulty 0..3>";
        return coop::LoadMission(*g_ctx, std::atoi(a[1].c_str()), std::atoi(a[2].c_str()))
                   ? "asked mission" : "error mission invalid or game transitioning";
    }
    if (c == "level") {  // the next level load is of that level, from its first unit (as the mission select, 0x11B9DC)
        if (a.size() < 2) return "error level <n>";
        g_next_level = std::clamp(std::atoi(a[1].c_str()), 0, 15);
        return "next load: level " + std::to_string(g_next_level);
    }
    if (c == "log") {
        LOGR("ctl: %s", line.c_str());
        return "ok";
    }
    if (c == "hint" && a.size() > 1) {  // hint <n>: the game's own hint n, as it sets one (0x12C110)
        X86Context was = *g_ctx;  // (the game goes on with its own registers)
        static const uint32_t colour = mem::AllocSystem(16, 16);
        for (int i = 0; i < 4; i++) G<float>(colour + uint32_t(i) * 4) = 1;
        g_ctx->eax = colour;
        kernel::CallGuest(*g_ctx, 0x12C110, {uint32_t(std::atoi(a[1].c_str()))});
        *g_ctx = was;
        return "ok";
    }
    if (c == "peek" || c == "peekf") {
        // peek <address> [dwords]: hex, a guest address; @player and @world stand for those objects
        if (a.size() < 2) return "error " + c + " <address|@player+off|@world+off> [count]";
        uint32_t at = Address(a[1]);
        int n = std::clamp(a.size() > 2 ? std::atoi(a[2].c_str()) : 4, 1, 64);
        if (!at || !mem::IsCommitted(at) || !mem::IsCommitted(at + uint32_t(n) * 4 - 1)) return "error not mapped";
        std::string s;
        char buf[64];
        for (int i = 0; i < n; i++) {
            if (c == "peek") std::snprintf(buf, sizeof buf, "%08X ", R32(at + uint32_t(i) * 4));
            else std::snprintf(buf, sizeof buf, "%.9g ", double(G<float>(at + uint32_t(i) * 4)));
            s += buf;
        }
        return s;
    }
    if (c == "pokef") {
        if (a.size() < 3) return "error pokef <address> <float>...";
        uint32_t at = Address(a[1]);
        if (!at || !mem::IsCommitted(at) || !mem::IsCommitted(at + uint32_t(a.size() - 2) * 4 - 1)) return "error not mapped";
        for (size_t i = 2; i < a.size(); i++) G<float>(at + uint32_t(i - 2) * 4) = float(std::atof(a[i].c_str()));
        LOGR("ctl: %s", line.c_str());
        return "ok";
    }
    if (c == "pad" || c == "hold") {
        if (a.size() < 2) return "error pad <names> [ms]";
        Injected next;
        if (!AddButtons(a[1], next.buttons, next.analog)) return "error unknown button in " + a[1];
        int ms = a.size() > 2 ? std::atoi(a[2].c_str()) : 150;
        std::lock_guard<std::mutex> lock(g_pad_lock);
        g_pad.buttons = next.buttons;
        std::memcpy(g_pad.analog, next.analog, sizeof g_pad.analog);
        g_pad.held = c == "hold";
        g_pad.buttons_until = now + uint64_t(std::max(ms, 1));
        return "ok";
    }
    if (c == "stick") {
        if (a.size() < 5) return "error stick <lx> <ly> <rx> <ry> [ms]";
        int ms = a.size() > 5 ? std::atoi(a[5].c_str()) : 500;
        std::lock_guard<std::mutex> lock(g_pad_lock);
        g_pad.lx = Axis(a[1]), g_pad.ly = Axis(a[2]), g_pad.rx = Axis(a[3]), g_pad.ry = Axis(a[4]);
        g_pad.sticks_until = now + uint64_t(std::max(ms, 1));
        return "ok";
    }
    if (c == "release") {
        std::lock_guard<std::mutex> lock(g_pad_lock);
        g_pad = {};
        g_aim.on = false;
        return "ok";
    }
    uint32_t world = R32(kWorld);
    if (c == "yaw" || c == "pitch" || c == "turn") {
        if (!world) return "error no world";
        if (a.size() < 2) return "error " + c + " <degrees>";
        float v = float(std::atof(a[1].c_str()));
        uint32_t ctl = world + kWorldController;
        if (c == "yaw") G<float>(ctl + kControllerYaw) = v;
        else if (c == "pitch") G<float>(ctl + kControllerPitch) = v;
        else G<float>(ctl + kControllerYaw) += v;
        return "ok";
    }
    if (c == "spasstock" && a.size() == 2) {  // spasstock open|fold: the SPAS's stock set (vr_spas.cpp, tests)
        ::game::VrSpasDevSet(a[1] == "open");
        return "ok";
    }
    if (c == "update") {  // update: the in-headset update's UPDATE NOW (pcvr: tests in the simulator)
        if (!host::CanUpdateHere()) return "error no update here (no newer release, or not beside the Builder)";
        host::StartUpdate();
        return "updating";
    }
    if (c == "swap") return weapons::DevSwap() ? "ok" : "error no level";  // swap: the other gun out, as the d-pad asks (tests)
    if (c == "swing" && a.size() == 2) {  // swing <0 left | 1 right>: a melee swing, as vr_body.cpp's gesture asks for one
        game::VrDevSwing(std::atoi(a[1].c_str()) != 0);
        return "ok";
    }
    if (c == "offhand" && a.size() == 2) {  // offhand <n>: dev_reload's off hand taken over (vr_reload.cpp), 0 given back
        ::game::VrDevOffhand(std::atoi(a[1].c_str()));
        return "ok";
    }
    if (c == "cylinder") {  // cylinder [out|load|shut]: the magnum's worked without hands; always its rounds and state
        if (a.size() > 1) ::game::VrDevCylinder(a[1] == "out" ? 1 : a[1] == "load" ? 2 : 3);
        return ::game::VrDevRounds();
    }
    if (c == "give") {  // give <CODE>: that gun into the inventory, as Onslaught's prize (blackquest tests: the AK mirror)
        if (a.size() < 2) return "error give <CODE>";
        return weapons::GiveCode(*g_ctx, a[1]) ? "given " + a[1] : "error not given";
    }
    if (c == "range") return range::Command(*g_ctx, a.size() > 1 ? a[1] : "state");  // range [reset]: the shooting range's state
    if (c == "guestmem") {  // the game's 64 MB: how many blocks of 1 MB it could still have
        std::vector<uint32_t> got;
        for (uint32_t va; got.size() < 64 && (va = mem::AllocContiguous(1u << 20, 0, 0xFFFFFFFF, 0x1000));) got.push_back(va);
        for (uint32_t va : got) mem::FreeContiguous(va);
        return std::to_string(got.size()) + " MB free";
    }
    if (c == "droppickup") {  // droppickup <CODE>: that gun dropped as a pickup ahead (its world model)
        if (a.size() < 2) return "error droppickup <CODE>";
        return ::DevDropPickup(*g_ctx, a[1]);
    }
    if (c == "devgrab") {  // devgrab <0|1> <grip 0|1>: that hand held at the nearest weapon lying there; devgrab off
        if (a.size() < 3) {
            xr::SetDevHands(nullptr, nullptr);
            return "off";
        }
        const uint32_t pm = R32(0x2D0D64);
        float eye[3], fwd[3], floor_y, best = 1e9f, at[3] = {};
        if (!pm || !game::VrPlayerWorld(eye, fwd, &floor_y)) return "error no world";
        std::string all;
        for (uint32_t i = 0; i < 64; i++) {
            const uint32_t r = pm + i * 0x160;
            if (!*static_cast<const uint8_t*>(HostPtr(pm + 0x5804 + i))) continue;
            float q[3];
            std::memcpy(q, HostPtr(r + 0xA0), 12);
            const float d = std::hypot(std::hypot(q[0] - eye[0], q[1] - eye[1]), q[2] - eye[2]);
            if (d < 6) all += " " + std::to_string(i) + ":kind" + std::to_string(R32(r + 0x140)) + "," + std::to_string(d);
            if (d < best) best = d, std::memcpy(at, q, 12);
        }
        xr::Hand h[2]{};
        for (auto& x : h) x.ok = x.aim_ok = true, x.aim[3] = 1, x.pos[1] = -0.3f, x.pos[2] = -0.3f;
        const int k = a[1] == "0" ? 0 : 1;
        at[1] += 0.1f;
        if (!game::VrWorldToLocal(at, h[k].pos)) return "error no camera";
        h[k].grip = a[2] == "1" ? 1.0f : 0.0f;
        xr::SetDevHands(&h[0], &h[1]);
        return "hand " + a[1] + " at " + std::to_string(best) + all + " near " + std::to_string(game::VrPickupNear(k)) + " held " + weapons::HeldCode();
    }
    if (c == "rocket") {
        // the player's RPG round from the eye along the view, as the RPG's fire does (0x1E878F): the game's own rocket
        if (!world) return "error no world";
        uint32_t armoury = R32(0x2D12D0), table = armoury ? R32(armoury) : 0;
        uint32_t entry = table ? R32(table + 4) + 6 * 32 : 0;  // type 6, BG1_RPG
        uint32_t fx = entry ? R32(entry + 0x10) : 0;
        if (!fx || !R32(0x2D1998)) return "error no rocket here";
        float speed = a.size() > 1 ? float(std::atof(a[1].c_str())) : 40.0f;
        static uint32_t matrix = 0, vel = 0;
        if (!matrix) matrix = mem::AllocSystem(64, 16), vel = mem::AllocSystem(16, 16);
        uint32_t p = Player();
        float m[16];
        std::memcpy(m, HostPtr(p + 0xD0), 64);  // right, up, forward, the eye
        for (int i = 0; i < 3; i++) m[12 + i] += m[8 + i] * 1.0f;
        m[15] = 1;
        float v[4] = {m[8] * speed, m[9] * speed, m[10] * speed, 0};
        std::memcpy(HostPtr(matrix), m, 64);
        std::memcpy(HostPtr(vel), v, 16);
        static constexpr hle::Map kRocket =
            hle::Make({hle::ecx, hle::edi, hle::stack, hle::stack, hle::stack, hle::stack});
        hle::Call(*g_ctx, 0x1E35F0, kRocket, {R32(0x2D1998), 3, matrix, vel, R32(fx + 0x08), R32(fx + 0x0C)});
        LOGR("ctl: rocket fired");
        return "rocket fired";
    }
    if (c == "teleport") {
        if (!world) return "error no world";
        float to[3];
        if (a.size() >= 2 && a[1] == "partner") {
            if (!coop::PartnerFeet(to)) return "error no partner in this level";
            // a step behind the partner along its view, not into its body
            float back = 1.5f;
            const float* fwd = coop::PartnerForward();
            float len = std::sqrt(fwd[0] * fwd[0] + fwd[2] * fwd[2]);
            if (len > 0.01f) to[0] -= fwd[0] / len * back, to[2] -= fwd[2] / len * back;
        } else if (a.size() >= 4) {
            for (int i = 0; i < 3; i++) to[i] = float(std::atof(a[1 + i].c_str()));
        } else {
            return "error teleport <x> <y> <z> | teleport partner";
        }
        Teleport(to, a.size() >= 5 && a[4] == "walk");
        char buf[96];
        std::snprintf(buf, sizeof buf, "teleported to %.2f,%.2f,%.2f", double(to[0]), double(to[1]), double(to[2]));
        LOGR("ctl: %s", buf);
        return buf;
    }
    if (c == "aim") {
        if (!world) return "error no world";
        if (a.size() >= 2 && a[1] == "off") {
            g_aim.on = false;
            return "ok";
        }
        Aim next;
        next.on = true;
        if (a.size() >= 2 && a[1] == "nearest") {
            float d = 0;
            if (!Nearest(next.target, &d)) return "error no living enemy";
            next.nearest = true;
            g_aim = next;
            char buf[96];
            std::snprintf(buf, sizeof buf, "aiming at %.1f,%.1f,%.1f d=%.1f", double(next.target[0]),
                          double(next.target[1]), double(next.target[2]), double(d));
            return buf;
        }
        if (a.size() < 4) return "error aim <x> <y> <z> | aim nearest";
        for (int i = 0; i < 3; i++) next.target[i] = float(std::atof(a[1 + i].c_str()));
        g_aim = next;
        return "aiming";
    }
    return "error unknown command " + c;
}

}  // namespace

void Init(uint16_t port) {
    if (!net::OpenControl(port)) return;
    g_enabled = true;
    LOGR("coop: control channel on 127.0.0.1:%u", port);
}

bool Enabled() { return g_enabled; }

void Poll(X86Context& ctx) {
    if (!g_enabled) return;
    g_ctx = &ctx;
    char in[512];
    net::Peer from;
    for (int i = 0, n; i < 16 && (n = net::ReceiveControl(from, in, sizeof in - 1)) >= 0; i++) {
        if (n == 0) continue;
        in[n] = 0;
        std::string reply = Run(in);
        constexpr size_t kReplyMax = 8000;  // loopback takes a datagram of 64 KB
        if (reply.size() > kReplyMax) reply = reply.substr(0, kReplyMax) + "\n...cut";
        net::SendControl(from, reply.data(), int(reply.size()));
    }
    AimStep();
}

void BeforeTriggers() {
    if (!g_enabled || g_stand.frames <= 0 || !R32(kWorld)) return;
    g_stand.frames--;
    char id[20];
    std::snprintf(id, sizeof id, "%08X%08X", g_stand.id_hi, g_stand.id_lo);
    uint32_t t = FindTrigger(id);
    if (!t) {
        g_stand.frames = 0;
        return;
    }
    float at[3];
    TriggerCentre(t, at);
    at[1] -= G<float>(R32(kWorld) + kWorldHeight) * 0.5f;  // the test lifts the body by half its height
    Teleport(at);
}

void LevelReset() {
    g_stand = {};
    g_aim.on = false;
}

bool Override(int port, input::Pad& pad) {
    if (!g_enabled) return false;
    pad = input::Pad{};
    if (port != 0) return true;  // the others unplugged
    pad.connected = true;
    uint64_t now = NowMs();
    std::lock_guard<std::mutex> lock(g_pad_lock);
    if (g_pad.held || now < g_pad.buttons_until) {
        pad.buttons = g_pad.buttons;
        std::memcpy(pad.analog, g_pad.analog, sizeof pad.analog);
    }
    if (now < g_pad.sticks_until) {
        pad.lx = g_pad.lx, pad.ly = g_pad.ly, pad.rx = g_pad.rx, pad.ry = g_pad.ry;
    }
    return true;
}

// blackquest: the headset's pad keeps its controllers; the channel's presses are added (the menus driven from the PC
// with the headset on a desk, user 2026-12-09: the menu pages' screenshots)
void Merge(input::Pad& pad) {
    if (!g_enabled) return;
    uint64_t now = NowMs();
    std::lock_guard<std::mutex> lock(g_pad_lock);
    if (g_pad.held || now < g_pad.buttons_until) {
        pad.buttons |= g_pad.buttons;
        for (int k = 0; k < 8; k++) pad.analog[k] = std::max(pad.analog[k], g_pad.analog[k]);
    }
    if (now < g_pad.sticks_until) pad.lx = g_pad.lx, pad.ly = g_pad.ly, pad.rx = g_pad.rx, pad.ry = g_pad.ry;
}

// (blackquest) FireTrigger and Explode: coop_control.h
uint32_t TriggerById(uint64_t id) {
    char key[20];
    std::snprintf(key, sizeof key, "%016llX", (unsigned long long)id);
    return FindTrigger(key);
}

bool FireTrigger(X86Context& ctx, uint64_t id) {
    const uint32_t t = TriggerById(id), world = R32(kWorld);
    if (!t || !world || !Player()) return false;
    static uint32_t pos = 0, saved = 0;
    if (!pos) pos = mem::AllocSystem(16, 16), saved = mem::AllocSystem(16, 16);
    float at[4];
    TriggerCentre(t, at);
    at[1] -= G<float>(world + kWorldHeight) * 0.5f;  // (the test lifts the body by half its height)
    at[3] = G<float>(Player() + 0xA0 + 12);
    const uint32_t last = world + kWorldLastPos;
    std::memcpy(HostPtr(saved), HostPtr(last), 16);
    std::memcpy(HostPtr(pos), at, 16);
    std::memcpy(HostPtr(last), at, 16);
    G<uint8_t>(t + 0x11C) = 1;
    static constexpr hle::Map kTestMap = hle::Make({hle::ecx, hle::stack, hle::stack});
    const bool fired = hle::Call(ctx, R32(R32(t) + 0x48), kTestMap, {t, pos, Player()}) & 0xFF;
    std::memcpy(HostPtr(last), HostPtr(saved), 16);
    LOGR("ctl: trigger %016llX fired %d at %.1f %.1f %.1f", (unsigned long long)id, fired ? 1 : 0, double(at[0]),
         double(at[1]), double(at[2]));
    return fired;
}

bool Explode(X86Context& ctx, const float* at) {
    // a template: the first explosion output (vtable 0x28EFE0) of the level's triggers
    static uint32_t copy = 0;
    uint32_t tmpl = 0;
    const uint32_t mgr = R32(kLogic);
    for (uint32_t list = 0; mgr && list < 2 && !tmpl; list++) {
        const uint32_t n = G<uint16_t>(mgr + list * 2), triggers = R32(mgr + 0x48 + list * 4);
        for (uint32_t i = 0; triggers && i < n && !tmpl; i++) {
            const uint32_t t = R32(triggers + i * 4), outs = t ? R32(t + 0x10) : 0, k = t ? G<uint8_t>(t + 0x14) : 0;
            for (uint32_t j = 0; outs && j < k; j++)
                if (const uint32_t o = R32(outs + j * 4); o && R32(o) == 0x28EFE0) {
                    tmpl = o;
                    break;
                }
        }
    }
    if (!tmpl) return false;
    if (!copy) copy = mem::AllocSystem(0x100, 16);
    std::memcpy(HostPtr(copy), HostPtr(tmpl), 0x100);
    std::memcpy(HostPtr(copy + 0x60), at, 12);
    G<uint8_t>(copy + 0x1C) = 0;
    static constexpr hle::Map kRun = hle::Make({hle::ecx, hle::stack});
    hle::Call(ctx, 0x1E1790, kRun, {copy, 0});
    LOGR("ctl: a blast at %.1f %.1f %.1f (from %08X's)", double(at[0]), double(at[1]), double(at[2]), tmpl);
    return true;
}

}  // namespace coop::control

// The level loader (stdcall the world; ret 4) reads the level, its first unit and stage from the game (0x1EDD64):
// a test's "level" puts its own there first
X86_EXTERN_FUNC(__imp__sub_001EDC90);
X86_FUNC(sub_001EDC90) {
    using namespace coop::control;
    uint32_t game = R32(0x2D45F0);
    if (g_next_level >= 0 && game) {
        G<uint8_t>(game + 0x2020C) = uint8_t(g_next_level);
        G<uint8_t>(game + 0x2020D) = 1;
        G<uint8_t>(game + 0x2020E) = 1;
        LOGR("ctl: loading level %d", g_next_level);
        g_next_level = -1;
    }
    __imp__sub_001EDC90(ctx, base);
}
