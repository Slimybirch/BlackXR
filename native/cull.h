#pragma once
// the draws neither eye sees, found before they're copied and drawn (user 2026-12-31: the world cheaper to draw). The game
// culls through a 160 degree view (so a turned head finds all of it there), the eyes see some 110. A draw's box goes through
// its own vertex program here and through the eyes' own matrices: exact, nothing in sight is left out. A program that does more
// to the position than a matrix would (skinned, by a relative constant) isn't understood, and drawn
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace cull {

struct Src {
    uint8_t mux = 0, reg = 0, sw[4] = {};  // mux: 1 temporary (12 the position), 2 input 0, 3 constant
    bool neg = false;
};
struct Ins {
    uint8_t mac = 0, ilu = 0, mac_reg = 0, mac_mask = 0, ilu_reg = 0, ilu_mask = 0, pos_mask = 0;
    bool pos_ilu = false;
    Src a, b, c;
};
struct Program {
    bool ok = false;
    std::vector<Ins> ins;  // the ones the position comes from
};

inline uint32_t Bits(const uint32_t* t, int sub, int bit, int len) { return (t[sub] >> bit) & ((1u << len) - 1); }

// (the fields as the runtime's shaders.cpp reads them; masks here x 1, y 2, z 4, w 8)
inline Program Slice(const std::vector<uint32_t>& prog) {
    auto flip = [](uint32_t m) { return uint8_t((m >> 3 & 1) | (m >> 1 & 2) | (m << 1 & 4) | (m << 3 & 8)); };
    std::vector<Ins> all;
    std::vector<bool> rel;
    std::vector<std::array<uint8_t, 3>> input;
    for (size_t n = 0; n + 4 <= prog.size(); n += 4) {
        const uint32_t* t = &prog[n];
        Ins i;
        i.mac = uint8_t(Bits(t, 1, 21, 4)), i.ilu = uint8_t(Bits(t, 1, 25, 3));
        const uint8_t v = uint8_t(Bits(t, 1, 9, 4)), cr = uint8_t(Bits(t, 1, 13, 8));
        auto src = [&](uint32_t neg, uint32_t swz, uint32_t reg, uint32_t mux) {
            Src s;
            s.neg = neg, s.mux = uint8_t(mux), s.reg = mux == 1 ? uint8_t(reg) : mux == 2 ? v : cr;
            for (int k = 0; k < 4; k++) s.sw[k] = uint8_t(swz >> (6 - 2 * k) & 3);
            return s;
        };
        i.a = src(Bits(t, 1, 8, 1), Bits(t, 1, 0, 8), Bits(t, 2, 28, 4), Bits(t, 2, 26, 2));
        i.b = src(Bits(t, 2, 25, 1), Bits(t, 2, 17, 8), Bits(t, 2, 13, 4), Bits(t, 2, 11, 2));
        i.c = src(Bits(t, 2, 10, 1), Bits(t, 2, 2, 8), Bits(t, 2, 0, 2) << 2 | Bits(t, 3, 30, 2), Bits(t, 3, 28, 2));
        const uint32_t r = Bits(t, 3, 20, 4), omask = Bits(t, 3, 12, 4);
        if (i.mac && i.mac != 13 && !(i.ilu && r == 1) && r <= 12) i.mac_reg = uint8_t(r), i.mac_mask = flip(Bits(t, 3, 24, 4));
        const uint32_t ir = i.mac ? 1 : r;
        if (i.ilu && ir <= 12) i.ilu_reg = uint8_t(ir), i.ilu_mask = flip(Bits(t, 3, 16, 4));
        i.pos_ilu = Bits(t, 3, 2, 1);
        if (omask && Bits(t, 3, 11, 1) && (Bits(t, 3, 3, 8) & 0xF) == 0 && (i.pos_ilu ? i.ilu != 0 : i.mac && i.mac != 13)) i.pos_mask = flip(omask);
        all.push_back(i), rel.push_back(Bits(t, 3, 1, 1));
        if (Bits(t, 3, 0, 1)) break;
    }
    Program p;
    uint8_t live[13] = {};
    live[12] = 15;
    for (size_t n = all.size(); n-- > 0;) {
        Ins i = all[n];
        i.mac_mask &= i.mac_mask ? live[i.mac_reg] : 0;
        i.ilu_mask &= i.ilu_mask ? live[i.ilu_reg] : 0;
        i.pos_mask &= live[12];
        const uint8_t of_mac = i.mac_mask | (i.pos_ilu ? 0 : i.pos_mask), of_ilu = i.ilu_mask | (i.pos_ilu ? i.pos_mask : 0);
        if (!of_mac && !of_ilu) continue;
        if (i.mac_mask) live[i.mac_reg] &= ~i.mac_mask;
        if (i.ilu_mask) live[i.ilu_reg] &= ~i.ilu_mask;
        live[12] &= ~i.pos_mask;
        bool ok = true;
        auto reads = [&](const Src& s, uint8_t lanes) {
            for (int k = 0; k < 4; k++) {
                if (!(lanes >> k & 1)) continue;
                if (s.mux == 1 && s.reg <= 12) live[s.reg] |= uint8_t(1 << s.sw[k]);
                else if (s.mux == 2) ok &= s.reg == 0;
                else if (s.mux == 3) ok &= !rel[n];
                else ok = false;
            }
        };
        if (of_mac) {
            if (i.mac < 1 || i.mac > 7) return p;
            reads(i.a, i.mac == 5 || i.mac == 6 ? 7 : i.mac == 7 ? 15 : of_mac);
            if (i.mac != 1 && i.mac != 3) reads(i.b, i.mac == 5 ? 7 : i.mac >= 6 ? 15 : of_mac);
            if (i.mac == 3 || i.mac == 4) reads(i.c, of_mac);
        } else {
            i.mac = 0;
        }
        if (of_ilu) {
            if (i.ilu < 1 || i.ilu > 3) return p;
            reads(i.c, i.ilu == 1 ? of_ilu : 1);
        } else {
            i.ilu = 0;
        }
        if (!ok) return p;
        p.ins.push_back(i);
    }
    std::reverse(p.ins.begin(), p.ins.end());
    p.ok = !p.ins.empty() && p.ins.size() <= 32;
    return p;
}

// the program's position for a few vertices at once, as the shader hands it on (kVsEpilogue): clip space, times w.
// v and q: [x y z w][which vertex]
constexpr int kAt = 5;
using Lane = double[kAt];
inline void Run(const Program& p, const std::array<float, 4>* c, const float* surf, const Lane* v, Lane* q) {
    Lane R[13][4];
    std::memset(R, 0, sizeof(R));
    auto get = [&](const Src& s, int k, Lane& o) {
        const double f = s.neg ? -1 : 1;
        if (s.mux == 3) {
            const double x = f * c[std::min<int>(s.reg, 191)][s.sw[k]];
            for (double& e : o) e = x;
        } else {
            const Lane& x = s.mux == 1 ? R[s.reg][s.sw[k]] : v[s.sw[k]];
            for (int n = 0; n < kAt; n++) o[n] = f * x[n];
        }
    };
    for (const Ins& i : p.ins) {
        Lane m[4], l[4], a, b, d;
        const int of_mac = i.mac_mask | (i.pos_ilu ? 0 : i.pos_mask), of_ilu = i.ilu_mask | (i.pos_ilu ? i.pos_mask : 0);
        if (i.mac >= 5) {
            Lane dot = {};
            for (int k = 0; k < (i.mac == 5 ? 3 : 4); k++) {
                get(i.b, k, b);
                if (i.mac == 6 && k == 3) {
                    for (int n = 0; n < kAt; n++) dot[n] += b[n];
                    break;
                }
                get(i.a, k, a);
                for (int n = 0; n < kAt; n++) dot[n] += a[n] * b[n];
            }
            for (Lane& x : m) std::memcpy(x, dot, sizeof(dot));
        } else if (i.mac) {
            for (int k = 0; k < 4; k++) {
                if (!(of_mac >> k & 1)) continue;
                get(i.a, k, a);
                if (i.mac == 2 || i.mac == 4) {
                    get(i.b, k, b);
                    for (int n = 0; n < kAt; n++) a[n] *= b[n];
                }
                if (i.mac >= 3) {
                    get(i.c, k, d);
                    for (int n = 0; n < kAt; n++) a[n] += d[n];
                }
                std::memcpy(m[k], a, sizeof(a));
            }
        }
        if (i.ilu == 1) {
            for (int k = 0; k < 4; k++)
                if (of_ilu >> k & 1) get(i.c, k, l[k]);
        } else if (i.ilu) {
            get(i.c, 0, d);
            for (int n = 0; n < kAt; n++) d[n] = 1 / d[n];
            for (Lane& x : l) std::memcpy(x, d, sizeof(d));
        }
        for (int k = 0; k < 4; k++) {
            if (i.mac_mask >> k & 1) std::memcpy(R[i.mac_reg][k], m[k], sizeof(Lane));
            if (i.ilu_mask >> k & 1) std::memcpy(R[i.ilu_reg][k], l[k], sizeof(Lane));
            if (i.pos_mask >> k & 1) std::memcpy(R[12][k], i.pos_ilu ? l[k] : m[k], sizeof(Lane));
        }
    }
    const Lane* o = R[12];
    for (int n = 0; n < kAt; n++) {
        q[0][n] = (o[0][n] * 2 / surf[0] - 1) * o[3][n], q[1][n] = (1 - o[1][n] * 2 / surf[1]) * o[3][n];
        q[2][n] = o[2][n] * surf[2] * o[3][n], q[3][n] = o[3][n];
    }
}

// things kept by a key in a table of one size: nothing to tidy up (a map tidied every 512 frames held one up by 20 ms, Quest
// 2026-12-31). A new one takes a free place of four, or the one longest unused
template <typename T, uint32_t kSize>
class Kept {
public:
    T& At(uint64_t key, uint64_t frame) {
        Slot* old = nullptr;
        const uint32_t from = uint32_t((key * 0x9E3779B97F4A7C15ull) >> 40);
        for (uint32_t i = 0; i < 4; i++) {
            Slot& s = all_[(from + i) % kSize];
            if (s.key == key && s.used) return s.used = frame + 1, s.it;
            if (!old || s.used < old->used) old = &s;
        }
        return *old = {key, frame + 1, {}}, old->it;
    }

private:
    struct Slot {
        uint64_t key = 0, used = 0;
        T it{};
    };
    std::vector<Slot> all_ = std::vector<Slot>(kSize);
};

struct Box {
    float lo[3], hi[3];
    std::array<float, 18> some{};  // a few of its vertices, to see that they're still the same
    uint64_t made = 0;
    uint32_t changed = 0;
};

class Boxes {
public:
    // a draw's vertices' box, kept: found again when some of them have moved, and every couple of seconds; none for the ones that move
    const Box* Of(const uint8_t* v, uint32_t stride, uint32_t n, uint64_t frame, bool four) {
        if (!n) return nullptr;
        const uint64_t key = (uint64_t(uintptr_t(v)) * 0x9E3779B97F4A7C15ull) ^ (uint64_t(stride) << 32 | n);
        Box& b = all_.At(key, frame);
        if (b.changed > 3) return nullptr;
        // (two of the six each frame: each is a wait for the memory)
        std::array<float, 18> some = b.some;
        auto look = [&](uint32_t i) { std::memcpy(&some[i * 3], v + size_t(uint64_t(n - 1) * i / 5) * stride, 12); };
        const uint32_t turn = uint32_t(frame % 3);
        look(turn), look(turn + 3);
        if (!b.made || std::memcmp(some.data(), b.some.data(), sizeof(some)) || frame - b.made > 120 + (key >> 40 & 63)) {
            for (uint32_t i = 0; i < 6; i++) look(i);
            float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
            for (uint32_t i = 0; i < n; i++) {
                float p[4] = {0, 0, 0, 1};
                std::memcpy(p, v + size_t(i) * stride, four ? 16 : 12);
                if (p[3] != 1) return b.changed = 99, nullptr;
                for (int k = 0; k < 3; k++) {
                    if (!std::isfinite(p[k])) return b.changed = 99, nullptr;
                    lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
                }
            }
            if (b.made && (std::memcmp(lo, b.lo, 12) || std::memcmp(hi, b.hi, 12) || std::memcmp(some.data(), b.some.data(), sizeof(some)))) b.changed++;
            std::memcpy(b.lo, lo, 12), std::memcpy(b.hi, hi, 12);
            b.some = some, b.made = frame;
        }
        return &b;
    }

private:
    Kept<Box, 8192> all_;
};

// the program's work as one matrix (columns: where the origin goes, and what a step along x, y, z adds) with the constants it
// was found from, and each eye's sides over it: found again only when they change, not for each draw
struct Mapped {
    std::vector<uint8_t> reads;  // the constants the position comes from
    std::vector<std::array<float, 4>> had;
    float surf[3] = {}, eyes[2][16] = {};
    bool found = false, ok = false, sided = false;
    double col[4][4];
    uint64_t old_of = 0;
    double world[4][4], old[2][4][4];  // (columns:) to the world, and to each eye's clip place in the depth's frame (Hidden)
    float side[2][5][4];  // a side: x y z and the rest, below 0 past it
};

inline bool Same(const Mapped& m, const std::array<float, 4>* c, const float* surf) {
    if (!m.found || std::memcmp(m.surf, surf, sizeof(m.surf))) return false;
    for (size_t i = 0; i < m.reads.size(); i++)
        if (std::memcmp(&m.had[i], &c[m.reads[i]], 16)) return false;
    return true;
}

inline bool Map(const Program& p, const std::array<float, 4>* c, const float* surf, Mapped& m) {
    if (m.reads.empty()) {
        for (const Ins& i : p.ins)
            for (const Src* s : {&i.a, &i.b, &i.c})
                if (s->mux == 3) m.reads.push_back(std::min<uint8_t>(s->reg, 191));
        std::sort(m.reads.begin(), m.reads.end());
        m.reads.erase(std::unique(m.reads.begin(), m.reads.end()), m.reads.end());
        m.had.resize(m.reads.size());
    }
    for (size_t i = 0; i < m.reads.size(); i++) m.had[i] = c[m.reads[i]];
    std::memcpy(m.surf, surf, sizeof(m.surf));
    m.found = true, m.ok = m.sided = false, m.old_of = 0;
    // the origin's stand-in, a step along each, and all three steps
    constexpr double kStep = 64, at[3] = {0.37, 0.71, 0.53};
    Lane v[4], q[4];
    for (int k = 0; k < 4; k++)
        for (int n = 0; n < kAt; n++) v[k][n] = k == 3 ? 1 : at[k] + (n == k + 1 || n == 4 ? kStep : 0);
    Run(p, c, surf, v, q);
    for (int j = 0; j < 4; j++) {
        for (double x : q[j]) if (!std::isfinite(x)) return false;
        const double d[3] = {q[j][1] - q[j][0], q[j][2] - q[j][0], q[j][3] - q[j][0]};
        // (not a matrix's doing after all: drawn)
        double big = 1e-6;
        for (int i = 0; i < 4; i++) big = std::max({big, std::fabs(q[i][0]), std::fabs(q[i][4])});
        if (std::fabs(q[j][4] - (q[j][0] + d[0] + d[1] + d[2])) > big * 1e-6) return false;
        m.col[0][j] = q[j][0];
        for (int k = 0; k < 3; k++) m.col[k + 1][j] = d[k] / kStep, m.col[0][j] -= m.col[k + 1][j] * at[k];
    }
    return m.ok = true;
}

// a program's last few matrices
struct Maps {
    std::array<Mapped, 6> at;
    uint32_t turn = 0;
    Mapped* Find(const Program& p, const std::array<float, 4>* c, const float* surf) {
        for (Mapped& m : at)
            if (Same(m, c, surf)) return m.ok ? &m : nullptr;
        Mapped& m = at[turn++ % at.size()];
        return Map(p, c, surf, m) ? &m : nullptr;
    }
};

// the box wholly past one side of each eye's picture (a hundredth to spare)
inline bool Outside(Mapped& m, const float (*eyes)[16], const Box& b) {
    if (!m.sided || std::memcmp(m.eyes, eyes, sizeof(m.eyes))) {
        std::memcpy(m.eyes, eyes, sizeof(m.eyes));
        m.sided = true;
        for (int e = 0; e < 2; e++)
            for (int k = 0; k < 4; k++) {
                double q[4];
                const double* v = m.col[(k + 1) % 4];  // (x, y, z, then the origin)
                for (int r = 0; r < 4; r++) q[r] = eyes[e][r * 4] * v[0] + eyes[e][r * 4 + 1] * v[1] + eyes[e][r * 4 + 2] * v[2] + eyes[e][r * 4 + 3] * v[3];
                const double w = q[3] * 1.01;
                const double s[5] = {w + q[0], w - q[0], w + q[1], w - q[1], q[3]};
                for (int i = 0; i < 5; i++) m.side[e][i][k] = float(s[i]);
            }
    }
    for (int e = 0; e < 2; e++) {
        bool past = false;
        for (int i = 0; i < 5 && !past; i++) {
            const float* s = m.side[e][i];
            // (the nearest corner; what the sum rounds off to spare)
            float most = s[3], size = std::fabs(s[3]);
            for (int k = 0; k < 3; k++) {
                const float at = s[k] * (s[k] > 0 ? b.hi[k] : b.lo[k]);
                most += at, size += std::fabs(at);
            }
            past = most < -1e-5f * size;
        }
        if (!past) return false;
    }
    return true;
}

// ---- behind what's nearer (user 2026-12-31): the world's depth of a frame or three ago, the farthest of each 16x16 pixels, each eye's

using Mat = std::array<double, 16>;  // rows
inline Mat Mul(const Mat& a, const Mat& b) {
    Mat o{};
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 4; k++)
            for (int j = 0; j < 4; j++) o[i * 4 + j] += a[i * 4 + k] * b[k * 4 + j];
    return o;
}
inline bool Invert(const Mat& m, Mat& o) {
    double a[4][8] = {};
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) a[i][j] = m[i * 4 + j];
        a[i][4 + i] = 1;
    }
    for (int c = 0; c < 4; c++) {
        int p = c;
        for (int r = c + 1; r < 4; r++) if (std::fabs(a[r][c]) > std::fabs(a[p][c])) p = r;
        if (std::fabs(a[p][c]) < 1e-14) return false;
        std::swap(a[p], a[c]);
        const double d = a[c][c];
        for (double& x : a[c]) x /= d;
        for (int r = 0; r < 4; r++) {
            const double f = a[r][c];
            if (r != c && f != 0) for (int j = 0; j < 8; j++) a[r][j] -= f * a[c][j];
        }
    }
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) o[i * 4 + j] = a[i][4 + j];
    return true;
}

