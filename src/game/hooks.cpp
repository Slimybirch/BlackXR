// Hooks for default.xbe
#include <algorithm>
#include <atomic>
#include <chrono>
#include <set>
#include <string>
#include <cstring>
#include <filesystem>
#include <cmath>
#include <thread>

#include "game/onslaught.h"
#include "game/range.h"
#include "game/vr_dual.h"
#include "app/app.h"
#include "common/mouse_keyboard.h"
#include "common/options.h"
#include "game/coop.h"
#include "game/coop_shots.h"
#include "core/input.h"
#include "core/log.h"
#include "d3d/stereo.h"
#include "game/layout.h"
#include "xdk/d3d8.h"
#include "xdk/hle.h"
#include "xdk/layout.h"

#include "xr.h"

using namespace kernel;
using namespace layout;

namespace d3d {
void ViewScale(float xy);
void SceneDraws(int kind);
}

namespace weapons { std::string HeldCode(); uint32_t InvBusy(); uint32_t HeldWeapon(); bool SuppressorAnimCut(); }  // weapons.cpp
namespace game {
bool VrFireHeld();     // vr_body.cpp: the fire trigger is held
bool VrShoulderSwitching();  // vr_body.cpp: a weapon switch over the shoulder just began
bool VrMeleeHidden();  // vr_body.cpp
void VrGunFrame(X86Context& ctx);  // vr_gun.cpp
bool VrGunInHand();
bool VrGunAway();
bool VrGunMap(float* m, bool axes);
bool VrHandWorld(int hand, float* pos, float* vel);  // vr_gun.cpp: the gun hand's motion, for its spent cases
bool VrShellPort(float* pos, float* axes, float* out);  // vr_gun.cpp: the held gun's ejection port
bool VrPlayerWorld(float* eye, float* fwd, float* floor_y);  // vr_gun.cpp
void VrFireMode(int mode);  // vr_gun.cpp: the held gun's fire mode, for its shots' scatter
void EspCamera();  // esp.cpp
}

namespace {

constexpr uint32_t kDevice = SYM(D3D_Device);
constexpr uint32_t kInitDefaultState = 0x271710;

void WriteFloat(uint32_t va, float f) { std::memcpy(HostPtr(va), &f, 4); }

// what the library's vertical blank interrupt does that the game sees: count, event, callback
void VerticalBlank(X86Context& ctx) {
    uint32_t info = mem::AllocSystem(12);
    auto next = std::chrono::steady_clock::now();
    for (;;) {
        // the film decoder paces on the count: it stands still through a focus pause
        while (game::g_focus_paused) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            next = std::chrono::steady_clock::now();
        }
        next += std::chrono::microseconds(16667);
        std::this_thread::sleep_until(next);
        uint32_t count = R32(kDevice + XDK_CDevice_VBlankCount) + 1;
        W32(kDevice + XDK_CDevice_VBlankCount, count);
        ObjectRef event = FromPointer(kDevice + XDK_CDevice_VBlankEvent);
        SetEvent(*event);
        if (uint32_t callback = R32(kDevice + XDK_CDevice_VBlankCallback)) {
            W32(info, count);
            W32(info + 4, R32(kDevice + XDK_CDevice_SwapCount));
            W32(info + 8, 0);
            CallGuest(ctx, callback, {info});
        }
        // the game clears the event itself before each wait, which the host object does not see
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        ResetEvent(*event);
    }
}

}  // namespace

// the viewport as D3DDevice_SetViewport stores it, for the game's own readers
void StoreViewport(X86Context&, uint8_t*) {
    std::lock_guard<std::recursive_mutex> lock(d3d::Lock());
    const gpu::Viewport& v = d3d::State().viewport;
    uint32_t p = kDevice + XDK_CDevice_Viewport;
    W32(p, v.x);
    W32(p + 4, v.y);
    W32(p + 8, v.w);
    W32(p + 12, v.h);
    WriteFloat(p + 16, v.min_z);
    WriteFloat(p + 20, v.max_z);
}

// D3DDevice_GetViewportOffsetAndScale
X86_EXTERN_FUNC(__imp__sub_0026E9C0);
X86_FUNC(sub_0026E9C0) {
    StoreViewport(ctx, base);
    __imp__sub_0026E9C0(ctx, base);
}

// device fields the library's init sets and the game or its inlined library code reads, then the default states
void AfterCreateDevice(X86Context& ctx, uint8_t* base) {
    if (ctx.eax) return;
    W32(kDevice + XDK_CDevice_VertexShader, SYM(D3D_FvfShader));
    W32(kDevice + XDK_CDevice_AutoDepth, R32(kDevice + XDK_CDevice_Depth));
    WriteFloat(kDevice + XDK_CDevice_BackBufferScale, 1.0f);
    WriteFloat(kDevice + XDK_CDevice_BackBufferScale + 4, 1.0f);
    W32(kDevice + XDK_CDevice_DisplayFlags, 0x400000 | (app::Widescreen() ? 0x10000 : 0));  // 60 Hz, widescreen
    W32(kDevice + XDK_CDevice_VBlankEvent, 0x00040000);  // notification event
    W32(kDevice + XDK_CDevice_VBlankEvent + 4, 1);
    StoreViewport(ctx, base);
    uint32_t ecx = ctx.ecx;
    uint32_t edx = ctx.edx;
    CallGuest(ctx, kInitDefaultState, {});
    ctx.eax = 0;
    ctx.ecx = ecx;
    ctx.edx = edx;
    static bool started = false;
    if (!started) StartHostThread("vertical blank", VerticalBlank);
    started = true;
}

constexpr uint32_t kFrameCount = 0x2F4368;

// the game speed cheat: the game's steps take this share of the real time
static float Speed() { return onslaught::CheatsOff() ? onslaught::Slow() : float(std::clamp(game::Opt().game_speed, 25u, 200u)) / 100.0f; }

// seconds the last frame took, the frame time the game was made for at most, at the game speed
static float FrameTime() {
    using clock = std::chrono::steady_clock;
    static clock::time_point last;
    static uint32_t frame;
    static float dt = G<float>(kGameFrameTime);
    if (uint32_t f = R32(kFrameCount); f != frame) {
        auto now = clock::now();
        dt = std::min(std::chrono::duration<float>(now - last).count(), G<float>(kGameFrameTime));
        frame = f;
        last = now;
    }
    return dt * Speed();
}

// The game's timers step one fixed frame time a frame: they step the real one, so any frame rate plays at speed
X86_EXTERN_FUNC(__imp__sub_000BE3F0);
X86_FUNC(sub_000BE3F0) {
    uint32_t t = ctx.ecx;
    auto steps = [t] {
        double parts = double(R32(t + kTimerPartSteps)) / std::max(R32(t + kTimerDivisor), 1u);
        return R32(t + kTimerWholeSteps) + parts;
    };
    double before = steps();
    float time = G<float>(t + kTimerTime);
    __imp__sub_000BE3F0(ctx, base);
    float dt = FrameTime();
    G<float>(t + kTimerDt) = dt / std::max(R32(t + kTimerDivisor), 1u);
    G<float>(t + kTimerTime) = time + float((steps() - before) * dt);
}

// frame throttle: sleeps that gave the console's one CPU to the loader
X86_FUNC(sub_001F9130) { Return(ctx, ctx.eax, 1); }

// The Flash menus and HUD tick in milliseconds, 33 a call: the real ones, the part of one carried over
void WeaponsTick(X86Context& ctx);  // weapons.cpp: the weapons page's requests
void MenuTick(X86Context& ctx, uint8_t*) {
    WeaponsTick(ctx);
    using clock = std::chrono::steady_clock;
    static clock::time_point last;
    static float carry;
    auto now = clock::now();
    carry += std::min(std::chrono::duration<float>(now - last).count(), G<float>(kGameFrameTime)) * 1000.0f;
    last = now;
    ctx.eax = uint32_t(carry);
    carry -= float(ctx.eax);
}

// what a step made once a frame at 30 becomes over the real frame: factor to the power of this
static float FrameShare() { return FrameTime() / G<float>(kGameFrameTime); }

static uint32_t Player() { return R32(kWorld) + kWorldPlayer; }

// weapon and its data
constexpr uint32_t kWeaponData = 0xEC;
constexpr uint32_t kWeaponOwner = 0xF0;
constexpr uint32_t kDataAimZoom = 0xB4;
// player
constexpr uint32_t kPlayerForward = 0xF0;
constexpr uint32_t kPlayerEye = 0x100;
constexpr uint32_t kPlayerWeapon = 0x29C;
constexpr uint32_t kPlayerZoom = 0x2A4;
constexpr uint32_t kPlayerFireRequest = 0x32C;

// The zoom of the aim grows or shrinks by a fixed share a frame
void ZoomStep(X86Context& ctx, uint8_t*) {
    float old = G<float>(R32(ctx.ecx + kWeaponOwner) + kPlayerZoom);
    float now = ctx.xmm[0].f[0];
    if (now == old || old <= 0) return;
    bool out = !G<uint8_t>(ctx.ecx + 0x105) && old > 1;  // back towards 1
    ctx.xmm[0].f[0] = out ? 1 + (old - 1) * std::pow((now - 1) / (old - 1), FrameShare())
                          : old * std::pow(now / old, FrameShare());
}

constexpr float kHalf = 3.14159265f / 360.0f;

// tangent of a setting's half angle over that of the game's 70 degrees
static float Widen(uint32_t degrees) {
    return std::tan(std::clamp(degrees, 45u, 140u) * kHalf) / std::tan(70 * kHalf);
}

static float g_gun = 1.0f;  // the gun's picture over the view's

