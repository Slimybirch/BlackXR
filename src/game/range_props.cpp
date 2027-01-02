// The shooting range's explosives, the game's own: level 0 has its cars (three) and red ammo crates (ten) lying about the
// town, brought to the street; its oil drum is only in other missions, so its definition, meshes, collision and two
// textures are read from the player's disc and given to some of the crates. A prop goes where its placement record
// ([+0x114]: a matrix, its id) says each time the game sets it up (vf18), whole again: that's how they come back.
// What they do when shot (fire, blast, wreck, setting each other off) is all the game's (NOTES 2026-12-24)
#include "game/range_props.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

#include "core/log.h"
#include "game/layout.h"
#include "game/range_extra.h"
#include "game/range_objects.h"

using namespace kernel;

namespace weapons { bool DiscFile(const std::string& path, std::vector<uint8_t>& out); }  // weapons.cpp
namespace game { void TestEvent(const std::string& name); }  // vr_totest.cpp

namespace range {
float g_tin_h[3] = {0.12f, 0.12f, 0.12f};
namespace {

constexpr uint32_t kUnitSlots = 0x49D0, kUnitSlotSize = 0x880;
constexpr uint32_t kSlotArray[2] = {0x18, 0x1C}, kSlotCount[2] = {0x30, 0x34}, kPropSize[2] = {0x1D0, 0x200};
constexpr uint32_t kRecord = 0x114, kDef = 0x118, kStates = 0x48, kStateFx = 0x18, kRecordSize = 0x50;
constexpr uint32_t kReset = 0x48;  // the vtable's: ecx the prop
constexpr uint32_t kTakeOut = 0x1CE270, kPutIn = 0x1CE1F0, kMakeBody = 0xE0820, kPhysics = 0x2D45F4;
constexpr uint64_t kCrateFx = 0x6855DD9BB1665600, kCarFx = 0x684C1291FE416F96;

enum What { kCrate, kDrum, kCar };
struct Place { What what; float x, z, up, yaw; };
constexpr float kFloor = -3.698f, kStack = 0.216f;
// (seen from the firing line between the hedgehogs: rays to 0.35 and 1.0 m up; the crates' 8.5 m blast never reaches the
// line)
constexpr Place kPlaces[] = {
    {kCar, -75.2f, 29.6f, 0.39f, 100},   {kCar, -78.9f, 38.5f, 0.39f, 60},
    {kDrum, -73.3f, 22.2f, 0.625f, 20},  {kDrum, -74.2f, 22.7f, 0.625f, 140}, {kDrum, -64.2f, 22.4f, 0.625f, 75},
    {kDrum, -65.0f, 28.4f, 0.625f, 200},
    {kCrate, -70.4f, 29.5f, 0, 4},       {kCrate, -70.4f, 29.5f, kStack, 176}, {kCrate, -70.4f, 29.5f, 2 * kStack, 8},
    {kCrate, -74.3f, 26.0f, 0, 15},      {kCrate, -74.3f, 26.0f, kStack, 22},
};

struct Prop {
    uint32_t at = 0, rec = 0, def = 0;  // the prop, the record and definition it had
    What what = kCrate;
    int kind = 0;       // 0 the game's kind 3, 1 its kind 4 (in parts)
    float health = 0;
    int state = 0;
    double gone = 0;
};
std::vector<Prop> g_props;
uint32_t g_records = 0;
// the level's own cars down the range, two kinds that only dent (health 1, no blast), made its exploding one
constexpr float kStreet[4] = {-90, 20, -50, 75};  // from x z to x z
constexpr int kMaxLevelCars = 10;
constexpr uint32_t kMakeParts = 0x1D1770;  // esi a prop, edx its record, a byte: 1 with a body of its own; ret 4
uint8_t g_was[kMaxLevelCars][0x200 - 0x110];
uint32_t g_was_at[kMaxLevelCars];
int g_level_cars = 0;
constexpr uint32_t kRecordCount = uint32_t(std::size(kPlaces)) + kMaxLevelCars;

uint64_t Q(uint32_t at) { return R32(at) | uint64_t(R32(at + 4)) << 32; }

// ---- the drum, from mission 3's unit 1 on the disc: a block with everything in it but its textures

constexpr char kDrumFile[] = "Levels\\Level_03\\Unit_01.bin";
constexpr uint32_t kDrumAt = 0xA094F0, kDrumSize = 0x6080, kDrumTex[2] = {0x196900, 0x193D80}, kTexSize = 0x2B80;
constexpr char kDrumName[] = "JL_Oildrum_Exp";

uint32_t Drum() {
    static uint32_t made = 0;
    static bool tried = false;
    static std::vector<uint8_t> raw;
    if (!tried) {
        tried = true;
        std::vector<uint8_t> d;
        auto is = [&](uint32_t at, uint32_t v) { uint32_t w; std::memcpy(&w, &d[at], 4); return w == v; };
        if (!weapons::DiscFile(kDrumFile, d) || d.size() < kDrumAt + kDrumSize || !is(kDrumAt + 0x14, 0x95820AD4) ||
            !is(kDrumAt + kStates, 0x3FF0) || std::memcmp(&d[kDrumTex[0] + 0x44], kDrumName, sizeof kDrumName - 1) ||
            std::memcmp(&d[kDrumTex[1] + 0x44], kDrumName, sizeof kDrumName - 1)) {
            LOGR("range: no oil drum in this disc's mission 3: crates in its place");
            return 0;
        }
        raw.assign(&d[kDrumAt], &d[kDrumAt] + kDrumSize);
        for (uint32_t t : kDrumTex) raw.insert(raw.end(), &d[t], &d[t] + kTexSize);
        made = mem::AllocContiguous(uint32_t(raw.size()), 0, 0xFFFFFFFF, 0x1000);
    }
    if (!made) return 0;
    std::memcpy(HostPtr(made), raw.data(), raw.size());
    // its pointers, as the game's loader leaves them (read off mission 3 loaded): each an offset from a base in it
    auto rel = [&](uint32_t at, uint32_t base, bool physical = false) {
        const uint32_t v = made + base + R32(made + at);
        W32(made + at, physical ? v & 0x7FFFFFFF : v);
    };
    for (uint32_t at : {0x1Cu, 0x20u, 0x38u, 0x40u, 0x48u, 0x4Cu, 0x54u, 0x58u, 0x60u, 0x64u, 0x40B0u, 0x40B4u, 0x4180u, 0x4184u, 0x4320u, 0x4324u})
        rel(at, 0);
    for (uint32_t m : {0xA0u, 0xBCu, 0xD8u, 0xF4u}) rel(m + 4, m, true), rel(m + 0xC, m);  // the meshes
    for (uint32_t m : {0x110u, 0x140u, 0x170u, 0x1A0u}) rel(m + 0x28, m);
    for (int i = 0; i < 4; i++) W32(made + 0x4244 + uint32_t(i) * 8, made + kDrumSize + (i / 2) * kTexSize);
    for (int i = 0; i < 2; i++) {
        const uint32_t t = made + kDrumSize + uint32_t(i) * kTexSize;
        W32(t + 4, (t + R32(t + 4)) & 0x7FFFFFFF);
    }
    for (auto [shape, parts, end] : {std::array<uint32_t, 3>{0x4350, 0x4548, 0x4688}, {0x5120, 0x5348, 0x54A8}}) {  // the collision
        rel(shape + 0x20, shape), rel(shape + 0x24, shape);
        for (uint32_t p = parts; p < end; p += 0x10) rel(p, p), rel(p + 4, p);
    }
    return made;
}

int StateOf(const Prop& p) { return int(int32_t(p.kind ? R32(R32(p.at + 0x1A0) + 4) : R32(p.at + 0x1A4))); }
float HealthOf(const Prop& p) { return p.kind ? G<float>(R32(p.at + 0x1A0)) : G<float>(p.at + 0x1A0); }

// as a unit's activation does it (0x1EB440), after taking it out as its unloading does (0x1EB1F0). Never the reset by
// itself: it clears +0x13B, and a prop without that is never taken out again: the next load's list goes round for ever
void SetUp(X86Context& ctx, Prop& p, bool out = false) {  // out: taken out already
    static constexpr hle::Map kThis = hle::Make({hle::ecx});
    static constexpr hle::Map kOut = hle::Make({hle::esi, hle::edi, hle::stack});
    static constexpr hle::Map kBody = hle::Make({hle::eax, hle::ecx, hle::stack, hle::stack, hle::stack});
    static constexpr hle::Map kIn = hle::Make({hle::eax, hle::stack});
    const uint32_t world = R32(layout::kWorld), vt = R32(p.at);
    if (!out) hle::Call(ctx, kTakeOut, kOut, {p.at, world, 1});
    hle::Call(ctx, R32(vt + kReset), kThis, {p.at});
    if (!G<uint8_t>(p.at + 0x139) && !(hle::Call(ctx, R32(vt + 0x60), kThis, {p.at}) & 0xFF))
        hle::Call(ctx, kMakeBody, kBody, {8, 0xFFFFFFFF, R32(kPhysics), p.at, 0});
    hle::Call(ctx, kPutIn, kIn, {p.at, world});
    G<uint8_t>(p.at + 0x13B) = 1;
    p.health = HealthOf(p), p.state = StateOf(p), p.gone = 0;
}

}  // namespace

// the game's own things of the disc's, for the range. Its boards are the game's wood (user): a texture of level 0's street, read once from the player's disc, by name
namespace {
struct Pic {
    std::vector<uint8_t> texels;
    uint32_t w = 0, h = 0, levels = 0;
};
Pic g_pics[kPictures];
Extra g_extra;
std::atomic<bool> g_loaded{false};

template <class T> T At(const std::vector<uint8_t>& d, size_t at) {
    T v{};
    if (at + sizeof v <= d.size()) std::memcpy(&v, &d[at], sizeof v);
    return v;
}

// a texture: its header (+4 its texels' place, 0x80 on; +0xC format), its name at +0x44
bool FindPic(const std::vector<uint8_t>& d, const char* name, Pic& out) {
    const size_t n = std::strlen(name) + 1;
    for (size_t at = 0; at + 0x80 < d.size(); at += 0x10) {
        if (std::memcmp(&d[at + 0x44], name, n)) continue;
        const uint32_t f = At<uint32_t>(d, at + 0xC);
        if (At<uint32_t>(d, at + 4) != 0x80 || (f >> 8 & 0xFF) != 0x0C) continue;
        out.w = 1u << (f >> 20 & 15), out.h = 1u << (f >> 24 & 15), out.levels = f >> 16 & 15;
        size_t bytes = 0;
        for (uint32_t l = 0; l < out.levels; l++) bytes += size_t(std::max((out.w >> l) + 3, 4u) / 4) * (std::max((out.h >> l) + 3, 4u) / 4) * 8;
        if (!bytes || at + 0x80 + bytes > d.size()) continue;
        out.texels.assign(&d[at + 0x80], &d[at + 0x80] + bytes);
        return true;
    }
    return false;
}

uint32_t Pack(const float* n) {
    uint32_t v = 0;
    for (int i = 0; i < 3; i++) v |= uint32_t(uint8_t(int8_t(std::lround(std::clamp(n[i], -1.0f, 1.0f) * 127)))) << (i * 8);
    return v;
}

// one of the disc's meshes: {1, its vertices' offset, 0, its box's, 1, the stride, 0} at desc, a box {max 4f, min 4f, 5 a list or 6
// a strip, how many indices, their offset from the box}. each(three vertices' places in d) for a triangle
template <class F> bool Triangles(const std::vector<uint8_t>& d, uint32_t desc, uint32_t group, uint32_t stride, F each) {
    const uint32_t kind = At<uint32_t>(d, group + 0x20), n = At<uint32_t>(d, group + 0x24), ib = group + At<uint32_t>(d, group + 0x28);
    if (At<uint32_t>(d, desc) != 1 || At<uint32_t>(d, desc + 0x14) != stride || (kind != 5 && kind != 6) || n < 3 || n > 20000 || ib + n * 2 > d.size()) return false;
    const uint32_t vb = desc + At<uint32_t>(d, desc + 4);
    for (uint32_t i = 0; i + 2 < n; i += kind == 6 ? 1 : 3) {
        uint32_t t[3];
        for (int k = 0; k < 3; k++) t[k] = At<uint16_t>(d, ib + (i + uint32_t(k)) * 2);
        if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2]) continue;
        if (kind == 6 && (i & 1)) std::swap(t[1], t[2]);
        for (uint32_t& v : t) {
            v = vb + v * stride;
            if (v + stride > d.size()) return false;
        }
        each(t);
    }
    return true;
}

