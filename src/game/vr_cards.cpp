// The buff cards' pouch (user 2026-12-29: a forearm map case in the game's black cloth, the two cards where the picture's pen
// is, the flap over them empty inside, no flag): how it looks now, its meshes and places. Its picture is cards.png
// (tools/cards, our drawings) with the cloth, webbing and buckle of mission 9's black-clad soldiers' texture put in
#include "game/vr_cards.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "core/log.h"
#include "game/onslaught.h"
#include "xr.h"

#include "game/card_eat.h"
#include "game/card_take.h"
#include "game/flap_lift.h"

namespace sound { void CuePcm(const int16_t* p, uint32_t frames, uint32_t rate, float gain, float l = 1, float r = 1); }  // mixer.cpp
namespace weapons { bool DiscFile(const std::string& path, std::vector<uint8_t>& out); }

namespace game {
namespace {
std::mutex g_lock;
CardsLook g_look;
std::atomic<bool> g_up{false}, g_busy{false}, g_open{false};
std::atomic<float> g_squeeze{0}, g_snap{0}, g_snap_x{0}, g_snap_angle{0};
double g_shown_at = 0, g_taken_at = 0;
std::vector<uint8_t> g_cloth;  // B G R A, kClothW x kClothH, guarded by g_lock
constexpr uint32_t kClothW = 512, kClothH = 256;
constexpr int kWavesShown = 8;
constexpr float kAtlasW = 1120, kAtlasH = 4312, kCellW = 224, kCellH = 314;
constexpr float kHingeZ = 0.010f, kCardZ = 0.0090f;

double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
void Unit(float* v) {
    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-6f) for (int i = 0; i < 3; i++) v[i] /= l;
}
void Cross3(const float* a, const float* b, float* o) {
    o[0] = a[1] * b[2] - a[2] * b[1], o[1] = a[2] * b[0] - a[0] * b[2], o[2] = a[0] * b[1] - a[1] * b[0];
}
// the gun hand: its controller's axes (columns) and place, local space
bool GunHand(float* A, float* p) { return VrHandPose(1, A, p); }
void At(const float* A, const float* p, float x, float y, float z, float* o) {
    for (int i = 0; i < 3; i++) o[i] = p[i] + A[i * 3] * x + A[i * 3 + 1] * y + A[i * 3 + 2] * z;
}
constexpr float kPinch[3] = {-0.030f, 0.030f, -0.088f};
// a card between the fingers: its up away from the hand and a little to the left, its face up at the player
void HeldCard(const float* A, const float* p, float* m) {
    constexpr float lean = 0.35f, tip = 0.50f;  // radians: to the left, the far end up
    const float u0[3] = {0, std::sin(tip), -std::cos(tip)}, n0[3] = {0, std::cos(tip), std::sin(tip)};
    float x[3], u[3], n[3], c[3];
    const float ux = -std::sin(lean), uy = std::cos(lean);
    const float ul[3] = {ux, uy * u0[1], uy * u0[2]}, xl[3] = {uy, -ux * u0[1], -ux * u0[2]};
    const float zero[3] = {};
    At(A, zero, ul[0], ul[1], ul[2], u), At(A, zero, xl[0], xl[1], xl[2], x), At(A, zero, n0[0], n0[1], n0[2], n);
    At(A, p, kPinch[0], kPinch[1], kPinch[2], c);
    for (int i = 0; i < 3; i++) m[i * 4] = x[i], m[i * 4 + 1] = u[i], m[i * 4 + 2] = n[i], m[i * 4 + 3] = c[i] + u[i] * 0.026f;
}
void Mul(const float* a, const float* b, float* o) {  // 3 x 4 each
    float r[12];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++) r[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] + (j == 3 ? a[i * 4 + 3] : 0);
    std::memcpy(o, r, sizeof r);
}

