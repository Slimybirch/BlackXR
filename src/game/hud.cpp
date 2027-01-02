// 2D is drawn 640x480 and shown as wide as the output. The game narrows its Flash menus itself; what its own 2D
// layer draws gets x' = x * narrow + anchor * spare width: HUD parts by their component's anchor, the rest 4:3 in
// the middle.
#include <set>
#include <fstream>
#include <filesystem>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <vector>

#include "core/log.h"
#include "xr.h"
#include "app/app.h"
#include "common/aspect.h"
#include "common/options.h"
#include "game/layout.h"
#include "game/onslaught.h"
#include "xdk/d3d8.h"
#include "xdk/hle.h"

namespace d3d {
void Overlay(bool on);
void OverlayPlace(int place);  // d3d8.cpp
}
namespace game { bool VrHudMagCount(int& rounds, int& rest, int* size = nullptr); }  // vr_reload.cpp

using namespace kernel;
using namespace layout;

namespace {

constexpr uint32_t kAnchors = 0x2AD968;  // x, y share of the safe area per anchor id
constexpr uint32_t kAnchorSize = 8;
constexpr uint32_t kTaller = 0x2AD9BC;   // frame height the game gives the middle anchors on a widescreen
// return addresses
constexpr uint32_t kFromHud = 0x13C02F;
constexpr uint32_t kFromFlash = 0x121E82;
constexpr uint32_t kFromHost = 0xFFFFFFF0;
constexpr uint32_t kTitleFade = 0xD71A0;  // draw callback of the level title card's full screen rectangle
// the crosshair's draw callback: of the items at the centre (dev_huditems), the one whose hiding took the dot away
// (dev_hidecb, headset shot 2026-11-24); its frame is the full 4:3 one (1.333)
constexpr uint32_t kCrosshair = 0xD9480;
constexpr float kOff = -1;
constexpr float kCentre = 0.5f;

float g_anchor = kOff;
float g_width = 640;
// vr (user 2026-11-26: the hud's edges were too far out to read): each of the player's hud items pulled toward the
// middle by its anchor (the game's x, y share of the screen: its corner stays its corner, nearer) and made bigger
// about it. -1: not a hud item now
// (user: in 35-50% of the way; across, the top corners' items meet sooner: 0.72 had health and ammo touching)
// (2026-11-26: 0.78, 0.55 too close in; out 25%)
constexpr float kVrPullX = 0.975f, kVrPullY = 0.69f, kVrGrow = 1.25f, kVrPullBottom = 0.35f, kVrLow = 0.62f, kVrLift = 0.25f;  // (x 0.7: health under ammo, shot)
constexpr float kVrGrowMiddle = kVrGrow * 0.6f;  // the middle's crosshair and title fade (HudItem)
// the middle's texts: the objectives, the mission's, the fire mode's (user 2026-11-26: half again, in the way)
constexpr float kVrGrowText = kVrGrowMiddle * 0.5f;
// the lines of text (objectives, hints, checkpoints: user 2026-12-23, smaller and out of the way): their size, and where
// the objectives' top would sit (0.5 the middle: their lines at 0.74 to 0.81), and a hint's own line, 402 of the 480
constexpr float kVrGrowLine = 0.7f, kVrLineTop = 0.62f, kVrLineHint = 0.86f, kVrHintY = 402.0f / 480.0f;
bool g_vr_line = false;
float g_vr_ax = -1, g_vr_ay = -1, g_vr_grow = kVrGrow;
uint32_t g_vr_cb = 0;  // the hud item drawing (its draw callback)
// WRIST HUD (user 2026-12-23; the way from blackVR, MIT, Daniele Pusceddu): the game's own health bar and round counts
// drawn on planes of their own, bent round the inside of the left wrist and by the magazine or gun looked at
// (vr_gun.cpp VrHudPlane). Their points are centred in the screen here, the renderer puts the screen there.
// 0 the head's plane, 1 the wrist's, 2 the ammunition's
int g_place = 0;
struct Box { float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f; };
Box g_box[3], g_boxing[3];  // each group's extent, the last frame's and this one's
uint32_t g_hud = 0;  // the player's HUD while its list draws
bool g_overlay = false;  // a 2d layer over the whole screen is open: its draws go on the vr hud plane
float g_inset = 0;   // 640x480 pixels a sprite's uv is pulled in by at each edge

// The game takes the screen's shape once at boot: its flag, the view and the Flash stage follow the output.
// View width: the game's 1 on 4:3 and 1.2 on 16:9, past that the 16:9 height of view is kept
void FollowOutput() {
    uint32_t display = R32(kDisplay);
    uint32_t ui = R32(kUi);
    if (!display) return;
    float k = game::Narrow();
    G<uint8_t>(display + kDisplayWidescreen) = game::Wide();
    G<float>(display + kDisplayViewWidth) = std::max(0.4f + 0.6f / k, 0.9f / k);
    G<float>(display + kDisplayAspect) = game::Aspect();
    G<float>(kStageX) = 320 * (1 / k - 1);
    if (ui) G<float>(ui + kStageScaleX) = float(int32_t(R32(display + kDisplayWidth))) / 640 * k;
}

// An emitter's points, eax: x, y pairs, each drawn at itself plus the offset at [esp+4]. Moved for the call, not
// in the vertex buffer: strips are joined there with copies of vertices. Centred, a point on a screen side stays
template <typename F>
void Emit(X86Context& ctx, uint8_t* base, uint32_t count, F emit) {
    if (g_place && xr::Active()) {
        static std::vector<float> vs;
        uint32_t pts = ctx.eax;
        const float off = G<float>(R32(ctx.esp + 4)), w = g_width, h = g_width * 0.75f;
        const Box& b = g_box[g_place];
        const bool known = b.x1 >= b.x0;
        Box& to = g_boxing[g_place];
        vs.resize(count * 2);
        for (uint32_t i = 0; i < count; i++) {
            float &x = G<float>(pts + i * 8), &y = G<float>(pts + i * 8 + 4);
            vs[i * 2] = x, vs[i * 2 + 1] = y;
            to.x0 = std::min(to.x0, x + off), to.x1 = std::max(to.x1, x + off), to.y0 = std::min(to.y0, y), to.y1 = std::max(to.y1, y);
            x += known ? w * 0.5f - (b.x0 + b.x1) * 0.5f : 1e5f, y += known ? h * 0.5f - (b.y0 + b.y1) * 0.5f : 1e5f;
        }
        emit(ctx, base);
        for (uint32_t i = 0; i < count; i++) G<float>(pts + i * 8) = vs[i * 2], G<float>(pts + i * 8 + 4) = vs[i * 2 + 1];
        return;
    }
    if (g_vr_ax >= 0 && xr::Active()) {
        // the hud item's points about its anchor: the anchor pulled in, the item grown about it
        static std::vector<float> vs;
        uint32_t pts = ctx.eax;
        float off = G<float>(R32(ctx.esp + 4));
        float w = g_width, h = g_width * 0.75f;
        float ax = g_vr_ax * w, ay = g_vr_ay * h;
        // (the bottom middle's items, the objective lines and the tips, pulled up further: at kVrPullY they sat out
        // of view under the lenses, user 2026-11-27)
        const float pull_y = g_vr_ax == kCentre && g_vr_ay > 0.9f ? kVrPullBottom : kVrPullY;
        // (an objective's lines are at 82, 107 and 132 of the 480 under a top anchor, a hint's at 402 under the same)
        // (Onslaught's score over them all, above 70, stays at the top)
        const bool lines = g_vr_line && count && G<float>(pts + 4) - ay > h * 70 / 480;
        const float grow = lines ? kVrGrowLine : g_vr_grow;
        float line = kVrLineTop;
        if (count && G<float>(pts + 4) > h * 0.5f) line = kVrLineHint - (kVrHintY - ay / h) * kVrGrowLine;
        float nx = w * 0.5f + (ax - w * 0.5f) * kVrPullX, ny = lines ? h * line : h * 0.5f + (ay - h * 0.5f) * pull_y;
        vs.resize(count * 2);
        for (uint32_t i = 0; i < count; i++) {
            float& x = G<float>(pts + i * 8);
            float& y = G<float>(pts + i * 8 + 4);
            vs[i * 2] = x, vs[i * 2 + 1] = y;
            x = nx + (x + off - ax) * grow - off;
            y = ny + (y - ay) * grow;
        }
        // no hud text under the lenses (user 2026-11-27: the objective lines and tips sat too low to see, at any
        // anchor): whatever reaches into the lower part (past kVrLow of the height) goes up by one fixed amount, the
        // same for every line, so lines keep their spacing (each clamped to one height had them all on one line)
        if (g_vr_cb != kCrosshair && count && !lines) {
            float low = -1e9f;
            for (uint32_t i = 0; i < count; i++) low = std::max(low, G<float>(pts + i * 8 + 4));
            if (low > h * kVrLow)
                for (uint32_t i = 0; i < count; i++) G<float>(pts + i * 8 + 4) -= h * kVrLift;
        }
        emit(ctx, base);
        for (uint32_t i = 0; i < count; i++) G<float>(pts + i * 8) = vs[i * 2], G<float>(pts + i * 8 + 4) = vs[i * 2 + 1];
        return;
    }
    if (g_anchor < 0) return emit(ctx, base);
    static std::vector<float> saved;
    uint32_t points = ctx.eax;
    float offset = G<float>(R32(ctx.esp + 4));
    saved.resize(count);
    for (uint32_t i = 0; i < count; i++) {
        float& x = G<float>(points + i * 8);
        float at = (saved[i] = x) + offset;
        if (g_anchor == kCentre && (at <= 0 || at >= g_width)) continue;
        x = at * game::Narrow() + g_anchor * g_width * (1 - game::Narrow()) - offset;
    }
    emit(ctx, base);
    for (uint32_t i = 0; i < count; i++) G<float>(points + i * 8) = saved[i];
}

// quads bound for the wrist, cut across into strips so that they bend (the renderer bends corners, not lines): each
// strip its own call, a quad outside it left without width
template <typename F>
void EmitBent(X86Context& ctx, uint8_t* base, uint32_t quads, bool textured, F emit) {
    constexpr float kStrip = 7;  // the screen's pixels
    float* p = &G<float>(ctx.eax);
    float* t = textured ? &G<float>(R32(ctx.esp + 0xC)) : nullptr;
    std::vector<float> ps(p, p + quads * 4), ts;
    if (t) ts.assign(t, t + quads * 4);
    float lo = 1e9f, hi = -1e9f;
    for (uint32_t q = 0; q < quads; q++) lo = std::min({lo, p[q * 4], p[q * 4 + 2]}), hi = std::max({hi, p[q * 4], p[q * 4 + 2]});
    const int n = std::clamp(int(std::ceil((hi - lo) / kStrip)), 1, 48);
    const X86Context from = ctx;
    uint32_t args[8];
    for (uint32_t i = 0; i < 8; i++) args[i] = R32(ctx.esp + i * 4);
    for (int k = 0; k < n; k++) {
        const float a = lo + (hi - lo) * float(k) / float(n), b = lo + (hi - lo) * float(k + 1) / float(n);
        bool any = false;
        for (uint32_t q = 0; q < quads; q++) {
            const float x0 = ps[q * 4], x1 = ps[q * 4 + 2], d = x1 - x0;
            float s0 = 0, s1 = 0;
            if (std::fabs(d) > 1e-4f) {
                s0 = std::clamp((a - x0) / d, 0.0f, 1.0f), s1 = std::clamp((b - x0) / d, 0.0f, 1.0f);
                if (d < 0) std::swap(s0, s1);
            }
            any |= s1 != s0;
            p[q * 4] = x0 + d * s0, p[q * 4 + 2] = x0 + d * s1;
            if (t) t[q * 4] = ts[q * 4] + (ts[q * 4 + 2] - ts[q * 4]) * s0, t[q * 4 + 2] = ts[q * 4] + (ts[q * 4 + 2] - ts[q * 4]) * s1;
        }
        if (!any && k + 1 < n) continue;
        ctx = from;
        for (uint32_t i = 0; i < 8; i++) W32(ctx.esp + i * 4, args[i]);
        Emit(ctx, base, quads * 2, emit);
    }
    std::copy(ps.begin(), ps.end(), p);
    if (t) std::copy(ts.begin(), ts.end(), t);
}

// Upscaled, a sprite's outer pixels sample up to half a texel past its edge texels and the filter blends in what lies
// next to it in the HUD texture (thin lines); its uv is pulled in to where 480p samples
float PullIn(float from, float to, float length) {
    if (length <= 0) return from;
    return from + (to - from) / length * g_inset;
}

// corner b's u and v lie across the quad from corner a's
void InsetQuads(const float* xy, float* uv, uint32_t quads) {
    for (uint32_t q = 0; q < quads; q++, xy += 4, uv += 4) {
        float w = std::fabs(xy[2] - xy[0]);
        float h = std::fabs(xy[3] - xy[1]);
        float u = uv[0];
        float v = uv[1];
        uv[0] = PullIn(u, uv[2], w);
        uv[1] = PullIn(v, uv[3], h);
        uv[2] = PullIn(uv[2], u, w);
        uv[3] = PullIn(uv[3], v, h);
    }
}

// the point of a 4 point strip sharing point i's other coordinate, -1 if none
int Partner(const float* uv, int i, int axis) {
    int other = 1 - axis;
    for (int j = 0; j < 4; j++) {
        bool shares = uv[j * 2 + other] == uv[i * 2 + other];
        if (shares && uv[j * 2 + axis] != uv[i * 2 + axis]) return j;
    }
    return -1;
}

// a rotated sprite: each point's u moves toward the point sharing its v, and v toward the one sharing its u
void InsetStrip(const float* xy, float* uv) {
    float in[8];
    std::copy(uv, uv + 8, in);
    for (int i = 0; i < 4; i++) {
        for (int axis = 0; axis < 2; axis++) {
            int j = Partner(in, i, axis);
            if (j < 0) continue;
            float length = std::hypot(xy[j * 2] - xy[i * 2], xy[j * 2 + 1] - xy[i * 2 + 1]);
            uv[i * 2 + axis] = PullIn(in[i * 2 + axis], in[j * 2 + axis], length);
        }
    }
}

// An emitter's uv pairs at [esp+0xC], put back after the call: the game's own tables hold them
struct SavedUv {
    float* uv;
    std::vector<float> saved;
    SavedUv(X86Context& ctx, uint32_t pairs) : uv(&G<float>(R32(ctx.esp + 0xC))), saved(uv, uv + pairs * 2) {}
    ~SavedUv() { std::copy(saved.begin(), saved.end(), uv); }
};

}  // namespace