void Open(int m) { g_extra.mesh[m - range_models::kStaticMeshes].first = uint32_t(g_extra.idx.size()); }
void Close(int m) {
    auto& e = g_extra.mesh[m - range_models::kStaticMeshes];
    e.count = uint32_t(g_extra.idx.size()) - e.first;
}
void Put(const float* p, const float* n, uint32_t what, uint32_t material, float u, float v) {
    g_extra.idx.push_back(uint16_t(g_extra.verts.size()));
    g_extra.verts.push_back({{p[0], p[1], p[2]}, Pack(n), 0xFFFFFFu | what << 24, material, u, v});
}

// the paint tins of mission 6's shelves (29 cm across, 43, 30 and 36 tall): the game has no drinks can (NOTES 2026-12-25)
void LoadTins() {
    static constexpr uint32_t kDef = 0x884EB0, kMesh[3] = {0x885150, 0x88516C, 0x8851C0};
    std::vector<uint8_t> d;
    if (!weapons::DiscFile("Levels\\Level_05\\Unit_01.bin", d) || At<uint32_t>(d, kDef + 0x14) != 0x95820AD4 || !FindPic(d, "TW_tinpaint", g_pics[1])) {
        LOGR("range: no paint tins in this disc's mission 6: cans of our own");
        return;
    }
    for (int i = 0; i < 3; i++) {
        const uint32_t m = kMesh[i], g = m + At<uint32_t>(d, m + 0xC);
        // its own middle on its axis, as many cm across as a litre's
        float hi[3], lo[3];
        for (int k = 0; k < 3; k++) hi[k] = At<float>(d, g + uint32_t(k) * 4), lo[k] = At<float>(d, g + 0x10 + uint32_t(k) * 4);
        const float s = kTinR * 2 / std::max(hi[0] - lo[0], 0.01f);
        Open(range_models::kTin0 + i);
        const bool ok = Triangles(d, m, g, 0x18, [&](const uint32_t* t) {
            for (int k = 0; k < 3; k++) {
                float p[3], n[3];
                for (int j = 0; j < 3; j++) p[j] = (At<float>(d, t[k] + uint32_t(j) * 4) - (hi[j] + lo[j]) / 2) * s;
                const uint32_t q = At<uint32_t>(d, t[k] + 0xC);  // (11, 11 and 10 bits, signed)
                n[0] = float(int32_t(q << 21) >> 21) / 1023, n[1] = float(int32_t(q << 10) >> 21) / 1023, n[2] = float(int32_t(q) >> 22) / 511;
                Put(p, n, 0x40, 0x00001A4Du, At<float>(d, t[k] + 0x10), At<float>(d, t[k] + 0x14));
            }
        });
        Close(range_models::kTin0 + i);
        if (!ok) g_extra.mesh[range_models::kTin0 + i - range_models::kStaticMeshes].count = 0;
        g_tin_h[i] = (hi[1] - lo[1]) * s;
    }
}