// The view of play, 70 over the zoom: the setting from the hip, the game's own once the aim is in.
// ecx the weapon, xmm0 its zoom. Scripted cameras write theirs after this
constexpr float kVrCullFov = 160;  // horizontal degrees: about 145 tall on the game's 16:9 view
static float g_view_tan = 0.7f;    // tan of half the view the game would have had, before the vr cull view
void FieldOfView(X86Context& ctx, uint8_t*) {
    uint32_t data = R32(ctx.ecx + kWeaponData);
    float aim = data ? G<float>(data + kDataAimZoom) : 1;
    float zoom = ctx.xmm[0].f[0];
    float hip = aim > 1 ? std::clamp((aim - zoom) / (aim - 1), 0.0f, 1.0f) : 1.0f;
    float view = 1 + (Widen(game::Opt().fov) - 1) * hip;
    g_gun = view / (1 + (Widen(game::Opt().viewmodel_fov) - 1) * hip);
    float& fov = ctx.xmm[1].f[0];
    // vr: the headset's view is drawn (vulkan.cpp undoes the game's projection), so the game's view is only what it
    // culls by: wide enough for the head to look about the aim. the gun is drawn where it is, not rescaled
    if (stereo::Eyes() == 2) {
        g_gun = 1;
        g_view_tan = std::tan(fov * kHalf) * view;
        fov = kVrCullFov;
        return;
    }
    if (view != 1) fov = std::atan(std::tan(fov * kHalf) * view) / kHalf;
}

// The list of the first person models, gun, arms and muzzle mesh: drawn at the viewmodel setting
X86_EXTERN_FUNC(__imp__sub_00176F60);
X86_FUNC(sub_00176F60) {
    if (ctx.esi == R32(kDisplay) + kDisplayDrawLists + kAlphaDrawList * kDrawListSize) game::EspCamera();
    bool gun_list = ctx.esi == R32(kDisplay) + kDisplayDrawLists + kGunDrawList * kDrawListSize;
    // vr: the player's own arm swing is the melee. in the hand the gun keeps still through the game's swing
    // (vr_gun.cpp); head-locked (no controller) the swing isn't drawn (vr_body.cpp)
    if (gun_list && game::VrMeleeHidden() && !game::VrGunInHand()) return;
    bool gun = g_gun != 1 && gun_list;
    if (gun) d3d::ViewScale(g_gun);
    if (gun_list) game::VrGunFrame(ctx);
    d3d::SceneDraws(gun_list ? 2 : 1);
    __imp__sub_00176F60(ctx, base);
    d3d::SceneDraws(0);
    if (gun) d3d::ViewScale(1);
}

// What sits on the gun follows its picture: across the player's view a point or an axis grows by the same share,
// its depth stays
static void OnGun(uint32_t at, bool point) {
    float* v = &G<float>(at);
    const float* forward = &G<float>(Player() + kPlayerForward);
    const float* eye = &G<float>(Player() + kPlayerEye);
    float d[3];
    float depth = 0;
    for (int i = 0; i < 3; i++) {
        d[i] = v[i] - (point ? eye[i] : 0);
        depth += d[i] * forward[i];
    }
    for (int i = 0; i < 3; i++) v[i] += (g_gun - 1) * (d[i] - forward[i] * depth);
}

constexpr uint32_t kMatrixPosition = 48;  // the last of a matrix's four rows

// A locator's matrix moved onto the gun's picture, as a copy: the game's own stays where bullets start
static uint32_t Follow(uint32_t matrix, uint32_t owner, bool axes) {
    if (matrix == 0x5655C0 || owner != Player()) return matrix;
    static uint32_t copy = mem::AllocSystem(64, 16);
    // vr: the gun is in the hand (vr_gun.cpp)
    if (stereo::Eyes() == 2) {
        std::memcpy(HostPtr(copy), HostPtr(matrix), 64);
        return game::VrGunMap(&G<float>(copy), axes) ? copy : matrix;
    }
    if (g_gun == 1) return matrix;
    std::memcpy(HostPtr(copy), HostPtr(matrix), 64);
    for (uint32_t row = axes ? 0 : kMatrixPosition; row < 64; row += 16) OnGun(copy + row, row == kMatrixPosition);
    return copy;
}

constexpr uint32_t kEffectOwner = 0x44;

// the muzzle flash sprite, drawn with the matrix (a locator of the gun). vr: the offsets tried before (user: 4-5 in
// left, 2 in right, 4 in right) were the head's place in the room: the sprite is drawn with the room's eye, the gun
// with the head's. Now both go to the hand (Follow → vr_gun.cpp)
void FlashSprite(X86Context& ctx, uint8_t*) { ctx.eax = Follow(ctx.eax, Player(), true); }

// The view setups store tan(half view) at camera manager +0x16A0 and ~15 readers scale distances by it. In vr the
// game's view is 160 degrees for culling, so the LOD pick (FUN_001C8360, its compare at 0x1C8427) saw everything
// 6x farther and far cars vanished. Only that pick is given back the hip view: changing the stored value for all its
// readers (the first try) lost the explosions' fire (user)
static float VrDistance() {
    if (stereo::Eyes() != 2) return 1;
    return g_view_tan / std::tan(kVrCullFov * kHalf);
}
// effects that follow a locator of their owner (edi)
void GunEffect(X86Context& ctx, uint8_t*) { ctx.eax = Follow(ctx.eax, ctx.edi, false); }
// effects that start at one
void GunEffectStart(X86Context& ctx, uint8_t*) { ctx.edx = Follow(ctx.edx, R32(ctx.ebx + kEffectOwner), false); }

// bullet and its shot
constexpr uint32_t kBulletShot = 0x70;
constexpr uint32_t kShotWeapon = 4;

// esi a bullet that missed, eax where its tracer starts
void TracerStart(X86Context& ctx, uint8_t*) {
    uint32_t shot = R32(ctx.esi + kBulletShot);
    uint32_t weapon = shot ? R32(shot + kShotWeapon) : 0;
    if (coop::shots::GhostWeapon(weapon)) return;  // co-op: the partner's bullet, its tracer not on our gun
    if (g_gun == 1 || !weapon || R32(weapon + kWeaponOwner) != Player()) return;
    static uint32_t copy = mem::AllocSystem(16, 16);
    std::memcpy(HostPtr(copy), HostPtr(ctx.eax), 16);
    ctx.eax = copy;
    OnGun(copy, true);
}

// a shotgun's case held from its shot till the pump opens: the game's spawn's arguments (the shooter, its weapon's
// case data, the flag) kept to throw it then (game thread)
static uint32_t g_case_actor = 0, g_case_data = 0, g_case_flag = 0;
static std::string g_case_code;
static bool g_case_held = false, g_case_ours = false;
static std::atomic<int> g_case_spent_req{0}, g_case_live_req{0};
namespace game {
bool VrShotgunSemi();  // vr_reload.cpp
// game thread (vr_reload.cpp): the pump opened: the held case out, or a live shell thrown out
void VrShotgunCaseOut(bool live) { (live ? g_case_live_req : g_case_spent_req).fetch_add(1); }
}  // namespace game
// game thread, the weapons' tick: a requested case thrown with the game's own spawn (FUN_00162FE0, ecx the pool
// [0x2D1990]+0x506D0, as the anim trigger's handler calls it at 0x1E8A94); ShellEject then puts it at the port
static std::atomic<int> g_cyl_cases_req{0};
static std::atomic<int> g_round_req{0};
static int g_cyl_case = -1;  // the chamber whose case is being spawned, -1 none
namespace game {
// game thread (vr_reload.cpp): the magnum's cylinder swung out with this many fired cases in it
void VrMagnumCasesOut(int cases) { g_cyl_cases_req.store(cases); }
void TestEvent(const std::string& name);  // vr_totest.cpp
// game thread (vr_reload.cpp): a loaded gun racked: its round out of the port
void VrRoundOut() { g_round_req.store(1); }
}  // namespace game
// one a tick out of the cylinder's back, each from its own chamber: the player's weapon's case data as the trigger's
// handler reads it (0x1E8A6A: [[player+0x29C]+0xE8]+0x10; its +0x6C it throws cases, +0x6D their kind)
static void CylinderCaseTick(X86Context& ctx) {
    static int chamber = 0;
    const int left = g_cyl_cases_req.load();
    const bool round = left <= 0 && g_round_req.exchange(0) > 0;
    if (left <= 0) chamber = 0;
    if (left <= 0 && !round) return;
    if (!round) g_cyl_cases_req.store(left - 1);
    const uint32_t world = R32(0x2D1990), weapon = weapons::HeldWeapon();
    auto heap = [](uint32_t v) { return v >= 0x80000000u && v < 0x84000000u; };
    const uint32_t entry = heap(weapon) ? R32(weapon + 0xE8) : 0, data = heap(entry) ? R32(entry + 0x10) : 0;
    if (!world || !heap(data)) return;
    static int told = 0;
    if (told++ < 2)
        LOGR("vr gun: %s case data: throws %u, kind %u, its model %08X", weapons::HeldCode().c_str(), G<uint8_t>(data + 0x6C),
             G<uint8_t>(data + 0x6D), G<uint8_t>(data + 0x6D) < 6 ? R32(world + 0x506D0 + 0x37B0 + 4u * G<uint8_t>(data + 0x6D)) : 0);
    const uint32_t eax = ctx.eax, ecx = ctx.ecx, edx = ctx.edx, esi = ctx.esi;
    ctx.ecx = world + 0x506D0;
    g_cyl_case = round ? -1 : chamber++;
    CallGuest(ctx, 0x162FE0, {Player(), data, 0});
    g_cyl_case = -1;
    if (round) game::TestEvent("round_racked_out");
    ctx.eax = eax, ctx.ecx = ecx, ctx.edx = edx, ctx.esi = esi;
}
void ShellCaseTick(X86Context& ctx) {
    CylinderCaseTick(ctx);
    const bool spent = g_case_spent_req.exchange(0) > 0, live = g_case_live_req.exchange(0) > 0;
    if (!spent && !live) return;
    const bool go = (spent && g_case_held) || live;
    g_case_held = false;
    const uint32_t world = R32(0x2D1990);
    if (!go || !world || !g_case_actor || g_case_actor != Player() || g_case_code != weapons::HeldCode()) return;
    const uint32_t eax = ctx.eax, ecx = ctx.ecx, edx = ctx.edx, esi = ctx.esi;
    ctx.ecx = world + 0x506D0;
    g_case_ours = true;
    CallGuest(ctx, 0x162FE0, {g_case_actor, g_case_data, g_case_flag});
    g_case_ours = false;
    ctx.eax = eax, ctx.ecx = ecx, ctx.edx = edx, ctx.esi = esi;
    static int told = 0;
    if (told++ < 6) LOGR("vr gun: %s case out as the pump opened (%s)", g_case_code.c_str(), live ? "a live shell" : "spent");
}