// textured quads and solid quads, two corners each
X86_EXTERN_FUNC(__imp__sub_000D6C00);

namespace {

enum class Film { None, Shown, Menu };
Film g_film = Film::None;

Film CurrentFilm() {
    uint32_t game = R32(kGame);
    uint32_t film = game ? R32(game + kCurrentFilm) : kFilms;
    bool menu = film < kFilms && G<uint8_t>(kFilmTable + film * kFilmEntry + kFilmBehindMenu);
    return menu ? Film::Menu : Film::Shown;
}

// corners are x, y pairs: x (axis 0) or y (axis 1) scaled about the middle
void ScaleQuad(float* q, int axis, float scale) {
    float middle = (q[axis] + q[axis + 2]) / 2;
    q[axis] = middle + (q[axis] - middle) * scale;
    q[axis + 2] = middle + (q[axis + 2] - middle) * scale;
}

}  // namespace

// The film quad covers the frame, shown as wide as the output. A menu's film stays stretched, no wider than 16:9.
// Filled, a film is made taller about the middle so it fills the screen, top and bottom cut; else narrowed to 4:3
X86_FUNC(sub_000D6C00) {
    uint32_t quads = R32(ctx.esp + 8);
    if (g_film == Film::None && g_inset > 0) {
        SavedUv uv(ctx, quads * 2);
        InsetQuads(&G<float>(ctx.eax), uv.uv, quads);
        if (g_place == 1) return EmitBent(ctx, base, quads, true, __imp__sub_000D6C00);
        return Emit(ctx, base, quads * 2, __imp__sub_000D6C00);
    }
    if (g_film == Film::None && g_place == 1) return EmitBent(ctx, base, quads, true, __imp__sub_000D6C00);
    if (g_film == Film::None || !game::Wide()) return Emit(ctx, base, quads * 2, __imp__sub_000D6C00);
    float* q = &G<float>(ctx.eax);
    float saved[4] = {q[0], q[1], q[2], q[3]};
    if (g_film == Film::Menu) ScaleQuad(q, 0, std::min(1.0f, 16.0f / 9.0f / game::Aspect()));
    else if (game::Opt().fmv_scale == 0) ScaleQuad(q, 1, 1 / game::Narrow());
    else ScaleQuad(q, 0, game::Narrow());
    __imp__sub_000D6C00(ctx, base);
    std::copy(saved, saved + 4, q);
}
X86_EXTERN_FUNC(__imp__sub_001217C0);
X86_FUNC(sub_001217C0) {
    g_film = CurrentFilm();
    __imp__sub_001217C0(ctx, base);
    g_film = Film::None;
}
X86_EXTERN_FUNC(__imp__sub_000D6AA0);
X86_FUNC(sub_000D6AA0) {
    if (g_place == 1) return EmitBent(ctx, base, R32(ctx.esp + 8), false, __imp__sub_000D6AA0);
    Emit(ctx, base, R32(ctx.esp + 8) * 2, __imp__sub_000D6AA0); }