// the concrete walls each side of the benches have no back: only their front, ends and top are in the level, so from the
// line they're a slab on edge with the street behind it. Their front mirrored through their middle (user)
void LoadWalls(const std::vector<uint8_t>& d) {
    static constexpr uint32_t kGroup[2] = {0x369614, 0x3695CC};  // their upright and their foot, in the level's own list
    if (!FindPic(d, "Concrete3", g_pics[2]) || !FindPic(d, "Concrete1", g_pics[3])) return;
    for (int w = 0; w < 2; w++) {
        const Wall& at = kWalls[w];
        const float a = at.yaw * 0.0174533f, nx = -std::sin(a), nz = -std::cos(a);  // the way its front faces, down range
        Open(range_models::kWall0 + w);
        for (int g = 0; g < 2; g++) {
            const uint32_t desc = kGroup[g], box = desc + At<uint32_t>(d, desc + 0xC);
            Triangles(d, desc, box, 0x1C, [&](const uint32_t* t) {
                float p[3][3], c[3] = {}, n[3];
                for (int k = 0; k < 3; k++)
                    for (int j = 0; j < 3; j++) p[k][j] = At<float>(d, t[k] + uint32_t(j) * 4), c[j] += p[k][j] / 3;
                const float dx = c[0] - at.x, dz = c[2] - at.z;
                if (std::fabs(dx * nz - dz * nx) > kWallHalf + 0.05f || std::fabs(dx * nx + dz * nz) > 0.8f) return;
                const float u[3] = {p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2]}, v[3] = {p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2]};
                n[0] = u[1] * v[2] - u[2] * v[1], n[1] = u[2] * v[0] - u[0] * v[2], n[2] = u[0] * v[1] - u[1] * v[0];
                const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (l < 1e-7f) return;
                const float front = (n[0] * nx + n[2] * nz) / l;
                if (front < 0.5f) return;
                n[0] = n[0] / l - 2 * front * nx, n[1] /= l, n[2] = n[2] / l - 2 * front * nz;
                for (int k = 0; k < 3; k++) {
                    const float off = ((p[k][0] - at.x) * nx + (p[k][2] - at.z) * nz) * 2;
                    const float q[3] = {p[k][0] - off * nx, p[k][1], p[k][2] - off * nz};
                    Put(q, n, g ? 0x10 : 0x28, 0x0000000Du, At<float>(d, t[k] + 0xC), At<float>(d, t[k] + 0x10));
                }
            });
        }
        Close(range_models::kWall0 + w);
        LOGR("range: wall %d's back: %u triangles", w, g_extra.mesh[range_models::kWall0 + w - range_models::kStaticMeshes].count / 3);
    }
}
// level 0's ammo crate (its definition 0x8330D0 in the file), whole, and cut in two under its top board: a box with an
// inside, and its lid about its hinge (onslaught's weapon box)
void LoadCrate(const std::vector<uint8_t>& d) {
    constexpr uint32_t kDef = 0x8330D0, kMesh = 0x833160;
    using namespace range_models;
    if (At<uint32_t>(d, kDef + 0x14) != 0x95820AD4 || !FindPic(d, "Ammo_Crate", g_pics[4])) {
        LOGR("range: no ammo crate in this disc's mission 1");
        return;
    }
    struct P { float p[3], n[3], uv[2]; };
    const uint32_t box = kMesh + At<uint32_t>(d, kMesh + 0xC);
    const float mid[2] = {(At<float>(d, box) + At<float>(d, box + 0x10)) / 2, (At<float>(d, box + 8) + At<float>(d, box + 0x18)) / 2};
    bool ok = true;
    for (int part = 0; part < 3 && ok; part++) {  // whole, under the cut, over it
        Open(range_models::kCrate + part);
        ok = Triangles(d, kMesh, box, 0x18, [&](const uint32_t* t) {
            std::vector<P> in(3), out;
            for (int k = 0; k < 3; k++) {
                P& v = in[size_t(k)];
                for (int j = 0; j < 3; j++) v.p[j] = At<float>(d, t[k] + uint32_t(j) * 4);
                v.p[0] -= mid[0], v.p[2] -= mid[1];
                const uint32_t q = At<uint32_t>(d, t[k] + 0xC);
                v.n[0] = float(int32_t(q << 21) >> 21) / 1023, v.n[1] = float(int32_t(q << 10) >> 21) / 1023, v.n[2] = float(int32_t(q) >> 22) / 511;
                v.uv[0] = At<float>(d, t[k] + 0x10), v.uv[1] = At<float>(d, t[k] + 0x14);
            }
            if (part) {
                const float side = part == 1 ? 1.0f : -1.0f;
                for (size_t i = 0; i < in.size(); i++) {
                    const P &a = in[i], &b = in[(i + 1) % in.size()];
                    const float da = (kCrateHingeY - a.p[1]) * side, db = (kCrateHingeY - b.p[1]) * side;
                    if (da >= 0) out.push_back(a);
                    if ((da >= 0) == (db >= 0)) continue;
                    const float k = da / (da - db);
                    P c;
                    for (int j = 0; j < 3; j++) c.p[j] = a.p[j] + (b.p[j] - a.p[j]) * k, c.n[j] = a.n[j] + (b.n[j] - a.n[j]) * k;
                    for (int j = 0; j < 2; j++) c.uv[j] = a.uv[j] + (b.uv[j] - a.uv[j]) * k;
                    out.push_back(c);
                }
            } else out = in;
            for (size_t i = 1; i + 1 < out.size(); i++)
                for (size_t k : {size_t(0), i, i + 1}) {
                    P v = out[k];
                    if (part == 2) v.p[1] -= kCrateHingeY, v.p[2] -= kCrateHingeZ;
                    Put(v.p, v.n, 0x40, 0x0000101Au, v.uv[0], v.uv[1]);
                }
        });
        // the boards inside, the wood's own picture (range_draw.inc: alpha 0.5; its material's second byte the grain's way)
        auto board = [&](std::array<float, 3> a, std::array<float, 3> b, std::array<float, 3> c, std::array<float, 3> e, std::array<float, 3> n, uint32_t shade) {
            for (const auto* p : {&a, &b, &c, &a, &c, &e}) {
                float q[3] = {(*p)[0], (*p)[1], (*p)[2]};
                if (part == 2) q[1] -= kCrateHingeY, q[2] -= kCrateHingeZ;
                Put(q, n.data(), 0x80, 0x50000019u, 0, 0);
                g_extra.verts.back().c = shade * 0x010101u | 0x80000000u;
            }
        };
        constexpr float X = 0.625f, Z0 = -0.19f, Z1 = 0.178f, OX = 0.645f, OZ0 = -0.21f, OZ1 = 0.198f, F = 0.025f, H = kCrateHingeY;
        if (part == 1) {
            board({-X, F, Z0}, {X, F, Z0}, {X, F, Z1}, {-X, F, Z1}, {0, 1, 0}, 0x78);
            board({-X, F, Z0}, {X, F, Z0}, {X, H, Z0}, {-X, H, Z0}, {0, 0, 1}, 0x90);
            board({-X, F, Z1}, {X, F, Z1}, {X, H, Z1}, {-X, H, Z1}, {0, 0, -1}, 0x70);
            board({-X, F, Z0}, {-X, F, Z1}, {-X, H, Z1}, {-X, H, Z0}, {1, 0, 0}, 0x80);
            board({X, F, Z0}, {X, F, Z1}, {X, H, Z1}, {X, H, Z0}, {-1, 0, 0}, 0x80);
            board({-OX, H, OZ0}, {OX, H, OZ0}, {OX, H, Z0}, {-OX, H, Z0}, {0, 1, 0}, 0xC0);  // the rim
            board({-OX, H, Z1}, {OX, H, Z1}, {OX, H, OZ1}, {-OX, H, OZ1}, {0, 1, 0}, 0xC0);
            board({-OX, H, Z0}, {-X, H, Z0}, {-X, H, Z1}, {-OX, H, Z1}, {0, 1, 0}, 0xC0);
            board({X, H, Z0}, {OX, H, Z0}, {OX, H, Z1}, {X, H, Z1}, {0, 1, 0}, 0xC0);
        } else if (part == 2) board({-OX, H, OZ0}, {OX, H, OZ0}, {OX, H, OZ1}, {-OX, H, OZ1}, {0, -1, 0}, 0xA0);
        Close(range_models::kCrate + part);
    }
    if (!ok) for (int part = 0; part < 3; part++) g_extra.mesh[range_models::kCrate + part - kStaticMeshes].count = 0;
    LOGR("range: the ammo crate %s: %u triangles whole, %u and %u in two", ok ? "in" : "not read", g_extra.mesh[range_models::kCrate - kStaticMeshes].count / 3,
         g_extra.mesh[kCrateBody - kStaticMeshes].count / 3, g_extra.mesh[kCrateLid - kStaticMeshes].count / 3);
}
}  // namespace