constexpr int kTile = 16;

// a frame's camera: the world -> each eye's clip place, where the eyes are and the way they look, its depth to metres ahead
struct View {
    bool ok = false;
    Mat eye[2];
    double at[2][3], ahead[2][3], a = 0, b = 0;  // (ahead = b / (z - a))
};
inline bool MakeView(View& v) {
    for (int e = 0; e < 2; e++) {
        Mat inv;
        if (!Invert(v.eye[e], inv)) return v.ok = false;
        // the eye: the place with no x, no y and no distance
        const double w = inv[14];
        if (std::fabs(w) < 1e-12) return v.ok = false;
        double l = 0;
        for (int i = 0; i < 3; i++) v.at[e][i] = inv[i * 4 + 2] / w, v.ahead[e][i] = v.eye[e][12 + i], l += v.ahead[e][i] * v.ahead[e][i];
        for (double& x : v.ahead[e]) x /= std::sqrt(l);
    }
    return v.ok = true;
}

struct Depths {
    View view;
    uint64_t frame = 0;
    uint32_t cams = 0;  // the frame's cameras
    int w = 0, h = 0, tw = 0, th = 0;  // the eye's pixels and tiles
    std::vector<std::vector<float>> level[2];  // the farthest, metres ahead: tiles, then 2x2 of them each
    std::vector<std::pair<int, int>> size;