// textured strip
X86_EXTERN_FUNC(__imp__sub_000D6850);
X86_FUNC(sub_000D6850) {
    uint32_t points = R32(ctx.esp + 8);
    if (points != 4 || g_inset <= 0) return Emit(ctx, base, points, __imp__sub_000D6850);
    SavedUv uv(ctx, points);
    InsetStrip(&G<float>(ctx.eax), uv.uv);
    Emit(ctx, base, points, __imp__sub_000D6850);
}

// Begin. Left alone: the Flash player's, the host's, a smaller target's
X86_EXTERN_FUNC(__imp__sub_000D99A0);
X86_FUNC(sub_000D99A0) {
    uint32_t from = R32(ctx.esp);
    uint32_t display = R32(kDisplay);
    FollowOutput();
    __imp__sub_000D99A0(ctx, base);
    std::lock_guard<std::recursive_mutex> lock(d3d::Lock());
    uint32_t width = d3d::State().viewport.w;
    bool screen = display && width == R32(display) && from != kFromFlash && from != kFromHost;
    g_anchor = screen && game::Wide() ? kCentre : kOff;
    g_width = float(width);
    bool native = from != kFromFlash && from != kFromHost;
    g_inset = native ? std::max(0.0f, 0.5f - 0.5f / app::RenderScale(480)) : 0;
    g_overlay = display && width == R32(display) && from != kFromHost;
    if (g_overlay) d3d::Overlay(true);
}

