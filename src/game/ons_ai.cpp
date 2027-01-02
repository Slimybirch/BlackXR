// Onslaught's own enemy brain (see ons_ai.h; the addresses: NOTES.md 2026-12-22). Tests' markers, each a part off:
// dev_ons_nosquad (stage 2), dev_ons_nokinds (3: the rifleman alone), dev_ons_nonades (4), dev_ons_nolearn.
// What one does: hunts toward the players till it sees one (a look with a reaction time, or hears a shot), runs to
// cover it can shoot from, waits down there, peeks (stands up, or steps out at the side), fires a few short bursts,
// goes back, reloads there, and after some peeks moves up to the next cover. No cover about: fights walking.
#include "game/ons_ai.h"
#include "game/onslaught.h"

#include <chrono>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <random>
#include <unordered_map>
#include <utility>
#include <vector>

#include "app/app.h"
#include "common/options.h"
#include "core/log.h"
#include "game/audible.h"
#include "game/coop.h"
#include "game/layout.h"
#include "game/coop_npcs.h"
#include "game/ragdoll.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

using namespace kernel;

namespace game { void TestEvent(const std::string& name); }  // vr_totest.cpp

namespace onslaught::ai {
namespace {

constexpr uint32_t kCharPos = 0xA0, kCharWeapon = 0x29C, kCharHealth = 0x2F0, kCharControl = 0x324, kCharState = 0x384;
constexpr uint32_t kCtlChar = 0x8C, kCtlYaw = 0x10, kCtlPitch = 0x1C, kCtlCrouch = 0x40, kCtlFire = 0x41;
constexpr uint32_t kBrain = 0xED0, kBrainEvents = 0x710, kMotor = 0x660, kMover = 0x820, kMoverState = 0x30;
// the motor's wants (0x1A0BA0 reads and clears them each frame)
constexpr uint32_t kAimDir = 0x20, kPitch = 0x4C, kAimYaw = 0x50, kBodyYaw = 0x54, kTorso = 0x68, kFire = 0x7D,
                   kReload = 0x7E, kFacing = 0x7F, kTorsoSet = 0x81, kBusy = 0x8C;
constexpr uint32_t kWeaponState = 0xD8, kWeaponBarrel = 0xF4;
constexpr float kDeg = 57.2957795f;

enum class St { Hunt, Fight, ToCover, Hide, Peek, Back, Push, Route, Advance, Wait, Dodge, Nest };
constexpr int kStates = 12;
constexpr const char* kStName[] = {"hunt", "fight", "to cover", "hide", "peek", "back", "push", "route", "advance", "wait", "dodge", "nest"};
// what one can decide on (Decide): peek and shoot from where it is; round to a side; up close; back to cover further
// off; still and silent with the gun on where the player will come; fire on at its place to keep it down
enum Plan { kHold, kFlank, kPush, kFallBack, kAmbush, kSuppress, kPlans };
constexpr const char* kPlanName[] = {"hold", "flank", "push", "back", "ambush", "press"};

// how good they are, by difficulty (stage 4 tunes it): the look's reaction in seconds, the aim's error once settled
// (times what's in Shoot), seconds down behind cover, rounds a burst, the peeks at one place before moving up
struct Skill { float react, error, hide_lo, hide_hi; int burst_lo, burst_hi, peeks; float nades; int movers; float edge; };  // (grenades: seconds between; on the move at once; the most they learn to be better)
constexpr Skill kSkill[4] = {
    {0.90f, 1.60f, 1.4f, 3.0f, 3, 4, 4, 16.0f, 1, 1.05f},
    {0.65f, 1.15f, 1.0f, 2.4f, 3, 5, 3, 11.0f, 1, 1.15f},
    {0.45f, 0.85f, 0.8f, 1.9f, 4, 6, 3, 8.0f, 2, 1.25f},
    {0.30f, 0.65f, 0.6f, 1.5f, 4, 7, 2, 6.0f, 3, 1.35f},
};

// each kind's way (onslaught.cpp's kKinds, in its order): the distance it likes, the furthest it fires from, times the
// skill's reaction, error and hiding, its burst (0: the skill's) and the pause after it, its plans' weights
struct Way {
    float ideal, range, react, error, hide;
    int burst_lo, burst_hi;
    float pause_lo, pause_hi;
    float plan[kPlans];
    bool perch, press;  // finds a place far off with a view; fires on at where it last saw a player
};
constexpr Way kWay[] = {
    {14, 80, 1.0f, 1.0f, 1.0f, 0, 0, 0.35f, 0.8f, {1, 1, 1, 1, 1, 1}, false, false},           // rifleman
    {6, 16, 0.9f, 1.3f, 0.7f, 1, 2, 0.5f, 0.9f, {0.1f, 1, 1.6f, 0.4f, 1.8f, 0}, false, false},          // shotgunner
    {38, 90, 1.6f, 0.3f, 1.5f, 1, 1, 2.4f, 3.6f, {1, 0, 0, 0.6f, 0.3f, 0}, true, false},            // sniper
    {27, 70, 1.2f, 1.7f, 0.7f, 12, 22, 0.8f, 1.6f, {1.4f, 0, 0, 0.3f, 0.2f, 1.8f}, false, true},           // machine gunner
    {26, 60, 1.8f, 0.8f, 1.6f, 1, 1, 5.0f, 7.0f, {1, 0, 0, 0.5f, 0.2f, 0}, true, false},             // rocketeer
    {10, 80, 0.8f, 0.95f, 0.7f, 0, 0, 0.3f, 0.6f, {0.3f, 2.6f, 0.6f, 0.6f, 1, 0.5f}, false, false},        // commando
    {5, 40, 1.0f, 1.3f, 1.0f, 2, 4, 0.5f, 1.0f, {0, 0, 1, 0, 0, 0}, false, false},             // riot shield
    {13, 80, 0.75f, 0.8f, 0.8f, 5, 9, 0.3f, 0.6f, {0.8f, 1.2f, 1.6f, 0.5f, 0.6f, 1}, false, true},         // elite
    {16, 80, 0.7f, 0.8f, 0.8f, 0, 0, 0.3f, 0.6f, {1, 1, 1, 0.4f, 1, 0.5f}, false, false},        // the shadow
};
enum { kRifle, kShotgun, kSniper, kGunner, kRocket, kCommando, kShield, kElite, kShadow };
Way g_shadow = kWay[kShadow];  // the shadow's: made from what's known of the player (Mirror)

struct Spot { float at[3], peek[3]; bool half; float score; };
struct Mind {
    uint64_t name = 0;
    int kind = 0;
    St st = St::Hunt;
    float since = 0;            // in this state from
    // senses
    float look_at = 0, aware = 0, seen_at = -100, heard_at = -100, hit_at = -100, hp = 0;
    bool los_was = false;
    bool los = false;           // a line to its target at the last look
    uint32_t target = 0;
    float eye[3] = {}, known[3] = {}, vel[3] = {};
    float known_at = -100;
    // moving
    float goal[3] = {}, goal_at = -100, last[3] = {}, moved_at = 0;
    bool moving = false;
    int refused = 0;
    float way[3] = {}, way_for[3] = {};  // the hunt's: the graph's point it goes to, and the player's place then
    bool has_way = false;
    float roam[3] = {}, roam_at = -100;  // where it looks for a player it can't know of (GHOST)
    float held[3] = {}, held_at = -1;  // the hunt's: not 5 m from here since then: jammed
    bool lost = false;
    // cover
    Spot spot{};
    bool has_spot = false;
    bool found = false;
    float los_from = -1;        // in sight since
    int scan = -1;              // the search's next candidate, -1 none running
    bool toward = false;
    std::vector<std::array<float, 5>> places;  // x y z, how far to walk, the least it can score: the best first
    float scan_from_t = 0, scan_a = 0, scan_from[3] = {}, scan_eye[3] = {}, scan_done = -100;
    Spot best{};
    std::vector<std::array<float, 3>> bad;  // places it couldn't get to or was seen in
    float hide_for = 0;
    int peeks = 0, blind = 0;
    float expose_at = 0;
    // firing
    int burst = 0, rounds = -1, bursts = 0;
    float next_burst = 0, next_shot = 0, on_since = -1, err[2] = {}, err_to[2] = {}, err_at = 0;
    bool pulled = false;
    int fired = 0, clip_max = 1;
    float fired_at = -100;
    // the squad's, its plan and what it's done with it
    Plan plan = kHold;
    float planned_at = 0, contact_at = -1, waits_from = -1, hp0 = 0, nade_at = -100;
    float route_dmin = 0, route_at = -100, leg_at = -100;
    std::vector<std::array<float, 3>> route;
    size_t leg = 0;
    bool fresh = false;            // just decided, not acted on yet
    float hits_then = 0, hp_then = 0;  // as it decided: what the decision was worth is what came since
    float try_at = 0, ready_at = -100;
    bool sprang = false, ready = false, together = false;  // (ready: at the end of its way round, waits for the others on theirs)
    float watch[3] = {};           // where it waits for the player to come
    float power = 1;               // its gun's rounds, times
    bool wounded = false, away = false, stung = false;  // (stung: hit while out at this place)
    float hits = 0;
    float marked = 0, unwatched = 0;  // the seconds the player's had its aim on it; has been looking elsewhere
    float bomb_at = -1, from[3] = {};  // a grenade by it noticed at; the place it runs from
    float looked = -100, told_at = -100;  // its last look; the others' word it last took
    int gun = 0;
    bool anchor = false;           // one rifleman in three: stays well off and trades fire from cover (user 2026-12-31: not all rushing)
    bool nested = false, dry = false;  // up high: its place there, the one behind the edge; nobody in sight from it
    float nest[3] = {}, nest_back[3] = {}, nest_at = 0, off_graph = 0;
    int nest_step = 0;                 // 0 down behind the edge, 1 out to it, 2 there, 3 back
    float knock = 0, off_at = -100, shove[3] = {}, off_from[3] = {}, back = 0;  bool has_way_off = false, steadied = true;  // (the harm of the last moments; off its balance since, and where to)
    float in_state[kStates] = {};     // (tests: the seconds in each)
};
std::unordered_map<uint32_t, Mind> g_minds;
uint32_t g_hurt_by = 0;  // the last that hit the player
struct { uint32_t turns = 0; float us = 0, worst = 0, in[kStates] = {}, seen = 0; int rounds = 0, nades = 0, routes = 0, pressed = 0, picks[kPlans] = {}, sprung = 0, joint = 0, ducked = 0, dodged = 0, caught = 0, told = 0, notices = 0, scans = 0, scan_none = 0; float scan_s = 0, slow[7] = {}; } g_cost;  // (tests: what they take)
std::mt19937 g_rng{std::random_device{}()};
float g_frame = -1;     // the world time the line budget below is for
int g_lines = 0;        // line tests left this frame, all of them together
float g_team[3] = {}, g_team_at = -100;  // where one of them last saw a player: called out to the rest

// (the worst a part has taken, in microseconds)
struct Timed {
    int k;
    std::chrono::steady_clock::time_point from = std::chrono::steady_clock::now();
    ~Timed() { g_cost.slow[k] = std::max(g_cost.slow[k], std::chrono::duration<float, std::micro>(std::chrono::steady_clock::now() - from).count()); }
};
float U(float a, float b) { return std::uniform_real_distribution<float>(a, b)(g_rng); }
// (plain roots: std::hypot takes several times as long, and a search asks for thousands)
float Dist(const float* a, const float* b) { const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2]; return std::sqrt(x * x + y * y + z * z); }
float Flat(const float* a, const float* b) { const float x = a[0] - b[0], z = a[2] - b[2]; return std::sqrt(x * x + z * z); }
float Wrap(float d) { while (d > 180) d -= 360; while (d < -180) d += 360; return d; }
float YawTo(const float* a, const float* b) { return std::atan2(b[0] - a[0], b[2] - a[2]) * kDeg; }
uint64_t Name(uint32_t at) { return uint64_t(R32(at)) | uint64_t(R32(at + 4)) << 32; }
bool Dev(const char* n) { std::error_code ec; return std::filesystem::exists(app::ExeDir() / n, ec); }
const Way& W(const Mind& m) { return m.kind == kShadow ? g_shadow : kWay[std::clamp(m.kind, 0, int(std::size(kWay)) - 1)]; }
const Skill& S() { return kSkill[std::clamp(Difficulty(), 0, 3)]; }
bool Under(uint32_t s) { return s == 1 || s == 4 || s == 5 || s == 7; }

// ---- the level's walking graph (the pathfinder's, CPathFinder: [AI]+0x70, +4: vtable 0x28F574; NOTES 2026-12-22):
// +0x0C the points, +0x18 them, 20 bytes each, x y z at +4; +0x28 the links, +0x38 and +0x3C their ends (indices),
// +0x48 their lengths. An enemy with no point in sight, or sent where there's none, gets no path (mover state 2) ----
struct Link { int to; float len; uint32_t id; };
struct Graph {
    uint32_t at = 0, n = 0, first = 0;
    std::vector<std::array<float, 3>> p;
    std::vector<std::vector<Link>> links, back;  // (one way some of them: down off a ledge)
    std::vector<std::array<int, 2>> ends;
    std::vector<uint8_t> shut;  // by the link: something stands across it (a gate, a wreck), CheckLinks
    size_t next = 0;
    int passes = 0, blocked = 0;
    bool Ok() const { return n > 0; }
};
Graph g_graph;
void LoadJams(int level);
const Graph& Walk() {
    Graph& g = g_graph;
    const uint32_t ai = R32(0x2D1988), nav = ai ? R32(ai + 0x70) : 0, at = nav ? R32(nav + 4) : 0;
    const bool ok = at && R32(at) == 0x28F574;
    const uint32_t n = ok ? R32(at + 0x0C) : 0, list = ok ? R32(at + 0x18) : 0, first = n && list ? R32(list + 4) : 0;
    if (g.at == at && g.n == n && g.first == first) return g;
    g = Graph{};
    g.at = at, g.first = first;
    const uint32_t e = ok ? R32(at + 0x28) : 0, src = ok ? R32(at + 0x38) : 0, dst = ok ? R32(at + 0x3C) : 0,
                   len = ok ? R32(at + 0x48) : 0;
    if (!n || n > 20000 || !list || e > 200000 || !src || !dst || !len) return g.n = n > 20000 ? 0 : g.n, g;
    g.n = n, g.p.resize(n), g.links.resize(n), g.back.resize(n);
    for (uint32_t i = 0; i < n; i++) std::memcpy(g.p[i].data(), HostPtr(list + i * 20 + 4), 12);
    for (uint32_t i = 0; i < e; i++) {
        const uint32_t a = R32(src + i * 4), b = R32(dst + i * 4);
        if (a < n && b < n) {
            const uint32_t id = uint32_t(g.ends.size());
            g.links[a].push_back({int(b), G<float>(len + i * 4), id}), g.back[b].push_back({int(a), G<float>(len + i * 4), id});
            g.ends.push_back({int(a), int(b)});
        }
    }
    g.shut.assign(g.ends.size(), 0);
    LoadJams(Level());
    LOGR("ons ai: the level's walking graph: %u points, %u links", n, e);
    return g;
}
// where enemies found no way on though the graph has one (a gate, a wreck: a round and a look go through some): the
// links by there not walked again. One found once is forgotten at the next wave (another enemy stood in the way, maybe),
// found twice it's kept, in ons_jams.txt too, for the next time on the level
struct Jam { float p[3]; int times; };
std::vector<Jam> g_jams;
int g_jams_level = -1;
// (level 0's, found in the tests of 2026-12-22)
constexpr float kJams0[][3] = {{-47.8f, -2.8f, 61.7f}, {-48.0f, -2.8f, 65.0f}, {-4.9f, 0.5f, 56.9f}, {-3.9f, 0.5f, 57.9f}, {-5.5f, 0.5f, 61.4f}, {-85.5f, -2.9f, 17.0f}};
float Off(const float* p, const float* a, const float* b) {
    const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, l2 = u[0] * u[0] + u[1] * u[1] + u[2] * u[2];
    const float k = l2 < 1e-4f ? 0 : std::clamp(((p[0] - a[0]) * u[0] + (p[1] - a[1]) * u[1] + (p[2] - a[2]) * u[2]) / l2, 0.0f, 1.0f);
    const float c[3] = {a[0] + u[0] * k, a[1] + u[1] * k, a[2] + u[2] * k};
    return Dist(p, c);
}
void ShutJams() {
    Graph& g = g_graph;
    for (auto& s : g.shut) s &= 1;
    for (const Jam& j : g_jams)
        for (size_t i = 0; i < g.ends.size(); i++)
            if (Off(j.p, g.p[size_t(g.ends[i][0])].data(), g.p[size_t(g.ends[i][1])].data()) < 1.4f) g.shut[i] |= 2;
}
std::filesystem::path JamFile() { return app::ExeDir() / "ons_jams.txt"; }
void LoadJams(int level) {
    g_jams.clear(), g_jams_level = level;
    if (level == 0) for (auto& k : kJams0) g_jams.push_back({{k[0], k[1], k[2]}, 3});
    std::ifstream f(JamFile());
    int l;
    Jam j{{}, 3};
    while (f >> l >> j.p[0] >> j.p[1] >> j.p[2])
        if (l == level && g_jams.size() < 48) g_jams.push_back(j);
    ShutJams();
}
void AddJam(const float* at) {
    const float p[3] = {at[0], at[1] + 0.8f, at[2]};
    for (Jam& j : g_jams)
        if (Dist(j.p, p) < 2) {
            if (++j.times == 2) std::ofstream(JamFile(), std::ios::app) << g_jams_level << ' ' << j.p[0] << ' ' << j.p[1] << ' ' << j.p[2] << '\n';
            return;
        }
    if (g_jams.size() < 48) g_jams.push_back({{p[0], p[1], p[2]}, 1}), ShutJams();
}
int Nearest(const Graph& g, const float* p, float within) {
    int best = -1;
    float w2 = within * within;
    for (uint32_t i = 0; i < g.n; i++) {
        const float* q = g.p[i].data();
        const float x = q[0] - p[0], y = (q[1] - p[1]) * 2, z = q[2] - p[2], d = x * x + y * y + z * z;
        if (d < w2) w2 = d, best = int(i);
    }
    return best;
}
// can one walk straight from one of the graph's points to another: a body's width swept along at 1.1 m, as the
// pathfinder tests its first and last steps (0x1ADE70 from 0x1AF220: edi &from, ecx &to; [AI]+0xFA0, the radius, mask
// 0x23; al set: something's there). It stops at what a line of sight goes through
bool Walkable(X86Context& ctx, const float* a, const float* b) {
    static uint32_t buf = 0;
    if (!buf) buf = mem::AllocSystem(32, 16);
    const float v[8] = {a[0], a[1] + 0.3f, a[2], 1, b[0], b[1] + 0.3f, b[2], 1};
    std::memcpy(HostPtr(buf), v, 32);
    const float radius = 0.25f;
    uint32_t r;
    std::memcpy(&r, &radius, 4);
    static constexpr hle::Map kMap = hle::Make({hle::edi, hle::ecx, hle::stack, hle::stack, hle::stack});
    return !(hle::Call(ctx, 0x1ADE70, kMap, {buf, buf + 16, R32(0x2D1988) + 0xFA0, r, 0x23}) & 0xFF);
}
// each link looked along, some a frame: all of them before the first wave, then round again slowly (a door that opens
// or is blown)
void CheckLinks(X86Context& ctx) {
    static const bool off = Dev("dev_ons_nolinks");
    Graph& g = g_graph;
    if (off || !g.Ok() || g.ends.empty()) return;
    for (int left = g.passes ? 1 : 14; left > 0;) {
        const auto& e = g.ends[g.next];
        const float* a = g.p[size_t(e[0])].data();
        const float* b = g.p[size_t(e[1])].data();
        left--;
        const bool shut = Dist(a, b) > 0.3f && !Walkable(ctx, a, b);
        if (shut != ((g.shut[g.next] & 1) != 0)) g.blocked += shut ? 1 : -1, g.shut[g.next] ^= 1;
        if (++g.next < g.ends.size()) continue;
        g.next = 0;
        if (g.passes++ == 0) LOGR("ons ai: %d of %zu links shut", g.blocked, g.ends.size());
        break;
    }
}
// the nearest first; its memory kept from one search to the next
struct Heap {
    std::vector<std::pair<float, int>> v;
    void Push(float c, int i) { v.push_back({c, i}), std::push_heap(v.begin(), v.end(), std::greater<>()); }
    std::pair<float, int> Pop() { std::pop_heap(v.begin(), v.end(), std::greater<>()); const auto t = v.back(); v.pop_back(); return t; }
};
// how far each point is to walk from one (or to it), up to a limit (1e9: further, or no way). Good till the second one
// after it
const std::vector<float>& Walked(const Graph& g, int from, float limit, bool to_it = false) {
    static std::vector<float> kept[2];
    static int turn = 0;
    static Heap q;
    std::vector<float>& d = kept[turn ^= 1];
    d.assign(g.n, 1e9f);
    if (from < 0) return d;
    q.v.clear();
    q.Push(d[size_t(from)] = 0, from);
    while (!q.v.empty()) {
        const auto [c, i] = q.Pop();
        if (c > d[size_t(i)]) continue;
        for (const auto& [k, l, id] : (to_it ? g.back : g.links)[size_t(i)])
            if (const float t = c + l; !g.shut[id] && t < limit && t < d[size_t(k)]) q.Push(d[size_t(k)] = t, k);
    }
    return d;
}

// ---- what they learn of the players as the waves go on (this copy's own: in co-op the ones near a player are run by
// its copy, and learn that player) ----
struct Learn {
    int wave = 0;
    float worth[kPlans] = {0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f};  // what each decision has brought (Reward)
    int lives[kPlans] = {};
    float peek = 5.5f;             // the longest out of cover: shorter, the quicker they die out there
    float die_at = 14, hit_from = 14;  // metres: where they die, where their hits come from
    float range = 0;               // the distance they like, moved by that
    float edge = 1;                // reaction and aim, times
    float lost = 0, camped = 0;    // this wave's: the health the player lost; the seconds it stayed in one place
    bool died = false;
    float nades = 1;               // the grenades' gap, times: shorter for one that stays put
    std::vector<std::array<float, 4>> deaths;  // where they died, and how much it's worth keeping clear of
};
Learn g_learn;
std::vector<float> g_danger;  // by the graph's point
void Danger() {
    const Graph& g = g_graph;
    g_danger.assign(g.n, 0.0f);
    for (const auto& d : g_learn.deaths)
        for (uint32_t i = 0; i < g.n; i++)
            if (const float r = Dist(g.p[i].data(), d.data()); r < 5) g_danger[i] = std::min(3.0f, g_danger[i] + d[3] * (1 - r / 5));
}
bool Learns() { static const bool off = Dev("dev_ons_nolearn"); return !off; }
// ---- the player as they've come to know it: how it fights, where it goes. Each 0 to 1, seen over the last quarter
// minute or so of fighting, and counted more as the waves go on ----
struct Place { float at[3] = {}; float secs = 0; std::unordered_map<int64_t, int> next; };
struct Read {
    float watched = 0;                       // seconds of fighting seen
    float camp = 0, rush = 0, far = 0, near = 0, blast = 0;  // stays put; comes at them; kills from far; from close; several at once
    float vel[3] = {}, was[3] = {}, fwd = 0; // metres a second; where it faces, degrees
    bool has = false;
    uint32_t weapon = 0;
    int clip = 0, clip_max = 1, reloads = 0;
    float left = 0;                          // the share of a magazine it has left when it reloads
    bool soon = false;                       // about to, by that
    std::unordered_map<int64_t, Place> places;  // by 8 m: where it's been, and where it went from there
    int64_t here = 0, settled = 0;
    float here_at = 0, death_at = -100, death[3] = {};
    float kill_d = 18;                       // metres: where it kills from
    std::unordered_map<uint64_t, float> guns;  // seconds of fighting with each
} g_read;
bool Reads() { static const bool off = Dev("dev_ons_noread"); return !off; }
// how sure they are, 0 to 1: with what they've seen, the wave and the difficulty
float Sure() {
    constexpr float kBy[4] = {0.55f, 0.85f, 1.0f, 1.0f};
    if (!Reads()) return 0;
    return std::min(1.0f, g_read.watched / 20) * std::min(1.0f, 0.5f + 0.1f * float(g_learn.wave)) * kBy[std::clamp(Difficulty(), 0, 3)];
}
int64_t Cell(const float* p) { return (int64_t(std::floor(p[0] / 8)) + 5000) << 40 | (int64_t(std::floor(p[2] / 8)) + 5000) << 20 | (int64_t(std::floor(p[1] / 4)) + 500); }
// where it will go next, by where it went from here before (twice at least, and mostly there). Null: no telling
const Place* NextPlace() {
    auto it = g_read.places.find(g_read.settled);
    if (it == g_read.places.end() || !Reads()) return nullptr;
    int64_t best = 0;
    int n = 0, sum = 0;
    for (auto& [c, k] : it->second.next) { sum += k; if (k > n) n = k, best = c; }
    if (n < 2 || n * 5 < sum * 2) return nullptr;
    auto to = g_read.places.find(best);
    return to == g_read.places.end() ? nullptr : &to->second;
}
// a weapon's name, as the game packs it (its record's first eight bytes)
uint64_t GunName(uint32_t w) { return w ? Name(R32(R32(R32(0x2D12D0)) + 4) + uint32_t(G<int8_t>(w)) * 0x20) : 0; }
const Place* Favourite() {
    const Place* best = nullptr;
    for (auto& [c, p] : g_read.places)
        if (p.secs > 6 && (!best || p.secs > best->secs)) best = &p;
    return best;
}
void ReadPlayer(uint32_t player, const float* eye, float t, float dt) {
    Read& r = g_read;
    if (dt <= 0 || dt > 0.5f) return;
    const float step = Dist(eye, r.was);
    if (!r.has || step > 12) r.has = true, std::memset(r.vel, 0, sizeof r.vel);  // (moved there by a door, a new life)
    else for (int k = 0; k < 3; k++) r.vel[k] += ((eye[k] - r.was[k]) / dt - r.vel[k]) * std::min(1.0f, dt * 5);
    std::memcpy(r.was, eye, 12);
    r.fwd = std::atan2(G<float>(player + 0x90), G<float>(player + 0x98)) * kDeg;
    // its magazine: what's left of it when it changes it
    const uint32_t w = R32(player + kCharWeapon), barrel = w ? R32(w + kWeaponBarrel) : 0;
    const int clip = barrel ? G<int16_t>(barrel + 0x18) : 0;
    if (w != r.weapon) r.weapon = w, r.clip = clip, r.clip_max = std::max(1, clip);
    if (clip > r.clip + 1 && r.clip_max > 3) r.left += (float(r.clip) / float(r.clip_max) - r.left) * (r.reloads++ ? 0.35f : 1.0f);
    r.clip = clip, r.clip_max = std::max(r.clip_max, clip);
    r.soon = Reads() && r.reloads >= 2 && r.clip_max > 3 && float(clip) / float(r.clip_max) <= r.left + 0.08f;
    // only while they fight it
    float near = 1e9f, at[3] = {};
    for (auto& [ch, m] : g_minds) {
        if (m.contact_at < 0 || t - m.known_at > 8) continue;
        const float* p = &G<float>(ch + kCharPos);
        if (const float d = Dist(p, eye); d < near) near = d, std::memcpy(at, p, 12);
    }
    const int64_t c = Cell(eye);
    if (c != r.here) r.here = c, r.here_at = t;
    if (t - r.here_at > 2.5f && r.settled != c) {
        Place& p = r.places[c];
        std::memcpy(p.at, eye, 12);
        if (r.places.count(r.settled)) r.places[r.settled].next[c]++;
        r.settled = c;
    }
    if (near > 60) return;
    r.watched += dt;
    if (const uint64_t gun = GunName(w)) r.guns[gun] += dt;
    if (auto it = r.places.find(c); it != r.places.end()) it->second.secs += dt;
    const float on = std::max(0.1f, Flat(at, eye)), v = (r.vel[0] * (at[0] - eye[0]) + r.vel[2] * (at[2] - eye[2])) / on;
    const float k = std::min(1.0f, dt / 9);
    r.rush += ((near < 28 && v > 1.0f ? 1.0f : 0.0f) - r.rush) * k;
    r.camp += ((t - r.here_at > 6 && std::hypot(r.vel[0], r.vel[2]) < 1 ? 1.0f : 0.0f) - r.camp) * k;
}
// one of them dead there, by its hand
void ReadKill(const float* at, float t) {
    Read& r = g_read;
    const float d = Dist(at, r.was);
    r.kill_d += (std::min(d, 60.0f) - r.kill_d) * 0.15f;
    r.far += ((d > 24 ? 1.0f : 0.0f) - r.far) * 0.2f, r.near += ((d < 9 ? 1.0f : 0.0f) - r.near) * 0.2f;
    r.blast += ((t - r.death_at < 0.6f && Dist(at, r.death) < 7 ? 1.0f : 0.0f) - r.blast) * 0.2f;
    r.death_at = t, std::memcpy(r.death, at, 12);
}

// what the last decision brought: hits, less the health it cost, less its life. Known by all of them at once
void Reward(Mind& m, bool dead) {
    if (m.kind != kRifle && m.kind != kCommando && m.kind != kElite && m.kind != kShotgun && m.kind != kShadow) return;
    if (!Learns() || m.planned_at == 0 || m.contact_at < 0) return;
    Learn& l = g_learn;
    const float r = std::min(1.2f, (m.hits - m.hits_then) * 0.15f) + (dead ? -0.45f : 0.15f) -
                    std::max(0.0f, m.hp_then - std::max(0.0f, m.hp)) / std::max(1.0f, m.hp0) * 0.5f;
    l.worth[m.plan] += (r - l.worth[m.plan]) * 0.12f, l.lives[m.plan]++;
}
// a life over
void Lived(Mind& m, const float* at, float t) {
    if (m.contact_at < 0) return;
    ReadKill(at, t);
    if (!Learns()) return;
    Learn& l = g_learn;
    Reward(m, true);
    l.die_at += (std::min(45.0f, Dist(at, m.known)) - l.die_at) * 0.2f;
    if (m.st == St::Peek) l.peek += (std::clamp((t - m.since) * 0.8f, 1.6f, 5.5f) - l.peek) * 0.3f;
    else l.peek += (5.5f - l.peek) * 0.03f;
    l.deaths.push_back({at[0], at[1] + 0.8f, at[2], 1.0f});
    if (l.deaths.size() > 60) l.deaths.erase(l.deaths.begin());
    Danger();
}
bool g_finish = false;  // (Finish)
bool Anchored(const Mind& m) { return m.anchor && !g_finish; }
float Bias(const Mind& m, int p) {
    static constexpr float kStays[kPlans] = {1.8f, 0.35f, 0.15f, 1, 1.3f, 1.5f};
    return W(m).plan[p] * (Anchored(m) ? kStays[p] : 1.0f);
}
std::string Worths() {
    std::string s;
    char b[60];
    for (int p = 0; p < kPlans; p++) std::snprintf(b, sizeof b, " %s %.2f (%d)", kPlanName[p], double(g_learn.worth[p]), g_learn.lives[p]), s += b;
    return s;
}
void NextWave(int wave) {
    Learn& l = g_learn;
    const int was = l.wave;
    l.wave = wave;
    if (std::erase_if(g_jams, [](const Jam& j) { return j.times < 2; })) ShutJams();
    if (!was || wave <= was || !Learns()) { l.lost = l.camped = 0, l.died = false; return; }
    // better the easier the last wave was for the player, worse again once it lost a life
    if (l.died) l.edge -= 0.08f;
    else if (l.lost < 250) l.edge += 0.04f;
    else if (l.lost > 900) l.edge -= 0.03f;
    l.edge = std::clamp(l.edge, 0.85f, S().edge);
    l.range = std::clamp(l.range + (l.hit_from - l.die_at) * 0.15f, -4.0f, 6.0f);
    l.nades = std::clamp(l.nades * (l.camped > 25 ? 0.8f : 1.15f), 0.45f, 1.2f);
    for (auto& d : l.deaths) d[3] *= 0.6f;
    std::erase_if(l.deaths, [](const auto& d) { return d[3] < 0.15f; });
    Danger();
    LOGR("ons ai: learnt by wave %d:%s, out %.1f s, dies at %.0f m, hits from %.0f, "
         "range %+.1f, edge %.2f, grenades x%.2f; the player lost %.0f, stayed put %.0f s%s", wave, Worths().c_str(), double(l.peek), double(l.die_at), double(l.hit_from), double(l.range),
         double(l.edge), double(l.nades), double(l.lost), double(l.camped), l.died ? ", died" : "");
    const Read& r = g_read;
    LOGR("ons ai: the player by wave %d: stays put %.2f, rushes %.2f, kills from far %.2f, close %.2f, several %.2f, reloads with %.0f%% left "
         "(%d seen), %zu places; %.0f%% sure", wave, double(r.camp), double(r.rush), double(r.far), double(r.near), double(r.blast),
         double(r.left * 100), r.reloads, r.places.size(), double(Sure() * 100));
    l.lost = l.camped = 0, l.died = false;
}

struct Body {
    X86Context& ctx;
    uint32_t ch, ctl, motor, mover, weapon;
    float t, dt;
    const float* at;
    int Clip() const { const uint32_t b = weapon ? R32(weapon + kWeaponBarrel) : 0; return b ? G<int16_t>(b + 0x18) : 0; }
    uint32_t WeaponState() const { return weapon ? R32(weapon + kWeaponState) : 0; }
};

// ---- the squad: who moves and who fires meanwhile; what of the graph the player sees ----
// the grenades about (the maker's pool [0x2D1998]: 32 of 0x120 bytes, the place at +0xA0, the velocity +0xF0, in use at
// pool +0x3700 by slot), where each will be in a third of a second
std::vector<std::array<float, 3>> g_bombs;
void Bombs() {
    g_bombs.clear();
    const uint32_t pool = R32(0x2D1998);
    if (!pool) return;
    for (uint32_t i = 0; i < 32; i++) {
        if (!G<uint8_t>(pool + 0x3700 + i)) continue;
        const float *p = &G<float>(pool + i * 0x120 + 0xA0), *v = p + 20;
        g_bombs.push_back({p[0] + v[0] * 0.3f, p[1], p[2] + v[2] * 0.3f});
    }
}
struct Squad {
    int alive = 0, firing = 0, moving = 0, coming = 0, ready = 0;  // (on their ways round: still coming, and there)
    float cover_until = -100;  // one is on the move: the others up and firing
    float camp[3] = {}, camp_at = 0;  // where the player stays, since
    bool weak = false;         // it's reloading or badly hurt
    float nade_at = -100;
    float eye[3] = {};         // the player's for the view below
    bool eyed = false;
    std::vector<int8_t> view;  // by the graph's point: 1 seen from there standing, 0 not, -1 not known yet
    std::vector<int> order;    // the points by distance, looked at in turn
    size_t next = 0;
} g_squad;
bool Squads() { static const bool off = Dev("dev_ons_nosquad"); return !off; }
bool Moves(const Mind& m) { return m.st == St::Push || (m.st == St::Route && m.contact_at >= 0) || (m.st == St::ToCover && m.toward); }
int g_heavy = 0;  // the walks over the whole graph left this frame

void SquadTick(X86Context& ctx, float t, float dt) {
    const Timed timed{0};
    Squad& q = g_squad;
    Bombs();
    q.alive = int(g_minds.size()), q.firing = q.moving = q.coming = q.ready = 0;
    for (auto& [ch, o] : g_minds)
        if (o.st == St::Route && o.plan == kFlank) (o.ready ? q.ready : q.coming)++;
    for (auto& [ch, o] : g_minds) q.firing += t - o.fired_at < 1.5f, q.moving += Moves(o);
    uint32_t chars[coop::kMaxPlayers + 1];
    float eyes[coop::kMaxPlayers + 1][3];
    if (Players(chars, eyes) < 1) return;
    q.weak = Weak(chars[0]);
    ReadPlayer(chars[0], eyes[0], t, dt);
    if (Dist(eyes[0], q.camp) > 4) std::memcpy(q.camp, eyes[0], 12), q.camp_at = t;
    if (t - g_team_at < 10 && t - q.camp_at > 5) g_learn.camped += dt;
    const Graph& g = Walk();
    if (!g.Ok()) return;
    if (g_danger.size() != g.n) Danger();
    if (q.view.size() != g.n) q.view.assign(g.n, -1), q.order.clear(), q.eyed = false;
    // (the old view stays till each is looked at again)
    if (!q.eyed || Dist(q.eye, eyes[0]) > 2.5f) {
        if (q.eyed && q.next < q.order.size() && Dist(q.eye, eyes[0]) < 8) {}  // (this round done first)
        else {
            std::memcpy(q.eye, eyes[0], 12), q.eyed = true, q.next = 0, q.order.clear();
            std::vector<std::pair<float, int>> d;
            for (uint32_t i = 0; i < g.n; i++)
                if (const float r = Dist(g.p[i].data(), q.eye); r < 65) d.push_back({r, int(i)});
                else q.view[i] = 0;
            std::sort(d.begin(), d.end());
            for (auto& [r, i] : d) q.order.push_back(i);
        }
    }
    for (int k = 0; k < 5 && q.next < q.order.size() && g_lines > 0; k++, g_lines--) {
        const int i = q.order[q.next++];
        const float h[3] = {g.p[size_t(i)][0], g.p[size_t(i)][1] + 0.6f, g.p[size_t(i)][2]};  // (1.4 m up)
        q.view[size_t(i)] = Line(ctx, h, q.eye);
    }
}
// may this one leave its place now: another firing meanwhile, the player weak, or none to wait for
bool MayMove(Mind& m, const Body& b) {
    if (!Squads()) { for (auto& [ch, o] : g_minds) if (&o != &m && o.st == St::Push) return false; return true; }
    if (g_squad.moving >= S().movers + (g_squad.weak ? 1 : 0)) return false;
    if (m.waits_from < 0) m.waits_from = b.t;
    if (g_squad.firing > 0 || g_squad.weak || g_squad.alive < 2 || b.t - m.waits_from > 3.5f) {
        g_squad.cover_until = b.t + 4, m.waits_from = -1, g_squad.moving++;
        return true;
    }
    g_squad.cover_until = std::max(g_squad.cover_until, b.t + 1);  // (asks for it)
    return false;
}

// weighs each thing it could do now by what it sees, by how this player fights and by what each has brought so far, and
// takes one of the better ones: the better the difficulty, the nearer to always the best
void Decide(Mind& m, const Body& b) {
    const Read& r = g_read;
    const float t = b.t, sure = Sure(), d = Dist(b.at, m.known), hurt = 1 - std::clamp(m.hp / std::max(1.0f, m.hp0), 0.0f, 1.0f);
    const float camp = r.camp * sure, rush = r.rush * 1.6f * sure, far = r.far * sure, near = r.near * sure;
    const float still = std::min(1.0f, (t - g_squad.camp_at) / 12), ideal = W(m).ideal;
    const float weak = g_squad.weak ? 1.0f : r.soon ? 0.6f * sure : 0.0f;
    int with[kPlans] = {}, mates = 0;
    for (auto& [ch, o] : g_minds)
        if (&o != &m && o.contact_at >= 0) with[o.plan]++, mates++;
    float u[kPlans];
    u[kHold] = 0.35f + (std::fabs(d - ideal) < 7 ? 0.2f : 0) + 0.3f * hurt - 0.3f * camp - 0.5f * far;
    u[kFlank] = 0.3f + 0.35f * still + 0.7f * camp + 0.45f * far + (g_squad.firing > 0 ? 0.2f : 0) - 0.6f * hurt - (d < 8 ? 0.4f : 0) - 0.4f * rush;
    u[kPush] = 0.15f + 0.9f * weak + 0.3f * far + (d > ideal + 8 ? 0.3f : 0) - 0.6f * near - 0.6f * rush - 0.6f * hurt - 0.25f * camp;
    u[kFallBack] = -0.25f + 0.8f * hurt + (d < 16 ? 0.9f * rush + 0.4f * near : 0) + (mates == 0 ? 0.2f : 0) - 0.4f * camp - 0.7f * weak - 0.3f * far;
    u[kAmbush] = -0.15f + 1.0f * rush + 0.5f * near + (NextPlace() ? 0.6f * sure : 0) + (t - m.seen_at > 4 ? 0.25f : 0) - (d > 35 ? 0.6f : 0) - (m.los && d > 12 ? 0.3f : 0) - 0.6f * camp - 0.35f * still - 0.4f * far;
    u[kSuppress] = 0.0f + (g_squad.moving > 0 ? 0.45f : 0) + 0.4f * camp + (mates > 1 ? 0.15f : -0.3f) + (b.Clip() * 2 > m.clip_max ? 0.1f : -0.4f) - 0.3f * rush;
    // (its back to this one: now's the time. Its gun on it: not here)
    const float away = Reads() ? std::min(1.0f, m.unwatched / 1.2f) : 0, seen = Reads() ? std::min(1.0f, m.marked / 0.6f) : 0;
    u[kFlank] += 0.2f * away + 0.3f * seen, u[kPush] += 0.45f * away - 0.4f * seen, u[kHold] -= 0.35f * seen, u[kFallBack] += 0.2f * seen - 0.3f * away;
    if (g_finish) u[kPush] += 1.0f, u[kFlank] += 0.3f, u[kHold] -= 0.6f, u[kAmbush] -= 1.0f, u[kFallBack] -= 0.8f;
    float mean = 0, w[kPlans], sum = 0;
    for (int p = 0; p < kPlans; p++) mean += g_learn.worth[p] / kPlans;
    constexpr float kLoose[4] = {0.45f, 0.30f, 0.22f, 0.16f};
    const float loose = kLoose[std::clamp(Difficulty(), 0, 3)];
    constexpr float kCrowd[kPlans] = {0.08f, 0.14f, 0.14f, 0.2f, 0.25f, 0.2f};  // (not all of them the same)
    for (int p = 0; p < kPlans; p++) {
        if (Learns()) u[p] += 2.5f * (g_learn.worth[p] - mean);
        u[p] -= kCrowd[p] * float(with[p]);
        w[p] = Bias(m, p) * std::exp(std::clamp(u[p], -2.0f, 2.5f) / loose), sum += w[p];
    }
    if (!Squads()) w[kFallBack] = w[kAmbush] = w[kSuppress] = 0, sum = w[0] + w[1] + w[2];
    float x = U(0, std::max(sum, 1e-6f));
    int p = 0;
    while (p < kPlans - 1 && (x >= w[p] || w[p] <= 0)) x -= w[p++];
    if (w[p] <= 0) p = W(m).plan[kPush] > W(m).plan[kHold] ? kPush : kHold;
    Reward(m, false);
    m.plan = Plan(p), m.planned_at = t, m.fresh = true, m.hits_then = m.hits, m.hp_then = m.hp;
    g_cost.picks[p]++;
    static int told = 0;
    if (told++ < 300)
        LOGR("ons ai: %08X kind %d decides %s: hold %.2f flank %.2f push %.2f back %.2f ambush %.2f press %.2f (%.0f m, hp %.0f%%, player: put %.2f rush %.2f far %.2f close %.2f weak %.1f)",
             b.ch, m.kind, kPlanName[p], double(u[0]), double(u[1]), double(u[2]), double(u[3]), double(u[4]), double(u[5]), double(d), double(100 - hurt * 100),
             double(camp), double(rush), double(far), double(near), double(weak));
}

// the player's look on a place, within so many degrees
bool Eyed(const Body& b, const float* p, float deg) {
    return g_read.has && Dist(g_read.was, p) < 45 && std::fabs(Wrap(YawTo(g_read.was, p) - g_read.fwd)) < deg;
}
// how long one stands in its aim, by the difficulty
float Nerve() { constexpr float kBy[4] = {9, 0.9f, 0.55f, 0.35f}; return Reads() ? kBy[std::clamp(Difficulty(), 0, 3)] : 9; }

void Enter(Mind& m, const Body& b, St s) {
    if (m.st == s) return;
    if (m.st == St::Route) m.route_at = b.t;
    static int told = 0;
    if (told++ < 400) LOGR("ons ai: %08X %s -> %s after %.1f s (%.0f m, los %d, clip %d, peeks %d)", b.ch, kStName[int(m.st)],
                           kStName[int(s)], double(b.t - m.since), double(Dist(b.at, m.known)), int(m.los), b.Clip(), m.peeks);
    m.held_at = -1, m.lost = false;
    m.st = s, m.since = m.moved_at = b.t, m.refused = 0;
    if (s == St::Peek) m.stung = false;
    if (s == St::Wait) m.sprang = false;
    m.ready = false;
    m.burst = 0, m.bursts = 0, m.on_since = -1, m.next_burst = b.t;
}

void Stop(Mind& m, const Body& b) {
    if (!m.moving && R32(b.mover + kMoverState) == 0) return;
    static constexpr hle::Map kMap = hle::Make({hle::esi});
    hle::Call(b.ctx, 0x1871A0, kMap, {b.mover});
    m.moving = false;
}

// sent to a place through the game's mover (0x18D4B0); again only when the place changed or the mover dropped it. A
// far one it finds no way to is taken in steps
bool Go(Mind& m, const Body& b, const float* to, bool run) {
    const uint32_t st = R32(b.mover + kMoverState);
    const bool same = m.moving && Dist(m.goal, to) < 0.4f;
    if (same && (Under(st) || st == 8)) return true;
    if (same && b.t - m.goal_at > 0.1f && (st == 2 || st == 3 || st == 6)) m.refused++;  // (dropped on the way: no path)
    if (same && b.t - m.goal_at < 0.35f) return false;
    m.goal_at = b.t;
    if (!m.moving) m.moved_at = b.t;
    std::memcpy(m.goal, to, 12);
    // (some spawners' are told to hold their place: controller +0xD70 bit 4 off, and the mover answers 3 to every goal,
    // 0x18D241, unless its +0x35 is on)
    {
        static int told = 0;
        if (!(G<uint8_t>(b.ctl + 0xD70) >> 4 & 1) && !G<uint8_t>(b.mover + 0x35) && told++ < 20)
            LOGR("ons ai: %08X was to hold its place (flags %02X): let go", b.ch, G<uint8_t>(b.ctl + 0xD70));
        G<uint8_t>(b.mover + 0x35) = 1;
    }
    static uint32_t buf = 0;
    if (!buf) buf = mem::AllocSystem(16, 16);
    static constexpr hle::Map kMap = hle::Make({hle::ecx, hle::eax, hle::stack, hle::stack});
    const float d = Dist(b.at, to);
    // by the pathfinder; else straight there (its mode 2) when it's near and clear; else straight to the nearest point
    // of the graph in sight, to start from
    auto send = [&](const float* p, bool straight) {
        const float v[4] = {p[0], p[1], p[2], 1};
        std::memcpy(HostPtr(buf), v, 16);
        const Timed timed{5};
        hle::Call(b.ctx, 0x18D4B0, kMap, {b.mover, buf, straight ? 1u : 0u, run ? 1u : 0u});
        const uint32_t now = R32(b.mover + kMoverState);
        return Under(now) || now == 8 || now == 0;
    };
    const float mid[3] = {b.at[0], b.at[1] + 0.7f, b.at[2]};
    if (m.refused < 1 && send(to, false)) return m.moving = true;
    if (const float t[3] = {to[0], to[1] + 0.7f, to[2]}; d < 6 && Line(b.ctx, mid, t) && send(to, true)) return m.moving = true;
    const Graph& g = Walk();
    std::vector<std::pair<float, int>> near;
    for (uint32_t k = 0; k < g.n; k++)
        if (const float dk = Dist(g.p[k].data(), b.at); dk > 0.7f && dk < 15 && std::fabs(g.p[k][1] - b.at[1]) < 0.7f + dk * 0.6f) near.push_back({dk, int(k)});
    std::sort(near.begin(), near.end());
    for (size_t k = 0; k < near.size() && k < 6; k++) {
        const float* q = g.p[size_t(near[(k + size_t(m.refused) * 3) % near.size()].second)].data();
        const float t[3] = {q[0], q[1] + 0.7f, q[2]};
        if (Line(b.ctx, mid, t) && send(q, true)) {
            std::memcpy(m.goal, q, 12);
            return m.moving = true;
        }
    }
    static int told = 0;
    if (told++ < 40) LOGR("ons ai: %08X no way %.1f m, mover state %u", b.ch, double(d), R32(b.mover + kMoverState));
    m.refused++, m.moving = false;
    return false;
}

// how far from the player it likes to be
float Ideal(const Mind& m) { return std::max(4.0f, W(m).ideal + (Anchored(m) ? 9.0f : 0.0f) + (m.kind == kShield || m.kind == kShotgun ? 0
    : g_learn.range + Sure() * (6 * g_read.rush + 4 * g_read.near - (W(m).perch ? 0 : 4 * g_read.far))) + (m.plan == kPush ? -4.0f : m.plan == kFallBack ? 6.0f : 0.0f)); }

// a way round over the graph to a place lo-hi m from the player, min_angle at least from where the others are (from
// the player's side), keeping out of its sight and clear of where others died. False: none, or not this frame
// (about: the distances from there instead, in sight of it and not of the player: to lie in wait)
bool StartRoute(Mind& m, const Body& b, float lo, float hi, float min_angle, bool in_view, const float* about = nullptr) {
    const Graph& g = Walk();
    const Squad& q = g_squad;
    const int from = Nearest(g, b.at, 8);
    if (from < 0 || g_heavy <= 0 || q.view.size() != g.n) return false;
    g_heavy--;
    const Timed timed{6};
    // the others' side, as the player sees it (none: its own)
    float sx = 0, sz = 0;
    for (auto& [ch, o] : g_minds) {
        if (&o == &m || o.contact_at < 0) continue;
        const float* p = &G<float>(ch + kCharPos);
        const float r = std::max(0.5f, Flat(p, m.known));
        sx += (p[0] - m.known[0]) / r, sz += (p[2] - m.known[2]) / r;
    }
    if (std::hypot(sx, sz) < 0.3f) sx = b.at[0] - m.known[0], sz = b.at[2] - m.known[2];
    const float side = std::atan2(sx, sz) * kDeg;
    static std::vector<float> d;
    static std::vector<int> back;
    static Heap w;
    d.assign(g.n, 1e9f), back.assign(g.n, -1), w.v.clear();
    w.Push(d[size_t(from)] = 0, from);
    int best = -1;
    float best_s = 1e9f;
    while (!w.v.empty()) {
        const auto [c, i] = w.Pop();
        if (c > d[size_t(i)]) continue;
        if (c > best_s + 30) break;
        const float* p = g.p[size_t(i)].data();
        const float r = Dist(p, about ? about : m.known);
        if (about && (q.view[size_t(i)] == 1 || c > 45)) {}
        else if (r >= lo && r <= hi && c > 3 && (!in_view || q.view[size_t(i)] == 1)) {
            const float a = std::fabs(Wrap(YawTo(m.known, p) - side));
            bool bad = a < min_angle;
            for (auto& x : m.bad) bad |= Dist(x.data(), p) < 2;
            if (!bad)
                if (const float score = c + g_danger[size_t(i)] * 6 - std::min(a, 120.0f) * (min_angle > 0 ? 0.15f : 0) +
                                        std::fabs(r - Ideal(m)) * 1.2f - (in_view ? std::clamp((p[1] - m.known[1] + 1.6f) * 1.5f, 0.0f, 12.0f) : 0) + (q.view[size_t(i)] == 1 ? 0 : 14) + float(uint32_t(i * 7919 + int(b.ch >> 4)) % 60) * 0.1f - (min_angle > 0 ? std::fabs(Wrap(YawTo(m.known, p) - g_read.fwd)) * 0.08f : 0); score < best_s) {
                    const float h[3] = {p[0], p[1] + 0.6f, p[2]};
                    if (!about || (g_lines-- > 0 && Line(b.ctx, h, about))) best_s = score, best = i;
                }
        }
        for (const auto& [k, l, id] : g.links[size_t(i)]) {
            if (g.shut[id]) continue;
            const float r2 = Dist(g.p[size_t(k)].data(), m.known);
            const float cost = l * (1 + (q.view[size_t(k)] == 1 && !in_view ? 2.0f : 0.0f) + g_danger[size_t(k)] + (r2 < lo * 0.7f ? 4.0f : 0.0f));
            if (const float t = c + cost; t < 220 && t < d[size_t(k)])
                w.Push(d[size_t(k)] = t, k), back[size_t(k)] = i;
        }
    }
    if (best < 0) return false;
    m.route.clear(), m.leg = 0, m.together = false;
    float seen = 0, len = 0;
    for (int i = best; i >= 0; i = back[size_t(i)]) {
        const float* p = g.p[size_t(i)].data();
        if (m.route.empty() || i == from || Dist(m.route.back().data(), p) > 8) m.route.push_back(g.p[size_t(i)]);
        if (back[size_t(i)] >= 0) {
            const float l = Dist(p, g.p[size_t(back[size_t(i)])].data());
            len += l, seen += q.view[size_t(i)] == 1 ? l : 0;
        }
    }
    std::reverse(m.route.begin(), m.route.end());
    if (m.route.size() > 1) m.route.erase(m.route.begin());
    m.route_dmin = lo, g_cost.routes++;
    static int told = 0;
    if (told++ < 200) LOGR("ons ai: %08X kind %d %s: a way of %.0f m, %.0f in sight, to %.0f m from the player, %.0f deg from the others", b.ch, m.kind,
                           kPlanName[m.plan], double(len), double(seen), double(Dist(m.route.back().data(), m.known)),
                           double(std::fabs(Wrap(YawTo(m.known, m.route.back().data()) - side))));
    return true;
}

void Face(const Body& b, const float* p) {
    if (R32(b.motor + kBusy)) return;
    const float yaw = YawTo(b.at, p);
    G<float>(b.motor + kBodyYaw) = yaw, G<float>(b.motor + kAimYaw) = yaw, G<uint8_t>(b.motor + kFacing) = 1;
}

// the gun on a point, with the aim's error; the angle it's off
float Aim(Mind& m, const Body& b, const float* p) {
    // (from where the gun is taken to fire: the character's matrix, its vf +0x4C, as 0x1C5FE0)
    static uint32_t buf = 0;
    if (!buf) buf = mem::AllocSystem(0x60, 16);
    static constexpr hle::Map kMtx = hle::Make({hle::ecx, hle::stack});
    const uint32_t mtx = hle::Call(b.ctx, R32(R32(b.ch) + 0x4C), kMtx, {b.ch, buf});
    const float* o = &G<float>(mtx + 0x30);
    const float yaw = std::atan2(p[0] - o[0], p[2] - o[2]) + m.err[0] / kDeg;
    const float pitch = std::atan2(p[1] - o[1], Flat(p, o)) + m.err[1] / kDeg;
    const float dir[4] = {std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch), 0};
    std::memcpy(HostPtr(b.motor + kAimDir), dir, 16);
    G<float>(b.motor + kTorso) = Wrap(yaw * kDeg), G<uint8_t>(b.motor + kTorsoSet) = 1;
    G<float>(b.motor + kPitch) = -pitch * kDeg;
    return std::fabs(Wrap(yaw * kDeg - G<float>(b.ctl + 0x14)));
}