// ---- the meshes: each part in its own metres (x toward the hand, y away over the arm, z out of it)
struct Uv { float x0, y0, x1, y1; };  // the picture's pixels
constexpr Uv kCloth{900, 946, 1116, 1088}, kStrap{896, 1097, 1120, 1145}, kBuckle{896, 1150, 1120, 1192}, kBinding{896, 1200, 1120, 1250}, kEdge{680, 1160, 890, 1250};
struct Mesh {
    std::vector<uint8_t> v;
    std::vector<uint16_t> i;
    int bone = 0;
    uint16_t Put(float x, float y, float z, const float* n, float u, float w) {
        uint8_t b[36] = {};
        const float p[3] = {x, y, z}, t[2] = {u / kAtlasW, w / kAtlasH};
        std::memcpy(b, p, 12);
        b[12] = 255;
        const int16_t ix = int16_t(bone);
        std::memcpy(b + 16, &ix, 2);
        auto q = [](float a, int bits) { const int m = (1 << (bits - 1)) - 1; return uint32_t(int(std::lround(std::clamp(a, -1.0f, 1.0f) * float(m)))) & ((1u << bits) - 1); };
        const uint32_t pn = q(n[0], 11) | q(n[1], 11) << 11 | q(n[2], 10) << 22;
        std::memcpy(b + 24, &pn, 4), std::memcpy(b + 28, t, 8);
        v.insert(v.end(), b, b + 36);
        return uint16_t(v.size() / 36 - 1);
    }
    void Tri(uint16_t a, uint16_t b, uint16_t c) { i.insert(i.end(), {a, b, c, a, c, b}); }
    // four corners round, the picture's u along a to b
    void Quad(const float (*p)[3], const Uv& t, bool turned = false) {
        const float e[3] = {p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2]}, f[3] = {p[3][0] - p[0][0], p[3][1] - p[0][1], p[3][2] - p[0][2]};
        float n[3];
        Cross3(e, f, n);
        Unit(n);
        const float uv[4][2] = {{t.x0, t.y1}, {t.x1, t.y1}, {t.x1, t.y0}, {t.x0, t.y0}};
        uint16_t k[4];
        for (int c = 0; c < 4; c++) { const float* w = uv[turned ? (c + 1) & 3 : c]; k[c] = Put(p[c][0], p[c][1], p[c][2], n, w[0], w[1]); }
        Tri(k[0], k[1], k[2]), Tri(k[0], k[2], k[3]);
    }
    void Box(float x0, float x1, float y0, float y1, float z0, float z1, const Uv& t, bool turned = false) {
        const float a[4][3] = {{x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}}, b[4][3] = {{x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}};
        const float c[4][3] = {{x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}}, d[4][3] = {{x1, y1, z0}, {x0, y1, z0}, {x0, y1, z1}, {x1, y1, z1}};
        const float e[4][3] = {{x0, y1, z0}, {x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}}, f[4][3] = {{x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1}};
        Quad(a, t, turned), Quad(b, t, turned);
        const Uv side{t.x0, t.y0, t.x1, t.y0 + (t.y1 - t.y0) * 0.12f};
        Quad(c, side), Quad(d, side), Quad(e, side), Quad(f, side);
    }
    void Border(float hx, float y0, float y1, float w, float z0, float z1) {
        Box(-hx, hx, y0, y0 + w, z0, z1, kBinding), Box(-hx, hx, y1 - w, y1, z0, z1, kBinding);
        Box(-hx, -hx + w, y0 + w, y1 - w, z0, z1, kBinding, true), Box(hx - w, hx, y0 + w, y1 - w, z0, z1, kBinding, true);
    }
};
// (the newer ones' cells are under the numbers: 9 cards, 4 bad ones, a cell of drawbacks)
Uv Cell2(int c) { return {float(c % 5) * kCellW, 1700 + float(c / 5) * kCellH, float(c % 5 + 1) * kCellW, 1700 + float(c / 5 + 1) * kCellH}; }
Uv Cell(int c) { return {float(c % 5) * kCellW, float(c / 5) * kCellH, float(c % 5 + 1) * kCellW, float(c / 5 + 1) * kCellH}; }

