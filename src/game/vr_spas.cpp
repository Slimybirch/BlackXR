// The SPAS-12's folding stock (user 2026-12-18), from blackVR (github.com/dpusceddu/blackVR, MIT: src/vr/spas_stock.h,
// its fold and fitted grasp; the vertex runs and pins its src/game/vr.cpp): the game's model carries the stock folded
// over the receiver, two perforated arms and an end plate, skinned to Shotgun_Root (our row 108). The off hand takes
// the arms or the plate and swings it 155 degrees over the pin above the grip, the plate turning down 115 more once
// clear; it seats with a click at either end and springs back from a short stroke. Its vertices are bent on our copy
// of the gun's draw (vr_gun.cpp VrMirror), never in the game's memory.
//
// (a shoulder anchor was tried 2026-12-18 and taken out: user, "a no-go")
//
// Frames: "theirs" is blackVR's gun frame, +y up, -z toward the muzzle: our model's (+x left, +z toward the muzzle)
// with x and z negated.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "app/app.h"
#include "common/options.h"
#include "core/log.h"
#include "xr.h"

namespace sound {
void Cue(int kind);  // mixer.cpp: our clicks (0 a rack's pull, 1 its release)
}

namespace game {
void TestEvent(const std::string& name);  // vr_totest.cpp

namespace {

struct V3 {
    float x, y, z;
};
struct Q {
    float x, y, z, w;
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Len(V3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
Q Mul(Q a, Q b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
Q Conj(Q q) { return {-q.x, -q.y, -q.z, q.w}; }
V3 Rot(Q q, V3 v) {
    const V3 u{q.x, q.y, q.z};
    const V3 t{2 * (u.y * v.z - u.z * v.y), 2 * (u.z * v.x - u.x * v.z), 2 * (u.x * v.y - u.y * v.x)};
    return v + t * q.w + V3{u.y * t.z - u.z * t.y, u.z * t.x - u.x * t.z, u.x * t.y - u.y * t.x};
}

// (blackVR's spas_stock.h) the two arms turn together on the pin above the grip; once clear of the receiver the end
// plate turns down, finishing vertical (155 + 115 degrees)
constexpr V3 kStockPin{0, .03475f, .061f}, kPlatePin{0, .082f, -.1332f};
constexpr float kStockSwing = 155.f / 57.29578f;
Q Turn(float a) { return {std::sin(a * .5f), 0, 0, std::cos(a * .5f)}; }
struct StockPose {
    Q arms, plate;
    explicit StockPose(float open) {
        arms = Turn(open * kStockSwing);
        const float t = std::clamp((open - .55f) / .45f, 0.f, 1.f);
        plate = Mul(arms, Turn((115.f / 57.29578f) * t * t * (3 - 2 * t)));
    }
    V3 Position(V3 p, bool end) const {
        const V3 pin = end ? kPlatePin : kStockPin;
        return kStockPin + Rot(arms, pin - kStockPin) + Rot(end ? plate : arms, p - pin);
    }
};

// the hold (game thread): blackVR's SpasStock
struct Stock {
    float open = 0;
    bool extended = false, held = false, latched = false;
    float contact_z = 0, last_angle = 0;
    void Cancel() { held = false, open = extended ? 1.f : 0.f; }
    static float Angle(V3 p) { return std::atan2(p.y - kStockPin.y, kStockPin.z - p.z); }
    bool Grab(V3 point) {
        if (held || (open != 0 && open != 1)) return false;
        const StockPose pose(open);
        auto nearest = [&](V3 a, V3 b, bool plate) {
            const V3 local = Rot(Conj(plate ? pose.plate : pose.arms), point - pose.Position(a, plate));
            return a + V3{0, 0, std::clamp(local.z, 0.f, b.z - a.z)};
        };
        const V3 arm = nearest(kPlatePin, {0, .082f, -.025f}, false);
        const V3 pad = nearest({0, .082f, -.201f}, kPlatePin, true);
        const float da = Len(pose.Position(arm, false) - point), dp = Len(pose.Position(pad, true) - point);
        if (std::min(da, dp) > .055f) return false;
        contact_z = std::clamp(dp < da ? pad.z : arm.z, -.160f, -.065f);
        held = true, latched = false, last_angle = Angle(point);
        return true;
    }
    // true once, when a new detent seats; a short stroke springs back
    bool Step(V3 point, bool squeezed, float dt) {
        if (held && squeezed) {
            if (latched) return false;
            const float angle = Angle(point);
            const float delta = std::remainder(angle - last_angle, 6.2831853f);
            last_angle = angle;
            if (std::hypot(point.y - kStockPin.y, point.z - kStockPin.z) < .05f || std::fabs(delta) > 1.2f) {
                Cancel();
                return false;
            }
            open = std::clamp(open + delta / kStockSwing, 0.f, 1.f);
            if (extended ? open > .035f : open < .965f) return false;
            open = extended ? 0.f : 1.f;
        } else {
            held = false;
            const float step = dt * 4.f;
            open = open >= .5f ? std::min(1.f, open + step) : std::max(0.f, open - step);
        }
        if (open != (extended ? 0.f : 1.f)) return false;
        latched = held, extended = !extended;
        return true;
    }
};

Stock g_stock;                        // game thread
std::atomic<float> g_open{0};         // for the renderer
std::atomic<bool> g_held{false}, g_ext{false};
// the hand on it (their frame, from the root): its rotation and palm, while held
std::mutex g_lock;
float g_hand_q[4], g_hand_palm[3];
// the renderer's: the root's model -> C (3x4, rows), with when
float g_root[12];
int64_t g_root_ms = 0;

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
bool IsSpas(const std::string& c) { return c == "SHG" || c == "SH5"; }

// the packed normals (DEC3N: x and y 11 bits, z 10, two's complement)
float Unpack(unsigned bits, int sign) { return float(int(bits ^ unsigned(sign)) - sign) / float(sign - 1); }
unsigned Pack(float f, int sign, unsigned mask) {
    const int v = int(std::lround(std::clamp(f, -1.f, 1.f) * float(sign - 1)));
    return (unsigned(v + sign) ^ unsigned(sign)) & mask;
}

}  // namespace

// game thread, each hands' frame of the reload (vr_reload.cpp): the off hand at hc (C), its grip; true while the stock
// holds the hand (its grips are the stock's)
bool VrSpasTick(const std::string& code, const float* hc, bool grip, bool grip_edge, bool free, float dt) {
    if (!IsSpas(code) || !xr::Active()) {
        if (g_stock.held) g_stock.Cancel();
        g_held.store(false), g_open.store(IsSpas(code) ? g_stock.open : 0.f);
        return false;
    }
    float m[12];
    {
        std::lock_guard lock(g_lock);
        if (!g_root_ms || NowMs() - g_root_ms > 250) return false;
        std::memcpy(m, g_root, sizeof m);
    }
    // the hand into the model (the root's inverse: rotation rows transposed), then theirs
    const float d[3] = {hc[0] - m[3], hc[1] - m[7], hc[2] - m[11]};
    const float mx = m[0] * d[0] + m[4] * d[1] + m[8] * d[2], my = m[1] * d[0] + m[5] * d[1] + m[9] * d[2],
                mz = m[2] * d[0] + m[6] * d[1] + m[10] * d[2];
    const V3 p{-mx, my, -mz};
    if (!g_stock.held && grip_edge && free && g_stock.Grab(p)) {
        xr::Pulse(0, 0.25f, 0.025f);
        LOGR("vr spas: the stock taken (%s)", g_stock.extended ? "open" : "folded");
    }
    if (g_stock.Step(p, grip, dt)) {
        sound::Cue(1);
        xr::Pulse(0, 0.4f, 0.04f);
        xr::Pulse(1, 0.3f, 0.04f);
        LOGR("vr spas: the stock %s", g_stock.extended ? "unfolded" : "folded");
        TestEvent(g_stock.extended ? "spas_stock_open" : "spas_stock_folded");
    }
    g_open.store(g_stock.open), g_ext.store(g_stock.extended), g_held.store(g_stock.held);
    if (g_stock.held) {
        // (blackVR's Palm) the folded grasp kept through the first quarter of the swing, then sliding inboard as the
        // plate pivots down toward the little finger
        const StockPose pose(g_stock.open);
        const float t = std::clamp((g_stock.open - .25f) / .68f, 0.f, 1.f);
        const float z = g_stock.contact_z + std::max(0.f, -.061f - g_stock.contact_z) * t * t * (3 - 2 * t);
        const Q q = Mul(pose.arms, {.4798f, -.3746f, -.4882f, .6253f});
        const V3 palm = pose.Position({-.0146f, .115f, z + .0033f}, false);
        std::lock_guard lock(g_lock);
        g_hand_q[0] = q.x, g_hand_q[1] = q.y, g_hand_q[2] = q.z, g_hand_q[3] = q.w;
        g_hand_palm[0] = palm.x, g_hand_palm[1] = palm.y, g_hand_palm[2] = palm.z;
    }
    return g_stock.held;
}

// the control channel's "spasstock open|fold" (tests: no hands to swing it in the simulator), game thread
void VrSpasDevSet(bool open) {
    g_stock.held = false, g_stock.extended = open, g_stock.open = open ? 1.f : 0.f;
    g_open.store(g_stock.open), g_ext.store(open);
    LOGR("vr spas: the stock set %s (control)", open ? "open" : "folded");
}

bool VrSpasHeld() { return g_held.load(std::memory_order_relaxed); }
bool VrSpasOpen() { return g_ext.load(std::memory_order_relaxed); }

// render thread: the hand's fit on the stock while held (their frame, from the root): false none
bool VrSpasHandFit(float* q, float* palm) {
    if (!VrSpasHeld()) return false;
    std::lock_guard lock(g_lock);
    std::memcpy(q, g_hand_q, 16), std::memcpy(palm, g_hand_palm, 12);
    return true;
}

// render thread, the SPAS's own draw (vr_gun.cpp): the root's model -> C (the stock's hand)
void VrSpasNoteRoot(const float* model_to_c) {
    std::lock_guard lock(g_lock);
    std::memcpy(g_root, model_to_c, sizeof g_root);
    g_root_ms = NowMs();
}
// render thread (vr_gun.cpp VrMirror): the SPAS's draw with its stock bent to the opening: the stock's vertices (the
// arms' and the plate's runs, as blackVR found them on both finishes) turned, their normals with them; false: as drawn
bool VrSpasBend(const std::string& code, const uint8_t* vb, uint32_t stride, uint32_t vbytes, const void* indices,
                bool index16, uint32_t count, const uint8_t*& out_v, uint32_t& out_vbytes) {
    const float open = g_open.load(std::memory_order_relaxed);
    if (!IsSpas(code) || stride != 36 || count != 5156 || open <= 0.f) return false;
    uint32_t last = 0;
    for (uint32_t i = 0; i < count; i++)
        last = std::max(last, index16 ? uint32_t(static_cast<const uint16_t*>(indices)[i]) : static_cast<const uint32_t*>(indices)[i]);
    if (last != 4971 && last != 4972) return false;
    struct Run {
        uint32_t first, n;
        bool plate;
    };
    static const Run kBlack[] = {{987, 260, false}, {1247, 247, true}, {1494, 964, false}};
    static const Run kSilver[] = {{3749, 1224, false}, {2683, 247, true}};
    const Run* runs = last == 4971 ? kBlack : kSilver;
    const int nruns = last == 4971 ? 3 : 2;
    struct Copy {
        std::vector<uint8_t> v;
        std::vector<uint8_t> rest;
        float open = -1;
        bool bad = false;
    };
    static std::map<std::pair<uint32_t, uint32_t>, Copy> copies;
    Copy& cp = copies[{vbytes, last}];
    if (cp.bad) return false;
    if (cp.rest.size() != vbytes || std::memcmp(cp.rest.data(), vb, std::min<size_t>(vbytes, 4096))) {
        cp.rest.assign(vb, vb + vbytes), cp.v = cp.rest, cp.open = -1;
        // (checked as blackVR does: each on the root, fully weighted, inside the stock's box)
        for (int r = 0; r < nruns && !cp.bad; r++)
            for (uint32_t i = runs[r].first; i < runs[r].first + runs[r].n; i++) {
                if (size_t(i + 1) * stride > vbytes) { cp.bad = true; break; }
                const uint8_t* v = vb + size_t(i) * stride;
                uint16_t bone;
                std::memcpy(&bone, v + 16, 2);
                float f[3];
                std::memcpy(f, v, 12);
                const V3 p{-f[0], f[1], -f[2]};
                const bool box = runs[r].plate ? std::fabs(p.x) <= .020f && p.y >= .069f && p.y <= .096f && p.z >= -.202f && p.z <= -.132f
                                               : std::fabs(p.x) >= .012f && std::fabs(p.x) <= .019f && p.y >= .024f && p.y <= .094f &&
                                                     p.z >= -.134f && p.z <= .073f;
                if (bone != 108 || v[12] != 255 || !box) { cp.bad = true; break; }
            }
        LOGR("vr spas: the stock's vertices %s (%s finish)", cp.bad ? "not as expected: left folded" : "found", last == 4971 ? "black" : "silver");
        if (cp.bad) return false;
    }
    if (cp.open != open) {
        cp.v = cp.rest;
        const StockPose pose(open);
        for (int r = 0; r < nruns; r++)
            for (uint32_t i = runs[r].first; i < runs[r].first + runs[r].n; i++) {
                uint8_t* v = cp.v.data() + size_t(i) * stride;
                float f[3];
                std::memcpy(f, v, 12);
                const V3 p = pose.Position({-f[0], f[1], -f[2]}, runs[r].plate);
                f[1] = p.y, f[2] = -p.z;
                std::memcpy(v, f, 12);
                uint32_t n;
                std::memcpy(&n, v + 24, 4);
                V3 nv{-Unpack(n & 2047, 1024), Unpack((n >> 11) & 2047, 1024), -Unpack(n >> 22, 512)};
                nv = Rot(runs[r].plate ? pose.plate : pose.arms, nv);
                n = Pack(-nv.x, 1024, 2047) | (Pack(nv.y, 1024, 2047) << 11) | (Pack(-nv.z, 512, 1023) << 22);
                std::memcpy(v + 24, &n, 4);
            }
        cp.open = open;
    }
    out_v = cp.v.data(), out_vbytes = uint32_t(cp.v.size());
    return true;
}

}  // namespace game