// A case landing (FUN_00162F20, stdcall: the pool, the slot, its matrix; eax the ground cell): filed into one of the
// cell's three stores by (kind - 1) / 2, each store drawn with the pool's model +0x37B4 + 8 x store, while a flying
// case is drawn with +0x37B0 + 4 x kind. Kinds 2 and 4 so landed as another gun's case (user 2026-12-06: the AK's
// as shotgun shells, the shotgun's as the AK's). Ours (in the world: no shooter) go to the store drawn with the model
// they flew with (the pointers compared), or aren't kept if none is
X86_EXTERN_FUNC(__imp__sub_00162F20);
X86_FUNC(sub_00162F20) {
    const uint32_t pool = R32(ctx.esp + 4), slot = R32(ctx.esp + 8);
    if (pool && slot && !R32(slot + 0x74) && stereo::Eyes() == 2) {
        const uint8_t kind = G<uint8_t>(slot + 0x78);
        const uint32_t flying = kind < 6 ? R32(pool + 0x37B0 + 4u * kind) : 0;
        int store = -1;
        for (int g = 0; g < 3 && flying; g++)
            if (R32(pool + 0x37B4 + 8u * g) == flying) store = g;
        static int told = 0;
        if (store < 0) {
            if (told++ < 8) LOGR("vr gun: a case of kind %u landed: no ground store draws its model, not kept", kind);
            ctx.esp += 16;  // (ret 0x0C: the return and the three arguments)
            return;
        }
        if (store * 2 + 1 != kind) {
            if (told++ < 8) LOGR("vr gun: a case of kind %u landed: kept as kind %d (the same model)", kind, store * 2 + 1);
            G<uint8_t>(slot + 0x78) = uint8_t(store * 2 + 1);
        }
    }
    __imp__sub_00162F20(ctx, base);
}

// a case followed after it's thrown (its place every 0.1 s for 0.5 s, from the weapons' tick): it should leave the
// port and fall in the world, its shooter still 0
static uint32_t g_track_slot = 0;
static int64_t g_track_ms = 0;
static int g_track_step = 0;
static int64_t SteadyNowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
void ShellTrackTick() {
    if (!g_track_slot) return;
    const int64_t t = SteadyNowMs() - g_track_ms;
    if (t < g_track_step * 100) return;
    const float* p = &G<float>(g_track_slot + 0x40);
    LOGR("vr gun: case +%lld ms: in use %u, at %.2f %.2f %.2f, shooter %08X", (long long)t, R32(g_track_slot), p[0], p[1],
         p[2], R32(g_track_slot + 0x74));
    if (++g_track_step > 5) g_track_slot = 0;
}

// A spent case thrown out (the guns' "Shell Eject" anim trigger -> FUN_00162FE0, here at 0x1636C1, after the slot's
// last store: ebx the slot, 0 when none was free, [ebp+8] the shooter. At 0x1636A0, the first tries, the game's own
// stores of +0x74 and +0x78 came after ours and undid them: the case stayed in the shooter's frame). The game keeps a flying case relative to its shooter (+0x74: FUN_0016BAA0 steps it
// in the world through 0x1C6060's matrix of the shooter, FUN_00173650 draws it through the same), from a locator of
// its flat gun: in vr nowhere near the gun in the hand (user 2026-12-06: none seen coming out). The player's case
// now leaves the port of the gun as drawn (vr_gun.cpp VrShellPort: each gun's own, from its model), in the world
// (no shooter: the identity path), the way the port faces at the game's speed plus the gun hand's motion. The
// M203's own case (in its fire, busy 0xC, or another kind of case than the rifle's) is dropped: ours falls out of the
// opened tube. Slot: +0 in use, +0x10..+0x30 its axes, +0x40 where it is, +0x50 its velocity (per second), +0x74
// the shooter, +0x78 the kind of case
void ShellEject(X86Context& ctx, uint8_t*) {
    if (!ctx.ebx || stereo::Eyes() != 2 || R32(ctx.ebp + 8) != Player()) return;
    const uint32_t slot = ctx.ebx;
    const std::string code = weapons::HeldCode();
    const uint8_t kind = G<uint8_t>(slot + 0x78);
    if (code == "BNS") {
        static int rifle_kind = -1;
        const bool m203 = weapons::InvBusy() == 0xC || (rifle_kind >= 0 && kind != rifle_kind);
        if (m203) {
            W32(slot, 0);
            static int told_m203 = 0;
            if (told_m203++ < 6) LOGR("vr gun: the game's M203 case dropped (kind %u; ours leaves the opened tube)", kind);
            return;
        }
        rifle_kind = kind;
    }
    // a shotgun's case: out as its pump's worked (vr_reload.cpp VrShotgunCaseOut, then ShellCaseTick throws it with
    // the game's own spawn), not at the shot (user 2026-12-06); semi-auto (ours) cycles itself: at the shot
    const bool shotgun = code == "SHG" || code == "SH5" || code == "RM1" || code == "RM5";
    if (shotgun) {
        g_case_actor = R32(ctx.ebp + 8), g_case_data = R32(ctx.ebp + 0xC), g_case_flag = G<uint8_t>(ctx.ebp + 0x10);
        g_case_code = code;
        if (!g_case_ours && !game::VrShotgunSemi()) {
            W32(slot, 0);
            g_case_held = true;
            static int told_hold = 0;
            if (told_hold++ < 6) LOGR("vr gun: %s case held for the pump", code.c_str());
            return;
        }
    }
    // (the magnum's: only as its cylinder's swung out; its game reload's own left as they are)
    const bool cylinder = code == "MGN" || code == "MG5";
    if (cylinder && g_cyl_case < 0) return;
    float pos[3], axes[12], out[3], v[3];
    for (int r = 0; r < 3; r++) std::memcpy(axes + r * 4, &G<float>(slot + 0x10 + r * 16), 16);
    if (!game::VrShellPort(pos, axes, out)) {
        static int told_none = 0;
        if (told_none++ < 6) LOGR("vr gun: %s spent case: no port drawn, left as the game has it", code.c_str());
        return;
    }
    std::memcpy(v, &G<float>(slot + 0x50), 12);
    const float speed = std::clamp(std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]), 1.5f, 3.5f);
    float hp[3], hv[3] = {};
    if (!game::VrHandWorld(1, hp, hv)) hv[0] = hv[1] = hv[2] = 0;
    for (int i = 0; i < 3; i++) v[i] = out[i] * speed + hv[i];
    if (cylinder) {
        // from its chamber (the ring's radius 11 mm), pushed out of the back, a little apart from the others
        const float t = float(g_cyl_case) * 1.0471976f, c = std::cos(t), s = std::sin(t);
        const float back = 0.55f + 0.06f * float(g_cyl_case % 3), apart = 0.10f + 0.03f * float(g_cyl_case % 2);
        for (int i = 0; i < 3; i++) {
            const float side = axes[i] * c + axes[4 + i] * s;
            pos[i] += side * 0.011f;
            v[i] = out[i] * back + side * apart + hv[i];
        }
    }
    for (int r = 0; r < 3; r++) std::memcpy(&G<float>(slot + 0x10 + r * 16), axes + r * 4, 12);
    std::memcpy(&G<float>(slot + 0x40), pos, 12);
    std::memcpy(&G<float>(slot + 0x50), v, 12);
    W32(slot + 0x74, 0);  // in the world, not the shooter's frame
    // (the first few: followed for half a second, ShellTrackTick)
    static int tracked = 0;
    if (tracked < 3 && !g_track_slot) tracked++, g_track_slot = slot, g_track_ms = SteadyNowMs(), g_track_step = 0;
    static int told = 0;
    if (told < 12) {
        told++;
        float eye[3], fwd[3], fy, hand[3], hvel[3];
        float d = -1, dh = -1;
        if (game::VrPlayerWorld(eye, fwd, &fy))
            d = std::sqrt((pos[0] - eye[0]) * (pos[0] - eye[0]) + (pos[1] - eye[1]) * (pos[1] - eye[1]) +
                          (pos[2] - eye[2]) * (pos[2] - eye[2]));
        if (game::VrHandWorld(1, hand, hvel))
            dh = std::sqrt((pos[0] - hand[0]) * (pos[0] - hand[0]) + (pos[1] - hand[1]) * (pos[1] - hand[1]) +
                           (pos[2] - hand[2]) * (pos[2] - hand[2]));
        LOGR("vr gun: %s spent case out of its port (kind %u), %.2f m from the eye, %.2f m from the gun hand, %.1f m/s",
             code.c_str(), kind, d, dh, std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
    }
}

constexpr uint32_t kFromTracerA = 0x1DBAAB;  // return addresses of the two tracers
constexpr uint32_t kFromTracerB = 0x1DC4D4;