// End
X86_EXTERN_FUNC(__imp__sub_000D3740);
X86_FUNC(sub_000D3740) {
    g_anchor = kOff;
    g_vr_ax = g_vr_ay = -1;
    g_inset = 0;
    __imp__sub_000D3740(ctx, base);
    // after: the layer's sprites may flush at its end
    if (g_overlay) d3d::Overlay(false);
    g_overlay = false;
}

// HUD and its components
constexpr uint32_t kHudList = 0x40;
constexpr uint32_t kHudComponents = 0xA0;
constexpr uint32_t kComponentFrame = 4;
constexpr uint32_t kComponentNext = 8;
constexpr uint32_t kComponentAnchor = 0x10;
// list item and its frame
constexpr uint32_t kItemFrame = 0x40;
constexpr uint32_t kItemCallback = 0x44;
constexpr uint32_t kFrameHeight = 0xC;

namespace game {
bool VrHudWorn() { return xr::Active() && Opt().vr_wrist_hud; }
}
namespace {
// the game's batch of quads (its count, the call that draws and empties it: blackVR's find): drawn before the place
// changes, as it joins items
constexpr uint32_t kQuads = 0x2F3710, kFlush = 0xD4C50;
void SetPlace(X86Context& ctx, int place) {
    if (place == g_place) return;
    if (R32(kQuads)) {
        X86Context was = ctx;
        CallGuest(ctx, kFlush, {});
        ctx = was;
    }
    g_place = place;
    d3d::OverlayPlace(place);
}
}  // namespace
namespace game {
// ons_hud.cpp: its own words beside the game's counts stay before the head; returns the place to go back to
int HudPlace(X86Context& ctx, int place) {
    const int was = g_place;
    SetPlace(ctx, place);
    return was;
}
}  // namespace game

