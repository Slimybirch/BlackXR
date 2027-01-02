// posing an ally's arms (for the co-op partner's body following the partner's real hands; user 2026-12-04).
// how a character's bones are made (NOTES 2026-12-04, "an ally's bones"): the animation update 0x1801B0 (eax the
// controller [char+0x328], whose [+0] is the character) evaluates the blend tree with 0x92190 -> 0x91EB0, which flips
// the pose's double buffer ([pose+0x50] = [pose+0x54] or [pose+0x54] + count*64; pose = [ctl+0x54]) and composes the
// hierarchy in 0x97410(pose, locals): 4x4 row-vector matrices, model space (bone 0 the scale [pose+0x60]),
// bone = local x parent. the gun and the other locators (0x16DA0) are placed from those bones after that, in the same
// update, and the draw uses them as they are. so a wrapper of 0x97410 that knows whose pose it is (from 0x1801B0's)
// can overwrite bones once per evaluation, before anything reads them.
// dev_allyarms (the app's files folder), the proof, on every ally: "raise" the right arm straight up, "bend" the right
// forearm 90 degrees more at the elbow, anything else (or empty) the right arm up and the left forearm bent (to tell
// the sides apart in a screenshot). logs each character's skeleton once
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_set>

#include "app/app.h"
#include "core/log.h"
#include "game/coop.h"
#include "game/coop_npcs.h"
#include "game/ragdoll.h"
#include "xr.h"
#include "xdk/hle.h"

using namespace kernel;

