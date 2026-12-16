// The interrogation room's state (room.h; the design in UPDATE_ROOM.md, its numbers the prototype's CONFIG in
// out/room/room.js): where it stands around the player, the folder's lift (pointed at: up; trigger or A: stays up;
// its down arrow: down), the game's screen on the folder for the menus and on the CRT for films (the intros start
// close and back away to the TV as they play; skipped, quickly), the fan's turn and the cigarette's glow.
#include "room.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <atomic>
#include <cctype>
#include <SDL3/SDL.h>

#include "app/app.h"
#include "core/log.h"
#include "xr.h"
#include "sound/host_voice.h"
#include <vector>

namespace game {
// hooks.cpp: a film playing that isn't the menus' background (true), whether it's an intro (the logos, the film
// after start), when it started and when a press asked it to stop (0 none); steady ms
bool RoomFilm(bool& intro, int64_t& started_ms, int64_t& skipped_ms);
}

namespace host {
bool Updating();  // update.cpp: pcvr's update from the headset running (or just failed)
}

namespace room {
namespace {

constexpr float kPi = 3.14159265f;
// the prototype's CONFIG (room.js): the player's seat, the table, the folder, the TV, the fan
constexpr float kEyeZ = 0.78f, kSeatedEye = 1.18f, kStandingEye = 1.62f;
constexpr float kTableY = 0.76f;
constexpr float kFolderX = 0.115f, kFolderZ = 0.2f, kFolderBase = 0.014f, kFold = 0.14f;
constexpr float kLiftY = 0.3f, kLiftZ = 0.4f, kLiftTilt = -0.75f;
constexpr float kPageW = 0.23f, kPageH = 0.3f;
constexpr int64_t kHoldMs = 600;
constexpr float kTvX = 0.92f, kTvZ = -1.2f, kTvRot = -0.42f;  // the cart; its CRT at y 1.26, z 0.04, the tube 0.003 out
constexpr float kScreenW = 0.4f, kScreenH = 0.3f;
constexpr float kFanRpm = 9.7f;
constexpr float kIntroSeconds = 9.0f, kSkipSeconds = 0.45f, kNearDistance = 0.9f, kNearWidth = 1.45f;

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

Mat4 Translate(float x, float y, float z) {
    Mat4 r = Identity();
    r.m[12] = x, r.m[13] = y, r.m[14] = z;
    return r;
}
Mat4 RotY(float a) {
    Mat4 r = Identity();
    r.m[0] = std::cos(a), r.m[2] = -std::sin(a), r.m[8] = std::sin(a), r.m[10] = std::cos(a);
    return r;
}
Mat4 RotX(float a) {
    Mat4 r = Identity();
    r.m[5] = std::cos(a), r.m[6] = std::sin(a), r.m[9] = -std::sin(a), r.m[10] = std::cos(a);
    return r;
}
void Apply(const Mat4& a, const float p[3], float out[3], float w = 1) {
    for (int i = 0; i < 3; i++) out[i] = a.m[i] * p[0] + a.m[4 + i] * p[1] + a.m[8 + i] * p[2] + a.m[12 + i] * w;
}
// a rotation matrix's quaternion (x y z w)
void Quat(const Mat4& a, float q[4]) {
    const float m00 = a.m[0], m11 = a.m[5], m22 = a.m[10], tr = m00 + m11 + m22;
    if (tr > 0) {
        float s = std::sqrt(tr + 1) * 2;
        q[3] = 0.25f * s, q[0] = (a.m[6] - a.m[9]) / s, q[1] = (a.m[8] - a.m[2]) / s, q[2] = (a.m[1] - a.m[4]) / s;
    } else if (m00 > m11 && m00 > m22) {
        float s = std::sqrt(1 + m00 - m11 - m22) * 2;
        q[3] = (a.m[6] - a.m[9]) / s, q[0] = 0.25f * s, q[1] = (a.m[4] + a.m[1]) / s, q[2] = (a.m[8] + a.m[2]) / s;
    } else if (m11 > m22) {
        float s = std::sqrt(1 + m11 - m00 - m22) * 2;
        q[3] = (a.m[8] - a.m[2]) / s, q[0] = (a.m[4] + a.m[1]) / s, q[1] = 0.25f * s, q[2] = (a.m[9] + a.m[6]) / s;
    } else {
        float s = std::sqrt(1 + m22 - m00 - m11) * 2;
        q[3] = (a.m[1] - a.m[4]) / s, q[0] = (a.m[8] + a.m[2]) / s, q[1] = (a.m[9] + a.m[6]) / s, q[2] = 0.25f * s;
    }
}
float Ease(float a, float b, float k) { return a + (b - a) * std::min(1.0f, k); }
float Smooth(float t) { t = std::clamp(t, 0.0f, 1.0f); return t * t * (3 - 2 * t); }

struct State {
    bool placed = false;
    Mat4 to_local = Identity();
    float lift = 0, fold = 0;
    bool up = false;
    int64_t held_until = 0;
    bool trigger_was = false, a_was = false;
    float fan = 0, reel = 0, ember = 1, dim = 0, t = 0;
    // the film on the TV
    bool film = false;
    bool intro = false;
    int64_t film_started = 0, film_skipped = 0;
    float zoom = 0;  // 0: close in front of the eyes, 1: on the TV
    // the sounds: the bulb's hum at the lamp, the same hum faint through the room, the fan's whoosh in its duct
    uint32_t bulb = 0, hum = 0, fan_loop = 0;
    float fan_started = -1;  // g.t when the fan's loop began: the blades turn by its clock
    int64_t next_still = 0;  // a story film's next still for the papers (StillDue)
} g;
std::atomic<bool> g_shown{false};  // read by the game's thread (hooks.cpp: the menus' background film stopped)

constexpr float kFanPass = 60.0f / (kFanRpm * 3), kFanPeak = 0.55f;  // a blade a pass (2.062 s), its whoosh's peak
constexpr uint32_t kRate = 22050;

// the fan's sound, made here (the user: no recording of the game's): each pass a soft whoosh of filtered air, a
// little motor hum under it
const std::vector<int16_t>& FanPcm() {
    static std::vector<int16_t> pcm = [] {
        const uint32_t n = uint32_t(kFanPass * kRate);
        std::vector<int16_t> out(n);
        uint32_t seed = 0x1234567u;
        float lp = 0, lp2 = 0, hp = 0;
        for (uint32_t i = 0; i < n; i++) {
            const float t = float(i) / kRate;
            seed = seed * 1664525u + 1013904223u;
            const float white = float(int32_t(seed)) / 2147483648.0f;
            lp += (white - lp) * 0.12f;            // a darker air
            lp2 += (lp - lp2) * 0.25f;
            const float band = lp2 - hp;
            hp += (lp2 - hp) * 0.02f;              // its rumble taken out
            // the whoosh: up over 0.25 s to its peak, a long fall after
            const float dt = t - kFanPeak;
            const float env = dt < 0 ? std::exp(-dt * dt / (2 * 0.12f * 0.12f)) : std::exp(-dt / 0.45f);
            const float motor = 0.08f * std::sin(2 * kPi * 58 * t) + 0.04f * std::sin(2 * kPi * 116 * t);
            const float v = band * (0.25f + 2.6f * env) + motor * 0.35f;
            out[i] = int16_t(std::clamp(v * 9000.0f, -32767.0f, 32767.0f));
        }
        return out;
    }();
    return pcm;
}

// a point in the room relative to the head (x right, y up, z ahead)
void Relative(const float room_p[3], const xr::EyeView e[2], float out[3]) {
    float p[3];
    Apply(g.to_local, room_p, p);
    const float h[3] = {0.5f * (e[0].pos[0] + e[1].pos[0]), 0.5f * (e[0].pos[1] + e[1].pos[1]), 0.5f * (e[0].pos[2] + e[1].pos[2])};
    const float* q = e[0].quat;
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float right[3] = {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)};
    const float up[3] = {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)};
    const float back[3] = {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)};
    const float d[3] = {p[0] - h[0], p[1] - h[1], p[2] - h[2]};
    out[0] = d[0] * right[0] + d[1] * right[1] + d[2] * right[2];
    out[1] = d[0] * up[0] + d[1] * up[1] + d[2] * up[2];
    out[2] = -(d[0] * back[0] + d[1] * back[1] + d[2] * back[2]);
}