// The player's muzzle matrix: moved for the two tracers that start from it
X86_EXTERN_FUNC(__imp__sub_001D2860);
X86_FUNC(sub_001D2860) {
    uint32_t from = R32(ctx.esp);
    uint32_t out = R32(ctx.esp + 4);
    __imp__sub_001D2860(ctx, base);
    bool tracer = from == kFromTracerA || from == kFromTracerB;
    if (tracer && stereo::Eyes() == 2) game::VrGunMap(&G<float>(out), true);
    else if (g_gun != 1 && tracer) OnGun(out + kMatrixPosition, true);
}

// The game's screen shake: its camera's modifier for explosions, shockwaves, hits and weapon jolts (vtable 0x28C1A0; ecx
// it: +4 its age, +0xC its strength; [esp+4] the camera's state: +0x10 the field of view, +0x20 the turn, +0x30 the
// place). vr: SCREEN SHAKE off (the default, user 2026-12-26) it works on a copy, so it ages and ends as it does and
// the camera isn't touched; on, at 88% (user 2026-12-08). The address from blackVR's hook at 0x2020ED (MIT, Daniele Pusceddu)
X86_EXTERN_FUNC(__imp__sub_00202080);
X86_FUNC(sub_00202080) {
    if (stereo::Eyes() != 2) return __imp__sub_00202080(ctx, base);
    if (!game::Opt().vr_screen_shake) {
        constexpr uint32_t kStateSize = 0x60;
        static const uint32_t copy = mem::AllocSystem(kStateSize, 16);
        std::memcpy(HostPtr(copy), HostPtr(R32(ctx.esp + 4)), kStateSize);
        W32(ctx.esp + 4, copy);
        return __imp__sub_00202080(ctx, base);
    }
    // (gone from the camera's list, and maybe freed, once it has run out: its strength put back only while it runs)
    const uint32_t it = ctx.ecx;
    const bool ends = !(G<float>(it + 4) + G<float>(ctx.esp + 8) < G<float>(it + 8));
    const float strength = G<float>(it + 0xC);
    if (!ends) G<float>(it + 0xC) = strength * 0.88f;
    __imp__sub_00202080(ctx, base);
    if (!ends) G<float>(it + 0xC) = strength;
}

// Recoil dies away by a factor a frame. ebx the player: the kick a shot leaves (0x1EFE58) is spent here before
// it reaches the view, the cheat makes it nothing
void RecoilDecay(X86Context& ctx, uint8_t*) {
    bool none = (game::Opt().no_recoil || onslaught::Fx(onslaught::cStraight)) && ctx.ebx == Player();
    ctx.xmm[0].f[0] = none ? 0.0f : std::pow(ctx.xmm[0].f[0], FrameShare());
}

constexpr uint32_t kDataSwayShares = 0x104;

// The gun trails the stick by two shares a frame, read from the weapon's data: scaled for the four blends
static uint32_t g_sway;
static float g_sway_share[2];
void SwayBegin(X86Context& ctx, uint8_t*) {
    g_sway = ctx.eax + kDataSwayShares;
    for (int i = 0; i < 2; i++) {
        float& k = G<float>(g_sway + i * 4);
        g_sway_share[i] = k;
        k = 1 - std::pow(1 - k, FrameShare());
    }
}
void SwayEnd(X86Context&, uint8_t*) {
    if (!g_sway) return;
    for (int i = 0; i < 2; i++) G<float>(g_sway + i * 4) = g_sway_share[i];
    g_sway = 0;
}

static float Dt() { return G<float>(R32(kWorld) + kTimerDt); }

// A wait set and tested once a frame lasts whole frames of the game's frame time: as many at any frame rate.
// rest is added, what the last wait ran over by
static float WholeFrames(float wait, float rest) {
    float step = G<float>(kGameFrameTime) / std::max(R32(R32(kWorld) + kTimerDivisor), 1u);
    if (!(Dt() < step)) return wait;
    int frames = 0;
    for (float left = wait; left > 0 && frames < 4096; left -= step) frames++;
    return std::max(frames, 1) * step + rest;
}

static bool g_idle_early;

// weapon
constexpr uint32_t kWeaponState = 0xD8;
constexpr uint32_t kWeaponWait = 0xDC;
constexpr uint32_t kWeaponAmmo = 0xF4;
constexpr uint32_t kWeaponAltAmmo = 0xF8;  // the grenades under the barrel
// ammo: a shot takes one from each (0x1EFBBB)
constexpr uint32_t kAmmoTotal = 0x14;
constexpr uint32_t kAmmoClip = 0x18;

// the cheat: what the player's weapon had before its update, put back where it went down. A reload moves rounds
// from the reserve to the magazine, the reserve is put back too
struct KeptAmmo {
    uint32_t ammo = 0;
    uint32_t total = 0;
    uint16_t clip = 0;
};

static KeptAmmo KeepAmmo(uint32_t weapon) {
    uint32_t ammo = R32(weapon + kWeaponAmmo);
    // (onslaught's silver cards: no reloads)
    const bool silver = onslaught::Fx(onslaught::cSilver) || onslaught::Fx(onslaught::cStorm) || onslaught::Adrenaline() || game::VrDualOn();
    if ((!silver && (!game::Opt().infinite_ammo || onslaught::CheatsOff())) || !ammo || R32(weapon + kWeaponOwner) != Player()) return {};
    return {ammo, R32(ammo + kAmmoTotal), G<uint16_t>(ammo + kAmmoClip)};
}

// the rounds a weapon has left in all: a shot of either barrel takes one (0x1EFBC5, 0x1EFEED)
static uint32_t Rounds(uint32_t weapon) {
    uint32_t rounds = 0;
    for (uint32_t at : {kWeaponAmmo, kWeaponAltAmmo})
        if (uint32_t ammo = R32(weapon + at)) rounds += R32(ammo + kAmmoTotal);
    return rounds;
}

static void RestoreAmmo(uint32_t weapon, const KeptAmmo& kept) {
    if (!kept.ammo || R32(weapon + kWeaponAmmo) != kept.ammo) return;
    if (R32(kept.ammo + kAmmoTotal) < kept.total) W32(kept.ammo + kAmmoTotal, kept.total);
    if (G<uint16_t>(kept.ammo + kAmmoClip) < kept.clip) G<uint16_t>(kept.ammo + kAmmoClip) = kept.clip;
}