namespace {

constexpr uint32_t kCharType = 0xC4;   // 2 the player
constexpr uint32_t kCharTeam = 0x39C;  // 0 the player's side
constexpr uint32_t kCharAnim = 0x328;
constexpr uint32_t kAnimPose = 0x54;
constexpr uint32_t kPoseBones = 0x50;  // the buffer just made (double buffered from [pose+0x54])
constexpr uint32_t kPoseModel = 0x04;  // its [+0x1C] the skeletons, 16 bytes each, by the short [pose+8]
// a skeleton: count +0, entries +4 (8 bytes a bone: parent int, flags byte)

// the soldiers' skeleton as the pose holds it (25 bones; parents -1 0 1 1 1 2 3 4 5 6 7 8 9 10 11 14 14 14 15 16 17 19
// 20 21 22, the same for allies and enemies in mission 1): not the order of the names in StLevel.bin but parents first,
// a level at a time. named from the bind-ish positions logged (model space: +y up, +z forward, +x the left): the
// right hand is the one on the grip, the left reaches 0.3 m further forward to the fore-end, the left leg forward.
// 11 is a fourth spine bone (one more than the names on the disc; which of the spine names it is doesn't matter here)
enum Bone { kWorld, kRoot, kLowerSpine, kUpperLegR, kUpperLegL, kMidSpine, kKneeR, kKneeL, kUpperSpine, kAnkleR,
            kAnkleL, kSpine4, kToeR, kToeL, kNeckBase, kNeck, kClavR, kClavL, kHead, kShoulderR, kShoulderL, kElbowR,
            kElbowL, kWristR, kWristL, kBones };

int Mode() {  // 0 off, 1 raise, 2 bend, 3 both
    static const int mode = [] {
        std::ifstream f(app::ExeDir() / "dev_allyarms");
        if (!std::filesystem::exists(app::ExeDir() / "dev_allyarms")) return 0;
        std::string s;
        if (f) f >> s;
        return s == "raise" ? 1 : s == "bend" ? 2 : 3;
    }();
    return mode;
}

uint32_t g_anim = 0;  // the controller whose update is running (game thread)
int g_stat[6];        // dev counts, logged every 5 s: updates, compositions in one, its pose, characters, posed, skeleton bad

struct V { float x, y, z; };
V Sub(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V Add(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V Mul(V a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float Dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V Cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Len(V a) { return std::sqrt(Dot(a, a)); }
V Norm(V a) { float l = Len(a); return l > 1e-6f ? Mul(a, 1.0f / l) : V{0, 0, 0}; }
V Rot(V v, V axis, float c, float s) {  // Rodrigues, axis unit
    return Add(Add(Mul(v, c), Mul(Cross(axis, v), s)), Mul(axis, Dot(axis, v) * (1 - c)));
}

V Row(uint32_t m, int r) { return {G<float>(m + r * 16), G<float>(m + r * 16 + 4), G<float>(m + r * 16 + 8)}; }
void SetRow(uint32_t m, int r, V v) { G<float>(m + r * 16) = v.x, G<float>(m + r * 16 + 4) = v.y, G<float>(m + r * 16 + 8) = v.z; }

// turn bone `from` and everything under it about point p (model space): rows 0-2 turned, row 3 turned about p
void Turn(uint32_t bones, const int* parent, int count, int from, V p, V axis, float angle) {
    float c = std::cos(angle), s = std::sin(angle);
    for (int i = from; i < count; i++) {
        int j = i;
        while (j > from && j >= 0) j = parent[j];
        if (j != from) continue;
        uint32_t m = bones + uint32_t(i) * 64;
        for (int r = 0; r < 3; r++) SetRow(m, r, Rot(Row(m, r), axis, c, s));
        SetRow(m, 3, Add(p, Rot(Sub(Row(m, 3), p), axis, c, s)));
    }
}

void Pose(uint32_t ch, uint32_t pose) {
    uint32_t model = R32(pose + kPoseModel);
    int16_t which = G<int16_t>(pose + 8);
    if (!model || which < 0 || !R32(model + 0x1C)) return;
    uint32_t skel = R32(model + 0x1C) + uint32_t(which) * 16;
    int count = int(R32(skel));
    uint32_t entries = R32(skel + 4);
    if (count < kBones || count > 128 || !entries) {
        if (g_stat[5]++ == 0) LOGR("dev_allyarms: pose %08X model %08X skeleton %d: %d bones at %08X", pose, model, int(which), count, entries);
        return;
    }
    int parent[128];
    for (int i = 0; i < count; i++) parent[i] = int32_t(R32(entries + uint32_t(i) * 8));
    uint32_t bones = R32(pose + kPoseBones);
    static std::unordered_set<uint32_t> logged;
    if (logged.insert(ch).second && logged.size() < 16) {
        std::string ps;
        for (int i = 0; i < count; i++) ps += " " + std::to_string(parent[i]);
        LOGR("dev_allyarms: char %08X type %08X team %u, pose %08X, skeleton %d, %d bones, parents%s", ch,
             R32(ch + 0x8), R32(ch + kCharTeam), pose, int(which), count, ps.c_str());
        for (int i = 0; i < count; i++) {
            V t = Row(bones + uint32_t(i) * 64, 3), x = Row(bones + uint32_t(i) * 64, 0);
            LOGR("dev_allyarms:   bone %2d at %6.3f %6.3f %6.3f, x row %6.3f %6.3f %6.3f", i, double(t.x),
                 double(t.y), double(t.z), double(x.x), double(x.y), double(x.z));
        }
        // the model's place in the world: the character's +0xA0, and the controller's eight attachments (each a
        // matrix at +0 from 0x16DA0, model space, and, it seems, its world one at +0x40: the grenade's spawn reads that)
        for (int r = 0; r < 4; r++) {
            V v = Row(ch + 0x70, r);
            LOGR("dev_allyarms:   char +0x%X: %.3f %.3f %.3f %.3f", 0x70 + r * 16, double(v.x), double(v.y), double(v.z),
                 double(G<float>(ch + 0x70 + uint32_t(r) * 16 + 12)));
        }
        LOGR("dev_allyarms:   char pos %.3f %.3f %.3f, scale %.3f", double(G<float>(ch + 0xA0)), double(G<float>(ch + 0xA4)),
             double(G<float>(ch + 0xA8)), double(G<float>(pose + 0x60)));
        uint32_t anim = R32(ch + kCharAnim);
        for (int k = 0; k < 8; k++) {
            uint32_t o = R32(anim + 0x30 + uint32_t(k) * 4);
            if (!o) continue;
            V l = Row(o, 3), w = Row(o + 0x40, 3), lx = Row(o, 0), wx = Row(o + 0x40, 0);
            LOGR("dev_allyarms:   attach %d %08X bone %d: local %.3f %.3f %.3f (x %.2f %.2f %.2f), +0x40 %.3f %.3f %.3f (x %.2f %.2f %.2f)",
                 k, o, int32_t(R32(R32(anim + 0x50) + 8 + uint32_t(k) * 4)), double(l.x), double(l.y), double(l.z),
                 double(lx.x), double(lx.y), double(lx.z), double(w.x), double(w.y), double(w.z), double(wx.x),
                 double(wx.y), double(wx.z));
        }
    }
    if (R32(ch + kCharTeam) != 0) return;  // allies only
    if (parent[kClavR] != kNeckBase || parent[kShoulderR] != kClavR || parent[kElbowR] != kShoulderR ||
        parent[kWristR] != kElbowR || parent[kElbowL] != kShoulderL || parent[kWristL] != kElbowL || parent[kHead] != kNeck) {
        if (g_stat[5]++ == 0) LOGR("dev_allyarms: char %08X: another skeleton, not posed", ch);
        return;
    }
    int mode = Mode();
    g_stat[4]++;
    V up = Norm(Sub(Row(bones + kHead * 64, 3), Row(bones + kRoot * 64, 3)));
    if (mode & 1) {  // the right upper arm straight up
        V s = Row(bones + kShoulderR * 64, 3), e = Row(bones + kElbowR * 64, 3);
        V u = Norm(Sub(e, s));
        V axis = Cross(u, up);
        float sn = Len(axis);
        if (sn > 1e-4f) Turn(bones, parent, count, kShoulderR, s, Mul(axis, 1.0f / sn), std::atan2(sn, Dot(u, up)));
    }
    int bend = mode == 2 ? kElbowR : mode == 3 ? kElbowL : -1;
    if (bend >= 0) {  // that forearm 90 degrees more bent, in its arm's plane
        int sh = parent[bend], wr = bend == kElbowR ? kWristR : kWristL;
        V s = Row(bones + uint32_t(sh) * 64, 3), e = Row(bones + uint32_t(bend) * 64, 3), w = Row(bones + uint32_t(wr) * 64, 3);
        V axis = Norm(Cross(Sub(e, s), Sub(w, e)));
        if (Len(axis) < 0.5f) axis = Norm(Row(bones + uint32_t(bend) * 64, 2));
        Turn(bones, parent, count, bend, e, axis, 1.5707963f);
    }
}

// --- the co-op partner's body: its arms to the partner's real hands (user 2026-12-04) ---
// each arm two bones, shoulder -> elbow -> wrist (19 21 23 right, 20 22 24 left), the upper arm turned about the
// shoulder onto the elbow's new place and the forearm about the elbow onto the wrist's, children carried (Turn). A
// bone's x row runs along it to its child (the elbow's along the forearm, the wrist's along the hand: the logged
// bind pose), so the hand is turned last, its x row onto the controller's way. The partner's hands come as grip points
// from its feet and controller ways in world axes (coop kVrBody): into the body's model space by the character's rows
// (+0x70, +0x80, +0x90; transposed) with its feet the origin, so they sit on the body where it's drawn
constexpr float kHandDown = 35 * 3.14159265f / 180;  // the hand's line under the controller's way (gripping it)
constexpr float kGripToWrist = 0.07f;                // the wrist joint behind the grip point, along the hand
constexpr float kWristMax = 75 * 3.14159265f / 180;  // the most the hand turns at the wrist off the forearm's line
constexpr float kEaseMs = 20;                        // the hands' targets eased (they come evenly now: coop_motion.h)
constexpr float kElbowEaseMs = 70;
constexpr float kForeRollMax = 100 * 3.14159265f / 180;  // the most the forearm rolls with a hand on the gun
constexpr float kElbowNear = 0.22f, kElbowFar = 0.42f;  // the hand's way counts for the elbow from near to far

struct ArmState {
    bool ok = false;
    int64_t at = 0;
    V grip{}, fwd{}, up{}, pole{};
};
ArmState g_arms[coop::kMaxPlayers][2];

int64_t NowMs() {
    using namespace std::chrono;
    return int64_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

// the skeleton's parents, checked to be the soldiers' (the arms' chain as named)
bool Skeleton(uint32_t pose, int* parent, int& count) {
    uint32_t model = R32(pose + kPoseModel);
    int16_t which = G<int16_t>(pose + 8);
    if (!model || which < 0 || !R32(model + 0x1C)) return false;
    uint32_t skel = R32(model + 0x1C) + uint32_t(which) * 16;
    count = int(R32(skel));
    uint32_t entries = R32(skel + 4);
    if (count < kBones || count > 128 || !entries) return false;
    for (int i = 0; i < count; i++) parent[i] = int32_t(R32(entries + uint32_t(i) * 8));
    return parent[kShoulderR] == kClavR && parent[kElbowR] == kShoulderR && parent[kWristR] == kElbowR &&
           parent[kShoulderL] == kClavL && parent[kElbowL] == kShoulderL && parent[kWristL] == kElbowL;
}

// the part of v square to the unit line d, made unit; returns how square v was (0 along d, 1 across)
float Square(V v, V d, V& out) {
    float vl = Len(v);
    out = Sub(v, Mul(d, Dot(v, d)));
    float l = Len(out);
    out = l > 1e-5f ? Mul(out, 1 / l) : V{0, 0, 0};
    return vl > 1e-5f ? l / vl : 0;
}

// a frame: its rows and its place
struct Mat { V r[3], p; };
Mat Get(uint32_t m) { return {{Row(m, 0), Row(m, 1), Row(m, 2)}, Row(m, 3)}; }
void Set(uint32_t m, const Mat& a) { SetRow(m, 0, a.r[0]), SetRow(m, 1, a.r[1]), SetRow(m, 2, a.r[2]), SetRow(m, 3, a.p); }
V Out(const Mat& m, V v) { return Add(Add(Mul(m.r[0], v.x), Mul(m.r[1], v.y)), Mul(m.r[2], v.z)); }  // a way out of m's axes
V In(const Mat& m, V v) { return {Dot(v, m.r[0]), Dot(v, m.r[1]), Dot(v, m.r[2])}; }                 // and into them
Mat Inside(const Mat& a, const Mat& b) { return {{In(b, a.r[0]), In(b, a.r[1]), In(b, a.r[2])}, In(b, Sub(a.p, b.p))}; }  // a in b
Mat On(const Mat& a, const Mat& b) { return {{Out(b, a.r[0]), Out(b, a.r[1]), Out(b, a.r[2])}, Add(b.p, Out(b, a.p))}; }  // back out

// how far the turn from a's axes to b's goes round the unit line d
float TwistAbout(const Mat& a, const Mat& b, V d) {
    float r[3][3];
    auto at = [](V v, int i) { return i == 0 ? v.x : i == 1 ? v.y : v.z; };
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) r[i][j] = at(b.r[0], i) * at(a.r[0], j) + at(b.r[1], i) * at(a.r[1], j) + at(b.r[2], i) * at(a.r[2], j);
    const V w{r[2][1] - r[1][2], r[0][2] - r[2][0], r[1][0] - r[0][1]};
    return std::remainder(2 * std::atan2(Dot(w, d), 1 + r[0][0] + r[1][1] + r[2][2]), 6.2831853f);
}

// t: the wrist's place; along: the hand's line; back: from it toward the elbow; hold: the hand's whole frame (null: its
// line only, the roll the animation's)
void Arm(uint32_t bones, const int* parent, int count, int shoulder, int elbow, int wrist, float side, V t, V along,
         V back, const Mat* hold, ArmState& st, float dt_ms) {
    {
        // out of the arm's reach: the shoulder comes forward to it (a collarbone's turn), as a real one does
        const float reach = Len(Sub(Row(bones + uint32_t(elbow) * 64, 3), Row(bones + uint32_t(shoulder) * 64, 3))) +
                            Len(Sub(Row(bones + uint32_t(wrist) * 64, 3), Row(bones + uint32_t(elbow) * 64, 3))) - 0.002f;
        const int clav = parent[shoulder];
        const V c = Row(bones + uint32_t(clav) * 64, 3), arm = Sub(Row(bones + uint32_t(shoulder) * 64, 3), c), to = Sub(t, c);
        const V axis = Norm(Cross(arm, to));
        for (int i = 0; i < 3 && Len(axis) > 0.5f; i++) {  // (each turn brings it nearer by less than its arc)
            static constexpr float kShoulderMax = 30 * 3.14159265f / 180;
            const float over = Len(Sub(t, Row(bones + uint32_t(shoulder) * 64, 3))) - reach;
            if (over <= 0) break;
            const V now = Sub(Row(bones + uint32_t(shoulder) * 64, 3), c);
            const float done = std::acos(std::clamp(Dot(Norm(arm), Norm(now)), -1.0f, 1.0f));
            const float turn = std::min(over / std::max(Len(arm), 0.05f), kShoulderMax - done);
            if (turn <= 0.001f) break;
            Turn(bones, parent, count, clav, c, axis, turn);
        }
    }
    V s = Row(bones + uint32_t(shoulder) * 64, 3), e = Row(bones + uint32_t(elbow) * 64, 3),
      w = Row(bones + uint32_t(wrist) * 64, 3);
    float L1 = Len(Sub(e, s)), L2 = Len(Sub(w, e));
    if (L1 < 0.05f || L2 < 0.05f) return;
    V st_d = Sub(t, s);
    float dist = Len(st_d);
    if (dist < 1e-4f) return;
    V d = Mul(st_d, 1 / dist);
    dist = std::clamp(dist, std::fabs(L1 - L2) + 0.002f, L1 + L2 - 0.002f);  // out of reach: the arm straight at it
    t = Add(s, Mul(d, dist));
    float a = (L1 * L1 - L2 * L2 + dist * dist) / (2 * dist);
    float o = std::sqrt(std::max(L1 * L1 - a * a, 0.0f));
    // the elbow's way: down and out (model: +x the left, +y up, +z forward), plain out where down runs along the arm,
    // and the hand's own forearm line (back from the wrist), which counts less as the hand comes in to the chest
    V body_way, out_way, hand_way;
    float body_k = Square(V{-side * 0.6f, -1, -0.3f}, d, body_way);
    float out_k = Square(V{-side, 0, -0.2f}, d, out_way);
    float hand_k = Square(Sub(Add(t, Mul(back, L2)), s), d, hand_way);
    float reach_k = std::clamp((dist - kElbowNear) / (kElbowFar - kElbowNear), 0.0f, 1.0f);
    V pole = Add(Add(Mul(body_way, body_k), Mul(out_way, out_k * (1 - body_k) * 0.8f)),
                 Mul(hand_way, 1.2f * reach_k * std::clamp(hand_k / 0.6f, 0.0f, 1.0f)));
    pole = Len(pole) > 1e-5f ? Norm(pole) : out_way;
    if (st.ok && Len(st.pole) > 0.5f) {
        float k = 1 - std::exp(-dt_ms / kElbowEaseMs);
        V p = Add(st.pole, Mul(Sub(pole, st.pole), k));
        Square(p, d, p);
        if (Len(p) > 0.5f) pole = p;
    }
    st.pole = pole;
    V e1 = Add(Add(s, Mul(d, a)), Mul(pole, o));
    // upper arm onto shoulder -> e1
    V u0 = Norm(Sub(e, s)), u1 = Norm(Sub(e1, s));
    V axis = Cross(u0, u1);
    float sn = Len(axis);
    if (sn > 1e-5f) Turn(bones, parent, count, shoulder, s, Mul(axis, 1 / sn), std::atan2(sn, Dot(u0, u1)));
    // forearm onto e1 -> t
    e = Row(bones + uint32_t(elbow) * 64, 3), w = Row(bones + uint32_t(wrist) * 64, 3);
    V f0 = Norm(Sub(w, e)), f1 = Norm(Sub(t, e));
    axis = Cross(f0, f1), sn = Len(axis);
    if (sn > 1e-5f) Turn(bones, parent, count, elbow, e, Mul(axis, 1 / sn), std::atan2(sn, Dot(f0, f1)));
    if (hold) {
        // the hand whole, as it's on the gun; the forearm rolled with it, so the wrist's skin isn't wrung
        const uint32_t we = bones + uint32_t(wrist) * 64;
        const V at = Row(bones + uint32_t(elbow) * 64, 3), line = Norm(Sub(Row(we, 3), at));
        Turn(bones, parent, count, elbow, at, line, std::clamp(TwistAbout(Get(we), *hold, line), -kForeRollMax, kForeRollMax));
        const Mat from = Get(we);
        Mat to = *hold;
        to.p = from.p;
        for (int i = wrist; i < count; i++) {
            int j = i;
            while (j > wrist) j = parent[j];
            if (j == wrist) Set(bones + uint32_t(i) * 64, On(Inside(Get(bones + uint32_t(i) * 64), from), to));
        }
        return;
    }
    // the hand: its line onto the controller's (along), no more than kWristMax off the forearm's
    w = Row(bones + uint32_t(wrist) * 64, 3);
    // (its line: the left wrist's x row, the right's y: the two aren't mirrored in this skeleton)
    V h0 = Norm(Row(bones + uint32_t(wrist) * 64, side > 0 ? 1 : 0)), fore = Norm(Sub(w, Row(bones + uint32_t(elbow) * 64, 3)));
    V h1 = along;
    float off = std::acos(std::clamp(Dot(fore, h1), -1.0f, 1.0f));
    if (off > kWristMax) {
        V ax = Norm(Cross(fore, h1));
        if (Len(ax) > 0.5f) h1 = Rot(fore, ax, std::cos(kWristMax), std::sin(kWristMax));
    }
    axis = Cross(h0, h1), sn = Len(axis);
    if (sn > 1e-5f) Turn(bones, parent, count, wrist, w, Mul(axis, 1 / sn), std::atan2(sn, Dot(h0, h1)));
}

// --- the partner's gun where it's really held (user 2026-12-24) ---
// An ally's gun is drawn by its attachment 0 (the look [char+0x258], its +8 the attachment [ctl+0x30], its world matrix
// at +0x40): a locator fixed on the right wrist, the same for every gun. The arms' posing laid only the hand's line on
// the controller and left its roll to the animation, so the gun riding the hand pointed 45 to 98 degrees off the real
// barrel. The sent gun hand's frame is the gun's own (vr_gun.cpp VrHandFrameWorld: its way the barrel, aimed by both
// hands too): the gun is laid on that, and the hand on the gun by the locator backwards. A gun's model has its origin
// by the handle, not at the palm: per gun, from the drawn gun of the player holding it and the model's box
struct GunFit {
    const char* codes;  // the gold or silver one's too
    float origin[3];    // the model's origin (the top of its handle) from the palm (the sent grip): left, up, ahead
    float under, half;  // its fore-end's underside and half its width there, from the model's origin
    float from, to;     // where along it the off hand's palm can be (0 0: a pistol's, round the gun hand; -1: none)
};
constexpr GunFit kGunFits[] = {
    {"pst ps5", {0.028f, 0.055f, -0.005f}, 0, 0, 0, 0},
    {"gk1 gk5", {0.028f, 0.067f, 0.008f}, 0, 0, 0, 0},
    {"mgn mg5", {0.023f, 0.047f, 0}, 0, 0, 0, 0},
    {"smg sm5", {0.027f, 0.047f, 0}, 0.006f, 0.022f, 0.15f, 0.18f},  // (under its handguard: vr_gun.cpp kUziFit)
    {"sm3 mc5", {0.027f, 0.062f, 0}, -0.008f, 0.023f, 0.17f, 0.30f},
    {"mp1 mp5", {0.021f, 0.044f, 0.005f}, 0.002f, 0.022f, 0.23f, 0.38f},
    {"p90 p95", {0.021f, 0.037f, -0.01f}, -0.06f, 0.019f, 0.09f, 0.14f},
    {"ak1 ak5", {0.021f, 0.060f, 0.01f}, 0, 0.025f, 0.27f, 0.40f},
    {"asr as5", {0.021f, 0.071f, 0}, -0.027f, 0.033f, 0.24f, 0.42f},
    {"m16 m45", {0.021f, 0.068f, 0.02f}, -0.002f, 0.035f, 0.28f, 0.44f},
    {"bns", {0.021f, 0.031f, 0.01f}, -0.011f, 0.031f, 0.33f, 0.50f},
    {"shg sh5", {0.020f, 0.041f, -0.005f}, -0.027f, 0.028f, 0.26f, 0.46f},
    {"rm1 rm5", {0.028f, 0.025f, 0.05f}, -0.023f, 0.024f, 0.31f, 0.46f},
    {"snr sn5", {0.029f, 0.042f, 0}, -0.013f, 0.021f, 0.28f, 0.50f},
    {"hvy hv5", {0.021f, 0.029f, 0.005f}, 0.014f, 0.032f, 0.36f, 0.55f},
    {"grl", {0.031f, 0.033f, 0}, -0.011f, 0.037f, 0.17f, 0.35f},
    {"rpg", {0.025f, 0.033f, 0}, -0.05f, 0.014f, 0.20f, 0.20f},  // (its second handle)
};
// the soldiers' own off hand on a rifle's fore-end (the G36's in their aim, read off the skeleton: the same in every
// clip looked at): the wrist's rows in the gun's axes, and the wrist from the palm's place under the fore-end
constexpr V kOffRows[3] = {{-0.119f, 0.050f, 0.992f}, {0.985f, 0.132f, 0.111f}, {-0.126f, 0.990f, -0.064f}};
constexpr float kOffOut = 0.067f, kOffUnder = 0.017f, kOffBack = 0.09f;
// and round the gun hand on a pistol: the palm to the gun's left side, the fingers ahead, down and across
constexpr V kCupRows[3] = {{-0.424f, -0.300f, 0.855f}, {-0.129f, 0.952f, 0.270f}, {-0.895f, 0.004f, -0.442f}};
constexpr V kCupWrist{0.075f, -0.035f, -0.055f};
// the elbow from the wrist, in the wrist's axes, as the soldiers hold a gun
constexpr V kElbowGun{0.06f, -0.95f, 0.29f}, kElbowOff{-0.81f, 0.43f, -0.40f}, kElbowCup{-0.80f, -0.58f, -0.10f};
constexpr float kOffNear = 0.14f;  // a sender that doesn't tell (0.9.1 and before): the off hand this near it is on it
struct PartnerGun {
    bool ok = false;
    Mat at{};        // the drawn gun, model space
    V grip{};        // the palm on it
    float miss = 0;  // how far short of it the arm fell
    const GunFit* fit = nullptr;
};
PartnerGun g_guns[coop::kMaxPlayers];
Mat g_hold{};  // attachment 0 in the right wrist's frame, taken once from the game's own placing
bool g_hold_ok = false;

const GunFit* FitOf() {
    uint32_t lo, hi;
    if (!coop::PartnerWeapon(lo, hi)) return nullptr;
    // "bg1_ak1": the code's three letters of the name (coop_npcs.cpp PackName: base 40, twelve digits)
    uint64_t n = coop::npcs::BodyGun();
    if (!n) n = uint64_t(lo) | uint64_t(hi) << 32;
    char c[4] = {};
    for (int k = 11; k >= 4; k--, n /= 40)
        if (const int d = int(n % 40); k <= 6) c[k - 4] = char(d >= 13 ? 'a' + d - 13 : '0' + d - 3);
    for (const GunFit& f : kGunFits)
        if (std::strstr(f.codes, c)) return &f;
    return &kGunFits[0];
}

// the gun on the sent hand, and the wrist the locator would put it from
bool GunInHand(V grip, V fwd, V up, PartnerGun& g, Mat& hold, V& back) {
    g.fit = g_hold_ok ? FitOf() : nullptr;
    if (!g.fit) return false;
    const V left = Norm(Cross(up, fwd));
    g.at = {{left, Cross(fwd, left), fwd}, grip};
    g.grip = grip;
    g.at.p = Add(grip, Out(g.at, {g.fit->origin[0], g.fit->origin[1], g.fit->origin[2]}));
    hold = On(Inside({{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, {0, 0, 0}}, g_hold), g.at);
    back = Norm(Out(hold, kElbowGun));
    return true;
}

// the off hand on the gun's fore-end, as far along it as the real one is
bool OffHandOnGun(V at, const PartnerGun& g, Mat& hold, V& back, bool sure = false) {
    if (!g.ok || !g.fit || g.fit->to < 0) return false;
    const int on = sure ? 1 : coop::PartnerOffHand();
    if (on == 0) return false;
    // (against the gun as it's really held, not as drawn when out of the arm's reach)
    const float along = std::clamp(In(g.at, Sub(at, g.grip)).z - g.fit->origin[2], g.fit->from, g.fit->to);
    const bool cup = g.fit->to == 0;
    const V palm = cup ? V{0, -0.06f, 0} : V{0, g.fit->under, along};
    if (on < 0 && Len(Sub(Sub(In(g.at, Sub(at, g.grip)), {g.fit->origin[0], g.fit->origin[1], g.fit->origin[2]}), palm)) > kOffNear) return false;
    const Mat rel = cup ? Mat{{kCupRows[0], kCupRows[1], kCupRows[2]}, kCupWrist}
                        : Mat{{kOffRows[0], kOffRows[1], kOffRows[2]}, {g.fit->half + kOffOut, palm.y - kOffUnder, palm.z - kOffBack}};
    hold = On(rel, g.at);
    back = Norm(Out(hold, cup ? kElbowCup : kElbowOff));
    return true;
}

// how far the body's moved so its eye is over the partner's
struct BodyShift {
    V v{0, 0, 0};
    int64_t at = 0;
};
BodyShift g_shift[coop::kMaxPlayers];
constexpr float kShiftMs = 150, kShiftMost = 0.6f;

void PartnerArms(uint32_t ch, uint32_t pose, int player) {
    int parent[128], count = 0;
    if (!Skeleton(pose, parent, count)) {
        static bool told = false;
        if (!told) told = true, LOGR("coop: the partner's body %08X: another skeleton, its arms not posed", ch);
        return;
    }
    uint32_t bones = R32(pose + kPoseBones);
    V X = Norm(Row(ch + 0x70, 0)), Y = Norm(Row(ch + 0x70, 1)), Z = Norm(Row(ch + 0x70, 2));
    auto model = [&](const float* v) { return V{v[0] * X.x + v[1] * X.y + v[2] * X.z, v[0] * Y.x + v[1] * Y.y + v[2] * Y.z,
                                                v[0] * Z.x + v[1] * Z.y + v[2] * Z.z}; };
    int64_t now = NowMs();
    coop::PartnerScope scope(player);
    // the hands from the partner's eye, set on the body's own eye (user 2026-12-09: the arms drew over the head
    // holding the gun normally: the sender's camera stands higher over its feet than the body's head does, and the
    // hands came from the feet). The body's eye: its head bone, 9 cm up and 9 cm ahead (model +y up, +z forward)
    V shift{0, 0, 0};
    {
        float eye[3];
        if (coop::PartnerEyeFromFeet(eye)) {
            const V body_eye = Add(Row(bones + kHead * 64, 3), V{0, 0.09f, 0.09f});
            shift = Sub(body_eye, model(eye));
            static int told = 0;
            if (told++ < 3)
                LOGR("coop: the partner's eye %.2f m over its feet, the body's %.2f: its hands moved %.2f m up, the body %.2f m level",
                     double(model(eye).y), double(body_eye.y), double(shift.y), double(std::hypot(shift.x, shift.z)));
        }
    }
    // the body is stood on the partner's feet, but its stances lean: aiming, its eye is some 23 cm from over them, and the
    // hands and the gun went with it. The whole body goes back under the partner's real eye instead, and the hands stay
    // level where they really are (only the height is still the body's). Eased, so a step's sway stays in the body and
    // not in its feet
    {
        BodyShift& s = g_shift[player];
        V want{-shift.x, 0, -shift.z};
        if (const float l = Len(want); l > kShiftMost) want = Mul(want, kShiftMost / l);
        const float dt = float(std::min<int64_t>(now - s.at, 250));
        s.v = s.at && now - s.at < 1000 ? Add(s.v, Mul(Sub(want, s.v), 1 - std::exp(-dt / kShiftMs))) : want;
        s.at = now;
        for (int b = 0; b < count; b++) {
            G<float>(bones + uint32_t(b) * 64 + 48) += s.v.x;
            G<float>(bones + uint32_t(b) * 64 + 56) += s.v.z;
        }
        shift.x = shift.z = 0;
    }
    PartnerGun& pg = g_guns[player];
    pg.ok = false;
    for (int hand : {1, 0}) {  // (the gun hand first: the off hand may be on its gun)
        ArmState& st = g_arms[player][hand];
        float at[3], fw[3], u[3];
        V grip, fwd, up;
        const bool real = coop::PartnerHand(hand, at, fw, u);
        if (real) grip = Add(model(at), shift), fwd = Norm(model(fw)), up = Norm(model(u));
        else {
            // no hand sent (a partner not in vr, a controller lost): the game's own pose for it, but the soldiers have
            // only a rifle's (user 2026-12-30: pistols held as rifles). A pistol: out before the eye the way they look,
            // the off hand round the gun hand
            const GunFit* fit = g_hold_ok ? FitOf() : nullptr;
            const V look = Norm(model(coop::PartnerForward())), left = Norm(Cross(V{0, 1, 0}, look));
            if (!fit || fit->to != 0 || Len(left) < 0.5f || (hand == 0 && !pg.ok)) {
                st.ok = false;
                continue;
            }
            fwd = look, up = Cross(look, left);
            const V eye = Add(Row(bones + kHead * 64, 3), V{0, 0.09f, 0.09f});
            grip = hand == 1 ? Add(eye, Add(Mul(fwd, 0.42f), Mul(up, -0.13f))) : pg.grip;
        }
        float dt = st.ok ? float(std::min<int64_t>(now - st.at, 250)) : 0;
        if (st.ok) {
            float k = 1 - std::exp(-dt / kEaseMs);
            grip = Add(st.grip, Mul(Sub(grip, st.grip), k));
            fwd = Norm(Add(st.fwd, Mul(Sub(fwd, st.fwd), k)));
            up = Norm(Add(st.up, Mul(Sub(up, st.up), k)));
        }
        st.grip = grip, st.fwd = fwd, st.up = up, st.at = now;
        V along = Norm(Sub(Mul(fwd, std::cos(kHandDown)), Mul(up, std::sin(kHandDown))));
        V wrist = Sub(grip, Mul(along, kGripToWrist));
        V back = Mul(along, -1);
        Mat hold;
        bool held = hand == 1 ? GunInHand(grip, fwd, up, pg, hold, back) : OffHandOnGun(grip, pg, hold, back, !real);
        const bool on_gun = held;
        if (hand == 0 && !held) {
            // (free: turned as its controller is, the palm to its right side)
            const V palm = Norm(Cross(fwd, up));
            hold = {{along, Cross(palm, along), palm}, wrist}, held = true;
        }
        if (on_gun) wrist = hold.p;
        if (hand == 1) Arm(bones, parent, count, kShoulderR, kElbowR, kWristR, 1, wrist, along, back, held ? &hold : nullptr, st, dt);
        else Arm(bones, parent, count, kShoulderL, kElbowL, kWristL, -1, wrist, along, back, held ? &hold : nullptr, st, dt);
        st.ok = true;
        if (hand == 1 && held) {
            // (out of the arm's reach: the gun stays in the hand, turned as it really is)
            const V miss = Sub(Row(bones + kWristR * 64, 3), hold.p);
            pg.at.p = Add(pg.at.p, miss);
            pg.miss = Len(miss), pg.ok = true;
        }
    }
    static bool told = false;
    if (!told) told = true, LOGR("coop: the partner's body %08X: arms posed to the real hands", ch);
}

}  // namespace

namespace {
// the proof's camera: the first ally seen is kept 2.5 m ahead of the player's eye, turned to face it, so a headset
// lying on a desk sees it (teleport 0x1CCCA0 as coop_npcs puts the partner's body)
uint32_t g_player = 0, g_pinned = 0, g_place = 0;
void Pin(X86Context& ctx, uint32_t ch) {
    if (R32(ch + kCharType) == 2) { g_player = ch; return; }
    if (R32(ch + kCharTeam) != 0 || !g_player) return;
    if (!g_pinned) g_pinned = ch, LOGR("dev_allyarms: %08X kept in front of the player", ch);
    if (ch != g_pinned) return;
    V eye = Row(g_player + 0xD0, 3), fwd = Row(g_player + 0xD0, 2);
    fwd.y = 0;
    fwd = Norm(fwd);
    if (Len(fwd) < 0.5f) return;
    float to[4] = {eye.x + fwd.x * 2.5f, G<float>(g_player + 0xA4), eye.z + fwd.z * 2.5f,
                   std::atan2(-fwd.x, -fwd.z) * 57.2957795f};
    if (!g_place) g_place = mem::AllocSystem(16, 16);
    std::memcpy(HostPtr(g_place), to, 16);
    static constexpr hle::Map kTeleportMap = hle::Make({hle::esi, hle::ebx});
    hle::Call(ctx, 0x1CCCA0, kTeleportMap, {ch, g_place});
}
}  // namespace

// a melee in vr (user 2026-12-04: the hit and its sound as the swing is made, none of the game's swing seen; vr_gun.cpp
// holds the arms through it): the player's animation stepped kMeleeFast times as far while its gun is in its melee
// states (0x1B..0x1D), the update's own time step (its first argument) scaled, so the clip's events in the longer
// step (the hit, the sound) all fire as the game fires them. (Moving the clip's time from outside the update, tried
// first, did nothing: the update keeps its own)
static constexpr float kMeleeFast = 4.0f;
static void FastMelee(X86Context& ctx) {
    uint32_t ch = R32(ctx.eax);
    if (!ch || R32(ch + kCharType) != 2 || !xr::Active()) return;
    uint32_t weapon = R32(ch + 0x29C);
    uint32_t state = weapon ? R32(weapon + 0xD8) : 0;
    if (state < 0x1B || state > 0x1D) return;
    float dt = G<float>(ctx.esp + 4);
    if (!(dt > 0 && dt < 0.2f)) return;
    G<float>(ctx.esp + 4) = dt * kMeleeFast;
    static int told = 0;
    if (told++ < 12) LOGR("weapons: melee: the player's animation step %.4f -> %.4f (state %X)", dt, dt * kMeleeFast, state);
}

// 0x16DA0 puts the eight attachments ([ctl+0x30+4i] -> rows x y z place, model space) on their locators (numbers at
// [[ctl+0x50]+0x38+4i], of locators, not bones: "the one on the right wrist's bone" put lower, 2026-12-14, never was
// any). Slot 0 is the gun in the hand: put where its player holds it
X86_EXTERN_FUNC(__imp__sub_00016DA0);
X86_FUNC(sub_00016DA0) {
    uint32_t ctl = ctx.eax;
    __imp__sub_00016DA0(ctx, base);
    uint32_t ch = ctl ? R32(ctl) : 0;
    if (!ch || R32(ch + kCharType) == 2 || coop::npcs::BodyOf(ch) < 0) return;
    const uint32_t at = R32(ctl + 0x30), pose = R32(ctl + kAnimPose), bones = pose ? R32(pose + kPoseBones) : 0;
    if (!at || !bones) return;
    if (!g_hold_ok) {
        g_hold = Inside(Get(at), Get(bones + kWristR * 64));
        g_hold_ok = Len(g_hold.p) < 0.3f;
    } else if (const PartnerGun& g = g_guns[coop::npcs::BodyOf(ch)]; g.ok) {
        Set(at, g.at);
    }
}

// the animation update (eax the controller; dt, defer; ret 8): whose pose 0x97410 is composing
X86_EXTERN_FUNC(__imp__sub_001801B0);
X86_FUNC(sub_001801B0) {
    FastMelee(ctx);
    if (!Mode()) {  // whose bones 0x97410 makes: the partner's body's arms are posed there
        uint32_t was = g_anim;
        g_anim = ctx.eax;
        __imp__sub_001801B0(ctx, base);
        g_anim = was;
        return;
    }
    g_stat[0]++;
    static int64_t next = 0;
    int64_t now = int64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    if (now > next) {
        if (next) LOGR("dev_allyarms: 5 s: %d updates, %d compositions, %d theirs, %d characters, %d posed, %d bad", g_stat[0], g_stat[1], g_stat[2], g_stat[3], g_stat[4], g_stat[5]);
        next = now + 5000;
        for (int& k : g_stat) k = 0;
    }
    uint32_t was = g_anim;
    g_anim = ctx.eax;
    uint32_t anim = ctx.eax;
    __imp__sub_001801B0(ctx, base);
    g_anim = was;
    if (uint32_t ch = R32(anim)) Pin(ctx, ch);
}

// the hierarchy (cdecl pose, locals): the bones just made, posed here for the ally being updated
X86_EXTERN_FUNC(__imp__sub_00097410);
X86_FUNC(sub_00097410) {
    if (!g_anim) return __imp__sub_00097410(ctx, base);
    uint32_t pose = R32(ctx.esp + 4);
    __imp__sub_00097410(ctx, base);
    if (Mode()) g_stat[1]++;
    if (pose != R32(g_anim + kAnimPose)) return;
    g_stat[2]++;
    uint32_t ch = R32(g_anim);
    if (!ch || R32(ch + kCharType) == 2) return;
    if (int player = coop::npcs::BodyOf(ch); player >= 0) return PartnerArms(ch, pose, player);
    ragdoll::Composed(ch, pose);  // a flinch on the living, a ragdoll's bones in place of the death animation
    if (!Mode()) return;
    g_stat[3]++;
    Pose(ch, pose);
}

namespace game {
// a place on the partner's gun as it's drawn (attachment 0's world rows +0x40), in the world; false: none drawn by us
bool PartnerGunPoint(int player, const float on[3], float out[3]) {
    if (player < 0 || player >= coop::kMaxPlayers || !g_guns[player].ok) return false;
    coop::PartnerScope scope(player);
    const uint32_t ch = coop::npcs::Body(), anim = ch ? R32(ch + kCharAnim) : 0, at = anim ? R32(anim + 0x30) : 0;
    if (!at) return false;
    const V p = Add(Add(Row(at + 0x40, 3), Mul(Row(at + 0x40, 0), on[0])), Add(Mul(Row(at + 0x40, 1), on[1]), Mul(Row(at + 0x40, 2), on[2])));
    out[0] = p.x, out[1] = p.y, out[2] = p.z;
    return std::isfinite(p.x + p.y + p.z);
}

// tests (coop_control.cpp gunstate): the partner's body as drawn: its matrix, its eye's place, the joints of both arms
// (model space), its gun's matrix (slot 0: model space and world) and the gun model
std::string DevPartnerGun() {
    std::string s;
    char b[1600];
    for (int player = 0; player < coop::kMaxPlayers; player++) {
        coop::PartnerScope scope(player);
        uint32_t ch = coop::npcs::Body();
        if (!ch) continue;
        uint32_t anim = R32(ch + kCharAnim), pose = anim ? R32(anim + kAnimPose) : 0, bones = pose ? R32(pose + kPoseBones) : 0;
        uint32_t at = anim ? R32(anim + 0x30) : 0, look = R32(ch + 0x258);
        if (!bones || !at) continue;
        auto v = [&](const char* name, uint32_t m, int row) {
            V r = Row(m, row);
            std::snprintf(b, sizeof b, " %s=%.4f,%.4f,%.4f", name, double(r.x), double(r.y), double(r.z));
            s += b;
        };
        std::snprintf(b, sizeof b, "body player=%d char=%08X model=%08X", player, ch, look ? R32(look + 0xC) : 0);
        s += b;
        const char* rows[4] = {"x", "y", "z", "p"};
        for (int r = 0; r < 4; r++) v((std::string("char_") + rows[r]).c_str(), ch + 0x70, r);
        for (int r = 0; r < 4; r++) v((std::string("wrist_") + rows[r]).c_str(), bones + kWristR * 64, r);
        for (int r = 0; r < 4; r++) v((std::string("wristl_") + rows[r]).c_str(), bones + kWristL * 64, r);
        for (int r = 0; r < 4; r++) v((std::string("gun_") + rows[r]).c_str(), at, r);
        for (int r = 0; r < 4; r++) v((std::string("gunw_") + rows[r]).c_str(), at + 0x40, r);
        const struct { const char* n; int b; } j[] = {{"head", kHead}, {"shr", kShoulderR}, {"shl", kShoulderL}, {"elr", kElbowR},
                                                      {"ell", kElbowL}, {"clr", kClavR}, {"cll", kClavL}, {"neckb", kNeckBase}, {"root", kRoot}};
        for (const auto& k : j) v(k.n, bones + uint32_t(k.b) * 64, 3);
        const PartnerGun& g = g_guns[player];
        std::snprintf(b, sizeof b, " gun_ok=%d miss=%.4f", int(g.ok), double(g.miss));
        s += b;
        s += "\n";
    }
    return s;
}
}  // namespace game