// List draw, ecx the list
X86_EXTERN_FUNC(__imp__sub_000DA4B0);
X86_FUNC(sub_000DA4B0) {
    bool hud = R32(ctx.esp) == kFromHud;
    g_hud = hud ? ctx.ecx - kHudList : 0;
    // the clip's row of fifteen little rounds (items 0x2E2548, 0x50 each, their colour's alpha +0x24: 1 lit, 0.2 not)
    // drawn as the held magazine's, the game's own put back after
    constexpr uint32_t kRow = 0x2E2548 + 0x24, kRowStep = 0x50;
    float row[15];
    int rounds = 0, rest = 0, size = 0;
    const bool held = hud && game::VrHudWorn() && game::VrHudMagCount(rounds, rest, &size) && size > 0;
    for (int k = 0; held && k < 15; k++) {
        float& a = G<float>(kRow + uint32_t(k) * kRowStep);
        row[k] = a, a = k < (size <= 15 ? rounds : (rounds * 15 + size - 1) / size) ? 1.0f : 0.2f;
    }
    __imp__sub_000DA4B0(ctx, base);
    for (int k = 0; held && k < 15; k++) G<float>(kRow + uint32_t(k) * kRowStep) = row[k];
    SetPlace(ctx, 0);
    if (hud)
        for (int i = 1; i < 3; i++) {
            if (g_boxing[i].x1 >= g_boxing[i].x0) g_box[i] = g_boxing[i];
            g_boxing[i] = {};
        }
    g_hud = 0;
}