const Extra& Extras() { return g_extra; }
void LoadWood() {
    static bool tried = false;
    if (tried) return;
    tried = true;
    std::vector<uint8_t> d;
    if (weapons::DiscFile("Levels\\Level_00\\Unit_01.bin", d)) {
        LOGR("range: the level's wood %s", FindPic(d, "Old_wood", g_pics[0]) ? "found" : "not found: plain boards");
        LoadWalls(d);
        LoadCrate(d);
    }
    LoadTins();
    g_loaded = true;
}
bool GetPicture(int i, Picture& out) {
    if (!g_loaded || i < 0 || i >= kPictures || g_pics[i].texels.empty()) return false;
    out = {g_pics[i].texels.data(), g_pics[i].w, g_pics[i].h, g_pics[i].levels};
    return true;
}

// the level's cars down the range taken out, made again by the game's own maker (0x1D1770, as a unit's loading does) with
// the exploding car's definition named in their record, and put back where they stood
namespace {
void LevelCars(X86Context& ctx, uint32_t like) {
    const uint32_t world = R32(layout::kWorld);
    if (!like) return;
    static constexpr hle::Map kOut = hle::Make({hle::esi, hle::edi, hle::stack}), kMake = hle::Make({hle::esi, hle::edx, hle::stack});
    uint32_t id[2] = {};
    for (const Prop& p : g_props) if (p.what == kCar) id[0] = R32(p.rec + 0x40), id[1] = R32(p.rec + 0x44);
    if (!(id[0] | id[1])) return;
    // {+0xC its end, +0x10 what's used, +0x14 the alignment, +0x18 the last given}
    constexpr uint32_t kArena = 0x2D164C, kArenaOn = 0x2D1658, kRoom = 0x20000;
    static uint32_t arena = 0;
    if (!arena) arena = mem::AllocSystem(kRoom, 16);
    if (!arena) return;
    std::memset(HostPtr(arena), 0, 0x40);
    W32(arena + 0xC, arena + kRoom), W32(arena + 0x10, arena + 0x40), W32(arena + 0x14, 16);
    const float reach = G<float>(R32(like + kDef) + 0xC);
    for (uint32_t slot = 0; slot < 2; slot++) {
        const uint32_t s = world + kUnitSlots + slot * kUnitSlotSize, array = R32(s + kSlotArray[1]), n = R32(s + kSlotCount[1]);
        for (uint32_t i = 0; array && i < n && n <= 4096 && g_level_cars < kMaxLevelCars; i++) {
            const uint32_t p = array + i * kPropSize[1], def = R32(p + kDef), st = def ? R32(def + kStates) : 0, rec = R32(p + kRecord);
            if (!st || !rec || (rec >= g_records && rec < g_records + kRecordSize * kRecordCount)) continue;
            const float *m = &G<float>(rec), *c = &G<float>(def);
            // (those two cars: as big as the exploding one, on their wheels, health 1 and no blast of their own)
            if (Q(st + kStateFx) || G<float>(st + 0x28) != 1 || std::fabs(c[3] - reach) > 0.15f || std::fabs(c[1] + 0.22f) > 0.06f || m[5] < 0.95f) continue;
            if (m[12] < kStreet[0] || m[14] < kStreet[1] || m[12] > kStreet[2] || m[14] > kStreet[3]) continue;
            const uint32_t r = g_records + (uint32_t(std::size(kPlaces)) + uint32_t(g_level_cars)) * kRecordSize;
            std::memcpy(HostPtr(r), HostPtr(rec), kRecordSize);
            // (the one in the middle of the range, behind the first targets: away, far under the street; user 2026-12-25)
            const bool away = std::fabs(m[12] + 68.8f) < 0.5f && std::fabs(m[14] - 29.9f) < 0.5f;
            G<float>(r + 0x34) = away ? kFloor - 200 : kFloor + 0.39f;
            W32(r + 0x40, id[0]), W32(r + 0x44, id[1]);
            hle::Call(ctx, kTakeOut, kOut, {p, world, 1});
            g_was_at[g_level_cars] = p;
            std::memcpy(g_was[g_level_cars++], HostPtr(p + 0x110), sizeof g_was[0]);
            {
                // its arrays from room of our own, as from a unit's while it loads (0x1F3FC0: the byte says take the
                // current one's; the heap's else, not on 16 bytes as the maker's moves want)
                const uint32_t was = R32(kArena);
                const uint8_t on = G<uint8_t>(kArenaOn);
                W32(kArena, arena), G<uint8_t>(kArenaOn) = 1;
                hle::Call(ctx, kMakeParts, kMake, {p, r, R32(like + 0x1B8) ? 1u : 0u});
                W32(kArena, was), G<uint8_t>(kArenaOn) = on;
            }
            Prop q;
            q.what = kCar, q.kind = 1, q.at = p, q.rec = rec, q.def = def;
            SetUp(ctx, q, true);
            if (away) { LOGR("range: the level's car at %.1f %.1f taken away", double(m[12]), double(m[14])); continue; }
            g_props.push_back(q);
            LOGR("range: the level's car at %.1f %.1f explodes now: %08X, definition %08X, %u bytes", double(m[12]), double(m[14]), p, R32(p + kDef), R32(arena + 0x10) - arena);
        }
    }
}
}  // namespace

