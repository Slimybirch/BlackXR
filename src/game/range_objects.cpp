// The shooting range's things to shoot at (user 2026-12-24: "cans, bottles, glass windows, things like that, that can be
// shot at that will move. Then make little metal rifle range targets"): the game's own props break but none is knocked
// about, so these are ours, their shapes, movement and sounds all made here (tools/range_models.py, below).
//
// Bullets: every one of the player's goes through 0x1DB7B0 (coop_shots.cpp), a shotgun's pellets one by one, with the
// muzzle and way it leaves the hand by. Its line is tried against the objects there and then, the world's own walls
// before them (0x1DAFF0), and what it meets is hit after the time the bullet takes to get there. Steel cuts the bullet's
// range short: nothing behind it is hit.
// Everything's in fixed arrays on the game thread; the renderer takes a copy of the list of what to draw.
#include "game/range_objects.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "core/log.h"
#include "game/layout.h"
#include "game/metal_hits.h"
#include "game/range_extra.h"
#include "game/range_models.h"
#include "game/vr_lights.h"
#include "sound/host_voice.h"

using namespace kernel;

namespace weapons { std::string HeldCode(); }  // weapons.cpp
namespace game { bool VrHandWorld(int hand, float* at, float* vel); }  // vr_gun.cpp

namespace range {
namespace {

namespace mdl = range_models;

constexpr float kPi = 3.14159265f, kGravity = 9.81f, kSpeedOfSound = 343.0f;
constexpr uint32_t kFrameCount = 0x2F4368;
constexpr uint32_t kWorldLevel = 0x5AEC;

struct V {
    float x = 0, y = 0, z = 0;
};
V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V operator*(V a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float Dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V Cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Len(V a) { return std::sqrt(Dot(a, a)); }
V Norm(V a) { float l = Len(a); return l > 1e-9f ? a * (1 / l) : V{0, 0, 0}; }
float g_last[8];  // (tests) the last bullet: from, way, range, speed
int g_bullets = 0;
bool Finite(V a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }

// a frame: its axes in the world and its place
struct M {
    V x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}, p;
    V Out(V a) const { return p + x * a.x + y * a.y + z * a.z; }
    V Way(V a) const { return x * a.x + y * a.y + z * a.z; }
    V In(V a) const { V d = a - p; return {Dot(d, x), Dot(d, y), Dot(d, z)}; }
    V InWay(V d) const { return {Dot(d, x), Dot(d, y), Dot(d, z)}; }
};
M Mul(const M& a, const M& b) { return {a.Way(b.x), a.Way(b.y), a.Way(b.z), a.Out(b.p)}; }
// turned by w (radians, about its own way) and squared up again
void Turn(M& m, V w) {
    float a = Len(w);
    if (a < 1e-7f) return;
    V n = w * (1 / a);
    float c = std::cos(a), s = std::sin(a);
    auto r = [&](V v) { return v * c + Cross(n, v) * s + n * (Dot(n, v) * (1 - c)); };
    m.x = Norm(r(m.x));
    m.y = r(m.y);
    m.y = Norm(m.y - m.x * Dot(m.x, m.y));
    m.z = Cross(m.x, m.y);
}

uint32_t g_seed = 0x2545F491u;
float Rnd() {  // 0..1
    g_seed ^= g_seed << 13, g_seed ^= g_seed >> 17, g_seed ^= g_seed << 5;
    return float(g_seed >> 8) / 16777216.0f;
}
float Rnd(float a, float b) { return a + (b - a) * Rnd(); }

// ---- the objects

constexpr int kMarks = 14;
struct Mark {
    V at, n;       // in the plate's or can's own frame
    float r = 0, turn = 0;
    uint8_t kind = 0;  // 1 lead, 2 a hole, 0 none
};
struct Obj {
    ObjPlace place{};
    M base;            // where it stands, facing its front
    float sun = 1;     // the sky's light reaches it
    float seed = 0;
    bool down = false;
    // steel: the swing about its bolt (radians, the bottom away from the shooter +) and the twist
    float swing = 0, swing_v = 0, twist = 0, twist_v = 0;
    bool still = true;
    // a can: its middle and axes, how fast
    M body;
    V v, w;
    bool awake = false;
    float quiet = 0;
    Mark marks[kMarks];
    int next_mark = 0;
};
Obj g_obj[kMaxObjects];
int g_count = 0;
int g_level = -1;
bool g_lit = false;  // the sun's way to each tried
std::atomic<bool> g_on{false};

struct Shard {
    bool on = false, rest = false;
    uint8_t mesh = 0;
    M m;
    V v, w;
    float age = 0, life = 0, floor = 0;
    float tint[3] = {1, 1, 1};
    float sun = 1;
};
constexpr int kMaxShards = 160;
Shard g_shard[kMaxShards];
int g_next_shard = 0;

// a hit on its way: the bullet's flight, then done
struct Due {
    float in = 0;  // s
    int obj = -1;
    V at, dir;     // world
    V local;       // on the plate, in its own frame
    float push = 0;  // N s
    float distance = 0;
};
constexpr int kMaxDue = 96;
Due g_due[kMaxDue];
int g_dues = 0;

ObjHit g_hits[48];
int g_hit_count = 0;

bool Fixed(ObjKind k) { return k == ObjKind::Board || k == ObjKind::Bench || k == ObjKind::Wall; }
bool IsSteel(ObjKind k) { return k == ObjKind::Steel || k == ObjKind::SteelSmall; }
float Scale(ObjKind k) { return k == ObjKind::SteelSmall ? 0.5f : 1.0f; }
float Pivot(ObjKind k) { return k == ObjKind::SteelSmall ? 1.20f : 1.35f; }
constexpr float kPlateT = 0.00475f;  // half the plate's thickness
constexpr float kBottleR = 0.0305f, kBottleH = 0.245f;

// a can: one of the game's paint tins, else ours
int Tin(const Obj& o) { return int(&o - g_obj) / 2 % 3; }
bool IsTin(const Obj& o) { return HasMesh(mdl::kTin0 + Tin(o)); }
float CanR(const Obj& o) { return IsTin(o) ? kTinR : 0.033f; }
float CanH(const Obj& o) { return IsTin(o) ? g_tin_h[Tin(o)] : 0.122f; }

// the concrete wall's back, in its own frame: its foot, the slope over it, its upright (height, how far out) from the ground
constexpr float kWallFace[4][2] = {{0, 0.573f}, {0.44f, 0.573f}, {0.90f, 0.268f}, {3.70f, 0.268f}};

M PlateFrame(const Obj& o) {
    const float c = std::cos(o.swing), s = std::sin(o.swing), tc = std::cos(o.twist), ts = std::sin(o.twist);
    M sw;  // about x: a point under the bolt goes back (-z) with +swing
    sw.y = {0, c, s}, sw.z = {0, -s, c}, sw.p = {0, Pivot(o.place.kind), 0};
    M tw;
    tw.x = {tc, 0, -ts}, tw.z = {ts, 0, tc};
    return Mul(o.base, Mul(sw, tw));
}

bool OnPlate(float x, float y, float k) {
    x = std::fabs(x) / k, y /= k;
    constexpr int n = int(std::size(mdl::kPlateHalf));
    if (y > mdl::kPlateHalf[0][1] || y < mdl::kPlateHalf[n - 1][1]) return false;
    for (int i = 0; i + 1 < n; i++) {
        const float *a = mdl::kPlateHalf[i], *b = mdl::kPlateHalf[i + 1];
        if (y <= a[1] && y >= b[1]) return x <= a[0] + (b[0] - a[0]) * (a[1] - y) / std::max(a[1] - b[1], 1e-6f);
    }
    return false;
}

// a line (o, unit d) against a capped cylinder along y from y0 to y1, grown by a bullet's own half width; the way in
bool Cylinder(V o, V d, float r, float y0, float y1, float& t) {
    r += 0.004f;
    float best = 1e9f;
    const float a = d.x * d.x + d.z * d.z, b = o.x * d.x + o.z * d.z, c = o.x * o.x + o.z * o.z - r * r;
    if (a > 1e-9f) {
        const float q = b * b - a * c;
        if (q < 0) return false;
        const float s = (-b - std::sqrt(q)) / a, y = o.y + d.y * s;
        if (s > 0 && y >= y0 && y <= y1) best = s;
    }
    if (std::fabs(d.y) > 1e-6f)
        for (float y : {y0, y1}) {
            const float s = (y - o.y) / d.y, px = o.x + d.x * s, pz = o.z + d.z * s;
            if (s > 0 && s < best && px * px + pz * pz <= r * r) best = s;
        }
    if (best > 1e8f) return false;
    t = best;
    return true;
}

// a line against an object: how far along it is met, and where on it (the plate's own frame)
bool Meet(const Obj& o, V from, V dir, float& t, V& local) {
    const ObjKind kind = o.place.kind;
    if (kind == ObjKind::Board) return false;
    if (kind == ObjKind::Bench) {
        // its top boards
        const V a = o.base.In(from), d = o.base.InWay(dir);
        const float lo[3] = {-mdl::kBenchHalfW, mdl::kBenchTop - 0.035f, -mdl::kBenchHalfD}, hi[3] = {mdl::kBenchHalfW, mdl::kBenchTop, mdl::kBenchHalfD};
        const float p[3] = {a.x, a.y, a.z}, w[3] = {d.x, d.y, d.z};
        float in = 0, out = 1e9f;
        for (int i = 0; i < 3; i++) {
            if (std::fabs(w[i]) < 1e-7f) { if (p[i] < lo[i] || p[i] > hi[i]) return false; continue; }
            const float u = (lo[i] - p[i]) / w[i], v = (hi[i] - p[i]) / w[i];
            in = std::max(in, std::min(u, v)), out = std::min(out, std::max(u, v));
        }
        if (in >= out || in <= 0) return false;
        t = in, local = a + d * t;
        return true;
    }
    if (kind == ObjKind::Wall) {
        const V a = o.base.In(from), d = o.base.InWay(dir);
        for (int i = 0; i < 3; i++) {
            const float *l = kWallFace[i], *h = kWallFace[i + 1];
            const V n = Norm({0, l[1] - h[1], h[0] - l[0]});
            const float k = Dot(d, n);
            if (k > -1e-5f) continue;
            const float u = Dot(V{0, l[0], l[1]} - a, n) / k;
            const V at = a + d * u;
            if (u <= 0 || at.y < l[0] || at.y > h[0] || std::fabs(at.x) > kWallHalf) continue;
            t = u, local = at;
            return true;
        }
        return false;
    }
    if (IsSteel(kind)) {
        const M m = PlateFrame(o);
        const V a = m.In(from), d = m.InWay(dir);
        if (std::fabs(d.z) < 1e-5f) return false;
        t = ((d.z < 0 ? kPlateT : -kPlateT) - a.z) / d.z;
        local = a + d * t;
        return t > 0 && OnPlate(local.x, local.y, Scale(kind));
    }
    if (kind == ObjKind::Can) {
        const V a = o.body.In(from), d = o.body.InWay(dir);
        if (!Cylinder(a, d, CanR(o), -CanH(o) / 2, CanH(o) / 2, t)) return false;
        local = a + d * t;
        return true;
    }
    if (o.down) return false;
    const V a = o.base.In(from), d = o.base.InWay(dir);
    if (kind == ObjKind::Bottle) {
        float s = 1e9f, u;
        if (Cylinder(a, d, kBottleR, 0, 0.165f, u)) s = u;
        if (Cylinder(a, d, 0.0155f, 0.165f, kBottleH, u)) s = std::min(s, u);
        if (s > 1e8f) return false;
        t = s;
    } else {
        if (std::fabs(d.z) < 1e-5f) return false;
        t = -a.z / d.z;
        const V p = a + d * t;
        if (t <= 0 || std::fabs(p.x) > mdl::kPaneHalfW || std::fabs(p.y - mdl::kPaneY) > mdl::kPaneHalfH) return false;
    }
    local = a + d * t;
    return true;
}

// the static world's own line test (0x1DAFF0, as ragdoll.cpp's): how far along it is met, or -1
// all: the props and characters too, not the player (as the reticle's ray, vr_gun.cpp)
float WorldRay(X86Context& ctx, V from, V to, bool all = false) {
    const uint32_t world = R32(layout::kWorld);
    if (!world) return -1;
    static uint32_t buf = 0;
    if (!buf) buf = mem::AllocSystem(256, 16);
    std::memset(HostPtr(buf), 0, 256);
    std::memcpy(HostPtr(buf), &from, 12);
    std::memcpy(HostPtr(buf + 16), &to, 12);
    static constexpr hle::Map kMap = hle::Make({hle::eax, hle::ecx, hle::stack, hle::stack, hle::stack, hle::stack, hle::stack});
    if (!(hle::Call(ctx, 0x1DAFF0, kMap, {buf, buf + 16, world, all ? 0x47u : 1u, all ? world + layout::kWorldPlayer : 0u, all ? 1u : 0u, buf + 32}) & 0xFF)) return -1;
    V at;
    std::memcpy(&at, HostPtr(buf + 32), 12);
    return Len(at - from);
}
// the floor under a place, or a long way down
float Floor(X86Context& ctx, V at, float up = 0.15f) {
    const V a = at + V{0, up, 0}, b = at - V{0, 6, 0};
    const float t = WorldRay(ctx, a, b);
    return t < 0 ? at.y - 50 : a.y - t;
}

// a bench under a place, its top not above it: the place's floor, else the one given
float Shelf(V at, float floor) {
    for (int i = 0; i < g_count; i++) {
        const Obj& o = g_obj[i];
        if (o.place.kind != ObjKind::Bench) continue;
        const V l = o.base.In(at);
        if (std::fabs(l.x) < mdl::kBenchHalfW && std::fabs(l.z) < mdl::kBenchHalfD && l.y > mdl::kBenchTop - 0.03f)
            floor = std::max(floor, o.base.p.y + mdl::kBenchTop);
    }
    return floor;
}

// ---- the sounds: a plate's the user's own clips (assets_audio/metal_hits.bin), glass and a can made once here

constexpr uint32_t kRate = 24000;
struct Clip {
    std::vector<int16_t> pcm;
    float min_dist = 5, volume = 1;
    uint32_t rate = kRate;
};
Clip g_can, g_can_floor, g_glass, g_pane;

void Finish(Clip& c, std::vector<float>& s, float peak) {
    float top = 1e-6f;
    for (float x : s) top = std::max(top, std::fabs(x));
    const size_t fade = std::min<size_t>(s.size(), 600);
    c.pcm.resize(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        const float end = s.size() - i < fade ? float(s.size() - i) / float(fade) : 1.0f;
        c.pcm[i] = int16_t(std::clamp(s[i] / top * peak * end, -1.0f, 1.0f) * 32000);
    }
}

void MakeCan(Clip& c, float pitch, float tau, int knocks) {
    static constexpr float kMode[] = {1150, 1730, 2480, 3320, 4510, 5900, 7600};
    std::vector<float> s(size_t(0.28f * kRate));
    for (int k = 0; k < knocks; k++) {
        const size_t from = k ? size_t(Rnd(0.02f, 0.07f) * float(k) * kRate) : 0;
        const float a = k ? 0.4f / float(k) : 1.0f;
        for (size_t i = from; i < s.size(); i++) {
            const float t = float(i - from) / kRate;
            float x = 0;
            for (size_t m = 0; m < std::size(kMode); m++)
                x += std::sin(2 * kPi * kMode[m] * pitch * (1 + 0.013f * float(k)) * t + float(m)) *
                     std::exp(-t / (tau / (1 + 0.3f * float(m)))) * (m & 1 ? 0.6f : 0.9f);
            x += Rnd(-1, 1) * 2.0f * std::exp(-t / 0.004f);
            s[i] += x * a;
        }
    }
    Finish(c, s, 0.8f);
}

void MakeGlass(Clip& c, float seconds, int pieces, float low, float high) {
    std::vector<float> s(size_t(seconds * kRate));
    float last = 0;
    for (size_t i = 0; i < s.size(); i++) {  // the crack: noise with its lows taken off
        const float t = float(i) / kRate, n = Rnd(-1, 1);
        s[i] += (n - last) * (1.1f * std::exp(-t / 0.012f) + 0.35f * std::exp(-t / 0.09f));
        last = n;
    }
    for (int k = 0; k < pieces; k++) {  // the pieces: each a short bright note, most early, some as they land
        const float at = k < pieces / 2 ? Rnd(0, 0.06f) : 0.08f + (seconds - 0.2f) * Rnd() * Rnd();
        const float f = Rnd(low, high), tau = Rnd(0.012f, 0.06f), a = Rnd(0.15f, 0.6f) * (at > 0.08f ? 0.6f : 1.0f);
        for (size_t i = size_t(at * kRate); i < s.size(); i++) {
            const float t = float(i) / kRate - at;
            if (t > tau * 7) break;
            s[i] += a * std::exp(-t / tau) * (std::sin(2 * kPi * f * t) + 0.5f * std::sin(2 * kPi * f * 1.53f * t));
        }
    }
    Finish(c, s, 0.85f);
}

// a hit's by what it met: 0 big body, 1 big head, 2 small body, 3 small head, the head always the higher; three takes each.
// They fade from inside the first row at 10 m, so every row down the range sounds further off; at 50 m the ring still
// comes up to a pistol's or rifle's own tail in the 2-4 kHz it's strongest in (measured, NOTES 2026-12-25).
// Clips that don't read right are left out: the plate's silent
constexpr int kSteelParts = 4;
constexpr float kSteelNear[kSteelParts] = {9, 9, 7.5f, 8};
std::vector<Clip> g_steel[kSteelParts];

void LoadSteel() {
    const size_t size = kMetalHitsSize;
    uint32_t n = 0;
    if (size < 8 || std::memcmp(kMetalHits, "MHIT", 4)) return LOGR("range: the steel's clips are bad");
    std::memcpy(&n, kMetalHits + 4, 4);
    for (uint32_t i = 0; i < n && 8 + size_t(i + 1) * 16 <= size; i++) {
        uint32_t r[4];  // part, rate, frames, offset
        std::memcpy(r, kMetalHits + 8 + i * 16, 16);
        if (r[0] >= kSteelParts || r[1] < 8000 || r[1] > 96000 || !r[2] || r[3] > size || r[2] > (size - r[3]) / 2) continue;
        Clip& c = g_steel[r[0]].emplace_back();
        c.pcm.resize(r[2]);
        std::memcpy(c.pcm.data(), kMetalHits + r[3], size_t(r[2]) * 2);
        c.rate = r[1], c.min_dist = kSteelNear[r[0]];
    }
}

// one of a part's takes, not the last one again
const Clip* PickSteel(int part, bool knock = false) {
    static int last[kSteelParts] = {-1, -1, -1, -1};
    const std::vector<Clip>& c = g_steel[part];
    const int n = int(c.size());
    if (!n) return nullptr;
    int k = std::min(int(Rnd() * float(n)), n - 1);
    if (k == last[part] && n > 1) k = (k + 1 + std::min(int(Rnd() * float(n - 1)), n - 2)) % n;
    if (!knock) last[part] = k;  // (a knock between two hits: the hits still differ)
    return &c[size_t(k)];
}

void MakeSounds() {
    if (!g_can.pcm.empty()) return;
    LoadSteel();
    const uint32_t seed = g_seed;
    g_seed = 0x422F9EB3u;
    MakeCan(g_can, 1.0f, 0.035f, 2);
    MakeCan(g_can_floor, 1.25f, 0.022f, 1);
    MakeGlass(g_glass, 0.7f, 34, 3200, 9500);
    MakeGlass(g_pane, 1.1f, 70, 2100, 8200);
    g_can.min_dist = 5, g_can_floor.min_dist = 2.5f;
    g_glass.min_dist = 7, g_pane.min_dist = 9;
    g_can_floor.volume = 0.5f;
    g_seed = seed;
}

struct Ring {
    float in = 0;
    const Clip* clip = nullptr;
    V at;
    float volume = 1, pitch = 1;
    // a plate's: its take is picked as it starts
    int plate = -1;             // the object
    int hits[2] = {}, part = 0;  // on the body and the head
    float push = 0;
    float landed = 0;
    bool knock = false;
};
Ring g_ring[24];
int g_rings = 0;

// the plates ringing, oldest first: a burst on one lets its oldest go, and all of them leave room in the mixer's table
// for the glass and the tins
constexpr int kPlateRings = 2, kAllRings = 8;
struct Ringing {
    uint32_t id;
    int plate;
};
Ringing g_ringing[kAllRings];
int g_ringings = 0;
float g_ring_clock = 0;
float g_landed[kMaxObjects];  // the last hit's time on each
float g_rang[kMaxObjects];    // when its last ring started

void LetGo(int i) {
    sound::FadeHost(g_ringing[i].id);
    std::copy(g_ringing + i + 1, g_ringing + g_ringings, g_ringing + i);
    g_ringings--;
}
void RingSteel(Ring& r) {
    if (!r.knock) {
        r.part += r.hits[1] > r.hits[0] ? 1 : 0;
        // (automatic fire: on top of a ring just begun a lower one, or a burst close by clips the mix)
        r.volume = (0.75f + 0.028f * std::min(r.push, 9.0f)) * (g_ring_clock - g_rang[r.plate] < 0.25f ? 0.55f : 1.0f);
        g_rang[r.plate] = g_ring_clock;
    }
    r.clip = PickSteel(r.part, r.knock);
    if (!r.clip) return;
    int on = 0;
    for (int i = 0; i < g_ringings;) {
        if (!sound::HostPlaying(g_ringing[i].id)) { std::copy(g_ringing + i + 1, g_ringing + g_ringings, g_ringing + i), g_ringings--; continue; }
        on += g_ringing[i++].plate == r.plate;
    }
    if (r.knock && (on >= kPlateRings || g_ringings >= kAllRings)) return;  // (never in a hit's place)
    for (int i = 0; i < g_ringings && on >= kPlateRings;)
        if (g_ringing[i].plate == r.plate) LetGo(i), on--;
        else i++;
    if (g_ringings >= kAllRings) LetGo(0);
    const float p[3] = {r.at.x, r.at.y, r.at.z};
    uint32_t id = 0;
    if (sound::PlayHost(r.clip->pcm.data(), uint32_t(r.clip->pcm.size()), r.clip->rate, p, r.clip->min_dist, 2000.0f, std::min(r.volume, 1.0f), r.pitch, &id))
        g_ringing[g_ringings++] = {id, r.plate};
    static int told = 0;
    if (told++ < 120)
        LOGR("range: object %d rings, part %d take %d%s, %d body %d head, volume %.2f pitch %.3f, %d ringing", r.plate, r.part,
             int(r.clip - g_steel[r.part].data()), r.knock ? " (knock)" : "", r.hits[0], r.hits[1], double(r.volume), double(r.pitch), g_ringings);
}

// heard from there after the time it takes to come
void Play(const Clip& c, V at, float volume, float pitch) {
    float me[3] = {};
    sound::Listener(me);
    const float d = Len(at - V{me[0], me[1], me[2]});
    if (g_rings < int(std::size(g_ring)) && std::isfinite(d)) g_ring[g_rings++] = {std::min(d / kSpeedOfSound, 1.0f), &c, at, volume, pitch};
}
void PlaySteel(int plate, V at, bool head, float push) {
    // a shotgun's pellets land together: one ring of all their push, the head's or the body's by where most went
    const bool same = g_ring_clock - g_landed[plate] < 0.03f;
    g_landed[plate] = g_ring_clock;
    for (int i = g_rings - 1; same && i >= 0; i--)
        if (g_ring[i].plate == plate && !g_ring[i].knock && g_ring[i].landed >= g_ring_clock - 0.03f) {
            g_ring[i].hits[head]++, g_ring[i].push += push;
            return;
        }
    if (same) return;  // (it's already ringing)
    if (g_rings == int(std::size(g_ring))) return;
    float me[3] = {};
    sound::Listener(me);
    const float d = Len(at - V{me[0], me[1], me[2]});
    if (!std::isfinite(d)) return;
    Ring& r = g_ring[g_rings++] = {std::min(d / kSpeedOfSound, 1.0f), nullptr, at, 1, Rnd(0.97f, 1.03f)};
    r.plate = plate, r.hits[head] = 1, r.push = push, r.landed = g_ring_clock;
    r.part = g_obj[plate].place.kind == ObjKind::SteelSmall ? 2 : 0;
}
// its foot against the post: the body's, low and quiet
void KnockSteel(int plate, V at, float volume) {
    if (g_rings == int(std::size(g_ring))) return;
    float me[3] = {};
    sound::Listener(me);
    const float d = Len(at - V{me[0], me[1], me[2]});
    if (!std::isfinite(d)) return;
    Ring& r = g_ring[g_rings++] = {std::min(d / kSpeedOfSound, 1.0f), nullptr, at, volume, 0.8f};
    r.plate = plate, r.knock = true, r.part = g_obj[plate].place.kind == ObjKind::SteelSmall ? 2 : 0;
}
void RingTick(float dt) {
    g_ring_clock += dt;
    for (int i = 0; i < g_rings;) {
        Ring& r = g_ring[i];
        if ((r.in -= dt) > 0) { i++; continue; }
        if (r.plate >= 0) {
            RingSteel(r);
            r = g_ring[--g_rings];
            continue;
        }
        const float p[3] = {r.at.x, r.at.y, r.at.z};
        sound::PlayHost(r.clip->pcm.data(), uint32_t(r.clip->pcm.size()), r.clip->rate, p, r.clip->min_dist, 2000.0f,
                        std::min(r.clip->volume * r.volume, 1.0f), r.pitch);
        r = g_ring[--g_rings];
    }
}

// ---- hits

// a bullet's push, N s (its mass times its speed at the muzzle): what swings the plate
float Momentum(const std::string& c) {
    static const struct { const char* code; float p; } kTable[] = {
        {"PST", 2.9f}, {"PS5", 2.9f}, {"GK1", 2.9f}, {"MGN", 8.0f}, {"MG5", 8.0f}, {"SMG", 2.9f}, {"SM5", 2.9f}, {"MP1", 2.9f},
        {"P90", 1.9f}, {"SM3", 2.9f}, {"AK1", 5.6f}, {"AK5", 5.6f}, {"ASR", 3.6f}, {"AS5", 3.6f}, {"M16", 3.8f}, {"BNS", 3.8f},
        {"HVY", 3.8f}, {"HV5", 3.8f}, {"SHG", 1.4f}, {"SH5", 1.4f}, {"RM1", 1.4f}, {"RM5", 1.4f}, {"SNR", 8.6f}, {"SN5", 8.6f}};
    for (auto& t : kTable)
        if (c == t.code) return t.p;
    return 3.5f;
}

void AddMark(Obj& o, V at, V n, float r, uint8_t kind) {
    o.marks[o.next_mark] = {at, n, r, Rnd(0, 6.28f), kind};
    o.next_mark = (o.next_mark + 1) % kMarks;
}

const float* BottleTint(int i) {
    static constexpr float kTint[3][3] = {{0.40f, 0.62f, 0.34f}, {0.62f, 0.36f, 0.13f}, {0.95f, 1.0f, 0.97f}};
    return kTint[i % 3];
}
const float* CanTint(int i) {
    static constexpr float kTint[4][3] = {{0.72f, 0.10f, 0.08f}, {0.10f, 0.24f, 0.55f}, {0.12f, 0.42f, 0.18f}, {0.85f, 0.62f, 0.12f}};
    return kTint[i % 4];
}

void Break(X86Context& ctx, Obj& o, V at, V dir, float push) {
    o.down = true;
    const bool pane = o.place.kind == ObjKind::Pane;
    const int n = pane ? mdl::kPaneShards : mdl::kBottleShards;
    const V hit = o.base.In(at);
    // two floors: the shelf it stood on, and the ground past its edge
    const float shelf = o.base.p.y, ground = Floor(ctx, o.base.p + V{dir.x, 0, dir.z} * 0.5f, 0.02f);
    const float* tint = BottleTint(int(&o - g_obj));
    for (int i = 0; i < n; i++) {
        const float* c = pane ? mdl::kPanePart[i] : mdl::kBottlePart[i];
        Shard& s = g_shard[g_next_shard];
        g_next_shard = (g_next_shard + 1) % kMaxShards;
        s = {};
        s.on = true;
        s.mesh = uint8_t((pane ? mdl::kPaneShard0 : mdl::kBottleShard0) + i);
        s.m = o.base;
        const V local{c[0], c[1], c[2]};
        s.m.p = o.base.Out(local);
        const V off = local - hit;
        const float near_ = std::exp(-Len(off) / (pane ? 0.16f : 0.10f));  // the ones round the hole go the hardest
        const V out = Norm(o.base.Way(off) + V{0, 0.02f, 0});
        const float k = std::min(push, 9.0f) / 4.0f;
        s.v = dir * ((pane ? 1.8f : 2.6f) * k * near_ * Rnd(0.4f, 1.3f) + (pane ? 0.05f : 0.5f)) +
              out * ((pane ? 0.8f : 1.7f) * near_ * Rnd(0.5f, 1.4f) + 0.15f) + V{Rnd(-0.2f, 0.2f), Rnd(0, pane ? 0.1f : 0.9f), Rnd(-0.2f, 0.2f)};
        s.w = V{Rnd(-1, 1), Rnd(-1, 1), Rnd(-1, 1)} * ((pane ? 3.0f : 14.0f) * (0.4f + near_));
        s.life = Rnd(2.4f, 3.6f);
        s.floor = std::min(ground, shelf);
        if (pane) s.tint[0] = s.tint[1] = s.tint[2] = 1;
        else std::memcpy(s.tint, tint, 12);
        s.sun = o.sun;
    }
    Play(pane ? g_pane : g_glass, at, 1, Rnd(0.94f, 1.07f));
}

void Knock(Obj& o, V at, V dir, float push) {
    // thin tin takes a little of the bullet's push whatever its size, and more of it off its middle as spin
    const float k = 1.6f + 0.42f * std::min(push, 9.0f);
    const V arm = at - o.body.p;
    o.v = o.v * 0.4f + dir * k + V{0, Rnd(0.9f, 1.7f) + 0.10f * push, 0} + V{Rnd(-0.3f, 0.3f), 0, Rnd(-0.3f, 0.3f)};
    const float wide = CanR(o) / 0.033f;
    o.w = o.w * 0.4f + Cross(arm, dir) * (k * 320.0f / (wide * wide)) + V{Rnd(-4, 4), Rnd(-4, 4), Rnd(-4, 4)};
    const float l = Len(o.w);
    if (l > 45) o.w = o.w * (45 / l);
    o.awake = true, o.quiet = 0, o.down = true;
}

void Land(X86Context& ctx, const Due& d) {
    Obj& o = g_obj[d.obj];
    const ObjKind kind = o.place.kind;
    bool head = false;
    if (Fixed(kind)) {  // a hole in the wood or the concrete: no target
        const V l = d.local;
        V n{0, 0, l.z < 0 ? -1.0f : 1.0f};
        if (kind == ObjKind::Wall) {
            const int i = l.y < kWallFace[1][0] ? 0 : l.y < kWallFace[2][0] ? 1 : 2;
            n = Norm({0, kWallFace[i][1] - kWallFace[i + 1][1], kWallFace[i + 1][0] - kWallFace[i][0]});
        } else if (l.y > mdl::kBenchTop - 0.001f) n = {0, 1, 0};
        else if (std::fabs(l.x) > mdl::kBenchHalfW - 0.001f) n = {l.x < 0 ? -1.0f : 1.0f, 0, 0};
        AddMark(o, l + n * 0.001f, n, kind == ObjKind::Wall ? Rnd(0.016f, 0.024f) : 0.0065f, uint8_t(kind == ObjKind::Wall ? 4 : 3));
        return;
    }
    if (IsSteel(kind)) {
        const float k = Scale(kind);
        const M m = PlateFrame(o);
        const V way = m.InWay(d.dir);
        // the bolt's what it turns about: the push times how far under it, over the plate's own (15 kg, 0.65 kg m2; half
        // the size at the same thickness: a quarter the weight, a sixteenth). The lead splashes back: a little over
        // the bullet's own push
        const float inertia = 0.65f * k * k * k * k, side = 0.24f * k * k * k * k;
        o.swing_v += d.local.y * way.z * d.push * 1.25f / inertia;
        o.twist_v += -d.local.x * way.z * d.push * 0.5f / side;
        const float top = 6.5f / std::sqrt(k);
        o.swing_v = std::clamp(o.swing_v, -top, top), o.twist_v = std::clamp(o.twist_v, -9.0f, 9.0f);
        o.still = false;
        head = d.local.y > 0.055f * k;
        AddMark(o, d.local, {0, 0, d.local.z < 0 ? -1.0f : 1.0f}, (0.011f + 0.0022f * std::min(d.push, 9.0f)) * Rnd(0.85f, 1.2f), 1);
        PlaySteel(d.obj, d.at, head, d.push);
    } else if (kind == ObjKind::Can) {
        const V n = Norm(V{d.local.x, 0, d.local.z});
        if (std::fabs(d.local.y) < CanH(o) / 2 - 0.004f) AddMark(o, d.local + n * -0.0035f, n, 0.0052f, 2);
        Knock(o, d.at, d.dir, d.push);
        Play(g_can, d.at, 0.9f, Rnd(0.93f, 1.08f));
    } else {
        if (o.down) return;  // (a shotgun's next pellet)
        Break(ctx, o, d.at, d.dir, d.push);
    }
    if (g_hit_count == int(std::size(g_hits))) std::memmove(g_hits, g_hits + 1, sizeof(ObjHit) * size_t(--g_hit_count));
    g_hits[g_hit_count++] = {d.obj, kind, {d.at.x, d.at.y, d.at.z}, d.distance, head};
    static int told = 0;
    if (told++ < 60)
        LOGR("range: object %d (kind %d) hit at %.2f %.2f %.2f, %.1f m, on it %.3f %.3f%s, push %.1f", d.obj, int(kind), double(d.at.x),
             double(d.at.y), double(d.at.z), double(d.distance), double(d.local.x), double(d.local.y), head ? " (head)" : "", double(d.push));
}

// ---- movement

void SteelTick(Obj& o, float dt) {
    if (o.still) return;
    const float k = Scale(o.place.kind), hang = 25.0f / k;  // (rad/s)^2: a swing of 1.25 s, the small one's 0.9
    const float stop = k < 1 ? 0.50f : 0.245f;              // its foot against the post
    const int n = std::max(1, int(std::ceil(dt / 0.004f)));
    const float h = dt / float(n);
    for (int i = 0; i < n; i++) {
        o.swing_v += (-hang * std::sin(o.swing) - 0.75f * o.swing_v) * h;
        o.swing += o.swing_v * h;
        if (o.swing > stop && o.swing_v > 0) {
            if (o.swing_v > 0.7f) KnockSteel(int(&o - g_obj), o.base.Out({0, Pivot(o.place.kind) - 0.35f * k, -0.1f}),
                                             std::min(0.03f * o.swing_v, 0.14f));
            o.swing = stop, o.swing_v *= -0.42f;
        }
        if (o.swing < -1.35f && o.swing_v < 0) o.swing = -1.35f, o.swing_v *= -0.3f;
        o.twist_v += (-60.0f * o.twist - 2.2f * o.twist_v) * h;
        o.twist += o.twist_v * h;
        if (std::fabs(o.twist) > 0.55f) o.twist = std::copysign(0.55f, o.twist), o.twist_v *= -0.4f;
    }
    if (std::fabs(o.swing) < 0.004f && std::fabs(o.swing_v) < 0.02f && std::fabs(o.twist) < 0.004f && std::fabs(o.twist_v) < 0.03f)
        o.swing = o.swing_v = o.twist = o.twist_v = 0, o.still = true;
}

void CanTick(X86Context& ctx, Obj& o, float dt) {
    if (!o.awake) return;
    // the world's walls in its way: back off them
    if (const float flat = std::hypot(o.v.x, o.v.z); flat > 0.3f) {
        const V way = V{o.v.x, 0, o.v.z} * (1 / flat);
        const float t = WorldRay(ctx, o.body.p, o.body.p + way * (flat * dt + CanR(o)));
        if (t >= 0) {
            o.v.x *= -0.3f, o.v.z *= -0.3f;
            if (flat > 1) Play(g_can_floor, o.body.p, std::min(flat * 0.2f, 1.0f), Rnd(0.9f, 1.1f));
        }
    }
    float floor = Floor(ctx, o.body.p);
    const float shelf = o.base.p.y;
    const float bench = Shelf(o.body.p, -1e9f);
    const bool on_shelf = std::hypot(o.body.p.x - o.base.p.x, o.body.p.z - o.base.p.z) < 0.20f && o.body.p.y > shelf - 0.01f;
    // (a shelf not ours: a hand's width round where it stood)
    if (bench > -1e8f) floor = std::max(floor, bench);
    else if (on_shelf && Shelf(o.base.p + V{0, 0.01f, 0}, -1e9f) < -1e8f) floor = std::max(floor, shelf);
    // unit mass; a thin tin's inertia round its axis and across it
    const float r_ = CanR(o), h_ = CanH(o), wide = r_ / 0.033f, kAlong = 0.00090f * wide * wide, kAcross = 0.00180f * wide * wide;
    const int n = std::max(1, int(std::ceil(dt / 0.004f)));
    const float h = dt / float(n);
    float hardest = 0;
    bool touching = false;
    for (int i = 0; i < n; i++) {
        o.v.y -= kGravity * h;
        o.body.p = o.body.p + o.v * h;
        Turn(o.body, o.w * h);
        const V a = o.body.y;
        // round each end: its lowest point and three more
        V low = V{0, -1, 0} - a * -a.y;
        low = Len(low) > 0.02f ? Norm(low) : o.body.x;
        const V across = Cross(a, low);
        auto inv = [&](V t) { const V al = a * Dot(a, t); return al * (1 / kAlong) + (t - al) * (1 / kAcross); };
        float deep = 0;
        for (int e = 0; e < 2; e++)
            for (int q = 0; q < 4; q++) {
                const V r = a * (e ? h_ / 2 : -h_ / 2) + (q == 0 ? low : q == 1 ? across : q == 2 ? across * -1 : low * -1) * r_;
                const float under = floor - (o.body.p.y + r.y);
                if (under < 0) continue;
                touching = true;
                deep = std::max(deep, under);
                const V up{0, 1, 0};
                V vel = o.v + Cross(o.w, r);
                if (vel.y < 0) {
                    hardest = std::max(hardest, -vel.y);
                    const V rn = Cross(r, up);
                    const float jn = -(1 + (vel.y < -0.35f ? 0.38f : 0.0f)) * vel.y / (1 + Dot(rn, inv(rn)));
                    o.v = o.v + up * jn;
                    o.w = o.w + inv(Cross(r, up * jn));
                    vel = o.v + Cross(o.w, r);
                    const V slide{vel.x, 0, vel.z};
                    const float sl = Len(slide);
                    if (sl > 1e-4f) {
                        const V td = slide * (1 / sl), rt = Cross(r, td);
                        const float jt = std::min(sl / (1 + Dot(rt, inv(rt))), 0.42f * jn);
                        o.v = o.v - td * jt;
                        o.w = o.w - inv(Cross(r, td * jt));
                    }
                }
            }
        o.body.p.y += deep;
        if (touching) o.w = o.w * std::exp(-1.6f * h), o.v.x *= std::exp(-0.7f * h), o.v.z *= std::exp(-0.7f * h);
    }
    if (hardest > 0.9f) Play(g_can_floor, o.body.p, std::min(hardest * 0.3f, 1.0f), Rnd(0.92f, 1.1f));
    if (!Finite(o.body.p) || !Finite(o.v) || !Finite(o.w) || o.body.p.y < o.base.p.y - 40) o.awake = false, o.v = o.w = {};
    // (on its end or its side, hardly moving: left there)
    o.quiet = touching && Len(o.v) < 0.12f && Len(o.w) < 1.5f ? o.quiet + dt : 0;
    if (o.quiet > 0.3f) o.awake = false, o.v = o.w = {};
}

void ShardTick(float dt) {
    for (Shard& s : g_shard) {
        if (!s.on) continue;
        s.age += dt;
        if (s.age > s.life) { s.on = false; continue; }
        if (s.rest) continue;
        s.v.y -= kGravity * dt;
        s.m.p = s.m.p + s.v * dt;
        Turn(s.m, s.w * dt);
        if (const float floor = Shelf(s.m.p, s.floor) + 0.006f; s.m.p.y < floor) {
            s.m.p.y = floor;
            if (s.v.y < -0.8f) {
                s.v = {s.v.x * 0.5f, s.v.y * -0.22f, s.v.z * 0.5f}, s.w = s.w * 0.6f;
            } else {
                // flat on the ground (a pane's piece its face up, a bottle's its curve)
                s.rest = true;
                const V n = s.m.z, up{0, n.y < 0 ? -1.0f : 1.0f, 0};
                const V ax = Cross(n, up);
                if (const float l = Len(ax); l > 1e-3f) Turn(s.m, ax * (std::asin(std::min(l, 1.0f)) / l));
            }
        }
    }
}

void StandUp(Obj& o) {
    const float a = o.place.yaw * kPi / 180;
    o.base = {};
    o.base.z = {std::sin(a), 0, std::cos(a)};
    o.base.x = Cross({0, 1, 0}, o.base.z);
    o.base.p = {o.place.pos[0], o.place.pos[1], o.place.pos[2]};
    o.body = o.base;
    o.body.p.y += CanH(o) / 2;
    o.v = o.w = {};
    o.swing = o.swing_v = o.twist = o.twist_v = 0;
    o.still = true, o.awake = o.down = false, o.quiet = 0, o.next_mark = 0;
    for (Mark& m : o.marks) m.kind = 0;
}

// a hand (or the gun's end in it) swept through: bottles, cans and panes only
void Hands() {
    for (int h = 0; h < 2; h++) {
        float at[3], vel[3];
        if (!::game::VrHandWorld(h, at, vel)) continue;
        const V p{at[0], at[1], at[2]}, v{vel[0], vel[1], vel[2]};
        const float speed = Len(v);
        if (!Finite(p) || !(speed > 1.6f) || speed > 30) continue;
        for (int i = 0; i < g_count; i++) {
            Obj& o = g_obj[i];
            if (IsSteel(o.place.kind) || Fixed(o.place.kind) || (o.down && o.place.kind != ObjKind::Can) || g_dues >= kMaxDue) continue;
            const V c = o.place.kind == ObjKind::Can ? o.body.p : o.base.p + V{0, o.place.kind == ObjKind::Pane ? mdl::kPaneY : 0.12f, 0};
            const V l = o.base.InWay(p - c);
            const bool in = o.place.kind == ObjKind::Pane
                                ? std::fabs(l.x) < mdl::kPaneHalfW && std::fabs(l.y) < mdl::kPaneHalfH && std::fabs(l.z) < 0.06f
                                : Len(l) < 0.13f;
            if (!in || (o.place.kind == ObjKind::Can && o.awake)) continue;
            Due d;
            d.obj = i, d.at = p, d.dir = Norm(v), d.push = std::min(speed * 0.5f, 3.0f);
            d.local = o.place.kind == ObjKind::Can ? V{0, 1, 0} : l;  // (no hole in it)
            g_due[g_dues++] = d;
        }
    }
}

// ---- the renderer's list

std::mutex g_draw_lock;
Instance g_draw[kMaxInstances];
uint8_t g_draw_mesh[kMaxInstances];
int g_draw_count = 0;
Instance g_make[kMaxInstances];  // the game thread's own, then sorted into the shared one
uint8_t g_make_mesh[kMaxInstances];
int g_make_count = 0;

void Add(uint8_t mesh, const M& m, V scale, const float* rgb, float alpha, float sun, float seed, float kind = 0) {
    if (g_make_count >= kMaxInstances) return;
    Instance& i = g_make[g_make_count];
    const V x = m.x * scale.x, y = m.y * scale.y, z = m.z * scale.z;
    const float r[12] = {x.x, y.x, z.x, m.p.x, x.y, y.y, z.y, m.p.y, x.z, y.z, z.z, m.p.z};
    std::memcpy(i.m, r, sizeof r);
    i.tint[0] = rgb ? rgb[0] : 1, i.tint[1] = rgb ? rgb[1] : 1, i.tint[2] = rgb ? rgb[2] : 1, i.tint[3] = alpha;
    i.extra[0] = sun, i.extra[1] = seed, i.extra[2] = kind, i.extra[3] = 0;
    g_make_mesh[g_make_count++] = mesh;
}

void AddMarks(const Obj& o, const M& m) {
    for (const Mark& k : o.marks) {
        if (!k.kind) continue;
        M q;
        q.z = k.n;
        const V side = std::fabs(k.n.y) < 0.9f ? V{0, 1, 0} : V{1, 0, 0};
        const V x = Norm(Cross(side, k.n)), y = Cross(k.n, x);
        const float c = std::cos(k.turn), s = std::sin(k.turn);
        q.x = x * c + y * s, q.y = y * c - x * s;
        q.p = k.at + k.n * 0.0006f;
        Add(mdl::kSplash, Mul(m, q), {k.r, k.r, k.r}, nullptr, 1, o.sun, o.seed + k.turn, float(k.kind));
    }
}

void Share();
std::atomic<bool> g_box{false};
void Publish() {
    g_make_count = 0;
    const V one{1, 1, 1};
    for (int i = 0; i < g_count; i++) {
        const Obj& o = g_obj[i];
        switch (o.place.kind) {
        case ObjKind::Steel:
        case ObjKind::SteelSmall: {
            const bool small = o.place.kind == ObjKind::SteelSmall;
            const M m = PlateFrame(o);
            Add(small ? mdl::kStandSmall : mdl::kStand, o.base, one, nullptr, 1, o.sun, o.seed);
            Add(small ? mdl::kPlateSmall : mdl::kPlate, m, one, nullptr, 1, o.sun, o.seed);
            AddMarks(o, m);
            break;
        }
        case ObjKind::Bottle:
            if (o.down) break;
            Add(mdl::kBottle, o.base, one, BottleTint(i), 1, o.sun, o.seed);
            Add(mdl::kBottleLabel, o.base, one, CanTint(i + 1), 1, o.sun, o.seed);
            break;
        case ObjKind::Can: {
            M m = o.body;
            if (IsTin(o)) Add(uint8_t(mdl::kTin0 + Tin(o)), m, one, nullptr, 1, o.sun, o.seed);
            else m.p = m.p - m.y * (CanH(o) / 2), Add(mdl::kCan, m, one, CanTint(i), 1, o.sun, o.seed);
            AddMarks(o, o.body);
            break;
        }
        case ObjKind::Pane:
            Add(mdl::kPaneFrame, o.base, one, nullptr, 1, o.sun, o.seed);
            if (!o.down) Add(mdl::kPane, o.base, one, nullptr, 1, o.sun, o.seed);
            break;
        case ObjKind::Board: Add(mdl::kBoard, o.base, one, nullptr, 1, o.sun, o.seed); break;
        case ObjKind::Bench: Add(mdl::kBench, o.base, one, nullptr, 1, o.sun, o.seed), AddMarks(o, o.base); break;
        case ObjKind::Wall: {
            const int w = o.place.pos[0] < -68 ? 0 : 1;
            if (HasMesh(mdl::kWall0 + w)) Add(uint8_t(mdl::kWall0 + w), M{}, one, nullptr, 1, 0, o.seed), AddMarks(o, o.base);
            break;
        }
        }
    }
    for (const Shard& s : g_shard) {
        if (!s.on) continue;
        const float k = std::clamp((s.life - s.age) / 0.5f, 0.0f, 1.0f);
        Add(s.mesh, s.m, {k, k, k}, s.tint, 1, s.sun, 0);
    }
    Share();
}
void Share() {
    int at[mdl::kMeshCount + 1] = {};
    for (int i = 0; i < g_make_count; i++) at[g_make_mesh[i] + 1]++;
    for (int i = 0; i < mdl::kMeshCount; i++) at[i + 1] += at[i];
    std::lock_guard<std::mutex> lock(g_draw_lock);
    for (int i = 0; i < g_make_count; i++) {
        const int to = at[g_make_mesh[i]]++;
        g_draw[to] = g_make[i], g_draw_mesh[to] = g_make_mesh[i];
    }
    g_draw_count = g_make_count;
}

}  // namespace

void ObjectsStart(const ObjPlace* places, int count) {
    g_count = std::clamp(count, 0, kMaxObjects);
    for (int i = 0; i < g_count; i++) {
        g_obj[i] = {};
        g_obj[i].place = places[i];
        g_obj[i].seed = float((i * 37) % 101);
        StandUp(g_obj[i]);
    }
    for (Shard& s : g_shard) s.on = false;
    g_dues = g_rings = g_hit_count = 0;
    std::fill(std::begin(g_landed), std::end(g_landed), -1.0f);
    std::fill(std::begin(g_rang), std::end(g_rang), -1.0f);
    g_ring_clock = 0;
    g_lit = false;
    const uint32_t world = R32(layout::kWorld);
    g_level = world ? G<int8_t>(world + kWorldLevel) : -1;
    MakeSounds();
    Publish();
    g_on = g_count > 0;
    LOGR("range: %d objects standing", g_count);
}

void ObjectsStop() {
    if (!g_on && !g_count) return;
    g_on = false;
    g_count = g_dues = g_rings = g_hit_count = 0;
    for (Shard& s : g_shard) s.on = false;
    std::lock_guard<std::mutex> lock(g_draw_lock);
    g_draw_count = 0;
}

void ObjectsReset() {
    for (int i = 0; i < g_count; i++) StandUp(g_obj[i]);
    for (Shard& s : g_shard) s.on = false;
    g_dues = 0;
    if (g_on) Publish();
}

void ObjectsTick(X86Context& ctx, float dt) {
    if (!g_on) return;
    const uint32_t world = R32(layout::kWorld);
    if (!world || G<int8_t>(world + kWorldLevel) != g_level) return ObjectsStop();  // (another level's)
    static uint32_t frame = 0;
    const uint32_t now = R32(kFrameCount);
    if (now == frame) return;
    frame = now;
    if (!(dt > 0)) return;
    dt = std::min(dt, 0.1f);
    if (!g_lit) {
        g_lit = true;
        float dir[3], rgb[3], shade;
        ::game::SkyLight(dir, rgb, shade);
        for (int i = 0; i < g_count; i++) {
            const V a = g_obj[i].base.p + V{0, IsSteel(g_obj[i].place.kind) || g_obj[i].place.kind == ObjKind::Pane ? 1.2f : 0.15f, 0};
            g_obj[i].sun = WorldRay(ctx, a, a + V{dir[0], dir[1], dir[2]} * 80.0f) < 0 ? 1.0f : 0.0f;
        }
    }
    Hands();
    // (Land may add none: what's due is taken out first)
    for (int i = 0; i < g_dues;) {
        if ((g_due[i].in -= dt) > 0) { i++; continue; }
        const Due d = g_due[i];
        g_due[i] = g_due[--g_dues];
        if (d.obj < g_count) Land(ctx, d);
    }
    for (int i = 0; i < g_count; i++) {
        if (IsSteel(g_obj[i].place.kind)) SteelTick(g_obj[i], dt);
        else if (g_obj[i].place.kind == ObjKind::Can) CanTick(ctx, g_obj[i], dt);
    }
    ShardTick(dt);
    RingTick(dt);
    Publish();
}

int ObjectsTakeHits(ObjHit* out, int max) {
    const int n = std::min(max, g_hit_count);
    if (n <= 0) return 0;
    std::memcpy(out, g_hits, sizeof(ObjHit) * size_t(n));
    std::memmove(g_hits, g_hits + n, sizeof(ObjHit) * size_t(g_hit_count - n));
    g_hit_count -= n;
    return n;
}

bool KeepOut(float* feet) {
    constexpr float kBody = 0.3f;
    bool moved = false;
    for (int i = 0; i < g_count; i++) {
        const Obj& o = g_obj[i];
        float hx, hz;
        switch (o.place.kind) {
        case ObjKind::Bench: hx = mdl::kBenchHalfW, hz = mdl::kBenchHalfD; break;
        case ObjKind::Board: hx = 3.0f, hz = 0.06f; break;
        case ObjKind::Wall: hx = kWallHalf, hz = 0.573f; break;
        default: continue;
        }
        V l = o.base.In({feet[0], o.base.p.y, feet[2]});
        const float x = hx + kBody - std::fabs(l.x), z = hz + kBody - std::fabs(l.z);
        if (x <= 0 || z <= 0 || std::fabs(feet[1] - o.base.p.y) > 1.5f) continue;
        // (out the nearest side; of a wall or a bench always the line's)
        if (x < z) l.x += std::copysign(x, l.x);
        else l.z = o.place.kind == ObjKind::Board ? l.z + std::copysign(z, l.z) : hz + kBody;
        const V p = o.base.Out(l);
        feet[0] = p.x, feet[2] = p.z, moved = true;
    }
    return moved;
}

bool ObjectDown(int index) { return index >= 0 && index < g_count && g_obj[index].down; }

void Shot(X86Context& ctx) {
    if (!g_on) return;
    const uint32_t dirp = R32(ctx.esp + 8);
    if (!ctx.ecx || !dirp) return;
    V from, dir;
    std::memcpy(&from, HostPtr(ctx.ecx), 12);
    std::memcpy(&dir, HostPtr(dirp), 12);
    dir = Norm(dir);
    float range = G<float>(ctx.esp + 0xC);
    const float speed = G<float>(ctx.esp + 0x10);
    if (!Finite(from) || !Finite(dir) || Len(dir) < 0.5f || !(range > 0)) return;
    const float last[8] = {from.x, from.y, from.z, dir.x, dir.y, dir.z, range, speed};
    std::memcpy(g_last, last, sizeof last), g_bullets++;
    struct Met { int obj; float t; V local; } met[16];
    int n = 0;
    float stop = range, far_ = 0;
    int steel = -1;
    for (int i = 0; i < g_count; i++) {
        float t;
        V local;
        if (!Meet(g_obj[i], from, dir, t, local) || t > stop) continue;
        if (IsSteel(g_obj[i].place.kind) || g_obj[i].place.kind == ObjKind::Wall) stop = t, steel = i;
        if (n < int(std::size(met))) met[n++] = {i, t, local};
    }
    if (!n) return;
    for (int i = 0; i < n; i++)
        if (met[i].t <= stop) far_ = std::max(far_, met[i].t);
    const float wall = WorldRay(ctx, from, from + dir * far_, true);
    if (wall >= 0 && wall < stop - 0.02f) stop = wall, steel = -1;
    const float push = Momentum(weapons::HeldCode());
    for (int i = 0; i < n && g_dues < kMaxDue; i++) {
        if (met[i].t > stop) continue;
        Due d;
        d.in = std::isfinite(speed) && speed > 50 ? met[i].t / speed : 0;
        d.obj = met[i].obj, d.at = from + dir * met[i].t, d.dir = dir, d.local = met[i].local;
        d.push = push, d.distance = met[i].t;
        g_due[g_dues++] = d;
    }
    if (steel >= 0) G<float>(ctx.esp + 0xC) = stop;
}

void Blast(const float* at, float radius) {
    if (!g_on || !std::isfinite(radius)) return;
    const V c{at[0], at[1], at[2]};
    const float reach = std::clamp(radius * 1.4f, 3.0f, 14.0f);
    for (int i = 0; i < g_count && g_dues < kMaxDue; i++) {
        Obj& o = g_obj[i];
        if (Fixed(o.place.kind)) continue;
        const bool steel = IsSteel(o.place.kind);
        const V mid = steel ? o.base.Out({0, Pivot(o.place.kind) - 0.12f, 0})
                            : o.place.kind == ObjKind::Can ? o.body.p
                                                           : o.base.p + V{0, o.place.kind == ObjKind::Pane ? mdl::kPaneY : 0.12f, 0};
        const float dist = Len(mid - c);
        if (dist > reach || (o.down && o.place.kind != ObjKind::Can)) continue;
        const float k = 1 - dist / reach;
        if (steel) {
            const V way = o.base.InWay(Norm(mid - c));
            o.swing_v = std::clamp(o.swing_v - way.z * 9.0f * k, -7.0f, 7.0f), o.twist_v += way.x * 5.0f * k, o.still = false;
            continue;
        }
        Due d;
        d.in = dist / kSpeedOfSound, d.obj = i, d.at = mid, d.dir = Norm(mid - c + V{0, 0.4f, 0}), d.push = 3 + 6 * k, d.distance = dist;
        d.local = o.place.kind == ObjKind::Can ? V{0, 1, 0} : o.base.In(mid);
        g_due[g_dues++] = d;
    }
}

bool Drawing() { return g_on.load(std::memory_order_relaxed) || g_box.load(std::memory_order_relaxed); }
void BoxAway() {
    if (!g_box.exchange(false) || g_on) return;
    std::lock_guard<std::mutex> lock(g_draw_lock);
    g_draw_count = 0;
}
bool BoxShown() { return g_box.load(std::memory_order_relaxed); }
void BoxShow(X86Context& ctx, const BoxLook* look) {
    static BoxLook last{};
    if (!look || g_on || !HasMesh(mdl::kCrateLid)) {
        return BoxAway();
    }
    if (g_box && !std::memcmp(&last, look, sizeof last)) return;
    M b;
    const float a = look->yaw * 0.0174533f;
    b.z = {std::sin(a), 0, std::cos(a)}, b.y = {0, 1, 0}, b.x = Cross(b.y, b.z);
    b.p = {look->at[0], look->at[1], look->at[2]};
    static float sun = 1;
    if (!g_box || std::memcmp(&last, look, 16)) {
        float dir[3], rgb[3], shade;
        ::game::SkyLight(dir, rgb, shade);
        const V over = b.p + V{0, 1, 0};
        sun = WorldRay(ctx, over, over + V{dir[0], dir[1], dir[2]} * 80.0f) < 0 ? 1.0f : 0.0f;
    }
    last = *look;
    g_make_count = 0;
    const V one{1, 1, 1};
    M low = b;  // (stacked by hand: each a little askew)
    for (int i = 0; i < 2; i++) {
        const float t = a + (i ? -0.05f : 0.07f);
        low.z = {std::sin(t), 0, std::cos(t)}, low.x = Cross(low.y, low.z);
        low.p.y = b.p.y + float(i) * kCrateH;
        Add(mdl::kCrate, low, one, nullptr, 1, sun, float(i) * 7);
    }
    M top = b;
    top.p.y += 2 * kCrateH;
    Add(mdl::kCrateBody, top, one, nullptr, 1, sun, 3);
    M lid = top;
    const float open = std::clamp(look->lid, 0.0f, 1.0f) * 1.9f, c = std::cos(open), s = std::sin(open);
    lid.p = top.Out({0, kCrateHingeY, kCrateHingeZ});
    lid.z = top.z * c + top.y * s, lid.y = top.y * c - top.z * s;
    Add(mdl::kCrateLid, lid, one, nullptr, 1, sun, 5);
    Share();
    g_box = true;
}

int DrawList(Instance* out, uint8_t* mesh, int max) {
    std::lock_guard<std::mutex> lock(g_draw_lock);
    const int n = std::min(max, g_draw_count);
    std::memcpy(out, g_draw, sizeof(Instance) * size_t(n));
    std::memcpy(mesh, g_draw_mesh, size_t(n));
    return n;
}

// ---- tests (the control channel's "rangeobjects")

namespace {

// where along a way there's level ground in sight: how far it stays clear, and the floor at some spots
struct Lane {
    float clear = 0;
    int spots = 0;
    float worst = 0;  // the biggest step up or down from the line's own floor
};
constexpr float kSpots[] = {5, 10, 15, 25, 35, 50};
Lane TryLane(X86Context& ctx, V feet, float yaw, float limit) {
    Lane l;
    const float a = yaw * kPi / 180;
    const V way{std::sin(a), 0, std::cos(a)}, side{way.z, 0, -way.x}, eye = feet + V{0, 1.45f, 0};
    const float t = WorldRay(ctx, eye, eye + way * 90.0f);
    l.clear = t < 0 ? 90.0f : t;
    for (float s : {-1.3f, 1.3f}) {
        const float u = WorldRay(ctx, eye + side * s, eye + side * s + way * 90.0f);
        l.clear = std::min(l.clear, u < 0 ? 90.0f : u);
    }
    for (float d : kSpots) {
        if (d > l.clear - 1) break;
        const V p = feet + way * d;
        const float f = Floor(ctx, p, 1.6f), dy = f - feet.y;
        if (std::fabs(dy) > limit) break;
        // a plate's middle there seen from the eye
        if (WorldRay(ctx, eye, V{p.x, f + 1.2f, p.z}) >= 0) break;
        l.worst = std::max(l.worst, std::fabs(dy));
        l.spots++;
    }
    return l;
}

// a sample range: ahead, right, up (off the floor), what
struct Sample { ObjKind kind; float ahead, right, up; };
constexpr Sample kSample[] = {
    {ObjKind::Bench, 0.8f, 0, 0}, {ObjKind::Bench, 5, 0, 0},
    {ObjKind::Bottle, 5, -0.75f, 0.95f}, {ObjKind::Can, 5, -0.45f, 0.95f}, {ObjKind::Bottle, 5, -0.15f, 0.95f},
    {ObjKind::Can, 5, 0.15f, 0.95f}, {ObjKind::Bottle, 5, 0.45f, 0.95f}, {ObjKind::Can, 5, 0.75f, 0.95f},
    {ObjKind::SteelSmall, 10, -1.3f, 0}, {ObjKind::Pane, 10, 0.8f, 0}, {ObjKind::Steel, 15, 1.4f, 0}, {ObjKind::SteelSmall, 15, -1.6f, 0},
    {ObjKind::Steel, 25, -2.0f, 0}, {ObjKind::SteelSmall, 25, 1.0f, 0}, {ObjKind::Steel, 50, 1.0f, 0},
};

struct Place { int level; V feet; float yaw; };
constexpr Place kPlace = {0, {-68.7f, -3.698f, 11.0f}, 0};  // Veblensk City Street, between its hedgehogs

}  // namespace

std::string DevCommand(X86Context& ctx, const std::string* a, int n) {
    char b[256];
    const uint32_t world = R32(layout::kWorld);
    if (!world) return "error no world";
    const std::string what = n > 0 ? a[0] : "state";
    auto num = [&](int i) { return i < n ? float(std::atof(a[i].c_str())) : 0.0f; };
    if (what == "start") {  // start: the chosen place's (its level), or start <x> <y> <z> <yaw>: along that way
        V feet = kPlace.feet;
        float yaw = kPlace.yaw;
        if (n >= 5) feet = {num(1), num(2), num(3)}, yaw = num(4);
        else if (kPlace.level != G<int8_t>(world + kWorldLevel)) return "error another level: start <x> <y> <z> <yaw>";
        const float t = yaw * kPi / 180;
        const V way{std::sin(t), 0, std::cos(t)}, right{-way.z, 0, way.x};
        ObjPlace p[std::size(kSample) + 1];
        int k = 0;
        if (n < 5) p[k++] = {ObjKind::Board, {-61.35f, -3.586f, 10.5f}, 270};  // against the brick wall on the left
        for (const Sample& s : kSample) {
            const V at = feet + way * s.ahead + right * s.right;
            const float f = Floor(ctx, at, 1.6f);
            p[k++] = {s.kind, {at.x, (std::fabs(f - feet.y) < 4 ? f : feet.y) + s.up, at.z}, yaw + 180};
        }
        ObjectsStart(p, k);
        return "started " + std::to_string(k);
    }
    if (what == "stop") return ObjectsStop(), "stopped";
    if (what == "reset") return ObjectsReset(), "reset";
    if (what == "hits") {
        ObjHit h[16];
        const int k = ObjectsTakeHits(h, 16);
        std::string s;
        for (int i = 0; i < k; i++) {
            std::snprintf(b, sizeof b, "%d kind=%d at=%.3f,%.3f,%.3f d=%.2f head=%d\n", h[i].index, int(h[i].kind), double(h[i].point[0]),
                          double(h[i].point[1]), double(h[i].point[2]), double(h[i].distance), h[i].head);
            s += b;
        }
        return s.empty() ? "none" : s;
    }
    if (what == "state") {
        std::string s;
        for (int i = 0; i < g_count; i++) {
            const Obj& o = g_obj[i];
            const V mid = IsSteel(o.place.kind) ? PlateFrame(o).Out({0, -0.15f * Scale(o.place.kind), 0})
                          : o.place.kind == ObjKind::Can ? o.body.p
                                                         : o.base.p + V{0, o.place.kind == ObjKind::Pane ? mdl::kPaneY : 0.08f, 0};
            std::snprintf(b, sizeof b, "%d kind=%d mid=%.3f,%.3f,%.3f down=%d swing=%.3f awake=%d axis=%.2f sun=%.0f\n", i, int(o.place.kind), double(mid.x),
                          double(mid.y), double(mid.z), o.down, double(o.swing), o.awake || !o.still, double(o.body.y.y), double(o.sun));
            s += b;
        }
        return s.empty() ? "none" : s;
    }
    if (what == "floor") {  // floor <x> <y> <z>
        std::snprintf(b, sizeof b, "%.3f", double(Floor(ctx, {num(1), num(2), num(3)}, 1.6f)));
        return b;
    }
    if (what == "line") {  // line <x y z> <x y z>: clear, or how far to what's in the way
        const float t = WorldRay(ctx, {num(1), num(2), num(3)}, {num(4), num(5), num(6)}, n > 7);
        std::snprintf(b, sizeof b, t < 0 ? "clear" : "blocked at %.2f", double(t));
        return b;
    }
    if (what == "scan") {  // scan <x> <y> <z> [half size] [step] [rise]: the best lanes on the ground round there
        const V c{num(1), num(2), num(3)};
        const float half = n > 4 ? num(4) : 40, step = n > 5 ? num(5) : 4, limit = n > 6 ? num(6) : 1.0f;
        struct Best { float score; V feet; float yaw; Lane l; };
        std::vector<Best> best;
        for (float x = -half; x <= half; x += step)
            for (float z = -half; z <= half; z += step) {
                V f{c.x + x, c.y, c.z + z};
                const float t = Floor(ctx, f, 1.8f);
                if (std::fabs(t - c.y) > 6) continue;
                f.y = t;
                Best at{-1, f, 0, {}};
                for (int k = 0; k < 24; k++) {
                    const float yaw = float(k) * 15;
                    // the firing line: level 1.8 m to each side, nothing in it at the hip or the head
                    const float r = yaw * kPi / 180;
                    const V side{std::cos(r), 0, -std::sin(r)};
                    bool level = true;
                    for (float s : {-1.8f, 1.8f}) {
                        const V q = f + side * s;
                        if (std::fabs(Floor(ctx, q, 1.0f) - f.y) > 0.12f || WorldRay(ctx, f + V{0, 0.9f, 0}, q + V{0, 0.9f, 0}) >= 0) level = false;
                    }
                    if (!level) continue;
                    const Lane l = TryLane(ctx, f, yaw, limit);
                    const float score = float(l.spots) * 10 + (l.clear > 27 && l.clear < 80 ? 6.0f : 0.0f) - l.worst * 4;
                    if (score > at.score) at = {score, f, yaw, l};
                }
                if (at.score > 0) best.push_back(at);
            }
        std::sort(best.begin(), best.end(), [](const Best& p, const Best& q) { return p.score > q.score; });
        std::string s;
        for (size_t i = 0; i < best.size() && i < 40; i++) {
            const Best& q = best[i];
            std::snprintf(b, sizeof b, "%.1f feet=%.1f,%.2f,%.1f yaw=%.0f clear=%.0f spots=%d worst=%.2f\n", double(q.score), double(q.feet.x),
                          double(q.feet.y), double(q.feet.z), double(q.yaw), double(q.l.clear), q.l.spots, double(q.l.worst));
            s += b;
        }
        return s.empty() ? "none" : s;
    }
    if (what == "ears") {  // where the player hears from, their feet, and the 3d sounds playing (from the player: right, up, ahead)
        float at[3];
        sound::Listener(at);
        const float* f = &G<float>(world + layout::kWorldPlayer + 0xA0);
        std::snprintf(b, sizeof b, "ears %.2f %.2f %.2f feet %.2f %.2f %.2f\n", double(at[0]), double(at[1]), double(at[2]), double(f[0]),
                      double(f[1]), double(f[2]));
        return b + sound::DevVoices();
    }
    if (what == "bang") {  // bang <x> <y> <z> [part] [volume]: a plate's ring at a place
        const Clip* c = PickSteel(std::clamp(int(num(4)), 0, kSteelParts - 1));
        if (!c) return "error no clip";
        return Play(*c, {num(1), num(2), num(3)}, n > 5 ? num(5) : 0.74f, 1), "ringing";
    }
    if (what == "quiet") return sound::SetGameGain(num(1) ? 0.0f : 1.0f), "ok";  // quiet <0|1>: only our own sounds heard (levels measured)
    if (what == "bullet") {  // the last: how many so far, from, way, range, speed
        std::snprintf(b, sizeof b, "%d %.4f %.4f %.4f %.5f %.5f %.5f %.1f %.1f", g_bullets, double(g_last[0]), double(g_last[1]), double(g_last[2]),
                      double(g_last[3]), double(g_last[4]), double(g_last[5]), double(g_last[6]), double(g_last[7]));
        return b;
    }
    return "error rangeobjects start|stop|reset|state|hits|scan|line|floor";
}

}  // namespace range