// the run's numbers on the flap's outside (user 2026-12-29: the hud on the wrist), on a plate of their own
void Plate(Mesh& m, const int* info, bool twice) {
    constexpr float z = 0.0068f;
    constexpr Uv blank{600, 1578, 700, 1650};
    m.Box(-0.067f, 0.067f, -0.0565f, -0.0055f, 0.0035f, z, blank);
    auto put = [&](float cx, float cy, float w, float h, const Uv& t) {
        const float p[4][3] = {{cx - w / 2, cy - h / 2, z + 0.0004f}, {cx + w / 2, cy - h / 2, z + 0.0004f}, {cx + w / 2, cy + h / 2, z + 0.0004f}, {cx - w / 2, cy + h / 2, z + 0.0004f}};
        m.Quad(p, t);
    };
    static constexpr float kAt[5][2] = {{-0.044f, 0}, {0, 0}, {0.044f, 0}, {-0.0325f, -0.0245f}, {0.0325f, -0.0245f}};
    for (int i = 0; i < 5; i++) {
        put(kAt[i][0], kAt[i][1] - 0.0110f, 0.0364f, 0.0065f, {float(i) * 224 + 1, 1659, float(i + 1) * 224 - 1, 1699});
        std::string n = std::to_string(std::max(0, info[i]));
        if (i == 3) n = "$" + n;
        if (i == 3 && twice) n += " 2x";
        const float h = 0.0138f, w = h * (n.size() > 8 ? 0.44f : n.size() > 6 ? 0.5f : 0.6f);
        for (size_t k = 0; k < n.size() && k < 11; k++) {
            if (n[k] == ' ') continue;
            const float u = float(n[k] == '$' ? 10 : n[k] == 'x' ? 11 : n[k] - '0') * 48;
            put(kAt[i][0] + (float(k) - float(n.size() - 1) / 2) * w * 0.92f, kAt[i][1] - 0.0218f, w, h, {u + 1, 1575, u + 47, 1655});
        }
    }
}
// the cards on now and their drawbacks, a tab each on the flap's lower half (user 2026-12-30: off the off hand, all of it at
// a look at the wrist)
void Tabs(Mesh& m, const int* tabs, int n) {
    constexpr float z = 0.0068f, x0 = -0.067f, top = -0.0580f, foot = -0.0935f;
    constexpr Uv blank{600, 1578, 700, 1650};
    m.Box(x0, -x0, foot, top, 0.0035f, z, blank);
    const int cols = n <= 4 ? 2 : 3, rows = (n + cols - 1) / cols;
    const float h = n <= 4 ? 0.0148f : 0.0106f, w = n <= 4 ? 0.0635f : 0.0434f, dy = h + 0.0010f, dx = w + 0.0010f;
    for (int i = 0; i < n; i++) {
        const int row = i / cols, in_row = std::min(cols, n - row * cols);
        const float cx = (float(i % cols) - float(in_row - 1) / 2) * dx, cy = (top + foot) / 2 - (float(row) - float(rows - 1) / 2) * dy;
        const float p[4][3] = {{cx - w / 2, cy - h / 2, z + 0.0004f}, {cx + w / 2, cy - h / 2, z + 0.0004f}, {cx + w / 2, cy + h / 2, z + 0.0004f}, {cx - w / 2, cy + h / 2, z + 0.0004f}};
        const float u = float(tabs[i] % 5) * 224, v = 3584 + float(tabs[i] / 5) * 52;
        m.Quad(p, {u + 1, v + 1, u + 223, v + 51});
    }
}
void Case(Mesh& m, const int* info, bool twice, const int* tabs) {
    constexpr float hx = kPouchHalfW, hy = kPouchHalfH;
    m.bone = 0;
    m.Box(-hx, hx, -hy, hy, 0, 0.006f, kCloth);
    m.Border(hx, -hy, hy, 0.0065f, -0.001f, 0.0088f);
    // the cards' pockets: a strip of webbing between them, a lip under them
    m.Box(-0.0024f, 0.0024f, -hy + 0.006f, hy - 0.006f, 0.006f, 0.0082f, kStrap, true);
    // the two straps round the arm
    for (float x : {-0.052f, 0.052f}) {
        constexpr int n = 20;
        for (int k = 0; k < n; k++) {
            const float a = float(k) * 6.2831853f / n, b = float(k + 1) * 6.2831853f / n;
            auto y = [](float t) { return std::cos(t) * 0.051f; };
            auto z = [](float t) { return std::sin(t) * 0.050f - 0.047f; };
            const float p[4][3] = {{x - 0.011f, y(a), z(a)}, {x - 0.011f, y(b), z(b)}, {x + 0.011f, y(b), z(b)}, {x + 0.011f, y(a), z(a)}};
            const float at = float(k % 5) / 5 * (kStrap.x1 - kStrap.x0);
            m.Quad(p, {kStrap.x0 + at, kStrap.y0, kStrap.x0 + at + (kStrap.x1 - kStrap.x0) / 5, kStrap.y1});
        }
    }
    // the flap, from its hinge down (-y); its outside is z's: closed by two buckled straps, a bare patch between them
    m.bone = 3;
    m.Box(-hx, hx, -kFlapH, 0, 0, 0.0035f, kCloth);
    m.Border(hx, -kFlapH, 0, 0.0065f, -0.0008f, 0.0046f);
    int on = 0;
    while (on < 9 && tabs[on] >= 0) on++;
    for (float x : {-0.052f, 0.052f}) {
        m.Box(x - 0.011f, x + 0.011f, -kFlapH - 0.002f, 0.002f, 0.0035f, 0.0056f, kStrap, true);
        if (!on) m.Box(x - 0.0145f, x + 0.0145f, -0.092f, -0.058f, 0.0052f, 0.0098f, kBuckle, true);
    }
    if (info) Plate(m, info, twice);
    else if (!on) m.Box(-0.032f, 0.032f, -0.074f, -0.030f, 0.0035f, 0.0044f, kBinding);
    if (on) Tabs(m, tabs, on);
    // (its inside: a second panel, stitched round, nothing in it)
    m.Box(-hx + 0.012f, hx - 0.012f, -kFlapH + 0.012f, -0.010f, -0.0007f, 0, kCloth);
}
Uv Face(int card) {
    if (card <= onslaught::cGod) return Cell(card);
    if (card == onslaught::cDual) return Cell2(14);
    if (card < onslaught::cBuddy) return Cell2(card - onslaught::cVampire);
    if (card < onslaught::kDeckCards) return Cell2(15 + card - onslaught::cBuddy);  // (co-op's: three rows more, 11 cards and 4 bad ones)
    const int e = card - onslaught::kDeckCards;
    if (e >= onslaught::eChained) return Cell2(26 + e - onslaught::eChained);
    return e <= onslaught::eGunners ? Cell(20 + e) : Cell2(9 + e - onslaught::eLights);
}
void OneCard(Mesh& m, int bone, int card, int curse, int waves, bool spent = false, bool gold = false) {
    if (card < 0) return;
    m.bone = bone;
    constexpr float hw = kCardW / 2, hh = kCardH / 2, r = 0.0034f, t = 0.0004f;
    const Uv face = Face(card), back = Cell(16);
    const float up[3] = {0, 0, 1}, down[3] = {0, 0, -1};
    std::vector<uint16_t> f, b, e0, e1;
    std::vector<std::array<float, 2>> o;
    for (int c = 0; c < 4; c++)
        for (int k = 0; k < 4; k++) {
            const float a = (float(c) + float(k) / 3) * 1.5707963f;
            const float cx = (c == 0 || c == 3 ? 1.0f : -1.0f) * (hw - r), cy = (c < 2 ? 1.0f : -1.0f) * (hh - r);
            o.push_back({cx + std::cos(a) * r, cy + std::sin(a) * r});
        }
    auto pu = [](const Uv& w, float x) { return w.x0 + 1 + (x / kCardW + 0.5f) * (w.x1 - w.x0 - 2); };
    auto pv = [](const Uv& w, float y) { return w.y0 + 1 + (0.5f - y / kCardH) * (w.y1 - w.y0 - 2); };
    const uint16_t fc = m.Put(0, 0, t, up, pu(face, 0), pv(face, 0)), bc = m.Put(0, 0, -t, down, pu(back, 0), pv(back, 0));
    for (const auto& q : o) {
        float n[3] = {q[0], q[1], 0};
        Unit(n);
        f.push_back(m.Put(q[0], q[1], t, up, pu(face, q[0]), pv(face, q[1])));
        b.push_back(m.Put(q[0], q[1], -t, down, pu(back, -q[0]), pv(back, q[1])));
        e0.push_back(m.Put(q[0], q[1], t, n, kEdge.x0 + 20, kEdge.y0 + 20)), e1.push_back(m.Put(q[0], q[1], -t, n, kEdge.x0 + 40, kEdge.y0 + 40));
    }
    for (size_t k = 0; k < o.size(); k++) {
        const size_t j = (k + 1) % o.size();
        m.Tri(fc, f[k], f[j]), m.Tri(bc, b[j], b[k]), m.Tri(e0[k], e1[k], e1[j]), m.Tri(e0[k], e1[j], e0[j]);
    }
    auto x = [](float p) { return (p / kCellW - 0.5f) * kCardW; };
    auto y = [](float p) { return (0.5f - p / kCellH) * kCardH; };
    // for how many waves, in the empty corner (user 2027-01-01)
    constexpr float foot = 4286;  // (the picture's last row: SPENT, 5 to 8, the gold, the dark)
    auto flat = [&](float x0, float y0, float x1, float y1, const Uv& w, float z = 0.0005f) {
        const float p[4][3] = {{x(x0), y(y1), t + z}, {x(x1), y(y1), t + z}, {x(x1), y(y0), t + z}, {x(x0), y(y0), t + z}};
        m.Quad(p, w);
    };
    if (gold) {
        constexpr Uv g{500, foot - 10, 540, foot + 10};
        flat(-5, -5, 229, 8, g, 0.0008f), flat(-5, 306, 229, 319, g, 0.0008f), flat(-5, 8, 8, 306, g, 0.0008f), flat(216, 8, 229, 306, g, 0.0008f);
    }
    if (waves > 4) {
        const float u = 224 + float(std::min(waves, kWavesShown) - 5) * 60;
        flat(152, 8, 214, 70, {u + 1, foot - 25, u + 51, foot + 25});
    }
    // (run out: dark slats over it, its face still read between them, and the word)
    if (spent) {
        constexpr Uv dark{580, foot - 10, 620, foot + 10};
        // (its rank and suit left clear, both corners: what it takes to wake it. Its drawback too, that wakes with it)
        for (float at = 10; at < (curse < 0 ? 300 : 256); at += 14) flat(at < 84 ? 52 : 8, at, at > 228 ? 172 : 216, at + 7, dark, 0.0006f);
        flat(8, 134, 216, 182, {1, foot - 25, 223, foot + 25}, 0.0011f);
    }
    if (waves >= 1 && waves <= 4) {
        const float p[4][3] = {{x(152), y(70), t + 0.0005f}, {x(214), y(70), t + 0.0005f}, {x(214), y(8), t + 0.0005f}, {x(152), y(8), t + 0.0005f}};
        const float u = 760 + float(waves - 1) * 80;
        m.Quad(p, {u + 2, 1576, u + 78, 1652});
    }
    if (curse < 0) return;
    // its drawback, a red strip across the foot
    const bool older = curse <= onslaught::uNoReticle;
    const Uv w = older ? Cell(17 + curse / 6) : Cell2(13);
    const float row = float(older ? curse % 6 : curse - onslaught::uButter);
    const Uv strip{w.x0 + 1, w.y0 + row * 52 + 1, w.x1 - 1, w.y0 + row * 52 + 51};
    const float p[4][3] = {{x(7), y(307), t + 0.0005f}, {x(184), y(307), t + 0.0005f}, {x(184), y(265), t + 0.0005f}, {x(7), y(265), t + 0.0005f}};
    m.Quad(p, strip);
}
}  // namespace