void StopSounds() {
    for (uint32_t* h : {&g.bulb, &g.hum, &g.fan_loop})
        if (*h) sound::StopLoop(*h), *h = 0;
    g.fan_started = -1;
}

// the folder's group and inner transforms (room.js frame loop)
Mat4 FolderGroup(float L) {
    return Translate(kFolderX, kTableY + kFolderBase + kLiftY * L, kFolderZ + (kLiftZ - kFolderZ) * L);
}
Mat4 FolderInner(float L) { return Mul(FolderGroup(L), RotX(-kPi / 2 + (kLiftTilt + kPi / 2) * L)); }
float LiftL() { return g.lift * g.lift * (3 - 2 * g.lift); }

// the CRT's tube face in the room (its centre, facing out of the screen)
Mat4 TvScreen() {
    return Mul(Mul(Translate(kTvX, 0, kTvZ), RotY(kTvRot)), Translate(0, 1.26f + 0.05f, 0.04f + 0.016f));
}

// a ray (room space) against a rectangle of half extents hw, hh in the xy plane of m: true and the hit's uv
bool RayRect(const Mat4& m, float hw, float hh, const float o[3], const float d[3], float& u, float& v) {
    float c[3], n[3], x[3], y[3];
    const float z0[3] = {0, 0, 0}, nz[3] = {0, 0, 1}, ax[3] = {1, 0, 0}, ay[3] = {0, 1, 0};
    Apply(m, z0, c), Apply(m, nz, n, 0), Apply(m, ax, x, 0), Apply(m, ay, y, 0);
    float dn = d[0] * n[0] + d[1] * n[1] + d[2] * n[2];
    if (std::fabs(dn) < 1e-5f) return false;
    float t = ((c[0] - o[0]) * n[0] + (c[1] - o[1]) * n[1] + (c[2] - o[2]) * n[2]) / dn;
    if (t < 0) return false;
    float p[3] = {o[0] + d[0] * t - c[0], o[1] + d[1] * t - c[1], o[2] + d[2] * t - c[2]};
    float px = p[0] * x[0] + p[1] * x[1] + p[2] * x[2], py = p[0] * y[0] + p[1] * y[1] + p[2] * y[2];
    u = px / hw, v = py / hh;
    return std::fabs(u) <= 1 && std::fabs(v) <= 1;
}