void Crouch(const Body& b, bool on) { G<uint8_t>(b.ctl + kCtlCrouch) = on; }
bool Settled(const Body& b, bool crouched) {
    return G<uint8_t>(b.ch + 0x3A1) == uint8_t(crouched) && G<uint8_t>(b.ch + 0x3A2) == uint8_t(crouched);
}

// short bursts at the player it sees. True while it's worth staying out for
// (one of the others in the way)
bool Mate(const Mind& m, const Body& b, const float* p) {
    const float from[3] = {b.at[0], b.at[1] + 1.3f, b.at[2]}, len = std::max(0.1f, Dist(from, p));
    const float u[3] = {(p[0] - from[0]) / len, (p[1] - from[1]) / len, (p[2] - from[2]) / len};
    for (auto& [ch, o] : g_minds) {
        if (&o == &m) continue;
        const float* c = &G<float>(ch + kCharPos);
        const float v[3] = {c[0] - from[0], c[1] + 1.1f - from[1], c[2] - from[2]};
        const float on = v[0] * u[0] + v[1] * u[1] + v[2] * u[2];
        if (on < 0.5f || on > len) continue;
        if (std::hypot(v[0] - u[0] * on, (v[1] - u[1] * on) * 0.6f, v[2] - u[2] * on) < 0.55f) return true;
        if (m.kind == kRocket && Dist(c, p) < 6) return true;
    }
    return false;
}
// (blind: at where it last saw the player, to keep it down)
void Shoot(Mind& m, const Body& b, bool still, bool blind = false) {
    const Way& way = W(m);
    // (ahead of a player on the move by the round's flight and its own lag; a rocket at the feet)
    const float lead = blind ? 0 : 0.06f, down = m.kind == kRocket ? 1.35f : 0.35f;
    const float* e = blind ? m.known : m.eye;
    const float p[3] = {e[0] + m.vel[0] * lead, e[1] - down, e[2] + m.vel[2] * lead};
    const bool sure = m.los || blind;
    if (m.on_since < 0) m.on_since = b.t;
    // the error: wide as it comes on, settling in 0.8 s; wider at a moving player and while walking itself
    if (b.t > m.err_at) {
        m.err_at = b.t + 0.12f;
        const float on = std::clamp((b.t - m.on_since) / 0.8f, 0.0f, 1.0f), speed = std::hypot(m.vel[0], m.vel[2]);
        // (in metres at the player, 0.5 and 0.012 more each metre off. In degrees they hit with everything close by and nothing far off)
        const float d = std::max(2.0f, Dist(b.at, p));
        const float deg = std::min(9.0f, (0.5f + 0.012f * d) / d * kDeg) * S().error * way.error / g_learn.edge * (blind ? 1.8f : 1.0f) * (2.0f - on) * (1 + 0.15f * std::min(speed, 5.0f)) * (still ? 1.0f : 1.6f) /
                          (1 + 0.02f * float(std::min(Wave(), 20))) * (Shared(kEventBit + eAim) ? 0.001f : 1.0f);  // (PERFECT AIM)
        std::normal_distribution<float> n(0, deg);
        m.err_to[0] = std::clamp(n(g_rng), -3 * deg, 3 * deg), m.err_to[1] = std::clamp(n(g_rng) * 0.6f, -2 * deg, 2 * deg);
    }
    for (int k = 0; k < 2; k++) m.err[k] += (m.err_to[k] - m.err[k]) * std::min(1.0f, b.dt * 16);  // (drifts there: the gun doesn't jump)
    Face(b, p);
    const float off = Aim(m, b, p);
    const int clip = b.Clip();
    if (m.rounds > clip && m.burst > 0) m.burst -= m.rounds - clip, m.fired += m.rounds - clip, m.fired_at = b.t, g_cost.rounds += m.rounds - clip, g_cost.pressed += blind ? m.rounds - clip : 0;
    m.rounds = clip;
    if (clip <= 0 || b.WeaponState() == 4) return;
    if (m.burst <= 0) {
        if (m.pulled) {
            m.pulled = false, m.bursts++;
            m.next_burst = b.t + U(way.pause_lo, way.pause_hi);
        }
        if (b.t < m.next_burst || off > (way.perch ? 2 : 6) || !sure || Dist(b.at, p) > way.range) return;
        if (way.perch && b.t - m.on_since < 1.4f * S().react / 0.65f) return;  // (a long look down the sight first)
        if (m.kind == kRocket && Dist(b.at, p) < 9) return;
        if (Mate(m, b, p)) { m.next_burst = b.t + 0.25f; return; }
        m.burst = std::uniform_int_distribution<int>(way.burst_lo ? way.burst_lo : S().burst_lo, way.burst_hi ? way.burst_hi : S().burst_hi)(g_rng);
        m.pulled = true;
        m.next_shot = 0;
    }
    if (off > 12 || !sure) return;
    // a gun that isn't automatic: let go after each round (0x18BCB0: its record +0x14's +0x10 and +0x0C)
    const int8_t id = G<int8_t>(b.weapon);
    const uint32_t rec = R32(R32(R32(R32(0x2D12D0)) + 4) + uint32_t(id) * 0x20 + 0x14);
    if (rec && !G<uint8_t>(rec + 0x10)) {
        if (b.WeaponState() == 1) { m.next_shot = b.t + G<float>(rec + 0x0C); return; }
        if (b.t < m.next_shot) return;
    }
    // the barrel's +0x1C while it fires, as the game's own shooting has it (0x1A7E6D: a sixteenth of the way to its mark)
    static const bool plain = Dev("dev_ons_nobarrel");
    if (const uint32_t barrel = R32(b.weapon + kWeaponBarrel); barrel && !plain) G<float>(barrel + 0x1C) = Dist(b.at, p) / 16;
    G<uint8_t>(b.motor + kFire) = 1;
}