namespace {

// when the player's HUD last drew an item, hidden by the player or not: the game shows it while the player is in the
// level, a hint's pause too, and not over a cutscene or a loading screen
std::atomic<int64_t> g_hud_ms{0};

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

}  // namespace

namespace game {
// ons_hud.cpp: the hud item drawing now, its anchor (vr; -1 none)
float HudItemAnchorX() { return g_vr_ax; }
float HudItemAnchorY() { return g_vr_ay; }
void VrNoBlur();  // vr_body.cpp: the screen blur off in the headset
// native/touch.cpp: the touch controls stay up over a hint's pause, which stops the look as a cutscene does
bool HudShown() { return NowMs() - g_hud_ms.load(std::memory_order_relaxed) < 250; }
}  // namespace game

// A list's item before it draws, ebx. Hidden, the HUD draws only the title card's fade: false skips the callback
bool HudItem(X86Context& ctx, uint8_t*) {
    // the level's title card in the headset: its letters only, not the black square it draws behind them over the
    // world (user 2026-11-27; the rect draws all through play, clear after the card)
    if (xr::Active() && R32(ctx.ebx + kItemCallback) == kTitleFade) return false;
    // and no blur while a hint pauses the game (the look's tick, which clears it in play, doesn't run then)
    if (xr::Active() && g_hud) game::VrNoBlur();
    if (g_hud && R32(ctx.ebx + kItemCallback) != kTitleFade) g_hud_ms.store(NowMs(), std::memory_order_relaxed);
    if (g_hud && game::g_hide_hud && R32(ctx.ebx + kItemCallback) != kTitleFade) return false;
    if (g_hud && xr::Active()) {
        uint32_t cb = R32(ctx.ebx + kItemCallback);
        // dev_huditems: each item's draw callback once, with its frame's first floats (finding the crosshair's)
        static const bool list = std::filesystem::exists(app::ExeDir() / "dev_huditems");
        static std::set<uint32_t> seen;
        if (list && seen.insert(cb).second) {
            uint32_t f = R32(ctx.ebx + kItemFrame);
            LOGR("hud item: callback 0x%X frame %.3f %.3f %.3f %.3f", cb, f ? G<float>(f) : 0, f ? G<float>(f + 4) : 0,
                 f ? G<float>(f + 8) : 0, f ? G<float>(f + 12) : 0);
        }
        // the game's crosshair: the barrel's reticle in its place (vr_gun.cpp VrReticle). dev_hidecb: a callback
        // (hex) hidden, for finding it
        static const uint32_t hide = [] {
            std::ifstream in(app::ExeDir() / "dev_hidecb");
            uint32_t v = 0;
            in >> std::hex >> v;
            return v;
        }();
        if (hide && cb == hide) return false;
    }
    uint32_t frame = R32(ctx.ebx + kItemFrame);
    float anchor = kCentre, anchor_y = kCentre;
    int place = 0;
    uint32_t part = 0;
    for (uint32_t c = g_hud ? R32(g_hud + kHudComponents) : 0; c; c = R32(c + kComponentNext)) {
        if (R32(c + kComponentFrame) != frame) continue;
        part = R32(c);
        // (the health bar, its frame and the health packs; the rounds, the reserve and the grenades)
        if (part == 0x290F90 || part == 0x290FC4 || part == 0x290FB8) place = 1;
        else if (part == 0x290F28) place = 2;
        anchor = G<float>(kAnchors + R32(c + kComponentAnchor) * kAnchorSize);
        anchor_y = G<float>(kAnchors + R32(c + kComponentAnchor) * kAnchorSize + 4);
        if (float& height = G<float>(frame + kFrameHeight); height == G<float>(kTaller)) height = 1;
    }
    // (onslaught's BLIND: no health, no rounds; its own words stay)
    if (place && xr::Active() && onslaught::Cursed(onslaught::uBlind)) return false;
    if (g_anchor != kOff) g_anchor = anchor;
    // (the player's hud only, drawn to the screen: menus and the title cards keep their places)
    bool on_screen = R32(kDisplay) && g_width == float(R32(R32(kDisplay)));
    if (g_hud && xr::Active() && on_screen) g_vr_ax = std::clamp(anchor, 0.0f, 1.0f), g_vr_ay = std::clamp(anchor_y, 0.0f, 1.0f);
    else g_vr_ax = g_vr_ay = -1;
    SetPlace(ctx, g_hud && on_screen && game::VrHudWorn() ? place : 0);
    // the middle's items (the objective, mission and fire mode texts) their own size, apart from the corners' (user
    // 2026-11-26: they followed the hud's growth; 40% smaller, then half that)
    const uint32_t cb = R32(ctx.ebx + kItemCallback);
    g_vr_cb = cb;
    const bool middle = g_vr_ax == kCentre && g_vr_ay > 0.2f && g_vr_ay < 0.8f;
    g_vr_grow = !middle ? kVrGrow : cb == kCrosshair || cb == kTitleFade ? kVrGrowMiddle : kVrGrowText;
    g_vr_line = g_vr_ax == kCentre && !middle && (cb == 0x1355B0 || cb == 0x135370);
    {
        static std::set<std::pair<uint32_t, int>> told;
        if (g_vr_ax >= 0 && told.size() < 40 && told.insert({cb, int(g_vr_ay * 100)}).second)
            LOGR("hud: item 0x%X anchor %.2f %.2f, grown %.2f", cb, g_vr_ax, g_vr_ay, g_vr_grow);
    }
    return true;
}