void CardsShow(const CardsLook* look) {
    std::lock_guard lock(g_lock);
    if (!look) {
        g_up = false, g_busy = false;
        return;
    }
    if (!g_up) g_shown_at = Now();
    if (look->held >= 0 && (g_look.held < 0 || !g_up)) g_taken_at = Now();
    g_look = *look;
    g_busy = look->busy, g_open = look->angle > 0.35f, g_squeeze = look->squeeze, g_snap = look->snap, g_snap_x = look->snap_x, g_snap_angle = look->angle, g_up = true;
}
bool CardsBusy() { return g_up.load(std::memory_order_relaxed) && g_busy.load(std::memory_order_relaxed); }
bool CardsOpen() { return CardsUp() && g_open.load(std::memory_order_relaxed); }
bool CardsUp() { return g_up.load(std::memory_order_relaxed); }
bool CardsHand(float& squeeze) {
    squeeze = g_squeeze.load(std::memory_order_relaxed);
    return VrStowed();
}
bool CardsPouch(float* at, float* ax) {
    float w[3], way[3], palm[3], n[3], y[3];
    if (!VrPouchArm(w, way, palm)) return false;
    // on the arm's back: away from the palm, square to the arm
    const float d = palm[0] * way[0] + palm[1] * way[1] + palm[2] * way[2];
    for (int i = 0; i < 3; i++) n[i] = way[i] * d - palm[i];
    Unit(n);
    Cross3(n, way, y);
    for (int i = 0; i < 3; i++) ax[i * 3] = way[i], ax[i * 3 + 1] = y[i], ax[i * 3 + 2] = n[i], at[i] = w[i] - way[i] * 0.114f + n[i] * 0.050f;
    return true;
}
bool CardsPinch(float* p) {
    float A[9], h[3];
    if (!GunHand(A, h)) return false;
    At(A, h, kPinch[0], kPinch[1], kPinch[2], p);
    return true;
}
bool CardsSnap(float* off) {
    float s = g_snap.load(std::memory_order_relaxed), at[3], ax[9], p[3];
    if (!CardsUp() || s <= 0.001f || !CardsPouch(at, ax) || !CardsPinch(p)) return false;
    s = s * s * (3 - 2 * s);
    // (a finger's width in from its free edge)
    const float a = g_snap_angle.load(std::memory_order_relaxed), r = kFlapH - 0.010f;
    const float q[3] = {g_snap_x.load(std::memory_order_relaxed), kPouchHalfH - std::cos(a) * r, kHingeZ + std::sin(a) * r};
    for (int i = 0; i < 3; i++) off[i] = (at[i] + ax[i * 3] * q[0] + ax[i * 3 + 1] * q[1] + ax[i * 3 + 2] * q[2] - p[i]) * s;
    return true;
}
void CardsHeldAt(float* p) {
    float A[9], h[3], m[12];
    if (!GunHand(A, h)) return (void)std::memset(p, 0, 12);
    HeldCard(A, h, m);
    for (int i = 0; i < 3; i++) p[i] = m[i * 4 + 3];
}
void CardsLift() {
    static const std::vector<int16_t> pcm = [] {
        std::vector<int16_t> v(kFlapLiftSize / 2);
        std::memcpy(v.data(), kFlapLift, v.size() * 2);
        return v;
    }();
    sound::CuePcm(pcm.data(), uint32_t(pcm.size()), 22050, 1.0f);
}
void CardsTake() {
    // (the user's own, 2026-12-29)
    static const std::vector<int16_t> pcm = [] {
        std::vector<int16_t> v(kCardTakeSize / 2);
        std::memcpy(v.data(), kCardTake, v.size() * 2);
        return v;
    }();
    sound::CuePcm(pcm.data(), uint32_t(pcm.size()), 22050, 1.0f);
}
void CardsBite() {
    // (the user's pick of the mixes, 2026-12-29: the paper crumpled, then the chewing's first seconds)
    static const std::vector<int16_t> pcm = [] {
        std::vector<int16_t> v(kCardEatSize / 2);
        std::memcpy(v.data(), kCardEat, v.size() * 2);
        return v;
    }();
    sound::CuePcm(pcm.data(), uint32_t(pcm.size()), 22050, 1.0f);
}

