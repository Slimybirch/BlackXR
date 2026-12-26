// The paint of the vr stocks we model (vr_gun.cpp BakeStock: the M16's, the G36C's), worked out from the held gun's
// own texture as it's drawn (the game's, or the HD pack's), so no texel of either is in the source. Each texel of the
// stock's unwrap (tools/stocks.py charts) is painted from its place on the gun, not from its place in the picture:
// - the material: the grain of a plain patch of the gun's texture (its slow shades taken out), laid from three sides
//   by the surface's way and in cells that each take the patch from another place, blended: no repeat, no mirror, no
//   seam, nothing from outside the patch; round the mean colour and shine of the part of the gun it stands for
// - what the game's artists paint in: the shade of what's near, dirt in the creases, edges worn as the gun's own are
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace game::stockbake {
struct Look {
    int patch[4];     // the plain patch, texels of the gun's texture at its own size
    int tone[4];      // the part whose mean colour and shine it takes
    int worn[4];      // the part whose brightest texels its worn edges take
    float px_per_m;   // the gun's texels a metre
    float gain;       // on the tone
    float grain;      // on the patch's grain
    float wear;       // how far its edges are worn, 0..1
};
struct Model {
    const float *pos, *nrm, *uv;
    const uint16_t* idx;
    const uint8_t* mat;
    size_t tris;
    const float* edge;  // 7 each: two ends, 1 out or 0 in
    size_t edges;
    uint32_t w, h;
    float ppm;
};
using V3 = std::array<float, 3>;
inline V3 Sub(const V3& a, const V3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline float Dot(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline uint32_t Hash(int x, int y, int z) {
    uint32_t h = uint32_t(x) * 73856093u ^ uint32_t(y) * 19349663u ^ uint32_t(z) * 83492791u;
    h ^= h >> 13, h *= 0x5bd1e995u, h ^= h >> 15, h *= 0x2c1b3c6du;
    return h ^ h >> 12;
}
// smooth noise, 0..1, a cell a unit
inline float Noise(const V3& p) {
    int c[3];
    float f[3];
    for (int k = 0; k < 3; k++) {
        float fl = std::floor(p[k]);
        c[k] = int(fl), f[k] = p[k] - fl, f[k] = f[k] * f[k] * (3 - 2 * f[k]);
    }
    float s = 0;
    for (int i = 0; i < 8; i++) {
        float w = 1;
        for (int k = 0; k < 3; k++) w *= i >> k & 1 ? f[k] : 1 - f[k];
        s += w * float(Hash(c[0] + (i & 1), c[1] + (i >> 1 & 1), c[2] + (i >> 2)) & 0xFFFF) / 65535.0f;
    }
    return s;
}

// a look read off the texture (BGRA, tw x th, its rects for a texture `scale` times smaller)
struct Material {
    std::vector<std::array<float, 4>> grain;  // the patch less its slow shades
    int w = 0, h = 0;
    float px_per_m = 1000;
    std::array<float, 4> mean{}, worn{};
    float wear = 0;

    Material(const Look& k, const uint8_t* tex, uint32_t pitch, float scale) {
        auto rect = [&](const int* r, auto&& each) {
            for (int y = int(r[1] * scale); y < int(r[3] * scale); y++)
                for (int x = int(r[0] * scale); x < int(r[2] * scale); x++) each(x, y, tex + size_t(y) * pitch + size_t(x) * 4);
        };
        px_per_m = k.px_per_m * scale, wear = k.wear;
        double n = 0;
        rect(k.tone, [&](int, int, const uint8_t* t) { for (int c = 0; c < 4; c++) mean[c] += t[c]; n++; });
        for (int c = 0; c < 4; c++) mean[c] = float(mean[c] / std::max(n, 1.0)) * (c < 3 ? k.gain : 1.0f);
        // the worn metal: the mean of the brightest fiftieth
        std::vector<std::array<uint8_t, 4>> all;
        rect(k.worn, [&](int, int, const uint8_t* t) { all.push_back({t[0], t[1], t[2], t[3]}); });
        if (!all.empty()) {
            size_t top = std::max<size_t>(all.size() / 50, 1);
            std::partial_sort(all.begin(), all.begin() + top, all.end(), [](auto& a, auto& b) {
                return int(a[0]) + a[1] + a[2] > int(b[0]) + b[1] + b[2];
            });
            for (size_t i = 0; i < top; i++)
                for (int c = 0; c < 4; c++) worn[c] += float(all[i][c]) / top;
        }
        // the patch less a blur of itself a third of its size: its painted light gone, its grain left
        w = int(k.patch[2] * scale) - int(k.patch[0] * scale), h = int(k.patch[3] * scale) - int(k.patch[1] * scale);
        std::vector<std::array<float, 4>> src;
        rect(k.patch, [&](int, int, const uint8_t* t) { src.push_back({float(t[0]), float(t[1]), float(t[2]), float(t[3])}); });
        const int r = std::max(std::min(w, h) / 6, 1);
        std::vector<std::array<float, 4>> tmp(src.size()), low(src.size());
        auto blur = [&](const auto& in, auto& out, int dx, int dy) {
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    std::array<float, 4> s{};
                    float m = 0;
                    for (int d = -r; d <= r; d++) {
                        int u = x + d * dx, v = y + d * dy;
                        if (u < 0 || v < 0 || u >= w || v >= h) continue;
                        for (int c = 0; c < 4; c++) s[c] += in[size_t(v) * w + u][c];
                        m++;
                    }
                    for (int c = 0; c < 4; c++) out[size_t(y) * w + x][c] = s[c] / m;
                }
        };
        blur(src, tmp, 1, 0), blur(tmp, low, 0, 1);
        grain.resize(src.size());
        for (size_t i = 0; i < src.size(); i++)
            for (int c = 0; c < 4; c++) grain[i][c] = (src[i][c] - low[i][c]) * k.grain;
    }
    // the grain at (x, y) metres: a triangle grid of cells, each corner's cell the patch from a place and way of its
    // own; the three blended so the grain keeps its strength
    void Sample(float x, float y, int salt, float weight, std::array<float, 4>& out) const {
        const float reach = float(std::min(w, h)) * 0.5f - 1.5f;
        if (reach < 2) return;
        const float gx = x * px_per_m / reach, gy = y * px_per_m / reach;
        const float v = gy / 0.8660254f, u = gx - v * 0.5f;
        const float fu = std::floor(u), fv = std::floor(v), a = u - fu, b = v - fv;
        const bool up = a + b < 1;
        const float bw[3] = {up ? 1 - a - b : a + b - 1, up ? a : 1 - a, up ? b : 1 - b};
        float ww[3], sq = 0;
        for (int i = 0; i < 3; i++) ww[i] = bw[i] * bw[i], sq += ww[i];
        float norm = 0;
        for (float& q : ww) q /= sq, norm += q * q;
        norm = weight / std::sqrt(norm);
        for (int i = 0; i < 3; i++) {
            if (ww[i] < 0.01f) continue;
            const int cu = int(fu) + (up ? i == 1 : i != 1), cv = int(fv) + (up ? i == 2 : i != 2);
            const uint32_t hs = Hash(cu, cv, salt);
            // from its corner, texels: never past `reach`
            float dx = (u - cu + (v - cv) * 0.5f) * reach, dy = (v - cv) * 0.8660254f * reach;
            if (hs & 1) dx = -dx, dy = -dy;
            const float px = reach + 0.5f + float(hs >> 1 & 0xFFF) / 4095.0f * (w - 2 * reach - 2) + dx;
            const float py = reach + 0.5f + float(hs >> 13 & 0xFFF) / 4095.0f * (h - 2 * reach - 2) + dy;
            const int x0 = std::clamp(int(px), 0, w - 2), y0 = std::clamp(int(py), 0, h - 2);
            const float ax = std::clamp(px - x0, 0.0f, 1.0f), ay = std::clamp(py - y0, 0.0f, 1.0f);
            const auto* g = &grain[size_t(y0) * w + x0];
            for (int c = 0; c < 4; c++)
                out[c] += norm * ww[i] * ((g[0][c] * (1 - ax) + g[1][c] * ax) * (1 - ay) + (g[w][c] * (1 - ax) + g[w + 1][c] * ax) * ay);
        }
    }
};

// a flat grid of `size` cells over the stock, each with what's in or near it
struct Grid {
    V3 lo;
    float size;
    int dim[3];
    std::vector<std::vector<uint32_t>> in;
    Grid(const Model& m, float s) : size(s) {
        V3 hi{-1e9f, -1e9f, -1e9f};
        lo = {1e9f, 1e9f, 1e9f};
        for (size_t i = 0; i < m.tris * 3; i++)
            for (int k = 0; k < 3; k++) lo[k] = std::min(lo[k], m.pos[m.idx[i] * 3 + k]), hi[k] = std::max(hi[k], m.pos[m.idx[i] * 3 + k]);
        for (int k = 0; k < 3; k++) lo[k] -= s * 0.5f, dim[k] = int((hi[k] - lo[k]) / s) + 2;
        in.resize(size_t(dim[0]) * dim[1] * dim[2]);
    }
    int At(float v, int k) const { return std::clamp(int((v - lo[k]) / size), 0, dim[k] - 1); }
    std::vector<uint32_t>& Cell(int x, int y, int z) { return in[(size_t(z) * dim[1] + y) * dim[0] + x]; }
    const std::vector<uint32_t>& Cell(int x, int y, int z) const { return in[(size_t(z) * dim[1] + y) * dim[0] + x]; }
};

// the stock's texture, BGRA, m.w x m.h (rows of ow texels), into out
inline void Bake(const Model& m, const Look* looks, size_t nlooks, const uint8_t* tex, uint32_t pitch, float scale, uint8_t* out,
                 uint32_t ow) {
    std::vector<Material> mats;
    for (size_t i = 0; i < nlooks; i++) mats.emplace_back(looks[i], tex, pitch, scale);
    auto P = [&](uint32_t i) { return V3{m.pos[i * 3], m.pos[i * 3 + 1], m.pos[i * 3 + 2]}; };
    auto N = [&](uint32_t i) { return V3{m.nrm[i * 3], m.nrm[i * 3 + 1], m.nrm[i * 3 + 2]}; };
    auto unit = [](V3 a) {
        float l = std::sqrt(Dot(a, a));
        if (l > 1e-9f)
            for (float& c : a) c /= l;
        return a;
    };
    // what shades: each face cut into disks about 8 mm across, facing out
    struct Disk {
        V3 c, n;
        float area;
    };
    constexpr float kReach = 0.025f, kNear = 0.004f;
    std::vector<Disk> disks;
    Grid around(m, kReach), edges(m, kNear);
    for (size_t t = 0; t < m.tris; t++) {
        const V3 a = P(m.idx[t * 3]), ab = Sub(P(m.idx[t * 3 + 1]), a), ac = Sub(P(m.idx[t * 3 + 2]), a);
        const V3 x{ab[1] * ac[2] - ab[2] * ac[1], ab[2] * ac[0] - ab[0] * ac[2], ab[0] * ac[1] - ab[1] * ac[0]};
        const float area = 0.5f * std::sqrt(Dot(x, x));
        if (area < 1e-9f) continue;
        V3 n{};
        for (int k = 0; k < 3; k++)
            for (int c = 0; c < 3; c++) n[c] += m.nrm[m.idx[t * 3 + k] * 3 + c];
        n = unit(n);
        const V3 bc = Sub(ac, ab);
        const float longest = std::sqrt(std::max({Dot(ab, ab), Dot(ac, ac), Dot(bc, bc)}));
        // (more along a long thin face than its area asks, or it shades from its middle alone)
        const int k = std::clamp(int(std::ceil(std::sqrt(longest * std::sqrt(2 * area)) / 0.008f)), 1, 24);
        for (int i = 0; i < k; i++)
            for (int j = 0; j < k - i; j++)
                for (int up = 0; up < 2; up++) {
                    if (up && j == k - i - 1) continue;
                    const float u = (i + (up ? 2 : 1) / 3.0f) / k, v = (j + (up ? 2 : 1) / 3.0f) / k;
                    const V3 c{a[0] + ab[0] * u + ac[0] * v, a[1] + ab[1] * u + ac[1] * v, a[2] + ab[2] * u + ac[2] * v};
                    around.Cell(around.At(c[0], 0), around.At(c[1], 1), around.At(c[2], 2)).push_back(uint32_t(disks.size()));
                    disks.push_back({c, n, area / float(k * k)});
                }
    }
    for (size_t e = 0; e < m.edges; e++) {
        const float* s = m.edge + e * 7;
        int c0[3], c1[3];
        for (int k = 0; k < 3; k++)
            c0[k] = edges.At(std::min(s[k], s[k + 3]) - kNear, k), c1[k] = edges.At(std::max(s[k], s[k + 3]) + kNear, k);
        for (int z = c0[2]; z <= c1[2]; z++)
            for (int y = c0[1]; y <= c1[1]; y++)
                for (int x = c0[0]; x <= c1[0]; x++) edges.Cell(x, y, z).push_back(uint32_t(e));
    }
    auto occlusion = [&](const V3& p, const V3& n) {
        float occ = 0;
        const int g[3] = {around.At(p[0], 0), around.At(p[1], 1), around.At(p[2], 2)};
        for (int z = std::max(g[2] - 1, 0); z <= std::min(g[2] + 1, around.dim[2] - 1); z++)
            for (int y = std::max(g[1] - 1, 0); y <= std::min(g[1] + 1, around.dim[1] - 1); y++)
                for (int x = std::max(g[0] - 1, 0); x <= std::min(g[0] + 1, around.dim[0] - 1); x++)
                    for (uint32_t i : around.Cell(x, y, z)) {
                        const Disk& d = disks[i];
                        const V3 to = Sub(d.c, p);
                        const float r2 = Dot(to, to);
                        if (r2 < 1e-8f || r2 > kReach * kReach) continue;
                        const float r = std::sqrt(r2), cr = Dot(n, to) / r, ce = -Dot(d.n, to) / r;
                        if (cr <= 0.05f || ce <= 0) continue;
                        occ += d.area * cr * ce / (3.14159265f * r2 + d.area) * (1 - r2 / (kReach * kReach));
                    }
        return occ;
    };
    // between the charts: the first look's mean, so filtering at a rim pulls in nothing foreign
    for (size_t y = 0; y < m.h; y++)
        for (size_t x = 0; x < ow; x++)
            for (int c = 0; c < 4; c++) out[(y * ow + x) * 4 + c] = uint8_t(std::clamp(mats[0].mean[c], 0.0f, 255.0f));
    // texels in a face, then the ones up to 2 past its rim that no face has (their nearest point's)
    std::vector<uint8_t> done(size_t(m.w) * m.h, 0);
    // the shade worked out once a 3 x 3 block of texels facing one way, the rest of it share it
    struct Shaded {
        float occ = -1;
        V3 n{};
    };
    std::vector<Shaded> blocks(size_t(m.w / 3 + 1) * (m.h / 3 + 1));
    for (int pass = 0; pass < 2; pass++)
        for (size_t t = 0; t < m.tris; t++) {
            const uint32_t v[3] = {m.idx[t * 3], m.idx[t * 3 + 1], m.idx[t * 3 + 2]};
            float U[3][2];
            for (int k = 0; k < 3; k++) U[k][0] = m.uv[v[k] * 2] * m.w, U[k][1] = m.uv[v[k] * 2 + 1] * m.h;
            const float den = (U[1][1] - U[2][1]) * (U[0][0] - U[2][0]) + (U[2][0] - U[1][0]) * (U[0][1] - U[2][1]);
            if (std::fabs(den) < 1e-6f) continue;
            const int rim = pass ? 2 : 0;
            const int x0 = std::max(0, int(std::floor(std::min({U[0][0], U[1][0], U[2][0]}))) - rim);
            const int x1 = std::min(int(m.w) - 1, int(std::ceil(std::max({U[0][0], U[1][0], U[2][0]}))) + rim);
            const int y0 = std::max(0, int(std::floor(std::min({U[0][1], U[1][1], U[2][1]}))) - rim);
            const int y1 = std::min(int(m.h) - 1, int(std::ceil(std::max({U[0][1], U[1][1], U[2][1]}))) + rim);
            const Material& mt = mats[std::min<size_t>(m.mat[t], mats.size() - 1)];
            const V3 p0 = P(v[0]), p1 = P(v[1]), p2 = P(v[2]), n0 = N(v[0]), n1 = N(v[1]), n2 = N(v[2]);
            for (int y = y0; y <= y1; y++)
                for (int x = x0; x <= x1; x++) {
                    uint8_t& have = done[size_t(y) * m.w + x];
                    if (have) continue;
                    const float px = x + 0.5f, py = y + 0.5f;
                    float b[3];
                    b[0] = ((U[1][1] - U[2][1]) * (px - U[2][0]) + (U[2][0] - U[1][0]) * (py - U[2][1])) / den;
                    b[1] = ((U[2][1] - U[0][1]) * (px - U[2][0]) + (U[0][0] - U[2][0]) * (py - U[2][1])) / den;
                    b[2] = 1 - b[0] - b[1];
                    if (std::min({b[0], b[1], b[2]}) < 0) {
                        if (!pass) continue;
                        float sum = 0;
                        for (float& q : b) q = std::max(q, 0.0f), sum += q;
                        for (float& q : b) q /= sum;
                        const float ex = b[0] * U[0][0] + b[1] * U[1][0] + b[2] * U[2][0] - px;
                        const float ey = b[0] * U[0][1] + b[1] * U[1][1] + b[2] * U[2][1] - py;
                        if (ex * ex + ey * ey > 6.5f) continue;
                    }
                    have = 1;
                    V3 p, n;
                    for (int c = 0; c < 3; c++) p[c] = b[0] * p0[c] + b[1] * p1[c] + b[2] * p2[c], n[c] = b[0] * n0[c] + b[1] * n1[c] + b[2] * n2[c];
                    n = unit(n);
                    // the grain, from the sides the surface faces
                    float w3[3], sum = 0, sq = 0;
                    for (int k = 0; k < 3; k++) w3[k] = n[k] * n[k] * n[k] * n[k], w3[k] *= w3[k] > 0.02f, sum += w3[k];
                    for (float& q : w3) q /= sum, sq += q * q;
                    std::array<float, 4> col{};
                    if (w3[0] > 0) mt.Sample(p[2], p[1], n[0] > 0 ? 1 : 2, w3[0] / std::sqrt(sq), col);
                    if (w3[1] > 0) mt.Sample(p[2], p[0], n[1] > 0 ? 3 : 4, w3[1] / std::sqrt(sq), col);
                    if (w3[2] > 0) mt.Sample(p[0], p[1], n[2] > 0 ? 5 : 6, w3[2] / std::sqrt(sq), col);
                    // the shade: what's near, the light from above, slow blotches
                    Shaded& block = blocks[size_t(y / 3) * (m.w / 3 + 1) + x / 3];
                    if (block.occ < 0 || Dot(block.n, n) < 0.9f) block = {occlusion({p[0] + n[0] * 0.0012f, p[1] + n[1] * 0.0012f, p[2] + n[2] * 0.0012f}, n), n};
                    float shade = std::clamp(1.08f - 1.15f * block.occ, 0.32f, 1.0f) * (0.94f + 0.12f * n[1]);
                    shade *= 0.90f + 0.20f * Noise({p[0] * 38, p[1] * 38, p[2] * 38});
                    // the edges near: worn where they stick out, dirt where they're let in
                    float out2 = kNear * kNear, in2 = out2;
                    for (uint32_t e : edges.Cell(edges.At(p[0], 0), edges.At(p[1], 1), edges.At(p[2], 2))) {
                        const float* s = m.edge + size_t(e) * 7;
                        const V3 a{s[0], s[1], s[2]}, d = Sub({s[3], s[4], s[5]}, a), q = Sub(p, a);
                        const float f = std::clamp(Dot(q, d) / std::max(Dot(d, d), 1e-12f), 0.0f, 1.0f);
                        const V3 r{q[0] - d[0] * f, q[1] - d[1] * f, q[2] - d[2] * f};
                        float& best = s[6] > 0.5f ? out2 : in2;
                        best = std::min(best, Dot(r, r));
                    }
                    shade *= 1 - 0.42f * std::exp(-in2 / (0.0013f * 0.0013f));
                    float worn = 0;
                    if (mt.wear > 0) {
                        const float rub = Noise({p[0] * 120, p[1] * 120, p[2] * 45}), fleck = Noise({p[0] * 700, p[1] * 700, p[2] * 420});
                        const float much = std::clamp((rub * 0.65f + fleck * 0.55f - 0.42f) * 2.6f, 0.0f, 1.0f);
                        worn = mt.wear * much * std::exp(-out2 / (0.0009f * 0.0009f)) * std::clamp(1.3f - 1.6f * block.occ, 0.0f, 1.0f);
                    }
                    uint8_t* o = out + (size_t(y) * ow + x) * 4;
                    for (int c = 0; c < 4; c++) {
                        const float base = (mt.mean[c] + col[c]) * (c < 3 ? shade : 0.4f + 0.6f * shade);
                        o[c] = uint8_t(std::clamp(base + (std::max(mt.worn[c], base) - base) * worn, 0.0f, 255.0f));
                    }
                }
        }
}
}  // namespace game::stockbake