// the wait between a weapon's shots. The frame of a first shot is part of it: the fire clip runs that frame too
// and holds its next shot where the wait ends
namespace game {
uint32_t VrHideReserve(uint32_t ctrl);  // vr_reload.cpp: the reserve word to hide, 0 none
uint32_t VrHideReserve2(uint32_t ctrl);  // and the M203's
uint32_t VrHideReserve3(uint32_t ctrl);  // and the gun's own kind's (the silver guns': not the record's)
bool VrTakeThrow(float* pos, float* vel);  // vr_grenade.cpp: a grenade thrown by hand, its place and velocity
}
X86_EXTERN_FUNC(__imp__sub_001DD000);
static bool g_throw_watch = false;
// phase 6: a grenade thrown by hand, made as the game's throw makes it (0x1E3464: FUN_001DD000(matrix*, velocity*,
// 3, 0), edi the grenades' pool at [0x2D1998], it cleans its own 16 bytes) but with the hand's place and velocity,
// the count (character +0x286) taken as the throw's event takes it (0x1E8925). Our own frame below the stack, the
// registers as they were after
static void ThrowGrenade(X86Context& ctx, uint8_t* base, uint32_t me) {
    {
        // the grenades in flight, each 250 ms for 3 s after a throw: velocity (+0xF0), its time in flight (+0x110), the
        // flags +0x114/+0x115 (why a throw's speed doesn't carry: user, 2026-11-26)
        static int64_t since = 0, last = 0;
        int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        uint32_t pool = R32(0x2D1998);
        if (since && pool && now - since < 3000 && now - last >= 250) {
            last = now;
            for (uint32_t i = 0; i < 0x20; i++) {
                if (!G<uint8_t>(pool + 0x3700 + i)) continue;
                uint32_t g = pool + i * 0x120;
                LOGR("grenade %u +%lld ms: v %.2f %.2f %.2f |%.2f| in flight %.2f s, flags %u %u", i, (long long)(now - since),
                     G<float>(g + 0xF0), G<float>(g + 0xF4), G<float>(g + 0xF8),
                     std::sqrt(G<float>(g + 0xF0) * G<float>(g + 0xF0) + G<float>(g + 0xF4) * G<float>(g + 0xF4) + G<float>(g + 0xF8) * G<float>(g + 0xF8)),
                     G<float>(g + 0x110), G<uint8_t>(g + 0x114), G<uint8_t>(g + 0x115));
            }
        }
        if (g_throw_watch) since = now, last = 0, g_throw_watch = false;
    }
    float pos[3], vel[3];
    if (!game::VrTakeThrow(pos, vel)) return;
    g_throw_watch = true;
    uint16_t& count = G<uint16_t>(me + 0x286);
    if (!count || !R32(0x2D1998)) return;
    count--;
    X86Context saved = ctx;
    uint32_t sp = (ctx.esp - 0x200) & ~0xFu, mtx = sp + 0x40, v = sp + 0x80;
    const float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, pos[0], pos[1], pos[2], 1};
    std::memcpy(HostPtr(mtx), m, sizeof(m));
    const float vv[4] = {vel[0], vel[1], vel[2], 0};
    std::memcpy(HostPtr(v), vv, sizeof(vv));
    ctx.esp = sp;
    X86_PUSH32(0u);
    X86_PUSH32(3u);
    X86_PUSH32(v);
    X86_PUSH32(mtx);
    ctx.edi = R32(0x2D1998);
    X86_PUSH32(0x1E3469u);  // (as from the game's own call)
    __imp__sub_001DD000(ctx, base);
    ctx = saved;
}
namespace game {
void VrLogicTick();  // vr_body.cpp: a weapon's logic ran this tick
}
X86_EXTERN_FUNC(__imp__sub_001EEFD0);
X86_FUNC(sub_001EEFD0) {
    uint32_t weapon = R32(ctx.esp + 4);
    game::VrLogicTick();  // the game's logic ran (none while it's paused: the renderer fixes the pause menu's plane)
    // vr: a gun with a scope of the game's (the Walther, the RPG) never takes its own aim (its zoom and flat scope): the right stick's click toggles it, and
    // pcvr's pause is both sticks clicked (user 2026-12-25: the scope up over the pause menu, and on the first Walther
    // taken after a pause with another gun, the aim left on)
    if (stereo::Eyes() == 2 && R32(weapon + kWeaponOwner) == Player())
        if (const uint32_t data = R32(weapon + kWeaponData), control = R32(Player() + 0x324); data && control && (G<uint8_t>(data + 0xC0) || G<uint8_t>(data + 0xC5)))
            G<uint8_t>(control + 0x45) = 0, ctx.eax &= ~0xFFu;  // (al: the aim wanted this tick)
    // phase 5: reloading by hand: every way the game starts a reload (0x1EF4D7, FUN_001BB340 at 0x1BB35E, both
    // called from in here) needs reserve rounds, so the player's gun shows none while this runs; the reserve comes
    // back after, with whatever the call added (a pickup)
    uint32_t hidden = game::VrHideReserve(weapon), hidden2 = game::VrHideReserve2(weapon),
             hidden3 = game::VrHideReserve3(weapon);
    if (hidden2 == hidden) hidden2 = 0;
    if (hidden3 == hidden || hidden3 == hidden2) hidden3 = 0;
    uint16_t saved = hidden ? G<uint16_t>(hidden) : 0, saved2 = hidden2 ? G<uint16_t>(hidden2) : 0,
             saved3 = hidden3 ? G<uint16_t>(hidden3) : 0;
    if (hidden) G<uint16_t>(hidden) = 0;
    if (hidden2) G<uint16_t>(hidden2) = 0;
    if (hidden3) G<uint16_t>(hidden3) = 0;
    const uint32_t state_before = R32(weapon + kWeaponState);
    float& wait = G<float>(weapon + kWeaponWait);
    // the fire modes in vr (user 2026-12-01: the MP5's changed on the hud, not in its fire): the mode is the ammo
    // record's +0x20 (0 fully automatic, 1 burst fire, 2 single shot: the hud's words at each press, dev_strlog) and
    // the game didn't keep to it: held, a single shot fired 15 a second. A pull (the trigger down to up) fires 3 in
    // burst, 1 in single; past that the shot's wait is held until it's let go (not the shotguns and launchers:
    // their own rules, vr_reload.cpp)
    static uint32_t mode_shots = 0;
    static bool mode_held = false;
    bool mode_block = false;
    if (xr::Active() && R32(weapon + kWeaponOwner) == Player()) {
        const bool held = game::VrFireHeld();
        if (!held) mode_shots = 0;
        mode_held = held;
        const uint32_t am = R32(weapon + kWeaponAmmo);
        const uint8_t m = am >= 0x80000000u && am < 0x84000000u ? G<uint8_t>(am + 0x20) : 0;
        game::VrFireMode(m <= 2 ? m : 0);
        const std::string code = weapons::HeldCode();
        const bool own_rules = code == "SHG" || code == "SH5" || code == "RM1" || code == "RM5" || code == "RPG" ||
                               code == "GRL" || code == "BNS";
        // (the magnum's record says full auto, 0: held, it fired on; one a pull, user 2026-12-25)
        const uint32_t limit = code == "MGN" || code == "MG5" || m == 2 ? 1 : m == 1 ? 3 : 0;
        // only while the trigger stays down: held after it's let go, the wait never ran out and the gun stayed in
        // its fire state, the fire loop playing on (user 2026-12-02: the mp5's auto look stuck in burst and single)
        mode_block = held && !own_rules && limit && mode_shots >= limit;
        if (mode_block && wait < 0.05f) wait = 0.05f;
    }
    float rest = wait;
    float dt = Dt();
    KeptAmmo kept = KeepAmmo(weapon);
    uint32_t rounds = Rounds(weapon);
    // (the game holds its fire with one of its own side in the sights, [weapon+4]: not on FRIENDLY FIRE's partner)
    const uint32_t sighted = R32(weapon + 4);
    const bool friendly = sighted && R32(weapon + kWeaponOwner) == Player() && onslaught::MayShoot(sighted);
    if (friendly) W32(weapon + 4, 0);
    __imp__sub_001EEFD0(ctx, base);
    if (friendly && !R32(weapon + 4)) W32(weapon + 4, sighted);
    // (signed: the record's count of all its rounds isn't kept with ours reloaded by hand and goes through 0 to
    // 0xFFFFFFFF: that shot wasn't seen as one, and the magnum's fourth kept the game's 1.8 s wait and its whole fire
    // animation, user 2026-12-25)
    bool shot = int32_t(Rounds(weapon) - rounds) < 0;
    if (shot && R32(weapon + kWeaponOwner) == Player()) range::OnShot(), onslaught::OnShot();
    if (hidden) G<uint16_t>(hidden) = uint16_t(std::min<uint32_t>(saved + G<uint16_t>(hidden), 0xFFFF));
    if (hidden2) G<uint16_t>(hidden2) = uint16_t(std::min<uint32_t>(saved2 + G<uint16_t>(hidden2), 0xFFFF));
    if (hidden3) G<uint16_t>(hidden3) = uint16_t(std::min<uint32_t>(saved3 + G<uint16_t>(hidden3), 0xFFFF));
    if (hidden) {
        // a reload the game started anyway (4 by the state machine, 5 by FUN_001BB340) on a gun reloaded by hand:
        // taken back before its animation runs, and told (the silver guns', user 2026-12-08)
        const uint32_t after = R32(weapon + kWeaponState);
        if ((after == 4 || after == 5) && after != state_before) {
            W32(weapon + kWeaponState, state_before == 4 || state_before == 5 ? 0 : state_before);
            LOGR("vr reload: the game's own reload (state %u) started on %s, taken back to %u", after,
                 weapons::HeldCode().c_str(), R32(weapon + kWeaponState));
        }
    }
    RestoreAmmo(weapon, kept);
    uint32_t me = R32(weapon + kWeaponOwner);
    // the rapid fire cheat: a shot's wait, its fire mode's +0x20, is that many times shorter
    uint32_t faster = onslaught::CheatsOff() ? 1 : std::clamp(game::Opt().rapid_fire, 1u, 4u);
    if (shot && me == Player() && wait > 0) wait /= float(faster);
    // the walther semi-automatic (user 2026-12-09): no pause for its bolt after a shot, the next as quick as a pull
    // (the magnum's too: a shot each trigger pull, user 2026-12-09; quicker still, user 2026-12-25: 0.1 s)
    if (const std::string hc = weapons::HeldCode();
        shot && me == Player() && wait > 0.15f && (hc == "SNR" || hc == "SN5" || hc == "MGN" || hc == "MG5"))
        wait = hc[0] == 'M' ? 0.1f : 0.15f;
    if (me == Player()) ThrowGrenade(ctx, base, me);
    if (shot && me == Player() && game::VrDualOn()) game::VrDualRightShot();
    if (me == Player()) game::VrDualFire(ctx, weapon, dt, float(faster));  // (the left hand's gun)
    if (shot && me == Player()) mode_shots++;
    if (shot && me == Player()) {
        // the fire mode's byte at each shot, and the shots a pull of the trigger fired (user 2026-11-29: the mp5's
        // modes fired alike): one line a pull, its mode and count
        static uint32_t pull_shots = 0;
        static uint8_t pull_mode = 0;
        static int64_t last_ms = 0;
        const int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch()).count();
        // (the pointer checked: a wrong path read past memory on the walther's first shot, user 2026-12-01: a crash)
        auto heap = [](uint32_t v) { return v >= 0x80000000u && v < 0x84000000u; };
        // (the mode's the weapon's ammo record's +0x20, 0..2: vr_reload.cpp FireModeAnim, FUN_001BAE70)
        const uint32_t am = R32(weapon + kWeaponAmmo);
        const uint8_t mode = heap(am) ? G<uint8_t>(am + 0x20) : 0xFF;
        if (pull_shots && (now_ms - last_ms > 400 || mode != pull_mode)) {
            LOGR("weapons: a pull fired %u in mode %u (wait %.3f s)", pull_shots, pull_mode, rest);
            pull_shots = 0;
        }
        pull_shots++, pull_mode = mode, last_ms = now_ms;
    }
    if (me == Player()) {
        if (R32(weapon + kWeaponState) != 1 || wait != rest) g_idle_early = false;
        else if (g_idle_early) W32(me + kPlayerFireRequest, 0);  // the fire request is spent, as on the console
    }
    if (wait == rest) return;
    wait = WholeFrames(wait, rest <= 0 && rest > -dt ? rest : -dt);
}

// animation controller
constexpr uint32_t kAnimOwner = 0;
constexpr uint32_t kAnimClip = 0x54;
constexpr uint32_t kAnimName = 0x5C;
constexpr uint32_t kAnimFrom = 0x90;
// animation clip
constexpr uint32_t kAnimClipHash = 0x18;
constexpr uint32_t kAnimClipFades = 0x88;
constexpr uint32_t kFadeSize = 0x28;
constexpr uint32_t kAnimClipFadeSlot = 0x1C8;  // the current fade
constexpr uint32_t kFireLoopHash = 0x6D9D2AC0;

static bool IsFireClip(const std::string& name) {
    static const char* fire[] = {"S_100", "S_110", "S_114", "S_130", "S_170", "S_176"};
    bool fired = false;
    for (auto f : fire) fired |= name.size() >= 5 && name.compare(name.size() - 5, 5, f) == 0;
    return fired;
}