// Every in-game hint is set by one function, its number in eax, its text HINT_INGAME_<number> (ret 8). The game stops
// under a blur till A for the five in its table (0x28AA80: the health packs', the hit ring's, the heartbeat's): never
// set in the headset (user 2026-12-23: "needs to go completely"; blackVR's way, MIT). The rest are lines and stay
X86_EXTERN_FUNC(__imp__sub_0012B3C0);
X86_FUNC(sub_0012B3C0) {
    if (xr::Active())
        for (uint32_t i = 0; i < 5; i++)
            if (R32(0x28AA80 + i * 4) == ctx.eax) {
                LOGR("hud: the stopping hint %u not shown", ctx.eax);
                ctx.esp += 12;
                return;
            }
    __imp__sub_0012B3C0(ctx, base);
}

namespace game {
// the game's crosshair colour as last drawn (the dot's: black over things that burn, red enemies, blue objectives,
// green friends, user): floats r g b at its rect's +0x10, drawn twice a frame (0.39 and 0.5 grey over nothing),
// the brighter of the two kept, 8 bits each. Read by the barrel's reticle (vulkan.cpp), any thread
std::atomic<uint32_t> g_dot_colour{0};
std::atomic<int64_t> g_dot_ms{0};
float g_dot_lum = 0;
std::atomic<uint32_t> g_barrel_colour{0};
std::atomic<int64_t> g_barrel_ms{0};
void VrBarrelColour(uint32_t rgb) { g_barrel_colour = rgb, g_barrel_ms = NowMs(); }  // vr_gun.cpp: what the barrel's on
bool VrDotColour(float* rgb) {
    if (NowMs() - g_barrel_ms.load(std::memory_order_relaxed) < 250) {
        const uint32_t c = g_barrel_colour.load(std::memory_order_relaxed);
        rgb[0] = ((c >> 16) & 0xFF) / 255.0f, rgb[1] = ((c >> 8) & 0xFF) / 255.0f, rgb[2] = (c & 0xFF) / 255.0f;
        return true;
    }
    if (NowMs() - g_dot_ms.load(std::memory_order_relaxed) > 250) return false;
    uint32_t c = g_dot_colour.load(std::memory_order_relaxed);
    rgb[0] = ((c >> 16) & 0xFF) / 255.0f, rgb[1] = ((c >> 8) & 0xFF) / 255.0f, rgb[2] = (c & 0xFF) / 255.0f;
    // as bright as the colour goes (the game's glow lifts its dim grey to white), black kept black
    float m = std::max({rgb[0], rgb[1], rgb[2]});
    if (m > 0.02f)
        for (int i = 0; i < 3; i++) rgb[i] /= m;
    return true;
}
}  // namespace game