// the players they may know the place of without a look: not one with GHOST on (user 2026-12-31: found at once all the
// same: whoever saw none walked to where the nearest really was, and one's sight of it was told to all)
int Known(uint32_t* chars, float (*eyes)[3]) {
    const int n = Players(chars, eyes);
    int k = 0;
    for (int i = 0; i < n; i++)
        if (!CharFx(chars[i], cGhost)) {
            if (k != i) chars[k] = chars[i], std::memcpy(eyes[k], eyes[i], 12);
            k++;
        }
    return k;
}

// its looks: a line to each player five times a second, twelve while it fights or has something in the corner of its eye, seen within its sight's cone, noticed after a reaction time
void Sense(Mind& m, const Body& b) {
    const float hp = G<float>(b.ch + kCharHealth);
    const bool hurt = m.hp > 0 && hp < m.hp - 0.01f;
    m.knock *= std::exp(-b.dt / 0.3f);
    if (hurt) m.hit_at = b.t, m.knock += m.hp - hp;
    m.hp = hp;
    if (b.t < m.look_at) return;
    const Timed timed{1};
    const float dt = std::clamp(b.t - m.looked, 0.0f, 0.25f);
    const bool keen = m.aware > 0 || b.t - std::max({m.seen_at, m.hit_at, m.heard_at}) < 4;
    m.looked = b.t, m.look_at = b.t + (keen ? 0.07f : 0.17f) + U(0, 0.03f);
    uint32_t chars[coop::kMaxPlayers + 1];
    float eyes[coop::kMaxPlayers + 1][3];
    const int n = Players(chars, eyes);
    const float head[3] = {b.at[0], b.at[1] + (G<uint8_t>(b.ch + 0x3A1) ? 1.05f : 1.6f), b.at[2]};
    int best = -1;
    float best_d = 80.0f;
    const bool alert = m.aware >= 1 || b.t - m.seen_at < 5;
    for (int i = 0; i < n; i++) {
        if (!MayTarget(b.ch, chars[i])) continue;  // (the BOUNTY HUNTER's after one alone)
        const float d = Dist(head, eyes[i]);
        const uint32_t w = R32(chars[i] + kCharWeapon);
        // (the cards: GHOST seen only from near and in front, its shots heard from nearer; THEY HEAR YOU: always known of)
        const bool ghost = CharFx(chars[i], cGhost), loud = CharFx(chars[i], kDeckCards + uLoud) || Hunts(b.ch);
        if ((w && R32(w + kWeaponState) == 1 && d < (ghost ? 4.0f : 35.0f) * audible::HearScale()) || (hurt && d < 60) || (loud && d < 70)) {
            m.heard_at = b.t;
            if (b.t - m.known_at > 0.5f && !m.los) {
                const float off = ghost ? 9.0f : 2.0f;  // (GHOST: the wrong place searched)
                m.known[0] = eyes[i][0] + U(-off, off), m.known[1] = eyes[i][1], m.known[2] = eyes[i][2] + U(-off, off);
                m.known_at = b.t;
            }
        }
        if (d >= best_d || (ghost && d > (m.aware >= 1 ? 14.0f : 8.0f))) continue;
        // (the cone: 65 degrees each side; all round close by, or once it knows)
        if (!alert && d > 5 && std::fabs(Wrap(YawTo(head, eyes[i]) - G<float>(b.ctl + kCtlYaw))) > (ghost ? 45 : 65)) continue;
        // (the world's faces stop a line from their front alone: one under a road saw up through it. Both ways where one's well over the other)
        if (Line(b.ctx, head, eyes[i]) && (std::fabs(eyes[i][1] - head[1]) < 1.5f || Line(b.ctx, eyes[i], head))) best = i, best_d = d;
    }
    const bool had = m.los;
    m.los = false;
    if (best < 0) {
        // (just gone from sight: on along its way, as far as nothing's between)
        if (had && std::hypot(m.vel[0], m.vel[2]) > 1) {
            const float on[3] = {m.known[0] + m.vel[0] * 0.8f, m.known[1], m.known[2] + m.vel[2] * 0.8f};
            if (Line(b.ctx, m.known, on)) std::memcpy(m.known, on, 12);
        }
        // the others' word: where it is by now, a third of a second late and more the further off they are
        else if (Squads() && g_team_at > m.known_at + 0.4f && b.t - g_team_at < 3 && b.t - m.told_at > 0.35f + 0.01f * Dist(b.at, g_team) && Dist(b.at, g_team) < 60) {
            std::memcpy(m.known, g_team, 12), m.known_at = g_team_at, m.told_at = b.t, g_cost.told++;
            m.aware = std::max(m.aware, 0.5f);
        }
        m.los_was = false, m.los_from = -1;
        if (b.t - m.seen_at > 4 && b.t - m.told_at > 3) m.aware = std::max(0.0f, m.aware - dt * 0.5f);
        if (b.t - m.seen_at > 0.5f) m.target = 0;
        return;
    }
    m.aware = std::min(1.0f, m.aware + dt / (S().react * W(m).react / g_learn.edge * (1 + best_d / 60.0f) * (b.t - m.heard_at < 3 ? 0.6f : 1.0f) * (m.st == St::Wait ? 0.4f : 1.0f)));
    if (m.aware < 1) return;
    if (!had && b.t - m.seen_at > 4) g_cost.notices++;
    if (m.contact_at < 0) m.contact_at = b.t;
    const float* e = eyes[best];
    if (m.target == chars[best] && b.t - m.seen_at < 0.5f)
        for (int k = 0; k < 3; k++) m.vel[k] = m.vel[k] * 0.5f + (e[k] - m.eye[k]) / std::max(0.1f, b.t - m.seen_at) * 0.5f;
    else std::memset(m.vel, 0, sizeof m.vel);
    if (!m.los_was) m.los_from = b.t;
    m.los = m.los_was = true, m.target = chars[best], m.seen_at = m.known_at = b.t;
    std::memcpy(m.eye, e, 12), std::memcpy(m.known, e, 12);
    if (!CharFx(chars[best], cGhost)) std::memcpy(g_team, e, 12), g_team_at = b.t;  // (GHOST: not told to the others)
}