void PropsStart(X86Context& ctx) {
    PropsStop();
    const uint32_t world = R32(layout::kWorld);
    if (!world) return;
    std::vector<uint32_t> crates, cars;
    for (uint32_t slot = 0; slot < 2; slot++) {
        const uint32_t s = world + kUnitSlots + slot * kUnitSlotSize;
        for (int k = 0; k < 2; k++) {
            const uint32_t array = R32(s + kSlotArray[k]), n = R32(s + kSlotCount[k]);
            if (!array || n > 4096) continue;
            for (uint32_t i = 0; i < n; i++) {
                const uint32_t p = array + i * kPropSize[k], def = R32(p + kDef), st = def ? R32(def + kStates) : 0;
                if (!st || !R32(p + kRecord)) continue;
                const uint64_t fx = Q(st + kStateFx);
                if (k == 0 && fx == kCrateFx) crates.push_back(p);
                if (k == 1 && fx == kCarFx) cars.push_back(p);
            }
        }
    }
    const uint32_t drum = Drum();
    if (!g_records) g_records = mem::AllocSystem(kRecordSize * kRecordCount, 16);
    if (!g_records) return;
    size_t crate = 0, car = 0;
    for (size_t i = 0; i < std::size(kPlaces); i++) {
        const Place& w = kPlaces[i];
        Prop p;
        p.what = w.what == kDrum && !drum ? kCrate : w.what;
        p.kind = w.what == kCar;
        if (p.kind ? car >= cars.size() : crate >= crates.size()) continue;
        p.at = p.kind ? cars[car++] : crates[crate++];
        p.rec = R32(p.at + kRecord), p.def = R32(p.at + kDef);
        const uint32_t r = g_records + uint32_t(i) * kRecordSize;
        std::memcpy(HostPtr(r), HostPtr(p.rec), kRecordSize);
        const float a = w.yaw * 0.0174533f, c = std::cos(a), sn = std::sin(a);
        const float up = p.what == kCrate && w.what == kDrum ? 0 : w.up;
        const float m[16] = {c, 0, -sn, 0, 0, 1, 0, 0, sn, 0, c, 0, w.x, kFloor + up, w.z, 0};
        std::memcpy(HostPtr(r), m, sizeof m);
        W32(p.at + kRecord, r);
        if (p.what == kDrum) W32(p.at + kDef, drum);
        SetUp(ctx, p);
        g_props.push_back(p);
    }
    LevelCars(ctx, cars.empty() ? 0 : cars[0]);
    LOGR("range: %zu explosives set out (the level's crates %zu, cars %zu; drum %08X)", g_props.size(), crates.size(), cars.size(), drum);
}