void CardsLoadCloth() {
    {
        std::lock_guard lock(g_lock);
        if (!g_cloth.empty()) return;
    }
    // mission 9's black-clad soldier, bc1_sd1_bla: its header's name at +0x44, its texels (dxt1) from +0x80
    std::vector<uint8_t> d, px;
    static const char name[] = "bc1_sd1_bla";
    if (weapons::DiscFile("Levels\\Level_08\\stg_0001\\stlevel.bin", d))
        for (size_t at = 0; at + 0x80 + kClothW * kClothH / 2 <= d.size(); at += 0x10) {
            if (std::memcmp(&d[at + 0x44], name, sizeof name)) continue;
            uint32_t f;
            std::memcpy(&f, &d[at + 0xC], 4);
            if ((f >> 8 & 0xFF) != 0x0C || 1u << (f >> 20 & 15) != kClothW || 1u << (f >> 24 & 15) != kClothH) continue;
            px.resize(size_t(kClothW) * kClothH * 4);
            const uint8_t* b = &d[at + 0x80];
            for (uint32_t by = 0; by < kClothH; by += 4)
                for (uint32_t bx = 0; bx < kClothW; bx += 4, b += 8) {
                    const uint32_t c0 = b[0] | b[1] << 8, c1 = b[2] | b[3] << 8;
                    int c[4][3];
                    for (int k = 0; k < 2; k++) {
                        const uint32_t v = k ? c1 : c0;
                        c[k][2] = int(v >> 11) * 255 / 31, c[k][1] = int(v >> 5 & 63) * 255 / 63, c[k][0] = int(v & 31) * 255 / 31;
                    }
                    for (int j = 0; j < 3; j++) {
                        c[2][j] = c0 > c1 ? (2 * c[0][j] + c[1][j]) / 3 : (c[0][j] + c[1][j]) / 2;
                        c[3][j] = c0 > c1 ? (c[0][j] + 2 * c[1][j]) / 3 : 0;
                    }
                    for (uint32_t y = 0; y < 4; y++)
                        for (uint32_t x = 0; x < 4; x++) {
                            const int* w = c[b[4 + y] >> (x * 2) & 3];
                            uint8_t* o = &px[(size_t(by + y) * kClothW + bx + x) * 4];
                            o[0] = uint8_t(w[0]), o[1] = uint8_t(w[1]), o[2] = uint8_t(w[2]), o[3] = 255;
                        }
                }
            break;
        }
    LOGR("cards: the pouch's cloth %s", px.empty() ? "not on this disc: a plain black" : "from mission 9's soldiers");
    if (px.empty()) px = {1};
    std::lock_guard lock(g_lock);
    g_cloth = std::move(px);
}
void CardsPaint(uint8_t* out, uint32_t w, uint32_t h) {
    if (w != uint32_t(kAtlasW) || h != uint32_t(kAtlasH)) return LOGR("cards: the deck's picture is %u x %u", w, h);
    std::lock_guard lock(g_lock);
    const bool ok = g_cloth.size() > 4;
    // (the alpha is the gun shader's shine: cloth has next to none, the cards a little)
    constexpr uint8_t kDull = 12;
    for (size_t i = 3; i < size_t(w) * h * 4; i += 4) out[i] = 60;
    // a piece of the soldier's texture (sx, sy, sw, sh; turned: its height along the row) over a piece of ours, smooth, with
    // a weave of our own on it (theirs is a texel to half a centimetre there) and lifted: seen from a hand's length
    auto lay = [&](int dx, int dy, int dw, int dh, float sx, float sy, float sw, float sh, bool turned, float gain, float weave) {
        for (int y = 0; y < dh; y++)
            for (int x = 0; x < dw; x++) {
                const float a = (float(x) + 0.5f) / float(dw), b = (float(y) + 0.5f) / float(dh);
                const float u = sx + (turned ? b : a) * sw - 0.5f, v = sy + (turned ? a : b) * sh - 0.5f;
                const int x0 = std::clamp(int(u), 0, int(kClothW) - 2), y0 = std::clamp(int(v), 0, int(kClothH) - 2);
                const float fx = std::clamp(u - float(x0), 0.0f, 1.0f), fy = std::clamp(v - float(y0), 0.0f, 1.0f);
                const uint32_t n = uint32_t(x * 7349 + y * 9151) * 2654435761u;
                const float thread = 1 + weave * (((x / 2 + y / 2) & 1 ? 0.5f : -0.5f) + (float(n >> 24) / 255 - 0.5f));
                uint8_t* o = out + (size_t(dy + y) * w + size_t(dx + x)) * 4;
                for (int j = 0; j < 3; j++) {
                    float c = 34;
                    if (ok) {
                        auto t = [&](int ax, int ay) { return float(g_cloth[(size_t(ay) * kClothW + size_t(ax)) * 4 + size_t(j)]); };
                        c = (t(x0, y0) * (1 - fx) + t(x0 + 1, y0) * fx) * (1 - fy) + (t(x0, y0 + 1) * (1 - fx) + t(x0 + 1, y0 + 1) * fx) * fy;
                    }
                    o[j] = uint8_t(std::clamp(c * gain * thread, 0.0f, 255.0f));
                }
                o[3] = kDull;
            }
    };
    lay(896, 942, 224, 152, 290, 214, 46, 30, false, 0.62f, 0.26f);  // the cloth
    lay(896, 1094, 224, 54, 141, 28, 12, 44, true, 0.95f, 0.20f);    // the webbing
    lay(896, 1148, 224, 46, 187, 139, 42, 11, false, 1.1f, 0.06f);   // the buckle
    lay(896, 1194, 224, 62, 160, 88, 38, 12, false, 0.42f, 0.34f);   // the binding
}