// the idle clip's last part, the gun's inspection (the arms bring the gun up, an MP5's magazine pulled to look at),
// skipped in vr (user 2026-12-01: unneeded with the gun in the hand). Facts from black-pc's notes: every FP_<gun>_S_001
// is a sequence (+0 low byte 2, the next byte its child count, children's pointers from +0x10) of the plain idle loop
// and, last, the inspection's leaf (low byte 0x16, its length in frames at +4); the clip's player [ac+0x54] keeps the
// time in 60 Hz frames at +0x14 (not wrapped: taken modulo the length), the previous at +0x18, the length +0x1C, the
// node +0x0C. At the inspection's start both times go on to the next loop's
static bool AnimNum(uint32_t va, float& v, bool& is_int) {
    uint32_t u = R32(va);
    if (u < 100000) return v = float(u), is_int = true, true;
    float f;
    std::memcpy(&f, &u, 4);
    if (!(f >= 0 && f < 1e7f)) return false;
    return v = f, is_int = false, true;
}
char g_player_clip[16] = {};  // the player's clip now (dev_handlog, vr_gun.cpp: a log's word, not synchronised)
static void SkipInspection(uint32_t ac) {
    const bool supp = weapons::SuppressorAnimCut();
    if (!xr::Active() && !supp) return;
    const std::string name = ReadCString(ac + kAnimName, 13);
    std::strncpy(g_player_clip, name.c_str(), 15);
    {
        static int names = 0;
        static std::set<std::string> seen;
        if (names < 40 && seen.insert(name).second) names++, LOGR("weapons: the player's clip %s", name.c_str());
        // (the M16+M203's every change, user 2026-12-04: an M203 reload still seemed to play after its shots)
        static std::string last;
        static int bns = 0;
        if (name != last && bns < 120 && weapons::HeldCode() == "BNS") bns++, LOGR("weapons: BNS clip %s", name.c_str());
        last = name;
    }
    // the M203's fire clip (FP_bns_S_126, 2.8 s after each grenade: user 2026-12-06, still played), and every gun's
    // draw (S_102, S_173 when empty: black-pc's notes, the pistol's 67 frames; it racks the gun as it comes up, and
    // the off hand couldn't take the gun till it was done, user 2026-12-09): run to its end
    // (not the launchers': their reload by hand rides where the game draws the off hand, user 2026-12-09: the
    // grenade launcher's broke)
    // (nor the shotguns': the SPAS's hold changed after reloading, user 2026-12-09: their draw played as before)
    const bool launcher = name.compare(0, 6, "FP_GL_") == 0 || name.compare(0, 7, "FP_RPG_") == 0 ||
                          name.compare(0, 6, "FP_SG_") == 0 || name.compare(0, 5, "FP_RM") == 0;
    const bool draw = !launcher && name.size() > 7 && name.compare(0, 3, "FP_") == 0 &&
                      (name.compare(name.size() - 6, 6, "_S_102") == 0 || name.compare(name.size() - 6, 6, "_S_173") == 0);
    // the walther: every clip but its idle run to its end (user 2026-12-09: semi-automatic, no reload or bolt
    // animation, the gun and hand still)
    // the magnum's too (its clips are FP_mgn_, lower case; _S_100 its fire clip moved the gun and the reticle,
    // user 2026-12-09), all but its idle and its reload (_S_101)
    const bool magnum = name.compare(0, 7, "FP_mgn_") == 0 && name.size() > 7 &&
                        name.compare(name.size() - 6, 6, "_S_101") != 0;
    const bool walther = (name.compare(0, 6, "FP_SR_") == 0 || magnum) && name.size() > 6 &&
                         name.compare(name.size() - 6, 6, "_S_001") != 0;
    const bool idle = name.size() >= 6 && name.compare(name.size() - 6, 6, "_S_001") == 0;
    if (name == "FP_bns_S_126" || draw || walther || (supp && !idle)) {
        uint32_t pl = R32(ac + kAnimClip);
        float total, t;
        bool total_int, t_int;
        if (pl >= 0x80000000u && pl < 0x84000000u && AnimNum(pl + 0x1C, total, total_int) && AnimNum(pl + 0x14, t, t_int) &&
            total > 1 && total < 20000 && t < total - 1) {
            const float end = total - 1;
            for (uint32_t off : {0x14u, 0x18u}) {
                if (t_int) W32(pl + off, uint32_t(end));
                else std::memcpy(HostPtr(pl + off), &end, 4);
            }
            static int told = 0;
            if (told++ < 20 || supp) LOGR("weapons: %s run to its end (%.0f of %.0f)", name.c_str(), t, total);
        }
        return;
    }
    if (name.size() < 7 || name.compare(0, 3, "FP_") != 0 || name.compare(name.size() - 6, 6, "_S_001") != 0) return;
    auto heap = [](uint32_t a) { return a >= 0x80000000u && a < 0x84000000u; };
    // (the first build logged nothing: each way out said once, with what it read)
    static std::set<std::string> why_told;
    auto out = [&](const char* why, uint32_t a, uint32_t b) {
        if (why_told.insert(name + why).second)
            LOGR("weapons: %s inspection not found: %s (%08X %08X)", name.c_str(), why, a, b);
    };
    uint32_t pl = R32(ac + kAnimClip);
    if (!heap(pl)) return out("player", pl, 0);
    uint32_t node = R32(pl + 0x0C);
    if (!heap(node) || (R32(node) & 0xFF) != 2) return out("node", node, heap(node) ? R32(node) : 0);
    // (the clip is a sequence of one sequence, the user's run: 0x102, its length -1.0f; the loop and the inspection
    // are that one's children): down through lone children to the sequence with two or more, its last the leaf
    int n = (R32(node) >> 8) & 0xFF;
    for (int depth = 0; n == 1 && depth < 4; depth++) {
        uint32_t only = R32(node + 0x10);
        if (!heap(only) || (R32(only) & 0xFF) != 2) return out("lone child", only, heap(only) ? R32(only) : 0);
        node = only, n = (R32(node) >> 8) & 0xFF;
    }
    if (n < 2) return out("children", R32(node), R32(node + 4));
    uint32_t last = R32(node + 0x10 + 4 * (n - 1));
    if (!heap(last) || (R32(last) & 0xFF) != 0x16) return out("leaf", last, heap(last) ? R32(last) : 0);
    float leaf_f;
    bool leaf_int;
    if (!AnimNum(last + 4, leaf_f, leaf_int)) return out("leaf length", last, R32(last + 4));
    int leaf = int(leaf_f + 0.5f);
    float total, t;
    bool total_int, t_int;
    if (!AnimNum(pl + 0x1C, total, total_int) || !AnimNum(pl + 0x14, t, t_int)) return;
    static std::set<std::string> told;
    if (told.insert(name).second)
        LOGR("weapons: %s idle %.0f frames (%s), inspection %d at the end, time %.1f (%s)", name.c_str(), total,
             total_int ? "int" : "float", leaf, t, t_int ? "int" : "float");
    if (leaf <= 0 || total <= leaf || total > 20000) return;
    float phase = std::fmod(t, total);
    if (phase < total - leaf - 1) return;
    float next = t - phase + total;
    for (uint32_t off : {0x14u, 0x18u}) {
        if (t_int) W32(pl + off, uint32_t(next));
        else std::memcpy(HostPtr(pl + off), &next, 4);
    }
    static int skipped = 0;
    if (skipped++ < 10) LOGR("weapons: %s's inspection skipped (%.0f to %.0f)", name.c_str(), t, next);
}

// A fire clip that ends before the wait does hands over to the idle early: the request would start it again.
// An idle fading in over a looping fire clip holds it still instead of running it into its next shot
X86_EXTERN_FUNC(__imp__sub_0017B130);
X86_FUNC(sub_0017B130) {
    uint32_t ac = R32(ctx.esp + 4);
    uint32_t from = R32(ac + kAnimFrom);
    uint32_t clip = R32(ac + kAnimClip);
    if (R32(ac + kAnimOwner) != Player() || !clip) return __imp__sub_0017B130(ctx, base);
    SkipInspection(ac);
    int16_t slot = G<int16_t>(clip + kAnimClipFadeSlot);
    uint32_t fade = clip + kAnimClipFades + slot * kFadeSize;
    __imp__sub_0017B130(ctx, base);
    if (G<int16_t>(clip + kAnimClipFadeSlot) == slot || FrameShare() >= 1) return;
    uint32_t weapon = R32(R32(ac + kAnimOwner) + kPlayerWeapon);
    if (weapon && R32(weapon + kWeaponState) == 1) {
        if (!IsFireClip(ReadCString(ac + kAnimName, 13))) g_idle_early = true;
    }
    // from +0x10 3 and its hash: the looping fire clip
    bool fire = from && R32(from + 0x10) == 3 && R32(from + kAnimClipHash) == kFireLoopHash;
    if (fire && G<uint16_t>(fade + 0x24)) W32(fade + 0x18, 2);
}

// how long a shot holds an enemy's gun sound: past the wait
X86_EXTERN_FUNC(__imp__sub_0013FC20);
X86_FUNC(sub_0013FC20) {
    float& hold = G<float>(ctx.esp + 8);
    hold = WholeFrames(hold, Dt());
    __imp__sub_0013FC20(ctx, base);
}

// physics [kPhysics]: +0 the solver
constexpr uint32_t kPhysics = 0x2D45F4;
constexpr uint32_t kSolverWorld = 0x18;
// physics world
constexpr uint32_t kPhysicsBodyEnd = 0x270;
constexpr uint32_t kPhysicsBodies = 0x29C;
constexpr uint32_t kPhysicsGravity = 0x360;
constexpr uint32_t kPhysicsGravityStep = 0x370;  // gravity a step squared
constexpr uint32_t kPhysicsStep = 0x380;
constexpr uint32_t kPhysicsRate = 0x384;
constexpr uint32_t kPhysicsRestLimit = 0x390;
// body
constexpr uint32_t kBodyNext = 0x2C;
constexpr uint32_t kBodyImpulse = 0x90;

