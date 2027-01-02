// The shooting range (range.h): the rack of guns, the targets' layout and their score
#include "game/range.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#include "core/log.h"
#include "game/range_extra.h"
#include "game/range_objects.h"
#include "game/layout.h"
#include "game/range_props.h"

namespace game { void TestEvent(const std::string& name); }
namespace onslaught { void RangeHint(const std::string& text); }
namespace weapons {
// weapons.cpp: that gun laid out as a pickup at m (4x4, rows right up forward place); its record in the pickups, -1 none
int RackGun(X86Context& ctx, const std::string& code, const float* m, int keep = 1);
bool RackHolds(int rec, const float* m);  // still there and not taken: held to its place
uint64_t RackLoose();   // the guns lying about, a bit a pickup
void RackClear(int rec);
void RackReclaim(X86Context& ctx);      // the gone pickups' records made free again
void RackSpares();       // the gun in hand's magazine and spare rounds kept in bounds
std::vector<std::string> RackCodes();     // the level's table of guns
}  // namespace weapons

namespace range {
namespace {
using kernel::HostPtr;
using kernel::R32;

// where it is: the firing line's middle, facing down range (yaw 0 +z, 90 +x)
struct Place {
    int level, section;
    float feet[3], yaw;
    float rack[3], rack_yaw;  // the rack's middle on the floor, the way the player faces at it
};
// veblensk city street, where the level starts, up the road (NOTES 2026-12-24 "The shooting range": the clear lines from
// here, between the steel hedgehogs). The gun wall 2.5 m to the left, a step back: no line crosses it
constexpr float kFloor = -3.698f, kLineX = -68.7f, kLineZ = 11.0f;
Place g_place = {0, 1, {kLineX, kFloor, kLineZ}, 0, {kLineX + 2.42f, kFloor, 9.0f}, 90};
// ahead of the line and to its right, metres; the plates placed so none hides another from it
const std::vector<ObjPlace>& Targets() {
    static const std::vector<ObjPlace> t = [] {
        std::vector<ObjPlace> v;
        auto put = [&](ObjKind k, float ahead, float right, float up = 0, float yaw = 180) {
            v.push_back({k, {kLineX - right, kFloor + up, kLineZ + ahead}, yaw});
        };
        v.push_back({ObjKind::Board, {kLineX + 2.5f, kFloor, 9.0f}, 270});
        for (const Wall& w : kWalls) v.push_back({ObjKind::Wall, {w.x, w.y, w.z}, w.yaw});
        // bottles and the game's paint tins on two benches
        for (float mid : {0.0f, -1.95f}) {
            put(ObjKind::Bench, 5, mid);
            for (int i = 0; i < 6; i++) put(i % 2 ? ObjKind::Can : ObjKind::Bottle, 5, mid - 0.75f + 0.3f * float(i), 0.95f);
        }
        put(ObjKind::Pane, 10, -1.5f);
        put(ObjKind::SteelSmall, 10, -0.2f);
        put(ObjKind::Steel, 10, 0.75f);
        put(ObjKind::Steel, 15, -1.4f);
        put(ObjKind::SteelSmall, 15, 0);
        put(ObjKind::Pane, 15, 1.5f);
        put(ObjKind::Steel, 20, -1.0f);
        put(ObjKind::Steel, 25, -2.9f);
        put(ObjKind::Steel, 25, 1.0f);
        put(ObjKind::Steel, 30, -2.2f);
        put(ObjKind::Steel, 50, 1.0f, 0.012f);
        return v;
    }();
    return t;
}

// the rack: three guns a column, top to bottom; the places past the M249 and by the launcher empty, the two reach into them
constexpr const char* kRack[] = {"PST", "GK1", "MGN", "SM3", "MP1", "P90", "AK1", "M16", "ASR", "SMG", "HVY", "RM1", "", "", "SHG", "RPG", "SNR", "GRL"};
constexpr int kRackCount = int(std::size(kRack));
constexpr int kRackRows = 3;
constexpr float kRackAcross = 0.95f, kRackUp = 0.42f, kRackLow = 0.65f;
constexpr double kRestock = 2.5;  // s before a taken gun is back on it

struct Slot {
    int rec = -1;
    double gone_at = -100;
    int refused = 0;
    float m[16];
};
Slot g_slots[kRackCount];

std::atomic<bool> g_asked{false}, g_active{false};
bool g_down = false;       // something was hit since all stood
double g_hit_at = 0;
// the score
std::atomic<int> g_shots{0}, g_on{0}, g_heads{0}, g_farthest{0};
double g_shot_at = -100;
bool g_shot_counted = true;  // the last shot has its hit (a shell's pellets: one)

double Now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void LayRack(X86Context& ctx, bool first) {
    const float a = g_place.rack_yaw * 0.0174533f, fx = std::sin(a), fz = std::cos(a);  // the player's way at the rack
    const float rx = fz, rz = -fx;                                                      // to the player's right
    const double now = Now();
    const int columns = (kRackCount + kRackRows - 1) / kRackRows;
    for (int i = 0; i < kRackCount; i++) {
        Slot& s = g_slots[i];
        if (first) {
            const float along = (float(i / kRackRows) - float(columns - 1) * 0.5f) * kRackAcross + (std::strcmp(kRack[i], "HVY") ? 0 : 0.24f);
            const float up = kRackLow + float(kRackRows - 1 - i % kRackRows) * kRackUp;
            // (side on, the muzzle to the player's right)
            const float m[16] = {-fx, 0, -fz, 0, 0, 1, 0, 0, rx, 0, rz, 0,
                                 g_place.rack[0] + rx * along, g_place.rack[1] + up, g_place.rack[2] + rz * along, 1};
            std::memcpy(s.m, m, sizeof m);
            s.rec = -1, s.gone_at = -100, s.refused = 0;
        }
        if (!*kRack[i]) continue;
        if (s.rec >= 0) {
            if (weapons::RackHolds(s.rec, s.m)) continue;
            s.rec = -1, s.gone_at = now;
            if (!first) LOGR("range: the %s off the rack", kRack[i]);
        }
        if (now - s.gone_at < (s.refused >= 3 ? 20 : kRestock)) continue;
        s.rec = weapons::RackGun(ctx, kRack[i], s.m);
        s.gone_at = now;
        s.refused = s.rec < 0 ? s.refused + 1 : 0;
    }
}
// a gun left on the floor by a swap goes after a while (64 pickups in all: the rack must find room)
uint64_t g_first = 0;       // those of the level's own
double g_loose_at[64] = {};
void Sweep(X86Context& ctx) {
    static double last = 0;
    const double now = Now();
    if (now - last < 1) return;
    last = now;
    weapons::RackReclaim(ctx);
    uint64_t loose = weapons::RackLoose() & ~g_first;
    for (const Slot& s : g_slots) if (s.rec >= 0) loose &= ~(uint64_t(1) << s.rec);
    for (int i = 0; i < 64; i++) {
        if (!(loose >> i & 1)) g_loose_at[i] = 0;
        else if (g_loose_at[i] == 0) g_loose_at[i] = now;
        else if (now - g_loose_at[i] > 15) weapons::RackClear(i), g_loose_at[i] = 0, LOGR("range: a gun left on the floor put away (pickup %d)", i);
    }
}
}  // namespace

int Level() { return g_place.level; }
int Section() { return g_place.section; }
bool Feet(float* feet, float& yaw) {
    std::memcpy(feet, g_place.feet, 12), yaw = g_place.yaw;
    return feet[0] != 0 || feet[2] != 0;
}
bool Asked() { return g_asked; }
void Ask(bool on) {
    if (g_asked.exchange(on) != on) LOGR("range: %s", on ? "asked for the next load" : "off");
}
bool Active() { return g_active; }

void Begin(X86Context& ctx, const float* feet, float yaw) {
    if (g_place.rack[0] == 0 && g_place.rack[2] == 0) {
        // (none set: ahead of where the level put the player)
        const float a = yaw * 0.0174533f;
        g_place.rack[0] = feet[0] + std::sin(a) * 1.6f, g_place.rack[1] = feet[1], g_place.rack[2] = feet[2] + std::cos(a) * 1.6f;
        g_place.rack_yaw = yaw;
    }
    g_shots = g_on = g_heads = g_farthest = 0;
    g_down = false, g_shot_counted = true;
    std::string all;
    for (const std::string& c : weapons::RackCodes()) all += " " + c;
    LOGR("range: open on level %d; the level's guns:%s", g_place.level, all.c_str());
    g_first = weapons::RackLoose();
    std::fill(std::begin(g_loose_at), std::end(g_loose_at), 0.0);
    LayRack(ctx, true);
    LoadWood();
    ObjectsStart(Targets().data(), int(Targets().size()));
    PropsStart(ctx);
    g_active = true;
    onslaught::RangeHint("SHOOTING RANGE  -  TAKE ANY GUN FROM THE RACK");
    game::TestEvent("range_open");
}

// the player kept this side of the benches (user 2026-12-25: walked through them, then couldn't come back: the concrete wall
// over them stops only those coming the other way), out of them, the gun wall and the walls each side
void KeepIn() {
    const uint32_t world = R32(layout::kWorld);
    if (!world) return;
    float* feet = &kernel::G<float>(world + layout::kWorldPlayer + 0xA0);
    if (std::fabs(feet[0] - kLineX) > 14 || feet[2] < kLineZ - 12 || feet[2] > kLineZ + 90) return;
    float at[3] = {feet[0], feet[1], feet[2]};
    bool moved = KeepOut(at);
    if (const float line = kLineZ + 5 - 0.6f; at[2] > line) at[2] = line, moved = true;
    if (!moved) return;
    float* last = &kernel::G<float>(world + 0x1C0);
    for (int i = 0; i < 3; i += 2) feet[i] = last[i] = at[i];
}

void Tick(X86Context& ctx) {
    if (!g_active) return;
    KeepIn();
    static double last = 0;
    const double now = Now();
    const float dt = float(std::clamp(now - last, 0.0, 0.05));
    last = now;
    LayRack(ctx, false);
    weapons::RackSpares();
    Sweep(ctx);
    ObjectsTick(ctx, dt);
    ObjHit hits[16];
    const int n = ObjectsTakeHits(hits, 16);
    for (int i = 0; i < n; i++) {
        const ObjHit& h = hits[i];
        g_down = true, g_hit_at = now;
        if (h.head) g_heads++;
        g_farthest = std::max(g_farthest.load(), int(h.distance + 0.5f));
        if (!g_shot_counted) g_shot_counted = true, g_on++;
        game::TestEvent(h.kind == ObjKind::Steel || h.kind == ObjKind::SteelSmall ? "range_steel" : "range_break");
    }
    // a car, drum or crate shot at (or set off by the last one: the same shot's)
    if (PropsTick(ctx, now, g_shot_at) && !g_shot_counted && now - g_shot_at < 0.5) g_shot_counted = true, g_on++;
    // the bottles, cans and panes back once the shooting stops
    if (g_down && now - g_hit_at > 8 && now - g_shot_at > 4) g_down = false, ObjectsReset(), LOGR("range: all stood up again");
}

void End() {
    if (!g_active.exchange(false)) return;
    ObjectsStop();
    PropsStop();
    for (Slot& s : g_slots) s.rec = -1;  // (the level's pickups go with it)
    LOGR("range: closed: %d shots, %d on target, %d heads, farthest %d m", g_shots.load(), g_on.load(), g_heads.load(),
         g_farthest.load());
}

void OnShot() {
    if (!g_active) return;
    g_shots++, g_shot_at = Now(), g_shot_counted = false;
}

std::string Line() {
    char s[96];
    const int shots = g_shots, on = g_on;
    std::snprintf(s, sizeof s, "HITS %d/%d  %d%%   HEADS %d   FARTHEST %d M", on, shots, shots ? std::min(100, on * 100 / shots) : 0,
                  g_heads.load(), g_farthest.load());
    return s;
}

std::string Command(X86Context& ctx, const std::string& what) {
    if (what == "reset") return ObjectsReset(), PropsReset(ctx), "reset";
    if (what == "props") return PropsState();
    if (what == "empty") {  // (tests) every gun off the rack, as if taken
        for (const Slot& s : g_slots) if (s.rec >= 0) weapons::RackClear(s.rec);
        return "emptied";
    }
    std::string s = std::string(g_active ? "active " : "off ") + Line() + " rack";
    for (int i = 0; i < kRackCount; i++) if (*kRack[i]) s += " " + std::string(kRack[i]) + ":" + std::to_string(g_slots[i].rec);
    return s;
}
}  // namespace range