// The crosshair's draw callback (0xD9480: its rect, x y w h, then its colour at +0x10, handed to the quad draw
// 0xD6C00; the item second; plain ret). In vr its colour is kept for the barrel's reticle, which draws the dot in
// its place (RETICLE on); off, the game draws its own
X86_EXTERN_FUNC(__imp__sub_000D9480);
X86_FUNC(sub_000D9480) {
    uint32_t rect = R32(ctx.esp + 4);
    if (rect) {
        float r = std::clamp(G<float>(rect + 0x10), 0.0f, 1.0f), g = std::clamp(G<float>(rect + 0x14), 0.0f, 1.0f),
              b = std::clamp(G<float>(rect + 0x18), 0.0f, 1.0f), lum = std::max({r, g, b});
        int64_t now = NowMs();
        if (now - game::g_dot_ms.load(std::memory_order_relaxed) > 8 || lum >= game::g_dot_lum) {
            game::g_dot_colour.store(uint32_t(r * 255) << 16 | uint32_t(g * 255) << 8 | uint32_t(b * 255),
                                     std::memory_order_relaxed);
            game::g_dot_lum = lum;
            game::g_dot_ms.store(now, std::memory_order_relaxed);
        }
        uint32_t c = R32(rect + 0x10);
        static uint32_t last = 1;
        static int logged = 0;
        if (c != last && logged < 24 && R32(rect + 0x10) != 0x3EC6C6C7) {
            last = c;
            logged++;
            LOGR("hud: the crosshair's colour %08X (then %08X %08X %08X)", c, R32(rect + 0x14), R32(rect + 0x18),
                 R32(rect + 0x1C));
        }
    }
    if (xr::Active() && game::Opt().vr_reticle) {
        ctx.esp += 4;  // (its ret: the caller takes its arguments back)
        return;
    }
    __imp__sub_000D9480(ctx, base);
}