Mat4 Invert(const Mat4& a) {  // a rigid transform's inverse
    Mat4 r = Identity();
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) r.m[j * 4 + i] = a.m[i * 4 + j];
    for (int i = 0; i < 3; i++) r.m[12 + i] = -(r.m[i] * a.m[12] + r.m[4 + i] * a.m[13] + r.m[8 + i] * a.m[14]);
    return r;
}

}  // namespace

Mat4 Identity() {
    Mat4 r{};
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1;
    return r;
}
Mat4 Mul(const Mat4& a, const Mat4& b) {
    Mat4 r{};
    for (int c = 0; c < 4; c++)
        for (int i = 0; i < 4; i++) {
            float s = 0;
            for (int k = 0; k < 4; k++) s += a.m[k * 4 + i] * b.m[c * 4 + k];
            r.m[c * 4 + i] = s;
        }
    return r;
}

// only in a test build for now (it fails on the Quest and on PCVR): the ragdoll apk (its package folder) or a
// desktop exe in a folder named ragdoll; the released builds keep the plain theater screen
bool Enabled() {
    static const bool test = [] {
        std::string p = app::ExeDir().string();
        if (const char* b = SDL_GetBasePath()) p += b;
        std::transform(p.begin(), p.end(), p.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        const bool on = p.find("ragdoll") != std::string::npos;
        LOGR("room: %s", on ? "on (the test build)" : "off (the test build alone has it)");
        return on;
    }();
    static const bool off = std::filesystem::exists(app::ExeDir() / "dev_noroom");
    return test && !off && xr::Stereo();
}

void Leave() {
    if (g.placed) StopSounds(), sound::SetGameGain(1);
    g_shown = false;
    g.placed = false;
}

void Update(float dt) {
    dt = std::clamp(dt, 0.0f, 0.1f);
    g.t += dt;
    const int64_t now = NowMs();
    xr::EyeView e[2];
    if (!xr::RenderEye(0, e[0]) || !xr::RenderEye(1, e[1])) return;
    const float head[3] = {0.5f * (e[0].pos[0] + e[1].pos[0]), 0.5f * (e[0].pos[1] + e[1].pos[1]),
                           0.5f * (e[0].pos[2] + e[1].pos[2])};
    if (!g.placed) {
        // the player's chair under the head, the table ahead (the head's level heading), the floor under the eyes:
        // the real floor where the runtime knows it (pcvr's stage), else a standing eye's height under the head
        const float* q = e[0].quat;
        float fx = -2 * (q[0] * q[2] + q[3] * q[1]), fz = -(1 - 2 * (q[0] * q[0] + q[1] * q[1]));
        float yaw = std::atan2(-fx, -fz);
        float eye = kStandingEye, h = 0;
        if (xr::HeadHeight(h) && h > 0.8f && h < 2.3f) eye = h;
        if (eye < 1.35f) eye = kSeatedEye;
        g.to_local = Mul(Mul(Translate(head[0], head[1] - eye, head[2]), RotY(yaw)), Translate(0, 0, -kEyeZ));
        g.placed = true;
        g.lift = g.fold = 0, g.up = false;
        LOGR("room: placed around the head (eyes %.2f m over its floor, yaw %.0f deg)", eye, yaw * 57.3f);
    }
    const Mat4 to_room = Invert(g.to_local);
    // the right pointer in the room: the folder lifts when pointed at, a trigger or A press keeps it up
    float o[3], d[3], trig = 0;
    bool a = false, aimed = xr::RightAim(o, d, trig, a);
    bool over = false, down_hit = false;
    if (aimed) {
        float ro[3], rd[3], u, v;
        Apply(to_room, o, ro), Apply(to_room, d, rd, 0);
        // the open folder (both pages) as it is now
        over = RayRect(FolderInner(LiftL()), kPageW, kPageH / 2, ro, rd, u, v);
        Mat4 btn;
        float bs;
        if (DownButton(btn, bs)) down_hit = RayRect(btn, bs / 2, bs / 2, ro, rd, u, v);
    }
    const bool press = (trig > 0.5f && !g.trigger_was) || (a && !g.a_was);
    g.trigger_was = trig > 0.5f, g.a_was = a;
    bool film_now = false, intro = false;
    int64_t started = 0, skipped = 0;
    film_now = game::RoomFilm(intro, started, skipped);
    if (!film_now) {
        if (press && down_hit) g.up = false, g.held_until = 0;
        else if (press && over && !g.up) g.up = true;
        if (over) g.held_until = now + kHoldMs;
    }
    g.lift = Ease(g.lift, g.up || now < g.held_until ? 1.0f : 0.0f, dt * 4);
    g.fold = Ease(g.fold, g.up ? 1.0f : 0.0f, dt * 4);
    // a film: on the TV; an intro starts close and backs away as it plays, quickly once skipped
    if (film_now && (!g.film || started != g.film_started)) {
        g.film_started = started, g.intro = intro;
        g.zoom = intro ? 0.0f : 1.0f;
    }
    g.film = film_now;
    g.film_skipped = skipped;
    if (g.film) {
        if (skipped) g.zoom = std::min(1.0f, g.zoom + dt / kSkipSeconds);
        else if (g.intro) g.zoom = std::min(1.0f, g.zoom + dt / kIntroSeconds);
    }
    g.dim = Ease(g.dim, g.film ? 1.0f : 0.0f, dt * 1.5f);
    // the menus' music heard only with the folder up (the user); films as they are
    sound::SetGameGain(g.film ? 1.0f : std::clamp(LiftL() * 1.25f, 0.0f, 1.0f));
    g_shown = true;
    // the sounds: started with the room, moved with the head each frame (the fan's blades by its loop's clock)
    if (!g.bulb) {
        const unsigned char* d;
        size_t n;
        if (Asset("hum.pcm", d, n)) {
            g.bulb = sound::StartLoop(reinterpret_cast<const int16_t*>(d), uint32_t(n / 2), kRate, 0.55f);
            g.hum = sound::StartLoop(reinterpret_cast<const int16_t*>(d), uint32_t(n / 2), kRate, 0.12f);
        }
        const auto& fan = FanPcm();
        g.fan_loop = sound::StartLoop(fan.data(), uint32_t(fan.size()), kRate, 0.35f);
        if (g.fan_loop) g.fan_started = g.t;
    }
    {
        const float lamp[3] = {0, 2.23f, 0}, duct[3] = {0, 3.75f, 0};
        float rel[3];
        Relative(lamp, e, rel), sound::SetLoop(g.bulb, rel, 0.55f * (1 - g.dim * 0.8f));
        const float near[3] = {0, 0, 0.5f};
        sound::SetLoop(g.hum, near, 0.12f);
        Relative(duct, e, rel), sound::SetLoop(g.fan_loop, rel, 0.35f);
    }
    if (g.fan_started >= 0) g.fan = -kPi / 2 - (g.t - g.fan_started - kFanPeak) / kFanPass * (2 * kPi / 3);
    else g.fan -= kFanRpm / 60 * 2 * kPi * dt;
    g.reel -= (g.film ? 2.2f : 0.6f) * dt;
    g.ember = 0.7f + 0.3f * std::sin(g.t * 1.43f) + 0.08f * std::sin(g.t * 10.3f);
}

const Mat4& ToLocal() { return g.to_local; }
float Time() { return g.t; }
bool Shown() { return g_shown.load(std::memory_order_relaxed) && Enabled(); }

bool StillDue() {
    // a story film on the TV (not the logos, not skipped), from 2.5 s in, one every 6 s
    if (!g.film || g.intro || g.film_skipped || g.zoom < 1) return false;
    const int64_t now = NowMs();
    if (now - g.film_started < 2500 || now < g.next_still) return false;
    g.next_still = now + 6000;
    return true;
}

Mat4 PartMatrix(int part, const Mat4& pivot) {
    switch (part) {
        case 1: return Mul(Translate(pivot.m[12], pivot.m[13], pivot.m[14]), RotY(g.fan));
        case 2: return FolderInner(LiftL());
        case 3: return Mul(FolderInner(LiftL()), RotY(-kFold * g.fold * LiftL()));
        case 5: return Mul(pivot, RotY(g.reel));
        default: return pivot;
    }
}

float Ember() { return g.ember; }
float Dim() { return g.dim; }
void TvColour(float rgb[3]) {
    // a cold picture's light, flickering a little with the cuts
    float f = 0.85f + 0.15f * std::sin(g.t * 7.1f) * std::sin(g.t * 2.3f);
    rgb[0] = 0.55f * f, rgb[1] = 0.62f * f, rgb[2] = 0.78f * f;
}

static void ToQuad(const Mat4& room_m, float pos[3], float quat[4]) {
    Mat4 m = Mul(g.to_local, room_m);
    pos[0] = m.m[12], pos[1] = m.m[13], pos[2] = m.m[14];
    Quat(m, quat);
}

bool ScreenQuad(float pos[3], float quat[4], float size[2]) {
    if (!g.placed) return false;
    if (g.film) {
        // on the TV's tube, or (an intro) on its way there from close in front of the eyes
        float ap[3], aq[4];
        ToQuad(TvScreen(), ap, aq);
        if (g.zoom >= 1) {
            std::memcpy(pos, ap, 12), std::memcpy(quat, aq, 16);
            size[0] = kScreenW, size[1] = kScreenW * 9 / 16;
            return true;
        }
        xr::EyeView e[2];
        if (!xr::RenderEye(0, e[0]) || !xr::RenderEye(1, e[1])) return false;
        // close: kNearDistance ahead of the head along the line to the TV, facing it, kNearWidth wide
        const float head[3] = {0.5f * (e[0].pos[0] + e[1].pos[0]), 0.5f * (e[0].pos[1] + e[1].pos[1]),
                               0.5f * (e[0].pos[2] + e[1].pos[2])};
        float dir[3] = {ap[0] - head[0], ap[1] - head[1], ap[2] - head[2]};
        float l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        const float k = Smooth(g.zoom);
        const float dist = kNearDistance + (l - kNearDistance) * k;
        for (int i = 0; i < 3; i++) pos[i] = head[i] + dir[i] / std::max(l, 1e-3f) * dist;
        std::memcpy(quat, aq, 16);  // already facing the player's side of the room
        size[0] = kNearWidth + (kScreenW - kNearWidth) * k, size[1] = size[0] * 9 / 16;
        return true;
    }
    // the menus: on the open folder once it's up
    const float L = LiftL();
    if (L < 0.6f) return false;
    Mat4 m = Mul(FolderInner(L), Translate(0, 0, 0.003f));
    ToQuad(m, pos, quat);
    size[0] = 2 * kPageW - 0.02f, size[1] = size[0] * 9 / 16;
    return true;
}

bool PanelQuad(float pos[3], float quat[4], float size[2]) {
    // an update's progress (pcvr): the panel on the TV, the game's menu stays on the folder
    if (g.placed && host::Updating() && !g.film) {
        ToQuad(TvScreen(), pos, quat);
        size[0] = kScreenW, size[1] = kScreenW * 9 / 16;
        return true;
    }
    // the co-op panel (beside the game's menu, xr.cpp): on the folder's right page, over the menu's right half
    const float L = LiftL();
    if (!g.placed || g.film || L < 0.6f) return false;
    Mat4 m = Mul(Mul(FolderInner(L), RotY(-kFold * g.fold * L)), Translate(kPageW / 2, 0, 0.006f));
    ToQuad(m, pos, quat);
    size[0] = kPageW - 0.01f, size[1] = size[0] * 9 / 16;
    return true;
}

bool DownButton(Mat4& at, float& size) {
    const float L = LiftL();
    if (!g.up || L < 0.9f || g.film) return false;
    // the right page's top right corner, just over its top edge (clear of the game's screen)
    at = Mul(Mul(FolderInner(L), RotY(-kFold * g.fold * L)), Translate(kPageW - 0.02f, kPageH / 2 + 0.02f, 0.004f));
    size = 0.03f;
    return true;
}

}  // namespace room