void PropsStop() {
    // (a unit still in memory gets its own back)
    for (int i = 0; i < g_level_cars; i++)
        if (const uint32_t r = R32(g_was_at[i] + kRecord); r >= g_records && r < g_records + kRecordSize * kRecordCount)
            std::memcpy(HostPtr(g_was_at[i] + 0x110), g_was[i], sizeof g_was[i]);
    g_level_cars = 0;
    for (size_t i = 0; i < g_props.size(); i++) {
        const Prop& p = g_props[i];
        if (const uint32_t r = R32(p.at + kRecord); r < g_records || r >= g_records + kRecordSize * kRecordCount) continue;
        W32(p.at + kRecord, p.rec), W32(p.at + kDef, p.def);
    }
    g_props.clear();
}

bool PropsTick(X86Context& ctx, double now, double last_shot) {
    bool hurt = false;
    for (Prop& p : g_props) {
        const int state = StateOf(p);
        const float health = HealthOf(p);
        if (state != p.state || health < p.health) {
            hurt = true;
            if (state != p.state) p.gone = now, game::TestEvent(p.what == kCar ? "range_car" : p.what == kDrum ? "range_drum" : "range_crate");
        }
        p.state = state, p.health = health;
        // (back once its fire's had its time and the shooting's stopped)
        if (p.gone > 0 && now - p.gone > 15 && now - last_shot > 4) SetUp(ctx, p);
    }
    return hurt;
}

