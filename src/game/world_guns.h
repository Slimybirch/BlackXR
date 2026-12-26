// The guns as others see them (on the floor, on the range's wall, in an enemy's or a partner's hands), made from the
// hand's (user 2026-12-25: "use all the guns' real textures on their world models"). The game's own, BG1_<code>_LOD,
// are plain things of some 500 triangles with a 128 x 128 texture; the hand's, in its .db, have ten times that and
// 512 x 256. Theirs is read off the player's disc, set where the plain one was (its size and shift per gun, found by
// fitting one onto the other, the grips together), the parts only a reload shows left out, the sides the game never made
// and our stocks added, and its texture given the smaller sizes it lacks. weapons.cpp WorldGuns puts them in the game's
// models. Nothing of the game's here: its bytes come in, ours go out (so it runs on its own too, for pictures)
#pragma once
#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "game/gun_mesh.h"

namespace game::worldguns {
struct Vertex {
    float p[3];
    uint32_t n;  // 11:11:10
    float uv[2];
};
static_assert(sizeof(Vertex) == 24);
struct Mesh {
    std::vector<Vertex> v;
    std::vector<uint16_t> i;  // a list, wound the game's way
};
struct Stock {
    const float* pos = nullptr;
    const float* nrm = nullptr;
    const uint16_t* idx = nullptr;
    size_t nv = 0, ni = 0;
};
struct Made {
    Mesh near_, far_;
    std::vector<uint8_t> tex;  // DXT, every level
    uint32_t w = 0, h = 0, fmt = 0, levels = 0;
    uint32_t word = 0;         // its format word, as D3D has it
};
struct Place {
    const char* code;
    float size, y, z;      // where the hand's point goes: its own times size, plus these
    int loose[7];          // bones left out (a reload's shell, a speedloader)
    int patch[4];          // for a stock of ours: a plain patch of the gun's texture, texels
};
constexpr Place kPlaces[] = {
    {"AK1", 1.080f, -0.0215f, 0.0700f, {}, {}},  {"ASR", 1.130f, -0.0448f, 0.0850f, {}, {132, 74, 222, 102}},
    {"BNS", 1.170f, -0.0030f, 0.0680f, {96}, {34, 108, 44, 130}},  {"GK1", 1.175f, -0.0344f, 0.0790f, {}, {}},
    {"GRL", 0.991f, 0.0058f, 0.0746f, {}, {}},   {"HVY", 1.300f, -0.0205f, 0.0860f, {}, {132, 74, 222, 102}},
    {"M16", 1.200f, -0.0456f, 0.0750f, {}, {60, 108, 95, 140}},  {"MGN", 1.000f, -0.0282f, 0.0818f, {9}, {}},
    {"MP1", 1.200f, -0.0310f, 0.0760f, {}, {}},  {"P90", 1.020f, -0.0069f, 0.0838f, {}, {}},
    {"PST", 1.080f, -0.0303f, 0.0720f, {}, {}},  {"RM1", 0.994f, -0.0196f, 0.0888f, {120}, {}},
    {"RPG", 1.297f, -0.0183f, 0.0852f, {}, {}},  {"SHG", 1.004f, -0.0217f, 0.0662f, {114}, {}},
    {"SM3", 1.100f, -0.0360f, 0.0400f, {}, {}},  {"SMG", 1.300f, -0.0214f, 0.0545f, {}, {}},
    {"SNR", 1.252f, -0.0237f, 0.0540f, {}, {}},
};
inline const Place* PlaceOf(const std::string& code) {
    for (const Place& p : kPlaces)
        if (code == p.code) return &p;
    return nullptr;
}

template <class T>
T At(const std::vector<uint8_t>& d, size_t o) {
    T v{};
    if (o + sizeof(T) <= d.size()) std::memcpy(&v, &d[o], sizeof(T));
    return v;
}

// corners that share a cell of the size given, face the same way and are near on the texture, made one: the mesh for far away
inline Mesh Coarse(const Mesh& m, float cell) {
    Mesh o;
    std::map<std::array<int, 6>, uint16_t> at;
    std::vector<uint16_t> to(m.v.size());
    for (size_t i = 0; i < m.v.size(); i++) {
        const Vertex& v = m.v[i];
        const int n[3] = {int32_t(v.n << 21) >> 21, int32_t(v.n << 10) >> 21, (int32_t(v.n) >> 22) * 2};
        int ax = 0;
        for (int c = 1; c < 3; c++)
            if (std::abs(n[c]) > std::abs(n[ax])) ax = c;
        const std::array<int, 6> k = {int(std::floor(v.p[0] / cell)), int(std::floor(v.p[1] / cell)), int(std::floor(v.p[2] / cell)),
                                      ax * 2 + (n[ax] < 0), int(std::floor(v.uv[0] * 12)), int(std::floor(v.uv[1] * 12))};
        auto [it, fresh] = at.emplace(k, uint16_t(o.v.size()));
        if (fresh) o.v.push_back(v);
        to[i] = it->second;
    }
    for (size_t t = 0; t + 2 < m.i.size(); t += 3) {
        const uint16_t a = to[m.i[t]], b = to[m.i[t + 1]], c = to[m.i[t + 2]];
        if (a != b && b != c && a != c) o.i.insert(o.i.end(), {a, b, c});
    }
    return o;
}

// ---- the texture's smaller sizes: each half the last, by blocks of DXT3 / DXT5
inline void BlockOut(uint32_t fmt, const uint8_t* p, uint8_t (*o)[4]) {
    if (fmt == 0x0F) {
        const int a0 = p[0], a1 = p[1];
        uint64_t b = 0;
        std::memcpy(&b, p + 2, 6);
        for (int i = 0; i < 16; i++) {
            const int k = int(b >> (i * 3) & 7);
            o[i][3] = uint8_t(k == 0 ? a0 : k == 1 ? a1 : a0 > a1 ? ((8 - k) * a0 + (k - 1) * a1) / 7 : k < 6 ? ((6 - k) * a0 + (k - 1) * a1) / 5 : k == 6 ? 0 : 255);
        }
    } else {
        for (int i = 0; i < 16; i++) o[i][3] = uint8_t((p[i / 2] >> (i & 1 ? 4 : 0) & 15) * 17);
    }
    p += 8;
    const int c[2] = {p[0] | p[1] << 8, p[2] | p[3] << 8};
    int e[4][3];
    for (int k = 0; k < 2; k++) e[k][0] = (c[k] >> 11) * 255 / 31, e[k][1] = (c[k] >> 5 & 63) * 255 / 63, e[k][2] = (c[k] & 31) * 255 / 31;
    for (int k = 0; k < 3; k++) e[2][k] = (2 * e[0][k] + e[1][k]) / 3, e[3][k] = (e[0][k] + 2 * e[1][k]) / 3;
    uint32_t b;
    std::memcpy(&b, p + 4, 4);
    for (int i = 0; i < 16; i++)
        for (int k = 0; k < 3; k++) o[i][k] = uint8_t(e[b >> (i * 2) & 3][k]);
}
inline void BlockIn(uint32_t fmt, const uint8_t (*s)[4], uint8_t* p) {
    int lo[4] = {255, 255, 255, 255}, hi[4] = {};
    for (int i = 0; i < 16; i++)
        for (int k = 0; k < 4; k++) lo[k] = std::min(lo[k], int(s[i][k])), hi[k] = std::max(hi[k], int(s[i][k]));
    if (fmt == 0x0F) {
        p[0] = uint8_t(hi[3]), p[1] = uint8_t(lo[3]);
        uint64_t b = 0;
        if (hi[3] > lo[3])
            for (int i = 0; i < 16; i++) {
                const int q = ((hi[3] - s[i][3]) * 14 + (hi[3] - lo[3])) / (2 * (hi[3] - lo[3]));  // 0 the top .. 7 the bottom
                b |= uint64_t(q == 0 ? 0 : q >= 7 ? 1 : q + 1) << (i * 3);
            }
        std::memcpy(p + 2, &b, 6);
    } else {
        for (int i = 0; i < 8; i++) p[i] = uint8_t((s[i * 2][3] + 8) / 17 | ((s[i * 2 + 1][3] + 8) / 17) << 4);
    }
    p += 8;
    auto pack = [](const int* c) { return uint16_t((c[0] * 31 + 127) / 255 << 11 | (c[1] * 63 + 127) / 255 << 5 | (c[2] * 31 + 127) / 255); };
    const uint16_t a = pack(hi), c = pack(lo);
    std::memcpy(p, &a, 2), std::memcpy(p + 2, &c, 2);
    uint32_t b = 0;
    int len = 0;
    for (int k = 0; k < 3; k++) len += (hi[k] - lo[k]) * (hi[k] - lo[k]);
    if (len && a != c)
        for (int i = 0; i < 16; i++) {
            int d = 0;
            for (int k = 0; k < 3; k++) d += (hi[k] - s[i][k]) * (hi[k] - lo[k]);
            const int q = (d * 6 + len) / (2 * len);  // 0 the light end .. 3 the dark
            b |= uint32_t(q == 0 ? 0 : q >= 3 ? 1 : q + 1) << (i * 2);
        }
    std::memcpy(p + 4, &b, 4);
}
inline void Levels(Made& m) {
    uint32_t w = m.w, h = m.h;
    std::vector<uint8_t> px(size_t(w) * h * 4);
    uint8_t t[16][4];
    for (uint32_t by = 0; by < h / 4; by++)
        for (uint32_t bx = 0; bx < w / 4; bx++) {
            BlockOut(m.fmt, &m.tex[(size_t(by) * (w / 4) + bx) * 16], t);
            for (int i = 0; i < 16; i++) std::memcpy(&px[(size_t(by * 4 + i / 4) * w + bx * 4 + i % 4) * 4], t[i], 4);
        }
    m.levels = 1;
    while (w > 4 && h > 4 && m.levels < 7) {
        const uint32_t nw = w / 2, nh = h / 2;
        std::vector<uint8_t> n(size_t(nw) * nh * 4);
        for (uint32_t y = 0; y < nh; y++)
            for (uint32_t x = 0; x < nw; x++)
                for (int k = 0; k < 4; k++)
                    n[(size_t(y) * nw + x) * 4 + k] = uint8_t((px[(size_t(y * 2) * w + x * 2) * 4 + k] + px[(size_t(y * 2) * w + x * 2 + 1) * 4 + k] +
                                                               px[(size_t(y * 2 + 1) * w + x * 2) * 4 + k] + px[(size_t(y * 2 + 1) * w + x * 2 + 1) * 4 + k] + 2) / 4);
        px.swap(n), w = nw, h = nh, m.levels++;
        for (uint32_t by = 0; by < h / 4; by++)
            for (uint32_t bx = 0; bx < w / 4; bx++) {
                for (int i = 0; i < 16; i++) std::memcpy(t[i], &px[(size_t(by * 4 + i / 4) * w + bx * 4 + i % 4) * 4], 4);
                const size_t o = m.tex.size();
                m.tex.resize(o + 16);
                BlockIn(m.fmt, t, &m.tex[o]);
            }
    }
}

// the evenest dark 32 x 32 of a texture (for the MAC-10's silencer, which has none of its own in it)
inline void PlainPatch(const Made& m, int* q) {
    float best = FLT_MAX;
    uint8_t t[16][4];
    for (uint32_t y = 0; y + 8 <= m.h / 4; y += 2)
        for (uint32_t x = 0; x + 8 <= m.w / 4; x += 2) {
            double s = 0, ss = 0;
            for (uint32_t b = 0; b < 64; b++) {
                BlockOut(m.fmt, &m.tex[(size_t(y + b / 8) * (m.w / 4) + x + b % 8) * 16], t);
                for (auto& c : t) s += c[0] + c[1] + c[2], ss += double(c[0] + c[1] + c[2]) * (c[0] + c[1] + c[2]);
            }
            const double mean = s / 1024, var = ss / 1024 - mean * mean;
            const float cost = float(std::sqrt(std::max(var, 0.0)) + std::fabs(mean - 105) * 0.5);
            if (cost < best) best = cost, q[0] = int(x * 4), q[1] = int(y * 4), q[2] = q[0] + 32, q[3] = q[1] + 32;
        }
}

// A .db: +0x20 its models' dictionary, +8 how many, +0x80 its entries {name, place, ..} of 16; +0x80 the textures', the
// same. A model: +0x1C its draws' records {1, vertices' place, .., vertex size (36: place, 4 weights, 4 rows, packed
// normal, uv)} of 28, +0x24 how many; then, on a 16, 48 each: box, box, {6 a strip, count, place}. The arms' draw is
// told from the gun's by its width (0.193)
inline bool Make(const std::string& code, const std::vector<uint8_t>& db, const Stock& stock, Made& out) {
    const Place* pl = PlaceOf(code);
    if (!pl || db.size() < 0x1000) return false;
    // the biggest texture
    uint32_t best = 0;
    for (uint32_t i = 0, n = std::min(At<uint32_t>(db, 0x88), 8u); i < n; i++) {
        const uint32_t o = 0x80 + At<uint32_t>(db, 0x80 + 0x80 + i * 16 + 8), f = At<uint32_t>(db, o + 0xC), fmt = f >> 8 & 0xFF;
        if (fmt != 0x0E && fmt != 0x0F) continue;
        const uint32_t w = 1u << (f >> 20 & 15), h = 1u << (f >> 24 & 15), at = o + At<uint32_t>(db, o + 4);
        if (w * h <= best || w > 1024 || h > 1024 || size_t(at) + w * h > db.size()) continue;
        best = w * h, out.w = w, out.h = h, out.fmt = fmt, out.word = f;
        out.tex.assign(db.begin() + at, db.begin() + at + w * h);
    }
    if (!best) return false;
    // the gun's draw
    const uint32_t dict = At<uint32_t>(db, 0x20);
    uint32_t va = 0, ia = 0, count = 0;
    for (uint32_t i = 0, n = std::min(At<uint32_t>(db, dict + 8), 8u); i < n; i++) {
        const uint32_t m = dict + At<uint32_t>(db, dict + 0x80 + i * 16 + 8), r = m + At<uint32_t>(db, m + 0x1C), k = std::min(At<uint32_t>(db, m + 0x24), 8u);
        for (uint32_t j = 0; j < k; j++) {
            const uint32_t rec = r + j * 28, box = ((r + k * 28 + 15) & ~15u) + j * 48;
            if (At<uint32_t>(db, rec + 20) != 36 || std::fabs(At<float>(db, box) - 0.193f) < 0.001f || At<uint32_t>(db, box + 32) != 6) continue;
            if (At<uint32_t>(db, box + 36) <= count) continue;
            va = rec + At<uint32_t>(db, rec + 4), count = At<uint32_t>(db, box + 36), ia = box + At<uint32_t>(db, box + 40);
        }
    }
    if (count < 1000 || size_t(ia) + count * 2 > db.size() || va >= ia) return false;
    const uint8_t* vb = &db[va];
    const void* idx = &db[ia];
    uint32_t vbytes = (ia - va) / 36 * 36;
    gunmesh::Added a;
    // the sides the game never made, and the G36C's folded bar (vr_gun.cpp MendGun)
    if (code == "HVY" || code == "SNR") {
        static const gunmesh::Writing kWa[] = {{-0.0340f, 0.0297f, 0.0139f, 0.0365f}, {0.1375f, 0.0080f, 0.1835f, 0.0232f}};
        const bool wa = code == "SNR";
        if (gunmesh::Fill(vb, vbytes, idx, true, count, 0, true, [&](int bone, const float* c) {
                return wa ? bone == 75 || (bone == 84 && c[0] < 0.0135f) : bone == 90 || bone == 93;
            }, a, kWa, wa ? 2 : 0))
            vb = a.v.data(), vbytes = uint32_t(a.v.size()), idx = a.i.data(), count = a.icount;
    } else if (code == "ASR") {
        const float lo[3] = {-0.0135f, 0.031f, -0.26f}, hi[3] = {0.0135f, 0.0695f, -0.1105f};
        a.v.assign(vb, vb + vbytes);
        if (gunmesh::Fold(a.v, idx, true, count, 0, true, 75, lo, hi) >= 20) vb = a.v.data();
        // (its grip has no right side)
        static gunmesh::Added g;
        g = {};
        if (gunmesh::Fill(vb, vbytes, idx, true, count, 0, true, [](int bone, const float* c) {
                return bone == 75 && c[1] < 0.012f && c[2] > -0.125f && c[2] < -0.035f;
            }, g))
            vb = g.v.data(), vbytes = uint32_t(g.v.size()), idx = g.i.data(), count = g.icount;
    }
    Mesh m;
    std::unordered_map<uint32_t, uint16_t> to;
    const uint16_t* ix = static_cast<const uint16_t*>(idx);
    auto corner = [&](uint32_t k) {
        auto [it, fresh] = to.emplace(k, uint16_t(m.v.size()));
        if (fresh) {
            Vertex v;
            std::memcpy(v.p, vb + k * 36, 12), std::memcpy(&v.n, vb + k * 36 + 24, 12);
            m.v.push_back(v);
        }
        return it->second;
    };
    for (uint32_t k = 0; k + 2 < count; k++) {
        uint32_t t[3] = {ix[k], ix[k + 1], ix[k + 2]};
        if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2]) continue;
        if (k & 1) std::swap(t[0], t[1]);
        bool ok = true;
        float p[3][3];
        for (int j = 0; j < 3; j++) {
            if ((t[j] + 1) * 36 > vbytes) return false;
            int16_t bone;
            std::memcpy(&bone, vb + t[j] * 36 + 16, 2), std::memcpy(p[j], vb + t[j] * 36, 12);
            for (int l : pl->loose) ok &= !l || bone != l;
        }
        ok &= std::memcmp(p[0], p[1], 12) && std::memcmp(p[1], p[2], 12) && std::memcmp(p[0], p[2], 12);
        if (!ok) continue;
        const uint16_t a = corner(t[0]), b = corner(t[1]), c = corner(t[2]);
        m.i.insert(m.i.end(), {a, b, c});
        if (m.v.size() > 60000) return false;
    }
    // a stock of ours, seen along each face, laid flat over a plain patch of the gun's texture
    if (stock.nv && stock.ni) {
        int found[4];
        const int* q = pl->patch;
        if (!q[2]) PlainPatch(out, found), q = found;
        const float cx = (q[0] + q[2]) * 0.5f, cy = (q[1] + q[3]) * 0.5f, hx = (q[2] - q[0]) * 0.5f - 2, hy = (q[3] - q[1]) * 0.5f - 2;
        float lo[3] = {FLT_MAX, FLT_MAX, FLT_MAX}, hi[3] = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
        for (size_t i = 0; i < stock.nv; i++)
            for (int c = 0; c < 3; c++) lo[c] = std::min(lo[c], stock.pos[i * 3 + c]), hi[c] = std::max(hi[c], stock.pos[i * 3 + c]);
        const float mid[3] = {(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2};
        const float su = hx * 2 / (hi[2] - lo[2]), sv = std::min(su, hy * 2 / (hi[1] - lo[1]));
        Mesh s;
        std::map<std::pair<int, int>, uint16_t> made;
        std::map<std::array<int, 6>, int> same;  // (its three corners a triangle of their own: brought together again)
        std::vector<int> one(stock.nv);
        for (size_t i = 0; i < stock.nv; i++) {
            std::array<int, 6> k;
            for (int c = 0; c < 3; c++) k[c] = int(std::lround(stock.pos[i * 3 + c] * 20000)), k[3 + c] = int(std::lround(stock.nrm[i * 3 + c] * 40));
            one[i] = same.emplace(k, int(i)).first->second;
        }
        for (size_t t = 0; t + 2 < stock.ni; t += 3) {
            float n[3] = {}, p[3][3];
            for (int j = 0; j < 3; j++)
                for (int c = 0; c < 3; c++) n[c] += stock.nrm[stock.idx[t + j] * 3 + c], p[j][c] = stock.pos[stock.idx[t + j] * 3 + c];
            const int ax = std::fabs(n[0]) >= std::fabs(n[1]) && std::fabs(n[0]) >= std::fabs(n[2]) ? 0 : std::fabs(n[1]) >= std::fabs(n[2]) ? 1 : 2;
            uint16_t r[3];
            for (int j = 0; j < 3; j++) {
                const int i = one[stock.idx[t + j]];
                auto [it, fresh] = made.emplace(std::make_pair(i, ax), uint16_t(s.v.size()));
                if (fresh) {
                    Vertex v;
                    std::memcpy(v.p, stock.pos + i * 3, 12);
                    auto b = [](float f, int bits) { const int k = (1 << (bits - 1)) - 1; return uint32_t(int(std::lround(std::clamp(f, -1.0f, 1.0f) * k))) & ((1u << bits) - 1); };
                    const float* w = stock.nrm + i * 3;
                    v.n = b(w[0], 11) | b(w[1], 11) << 11 | b(w[2], 10) << 22;
                    const float d[3] = {v.p[0] - mid[0], v.p[1] - mid[1], v.p[2] - mid[2]};
                    v.uv[0] = (cx + (ax == 2 ? d[0] : d[2]) * su) / float(out.w), v.uv[1] = (cy - (ax == 1 ? d[0] : d[1]) * sv) / float(out.h);
                    s.v.push_back(v);
                }
                r[j] = it->second;
            }
            // wound as the gun's: along its normals
            const float e[3] = {p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2]}, f[3] = {p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2]};
            const float turn = (e[1] * f[2] - e[2] * f[1]) * n[0] + (e[2] * f[0] - e[0] * f[2]) * n[1] + (e[0] * f[1] - e[1] * f[0]) * n[2];
            if (turn < 0) std::swap(r[1], r[2]);
            s.i.insert(s.i.end(), {r[0], r[1], r[2]});
        }
        if (s.i.size() > 1000 * 3) s = Coarse(s, 0.004f);
        const size_t from = m.v.size();
        if (from + s.v.size() > 60000) return false;
        m.v.insert(m.v.end(), s.v.begin(), s.v.end());
        for (uint16_t i : s.i) m.i.push_back(uint16_t(i + from));
    }
    float z0 = FLT_MAX, z1 = -FLT_MAX;
    for (const Vertex& v : m.v) z0 = std::min(z0, v.p[2]), z1 = std::max(z1, v.p[2]);
    out.far_ = Coarse(m, std::clamp((z1 - z0) * 0.014f, 0.004f, 0.012f));
    out.near_ = std::move(m);
    for (Mesh* k : {&out.near_, &out.far_})
        for (Vertex& v : k->v) v.p[0] *= pl->size, v.p[1] = v.p[1] * pl->size + pl->y, v.p[2] = v.p[2] * pl->size + pl->z;
    Levels(out);
    out.word = (out.word & ~0xF0000u) | out.levels << 16;
    return true;
}
}  // namespace game::worldguns
