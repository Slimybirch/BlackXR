// The right sides the game never made (its flat camera never saw them): the M249's and the WA2000's guns have most of
// theirs missing. Every face of the left half with nothing across from it on the right is copied there, x and the
// normal's x turned, its own uvs (the game's way: every whole gun's right side is drawn from its left's texels), and
// drawn as part of the gun's own draw (blackVR's way with its stocks, MIT): the gun's texture as it's bound, the HD
// pack's too, its light and its shine, so it can't differ from the left. And a part of a gun taken away (the G36C's bar
// our stock stands for)
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <utility>
#include <vector>

namespace game::gunmesh {
struct Added {
    std::vector<uint8_t> v;    // the gun's vertices and the copies (36 bytes each)
    std::vector<uint8_t> i;    // its indices and the copies', same format, base and topology
    uint32_t icount = 0;
    size_t left = 0, filled = 0;
};
// a left wall's writing (z, y from, to): laid over its copy the way it reads
struct Writing {
    float z0, y0, z1, y1;
};
// keep(bone, p): a left face of that bone, its middle at p, wanted across (parts only the left has are not)
template <class Keep>
bool Fill(const uint8_t* vb, uint32_t vbytes, const void* indices, bool index16, uint32_t count, int32_t base, bool strip,
          Keep&& keep, Added& out, const Writing* writing = nullptr, int writings = 0) {
    constexpr uint32_t kStride = 36;
    const uint32_t nv = vbytes / kStride;
    struct Face {
        uint32_t v[3];
        float p[3][3], n[3], c[3];
        int bone;
    };
    std::vector<Face> left, right;
    auto at = [&](uint32_t k) {
        return int64_t(index16 ? static_cast<const uint16_t*>(indices)[k] : static_cast<const uint32_t*>(indices)[k]) + base;
    };
    for (uint32_t k = 0; k + 2 < count; k += strip ? 1 : 3) {
        int64_t t[3] = {at(k), at(k + 1), at(k + 2)};
        if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2]) continue;
        if (strip && (k & 1)) std::swap(t[0], t[1]);  // the strip's own turn: every face wound one way
        Face f;
        bool rigid = true;
        for (int j = 0; j < 3; j++) {
            if (t[j] < 0 || t[j] >= nv) return false;
            f.v[j] = uint32_t(t[j]);
            const uint8_t* b = vb + size_t(t[j]) * kStride;
            std::memcpy(f.p[j], b, 12);
            int16_t bone;
            std::memcpy(&bone, b + 16, 2);
            rigid &= (!j || bone == f.bone) && b[12] > 250;
            f.bone = bone;
        }
        if (!rigid) continue;
        float a[3], b[3];
        for (int c = 0; c < 3; c++) a[c] = f.p[1][c] - f.p[0][c], b[c] = f.p[2][c] - f.p[0][c], f.c[c] = (f.p[0][c] + f.p[1][c] + f.p[2][c]) / 3;
        f.n[0] = a[1] * b[2] - a[2] * b[1], f.n[1] = a[2] * b[0] - a[0] * b[2], f.n[2] = a[0] * b[1] - a[1] * b[0];
        const float l = std::sqrt(f.n[0] * f.n[0] + f.n[1] * f.n[1] + f.n[2] * f.n[2]);
        if (l < 1e-10f) continue;
        for (float& c : f.n) c /= l;
        (f.c[0] > 0.0015f ? left : right).push_back(f);
        if (f.c[0] > 0 && f.c[0] <= 0.004f) right.push_back(f);  // (one across the middle covers both)
    }
    out.left = left.size();
    // a point across is covered: a right face there, facing the same way, 4 mm off its
    // plane at most
    auto covered = [&](const float* p, const float* n) {
        for (const Face& f : right) {
            if (f.n[0] * n[0] + f.n[1] * n[1] + f.n[2] * n[2] < 0.6f) continue;
            float d[3] = {p[0] - f.p[0][0], p[1] - f.p[0][1], p[2] - f.p[0][2]};
            const float off = d[0] * f.n[0] + d[1] * f.n[1] + d[2] * f.n[2];
            if (std::fabs(off) > 0.004f) continue;
            float e1[3], e2[3];
            for (int c = 0; c < 3; c++) d[c] -= off * f.n[c], e1[c] = f.p[1][c] - f.p[0][c], e2[c] = f.p[2][c] - f.p[0][c];
            const float a = e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2], b = e1[0] * e2[0] + e1[1] * e2[1] + e1[2] * e2[2];
            const float g = e2[0] * e2[0] + e2[1] * e2[1] + e2[2] * e2[2];
            const float x = d[0] * e1[0] + d[1] * e1[1] + d[2] * e1[2], y = d[0] * e2[0] + d[1] * e2[1] + d[2] * e2[2];
            const float den = a * g - b * b;
            if (den < 1e-18f) continue;
            const float u = (g * x - b * y) / den, v = (a * y - b * x) / den;
            if (u >= -0.02f && v >= -0.02f && u + v <= 1.02f) return true;
        }
        return false;
    };
    const size_t isz = index16 ? 2 : 4;
    out.v.assign(vb, vb + size_t(nv) * kStride);
    out.i.assign(static_cast<const uint8_t*>(indices), static_cast<const uint8_t*>(indices) + size_t(count) * isz);
    out.icount = count;
    auto push = [&](uint32_t i) {
        const uint16_t s = uint16_t(i);
        const uint8_t* b = index16 ? reinterpret_cast<const uint8_t*>(&s) : reinterpret_cast<const uint8_t*>(&i);
        out.i.insert(out.i.end(), b, b + isz);
        out.icount++;
    };
    // a face of ours: in a strip joined by faces without area, on an even place
    auto face = [&](uint32_t a, uint32_t b, uint32_t c) {
        if (strip) {
            uint32_t last = 0;
            std::memcpy(&last, &out.i[out.i.size() - isz], isz);
            push(last), push(a);
            if (out.icount & 1) push(a);
        }
        push(a), push(b), push(c);
    };
    std::map<uint32_t, uint32_t> copied;  // a left vertex: its copy's index
    for (const Face& f : left) {
        if (!keep(f.bone, f.c)) continue;
        int on = 0;
        const float n[3] = {-f.n[0], f.n[1], f.n[2]};
        for (int s = 0; s < 4; s++) {
            float p[3];
            for (int c = 0; c < 3; c++) p[c] = s < 3 ? f.c[c] * 0.4f + f.p[s][c] * 0.6f : f.c[c];
            p[0] = -p[0];
            on += covered(p, n);
        }
        if (on >= 3) continue;
        uint32_t c[3];
        for (int j = 0; j < 3; j++) {
            auto it = copied.find(f.v[j]);
            if (it == copied.end()) {
                const int64_t ni = int64_t(out.v.size() / kStride) - base;
                if (ni < 0 || (index16 && ni > 0xFFFE)) return false;
                const size_t o = out.v.size();
                out.v.resize(o + kStride);
                std::memcpy(&out.v[o], vb + size_t(f.v[j]) * kStride, kStride);
                float x;
                std::memcpy(&x, &out.v[o], 4), x = -x, std::memcpy(&out.v[o], &x, 4);
                uint32_t pn;
                std::memcpy(&pn, &out.v[o + 24], 4);
                pn = (pn & ~0x7FFu) | (uint32_t(-int32_t(pn & 0x7FF)) & 0x7FF);
                std::memcpy(&out.v[o + 24], &pn, 4);
                it = copied.emplace(f.v[j], uint32_t(ni)).first;
            }
            c[j] = it->second;
        }
        face(c[0], c[2], c[1]);  // (turned over by the mirror: wound the other way)
        out.filled++;
    }
    for (int w = 0; w < writings; w++) {
        const Writing& r = writing[w];
        // the outermost left wall under its middle, and that wall's uvs carried to its corners
        const float mz = (r.z0 + r.z1) / 2, my = (r.y0 + r.y1) / 2;
        const Face* wall = nullptr;
        float wb[3] = {}, wx = 0;
        auto bary = [](const Face& f, float z, float y, float* b) {
            const float (*p)[3] = f.p;
            const float den = (p[1][1] - p[2][1]) * (p[0][2] - p[2][2]) + (p[2][2] - p[1][2]) * (p[0][1] - p[2][1]);
            if (std::fabs(den) < 1e-12f) return false;
            b[0] = ((p[1][1] - p[2][1]) * (z - p[2][2]) + (p[2][2] - p[1][2]) * (y - p[2][1])) / den;
            b[1] = ((p[2][1] - p[0][1]) * (z - p[2][2]) + (p[0][2] - p[2][2]) * (y - p[2][1])) / den;
            b[2] = 1 - b[0] - b[1];
            return true;
        };
        for (const Face& f : left) {
            float b[3];
            if (std::fabs(f.n[0]) < 0.9f || !bary(f, mz, my, b) || b[0] < 0 || b[1] < 0 || b[2] < 0) continue;
            const float x = b[0] * f.p[0][0] + b[1] * f.p[1][0] + b[2] * f.p[2][0];
            if (x > wx) wall = &f, wx = x;
        }
        if (!wall) continue;
        uint32_t c[4];
        for (int k = 0; k < 4; k++) {
            const float z = k == 1 || k == 2 ? r.z1 : r.z0, y = k > 1 ? r.y1 : r.y0;
            const int64_t ni = int64_t(out.v.size() / kStride) - base;
            if (ni < 0 || (index16 && ni > 0xFFFE)) return false;
            const size_t o = out.v.size();
            out.v.resize(o + kStride);
            const uint8_t* like = vb + size_t(wall->v[0]) * kStride;
            std::memcpy(&out.v[o], like, kStride);
            bary(*wall, z, y, wb);
            const float p[3] = {-(wb[0] * wall->p[0][0] + wb[1] * wall->p[1][0] + wb[2] * wall->p[2][0]) - 0.0004f, y, z};
            std::memcpy(&out.v[o], p, 12);
            uint32_t pn;
            std::memcpy(&pn, like + 24, 4);
            pn = (pn & ~0x7FFu) | (uint32_t(-int32_t(pn & 0x7FF)) & 0x7FF);
            std::memcpy(&out.v[o + 24], &pn, 4);
            // read from its other end
            bary(*wall, r.z0 + r.z1 - z, y, wb);
            float uv[2] = {};
            for (int j = 0; j < 3; j++) {
                float t[2];
                std::memcpy(t, vb + size_t(wall->v[j]) * kStride + 28, 8);
                uv[0] += wb[j] * t[0], uv[1] += wb[j] * t[1];
            }
            std::memcpy(&out.v[o + 28], uv, 8);
            c[k] = uint32_t(ni);
        }
        // wound as the wall's copy is
        const float (*q)[3] = wall->p;
        const float turn = (q[1][1] - q[0][1]) * (q[2][2] - q[0][2]) - (q[1][2] - q[0][2]) * (q[2][1] - q[0][1]);
        // (its corners go z first, then y: a negative turn; the copy's is the left's, reversed)
        if (turn > 0) face(c[0], c[1], c[2]), face(c[0], c[2], c[3]);
        else face(c[0], c[2], c[1]), face(c[0], c[3], c[2]);
    }
    return out.filled != 0;
}

