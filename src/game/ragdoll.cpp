// ragdoll deaths (user 2026-12-09): the xbe has none (deaths are canned animations), so a small one of our own.
// a verlet body of 20 particles at the soldier's joints (NOTES 2026-12-04, the skeleton: 25 bones, model space,
// composed by 0x97410 into [pose+0x50]), held by distance constraints (rigid blocks for the pelvis, chest and head,
// ranges for the spine's bend and twist), cone limits at the hips, shoulders, spine and neck, hinges at the knees
// and elbows (bent only the way they were at the death, else the anatomical way). the world through the game's own
// line test (0x1DAFF0, static world only with flag 1): each particle a ground plane from a ray down, refreshed the
// most-moved first under a ray budget, and swept rays for the fastest sideways moves (walls, railings: what's above
// a railing goes over it). bones come back from the particles as segment frames: the pelvis and chest from their
// three points, every limb swung from its parent onto its own line (no twist of its own), each bone kept where it
// sat in its segment at the death. velocity at the death from the last two compositions, plus the killing hit.
// living characters only flinch: a short turn of the bones near a hit, blended out in 0.3 s, the game's animation
// and ai still in control
#include "game/ragdoll.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

#include "app/app.h"
#include "common/options.h"
#include "core/log.h"
#include "game/coop_world.h"
#include "game/layout.h"

using namespace kernel;

namespace game {
void TestEvent(const std::string& name);  // vr_totest.cpp
void VrRequestThrow(int hand);            // vr_grenade.cpp: a throw from that hand (1 the right)
}  // namespace game
using game::TestEvent;
namespace weapons { std::string HeldCode(); std::string TypeCode(uint32_t type); }
void DevGiveNext();  // weapons.cpp: dev_give's next gun (dev_ragdoll_test)
bool DevGiveDone();  // its list done
namespace coop::npcs {  // coop_npcs.cpp
bool DevRespawn(X86Context& ctx, uint64_t name);
int BodyOf(uint32_t ch);
}