// bodies stepped by the old step move by the new one
static void ScaleBodies(uint32_t world, float by) {
    static const uint32_t kMove[] = {0x20, 0x24, 0x28, 0x30, 0x34, 0x38, 0xA0, 0xA4, 0xA8};
    uint32_t body = R32(world + kPhysicsBodies);
    for (int left = 4096; body && body != world + kPhysicsBodyEnd && left; left--, body = R32(body + kBodyNext)) {
        for (uint32_t at : kMove) G<float>(body + at) *= by;
        // gravity a step squared, an impulse on top of it a step
        for (int i = 0; i < 12; i += 4) {
            float g = G<float>(world + kPhysicsGravityStep + i);
            float& impulse = G<float>(body + kBodyImpulse + i);
            impulse = (impulse - g) * by + g * by * by;
        }
        G<float>(body + 0x9C) *= by * by;
    }
}

// The physics world steps once a frame by the frame time of the level's start and bodies hold their move a step:
// both follow the real frame time, before the characters write theirs
static bool g_rest_tick;
void PhysicsTime(X86Context&, uint8_t*) {
    coop::MarkSimulated();  // co-op: from here the code runs on to the player update at 0x1F1201
    uint32_t physics = R32(kPhysics);
    uint32_t solver = physics ? R32(physics) : 0;
    uint32_t world = solver ? R32(solver + kSolverWorld) : 0;
    float dt = FrameTime();
    float share = FrameShare();
    if (!world || !(dt > 0)) return;
    float& step = G<float>(world + kPhysicsStep);
    if (step > 0 && step != dt) ScaleBodies(world, dt / step);
    step = dt;
    G<float>(world + kPhysicsRate) = 1 / dt;
    for (int i = 0; i < 16; i += 4) {
        G<float>(world + kPhysicsGravityStep + i) = G<float>(world + kPhysicsGravity + i) * dt * dt;
    }
    // a body rests once its move a step stays under a limit for a count of steps: the limit shrinks with the
    // step, the count runs at the game's frame rate
    static float limit;
    static float written;
    static float ticks;
    float& now = G<float>(world + kPhysicsRestLimit);
    if (now != written) limit = now;
    now = written = limit * share * share;
    ticks += share;
    g_rest_tick = ticks >= 1;
    if (g_rest_tick) ticks -= 1;
}
bool BodyRestTick(X86Context&, uint8_t*) { return g_rest_tick; }

// a body's damping is a factor a step, its top speed a move a step
void BodyDamping(X86Context& ctx, uint8_t*) {
    for (int i = 0; i < 2; i++)
        if (float& keep = ctx.xmm[i].f[0]; keep > 0) keep = std::pow(keep, FrameShare());
}
void BodyTopSpeed(X86Context& ctx, uint8_t*) { ctx.xmm[1].f[0] *= FrameShare(); }

// a joint lets its bodies turn apart by at most a set angle a step
void JointTurnCap(X86Context& ctx, uint8_t*) { ctx.xmm[0].f[0] *= FrameShare(); }
void JointTurnCapNext(X86Context& ctx, uint8_t*) { ctx.xmm[6].f[0] *= FrameShare(); }

// contacts are searched this far ahead at least: twice the fall of a step at the game's frame rate
void ContactReach(X86Context& ctx, uint8_t*) { ctx.xmm[1].f[0] = 1 / G<float>(kGameFrameTime); }

// a ragdoll brakes for a wall within 8 frames of its speed: frames of the game's frame rate
void RagdollLookAhead(X86Context& ctx, uint8_t*) {
    if (float share = FrameShare(); share > 0) ctx.xmm[0].f[0] /= share;
}

// A joint's error, its anchors apart or a turn past its limit or lock, is put right within one step and that push
// stays on as speed: put right within a frame of the game's frame rate instead.
// xmm1 the gap of the anchors after the step, xmm2 the part of it the bodies' own motion makes
void JointAnchorGap(X86Context& ctx, uint8_t*) {
    float share = FrameShare();
    for (int i = 0; i < 4; i++) {
        float motion = ctx.xmm[2].f[i];
        ctx.xmm[1].f[i] = motion + (ctx.xmm[1].f[i] - motion) * share;
    }
}

// the turn a step may make on each of three axes, from [esp+0x60] to [esp+0x80]: a lock, or a limit already
// passed, asks for a turn back
constexpr uint32_t kJointTurnLow = 0x60;
constexpr uint32_t kJointTurnHigh = 0x80;
void JointTurnBack(X86Context& ctx, uint8_t*) {
    float share = FrameShare();
    for (uint32_t axis = 0; axis < 12; axis += 4) {
        float& low = G<float>(ctx.esp + kJointTurnLow + axis);
        float& high = G<float>(ctx.esp + kJointTurnHigh + axis);
        bool locked = low == high;
        if (locked || high < 0) high *= share;
        if (locked || low > 0) low *= share;
    }
}

constexpr uint32_t kShardAngle = 0xF4;

// Glass shards (0x1690D0, 0x110 bytes each) move, turn and count down once a frame of the game's frame rate
static bool g_shard_tick;
X86_EXTERN_FUNC(__imp__sub_001690D0);
X86_FUNC(sub_001690D0) {
    static float ticks;
    ticks += FrameShare();
    g_shard_tick = ticks >= 1;
    if (g_shard_tick) ticks -= 1;
    __imp__sub_001690D0(ctx, base);
}
bool ShardTick(X86Context&, uint8_t*) { return g_shard_tick; }

// xmm1 the gain of a shard's turn a frame
void ShardSpinGain(X86Context& ctx, uint8_t*) { ctx.xmm[1].f[0] *= FrameShare(); }

// xmm1 the new turn a frame: the angle takes a share of it
void ShardTurn(X86Context& ctx, uint8_t*) {
    ctx.xmm[0].f[0] = G<float>(ctx.ebx + kShardAngle) + ctx.xmm[1].f[0] * FrameShare();
}

// xmm0 the gain of a shard's move a frame, then the new move
void ShardStep(X86Context& ctx, uint8_t*) {
    float share = FrameShare();
    for (int i = 0; i < 4; i++) ctx.xmm[0].f[i] *= share;
}

// LOD and draw distances reach this many times farther: each compare sees a distance that much shorter or a
// limit that much longer. Characters, props, pickups, ground cover, particles and bullet holes
static float Reach() { return float(std::clamp(game::Opt().draw_distance, 1u, 8u)); }
void DistanceShorter(X86Context& ctx, uint8_t*) { ctx.xmm[0].f[0] /= Reach(); }
void LodDistance(X86Context& ctx, uint8_t*) { ctx.xmm[0].f[0] *= VrDistance() / Reach(); }
// a particle's fade distances (near fade start, far cut, their ramps) scale by the view's [+0x50], one over its half
// width at the near plane: the 160 degree vr view made it 6x smaller, which turned the smoke's near fade inside out
// and hid it (user: explosions showed fire, no smoke). xmm1 holds it from 0x16DF4D to 0x16DFFB
void ParticleView(X86Context& ctx, uint8_t*) { ctx.xmm[1].f[0] /= VrDistance(); }
void DistanceShorterSquared(X86Context& ctx, uint8_t*) { ctx.xmm[0].f[0] /= Reach() * Reach(); }
void LimitLonger(X86Context& ctx, uint8_t*) { ctx.xmm[0].f[0] *= Reach(); }
// a character's detail (0x1C5655: xmm1 its distance times the view's width, against its model's own distances at edi +0x28):
// the 160 degree vr view made that 6x farther too, so enemies went to their coarse models a few metres off (user 2026-12-28:
// "low-poly ... when I first saw them"). Given back the hip view, as the props' above
void CharacterDetail(X86Context& ctx, uint8_t*) {
    static const bool old = std::filesystem::exists(app::ExeDir() / "dev_lodold");
    static const bool log = std::filesystem::exists(app::ExeDir() / "dev_lodlog");
    if (log) {
        static uint32_t n;
        if (n++ % 60 == 0)
            LOGR("character detail: %08X at %.1f m, view x%.2f, given x%.2f, %u levels past %.1f %.1f %.1f %.1f, dying %u, level %u",
                 R32(ctx.ebp + 8), double(ctx.xmm[0].f[0]), double(ctx.xmm[1].f[0] / ctx.xmm[0].f[0]), double(VrDistance()),
                 unsigned(G<uint8_t>(ctx.edi + 0x6B)), double(G<float>(ctx.edi + 0x28)), double(G<float>(ctx.edi + 0x2C)),
                 double(G<float>(ctx.edi + 0x30)), double(G<float>(ctx.edi + 0x34)), R32(R32(ctx.ebp + 8) + 0x324),
                 unsigned(G<uint8_t>(R32(ctx.ebp + 8) + 0xC8)));
    }
    ctx.xmm[1].f[0] *= (old ? 1 : VrDistance()) / Reach();
}
void PropLimit(X86Context& ctx, uint8_t*) { ctx.xmm[2].f[0] *= Reach() * Reach(); }
constexpr uint32_t kParticleFarCut = 0xC4;
constexpr uint32_t kCameraFarCut = 0x88;

// edi a particle type, xmm1 the view's scale, xmm2 its far cut under the camera's (edx): the fade before
// it starts as much farther as the cut got
void ParticleFade(X86Context& ctx, uint8_t*) {
    float cut = std::min(G<float>(ctx.edi + kParticleFarCut) * ctx.xmm[1].f[0], G<float>(ctx.edx + kCameraFarCut));
    if (Reach() > 1 && cut > 0) ctx.xmm[3].f[0] *= ctx.xmm[2].f[0] / cut;
}