void PropsReset(X86Context& ctx) {
    for (Prop& p : g_props) SetUp(ctx, p);
}

bool PropsBlast(float* at) {
    for (const Prop& p : g_props) {
        if (p.what != kCar) continue;
        const float *from = &G<float>(p.rec + 0x30), *to = &G<float>(p.at + 0xA0);
        const float dx = at[0] - from[0], dy = at[1] - from[1], dz = at[2] - from[2];
        if (dx * dx + dy * dy + dz * dz > 1) continue;
        at[0] = to[0], at[1] = to[1] + dy, at[2] = to[2];
        return true;
    }
    return false;
}

std::string PropsState() {
    static constexpr const char* kName[] = {"crate", "drum", "car"};
    std::string s;
    char b[128];
    for (const Prop& p : g_props) {
        const float* at = &G<float>(p.at + 0xA0);
        std::snprintf(b, sizeof b, "%s %08X state=%d hp=%.1f at=%.2f,%.2f,%.2f\n", kName[p.what], p.at, StateOf(p), double(HealthOf(p)),
                      double(at[0]), double(at[1]), double(at[2]));
        s += b;
    }
    // the level's own of the cars' kind (in parts), whole and wrecked
    const uint32_t world = R32(layout::kWorld);
    for (uint32_t slot = 0; world && slot < 2; slot++) {
        const uint32_t u = world + kUnitSlots + slot * kUnitSlotSize, array = R32(u + kSlotArray[1]), n = R32(u + kSlotCount[1]);
        for (uint32_t i = 0; array && i < n && n < 4096; i++) {
            const uint32_t p = array + i * kPropSize[1], def = R32(p + kDef), st = def ? R32(def + kStates) : 0, r = R32(p + kRecord);
            if (!st || !r) continue;
            const float *m = &G<float>(r), *c = &G<float>(def);
            std::snprintf(b, sizeof b, "k4 %08X def %08X fx %016llX hp %.0f yaw %.0f at %.2f,%.2f,%.2f", p, def, (unsigned long long)Q(st + kStateFx),
                          double(G<float>(st + 0x28)), double(std::atan2(-m[2], m[0]) * 57.2958f), double(m[12]), double(m[13]), double(m[14]));
            s += b;
            std::snprintf(b, sizeof b, " up %.2f mid %.2f %.2f %.2f r %.2f parts", double(m[5]), double(c[0]), double(c[1]), double(c[2]), double(c[3]));
            s += b;
            for (uint32_t w : {0x24u, 0x3Cu, 0x44u, 0x4Cu, 0x50u, 0x5Cu}) std::snprintf(b, sizeof b, " %X", R32(def + w)), s += b;
            s += "\n";
        }
    }
    return s.empty() ? "none" : s;
}

}  // namespace range

// A unit unloads (stdcall, its slot; ret 4), a restart's too: its props out of the world, then as the level has them
X86_EXTERN_FUNC(__imp__sub_001EB1F0);
X86_FUNC(sub_001EB1F0) {
    __imp__sub_001EB1F0(ctx, base);
    range::PropsStop();
}