bool CardsParts(float (*m)[12]) {
    float at[3], ax[9];
    if (!CardsUp() || !CardsPouch(at, ax)) return false;
    std::lock_guard lock(g_lock);
    const CardsLook& l = g_look;
    const double now = Now();
    float s = std::clamp(float(now - g_shown_at) / 0.25f, 0.05f, 1.0f);
    s = s * s * (3 - 2 * s);
    float base[12];
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) base[i * 4 + j] = ax[i * 3 + j] * s;
        base[i * 4 + 3] = at[i];
    }
    std::memcpy(m[0], base, 48);
    const float c = std::cos(l.angle), sn = std::sin(l.angle);
    const float flap[12] = {1, 0, 0, 0, 0, c, sn, kPouchHalfH, 0, -sn, c, kHingeZ};
    Mul(base, flap, m[1]);
    static float lift[3 + kKeptCards] = {}, last_held[12] = {};
    float pocket[2][12];
    for (int k = 0; k < 2 + kKeptCards; k++) lift[k] += ((l.hover == k ? 0.010f + 0.010f * l.squeeze : 0.0f) - lift[k]) * 0.2f;
    for (int k = 0; k < 2; k++) {
        const float slot[12] = {1, 0, 0, k ? kCardX : -kCardX, 0, 1, 0, 0, 0, 0, 1, kCardZ + lift[k]};
        Mul(base, slot, pocket[k]);
        std::memcpy(m[2 + k], pocket[k], 48);
    }
    // the flap's: on its inside, smaller, upright with it open
    for (int i = 0; i <= kKeptCards; i++) {
        constexpr float q = kKeptSize;
        const int at = i < kKeptCards ? i : l.brief_at;
        const bool over = at >= kKeptCards;  // (no place free: across the last two, before them)
        const float slot[12] = {q, 0, 0, over ? kKeptX * 0.5f : kKeptX * float(at - 1), 0, -q, 0, kKeptY - (over ? 0.014f : 0.0f), 0, 0, -1, -0.0024f - (over ? 0.004f : 0.0f) - lift[2 + i]};
        float* o = m[5 + i];
        Mul(m[1], slot, o);
        if (l.kept_t[i] >= 1 || l.kept_from[i] < 0) continue;
        float t = std::clamp(l.kept_t[i], 0.0f, 1.0f);
        t = t * t * (3 - 2 * t);
        const float* from = pocket[l.kept_from[i] & 1];
        for (int j = 0; j < 12; j++) o[j] = from[j] + (o[j] - from[j]) * t;
        for (int j = 0; j < 3; j++) o[j * 4 + 3] += ax[j * 3 + 2] * 0.035f * std::sin(3.14159f * t);
    }
    // the hand's: out of its place to the fingers, or let fall
    float* o = m[4];
    std::memcpy(o, base, 48);
    if (l.fall >= 0) {
        std::memcpy(o, last_held, 48);
        o[7] -= 4.9f * l.fall * l.fall;
        return true;
    }
    float A[9], p[3], held[12];
    if (l.held < 0 || !GunHand(A, p)) return true;
    HeldCard(A, p, held);
    const float* from = l.held_from >= 2 ? m[5 + std::min(l.held_from - 2, kKeptCards - 1)] : pocket[l.held_from & 1];
    const float t = std::clamp(float(now - g_taken_at) / 0.16f, 0.0f, 1.0f);
    for (int i = 0; i < 12; i++) o[i] = from[i] + (held[i] - from[i]) * t;
    std::memcpy(last_held, o, 48);
    return true;
}
bool CardsMesh(const uint8_t*& verts, uint32_t& vbytes, const uint16_t*& idx, uint32_t& count) {
    static Mesh m;
    static int made[45];
    static bool any = false;
    static int fell = -1, fell_curse = -1, fell_waves = 0;  // (the one let fall: gone from the look, still in the air)
    std::lock_guard lock(g_lock);
    const CardsLook& l = g_look;
    if (l.held >= 0) fell = l.held, fell_curse = l.held_curse, fell_waves = l.waves[2];
    const bool held = l.held >= 0 || (l.fall >= 0 && l.fall < 0.6f);
    int now[45] = {l.card[0], l.card[1], held ? fell : -1, l.kept[0], l.kept[1], l.kept[2], l.kept[3],
                         l.curse[0], l.curse[1], held ? fell_curse : -1, l.kept_curse[0], l.kept_curse[1], l.kept_curse[2], l.kept_curse[3],
                         l.hud, l.info[0], l.info[1], l.info[2], l.info[3], l.info[4], l.twice};
    std::memcpy(now + 21, l.tabs, sizeof l.tabs), std::memcpy(now + 30, l.waves, sizeof l.waves);
    if (held) now[32] = fell_waves;
    for (int i = 0; i < 3; i++) now[37 + i] = l.spent[i];
    for (int i = 0; i < 5; i++) now[40 + i] = l.gold[i];
    if (!any || std::memcmp(made, now, sizeof made)) {
        any = true;
        std::memcpy(made, now, sizeof made);
        m = Mesh{};
        Case(m, l.hud ? l.info : nullptr, l.twice, l.tabs);
        for (int k = 0; k < 7; k++) OneCard(m, 6 + k * 3, now[k], now[7 + k], now[30 + k], k >= 3 && k < 6 && now[34 + k], k < 2 ? now[40 + k] : k >= 3 && k < 6 && now[39 + k]);
    }
    verts = m.v.data(), vbytes = uint32_t(m.v.size()), idx = m.i.data(), count = uint32_t(m.i.size());
    return count > 0;
}
}  // namespace game