    void Fill(const float* z) {  // (rows of the left eye's tiles and the right's)
        size.assign(1, {tw, th});
        while (size.back().first > 1 || size.back().second > 1) size.push_back({(size.back().first + 1) / 2, (size.back().second + 1) / 2});
        for (int e = 0; e < 2; e++) {
            level[e].resize(size.size());
            level[e][0].resize(size_t(tw) * th);
            for (int y = 0; y < th; y++)
                for (int x = 0; x < tw; x++) {
                    const double d = view.b / (double(z[y * tw * 2 + e * tw + x]) - view.a);
                    level[e][0][size_t(y) * tw + x] = d > 0 && d < 1e6 ? float(d) : 1e6f;
                }
            for (size_t l = 1; l < size.size(); l++) {
                const auto [pw, ph] = size[l - 1];
                const auto [lw, lh] = size[l];
                const auto& from = level[e][l - 1];
                auto& to = level[e][l];
                to.assign(size_t(lw) * lh, 0.0f);
                for (int y = 0; y < ph; y++)
                    for (int x = 0; x < pw; x++) {
                        float& t = to[size_t(y / 2) * lw + x / 2];
                        t = std::max(t, from[size_t(y) * pw + x]);
                    }
            }
        }
    }

    // the farthest and the nearest of the tiles over these pixels, by the level that has few enough of them
    void Over(int e, double x0, double y0, double x1, double y1, float& far_one, float& near_one) const {
        int a = std::clamp(int(x0) / kTile, 0, tw - 1), b = std::clamp(int(y0) / kTile, 0, th - 1);
        int c = std::clamp(int(x1) / kTile, 0, tw - 1), d = std::clamp(int(y1) / kTile, 0, th - 1);
        size_t l = 0;
        while ((c - a > 7 || d - b > 7) && l + 1 < size.size()) a /= 2, b /= 2, c /= 2, d /= 2, l++;
        const int lw = size[l].first;
        far_one = 0, near_one = 1e6f;
        for (int y = b; y <= d; y++)
            for (int x = a; x <= c; x++) {
                const float t = level[e][l][size_t(y) * lw + x];
                far_one = std::max(far_one, t), near_one = std::min(near_one, t);
            }
    }