// ---- cover: places it can walk to (nearer the player when moving up), a few line tests a frame ----
constexpr float kRings[] = {2.5f, 5.0f, 8.0f, 12.0f};
void Search(Mind& m, const Body& b, bool toward) {
    if (m.scan >= 0) return;
    m.found = false;
    m.scan = 0, m.toward = toward, m.scan_a = U(0, 6.2832f), m.best.score = 1e9f;
    std::memcpy(m.scan_from, b.at, 12), std::memcpy(m.scan_eye, m.known, 12);
    // the graph's points it can walk to within 18 m, and a step to each side of them; where there are few, places round it
    m.places.clear();
    const Graph& g = Walk();
    const std::vector<float>& far = Walked(g, Nearest(g, b.at, 8), 18);
    for (uint32_t k = 0; k < g.n; k++)
        if (far[k] < 18) m.places.push_back({g.p[k][0], g.p[k][1], g.p[k][2], far[k], 0});
    if (m.places.size() < 24)
        for (int i = 0; i < 48; i++) {
            const float r = kRings[i / 16] * U(0.85f, 1.15f), a = m.scan_a + float(i % 16) * 0.3927f;
            m.places.push_back({b.at[0] + std::sin(a) * r, b.at[1], b.at[2] + std::cos(a) * r, r, 0});
        }
    // the most promising first, and none it wouldn't take: the search ends as soon as no other can beat the best
    const float ideal = Ideal(m), now_d = Dist(b.at, m.known);
    std::erase_if(m.places, [&](std::array<float, 5>& c) {
        const float d = Dist(c.data(), m.known);
        c[4] = c[3] + std::fabs(d - ideal) * (toward ? 0.8f : 0.45f) + U(0, 2.5f);
        return d < std::min(6.0f, ideal * 0.6f) - 1 || d > std::max(45.0f, ideal * 1.7f) + 1 || (toward && d > now_d) || (m.away && d < now_d + 1.5f);
    });
    std::sort(m.places.begin(), m.places.end(), [](const auto& a, const auto& c) { return a[4] < c[4]; });
    g_cost.scans++, m.scan_from_t = b.t;
}
// true: finished this frame (m.best.score < 1e8: found one)
bool SearchStep(Mind& m, const Body& b) {
    if (m.scan < 0) return false;
    const Timed timed{2};
    const float* eye = m.scan_eye;
    const float now_d = Dist(m.scan_from, eye), ideal = Ideal(m);
    while (m.scan < int(m.places.size()) && g_lines >= 6) {
        if (m.places[size_t(m.scan)][4] > m.best.score + 2) { m.scan = int(m.places.size()); break; }
        const std::array<float, 5>& c = m.places[size_t(m.scan++)];
        const float r = c[3], x = c[0], z = c[2];
        Spot s{};
        float y;
        g_lines--;
        if (!Floor(b.ctx, x, c[1], z, y) || std::fabs(y - c[1]) > 2.0f) continue;
        s.at[0] = x, s.at[1] = y, s.at[2] = z;
        const float d = Dist(s.at, eye);
        if (d < std::min(6.0f, ideal * 0.6f) || d > std::max(45.0f, ideal * 1.7f) || (m.toward && d > now_d - 1.5f) || (m.away && d < now_d + 3)) continue;
        bool taken = false;
        for (auto& [ch, o] : g_minds) taken |= &o != &m && o.has_spot && Dist(o.spot.at, s.at) < 1.8f + 4 * g_read.blast * Sure();
        for (auto& p : m.bad) taken |= Dist(p.data(), s.at) < 1.2f;
        if (taken) continue;
        // (the way there not through the player's own spot, and far enough from a wall to stand)
        const float low[3] = {x, y + 1.05f, z}, high[3] = {x, y + 1.35f, z};
        g_lines--;
        if (Line(b.ctx, low, eye)) continue;
        g_lines--;
        if (Line(b.ctx, high, eye)) s.half = true, std::memcpy(s.peek, s.at, 12);
        else {
            // hidden standing too: a step to a side it can shoot from
            const float dx = (eye[0] - x) / std::max(0.1f, Flat(eye, s.at)), dz = (eye[2] - z) / std::max(0.1f, Flat(eye, s.at));
            bool side = false;
            for (float k : {1.3f, -1.3f}) {
                float py;
                const float px = x + dz * k, pz = z - dx * k;
                g_lines -= 2;
                if (!Floor(b.ctx, px, y, pz, py) || std::fabs(py - y) > 0.5f) continue;
                const float ph[3] = {px, py + 1.35f, pz};
                if (!Line(b.ctx, ph, eye)) continue;
                g_lines--;
                if (!Line(b.ctx, high, ph)) continue;  // (a wall between)
                s.peek[0] = px, s.peek[1] = py, s.peek[2] = pz, side = true;
                break;
            }
            if (!side) continue;
        }
        // near its own legs, about its distance from the player, half cover a little better
        s.score = c[4] + (s.half ? 0.0f : 1.5f);
        // not on the same side of the player as the others, nor where they died
        if (Squads())
            for (auto& [ch, o] : g_minds)
                if (&o != &m && o.has_spot && std::fabs(Wrap(YawTo(eye, o.spot.at) - YawTo(eye, s.at))) < 20) s.score += 1.5f;
        if (!g_learn.deaths.empty())
            for (const auto& q : g_learn.deaths)
                if (Dist(q.data(), s.at) < 3) s.score += 3 * q[3];
        if (s.score < m.best.score) m.best = s;
    }
    if (m.scan < int(m.places.size())) return false;
    m.scan = -1, m.scan_done = b.t;
    g_cost.scan_s += b.t - m.scan_from_t, g_cost.scan_none += m.best.score > 1e8f;
    return true;
}

void Take(Mind& m, const Body& b) {
    m.found = false, m.spot = m.best, m.has_spot = true, m.peeks = m.blind = 0;
    static int told = 0;
    if (told++ < 100) LOGR("ons ai: %08X %s cover %.1f m off, %.0f m from the player", b.ch, m.spot.half ? "half" : "side",
                           double(Dist(b.at, m.spot.at)), double(Dist(m.spot.at, m.known)));
    Enter(m, b, St::ToCover);
}
void Bad(Mind& m, const float* p) {
    m.bad.push_back({p[0], p[1], p[2]});
    if (m.bad.size() > 8) m.bad.erase(m.bad.begin());
    m.has_spot = false;
}

// a point 6-14 m of walking on, nearer the player by the way there is to it; one of them at a time
bool PushWay(Mind& m, const Body& b) {
    const float d = Dist(b.at, m.known);
    if (d < 11) return false;
    if (g_heavy <= 0 || !MayMove(m, b)) return false;
    g_heavy--;
    const Graph& g = Walk();
    const std::vector<float>& mine = Walked(g, Nearest(g, b.at, 8), 15);
    const float feet[3] = {m.known[0], m.known[1] - 1.6f, m.known[2]};
    const std::vector<float>& to = Walked(g, Nearest(g, feet, 30), 150, true);
    float best = 1e8f;
    for (uint32_t k = 0; k < g.n; k++)
        if (mine[k] > 6 && mine[k] < 14 && Dist(g.p[k].data(), m.known) > 7)
            if (const float s = to[k] + U(0, 3) + (k < g_danger.size() ? g_danger[k] * 4 : 0); s < best) best = s, std::memcpy(m.way, g.p[k].data(), 12);
    return best < 1e7f && best < to[size_t(std::max(0, Nearest(g, b.at, 8)))];
}