namespace ragdoll {

namespace {

// character
constexpr uint32_t kCharType = 0xC4;  // 2 the player
constexpr uint32_t kCharRows = 0x70;  // rows x y z at +0x70 +0x80 +0x90, the feet +0xA0 (its w the yaw, degrees)
constexpr uint32_t kCharPos = 0xA0;
constexpr uint32_t kCharYaw = 0xAC;
constexpr uint32_t kCharWeapon = 0x29C;
constexpr uint32_t kCharHealth = 0x2F0;
constexpr uint32_t kCharControl = 0x324;
constexpr uint32_t kCharAnim = 0x328;
constexpr uint32_t kCharState = 0x384;  // 0 alive, 1 a corpse, 2 dead, 4 free
constexpr uint32_t kCharTeam = 0x39C;   // 0 the player's
constexpr uint32_t kAnimPose = 0x54;
constexpr uint32_t kPoseModel = 0x04, kPoseWhich = 0x08, kPoseBones = 0x50, kPoseBuffer = 0x54;
constexpr uint32_t kPool = 0x2D1980, kPoolChars = 0xA0, kCharSize = 0x3C0;
constexpr int kChars = 32;
constexpr uint32_t kLineTest = 0x1DAFF0;  // eax &from, ecx &to; world, flags, passes, 0, &result (ret 0x14)
constexpr uint32_t kTeleport = 0x1CCCA0;  // esi the character, ebx &{x, y, z, yaw}

constexpr int kBones = 25;
// the soldiers' parents (vr_ally_arms.cpp); anything else isn't ragdolled
constexpr int kParents[kBones] = {-1, 0, 1, 1, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 14, 14, 14, 15, 16, 17, 19, 20, 21, 22};

enum Pt { P, HR, HL, S, C, N, H, T, SR, SL, ER, EL, WR, WL, KR, KL, AR, AL, TR, TL, kP };
// the bone at each particle (-1: the head's top, made from the head)
constexpr int kPtBone[kP] = {1, 3, 4, 5, 11, 15, 18, -1, 19, 20, 21, 22, 23, 24, 6, 7, 9, 10, 12, 13};
constexpr float kRadius[kP] = {0.12f, 0.09f, 0.09f, 0.12f, 0.13f, 0.06f, 0.10f, 0.09f, 0.07f, 0.07f,
                               0.05f, 0.05f, 0.05f, 0.05f, 0.06f, 0.06f, 0.05f, 0.05f, 0.04f, 0.04f};
constexpr float kMass[kP] = {12, 6, 6, 10, 12, 3, 4, 1, 3, 3, 2, 2, 1, 1, 4, 4, 2, 2, 1, 1};

// segments: parent -1 a frame of three points (a the origin, a->b its y, kSide its x), else swung from the parent
// onto a->b
struct Seg { int parent, a, b; };
constexpr Seg kSegs[] = {{-1, P, S},  {-1, C, N},  {0, S, C},    {1, N, H},    {3, H, T},
                         {1, SR, ER}, {1, SL, EL}, {5, ER, WR},  {6, EL, WL},  {0, HR, KR},
                         {0, HL, KL}, {9, KR, AR}, {10, KL, AL}, {11, AR, TR}, {12, AL, TL}};
constexpr int kSegCount = int(sizeof(kSegs) / sizeof(kSegs[0]));
constexpr int kSide[2][2] = {{HR, HL}, {SR, SL}};  // +x: the model's left
constexpr int kBoneSeg[kBones] = {0, 0, 0, 9, 10, 2, 11, 12, 2, 13, 14, 1, 13, 14, 1, 3, 1, 1, 4, 5, 6, 7, 8, 7, 8};

// constraints: lo/hi factors of the length at the death; kMin: lo an absolute distance kept (or less, if closer)
constexpr float kMin = -1;
struct Con { uint8_t a, b; float lo, hi; };
constexpr Con kCons[] = {
    // pelvis block, chest block, head
    {P, HR, 1, 1}, {P, HL, 1, 1}, {HR, HL, 1, 1}, {P, S, 1, 1}, {HR, S, 1, 1}, {HL, S, 1, 1},
    {S, C, 1, 1}, {C, N, 1, 1}, {C, SR, 1, 1}, {C, SL, 1, 1}, {N, SR, 1, 1}, {N, SL, 1, 1}, {SR, SL, 1, 1},
    {N, H, 1, 1}, {H, T, 1, 1}, {N, T, 0.95f, 1},
    // limbs
    {SR, ER, 1, 1}, {ER, WR, 1, 1}, {SL, EL, 1, 1}, {EL, WL, 1, 1},
    {HR, KR, 1, 1}, {KR, AR, 1, 1}, {AR, TR, 1, 1}, {HL, KL, 1, 1}, {KL, AL, 1, 1}, {AL, TL, 1, 1},
    // the spine's bend and twist, the head on the chest, the feet on the shins, the folds of elbows and knees
    {P, C, 0.75f, 1.03f}, {HR, SR, 0.8f, 1.1f}, {HL, SL, 0.8f, 1.1f}, {HR, SL, 0.85f, 1.1f}, {HL, SR, 0.85f, 1.1f},
    {C, H, 0.85f, 1.03f}, {C, T, 0.85f, 1.03f}, {KR, TR, 0.9f, 1.1f}, {KL, TL, 0.9f, 1.1f},
    {SR, WR, 0.3f, 1}, {SL, WL, 0.3f, 1}, {HR, AR, 0.35f, 1}, {HL, AL, 0.35f, 1},
    // hands and knees kept out of the body (the only self-collision)
    {WR, C, kMin, 0.16f}, {WL, C, kMin, 0.16f}, {WR, S, kMin, 0.16f}, {WL, S, kMin, 0.16f}, {WR, P, kMin, 0.15f},
    {WL, P, kMin, 0.15f}, {ER, S, kMin, 0.15f}, {EL, S, kMin, 0.15f}, {WR, H, kMin, 0.14f}, {WL, H, kMin, 0.14f},
    {KR, KL, kMin, 0.1f}, {AR, AL, kMin, 0.1f}};
constexpr int kConCount = int(sizeof(kCons) / sizeof(kCons[0]));

// tuning
// (user 2026-12-09: the bodies slid along the floor: the floor's grip strong and a stop under kStick, a near touch
// counted as a touch. Gravity and the shots' pushes as they were, the user's call after trying them heavier)
constexpr float kGravity = 9.81f;
constexpr float kDamp = 0.995f;           // a frame's velocity kept in the air
constexpr float kFriction = 0.2f;         // tangential velocity kept on contact
constexpr float kStick = 0.8f;            // m/s: slower along the floor than this, a touching part stops
constexpr float kTouch = 0.015f;          // within this of the floor, a part is on it
constexpr float kHitScale = 1.0f;         // the shots' pushes
constexpr float kShotgunThrow = 4.0f;     // m/s: a shotgun's kill throws the whole body back (user 2026-12-09)
constexpr int kIters = 5;                 // distance passes before the limits, then 2 after
constexpr float kSleepSpeed = 0.12f;      // m/s: below it for kSleepAfter, a body sleeps
constexpr float kSleepAfter = 0.8f;
constexpr float kMaxAwakeTime = 15.0f;    // asleep after this whatever
constexpr int kMaxRagdolls = 12;          // bodies kept (the oldest let go to the game's own pose)
constexpr int kMaxAwake = 4;              // simulated at once: the oldest put to sleep
constexpr int kRayBudget = 6;             // line tests a frame, all bodies (13-24 us each on the quest 3)
constexpr float kRayDown = 4.0f, kRayUp = 0.45f;
constexpr float kGroundReach = 0.45f;     // a ground plane counts this far (sideways) from where its ray went down
constexpr float kWallSee = 0.75f;        // a wall this near the pelvis holds the body off it
constexpr float kWallWide = 0.6f;         // so far along it from where it was met
constexpr float kGiveTime = 0.15f;
constexpr float kMaxStartSpeed = 6.0f;
constexpr float kFlinchMs = 300, kFlinchRiseMs = 60;

struct V { float x, y, z; };
V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V operator*(V a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float Dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V Cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Len(V a) { return std::sqrt(Dot(a, a)); }
V Norm(V a) { float l = Len(a); return l > 1e-6f ? a * (1.0f / l) : V{0, 0, 0}; }
V Rot(V v, V axis, float c, float s) { return v * c + Cross(axis, v) * s + axis * (Dot(axis, v) * (1 - c)); }
bool Finite(V a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }

struct M3 { V r[3]; };  // rows: a local l is l.x r0 + l.y r1 + l.z r2
V Apply(const M3& m, V l) { return m.r[0] * l.x + m.r[1] * l.y + m.r[2] * l.z; }
V Local(const M3& m, V w) { return {Dot(w, m.r[0]), Dot(w, m.r[1]), Dot(w, m.r[2])}; }

V GV(uint32_t va) { return {G<float>(va), G<float>(va + 4), G<float>(va + 8)}; }
void SV(uint32_t va, V v) { G<float>(va) = v.x, G<float>(va + 4) = v.y, G<float>(va + 8) = v.z; }

int64_t NowUs() {
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}

bool Dev(const char* name) { return std::filesystem::exists(app::ExeDir() / name); }

// the character's model space: world = m.x X + m.y Y + m.z Z + feet
struct Frame {
    V X, Y, Z, o;
    V World(V m) const { return X * m.x + Y * m.y + Z * m.z + o; }
    V WorldDir(V m) const { return X * m.x + Y * m.y + Z * m.z; }
    V Model(V w) const { return ModelDir(w - o); }
    V ModelDir(V d) const { return {Dot(d, X) / Dot(X, X), Dot(d, Y) / Dot(Y, Y), Dot(d, Z) / Dot(Z, Z)}; }
};
Frame CharFrame(uint32_t ch) {
    return {GV(ch + kCharRows), GV(ch + kCharRows + 0x10), GV(ch + kCharRows + 0x20), GV(ch + kCharPos)};
}

uint32_t PoseOf(uint32_t ch) {
    uint32_t anim = R32(ch + kCharAnim);
    return anim ? R32(anim + kAnimPose) : 0;
}

bool Soldier(uint32_t pose) {
    uint32_t model = R32(pose + kPoseModel);
    int16_t which = G<int16_t>(pose + kPoseWhich);
    if (!model || which < 0 || !R32(model + 0x1C)) return false;
    uint32_t skel = R32(model + 0x1C) + uint32_t(which) * 16;
    if (R32(skel) < uint32_t(kBones) || R32(skel) > 128 || !R32(skel + 4)) return false;
    for (int i = 0; i < kBones; i++)
        if (int32_t(R32(R32(skel + 4) + uint32_t(i) * 8)) != kParents[i]) return false;
    return R32(pose + kPoseBones) != 0;
}

V BonePos(uint32_t bones, int b) { return GV(bones + uint32_t(b) * 64 + 48); }

// the particles' places in the world from a composed pose
void Joints(uint32_t bones, const Frame& f, V* out) {
    for (int i = 0; i < kP; i++)
        if (kPtBone[i] >= 0) out[i] = f.World(BonePos(bones, kPtBone[i]));
    V up = out[H] - out[N];
    float l = Len(up);
    out[T] = out[H] + (l > 0.03f ? up * (0.16f / l) : Norm(f.Y) * 0.16f);
}

// --- the last two compositions of every living character, for the velocity at its death
struct Track {
    V x[2][kP];
    int64_t at[2] = {0, 0};
    int n = 0;
};
std::unordered_map<uint32_t, Track> g_tracks;

// --- hits: the last on each character (the death's), and the flinches still playing on the living
struct HitNote {
    V at, dir;
    float power = 0;
    int64_t us = 0;
    bool point = false;  // at is where it hit (else the chest's)
    bool shotgun = false;  // a player's shotgun's
    bool waits = false;    // co-op: on another copy's enemy, whose death comes from there a moment later
};
std::unordered_map<uint32_t, HitNote> g_hits;
constexpr int64_t kWaits = 700000;  // us: a pellet's flight there, the kill's way back
struct BlastNote { V at; float dmg; int64_t us; };
std::unordered_map<uint32_t, BlastNote> g_blasts;
struct Flinch { V at, dir; float power; int64_t us; };
std::unordered_map<uint32_t, std::vector<Flinch>> g_flinch;

// --- the bodies
struct Ground {
    bool ok = false;
    V p{}, n{0, 1, 0}, at{};
    int age = 1000;
};
// a wall beside a body: its plane, where it was last met straight across from the pelvis
struct Wall {
    V p{}, n{};
    float give = 0;  // how far the trunk was over it at the death: let out over kGiveTime, so nothing jumps
    bool ok = false;
};
struct Body {
    uint32_t ch = 0, pose = 0;
    V x[kP], xo[kP];
    float inv[kP];
    Ground g[kP];
    Wall w[3];
    bool no_walls = false;  // (the test's: as it was before them)
    int wall_turn = 0, limb_turn = 0;
    float lo[kConCount], hi[kConCount];
    M3 seg0[kSegCount];  // at the death
    V dloc[kSegCount];   // a swung segment's line in its parent's frame
    M3 lrot[kBones];     // each bone's rows in its segment's frame
    V off[kBones];       // its place from its segment's origin, in that frame
    V bend[4];           // elbows and knees: the bend's way in the upper arm's / thigh's frame
    float dt = 1.0f / 72;
    float age = 0, calm = 0, fell = 0, start_y = 0;
    V start_p{}, down_p{};  // the pelvis at the start, and 0.6 s on (down by then: what's after is a slide)
    bool down_set = false;
    bool awake = true, fall_told = false;
    int rays = 0;
    int64_t started = 0, follow_us = 0;
};
std::vector<Body> g_bodies;

M3 TriFrame(const V* x, int seg, const M3* fallback) {
    const Seg& s = kSegs[seg];
    V y = Norm(x[s.b] - x[s.a]);
    V side = x[kSide[seg][1]] - x[kSide[seg][0]];
    V xx = Norm(side - y * Dot(side, y));
    if (Len(y) < 0.5f || Len(xx) < 0.5f) return fallback ? *fallback : M3{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    return {{xx, y, Cross(xx, y)}};
}

// every segment's frame now: frames first (parents come first in kSegs)
void Frames(const Body& b, M3* R) {
    for (int i = 0; i < kSegCount; i++) {
        const Seg& s = kSegs[i];
        if (s.parent < 0) {
            R[i] = TriFrame(b.x, i, &b.seg0[i]);
            continue;
        }
        const M3& p = R[s.parent];
        V pred = Apply(p, b.dloc[i]);
        V act = Norm(b.x[s.b] - b.x[s.a]);
        V axis = Cross(pred, act);
        float sn = Len(axis), cs = Dot(pred, act);
        if (sn < 1e-6f || Len(act) < 0.5f) {
            R[i] = p;  // along it (or a 180: left as the parent's, rare)
            continue;
        }
        axis = axis * (1 / sn);
        for (int r = 0; r < 3; r++) R[i].r[r] = Rot(p.r[r], axis, cs, sn);
    }
}

// the hinges: elbows (upper arm 5/6, forearm), knees (thigh 9/10, shin)
struct Hinge { int seg, root, mid, end; float max; };
constexpr Hinge kHinges[4] = {{5, SR, ER, WR, 2.6f}, {6, SL, EL, WL, 2.6f}, {9, HR, KR, AR, 2.5f}, {10, HL, KL, AL, 2.5f}};

void Cone(Body& b, int a, int c, V centre, float max) {
    V d = b.x[c] - b.x[a];
    float l = Len(d);
    if (l < 1e-4f) return;
    d = d * (1 / l);
    float cs = Dot(d, centre);
    if (cs >= std::cos(max)) return;
    V perp = Norm(d - centre * cs);
    if (Len(perp) < 0.5f) return;
    b.x[c] = b.x[a] + (centre * std::cos(max) + perp * std::sin(max)) * l;
}

void Limits(Body& b) {
    M3 R[kSegCount];
    Frames(b, R);
    const M3& pel = R[0];
    const M3& chest = R[1];
    // the spine on the pelvis, the neck and head on the chest
    Cone(b, S, C, pel.r[1], 0.8f);
    Cone(b, N, H, chest.r[1], 0.9f);
    // hips: about down and a little forward (z the model's forward); shoulders: down, out and forward
    V hip = Norm(pel.r[1] * -0.87f + pel.r[2] * 0.5f);
    Cone(b, HR, KR, hip, 1.55f);
    Cone(b, HL, KL, hip, 1.55f);
    Cone(b, SR, ER, Norm(chest.r[0] * -0.55f - chest.r[1] * 0.55f + chest.r[2] * 0.4f), 2.0f);
    Cone(b, SL, EL, Norm(chest.r[0] * 0.55f - chest.r[1] * 0.55f + chest.r[2] * 0.4f), 2.0f);
    for (int k = 0; k < 4; k++) {
        const Hinge& h = kHinges[k];
        V u = Norm(b.x[h.mid] - b.x[h.root]);
        V f = b.x[h.end] - b.x[h.mid];
        float l = Len(f);
        if (l < 1e-4f || Len(u) < 0.5f) continue;
        V fd = f * (1 / l);
        V bw = Apply(R[h.seg], b.bend[k]);
        bw = Norm(bw - u * Dot(bw, u));
        if (Len(bw) < 0.5f) continue;
        V axis = Cross(u, bw);
        fd = fd - axis * (Dot(fd, axis) * 0.8f);  // stiff out of its plane
        if (Dot(fd, bw) < 0) fd = fd - bw * Dot(fd, bw);  // never past straight
        fd = Norm(fd);
        if (Len(fd) < 0.5f) continue;
        if (Dot(fd, u) < std::cos(h.max)) fd = u * std::cos(h.max) + bw * std::sin(h.max);
        b.x[h.end] = b.x[h.mid] + fd * l;
    }
}

void Distances(Body& b) {
    for (int i = 0; i < kConCount; i++) {
        const Con& c = kCons[i];
        V d = b.x[c.b] - b.x[c.a];
        float l = Len(d);
        if (l < 1e-6f) continue;
        float t = std::clamp(l, b.lo[i], b.hi[i]);
        if (t == l) continue;
        float wa = b.inv[c.a], wb = b.inv[c.b], w = wa + wb;
        if (w <= 0) continue;
        V corr = d * ((l - t) / (l * w));
        b.x[c.a] = b.x[c.a] + corr * wa;
        b.x[c.b] = b.x[c.b] - corr * wb;
    }
}

// --- the game's line test
uint32_t g_ray_buf = 0;
int g_frame_rays = 0;
int64_t g_ray_us = 0;
struct RayHit { bool hit; V p, n; };
RayHit Ray(X86Context& ctx, V from, V to, uint32_t pass) {
    RayHit r{false, to, {0, 1, 0}};
    uint32_t world = R32(layout::kWorld);
    if (!world) return r;
    if (!g_ray_buf) g_ray_buf = mem::AllocSystem(256, 16);
    std::memset(HostPtr(g_ray_buf), 0, 256);
    SV(g_ray_buf, from);
    SV(g_ray_buf + 16, to);
    int64_t t0 = NowUs();
    static constexpr hle::Map kMap = hle::Make({hle::eax, hle::ecx, hle::stack, hle::stack, hle::stack, hle::stack, hle::stack});
    uint32_t hit = hle::Call(ctx, kLineTest, kMap, {g_ray_buf, g_ray_buf + 16, world, 1, pass, 0, g_ray_buf + 32}) & 0xFF;
    g_ray_us += NowUs() - t0;
    g_frame_rays++;
    if (!hit) return r;
    r.hit = true;
    r.p = GV(g_ray_buf + 32);
    V n = GV(g_ray_buf + 48);  // the result's second vector, taken as the normal where it looks like one
    V d = Norm(to - from);
    float nl = Len(n);
    r.n = (Finite(n) && nl > 0.9f && nl < 1.1f && Dot(n, d) < 0) ? n * (1 / nl) : d * -1.0f;
    if (!Finite(r.p)) r.hit = false;
    return r;
}

void Impulse(Body& b, V at, V dir, float power, float spread) {
    for (int i = 0; i < kP; i++) {
        V d = b.x[i] - at;
        float w = std::exp(-Dot(d, d) / (2 * spread * spread));
        V dv = dir * (power * kHitScale * (0.2f + w));
        b.xo[i] = b.xo[i] - dv * b.dt;
    }
    b.awake = true;
    b.calm = 0;
}

// the killing hit by where it struck (user 2026-12-09): a shotgun throws the whole body back; a head shot throws the
// head back first; a shoulder (or that arm) turns the body that way, the other shoulder coming round; a leg sweeps out
// backward from under it and the body pitches forward over it (toward the shooter); the trunk as any hit
const char* DeathImpulse(Body& b, V at, V dir, float power, bool shotgun) {
    auto push = [&](int i, V dv) { b.xo[i] = b.xo[i] - dv * b.dt; };
    auto near = [&](V p, float s) {
        return [&b, p, s](int i) { V d = b.x[i] - p; return std::exp(-Dot(d, d) / (2 * s * s)); };
    };
    b.awake = true;
    b.calm = 0;
    if (shotgun) {
        auto w = near(at, 0.3f);
        for (int i = 0; i < kP; i++) push(i, dir * (kShotgunThrow * (0.6f + 0.6f * w(i))) + V{0, 0.8f, 0});
        return "shotgun";
    }
    int hit = C;
    float best = 1e9f;
    for (int i = 0; i < kP; i++)
        if (float d = Len(b.x[i] - at) - kRadius[i]; d < best) best = d, hit = i;
    // (the neck point sits between the shoulders: a hit nearest it goes to the nearer shoulder, a right shoulder's
    // shot read as the head's in the run)
    if (hit == N) hit = at.y > b.x[N].y + 0.05f ? H : Len(at - b.x[SR]) < Len(at - b.x[SL]) ? SR : SL;
    if (hit == H || hit == T) {
        auto w = near(b.x[H], 0.16f);
        for (int i = 0; i < kP; i++) push(i, dir * (power * kHitScale * (0.05f + 1.6f * w(i))));
        return "head";
    }
    const bool right = hit == SR || hit == ER || hit == WR, left = hit == SL || hit == EL || hit == WL;
    if (right || left) {
        auto w = near(at, 0.22f);
        for (int i = 0; i < kP; i++) push(i, dir * (power * kHitScale * (0.05f + 1.2f * w(i))));
        push(right ? SL : SR, dir * (-0.45f * power * kHitScale));  // (the other shoulder comes round: a turn)
        return right ? "right shoulder" : "left shoulder";
    }
    const bool leg_r = hit == HR || hit == KR || hit == AR || hit == TR, leg_l = hit == HL || hit == KL || hit == AL || hit == TL;
    if (leg_r || leg_l) {
        const int leg[3] = {leg_r ? KR : KL, leg_r ? AR : AL, leg_r ? TR : TL};
        for (int i : leg) push(i, dir * (1.8f * power * kHitScale) + V{0, 0.6f, 0});
        for (int i : {S, C, N, H, T, SR, SL, ER, EL, WR, WL}) push(i, dir * (-0.55f * power * kHitScale));
        return leg_r ? "right leg" : "left leg";
    }
    Impulse(b, at, dir, power, 0.25f);
    return "body";
}

// (user 2026-12-09: a grenade's push very large: kBlastThrow at the blast, less by distance, more up than out)
constexpr float kBlastThrow = 15.0f;
void BlastImpulse(Body& b, V centre, float scale) {
    V mid = b.x[S];
    float dist = Len(mid - centre);
    float k = std::clamp(1.0f - dist / 8.0f, 0.15f, 1.0f) * scale;
    for (int i = 0; i < kP; i++) {
        V d = Norm(b.x[i] - centre + V{0, 0.6f, 0});
        b.xo[i] = b.xo[i] - d * (kBlastThrow * k * b.dt);
    }
    b.awake = true;
    b.calm = 0;
}

float Power(const std::string& code) {
    static const std::unordered_map<std::string, float> kPower = {
        {"PST", 1.6f}, {"PS5", 1.6f}, {"GK1", 1.6f}, {"MGN", 3.0f}, {"MG5", 3.0f}, {"SMG", 1.8f}, {"SM5", 1.8f},
        {"MP1", 1.8f}, {"P90", 1.8f}, {"SM3", 1.8f}, {"AK1", 2.4f}, {"AK5", 2.4f}, {"ASR", 2.4f}, {"AS5", 2.4f},
        {"M16", 2.4f}, {"BNS", 2.4f}, {"HVY", 3.0f}, {"HV5", 3.0f}, {"SHG", 1.0f}, {"SH5", 1.0f}, {"RM1", 1.0f},
        {"RM5", 1.0f}, {"SNR", 4.5f}, {"SN5", 4.5f}, {"GRL", 2.0f}, {"RPG", 2.0f}};
    auto it = kPower.find(code);
    return it == kPower.end() ? 2.0f : it->second;  // shotguns per pellet
}

uint32_t Player() { uint32_t w = R32(layout::kWorld); return w ? w + layout::kWorldPlayer : 0; }

Body* Find(uint32_t ch) {
    for (Body& b : g_bodies)
        if (b.ch == ch) return &b;
    return nullptr;
}

// --- dev
struct Stats {
    int frames = 0, steps = 0, max_awake = 0, rays = 0, started = 0, slept = 0, flinches = 0;
    int64_t us = 0, max_us = 0, ray_us = 0;
} g_stats;
int64_t g_next_log = 0, g_next_kill = 0, g_next_body_log = 0;
uint32_t g_world = 0;
int8_t g_level = -2;

// the nearest living enemy within 40 m (dev)
uint32_t Nearest(uint32_t me) {
    uint32_t pool = R32(kPool), best = 0;
    float bd = 40.0f;
    V eye = GV(me + kCharPos) + V{0, 1.6f, 0};
    for (int i = 0; pool && i < kChars; i++) {
        uint32_t ch = pool + kPoolChars + uint32_t(i) * kCharSize;
        if (R32(ch + kCharState) != 0 || R32(ch + kCharType) == 2 || R32(ch + kCharTeam) == 0) continue;
        if (!(R32(ch + 8) | R32(ch + 12)) || !R32(ch + kCharControl) || !(G<float>(ch + kCharHealth) > 0)) continue;
        float d = Len(GV(ch + kCharPos) - eye);
        if (d < bd) bd = d, best = ch;
    }
    return best;
}

void Sleep(Body& b, const char* why) {
    if (!b.awake) return;
    b.awake = false;
    g_stats.slept++;
    auto across = [](V a, V c) { return std::sqrt((a.x - c.x) * (a.x - c.x) + (a.z - c.z) * (a.z - c.z)); };
    LOGR("ragdoll: %08X asleep (%s) after %.1f s, fell %.2f m, %.2f m across (%.2f after it was down), %d rays", b.ch,
         why, double(b.age), double(b.fell), double(across(b.x[P], b.start_p)),
         double(b.down_set ? across(b.x[P], b.down_p) : 0.0f), b.rays);
    TestEvent("ragdoll_sleep");
}

void Write(Body& b) {
    uint32_t bones = R32(b.pose + kPoseBones);
    if (!bones) return;
    M3 R[kSegCount];
    Frames(b, R);
    Frame f = CharFrame(b.ch);
    // both halves of the pose's double buffer, so neither shows the death animation
    uint32_t buf = R32(b.pose + kPoseBuffer);
    uint32_t count = R32(R32(R32(b.pose + kPoseModel) + 0x1C) + uint32_t(G<int16_t>(b.pose + kPoseWhich)) * 16);
    uint32_t other = bones == buf ? buf + count * 64 : buf;
    for (int i = 0; i < kBones; i++) {
        const M3& s = R[kBoneSeg[i]];
        V o = b.x[kSegs[kBoneSeg[i]].a] + Apply(s, b.off[i]);
        V rows[3] = {Apply(s, b.lrot[i].r[0]), Apply(s, b.lrot[i].r[1]), Apply(s, b.lrot[i].r[2])};
        for (uint32_t dst : {bones, other}) {
            if (!dst) continue;
            uint32_t m = dst + uint32_t(i) * 64;
            for (int r = 0; r < 3; r++) SV(m + uint32_t(r) * 16, f.ModelDir(rows[r]));
            SV(m + 48, f.Model(o));
        }
    }
}

// the walls beside a body (user 2027-01-02: an enemy shot with its back to a wall sank into it and was gone for half a
// second: the sweeps below look only at quick moves, 1.2 m/s for the trunk, and it leaned in slower than that)
bool Upright(const RayHit& h) { return h.hit && std::fabs(h.n.y) < 0.4f; }
constexpr Pt kTrunk[] = {P, S, C, N, H, HR, HL, SR, SL};

// feet: the character's own middle, which the game keeps clear of walls; the pelvis may lean over one
void FindWalls(X86Context& ctx, Body& b, V feet) {
    const V from{feet.x, b.x[P].y, feet.z};
    int n = 0;
    for (int i = 0; i < 8 && n < 3; i++) {
        const float a = 0.7854f * float(i);
        const RayHit h = Ray(ctx, from, from + V{std::sin(a), 0, std::cos(a)} * kWallSee, 0);
        b.rays++;
        if (!Upright(h)) continue;
        Wall w;
        w.p = h.p, w.n = Norm(V{h.n.x, 0, h.n.z}), w.ok = true;
        bool same = false;
        for (int k = 0; k < n; k++) same |= Dot(b.w[k].n, w.n) > 0.9f && std::fabs(Dot(w.p - b.w[k].p, w.n)) < 0.1f;
        if (same) continue;
        for (int i2 : kTrunk) w.give = std::max(w.give, kRadius[i2] - Dot(b.x[i2] - w.p, w.n));
        w.give = std::min(w.give, 0.4f);
        b.w[n++] = w;
    }
}

void Hold(Body& b, int i, V n, float in) {
    b.x[i] = b.x[i] + n * in;
    V v = b.x[i] - b.xo[i];
    v = v - n * Dot(v, n);  // (its way along the wall kept, slowed)
    b.xo[i] = b.x[i] - v * 0.9f;
}

// one wall met again a frame, and the trunk kept its own thickness in front of each
void Walls(X86Context& ctx, Body& b, bool look) {
    if (look) {
        Wall& w = b.w[b.wall_turn++ % 3];
        if (w.ok) {
            const V from = b.x[P] + w.n * std::max(0.0f, 0.15f - Dot(b.x[P] - w.p, w.n));
            const RayHit h = Ray(ctx, from, from - w.n * kWallSee, 0);
            b.rays++;
            if (Upright(h) && Dot(h.n, w.n) > 0.7f) w.p = h.p, w.n = Norm(V{h.n.x, 0, h.n.z});
            else w.ok = false;  // (past its end, or over the top of a low one)
        }
    }
    for (const Wall& w : b.w) {
        if (!w.ok) continue;
        const float give = w.give * std::max(0.0f, 1 - b.age / kGiveTime);
        for (int i : kTrunk) {
            const V d = b.x[i] - w.p;
            const float off = Dot(d, w.n);
            const V along = d - w.n * off;
            if (Len(V{along.x, 0, along.z}) > kWallWide) continue;
            if (const float in = kRadius[i] - 0.01f - give - off; in > 0) Hold(b, i, w.n, in);
        }
    }
    if (!look || b.calm > 0) return;
    // and the limbs: one a frame looked at from the pelvis, none left on a wall's far side
    static constexpr Pt kLimbs[] = {H, ER, EL, WR, WL, KR, KL, AR, AL, SR, SL, C};
    const int i = kLimbs[b.limb_turn++ % int(std::size(kLimbs))];
    const RayHit h = Ray(ctx, b.x[P], b.x[i], 0);
    b.rays++;
    // (a low wall it hangs over is not in the way)
    if (Upright(h) && h.p.y > b.x[P].y - 0.25f) {
        const float in = Dot(h.p - b.x[i], h.n);
        if (in > 0.02f) Hold(b, i, Norm(V{h.n.x, 0, h.n.z}), std::min(0.15f, in));
    }
}

void Step(X86Context& ctx, Body& b, float dt, int ray_quota) {
    float ratio = dt / b.dt;
    V before[kP];
    for (int i = 0; i < kP; i++) {
        before[i] = b.x[i];
        V v = (b.x[i] - b.xo[i]) * (ratio * kDamp);
        b.xo[i] = b.x[i];
        b.x[i] = b.x[i] + v + V{0, -kGravity * dt * dt, 0};
    }
    b.dt = dt;
    for (int k = 0; k < kIters; k++) Distances(b);
    Limits(b);
    for (int k = 0; k < 2; k++) Distances(b);
    if (!b.no_walls) Walls(ctx, b, ray_quota > 0);
    // the whole body against walls while it's thrown fast (user 2026-12-09, a grenade's push: bodies flew 12 m through
    // the walls, one or two of the twenty parts swept a frame): the pelvis's and chest's moves swept every frame; a hit
    // takes the whole body back off the wall and its speed into it
    if (Len(b.x[P] - before[P]) > 1.2f * dt) {
        for (int c : {P, C}) {
            V mv = b.x[c] - before[c];
            float l = Len(mv);
            if (l < 1e-4f) continue;
            V u = mv * (1 / l);
            RayHit h = Ray(ctx, before[c], b.x[c] + u * kRadius[c], 0);
            b.rays++, ray_quota--;
            if (!h.hit) continue;
            V want = h.p + h.n * (kRadius[c] + 0.02f);
            float back = Dot(want - b.x[c], h.n);
            if (back <= 0) continue;
            for (int i = 0; i < kP; i++) {
                b.x[i] = b.x[i] + h.n * back;
                V v = b.x[i] - b.xo[i];
                float vn = Dot(v, h.n);
                if (vn < 0) v = v - h.n * vn;
                b.xo[i] = b.x[i] - v * 0.6f;
            }
            static int told = 0;
            if (told++ < 10) LOGR("ragdoll: %08X thrown into a wall, held off it", b.ch);
        }
    }
    // the ground: rays for the particles moved furthest from their last ray (or never had one) first
    if (ray_quota > 0) {
        int order[kP];
        float score[kP];
        for (int i = 0; i < kP; i++) {
            V d = b.x[i] - b.g[i].at;
            d.y = 0;
            // only where it's needed: never cast, moved 5 cm since, or half a second old
            float moved = Len(d);
            score[i] = b.g[i].age >= 1000 ? 100.0f : moved > 0.05f || b.g[i].age > 36 ? moved + 0.01f * float(b.g[i].age) : 0;
            order[i] = i;
        }
        const int down = std::min(std::max(1, ray_quota - 1), int(kP));
        std::partial_sort(order, order + down, order + kP, [&](int a, int c) { return score[a] > score[c]; });
        for (int k = 0; k < down; k++) {
            int i = order[k];
            if (score[i] <= 0) break;
            V from = b.x[i] + V{0, kRayUp, 0}, to = b.x[i] - V{0, kRayDown, 0};
            RayHit h = Ray(ctx, from, to, 0);
            b.rays++;
            b.g[i] = {h.hit, h.p, h.n, b.x[i], 0};
        }
        // sideways: the fastest moves through walls and railings, a third of the quota
        int swept = 0;
        bool done[kP] = {};
        for (int pass = 0; pass < 2 && swept < std::max(1, ray_quota / 3); pass++) {
            int best = -1;
            float best_d = 1.8f * dt;  // only quicker than 1.8 m/s sideways
            for (int i = 0; i < kP; i++) {
                V d = b.x[i] - before[i];
                d.y = 0;
                float l = Len(d);
                if (l > best_d && !done[i]) best = i, best_d = l;
            }
            if (best < 0) break;
            int i = best;
            V d = Norm(b.x[i] - before[i]);
            RayHit h = Ray(ctx, before[i], b.x[i] + d * kRadius[i], 0);
            b.rays++;
            swept++;
            done[i] = true;
            if (h.hit) {
                b.x[i] = h.p + h.n * kRadius[i];
                V v = b.x[i] - b.xo[i];
                v = v - h.n * std::min(0.0f, Dot(v, h.n));
                b.xo[i] = b.x[i] - v * kFriction;
            }
        }
    }
    float top_speed = 0, sum_speed = 0;
    for (int i = 0; i < kP; i++) {
        Ground& g = b.g[i];
        if (g.age < 1000) g.age++;
        if (g.ok) {
            V side = b.x[i] - g.at;
            side.y = 0;
            if (Len(side) < kGroundReach) {
                float d = Dot(b.x[i] - g.p, g.n) - kRadius[i];
                if (d < kTouch) {
                    if (d < 0) b.x[i] = b.x[i] - g.n * d;
                    V v = b.x[i] - b.xo[i];
                    float vn = Dot(v, g.n);
                    V vt = v - g.n * vn;
                    // (a slow slide stops dead: a body's weight holds it where it lands)
                    vt = Len(vt) < kStick * dt ? V{0, 0, 0} : vt * kFriction;
                    b.xo[i] = b.x[i] - (vt + g.n * std::max(vn, 0.0f));
                }
            }
        }
        if (!Finite(b.x[i])) b.x[i] = before[i], b.xo[i] = before[i];
        float sp = Len(b.x[i] - b.xo[i]) / dt;
        top_speed = std::max(top_speed, sp);
        sum_speed += sp;
    }
    b.age += dt;
    if (!b.down_set && b.age >= 0.6f) b.down_p = b.x[P], b.down_set = true;
    b.fell = std::max(b.fell, b.start_y - b.x[P].y);
    if (b.fell > 2.0f && !b.fall_told) {
        b.fall_told = true;
        LOGR("ragdoll: %08X fell %.1f m", b.ch, double(b.fell));
        TestEvent("ragdoll_fall");
    }
    // calm: on average still, no part moving much (the limits leave a jitter of a few cm/s at rest)
    b.calm = sum_speed / kP < kSleepSpeed && top_speed < 1.0f ? b.calm + dt : 0;
    // nearly at rest: damped harder, so the limits' small fight with the lengths dies out instead of creeping
    if (sum_speed / kP < 0.3f)
        for (int i = 0; i < kP; i++) b.xo[i] = b.x[i] - (b.x[i] - b.xo[i]) * 0.85f;
    if (b.calm > kSleepAfter) Sleep(b, "settled");
    else if (b.age > kMaxAwakeTime) Sleep(b, "time");
}

// the corpse's own place kept under the body (a fall away from where it died: the game may cull or treat it by there)
void Follow(X86Context& ctx, Body& b) {
    static const bool off = Dev("dev_ragdoll_nofollow");
    if (off) return;
    V feet = GV(b.ch + kCharPos);
    float low = b.x[0].y;
    for (int i = 0; i < kP; i++) low = std::min(low, b.x[i].y);
    V side = b.x[P] - feet;
    side.y = 0;
    if (Len(side) < 1.0f && feet.y - low < 1.2f) return;
    int64_t now = NowUs();
    if (now - b.follow_us < 250000) return;
    b.follow_us = now;
    static uint32_t place = 0;
    if (!place) place = mem::AllocSystem(16, 16);
    float to[4] = {b.x[P].x, low - 0.05f, b.x[P].z, G<float>(b.ch + kCharYaw)};
    std::memcpy(HostPtr(place), to, 16);
    static constexpr hle::Map kMap = hle::Make({hle::esi, hle::ebx});
    hle::Call(ctx, kTeleport, kMap, {b.ch, place});
}

// living characters: a flinch on the bones near each recent hit, about the joint above it
void Turn(uint32_t bones, int from, V p, V axis, float angle) {
    float c = std::cos(angle), s = std::sin(angle);
    for (int i = from; i < kBones; i++) {
        int j = i;
        while (j > from && j >= 0) j = kParents[j];
        if (j != from) continue;
        uint32_t m = bones + uint32_t(i) * 64;
        for (int r = 0; r < 3; r++) SV(m + uint32_t(r) * 16, Rot(GV(m + uint32_t(r) * 16), axis, c, s));
        SV(m + 48, p + Rot(GV(m + 48) - p, axis, c, s));
    }
}

void Flinches(uint32_t ch, uint32_t bones, const Frame& f) {
    auto it = g_flinch.find(ch);
    if (it == g_flinch.end()) return;
    int64_t now = NowUs();
    auto& list = it->second;
    list.erase(std::remove_if(list.begin(), list.end(), [&](const Flinch& k) { return now - k.us > kFlinchMs * 1000; }),
               list.end());
    if (list.empty()) {
        g_flinch.erase(it);
        return;
    }
    for (const Flinch& k : list) {
        float ms = float(now - k.us) / 1000;
        float env = ms < kFlinchRiseMs ? ms / kFlinchRiseMs : 1 - (ms - kFlinchRiseMs) / (kFlinchMs - kFlinchRiseMs);
        env = std::clamp(env, 0.0f, 1.0f);
        env = env * env * (3 - 2 * env);
        V at = f.Model(k.at), dir = Norm(f.ModelDir(k.dir));
        // the nearest joint picks the part: head, chest, belly, an arm, a leg
        int best = 0;
        float bd = 1e9f;
        for (int i = 0; i < kP; i++) {
            if (kPtBone[i] < 0) continue;
            V d = BonePos(bones, kPtBone[i]) - at;
            if (Dot(d, d) < bd) bd = Dot(d, d), best = i;
        }
        int turn = 5;  // the mid spine: the upper body rocks back
        switch (best) {
            case H: case N: turn = 15; break;
            case P: case S: case HR: case HL: turn = 2; break;
            case SR: turn = 19; break;
            case SL: turn = 20; break;
            case ER: case WR: turn = 21; break;
            case EL: case WL: turn = 22; break;
            case KR: case AR: case TR: turn = 3; break;
            case KL: case AL: case TL: turn = 4; break;
            default: break;
        }
        V pivot = BonePos(bones, turn);
        V axis = Norm(Cross(at - pivot, dir));
        if (Len(axis) < 0.5f) continue;
        float angle = std::min(0.55f, k.power * (turn == 2 ? 0.05f : 0.11f)) * env;
        Turn(bones, turn, pivot, axis, angle);
    }
}

// off its balance (user 2026-12-31, onslaught's): the whole body over the feet and the waist further, the way it was
// struck, the arms out and the gun down; back past upright a little, then still. The steps are the game's own walk
// (ons_ai.cpp sends it that way)
struct Stumbled { V way; int64_t us; };
std::unordered_map<uint32_t, Stumbled> g_stumbles;
void Stumbles(uint32_t ch, uint32_t bones, const Frame& f) {
    auto it = g_stumbles.find(ch);
    if (it == g_stumbles.end()) return;
    const float ms = float(NowUs() - it->second.us) / 1000;
    if (ms > kStumbleMs) {
        g_stumbles.erase(it);
        return;
    }
    constexpr float kRise = 140;
    float lean = ms / kRise;
    lean = lean * lean * (3 - 2 * lean);
    // (swinging back, less each time, and nothing left at the end)
    if (ms > kRise) lean = std::exp(-(ms - kRise) / 300) * std::cos((ms - kRise) / 480 * 3.14159f) * std::min(1.0f, (kStumbleMs - ms) / 200);
    const float arms = ms < kRise ? lean : std::exp(-(ms - kRise) / 330) * std::min(1.0f, (kStumbleMs - ms) / 200);
    const V up{0, 1, 0};
    V way = f.ModelDir(it->second.way);
    way.y = 0, way = Norm(way);
    const V axis = Norm(Cross(up, way));
    if (Len(axis) < 0.5f) return;
    Turn(bones, 1, {0, 0, 0}, axis, 0.13f * lean);
    Turn(bones, 2, BonePos(bones, 2), axis, 0.42f * lean);
    Turn(bones, 15, BonePos(bones, 15), axis, -0.22f * lean);
    // the arms: which way it faces from where its hands are, before its chest
    V left = BonePos(bones, 20) - BonePos(bones, 19), fwd = (BonePos(bones, 23) + BonePos(bones, 24) - BonePos(bones, 19) - BonePos(bones, 20)) * 0.5f;
    left.y = 0, left = Norm(left);
    fwd.y = 0, fwd = Norm(fwd - left * Dot(fwd, left));
    if (Len(left) < 0.5f || Len(fwd) < 0.5f) return;
    Turn(bones, 20, BonePos(bones, 20), Norm(Cross(fwd, left)), 0.75f * arms);
    Turn(bones, 19, BonePos(bones, 19), Norm(Cross(fwd, V{0, -1, 0})), 0.5f * arms);
}

void Begin(X86Context& ctx, uint32_t ch) {
    if (Find(ch)) return;
    if (R32(ch + kCharType) == 2) return;
    uint32_t pose = PoseOf(ch);
    if (!pose || !Soldier(pose)) {
        static int told = 0;
        if (told++ < 6) LOGR("ragdoll: %08X not a soldier's skeleton, left to the game", ch);
        return;
    }
    uint32_t bones = R32(pose + kPoseBones);
    Frame f = CharFrame(ch);
    Body b;
    b.ch = ch, b.pose = pose;
    Joints(bones, f, b.x);
    for (int i = 0; i < kP; i++) {
        if (!Finite(b.x[i])) return;
        b.inv[i] = 1.0f / kMass[i];
    }
    // the velocity: the last two compositions (the death comes before this frame's)
    V vel[kP] = {};
    float speed = 0;
    if (auto t = g_tracks.find(ch); t != g_tracks.end() && t->second.n >= 2) {
        Track& tr = t->second;
        int cur = (tr.n - 1) & 1, prev = tr.n & 1;
        float span = float(tr.at[cur] - tr.at[prev]) / 1e6f;
        if (span > 0.004f && span < 0.2f && NowUs() - tr.at[cur] < 200000)
            for (int i = 0; i < kP; i++) {
                vel[i] = (tr.x[cur][i] - tr.x[prev][i]) * (1 / span);
                float l = Len(vel[i]);
                if (!std::isfinite(l)) vel[i] = {0, 0, 0}, l = 0;
                if (l > kMaxStartSpeed) vel[i] = vel[i] * (kMaxStartSpeed / l);
            }
    }
    // the body's own velocity (the torso's) for all, the limbs' swing over it kept to 2 m/s (an animation's blend can
    // throw a hand at 6+)
    V body = (vel[P] + vel[S] + vel[C]) * (1.0f / 3);
    for (int i = 0; i < kP; i++) {
        V rel = vel[i] - body;
        float l = Len(rel);
        if (l > 2.0f) rel = rel * (2.0f / l);
        vel[i] = body + rel;
    }
    speed = Len(body);
    for (int i = 0; i < kP; i++) b.xo[i] = b.x[i] - vel[i] * b.dt;
    // frames and offsets at the death
    for (int i = 0; i < kSegCount; i++) {
        const Seg& s = kSegs[i];
        if (s.parent < 0) {
            b.seg0[i] = TriFrame(b.x, i, nullptr);
        } else {
            b.seg0[i] = b.seg0[s.parent];
            b.dloc[i] = Local(b.seg0[s.parent], Norm(b.x[s.b] - b.x[s.a]));
        }
    }
    for (int i = 0; i < kBones; i++) {
        const M3& s = b.seg0[kBoneSeg[i]];
        uint32_t m = bones + uint32_t(i) * 64;
        for (int r = 0; r < 3; r++) b.lrot[i].r[r] = Local(s, f.WorldDir(GV(m + uint32_t(r) * 16)));
        b.off[i] = Local(s, f.World(GV(m + 48)) - b.x[kSegs[kBoneSeg[i]].a]);
    }
    for (int k = 0; k < 4; k++) {
        const Hinge& h = kHinges[k];
        V u = Norm(b.x[h.mid] - b.x[h.root]), fw = Norm(b.x[h.end] - b.x[h.mid]);
        V perp = fw - u * Dot(fw, u);
        V way;
        if (Len(perp) > 0.15f) way = Norm(perp);
        else way = k < 2 ? b.seg0[1].r[2] : b.seg0[0].r[2] * -1.0f;  // elbows forward, knees back
        b.bend[k] = Local(b.seg0[h.seg], way);
    }
    for (int i = 0; i < kConCount; i++) {
        const Con& c = kCons[i];
        float l = Len(b.x[c.b] - b.x[c.a]);
        if (c.lo == kMin) b.lo[i] = std::min(l, c.hi), b.hi[i] = 1e9f;
        else b.lo[i] = l * c.lo, b.hi[i] = l * c.hi;
    }
    // dev_ragdoll_lift: the body starts 3 m up (a fall, to test the ground rays and the corpse following it down)
    static const bool lift = Dev("dev_ragdoll_lift");
    if (lift)
        for (int i = 0; i < kP; i++) b.x[i] = b.x[i] + V{0, 3, 0}, b.xo[i] = b.xo[i] + V{0, 3, 0};
    b.start_y = b.x[P].y;
    b.start_p = b.x[P];
    b.started = NowUs();
    // the killing hit, a blast
    const char* how = "no hit";
    float power = 0;
    if (auto h = g_hits.find(ch); h != g_hits.end() && NowUs() - h->second.us < (h->second.waits ? kWaits : 150000)) {
        const HitNote& n = h->second;
        V at = n.point ? n.at : b.x[C];
        power = n.power;
        const char* where = DeathImpulse(b, at, n.dir, n.power, n.shotgun);
        how = n.point ? where : "death's way";
    }
    if (auto bl = g_blasts.find(ch); bl != g_blasts.end() && NowUs() - bl->second.us < 150000) {
        BlastImpulse(b, bl->second.at, 1.0f);
        how = "blast";
        // (its push, m/s, as BlastImpulse gives it: the log said 0)
        power = kBlastThrow * std::clamp(1.0f - Len(b.x[S] - bl->second.at) / 8.0f, 0.15f, 1.0f);
        TestEvent("ragdoll_blast");
    }
    // room: the oldest let go, the oldest awake put to sleep
    if (int(g_bodies.size()) >= kMaxRagdolls) {
        LOGR("ragdoll: %08X let go to the game (the oldest of %d)", g_bodies.front().ch, int(g_bodies.size()));
        g_bodies.erase(g_bodies.begin());
    }
    int awake = 0;
    for (Body& o : g_bodies) awake += o.awake;
    for (Body& o : g_bodies)
        if (awake >= kMaxAwake && o.awake) Sleep(o, "room"), awake--;
    g_bodies.push_back(b);
    g_stats.started++;
    LOGR("ragdoll: start %08X (%s, power %.1f), its body moving %.1f m/s, %d bodies", ch, how, double(power), double(speed),
         int(g_bodies.size()));
    TestEvent("ragdoll_start");
    FindWalls(ctx, g_bodies.back(), GV(ch + kCharPos));
    Write(g_bodies.back());
}

}  // namespace

bool Enabled() {
    static const bool off = Dev("dev_ragdoll_off");
    // the test build: its own package (app/build.gradle -Pragdoll), its files folder named so
    static const bool build = app::ExeDir().string().find("blackquest.ragdoll") != std::string::npos;
    // (the option read each time: VR settings' RAGDOLL DEATHS takes at once, the next death)
    const bool on = !off && (build || game::Opt().ragdoll);
    static int was = -1;
    if (int(on) != was) was = on, LOGR("ragdoll: %s (%s)", on ? "on" : "off", build ? "the test build" : "the option");
    return on;
}

void Composed(uint32_t ch, uint32_t pose) {
    if (!Enabled() || R32(ch + kCharType) == 2) return;
    if (Body* b = Find(ch)) {
        if (b->pose == pose) Write(*b);
        return;
    }
    if (R32(ch + kCharState) != 0 || !Soldier(pose)) return;
    uint32_t bones = R32(pose + kPoseBones);
    Frame f = CharFrame(ch);
    if (g_flinch.count(ch)) Flinches(ch, bones, f);
    if (g_stumbles.count(ch)) Stumbles(ch, bones, f);
    Track& t = g_tracks[ch];
    int64_t now = NowUs();
    int slot = t.n & 1;
    if (t.n && now - t.at[(t.n - 1) & 1] < 3000) slot = (t.n - 1) & 1;  // twice in a frame: the later
    else t.n++;
    Joints(bones, f, t.x[slot]);
    t.at[slot] = now;
}

bool DevShielded(uint32_t victim, uint32_t attacker);  // below: dev_ragdoll_test's target, hit by another

// the player's last bullet (Shot): its line against the victim's joints says where it struck, where the hit record's
// point is coarse (a head shot's read 1.44 m up, at the chest: user 2026-12-09, the shoulders read as the head)
struct ShotLine { V o, d; int64_t us = 0; };
ShotLine g_last_shot;
bool StruckAt(uint32_t victim, V& at) {
    if (NowUs() - g_last_shot.us > 100000) return false;
    auto it = g_tracks.find(victim);
    if (it == g_tracks.end() || !it->second.n) return false;
    const Track& tr = it->second;
    const V* x = tr.x[(tr.n - 1) & 1];  // (the latest composition)
    float best = 0.35f;  // (no joint within 35 cm of the line: not this body's)
    bool found = false;
    for (int i = 0; i < kP; i++) {
        V rel = x[i] - g_last_shot.o;
        float t = Dot(rel, g_last_shot.d);
        if (t < 0) continue;
        float off = Len(rel - g_last_shot.d * t) - kRadius[i];
        if (off < best) best = off, at = x[i], found = true;
    }
    return found;
}

void Hit(X86Context& ctx, bool waits) {
    if (!Enabled()) return;
    uint32_t victim = ctx.ecx;
    if (!victim || R32(victim + kCharType) == 2) return;
    uint32_t rec = R32(ctx.esp + 4), dirp = R32(ctx.esp + 8), attacker = R32(ctx.esp + 0x18);
    if (DevShielded(victim, attacker)) {
        G<float>(ctx.esp + 0xC) = 0;  // (the allies killed the test's targets before its gun did)
        return;
    }
    float dmg = G<float>(ctx.esp + 0xC);
    V dir = dirp ? Norm(GV(dirp)) : V{0, 0, 0};
    V at = rec ? GV(rec) : V{0, 0, 0};
    V feet = GV(victim + kCharPos);
    bool point = rec && Finite(at) && Len(at - feet) < 3.0f;
    if (!Finite(dir) || Len(dir) < 0.5f) {
        if (!point || !attacker) return;
        dir = Norm(at - GV(attacker + kCharPos) - V{0, 1.2f, 0});
    }
    if (!point) at = feet + V{0, 1.3f, 0};
    if (attacker && attacker == Player() && StruckAt(victim, at)) point = true;
    // a player's gun: the one in hand, or a partner's by its bullet's type (its attacker is the partner's body here:
    // taken for a soldier's rifle, a guest's shotgun threw nobody back on the host's copy)
    const std::string gun = !attacker ? std::string() : attacker == Player() ? weapons::HeldCode()
                            : coop::npcs::BodyOf(attacker) >= 0 ? weapons::TypeCode(R32(ctx.esp + 0x14) & 0xFF) : std::string();
    float power = !gun.empty() ? Power(gun) : std::clamp(std::isfinite(dmg) ? dmg / 40.0f : 2.0f, 0.8f, 3.0f);
    int64_t now = NowUs();
    g_hits[victim] = {at, dir, power, now, point};
    g_hits[victim].shotgun = gun == "SHG" || gun == "SH5" || gun == "RM1" || gun == "RM5";
    g_hits[victim].waits = waits;
    static int told = 0;
    if (told++ < 8)
        LOGR("ragdoll: hit %08X at %.2f %.2f %.2f (%s, %.2f m from its feet), way %.2f %.2f %.2f, damage %.1f, power %.1f",
             victim, double(at.x), double(at.y), double(at.z), point ? "the record's" : "made", double(Len(at - feet)),
             double(dir.x), double(dir.y), double(dir.z), double(dmg), double(power));
    if (Body* b = Find(victim)) {
        Impulse(*b, at, dir, power, 0.25f);
        return;
    }
    if (R32(victim + kCharState) == 0) {
        auto& list = g_flinch[victim];
        if (list.size() >= 3) list.erase(list.begin());
        list.push_back({at, dir, power, now});
        g_stats.flinches++;
        TestEvent("ragdoll_flinch");
    }
}

void Death(uint32_t ch, uint32_t dirp, float dmg) {
    if (!Enabled() || !ch) return;
    auto h = g_hits.find(ch);
    if (h != g_hits.end() && NowUs() - h->second.us < (h->second.waits ? kWaits : 150000)) return;  // TakeDamage's own, with its point
    V dir = dirp ? Norm(GV(dirp)) : V{0, 0, 0};
    if (!Finite(dir) || Len(dir) < 0.5f) return;
    g_hits[ch] = {GV(ch + kCharPos) + V{0, 1.3f, 0}, dir, std::clamp(std::isfinite(dmg) ? dmg / 40.0f : 2.0f, 1.0f, 3.0f),
                  NowUs(), false};
}

void Start(X86Context& ctx, uint32_t ch) {
    if (!Enabled() || !ch) return;
    Begin(ctx, ch);
}

void Release(uint32_t ch) {
    if (!Enabled()) return;
    for (size_t i = 0; i < g_bodies.size(); i++)
        if (g_bodies[i].ch == ch) {
            LOGR("ragdoll: %08X let go by the game", ch);
            g_bodies.erase(g_bodies.begin() + long(i));
            break;
        }
    g_tracks.erase(ch);
    g_flinch.erase(ch);
    g_stumbles.erase(ch);
}

void Stumble(uint32_t ch, const float way[3]) {
    const V w{way[0], 0, way[2]};
    if (!Enabled() || !ch || !Finite(w) || Len(w) < 0.01f) return;
    g_stumbles[ch] = {Norm(w), NowUs()};
}

bool LastHit(uint32_t ch, float way[3], float& up) {
    const int64_t now = NowUs();
    V w{0, 0, 0};
    int64_t at = now - 400000;
    if (auto h = g_hits.find(ch); h != g_hits.end() && h->second.us > at) w = h->second.dir, at = h->second.us, up = h->second.at.y - GV(ch + kCharPos).y;
    if (auto b = g_blasts.find(ch); b != g_blasts.end() && b->second.us > at) w = GV(ch + kCharPos) - b->second.at, up = 1;
    w.y = 0, w = Norm(w);
    way[0] = w.x, way[1] = 0, way[2] = w.z;
    return Len(w) > 0.5f;
}

void Blast(uint32_t ch, uint32_t centre, float dmg) {
    if (!Enabled() || !ch || !centre) return;
    V c = GV(centre);
    if (!Finite(c)) return;
    if (Body* b = Find(ch)) {
        BlastImpulse(*b, c, 1.0f);
        TestEvent("ragdoll_blast");
        return;
    }
    g_blasts[ch] = {c, dmg, NowUs()};
}

void Shot(X86Context& ctx) {
    if (!Enabled()) return;
    V o = GV(ctx.ecx), d = Norm(GV(R32(ctx.esp + 8)));
    float range = G<float>(ctx.esp + 0xC);
    if (!Finite(o) || Len(d) < 0.5f || !(range > 0)) return;
    g_last_shot = {o, d, NowUs()};
    if (g_bodies.empty()) return;
    range = std::min(range, 200.0f);
    Body* best = nullptr;
    float best_t = range;
    for (Body& b : g_bodies)
        for (int i = 0; i < kP; i++) {
            V rel = b.x[i] - o;
            float t = Dot(rel, d);
            if (t < 0 || t > best_t) continue;
            V off = rel - d * t;
            float r = kRadius[i] + 0.04f;
            if (Dot(off, off) <= r * r) best = &b, best_t = t;
        }
    if (!best) return;
    // nothing of the world in between
    if (best_t > 0.3f && Ray(ctx, o, o + d * (best_t - 0.15f), 0).hit) return;
    float power = Power(weapons::HeldCode());
    Impulse(*best, o + d * best_t, d, power, 0.22f);
    static int told = 0;
    if (told++ < 8) LOGR("ragdoll: a shot into the body %08X at %.1f m, power %.1f", best->ch, double(best_t), double(power));
    TestEvent("ragdoll_corpse_shot");
}

// dev_ragdoll_test (the shoot-each-gun test, user 2026-12-09): the nearest living enemy kept kTestAhead in front of
// the player, every shot, launched round and thrown grenade aimed at it (DevTarget), the trigger pulled (DevFire);
// once it's down, 3 s to watch it, then dev_give's next gun (DevGiveNext) and the next enemy (the nearest, or the
// dead one made again by its spawner). After the list's guns, hand grenades. A magazine gun's clip kept from running dry
namespace {
constexpr float kTestAhead = 4.5f;
struct Test {
    uint32_t target = 0, last = 0;
    uint64_t last_name = 0;  // (a dead one's name is cleared: kept from when it lived, for its spawner)
    int64_t down_us = 0, next_throw = 0;
    int kills = 0, guns = -1;
    std::string gave_from;  // the gun held when the next was asked for: not fired till it's changed (or 4 s)
    int with_gun = 0;       // kills with this gun: the aims go round the parts (the head, each shoulder, a leg)
    int64_t gave_us = 0;
    bool grenades = false;
    V aim{};
    std::atomic<bool> aim_ok{false};
};
Test g_test;
bool DevTest() {
    static const bool on = Dev("dev_ragdoll_test");
    return on && Enabled();
}
int DevGuns() {  // dev_give_<CODE> files
    int n = 0;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(app::ExeDir(), ec))
        if (e.path().filename().string().rfind("dev_give_", 0) == 0) n++;
    return n;
}
// any living enemy, the nearest, however far (the level's are spread out; Nearest stops at 40 m)
uint32_t AnyEnemy(uint32_t me) {
    uint32_t pool = R32(kPool), best = 0;
    float bd = 1e9f;
    for (int i = 0; pool && i < kChars; i++) {
        uint32_t ch = pool + kPoolChars + uint32_t(i) * kCharSize;
        if (R32(ch + kCharState) != 0 || R32(ch + kCharType) == 2 || R32(ch + kCharTeam) == 0) continue;
        if (!(R32(ch + 8) | R32(ch + 12)) || !R32(ch + kCharControl) || !(G<float>(ch + kCharHealth) > 0)) continue;
        float d = Len(GV(ch + kCharPos) - GV(me + kCharPos));
        if (d < bd) bd = d, best = ch;
    }
    return best;
}
void TestStep(X86Context& ctx, uint32_t me) {
    Test& t = g_test;
    if (t.guns < 0) {
        t.guns = DevGuns(), LOGR("dev_ragdoll_test: %d guns, then hand grenades", t.guns);
        if (!t.guns) t.grenades = true;  // (no dev_give list: hand grenades from the start)
    }
    const int64_t now = NowUs();
    if (t.target && (R32(t.target + kCharState) != 0 || !(G<float>(t.target + kCharHealth) > 0))) {
        if (!t.down_us) {
            t.down_us = now, t.kills++, t.aim_ok = false;
            LOGR("dev_ragdoll_test: kill %d, %08X by %s", t.kills, t.target,
                 t.grenades ? "a hand grenade" : weapons::HeldCode().c_str());
        }
        if (now - t.down_us < 3000000) return;  // its death watched
        t.last = t.target, t.target = 0, t.down_us = 0;
        // (a shotgun's two kills, the rest four: the head, each shoulder, a leg)
        const std::string held = weapons::HeldCode();
        const bool shotgun = held == "SHG" || held == "SH5" || held == "RM1" || held == "RM5";
        if (!t.grenades && ++t.with_gun < (shotgun ? 2 : 4)) {
        } else if (!t.grenades && DevGiveDone()) {
            t.grenades = true, LOGR("dev_ragdoll_test: the guns done, hand grenades");
        } else if (!t.grenades) {
            DevGiveNext(), t.gave_from = held, t.gave_us = now, t.with_gun = 0;
        }
    }
    if (!t.target) {
        t.target = AnyEnemy(me);
        static int64_t tried = 0;
        if (!t.target && t.last_name && now - tried > 2000000) {
            tried = now;
            const bool made = coop::npcs::DevRespawn(ctx, t.last_name);
            t.target = AnyEnemy(me);
            LOGR("dev_ragdoll_test: none alive, %016llX's spawner %s", (unsigned long long)t.last_name,
                 made ? "made it again" : "made none");
        }
        if (!t.target) return;
        t.last_name = (uint64_t(R32(t.target + 12)) << 32) | R32(t.target + 8);
        LOGR("dev_ragdoll_test: next %08X, %s", t.target, t.grenades ? "a hand grenade" : weapons::HeldCode().c_str());
    }
    // kept ahead, facing the player (as dev_ragdoll_pin)
    V eye = GV(me + 0xD0 + 48), fwd = GV(me + 0xD0 + 32);
    fwd.y = 0;
    fwd = Norm(fwd);
    if (Len(fwd) > 0.5f) {
        static uint32_t place = 0;
        if (!place) place = mem::AllocSystem(16, 16);
        // (a little left of the middle: the dev hands' gun hid the falls in the recordings)
        constexpr float kTestLeft = 0.0f;  // (1.4 put them behind a table)
        float to[4] = {eye.x + fwd.x * kTestAhead + fwd.z * kTestLeft, G<float>(me + kCharPos + 4),
                       eye.z + fwd.z * kTestAhead - fwd.x * kTestLeft, std::atan2(-fwd.x, -fwd.z) * 57.2957795f};
        std::memcpy(HostPtr(place), to, 16);
        static constexpr hle::Map kMap = hle::Make({hle::esi, hle::ebx});
        hle::Call(ctx, kTeleport, kMap, {t.target, place});
    }
    const std::string code = weapons::HeldCode();
    {
        // (only the list's guns fire: the level's own pistol took the first kill before dev_give's first came)
        static const std::vector<std::string> listed = [] {
            std::vector<std::string> v;
            std::error_code ec;
            for (const auto& e : std::filesystem::directory_iterator(app::ExeDir(), ec))
                if (std::string n = e.path().filename().string(); n.rfind("dev_give_", 0) == 0) v.push_back(n.substr(9));
            return v;
        }();
        if (!listed.empty() && std::find(listed.begin(), listed.end(), code) == listed.end()) return void(t.aim_ok = false);
    }
    if (!t.gave_from.empty()) {
        if (code == t.gave_from && now - t.gave_us < 4000000) return void(t.aim_ok = false);
        LOGR("dev_ragdoll_test: %s in hand, %s", code.c_str(), code == t.gave_from ? "no change in 4 s" : "changed");
        t.gave_from.clear();
    }
    const bool boom = t.grenades || code == "RPG" || code == "GRL";
    t.aim = GV(t.target + kCharPos) + V{0, boom ? 0.4f : 1.25f, 0};
    if (uint32_t pose = PoseOf(t.target); !boom && pose && Soldier(pose)) {
        // the part this kill is for, where its bones have it (the shotguns: the chest)
        V j[kP];
        Joints(R32(pose + kPoseBones), CharFrame(t.target), j);
        const bool shotgun = code == "SHG" || code == "SH5" || code == "RM1" || code == "RM5";
        static const Pt kAims[4] = {H, SR, SL, KR};
        const Pt part = shotgun ? C : kAims[t.with_gun % 4];
        t.aim = part == SR || part == SL ? j[part] * 0.75f + j[part == SR ? ER : EL] * 0.25f : j[part];
        static uint32_t told_for = 0;
        if (told_for != t.target)
            told_for = t.target, LOGR("dev_ragdoll_test: %08X aimed at its %s", t.target,
                                      part == H ? "head" : part == SR ? "right shoulder" : part == SL ? "left shoulder"
                                                         : part == KR ? "right knee" : "chest");
    }
    t.aim_ok = true;
    // a magazine gun's clip topped up when nearly out (the launchers' and shotguns' rounds: dev_shells)
    if (uint32_t w = R32(me + kCharWeapon), ammo = w ? R32(w + 0xF4) : 0; ammo && !boom) {
        const uint32_t kind = R32(ammo + 8);
        const uint16_t size = kind ? G<uint16_t>(kind + 0x60) : 0;
        if (size > 2 && size < 300 && G<uint16_t>(ammo + 0x18) <= 2) {
            G<uint16_t>(ammo + 0x18) = size;
            if (R32(ammo + 0x14) < size) W32(ammo + 0x14, size);
        }
    }
    if (t.grenades && now > t.next_throw) {
        t.next_throw = now + 4000000;
        if (!G<uint16_t>(me + 0x286)) G<uint16_t>(me + 0x286) = 3;  // (the first level gives none)
        game::VrRequestThrow(1);
    }
}
}  // namespace

bool DevShielded(uint32_t victim, uint32_t attacker) {
    return DevTest() && victim && victim == g_test.target && attacker != Player();
}
bool DevTarget(float* at) {
    if (!DevTest() || !g_test.aim_ok) return false;
    at[0] = g_test.aim.x, at[1] = g_test.aim.y, at[2] = g_test.aim.z;
    return true;
}
bool DevFire() { return DevTest() && g_test.aim_ok && !g_test.grenades; }
bool DevThrowFrom(float* at) {
    // (the dev hands have no place in the world for a throw: from in front of the eyes)
    uint32_t me = Player();
    if (!DevTest() || !me) return false;
    V p = GV(me + 0xD0 + 48) + GV(me + 0xD0 + 32) * 0.4f - V{0, 0.25f, 0};
    at[0] = p.x, at[1] = p.y, at[2] = p.z;
    return true;
}

// dev_ragdoll_wall: the nearest enemy killed, then its body set back up against the walls round it again and again
// (turned, 5 to 45 cm off, shot into them as hard as each gun does), each setup once without Walls and once with;
// a line for each pair and the sums: frames with the trunk in the wall, how deep, the quickest move in a frame
namespace {
struct WallTest {
    uint32_t ch = 0;
    Body base;
    std::vector<Wall> walls;
    float floor = 0;
    int trial = -1, frames = 0, in = 0, sunk = 0;
    float deep = 0, jump = 0, settle = 0;
    V last{}, p{}, n{};
    int64_t next = 0;
    struct { int trials, frames, in, sunk, awake; float deep, jump, settle; } sum[2] = {};
};
WallTest g_wall;
void WallStep(X86Context& ctx, uint32_t me) {
    WallTest& w = g_wall;
    const int64_t now = NowUs();
    if (!w.ch) {
        if (now < w.next) return;
        w.next = now + 500000;
        const uint32_t ch = AnyEnemy(me);
        if (!ch) return;
        const V c = GV(ch + kCharPos);
        w.walls.clear();
        for (int i = 0; i < 24; i++) {
            const float a = 0.2618f * float(i);
            const V d{std::sin(a), 0, std::cos(a)};
            const RayHit h = Ray(ctx, c + V{0, 1.2f, 0}, c + V{0, 1.2f, 0} + d * 12, 0);
            if (!h.hit || std::fabs(h.n.y) > 0.2f) continue;
            const V n = Norm(V{h.n.x, 0, h.n.z}), stand = h.p + n * 0.5f;
            bool flat = true;
            for (float up : {0.3f, 0.8f, 1.7f})
                for (float side : {-0.8f, 0.0f, 0.8f}) {
                    const V o = V{h.p.x, c.y + up, h.p.z} + n * 0.6f + V{n.z, 0, -n.x} * side;
                    const RayHit l = Ray(ctx, o, o - n * 1.2f, 0);
                    flat &= l.hit && std::fabs(Dot(l.p - h.p, n)) < 0.05f;
                }
            const RayHit g = Ray(ctx, stand, stand - V{0, 2, 0}, 0);
            if (flat && g.hit && std::fabs(g.p.y - c.y) < 0.3f) w.walls.push_back({h.p, n, g.p.y - c.y, true});
        }
        if (w.walls.empty()) return;
        const float d4[4] = {0, 0, 1, 0};
        if (!coop::world::DevKill(ctx, ch, d4)) return;
        Body* b = Find(ch);
        if (!b) return;
        w.ch = ch, w.base = *b, w.floor = GV(ch + kCharPos).y, w.trial = -1, w.next = now;
        LOGR("dev_ragdoll_wall: %08X, %zu walls", ch, w.walls.size());
    }
    Body* b = Find(w.ch);
    if (!b) return void(w.ch = 0);
    if (now < w.next) return;
    for (int step = 0; w.trial >= 0 && step < 72 * 4 && b->awake; step++) {  // (a whole death at once)
        int in = 0;
        float mid = 0;
        for (int i : {P, S, C}) { const float d = Dot(b->x[i] - w.p, w.n); in += d < 0, mid += d / 3; w.deep = std::max(w.deep, -d); }
        w.frames++, w.in += in > 0, w.sunk += mid < 0.02f;
        const V c = (b->x[P] + b->x[C]) * 0.5f;
        if (w.frames > 1) w.jump = std::max(w.jump, Len(c - w.last));
        w.last = c, w.settle = b->age;
        Step(ctx, *b, 1.0f / 72, kRayBudget);
    }
    if (w.trial >= 0) {
        auto& t = w.sum[w.trial & 1];
        t.trials++, t.frames += w.frames, t.in += w.in, t.sunk += w.sunk, t.awake += b->awake, t.deep = std::max(t.deep, w.deep), t.jump = std::max(t.jump, w.jump), t.settle += w.settle;
        if (w.sunk || b->awake || w.jump > 0.3f) LOGR("dev_ragdoll_wall: %d %s: in the wall %d of %d frames, gone %d, %.2f m deep, %.3f m in a frame, still after %.1f s%s", w.trial / 2,
             w.trial & 1 ? "with" : "without", w.in, w.frames, w.sunk, double(w.deep), double(w.jump), double(w.settle), b->awake ? " (not yet)" : "");
        if (w.trial % 100 == 99)
            for (int k = 0; k < 2; k++)
                LOGR("dev_ragdoll_wall: SUM %s: %d deaths, in the wall %d of %d frames, gone %d, %.2f m deep at most, %.3f m in a frame at most, %.1f s to rest, %d not",
                     k ? "with" : "without", w.sum[k].trials, w.sum[k].in, w.sum[k].frames, w.sum[k].sunk, double(w.sum[k].deep), double(w.sum[k].jump),
                     double(w.sum[k].settle / float(w.sum[k].trials)), w.sum[k].awake);
    }
    const int t = ++w.trial, k = t / 2;
    w.next = now + 60000, w.frames = w.in = w.sunk = 0, w.deep = w.jump = w.settle = 0;
    const Wall& wall = w.walls[size_t(k) % w.walls.size()];
    w.p = wall.p, w.n = wall.n;
    const float gap = 0.05f + 0.1f * float(k * 7 % 5), yaw = 0.9f * float(k), cs = std::cos(yaw), sn = std::sin(yaw);
    const V to = V{wall.p.x, w.floor + wall.give, wall.p.z} + wall.n * std::max(gap, 0.05f), up{0, 1, 0};
    const V from{w.base.x[P].x, w.floor, w.base.x[P].z};
    *b = w.base;
    b->no_walls = !(t & 1);
    for (V* v : {b->x, b->xo})
        for (int i = 0; i < kP; i++) v[i] = to + Rot(v[i] - from, up, cs, sn);
    for (int i = 0; i < kP; i++) b->xo[i] = b->x[i];
    // (no part past the wall to begin with by more than a wall lets a living one: its trunk's half width)
    for (M3& m : b->seg0) for (V& r : m.r) r = Rot(r, up, cs, sn);
    b->start_y = b->x[P].y, b->start_p = b->x[P], b->started = now;
    static constexpr float kPowers[] = {1.6f, 1.8f, 2.4f, 1.8f, 3.0f, 4.5f};
    const V aim[] = {b->x[C], b->x[SR], b->x[H], b->x[S], b->x[SL], b->x[KR]};
    DeathImpulse(*b, aim[k % 6], Norm(wall.n * -1.0f + V{wall.n.z, 0, -wall.n.x} * (0.3f * float(k % 3 - 1))), kPowers[k * 5 % 6], false);
    FindWalls(ctx, *b, {to.x + wall.n.x * 0.3f, 0, to.z + wall.n.z * 0.3f});
}
}  // namespace

void Tick(X86Context& ctx, float dt) {
    if (!Enabled()) return;
    uint32_t world = R32(layout::kWorld);
    int8_t level = world ? G<int8_t>(world + 0x5AEC) : -1;
    if (world != g_world || level != g_level) {
        if (!g_bodies.empty()) LOGR("ragdoll: the level changed, %d bodies dropped", int(g_bodies.size()));
        g_bodies.clear(), g_tracks.clear(), g_hits.clear(), g_blasts.clear(), g_flinch.clear();
        g_world = world, g_level = level;
    }
    if (!world) return;
    int64_t t0 = NowUs();
    g_frame_rays = 0;
    // dev_ragdoll_kill (every 6 s) or dev_ragdoll_kill_<s>: the nearest living enemy killed from the player's side
    static const int kill_every = [] {
        if (Dev("dev_ragdoll_kill")) return 6;
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator(app::ExeDir(), ec)) {
            std::string n = e.path().filename().string();
            if (n.rfind("dev_ragdoll_kill_", 0) == 0) return std::max(1, std::atoi(n.c_str() + 17));
        }
        return 0;
    }();
    uint32_t me = Player();
    // dev_ragdoll_pin: the one to be killed kept 2.5 m ahead of the player's eye for the last 1.5 s, facing it (as
    // dev_allyarms pins an ally), so a headset on the desk sees the fall
    static const bool pin = Dev("dev_ragdoll_pin");
    static uint32_t pinned = 0;
    if (kill_every && pin && R32(me + kCharControl) && g_next_kill - t0 < 1500000) {
        if (!pinned || R32(pinned + kCharState) != 0) pinned = Nearest(me);
        if (pinned) {
            V eye = GV(me + 0xD0 + 48), fwd = GV(me + 0xD0 + 32);
            fwd.y = 0;
            fwd = Norm(fwd);
            if (Len(fwd) > 0.5f) {
                static uint32_t place = 0;
                if (!place) place = mem::AllocSystem(16, 16);
                float to[4] = {eye.x + fwd.x * 2.5f, G<float>(me + kCharPos + 4), eye.z + fwd.z * 2.5f,
                               std::atan2(-fwd.x, -fwd.z) * 57.2957795f};
                std::memcpy(HostPtr(place), to, 16);
                static constexpr hle::Map kMap = hle::Make({hle::esi, hle::ebx});
                hle::Call(ctx, kTeleport, kMap, {pinned, place});
            }
        }
    }
    if (kill_every && t0 > g_next_kill && R32(me + kCharControl)) {
        g_next_kill = t0 + int64_t(kill_every) * 1000000;
        uint32_t best = pin && pinned && R32(pinned + kCharState) == 0 ? pinned : Nearest(me);
        pinned = 0;
        V eye = GV(me + kCharPos) + V{0, 1.6f, 0};
        float bd = best ? Len(GV(best + kCharPos) - eye) : 0;
        if (best) {
            V chest = GV(best + kCharPos) + V{0, 1.3f, 0};
            V dir = Norm(chest - eye);
            g_hits[best] = {chest, dir, Power(weapons::HeldCode()), NowUs(), true};
            float d4[4] = {dir.x, dir.y, dir.z, 0};
            bool ok = coop::world::DevKill(ctx, best, d4);
            LOGR("dev_ragdoll_kill: %08X at %.1f m %s", best, double(bd), ok ? "killed" : "not killed (its controller)");
        }
    }
    if (DevTest() && R32(me + kCharControl)) TestStep(ctx, me);
    static const bool wall_test = Dev("dev_ragdoll_wall");
    if (wall_test && R32(me + kCharControl)) WallStep(ctx, me);
    // the bodies: gone ones dropped, the awake stepped, all written
    for (size_t i = 0; i < g_bodies.size();) {
        Body& b = g_bodies[i];
        uint32_t st = R32(b.ch + kCharState);
        if ((st != 1 && st != 2) || PoseOf(b.ch) != b.pose || !Soldier(b.pose)) {
            LOGR("ragdoll: %08X dropped (state %u)", b.ch, st);
            g_bodies.erase(g_bodies.begin() + long(i));
            continue;
        }
        i++;
    }
    dt = std::isfinite(dt) ? std::clamp(dt, 0.0f, 0.05f) : 0.0f;
    int awake = 0;
    for (Body& b : g_bodies) awake += b.awake;
    int quota = awake ? std::max(1, kRayBudget / awake) : 0;
    for (Body& b : g_bodies) {
        if (b.awake && dt > 0) {
            int sub = dt > 1.0f / 50 ? 2 : 1;
            for (int k = 0; k < sub; k++) Step(ctx, b, dt / float(sub), k == sub - 1 ? quota : 0);
            g_stats.steps += sub;
            Follow(ctx, b);
        }
        Write(b);
    }
    // old notes
    if (g_stats.frames % 120 == 0) {
        for (auto it = g_tracks.begin(); it != g_tracks.end();)
            it = t0 - it->second.at[(it->second.n - 1) & 1] > 2000000 ? g_tracks.erase(it) : std::next(it);
        for (auto it = g_hits.begin(); it != g_hits.end();) it = t0 - it->second.us > 1000000 ? g_hits.erase(it) : std::next(it);
        for (auto it = g_blasts.begin(); it != g_blasts.end();) it = t0 - it->second.us > 1000000 ? g_blasts.erase(it) : std::next(it);
    }
    int64_t us = NowUs() - t0;
    g_stats.frames++;
    g_stats.us += us;
    g_stats.max_us = std::max(g_stats.max_us, us);
    g_stats.max_awake = std::max(g_stats.max_awake, awake);
    g_stats.rays += g_frame_rays;
    if (t0 > g_next_log) {
        if (g_next_log && (g_stats.started || g_stats.max_awake || g_stats.flinches))
            LOGR("ragdoll: 5 s: %d frames, %d bodies (%d awake at most), %d started, %d slept, %d flinches; the tick avg "
                 "%lld us, max %lld us; %d rays (%.1f a frame, %lld us each)",
                 g_stats.frames, int(g_bodies.size()), g_stats.max_awake, g_stats.started, g_stats.slept, g_stats.flinches,
                 (long long)(g_stats.us / std::max(1, g_stats.frames)), (long long)g_stats.max_us, g_stats.rays,
                 double(g_stats.rays) / std::max(1, g_stats.frames), (long long)(g_ray_us / std::max(1, g_stats.rays)));
        g_stats = {};
        g_ray_us = 0;
        g_next_log = t0 + 5000000;
    }
    static const bool body_log = Dev("dev_ragdoll_log");
    if (body_log && t0 > g_next_body_log) {
        g_next_body_log = t0 + 2000000;
        for (Body& b : g_bodies) {
            int grounded = 0;
            for (int i = 0; i < kP; i++) grounded += b.g[i].ok;
            V v = (b.x[P] - b.xo[P]) * (1 / b.dt);
            LOGR("dev_ragdoll_log: %08X %s %.1f s, pelvis %.2f %.2f %.2f moving %.2f, head %.2f, fell %.2f, ground under "
                 "%d/%d, %d rays",
                 b.ch, b.awake ? "awake" : "asleep", double(b.age), double(b.x[P].x), double(b.x[P].y), double(b.x[P].z),
                 double(Len(v)), double(b.x[H].y), double(b.fell), grounded, int(kP), b.rays);
        }
    }
}

}  // namespace ragdoll