// the triangles wholly in the box (x either side) of a gun's vertices (a copy of them): folded to a point, but for
// corners another triangle has too. How many went
inline size_t Fold(std::vector<uint8_t>& v, const void* indices, bool index16, uint32_t count, int32_t base, bool strip,
                   int bone, const float* lo, const float* hi) {
    constexpr uint32_t kStride = 36;
    const size_t nv = v.size() / kStride;
    std::vector<uint8_t> in(nv, 0), kept(nv, 0);
    for (size_t i = 0; i < nv; i++) {
        float p[3];
        int16_t b;
        std::memcpy(p, &v[i * kStride], 12), std::memcpy(&b, &v[i * kStride + 16], 2);
        in[i] = b == bone && std::fabs(p[0]) < hi[0] && p[1] > lo[1] && p[1] < hi[1] && p[2] > lo[2] && p[2] < hi[2];
    }
    auto at = [&](uint32_t k) {
        return int64_t(index16 ? static_cast<const uint16_t*>(indices)[k] : static_cast<const uint32_t*>(indices)[k]) + base;
    };
    size_t gone = 0;
    for (uint32_t k = 0; k + 2 < count; k += strip ? 1 : 3) {
        const int64_t t[3] = {at(k), at(k + 1), at(k + 2)};
        if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2]) continue;
        for (int64_t i : t)
            if (i < 0 || i >= int64_t(nv)) return 0;
        if (in[t[0]] && in[t[1]] && in[t[2]]) gone++;
        else kept[t[0]] = kept[t[1]] = kept[t[2]] = 1;
    }
    const float point[3] = {0, (lo[1] + hi[1]) / 2, hi[2]};
    for (size_t i = 0; i < nv; i++)
        if (in[i] && !kept[i]) std::memcpy(&v[i * kStride], point, 12);
    return gone;
}
}  // namespace game::gunmesh