// nothing within 4 m in the way of a round toward there
bool Open(const Body& b, const float* p) {
    const float h[3] = {b.at[0], b.at[1] + 1.35f, b.at[2]}, d = std::max(0.1f, Dist(h, p)), k = std::min(1.0f, 4 / d);
    const float t[3] = {h[0] + (p[0] - h[0]) * k, h[1] + (p[1] - h[1]) * k, h[2] + (p[2] - h[2]) * k};
    g_lines--;
    return Line(b.ctx, h, t);
}
// a grenade at a player who stays put behind something: in reach, over nothing, none of theirs near it
void Grenade(Mind& m, const Body& b) {
    static const bool off = Dev("dev_ons_nonades");
    if (off || m.kind == kSniper || m.kind == kRocket || m.kind == kShield || g_minds.empty()) return;
    Squad& q = g_squad;
    const float more = Shared(kEventBit + eGrenades) ? 2.0f : 1.0f;  // (the card's: twice as many)
    const float gap = S().nades * (1 - 0.45f * g_read.camp * Sure()) * (Learns() ? g_learn.nades : 1.0f) * (m.kind == kElite || m.kind == kCommando ? 0.8f : 1.0f) / more;
    if (b.t - q.nade_at < gap || b.t - m.nade_at < 15 / more || b.t - m.known_at > 8 || (more < 2 && b.t - q.camp_at < gap * 0.6f)) return;  // (the card's: in the open too)
    const float d = Dist(b.at, m.known);
    if (d < 10 || d > 28 || (more < 2 && Dist(m.known, q.camp) > 4) || g_lines < 4) return;
    const float hand[3] = {b.at[0], b.at[1] + 1.7f, b.at[2]}, feet[3] = {m.known[0], m.known[1] - 1.6f, m.known[2]};
    const float up = 1.2f + d * 0.13f;
    const float top[3] = {(hand[0] + feet[0]) / 2, std::max(hand[1], feet[1]) + up, (hand[2] + feet[2]) / 2};
    const float over[3] = {feet[0], feet[1] + 1.2f, feet[2]};
    g_lines -= 2, m.nade_at = b.t - 15 / more + 1;  // (looked at again in a second)
    if (!Line(b.ctx, hand, top) || !Line(b.ctx, top, over) || !Throw(b.ctx, b.ch, feet)) return;
    m.nade_at = q.nade_at = b.t, g_cost.nades++;
    LOGR("ons ai: %08X kind %d a grenade %.0f m, the player there %.0f s", b.ch, m.kind, double(d), double(b.t - q.camp_at));
}

// on contact, or a move over: what its kind does
void Engage(Mind& m, const Body& b) {
    if (m.kind == kShield) { Enter(m, b, St::Advance); return; }
    if (b.t - m.planned_at > 4) Decide(m, b);
    m.scan = -1, m.away = m.plan == kFallBack && Dist(b.at, m.known) < 25;
    Search(m, b, false);
    Enter(m, b, St::Fight);
}
// still, low and silent, where the player will come (its next place, by its habits) or where it is. False: not now
bool LieInWait(Mind& m, const Body& b) {
    const Place* to = NextPlace();
    if (!to && m.kind == kShadow) to = Favourite();
    if (to && g_heavy > 0 && Dist(to->at, m.known) > 6 && StartRoute(m, b, 6, 18, 0, false, to->at)) {
        std::memcpy(m.watch, to->at, 12), m.has_spot = false;
        Enter(m, b, St::Route);
        return true;
    }
    std::memcpy(m.watch, m.known, 12);
    Stop(m, b);
    Enter(m, b, St::Wait);
    return true;
}
// up from its place, by its plan. False: stays
bool MoveUp(Mind& m, const Body& b) {
    if (m.wounded) return false;
    if (m.plan == kFlank && Squads()) {
        if (g_squad.moving >= S().movers + 1 || g_heavy <= 0) return false;
        if (StartRoute(m, b, 8, 24, 55, false)) {
            if (!MayMove(m, b)) return false;
            m.has_spot = false, Enter(m, b, St::Route);
            return true;
        }
        if (m.fresh) return false;
        m.plan = kPush;
    }
    if (m.plan != kPush && m.plan != kFlank && m.plan != kHold) return false;
    if (m.plan == kHold && Dist(b.at, m.known) < Ideal(m) + 6) return false;
    if (PushWay(m, b)) { m.has_spot = false; Enter(m, b, St::Push); return true; }
    return false;
}

// ---- the states, one turn of each ----
struct Now { bool found, contact, reloading; float in; int clip; };  // (a place found, a player in sight of late, its magazine, the seconds in it)
void OnHunt(Mind& m, const Body& b, const Now& n) {
    [[maybe_unused]] const auto& [found, contact, reloading, in, clip] = n;
    Crouch(b, false);
    if (contact) {
        Stop(m, b);
        Engage(m, b);
        return;
    }
    bool unknown = false;
    // no need to see one to go round it, or to where there's a view
    if (Squads() && b.t - m.route_at > 6 && g_heavy > 0 && (W(m).perch || m.plan == kFlank || m.kind == kShotgun) && m.plan != kAmbush && !m.lost) {
        if (b.t - m.known_at > 10) {
            uint32_t chars[coop::kMaxPlayers + 1];
            float eyes[coop::kMaxPlayers + 1][3], near = 1e9f;
            const int n = Known(chars, eyes);
            for (int i = 0; i < n; i++)
                if (const float d = Dist(b.at, eyes[i]); d < near) near = d, std::memcpy(m.known, eyes[i], 12);
            unknown = n == 0;
        }
        m.route_at = b.t;
        const float i = Ideal(m);
        if (unknown) {}
        else if (W(m).perch ? StartRoute(m, b, i * 0.6f, i * 1.6f, 0, true)
                       : m.kind == kShotgun ? StartRoute(m, b, 3, 8, 0, false) : StartRoute(m, b, 8, 22, 55, false)) {
            Enter(m, b, St::Route);
            return;
        }
    }
    if (m.plan == kAmbush && m.fresh && b.t - m.known_at < 40 && Dist(b.at, m.known) < 45 && g_heavy > 0 && NextPlace()) { m.fresh = false; LieInWait(m, b); return; }
    if (m.held_at < 0 || Dist(b.at, m.held) > 5) std::memcpy(m.held, b.at, 12), m.held_at = b.t;
    else if (b.t - m.held_at > 9 && !m.lost && Dist(b.at, m.way) > 14) {
        m.lost = true;
        AddJam(b.at);
        LOGR("ons ai: %08X no way on from %.1f %.1f %.1f, mover state %u: kept clear of", b.ch, double(b.at[0]), double(b.at[1]),
             double(b.at[2]), R32(b.mover + kMoverState));
    }
    // toward where it, or one of the others, last knew a player; else the nearest one roughly
    float to[3];
    if (b.t - m.known_at < 10 && Dist(b.at, m.known) > 3) std::memcpy(to, m.known, 12), to[1] -= 1.6f;
    else if (b.t - g_team_at < 8 && Dist(b.at, g_team) > 4) std::memcpy(to, g_team, 12), to[1] -= 1.6f;
    else {
        uint32_t chars[coop::kMaxPlayers + 1];
        float eyes[coop::kMaxPlayers + 1][3], best = 1e9f;
        const int n = Known(chars, eyes);
        for (int i = 0; i < n; i++)
            if (const float d = Dist(b.at, eyes[i]); d < best) best = d, std::memcpy(to, eyes[i], 12), to[1] -= 1.6f;
        if (best > 1e8f) {
            // only ones with GHOST on: round the part of the arena they're in, a place at a time, 9 to 35 m from one
            if (!Players(chars, eyes)) { Stop(m, b); return; }
            if (b.t - m.roam_at > 16 || Dist(b.at, m.roam) < 5) {
                if (g_heavy <= 0) return;  // (next frame)
                g_heavy--;
                const float feet[3] = {eyes[0][0], eyes[0][1] - 1.6f, eyes[0][2]};
                std::memcpy(m.roam, b.at, 12), m.roam_at = b.t;
                const Graph& g = Walk();
                if (const int near = Nearest(g, b.at, 60); near >= 0) {
                    const std::vector<float>& far = Walked(g, near, 90);
                    std::vector<int> pick, any;  // (any: it can't get near one)
                    for (uint32_t k = 0; k < g.n; k++)
                        if (const float d = Dist(g.p[k].data(), feet); far[k] < 90 && far[k] > 7 && d > 9) (d < 35 ? pick : any).push_back(int(k));
                    if (pick.empty()) pick.swap(any);
                    if (!pick.empty()) std::memcpy(m.roam, g.p[size_t(pick[size_t(g_rng() % pick.size())])].data(), 12);
                }
                static int told = 0;
                if (told++ < 60) LOGR("ons ai: %08X looks for a ghost %.0f m from it", b.ch, double(Dist(m.roam, feet)));
            }
            std::memcpy(to, m.roam, 12);
        }
    }
    // a point of the graph 3-12 m round it, each its own: they come from several sides. Another once there, stuck
    // or the player elsewhere
    const bool stuck = b.t - m.moved_at > 2.5f || m.refused > 1;
    if (m.has_way && g_heavy <= 0 && !stuck) {}  // (next frame)
    else if (!m.has_way || stuck || Dist(m.way_for, to) > 6 || Dist(b.at, m.way) < 1.5f) {
        if (stuck && m.has_way) m.moved_at = b.t, m.refused = m.refused ? 0 : 1;
        g_heavy--;
        std::memcpy(m.way_for, to, 12), std::memcpy(m.way, to, 12), m.has_way = true;
        const Graph& g = Walk();
        if (const int near = Nearest(g, to, 60); near >= 0) {
            const float r = Dist(g.p[size_t(near)].data(), to);
            const std::vector<float>& from = Walked(g, near, 25, true);
            std::vector<int> pick;
            for (uint32_t k = 0; k < g.n; k++)
                if (from[k] < 25 && Dist(g.p[k].data(), to) < r + 9 && Dist(g.p[k].data(), to) > 3) pick.push_back(int(k));
            std::shuffle(pick.begin(), pick.end(), g_rng);
            int k = pick.empty() ? near : pick[0];
            // (one the player can be shot at from, of a few; the way there is the search)
            const float eye[3] = {to[0], to[1] + 1.5f, to[2]};
            for (size_t i = 0; i < pick.size() && i < 4; i++) {
                const float* q = g.p[size_t(pick[i])].data();
                const float h[3] = {q[0], q[1] + 1.6f, q[2]};
                if (g_lines-- < 0 || Line(b.ctx, h, eye)) { k = pick[i]; break; }
            }
            std::memcpy(m.way, g.p[size_t(k)].data(), 12);
        }
    }
    std::memcpy(to, m.way, 12);
    Go(m, b, to, true);
}
// in the open: shoots, and looks for cover meanwhile
void OnFight(Mind& m, const Body& b, const Now& n) {
    [[maybe_unused]] const auto& [found, contact, reloading, in, clip] = n;
    Crouch(b, m.kind == kSniper && !m.moving);
    // (a burst first when it has one in sight, no back turned to it at once; two within 6 m)
    if (found) m.found = true;
    if (m.found && m.best.score < 1e8f && !(m.los && !m.wounded && b.t - m.hit_at > 0.4f && in < (W(m).perch ? 4.0f : 2.2f) && m.bursts < (Dist(b.at, m.known) < 6 ? 2 : 1))) { Take(m, b); return; }
    if (!contact) { Enter(m, b, St::Hunt); return; }
    // (a shotgun's no use from far: on at the player)
    if (m.kind == kShotgun && Dist(b.at, m.known) > 11 && in > 0.5f && g_heavy > 0 && b.t - m.route_at > 3) {
        m.route_at = b.t;
        if (StartRoute(m, b, 3, 8, 0, false)) { Enter(m, b, St::Route); return; }
    }
    if (clip <= 0 && !reloading) G<uint8_t>(b.motor + kReload) = 1;
    if (m.los) Shoot(m, b, !m.moving);
    else Face(b, m.known);
    if (m.scan < 0 && b.t - m.scan_done > 1.5f) Search(m, b, m.bursts > 2);
    // between bursts a few steps to a side or nearer
    if (m.burst <= 0 && !m.moving && in > (m.marked > Nerve() ? 0.2f : 0.8f) && !reloading && !W(m).perch && (m.kind != kGunner || Dist(b.at, m.known) > 28)) {
        const float d = std::max(0.1f, Flat(m.known, b.at)), ux = (m.known[0] - b.at[0]) / d, uz = (m.known[2] - b.at[2]) / d;
        const float side = U(-3, 3), on = d > Ideal(m) * 0.7f ? U(1, 4) : d < Ideal(m) * 0.5f ? U(-4, -1) : U(-1, 1);
        float to[3] = {b.at[0] + ux * on + uz * side, b.at[1], b.at[2] + uz * on - ux * side};
        if (Floor(b.ctx, to[0], to[1], to[2], to[1])) Go(m, b, to, false);
    } else if (m.moving && (Dist(b.at, m.goal) < 0.5f || b.t - m.moved_at > 0.8f)) Stop(m, b);
}
void OnToCover(Mind& m, const Body& b, const Now& n) {
    [[maybe_unused]] const auto& [found, contact, reloading, in, clip] = n;
    Crouch(b, false);
    const float d = Dist(b.at, m.spot.at);
    // (the first second and a half of it is getting up and turning)
    if (d < 0.55f || (m.moving && R32(b.mover + kMoverState) == 8 && d < 1.0f)) {
        Stop(m, b);
        m.hide_for = U(S().hide_lo, S().hide_hi) * W(m).hide * (clip > 0 ? 0.5f : 1.0f);
        Enter(m, b, St::Hide);
        return;
    }
    Go(m, b, m.spot.at, d > (Squads() && m.los && !m.wounded ? 5 : 3));
    if (d <= (Squads() ? 5 : 3) && m.los && !W(m).perch) Shoot(m, b, false);  // (the last steps walked, firing)
    if (m.refused > 1 || b.t - m.moved_at > 3.5f || in > 12) {
        Bad(m, m.spot.at);
        Stop(m, b), m.refused = 0;
        Enter(m, b, contact ? St::Fight : St::Hunt);
    }
}
void OnHide(Mind& m, const Body& b, const Now& n) {
    [[maybe_unused]] const auto& [found, contact, reloading, in, clip] = n;
    Stop(m, b);
    Crouch(b, true);
    Face(b, m.known);
    if (float(clip) < float(m.clip_max) * (m.kind == kShadow ? std::clamp(g_read.left + 0.05f, 0.1f, 0.8f) : 0.4f) && !reloading && in > 0.2f) G<uint8_t>(b.motor + kReload) = 1;
    if (reloading) m.rounds = -1;
    // seen where it hides: the place is no good now
    if (m.los && in > 1.1f && b.t > m.expose_at) {
        m.expose_at = b.t + 0.8f;
        Bad(m, m.spot.at);
        Engage(m, b);
        return;
    }
    if (found && (m.toward || m.away)) { m.away = false; Take(m, b); return; }
    if (!m.los || Shared(kEventBit + eGrenades)) Grenade(m, b);
    // what now: each few seconds, or as the player's gun runs dry
    if (m.scan < 0 && in > 0.3f && !m.wounded && (b.t - m.planned_at > 7 || (g_squad.weak && m.plan != kPush && b.t - m.planned_at > 2 && Bias(m, kPush) > 0) || (m.unwatched > 0.8f && b.t - m.planned_at > 3) ||
                                                      (g_read.death_at > m.planned_at && b.t - m.planned_at > 2 && Dist(g_read.death, b.at) < 12))) Decide(m, b);
    if (m.fresh && clip > 0 && !reloading && m.scan < 0) {
        const bool late = b.t - m.planned_at > 4;
        if (m.plan == kFlank || m.plan == kPush) {
            if (b.t > m.try_at && (m.try_at = b.t + 0.5f, MoveUp(m, b))) { m.fresh = false; return; }
            if (!late) return;  // (its turn, or the graph's, in a moment)
        } else if (m.plan == kFallBack && Dist(b.at, m.known) < 30) {
            m.fresh = false, m.away = true;
            Search(m, b, false);
            return;
        } else if (m.plan == kAmbush && g_heavy > 0) { m.fresh = false; LieInWait(m, b); return; }
        m.fresh = false;
    }
    // up at once to cover one on the move, or on a player who can't shoot back now
    const bool called = Squads() && in > 0.4f && !m.wounded && (b.t < g_squad.cover_until || (g_squad.weak && Dist(b.at, m.known) < 30) || (Reads() && Difficulty() > 0 && m.unwatched > 0.5f && Dist(b.at, m.known) < 40));
    if (m.scan >= 0 || reloading || clip <= 0 || (in < m.hide_for && !called)) return;
    // (its gun waits for it right here: a moment longer, not into it)
    if (Reads() && Squads() && !called && g_squad.alive > 1 && Eyed(b, m.spot.peek, 7) && in < m.hide_for + 0.8f * float(Difficulty())) return;
    // hit here while out: another place
    if (m.stung && Learns() && g_learn.wave > 1 && b.t - m.scan_done > 3) {
        m.stung = false, Bad(m, m.spot.at);
        Engage(m, b);
        return;
    }
    if (b.t - m.known_at > 14) { m.has_spot = false; Enter(m, b, St::Hunt); return; }
    // enough from here: up to the next one, or on at the player when there's none
    if (m.peeks >= S().peeks || m.blind >= 2) {
        if (MoveUp(m, b)) return;
        const bool stay = m.wounded || m.plan >= kFallBack || (m.plan == kHold && Dist(b.at, m.known) < Ideal(m) + 6) || W(m).perch;
        if (!stay && b.t - m.scan_done > 2) { Search(m, b, true); return; }
        m.peeks = std::max(0, S().peeks - 2);
        if (m.blind >= 2) { m.has_spot = false, m.aware = 0; Enter(m, b, St::Hunt); return; }
    }
    Enter(m, b, St::Peek);
}
void OnPeek(Mind& m, const Body& b, const Now& n) {
    [[maybe_unused]] const auto& [found, contact, reloading, in, clip] = n;
    Crouch(b, false);
    const bool out = m.spot.half || Dist(b.at, m.spot.peek) < 0.45f;
    if (!out) Go(m, b, m.spot.peek, false);
    else Stop(m, b);
    const bool press = Squads() && out && !m.los && b.t - m.seen_at < 6 && (W(m).press || m.plan == kHold || m.plan == kSuppress || b.t < g_squad.cover_until) && clip * 3 > m.clip_max;
    if (m.los && (out || in > 0.5f)) Shoot(m, b, out);
    else if (press && Open(b, m.known)) Shoot(m, b, out, true);
    else Face(b, m.known), Aim(m, b, m.known);
    const bool ducks = m.marked > Nerve() && in > 0.6f && m.burst <= 0 && m.bursts > 0 && !W(m).perch;
    g_cost.ducked += ducks;
    const bool hit = b.t - m.hit_at < 0.15f && in > 0.3f, blind = b.t - m.seen_at > (press ? 5.0f : 1.2f) && in > 1.6f;
    if (hit || ducks || blind || clip <= 0 || m.bursts >= (m.plan == kSuppress ? 5 : 3) || in > (W(m).perch ? 9.0f : g_learn.peek + (m.plan == kSuppress ? 2 : 0))) {
        m.peeks++;
        m.stung |= hit;
        m.blind = blind ? m.blind + 1 : 0;
        m.hide_for = U(S().hide_lo, S().hide_hi) * W(m).hide * (hit ? 1.4f : 1.0f);
        Enter(m, b, m.spot.half ? St::Hide : St::Back);
    }
}
// no cover further up: a dash nearer all the same, then whatever there is there
void OnPush(Mind& m, const Body& b, const Now& n) {
    [[maybe_unused]] const auto& [found, contact, reloading, in, clip] = n;
    Crouch(b, false);
    Go(m, b, m.way, true);
    if (Dist(b.at, m.way) < 1.2f || in > 5 || m.refused > 1 || b.t - m.moved_at > 3.5f || Dist(b.at, m.known) < 7) {
        Stop(m, b);
        m.has_way = false;
        if (contact) Engage(m, b);
        else Enter(m, b, St::Hunt);
    }
}
// round by the way it chose, leg by leg
void OnRoute(Mind& m, const Body& b, const Now& n) {
    [[maybe_unused]] const auto& [found, contact, reloading, in, clip] = n;
    const float* to = m.route[m.leg].data();
    // round and out of its sight still: the last steps with the others, all at once
    if (m.ready) {
        if (m.los || b.t - m.hit_at < 0.5f || g_squad.coming == 0 || b.t - m.ready_at > 6) m.ready = false, m.leg_at = m.moved_at = b.t, m.together = true, g_cost.joint++;
        else { Stop(m, b), Crouch(b, true), Face(b, m.known), m.moved_at = b.t; return; }
    } else if (m.plan == kFlank && Squads() && !m.together && m.leg + 1 >= m.route.size() && !m.los && g_squad.coming > 1 && Dist(b.at, to) < 14 && in > 1) {
        m.ready = true, m.ready_at = b.t;
        return;
    }
    Crouch(b, false);
    Go(m, b, to, true);
    // (the next one given 3.5 m before this one: no stop between them)
    const bool last = m.leg + 1 >= m.route.size(), there = m.moving && R32(b.mover + kMoverState) == 8 && Flat(b.at, to) < 4;
    if ((Flat(b.at, to) < (last ? 1.6f : 3.5f) && std::fabs(b.at[1] - to[1]) < 2.2f) || there) {
        if (m.leg + 1 < m.route.size()) m.leg++, m.refused = 0, m.leg_at = b.t;
        else { Stop(m, b), m.has_way = false; if (m.plan == kAmbush && !m.los) Enter(m, b, St::Wait); else if (contact) Engage(m, b); else Enter(m, b, St::Hunt); return; }
    }
    const float d = Dist(b.at, m.known);
    const int next = Nearest(Walk(), to, 2);
    const bool open = m.los && m.los_from >= 0 && b.t - m.los_from > 0.7f && m.kind != kShotgun && next >= 0 && size_t(next) < g_squad.view.size() && g_squad.view[size_t(next)] == 1;
    const bool met = open || m.los && (d < std::max(8.0f, m.route_dmin) || (b.t - m.hit_at < 0.3f && in > 1 && m.kind != kShotgun) || (W(m).perch && d < W(m).ideal * 1.6f && in > 2));
    const bool stuck = m.refused > 1 || b.t - m.moved_at > 3.5f || b.t - std::max({m.leg_at, m.since, m.ready_at}) > 9, gone = Dist(m.route.back().data(), m.known) > 40 + W(m).ideal;
    if (met || stuck || gone || in > 30) {
        static int told = 0;
        if (!met && told++ < 60)
            LOGR("ons ai: %08X its way ended at leg %zu of %zu, %.1f m from it: %s, refused %d, still %.1f s, mover %u, at %.1f %.1f %.1f for %.1f %.1f %.1f", b.ch, m.leg,
                 m.route.size(), double(Dist(b.at, to)), stuck ? "stuck" : gone ? "the player gone" : "too long", m.refused, double(b.t - m.moved_at),
                 R32(b.mover + kMoverState), double(b.at[0]), double(b.at[1]), double(b.at[2]), double(to[0]), double(to[1]), double(to[2]));
        if (stuck) {
            m.plan = kPush, m.bad.push_back(m.route.back());
            if (!m.los && m.moved_at > m.since + 1 && Dist(b.at, to) > 4) AddJam(b.at);
        }
        Stop(m, b), m.has_way = false;
        if (contact) Engage(m, b);
        else Enter(m, b, St::Hunt);
    }
}
// the shield: on at the player at a walk, its front to it, firing round the side
void OnAdvance(Mind& m, const Body& b, const Now& n) {
    [[maybe_unused]] const auto& [found, contact, reloading, in, clip] = n;
    Crouch(b, false);
    if (b.t - m.known_at > 8) { Enter(m, b, St::Hunt); return; }
    if (clip <= 0 && !reloading) G<uint8_t>(b.motor + kReload) = 1;
    const float d = Dist(b.at, m.known);
    const float feet[3] = {m.known[0], m.known[1] - 1.6f, m.known[2]};
    if (d > W(m).ideal && (!m.los || m.burst <= 0 || d > 14)) {
        if (!Go(m, b, feet, !m.los && d > 16) && m.refused > 2 && b.t - m.moved_at > 4) { m.refused = 0; Enter(m, b, St::Hunt); return; }
    } else Stop(m, b);
    if (m.los) Shoot(m, b, !m.moving);
    else if (d < 12) Face(b, m.known);
}
// the gun on where the player will come from, till it does
void OnWait(Mind& m, const Body& b, const Now& n) {
    [[maybe_unused]] const auto& [found, contact, reloading, in, clip] = n;
    Stop(m, b);
    // (its steps heard close by: up, the gun on it, before it's round the corner)
    const float near = Dist(b.at, g_read.was);
    uint32_t all[coop::kMaxPlayers + 1];
    float eyes[coop::kMaxPlayers + 1][3];
    const bool comes = near < 13 && Known(all, eyes) > 0 && Dist(g_read.was, m.known) < 25 && std::hypot(g_read.vel[0], g_read.vel[2]) > 1;
    if (comes) std::memcpy(m.watch, g_read.was, 12), std::memcpy(m.known, g_read.was, 12), m.known_at = m.heard_at = b.t;
    Crouch(b, !(near < 10 && b.t - m.heard_at < 3));
    if (clip * 2 < m.clip_max && !reloading && near > 15) G<uint8_t>(b.motor + kReload) = 1;
    if (m.los) {
        Shoot(m, b, true);
        if (!m.sprang && m.fired_at > m.since) m.sprang = true, g_cost.sprung++;
        if (m.bursts >= 2 || (b.t - m.hit_at < 0.2f && m.bursts > 0) || clip <= 0) { m.planned_at = std::min(m.planned_at, b.t - 5); Engage(m, b); }
        return;
    }
    Face(b, m.watch), Aim(m, b, m.watch);
    if (b.t - m.hit_at < 0.3f || in > (comes ? 16 : 9) || (m.fired_at > m.since && b.t - m.seen_at > 1.5f)) {
        m.planned_at = std::min(m.planned_at, b.t - 15);
        if (contact) Engage(m, b);
        else Enter(m, b, St::Hunt);
    }
}
void OnDodge(Mind& m, const Body& b, const Now& n) {
    [[maybe_unused]] const auto& [found, contact, reloading, in, clip] = n;
    Crouch(b, false);
    Go(m, b, m.way, true);
    if (Dist(b.at, m.way) < 0.9f || in > 2.6f || m.refused > 1) {
        Stop(m, b), m.has_spot = false, m.bomb_at = -1;
        if (contact) Engage(m, b);
        else Enter(m, b, St::Hunt);
    }
}
void OnBack(Mind& m, const Body& b, const Now& n) {
    [[maybe_unused]] const auto& [found, contact, reloading, in, clip] = n;
    Face(b, m.known);
    if (Dist(b.at, m.spot.at) < 0.5f) { Enter(m, b, St::Hide); return; }
    Go(m, b, m.spot.at, false);
    if (in > 3 || m.refused > 2) Enter(m, b, St::Hide), m.refused = 0;
}