// ground cover and its patches
constexpr uint32_t kCoverPatches = 0x28;
constexpr uint32_t kPatchCount = 63;
constexpr uint32_t kPatchSize = 16;
constexpr uint32_t kPatchDistance = 4;

// ebx the ground cover, 63 patches a frame: full, a nearer patch replaces the farthest
void GroundCoverFull(X86Context& ctx, uint8_t*) {
    if (ctx.eax < kPatchCount || game::Opt().draw_distance <= 1) return;
    uint32_t list = ctx.ebx + kCoverPatches;
    uint32_t last = list;
    for (uint32_t at = list + kPatchSize; at < list + kPatchCount * kPatchSize; at += kPatchSize)
        if (G<float>(at + kPatchDistance) > G<float>(last + kPatchDistance)) last = at;
    if (!(ctx.xmm[2].f[0] < G<float>(last + kPatchDistance))) return;
    W32(last, R32(ctx.ebp + 8));
    G<float>(last + kPatchDistance) = ctx.xmm[2].f[0];
    G<float>(last + 8) = ctx.xmm[1].f[0];
    G<uint8_t>(last + 0xC) = uint8_t(ctx.ecx);
    G<uint8_t>(last + 0xD) = ctx.edx == 2;
}

// draw lists 0, 2 and 3 hold every mesh in reach: a full list drops the rest
void DrawListRoom(X86Context&, uint8_t*) {
    static const uint32_t caps[] = {4096, 0, 2048, 512};
    static uint32_t room[4];
    uint32_t list = R32(kDisplay) + kDisplayDrawLists;
    for (int i = 0; i < 4; i++, list += kDrawListSize) {
        if (!caps[i]) continue;
        if (!room[i]) room[i] = mem::AllocSystem(caps[i] * 28);
        W32(list + kDrawListRoom, room[i]);
        if (R32(list + 4)) W32(list + 4, room[i] + caps[i] * 20);
        W32(list + kDrawListCap, caps[i]);
    }
}

// reload animations start the screen blur
// (never in the headset: a full view blur there is sickening)
bool ReloadBlur(X86Context& ctx, uint8_t*) {
    // dev_modelog: every first-person animation that gets here, by name (to find the fire-mode change's)
    static const bool dev = std::filesystem::exists(app::ExeDir() / "dev_modelog");
    if (dev) {
        char name[32] = {};
        std::memcpy(name, HostPtr(ctx.ebp + 0x5C), 31);
        LOGR("dev_modelog: fp animation %s", name);
    }
    return game::Opt().reload_blur && !xr::Active();
}

// the blur holds for the animation's frames times the last frame's time: frames of the game's frame rate instead
constexpr uint32_t kAnimationFrames = 0x1C;
void ReloadBlurHold(X86Context& ctx, uint8_t*) {
    float frames = G<float>(ctx.ecx + kAnimationFrames);
    ctx.xmm[0].f[0] = frames * G<float>(kGameFrameTime);
}

// A or Start on any pad, or the left mouse button, on the press
static bool SkipPressed() {
    static bool held = true;
    bool down = input::LeftButton();
    for (int port = 0; port < 4; port++) {
        input::Pad pad = input::Poll(port);
        down |= pad.analog[0] || (pad.buttons & 0x10);
    }
    bool pressed = down && !held;
    held = down;
    return pressed;
}

// film player: +0 the movie
constexpr uint32_t kFilmName = 0x84;
constexpr uint32_t kFilmFlags = 0x198;
constexpr uint32_t kFilmState = 0x1A8;
constexpr uint32_t kFilmStop = 0x1B9;
constexpr uint32_t kFilmPlaying = 0x1C;  // the last state
// movie
constexpr uint32_t kMovieFrameLength = 0x54;
constexpr uint32_t kMovieClockStep = 0x5C;

namespace room { bool Shown(); }  // native/room.cpp
std::atomic<uint32_t> g_room_film{~0u};
std::atomic<int64_t> g_room_seen{0}, g_room_started{0}, g_room_skipped{0};
std::atomic<bool> g_room_intro{false};

// The film player, one for every film: a film ends on a press unless the film table marks it as menu background,
// the logos (LO_) and the film after pressing start (02_) as they begin when intros are skipped
void SkipVideo(X86Context&, uint8_t*) {
    bool pressed = SkipPressed();
    uint32_t game_object = R32(kGame);
    uint32_t player = game_object + kFrontEnd + kFilmPlayer;
    uint32_t film = R32(game_object + kCurrentFilm);
    uint32_t state = R32(player + kFilmState);
    bool background = film < kFilms && G<uint8_t>(kFilmTable + film * kFilmEntry + kFilmBehindMenu);
    if (pressed) LOGI("film %u: press in state %X, flags %X", film, state, R32(player + kFilmFlags));
    // a film keeps the frame time of its start: its frame length, and its clock's step
    if (uint32_t movie = R32(player); movie && state >= 4 && state <= kFilmPlaying) {
        G<float>(movie + kMovieFrameLength) = G<float>(kGameFrameTime);
        G<float>(movie + kMovieClockStep) = G<float>(game_object + kGameClockStep);
    }
    // the room's folder shows the menus without their background film (the user): stopped as it plays
    // (or none at all: MENU VIDEOS off)
    if (background && state >= 2 && state <= kFilmPlaying && (room::Shown() || !game::Opt().menu_videos)) {
        static uint32_t stops = 0;
        static uint32_t was = ~0u;
        if (!G<uint8_t>(player + kFilmStop) && (film != was || ++stops % 100 == 0))
            LOGR("menu videos: film %u stopped in state %X (%u)", was = film, state, stops);
        G<uint8_t>(player + kFilmStop) = 1;
    }
    if (background || state < 2 || state > kFilmPlaying) return;
    std::string name = ReadCString(player + kFilmName, 8);
    // (the film after start: by its page, its file isn't 02_ on every disc: C_N_US on the us one)
    const uint32_t ui = R32(layout::kUi);
    const bool start_film = name.rfind("02_", 0) == 0 ||
                            (ui && std::strncmp(static_cast<const char*>(HostPtr(ui + layout::kPageName)), "IntroCredits", 12) == 0);
    bool intro = name.rfind("LO_", 0) == 0 || start_film;
    // the film after pressing start (user 2026-12-29): a player's first run only, unless asked for every time
    static const bool seen = game::Opt().intro_seen;  // (as this launch began: the one showing now plays out)
    if (start_film && state == kFilmPlaying && !game::Opt().intro_seen) {
        std::lock_guard<std::recursive_mutex> lock(app::UiLock());
        game::Opt().intro_seen = true;
        app::Save();
        LOGR("intro film: the first run's");
    }
    const bool skip = game::Opt().skip_intros || (start_film && seen && !game::Opt().intro_film);
    if (pressed || (skip && intro)) G<uint8_t>(player + kFilmStop) = 1;
    // the room's TV (native/room.cpp): this film, seen now; a new film when it changes or ran out a while ago
    const int64_t now = SteadyNowMs();
    if (film != g_room_film.load() || now - g_room_seen.load() > 1000) {
        g_room_film = film, g_room_started = now, g_room_skipped = 0;
        g_room_intro = intro;
    }
    if (pressed && !g_room_skipped.load()) g_room_skipped = now;
    g_room_seen = now;
}

// the room's TV (native/room.cpp, render thread): a film playing (seen in the last 300 ms), not the menus' background
namespace game {
bool RoomFilm(bool& intro, int64_t& started_ms, int64_t& skipped_ms) {
    if (SteadyNowMs() - g_room_seen.load() > 300) return false;
    intro = g_room_intro.load(), started_ms = g_room_started.load(), skipped_ms = g_room_skipped.load();
    return true;
}
}  // namespace game

// A weapon switch over the shoulder takes the next carried gun, never the one on the ground (user 2026-12-02). The
// game takes the pickup the player stands by (the world's +0x5848) in the player's controls (0x1EC450: the action's
// button pressed, 0x1EC9xx-0x1ECAA7) and in the weapon's switch (0x1F0650: its state 2, 0x1F068F); both call the
// pickup 0x1C9DD0. For 1.5 s after a switch over the shoulder that pickup is hidden from them, and put back after
namespace {
struct HidePickup {
    uint32_t world = 0, saved = 0;
    HidePickup() {
        if (!xr::Active() || !game::VrShoulderSwitching()) return;
        world = R32(0x2D0D64);
        if (world < 0x80000000u || world >= 0x84000000u) {
            world = 0;
            return;
        }
        saved = R32(world + 0x5848);
        if (!saved) {
            world = 0;
            return;
        }
        W32(world + 0x5848, 0);
        static int told = 0;
        if (told++ < 10) LOGR("weapons: the pickup by the player kept out of a switch over the shoulder");
    }
    ~HidePickup() {
        // (put back unless the game set another meanwhile)
        if (world && !R32(world + 0x5848)) W32(world + 0x5848, saved);
    }
};
}  // namespace
namespace game {
void VrPickupBefore();  // vr_pickup.cpp: a weapon by a hand is the one the player stands by
void VrPickupAfter();
void VrPickupTouch();
}
// the pickups' update: +0x5848 cleared, then set by the touch test (0x1EACE0) of each
X86_EXTERN_FUNC(__imp__sub_001EAF40);
X86_FUNC(sub_001EAF40) {
    __imp__sub_001EAF40(ctx, base);
    game::VrPickupTouch();
}
X86_EXTERN_FUNC(__imp__sub_001EC450);
X86_FUNC(sub_001EC450) {
    game::VrPickupBefore();
    {
        HidePickup hide;
        __imp__sub_001EC450(ctx, base);
    }
    game::VrPickupAfter();
}
X86_EXTERN_FUNC(__imp__sub_001F0650);
X86_FUNC(sub_001F0650) {
    HidePickup hide;
    __imp__sub_001F0650(ctx, base);
}