    // a box behind it all in one eye's picture. to: its corner and edges' clip places; moved: metres the eye has gone since,
    // turned: pixels its view has; exact: as that frame stood (nothing to spare)
    bool Behind(int e, const double (*to)[4], const Box& box, double moved, double turned, bool exact) const {
        double x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30, near_w = 1e30;
        for (int i = 0; i < 8; i++) {
            double q[4];
            for (int k = 0; k < 4; k++)
                q[k] = to[0][k] + to[1][k] * (i & 1 ? box.hi[0] : box.lo[0]) + to[2][k] * (i & 2 ? box.hi[1] : box.lo[1]) + to[3][k] * (i & 4 ? box.hi[2] : box.lo[2]);
            if (!(q[3] > 0.3)) return false;
            const double x = (q[0] / q[3] + 1) * 0.5 * w, y = (1 - q[1] / q[3]) * 0.5 * h;
            x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y), near_w = std::min(near_w, q[3]);
        }
        float far_one, near_one;
        if (exact) {
            // (what's outside the picture isn't seen)
            if (x1 < 0 || y1 < 0 || x0 > w || y0 > h) return true;
            Over(e, x0, y0, x1, y1, far_one, near_one);
            return near_w > far_one;
        }
        // where the turned head sees more than that frame did, nothing's known
        if (turned > 1.5 && (x0 < turned || y0 < turned || x1 > w - turned || y1 > h - turned)) return false;
        if (x1 < 0 || y1 < 0 || x0 > w || y0 > h) return false;
        Over(e, x0, y0, x1, y1, far_one, near_one);
        if (near_w - moved < far_one * 1.01 + 0.15) return false;
        // round the edge of what hides it, by as much as a step to the side shows: the nearest of what's in front counts; and
        // a tile for what moved by itself
        const double more = kTile + 0.5 * w * std::fabs(view.eye[e][0] * view.eye[e][0] + view.eye[e][1] * view.eye[e][1] + view.eye[e][2] * view.eye[e][2] > 0
                                ? std::sqrt(view.eye[e][0] * view.eye[e][0] + view.eye[e][1] * view.eye[e][1] + view.eye[e][2] * view.eye[e][2]) : 1.0) *
                                moved / std::max(double(near_one) - moved, 0.1);
        if (turned > 1.5 && (x0 - more < 0 || y0 - more < 0 || x1 + more > w || y1 + more > h)) return false;
        Over(e, x0 - more, y0 - more, x1 + more, y1 + more, far_one, near_one);
        return near_w - moved > far_one * 1.01 + 0.15;
    }
};

// a drawn matrix's columns taken on by a matrix of rows
inline void On(const Mat& m, const double (*col)[4], double (*o)[4]) {
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) o[c][r] = m[r * 4] * col[c][0] + m[r * 4 + 1] * col[c][1] + m[r * 4 + 2] * col[c][2] + m[r * 4 + 3] * col[c][3];
}

}  // namespace cull