// up high: out to the edge, a shot or two, back behind it to load; nowhere to step back to: down on a knee where it is. The
// mover sent straight there: there's no walking graph up on a roof
bool Straight(Mind& m, const Body& b, const float* to) {
    const uint32_t st = R32(b.mover + kMoverState);
    const bool same = m.moving && Dist(m.goal, to) < 0.2f;
    if (same && (Under(st) || st == 8)) return true;
    if (b.t - m.goal_at < 0.35f) return false;
    if (!m.moving) m.moved_at = b.t;
    m.goal_at = b.t, m.moving = true;
    std::memcpy(m.goal, to, 12);
    G<uint8_t>(b.mover + 0x35) = 1;
    static uint32_t buf = 0;
    if (!buf) buf = mem::AllocSystem(16, 16);
    const float v[4] = {to[0], to[1], to[2], 1};
    std::memcpy(HostPtr(buf), v, 16);
    static constexpr hle::Map kMap = hle::Make({hle::ecx, hle::eax, hle::stack, hle::stack});
    hle::Call(b.ctx, 0x18D4B0, kMap, {b.mover, buf, 1u, 0u});
    return true;
}
void OnNest(Mind& m, const Body& b) {
    const float in = b.t - m.nest_at;
    const int clip = b.Clip();
    const bool reloading = b.WeaponState() == 4, open = Dist(m.nest, m.nest_back) < 0.5f, rocket = m.kind == kRocket;
    auto step = [&](int s) {
        if (s == 2) m.burst = 0, m.bursts = 0, m.on_since = -1, m.pulled = false, m.next_burst = b.t;
        m.nest_step = s, m.nest_at = b.t, m.goal_at = -100;
        Stop(m, b);
    };
    // (it knows about where the player is: it looks out over all of it)
    if (!m.los && b.t - m.known_at > 1.5f) {
        uint32_t chars[coop::kMaxPlayers + 1];
        float eyes[coop::kMaxPlayers + 1][3], near = 1e9f;
        const int n = Known(chars, eyes);
        for (int i = 0; i < n; i++)
            if (const float d = Dist(b.at, eyes[i]); d < near) near = d, std::memcpy(m.known, eyes[i], 12);
        // (GHOST: about there, a new guess every 5 s)
        if (!n && b.t - m.roam_at > 5 && Players(chars, eyes))
            m.roam_at = b.t, m.known[0] = eyes[0][0] + U(-14, 14), m.known[1] = eyes[0][1], m.known[2] = eyes[0][2] + U(-14, 14);
    }
    if (m.los) m.blind = 0, m.dry = false;
    switch (m.nest_step) {
    case 0:
        Crouch(b, true);
        Face(b, m.known);
        if (clip * 2 < std::max(2, m.clip_max) && !reloading) G<uint8_t>(b.motor + kReload) = 1;
        if (reloading) m.rounds = -1;
        if (in > m.hide_for && clip > 0 && !reloading) step(open ? 2 : 1);
        break;
    case 1:
        Crouch(b, false);
        Straight(m, b, m.nest);
        if (Flat(b.at, m.nest) < 0.35f || in > 4 || (m.los && Flat(b.at, m.nest) < 1.0f)) step(2);
        break;
    case 2: {
        Crouch(b, false);
        Stop(m, b);
        if (m.los) Shoot(m, b, true);
        else Face(b, m.known), Aim(m, b, m.known);
        const bool hit = b.t - m.hit_at < 0.15f && in > 0.5f, blind = b.t - m.seen_at > 3 && in > 3;
        if (hit || blind || clip <= 0 || m.bursts >= (rocket ? 1 : 2) || in > 12) {
            if (blind && ++m.blind >= 2) m.dry = true;
            m.hide_for = (rocket ? U(4.0f, 6.5f) : U(1.4f, 2.8f)) * (hit ? 1.4f : 1.0f);
            step(open ? 0 : 3);
        }
        break;
    }
    default:
        Crouch(b, false);
        Straight(m, b, m.nest_back);
        if (Flat(b.at, m.nest_back) < 0.4f || in > 4) step(0);
    }
}

// away from a grenade that lands by it, after a moment to see it. True: running
bool Dodges(Mind& m, const Body& b) {
    if (!Squads() || m.kind == kShield || m.st == St::Dodge) return false;
    const std::array<float, 3>* near = nullptr;
    for (auto& g : g_bombs)
        if (Dist(g.data(), b.at) < 6.5f && std::fabs(g[1] - b.at[1]) < 2.5f) near = &g;
    if (!near) { m.bomb_at = -1; return false; }
    if (m.bomb_at < 0) {
        constexpr float kSees[4] = {0.35f, 0.55f, 0.7f, 0.85f};  // (some never see it)
        m.bomb_at = b.t + (U(0, 1) < kSees[std::clamp(Difficulty(), 0, 3)] ? S().react * U(0.6f, 1.3f) : 99);
    }
    if (b.t < m.bomb_at || g_lines < 8) return false;
    // the furthest from it of eight ways it can run, a way out of its line of blast better still
    float best = Dist(near->data(), b.at) + 1.5f;
    bool any = false;
    const float mid[3] = {b.at[0], b.at[1] + 0.9f, b.at[2]};
    for (int k = 0; k < 8; k++) {
        const float a = float(k) * 0.7854f, x = b.at[0] + std::sin(a) * 6, z = b.at[2] + std::cos(a) * 6;
        float y;
        const float far = Dist(near->data(), std::array<float, 3>{x, b.at[1], z}.data());
        if (far <= best || !Floor(b.ctx, x, b.at[1], z, y) || std::fabs(y - b.at[1]) > 1.2f) continue;
        g_lines--;
        if (const float to[3] = {x, y + 0.9f, z}; !Line(b.ctx, mid, to)) continue;
        best = far, any = true, m.way[0] = x, m.way[1] = y, m.way[2] = z;
    }
    if (!any) { m.bomb_at = b.t + 0.3f; return false; }
    std::memcpy(m.from, near->data(), 12);
    m.scan = -1, m.has_way = false;
    Enter(m, b, St::Dodge);
    g_cost.dodged++;
    return true;
}
// how long the player's gun has been on it, and its eyes off it
void Watched(Mind& m, const Body& b) {
    const float d = Dist(g_read.was, b.at);
    const bool aim = m.los && g_read.has && Eyed(b, b.at, std::clamp(60 / std::max(d, 1.0f), 2.5f, 9.0f));
    m.marked = aim ? m.marked + b.dt : std::max(0.0f, m.marked - b.dt * 2);
    m.unwatched = g_read.has && d < 60 && !Eyed(b, b.at, 55) ? m.unwatched + b.dt : 0;
}

// off its balance by a hard hit (user 2026-12-31): its aim goes, it goes back a step the way it was struck, and
// then it goes on with what it was at. Not again for a while: they fight as hard as they did
constexpr float kOffFor = 0.7f, kOffAgain = 6.0f;
bool Stumbles(Mind& m, const Body& b) {
    static const bool none = Dev("dev_ons_nostumble");
    const float off = b.t - m.off_at;
    if (off >= 0 && off < kOffFor) {
        Crouch(b, false);
        Stop(m, b);
        // (moved here: the game's own hit reaction holds it where it is, whatever the mover's told. Fast, then dying away)
        constexpr float kBack = 0.5f;
        if (const float x = off / kBack; m.has_way_off && x < 1) {
            float* at = &G<float>(b.ch + kCharPos);
            const float step = 2 * m.back / kBack * (1 - x) * std::min(b.dt, 0.05f);
            at[0] += m.shove[0] * step, at[2] += m.shove[2] * step;
        }
        Face(b, m.known);
        m.since += b.dt, m.moved_at = b.t;  // (its state's clock waits)
        return true;
    }
    if (m.off_at > 0 && off < 90 && !m.steadied) {  // up again: on with it, the aim to settle anew
        m.steadied = true;
        Stop(m, b);
        m.goal_at = -100, m.burst = 0, m.on_since = -1, m.next_burst = std::max(m.next_burst, b.t + 0.3f);
        static int told = 0;
        if (told++ < 40) LOGR("ons ai: %08X caught itself, %.2f m on", b.ch, double(Flat(b.at, m.off_from)));
    }
    if (none || m.knock <= 0 || b.t - m.hit_at > 0.05f || off < kOffAgain || !ragdoll::Enabled()) return false;
    float way[3], up = 1;
    if (!ragdoll::LastHit(b.ch, way, up)) return false;
    // (a leg shot from under it does it sooner; the big ones and the shield stand more)
    const float need = (up < 0.75f ? 0.16f : 0.28f) * (m.kind == kGunner || m.kind == kShield ? 2.0f : 1.0f) * m.hp0;
    if (m.knock < need) return false;
    m.off_at = b.t, m.steadied = false, m.goal_at = -100;
    std::memcpy(m.off_from, b.at, 12);
    std::memcpy(m.shove, way, 12);
    m.back = std::clamp(0.35f + 0.5f * m.knock / m.hp0, 0.45f, 0.8f);
    const float mid[3] = {b.at[0], b.at[1] + 0.7f, b.at[2]}, to[3] = {b.at[0] + way[0] * 1.2f, mid[1], b.at[2] + way[2] * 1.2f}, down[3] = {to[0], b.at[1] - 0.5f, to[2]};
    m.has_way_off = Line(b.ctx, mid, to) && !Line(b.ctx, to, down);  // (nothing in the way, and a floor there)
    ragdoll::Stumble(b.ch, way);
    coop::npcs::Stumbled(b.ch, way);
    game::TestEvent("onslaught_stumble");
    static int told = 0;
    if (told++ < 40) LOGR("ons ai: %08X off its balance: %.0f of %.0f, %.1f m up, kind %d, %s%s", b.ch, double(m.knock), double(m.hp0), double(up), m.kind, kStName[int(m.st)], m.has_way_off ? "" : ", no room to step");
    m.knock = 0;
    return true;
}

void Think(Mind& m, const Body& b) {
    if (m.hp0 == 0) m.hp0 = G<float>(b.ch + kCharHealth);
    Sense(m, b);
    if (Stumbles(m, b)) return;
    // (one with a sniper's or a rocketeer's ways where no walking graph is, another copy's nest: it stays and shoots from there)
    if (W(m).perch && !m.nested && b.t - m.off_graph > 2) {
        m.off_graph = b.t;
        const Graph& g = Walk();
        const int i = Nearest(g, b.at, 9);
        if (g.Ok() && (i < 0 || std::fabs(g.p[size_t(i)][1] - b.at[1]) > 2.4f)) m.nested = true, std::memcpy(m.nest, b.at, 12), std::memcpy(m.nest_back, b.at, 12), m.nest_at = b.t;
    }
    if (m.nested) {
        if (m.st != St::Nest) Enter(m, b, St::Nest);
        m.in_state[int(m.st)] += b.dt, g_cost.in[int(m.st)] += b.dt, g_cost.seen += m.los ? b.dt : 0;
        OnNest(m, b);
        return;
    }
    Watched(m, b);
    // (each its own time to think again: about as long as a decision takes to show)
    if (m.planned_at == 0 || (b.t - m.planned_at > 14 && (m.st == St::Hunt || m.st == St::Fight))) Decide(m, b);
    const bool found = SearchStep(m, b) && m.best.score < 1e8f;
    if (Dist(b.at, m.last) > 0.3f) m.moved_at = b.t, std::memcpy(m.last, b.at, 12);
    const bool contact = m.aware >= 1 && b.t - m.seen_at < 4;
    const float in = b.t - m.since;
    const int clip = b.Clip();
    if (m.st != St::Hide && clip > m.rounds) m.rounds = clip;
    const bool reloading = b.WeaponState() == 4;
    // badly hurt, once: back to cover further off, and it stays there
    if (!m.wounded && Squads() && m.hp < m.hp0 * 0.35f && m.kind != kShield && m.kind != kGunner && m.kind != kShotgun) {
        m.wounded = true;
        if (m.st != St::Hide && m.st != St::Back && m.st != St::ToCover && m.st != St::Hunt) {
            Stop(m, b);
            m.scan = -1, m.away = true;
            Search(m, b, false);
            Enter(m, b, St::Fight);
        }
    }
    Dodges(m, b);
    m.in_state[int(m.st)] += b.dt, g_cost.in[int(m.st)] += b.dt, g_cost.seen += m.los ? b.dt : 0;

    const Timed timed{3};
    const Now n{found, contact, reloading, in, clip};
    switch (m.st) {
    case St::Hunt: OnHunt(m, b, n); break;
    case St::Fight: OnFight(m, b, n); break;
    case St::ToCover: OnToCover(m, b, n); break;
    case St::Hide: OnHide(m, b, n); break;
    case St::Peek: OnPeek(m, b, n); break;
    case St::Push: OnPush(m, b, n); break;
    case St::Route: OnRoute(m, b, n); break;
    case St::Advance: OnAdvance(m, b, n); break;
    case St::Wait: OnWait(m, b, n); break;
    case St::Dodge: OnDodge(m, b, n); break;
    case St::Back: OnBack(m, b, n); break;
    case St::Nest: Enter(m, b, St::Hunt); break;
    }
}

}  // namespace

void Finish(bool on) {
    if (on != g_finish) g_finish = on;
}
// (from the director's WaysTo: the nearest point may be joined to nothing, or one that's only left, a ledge's: City Street's
// start and the cemetery's gave no place at all, 2026-12-31)
bool SpotOnGraph(const float* pl, float rmin, float rmax, float aim, bool (*good)(X86Context&, const float*), X86Context& ctx,
                 float* out) {
    static std::vector<WayIn> all;
    WaysTo(pl, 0, 200, all);
    std::erase_if(all, [&](const WayIn& w) { const float d = Dist(w.at, pl); return d < rmin || d > rmax; });
    std::shuffle(all.begin(), all.end(), g_rng);
    for (int pass = aim > -9 ? 0 : 1; pass < 2; pass++) {
        int tried = 0;
        for (const WayIn& w : all) {
            if (!pass && std::fabs(Wrap((std::atan2(w.at[0] - pl[0], w.at[2] - pl[2]) - aim) * kDeg)) > 40) continue;
            if (++tried > (pass ? 60 : 25)) break;  // (that side given up for any)
            float y;
            if (!Floor(ctx, w.at[0], w.at[1], w.at[2], y)) continue;
            const float c[3] = {w.at[0], y, w.at[2]};
            if (!good(ctx, c)) continue;
            std::memcpy(out, c, 12);
            return true;
        }
    }
    return false;
}

// the graph's biggest joined part (one-way links as joined): 1 for each of its points
const std::vector<uint8_t>& Main() {
    static std::vector<uint8_t> in;
    static uint32_t at = 0, count = 0, first = 0;
    const Graph& g = Walk();
    if (at == g.at && count == g.n && first == g.first && in.size() == g.n) return in;
    at = g.at, count = g.n, first = g.first;
    std::vector<int> part(g.n, -1), size, q;
    for (uint32_t s = 0; s < g.n; s++) {
        if (part[s] >= 0) continue;
        const int id = int(size.size());
        size.push_back(0), q.assign(1, int(s)), part[s] = id;
        while (!q.empty()) {
            const size_t i = size_t(q.back());
            q.pop_back(), size[size_t(id)]++;
            for (const auto* l : {&g.links[i], &g.back[i]})
                for (const auto& [k, len, link] : *l) if (part[size_t(k)] < 0) part[size_t(k)] = id, q.push_back(k);
        }
    }
    in.assign(g.n, 0);
    if (size.empty()) return in;
    const int best = int(std::max_element(size.begin(), size.end()) - size.begin());
    {
        std::vector<int> by = size;
        std::sort(by.rbegin(), by.rend());
        std::string s;
        for (size_t i = 0; i < std::min<size_t>(by.size(), 6); i++) s += " " + std::to_string(by[i]);
        LOGR("ons ai: the graph's parts:%s (%zu in all)", s.c_str(), by.size());
    }
    for (uint32_t i = 0; i < g.n; i++) in[i] = part[i] == best;
    return in;
}
void WaysTo(const float* pl, float wmin, float wmax, std::vector<WayIn>& out, bool from_it) {
    out.clear();
    const Graph& g = Walk();
    // the nearest points of its main part, in turn till one that can be walked to: some are only left (a ledge's: mission
    // 6's start had none leading to it, 2026-12-29)
    const auto& in = Main();
    std::vector<std::pair<float, int>> by;
    for (uint32_t i = 0; i < g.n && i < in.size(); i++) {
        if (!in[i]) continue;
        const float x = g.p[i][0] - pl[0], y = (g.p[i][1] - pl[1]) * 2, z = g.p[i][2] - pl[2], d = x * x + y * y + z * z;
        if (d < 900) by.push_back({d, int(i)});
    }
    const size_t few = std::min<size_t>(by.size(), 12);
    std::partial_sort(by.begin(), by.begin() + std::ptrdiff_t(few), by.end());
    for (size_t k = 0; k < few; k++) {
        const std::vector<float>& walk = Walked(g, by[k].second, wmax, !from_it);
        const float off = std::sqrt(by[k].first);
        out.clear();
        for (uint32_t i = 0; i < g.n; i++)
            if (walk[i] + off >= wmin && walk[i] + off < wmax) out.push_back({{g.p[i][0], g.p[i][1], g.p[i][2]}, walk[i] + off});
        if (out.size() >= 30) return;
    }
}
bool Clear(X86Context& ctx, const float* a, const float* b) { return Walkable(ctx, a, b); }
// can a player walk from one place to the other: a way there in the graph's own direction (an enemy drops off ledges, and
// its way back up is none), its ground looked along for steps no player gets up; one found is left out and looked round
float g_rise = 0.4f;  // the highest step, metres in 20 cm
bool PlayerWay(X86Context& ctx, const float* a, const float* b, bool (*floor)(X86Context&, float, float, float, float&)) {
    constexpr float kStep = 0.2f;
    static float rise = 0;
    const Graph& g = Walk();
    static std::vector<uint8_t> known;  // by link: 0 not looked at, 1 good, 2 too steep
    static uint32_t of = 0;
    if (known.size() != g.shut.size() || of != g.n || rise != g_rise) known.assign(g.shut.size(), 0), of = g.n, rise = g_rise;
    // a stretch gone straight: no step too high (what's blocked is CheckLinks' to say: LinksKnown)
    const auto climbs = [&](const float* u, const float* v) {
        const int n = std::max(1, int(std::ceil(std::hypot(v[0] - u[0], v[2] - u[2]) / kStep)));
        float was = u[1], y;
        for (int s = 0; s <= n; s++) {
            const float t = float(s) / float(n), h = u[1] + (v[1] - u[1]) * t;
            if (!floor(ctx, u[0] + (v[0] - u[0]) * t, h - 0.5f, u[2] + (v[2] - u[2]) * t, y)) y = h;
            if (s && y - was > g_rise) return false;
            was = y;
        }
        return true;
    };
    // a link that's shut is one straight line a body wide: a player steps round what it clips (2026-12-29: the wrecked
    // house's way in was shut, the user had walked in). By up to 1.2 m to a side, over a third, half or two thirds of it
    static std::vector<uint8_t> round;  // by link: 0 not looked at, 1 there's a way round, 2 none
    static uint32_t round_of = 0;
    if (round.size() != g.shut.size() || round_of != g.passes) round.assign(g.shut.size(), 0), round_of = uint32_t(g.passes);
    const auto steps_round = [&](const float* u, const float* v) {
        const float dx = v[0] - u[0], dz = v[2] - u[2], l = std::max(0.01f, std::hypot(dx, dz));
        for (const float side : {0.4f, -0.4f, 0.8f, -0.8f, 1.2f, -1.2f})
            for (const float t : {0.5f, 0.33f, 0.67f}) {
                float m[3] = {u[0] + dx * t - dz / l * side, u[1] + (v[1] - u[1]) * t, u[2] + dz * t + dx / l * side}, y;
                if (!floor(ctx, m[0], m[1] - 0.5f, m[2], y) || std::fabs(y - m[1]) > 0.6f) continue;
                m[1] = y;
                if (Walkable(ctx, u, m) && Walkable(ctx, m, v) && climbs(u, m) && climbs(m, v)) return true;
            }
        return false;
    };
    const int goal = Nearest(g, b, 4);
    // (an open street's points stand far apart: those to 30 m that can be gone straight to)
    std::vector<std::pair<float, int>> near_by, starts;
    for (uint32_t i = 0; i < g.n; i++) if (const float d = Dist(g.p[i].data(), a); d < 30) near_by.push_back({d, int(i)});
    std::sort(near_by.begin(), near_by.end());
    for (size_t k = 0; k < std::min<size_t>(near_by.size(), 60) && starts.size() < 6; k++)
        if (Walkable(ctx, a, g.p[size_t(near_by[k].second)].data()) && climbs(a, g.p[size_t(near_by[k].second)].data())) starts.push_back(near_by[k]);
    // (and off the start's own ledge: the nearest of the main part's points no higher than it, mission 1's 3 m over the street)
    const auto& in = Main();
    int below = 0;
    for (const auto& w : near_by) {
        if (below == 6 || w.first > 15) break;
        if (in[size_t(w.second)] && g.p[size_t(w.second)][1] < a[1] + 0.5f) starts.push_back(w), below++;
    }
    if (goal < 0 || starts.empty()) return false;
    static Heap q;
    std::vector<float> d(g.n);
    std::vector<std::pair<int, uint32_t>> back(g.n);
    for (int tries = 0; tries < 200; tries++) {
        std::fill(d.begin(), d.end(), 1e9f);
        q.v.clear();
        for (const auto& [far, i] : starts) back[size_t(i)] = {-1, 0}, q.Push(d[size_t(i)] = far, i);
        while (!q.v.empty()) {
            const auto [c, i] = q.Pop();
            if (c > d[size_t(i)]) continue;
            if (i == goal) break;
            for (const auto& [k, l, id] : g.links[size_t(i)])
                if (const float t = c + l + (g.shut[id] ? 2 : 0); (g.shut[id] ? g.shut[id] == 1 && round[id] != 2 : known[id] != 2) && t < d[size_t(k)]) back[size_t(k)] = {i, uint32_t(id)}, q.Push(d[size_t(k)] = t, k);
        }
        if (d[size_t(goal)] > 1e8f) return false;
        bool good = true;
        for (int i = goal; back[size_t(i)].first >= 0; i = back[size_t(i)].first) {
            const auto [p, id] = back[size_t(i)];
            if (g.shut[id]) {
                if (!round[id]) round[id] = steps_round(g.p[size_t(p)].data(), g.p[size_t(i)].data()) ? 1 : 2;
                if (round[id] == 2) good = false;
                continue;
            }
            if (!known[id]) {
                known[id] = climbs(g.p[size_t(p)].data(), g.p[size_t(i)].data()) ? 1 : 2;
            }
            if (known[id] == 2) good = false;
        }
        if (good) return true;
    }
    return false;
}
bool LinksKnown() { return Walk().passes > 0; }  // (each link looked along once: ten seconds into a level)
bool OnMain(const float* p) {
    const int i = Nearest(Walk(), p, 8);
    return i >= 0 && Main()[size_t(i)];
}
// the arena's middle (the point the graph's main part is nearest round) and how far its ground goes: all of it to 100 m,
// else what 95 in 100 of its points take, 160 m at most. False: no graph, or `at` isn't by it
bool Bounds(const float* at, float* c, float& r) {
    const Graph& g = Walk();
    const auto& in = Main();
    std::vector<int> all;
    for (uint32_t i = 0; i < g.n; i++) if (in[i]) all.push_back(int(i));
    if (all.size() < 20 || (at && Nearest(g, at, 40) < 0)) return false;
    const auto flat = [&](int a, int b) { return std::hypot(g.p[size_t(a)][0] - g.p[size_t(b)][0], g.p[size_t(a)][2] - g.p[size_t(b)][2]); };
    float best = 1e9f, far = 0;
    std::vector<float> d(all.size());
    for (size_t k = 0; k < all.size(); k += std::max<size_t>(1, all.size() / 200)) {
        for (size_t i = 0; i < all.size(); i++) d[i] = flat(all[k], all[i]);
        const size_t n = d.size() * 95 / 100;
        std::nth_element(d.begin(), d.begin() + std::ptrdiff_t(n), d.end());
        if (d[n] >= best) continue;
        best = d[n], far = *std::max_element(d.begin() + std::ptrdiff_t(n), d.end());
        std::memcpy(c, g.p[size_t(all[k])].data(), 12);
    }
    r = far + 10 <= 100 ? std::max(far + 10, 30.0f) : std::clamp(best + 10, 100.0f, 160.0f);
    return true;
}

bool On() {
    static const bool old = Dev("dev_onslaught_oldai"), fresh = Dev("dev_onslaught_newai");
    if (old || fresh) return fresh;
    return true;  // (the old one's option gone, user 2026-12-31)
}
bool Takes(int kind) {
    static const bool plain = Dev("dev_ons_nokinds");
    return kind >= 0 && kind < (plain ? 1 : int(std::size(kWay))) && On();
}

void Tick(X86Context& ctx) {
    if (!On()) return;
    Walk();
    const Timed timed{4};
    CheckLinks(ctx);
}
std::string Links(const float* at) {
    std::string s = std::to_string(g_graph.blocked) + " shut of " + std::to_string(g_graph.ends.size()) + ", " + std::to_string(g_graph.passes) + " passes\n";
    char b[120];
    for (size_t i = 0; i < g_graph.ends.size(); i++) {
        const float *p = g_graph.p[size_t(g_graph.ends[i][0])].data(), *q = g_graph.p[size_t(g_graph.ends[i][1])].data();
        if (Dist(p, at) < 5) std::snprintf(b, sizeof b, "%.1f,%.1f,%.1f > %.1f,%.1f,%.1f %s\n", double(p[0]), double(p[1]), double(p[2]), double(q[0]), double(q[1]), double(q[2]), g_graph.shut[i] ? "SHUT" : "open"), s += b;
    }
    return s;
}

// the shadow's way: the player's own distance, habits and gun
void Mirror(int gun) {
    const Read& r = g_read;
    Way w = kWay[kShadow];
    const bool shot = gun == kStepShotgun, rifle = gun == kStepSniper, heavy = gun == kStepHeavy;
    w.ideal = std::clamp(r.kill_d, shot ? 5.0f : rifle ? 20.0f : 8.0f, shot ? 9.0f : 40.0f);
    if (shot) w.range = 18, w.burst_lo = 1, w.burst_hi = 2, w.pause_lo = 0.5f, w.pause_hi = 0.8f;
    if (rifle) w.burst_lo = w.burst_hi = 1, w.pause_lo = 1.8f, w.pause_hi = 2.8f;
    if (heavy) w.burst_lo = 10, w.burst_hi = 18, w.error = 1.3f, w.press = true;
    const float rush = std::min(1.0f, r.rush * 1.6f);
    w.plan[kHold] = 0.4f + 1.4f * r.camp + 0.6f * r.far, w.plan[kFlank] = 0.6f + (NextPlace() ? 0.8f : 0.0f);
    w.plan[kPush] = 0.3f + 2.0f * rush, w.plan[kFallBack] = 0.4f * (1 - rush);
    w.plan[kAmbush] = 0.4f + 1.0f * r.camp, w.plan[kSuppress] = heavy ? 1.2f : 0.4f;
    g_shadow = w;
    LOGR("ons ai: the shadow: likes %.0f m, plans hold %.1f flank %.1f push %.1f back %.1f ambush %.1f press %.1f, reloads at %.0f%%", double(w.ideal), double(w.plan[0]),
         double(w.plan[1]), double(w.plan[2]), double(w.plan[3]), double(w.plan[4]), double(w.plan[5]), double(r.left * 100));
}
uint64_t FavouriteGun() {
    uint64_t best = 0;
    float most = 0;
    for (auto& [n, s] : g_read.guns) if (s > most) most = s, best = n;
    return best;
}
const char* Style() {
    const Read& r = g_read;
    const float rush = std::min(1.0f, r.rush * 1.6f), top = std::max({r.camp, rush, r.far, 0.25f});
    return top == r.camp ? "IT DIGS IN LIKE YOU" : top == rush ? "IT CHARGES LIKE YOU" : top == r.far ? "IT PICKS ITS SHOTS LIKE YOU" : "IT MOVES LIKE YOU";
}
int g_shadow_took = 0;  // the lives the shadow has had off the player
bool g_shadow_told = false;
bool ShadowTook() { return std::exchange(g_shadow_told, false); }
int ShadowLives() { return g_shadow_took; }

void Add(uint32_t ch, uint64_t name, int kind, float power, int gun) {
    Mind m;
    m.name = name, m.kind = kind, m.power = power, m.gun = gun;
    if (kind == kShadow) Mirror(gun);
    static int turn = 0;
    m.anchor = kind == kRifle && turn++ % 3 == 1;
    g_minds[ch] = std::move(m);
}
void Drop(uint32_t ch) {
    auto it = g_minds.find(ch);
    if (it == g_minds.end()) return;
    const uint32_t world = R32(layout::kWorld);
    if (world && (G<float>(ch + kCharHealth) <= 0 || R32(ch + kCharState) != 0)) Lived(it->second, &G<float>(ch + kCharPos), G<float>(world + 0x20));
    g_minds.erase(it);
}
void Moved(uint32_t ch) {
    auto it = g_minds.find(ch);
    if (it == g_minds.end()) return;
    Mind m;
    const Mind& o = it->second;
    m.name = o.name, m.kind = o.kind, m.power = o.power, m.gun = o.gun, m.hp0 = o.hp0, m.hp = o.hp, m.anchor = o.anchor;
    it->second = std::move(m);
}
void Nest(uint32_t ch, const float* at, const float* back) {
    Moved(ch);
    auto it = g_minds.find(ch);
    if (it == g_minds.end()) return;
    Mind& m = it->second;
    m.nested = true, m.hide_for = U(0.3f, 1.0f), m.clip_max = 1;
    std::memcpy(m.nest, at, 12), std::memcpy(m.nest_back, back, 12);
}
bool Nested(uint32_t ch) {
    auto it = g_minds.find(ch);
    return it != g_minds.end() && it->second.nested;
}
bool NestDry(uint32_t ch) {
    auto it = g_minds.find(ch);
    return it != g_minds.end() && it->second.nested && it->second.dry;
}
bool Pit(const float* p) {
    static std::vector<uint8_t> low;
    static uint32_t at = 0, count = 0, first = 0;
    const Graph& g = Walk();
    if (at != g.at || count != g.n || first != g.first || low.size() != g.n) {
        at = g.at, count = g.n, first = g.first, low.assign(g.n, 0);
        int all = 0;
        for (uint32_t i = 0; i < g.n; i++) {
            int near = 0, over = 0;
            for (uint32_t k = 0; k < g.n; k++) {
                const float x = g.p[k][0] - g.p[i][0], z = g.p[k][2] - g.p[i][2];
                if (x * x + z * z > 18 * 18) continue;
                near++, over += g.p[k][1] > g.p[i][1] + 2.8f;
            }
            all += low[i] = over * 10 > near * 6;
        }
        if (all) LOGR("ons ai: %d of the graph's %u points are down in a ditch or under something", all, g.n);
    }
    const int i = Nearest(g, p, 8);
    return i >= 0 && low[size_t(i)];
}
bool Runs(uint32_t ch) { return !g_minds.empty() && g_minds.count(ch) != 0; }
uint32_t Target(uint32_t ch) {
    auto it = g_minds.find(ch);
    return it != g_minds.end() && it->second.los ? it->second.target : 0;
}
bool Lost(uint32_t ch) {
    auto it = g_minds.find(ch);
    return it != g_minds.end() && it->second.lost;
}
void Reset() { g_minds.clear(), g_jams.clear(), g_graph = Graph{}, g_team_at = -100, g_frame = -1, g_squad = Squad{}, g_learn = Learn{}, g_read = Read{}, g_danger.clear(), g_bombs.clear(), g_hurt_by = 0, g_shadow_took = 0, g_shadow_told = false; }

std::unordered_map<uint64_t, std::pair<int, float>> g_hurts;
void Blast(float lost, float power) {
    g_learn.lost += std::max(0.0f, lost);
    static int told = 0;
    if (told++ < 60) LOGR("ons ai: the player in a blast: %.0f lost, power %.1f", double(lost), double(power));
}
// what an enemy's round takes, by the difficulty (a rifle's 26 of 1200, the sniper's 200, the M249's 50-70, a SPAS shot
// up to 100: the game's own are the same at every difficulty)
float Harm(uint32_t by) {
    auto it = by ? g_minds.find(by) : g_minds.end();
    if (it == g_minds.end()) return 1;
    constexpr float kBy[4] = {0.65f, 1.0f, 1.2f, 1.4f};
    return kBy[std::clamp(Difficulty(), 0, 3)] * it->second.power;
}
// how much more of a kind the next ones should be, against how this player fights
float Want(int kind) {
    if (!On() || !Learns()) return 1;
    const Read& r = g_read;
    const float s = Sure(), camp = r.camp * s, rush = std::min(1.0f, r.rush * 1.6f) * s, far = r.far * s, near = r.near * s;
    switch (kind) {
    case kShotgun: return 1 + 1.2f * rush;
    case kSniper: return 1 + 1.0f * far + 0.4f * near;
    case kGunner: return 1 + 1.0f * rush + 0.8f * near;
    case kRocket: return 1 + 2.0f * camp;
    case kCommando: return 1 + 1.0f * camp + 0.5f * far;
    case kShield: return 1 + 0.8f * far + 0.6f * rush;
    default: return 1;
    }
}
void Died() {
    g_learn.died = true;
    if (auto it = g_minds.find(g_hurt_by); it != g_minds.end() && it->second.kind == kShadow) g_shadow_took++, g_shadow_told = true;
}
void Hurt(uint32_t by, float lost) {
    if (!by) return;  // (god mode: hits, nothing lost)
    g_hurt_by = by;
    auto& [n, sum] = g_hurts[Name(by + 8)];
    n++, sum += lost;
    const float worth = lost > 0 ? lost : 26;  // (26 a bullet on normal)
    g_learn.lost += worth;
    if (auto it = g_minds.find(by); it != g_minds.end()) {
        it->second.hits += worth / 26;
        g_learn.hit_from += (std::min(45.0f, Dist(&G<float>(by + kCharPos), it->second.known)) - g_learn.hit_from) * 0.08f;
    }
}
std::string Hurts() {
    std::string s;
    char b[80];
    for (auto& [name, h] : g_hurts) std::snprintf(b, sizeof b, "%016llX hits=%d lost=%.0f\n", (unsigned long long)name, h.first, double(h.second)), s += b;
    return s.empty() ? "none" : s;
}

std::string Learnt() {
    const Learn& l = g_learn;
    const Read& r = g_read;
    char b[500];
    std::snprintf(b, sizeof b, "\n  peek=%.1f dies=%.0f hits=%.0f range=%.1f edge=%.2f nades=%.2f lost=%.0f camped=%.0f deaths=%zu\n"
                  "  player: put=%.2f rush=%.2f far=%.2f close=%.2f several=%.2f reloads=%d left=%.2f clip=%d/%d soon=%d places=%zu next=%s watched=%.0f sure=%.2f",
                  double(l.peek), double(l.die_at), double(l.hit_from), double(l.range), double(l.edge), double(l.nades), double(l.lost), double(l.camped),
                  l.deaths.size(), double(r.camp), double(r.rush), double(r.far), double(r.near), double(r.blast), r.reloads, double(r.left), r.clip,
                  r.clip_max, int(r.soon), r.places.size(), NextPlace() ? "known" : "-", double(r.watched), double(Sure()));
    return "wave=" + std::to_string(l.wave) + " worth" + Worths() + b;
}

std::string Lines() {
    char c[100];
    std::snprintf(c, sizeof c, "# %u turns, %.1f us each, the worst %.0f\n", g_cost.turns,
                  double(g_cost.turns ? g_cost.us / float(g_cost.turns) : 0), double(g_cost.worst));
    std::string s = c;
    s.pop_back();
    for (int i = 0; i < kStates; i++) std::snprintf(c, sizeof c, " %s %.0f", kStName[i], double(g_cost.in[i])), s += c;
    std::snprintf(c, sizeof c, " | in sight %.0f s, rounds %d (%d pressing), routes %d, grenades %d\n", double(g_cost.seen), g_cost.rounds, g_cost.pressed,
                  g_cost.routes, g_cost.nades);
    s += c;
    s.pop_back(), s += ", decided";
    for (int p = 0; p < kPlans; p++) s += std::string(" ") + kPlanName[p] + " " + std::to_string(g_cost.picks[p]);
    s += ", sprung " + std::to_string(g_cost.sprung) + ", joined " + std::to_string(g_cost.joint) + ", ducked " + std::to_string(g_cost.ducked) + ", dodged " + std::to_string(g_cost.dodged) + ", told " + std::to_string(g_cost.told);
    for (int k = 0; k < 7; k++) std::snprintf(c, sizeof c, "%s %.0f", k ? "" : ", worst squad/look/search/state/links/path/route", double(g_cost.slow[k])), s += c;
    std::snprintf(c, sizeof c, ", searches %d (%d in vain) %.2f s each\n", g_cost.scans, g_cost.scan_none, double(g_cost.scan_s) / std::max(1, g_cost.scans)), s += c;
    g_cost = {};
    for (auto& [ch, m] : g_minds) {
        const uint32_t ctl = R32(ch + kCharControl), w = R32(ch + kCharWeapon), barrel = w ? R32(w + kWeaponBarrel) : 0;
        if (!ctl) continue;  // (one just gone)
        const float* p = &G<float>(ch + kCharPos);
        char b[500];
        std::snprintf(b, sizeof b,
                      "%08X %s kind=%d plan=%s hits=%.0f aware=%.1f los=%d mover=%u crouch=%u fire=%u ws=%u clip=%d peeks=%d fired=%d hp=%.0f yaw=%.0f pitch=%.0f "
                      "d=%.1f at=%.1f,%.1f,%.1f goal=%.1f,%.1f,%.1f times=%.1f/%.1f/%.1f/%.1f/%.1f/%.1f/%.1f/%.1f/%.1f/%.1f stack=%u ready=%d\n",
                      ch, kStName[int(m.st)], m.kind, kPlanName[m.plan], double(m.hits), double(m.aware), int(m.los), R32(ctl + kMover + kMoverState),
                      G<uint8_t>(ch + 0x3A1), G<uint8_t>(ctl + kCtlFire), w ? R32(w + kWeaponState) : 99,
                      barrel ? G<int16_t>(barrel + 0x18) : -1, m.peeks, m.fired, double(G<float>(ch + kCharHealth)),
                      double(G<float>(ctl + kCtlYaw)), double(G<float>(ctl + kCtlPitch)), double(Dist(p, m.known)), double(p[0]),
                      double(p[1]), double(p[2]), double(m.goal[0]), double(m.goal[1]), double(m.goal[2]), double(m.in_state[0]), double(m.in_state[1]), double(m.in_state[2]),
                      double(m.in_state[3]), double(m.in_state[4]), double(m.in_state[5]), double(m.in_state[6]), double(m.in_state[7]), double(m.in_state[8]), double(m.in_state[9]), R32(ctl + kBrain + 0x4C0),
                      int(G<int8_t>(ctl + 0xD25)));
        s += b;
    }
    return s.empty() ? "none" : s;
}

// the brain's turn: false, not one of ours (or dying: the game's own then)
bool Turn(X86Context& ctx, uint32_t brain) {
    if (g_minds.empty()) return false;
    const uint32_t ctl = brain - kBrain, ch = R32(ctl + kCtlChar), world = R32(layout::kWorld);
    auto it = g_minds.find(ch);
    if (it == g_minds.end() || !world) return false;
    Mind& m = it->second;
    if (R32(ch + kCharState) != 0 || Name(ch + 8) != m.name || G<float>(ch + kCharHealth) <= 0) return false;
    W32(brain + kBrainEvents, 0);  // (what it would have been told, never read: the list has no end of its own)
    Body b{ctx, ch, ctl, ctl + kMotor, ctl + kMover, R32(ch + kCharWeapon), G<float>(world + 0x20), G<float>(world + 0x1C),
           &G<float>(ch + kCharPos)};
    if (b.t != g_frame) {
        g_frame = b.t, g_lines = 14, g_heavy = 1;
        if (Wave() != g_learn.wave) NextWave(Wave());
        SquadTick(ctx, b.t, b.dt);
    }
    if (m.since == 0) m.since = m.moved_at = b.t, m.scan_done = b.t - 10;
    // its gun got ready once, as action 31 does (0x19D505: the waiting entry's vf +4 with the character)
    const uint32_t list = R32(ctl + 0xD20);
    const int8_t i = G<int8_t>(ctl + 0xD25);
    if (list && i >= 0 && uint32_t(i) < R32(list + 8) && R32(R32(list) + uint32_t(i) * 4)) {
        const uint32_t e = R32(R32(list) + uint32_t(i) * 4);
        static int told = 0;
        if (told++ < 20) LOGR("ons ai: %08X gun entry %d %08X readied", ch, i, e);
        static constexpr hle::Map kMap = hle::Make({hle::ecx, hle::stack});
        hle::Call(ctx, R32(R32(e) + 4), kMap, {e, ch});
    }
    // (the motor keeps the trigger and the aim's direction till told otherwise)
    G<uint8_t>(b.motor + kFire) = 0;
    m.clip_max = std::max(m.clip_max, b.Clip());
    const auto from = std::chrono::steady_clock::now();
    Think(m, b);
    const float us = std::chrono::duration<float, std::micro>(std::chrono::steady_clock::now() - from).count();
    g_cost.turns++, g_cost.us += us, g_cost.worst = std::max(g_cost.worst, us);
    return true;
}

}  // namespace onslaught::ai

// BODY ARMOR: what the hit took off the health and the armor together, off the armor first
static void ArmorBack(uint32_t me, float was, float armor) {
    float& now = G<float>(me + 0x2F0);
    const float took = was + armor - now;
    onslaught::ArmorTook(took);
    if (armor > 0 && now > 0) now = std::min(was, now);
}

static void AngelBack(uint32_t me, float angel) {
    float& now = G<float>(me + 0x2F0);
    if (angel <= 0 || now <= 0) return;
    now -= angel;
    if (now > 0) return;
    now = onslaught::FullHealth() * 0.25f;
    onslaught::AngelSaved();
}

// 0x1ED990: the player takes damage (its class's 0x1E74B0, the same seven arguments, the attacker the sixth): counted
// by attacker for the test channel ("onslaught hurts")
X86_EXTERN_FUNC(__imp__sub_001ED990);
X86_FUNC(sub_001ED990) {
    const uint32_t me = ctx.ecx, by = R32(ctx.esp + 0x18);
    const float was = me ? G<float>(me + 0x2F0) : 0;
    G<float>(ctx.esp + 0xC) *= onslaught::ai::Harm(by) * onslaught::Vest();  // (the third argument, [ebp+0x10] in there: the damage)
    const float armor = me && was > 0 ? onslaught::Armor() : 0;  // (on top of the health for the hit: it goes first)
    const float angel = me && was > 0 ? onslaught::Angel() : 0;  // (GUARDIAN ANGEL: lent for the hit, taken back)
    const float share = me && was > 0 ? onslaught::Frail() : 1;  // (the hit taken on that much of it all, then put back in full's terms)
    if (armor > 0 || angel > 0 || share < 1) G<float>(me + 0x2F0) = (was + armor + angel) * share;
    __imp__sub_001ED990(ctx, base);
    if (!me) return;
    if (share < 1 && G<float>(me + 0x2F0) > 0) G<float>(me + 0x2F0) = std::min(was + armor + angel, G<float>(me + 0x2F0) / share);
    AngelBack(me, angel);
    ArmorBack(me, was, armor);
    onslaught::ai::Hurt(by, was - G<float>(me + 0x2F0));
    onslaught::Hurt(by, was + armor - G<float>(me + 0x2F0) - onslaught::Armor(), was > 0 && G<float>(me + 0x2F0) <= 0);
    if (was > 0 && G<float>(me + 0x2F0) <= 0) onslaught::ai::Died();
}

// 0x1ED2B0: the player in a blast (its class's 0x1DF830, thiscall, ret 0x10 by its own end): a grenade's or a rocket's
X86_EXTERN_FUNC(__imp__sub_001ED2B0);
X86_FUNC(sub_001ED2B0) {
    const uint32_t me = ctx.ecx;
    const float was = me ? G<float>(me + 0x2F0) : 0, power = G<float>(ctx.esp + 0xC);
    const float armor = me && was > 0 ? onslaught::Armor() : 0;
    const float angel = me && was > 0 ? onslaught::Angel() : 0;
    const float share = me && was > 0 ? onslaught::Frail() : 1;  // (the hit taken on that much of it all, then put back in full's terms)
    if (armor > 0 || angel > 0 || share < 1) G<float>(me + 0x2F0) = (was + armor + angel) * share;
    __imp__sub_001ED2B0(ctx, base);
    if (!me) return;
    if (share < 1 && G<float>(me + 0x2F0) > 0) G<float>(me + 0x2F0) = std::min(was + armor + angel, G<float>(me + 0x2F0) / share);
    AngelBack(me, angel);
    float& now = G<float>(me + 0x2F0);
    if (onslaught::Boom() && now > 0) now = was + armor;  // (CHAIN REACTION's own blast)
    if (now > 0 && now < was + armor) now = std::max(1.0f, now + (was + armor - now) * (1 - onslaught::Vest()));
    ArmorBack(me, was, armor);
    onslaught::ai::Blast(was - now, power);
    onslaught::Hurt(0, was - now, was > 0 && now <= 0);
}

// 0x195A00: the brain's tick (eax the brain)
X86_EXTERN_FUNC(__imp__sub_00195A00);
X86_FUNC(sub_00195A00) {
    const uint32_t brain = ctx.eax;
    const uint32_t esi = ctx.esi, edi = ctx.edi, ebx = ctx.ebx, ebp = ctx.ebp, esp = ctx.esp;
    if (onslaught::ai::Turn(ctx, brain)) {
        ctx.esi = esi, ctx.edi = edi, ctx.ebx = ebx, ctx.ebp = ebp, ctx.esp = esp + 4;
        return;
    }
    ctx.eax = brain;
    __imp__sub_00195A00(ctx, base);
}
