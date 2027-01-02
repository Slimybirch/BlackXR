// The title's Direct3D 8 calls drawn with Vulkan 1.1, dynamic rendering and a timeline semaphore. The SDK's
// translated shaders are HLSL, which glslang turns into SPIR-V (vk_shader.cpp).
#include <deque>
#include <condition_variable>
#include <cstring>
#include <zlib.h>

#include "room.h"
#include "game/room_assets.h"

// the room's embedded files by name, for room.cpp's sounds (the arrays live in this file alone)
namespace room {
bool Asset(const char* name, const unsigned char*& data, size_t& size) {
    for (const auto& f : room_assets::kFiles)
        if (!std::strcmp(f.name, name)) return data = f.data, size = f.size, true;
    return false;
}
}  // namespace room
#include <vulkan/vulkan.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <set>
#include <unordered_map>
#include <thread>
#include <vector>

#include <dxgiformat.h>
#include <imgui.h>
#include <backends/imgui_impl_vulkan.h>

#include "app/app.h"
#include "common/aspect.h"
#include "common/menu.h"
#include "common/options.h"
#include "core/log.h"
#include "d3d/gpu_frame.h"
#include "d3d/stereo.h"
#include "gpu/backend.h"
#include "gpu/shaders.h"
#include "gpu/texture.h"
#include "gpu/vertex.h"
#include "host.h"
#include "perf_frame.h"
namespace stereo {
}  // namespace stereo
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "vk_shader.h"
#include "game/vr_chest.h"
#include "game/vr_lights.h"
#include "game/range_models.h"
#include "game/range_extra.h"
#include "game/range_objects.h"
#include "xr.h"
#include "cull.h"

#ifdef _WIN32
// (declared here: windows.h's macros clash with the names below)
extern "C" __declspec(dllimport) void* __stdcall GetCurrentThread();
extern "C" __declspec(dllimport) int __stdcall QueryThreadCycleTime(void*, unsigned long long*);
#else
#include <sys/resource.h>
#include <unistd.h>
#include <time.h>
#endif

namespace app {
void SetPanelPass(bool on);  // src/common/menu.cpp: imgui is drawing the settings panel's own image
}
namespace weapons {
int64_t LastDropMs();  // weapons.cpp: when a weapon was last dropped as a pickup (steady ms), 0 never
}
namespace game {
float VrViewLift();  // src/game/vr_body.cpp
bool VrGunPose(float yaw, float pitch, const float* frame, int hand, float* rot, float* pos);  // src/game/vr_gun.cpp
bool VrPoseArms(float yaw, float pitch, const float* frame, float (*c)[4], const uint8_t* vb, uint32_t stride,
                const void* indices, bool index16, uint32_t index_count, int32_t base_vertex);  // vr_gun.cpp: own hands
bool VrMeleeHidden();  // src/game/vr_body.cpp: a melee swing is on
bool VrGunAway();      // vr_grenade.cpp: a grenade in the hand, or empty
bool VrStock(const uint8_t* vb, uint32_t stride, uint32_t vbytes, const void* indices, bool index16, uint32_t count,
             int32_t base, bool strip, const uint8_t*& verts, uint32_t& vbytes_out, const uint16_t*& idx,
             uint32_t& icount);
bool VrMirror(const uint8_t* vb, uint32_t stride, uint32_t vbytes, const void* indices, bool index16, uint32_t count,
              int32_t base, bool strip, const uint8_t*& verts, uint32_t& vbytes_out, const void*& idx,
              uint32_t& icount);  // vr_gun.cpp
void VrDumpGunTexture(uint32_t key, const uint8_t* px, uint32_t pitch, uint32_t w, uint32_t h);  // vr_gun.cpp
bool VrMenuOverPlay(bool hints = false);  // vr_body.cpp: the game paused over play (its pause menu)
bool VrPausePage();                       // vr_body.cpp: a menu page over play
float VrVignette();     // vr_body.cpp: the comfort vignette's darkening now, 0..1
float OnslaughtNight();      // onslaught.cpp: the world's light at night (0 not night), any thread
float OnslaughtNightTint();  // and how far toward the moonlit colour
bool ExplosionLight(float* pos, float* rgb, float& radius);  // vr_lights.cpp: the newest blast's light, any thread
bool OnslaughtMoon(float* dir);  // onslaught.cpp: the moon's way in the world while there's one to draw
bool VrScopeWanted();                    // vr_gun.cpp: a scoped gun held up near the eye
bool VrScopeEye(xr::EyeView& ev);        // vr_gun.cpp: the scope's view (its camera at the eyepiece, down the barrel)
bool VrScopeLens(int eye, float* lens);  // vr_gun.cpp: where its glass is in an eye's image (the filter's lens, lens2)
bool VrScopeSkin(std::vector<uint8_t>& bgra, uint32_t& size);  // vr_scope.cpp: the game's sniper skin for the lens
bool VrHudWorn();                       // hud.cpp: the health on the wrist, the rounds by the magazine or gun
bool VrHudPlane(int place, float* at, float* axes, float& per, float& radius);  // vr_gun.cpp: where they are now
bool VrDualOn();  // vr_dual.cpp: the left hand has the same gun
bool VrDualPose(float yaw, float pitch, const float* frame, float* rot, float* pos);  // vr_gun.cpp: the left hand's gun
bool VrShortStock(float (*c)[4]);  // the MP5s' stocks in, one in each hand
bool VrPoseDual(float yaw, float pitch, const float* frame, float (*c)[4], uint32_t count);
bool VrReticle(int eye, float* ret, bool left = false);     // vr_gun.cpp: where the barrel points in an eye's image (the filter's ret)
bool VrDotColour(float* rgb);            // hud.cpp: the game's crosshair colour now (what it's over)
bool VrSilencerPose(float* rear, float* front, float* radius);  // vr_silencer.cpp: our silencer, local space
int VrSilencerIcon();  // vr_silencer.cpp: -1 hidden, 0 dark (none in the inventory), 1 bright (one carried)
// the held gun's stock texture painted from its own on a thread (start once a key; take: 0 baking, 1 done, -1 none)
uint64_t VrStockKey(uint64_t content);  // vr_gun.cpp: a stock bake's key, the texture's content and the held gun
bool VrStockFromPack();  // it's painted from the texture as it's drawn, the HD pack's too
void VrStockBakeStart(uint64_t key, std::vector<uint8_t> tex, uint32_t pitch, uint32_t tw, uint32_t th);
int VrStockBakeTake(uint64_t key, std::vector<uint8_t>& out, uint32_t& w, uint32_t& h);
void VrHudWanted(bool& card, bool& tip);
bool OnslaughtScoreWanted();  // onslaught.cpp: its score strip at the hud's top
bool VrIconsWanted();  // vr_icons.cpp: the body's icons this frame (placed for xr's EndFrame)
void VrSetIconTexture(int i, uint64_t texture);  // vr_icons.cpp
bool VrTagsWanted();  // vr_tags.cpp: the partners' name tags this frame (placed for xr's EndFrame)  // vr_totest.cpp: the checklist's card, the off hand's hint, this frame
void VrTotestCardPass(bool on);   // the imgui frame being drawn is the card's
bool VrStockShell();  // the extra mesh is the held shotgun's shell (drawn in the hand too)
bool VrGrenadeInHand();  // vr_grenade.cpp: a hand grenade held (the extra mesh is it)
int64_t VrThrownMs();    // vr_grenade.cpp: steady ms of the last throw (dev_drawdiff)
bool VrM67World(const uint8_t*& verts, uint32_t& bytes, const uint16_t*& idx, uint32_t& count);  // vr_gun.cpp
bool VrM67Crate(const uint8_t*& verts, uint32_t& bytes, const uint16_t*& idx, uint32_t& count);
bool VrOwnTexture(int id, std::vector<uint8_t>& px, uint32_t& w, uint32_t& h);
bool CardsMesh(const uint8_t*& verts, uint32_t& vbytes, const uint16_t*& idx, uint32_t& count);  // vr_cards.cpp
void CardsPaint(uint8_t* bgra, uint32_t w, uint32_t h);
bool CardsUp();
bool OnslaughtSilver();                        // onslaught.cpp: the guns silver
bool VrCardsBones(float yaw, float pitch, const float* frame, float (*c)[4]);  // vr_gun.cpp
bool VrDropAkRounds(uint32_t id, const uint8_t*& verts, uint32_t& vbytes, const uint16_t*& idx, uint32_t& count);  // vr_gun.cpp  // vr_gun.cpp: 1 M67, 2 M433
int VrExtraOwn();        // vr_gun.cpp: the extra mesh's own texture now (0 none)
bool VrPoseGun(float yaw, float pitch, const float* frame, float (*c)[4], const uint8_t* vb, uint32_t stride,
               uint32_t vbytes, const void* indices, bool index16, uint32_t count, int32_t base);  // vr_gun.cpp
bool VrRecording();    // src/game/vr_body.cpp: dev_dumpreload's window
bool VrHandMag(float yaw, float pitch, const float* frame, float (*c)[4]);  // vr_gun.cpp: the magazine in hand
// vr_gun.cpp, the dropped magazines: the held gun noted; one to copy from this draw (its id, its bones); copied or
// not; the ones to draw; one's bones in a gun draw's constants
void VrNoteHeldGun();
bool VrDropToCapture(uint32_t& id, int* rows, int& nrows);
void VrDropCaptured(uint32_t id, bool ok);
int VrDropsLive(uint32_t* ids, int max);
bool VrDropBones(uint32_t id, float yaw, float pitch, const float* frame, float (*c)[4]);
bool VrChestModel(const ChestRow& r, int* rows, int& nrows, const uint8_t*& verts, uint32_t& vbytes, const uint16_t*& idx,
                  uint32_t& count, int& own);  // vr_gun.cpp: the magazines on the chest
void VrChestMeasure(ChestKind kind, const uint8_t* v, uint32_t stride, uint32_t bytes, float* mid, float* up);
bool VrChestBones(const ChestRow& r, int i, const float* mid_m, const float* up_m, float yaw, float pitch,
                  const float* frame, float (*c)[4]);
bool VrChestAkRounds(const ChestRow& r, const uint8_t*& verts, uint32_t& vbytes, const uint16_t*& idx, uint32_t& count);
}

namespace gpu {

namespace {

constexpr int kFrames = 3;
constexpr VkDeviceSize kUploadSize = 32ull << 20;  // per frame: vertices, indices, constants, texture staging
constexpr VkDeviceSize kDrawHeadroom = 2ull << 20;  // a gun draw's later uploads fit in this (Draw)
constexpr VkDeviceSize kUboRange = 3072;           // b0 and b1: 192 vertex constants, DrawConstants under it
constexpr VkDeviceSize kUboAlign = 256;
constexpr VkFormat kBgra = VK_FORMAT_B8G8R8A8_UNORM;
constexpr uint32_t kSetsPerPool = 1024;
static_assert(sizeof(DrawConstants) <= kUboRange);

const char* kBlitHlsl = R"(
cbuffer B : register(b1) { float4 uvrect; float4 opts; };
Texture2D img : register(t0);
Texture2D lut : register(t1);
SamplerState ls : register(s0);
SamplerState ps : register(s1);
struct O { float4 p : SV_Position; float2 uv : TEXCOORD0; };
O vs(uint id : SV_VertexID) {
    O o;
    float2 t = float2((id << 1) & 2, id & 2);
    o.p = float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
    o.uv = uvrect.xy + t * uvrect.zw;
    return o;
}
float4 psmain(O i) : SV_Target {
    float4 c = 0;
    int n = max((int)opts.z, 1);
    float2 px = fwidth(i.uv);
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) c += img.SampleLevel(ls, i.uv + px * ((float2(x, y) + 0.5) / n - 0.5), 0);
    c /= n * n;
    c.rgb *= opts.w;
    if (opts.x > 0) c.rgb = float3(lut.Sample(ps, float2(c.r, 0.5)).r, lut.Sample(ps, float2(c.g, 0.5)).g, lut.Sample(ps, float2(c.b, 0.5)).b);
    return float4(c.rgb, opts.y > 0 ? c.a : 1);
}
)";

// the screen filters, the frame onto the screen through one of them. src.xy a texel of the frame, src.z seconds for
// what moves (grain, VHS), src.w the colour look. pscrt: crt.x the lines, a whole number of pixels each so they never
// beat against the screen's; crt.y how dark the gaps between them are, crt.z the tube's curve, crt.w the phosphor
// mask's dimming; look.x the corners' shade, look.y the brightness the lines and mask take back. post.x HDR on,
// post.y FXAA on; both go before the filter, psplain is them alone
const char* kFilterHlsl = R"(
cbuffer B : register(b1) { float4 uvrect; float4 opts; float4 crt; float4 look; float4 src; float4 post; float4 lens; float4 lens2; float4 ret; float4 silA; float4 silB; float4 tans; float4 icon; float4 iconst; float4 ret2; };
Texture2D img : register(t0);
Texture2D lut : register(t1);
Texture2D scope : register(t2);
Texture2D skin : register(t3);
SamplerState ls : register(s0);
SamplerState ps : register(s1);
struct O { float4 p : SV_Position; float2 uv : TEXCOORD0; };
O vs(uint id : SV_VertexID) {
    O o;
    float2 t = float2((id << 1) & 2, id & 2);
    o.p = float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
    o.uv = uvrect.xy + t * uvrect.zw;
    return o;
}
float3 Fetch(float2 uv) {
    float3 c = img.SampleLevel(ls, uv, 0).rgb;
    if (opts.x > 0) c = float3(lut.Sample(ps, float2(c.r, 0.5)).r, lut.Sample(ps, float2(c.g, 0.5)).g, lut.Sample(ps, float2(c.b, 0.5)).b);
    return c;
}
float Luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }
float Noise(float2 p) { return frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453); }
float Corners(float2 uv, float k) { return pow(saturate(16 * uv.x * uv.y * (1 - uv.x) * (1 - uv.y)), k); }

// a Reinhard tone map against the console's overbright look, with the saturation and the shadows it loses given back
float3 Tone(float3 c) {
    if (post.x <= 0) return c;
    float l = dot(c, float3(0.2126, 0.7152, 0.0722));
    float shadow = 1 - smoothstep(0, 0.8, l);
    c = lerp(l, c, 1 + shadow);
    float3 mapped = pow(max(c / (c + 1), 0), 1 / 2.2);
    c = lerp(c, mapped, 0.8);
    return saturate(c * (1 - shadow * 0.5));
}

// FXAA: across an edge the luma's direction says, two taps or four, the four unless they reach past the corners
float3 Fxaa(float2 uv) {
    float2 px = src.xy;
    float3 m = Fetch(uv);
    float nw = Luma(Fetch(uv + float2(-1, -1) * px)), ne = Luma(Fetch(uv + float2(1, -1) * px));
    float sw = Luma(Fetch(uv + float2(-1, 1) * px)), se = Luma(Fetch(uv + float2(1, 1) * px));
    float lm = Luma(m);
    float lo = min(lm, min(min(nw, ne), min(sw, se))), hi = max(lm, max(max(nw, ne), max(sw, se)));
    if (hi - lo < max(0.0312, hi * 0.125)) return m;
    float2 dir = float2(-((nw + ne) - (sw + se)), (nw + sw) - (ne + se));
    float reduce = max((nw + ne + sw + se) * (0.25 / 8), 1.0 / 128);
    dir = clamp(dir / (min(abs(dir.x), abs(dir.y)) + reduce), -8, 8) * px;
    float3 a = 0.5 * (Fetch(uv + dir * (1.0 / 3 - 0.5)) + Fetch(uv + dir * (2.0 / 3 - 0.5)));
    float3 b = a * 0.5 + 0.25 * (Fetch(uv - dir * 0.5) + Fetch(uv + dir * 0.5));
    float lb = Luma(b);
    return lb < lo || lb > hi ? a : b;
}

// what the headset draws over an eye's frame: the scope's glass (lens) and the barrel's reticle (ret)
float3 Overlay(float2 uv, float3 c) {
    // lens: the scope's glass in this eye (xy its centre in the frame's 0..1, zw its radii there); lens2: x how dark
    // (the eye off the scope's axis), zw the cos and sin of the gun's roll against the eye. Its picture (4:3, the
    // middle square used) turned upright, a reticle over it, its rim shaded
    if (lens.z > 0) {
        float2 f = (uv - uvrect.xy) / uvrect.zw;
        float2 d = (f - lens.xy) / lens.zw;
        float r = length(d);
        if (r < 1) {
            float2 up = float2(d.x, -d.y);
            float2 s = float2(lens2.z * up.x + lens2.w * up.y, -lens2.w * up.x + lens2.z * up.y);
            float3 v = scope.SampleLevel(ls, float2(0.5 + s.x * 0.375, 0.5 - s.y * 0.5), 0).rgb;
            // (the game's gamma ramp, as the eyes' frames have it)
            if (opts.x > 0) v = float3(lut.Sample(ps, float2(v.r, 0.5)).r, lut.Sample(ps, float2(v.g, 0.5)).g, lut.Sample(ps, float2(v.b, 0.5)).b);
            v = Tone(v);
            if (lens2.y > 0) {
                // the game's own sniper skin (lens2.y: read, t3): its ring, the green band and black past it, and the
                // arrow; the lens's edge at 0.9 of the ring's radius, so its band shows round the clear middle
                float4 k = skin.SampleLevel(ls, float2(0.5 + s.x * 0.45, 0.5 - s.y * 0.45), 0);
                v = lerp(v, k.rgb, k.a);
                v *= 1 - lens2.x;
            } else {
                float hair = (abs(s.x) < 0.014 || abs(s.y) < 0.014) && r < 0.92 ? 1 : 0;
                float post_ = abs(s.y) < 0.03 && abs(s.x) > 0.45 && r < 0.92 ? 1 : 0;  // the thick outer posts
                v *= 1 - max(hair, post_) * 0.95;
                v *= (1 - smoothstep(0.82, 1.0, r)) * (1 - lens2.x);
            }
            c = v;
        }
    }
    // ret: where the barrel points in this eye (xy its point in the frame's 0..1, zw its radius there): the game's
    // crosshair dot in the game's colour for what it's over (iconst.yzw), a soft glow round it as the game's has
    if (ret.z > 0) {
        float2 f = (uv - uvrect.xy) / uvrect.zw;
        float r = length((f - ret.xy) / ret.zw);
        float dot_ = 1 - smoothstep(0.38, 0.48, r);
        float glow = (1 - smoothstep(0.48, 1.0, r)) * 0.35;
        c = lerp(c, iconst.yzw, saturate(dot_ + glow * (1 - dot_)));
    }
    // (ret2: the left hand's gun's, the same)
    if (ret2.z > 0) {
        float r2 = length(((uv - uvrect.xy) / uvrect.zw - ret2.xy) / ret2.zw);
        float d2 = 1 - smoothstep(0.38, 0.48, r2);
        c = lerp(c, iconst.yzw, saturate(d2 + (1 - smoothstep(0.48, 1.0, r2)) * 0.35 * (1 - d2)));
    }
    // silA/silB: our silencer (its back end and front in the eye's space, x right y up, -z ahead; silA.w its radius,
    // silB.w on), ray cast against its tube and collar with the eye's tangents (tans: left, right, up, down);
    // matte black, a soft key light, two grooves and the vent hole (the user's photo, no markings)
    if (silB.w > 0) {
        float2 f = (uv - uvrect.xy) / uvrect.zw;
        float3 d = normalize(float3(lerp(tans.x, tans.y, f.x), lerp(tans.z, tans.w, f.y), -1));
        float3 ax = silB.xyz - silA.xyz;
        float len = length(ax);
        ax /= len;
        float best = 1e9, along = 0, part = 0;
        float3 nrm = 0;
        // the tube (radius silA.w from 7.5% of the length) and the collar (72% of it, behind that)
        for (int k = 0; k < 2; k++) {
            float rad = k == 0 ? silA.w : silA.w * 0.72;
            float s0 = k == 0 ? len * 0.075 : 0, s1 = k == 0 ? len : len * 0.075;
            float3 oc = -silA.xyz;
            float dv = dot(d, ax), ov = dot(oc, ax);
            float3 dp = d - dv * ax, op = oc - ov * ax;
            float qa = dot(dp, dp), qb = 2 * dot(dp, op), qc = dot(op, op) - rad * rad;
            float disc = qb * qb - 4 * qa * qc;
            if (disc > 0) {
                float t = (-qb - sqrt(disc)) / (2 * qa);
                float s = ov + t * dv;
                if (t > 0 && s > s0 && s < s1 && t < best) {
                    best = t; along = s / len; part = k;
                    nrm = normalize(t * d - silA.xyz - s * ax);
                }
            }
            // the front's flat end (the tube's) and the collar's back
            float se = k == 0 ? len : 0;
            float denom = dot(d, ax);
            if (abs(denom) > 1e-4) {
                float t = dot(silA.xyz + se * ax, ax) / denom;
                float3 p = t * d - silA.xyz - se * ax;
                if (t > 0 && dot(p, p) < rad * rad && t < best) { best = t; along = se / len; part = k; nrm = k == 0 ? ax : -ax; }
            }
        }
        if (best < 1e8) {
            float3 light = normalize(float3(0.3, 0.8, 0.5));
            float3 v = -d;
            float diff = saturate(dot(nrm, light));
            float spec = pow(saturate(dot(reflect(-light, nrm), v)), 24);
            float3 col = float3(0.045, 0.045, 0.05) + diff * float3(0.16, 0.16, 0.17) + spec * 0.28;
            if (part > 0.5) col *= 0.8;  // the thread collar, a little darker
            if (silB.w > 1.5) col = float3(0.75, 0.88, 1.0) * (0.8 + 0.2 * diff);  // the menus' laser: lit, plain
            float g1 = abs(along - 0.42), g2 = abs(along - 0.58);
            if (silB.w < 1.5 && part < 0.5 && (g1 < 0.006 || g2 < 0.006)) col *= 0.35;  // the grooves
            float3 hit = best * d - silA.xyz;
            float3 sideRef = normalize(cross(ax, float3(0, 0, 1)) + 1e-4);
            if (silB.w < 1.5 && part < 0.5 && abs(along - 0.88) < 0.012 && dot(normalize(hit - dot(hit, ax) * ax), sideRef) > 0.96) col = 0.01;  // the vent hole
            c = col;
        }
    }
    // icon: the inventory's silencer under the ammunition (xy its centre in the frame, zw its half size there), the
    // user's icon drawn flat and horizontal: a slate tube, its lower half plum, a light stripe along it, two dark bands
    // near the front, a brass thread collar at the back. iconst.x: 1 carried (bright, a glow round its edge), 0 dark
    if (icon.z > 0) {
        float2 f = (uv - uvrect.xy) / uvrect.zw;
        float2 q = (f - icon.xy) / icon.zw;  // x -1..1 back to front, y -1..1 top to bottom
        float aa = 2 * length(fwidth(q));
        // the tube: a rounded box, corners 0.22
        float2 bq = abs(float2(q.x - 0.12, q.y)) - float2(0.86 - 0.22, 0.52 - 0.22);
        float tube = length(max(bq, 0)) + min(max(bq.x, bq.y), 0) - 0.22;
        float collar = max(abs(q.x + 0.86) - 0.14, abs(q.y) - 0.3);
        float shape = min(tube, collar);
        float3 col = q.y < 0.02 ? float3(0.34, 0.36, 0.45) : float3(0.29, 0.22, 0.30);
        if (abs(q.y + 0.24) < 0.06) col = float3(0.46, 0.49, 0.58);          // the light stripe
        if (abs(q.x - 0.5) < 0.05 || abs(q.x - 0.72) < 0.05) col *= 0.7;      // the bands
        if (collar < tube) col = abs(q.x + 0.82) < 0.04 ? float3(0.84, 0.75, 0.40) : float3(0.63, 0.45, 0.20);
        float bright = iconst.x;
        float inside = 1 - smoothstep(-aa, aa, shape);
        float3 shown = bright > 0.5 ? col * 1.35 : col * 0.38;
        c = lerp(c, shown, inside * (bright > 0.5 ? 0.97 : 0.7));
        if (bright > 0.5) {
            // the glow: soft, outside the edge
            float glow = exp(-max(shape, 0) * 9) * (1 - inside);
            c += float3(0.55, 0.9, 0.8) * glow * 0.55;
        }
    }
    return c;
}

// the frame at a point with what the graphics settings add before a filter
// post.z: a dev lift of the shadows (dev_bright), to see models in a dark scene
// post.w: the comfort vignette (an eye's frame: its edges darkened, by this much at the rim)
float3 Frame(float2 uv) {
    float3 c = Tone(post.y > 0 ? Fxaa(uv) : Fetch(uv));
    c = post.z > 0 ? pow(c, 1 / post.z) : c;
    if (post.w > 0) {
        float2 v = (uv - uvrect.xy) / uvrect.zw * 2 - 1;
        c *= 1 - post.w * smoothstep(0.45, 1.05, length(v));
    }
    return Overlay(uv, c);
}

float4 psplain(O i) : SV_Target { return float4(Frame(i.uv), 1); }
float4 psbase(O i) : SV_Target { return float4(Fetch(i.uv), 1); }  // no overlay here (Lean 'o')

float4 pscrt(O i) : SV_Target {
    float2 cc = i.uv * 2 - 1;
    cc *= 1 + crt.z * cc.yx * cc.yx;
    if (any(abs(cc) > 1)) return float4(0, 0, 0, 1);
    float2 uv = cc * 0.5 + 0.5;
    float3 c = Frame(uv);
    // the beam is brightest at a line's middle, and a bright one spreads over the gap
    float f = frac(uv.y * crt.x);
    float gap = cos(3.14159265 * f);
    float scan = 1 - crt.y * gap * gap;
    scan = lerp(scan, 1, saturate(Luma(c)) * 0.4);
    // an aperture grille: each column of pixels one of the phosphors
    float col = fmod(floor(i.p.x), 3);
    float3 grille = 1 - crt.w * float3(col != 0, col != 1, col != 2);
    return float4(saturate(c * scan * grille * Corners(uv, look.x) * look.y), 1);
}

// contrast adaptive: an edge gains what its neighbours lack, less where it is near black or white already
float4 pssharpen(O i) : SV_Target {
    float3 c = Fetch(i.uv);
    float3 n = Fetch(i.uv - float2(0, src.y)), s = Fetch(i.uv + float2(0, src.y));
    float3 w = Fetch(i.uv - float2(src.x, 0)), e = Fetch(i.uv + float2(src.x, 0));
    float3 lo = min(c, min(min(n, s), min(w, e))), hi = max(c, max(max(n, s), max(w, e)));
    float3 amp = sqrt(saturate(min(lo, 1 - hi) / max(hi, 1e-4)));
    return float4(Overlay(i.uv, Tone(saturate(c + (4 * c - n - s - w - e) * amp * 0.35))), 1);
}

float4 pscolor(O i) : SV_Target {
    float2 uv = i.uv;
    float t = src.z;
    int mode = (int)src.w;
    if (mode == 4) {
        // VHS: lines torn sideways a little, a band of worse tracking rolling down
        float row = floor(uv.y * 240);
        float band = saturate(1 - abs(frac(uv.y - t * 0.07) - 0.5) * 12);
        uv.x += (Noise(float2(row, floor(t * 30))) - 0.5) * (0.0015 + band * 0.006);
    }
    float3 c = Frame(uv);
    if (mode == 0) {  // vibrant
        c = lerp(Luma(c), c, 1.35);
        c = (c - 0.5) * 1.08 + 0.5;
    } else if (mode == 1) {  // noir: black and white, hard, grain
        float l = saturate((Luma(c) - 0.5) * 1.35 + 0.5);
        l += (Noise(i.p.xy + frac(t) * 97) - 0.5) * 0.05;
        c = l * Corners(uv, 0.35);
    } else if (mode == 2) {  // sepia
        c = float3(dot(c, float3(0.393, 0.769, 0.189)), dot(c, float3(0.349, 0.686, 0.168)),
                   dot(c, float3(0.272, 0.534, 0.131)));
        c *= Corners(uv, 0.2);
    } else if (mode == 3) {  // night vision: brightened green, grain, faint lines, a dark rim
        float l = pow(saturate(Luma(c)), 0.7) * 1.5;
        l += (Noise(i.p.xy + frac(t) * 131) - 0.5) * 0.12;
        l *= 1 - 0.12 * fmod(floor(i.p.y), 2);
        c = float3(0.25, 1.0, 0.35) * l * Corners(uv, 0.6);
    } else if (mode == 4) {  // VHS: colour bleeding sideways, washed out, grain
        float off = src.x * 2.5;
        c.r = Fetch(uv + float2(off, 0)).r;
        c.b = Fetch(uv - float2(off, 0)).b;
        c = lerp(Luma(c), c, 0.8) * 0.95 + 0.03;
        c += (Noise(i.p.xy + frac(t) * 173) - 0.5) * 0.06;
    }
    return float4(saturate(c), 1);
}
)";

// the screen-space lighting (PCVR and Steam Frame, user 2026-12-17: sun and moon light with shadows, "TimeSplitters-
// style"; 2026-12-23: each level's own sky light, explosions and muzzle flashes in it): over a copy of an eye's frame
// and its depth, before the gun's clear or the hud. Each pixel back to the game's view space (inv: the final clip to it,
// rows; fwd: back, rows; vp the host viewport its draws used), its surface's way from its neighbours' places, lit from
// sun.xyz (view space, toward the light) by suncol (rgb, w the light left in shadow), sun.w how much; shadowed where a
// step toward the light passes behind what the depth image holds (screen-space shadows, opts.y metres long); ambient
// occlusion from its neighbours (opts.x how much); lpos/lcol the point lights (view space and reach; colour and core
// size), lopt their wrap and shadows; opts.z 1: a debug view, opts.w the governor's quality; hs the small image's size
// and how many times smaller it is, the lights' number
const char* kLightHlsl = R"(
cbuffer B : register(b1) {
    float4 inv0, inv1, inv2, inv3, fwd0, fwd1, fwd2, fwd3, vp, sun, suncol, opts, hs;
    float4 lpos[4], lcol[4], lopt[4];
};
#ifdef MS
Texture2DMS<float4> img : register(t0);
Texture2DMS<float> deps : register(t3);
#else
Texture2D img : register(t0);
#endif
Texture2D<float> dep : register(t1);
Texture2D fac : register(t2);
struct O { float4 p : SV_Position; float2 uv : TEXCOORD0; };
O vs(uint id : SV_VertexID) {
    O o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.p = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
float Depth(float2 px) { return dep.Load(int3(px, 0)); }
float3 ViewPos(float2 px, float z) {
    float4 nd = float4(2 * (px.x - vp.x) / vp.z - 1, 1 - 2 * (px.y - vp.y) / vp.w, z, 1);
    float4 h = float4(dot(inv0, nd), dot(inv1, nd), dot(inv2, nd), dot(inv3, nd));
    return h.xyz / (abs(h.w) > 1e-8 ? h.w : 1e-8);
}
float3 At(float2 px) { return ViewPos(px, Depth(px)); }
float3 ToPx(float3 v) {
    float4 q = float4(v, 1);
    float4 h = float4(dot(fwd0, q), dot(fwd1, q), dot(fwd2, q), dot(fwd3, q));
    float2 nd = h.xy / h.w;
    return float3(vp.x + (nd.x + 1) * 0.5 * vp.z, vp.y + (1 - nd.y) * 0.5 * vp.w, h.w);
}
bool Off(float2 px) { return px.x < vp.x || px.y < vp.y || px.x > vp.x + vp.z || px.y > vp.y + vp.w; }
// a step's place in its stride: a 4x4 pattern, each of the 16 once, so the filter up (4x4) leaves none of it in either
// eye (a random one per pixel left grain that differed between them)
float Jitter(float2 p) {
    static const float b[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    uint2 q = uint2(p) & 3;
    return (b[q.y * 4 + q.x] + 0.5) / 16;
}
// 1 free, 0 hidden: `steps` steps from c (its surface's way n) toward L, `len` metres in all, denser near it
float March(float3 c, float3 n, float3 L, float len, int steps, float jit) {
    for (int k = 1; k <= steps; k++) {
        float f = (k - 1 + jit) / steps;
        float t = len * f * f + 0.02;
        float3 q = c + n * 0.04 + L * t;
        float3 qp = ToPx(q);
        if (qp.z <= 0.05 || Off(qp.xy)) break;
        float sz = Depth(qp.xy);
        if (sz >= 0.99999) continue;
        float3 s = ViewPos(qp.xy, sz);
        // (user 2026-12-21: wrong shadows near the player) the gun, the hands and the arms are in the depth by now
        // (drawn before the hud): within arm's reach of the eye nothing casts, their screen-space shadows swam over
        // the floor and walls with the head and hands
        if (length(s) < 1.1) continue;
        float gap = q.z - s.z;
        if (gap > 0.03 + t * 0.03 && gap < 1.5 + t * 0.2) {
            // weaker toward the picture's edge, where the other eye may not see what casts it
            float2 e = min(qp.xy - vp.xy, vp.xy + vp.zw - qp.xy) / vp.zw;
            return 1 - smoothstep(0, 0.06, min(e.x, e.y));
        }
    }
    return 1;
}
// the light's factor on the colour at a full-resolution pixel (1 where nothing's lit: the sky, off the viewport), and
// its distance ahead in a. p the small image's pixel. opts.w the governor's quality, 3 the most
float4 Factor(float2 px, float2 p) {
    float z = Depth(px);
    if (z >= 0.99999 || z <= 0 || Off(px)) return float4(1, 1, 1, 1e4);
    float3 c = ViewPos(px, z);
    float3 r = At(px + float2(1, 0)), l = At(px - float2(1, 0)), d = At(px + float2(0, 1)), u = At(px - float2(0, 1));
    float3 dx = abs(r.z - c.z) < abs(c.z - l.z) ? r - c : c - l;
    float3 dy = abs(d.z - c.z) < abs(c.z - u.z) ? d - c : c - u;
    float3 n = cross(dx, dy);
    n = dot(n, n) > 1e-20 ? normalize(n) : -normalize(c);
    if (dot(n, c) > 0) n = -n;
    float3 L = sun.xyz;
    float jit = Jitter(p);
    int q = int(opts.w + 0.5);
    int steps = q >= 3 ? 20 : q == 2 ? 12 : 10;
    int taps = q >= 3 ? 8 : q == 2 ? 6 : 4;
    float nl = saturate(dot(n, L));
    // (turned away, it's dark already: no steps)
    float shadow = nl > 0.001 && sun.w > 0 ? March(c, n, L, opts.y, steps, jit) : opts.z > 0.5 ? 0 : 1;
    // ambient occlusion: neighbours out to half a metre
    float ao = 0;
    {
        float rad = clamp(length(ToPx(c + float3(0.5, 0, 0)).xy - ToPx(c).xy), 2, 80);
        for (int a = 0; a < taps; a++) {
            float ang = a * 2.39996 + jit * 6.2832;
            float2 sp = px + float2(cos(ang), sin(ang)) * rad * (a + 1) / taps;
            float3 v = At(sp) - c;
            float dl = length(v);
            ao += saturate(dot(n, v / max(dl, 1e-3)) - 0.15) * saturate(1 - dl / 1.0);
        }
        ao /= taps;
    }
    ao = 1 - opts.x * ao;
    float lit = nl * shadow;
    if (opts.z > 0.5 && opts.z < 1.5) return float4(lit, shadow, ao, abs(c.z));
    // (gone by 200 m: what's out there is mostly the level's haze, lit it stood out from the sky)
    float3 f = lerp(float3(1, 1, 1), (suncol.w + suncol.rgb * lit) * ao, sun.w * (1 - smoothstep(50, 200, abs(c.z))));
    // the point lights: inverse square past their core, to nothing at their reach, by how the surface faces them
    float3 pl = 0;
    int count = int(hs.w + 0.5);
    int lsteps = q >= 3 ? 12 : q == 2 ? 8 : 6;
    for (int k = 0; k < count; k++) {
        float3 v = lpos[k].xyz - c;
        float dist = length(v);
        if (dist >= lpos[k].w) continue;
        v /= max(dist, 1e-3);
        float w = dist / lpos[k].w;
        w = 1 - w * w * w * w;
        float core = lcol[k].w;
        float a = w * w / (1 + dist * dist / (core * core));
        float face = dot(n, v);
        // (a wide light reaches a little round the corner)
        face = saturate((face + lopt[k].x) / (1 + lopt[k].x));
        float s = 1;
        if (lopt[k].y > 0 && face > 0.001 && dist > core * 0.5)
            s = 0.2 + 0.8 * March(c, n, v, min(dist - core * 0.4, 14), lsteps, jit);  // (some comes back off what's round it)
        // (the gun and the hands, by the eye and by their own flash: less, or they'd burn out)
        if (length(c) < 1.1) a *= 0.35;
        pl += lcol[k].rgb * a * (0.12 + 0.88 * face * s);
    }
    if (opts.z > 1.5) return float4(pl * 0.25, abs(c.z));
    return float4(f + pl, abs(c.z));
}
float4 pslighthalf(O i) : SV_Target {
    float2 p = floor(i.p.xy);
    return Factor(p * hs.z + 0.5, p);
}
float3 Lit(float3 col, float3 f) {
    if (opts.z > 0.5) return f;
    // the picture by its light; and where a flash or a blast falls, some of what the surface would give back lit well: on
    // a night level the picture is near black already, and a muzzle flash times that was nothing
    float3 e = max(f - 1.35, 0);
    return saturate(col * f + e / (1 + 0.5 * max(e.r, max(e.g, e.b))) * 0.4 * col / (max(col.r, max(col.g, col.b)) + 0.15));
}
#ifndef MS
// full resolution (dev_lightfull)
float4 pslight(O i) : SV_Target {
    float2 px = floor(i.p.xy) + 0.5;
    float4 col = img.Load(int3(px, 0));
    return float4(Lit(col.rgb, Factor(px, floor(i.p.xy)).rgb), col.a);
}
#endif
// the colour times the small image's factor, from the 4x4 round it that lie on the pixel's own surface: by their
// distance against what the surface's slope makes it there, so nothing bleeds over an edge
// (MSAA: each sample's own colour by its own surface's light. An edge pixel's one colour, the sky in it, lit as the
// beam before it: bright dotted lines along the edges)
#ifdef MS
float4 pslightup(O i, uint smp : SV_SampleIndex) : SV_Target {
    float2 px = floor(i.p.xy) + 0.5;
    float4 col = img.Load(int2(px), smp);
    float z = deps.Load(int2(px), smp);
#else
float4 pslightup(O i) : SV_Target {
    float2 px = floor(i.p.xy) + 0.5;
    float4 col = img.Load(int3(px, 0));
    float z = Depth(px);
#endif
    if (z >= 0.99999 || z <= 0 || Off(px)) return col;
    float c = abs(ViewPos(px, z).z);
    float r = abs(At(px + float2(1, 0)).z) - c, l = c - abs(At(px - float2(1, 0)).z);
    float d = abs(At(px + float2(0, 1)).z) - c, u = c - abs(At(px - float2(0, 1)).z);
    float2 slope = float2(abs(r) < abs(l) ? r : l, abs(d) < abs(u) ? d : u);
#ifdef MS
    // (a sample whose surface no pixel beside it shows: no slope to be had from them)
    slope = abs(slope) > 0.05 * c + 0.05 ? 0 : slope;
#endif
    float2 at = floor(i.p.xy) / hs.z;
    float2 first = floor(at - 1);
    float3 sum = 0, near_f = 1;
    float total = 0, near_d = 1e9;
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            float2 p = clamp(first + float2(x, y), 0, hs.xy - 1);
            float4 s = fac.Load(int3(p, 0));
            float2 o = p * hs.z + 0.5 - px;
            float off = abs(s.a - (c + dot(slope, o)));
            float w = saturate(1 - off / (0.03 + 0.02 * c));
            sum += s.rgb * w;
            total += w;
            if (off < near_d) near_d = off, near_f = s.rgb;
        }
#ifdef MS
    if (total <= 0.01 && near_d > 0.3 * c) near_f = min(near_f, 1);  // (nor any light: another surface's isn't its own)
#endif
    return float4(Lit(col.rgb, total > 0.01 ? sum / total : near_f), col.a);
}
)";

const char* kDepthHlsl = R"(
Texture2D<float> img : register(t0);
SamplerState ps : register(s1);
struct O { float4 p : SV_Position; float2 uv : TEXCOORD0; };
O vs(uint id : SV_VertexID) {
    O o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.p = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
float psmain(O i) : SV_Depth { return img.SampleLevel(ps, i.uv, 0); }
)";

// a multisampled depth's first sample: averaged, an edge would lie between the near and the far surface, on neither
const char* kDepthMsHlsl = R"(
Texture2DMS<float> img : register(t0);
float4 vs(uint id : SV_VertexID) : SV_Position {
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}
float psms(float4 p : SV_Position) : SV_Depth { return img.Load(int2(p.xy), 0); }
)";

// ---- the console's values as Vulkan's

float Bits(uint32_t v) {
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}

void Color(uint32_t argb, float* o) {
    o[0] = ((argb >> 16) & 255) / 255.0f;
    o[1] = ((argb >> 8) & 255) / 255.0f;
    o[2] = (argb & 255) / 255.0f;
    o[3] = (argb >> 24) / 255.0f;
}

VkBlendFactor Blend(uint32_t v, bool alpha) {
    switch (v) {
        case 0: return VK_BLEND_FACTOR_ZERO;
        case 1: return VK_BLEND_FACTOR_ONE;
        case 0x300: return alpha ? VK_BLEND_FACTOR_SRC_ALPHA : VK_BLEND_FACTOR_SRC_COLOR;
        case 0x301: return alpha ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        case 0x302: return VK_BLEND_FACTOR_SRC_ALPHA;
        case 0x303: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        case 0x304: return VK_BLEND_FACTOR_DST_ALPHA;
        case 0x305: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
        case 0x306: return alpha ? VK_BLEND_FACTOR_DST_ALPHA : VK_BLEND_FACTOR_DST_COLOR;
        case 0x307: return alpha ? VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA : VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
        case 0x308: return alpha ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
        case 0x8001: return VK_BLEND_FACTOR_CONSTANT_COLOR;
        case 0x8002: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
        case 0x8003: return VK_BLEND_FACTOR_CONSTANT_ALPHA;
        case 0x8004: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
        default: return VK_BLEND_FACTOR_ONE;
    }
}

VkBlendOp BlendOp(uint32_t v) {
    switch (v) {
        case 0x800A: return VK_BLEND_OP_SUBTRACT;
        case 0x800B: return VK_BLEND_OP_REVERSE_SUBTRACT;
        case 0x8007: return VK_BLEND_OP_MIN;
        case 0x8008: return VK_BLEND_OP_MAX;
        default: return VK_BLEND_OP_ADD;
    }
}

// D3DCMP_NEVER 0x200 to ALWAYS 0x207: VkCompareOp has the same order, and the shaders take the same numbers
uint32_t CmpIndex(uint32_t v) { return v >= 0x200 && v <= 0x207 ? v - 0x200 : 7; }
VkCompareOp Cmp(uint32_t v) { return VkCompareOp(CmpIndex(v)); }

VkStencilOp StencilOp(uint32_t v) {
    switch (v) {
        case 0: return VK_STENCIL_OP_ZERO;
        case 0x1E01: return VK_STENCIL_OP_REPLACE;
        case 0x1E02: return VK_STENCIL_OP_INCREMENT_AND_CLAMP;
        case 0x1E03: return VK_STENCIL_OP_DECREMENT_AND_CLAMP;
        case 0x150A: return VK_STENCIL_OP_INVERT;
        case 0x8507: return VK_STENCIL_OP_INCREMENT_AND_WRAP;
        case 0x8508: return VK_STENCIL_OP_DECREMENT_AND_WRAP;
        default: return VK_STENCIL_OP_KEEP;
    }
}

VkSamplerAddressMode Address(uint32_t v) {
    switch (v) {
        case 2: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        case 3: case 5: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        case 4: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        default: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    }
}

// the input assembler's formats the SDK's vertex.cpp names
VkFormat VertexFormat(uint32_t dxgi) {
    switch (dxgi) {
        case DXGI_FORMAT_R32G32B32A32_FLOAT: return VK_FORMAT_R32G32B32A32_SFLOAT;
        case DXGI_FORMAT_R32G32B32_FLOAT: return VK_FORMAT_R32G32B32_SFLOAT;
        case DXGI_FORMAT_R32G32_FLOAT: return VK_FORMAT_R32G32_SFLOAT;
        case DXGI_FORMAT_R32_FLOAT: return VK_FORMAT_R32_SFLOAT;
        case DXGI_FORMAT_R32_UINT: return VK_FORMAT_R32_UINT;
        case DXGI_FORMAT_R16G16B16A16_SNORM: return VK_FORMAT_R16G16B16A16_SNORM;
        case DXGI_FORMAT_R16G16B16A16_SINT: return VK_FORMAT_R16G16B16A16_SINT;
        case DXGI_FORMAT_R16G16_SNORM: return VK_FORMAT_R16G16_SNORM;
        case DXGI_FORMAT_R16G16_SINT: return VK_FORMAT_R16G16_SINT;
        case DXGI_FORMAT_R16_SNORM: return VK_FORMAT_R16_SNORM;
        case DXGI_FORMAT_R16_SINT: return VK_FORMAT_R16_SINT;
        case DXGI_FORMAT_R8G8B8A8_UNORM: return VK_FORMAT_R8G8B8A8_UNORM;
        case DXGI_FORMAT_R8G8_UNORM: return VK_FORMAT_R8G8_UNORM;
        case DXGI_FORMAT_R8_UNORM: return VK_FORMAT_R8_UNORM;
        case DXGI_FORMAT_B8G8R8A8_UNORM: return VK_FORMAT_B8G8R8A8_UNORM;
        default: return VK_FORMAT_R32G32B32A32_SFLOAT;
    }
}

// ---- DXT on the CPU, for GPUs without BC textures (most phones)

void Rgb565(uint16_t c, uint8_t* bgr) {
    bgr[2] = uint8_t((c >> 11) * 255 / 31);
    bgr[1] = uint8_t(((c >> 5) & 63) * 255 / 63);
    bgr[0] = uint8_t((c & 31) * 255 / 31);
}

// one 4x4 block's colours, BGRA, out 16 x 4 bytes; dxt1 alpha for the 3 colour mode
void ColourBlock(const uint8_t* b, bool dxt1, uint8_t* out) {
    uint16_t c0 = uint16_t(b[0] | b[1] << 8), c1 = uint16_t(b[2] | b[3] << 8);
    uint8_t pal[4][4] = {};
    Rgb565(c0, pal[0]);
    Rgb565(c1, pal[1]);
    for (int i = 0; i < 4; i++) pal[i][3] = 255;
    for (int k = 0; k < 3; k++) {
        if (c0 > c1 || !dxt1) {
            pal[2][k] = uint8_t((2 * pal[0][k] + pal[1][k]) / 3);
            pal[3][k] = uint8_t((pal[0][k] + 2 * pal[1][k]) / 3);
        } else {
            pal[2][k] = uint8_t((pal[0][k] + pal[1][k]) / 2);
            pal[3][k] = 0;
        }
    }
    if (dxt1 && c0 <= c1) pal[3][3] = 0;
    uint32_t bits = uint32_t(b[4] | b[5] << 8 | b[6] << 16 | uint32_t(b[7]) << 24);
    for (int i = 0; i < 16; i++) std::memcpy(out + i * 4, pal[(bits >> (i * 2)) & 3], 4);
}

// a level of DXT1, 3 or 5 blocks (bw x bh per slice, row_pitch bytes a block row) into w x h BGRA texels
void DecodeDxt(Host host, const std::vector<uint8_t>& in, uint32_t row_pitch, uint32_t w, uint32_t h, uint32_t z,
               std::vector<uint8_t>& out) {
    uint32_t block = host == Host::BC1 ? 8 : 16;
    uint32_t bw = std::max(1u, (w + 3) / 4), bh = std::max(1u, (h + 3) / 4);
    out.assign(size_t(w) * h * z * 4, 0);
    uint8_t px[64];
    for (uint32_t s = 0; s < z; s++)
        for (uint32_t by = 0; by < bh; by++)
            for (uint32_t bx = 0; bx < bw; bx++) {
                size_t at = (size_t(s) * bh + by) * row_pitch + size_t(bx) * block;
                if (at + block > in.size()) continue;
                const uint8_t* b = &in[at];
                ColourBlock(host == Host::BC1 ? b : b + 8, host == Host::BC1, px);
                if (host == Host::BC2) {
                    for (int i = 0; i < 16; i++) px[i * 4 + 3] = uint8_t(((b[i / 2] >> ((i & 1) * 4)) & 15) * 17);
                } else if (host == Host::BC3) {
                    uint8_t a[8] = {b[0], b[1]};
                    if (a[0] > a[1]) {
                        for (int i = 1; i < 7; i++) a[i + 1] = uint8_t(((7 - i) * a[0] + i * a[1]) / 7);
                    } else {
                        for (int i = 1; i < 5; i++) a[i + 1] = uint8_t(((5 - i) * a[0] + i * a[1]) / 5);
                        a[6] = 0;
                        a[7] = 255;
                    }
                    uint64_t bits = 0;
                    for (int i = 0; i < 6; i++) bits |= uint64_t(b[2 + i]) << (8 * i);
                    for (int i = 0; i < 16; i++) px[i * 4 + 3] = a[(bits >> (3 * i)) & 7];
                }
                for (uint32_t y = 0; y < 4 && by * 4 + y < h; y++)
                    for (uint32_t x = 0; x < 4 && bx * 4 + x < w; x++)
                        std::memcpy(&out[((size_t(s) * h + by * 4 + y) * w + bx * 4 + x) * 4], px + (y * 4 + x) * 4, 4);
            }
}

// ---- device memory: 64 MB blocks per memory type, first fit inside them; big allocations get their own

class Allocator {
public:
    struct Alloc {
        VkDeviceMemory mem = VK_NULL_HANDLE;
        VkDeviceSize off = 0, size = 0;
        uint8_t* map = nullptr;
        int block = -1;  // -1: memory of its own
    };

    void Init(VkPhysicalDevice pd, VkDevice dev) {
        dev_ = dev;
        vkGetPhysicalDeviceMemoryProperties(pd, &props_);
    }

    bool Get(const VkMemoryRequirements& r, VkMemoryPropertyFlags want, VkMemoryPropertyFlags nice, bool linear, Alloc& out) {
        int type = Type(r.memoryTypeBits, want | nice);
        if (type < 0) type = Type(r.memoryTypeBits, want);
        if (type < 0) return false;
        bool host = props_.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
        std::lock_guard lock(m_);
        if (r.size > kBlock / 4) {
            out = {};
            if (!Allocate(uint32_t(type), r.size, out.mem)) return false;
            out.size = r.size;
            if (host) vkMapMemory(dev_, out.mem, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&out.map));
            return true;
        }
        for (size_t i = 0; i < blocks_.size(); i++) {
            Block& b = blocks_[i];
            if (b.type != uint32_t(type) || b.linear != linear) continue;
            if (Carve(b, r, out)) {
                out.block = int(i);
                return true;
            }
        }
        Block b;
        b.type = uint32_t(type);
        b.linear = linear;
        if (!Allocate(b.type, kBlock, b.mem)) return false;
        if (host) vkMapMemory(dev_, b.mem, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&b.map));
        b.free[0] = kBlock;
        blocks_.push_back(std::move(b));
        Carve(blocks_.back(), r, out);
        out.block = int(blocks_.size() - 1);
        return true;
    }

    // the frame's own pictures (ApplySettings): memory of their own, big enough for the whole resolution, kept as it changes and
    // taken by the next ones. Allocated again each time it held a frame up some 10 ms (user's logs 2026-12-31: 57 of 75 changes)
    bool GetKept(const VkMemoryRequirements& r, VkMemoryPropertyFlags want, VkDeviceSize room, Alloc& out, bool& reused) {
        std::lock_guard lock(m_);
        size_t best = kept_.size();
        for (size_t i = 0; i < kept_.size(); i++)
            if ((r.memoryTypeBits >> kept_[i].type & 1) && kept_[i].size >= r.size && (best == kept_.size() || kept_[i].size < kept_[best].size)) best = i;
        out = {};
        if ((reused = best < kept_.size())) {
            out.mem = kept_[best].mem, out.size = kept_[best].size;
            kept_.erase(kept_.begin() + ptrdiff_t(best));
            return true;
        }
        const int type = Type(r.memoryTypeBits, want);
        if (type < 0 || !Allocate(uint32_t(type), std::max(room, r.size), out.mem)) return false;
        types_[out.mem] = uint32_t(type);
        out.size = std::max(room, r.size);
        return true;
    }
    // false: not such memory (it goes the usual way)
    bool Keep(Alloc& a) {
        std::lock_guard lock(m_);
        auto it = types_.find(a.mem);
        if (!a.mem || a.block >= 0 || it == types_.end()) return false;
        kept_.push_back({a.mem, a.size, it->second});
        a = {};
        return true;
    }
    // what the last change left over, to be freed once the gpu is past it
    std::vector<Alloc> TakeKept() {
        std::lock_guard lock(m_);
        std::vector<Alloc> out;
        for (const Kept& k : kept_) out.push_back({k.mem, 0, k.size});
        kept_.clear();
        return out;
    }

    void Free(Alloc& a) {
        if (!a.mem) return;
        std::lock_guard lock(m_);
        if (a.block < 0) types_.erase(a.mem);
        if (a.block < 0) {
            vkFreeMemory(dev_, a.mem, nullptr);
        } else {
            auto& free = blocks_[size_t(a.block)].free;
            auto it = free.emplace(a.off, a.size).first;
            if (auto next = std::next(it); next != free.end() && it->first + it->second == next->first) {
                it->second += next->second;
                free.erase(next);
            }
            if (it != free.begin()) {
                auto prev = std::prev(it);
                if (prev->first + prev->second == it->first) {
                    prev->second += it->second;
                    free.erase(it);
                }
            }
        }
        a = {};
    }

    bool HostCoherent(const Alloc& a) const {
        uint32_t type = a.block < 0 ? own_type_ : blocks_[size_t(a.block)].type;
        return props_.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    }

private:
    static constexpr VkDeviceSize kBlock = 64ull << 20;
    struct Block {
        VkDeviceMemory mem = VK_NULL_HANDLE;
        uint32_t type = 0;
        bool linear = false;
        uint8_t* map = nullptr;
        std::map<VkDeviceSize, VkDeviceSize> free;  // offset to size
    };

    int Type(uint32_t bits, VkMemoryPropertyFlags want) const {
        for (uint32_t i = 0; i < props_.memoryTypeCount; i++)
            if ((bits >> i & 1) && (props_.memoryTypes[i].propertyFlags & want) == want) return int(i);
        return -1;
    }

    bool Allocate(uint32_t type, VkDeviceSize size, VkDeviceMemory& mem) {
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = size;
        ai.memoryTypeIndex = type;
        own_type_ = type;
        if (vkAllocateMemory(dev_, &ai, nullptr, &mem) == VK_SUCCESS) return true;
        LOGE("vulkan: out of device memory (%llu bytes)", (unsigned long long)size);
        return false;
    }

    bool Carve(Block& b, const VkMemoryRequirements& r, Alloc& out) {
        for (auto it = b.free.begin(); it != b.free.end(); ++it) {
            VkDeviceSize o = it->first, s = it->second;
            VkDeviceSize at = (o + r.alignment - 1) / r.alignment * r.alignment;
            if (at + r.size > o + s) continue;
            b.free.erase(it);
            if (at > o) b.free[o] = at - o;
            if (at + r.size < o + s) b.free[at + r.size] = o + s - at - r.size;
            out.mem = b.mem;
            out.off = at;
            out.size = r.size;
            out.map = b.map ? b.map + at : nullptr;
            return true;
        }
        return false;
    }

    VkDevice dev_ = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties props_{};
    std::vector<Block> blocks_;
    struct Kept { VkDeviceMemory mem; VkDeviceSize size; uint32_t type; };
    std::vector<Kept> kept_;
    std::map<VkDeviceMemory, uint32_t> types_;
    uint32_t own_type_ = 0;
    std::mutex m_;
};

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;    // sampled: every level, a depth image's depth alone
    VkImageView attach = VK_NULL_HANDLE;  // as a render target: level 0, depth and stencil
    VkImageView layer[2] = {};            // both eyes' (Lean 'b'): an eye's own layer to read, view and attach then both
    Allocator::Alloc mem;
    VkFormat fmt = VK_FORMAT_UNDEFINED;
    uint32_t w = 1, h = 1, d = 1, layers = 1, levels = 1;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    bool depth = false, stencil = false;
    // a clear of the whole image waiting for its next rendering's load op (Lean 'c'): 1 colour or depth, 2 stencil
    uint8_t clear = 0;
    VkClearValue clear_to{};
    bool clear_asked = false;  // the game's own clear, not ours for a depth that wasn't stored (Lean 'n')
    uint8_t* idle = nullptr;   // the count for the big rendering that last held this depth (depth_idle_)
    bool reused = false;   // in memory an earlier picture had, maybe still being drawn: its first use waits for that
    uint32_t samples = 1;  // MSAA: over 1 it's only drawn into; what reads it takes Flat's copy
    bool flat = false;     // that copy still matches: nothing written since it was made (Transition)
    bool both = false;     // a layer an eye, drawn in one pass
    // (Lean 'e') that copy, for a rendering to end in, the big rendering that wrote this last, and whether the copy was read
    Image* copy = nullptr;
    bool junk = false;       // nothing worth loading in it: its next draw covers it all (Lean 'y')
    Image* spare = nullptr;  // and one to end in while its draws read the copy: the two trade places then (PassEnded)
    uint32_t copy_out = 0;   // the draw that last asked for the copy
    uint32_t pass = 0;
    bool copy_read = false;
    explicit operator bool() const { return image != VK_NULL_HANDLE; }
    // one eye's picture of it, or all there is
    VkImageView Of(int eye) const { return both ? layer[eye & 1] : view; }
};

// the Quest's leaner frame (user 2026-12-23: "smooth as butter and pretty"), each part a letter so one can be left out to
// compare: s the eyes' targets in the eye's shape, g the glow's small targets at the game's size, c whole clears as load
// ops, d the depth kept attached through draws without it, t small targets made readable between passes, r the right
// eye's draws from the left's preparation, v the resolution's governor by the measured gpu and cpu times,
// o the frame's last step plain but where the reticle, icon, scope or silencer are, q the game a frame further ahead of
// the gpu while the headset hardly waits on us (TitleAhead), w a new resolution without a wait for the gpu,
// m the game's thread marked for the headset's scheduler and the loaders behind it. On the Quest all, a pc r and v. A file dev_lean holds the letters instead
// (user 2026-12-26: as smooth as blackVR. Not on anywhere yet, to be measured on the headset first:) b both eyes in one pass
// over targets of two layers (multiview: every draw recorded once, r then has nothing to do), z the pixel shaders without a
// discard where the alpha test is off and the vertex shaders without a clip distance (either keeps a tiled gpu from
// rejecting hidden pixels early), e a multisampled picture's one sample copy made as its rendering ends
// (2026-12-27, 2 ms behind blackVR in the same mission:) i the picture of icons and strips for the headset's own layers drawn
// again only when it changed, and an icon out of view not sent, n a depth the next use clears anyway not stored
// p smoke, dust and fire shaded once for each 2x1 pixels, 2x2 while the gpu is nearly full (EffectRate; the quest's gpu does it:
// their edges against the world stay whole)
// k MSAA in the world's own rendering alone: its samples never leave the tile, averaged as it ends; what's drawn after (smoke,
// glow, the gun, the hud) has one sample a pixel as without MSAA
// (2026-12-28, more picture for the same time:) x the eye's picture to the headset at its own size, resampled once, by the
// compositor, not twice; f the world's draws shaded by 2x1 and 2x2 pixels toward the edge of the view (FoveaMap);
// y the eyes' picture and its copy trade places where the game mixes it with itself (Trades)
// (2026-12-31:) u the world's draws neither eye sees left out before they're copied (cull.h). Exact, so everywhere;
// h those wholly behind nearer things by an earlier frame's depth (Hidden; both eyes in one pass alone)
bool Lean(char part) {
    static const std::string on = [] {
        std::string v;
        std::ifstream f(app::ExeDir() / "dev_lean");
        if (f) {
            std::getline(f, v);
            LOGR("vulkan: dev_lean \"%s\"", v.c_str());
            return v;
        }
#ifdef __ANDROID__
        v = "sgcdtrvoqwmbzeipkxfyu";  // (x f y measured 2026-12-28: a heavy fight 70 -> 72 fps) (n measured 2026-12-27: nothing gained) (b z e: user 2026-12-27, "looked great", 68 -> 72 fps at 85%)
#elif defined(__linux__) && defined(__aarch64__)
        v = "sgcdtrvou";  // (the steam frame too: a standalone's tiled gpu and arm cpu. Not measured there yet)
#else
        // (a pc: r, the renderer's own time per frame 10.2 -> 6.2 ms in mission 1's fight, and v, so a late cpu doesn't
        // lower the resolution for nothing. The rest gained nothing on a desktop gpu: 2026-12-24, simulator)
        v = "rvu";
#endif
        return v;
    }();
    return on.find(part) != std::string::npos;
}

// this thread's cpu time so far, ms (waits aren't in it)
double ThreadCpuMs() {
#ifdef _WIN32
    // (its cycles: GetThreadTimes counts whole 15.6 ms ticks, a frame then 0 or two. They run at the clock's own rate,
    // found once the first quarter second has passed)
    static const auto t0 = std::chrono::steady_clock::now();
    static const uint64_t c0 = __rdtsc();
    static std::atomic<double> per_ms{0};
    double rate = per_ms;
    if (!rate) {
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (ms < 250) return 0;
        per_ms = rate = double(__rdtsc() - c0) / ms;
    }
    unsigned long long cycles = 0;
    return QueryThreadCycleTime(GetCurrentThread(), &cycles) ? double(cycles) / rate : 0;
#else
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return double(ts.tv_sec) * 1e3 + double(ts.tv_nsec) * 1e-6;
#endif
}
std::atomic<uint64_t> g_title_us{0};  // the game thread's cpu time since the last report (perf::TitleFrame)
std::atomic<uint64_t> g_title_gpu_us{0};  // its wait for the gpu since the last report, and the frames it went ahead (TitleAhead)
std::atomic<uint32_t> g_title_ahead{0};
uint32_t g_resizes = 0;  // resolutions changed since the last report, the longest's ms (render thread)
double g_resize_worst = 0;
static uint32_t g_frames_reused = 0, g_frames_new = 0;  // the frame's pictures made in kept memory, and in new
// the upload ring's fullest frame since the last report, and the times it ran over: each a wait for the gpu mid frame
uint64_t g_ring_peak = 0;
uint32_t g_ring_over = 0;

// the frame's measures since the last report, and since dynres last asked (render thread)
struct PerfSum {
    double gpu = 0, gpu_worst = 0, kind[6] = {}, pass[8] = {}, cpu = 0, eye[2] = {};
    uint32_t gpu_n = 0, frames = 0, draws = 0, again = 0, big = 0, small = 0, cleared = 0;
};
PerfSum g_perf_sum, g_perf_ask;

struct Buffer {
    VkBuffer buf = VK_NULL_HANDLE;
    Allocator::Alloc mem;
};

// a console surface the renderer draws into
struct Target {
    Image img;
    bool depth = false;
    uint32_t gw = 0, gh = 0, w = 0, h = 0;
    uint32_t data = 0, bytes = 0;
    uint64_t epoch = 0, sig = 0;  // last lock seen, guest memory as last matched
    bool drawn = false;           // the GPU wrote it since the last readback
    bool fixed = false;           // of a size the resolution doesn't change
    std::vector<uint8_t> read;    // what Sync left in guest memory
    Image fb;                     // copy read by draws that sample the target they render to, or a multisampled one's
    Image spare;                  // a multisampled one's second (Image::spare)
};

struct Tex {
    Image img;
    TextureDesc d;
    VkFormat fmt = VK_FORMAT_UNDEFINED;
    bool decode = false;  // DXT decoded on the CPU
    uint32_t levels = 1;
    uint64_t sig = 0;
    uint64_t frame = 0;
    uint64_t palette = 0;
    uint32_t uploads = 0;  // its contents uploaded this many times (phase 8's dump skips the ones that keep changing)
    uint64_t hash = 0;     // TextureHash of its last upload, with TEXTURES on HD PACK (the pack's key)
};

struct PsoKey {
    uint64_t vs;
    uint64_t ps;
    uint32_t regs;
    uint32_t topo;  // Topology, strip at bit 4
    uint32_t has_rt;
    uint32_t has_ds;
    uint32_t elements[16];  // per register: DXGI format, buffer << 8, offset << 16
    uint32_t strides[16];
    uint32_t buffers;
    uint32_t blend, src, dst, op, wmask;
    uint32_t zen, zwrite, zfunc;
    uint32_t sten, sfunc, smask, swmask, sfail, szfail, spass;
    uint32_t cull, ccw, fill;
    uint32_t zbias;  // on
    uint32_t rtfmt;
    uint32_t msaa;  // samples of a multisampled target, 0 without (the keys then as they were before MSAA); kBothKey
};
constexpr uint32_t kBothKey = 0x100;  // in PsoKey::msaa: both eyes in one pass

struct BlitOptions {
    bool gamma = false;
    bool alpha = false;
    uint32_t taps = 1;
    float mul = 1;
    bool over = false;  // premultiplied over the target, which keeps its alpha
};

struct DrawTextures {
    TexInfo info[4];
    VkImageView view[4] = {};
    VkFormat fmt[4] = {};
    uint32_t levels[4] = {1, 1, 1, 1};
    bool hd[4] = {};  // an HD pack image bound in the stage (its own mips always used)
    uint64_t hash[4] = {};  // the guest texture's pack key (TEXTURES on HD PACK), 0 none
    bool rt[4] = {};
    float k[4] = {1, 1, 1, 1};
    float wide[4] = {};
    bool blur[4] = {};
    uint32_t gw[4] = {};  // a render target's guest width, 0 for any other texture
    uint32_t layered = 0;  // a bit a stage: its view has a layer an eye
};

struct DrawShaders {
    bool prog = false;
    bool fixed_transform = false;
    FixedKey fk;
    uint64_t vkey = 0, vh = 0, pkey = 0, ph = 0;
    VkShaderModule vs = VK_NULL_HANDLE, ps = VK_NULL_HANDLE;
};

struct GuestExtent {
    uint32_t w, h;
};

// ---- what the console's state asks of a draw

// the game's 2D layer leaves oPos.w at 0: screen space, drawn with w = 1 as XYZRHW is
std::string VertexProgram(const VertexShader& vs, uint16_t regs, uint64_t decode) {
    const std::string clamp = "    p.w = magclamp(p.w);\n";
    const std::string screen_space = "    p.w = p.w == 0 ? 1 : magclamp(p.w);\n";
    std::string src = VertexProgramHlsl(vs.program, regs, decode);
    size_t at = src.find(clamp);
    if (at != std::string::npos) src.replace(at, clamp.size(), screen_space);
    return src;
}

// a point list writes its size: Vulkan leaves it undefined otherwise; empty when the source has no main to wrap
std::string PointsHlsl(const std::string& src) {
    size_t at = src.find("VOut main(");
    if (at == std::string::npos) return {};
    size_t p = at + 10, sp = src.find(' ', p);
    std::string type = src.substr(p, sp - p);
    // the module's entry point is named main: the program's own main goes by another name
    std::string out = src;
    out.replace(at, 10, "VOut vs_body(");
    return out + "\nVOut main_points(" + type + " i, out float psize : PSIZE) { psize = 1; return vs_body(i); }\n";
}

bool UnitTexcoords(const Assembled& a) {
    constexpr float kLo = -1e-4f, kHi = 1.0001f;
    constexpr uint32_t kSmallDrawVertices = 4096;
    if (!a.vertices.empty() || !a.vertex_count || a.vertex_count > kSmallDrawVertices) return false;
    bool any = false;
    for (int r = 0; r < 16; r++) {
        const VertexElement& e = a.elements[size_t(r)];
        if (!(a.regs >> r & 1) || e.format != DXGI_FORMAT_R32G32_FLOAT) continue;
        const VertexBuffer& vb = a.buffers[e.buffer];
        if (!vb.src || !vb.stride || uint64_t(a.vertex_count) * vb.stride > vb.bytes) return false;
        for (uint32_t v = 0; v < a.vertex_count; v++) {
            float uv[2];
            std::memcpy(uv, vb.src + size_t(v) * vb.stride + e.offset, sizeof(uv));
            if (!(uv[0] >= kLo && uv[0] <= kHi && uv[1] >= kLo && uv[1] <= kHi)) return false;
        }
        any = true;
    }
    return any;
}

constexpr uint32_t kTaddressWrap = 1;
constexpr uint32_t kTaddressClamp = 3;

bool AnyStageWraps(const State& s) {
    for (const auto& t : s.tss)
        if (t[kTssAddressU] == kTaddressWrap || t[kTssAddressV] == kTaddressWrap) return true;
    return false;
}

constexpr uint32_t kFmtD16 = 0x2C;
constexpr uint32_t kFmtLinD16 = 0x30;
uint8_t ShadowDepthKind(uint32_t format) { return format == kFmtD16 || format == kFmtLinD16 ? 2 : 1; }

uint32_t GuestPitch(uint32_t width) { return (width * 4 + 63) & ~63u; }

constexpr uint32_t kSigWholeMax = 65536;
constexpr uint32_t kSigSamples = 64;
constexpr uint32_t kSigSampleBytes = 64;

uint64_t MemSig(uint32_t data, uint32_t total) {
    const uint8_t* p = static_cast<const uint8_t*>(kernel::HostPtr(data));
    uint64_t sig = Hash(&total, sizeof(total));
    if (total <= kSigWholeMax) return Hash(p, total, sig);
    for (uint32_t i = 0; i < kSigSamples; i++) {
        const uint8_t* sample = p + uint64_t(total - kSigSampleBytes) * i / (kSigSamples - 1);
        sig = Hash(sample, kSigSampleBytes, sig);
    }
    return sig;
}

bool Changed(const Target& t) {
    if (t.drawn || t.read.empty()) return false;
    uint32_t row = t.gw * 4, pitch = GuestPitch(t.gw);
    const uint8_t* p = static_cast<const uint8_t*>(kernel::HostPtr(t.data));
    for (uint32_t y = 0; y < t.gh; y++)
        if (std::memcmp(p + size_t(y) * pitch, &t.read[size_t(y) * row], row)) return true;
    return false;
}

bool LatchCpuWrite(Target& t) {
    uint64_t e = DirtyEpoch(t.data);
    if (e <= t.epoch) return false;
    t.epoch = e;
    uint64_t sig = MemSig(t.data, t.bytes);
    if (sig == t.sig && !Changed(t)) return false;
    t.sig = sig;
    return true;
}

std::vector<uint8_t> LatchCpuChanges(Target& t) {
    std::vector<uint8_t> px(t.read.size(), 0);
    uint32_t guest_pitch = GuestPitch(t.gw);
    const uint8_t* guest = static_cast<const uint8_t*>(kernel::HostPtr(t.data));
    for (uint32_t y = 0; y < t.gh; y++)
        for (uint32_t x = 0; x < t.gw; x++) {
            const uint8_t* c = guest + size_t(y) * guest_pitch + x * 4;
            size_t i = (size_t(y) * t.gw + x) * 4;
            if (!std::memcmp(c, &t.read[i], 4)) continue;
            std::memcpy(&t.read[i], c, 4);
            std::memcpy(&px[i], c, 3);
            px[i + 3] = 255;
        }
    return px;
}

TexKind TextureKind(const TextureDesc& d) {
    if (d.cube) return kTexCube;
    if (d.depth > 1) return kTex3D;
    return kTex2D;
}

bool SameTexture(const Tex& tx, const TextureDesc& d) {
    return tx.img && tx.d.format == d.format && tx.d.width == d.width && tx.d.height == d.height &&
           tx.d.depth == d.depth && tx.d.levels == d.levels && tx.d.cube == d.cube && tx.d.pitch == d.pitch;
}

struct StagePalette {
    uint32_t colours[256] = {};
    uint32_t va = 0;
    uint64_t hash = 0;
};

void ReadStagePalette(const State& s, int stage, const TextureDesc& d, StagePalette& palette) {
    constexpr uint32_t kFmtP8 = 0x0B, kPaletteCommon = 0, kPaletteData = 4, kPaletteSizeShift = 30;
    if (d.format != kFmtP8 || !s.palettes[size_t(stage)]) return;
    uint32_t header = s.palettes[size_t(stage)];
    palette.va = mem::VirtualFromPhysical(kernel::R32(header + kPaletteData));
    uint32_t size_code = kernel::R32(header + kPaletteCommon) >> kPaletteSizeShift;
    size_t bytes = (std::size(palette.colours) >> size_code) * sizeof(uint32_t);
    std::memcpy(palette.colours, kernel::HostPtr(palette.va), bytes);
    palette.hash = Hash(palette.colours, sizeof(palette.colours));
}

constexpr uint32_t kTexfLinear = 2;
constexpr uint32_t kTexfAnisotropic = 3;

uint32_t SimpleState(const State& s, uint32_t method) { return s.simple[method >> 2]; }

DrawShaders ClassifyShaders(const State& s, const Assembled& a) {
    DrawShaders sh;
    sh.prog = (s.vs_handle & 1) && s.vs && !s.vs->program.empty();
    sh.fixed_transform = !sh.prog && !a.pretransformed;
    if (!sh.prog) sh.fk = MakeFixedKey(s);
    return sh;
}

void EnsureProgramHash(const State& s) {
    if (!s.vs->hash) s.vs->hash = Hash(s.vs->program.data(), s.vs->program.size() * 4) | 1;
}

constexpr uint64_t kDeclarationSalt = 0x10000;
constexpr uint64_t kPretransformedSalt = 0x5A5A;
constexpr uint64_t kPointsSalt = 0x9017;
constexpr uint64_t kBentSalt = 0xB3D7;
constexpr uint64_t kBothSalt = 0x2E7E5B07A11ull, kLeanSalt = 0x1EA9D15CA2D5ull, kTradeSalt = 0x7AADE5A17C93ull;  // (Lean 'b' and 'z')
constexpr uint64_t kPixelKeySalt = 0x9E3779B97F4A7C15ull;

uint64_t VertexKey(const State& s, const Assembled& a, const DrawShaders& sh) {
    uint64_t seed = sh.prog ? s.vs->hash ^ a.regs : Hash(&s.vs_handle, 4, a.regs | kDeclarationSalt);
    uint64_t vkey = Hash(&a.decode, 8, seed);
    if (!sh.prog && a.pretransformed) vkey ^= kPretransformedSalt;
    if (!sh.prog) vkey = Hash(&sh.fk, sizeof(sh.fk), vkey);
    if (a.topology == Topology::Points) vkey ^= kPointsSalt;
    if (s.transforms[4][1] == 2.0f) vkey ^= kBentSalt;  // (the wrist's: EyeHlsl bends it)
    return vkey;
}

std::string VertexHlsl(const State& s, const Assembled& a, const DrawShaders& sh) {
    if (sh.prog) return VertexProgram(*s.vs, a.regs, a.decode);
    return FixedVertexHlsl(a.regs, a.pretransformed, a.decode, sh.fk);
}

void KeyBlend(const State& s, PsoKey& k) {
    k.blend = SimpleState(s, kMBlendEnable) != 0;
    if (k.blend) {
        k.src = SimpleState(s, kMSrcBlend);
        k.dst = SimpleState(s, kMDestBlend);
        k.op = SimpleState(s, kMBlendOp);
    }
    uint32_t cw = SimpleState(s, kMColorWriteEnable);
    // console ARGB bytes to Vulkan's RGBA bits
    k.wmask = ((cw >> 16) & 1) | ((cw >> 8) & 1) << 1 | (cw & 1) << 2 | ((cw >> 24) & 1) << 3;
}

void KeyRasterizer(const State& s, const Assembled& a, PsoKey& k) {
    constexpr uint32_t kCullCw = 0x900;
    uint32_t cull = s.rs[kRsCullMode];
    k.cull = cull != 0 && a.topology == Topology::Triangles;
    k.ccw = cull == kCullCw;
    k.fill = s.rs[kRsFillMode];
}

// MSAA: a cut-out's (fences, leaves) alpha test as how many of the pixel's samples it covers, sharp across the test's
// value whatever the texture's size on screen. After blackVR's alphatocoverage (MIT, Daniele Pusceddu); by the shader's
// own mask, not the pipeline's alpha to coverage: the alpha written stays the game's, which its glow reads
std::string CoverageHlsl(std::string src, uint32_t samples) {
    auto sub = [&](const char* at, const std::string& to) {
        const size_t p = src.rfind(at);
        if (p == std::string::npos) return false;
        src.replace(p, std::strlen(at), to);
        return true;
    };
    const std::string n = std::to_string(samples);
    if (!sub("bool front : SV_IsFrontFace) : SV_Target {", "bool front : SV_IsFrontFace, out uint cov : SV_Coverage) : SV_Target {\n"
                                                          "    cov = 0xFFFFFFFF;") ||
        !sub("alphatest(outc.a);\n", "{\n"
                                     "    float at = (misc.x + (misc.y < 5 ? 0.5 : -0.5)) / 255.0;\n"
                                     "    uint an = (uint)round(saturate((outc.a - at) / max(fwidth(outc.a), 1e-4) + 0.5) * " + n + ");\n"
                                     "    if (an == 0) discard;\n"
                                     "    cov = (1u << an) - 1u;\n"
                                     "}\n"))
        return {};
    return src;
}

constexpr float kAlphaTestAlways = 7.0f;

// FOG off leaves the constants as fog disabled: the shaders' fog factor is then 1, the colour as drawn
void FillFogConstants(const State& s, DrawConstants& c) {
    if (!s.rs[kRsFogEnable] || !game::Opt().fog) return;
    c.fog[0] = Bits(s.rs[kRsFogStart]);
    c.fog[1] = Bits(s.rs[kRsFogEnd]);
    c.fog[2] = Bits(s.rs[kRsFogDensity]);
    c.fog[3] = float(s.rs[kRsFogTableMode]);
}

void FillSurfaceConstants(const State& s, GuestExtent size, DrawConstants& c) {
    c.surf[0] = float(size.w);
    c.surf[1] = float(size.h);
    c.surf[2] = 1.0f / s.zscale;
    Color(s.rs[kRsFogColor], c.fog_color);
    c.misc[0] = float(SimpleState(s, kMAlphaRef) & 0xFF);
    c.misc[1] = SimpleState(s, kMAlphaTestEnable) ? float(CmpIndex(SimpleState(s, kMAlphaFunc))) : kAlphaTestAlways;
    c.misc[2] = float(CmpIndex(s.rs[kRsShadowFunc]));
    c.misc[3] = s.rs[kRsSpecularEnable] ? 1.0f : 0.0f;
}

void FillCombinerConstants(const State& s, DrawConstants& c) {
    for (int i = 0; i < 8; i++) {
        Color(SimpleState(s, kMPsConstant0 + i * 4), c.pc[i * 2]);
        Color(SimpleState(s, kMPsConstant1 + i * 4), c.pc[i * 2 + 1]);
    }
    Color(SimpleState(s, kMPsFinalConstant0), c.pc[16]);
    Color(SimpleState(s, kMPsFinalConstant1), c.pc[17]);
    Color(s.rs[kRsTextureFactor], c.tfactor);
}

constexpr float kGlowBoxTexels = 3.0f;
constexpr float kBlurTapTexels = 7.0f / 6;

void FillTexelConstants(int i, const TextureDesc& d, const DrawTextures& stages, DrawConstants& c) {
    c.texsize[i][0] = float(d.width);
    c.texsize[i][1] = float(d.height);
    // the console samples pixels at integer positions, the host half a pixel on: targets are read half a texel back
    if (!stages.rt[i]) return;
    float k = stages.k[i];
    c.texsize[i][2] = -0.5f / (float(d.width) * k);
    c.texsize[i][3] = -0.5f / (float(d.height) * k);
    if (stages.wide[i] > 0) {
        bool blur = stages.blur[i];
        float fw = blur ? kBlurTapTexels : kGlowBoxTexels;
        float per_texel = blur ? 1.0f : 0.5f;
        float n = std::ceil(fw * stages.wide[i] * per_texel);
        c.spread[i][0] = fw / (n * float(d.width) * k);
        c.spread[i][1] = fw / (n * float(d.height) * k);
        c.spread[i][2] = n;
    }
}

void FillTextureConstants(const State& s, const DrawTextures& stages, DrawConstants& c) {
    for (int i = 0; i < 4; i++) {
        TextureDesc d;
        if (s.textures[size_t(i)] && Describe(s.textures[size_t(i)], d)) FillTexelConstants(i, d, stages, c);
        const auto& t = s.tss[size_t(i)];
        c.bump[i][0] = Bits(t[kTssBumpEnvMat00]);
        c.bump[i][1] = Bits(t[kTssBumpEnvMat01]);
        c.bump[i][2] = Bits(t[kTssBumpEnvMat10]);
        c.bump[i][3] = Bits(t[kTssBumpEnvMat11]);
        c.bumpl[i][0] = Bits(t[kTssBumpEnvLScale]);
        c.bumpl[i][1] = Bits(t[kTssBumpEnvLOffset]);
    }
}

void MatMul(const float* x, const float* y, float* o) {
    for (int r = 0; r < 4; r++)
        for (int col = 0; col < 4; col++)
            o[r * 4 + col] = x[r * 4] * y[col] + x[r * 4 + 1] * y[4 + col] + x[r * 4 + 2] * y[8 + col] +
                             x[r * 4 + 3] * y[12 + col];
}

void Transpose(const float* m, float* o) {
    for (int r = 0; r < 4; r++)
        for (int col = 0; col < 4; col++) o[col * 4 + r] = m[r * 4 + col];
}

void InverseTranspose3x3(const float* wv, float* n) {
    float det = wv[0] * (wv[5] * wv[10] - wv[6] * wv[9]) - wv[1] * (wv[4] * wv[10] - wv[6] * wv[8]) +
                wv[2] * (wv[4] * wv[9] - wv[5] * wv[8]);
    float id = det != 0 ? 1.0f / det : 0.0f;
    for (int r = 0; r < 3; r++)
        for (int col = 0; col < 3; col++) {
            int r1 = (r + 1) % 3, r2 = (r + 2) % 3, c1 = (col + 1) % 3, c2 = (col + 2) % 3;
            n[r * 4 + col] = (wv[r1 * 4 + c1] * wv[r2 * 4 + c2] - wv[r1 * 4 + c2] * wv[r2 * 4 + c1]) * id;
        }
}

constexpr size_t kTsView = 2;
constexpr size_t kTsProjection = 3;
constexpr size_t kTsTexture0 = 16;
constexpr size_t kTsWorld = 256;

// blackquest stereo -----------------------------------------------------------------------------------------------

// column-vector 4x4s here, m[row * 4 + col]
void Mul4(const float* a, const float* b, float* o) {
    float r[16];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            r[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] + a[i * 4 + 3] * b[12 + j];
    std::memcpy(o, r, sizeof(r));
}

bool Invert4(const float* m, float* o) {
    float inv[16];
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (std::fabs(det) < 1e-12f) return false;
    for (int i = 0; i < 16; i++) o[i] = inv[i] / det;
    return true;
}

constexpr float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
// the first person arms' mesh in the gun list (both arms; the gun is the other draw): 2919 to 2927 indices on every
// weapon logged (pistol, AK, shotgun, M16, SMG), the guns 5156 to 6773. textures move, so the count it is
constexpr bool IsArms(uint32_t indices) { return indices >= 2880 && indices <= 2970; }
// game units per metre: assumed 1 until phase 2's scale check (the eye height the player matrix adds, 0.2 below
// the head, reads as metres)
constexpr float kUnitsPerMetre = 1.0f;
// the view's raise over the headset's own height: xr::kEyeRaise. the view follows the headset up and down, and
// game::VrViewLift gives back the game's camera drop while a real crouch crouches it (vr_body.cpp)
using xr::kEyeRaise;
// the head-locked hud plane: metres ahead and half its width (34 degrees each side: user, the hud 15-20% bigger, was
// 30), its height by the screen's shape
constexpr float kHudDistance = 1.5f;
constexpr float kHudHalfWidth = 1.02f;
// the hud brighter (user: its dark made it hard to read as health ran low): each of its pixels' colour times this,
// its saturation lifted by this (vr_gun's shader hook, DrawConstants ext)
constexpr float kHudGain = 1.35f, kHudSaturation = 0.25f;

// the hud's brightness in every pixel shader's last line: ext.x the gain, ext.y the saturation's lift, both 0 (no
// change) but for the hud's draws
struct VrShaderHooks : gpu::ShaderHooks {
    std::string Output() const override {
        // ext.z, ext.w: onslaught's night on the world's and the gun's draws (the light times z, the colour w of
        // the way to a moonlit blue grey), 0 elsewhere
        // ext.x under 0: onslaught's silver guns, from what the gun's pixel came to (its light, dark and shine kept,
        // lifted). Its texture swapped for a silver one never showed (user's dual smgs, 2026-12-31)
        return "if (ext.x < 0) {\n"
               "    float l = saturate(dot(outc.rgb, float3(0.299, 0.587, 0.114)));\n"
               "    outc.rgb = float3(0.93, 0.95, 0.98) * min(1.2 * sqrt(l), 1);\n"
               "}\n"
               "if (ext.x > 0) {\n"
               "    float l = dot(outc.rgb, float3(0.299, 0.587, 0.114));\n"
               "    outc.rgb = lerp(l.xxx, outc.rgb, 1 + ext.y) * ext.x;\n"
               "}\n"
               "if (ext.z > 0) {\n"
               "    float l = dot(outc.rgb, float3(0.299, 0.587, 0.114));\n"
               // ext.w: 2 * the colour + the amount (user 2026-12-16: onslaught's time of day): 0 the moon's blue
               // (user 2026-12-10: mission 2's; was a blue grey, 0.62 0.74 1), 1 an overcast grey, 2 the afternoon's warm
               "    float sel = floor(ext.w * 0.5);\n"
               "    float3 tint = sel < 0.5 ? float3(0.42, 0.62, 1.15) : sel < 1.5 ? float3(0.86, 0.92, 1.02) : float3(1.15, 1.0, 0.8);\n"
               "    outc.rgb = lerp(outc.rgb, l * tint, ext.w - sel * 2) * ext.z;\n"
               "}\n"
               // an explosion's light (vr_lights.cpp, user 2026-12-17) in fixed-function light 7's slots, lt[49..55]:
               // the pixel back to the game's view space (49-52 the rows, 55 the host viewport), lit by distance
               // and by how its surface (from the screen-space derivatives) faces the blast (53 place and reach, 54
               // colour, w on)
               "if (lt[54].w > 0) {\n"
               "    float4 vr = lt[55];\n"
               "    float4 nd = float4(2 * (i.pos.x - vr.x) / vr.z - 1, 1 - 2 * (i.pos.y - vr.y) / vr.w, i.pos.z, 1);\n"
               "    float4 hv = float4(dot(lt[49], nd), dot(lt[50], nd), dot(lt[51], nd), dot(lt[52], nd));\n"
               "    float3 p = hv.xyz / hv.w;\n"
               "    float3 d = lt[53].xyz - p;\n"
               "    float dist = length(d);\n"
               "    float a = saturate(1 - dist / lt[53].w);\n"
               "    a = a * a * (3 - 2 * a);\n"
               "    float3 n = cross(ddx(p), ddy(p));\n"
               "    n = dot(n, n) > 1e-12 ? normalize(n) : -normalize(p);\n"
               "    if (dot(n, p) > 0) n = -n;\n"
               "    float face = saturate(dot(n, d / max(dist, 1e-3)));\n"
               // the surface's own colour brightened, and a glow of the light's own on dark surfaces (black's are)
               "    outc.rgb += (outc.rgb * (0.3 + 0.7 * face) + 0.25 * face) * lt[54].rgb * a;\n"
               // dev_lightdebug (w 2): red the reach, green the facing, blue the distance in tens of metres
               "    if (lt[54].w > 1.5) outc.rgb = float3(a, face, saturate(dist / 10));\n"
               "}\n"
               // onslaught's moon on the sky (w under 0; 53 its way in the view): a disc 3 degrees over with darker seas,
               // and a glow round it
               "if (lt[54].w < 0) {\n"
               "    float4 vr = lt[55];\n"
               "    float4 nd = float4(2 * (i.pos.x - vr.x) / vr.z - 1, 1 - 2 * (i.pos.y - vr.y) / vr.w, i.pos.z, 1);\n"
               "    float4 hv = float4(dot(lt[49], nd), dot(lt[50], nd), dot(lt[51], nd), dot(lt[52], nd));\n"
               "    float3 dir = normalize(hv.xyz / hv.w);\n"
               "    float3 m = lt[53].xyz;\n"
               "    float3 mx = normalize(cross(float3(0, 1, 0.01), m)), my = cross(m, mx);\n"
               "    float2 q = float2(dot(dir - m, mx), dot(dir - m, my)) / 0.026;\n"
               "    float d = dot(dir, m) > 0 ? length(q) : 1000;\n"
               "    float seas = saturate(1.1 - length((q - float2(-0.32, 0.38)) / float2(0.42, 0.34)))\n"
               "               + saturate(1.1 - length((q - float2(0.28, 0.30)) / float2(0.34, 0.30)))\n"
               "               + saturate(1.1 - length((q - float2(-0.45, -0.12)) / float2(0.30, 0.46)))\n"
               "               + saturate(1.1 - length((q - float2(0.50, -0.05)) / float2(0.22, 0.28)));\n"
               "    float3 face = float3(0.90, 0.94, 1.0) * (1 - 0.30 * saturate(seas)) * (1 - 0.18 * d * d);\n"
               "    float disc = 1 - smoothstep(0.94, 1.04, d);\n"
               "    float glow = 0.30 * exp(-max(d - 1, 0) * 0.55) + 0.10 * exp(-max(d - 1, 0) * 0.12);\n"
               "    outc.rgb = lerp(outc.rgb + glow * float3(0.42, 0.58, 0.95), face, disc);\n"
               "}\n"
               "outc.rgb = saturate(outc.rgb);\n";
    }
};
VrShaderHooks g_vr_hooks;

// row-major 3x3 rotation of a unit quaternion (x, y, z, w)
void QuatMatrix(const float* q, float* R) {
    float xx = q[0] * q[0], yy = q[1] * q[1], zz = q[2] * q[2];
    float xy = q[0] * q[1], xz = q[0] * q[2], yz = q[1] * q[2], wx = q[3] * q[0], wy = q[3] * q[1], wz = q[3] * q[2];
    float r[9] = {1 - 2 * (yy + zz), 2 * (xy - wz), 2 * (xz + wy),
                  2 * (xy + wz), 1 - 2 * (xx + zz), 2 * (yz - wx),
                  2 * (xz - wy), 2 * (yz + wx), 1 - 2 * (xx + yy)};
    std::memcpy(R, r, sizeof(r));
}

// the 2d layer (hud, flash over play) on a plane fixed ahead of the head: its clip position, the target's as the
// game drew it, becomes a point on the plane, seen by the eye from its offset off the head's middle. without it
// each eye showed the hud at the same spot of its own (asymmetric) frustum, which doesn't fuse
// place: 1 bent round the wrist, 2 the ammunition's (hud.cpp SetPlace); clip then gets the bend (EyeHlsl)
bool HudMatrix(int eye, float aspect, float* out, int place = 0, float* clip = nullptr) {
    xr::EyeView ev, other;
    if (!xr::RenderEye(eye, ev) || !xr::RenderEye(1 - eye, other)) return false;
    if (place) {
        float at[3], axes[9], per = 0, radius = 0;
        const bool shown = ::game::VrHudPlane(place, at, axes, per, radius);
        if (!shown) {
            // (not looked at: every point on one)
            std::memset(out, 0, 64);
            out[15] = 1;
            return true;
        }
        float Re[9], A[9], b[3], d[3] = {at[0] - ev.pos[0], at[1] - ev.pos[1], at[2] - ev.pos[2]};
        QuatMatrix(ev.quat, Re);
        for (int i = 0; i < 3; i++) {
            b[i] = Re[i] * d[0] + Re[3 + i] * d[1] + Re[6 + i] * d[2];
            for (int j = 0; j < 3; j++) A[i * 3 + j] = Re[i] * axes[j] + Re[3 + i] * axes[3 + j] + Re[6 + i] * axes[6 + j];
        }
        // the screen's half as the game's 640x480 lays it, in metres; bent, the shader gives metres itself
        const float w = 320 * per, h = 240 * per, sx = radius > 0 ? 1 : w, sy = radius > 0 ? 1 : h, sz = radius > 0 ? 1 : 0;
        if (radius > 0 && clip) clip[0] = w / radius, clip[1] = h, clip[2] = radius, clip[3] = -7777;
        const float l = ev.tan[0], r = ev.tan[1], u = ev.tan[2], dn = ev.tan[3];
        const float X[4] = {A[0] * sx, A[1] * sy, A[2] * sz, b[0]}, Y[4] = {A[3] * sx, A[4] * sy, A[5] * sz, b[1]},
                    Z[4] = {-A[6] * sx, -A[7] * sy, -A[8] * sz, -b[2]};
        for (int k = 0; k < 4; k++) {
            out[k] = (2 * X[k] - (r + l) * Z[k]) / (r - l);
            out[4 + k] = (2 * Y[k] - (u + dn) * Z[k]) / (u - dn);
            out[8 + k] = 1e-4f * Z[k];
            out[12 + k] = Z[k];
        }
        return true;
    }
    // the pause menu (a menu page over play: user, fixed in space): the plane stays in the room where it was ahead
    // of the head as the menu came up, upright, turned with the head's yaw; the eye looks at it from where it is
    {
        static bool fixed = false;
        static float c[3], Rp[9];
        // (user 2026-11-26: fixed in the room again, 5 ft wide 2.5 ft ahead: xr::kMenuDistance; dev_hudlock keeps it
        // head-locked as the hud to compare)
        static const bool locked = std::filesystem::exists(app::ExeDir() / "dev_hudlock");
        if (locked || !::game::VrMenuOverPlay()) {
            if (fixed) xr::SetMenuPlane(nullptr, nullptr, 0, 0);
            fixed = false;
        } else {
            if (!fixed) {
                fixed = true;
                LOGR("vulkan: the game paused over play: the hud plane fixed in the room");
                float h[3], R[9];
                for (int i = 0; i < 3; i++) h[i] = (ev.pos[i] + other.pos[i]) * 0.5f;
                QuatMatrix(ev.quat, R);
                float fx = -R[2], fz = -R[8], l = std::sqrt(fx * fx + fz * fz);  // the view's -z, level
                if (l < 1e-3f) fx = 0, fz = -1, l = 1;
                fx /= l, fz /= l;
                c[0] = h[0] + fx * xr::kMenuDistance, c[1] = h[1], c[2] = h[2] + fz * xr::kMenuDistance;
                // the plane's x right, y up, z back toward the head: its columns (they were its rows, the turn
                // backwards: off the room's forward the plane faced away, its text read mirrored: screencaps
                // 2026-11-26)
                float r[9] = {-fz, 0, -fx, 0, 1, 0, fx, 0, -fz};
                std::memcpy(Rp, r, sizeof(r));
                // (the laser's target: xr.cpp GameMenuPointer)
                const float fwd[3] = {fx, 0, fz};
                xr::SetMenuPlane(c, fwd, xr::kMenuHalfWidth, xr::kMenuHalfWidth / aspect);
            }
            float Re[9];
            QuatMatrix(ev.quat, Re);
            // A = Reᵀ Rp (the plane's axes in the eye), b = Reᵀ (c - eye)
            float A[9], b[3], d[3] = {c[0] - ev.pos[0], c[1] - ev.pos[1], c[2] - ev.pos[2]};
            for (int i = 0; i < 3; i++) {
                b[i] = Re[0 * 3 + i] * d[0] + Re[1 * 3 + i] * d[1] + Re[2 * 3 + i] * d[2];
                for (int j = 0; j < 3; j++)
                    A[i * 3 + j] = Re[0 * 3 + i] * Rp[0 * 3 + j] + Re[1 * 3 + i] * Rp[1 * 3 + j] + Re[2 * 3 + i] * Rp[2 * 3 + j];
            }
            float l = ev.tan[0], r = ev.tan[1], u = ev.tan[2], dn = ev.tan[3];
            float wh = xr::kMenuHalfWidth, hh = xr::kMenuHalfWidth / aspect;
            // the clip's (x, y) to the eye's (X, Y) and its depth Z = -z, each a row over (x, y, z, 1)
            float X[4] = {A[0] * wh, A[1] * hh, 0, b[0]}, Y[4] = {A[3] * wh, A[4] * hh, 0, b[1]},
                  Z[4] = {-A[6] * wh, -A[7] * hh, 0, -b[2]};
            for (int k = 0; k < 4; k++) {
                out[0 * 4 + k] = (2 * X[k] - (r + l) * Z[k]) / (r - l);
                out[1 * 4 + k] = (2 * Y[k] - (u + dn) * Z[k]) / (u - dn);
                out[2 * 4 + k] = 1e-4f * Z[k];
                out[3 * 4 + k] = Z[k];
            }
            return true;
        }
    }
    float d[3] = {(ev.pos[0] - other.pos[0]) * 0.5f, (ev.pos[1] - other.pos[1]) * 0.5f,
                  (ev.pos[2] - other.pos[2]) * 0.5f};
    float R[9];
    QuatMatrix(ev.quat, R);
    float e[3];
    for (int i = 0; i < 3; i++) e[i] = R[0 * 3 + i] * d[0] + R[1 * 3 + i] * d[1] + R[2 * 3 + i] * d[2];
    float l = ev.tan[0], r = ev.tan[1], u = ev.tan[2], dn = ev.tan[3];
    float wh = kHudHalfWidth, hh = kHudHalfWidth / aspect, z = kHudDistance + e[2];
    // depth just off zero: in front of everything, inside vulkan's clip volume
    float m[16] = {2 * wh / (r - l), 0, 0, (-2 * e[0] - (r + l) * z) / (r - l),
                   0, 2 * hh / (u - dn), 0, (-2 * e[1] - (u + dn) * z) / (u - dn),
                   0, 0, 0, 1e-4f * z,
                   0, 0, 0, z};
    std::memcpy(out, m, sizeof(m));
    return true;
}

// the clip position as the game drew it for its one camera, moved to what an eye sees: back through the game's
// viewport and projection to its view space, to the eye (head pose from the local space's origin, which the game
// camera stands for), through the eye's own frustum with the game's depth rows, and the viewport again.
// E = VP · P_eye · V_eye · P_game⁻¹ · VP⁻¹, column vectors; the shader's clip is D3D's (y up, z 0..1)
// gun: the viewmodel hangs off the head, not the room: only the eye's offset from the head's middle moves it, so
// it stays at the face wherever the player stands (the room's origin is where the session started)
// arm: the gun list's arms split between the hands (1 the gun hand's part, 0 the left arm), plane then the clip
// plane on the game's clip position that keeps that part (EyeHlsl)
// dev_shakelog: where an eye ends up in the world as drawn, through the game's render view, a line at each change: metres
// and degrees, by eye (2 the scope's), the world's draws (w) and the gun's (g), and the projection's width
void ShakeLog(const State& s, int eye, bool gun, const float* view) {
    if (eye > 2) return;
    float m[16];
    Transpose(s.transforms[kTsView].data(), m);
    Mul4(view, m, m);  // world to eye, columns
    float now[7];
    for (int i = 0; i < 3; i++) now[i] = -(m[i] * m[3] + m[4 + i] * m[7] + m[8 + i] * m[11]) / kUnitsPerMetre;
    now[3] = std::atan2(m[8], m[10]) * 57.2958f, now[4] = std::asin(std::clamp(m[9], -1.0f, 1.0f)) * 57.2958f;
    now[5] = std::asin(std::clamp(m[1], -1.0f, 1.0f)) * 57.2958f, now[6] = s.transforms[kTsProjection][0];
    static float last[3][2][7] = {};
    float(&l)[7] = last[eye][gun];
    bool moved = false;
    for (int i = 0; i < 7; i++) moved |= std::fabs(now[i] - l[i]) > (i >= 3 && i < 6 ? 0.005f : 0.0005f);
    if (!moved) return;
    std::memcpy(l, now, sizeof(now));
    LOGR("shakelog: %d%c at %.4f %.4f %.4f yaw %.3f pitch %.3f roll %.3f, fov %.4f", eye, gun ? 'g' : 'w', now[0], now[1], now[2], now[3], now[4],
         now[5], now[6]);
}

bool EyeMatrix(const State& s, GuestExtent size, int eye, bool gun, float* out, int arm = -1, float* plane = nullptr) {
    const bool gun_draw = gun;
    xr::EyeView ev;
    if (!(eye == stereo::kScopeEye ? ::game::VrScopeEye(ev) : xr::RenderEye(eye, ev))) return false;
    const float* P = s.transforms[kTsProjection].data();  // d3d rows: clip = v · P
    float pc[16], vpc[16];
    Transpose(P, pc);
    // perspective only: w from the view depth, no constant w
    if (pc[14] == 0 || pc[15] != 0) return false;
    const auto& v = s.viewport;
    float sx = float(v.w) / size.w, sy = float(v.h) / size.h;
    float ox = (2.0f * v.x + v.w) / size.w - 1, oy = 1 - (2.0f * v.y + v.h) / size.h;
    float vpm[16] = {sx, 0, 0, 0, 0, sy, 0, 0, 0, 0, v.max_z - v.min_z, 0, ox, oy, v.min_z, 1};
    Transpose(vpm, vpc);
    float pinv[16], vpinv[16];
    if (!Invert4(pc, pinv) || !Invert4(vpc, vpinv)) return false;
    // the eye's frustum in the game's view space: x right, y up, depth d = f·z with f the sign w takes from z
    float f = pc[14] > 0 ? 1.0f : -1.0f;
    float l = ev.tan[0], r = ev.tan[1], u = ev.tan[2], dn = ev.tan[3];
    float fx = pc[0] < 0 ? -1.0f : 1.0f, fy = pc[5] < 0 ? -1.0f : 1.0f;
    float pe[16] = {fx * 2 / (r - l), 0, -fx * f * (r + l) / (r - l), 0,
                    0, fy * 2 / (u - dn), -fy * f * (u + dn) / (u - dn), 0,
                    pc[8], pc[9], pc[10], pc[11],
                    pc[12], pc[13], pc[14], pc[15]};
    // game view → openxr (S flips the depth axis when the game looks along +z), into the eye, and back
    float R[9];
    QuatMatrix(ev.quat, R);
    // phase 3: the game's camera already looks where the head did when the frame was simulated (vr_body.cpp
    // VrLook, angles in transform slot 4): the eye turns and moves by what's left, in that camera's frame
    float U[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    if (s.transforms[4][4] == 1.0f) {
        float cy = std::cos(s.transforms[4][2]), sy = std::sin(s.transforms[4][2]);
        float cp = std::cos(s.transforms[4][3]), sp = std::sin(s.transforms[4][3]);
        // Ry(yaw) Rx(pitch)
        float u[9] = {cy, sy * sp, sy * cp, 0, cp, -sp, -sy, cy * sp, cy * cp};
        std::memcpy(U, u, sizeof(u));
        float r[9];
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) r[i * 3 + j] = U[0 * 3 + i] * R[0 * 3 + j] + U[1 * 3 + i] * R[1 * 3 + j] + U[2 * 3 + i] * R[2 * 3 + j];
        std::memcpy(R, r, sizeof(r));
    }
    float sz = -f;  // S = diag(1, 1, sz)
    // phase 4: the gun list moved to the hand by K (vr_gun.cpp), then seen from the room like the world
    float krot[9], kpos[3];
    bool hand = gun && s.transforms[4][4] == 1.0f &&
                (arm == 2 ? ::game::VrDualPose(s.transforms[4][2], s.transforms[4][3], &s.transforms[4][5], krot, kpos)
                          : ::game::VrGunPose(s.transforms[4][2], s.transforms[4][3], &s.transforms[4][5], arm == 0 ? 0 : 1, krot, kpos));
    if (hand) gun = false;
    if (arm >= 0 && !hand) return false;
    float px = ev.pos[0] * kUnitsPerMetre, py = (ev.pos[1] + kEyeRaise + ::game::VrViewLift()) * kUnitsPerMetre, pz = ev.pos[2] * kUnitsPerMetre;
    xr::EyeView other;
    if (gun && xr::RenderEye(1 - eye, other)) {
        px = (ev.pos[0] - other.pos[0]) * 0.5f * kUnitsPerMetre;
        py = (ev.pos[1] - other.pos[1]) * 0.5f * kUnitsPerMetre;
        pz = (ev.pos[2] - other.pos[2]) * 0.5f * kUnitsPerMetre;
    }
    {
        float w[3] = {px, py, pz};
        px = U[0] * w[0] + U[3] * w[1] + U[6] * w[2];
        py = U[1] * w[0] + U[4] * w[1] + U[7] * w[2];
        pz = U[2] * w[0] + U[5] * w[1] + U[8] * w[2];
    }
    // V = S · Rᵀ · T(−p) · S
    float S[3] = {1, 1, sz};
    float view[16] = {};
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) view[i * 4 + j] = S[i] * R[j * 3 + i] * S[j];
    for (int i = 0; i < 3; i++) view[i * 4 + 3] = -S[i] * (R[0 * 3 + i] * px + R[1 * 3 + i] * py + R[2 * 3 + i] * pz);
    view[15] = 1;
    if (hand) {
        // K in the game's view space: S K S
        float k[16] = {};
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) k[i * 4 + j] = S[i] * krot[i * 3 + j] * S[j];
            k[i * 4 + 3] = S[i] * kpos[i] * kUnitsPerMetre;
        }
        k[15] = 1;
        Mul4(view, k, view);
    }
    (void)plane;  // the clip-plane split of the arms is gone (own hands pose their bones)
    float m[16];
    Mul4(vpc, pe, m);
    Mul4(m, view, m);
    static const bool shakelog = std::filesystem::exists(app::ExeDir() / "dev_shakelog");
    if (shakelog && arm < 0) ShakeLog(s, eye, gun_draw, view);
    Mul4(m, pinv, m);
    Mul4(m, vpinv, m);
    std::memcpy(out, m, sizeof(m));
    return true;
}

// the shader told which view (eye) it draws, in both eyes' one pass: vr_view from there on
bool ViewHlsl(std::string& src, const char* entry) {
    const size_t at = src.rfind(entry);
    const size_t close = at == std::string::npos ? at : src.find(") ", at + std::strlen(entry));
    const size_t open = close == std::string::npos ? close : src.find('{', close);
    if (open == std::string::npos) return false;
    src.insert(open + 1, "\n    vr_view = view_id;\n");
    src.insert(close, ", uint view_id : SV_ViewID");
    src = "static uint vr_view;\n" + src;
    return true;
}

// a pixel shader for both eyes' one pass: the stages in layered (a bit each) read the eye's layer of a render target, and
// the explosion's light and the moon their own eye's way back to the view space (its rows in the light 6's slots: BothRows).
// After blackVR's (MIT, Daniele Pusceddu: its shaders.cpp's kTexLayers)
std::string BothHlsl(std::string src, uint32_t layered) {
    if (!ViewHlsl(src, "float4 main(VOut i")) return {};
    auto all = [&](const std::string& a, const std::string& b) {
        for (size_t p = 0; (p = src.find(a, p)) != std::string::npos; p += b.size()) src.replace(p, a.size(), b);
    };
    for (int r = 0; r < 4; r++)
        all("dot(lt[" + std::to_string(49 + r) + "], nd)", "dot(vr_view ? lt[" + std::to_string(42 + r) + "] : lt[" + std::to_string(49 + r) + "], nd)");
    if (!layered) return src;
    // the helpers that take a texture, again for one of two layers
    std::string more;
    for (const char* name : {"float4 spreadtap(Texture2D t", "float4 shadow(Texture2D<float> t"}) {
        const size_t at = src.find(name);
        const size_t end = at == std::string::npos ? at : src.find("\n}\n", at);
        if (end == std::string::npos) return {};
        std::string f = src.substr(at, end + 3 - at);
        auto sub = [&](const char* a, const char* b) {
            const size_t p = f.find(a);
            if (p != std::string::npos) f.replace(p, std::strlen(a), b);
            return p != std::string::npos;
        };
        const bool tap = std::strstr(name, "spreadtap") != nullptr;
        if (!sub("(Texture2D", "_both(Texture2DArray") ||
            !(tap ? sub("SampleLevel(s, uv + w.xy * (float2(x, y) - (n - 1) * 0.5), 0)", "SampleLevel(s, float3(uv + w.xy * (float2(x, y) - (n - 1) * 0.5), vr_view), 0)")
                  : sub("SampleCmpLevelZero(s, uv,", "SampleCmpLevelZero(s, float3(uv, vr_view),")))
            return {};
        more += f;
    }
    for (int i = 0; i < 4; i++) {
        if (!((layered >> i) & 1)) continue;
        const std::string n = std::to_string(i), decl = " tex" + n + " : register(t" + n + ");";
        const size_t at = src.find(decl), from = at == std::string::npos ? at : src.rfind("Texture2D", at);
        if (from == std::string::npos || src.find('\n', from) < at) return {};
        src.insert(from + 9, "Array");
        all("spreadtap(tex" + n + ",", "spreadtap_both(tex" + n + ",");
        all("shadow(tex" + n + ",", "shadow_both(tex" + n + ",");
        // a plain sample's coordinates: the call's second argument, to its closing bracket
        const std::string call = "tex" + n + ".Sample(smp" + n + ", ";
        for (size_t p = 0; (p = src.find(call, p)) != std::string::npos;) {
            size_t e = p + call.size();
            for (int depth = 0; e < src.size() && !(src[e] == ')' && depth == 0); e++) depth += src[e] == '(' ? 1 : src[e] == ')' ? -1 : 0;
            src.insert(e, ", vr_view)");
            src.insert(p + call.size(), "float3(");
            p = e;
        }
    }
    const size_t main = src.rfind("\nfloat4 main(");
    if (main == std::string::npos) return {};
    // (after their globals: vk_shader.cpp's Specialize reads them there)
    const size_t decls = src.find(" tex0 : register(t0);");
    const size_t line = decls == std::string::npos ? decls : src.rfind('\n', decls);
    if (line == std::string::npos) return {};
    src.insert(line + 1, more);
    return src;
}

// a full screen pass's for both eyes: reads the eye's layer of img, or of a multisampled one
std::string BothPassHlsl(const char* hlsl, const char* ps_entry) {
    std::string src = hlsl;
    auto sub = [&](const std::string& a, const std::string& b) {
        for (size_t p = 0; (p = src.find(a, p)) != std::string::npos; p += b.size()) src.replace(p, a.size(), b);
    };
    sub("Texture2DMS<float> img", "Texture2DMSArray<float> img");
    sub("Texture2D<float> img", "Texture2DArray<float> img");
    sub("Texture2D img", "Texture2DArray img");
    sub("img.SampleLevel(ls, i.uv + px * ((float2(x, y) + 0.5) / n - 0.5), 0)", "img.SampleLevel(ls, float3(i.uv + px * ((float2(x, y) + 0.5) / n - 0.5), vr_view), 0)");
    sub("img.SampleLevel(ps, i.uv, 0)", "img.SampleLevel(ps, float3(i.uv, vr_view), 0)");
    sub("img.Load(int2(p.xy), 0)", "img.Load(int3(p.xy, vr_view), 0)");
    const std::string entry = std::string(" ") + ps_entry + "(";
    const size_t at = src.find(entry), close = src.find(") : SV_", at), open = src.find('{', close);
    if (at == std::string::npos || close == std::string::npos || open == std::string::npos) return {};
    src.insert(open + 1, " vr_view = view_id; ");
    src.insert(close, ", uint view_id : SV_ViewID");
    return "static uint vr_view;\n" + src;
}

// a pixel shader without its alpha test, which the draw has off: a discard in it, taken or not, has the depth tested and
// written only after it ran (blackVR's shaders are made so: MIT, Daniele Pusceddu)
void NoTestHlsl(std::string& src) {
    const std::string call = "alphatest(outc.a);\n";
    if (const size_t p = src.rfind(call); p != std::string::npos) src.erase(p, call.size());
}

// the shaders' clip position through the matrix pushed with each draw: identity unless a stereo world draw
// both: two matrices, the view's own; cuts false: no clip distance (nothing has asked for one since the arms' split went)
std::string EyeHlsl(std::string src, bool bends = false, bool both = false, bool cuts = true) {
    bool any = false;
    for (const char* var : {"q", "cp"}) {
        std::string at = std::string("    o.pos = ") + var + ";\n";
        size_t p = src.find(at);
        if (p == std::string::npos) continue;
        src.replace(p, at.size(), std::string("    o.pos = mul(eye_m, ") + var + ");\n");
        any = true;
    }
    if (!any) return src;
    if (!cuts) {
        if (bends) {
            for (const char* var : {"q", "cp"}) {
                const std::string at = std::string("    o.pos = mul(eye_m, ") + var + ");\n";
                if (size_t a = src.find(at); a != std::string::npos) src.replace(a, at.size(), std::string("    o.pos = mul(eye_m, EyeBend(") + var + "));\n");
            }
        }
    }
    // and a clip distance from the pushed plane (zero: nothing clipped), which splits the gun list's arms
    const std::string tail = "    float fogamt : TEXCOORD4;\n};";
    if (size_t p = src.find(tail); cuts && p != std::string::npos) {
        src.insert(p + tail.size() - 2, "    float eye_cd : SV_ClipDistance0;\n");
        for (const char* var : {"q", "cp"}) {
            std::string at = std::string("    o.pos = mul(eye_m, ") + var + ");\n";
            if (size_t a = src.find(at); a != std::string::npos)
                src.insert(a + at.size(), std::string("    o.eye_cd = dot(eye_clip, ") + var + ");\n");
        }
    }
    // the wrist hud's: a plane bent round the wrist (HudMatrix: eye_clip its radians and metres across and up
    // to the screen's edge, its radius, the mark), the point given in metres from the forearm's middle line
    if (bends) {
        for (const char* var : {"q", "cp"}) {
            if (!cuts) break;
            const std::string at = std::string("    o.pos = mul(eye_m, ") + var + ");\n", cd = std::string("    o.eye_cd = dot(eye_clip, ") + var + ");\n";
            if (size_t a = src.find(at); a != std::string::npos) src.replace(a, at.size(), std::string("    o.pos = mul(eye_m, EyeBend(") + var + "));\n");
            if (size_t a = src.find(cd); a != std::string::npos)
                src.replace(a, cd.size(), std::string("    o.eye_cd = eye_clip.w == -7777 ? 1 : dot(eye_clip, ") + var + ");\n");
        }
        src = "float4 EyeBend(float4 p) {\n    if (eye_clip.w != -7777) return p;\n    float2 v = p.xy / p.w;\n"
              "    return float4(sin(v.x * eye_clip.x) * eye_clip.z, v.y * eye_clip.y, cos(v.x * eye_clip.x) * eye_clip.z, 1);\n}\n" + src;
    }
    if (both) {
        // (the position picked, not the matrix: a choice between matrices doesn't compile on the Quest's Adreno: blackVR's note)
        const std::string at = "mul(eye_m, ";
        for (size_t p = 0; (p = src.find(at, p)) != std::string::npos;) {
            size_t e = p + at.size();
            for (int depth = 0; e < src.size() && !(src[e] == ')' && depth == 0); e++) depth += src[e] == '(' ? 1 : src[e] == ')' ? -1 : 0;
            const std::string arg = src.substr(p + at.size(), e - p - at.size());
            const std::string to = "(vr_view ? mul(eye_m2, " + arg + ") : mul(eye_m, " + arg + "))";
            src.replace(p, e + 1 - p, to);
            p += to.size();
        }
        // (a point list's wrapper is the entry then: PointsHlsl)
        if (!ViewHlsl(src, src.find("VOut main_points(") != std::string::npos ? "VOut main_points(" : "VOut main(")) return {};
        return "[[vk::push_constant]] cbuffer EyePc { row_major float4x4 eye_m; row_major float4x4 eye_m2; float4 eye_clip; };\n" + src;
    }
    // a cbuffer, not a struct variable: glslang makes the latter a member of $Global, a uniform nothing fills
    return "[[vk::push_constant]] cbuffer EyePc { row_major float4x4 eye_m; float4 eye_clip; };\n" + src;
}

void FillTransformConstants(const State& s, GuestExtent size, DrawConstants& c) {
    float wv[16], wvp[16];
    MatMul(s.transforms[kTsWorld].data(), s.transforms[kTsView].data(), wv);
    MatMul(wv, s.transforms[kTsProjection].data(), wvp);
    const auto& v = s.viewport;
    float sx = float(v.w) / size.w, sy = float(v.h) / size.h;
    float ox = (2.0f * v.x + v.w) / size.w - 1, oy = 1 - (2.0f * v.y + v.h) / size.h;
    float vpm[16] = {sx, 0, 0, 0, 0, sy, 0, 0, 0, 0, v.max_z - v.min_z, 0, ox, oy, v.min_z, 1};
    float full[16];
    MatMul(wvp, vpm, full);
    Transpose(full, c.wvp);
    Transpose(wv, c.wv);
    float n[16] = {};
    InverseTranspose3x3(wv, n);
    Transpose(n, c.wvn);
    for (int t = 0; t < 4; t++) Transpose(s.transforms[kTsTexture0 + size_t(t)].data(), c.tm[t]);
}

void LightToView(const std::array<uint32_t, 26>& l, const float* vm, float (&o)[7][4]) {
    float f[26];
    std::memcpy(f, l.data(), sizeof(f));
    for (int j = 0; j < 4; j++) {
        o[0][j] = f[1 + j];
        o[1][j] = f[5 + j];
        o[2][j] = f[9 + j];
    }
    const float* pos = f + 13;
    const float* dir = f + 16;
    for (int j = 0; j < 3; j++) {
        o[3][j] = pos[0] * vm[j] + pos[1] * vm[4 + j] + pos[2] * vm[8 + j] + vm[12 + j];
        o[4][j] = dir[0] * vm[j] + dir[1] * vm[4 + j] + dir[2] * vm[8 + j];
    }
    o[3][3] = f[19];
    o[4][3] = f[20];
    o[5][0] = f[21];
    o[5][1] = f[22];
    o[5][2] = f[23];
    o[6][0] = std::cos(f[24] * 0.5f);
    o[6][1] = std::cos(f[25] * 0.5f);
}

void FillLightConstants(const State& s, const FixedKey& fk, DrawConstants& c) {
    std::memcpy(c.mat, s.material.data(), sizeof(float) * 16);
    c.mat[4][0] = s.material[16];
    Color(s.rs[kRsAmbient], c.amb);
    const float* vm = s.transforms[kTsView].data();
    for (int i = 0; i < 8; i++)
        if ((fk.types >> (i * 2)) & 3) LightToView(s.lights[size_t(i)], vm, c.lt[i]);
}

struct GuestRect {
    int32_t left, top, right, bottom;
};
GuestRect ReadGuestRect(uint32_t rects, uint32_t i) {
    uint32_t r = rects + i * 16;
    return {int32_t(kernel::R32(r)), int32_t(kernel::R32(r + 4)), int32_t(kernel::R32(r + 8)),
            int32_t(kernel::R32(r + 12))};
}
void ReadGuestPoint(uint32_t points, uint32_t i, int32_t& x, int32_t& y) {
    x = int32_t(kernel::R32(points + i * 8));
    y = int32_t(kernel::R32(points + i * 8 + 4));
}
uint32_t ScaleUnsigned(int32_t v, float sc) { return uint32_t(uint32_t(v) * sc); }

uint64_t TargetMapKey(uint32_t data, bool depth) { return uint64_t(data) << 1 | (depth ? 1 : 0); }

// ---- layouts: the stages and accesses an image's layout stands for

void LayoutMasks(VkImageLayout l, VkPipelineStageFlags& st, VkAccessFlags& ac) {
    switch (l) {
        case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
            st = VK_PIPELINE_STAGE_TRANSFER_BIT;
            ac = VK_ACCESS_TRANSFER_WRITE_BIT;
            break;
        case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
            st = VK_PIPELINE_STAGE_TRANSFER_BIT;
            ac = VK_ACCESS_TRANSFER_READ_BIT;
            break;
        case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
            st = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
            ac = VK_ACCESS_SHADER_READ_BIT;
            break;
        case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
            st = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            ac = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            break;
        case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
            st = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
            ac = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            break;
        case VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR:
            st = VK_PIPELINE_STAGE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR;
            ac = VK_ACCESS_FRAGMENT_SHADING_RATE_ATTACHMENT_READ_BIT_KHR;
            break;
        case VK_IMAGE_LAYOUT_PRESENT_SRC_KHR:
            st = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
            ac = 0;
            break;
        default:
            st = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
            ac = 0;
            break;
    }
}

bool HasStencil(VkFormat f) {
    return f == VK_FORMAT_D24_UNORM_S8_UINT || f == VK_FORMAT_D32_SFLOAT_S8_UINT || f == VK_FORMAT_D16_UNORM_S8_UINT;
}

class VulkanBackend final : public Backend {
public:
    ~VulkanBackend() override = default;
    bool Init(uint32_t width, uint32_t height) override;
    void Clear(const State& s, uint32_t count, const uint8_t* rects, uint32_t flags, uint32_t color, float z,
               uint32_t stencil) override;
    void Draw(const State& s, uint32_t prim, uint32_t start, uint32_t count, const uint8_t* indices) override;
    void Copy(const Surface& src, const Surface& dst, uint32_t count, uint32_t src_rects, uint32_t dst_points) override;
    void Present(const Surface& front) override;
    // blackquest: the eye the next commands draw for (render thread)
    void BeginEye(int eye);
    bool Stereo() const { return stereo_; }
    bool Together() const { return both_ok_ && stereo_; }
    void Sync(uint32_t data, uint32_t size) override;
    void SyncLate(uint32_t data) override;
    bool DeliverLate(uint32_t data) override;
    void RecordLate(uint32_t data) override;
    void Flush() override { Submit(true, false); }
    void SetGamma(const uint8_t* ramp) override {
        std::memcpy(ramp_, ramp, sizeof(ramp_));
        ramp_dirty_ = true;
    }
    void WaitGpuFrame(uint64_t n);

private:
    struct Frame {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cb = VK_NULL_HANDLE;
        Buffer upload;
        VkDeviceSize used = 0;
        uint64_t value = 0;  // the timeline's value once the GPU is past this frame
        std::vector<Image> images;
        std::vector<Buffer> buffers;
        std::vector<VkDescriptorPool> pools;
        size_t pool_at = 0;  // the descriptor pool sets come from
        std::unordered_map<uint64_t, VkDescriptorSet> sets;
        VkSemaphore acquire = VK_NULL_HANDLE;
        // the gpu's times: 0 the frame's start, then a pair a rendering
        VkQueryPool times = VK_NULL_HANDLE;
        uint32_t times_n = 0;
        std::vector<std::array<uint8_t, 3>> passes;  // kind, its first and last time
    };
    static constexpr uint32_t kTimes = 200;
    struct Alloc {
        VkBuffer buf;
        VkDeviceSize off;
        uint8_t* cpu;
    };
    struct Late {
        Buffer rb[kFrames];
        Image down;
        uint64_t fence[kFrames] = {};
        uint64_t frame[kFrames] = {};
        uint64_t delivered = 0;
        uint32_t gw = 0, gh = 0, next = 0;
    };

    Frame& CurrentFrame() { return frames_[frame_ % kFrames]; }
    VkCommandBuffer Cb() { return CurrentFrame().cb; }

    // Init, in order
    bool CreateInstance();
    bool CreateSurface();
    bool PickDevice();
    bool CreateDevice();
    bool CreateSwapchain();
    void DestroySwapchain();
    bool CreateLayouts();
    bool CreateFrames();
    bool CreateFixedImages();
    bool InitUi();

    // memory and objects
    bool CreateImage(Image& im, VkFormat fmt, uint32_t w, uint32_t h, uint32_t d, uint32_t layers, uint32_t levels,
                     VkImageUsageFlags usage, VkImageViewType vt, bool cube = false, uint32_t samples = 1);
    bool CreateBuffer(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage, bool host);
    void Destroy(Image& im);
    void Destroy(Buffer& b);
    void Retire(Image& im) {
        if (rend_color_ == &im || rend_depth_ == &im) EndRender("retire");
        ForgetFresh(&im);
        if (im) CurrentFrame().images.push_back(im);
        im = {};
    }
    void Retire(Buffer& b) {
        if (b.buf) CurrentFrame().buffers.push_back(b);
        b = {};
    }
    Alloc Upload(VkDeviceSize size, VkDeviceSize align = 16);
    Alloc Constants(const void* data, size_t bytes);

    // command recording
    void Begin();
    void Submit(bool wait, bool present);
    void WaitValue(uint64_t v);
    uint64_t Completed();
    VkFence SubmitFence(uint64_t value);
    void PollFences();
    void ResetFrame(Frame& f);
    void Transition(Image& im, VkImageLayout to);
    void BeginRender(Image* color, Image* depth);
    void EndRender(const char* why = "other");
    std::unordered_map<std::string, uint32_t> breaks_;  // why the big renderings ended (the frame rate hunt)
    bool RenderingBig() const;
    // Lean and the measures
    void FrameTimesBegin();
    void FrameTimesTake(Frame& f);
    void PassTime(bool begin, int kind);
    void PassEnded();
    void PerfReport();
    void FrameSpread();
    perf::Spread spread_[3];  // the frames since the last report: all of each, the renderer's own part, the game's
    uint32_t spread_late_ = 0, spread_told_ = 0;
    int pass_time_ = -1;  // the rendering being timed, in the frame's passes
    double cpu_mark_ = 0, cpu_eye_mark_ = 0;
    void FlushClear(Image& im);
    Image* fresh_[6] = {};  // small targets drawn since the last big rendering: made readable before the next (Lean 't')
    void ForgetFresh(const Image* im) {
        for (Image*& f : fresh_)
            if (f == im) f = nullptr;
    }
    void NoteDrawn(bool real_depth);
    // the big renderings of an eye in order, and which went on to want their depth last frame (Lean 'd')
    uint32_t big_no_ = 0;
    bool want_depth_[3][32] = {};
    bool pass_real_depth_ = false;
    // (Lean 'n') how many frames running each big rendering's depth was cleared whole by the game before anything used it
    uint8_t depth_idle_[3][32] = {};
    static constexpr uint8_t kDepthIdle = 60;
    bool dropping_ = false;  // the rendering under way doesn't store its depth
    uint32_t drops_ = 0;     // since the last report
    // a multisampled picture's renderings that were read after, last frame: they end in the copy (Lean 'e')
    bool want_copy_[3][2][32] = {};  // by eye (the scope 2), the depth's apart
    bool resolving_ = false, resolving_depth_ = false;
    bool resolve_spare_[2] = {};       // into the spare, the depth's 1
    uint32_t draw_no_ = 1;
    float scale_x_ = 1.0f;  // the view's targets across: scale_, or in the eye's shape (Lean 's')
    float ScaleAcross(float scale) const;
    // a left eye's draw kept for the right (Lean 'r'): the same mesh, constants, textures and pipeline, its own matrix
    struct Again {
        bool ok = false;
        uint64_t gen = 0;
        VkPipeline pipe = VK_NULL_HANDLE;
        float bias[2] = {};
        VkDescriptorSet set = VK_NULL_HANDLE;
        VkDeviceSize vc = 0, dc = 0;
        VkBuffer vb[16];
        VkDeviceSize vo[16];
        VkBuffer ib = VK_NULL_HANDLE;
        VkDeviceSize io = 0;
        uint32_t buffers = 0, index_count = 0, draw_count = 0;
        int32_t base = 0, lit = -1;  // lit: its constants kept (again_c_), an explosion's light on it
        bool index16 = false, has_rt = false, has_ds = false, kept_ds = false, pretransformed = false;
    };
    std::vector<Again> again_;
    std::vector<DrawConstants> again_c_;
    size_t again_at_ = 0;
    uint64_t upload_gen_ = 0;  // the upload ring started over: what was in it is gone
    void DrawFull(const State& s, uint32_t prim, uint32_t start, uint32_t count, const uint8_t* indices, Again* keep);
    bool DrawAgain(const State& s, const Again& r);
    void DrawState(const State& s, GuestExtent size, float W, float H);
    bool BlastLight(const State& s, GuestExtent size, const float* eye_m, const float* eye_m2, bool listed, DrawConstants& c);
    int seq_left_ = -1;  // one frame's renderings logged in order, 40 s in (the frame rate hunt)
    // without dynamic rendering: render passes that only load and store, and framebuffers per pair of views
    VkRenderPass Pass(VkFormat color, VkFormat depth, bool clear = false, uint32_t samples = 1);
    VkFramebuffer Framebuffer(VkFormat color_fmt, VkFormat depth_fmt, VkImageView color, VkImageView depth,
                              uint32_t w, uint32_t h, uint32_t samples = 1);
    void DropFramebuffers(VkImageView v);
    void SetViewport(float x, float y, float w, float h);
    void SetScissor(int32_t x0, int32_t y0, int32_t x1, int32_t y1);
    VkDescriptorSet Set(const VkImageView views[4], const VkSampler samplers[4]);
    void BindSet(VkDescriptorSet set, VkDeviceSize vc, VkDeviceSize dc);

    // shaders and pipelines
    VkShaderModule Module(const std::string& src, const char* entry, vkshader::Stage stage, uint64_t& hash);
    // both: drawn into both eyes' layers, layered: reading each its own of them
    VkPipeline FullScreenPipeline(const char* hlsl, const char* ps_entry, VkFormat color, VkFormat depth, bool over,
                                  uint32_t samples = 1, bool both = false, bool layered = false);
    VkPipeline EnsurePipeline(const PsoKey& k, VkShaderModule vs, VkShaderModule ps);
    VkPipeline MakePipeline(const PsoKey& k, VkShaderModule vs, VkShaderModule ps, VkRenderPass pass);
    VkRenderPass PassOf(const PsoKey& k);
    void WarmPipelines();
    float bias_[2] = {};  // the draw's depth bias: constant, slope
    // made ahead on a thread (WarmPipelines), taken as they're first drawn with
    std::mutex warm_mu_;
    std::unordered_map<uint64_t, VkPipeline> warm_;
    std::unordered_map<uint64_t, VkShaderModule> warm_modules_;
    std::vector<PsoKey> warm_keys_, used_keys_;  // the earlier runs' (read only once warming), this run's
    std::atomic<bool> saving_{false};
    VkSampler Sampler(const VkSamplerCreateInfo& ci);
    VkSampler StageSampler(const State& s, int i, const DrawTextures& stages, bool clamp);

    // targets
    Target* FindTarget(const Surface& s, bool depth);
    Target* EnsureTarget(const Surface& s, bool depth);
    void ReleaseTarget(std::unordered_map<uint64_t, Target>::iterator it);
    void UploadTarget(Target& t, const Surface& s);
    bool PixelImage(Image& im, const std::vector<uint8_t>& px, uint32_t pitch, uint32_t w, uint32_t h);
    void Blit(Image& dst, const VkRect2D& to, Image& src, const float uvrect[4], const BlitOptions& o);
    Image* Feedback(Target& t);
    // (Lean 'y') a full screen draw that mixes the eyes' picture with itself: the target and its copy trade places, and the
    // shader does the mixing, where it was copied whole, loaded and blended over
    uint32_t Trades(const State& s, const Assembled& a) const;
    bool trade_ = false, traded_ = false;
    uint32_t trades_ = 0;
    bool CopyImage(Image& to, const Image& of);
    // MSAA (ANTI-ALIASING on a pc): the samples in use, the setting they came from, the most this gpu has for the setting
    uint32_t msaa_ = 1, msaa_set_ = 1;
    static uint32_t MsaaWanted();
    uint32_t Samples(uint32_t want);
    // (Lean 'k') the samples the eyes' world is drawn with, over two pictures of their own that nothing else reads; and the
    // rendering under way's
    uint32_t world_ms_ = 1, rend_ms_ = 1, world_ms_n_ = 0;
    Image ms_color_, ms_depth_;
    bool WorldMs(const Image* color, const Image* depth) const;
    uint32_t RendSamples(const Image* color, const Image* depth) const;
    void SetMsaa();
    bool DepthFlat(Target& t);
    // what reads the target takes: itself, or a multisampled one's copy
    Image* Flat(Target& t) { return t.img.samples > 1 ? Feedback(t) : &t.img; }
    uint32_t resolves_ = 0;  // copies made since the last report
    // the screen-space lighting (kLightHlsl): the eye's world drawn, its matrices kept from a world draw (Keep) and
    // the pass run before the gun and the hud, or at the eye's end (PCVR)
    void LightKeep(const float* eye_m, const State& s, GuestExtent size, Target* rt, Target* ds);
    void LightPass(int e);
    void LightPasses() { LightPass(0), LightPass(1); }
    void LightGovern();
    bool LightOn() const;
    int light_level_ = 3;  // the governor's quality, 0 off to 3 full
    bool light_timed_ = false;  // the renderings now are the lighting's (PassTime's kind 4)
    double gov_gpu_ = 0, gov_light_ = 0;  // the gpu's time since the governor last looked, and the lighting's in it
    uint32_t gov_n_ = 0;
    float light_fade_ = 0;  // 0..1: in once play has settled
    uint64_t light_frame_ = 1, light_done_[2] = {0, 0};  // presents, and the one each eye was last lit in
    Image light_half_[2];  // the half-resolution factor, an eye each
    Image light_ms_[2];    // MSAA: the eye's colour, every sample, for the pass to read as it writes over it
    // an eye each: the renderer draws the eyes interleaved, in batches (user 2026-12-17: a pass at each change of
    // eye ran after the world's first draw: the flicker)
    bool light_pending_[2] = {false, false};
    Target* light_rt_[2] = {};
    Target* light_ds_[2] = {};
    float light_inv_[2][16], light_fwd_[2][16], light_v_[2][16], light_vp_[2][4];
    bool DepthCopy(const State& s);
    bool Shrink(Image& src, uint32_t w, uint32_t h, Image& down, uint32_t taps = 1);
    Image* CopySource(Target& t, Image& down);
    bool ReadBack(Image& im, uint32_t w, uint32_t h, std::vector<uint8_t>& out, uint32_t layer = 0);

    // draws
    void EnsureVertexShader(const State& s, const Assembled& a, DrawShaders& sh);
    void EnsurePixelShader(const PixelKey& pk, DrawShaders& sh, uint32_t cover, bool untested, uint32_t layered, uint32_t trades = 0);
    // the draw's targets have both eyes
    bool DrawnBoth() const { return draw_rt_ ? draw_rt_->img.both : draw_ds_ && draw_ds_->img.both; }
    // a draw's eye matrix (both eyes' in their one pass) and its clip or bend
    void PushEye(const float* m, const float* m2, const float* clip);
    bool BindStageTextures(const State& s, DrawTextures& stages);
    VkImageView BindTexture(const State& s, int stage, DrawTextures& stages);
    bool GlowComposite(const State& s, const DrawTextures& stages) const;
    VkImageView BindTargetTexture(const State& s, int stage, const TextureDesc& d, Target& t, bool box,
                                  DrawTextures& stages);
    VkImageView BindGuestTexture(const State& s, int stage, const TextureDesc& d, const FormatInfo& fi,
                                 DrawTextures& stages);
    bool CreateTexture(Tex& tx, const TextureDesc& d, const FormatInfo& fi, uint64_t key);
    void UploadTexture(Tex& tx, const TextureDesc& d, const FormatInfo& fi, const uint8_t* p, const uint32_t* colours);
    void BuildPipelineKey(const State& s, const Assembled& a, const DrawShaders& sh, PsoKey& k);
    void KeyDepthStencil(const State& s, const Assembled& a, PsoKey& k);
    void ClearTarget(Target& t, Image* pair, const State& s, uint32_t count, const uint8_t* rects, uint32_t flags, uint32_t color,
                     float z, uint32_t stencil);

    // present
    bool AcquireImage(uint32_t& index);
    void DrawFrame(Target* t, uint32_t index);
    // the interrogation room in the eyes while the game is in its menus, films or loading (room_draw.inc)
    struct RoomGpu;
    RoomGpu* room_ = nullptr;
    bool RoomLoad();
    bool RoomPipelines(VkFormat color);
    bool RoomPipeline(VkFormat color);
    bool DrawRoom(uint32_t index, int eye);
    void RoomCapture(Target* t);
    // the shooting range's objects in the world (range_draw.inc)
    struct RangeGpu;
    RangeGpu* range_ = nullptr;
    uint32_t range_draws_ = 0;
    bool RangeLoad(VkFormat color, uint32_t samples, bool both);
    void RangeSolid(const float* eye_m, const float* eye_m2, const State& s, GuestExtent size, Target* rt, Target* ds);
    void RangeGlass(Target* rt, Target* ds);
    void RangeEmit(int group);
    void RenderUi();
    void BuildUi();
    uint64_t UiHash() const;
    bool ui_built_ = false;     // this frame's imgui is laid out already (the card's, to see whether it changed)
    uint64_t card_hash_ = 0;    // what the screen's swapchain last held of the card, 0 something else
    uint32_t card_age_ = 0, cards_ = 0;
    void UploadGammaRamp();
    void UploadSkin();
    void UploadIcons();
    void ReleaseOldTextures();
    void ApplySettings();
    void SavePipelineCache();

    bool xr_ = false;  // blackquest: drawing for the headset through openxr, not to an android window
    // stereo: each eye its own render targets, the other eye's waiting in other_targets_ until BeginEye swaps them
    bool stereo_ = false;
    int eye_ = 0;
    // both eyes in one pass (Lean 'b'): this gpu can, and the draws now are both's (not the scope's). eye_ is then 0, and
    // what differs by eye goes to the shaders twice, for their view (SV_ViewID) to pick
    bool both_ok_ = false, both_ = false;
    bool final_whole_ = false;  // (dev_finalshot)
  public:
  private:
    std::unordered_map<uint64_t, Target> other_targets_;
    // the scope's view (stereo::kScopeEye): its targets, or the right eye's while it replays; its last picture
    std::unordered_map<uint64_t, Target> scope_targets_;
    Image scope_img_;
    Image scope_skin_;  // the game's sniper skin for the lens (VrScopeSkin), made once
    int scope_skin_tries_ = 0;
    int64_t scope_skin_next_ = 0;
    uint64_t scope_frame_ = 0;  // presents_ when it was kept
    void KeepScope(Target& t);
    // a few seconds' draws, logged: all, world ones, world ones left unmoved; the last world draw's matrices
    uint32_t stat_draws_ = 0, stat_world_ = 0, stat_unmoved_ = 0;
    uint32_t stat_effect_ = 0, stat_gun_ = 0, stat_hud_ = 0, stat_flat_z_ = 0;
    // per eye's replay: the world lists' projection, which effects drawn outside the lists share
    float scene_proj_[2][16] = {};
    bool scene_proj_ok_[2] = {};
    bool last_theater_ = true;  // the last present went to the theater screen: no hud plane
    uint32_t frame_world_ = 0;
    bool pause_ = false;  // this frame is the pause menu alone: the world and the gun not drawn, on the theater screen
    std::set<std::array<uint32_t, 3>> dev_kinds_;  // dev_drawdiff: this frame's world draws' kinds  // world draws since the last present: none puts the frame on the theater screen
    bool panel_ = false;        // DrawFrame is drawing the settings panel's quad: cleared transparent
    float stat_proj_[16] = {};
    VkInstance instance_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    uint32_t surface_epoch_ = 0;
    VkPhysicalDevice pd_ = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties props_{};
    VkPhysicalDeviceFeatures feats_{};
    uint32_t api_ = VK_API_VERSION_1_1;
    uint32_t qfam_ = 0;
    VkDevice dev_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    std::vector<const char*> dev_exts_;
    bool bc_ = false;
    // phase 8, the HD pack's images by hash: resident ones, the bytes they hold, this frame's uploads
    struct HdImage {
        Image img;
        uint64_t used = 0;
        size_t bytes = 0;
    };
    std::unordered_map<uint64_t, HdImage> hd_;
    size_t hd_bytes_ = 0;
    uint64_t hd_frame_ = 0;
    size_t hd_frame_bytes_ = 0;
    const Image* HdFor(uint64_t hash);
    VkFormat depth_fmt_ = VK_FORMAT_D24_UNORM_S8_UINT;
    bool depth_linear_ = false;
    bool r32f_linear_ = false;
    Allocator alloc_;
    PFN_vkCmdBeginRenderingKHR begin_rendering_ = nullptr;
    PFN_vkCmdEndRenderingKHR end_rendering_ = nullptr;
    PFN_vkCmdSetFragmentShadingRateKHR shading_rate_ = nullptr;  // (Lean 'p'; none: every pixel its own)
    void Coarse(uint32_t rate, bool world);
    // (Lean 'f') the shading rate by place in the view: a picture of a texel for each fovea_tile_ pixels, a layer an eye
    bool fovea_ok_ = false, fovea_layers_ = false, fovea_max_ = false;
    VkExtent2D fovea_tile_{};
    Image fovea_;
    Image fovea_kept_[5];  // the last resolutions'
    size_t fovea_at_ = 0;
    VkImageView FoveaMap(uint32_t w, uint32_t h);
    uint32_t coarse_ = 0, dust_ = 0;  // draws since the last report (dust_: effects by 2x1)
    PFN_vkWaitSemaphoresKHR wait_semaphores_ = nullptr;
    PFN_vkGetSemaphoreCounterValueKHR counter_value_ = nullptr;
    bool dynamic_ = true;  // dynamic rendering; Vulkan 1.1 drivers (older Adrenos) only have render passes
    bool timeline_ok_ = true;  // without it a fence per submit stands in for the timeline's values
    struct Pending {
        uint64_t value;
        VkFence fence;
    };
    std::mutex fence_lock_;  // the game thread waits on frames too
    std::vector<Pending> pending_;
    std::vector<VkFence> spare_fences_;
    uint64_t fenced_ = 0;  // the highest value whose fence signalled
    std::unordered_map<uint64_t, VkRenderPass> passes_;
    struct Fb {
        VkImageView color, depth;
        VkFramebuffer fb;
    };
    std::unordered_map<uint64_t, Fb> framebuffers_;

    VkSwapchainKHR swap_ = VK_NULL_HANDLE;
    VkFormat swap_fmt_ = VK_FORMAT_B8G8R8A8_UNORM;
    VkExtent2D swap_extent_{};
    std::vector<VkImage> swap_images_;
    std::vector<VkImageView> swap_views_;
    std::vector<VkSemaphore> swap_done_;
    bool vsync_ = true;
    bool swap_stale_ = false;
    bool surface_lost_ = false;  // the driver said the window is gone: the surface is made again too
    uint32_t surface_failures_ = 0;  // presents in a row without a surface, for the log
    uint32_t present_index_ = 0;  // the image the frame's submit signals the present of

    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipelineCache cache_ = VK_NULL_HANDLE;
    size_t cache_saved_ = 0;  // how many of used_keys_ the files have
    VkSemaphore timeline_ = VK_NULL_HANDLE;
    std::atomic<uint64_t> value_{0};
    Frame frames_[kFrames];
    uint64_t frame_ = 0;

    // the rendering under way: its attachments
    bool rendering_ = false;
    Image* rend_color_ = nullptr;
    Image* rend_depth_ = nullptr;

    std::unordered_map<uint64_t, VkShaderModule> modules_;
    std::unordered_map<uint64_t, uint64_t> shader_src_;
    std::unordered_map<uint64_t, VkPipeline> pipelines_;
    std::unordered_map<uint64_t, VkSampler> samplers_;
    std::unordered_map<uint64_t, Target> targets_;
    std::unordered_map<uint64_t, Tex> textures_;
    Image lut_;
    Image dummy_[3];  // 2D, 3D, cube
    VkSampler linear_ = VK_NULL_HANDLE, point_ = VK_NULL_HANDLE;
    VkDescriptorPool ui_pool_ = VK_NULL_HANDLE;
    bool ui_ = false;
    uint8_t ramp_[768] = {};
    bool ramp_dirty_ = false;
    Image skin_;  // the touch controls' button skins (touch.cpp), made once
    bool skin_tried_ = false;
    Image icon_[2];  // the body's icons (vr_icons.cpp: app assets vr/ammo.png, vr/grenade.png), made once
    bool icons_tried_ = false;
    bool gamma_ = false;
    Target* draw_rt_ = nullptr;
    Target* draw_ds_ = nullptr;
    uint32_t guest_w_ = 640, guest_h_ = 480;
    float scale_ = 1.0f;
    Assembled asm_;
    // the draws neither eye sees (cull.h; Lean 'u')
    cull::Boxes boxes_;
    // and the ones hidden behind nearer ones (Lean 'h'; both eyes in one pass alone)
    struct {
        struct Slot { Buffer buf; uint64_t fence = 0; cull::Depths of; } slot[4];
        Image img;
        cull::View now;            // this frame's camera, by the world's last draw
        cull::Mat back;            // its clip place -> the world
        float had[16 * 5 + 8] = {};   // what they were made from
        double moved[2], turned[2];  // since the depth in use
        uint64_t moved_of = 0;
        cull::Depths* use = nullptr;
        uint64_t looked = 0, frame = 0, gen = 1;
        uint32_t cams = 0;           // cameras this frame
        Image* from = nullptr;      // the world's depth, its rendering just ended
        bool world = false, busy = false, rest = false, bad = false;
        VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;  // by compute
        VkPipelineLayout layout = VK_NULL_HANDLE;
        VkDescriptorPool pool = VK_NULL_HANDLE;
        VkDescriptorSet set[4] = {};
        VkPipeline pipe = VK_NULL_HANDLE;
        uint32_t n = 0, tested = 0, proven = 0, unproven = 0, could = 0, age = 0, uses = 0;
        // dev_hidecheck: a frame's left out, looked at again in that very frame's depth
        struct Out { double world[4][4]; cull::Box box; };
        struct { uint64_t frame = 0; std::vector<Out> out; } kept[8];
    } hide_;
    bool Hidden(const State& s, GuestExtent size, const float (*eyes)[16], cull::Mapped& m, const cull::Box& box);
    void HideTake();
    bool HidePipe(const std::string& hlsl);
    void HideLook();
    std::unordered_map<uint64_t, std::pair<cull::Program, cull::Maps>> cull_progs_;
    bool cull_rest_ = false;  // dev_cullswing: off every other report, to compare
    double cull_ms_ = 0;  // dev_culltime: what finding them takes
    cull::Kept<uint64_t, 8192> cull_bound_;  // a draw left out: the frame its textures and pipeline were last seen to
    uint32_t cull_n_[8] = {};    // since the last report: world draws, left out, KB not copied, not understood: fixed, program, box, shape; checked wrong
    VkQueryPool cull_q_[4] = {};  // dev_cullcheck: they're drawn after all, their pixels counted
    uint32_t cull_qn_[4] = {}, cull_qi_ = 0;
    bool cull_all_ = false;
    std::vector<std::pair<uint32_t, uint8_t>> cull_ix_[4];
    bool OutOfSight(const State& s, const Assembled& a, const DrawShaders& sh, bool& settle);
    void CullFrame();
    struct EyeKept { bool ok = false, got = false; xr::EyeView ev; float lift, slot[3], proj[16], out[16]; decltype(State::viewport) vp; GuestExtent size; } eye_kept_[2];
    bool WorldEye(const State& s, GuestExtent size, int eye, float* out);
    std::unordered_map<uint32_t, Late> late_;
    std::mutex late_lock_;
    std::atomic<uint64_t> presents_seen_{0};
    std::atomic<uint64_t> present_value_[kFrames + 1] = {};
    uint64_t presents_ = 0;
    double fps_ = 0;
    std::chrono::steady_clock::time_point fps_t_ = std::chrono::steady_clock::now();
    uint64_t fps_n_ = 0;
};

#define VK_CHECK(x)                                                    \
    do {                                                               \
        VkResult _r = (x);                                             \
        if (_r != VK_SUCCESS) {                                        \
            LOGE("vulkan: %s failed (%d)", #x, int(_r));               \
            return false;                                              \
        }                                                              \
    } while (0)

// ---- Init

bool VulkanBackend::Init(uint32_t width, uint32_t height) {
    gpu::g_shader_hooks = &g_vr_hooks;  // the hud's brightness (before any shader is made)
    guest_w_ = width;
    guest_h_ = height;
    vkshader::Init(app::ExeDir() / "shadercache");
    xr_ = xr::Init();
    if (!CreateInstance() || !CreateSurface() || !PickDevice() || !CreateDevice()) return false;
    if (xr_ && !xr::CreateSession(instance_, pd_, dev_, qfam_)) return false;
    stereo_ = xr_ && xr::Stereo();
    both_ = both_ok_ && stereo_;
    alloc_.Init(pd_, dev_);
    if (!CreateLayouts() || !CreateFrames() || !CreateSwapchain() || !CreateFixedImages()) return false;
    Begin();
    ui_ = InitUi();
    scale_ = app::RenderScale(guest_h_);
    scale_x_ = ScaleAcross(scale_);
    SetMsaa();
    LOGR("vulkan: dynamic rendering %d, timeline %d, gpu times %d", int(dynamic_), int(timeline_ok_), int(frames_[0].times != VK_NULL_HANDLE));
    FrameTimesBegin();
    LOGI("vulkan: %ux%u guest, %ux%u screen, render scale %.3f", width, height, swap_extent_.width,
         swap_extent_.height, scale_);
    return true;
}

bool VulkanBackend::CreateInstance() {
    uint32_t n = 0;
    // the headset needs no window surface: the runtime adds the instance extensions it wants itself
    const char* const* sdl = xr_ ? nullptr : SDL_Vulkan_GetInstanceExtensions(&n);
    std::vector<const char*> exts(sdl, sdl + n);
    uint32_t loader = VK_API_VERSION_1_1;
    vkEnumerateInstanceVersion(&loader);
    VkApplicationInfo ai{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    ai.pApplicationName = app::kGame.log;
    ai.pEngineName = "XboxXBE-Recomp";
    ai.apiVersion = std::min<uint32_t>(loader, VK_API_VERSION_1_3);
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &ai;
    ci.enabledExtensionCount = uint32_t(exts.size());
    ci.ppEnabledExtensionNames = exts.data();
    if (xr_) return xr::CreateVkInstance(ci, instance_);
    VK_CHECK(vkCreateInstance(&ci, nullptr, &instance_));
    return true;
}

// the epoch is taken only once the surface is made: until then each present tries again
bool VulkanBackend::CreateSurface() {
    if (xr_) return true;
    uint32_t epoch = host::SurfaceEpoch();
    // Android has not handed the window back yet (resuming, or a surface change): wait for it without asking SDL,
    // which only fails, and log the outage once, not every present
#ifdef __ANDROID__
    SDL_PropertiesID props = SDL_GetWindowProperties(host::Window());
    if (!SDL_GetPointerProperty(props, SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr)) {
        if (surface_failures_++ == 0) LOGI("vulkan: waiting for Android's window");
        return false;
    }
#endif
    if (!SDL_Vulkan_CreateSurface(host::Window(), instance_, nullptr, &surface_)) {
        surface_ = VK_NULL_HANDLE;
        if (surface_failures_++ == 0) LOGE("vulkan: no surface: %s", SDL_GetError());
        return false;
    }
    if (surface_failures_) LOGI("vulkan: surface made after %u tries", surface_failures_ + 1);
    surface_failures_ = 0;
    surface_epoch_ = epoch;
    surface_lost_ = false;
    return true;
}

bool HasExtension(const std::vector<VkExtensionProperties>& list, const char* name) {
    return std::any_of(list.begin(), list.end(), [&](const VkExtensionProperties& e) { return !std::strcmp(e.extensionName, name); });
}

bool VulkanBackend::PickDevice() {
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(instance_, &n, nullptr);
    std::vector<VkPhysicalDevice> pds(n);
    vkEnumeratePhysicalDevices(instance_, &n, pds.data());
    // the headset's runtime says which GPU it composites with
    if (xr_) {
        VkPhysicalDevice want = VK_NULL_HANDLE;
        if (!xr::PhysicalDevice(instance_, want)) return false;
        pds = {want};
    }
    // rejections are reported, not warned: release logs drop warnings and these are what a bug report needs
    if (pds.empty()) LOGE("vulkan: the driver lists no GPU");
    for (VkPhysicalDevice pd : pds) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(pd, &p);
        LOGR("GPU: %s, Vulkan %u.%u.%u, driver %08X", p.deviceName, VK_API_VERSION_MAJOR(p.apiVersion),
             VK_API_VERSION_MINOR(p.apiVersion), VK_API_VERSION_PATCH(p.apiVersion), p.driverVersion);
        // (a gpu inside the headset, the Steam Frame's: the lighting starts at its cheapest and climbs if there's room)
        if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) light_level_ = 1;
        if (p.apiVersion < VK_API_VERSION_1_1) {
            LOGE("vulkan: %s is below Vulkan 1.1", p.deviceName);
            continue;
        }
        uint32_t en = 0;
        vkEnumerateDeviceExtensionProperties(pd, nullptr, &en, nullptr);
        std::vector<VkExtensionProperties> ext(en);
        vkEnumerateDeviceExtensionProperties(pd, nullptr, &en, ext.data());
        uint32_t api = std::min<uint32_t>(p.apiVersion, VK_API_VERSION_1_3);
        bool swapchain = HasExtension(ext, VK_KHR_SWAPCHAIN_EXTENSION_NAME);
        bool dynamic = api >= VK_API_VERSION_1_3 || HasExtension(ext, VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME);
        if (!swapchain && !xr_) {
            LOGE("vulkan: %s lacks swapchain", p.deviceName);
            continue;
        }
        uint32_t qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qs(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, qs.data());
        for (uint32_t q = 0; q < qn; q++) {
            VkBool32 present = xr_ ? VK_TRUE : VK_FALSE;  // the runtime presents, from any graphics queue
            if (!xr_) vkGetPhysicalDeviceSurfaceSupportKHR(pd, q, surface_, &present);
            if (!(qs[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !present) continue;
            pd_ = pd;
            props_ = p;
            api_ = api;
            qfam_ = q;
            dev_exts_.clear();
            if (!xr_) dev_exts_.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
            auto want = [&](const char* name) {
                if (HasExtension(ext, name)) dev_exts_.push_back(name);
            };
            if (api < VK_API_VERSION_1_3) {
                want(VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME);
                want(VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME);
                want(VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME);
            }
            if (api >= VK_API_VERSION_1_2 && (Lean('p') || Lean('f'))) want(VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME);
            // (dev_renderpass: the older drivers' way, to test here)
            dynamic_ = dynamic && !std::filesystem::exists(app::ExeDir() / "dev_renderpass");
            // the 1.1 drivers' timeline extension lost the device on the first submit (Mali-G76): fences there
            timeline_ok_ = api >= VK_API_VERSION_1_2;
            if (!dynamic_) LOGR("vulkan: no dynamic rendering, using render passes");
            if (!timeline_ok_) LOGR("vulkan: Vulkan 1.1, using fences for timeline semaphores");
            return true;
        }
        LOGE("vulkan: %s has no graphics queue that can present", p.deviceName);
    }
    LOGE("vulkan: no GPU with Vulkan 1.1 that can present");
    return false;
}

bool VulkanBackend::CreateDevice() {
    VkPhysicalDeviceTimelineSemaphoreFeaturesKHR ts{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES_KHR};
    VkPhysicalDeviceDynamicRenderingFeaturesKHR dr{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR};
    VkPhysicalDeviceMultiviewFeatures mv{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES};
    both_ok_ = xr_ && dynamic_ && Lean('b');
    VkPhysicalDeviceFragmentShadingRateFeaturesKHR fr{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR};
    bool rate = std::any_of(dev_exts_.begin(), dev_exts_.end(),
                            [](const char* e) { return !std::strcmp(e, VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME); });
    // the chain holds only what is used: a 1.1 driver may not know the rest
    const bool rate_known = rate;
    auto chain = [&]() -> void* {
        mv.pNext = nullptr;
        ts.pNext = both_ok_ ? &mv : nullptr;
        dr.pNext = timeline_ok_ ? (void*)&ts : ts.pNext;
        return dynamic_ ? (void*)&dr : timeline_ok_ ? (void*)&ts : nullptr;
    };
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, chain()};
    if (rate_known) fr.pNext = f2.pNext, f2.pNext = &fr;
    vkGetPhysicalDeviceFeatures2(pd_, &f2);
    rate = rate_known && fr.pipelineFragmentShadingRate;
    if (Lean('p')) LOGR("vulkan: smoke and fire shaded by 2x2 pixels: %s", rate ? "on" : "not here");
    if (rate_known) {
        VkPhysicalDeviceFragmentShadingRatePropertiesKHR rp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_PROPERTIES_KHR};
        VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &rp};
        vkGetPhysicalDeviceProperties2(pd_, &p2);
        LOGR("vulkan: shading rates: by draw %d, by place %d; a texel for %ux%u to %ux%u pixels, layers %d, combined %d, with a sample "
             "mask %d, the shader's %d, to %u samples", int(fr.pipelineFragmentShadingRate), int(fr.attachmentFragmentShadingRate),
             rp.minFragmentShadingRateAttachmentTexelSize.width, rp.minFragmentShadingRateAttachmentTexelSize.height,
             rp.maxFragmentShadingRateAttachmentTexelSize.width, rp.maxFragmentShadingRateAttachmentTexelSize.height,
             int(rp.layeredShadingRateAttachments), int(rp.fragmentShadingRateNonTrivialCombinerOps),
             int(rp.fragmentShadingRateWithSampleMask), int(rp.fragmentShadingRateWithShaderSampleMask), uint32_t(rp.maxFragmentShadingRateRasterizationSamples));
        fovea_ok_ = Lean('f') && rate && fr.attachmentFragmentShadingRate && both_ok_ && dynamic_ && dr.dynamicRendering;
        fovea_layers_ = rp.layeredShadingRateAttachments, fovea_max_ = rp.fragmentShadingRateNonTrivialCombinerOps;
        const VkExtent2D lo = rp.minFragmentShadingRateAttachmentTexelSize, hi = rp.maxFragmentShadingRateAttachmentTexelSize;
        fovea_tile_ = {std::clamp(16u, lo.width, std::max(lo.width, hi.width)), std::clamp(16u, lo.height, std::max(lo.height, hi.height))};
    }
    if (Lean('f')) LOGR("vulkan: coarser shading toward the edge of the view: %s", fovea_ok_ ? "on" : "not here");
    if (timeline_ok_ && !ts.timelineSemaphore) {
        LOGR("vulkan: timeline semaphores not supported, using fences");
        timeline_ok_ = false;
    }
    if (dynamic_ && !dr.dynamicRendering) {
        LOGR("vulkan: dynamic rendering listed but not supported, using render passes");
        dynamic_ = false;
    }
    if (both_ok_) {
        // (the push constants are two eyes' matrices: 144 bytes, the range's 176, where 128 is all a driver must have)
        both_ok_ = dynamic_ && mv.multiview && props_.limits.maxPushConstantsSize >= 176;
        LOGR("vulkan: both eyes in one pass: %s (multiview %d, %u bytes of push constants)", both_ok_ ? "on" : "not here",
             int(mv.multiview), props_.limits.maxPushConstantsSize);
    }
    feats_ = {};
    feats_.samplerAnisotropy = f2.features.samplerAnisotropy;
    feats_.fillModeNonSolid = f2.features.fillModeNonSolid;
    feats_.textureCompressionBC = f2.features.textureCompressionBC;
    feats_.textureCompressionASTC_LDR = f2.features.textureCompressionASTC_LDR;  // (the HD pack's, phase 8)
    feats_.sampleRateShading = f2.features.sampleRateShading;    // (the lighting with MSAA)
    feats_.shaderClipDistance = f2.features.shaderClipDistance;  // the gun list's arms split (EyeHlsl)
    bc_ = feats_.textureCompressionBC;
    LOGR("vulkan: BC %d, ASTC LDR %d", int(bc_), int(feats_.textureCompressionASTC_LDR));
    VkPhysicalDeviceFeatures2 on{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, chain()};
    on.features = feats_;
    mv = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES};
    on.pNext = chain();
    mv.multiview = VK_TRUE;
    dr.dynamicRendering = VK_TRUE;
    ts.timelineSemaphore = VK_TRUE;
    fr = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR};
    fr.pipelineFragmentShadingRate = VK_TRUE;
    fr.attachmentFragmentShadingRate = fovea_ok_;
    if (rate) fr.pNext = on.pNext, on.pNext = &fr;
    float prio = 1;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = qfam_;
    qi.queueCount = 1;
    qi.pQueuePriorities = &prio;
    VkDeviceCreateInfo ci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &on};
    ci.queueCreateInfoCount = 1;
    ci.pQueueCreateInfos = &qi;
    ci.enabledExtensionCount = uint32_t(dev_exts_.size());
    ci.ppEnabledExtensionNames = dev_exts_.data();
    if (xr_) {
        if (!xr::CreateVkDevice(pd_, ci, dev_)) return false;
    } else {
        VK_CHECK(vkCreateDevice(pd_, &ci, nullptr, &dev_));
    }
    vkGetDeviceQueue(dev_, qfam_, 0, &queue_);
    bool core13 = api_ >= VK_API_VERSION_1_3, core12 = api_ >= VK_API_VERSION_1_2;
    begin_rendering_ = reinterpret_cast<PFN_vkCmdBeginRenderingKHR>(
        vkGetDeviceProcAddr(dev_, core13 ? "vkCmdBeginRendering" : "vkCmdBeginRenderingKHR"));
    end_rendering_ = reinterpret_cast<PFN_vkCmdEndRenderingKHR>(
        vkGetDeviceProcAddr(dev_, core13 ? "vkCmdEndRendering" : "vkCmdEndRenderingKHR"));
    wait_semaphores_ = reinterpret_cast<PFN_vkWaitSemaphoresKHR>(
        vkGetDeviceProcAddr(dev_, core12 ? "vkWaitSemaphores" : "vkWaitSemaphoresKHR"));
    counter_value_ = reinterpret_cast<PFN_vkGetSemaphoreCounterValueKHR>(
        vkGetDeviceProcAddr(dev_, core12 ? "vkGetSemaphoreCounterValue" : "vkGetSemaphoreCounterValueKHR"));
    if (rate)
        shading_rate_ = reinterpret_cast<PFN_vkCmdSetFragmentShadingRateKHR>(vkGetDeviceProcAddr(dev_, "vkCmdSetFragmentShadingRateKHR"));
    if ((dynamic_ && (!begin_rendering_ || !end_rendering_)) || (timeline_ok_ && (!wait_semaphores_ || !counter_value_))) {
        LOGE("vulkan: device functions missing");
        return false;
    }
    // the depth buffer: 24 bit with stencil as on the console where the GPU has it
    auto usable = [&](VkFormat f) {
        VkFormatProperties fp;
        vkGetPhysicalDeviceFormatProperties(pd_, f, &fp);
        VkFormatFeatureFlags need = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        return (fp.optimalTilingFeatures & need) == need;
    };
    depth_fmt_ = usable(VK_FORMAT_D24_UNORM_S8_UINT) ? VK_FORMAT_D24_UNORM_S8_UINT : VK_FORMAT_D32_SFLOAT_S8_UINT;
    VkFormatProperties fp;
    vkGetPhysicalDeviceFormatProperties(pd_, depth_fmt_, &fp);
    depth_linear_ = fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    vkGetPhysicalDeviceFormatProperties(pd_, VK_FORMAT_R32_SFLOAT, &fp);
    r32f_linear_ = fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    LOGI("vulkan: depth %s, BC textures %s", depth_fmt_ == VK_FORMAT_D24_UNORM_S8_UINT ? "D24S8" : "D32S8",
         bc_ ? "on the GPU" : "decoded on the CPU");
    return true;
}

bool VulkanBackend::CreateSwapchain() {
    if (xr_) {
        // the virtual screen's images stand in for the window's: DrawFrame draws the game's frame into them
        swap_fmt_ = xr::ScreenViewFormat();
        swap_extent_ = xr::ScreenExtent();
        swap_images_ = xr::ScreenImages();
        for (VkImage im : swap_images_) {
            VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            vi.image = im;
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = swap_fmt_;
            vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            VkImageView v = VK_NULL_HANDLE;
            VK_CHECK(vkCreateImageView(dev_, &vi, nullptr, &v));
            swap_views_.push_back(v);
        }
        return !swap_images_.empty();
    }
    if (!surface_) return false;
    VkSurfaceCapabilitiesKHR caps;
    VkResult cr = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(pd_, surface_, &caps);
    if (cr != VK_SUCCESS) {
        if (cr == VK_ERROR_SURFACE_LOST_KHR) surface_lost_ = true;
        LOGE("vulkan: surface capabilities failed (%d)", int(cr));
        return false;
    }
    uint32_t n = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(pd_, surface_, &n, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(n);
    vkGetPhysicalDeviceSurfaceFormatsKHR(pd_, surface_, &n, formats.data());
    if (formats.empty()) return false;
    VkSurfaceFormatKHR chosen = formats[0];
    for (const auto& f : formats)
        if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
            f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = f;
            break;
        }
    // the window's own size, landscape; Android's compositor turns the picture with the screen
    int w, h;
    host::WindowPixels(w, h);
    if (w <= 0 || h <= 0) {
        w = int(caps.currentExtent.width);
        h = int(caps.currentExtent.height);
    }
    if (w <= 0 || h <= 0) return false;
    vsync_ = app::Get().vsync;
    uint32_t pn = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(pd_, surface_, &pn, nullptr);
    std::vector<VkPresentModeKHR> modes(pn);
    vkGetPhysicalDeviceSurfacePresentModesKHR(pd_, surface_, &pn, modes.data());
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    if (!vsync_) {
        for (VkPresentModeKHR m : {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR})
            if (std::find(modes.begin(), modes.end(), m) != modes.end()) {
                mode = m;
                break;
            }
    }
    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = surface_;
    ci.minImageCount = std::max(caps.minImageCount, 3u);
    if (caps.maxImageCount) ci.minImageCount = std::min(ci.minImageCount, caps.maxImageCount);
    ci.imageFormat = chosen.format;
    ci.imageColorSpace = chosen.colorSpace;
    ci.imageExtent = {uint32_t(w), uint32_t(h)};
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
                          ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
                          : caps.currentTransform;
    ci.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
                            ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                            : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    ci.presentMode = mode;
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = swap_;
    // retiring the old chain gives its images back to the window: the GPU must be done drawing them
    if (swap_) vkQueueWaitIdle(queue_);
    VkSwapchainKHR fresh = VK_NULL_HANDLE;
    VkResult sr = vkCreateSwapchainKHR(dev_, &ci, nullptr, &fresh);
    if (sr != VK_SUCCESS) {
        if (sr == VK_ERROR_SURFACE_LOST_KHR || sr == VK_ERROR_NATIVE_WINDOW_IN_USE_KHR) surface_lost_ = true;
        LOGE("vulkan: swap chain %dx%d failed (%d)", w, h, int(sr));
        return false;
    }
    DestroySwapchain();
    swap_ = fresh;
    swap_fmt_ = chosen.format;
    swap_extent_ = ci.imageExtent;
    uint32_t count = 0;
    vkGetSwapchainImagesKHR(dev_, swap_, &count, nullptr);
    swap_images_.resize(count);
    vkGetSwapchainImagesKHR(dev_, swap_, &count, swap_images_.data());
    for (VkImage im : swap_images_) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = im;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = swap_fmt_;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageView v = VK_NULL_HANDLE;
        vkCreateImageView(dev_, &vi, nullptr, &v);
        swap_views_.push_back(v);
        VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkSemaphore s = VK_NULL_HANDLE;
        vkCreateSemaphore(dev_, &si, nullptr, &s);
        swap_done_.push_back(s);
    }
    swap_stale_ = false;
    LOGI("vulkan: swap chain %ux%u, %u images, %s", w, h, count, vsync_ ? "vsync" : "no vsync");
    return true;
}

// the old chain's views and semaphores; the chain itself when it is not being replaced
void VulkanBackend::DestroySwapchain() {
    if (!swap_) return;
    vkQueueWaitIdle(queue_);
    for (VkImageView v : swap_views_) {
        DropFramebuffers(v);
        vkDestroyImageView(dev_, v, nullptr);
    }
    for (VkSemaphore s : swap_done_) vkDestroySemaphore(dev_, s, nullptr);
    swap_views_.clear();
    swap_done_.clear();
    swap_images_.clear();
    vkDestroySwapchainKHR(dev_, swap_, nullptr);
    swap_ = VK_NULL_HANDLE;
}

bool VulkanBackend::CreateLayouts() {
    VkDescriptorSetLayoutBinding b[vkshader::kBindings] = {};
    for (uint32_t i = 0; i < vkshader::kBindings; i++) {
        b[i].binding = i;
        b[i].descriptorCount = 1;
        b[i].descriptorType = i < 2 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
                              : i < vkshader::kBindingSamplers ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
                                                               : VK_DESCRIPTOR_TYPE_SAMPLER;
        b[i].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = vkshader::kBindings;
    li.pBindings = b;
    VK_CHECK(vkCreateDescriptorSetLayout(dev_, &li, nullptr, &set_layout_));
    VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pi.setLayoutCount = 1;
    pi.pSetLayouts = &set_layout_;
    // the eye matrix every draw pushes (EyeHlsl)
    VkPushConstantRange eye{VK_SHADER_STAGE_VERTEX_BIT, 0, both_ok_ ? 144u : 80u};  // and the clip plane
    pi.pushConstantRangeCount = 1;
    pi.pPushConstantRanges = &eye;
    VK_CHECK(vkCreatePipelineLayout(dev_, &pi, nullptr, &layout_));
    // pipelines from earlier runs: building them is what stutters on a phone
    std::vector<char> blob;
    std::ifstream f(app::ExeDir() / "shadercache" / "pipelines.bin", std::ios::binary);
    if (f) blob.assign(std::istreambuf_iterator<char>(f), {});
    VkPipelineCacheCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    ci.initialDataSize = blob.size();
    ci.pInitialData = blob.data();
    if (vkCreatePipelineCache(dev_, &ci, nullptr, &cache_) != VK_SUCCESS) {
        ci.initialDataSize = 0;
        VK_CHECK(vkCreatePipelineCache(dev_, &ci, nullptr, &cache_));
    }
    WarmPipelines();
    return true;
}

bool VulkanBackend::CreateFrames() {
    VkSemaphoreTypeCreateInfoKHR ti{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO_KHR};
    ti.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE_KHR;
    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &ti};
    if (timeline_ok_) VK_CHECK(vkCreateSemaphore(dev_, &si, nullptr, &timeline_));
    for (Frame& f : frames_) {
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.queueFamilyIndex = qfam_;
        VK_CHECK(vkCreateCommandPool(dev_, &pi, nullptr, &f.pool));
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = f.pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        VK_CHECK(vkAllocateCommandBuffers(dev_, &ai, &f.cb));
        if (!CreateBuffer(f.upload, kUploadSize,
                          VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                              VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                          true))
            return false;
        VkSemaphoreCreateInfo bi{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK_CHECK(vkCreateSemaphore(dev_, &bi, nullptr, &f.acquire));
        VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qi.queryCount = kTimes;
        if (!xr_ || !props_.limits.timestampComputeAndGraphics || props_.limits.timestampPeriod <= 0 ||
            vkCreateQueryPool(dev_, &qi, nullptr, &f.times) != VK_SUCCESS)
            f.times = VK_NULL_HANDLE;
    }
    return true;
}

bool VulkanBackend::CreateFixedImages() {
    constexpr VkImageUsageFlags kSampled = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (!CreateImage(lut_, kBgra, 256, 1, 1, 1, 1, kSampled, VK_IMAGE_VIEW_TYPE_2D) ||
        !CreateImage(dummy_[0], kBgra, 1, 1, 1, 1, 1, kSampled, VK_IMAGE_VIEW_TYPE_2D) ||
        !CreateImage(dummy_[1], kBgra, 1, 1, 1, 1, 1, kSampled, VK_IMAGE_VIEW_TYPE_3D) ||
        !CreateImage(dummy_[2], kBgra, 1, 1, 1, 6, 1, kSampled, VK_IMAGE_VIEW_TYPE_CUBE, true))
        return false;
    VkSamplerCreateInfo sc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sc.magFilter = sc.minFilter = VK_FILTER_LINEAR;
    sc.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sc.addressModeU = sc.addressModeV = sc.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sc.maxLod = VK_LOD_CLAMP_NONE;
    linear_ = Sampler(sc);
    sc.magFilter = sc.minFilter = VK_FILTER_NEAREST;
    sc.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    point_ = Sampler(sc);
    // the first frame's commands: the fixed images cleared to black, the ramp the identity
    Begin();
    VkClearColorValue black{};
    for (Image* im : {&lut_, &dummy_[0], &dummy_[1], &dummy_[2]}) {
        Transition(*im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageSubresourceRange r{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, im->layers};
        vkCmdClearColorImage(Cb(), im->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &r);
        Transition(*im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    for (int i = 0; i < 768; i++) ramp_[i] = uint8_t(i & 255);
    UploadGammaRamp();
    Submit(true, false);
    // Submit(true) began the next recording; Init begins once more
    vkEndCommandBuffer(Cb());
    vkResetCommandPool(dev_, CurrentFrame().pool, 0);
    return true;
}

bool VulkanBackend::InitUi() {
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pi.maxSets = 16;
    pi.poolSizeCount = 1;
    pi.pPoolSizes = &ps;
    if (vkCreateDescriptorPool(dev_, &pi, nullptr, &ui_pool_) != VK_SUCCESS) return false;
    std::lock_guard lock(app::UiLock());
    if (!ImGui::GetCurrentContext()) return false;
    ImGui_ImplVulkan_InitInfo ii{};
    ii.Instance = instance_;
    ii.PhysicalDevice = pd_;
    ii.Device = dev_;
    ii.QueueFamily = qfam_;
    ii.Queue = queue_;
    ii.DescriptorPool = ui_pool_;
    ii.MinImageCount = 2;
    ii.ImageCount = uint32_t(std::max<size_t>(swap_images_.size(), 2));
    ii.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    ii.UseDynamicRendering = dynamic_;
    ii.PipelineRenderingCreateInfo = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR};
    ii.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    ii.PipelineRenderingCreateInfo.pColorAttachmentFormats = &swap_fmt_;
    if (!dynamic_) ii.RenderPass = Pass(swap_fmt_, VK_FORMAT_UNDEFINED);
    ImGui::GetIO().BackendRendererName = "vulkan";
    return ImGui_ImplVulkan_Init(&ii);
}

// ---- memory and objects

bool VulkanBackend::CreateImage(Image& im, VkFormat fmt, uint32_t w, uint32_t h, uint32_t d, uint32_t layers,
                                uint32_t levels, VkImageUsageFlags usage, VkImageViewType vt, bool cube, uint32_t samples) {
    im = {};
    im.both = vt == VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    im.fmt = fmt;
    im.w = w;
    im.h = h;
    im.d = d;
    im.layers = layers;
    im.levels = levels;
    im.samples = samples;
    im.depth = fmt == depth_fmt_;
    im.stencil = im.depth && HasStencil(fmt);
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.flags = cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
    ci.imageType = d > 1 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent = {w, h, d};
    ci.mipLevels = levels;
    ci.arrayLayers = layers;
    ci.samples = VkSampleCountFlagBits(samples);
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(dev_, &ci, nullptr, &im.image) != VK_SUCCESS) return false;
    VkMemoryRequirements r;
    vkGetImageMemoryRequirements(dev_, im.image, &r);
    const bool frame_size = levels == 1 && d == 1 && !(usage & VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT) &&
                            w == uint32_t(std::lround(guest_w_ * scale_x_)) && h == uint32_t(std::lround(guest_h_ * scale_));
    // (room for the whole resolution, in case it's low now)
    const float up = frame_size && dynres::On() ? std::max(1.0f, float(app::Get().render_percent) / std::max(dynres::Percent(), 1u)) : 1.0f;
    const VkDeviceSize room = up > 1 ? VkDeviceSize(double(r.size) * up * up * 1.04) : r.size;
    const auto from = perf::Clock::now();
    if (frame_size && room > (4ull << 20)) {
        if (!alloc_.GetKept(r, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, room, im.mem, im.reused) ||
            vkBindImageMemory(dev_, im.image, im.mem.mem, 0) != VK_SUCCESS) {
            Destroy(im);
            return false;
        }
        (im.reused ? g_frames_reused : g_frames_new)++;
        perf::g_cause[perf::kRemake] += perf::Ms(perf::Clock::now() - from), perf::g_cause_n[perf::kRemake]++;
    } else if (!alloc_.Get(r, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, usage & VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT ? VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT : 0, false, im.mem) ||
        vkBindImageMemory(dev_, im.image, im.mem.mem, im.mem.off) != VK_SUCCESS) {
        Destroy(im);
        return false;
    }
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = im.image;
    vi.viewType = vt;
    vi.format = fmt;
    vi.subresourceRange = {VkImageAspectFlags(im.depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0,
                           levels, 0, layers};
    if (usage & VK_IMAGE_USAGE_SAMPLED_BIT) vkCreateImageView(dev_, &vi, nullptr, &im.view);
    for (uint32_t i = 0; im.both && (usage & VK_IMAGE_USAGE_SAMPLED_BIT) && i < 2; i++) {
        VkImageViewCreateInfo one = vi;
        one.viewType = VK_IMAGE_VIEW_TYPE_2D;
        one.subresourceRange.baseArrayLayer = i, one.subresourceRange.layerCount = 1;
        vkCreateImageView(dev_, &one, nullptr, &im.layer[i]);
    }
    if (usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)) {
        vi.viewType = im.both ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
        vi.subresourceRange = {VkImageAspectFlags(im.depth ? VK_IMAGE_ASPECT_DEPTH_BIT | (im.stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0)
                                                           : VK_IMAGE_ASPECT_COLOR_BIT),
                               0, 1, 0, im.both ? layers : 1};
        vkCreateImageView(dev_, &vi, nullptr, &im.attach);
    }
    return true;
}

bool VulkanBackend::CreateBuffer(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage, bool host) {
    b = {};
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ci.size = size;
    ci.usage = usage;
    if (vkCreateBuffer(dev_, &ci, nullptr, &b.buf) != VK_SUCCESS) return false;
    VkMemoryRequirements r;
    vkGetBufferMemoryRequirements(dev_, b.buf, &r);
    VkMemoryPropertyFlags want = host ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
                                      : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    VkMemoryPropertyFlags nice = host && (usage & VK_BUFFER_USAGE_TRANSFER_DST_BIT) ? VK_MEMORY_PROPERTY_HOST_CACHED_BIT : 0;
    if (!alloc_.Get(r, want, nice, true, b.mem) || vkBindBufferMemory(dev_, b.buf, b.mem.mem, b.mem.off) != VK_SUCCESS) {
        Destroy(b);
        return false;
    }
    return true;
}

void VulkanBackend::Destroy(Image& im) {
    if (im.view) vkDestroyImageView(dev_, im.view, nullptr);
    for (VkImageView l : im.layer)
        if (l) vkDestroyImageView(dev_, l, nullptr);
    DropFramebuffers(im.attach);
    if (im.attach) vkDestroyImageView(dev_, im.attach, nullptr);
    if (im.image) vkDestroyImage(dev_, im.image, nullptr);
    alloc_.Free(im.mem);
    im = {};
}

void VulkanBackend::Destroy(Buffer& b) {
    if (b.buf) vkDestroyBuffer(dev_, b.buf, nullptr);
    alloc_.Free(b.mem);
    b = {};
}

// bytes in this frame's ring; a big upload gets a buffer of its own, released with the frame. A full ring flushes:
// callers upload before they begin rendering and bind
VulkanBackend::Alloc VulkanBackend::Upload(VkDeviceSize size, VkDeviceSize align) {
    if (size > kUploadSize / 4) {
        Buffer b;
        if (!CreateBuffer(b, size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                                       VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                          true))
            return {VK_NULL_HANDLE, 0, nullptr};
        Alloc a{b.buf, 0, b.mem.map};
        CurrentFrame().buffers.push_back(b);
        return a;
    }
    Frame* f = &CurrentFrame();
    VkDeviceSize o = (f->used + align - 1) / align * align;
    if (o + size > kUploadSize) {
        g_ring_over++;
        Submit(true, false);
        f = &CurrentFrame();
        o = 0;
    }
    f->used = o + size;
    return {f->upload.buf, o, f->upload.mem.map + o};
}

VulkanBackend::Alloc VulkanBackend::Constants(const void* data, size_t bytes) {
    Alloc a = Upload(kUboRange, kUboAlign);
    std::memcpy(a.cpu, data, std::min<size_t>(bytes, kUboRange));
    return a;
}

// ---- command recording

void VulkanBackend::Begin() {
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(Cb(), &bi);
    rendering_ = false;
    rend_color_ = rend_depth_ = nullptr;
}

uint64_t VulkanBackend::Completed() {
    if (!timeline_ok_) {
        std::lock_guard lock(fence_lock_);
        PollFences();
        return fenced_;
    }
    uint64_t v = 0;
    counter_value_(dev_, timeline_, &v);
    return v;
}

// the signalled fences, oldest first, back to the spares; called with fence_lock_ held
void VulkanBackend::PollFences() {
    size_t done = 0;
    while (done < pending_.size() && vkGetFenceStatus(dev_, pending_[done].fence) == VK_SUCCESS) {
        fenced_ = pending_[done].value;
        vkResetFences(dev_, 1, &pending_[done].fence);
        spare_fences_.push_back(pending_[done].fence);
        done++;
    }
    pending_.erase(pending_.begin(), pending_.begin() + done);
}

// the fence the submit of this value signals; called with fence_lock_ held
VkFence VulkanBackend::SubmitFence(uint64_t value) {
    VkFence f = VK_NULL_HANDLE;
    if (!spare_fences_.empty()) {
        f = spare_fences_.back();
        spare_fences_.pop_back();
    } else {
        VkFenceCreateInfo ci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (vkCreateFence(dev_, &ci, nullptr, &f) != VK_SUCCESS) return VK_NULL_HANDLE;
    }
    pending_.push_back({value, f});
    return f;
}

void VulkanBackend::WaitValue(uint64_t v) {
    if (!v || Completed() >= v) return;
    if (!timeline_ok_) {
        // the lock is held through the wait so no fence is reset under it; the GPU needs no thread to get there
        std::lock_guard lock(fence_lock_);
        for (const Pending& p : pending_)
            if (p.value >= v) {
                vkWaitForFences(dev_, 1, &p.fence, VK_TRUE, UINT64_MAX);
                break;
            }
        PollFences();
        return;
    }
    VkSemaphoreWaitInfoKHR wi{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO_KHR};
    wi.semaphoreCount = 1;
    wi.pSemaphores = &timeline_;
    wi.pValues = &v;
    wait_semaphores_(dev_, &wi, UINT64_MAX);
}

// the frame's garbage freed and its pools reset, once the GPU is past it
void VulkanBackend::ResetFrame(Frame& f) {
    {
        perf::Scope timed(perf::kGpu);
        WaitValue(f.value);
    }
    upload_gen_++;
    for (Image& im : f.images) Destroy(im);
    for (Buffer& b : f.buffers) Destroy(b);
    f.images.clear();
    f.buffers.clear();
    for (VkDescriptorPool p : f.pools) vkResetDescriptorPool(dev_, p, 0);
    f.pool_at = 0;
    f.sets.clear();
    f.used = 0;
}

// present: the frame's last commands, waiting on the acquired image and signalling its present semaphore
void VulkanBackend::Submit(bool wait, bool present) {
    EndRender(present ? "submit (present)" : wait ? "submit (wait)" : "submit");
    Frame& f = CurrentFrame();
    vkEndCommandBuffer(f.cb);
    uint64_t signal = ++value_;
    // without the timeline only the present semaphore is signalled, and a fence tells when the GPU is past
    VkSemaphore signals[2] = {timeline_, VK_NULL_HANDLE};
    uint64_t values[2] = {signal, 0};
    uint32_t first = timeline_ok_ ? 0 : 1;
    VkTimelineSemaphoreSubmitInfoKHR ti{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO_KHR};
    ti.signalSemaphoreValueCount = present ? 2 : 1;
    ti.pSignalSemaphoreValues = values;
    uint64_t wait_value = 0;
    ti.waitSemaphoreValueCount = present ? 1 : 0;
    ti.pWaitSemaphoreValues = &wait_value;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, timeline_ok_ ? &ti : nullptr};
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    if (present) {
        signals[1] = swap_done_[present_index_];
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &f.acquire;
        si.pWaitDstStageMask = &stage;
    }
    si.commandBufferCount = 1;
    si.pCommandBuffers = &f.cb;
    si.signalSemaphoreCount = (present ? 2 : 1) - first;
    si.pSignalSemaphores = signals + first;
    VkResult r;
    if (timeline_ok_) {
        r = vkQueueSubmit(queue_, 1, &si, VK_NULL_HANDLE);
    } else {
        std::lock_guard lock(fence_lock_);
        r = vkQueueSubmit(queue_, 1, &si, SubmitFence(signal));
    }
    if (r != VK_SUCCESS)
        LOGE("vulkan: submit %llu%s failed (%d)", (unsigned long long)signal, present ? " (present)" : "", int(r));
    f.value = signal;
    if (wait) {
        ResetFrame(f);
        vkResetCommandPool(dev_, f.pool, 0);
        Begin();
    }
}

// a whole clear still waiting, done now: something other than a rendering is about to read or write the image
void VulkanBackend::FlushClear(Image& im) {
    if (!im.clear) return;
    BeginRender(im.depth ? nullptr : &im, im.depth ? &im : nullptr);
    EndRender("clear flushed");
}

// ---- the frame's measures

void VulkanBackend::FrameTimesBegin() {
    Frame& f = CurrentFrame();
    f.times_n = 0;
    f.passes.clear();
    pass_time_ = -1;
    if (!f.times) return;
    vkCmdResetQueryPool(Cb(), f.times, 0, kTimes);
    vkCmdWriteTimestamp(Cb(), VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, f.times, f.times_n++);
}

// around a rendering: 0 the big targets with depth, 1 without, 2 the small ones, 3 the headset's images, 4 the lighting's
void VulkanBackend::PassTime(bool begin, int kind) {
    Frame& f = CurrentFrame();
    if (!f.times) return;
    if (begin) {
        pass_time_ = -1;
        if (f.times_n + 2 > kTimes) return;
        pass_time_ = int(f.passes.size());
        f.passes.push_back({uint8_t(kind), uint8_t(f.times_n), uint8_t(f.times_n)});
        vkCmdWriteTimestamp(Cb(), VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, f.times, f.times_n++);
    } else if (pass_time_ >= 0) {
        f.passes[size_t(pass_time_)][2] = uint8_t(f.times_n);
        vkCmdWriteTimestamp(Cb(), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, f.times, f.times_n++);
        pass_time_ = -1;
    }
}

// a rendering just ended, its attachments still noted
void VulkanBackend::PassEnded() {
    if (hide_.world && rend_depth_ && RenderingBig()) hide_.world = false, hide_.from = dropping_ ? nullptr : rend_depth_;
    if (resolving_ && rend_color_) {
        rend_color_->flat = true;
        if (resolve_spare_[0]) std::swap(*rend_color_->copy, *rend_color_->spare);
    }
    if (resolving_depth_ && rend_depth_) {
        rend_depth_->flat = true;
        if (resolve_spare_[1]) std::swap(*rend_depth_->copy, *rend_depth_->spare);
        // (a depth's copy is written where colours are: before the reads that wait on a depth's writes)
        VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                           VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
        vkCmdPipelineBarrier(Cb(), VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    }
    resolving_ = resolving_depth_ = false;
    if (rend_ms_ > 1) {
        // (the depth's one sample is written where colours are, as above)
        rend_ms_ = 1;
        VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                           VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
        vkCmdPipelineBarrier(Cb(), VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    }
    if (dropping_ && rend_depth_) {
        // whatever should want it after all finds it far, not whatever the memory held
        rend_depth_->clear = rend_depth_->stencil ? 3 : 1, rend_depth_->clear_asked = false;
        rend_depth_->clear_to.depthStencil = {1, 0};
    }
    dropping_ = false;
    // begun with its depth on a guess that nothing came to use
    if (rend_color_ && rend_depth_ && !pass_real_depth_ && RenderingBig() && big_no_ < 32)
        want_depth_[std::clamp(eye_, 0, 2)][big_no_] = false;
    PassTime(false, 0);
}

// the effects shaded coarser while the frame's gpu time is close to the headset's period: from 90% of it (12.5 ms at 72 Hz),
// before a frame is late and the resolution pays for it, until it's under 79% (11 ms), a second at least (render thread)
bool g_effects_heavy = false;
void EffectsLoad(double ms) {
    static double mean = 0;
    static perf::Clock::time_point since{};
    const float hz = xr::DisplayHz();
    if (hz <= 0) return;
    mean += (std::min(ms, 40.0) - mean) * 0.08;  // (about a sixth of a second)
    const double part = mean * hz / 1000;
    const auto now = perf::Clock::now();
    if (!g_effects_heavy ? part > 0.90 : part < 0.79 && now - since > std::chrono::seconds(1)) {
        g_effects_heavy = !g_effects_heavy, since = now;
    }
}

// a finished frame's times (the GPU is past it)
void VulkanBackend::FrameTimesTake(Frame& f) {
    if (!f.times || f.times_n < 3) return;
    uint64_t q[kTimes];
    if (vkGetQueryPoolResults(dev_, f.times, 0, f.times_n, f.times_n * sizeof(uint64_t), q, sizeof(uint64_t),
                              VK_QUERY_RESULT_64_BIT) != VK_SUCCESS)
        return;
    const double ms = double(props_.limits.timestampPeriod) * 1e-6;
    uint64_t last = 0;
    double kind[6] = {}, pass[8] = {};
    for (const auto& p : f.passes) {
        if (p[2] <= p[1]) continue;
        last = std::max(last, q[p[2]]);
        if (q[p[2]] <= q[p[1]]) continue;
        const double took = double(q[p[2]] - q[p[1]]) * ms;
        kind[p[0] & 15] += took, pass[p[0] >> 4] += took;
    }
    if (last <= q[0]) return;
    const double all = double(last - q[0]) * ms;
    if (all > 500) return;  // (the headset slept)
    EffectsLoad(all);
    for (PerfSum* s : {&g_perf_sum, &g_perf_ask}) {
        s->gpu += all, s->gpu_n++;
        s->gpu_worst = std::max(s->gpu_worst, all);
        for (int i = 0; i < 6; i++) s->kind[i] += kind[i];
        for (int i = 0; i < 8; i++) s->pass[i] += pass[i];
    }
    if (all < 40) gov_gpu_ += all, gov_light_ += kind[4], gov_n_++;  // (a longer one's a load or a hitch, not the scene)
}

// each present: the frame's length, and what it went to where it was long
void VulkanBackend::FrameSpread() {
    const auto now = perf::Clock::now();
    const double cpu_now = ThreadCpuMs();
    static auto last = now;
    static double cpu_last = cpu_now;
    const double ms = perf::Ms(now - last), cpu = cpu_now - cpu_last;
    last = now, cpu_last = cpu_now;
    const double period = xr::DisplayHz() > 0 ? 1000.0 / xr::DisplayHz() : 1000.0 / 72;
    const double* c = perf::g_cause;
    // (menus, loads and pauses aren't play's frames)
    if (xr_ && !last_theater_ && ms < 1000) {
        const double own = ms - c[perf::kGame] - c[perf::kGpu] - c[perf::kWaitFrame] - c[perf::kEndFrame] - c[perf::kSwapchain];
        spread_[0].v.push_back(float(ms));
        spread_[1].v.push_back(float(own));
        const uint32_t all = perf::g_title_all, wait = perf::g_title_wait;
        spread_[2].v.push_back(float(all - std::min(all, wait)) / 1000);
        if (ms > period * 1.5) {
            spread_late_++;
            if (spread_told_++ < 8) {
                std::string what;
                char b[64];
                for (int i = 0; i < perf::kCauses; i++)
                    if (c[i] >= 0.3) std::snprintf(b, sizeof b, ", %s %.1f (%u)", perf::kCauseName[i], c[i], perf::g_cause_n[i]), what += b;
                LOGR("hitch: %.1f ms%s; %llu KB of textures; the renderer's own %.1f, its cpu %.1f; the game's frame %.1f, its cpu %.1f, "
                     "waiting for the renderer %.1f", ms, what.c_str(), (unsigned long long)perf::g_upload_bytes >> 10, own, cpu,
                     all / 1000.0, perf::g_title_cpu / 1000.0, wait / 1000.0);
            }
        }
    }
    for (int i = 0; i < perf::kCauses; i++) perf::g_cause[i] = 0, perf::g_cause_n[i] = 0;
    perf::g_upload_bytes = 0;
}

// each present: this thread's cpu time over the frame, and every 5 s the measures in the log
void VulkanBackend::PerfReport() {
    const double cpu = ThreadCpuMs();
    if (cpu_mark_ > 0)
        for (PerfSum* s : {&g_perf_sum, &g_perf_ask}) s->cpu += cpu - cpu_mark_, s->frames++;
    cpu_mark_ = cpu;
    static auto since = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    const double el = std::chrono::duration<double>(now - since).count();
    if (el < 5 || !g_perf_sum.frames) return;
    since = now;
    const PerfSum& s = g_perf_sum;
    const double n = s.frames, g = std::max(s.gpu_n, 1u);
    LOGR("perf: %.1f fps, eyes %ux%u at %u%%; gpu %.1f ms (worst %.1f): scene %.1f, post %.1f, small %.1f, headset %.1f, lighting %.2f; "
         "render cpu %.1f ms (left %.1f, right %.1f), game cpu %.1f; draws %.0f, %.0f from the left's; renderings %.1f big, "
         "%.1f small, %.1f clears loaded; MSAA %ux, %.1f copies",
         n / el, uint32_t(std::lround(guest_w_ * scale_x_)), uint32_t(std::lround(guest_h_ * scale_)), dynres::Percent(),
         s.gpu / g, s.gpu_worst, s.kind[0] / g, s.kind[1] / g, s.kind[2] / g, s.kind[3] / g, s.kind[4] / g,
         s.cpu / n, s.eye[0] / n, s.eye[1] / n, double(g_title_us.exchange(0)) / 1000.0 / n, s.draws / n, s.again / n, s.big / n,
         s.small / n, s.cleared / n, std::max(msaa_, world_ms_), std::exchange(resolves_, 0) / n);
    if (world_ms_ > 1) LOGR("msaa: the world's alone, %ux, in %.2f renderings a frame", world_ms_, std::exchange(world_ms_n_, 0) / n);
    LOGR("passes: the big ones' gpu ms in order %.1f %.1f %.1f %.1f %.1f %.1f %.1f; the layers' picture %.2f (drawn %.2f times a frame); "
         "%.1f depths not stored; %.1f draws shaded by 2x2, %.1f by 2x1; pictures traded %.2f", s.pass[1] / g, s.pass[2] / g, s.pass[3] / g, s.pass[4] / g, s.pass[5] / g, s.pass[6] / g, s.pass[7] / g,
         s.kind[5] / g, std::exchange(cards_, 0) / n, std::exchange(drops_, 0) / n, std::exchange(coarse_, 0) / n, std::exchange(dust_, 0) / n, std::exchange(trades_, 0) / n);
    if (cull_n_[0])
        LOGR("sight: %.0f world draws a frame, %.0f out of both eyes' sight and left out (%.1f MB not copied); not told: %.0f fixed, %.0f program, %.0f moving, "
             "%.0f shape; checked and wrong %u; finding them %.2f ms", cull_n_[0] / n, cull_n_[1] / n, cull_n_[2] / n / 1048576.0, cull_n_[3] / n, cull_n_[4] / n, cull_n_[5] / n, cull_n_[6] / n, cull_n_[7], cull_ms_ / n);
    cull_ms_ = 0;
    if (hide_.tested)
        LOGR("sight: %.0f more hidden behind nearer ones and left out, of %.0f looked at, by a depth %.1f frames old; looked at again %u right, %u not sure; with nothing to spare %.0f",
             hide_.n / n, hide_.tested / n, double(hide_.age) / std::max(hide_.uses, 1u), hide_.proven, hide_.unproven, hide_.could / n);
    hide_.could = 0;
    hide_.n = hide_.tested = hide_.proven = hide_.unproven = hide_.age = hide_.uses = 0;
    static const bool hide_swing = std::filesystem::exists(app::ExeDir() / "dev_hideswing");
    if (hide_swing) hide_.rest = !hide_.rest;
    static const bool swing = std::filesystem::exists(app::ExeDir() / "dev_cullswing");
    if (swing) cull_rest_ = !cull_rest_;
    std::memset(cull_n_, 0, sizeof(cull_n_));
    // what the threads waited on each other for: the game for the gpu and for this thread's last frame, and its read-backs
    LOGR("sync: game waited gpu %.1f ms, render %.1f, read-backs %.2f, busy %.2f; a frame further ahead %.0f%% of frames; "
         "resolution changed %u times (worst %.1f ms; pictures in kept memory %u, new %u); upload ring %.1f of %u MB at most, run over %u times",
         double(g_title_gpu_us.exchange(0)) / 1000.0 / n, double(g_perf_wait_kind_ns[5].exchange(0)) * 1e-6 / n,
         double(g_perf_wait_kind_ns[0].exchange(0)) * 1e-6 / n,
         double(g_perf_wait_kind_ns[1].exchange(0) + g_perf_wait_kind_ns[2].exchange(0)) * 1e-6 / n,
         100.0 * g_title_ahead.exchange(0) / n, g_resizes, g_resize_worst, std::exchange(g_frames_reused, 0), std::exchange(g_frames_new, 0), double(g_ring_peak) / 1048576.0,
         uint32_t(kUploadSize >> 20), g_ring_over);
    g_resizes = 0, g_resize_worst = 0;
    g_ring_peak = 0, g_ring_over = 0;
    g_perf_sum = {};
    if (!spread_[0].v.empty()) {
        char b[3][64];
        for (int i = 0; i < 3; i++) std::snprintf(b[i], sizeof b[i], "%.1f %.1f %.1f %.1f", spread_[i].At(.5), spread_[i].At(.95), spread_[i].At(.99), spread_[i].At(1));
        LOGR("frames: %u, ms at 50 95 99 100%%: %s; the renderer's own %s; the game's own %s; %u over 1.5 periods, %u of the headset's missed",
             uint32_t(spread_[0].v.size()), b[0], b[1], b[2], spread_late_, xr::MissedFrames());
    }
    for (auto& v : spread_) v.v.clear();
    spread_late_ = spread_told_ = 0;
}

void VulkanBackend::Transition(Image& im, VkImageLayout to) {
    if (im.clear && to != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL && to != VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL)
        FlushClear(im);
    if (im.layout == to) return;
    if (im.idle && to != VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL) *im.idle = 0;
    if (to == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL || to == VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL ||
        to == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
        im.flat = false;  // (about to be written)
    if (rendering_ && RenderingBig()) {
        char why[96];
        if (seq_left_ > 0) LOGR("vulkan: seq:   ends: %s %ux%u to layout %d", &im == rend_color_ || &im == rend_depth_ ? "its own" : "another", im.w, im.h, int(to));
        std::snprintf(why, sizeof(why), "transition of %s %ux%u to layout %d",
                      &im == rend_color_ || &im == rend_depth_ ? "its own" : "another", im.w, im.h, int(to));
        breaks_[why]++;
        if (dynamic_) end_rendering_(Cb()); else vkCmdEndRenderPass(Cb());
        PassEnded();
        rendering_ = false;
        rend_color_ = rend_depth_ = nullptr;
    }
    EndRender();
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    VkPipelineStageFlags src, dst;
    LayoutMasks(im.layout, src, b.srcAccessMask);
    LayoutMasks(to, dst, b.dstAccessMask);
    if (im.layout == VK_IMAGE_LAYOUT_UNDEFINED) src = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    if (im.layout == VK_IMAGE_LAYOUT_UNDEFINED && im.reused) src = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = im.layout;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = im.image;
    VkImageAspectFlags aspect = im.depth ? VK_IMAGE_ASPECT_DEPTH_BIT | (im.stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0)
                                         : VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange = {aspect, 0, im.levels, 0, im.layers};
    vkCmdPipelineBarrier(Cb(), src, dst, 0, 0, nullptr, 0, nullptr, 1, &b);
    im.layout = to;
}

// a rendering over the whole of the attachments, which keep what they hold; the one under way carries on when it
// has the same ones
void VulkanBackend::BeginRender(Image* color, Image* depth) {
    if (rendering_ && color == rend_color_ && depth == rend_depth_) return;
    const Image* size_of = color ? color : depth;
    const bool big_one = size_of && size_of->w * size_of->h >= 1000000;
    // the pass under way turned out to want the depth it began without: begun with it next frame
    if (Lean('d') && rendering_ && color && color == rend_color_ && !rend_depth_ && depth && RenderingBig() && big_no_ < 32)
        want_depth_[std::clamp(eye_, 0, 2)][big_no_] = true;
    if (seq_left_ > 0) {
        seq_left_--;
        LOGR("vulkan: seq: begin %p%s %ux%u%s + %ux%u%s", static_cast<void*>(color), color && color->clear ? " cleared" : "", color ? color->w : 0,
             color ? color->h : 0, color ? "" : "(none)",
             depth ? depth->w : 0, depth ? depth->h : 0, depth ? (depth == rend_depth_ ? " same" : "") : "(none)");
    }
    if (rendering_ && RenderingBig()) {
        const Image* to = color ? color : depth;
        char why[96];
        std::snprintf(why, sizeof(why), "begin: %s%s, to %ux%u%s%s", color == rend_color_ ? "same colour" : "colour changed",
                      depth == rend_depth_ ? ", same depth" : ", depth changed", to ? to->w : 0, to ? to->h : 0,
                      color ? "" : " depth only", depth ? "" : " no depth");
        breaks_[why]++;
        if (dynamic_) end_rendering_(Cb()); else vkCmdEndRenderPass(Cb());
        PassEnded();
        rendering_ = false;
        rend_color_ = rend_depth_ = nullptr;
    }
    EndRender();
    if (hide_.from) HideTake();
    if (big_one) {
        big_no_++;
        pass_real_depth_ = false;
        // the small targets just drawn are read next, in this rendering: their barriers now, not in its middle (each one
        // there ends it, and the whole eye is stored and loaded again)
        for (Image*& f : fresh_) {
            if (f && f->image && f->layout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL && f != color)
                Transition(*f, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            f = nullptr;
        }
        g_perf_sum.big++;
    } else {
        g_perf_sum.small++;
    }
    {
        // every 5 s: renderings begun, and those on the scene's big targets (each one loads and stores the whole
        // target on a tiled GPU: the frame rate hunt, NOTES 2026-11-25)
        static uint32_t all, big;
        static auto last = std::chrono::steady_clock::now();
        const Image* any = color ? color : depth;
        all++;
        if (any && any->w * any->h >= 1000000) big++;
        auto now = std::chrono::steady_clock::now();
        if (now - last >= std::chrono::seconds(5)) {
            LOGR("vulkan: renderings: %u begun in 5 s, %u on targets of 1M pixels or more", all, big);
            std::vector<std::pair<uint32_t, std::string>> v;
            for (auto& [k, n] : breaks_) v.push_back({n, k});
            std::sort(v.rbegin(), v.rend());
            for (size_t i = 0; i < v.size() && i < 8; i++) LOGR("vulkan:   big ended %u times: %s", v[i].first, v[i].second.c_str());
            breaks_.clear();
            static int reports = 0;
            if (++reports == 8) seq_left_ = 90;
            all = big = 0;
            last = now;
        }
    }
    if (color) Transition(*color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    if (depth) Transition(*depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    // (a tiled gpu makes the copy of the samples while they're still in its tile; made apart it loads them all again)
    auto copy_of = [&](Image* im) -> Image* {
        if (!dynamic_ || !big_one || !im || im->samples <= 1 || !Lean('e')) return nullptr;
        bool* want = want_copy_[std::clamp(eye_, 0, 2)][im->depth];
        if (im->flat && !im->copy_read && im->pass < 32) want[im->pass] = false;  // (made for nothing: not next frame)
        im->pass = big_no_, im->copy_read = false;
        if (big_no_ >= 32 || !want[big_no_] || !im->copy || !im->copy->attach) return nullptr;
        Image* to = im->copy;
        // (the draw this begins for reads the copy as it was: the new one goes beside it)
        if ((resolve_spare_[im->depth] = im->copy_out == draw_no_)) {
            to = im->spare;
            if (!to || (!*to && !CopyImage(*to, *im))) return nullptr;
        }
        Transition(*to, im->depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        return to;
    };
    Image *copy = copy_of(color), *depth_copy = copy_of(depth);
    resolving_ = copy != nullptr, resolving_depth_ = depth_copy != nullptr;
    rend_ms_ = WorldMs(color, depth) ? world_ms_ : 1;
    if (rend_ms_ > 1) {
        for (Image* of : {color, depth}) {
            Image& ms = of->depth ? ms_depth_ : ms_color_;
            if (ms && (ms.w != of->w || ms.h != of->h || ms.samples != rend_ms_)) Retire(ms);
            if (!ms && !CreateImage(ms, of->fmt, of->w, of->h, 1, of->layers, 1, VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT |
                                        (of->depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT),
                                    VK_IMAGE_VIEW_TYPE_2D_ARRAY, false, rend_ms_)) {
                LOGR("vulkan: no picture for the world's MSAA: off");
                world_ms_ = rend_ms_ = 1;
                break;
            }
            Transition(ms, of->depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        }
        if (rend_ms_ > 1) world_ms_n_++;
    }
    if (color) color->flat = false;
    if (depth) depth->flat = false;
    if (depth && big_one) {
        const bool anew = (depth->clear & 1) && (!depth->stencil || (depth->clear & 2)) && depth->clear_asked;
        if (depth->idle) *depth->idle = anew ? uint8_t(std::min(*depth->idle + 1, 255)) : uint8_t(0);
        depth->idle = big_no_ < 32 ? &depth_idle_[std::clamp(eye_, 0, 2)][big_no_] : nullptr;
        dropping_ = dynamic_ && both_ && depth->idle && *depth->idle >= kDepthIdle && Lean('n');
        if (dropping_) drops_++;
    }
    // (in the world's rendering, begun with a clear. dev_fovea's third number 1: in the ones after it too)
    static const bool fovea_all = [] {
        float d[2];
        int all = 0;
        std::ifstream f(app::ExeDir() / "dev_fovea");
        return f >> d[0] >> d[1] >> all && all;
    }();
    VkImageView fovea = fovea_ok_ && big_one && color && depth && color->both && (fovea_all || (color->clear && depth->clear & 1))
                            ? FoveaMap(color->w, color->h) : VK_NULL_HANDLE;
    if (big_one) hide_.world = both_ && Lean('h') && color && depth && color->both && depth->both && color->clear && (depth->clear & 1);
    // the renderings before wrote the same attachments: their writes come first
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                       VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    VkPipelineStageFlags st = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                              VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    vkCmdPipelineBarrier(Cb(), st, st, 0, 1, &mb, 0, nullptr, 0, nullptr);
    PassTime(true, (light_timed_ ? 4 : !big_one ? 2 : depth ? 0 : 1) | (big_one ? int(std::min(big_no_, 7u)) << 4 : 0));
    rendering_ = true;
    rend_color_ = color;
    rend_depth_ = depth;
    if (!dynamic_) {
        Image* any = color ? color : depth;
        VkFormat cf = color ? color->fmt : VK_FORMAT_UNDEFINED, df = depth ? depth->fmt : VK_FORMAT_UNDEFINED;
        VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        bi.renderPass = Pass(cf, df, false, any->samples);
        bi.framebuffer = Framebuffer(cf, df, color ? color->attach : VK_NULL_HANDLE, depth ? depth->attach : VK_NULL_HANDLE,
                                     any->w, any->h, any->samples);
        bi.renderArea = {{0, 0}, {any->w, any->h}};
        vkCmdBeginRenderPass(Cb(), &bi, VK_SUBPASS_CONTENTS_INLINE);
        return;
    }
    VkRenderingAttachmentInfoKHR ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR};
    VkRenderingAttachmentInfoKHR da{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR};
    VkRenderingAttachmentInfoKHR sa{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR};
    VkRenderingInfoKHR ri{VK_STRUCTURE_TYPE_RENDERING_INFO_KHR};
    Image* any = color ? color : depth;
    ri.renderArea = {{0, 0}, {any->w, any->h}};
    ri.layerCount = 1;
    ri.viewMask = any->both ? 3 : 0;
    VkRenderingFragmentShadingRateAttachmentInfoKHR fi{VK_STRUCTURE_TYPE_RENDERING_FRAGMENT_SHADING_RATE_ATTACHMENT_INFO_KHR};
    if (fovea) {
        fi.imageView = fovea;
        fi.imageLayout = VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR;
        fi.shadingRateAttachmentTexelSize = fovea_tile_;
        ri.pNext = &fi;
    }
    if (color) {
        ca.imageView = color->attach;
        ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        ca.loadOp = color->clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        ca.clearValue = color->clear_to;
        if (std::exchange(color->junk, false) && !color->clear) ca.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        if (color->clear) g_perf_sum.cleared++;
        color->clear = 0;
        ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        if (copy) {
            ca.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
            ca.resolveImageView = copy->attach;
            ca.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        } else if (rend_ms_ > 1) {
            ca.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
            ca.resolveImageView = color->attach;
            ca.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            ca.imageView = ms_color_.attach;
            ca.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        }
        ri.colorAttachmentCount = 1;
        ri.pColorAttachments = &ca;
    }
    if (depth) {
        da.imageView = depth->attach;
        da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        da.storeOp = dropping_ ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
        da.clearValue = depth->clear_to;
        if (depth_copy) {
            // (the first sample, as DepthFlat's; the stencil the same way, which every driver can)
            da.resolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
            da.resolveImageView = depth_copy->attach;
            da.resolveImageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        } else if (rend_ms_ > 1) {
            da.resolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
            da.resolveImageView = depth->attach;
            da.resolveImageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            da.imageView = ms_depth_.attach;
            da.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        }
        sa = da;
        da.loadOp = depth->clear & 1 ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        sa.loadOp = depth->clear & 2 ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        if (depth->clear) g_perf_sum.cleared++;
        depth->clear = 0;
        ri.pDepthAttachment = &da;
        if (depth->stencil) ri.pStencilAttachment = &sa;
    }
    begin_rendering_(Cb(), &ri);
}

bool VulkanBackend::RenderingBig() const {
    const Image* any = rend_color_ ? rend_color_ : rend_depth_;
    return any && any->w * any->h >= 1000000;
}

void VulkanBackend::EndRender(const char* why) {
    if (!rendering_) return;
    if (RenderingBig()) breaks_[why]++;
    if (seq_left_ > 0) LOGR("vulkan: seq:   ends: %s", why);
    if (dynamic_)
        end_rendering_(Cb());
    else
        vkCmdEndRenderPass(Cb());
    PassEnded();
    rendering_ = false;
    rend_color_ = rend_depth_ = nullptr;
}

// the layouts stay the attachment ones throughout, as with dynamic rendering: barriers outside do the transitions.
// pipelines only need a compatible pass, which load ops are not part of
VkRenderPass VulkanBackend::Pass(VkFormat color, VkFormat depth, bool clear, uint32_t samples) {
    const uint64_t k[3] = {uint64_t(color), uint64_t(depth), uint64_t(clear) | uint64_t(samples) << 8};
    const VkSampleCountFlagBits count = VkSampleCountFlagBits(samples);
    uint64_t key = Hash(k, sizeof(k));
    if (auto it = passes_.find(key); it != passes_.end()) return it->second;
    VkAttachmentDescription at[2] = {};
    VkAttachmentReference cr{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference dr{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp{};
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    uint32_t n = 0;
    if (color != VK_FORMAT_UNDEFINED) {
        at[n] = {0, color, count, clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD,
                 VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        cr.attachment = n++;
        sp.colorAttachmentCount = 1;
        sp.pColorAttachments = &cr;
    }
    if (depth != VK_FORMAT_UNDEFINED) {
        at[n] = {0, depth, count, VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
                 VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
                 VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        dr.attachment = n++;
        sp.pDepthStencilAttachment = &dr;
    }
    VkRenderPassCreateInfo ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ci.attachmentCount = n;
    ci.pAttachments = at;
    ci.subpassCount = 1;
    ci.pSubpasses = &sp;
    VkRenderPass rp = VK_NULL_HANDLE;
    if (vkCreateRenderPass(dev_, &ci, nullptr, &rp) != VK_SUCCESS) LOGE("vulkan: render pass failed");
    passes_[key] = rp;
    return rp;
}

VkFramebuffer VulkanBackend::Framebuffer(VkFormat color_fmt, VkFormat depth_fmt, VkImageView color, VkImageView depth,
                                         uint32_t w, uint32_t h, uint32_t samples) {
    const uint64_t k[4] = {uint64_t(color), uint64_t(depth), w, h};
    uint64_t key = Hash(k, sizeof(k));
    if (auto it = framebuffers_.find(key); it != framebuffers_.end()) return it->second.fb;
    VkImageView views[2];
    uint32_t n = 0;
    if (color) views[n++] = color;
    if (depth) views[n++] = depth;
    VkFramebufferCreateInfo ci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    ci.renderPass = Pass(color_fmt, depth_fmt, false, samples);
    ci.attachmentCount = n;
    ci.pAttachments = views;
    ci.width = w;
    ci.height = h;
    ci.layers = 1;
    VkFramebuffer fb = VK_NULL_HANDLE;
    if (vkCreateFramebuffer(dev_, &ci, nullptr, &fb) != VK_SUCCESS) LOGE("vulkan: framebuffer %ux%u failed", w, h);
    framebuffers_[key] = {color, depth, fb};
    return fb;
}

// a view's framebuffers go with it, once the GPU is past them
void VulkanBackend::DropFramebuffers(VkImageView v) {
    if (!v || framebuffers_.empty()) return;
    for (auto it = framebuffers_.begin(); it != framebuffers_.end();) {
        if (it->second.color == v || it->second.depth == v) {
            vkDestroyFramebuffer(dev_, it->second.fb, nullptr);
            it = framebuffers_.erase(it);
        } else {
            ++it;
        }
    }
}

// in the D3D convention, y down from the top: a negative height turns Vulkan's clip space the same way up
// the host viewport last set (the render thread's): explosion light finds a pixel's place in it
float g_host_vp[4] = {0, 0, 1, 1};
void VulkanBackend::SetViewport(float x, float y, float w, float h) {
    g_host_vp[0] = x, g_host_vp[1] = y, g_host_vp[2] = w, g_host_vp[3] = h;
    VkViewport vp{x, y + h, w, -h, 0, 1};
    vkCmdSetViewport(Cb(), 0, 1, &vp);
}

void VulkanBackend::SetScissor(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    VkRect2D r{{std::max(x0, 0), std::max(y0, 0)}, {uint32_t(std::max(x1 - std::max(x0, 0), 0)), uint32_t(std::max(y1 - std::max(y0, 0), 0))}};
    vkCmdSetScissor(Cb(), 0, 1, &r);
}

// the draw's descriptor set: the ring at b0 and b1 (offsets bound with it), the views and samplers; one per
// combination a frame
VkDescriptorSet VulkanBackend::Set(const VkImageView views[4], const VkSampler samplers[4]) {
    Frame& f = CurrentFrame();
    uint64_t key = Hash(views, sizeof(VkImageView) * 4, Hash(samplers, sizeof(VkSampler) * 4));
    if (auto it = f.sets.find(key); it != f.sets.end()) return it->second;
    VkDescriptorSet set = VK_NULL_HANDLE;
    for (;;) {
        if (f.pool_at == f.pools.size()) {
            VkDescriptorPoolSize sizes[3] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, kSetsPerPool * 2},
                                             {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kSetsPerPool * 4},
                                             {VK_DESCRIPTOR_TYPE_SAMPLER, kSetsPerPool * 4}};
            VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            pi.maxSets = kSetsPerPool;
            pi.poolSizeCount = 3;
            pi.pPoolSizes = sizes;
            VkDescriptorPool p = VK_NULL_HANDLE;
            if (vkCreateDescriptorPool(dev_, &pi, nullptr, &p) != VK_SUCCESS) return VK_NULL_HANDLE;
            f.pools.push_back(p);
        }
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = f.pools[f.pool_at];
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &set_layout_;
        if (vkAllocateDescriptorSets(dev_, &ai, &set) == VK_SUCCESS) break;
        f.pool_at++;
    }
    VkDescriptorBufferInfo bi{f.upload.buf, 0, kUboRange};
    VkDescriptorImageInfo ii[4], si[4];
    VkWriteDescriptorSet w[vkshader::kBindings];
    for (uint32_t i = 0; i < vkshader::kBindings; i++) {
        w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w[i].dstSet = set;
        w[i].dstBinding = i;
        w[i].descriptorCount = 1;
        if (i < 2) {
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            w[i].pBufferInfo = &bi;
        } else if (i < vkshader::kBindingSamplers) {
            uint32_t s = i - vkshader::kBindingTextures;
            ii[s] = {VK_NULL_HANDLE, views[s] ? views[s] : dummy_[0].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            w[i].pImageInfo = &ii[s];
        } else {
            uint32_t s = i - vkshader::kBindingSamplers;
            si[s] = {samplers[s] ? samplers[s] : point_, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
            w[i].pImageInfo = &si[s];
        }
    }
    vkUpdateDescriptorSets(dev_, vkshader::kBindings, w, 0, nullptr);
    f.sets[key] = set;
    return set;
}

void VulkanBackend::BindSet(VkDescriptorSet set, VkDeviceSize vc, VkDeviceSize dc) {
    uint32_t offs[2] = {uint32_t(vc), uint32_t(dc)};
    vkCmdBindDescriptorSets(Cb(), VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &set, 2, offs);
}

// ---- shaders and pipelines

VkShaderModule VulkanBackend::Module(const std::string& src, const char* entry, vkshader::Stage stage, uint64_t& hash) {
    uint64_t seed = Hash(entry, std::strlen(entry), stage == vkshader::Stage::Vertex ? 1 : stage == vkshader::Stage::Compute ? 3 : 2);
    hash = Hash(src.data(), src.size(), seed);
    if (auto it = modules_.find(hash); it != modules_.end()) return it->second;
    {
        std::lock_guard<std::mutex> lock(warm_mu_);
        if (auto it = warm_modules_.find(hash); it != warm_modules_.end()) return modules_[hash] = it->second;
    }
    perf::Scope timed(perf::kShader);
    std::vector<uint32_t> spirv;
    VkShaderModule m = VK_NULL_HANDLE;
    if (vkshader::Compile(src, entry, stage, hash, spirv)) {
        VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        ci.codeSize = spirv.size() * 4;
        ci.pCode = spirv.data();
        if (vkCreateShaderModule(dev_, &ci, nullptr, &m) != VK_SUCCESS) m = VK_NULL_HANDLE;
    }
    modules_[hash] = m;
    return m;
}

// a full screen pass: the triangle from SV_VertexID, solid, no culling; depth set: writes depth only
VkPipeline VulkanBackend::FullScreenPipeline(const char* hlsl, const char* ps_entry, VkFormat color, VkFormat depth,
                                             bool over, uint32_t samples, bool both, bool layered) {
    uint64_t key = Hash(hlsl, std::strlen(hlsl), uint64_t(color) << 32 | uint64_t(samples > 1 ? samples : 0) << 24 |
                                                     uint64_t(depth) << 1 | (over ? 1 : 0));
    key = Hash(ps_entry, std::strlen(ps_entry), key);
    if (both) key ^= kBothSalt * (layered ? 3 : 1);
    if (auto it = pipelines_.find(key); it != pipelines_.end()) return it->second;
    uint64_t hv, hp;
    VkShaderModule vs = Module(hlsl, "vs", vkshader::Stage::Vertex, hv);
    VkShaderModule ps = Module(both && layered ? BothPassHlsl(hlsl, ps_entry) : hlsl, ps_entry, vkshader::Stage::Pixel, hp);
    VkPipeline pipe = VK_NULL_HANDLE;
    if (vs && ps) {
        VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
        st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        st[0].module = vs;
        st[0].pName = "main";
        st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        st[1].module = ps;
        st[1].pName = "main";
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.lineWidth = 1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VkSampleCountFlagBits(samples);
        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        ds.depthTestEnable = ds.depthWriteEnable = depth != VK_FORMAT_UNDEFINED;
        ds.depthCompareOp = VK_COMPARE_OP_ALWAYS;
        VkPipelineColorBlendAttachmentState ba{};
        ba.colorWriteMask = 0xF;
        if (over) {
            ba.blendEnable = VK_TRUE;
            ba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
            ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        }
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = color != VK_FORMAT_UNDEFINED ? 1 : 0;
        cb.pAttachments = &ba;
        VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dy.dynamicStateCount = 2;
        dy.pDynamicStates = dyn;
        VkPipelineRenderingCreateInfoKHR rinfo{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR};
        rinfo.colorAttachmentCount = cb.attachmentCount;
        rinfo.pColorAttachmentFormats = &color;
        rinfo.depthAttachmentFormat = depth;
        rinfo.stencilAttachmentFormat = HasStencil(depth) ? depth : VK_FORMAT_UNDEFINED;
        rinfo.viewMask = both ? 3 : 0;
        VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, dynamic_ ? &rinfo : nullptr};
        if (!dynamic_) pi.renderPass = Pass(color, depth, false, samples);
        if (fovea_ok_) pi.flags |= VK_PIPELINE_CREATE_RENDERING_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR;
        pi.stageCount = 2;
        pi.pStages = st;
        pi.pVertexInputState = &vi;
        pi.pInputAssemblyState = &ia;
        pi.pViewportState = &vp;
        pi.pRasterizationState = &rs;
        pi.pMultisampleState = &ms;
        pi.pDepthStencilState = &ds;
        pi.pColorBlendState = &cb;
        pi.pDynamicState = &dy;
        pi.layout = layout_;
        if (vkCreateGraphicsPipelines(dev_, cache_, 1, &pi, nullptr, &pipe) != VK_SUCCESS) pipe = VK_NULL_HANDLE;
    }
    pipelines_[key] = pipe;
    return pipe;
}

VkPipeline VulkanBackend::EnsurePipeline(const PsoKey& k, VkShaderModule vs, VkShaderModule ps) {
    uint64_t h = Hash(&k, sizeof(k));
    if (auto it = pipelines_.find(h); it != pipelines_.end()) return it->second;
    used_keys_.push_back(k);
    {
        std::lock_guard<std::mutex> lock(warm_mu_);
        if (auto it = warm_.find(h); it != warm_.end()) return pipelines_[h] = it->second;
    }
    perf::Scope timed(perf::kPipeline);
    return pipelines_[h] = MakePipeline(k, vs, ps, PassOf(k));
}

VkRenderPass VulkanBackend::PassOf(const PsoKey& k) {
    if (dynamic_) return VK_NULL_HANDLE;
    return Pass(k.has_rt ? VkFormat(k.rtfmt) : VK_FORMAT_UNDEFINED, k.has_ds ? depth_fmt_ : VK_FORMAT_UNDEFINED,
                false, std::max(k.msaa & 0xFF, 1u));
}

// the pipelines earlier runs drew with, made on a thread while the game starts: each made as it was first drawn with
// held a frame up. Their keys are in shadercache/pipelines.keys, their shaders in the cache by the keys' hashes
constexpr uint32_t kKeysMagic = 0x31595350;  // "PSY1"
constexpr uint32_t kBothKeysMagic = 0x32595350;  // "PSY2": with both eyes' among them, which a build before them can't read
void VulkanBackend::WarmPipelines() {
    if (std::filesystem::exists(app::ExeDir() / "dev_nowarm")) return;
    std::ifstream f(app::ExeDir() / "shadercache" / "pipelines.keys", std::ios::binary);
    uint32_t head[4] = {};
    if (!f.read(reinterpret_cast<char*>(head), sizeof(head)) || (head[0] != kKeysMagic && head[0] != kBothKeysMagic) || head[1] != sizeof(PsoKey) ||
        head[2] != uint32_t(depth_fmt_) || head[3] > 8192)
        return;
    warm_keys_.resize(head[3]);
    if (!f.read(reinterpret_cast<char*>(warm_keys_.data()), std::streamsize(head[3] * sizeof(PsoKey)))) {
        warm_keys_.clear();
        return;
    }
    std::vector<VkRenderPass> passes;  // (made here: the passes' map is this thread's)
    for (const PsoKey& k : warm_keys_) passes.push_back(PassOf(k));
    std::thread([this, passes = std::move(passes)] {
        const auto t0 = std::chrono::steady_clock::now();
        uint32_t made = 0, gone = 0;
        auto module = [&](uint64_t hash) {
            {
                std::lock_guard<std::mutex> lock(warm_mu_);
                if (auto it = warm_modules_.find(hash); it != warm_modules_.end()) return it->second;
            }
            std::vector<uint32_t> spirv;
            VkShaderModule m = VK_NULL_HANDLE;
            if (!vkshader::Load(hash, spirv)) return m;
            VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            ci.codeSize = spirv.size() * 4;
            ci.pCode = spirv.data();
            if (vkCreateShaderModule(dev_, &ci, nullptr, &m) != VK_SUCCESS) return VkShaderModule(VK_NULL_HANDLE);
            std::lock_guard<std::mutex> lock(warm_mu_);
            return warm_modules_[hash] = m;
        };
        for (size_t i = 0; i < warm_keys_.size(); i++) {
            const PsoKey& k = warm_keys_[i];
            if ((k.msaa & kBothKey) && !both_ok_) continue;  // (both eyes' pipelines, from a run that drew so)
            VkShaderModule vs = module(k.vs), ps = module(k.ps);
            VkPipeline p = vs && ps ? MakePipeline(k, vs, ps, passes[i]) : VK_NULL_HANDLE;
            if (!p) {
                gone++;
                continue;
            }
            made++;
            std::lock_guard<std::mutex> lock(warm_mu_);
            warm_[Hash(&k, sizeof(k))] = p;
        }
        LOGR("vulkan: %u pipelines made ahead in %.0f ms, %u no longer there", made,
             std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), gone);
    }).detach();
}

VkPipeline VulkanBackend::MakePipeline(const PsoKey& k, VkShaderModule vs, VkShaderModule ps, VkRenderPass pass) {
    VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                             {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = vs;
    st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    st[1].module = ps;
    st[1].pName = "main";
    // the attributes at their register's location, as vk_shader.cpp numbers the inputs
    VkVertexInputBindingDescription vb[16];
    VkVertexInputAttributeDescription va[16];
    uint32_t na = 0;
    for (uint32_t i = 0; i < k.buffers; i++) vb[i] = {i, k.strides[i], VK_VERTEX_INPUT_RATE_VERTEX};
    for (uint32_t r = 0; r < 16; r++) {
        if (!((k.regs >> r) & 1)) continue;
        uint32_t e = k.elements[r];
        va[na++] = {r, (e >> 8) & 0xFF, VertexFormat(e & 0xFF), e >> 16};
    }
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = k.buffers;
    vi.pVertexBindingDescriptions = vb;
    vi.vertexAttributeDescriptionCount = na;
    vi.pVertexAttributeDescriptions = va;
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    Topology topo = Topology(k.topo & 0xF);
    bool strip = k.topo >> 4;
    ia.topology = topo == Topology::Points ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST
                  : topo == Topology::Lines ? (strip ? VK_PRIMITIVE_TOPOLOGY_LINE_STRIP : VK_PRIMITIVE_TOPOLOGY_LINE_LIST)
                                            : (strip ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    constexpr uint32_t kFillWireframe = 0x1B01;
    rs.polygonMode = k.fill == kFillWireframe && feats_.fillModeNonSolid ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    rs.cullMode = k.cull ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    rs.frontFace = k.ccw ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
    rs.depthBiasEnable = k.zbias;  // (how much: SetBias)
    rs.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VkSampleCountFlagBits(std::max(k.msaa & 0xFF, 1u));
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = k.zen;
    ds.depthWriteEnable = k.zwrite;
    ds.depthCompareOp = Cmp(k.zfunc);
    ds.stencilTestEnable = k.sten;
    VkStencilOpState so{StencilOp(k.sfail), StencilOp(k.spass), StencilOp(k.szfail), Cmp(k.sfunc), k.smask, k.swmask, 0};
    ds.front = ds.back = so;
    VkPipelineColorBlendAttachmentState ba{};
    ba.blendEnable = k.blend;
    ba.srcColorBlendFactor = Blend(k.src, false);
    ba.dstColorBlendFactor = Blend(k.dst, false);
    ba.colorBlendOp = BlendOp(k.op);
    ba.srcAlphaBlendFactor = Blend(k.src, true);
    ba.dstAlphaBlendFactor = Blend(k.dst, true);
    ba.alphaBlendOp = BlendOp(k.op);
    ba.colorWriteMask = k.wmask;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = k.has_rt ? 1 : 0;
    cb.pAttachments = &ba;
    VkDynamicState dyn[6] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_BLEND_CONSTANTS,
                             VK_DYNAMIC_STATE_STENCIL_REFERENCE, VK_DYNAMIC_STATE_DEPTH_BIAS,
                             VK_DYNAMIC_STATE_FRAGMENT_SHADING_RATE_KHR};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dy.dynamicStateCount = shading_rate_ ? 6 : 5;
    dy.pDynamicStates = dyn;
    VkFormat color = VkFormat(k.rtfmt);
    VkPipelineRenderingCreateInfoKHR rinfo{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR};
    rinfo.colorAttachmentCount = cb.attachmentCount;
    rinfo.pColorAttachmentFormats = &color;
    rinfo.depthAttachmentFormat = k.has_ds ? depth_fmt_ : VK_FORMAT_UNDEFINED;
    rinfo.stencilAttachmentFormat = k.has_ds && HasStencil(depth_fmt_) ? depth_fmt_ : VK_FORMAT_UNDEFINED;
    rinfo.viewMask = k.msaa & kBothKey ? 3 : 0;
    VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, dynamic_ ? &rinfo : nullptr};
    pi.renderPass = pass;
    if (fovea_ok_) pi.flags |= VK_PIPELINE_CREATE_RENDERING_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR;
    pi.stageCount = 2;
    pi.pStages = st;
    pi.pVertexInputState = &vi;
    pi.pInputAssemblyState = &ia;
    pi.pViewportState = &vp;
    pi.pRasterizationState = &rs;
    pi.pMultisampleState = &ms;
    pi.pDepthStencilState = &ds;
    pi.pColorBlendState = &cb;
    pi.pDynamicState = &dy;
    pi.layout = layout_;
    VkPipeline pipe = VK_NULL_HANDLE;
    perf::Scope timed(perf::kPipeline);
    if (vkCreateGraphicsPipelines(dev_, cache_, 1, &pi, nullptr, &pipe) != VK_SUCCESS) {
        LOGE("vulkan: pipeline creation failed");
        pipe = VK_NULL_HANDLE;
    }
    return pipe;
}

VkSampler VulkanBackend::Sampler(const VkSamplerCreateInfo& ci) {
    uint64_t key = Hash(&ci.magFilter, sizeof(VkSamplerCreateInfo) - offsetof(VkSamplerCreateInfo, magFilter));
    if (auto it = samplers_.find(key); it != samplers_.end()) return it->second;
    VkSampler s = VK_NULL_HANDLE;
    vkCreateSampler(dev_, &ci, nullptr, &s);
    samplers_[key] = s;
    return s;
}

// fixed border colours only: the console's nearest
VkBorderColor Border(uint32_t argb) {
    if ((argb >> 24) < 128) return VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    uint32_t sum = ((argb >> 16) & 255) + ((argb >> 8) & 255) + (argb & 255);
    return sum >= 384 ? VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE : VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
}

VkSampler VulkanBackend::StageSampler(const State& s, int i, const DrawTextures& stages, bool clamp) {
    VkSamplerCreateInfo sd{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    const auto& t = s.tss[size_t(i)];
    uint32_t mag = t[kTssMagFilter], min = t[kTssMinFilter], mip = t[kTssMipFilter];
    auto lin = [](uint32_t f) { return f >= kTexfLinear; };
    // an HD pack image: its mips used even where the game's texture had none (or the game set no mip filter), else a
    // 1024 image drawn small speckles (headset shot 2026-11-24, a roof panel)
    if (stages.hd[i] && lin(min)) mip = kTexfLinear;
    bool filterable = stages.fmt[i] != VK_FORMAT_R32_SFLOAT || r32f_linear_;
    sd.minFilter = lin(min) && filterable ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    sd.magFilter = lin(mag) && filterable ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    sd.mipmapMode = mip == kTexfLinear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    bool anisotropic = min == kTexfAnisotropic || mag == kTexfAnisotropic;
    uint32_t an = anisotropic ? std::max<uint32_t>(t[kTssMaxAnisotropy], 1) : 1;
    uint32_t aniso = app::Get().aniso;
    bool mipped = mip && stages.levels[i] > 1;
    if (aniso && lin(min) && mipped && !stages.info[i].shadow) an = aniso;
    if (an > 1 && feats_.samplerAnisotropy) {
        sd.anisotropyEnable = VK_TRUE;
        sd.maxAnisotropy = std::min(float(an), props_.limits.maxSamplerAnisotropy);
    }
    uint32_t u = t[kTssAddressU], v = t[kTssAddressV];
    sd.addressModeU = Address(clamp && u == kTaddressWrap ? kTaddressClamp : u);
    sd.addressModeV = Address(clamp && v == kTaddressWrap ? kTaddressClamp : v);
    sd.addressModeW = Address(t[kTssAddressW]);
    float limit = props_.limits.maxSamplerLodBias;
    sd.mipLodBias = std::clamp(Bits(t[kTssMipLodBias]), -limit, limit);
    sd.minLod = std::min(float(t[kTssMaxMipLevel]), float(stages.levels[i] - 1));
    sd.maxLod = mip ? VK_LOD_CLAMP_NONE : sd.minLod;
    sd.borderColor = Border(t[kTssBorderColor]);
    if (stages.info[i].shadow) {
        // the console tests texel OP r, Vulkan r OP texel
        static const uint8_t swap[8] = {0, 4, 2, 6, 1, 5, 3, 7};
        bool linear = (lin(min) || lin(mag)) && depth_linear_;
        sd.minFilter = sd.magFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        sd.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sd.compareEnable = VK_TRUE;
        sd.compareOp = VkCompareOp(swap[CmpIndex(s.rs[kRsShadowFunc])]);
        sd.anisotropyEnable = VK_FALSE;
        sd.maxAnisotropy = 1;
    }
    return Sampler(sd);
}

// ---- targets

Target* VulkanBackend::FindTarget(const Surface& s, bool depth) {
    if (!s.header) return nullptr;
    uint32_t data = mem::VirtualFromPhysical(s.data), gw, gh;
    SurfaceSize(s, gw, gh);
    auto it = targets_.find(TargetMapKey(data, depth));
    if (it == targets_.end() || it->second.gw != gw || it->second.gh != gh) return nullptr;
    return &it->second;
}

void VulkanBackend::ReleaseTarget(std::unordered_map<uint64_t, Target>::iterator it) {
    if (draw_rt_ == &it->second) draw_rt_ = nullptr;
    if (draw_ds_ == &it->second) draw_ds_ = nullptr;
    Retire(it->second.img);
    Retire(it->second.fb);
    Retire(it->second.spare);
    targets_.erase(it);
}

Target* VulkanBackend::EnsureTarget(const Surface& s, bool depth) {
    if (!s.header) return nullptr;
    uint32_t data = mem::VirtualFromPhysical(s.data), gw, gh;
    SurfaceSize(s, gw, gh);
    uint64_t key = TargetMapKey(data, depth);
    auto it = targets_.find(key);
    if (it != targets_.end() && it->second.gw == gw && it->second.gh == gh) return &it->second;
    if (it != targets_.end()) ReleaseTarget(it);
    Target t;
    t.depth = depth;
    t.gw = gw;
    t.gh = gh;
    // (the scope's view at the game's own size: its picture is small in the eye)
    const bool scope = eye_ == stereo::kScopeEye;
    // (Lean: the view and its small copies; shadow maps and the like keep the scale)
    const bool view = stereo_ && uint64_t(gw) * guest_h_ == uint64_t(gh) * guest_w_;
    float sx = scope ? 1.0f : view ? scale_x_ : scale_, sy = scope ? 1.0f : scale_;
    // the glow's and the blur's small targets at the game's own size, as blackVR has them on the Quest (MIT, Daniele
    // Pusceddu): ten times fewer pixels in each of their dozen passes, and no wide taps
    if (view && gw < guest_w_ && Lean('g')) sx = sy = 1.0f, t.fixed = true;
    if (scope) t.fixed = true;
    t.w = std::max(1u, uint32_t(std::lround(gw * sx)));
    t.h = std::max(1u, uint32_t(std::lround(gh * sy)));
    {
        static std::set<std::array<uint32_t, 5>> told;
        if (told.size() < 64 && told.insert({gw, gh, t.w, t.h, depth}).second)
            LOGR("vulkan: target %ux%u of the game's at %ux%u%s", gw, gh, t.w, t.h, depth ? ", depth" : "");
    }
    VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                              (depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    // MSAA on the frame's own size only: the glow's and the blur's small targets and the shadow maps stay as they are
    // (blackVR's way: MIT, Daniele Pusceddu)
    const uint32_t samples = gw == guest_w_ && gh == guest_h_ ? msaa_ : 1;
    if (!CreateImage(t.img, depth ? depth_fmt_ : kBgra, t.w, t.h, 1, both_ ? 2 : 1, 1, usage,
                     both_ ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D, false, samples)) {
        LOGE("vulkan: no %ux%u target", t.w, t.h);
        return nullptr;
    }
    // a new target starts cleared
    Transition(t.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (depth) {
        VkClearDepthStencilValue one{1, 0};
        VkImageSubresourceRange r{VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT | (t.img.stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0)), 0, 1, 0, t.img.layers};
        vkCmdClearDepthStencilImage(Cb(), t.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &one, 1, &r);
    } else {
        VkClearColorValue black{};
        VkImageSubresourceRange r{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, t.img.layers};
        vkCmdClearColorImage(Cb(), t.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &r);
    }
    t.data = data;
    t.bytes = depth ? gw * gh * 4 : GuestPitch(gw) * gh;
    t.epoch = DirtyEpoch(data);
    t.sig = MemSig(data, t.bytes);
    Target& ref = targets_[key];
    ref = std::move(t);
    return &ref;
}

// BGRA pixels into a new w x h image, left readable
bool VulkanBackend::PixelImage(Image& im, const std::vector<uint8_t>& px, uint32_t pitch, uint32_t w, uint32_t h) {
    if (!CreateImage(im, kBgra, w, h, 1, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                     VK_IMAGE_VIEW_TYPE_2D))
        return false;
    Alloc a = Upload(VkDeviceSize(w) * h * 4, 16);
    if (!a.cpu) return false;
    for (uint32_t y = 0; y < h; y++) std::memcpy(a.cpu + size_t(y) * w * 4, &px[size_t(y) * pitch], w * 4);
    Transition(im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy c{a.off, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {w, h, 1}};
    vkCmdCopyBufferToImage(Cb(), a.buf, im.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    Transition(im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return true;
}

// CPU pixels of a colour surface into its target, scaled; after a Sync only the changed ones, over the picture
void VulkanBackend::UploadTarget(Target& t, const Surface& s) {
    TextureDesc d;
    if (!DescribeSurface(s, d) && !Describe(s.header, d)) return;
    if (Format(d.format).depth) return;
    std::vector<uint8_t> px;
    uint32_t pitch;
    bool over = !t.drawn && d.width == t.gw && d.height == t.gh && t.read.size() == size_t(t.gw) * t.gh * 4;
    if (over) {
        pitch = t.gw * 4;
        px = LatchCpuChanges(t);
    } else {
        DecodeLevel(d, 0, 0, static_cast<const uint8_t*>(kernel::HostPtr(d.data)), nullptr, px, pitch);
    }
    Image tex;
    if (!PixelImage(tex, px, pitch, d.width, d.height)) return;
    float uv[4] = {0, 0, 1, 1};
    Blit(t.img, {{0, 0}, {t.w, t.h}}, tex, uv, {.alpha = true, .over = over});
    Retire(tex);
    t.epoch = DirtyEpoch(t.data);
    t.sig = MemSig(t.data, t.bytes);
}

// src over the rect of dst through the blit shader: its constants first, then the rendering
void VulkanBackend::Blit(Image& dst, const VkRect2D& to, Image& src, const float uvrect[4], const BlitOptions& o) {
    float c[8] = {uvrect[0], uvrect[1], uvrect[2], uvrect[3], o.gamma ? 1.0f : 0.0f, o.alpha ? 1.0f : 0.0f,
                  float(o.taps), o.mul};
    Alloc cb = Constants(c, sizeof(c));
    VkPipeline pipe = FullScreenPipeline(kBlitHlsl, "psmain", dst.fmt, VK_FORMAT_UNDEFINED, o.over, dst.samples, dst.both, src.both);
    if (!pipe) return;
    Transition(src, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    Transition(lut_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    // (both eyes' picture into a plain one: the left's)
    const VkImageView views[4] = {dst.both ? src.view : src.Of(0), lut_.view, VK_NULL_HANDLE, VK_NULL_HANDLE};
    const VkSampler samplers[4] = {linear_, point_, point_, point_};
    VkDescriptorSet set = Set(views, samplers);
    BeginRender(&dst, nullptr);
    vkCmdBindPipeline(Cb(), VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    BindSet(set, cb.off, cb.off);
    SetViewport(float(to.offset.x), float(to.offset.y), float(to.extent.width), float(to.extent.height));
    SetScissor(0, 0, int32_t(dst.w), int32_t(dst.h));
    vkCmdDraw(Cb(), 3, 1, 0, 0);
}

// ---- MSAA (user 2026-12-26: pcvr first). The frame's own colour and depth hold 2 or 4 samples a pixel; everything that
// reads them (the glow, the blur, the final colours, the lighting, the scope, the headset's image) takes a one sample
// copy, made when first asked for and kept until the next write. After blackVR's (MIT, Daniele Pusceddu)

uint32_t VulkanBackend::MsaaWanted() {
#if defined(__ANDROID__)
    if (!stereo::MsaaHere()) return 1;  // (the quest: only with both eyes in one pass: MSAA.md)
    const uint32_t aa = game::Opt().anti_aliasing;
    return aa == 3 ? 2 : aa == 4 ? 4 : 1;
#else
    const uint32_t aa = game::Opt().anti_aliasing;
    return aa == 3 ? 2 : aa == 4 ? 4 : 1;
#endif
}

// the count asked for, or the next under it that the gpu has for the frame's colour and depth
uint32_t VulkanBackend::Samples(uint32_t want) {
    auto has = [&](VkFormat f, VkImageUsageFlags usage, uint32_t n) {
        VkImageFormatProperties p{};
        return vkGetPhysicalDeviceImageFormatProperties(pd_, f, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                                                        usage | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                                            VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                                        0, &p) == VK_SUCCESS && (p.sampleCounts & n);
    };
    uint32_t n = want;
    while (n > 1 && !(has(kBgra, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, n) &&
                      has(depth_fmt_, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, n)))
        n /= 2;
    if (want > 1 || msaa_ > 1) LOGR("vulkan: MSAA %ux (asked %u)", n, want);
    return std::max(n, 1u);
}

void VulkanBackend::SetMsaa() {
    msaa_ = Samples(msaa_set_ = MsaaWanted());
    world_ms_ = 1;
    if (dynamic_ && both_ok_ && stereo_ && Lean('k') && Lean('c')) std::swap(msaa_, world_ms_);
}

// does a rendering begun on these two now take the samples: the eyes' own, both cleared whole, so nothing's loaded
bool VulkanBackend::WorldMs(const Image* c, const Image* d) const {
    return world_ms_ > 1 && c && d && c->both && d->both && c->samples == 1 && d->samples == 1 && c->w * c->h >= 1000000 &&
           c->w == d->w && c->h == d->h && c->clear && (d->clear & 1) && (!d->stencil || (d->clear & 2));
}

// the samples a pixel a draw on these two has, in the rendering under way or the one it'd begin
uint32_t VulkanBackend::RendSamples(const Image* c, const Image* d) const {
    if (rendering_ && c == rend_color_ && d == rend_depth_) return std::max(rend_ms_, c ? c->samples : d ? d->samples : 1u);
    if (WorldMs(c, d)) return world_ms_;
    return c ? c->samples : d ? d->samples : 1;
}

// a multisampled depth's first samples into its copy
bool VulkanBackend::DepthFlat(Target& t) {
    Alloc cb = Constants(nullptr, 0);
    VkPipeline pipe = FullScreenPipeline(kDepthMsHlsl, "psms", VK_FORMAT_UNDEFINED, depth_fmt_, false, 1, t.img.both, t.img.both);
    if (!pipe || !cb.buf) return false;
    Transition(t.img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    const VkImageView views[4] = {t.img.view, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE};
    const VkSampler samplers[4] = {point_, point_, point_, point_};
    VkDescriptorSet set = Set(views, samplers);
    BeginRender(nullptr, &t.fb);
    vkCmdBindPipeline(Cb(), VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    BindSet(set, cb.off, cb.off);
    SetViewport(0, 0, float(t.w), float(t.h));
    SetScissor(0, 0, int32_t(t.w), int32_t(t.h));
    vkCmdDraw(Cb(), 3, 1, 0, 0);
    EndRender("depth flat");
    return true;
}

// a multisampled picture's copy of one sample
bool VulkanBackend::CopyImage(Image& to, const Image& of) {
    return to || CreateImage(to, of.fmt, of.w, of.h, 1, of.layers, 1,
                             VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                 (of.depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : Lean('e') ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0),
                             of.both ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D);
}

// 0 no, 1 alpha blended, 2 added
uint32_t VulkanBackend::Trades(const State& s, const Assembled& a) const {
    constexpr uint32_t kSrcAlpha = 0x302, kInvSrcAlpha = 0x303, kOne = 1, kAdd = 0x8006, kFloat4 = 2;
    const Target* t = draw_rt_;
    if (!Lean('y') || !dynamic_ || !t || !t->img.both || t->img.samples != 1 || t->gw != guest_w_ || t->gh != guest_h_) return 0;
    TextureDesc d;
    if (!s.textures[0] || !Describe(s.textures[0], d) || d.cube || d.depth != 1 || Format(d.format).depth || t->data != d.data) return 0;
    if (s.transforms[4][0] != 0 || s.transforms[4][1] >= 1.0f || s.rs[kRsZEnable] || s.rs[kRsStencilEnable] || SimpleState(s, kMAlphaTestEnable) ||
        SimpleState(s, kMColorWriteEnable) != 0x10101 || !SimpleState(s, kMBlendEnable) || SimpleState(s, kMSrcBlend) != kSrcAlpha ||
        SimpleState(s, kMBlendOp) != kAdd || s.scissor_count)
        return 0;
    const uint32_t dst = SimpleState(s, kMDestBlend);
    if (dst != kInvSrcAlpha && dst != kOne) return 0;
    // one triangle over all of it
    const auto& v = s.viewport;
    if (v.x || v.y || v.w != guest_w_ || v.h != guest_h_ || a.topology != Topology::Triangles || a.strip || a.index_count || a.draw_count != 3 ||
        a.buffer_count != 1 || !(a.regs & 1) || a.elements[0].format != kFloat4 || a.elements[0].buffer)
        return 0;
    const float W = float(guest_w_ * 2), H = float(guest_h_ * 2), want[3][4] = {{0, 0, 0, 1}, {W, 0, 0, 1}, {0, H, 0, 1}};
    for (int i = 0; i < 3; i++)
        if (std::memcmp(a.buffers[0].src + size_t(i) * a.buffers[0].stride + a.elements[0].offset, want[i], 16)) return 0;
    return dst == kOne ? 2 : 1;
}

// a copy of the target to read: while drawing to it, or of a multisampled one
Image* VulkanBackend::Feedback(Target& t) {
    if (traded_ && &t == draw_rt_) return &t.fb;
    if (trade_ && &t == draw_rt_) {
        constexpr VkImageUsageFlags kAll = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        if (t.fb && !t.fb.attach) Retire(t.fb);
        if (t.fb || CreateImage(t.fb, t.img.fmt, t.w, t.h, 1, t.img.layers, 1, kAll, VK_IMAGE_VIEW_TYPE_2D_ARRAY)) {
            if (t.img.clear) FlushClear(t.img);
            EndRender("traded");
            std::swap(t.img, t.fb);
            t.img.junk = traded_ = true;
            Transition(t.fb, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            trades_++;
            return &t.fb;
        }
        trade_ = false;
    }
    if (t.img.samples > 1) {
        if (t.img.clear) FlushClear(t.img), t.img.flat = false;
        if (rendering_ && ((resolving_ && rend_color_ == &t.img) || (resolving_depth_ && rend_depth_ == &t.img))) EndRender("its copy");
        t.img.copy = &t.fb, t.img.spare = &t.spare, t.img.copy_read = true;
        t.img.copy_out = draw_no_;
        if (t.img.pass < 32) want_copy_[std::clamp(eye_, 0, 2)][t.depth][t.img.pass] = true;
        if (t.fb && t.img.flat) {
            Transition(t.fb, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            return &t.fb;
        }
        if (!CopyImage(t.fb, t.img)) return nullptr;
        resolves_++;
        if (t.depth) {
            if (!DepthFlat(t)) return nullptr;
        } else {
            Transition(t.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            Transition(t.fb, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkImageResolve r{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, t.img.layers}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, t.img.layers}, {0, 0, 0},
                             {t.w, t.h, 1}};
            vkCmdResolveImage(Cb(), t.img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t.fb.image,
                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
        }
        Transition(t.fb, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        t.img.flat = true;
        return &t.fb;
    }
    if (!t.fb && !CreateImage(t.fb, t.img.fmt, t.w, t.h, 1, t.img.layers, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                              t.img.both ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D))
        return nullptr;
    Transition(t.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    Transition(t.fb, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageAspectFlags aspect = t.depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    VkImageCopy c{{aspect, 0, 0, t.img.layers}, {0, 0, 0}, {aspect, 0, 0, t.img.layers}, {0, 0, 0}, {t.w, t.h, 1}};
    vkCmdCopyImage(Cb(), t.img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t.fb.image,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    Transition(t.fb, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return &t.fb;
}

void VulkanBackend::LightKeep(const float* eye_m, const State& s, GuestExtent size, Target* rt, Target* ds) {
    // (every world draw's, the last before the pass wins: user 2026-12-17, an orange flicker as a level loaded, the
    // first draw's camera kept)
    // (the eye's own image only: the game draws the world again into a quarter-size copy, 522x392 by a 2088x1566 eye,
    // for its glow; kept, it took the pass every other frame: the light flashed on and off, user 2026-12-17)
    if (!rt || !ds || rt->w != ds->w || rt->h != ds->h || rt->w < 800) return;
    const int e = eye_ & 1;
    if (light_pending_[e] && rt == light_rt_[e]) return;
    // once an eye a frame (user 2026-12-17: the ground's blue spiked now and then: lit twice, at the depth clear for the
    // gun and again after world draws that followed it; measured, blue 22 -> 34 with red unchanged)
    if (light_done_[e] == light_frame_) return;  // (its first world draw: the last one's camera varied frame to frame, the game draws parts of the world through other projections: the light flickered, user 2026-12-17)
    const float* P = s.transforms[kTsProjection].data();
    const auto& v = s.viewport;
    float pc[16], vpc[16], m[16];
    Transpose(P, pc);
    float vpm[16] = {float(v.w) / size.w, 0, 0, 0, 0, float(v.h) / size.h, 0, 0, 0, 0, v.max_z - v.min_z, 0,
                     (2.0f * v.x + v.w) / size.w - 1, 1 - (2.0f * v.y + v.h) / size.h, v.min_z, 1};
    Transpose(vpm, vpc);
    Mul4(vpc, pc, m);
    Mul4(eye_m, m, m);
    if (!Invert4(m, light_inv_[e])) return;
    std::memcpy(light_fwd_[e], m, sizeof(m));
    std::memcpy(light_v_[e], s.transforms[kTsView].data(), sizeof(light_v_[e]));
    std::memcpy(light_vp_[e], g_host_vp, sizeof(light_vp_[e]));
    light_rt_[e] = rt, light_ds_[e] = ds;
    light_pending_[e] = true;
}

// the game's blended world draws that leave the depth alone (smoke, light shafts): the range's glass goes before them
static bool RangeAfter(const State& s) { return SimpleState(s, kMBlendEnable) && !SimpleState(s, kMZWriteEnable); }

void VulkanBackend::LightPass(int e) {
    if (!light_pending_[e]) return;
    light_pending_[e] = false;
    light_done_[e] = light_frame_;
    Target* rt = light_rt_[e];
    Target* ds = light_ds_[e];
    if (!rt || !ds || rt->w != ds->w || rt->h != ds->h || !rt->img || !ds->img) return;
    static const bool off = std::filesystem::exists(app::ExeDir() / "dev_nolighting");
    static const bool debug = std::filesystem::exists(app::ExeDir() / "dev_lightingdebug");
    static const bool debug_points = std::filesystem::exists(app::ExeDir() / "dev_lightpoints");  // the point lights alone, a quarter
    if (off || !::game::Opt().vr_lighting) return;  // (VR GRAPHICS: LIGHTING, user 2026-12-20)
    if (light_level_ <= 0) return;  // (the governor's off)
    // the sky's light, this level's own, once a frame: both eyes the same
    float k[100] = {};
    std::memcpy(k, light_inv_[e], 64);
    std::memcpy(k + 16, light_fwd_[e], 64);
    std::memcpy(k + 32, light_vp_[e], 16);
    const float* V = light_v_[e];
    const float eye[3] = {-(V[12] * V[0] + V[13] * V[1] + V[14] * V[2]), -(V[12] * V[4] + V[13] * V[5] + V[14] * V[6]),
                          -(V[12] * V[8] + V[13] * V[9] + V[14] * V[10])};
    static float sky_dir[3], sky_rgb[3], sky_shade = 1;
    static ::game::SceneLight lights[4];
    static int light_count = 0;
    static uint64_t asked = ~0ull;
    if (asked != light_frame_) {
        asked = light_frame_;
        ::game::SkyLight(sky_dir, sky_rgb, sky_shade);
        light_count = ::game::SceneLights(eye, lights, light_level_ >= 3 ? 4 : light_level_ == 2 ? 3 : 2);
    }
    if (light_fade_ <= 0 && !light_count) return;  // (play not settled yet)
    float lv[3];
    for (int j = 0; j < 3; j++) lv[j] = sky_dir[0] * V[j] + sky_dir[1] * V[4 + j] + sky_dir[2] * V[8 + j];
    float ll = std::sqrt(lv[0] * lv[0] + lv[1] * lv[1] + lv[2] * lv[2]);
    for (int j = 0; j < 3; j++) k[36 + j] = lv[j] / (ll > 0 ? ll : 1);
    k[39] = light_fade_;
    std::memcpy(k + 40, sky_rgb, 12);
    k[43] = sky_shade;
    // (always small with the governor, user 2026-12-17: full was too dear. dev_lightfull: full, to compare)
    static const bool full = std::filesystem::exists(app::ExeDir() / "dev_lightfull");
    const bool half = !full;
    const uint32_t div = light_level_ >= 2 ? 2 : 3;
    k[44] = 0.55f, k[45] = 8.0f, k[46] = debug ? 1.0f : debug_points ? 2.0f : 0.0f, k[47] = float(light_level_);
    k[51] = float(light_count);
    for (int i = 0; i < light_count; i++) {
        const ::game::SceneLight& l = lights[i];
        for (int j = 0; j < 3; j++) k[52 + i * 4 + j] = l.pos[0] * V[j] + l.pos[1] * V[4 + j] + l.pos[2] * V[8 + j] + V[12 + j];
        k[52 + i * 4 + 3] = l.reach * kUnitsPerMetre;
        std::memcpy(k + 68 + i * 4, l.rgb, 12);
        k[68 + i * 4 + 3] = l.core * kUnitsPerMetre;
        k[84 + i * 4] = l.wrap, k[84 + i * 4 + 1] = l.shadows ? 1.0f : 0.0f;
    }
    Alloc cb = Constants(k, sizeof(k));
    static const std::string ms_hlsl = std::string("#define MS 1\n") + kLightHlsl;
    const bool ms = half && rt->img.samples > 1 && ds->img.samples == rt->img.samples && feats_.sampleRateShading;
    VkPipeline pipe = FullScreenPipeline(ms ? ms_hlsl.c_str() : kLightHlsl, half ? "pslightup" : "pslight", rt->img.fmt, VK_FORMAT_UNDEFINED, false,
                                         rt->img.samples);
    VkPipeline hpipe = half ? FullScreenPipeline(kLightHlsl, "pslighthalf", VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_UNDEFINED, false)
                            : VK_NULL_HANDLE;
    if (!pipe || (half && !hpipe)) return;
    EndRender("light");
    Image* cc = nullptr;
    if (ms) {
        Image& m = light_ms_[e];
        if (m && (m.w < rt->w || m.h < rt->h || m.samples != rt->img.samples || m.fmt != rt->img.fmt)) Retire(m);
        if (!m && !CreateImage(m, rt->img.fmt, rt->w, rt->h, 1, 1, 1,
                               VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                               VK_IMAGE_VIEW_TYPE_2D, false, rt->img.samples))
            return;
        Transition(rt->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        Transition(m, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        const VkImageCopy c{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {rt->w, rt->h, 1}};
        vkCmdCopyImage(Cb(), rt->img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        Transition(m, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        cc = &m;
    } else {
        cc = Feedback(*rt);
        if (light_ms_[e]) Retire(light_ms_[e]);  // (MSAA off again: its memory back)
    }
    Image* dc = Feedback(*ds);
    if (!cc || !dc) return;
    if (ms) Transition(ds->img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    const VkSampler samplers[4] = {point_, point_, point_, point_};
    light_timed_ = true;
    if (half) {
        // the factor and its distance in the small image (made again when the eye's size changes)
        // (grown only, the GPU idle first: dynamic resolution changes the eyes' size often)
        const uint32_t hw = (rt->w + div - 1) / div, hh = (rt->h + div - 1) / div;
        const uint32_t mw = (rt->w + 1) / 2, mh = (rt->h + 1) / 2;  // (made for the largest of its sizes)
        Image& hi = light_half_[e];  // (each eye its own: one shared, the light flickered, user 2026-12-17)
        if (hi && (hi.w < mw || hi.h < mh)) vkDeviceWaitIdle(dev_), Destroy(hi);
        if (!hi && !CreateImage(hi, VK_FORMAT_R16G16B16A16_SFLOAT, mw, mh, 1, 1, 1,
                                         VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                                         VK_IMAGE_VIEW_TYPE_2D)) {
            light_timed_ = false;
            return;
        }
        k[48] = float(hw), k[49] = float(hh), k[50] = float(div);
        cb = Constants(k, sizeof(k));
        const VkImageView hv[4] = {ms ? dummy_[0].view : cc->view, dc->view, dummy_[0].view, VK_NULL_HANDLE};
        VkDescriptorSet hset = Set(hv, samplers);
        BeginRender(&hi, nullptr);
        vkCmdBindPipeline(Cb(), VK_PIPELINE_BIND_POINT_GRAPHICS, hpipe);
        BindSet(hset, cb.off, cb.off);
        SetViewport(0, 0, float(hw), float(hh));
        SetScissor(0, 0, int32_t(hw), int32_t(hh));
        vkCmdDraw(Cb(), 3, 1, 0, 0);
        EndRender("light half");
        Transition(hi, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    const VkImageView views[4] = {cc->view, dc->view, half ? light_half_[e].view : dummy_[0].view,
                                  ms ? ds->img.view : VK_NULL_HANDLE};
    VkDescriptorSet set = Set(views, samplers);
    BeginRender(&rt->img, nullptr);
    vkCmdBindPipeline(Cb(), VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    BindSet(set, cb.off, cb.off);
    SetViewport(0, 0, float(rt->w), float(rt->h));
    SetScissor(0, 0, int32_t(rt->w), int32_t(rt->h));
    vkCmdDraw(Cb(), 3, 1, 0, 0);
    EndRender("light done");
    light_timed_ = false;
    static int told = 0;
    if (told < 4)
        told++, LOGR("lighting: pass on %ux%u%s, quality %d, toward the light %.2f %.2f %.2f, colour %.2f %.2f %.2f, shade %.2f",
                     rt->w, rt->h, half ? div == 2 ? " at half" : " at a third" : "", light_level_, sky_dir[0], sky_dir[1], sky_dir[2],
                     sky_rgb[0], sky_rgb[1], sky_rgb[2], sky_shade);
    static int told_points = 0;
    if (light_count && e == 0 && told_points < 12)
        told_points++, LOGR("lighting: %d point lights, the first %.1f %.1f %.1f, %.2f %.2f %.2f, reach %.0f", light_count,
                            lights[0].pos[0], lights[0].pos[1], lights[0].pos[2], lights[0].rgb[0], lights[0].rgb[1],
                            lights[0].rgb[2], lights[0].reach);
}

// the pass does the point lights this frame (else a blast lights the world's draws as they're drawn: the Quest's way)
bool VulkanBackend::LightOn() const {
#if defined(__ANDROID__)
    return false;
#else
    static const bool off = std::filesystem::exists(app::ExeDir() / "dev_nolighting");
    return !off && light_level_ > 0 && ::game::Opt().vr_lighting;
#endif
}

// the lighting's governor: each second, by the gpu's own time against the headset's rate (60 off it). Late with the gpu
// near its limit: a step down (3 half size, 20 shadow steps; 2 fewer steps; 1 a third, fewer still; 0 off, blasts then
// lit as they're drawn). Room for the next step for 3 seconds: a step up, waited for longer each time one didn't hold.
// Late with the gpu idle is the cpu's doing: nothing here would help, it stays. A frame over 250 ms is a load or a
// pause: that second isn't measured
void VulkanBackend::LightGovern() {
#if defined(__ANDROID__)
    return;  // (no pass there)
#endif
    using clock = std::chrono::steady_clock;
    static clock::time_point start = clock::now(), last = start;
    static uint32_t frames = 0;
    static int held = 0;
    const auto now = clock::now();
    // dev_lightnogovern: held at its best, or at the step the file has in it (1 to 3)
    static const int hold = [] {
        std::ifstream f(app::ExeDir() / "dev_lightnogovern");
        int step = 3;
        if (!f) return 0;
        if (int v = 0; f >> v) step = std::clamp(v, 1, 3);
        return step;
    }();
    // play settled: 2 s of frames with the world drawn, then faded in over 1 s (loads, menus and films have none)
    static clock::time_point world_since = clock::now();
    if (frame_world_ == 0) {
        static int told = 0;
        if (light_fade_ > 0 && told < 40) told++, LOGR("lighting: reset, a present with no world (fade was %.2f)", light_fade_);
        world_since = clock::now();
    }
    light_fade_ = std::clamp(std::chrono::duration<float>(clock::now() - world_since).count() - 2.0f, 0.0f, 1.0f);

    if (hold) {
        light_level_ = hold;
        start = last = now, frames = 0, held = 0;
        return;
    }
    if (now - last > std::chrono::milliseconds(250)) start = now, frames = 0;
    last = now;
    frames++;
    if (now - start < std::chrono::seconds(1)) return;
    const float fps = float(frames) / std::chrono::duration<float>(now - start).count();
    const float rate = xr_ ? xr::DisplayHz() : 60.0f;
    start = now, frames = 0;
    const int was = light_level_;
    static int wait = 3, up_ago = 1000;
    up_ago++;
    const double gpu = gov_n_ ? gov_gpu_ / gov_n_ : 0, own = gov_n_ ? gov_light_ / gov_n_ : 0, budget = 1000.0 / rate;
    gov_gpu_ = gov_light_ = 0, gov_n_ = 0;
    if (gpu > 0) {
        // the next step's cost: about 1.6 times this one's (a guess at first: 5% of a frame)
        const double more = light_level_ ? own * 0.6 : budget * 0.05;
        if (fps < rate * 0.92f && gpu > budget * 0.85) {
            if (light_level_ > 0) light_level_--;
            if (up_ago < 10) wait = std::min(wait * 2, 60);
            held = 0;
        } else if (light_level_ < 3 && gpu + more < budget * 0.75) {
            if (++held >= wait) light_level_++, held = 0, up_ago = 0;
        } else {
            held = 0;
        }
    } else if (fps < rate * 0.92f) {  // (no gpu times: by the rate alone)
        light_level_ = std::max(0, light_level_ - 1), held = 0;
    } else if (fps >= rate * 0.98f && ++held >= 5) {
        light_level_ = std::min(3, light_level_ + 1), held = 0;
    }
    if (light_level_ != was)
        LOGR("lighting: governor %d -> %d (%.0f fps of %.0f, gpu %.1f ms, the lighting %.2f)", was, light_level_, fps, rate, gpu, own);
}

// a depth buffer drawn as colour into another depth buffer's memory: copied as depth
bool VulkanBackend::DepthCopy(const State& s) {
    TextureDesc d;
    if (!s.rt.header || !s.textures[0] || !Describe(s.textures[0], d) || Format(d.format).depth || d.cube ||
        d.depth != 1)
        return false;
    auto di = targets_.find(TargetMapKey(mem::VirtualFromPhysical(s.rt.data), true));
    auto si = targets_.find(TargetMapKey(d.data, true));
    if (di == targets_.end() || si == targets_.end() || di == si) return false;
    Target& dst = di->second;
    Target& src = si->second;
    Alloc cb = Constants(nullptr, 0);
    VkPipeline pipe = FullScreenPipeline(kDepthHlsl, "psmain", VK_FORMAT_UNDEFINED, depth_fmt_, false, dst.img.samples, dst.img.both, src.img.both);
    Image* from = Flat(src);
    if (!pipe || !from) return false;
    cb = Constants(nullptr, 0);  // (the copy may have started the upload ring over)
    Transition(*from, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    const VkImageView views[4] = {from->view, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE};
    const VkSampler samplers[4] = {linear_, point_, point_, point_};
    VkDescriptorSet set = Set(views, samplers);
    BeginRender(nullptr, &dst.img);
    vkCmdBindPipeline(Cb(), VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    BindSet(set, cb.off, cb.off);
    SetViewport(0, 0, float(dst.w), float(dst.h));
    SetScissor(0, 0, int32_t(dst.w), int32_t(dst.h));
    vkCmdDraw(Cb(), 3, 1, 0, 0);
    dst.drawn = true;
    return true;
}

// src filtered into a new w x h BGRA image, left as a copy source
bool VulkanBackend::Shrink(Image& src, uint32_t w, uint32_t h, Image& down, uint32_t taps) {
    if (!down || down.w != w || down.h != h) {
        Retire(down);
        if (!CreateImage(down, kBgra, w, h, 1, 1, 1,
                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_VIEW_TYPE_2D))
            return false;
    }
    float uv[4] = {0, 0, 1, 1};
    Blit(down, {{0, 0}, {w, h}}, src, uv, {.alpha = true, .taps = taps});
    Transition(down, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    return true;
}

// the target as a guest sized BGRA copy source: itself, or shrunk into down
Image* VulkanBackend::CopySource(Target& t, Image& down) {
    Image* from = t.depth ? nullptr : Flat(t);
    if (!from) return nullptr;
    if (t.w != t.gw || t.h != t.gh) {
        uint32_t taps = uint32_t(std::ceil(std::max(float(t.w) / t.gw, float(t.h) / t.gh) - 1e-3f));
        return Shrink(*from, t.gw, t.gh, down, std::max(taps, 1u)) ? &down : nullptr;
    }
    Transition(*from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    return from;
}

// a copy source to the CPU, rows packed; waits for the GPU
bool VulkanBackend::ReadBack(Image& im, uint32_t w, uint32_t h, std::vector<uint8_t>& out, uint32_t layer) {
    perf::Scope timed(perf::kReadBack);  // (its wait counts as the fence's too)
    Buffer rb;
    if (!CreateBuffer(rb, VkDeviceSize(w) * h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true)) return false;
    VkBufferImageCopy c{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, layer, 1}, {0, 0, 0}, {w, h, 1}};
    vkCmdCopyImageToBuffer(Cb(), im.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, rb.buf, 1, &c);
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(Cb(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    Submit(true, false);
    out.assign(rb.mem.map, rb.mem.map + size_t(w) * h * 4);
    Destroy(rb);
    return true;
}

// ---- draws

void VulkanBackend::EnsureVertexShader(const State& s, const Assembled& a, DrawShaders& sh) {
    const bool both = DrawnBoth(), lean = Lean('z') || both;
    if (both) sh.vkey ^= kBothSalt;
    if (lean) sh.vkey ^= kLeanSalt;
    if (auto it = shader_src_.find(sh.vkey); it != shader_src_.end()) {
        sh.vh = it->second;
        sh.vs = modules_[sh.vh];
        return;
    }
    std::string src = VertexHlsl(s, a, sh);
    const char* entry = "main";
    if (a.topology == Topology::Points) {
        std::string points = PointsHlsl(src);
        if (!points.empty()) {
            src = std::move(points);
            entry = "main_points";
        }
    }
    src = EyeHlsl(std::move(src), s.transforms[4][1] == 2.0f, both, !lean);
    if (src.empty()) LOGE("vulkan: a vertex shader isn't as expected, not drawn in both eyes");
    sh.vs = Module(src, entry, vkshader::Stage::Vertex, sh.vh);
    shader_src_[sh.vkey] = sh.vh;
}

void VulkanBackend::EnsurePixelShader(const PixelKey& pk, DrawShaders& sh, uint32_t cover, bool untested, uint32_t layered, uint32_t trades) {
    const bool both = DrawnBoth();
    if (both) sh.pkey ^= kBothSalt * (2 * layered + 1);
    if (untested) sh.pkey ^= kLeanSalt;
    if (auto it = shader_src_.find(sh.pkey ^ kPixelKeySalt); it != shader_src_.end()) {
        sh.ph = it->second;
        sh.ps = modules_[sh.ph];
        return;
    }
    std::string src = PixelHlsl(pk);
    if (cover) {
        std::string covered = CoverageHlsl(src, cover);
        if (covered.empty()) LOG_FIRST(1, "vulkan: MSAA: a cut-out's shader isn't as expected, its edges stay hard");
        else src = std::move(covered);
    }
    if (untested) NoTestHlsl(src);
    if (both) {
        std::string two = BothHlsl(src, layered);
        if (two.empty()) LOGE("vulkan: a pixel shader isn't as expected, not drawn in both eyes (%u)", layered);
        src = std::move(two);
    }
    if (trades) {
        const char* end = "return outc;\n}";
        const size_t p = src.rfind(end);
        if (p == std::string::npos) src.clear();
        else src.replace(p, std::strlen(end), std::string("float4 was = tex0.Load(int4(int2(i.pos.xy), vr_view, 0));\nfloat mix_ = saturate(outc.a);\n"
                                                          "return float4(outc.rgb * mix_ + was.rgb") + (trades == 2 ? "" : " * (1 - mix_)") + ", was.a);\n}");
    }
    sh.ps = Module(src, "main", vkshader::Stage::Pixel, sh.ph);
    shader_src_[sh.pkey ^ kPixelKeySalt] = sh.ph;
}

constexpr float kUpscaledMin = 1.01f;

VkImageView VulkanBackend::BindTargetTexture(const State& s, int stage, const TextureDesc& d, Target& t, bool box,
                                             DrawTextures& stages) {
    // the lighting before the game first reads the eye's world image (its glow and its copy into the frame: lit after
    // that, nothing showed, user 2026-12-17)
    for (int e = 0; e < 2; e++)
        if (light_pending_[e] && (&t == light_rt_[e] || &t == light_ds_[e])) LightPass(e);
    TexInfo& info = stages.info[stage];
    if (&t == draw_ds_) return VK_NULL_HANDLE;
    bool feedback = &t == draw_rt_;
    stages.rt[stage] = true;
    stages.gw[stage] = t.depth ? 0 : t.gw;
    if (!t.depth && LatchCpuWrite(t)) {
        Surface su;
        su.header = s.textures[size_t(stage)];
        UploadTarget(t, su);
    }
    info.kind = kTex2D;
    Target* rt = draw_rt_;
    float k = float(t.w) / (t.gw * stages.k[stage]);
    bool blur = rt && t.gw < guest_w_ && rt->gw < guest_w_;
    if (!t.depth && box && k > kUpscaledMin && rt && rt != &t && (blur || t.gw > rt->gw || t.gh > rt->gh)) {
        stages.wide[stage] = k;
        stages.blur[stage] = blur;
        info.flags |= kTexWide;
    }
    stages.fmt[stage] = t.img.fmt;
    if (t.img.both) stages.layered |= 1u << stage;
    if (feedback) {
        Image* fb = Feedback(t);
        return fb ? fb->view : VK_NULL_HANDLE;
    }
    if (t.depth) info.shadow = ShadowDepthKind(d.format);
    Image* from = Flat(t);
    if (!from) return VK_NULL_HANDLE;
    Transition(*from, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return from->view;
}

bool VulkanBackend::CreateTexture(Tex& tx, const TextureDesc& d, const FormatInfo& fi, uint64_t key) {
    Retire(tx.img);
    tx = Tex{};
    tx.d = d;
    bool bc = fi.compressed;
    tx.decode = bc && !bc_;
    switch (fi.host) {
        case Host::BC1: tx.fmt = VK_FORMAT_BC1_RGBA_UNORM_BLOCK; break;
        case Host::BC2: tx.fmt = VK_FORMAT_BC2_UNORM_BLOCK; break;
        case Host::BC3: tx.fmt = VK_FORMAT_BC3_UNORM_BLOCK; break;
        case Host::R32F: tx.fmt = VK_FORMAT_R32_SFLOAT; break;
        default: tx.fmt = kBgra; break;
    }
    if (tx.decode) tx.fmt = kBgra;
    uint32_t w = d.width, h = d.height;
    tx.levels = d.levels;
    if (bc && ((w & 3) || (h & 3))) {
        w = (w + 3) & ~3u;
        h = (h + 3) & ~3u;
        tx.levels = 1;
    }
    VkImageViewType vt = d.cube ? VK_IMAGE_VIEW_TYPE_CUBE : d.depth > 1 ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D;
    if (!CreateImage(tx.img, tx.fmt, w, h, d.cube ? 1 : d.depth, d.cube ? 6 : 1, tx.levels,
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, vt, d.cube)) {
        textures_.erase(key);
        return false;
    }
    return true;
}

// Phase 8: the texture dump (VR SETTINGS, DUMP TEXTURES). Each 2D texture the game uploads, keyed by a hash of its
// level 0 as the game holds it (the Xbox's swizzled or DXT bytes: the same on every run and every device) with its
// format, size and palette, decoded to RGBA and written once as textures_dump/<hash>.png, with a line in
// textures_dump/index.csv (hash, format, width, height, levels). A writer thread does the PNGs; one rewritten more
// than twice (a film's frames, a texture drawn into) isn't dumped
uint64_t TextureHash(const TextureDesc& d, const uint8_t* p, uint64_t palette) {
    uint64_t seed = uint64_t(d.format) << 40 ^ uint64_t(d.width) << 20 ^ d.height;
    return gpu::Hash(p, LevelSize(d, 0), seed) ^ palette;
}

struct DumpJob {
    uint64_t hash;
    uint32_t w, h, format, levels;
    std::vector<uint8_t> bgra;
    char from;  // 'd' drawn, 'l' found loaded (the scan)
};
std::mutex g_dump_lock;
std::condition_variable g_dump_cv;
std::deque<DumpJob> g_dump_jobs;
std::set<uint64_t> g_dumped;

void WritePng(const std::filesystem::path& path, const uint8_t* bgra, uint32_t w, uint32_t h) {
    std::vector<uint8_t> raw(size_t(w * 4 + 1) * h);
    for (uint32_t y = 0; y < h; y++) {
        uint8_t* r = &raw[size_t(w * 4 + 1) * y];
        r[0] = 0;
        for (uint32_t x = 0; x < w; x++) {
            const uint8_t* s = bgra + (size_t(y) * w + x) * 4;
            r[1 + x * 4] = s[2], r[2 + x * 4] = s[1], r[3 + x * 4] = s[0], r[4 + x * 4] = s[3];
        }
    }
    uLongf zn = compressBound(uLong(raw.size()));
    std::vector<uint8_t> z(zn);
    if (compress2(z.data(), &zn, raw.data(), uLong(raw.size()), 1) != Z_OK) return;
    std::ofstream f(path, std::ios::binary);
    auto be = [&](uint32_t v) {
        uint8_t b[4] = {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
        f.write(reinterpret_cast<const char*>(b), 4);
    };
    auto chunk = [&](const char* tag, const uint8_t* data, uint32_t n) {
        be(n);
        uLong crc = crc32(0, reinterpret_cast<const Bytef*>(tag), 4);
        f.write(tag, 4);
        if (n) f.write(reinterpret_cast<const char*>(data), n), crc = crc32(crc, data, n);
        be(uint32_t(crc));
    };
    f.write("\x89PNG\r\n\x1a\n", 8);
    uint8_t ihdr[13] = {uint8_t(w >> 24), uint8_t(w >> 16), uint8_t(w >> 8), uint8_t(w),
                        uint8_t(h >> 24), uint8_t(h >> 16), uint8_t(h >> 8), uint8_t(h), 8, 6, 0, 0, 0};
    chunk("IHDR", ihdr, 13);
    chunk("IDAT", z.data(), uint32_t(zn));
    chunk("IEND", nullptr, 0);
}

// the hashes already in textures_dump/index.csv (an earlier run's, the level-by-level run's relaunches): not again
void SeedDumped() {
    static std::once_flag seeded;
    std::call_once(seeded, [] {
        std::ifstream idx(app::ExeDir() / "textures_dump" / "index.csv");
        std::string line;
        std::lock_guard lock(g_dump_lock);
        while (std::getline(idx, line))
            if (line.size() >= 16) g_dumped.insert(std::strtoull(line.substr(0, 16).c_str(), nullptr, 16));
    });
}

void DumpTexture(DumpJob job, bool wait = false) {
    static std::once_flag started;
    std::call_once(started, [] {
        std::thread([] {
            const auto dir = app::ExeDir() / "textures_dump";
            std::filesystem::create_directories(dir);
            for (;;) {
                DumpJob j;
                {
                    std::unique_lock lock(g_dump_lock);
                    g_dump_cv.wait(lock, [] { return !g_dump_jobs.empty(); });
                    j = std::move(g_dump_jobs.front());
                    g_dump_jobs.pop_front();
                }
                char name[32];
                std::snprintf(name, sizeof(name), "%016llx", (unsigned long long)j.hash);
                WritePng(dir / (std::string(name) + ".png"), j.bgra.data(), j.w, j.h);
                std::ofstream idx(dir / "index.csv", std::ios::app);
                idx << name << ',' << Format(j.format).name << ',' << j.w << ',' << j.h << ',' << j.levels << ','
                    << j.from << '\n';
            }
        }).detach();
    });
    for (;;) {
        {
            std::lock_guard lock(g_dump_lock);
            if (g_dump_jobs.size() < 64) {
                g_dump_jobs.push_back(std::move(job));
                g_dump_cv.notify_one();
                return;
            }
            if (!wait) {
                g_dumped.erase(job.hash);  // (the writer's behind: this one again at its next upload)
                return;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));  // (the scan's thread can wait for the writer)
    }
}

// decoded to RGBA and queued, once per hash; false if already dumped
bool DumpOnce(const TextureDesc& d, const FormatInfo& fi, const uint8_t* p, const uint32_t* colours, uint64_t hash,
              char from) {
    SeedDumped();
    {
        std::lock_guard lock(g_dump_lock);
        if (!g_dumped.insert(hash).second) return false;
    }
    std::vector<uint8_t> lv, rgba;
    uint32_t pitch = 0;
    DecodeLevel(d, 0, 0, p, colours, lv, pitch);
    if (fi.compressed) {
        DecodeDxt(fi.host, lv, pitch, d.width, d.height, 1, rgba);
    } else if (fi.host != Host::R32F && pitch >= d.width * 4) {
        rgba.resize(size_t(d.width) * d.height * 4);
        for (uint32_t y = 0; y < d.height && size_t(y + 1) * pitch <= lv.size(); y++)
            std::memcpy(&rgba[size_t(y) * d.width * 4], &lv[size_t(y) * pitch], d.width * 4);
    }
    if (rgba.size() < size_t(d.width) * d.height * 4) return false;
    DumpTexture({hash, d.width, d.height, d.format, d.levels, std::move(rgba), from}, from == 'l');
    return true;
}

// Phase 8, the load-time dump: the game builds its texture headers itself (no CreateTexture to hook), so every 8 s
// guest memory is scanned for them (Common's type a texture, a 2D format of a known kind, data in physical memory)
// and each found in two scans running with the same bytes is dumped: what a level loads, drawn yet or not. A P8
// texture's palette is only known when drawn (SetPalette), so those stay the draw-time dump's
bool ScanHeader(uint32_t va, TextureDesc& d) {
    using namespace kernel;
    uint32_t common = R32(va);
    if ((common & 0x70000) != 0x40000 || (common & 0xFFFF) == 0 || (common & 0xFC000000)) return false;
    uint32_t data = R32(va + 4), lock = R32(va + 8), fmt = R32(va + 12), size = R32(va + 16);
    if (lock || !data || data >= mem::kPhysicalSize || (data & 0x7F)) return false;
    if ((fmt & 3) == 0 || (fmt & 3) == 3 || ((fmt >> 4) & 0xF) != 2 || (fmt & 4)) return false;
    if (!size && (((fmt >> 20) & 0xF) > 11 || ((fmt >> 24) & 0xF) > 11 || (fmt >> 28))) return false;
    if (!Describe(va, d) || d.cube || d.depth != 1 || d.width < 4 || d.height < 4 || d.width > 2048 || d.height > 2048)
        return false;
    const FormatInfo& fi = Format(d.format);
    if (fi.host == Host::None || fi.depth || d.format == 0x0B) return false;
    return uint64_t(data) + TotalSize(d) <= mem::kPhysicalSize;
}

int ScanTextures(std::unordered_map<uint32_t, uint64_t>& seen) {
    std::unordered_map<uint32_t, uint64_t> now;
    int found = 0, dumped = 0;
    auto range = [&](uint32_t lo, uint32_t hi, bool check) {
        for (uint32_t page = lo; page < hi; page += mem::kPage) {
            if (check && !mem::IsCommitted(page)) continue;
            for (uint32_t va = page; va < page + mem::kPage - 20; va += 4) {
                TextureDesc d;
                if (!ScanHeader(va, d)) continue;
                const auto* p = static_cast<const uint8_t*>(kernel::HostPtr(d.data));
                uint64_t hash = TextureHash(d, p, 0);
                found++;
                now[va] = hash;
                auto it = seen.find(va);
                if (it != seen.end() && it->second == hash && DumpOnce(d, Format(d.format), p, nullptr, hash, 'l'))
                    dumped++;
            }
        }
    };
    range(mem::kUserLow, mem::kUserHigh, true);
    range(mem::kContiguousBase + mem::kKernelDataSize, mem::kContiguousBase + mem::kPhysicalSize, false);
    range(mem::kSystemBase, mem::kSystemBase + mem::kSystemSize, true);
    seen.swap(now);
    if (dumped) LOGR("texture dump: scan found %d texture headers, %d new dumped", found, dumped);
    return dumped;
}

void StartTextureScan() {
    static std::once_flag started;
    std::call_once(started, [] {
        std::thread([] {
#ifdef __ANDROID__
            setpriority(PRIO_PROCESS, 0, 19);  // (this thread's: behind the game's)
#endif
            // all of the game's memory read and its textures hashed: further apart each time there's nothing new (user
            // 2026-12-23's performance round: every 8 s for good, it took the Quest's memory from the game), and none
            // with the setting off again
            std::unordered_map<uint32_t, uint64_t> seen;
            int wait = 8, idle = 0;
            for (;;) {
                std::this_thread::sleep_for(std::chrono::seconds(wait));
                static const bool dev_dump = std::filesystem::exists(app::ExeDir() / "dev_texdump");
                if (!game::Opt().vr_dump_textures && !dev_dump) continue;
                idle = ScanTextures(seen) ? 0 : idle + 1;
                wait = idle < 3 ? 8 : std::min(wait * 2, 300);
            }
        }).detach();
    });
}

// Phase 8, the HD pack's loader (VR SETTINGS, TEXTURES: HD PACK). textures_hd/<16 hex>.ktx2 in the app's folder,
// named by the TextureHash of the texture it replaces (the dump's key). KTX2 without supercompression, any format the
// GPU samples (the converter writes ASTC; UNORM, as the game's shaders expect gamma-space texels), its own mips. The
// folder is listed once; a file is read on a loader thread the first time its texture is bound, then uploaded on the
// render thread (at most kHdFrameBytes a frame) and bound in its place from then on. Past kHdBudget the least
// recently bound go (and can load again); a texture without a file, or a linear, cube or volume one, stays the game's
namespace hd {
// TEXTURES on HD PACK (dev_hdtex turns it on for tests)
bool On() {
    static const bool dev = std::filesystem::exists(app::ExeDir() / "dev_hdtex");
    return dev || game::Opt().vr_hd_textures;
}
constexpr size_t kBudget = size_t(1024) << 20;
constexpr size_t kFrameBytes = size_t(8) << 20;
constexpr size_t kReadyMax = 4;  // read and waiting for the render thread (the loader waits past this)

struct Data {
    uint64_t hash = 0;
    VkFormat fmt = VK_FORMAT_UNDEFINED;
    uint32_t w = 0, h = 0;
    std::vector<std::vector<uint8_t>> levels;  // level 0 first
    size_t bytes = 0;
};
std::mutex g_lock;
std::condition_variable g_cv;
std::deque<uint64_t> g_want;
std::deque<Data> g_ready;
std::set<uint64_t> g_avail, g_asked;
// (user 2026-12-18) portingpete's list too (Black-2006-Recomp, MIT: textures/black-hd-reimagined.map, 1,161 Xbox
// textures to the same HD Reimagined pack, ours 567): its key is FNV-1a 64 of the texture's top level as the guest has
// it (Fnv). The builder writes textures_hd/fnv.txt ("key file pack_file"); a texture ours has no file for looks its key up
// there at upload and is aliased to that file. Ours wins where both have one (a differing pack file: logged)
std::unordered_map<uint64_t, std::string> g_fnv;     // their key -> file in textures_hd
std::unordered_map<uint64_t, std::string> g_fnv_pack; // their key -> its pack file (for the differing log)
std::unordered_map<uint64_t, std::string> g_ours;    // our hash -> its pack file (textures_hd/ours.txt)
std::unordered_map<uint64_t, std::string> g_alias;   // our hash -> their file (under g_lock: the loader reads it)
// (user 2026-12-18: "shotgun shells, m203 and grenade launcher grenades, AK47 bullets, M67, right side weapon textures
// don't get overwritten") every texture the hand's gun draws (the gun list: our shells and right sides sample the
// gun's own texture, laid out for the Xbox's) takes nothing from their list: learned at the draw, kept in
// hd_protect.txt; these seen in the logs before. Ours (what showed before) unchanged
std::set<uint64_t> g_protect = {0x16f3f3ecd7c35f0dull, 0x24c308b38e5b288full, 0x2a25ce32896aaf93ull,
                                0x998556a5f1cbab7dull, 0x9a09fff4fb842aaeull, 0xc17dabbb14e139dbull,
                                0xef9ab7dba575edb3ull};
int g_theirs = 0;
// (user 2026-12-18: "leaves are gone") the pack is the PS2's alpha range (128 opaque): where the game's own texture
// reaches full alpha and their file tops out at 150 or under, its BC3 alpha endpoints are stretched to 255 as it's
// read (linear in BC3: the endpoints alone). Theirs only: ours shows as before. The game's texture's top alpha,
// noted at the alias (under g_lock)
std::unordered_map<uint64_t, int> g_guest_alpha;
int GuestAlpha(uint32_t fmt, const uint8_t* p, size_t n) {
    int a = 0;
    if (fmt == 0x0C) return 255;  // DXT1: opaque texels are full alpha
    if (fmt == 0x0E) {            // DXT3: 4-bit alphas in each block's first 8 bytes
        for (size_t i = 0; i + 16 <= n && a < 255; i += 16)
            for (int k = 0; k < 8; k++) a = std::max({a, (p[i + k] & 15) * 17, (p[i + k] >> 4) * 17});
        return a;
    }
    if (fmt == 0x0F) {  // DXT5: the endpoints
        for (size_t i = 0; i + 16 <= n && a < 255; i += 16) a = std::max({a, int(p[i]), int(p[i + 1])});
        return a;
    }
    return 255;  // P8: its palette's (not looked at)
}

// their key (xboxrecomp's kelvin_gpu.c, MIT: learned there; 31 of 32 known pairs agreed, 2026-12-18): FNV-1a over the
// top level as little-endian 64-bit words, for DXT1/3/5 and P8 textures 16 x 16 and up
uint64_t Fnv(const uint8_t* p, size_t n) {
    uint64_t h = 0xcbf29ce484222325ull, w;
    for (size_t i = 0; i + 8 <= n; i += 8) std::memcpy(&w, p + i, 8), h = (h ^ w) * 0x100000001b3ull;
    return h;
}

// at an upload (render thread): ours has none for hash, theirs has the texture: aliased
std::set<uint64_t> g_tried;
void Theirs(uint64_t hash, const uint8_t* p, size_t n, uint32_t fmt) {
    if (!g_tried.insert(hash).second) return;
    const uint64_t key = Fnv(p, n);
    auto it = g_fnv.find(key);
    if (g_avail.count(hash)) {
        // both lists have it: ours kept; a different pack file is worth a look (the review)
        auto o = g_ours.find(hash);
        if (it != g_fnv.end() && o != g_ours.end() && o->second != g_fnv_pack[key]) {
            static int told = 0;
            if (told++ < 40) LOGR("hd: lists differ for %016llx: ours %s, theirs %s", (unsigned long long)hash, o->second.c_str(), g_fnv_pack[key].c_str());
        }
        return;
    }
    if (it == g_fnv.end() || g_protect.count(hash)) return;
    {
        std::lock_guard lock(g_lock);
        g_alias[hash] = it->second;
        g_guest_alpha[hash] = GuestAlpha(fmt, p, n);
    }
    g_avail.insert(hash);
    if (++g_theirs <= 5 || g_theirs % 50 == 0)
        LOGR("hd: %d from portingpete's list (%016llx is their %016llx)", g_theirs, (unsigned long long)hash, (unsigned long long)key);
}

// a texture of the hand's gun (render thread): never theirs; true if it was (the caller drops its image)
bool Protect(uint64_t hash) {
    if (!g_protect.insert(hash).second) return false;
    bool was;
    {
        std::lock_guard lock(g_lock);
        was = g_alias.erase(hash) != 0;
        g_asked.erase(hash);
    }
    if (was) g_avail.erase(hash);
    if (FILE* f = std::fopen((app::ExeDir() / "hd_protect.txt").string().c_str(), "a")) {
        std::fprintf(f, "%016llx\n", (unsigned long long)hash);
        std::fclose(f);
    }
    LOGR("hd: %016llx kept from portingpete's list (a texture of the hand's gun)%s", (unsigned long long)hash, was ? ", its image dropped" : "");
    return was;
}

// (listed again when made.txt changes: the conversion running behind the game after an update, HdSync.java, is done.
// What's uploaded from then on, a level's textures at its load, takes the new ones)
void List() {
    static std::filesystem::file_time_type made{};
    static std::chrono::steady_clock::time_point next{};
    static bool listed = false;
    const auto now = std::chrono::steady_clock::now();
    if (now < next) return;
    next = now + std::chrono::seconds(2);
    std::error_code ec;
    auto t = std::filesystem::last_write_time(app::ExeDir() / "textures_hd" / "made.txt", ec);
    if (ec) t = {};
    if (listed && t == made) return;
    listed = true;
    made = t;
    g_tried.clear();
    g_fnv.clear();
    g_fnv_pack.clear();
    g_ours.clear();
    {
        std::set<std::string> there;
        ec.clear();
        for (const auto& e : std::filesystem::directory_iterator(app::ExeDir() / "textures_hd", ec)) {
            std::string stem = e.path().stem().string();
            if (e.path().extension() != ".ktx2") continue;
            there.insert(e.path().filename().string());
            if (stem.size() != 16) continue;
            g_avail.insert(std::strtoull(stem.c_str(), nullptr, 16));
        }
        auto lines = [](const std::filesystem::path& path, auto&& each) {
            std::ifstream f(path);
            std::string line;
            while (std::getline(f, line))
                if (!line.empty() && line[0] != '#') each(line);
        };
        const auto dir = app::ExeDir() / "textures_hd";
        // (a file not converted yet isn't aliased: it would be asked for once and given up on)
        lines(dir / "fnv.txt", [&](const std::string& l) {
            char file[160] = {}, pack[160] = {};
            unsigned long long key = 0;
            if (std::sscanf(l.c_str(), "%llx %159s %159s", &key, file, pack) >= 2 && there.count(file)) g_fnv[key] = file, g_fnv_pack[key] = pack;
        });
        lines(dir / "ours.txt", [](const std::string& l) {
            char pack[160] = {};
            unsigned long long h = 0;
            if (std::sscanf(l.c_str(), "%llx %159s", &h, pack) == 2) g_ours[h] = pack;
        });
        lines(app::ExeDir() / "hd_protect.txt", [](const std::string& l) { g_protect.insert(std::strtoull(l.c_str(), nullptr, 16)); });
        LOGR("hd textures: %zu in textures_hd, %zu in portingpete's list, %zu kept from it", g_avail.size(), g_fnv.size(), g_protect.size());
    }
}

// KTX2: the 80-byte header (vkFormat at 12, width 20, height 24, depth 28, layers 32, faces 36, levels 40,
// supercompression 44), then per level an offset, a length and an uncompressed length, 64-bit each
bool Read(uint64_t hash, Data& out) {
    char name[32];
    std::snprintf(name, sizeof(name), "%016llx.ktx2", (unsigned long long)hash);
    std::string file = name;
    int guest_alpha = -1;
    {
        std::lock_guard lock(g_lock);
        if (auto it = g_alias.find(hash); it != g_alias.end()) file = it->second, guest_alpha = g_guest_alpha[hash];
    }
    std::ifstream f(app::ExeDir() / "textures_hd" / file, std::ios::binary);
    std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    static const uint8_t kId[12] = {0xAB, 'K', 'T', 'X', ' ', '2', '0', 0xBB, '\r', '\n', 0x1A, '\n'};
    if (b.size() < 80 || std::memcmp(b.data(), kId, 12)) return false;
    auto u32 = [&](size_t o) { uint32_t v; std::memcpy(&v, &b[o], 4); return v; };
    auto u64 = [&](size_t o) { uint64_t v; std::memcpy(&v, &b[o], 8); return v; };
    uint32_t levels = std::max(u32(40), 1u);
    if (u32(28) > 1 || u32(32) > 1 || u32(36) != 1 || u32(44) != 0 || levels > 16 || b.size() < 80 + levels * 24)
        return false;
    out.hash = hash;
    out.fmt = VkFormat(u32(12));
    out.w = u32(20), out.h = u32(24);
    if (!out.w || !out.h || out.w > 4096 || out.h > 4096) return false;
    for (uint32_t l = 0; l < levels; l++) {
        uint64_t off = u64(80 + l * 24), len = u64(88 + l * 24);
        if (!len || off + len > b.size()) return false;
        out.levels.emplace_back(b.begin() + off, b.begin() + off + len);
        out.bytes += len;
    }
    // theirs in BC3 (137, 138 srgb) with the PS2's alpha where the game's is full: the endpoints stretched
    if (guest_alpha >= 200 && (out.fmt == 137 || out.fmt == 138) && !out.levels.empty()) {
        int top = 0;
        const auto& l0 = out.levels[0];
        for (size_t i = 0; i + 16 <= l0.size(); i += 16) top = std::max({top, int(l0[i]), int(l0[i + 1])});
        if (top > 0 && top <= 150) {
            for (auto& l : out.levels)
                for (size_t i = 0; i + 16 <= l.size(); i += 16)
                    for (int k = 0; k < 2; k++) l[i + k] = uint8_t(std::min(255, (l[i + k] * 255 + top / 2) / top));
            static int told = 0;
            if (told++ < 20) LOGR("hd: %s's alpha stretched (top %d, the game's %d)", file.c_str(), top, guest_alpha);
        }
    }
    return true;
}

// the first time a hash is wanted: read on the loader's thread
void Request(uint64_t hash) {
    static std::once_flag started;
    std::call_once(started, [] {
        std::thread([] {
            perf::Background();
            for (;;) {
                uint64_t hash;
                {
                    std::unique_lock lock(g_lock);
                    g_cv.wait(lock, [] { return !g_want.empty() && g_ready.size() < kReadyMax; });
                    hash = g_want.front();
                    g_want.pop_front();
                }
                Data d;
                if (!Read(hash, d)) {
                    LOGR("hd textures: %016llx.ktx2 unreadable (KTX2, no supercompression, 2D)", (unsigned long long)hash);
                    continue;  // (stays asked: not tried again)
                }
                std::lock_guard lock(g_lock);
                g_ready.push_back(std::move(d));
            }
        }).detach();
    });
    std::lock_guard lock(g_lock);
    if (!g_asked.insert(hash).second) return;
    g_want.push_back(hash);
    g_cv.notify_one();
}
}  // namespace hd

const Image* VulkanBackend::HdFor(uint64_t hash) {
    if (hd_frame_ != presents_) hd_frame_ = presents_, hd_frame_bytes_ = 0;
    // what the loader has read, uploaded while this frame's share lasts
    for (;;) {
        hd::Data d;
        {
            std::lock_guard lock(hd::g_lock);
            if (hd::g_ready.empty() || hd_frame_bytes_ >= hd::kFrameBytes) break;
            d = std::move(hd::g_ready.front());
            hd::g_ready.pop_front();
            hd::g_cv.notify_one();
        }
        perf::Scope timed(perf::kHd);
        hd_frame_bytes_ += d.bytes;
        VkFormatProperties fp{};
        vkGetPhysicalDeviceFormatProperties(pd_, d.fmt, &fp);
        if (!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)) {
            LOGR("hd textures: %016llx's format %d isn't sampled here", (unsigned long long)d.hash, int(d.fmt));
            continue;
        }
        // over the budget: the least recently bound go first (asked again if bound later)
        while (hd_bytes_ + d.bytes > hd::kBudget && !hd_.empty()) {
            auto old = hd_.begin();
            for (auto it = hd_.begin(); it != hd_.end(); ++it)
                if (it->second.used < old->second.used) old = it;
            if (old->second.used + 2 >= presents_) break;  // (all in use now: the new one waits)
            hd_bytes_ -= old->second.bytes;
            Retire(old->second.img);
            {
                std::lock_guard lock(hd::g_lock);
                hd::g_asked.erase(old->first);
            }
            hd_.erase(old);
        }
        if (hd_bytes_ + d.bytes > hd::kBudget) {
            std::lock_guard lock(hd::g_lock);
            hd::g_asked.erase(d.hash);
            continue;
        }
        HdImage& e = hd_[d.hash];
        uint32_t levels = uint32_t(d.levels.size());
        if (!CreateImage(e.img, d.fmt, d.w, d.h, 1, 1, levels, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                         VK_IMAGE_VIEW_TYPE_2D)) {
            hd_.erase(d.hash);
            continue;
        }
        Transition(e.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        for (uint32_t l = 0; l < levels; l++) {
            const auto& px = d.levels[l];
            Alloc a = Upload(px.size(), 16);
            if (!a.cpu) continue;
            std::memcpy(a.cpu, px.data(), px.size());
            VkBufferImageCopy c{a.off, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1}, {0, 0, 0},
                                {std::max(d.w >> l, 1u), std::max(d.h >> l, 1u), 1}};
            vkCmdCopyBufferToImage(Cb(), a.buf, e.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        }
        Transition(e.img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        e.bytes = d.bytes;
        e.used = presents_;
        hd_bytes_ += d.bytes;
    }
    auto it = hd_.find(hash);
    if (it != hd_.end()) {
        it->second.used = presents_;
        return &it->second.img;
    }
    if (hd::g_avail.count(hash) && hd_bytes_ < hd::kBudget) hd::Request(hash);
    return nullptr;
}

void VulkanBackend::UploadTexture(Tex& tx, const TextureDesc& d, const FormatInfo& fi, const uint8_t* p,
                                  const uint32_t* colours) {
    perf::Scope timed(perf::kTexture);
    perf::g_upload_bytes += TotalSize(d);
    tx.uploads++;
    static const bool dev_dump = std::filesystem::exists(app::ExeDir() / "dev_texdump");  // (the setting, for tests)
    if ((game::Opt().vr_dump_textures || dev_dump) && !d.cube && d.depth == 1 && !fi.depth && tx.uploads <= 2 && d.width >= 4 &&
        d.height >= 4) {
        StartTextureScan();  // (the load-time dump, from the first upload with the setting on)
        DumpOnce(d, fi, p, colours, TextureHash(d, p, tx.palette), 'd');
    }
    tx.hash = 0;
    if (hd::On() && !d.cube && d.depth == 1 && !d.linear) {
        hd::List();
        if (!hd::g_avail.empty() || !hd::g_fnv.empty()) {
            tx.hash = TextureHash(d, p, tx.palette);
            if (!hd::g_fnv.empty() && (d.format == 0x0B || d.format == 0x0C || d.format == 0x0E || d.format == 0x0F) &&
                d.width >= 16 && d.height >= 16 && LevelSize(d, 0) % 8 == 0)
                hd::Theirs(tx.hash, p, LevelSize(d, 0), d.format);
            // dev_hdkeydump: ours' textures' guest bytes (the whole chain), to work out portingpete's key offline
            static const bool keydump = std::filesystem::exists(app::ExeDir() / "dev_hdkeydump");
            static int dumped = 0;
            if (keydump && dumped < 40 && hd::g_ours.count(tx.hash)) {
                dumped++;
                std::error_code ec;
                std::filesystem::create_directories(app::ExeDir() / "hdkey", ec);
                char n[96];
                std::snprintf(n, sizeof n, "%016llx_%u_%u_%02x_%u.bin", (unsigned long long)tx.hash, d.width, d.height, d.format, d.levels);
                std::ofstream(app::ExeDir() / "hdkey" / n, std::ios::binary).write(reinterpret_cast<const char*>(p), TotalSize(d));
            }
        }
    }
    Transition(tx.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    uint32_t faces = d.cube ? 6 : 1;
    std::vector<uint8_t> px, decoded;
    bool bc = fi.compressed && !tx.decode;
    uint32_t block = fi.host == Host::BC1 ? 8 : 16;
    for (uint32_t f = 0; f < faces; f++)
        for (uint32_t l = 0; l < tx.levels; l++) {
            uint32_t pitch;
            DecodeLevel(d, l, f, p, colours, px, pitch);
            uint32_t mw = std::max(tx.img.w >> l, 1u), mh = std::max(tx.img.h >> l, 1u), md = std::max(tx.img.d >> l, 1u);
            const std::vector<uint8_t>* src = &px;
            if (tx.decode) {
                DecodeDxt(fi.host, px, pitch, mw, mh, md, decoded);
                pitch = mw * 4;
                src = &decoded;
            }
            // rows as Vulkan reads them packed: block rows for DXT, texel rows else
            uint32_t row = bc ? std::max(1u, (mw + 3) / 4) * block : mw * 4;
            uint32_t rows = bc ? std::max(1u, (mh + 3) / 4) : mh;
            size_t src_rows = pitch ? src->size() / pitch / md : 0;
            Alloc a = Upload(VkDeviceSize(row) * rows * md, 16);
            if (!a.cpu) continue;
            for (uint32_t z = 0; z < md; z++)
                for (uint32_t y = 0; y < rows; y++) {
                    uint8_t* dst = a.cpu + (size_t(z) * rows + y) * row;
                    if (y < src_rows) std::memcpy(dst, &(*src)[(size_t(z) * src_rows + y) * pitch], std::min(pitch, row));
                    else std::memset(dst, 0, row);
                }
            VkBufferImageCopy c{a.off, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, l, f, 1}, {0, 0, 0}, {mw, mh, md}};
            vkCmdCopyBufferToImage(Cb(), a.buf, tx.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        }
    Transition(tx.img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

VkImageView VulkanBackend::BindGuestTexture(const State& s, int stage, const TextureDesc& d, const FormatInfo& fi,
                                            DrawTextures& stages) {
    TexInfo& info = stages.info[stage];
    StagePalette palette;
    ReadStagePalette(s, stage, d, palette);
    const uint64_t key = uint64_t(palette.va) << 32 | d.data;
    Tex& tx = textures_[key];
    bool same = SameTexture(tx, d);
    if (!same && !CreateTexture(tx, d, fi, key)) return VK_NULL_HANDLE;
    Tex& t = textures_[key];
    if (t.frame != presents_ + 1 || !same || t.palette != palette.hash) {
        t.frame = presents_ + 1;
        t.palette = palette.hash;
        uint64_t sig = MemSig(d.data, TotalSize(d)) ^ DirtyEpoch(d.data) ^ palette.hash;
        if (sig != t.sig || !same) {
            t.sig = sig;
            UploadTexture(t, d, fi, static_cast<const uint8_t*>(kernel::HostPtr(d.data)), palette.va ? palette.colours : nullptr);
        }
    }
    Transition(t.img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (fi.depth) info.shadow = ShadowDepthKind(d.format);
    stages.hash[stage] = t.hash;
    if (t.hash && hd::On()) {
        if (const Image* hd = HdFor(t.hash)) {
            stages.fmt[stage] = hd->fmt;
            stages.levels[stage] = hd->levels;
            stages.hd[stage] = true;
            return hd->view;
        }
    }
    stages.fmt[stage] = t.fmt;
    stages.levels[stage] = t.levels;
    return t.img.view;
}

VkImageView VulkanBackend::BindTexture(const State& s, int stage, DrawTextures& stages) {
    TexInfo& info = stages.info[stage];
    info = {};
    stages.rt[stage] = false;
    stages.gw[stage] = 0;
    stages.k[stage] = 1;
    stages.wide[stage] = 0;
    stages.fmt[stage] = kBgra;
    stages.levels[stage] = 1;
    stages.hd[stage] = false;
    TextureDesc d;
    if (!s.textures[size_t(stage)] || !Describe(s.textures[size_t(stage)], d)) return VK_NULL_HANDLE;
    const FormatInfo& fi = Format(d.format);
    info.kind = TextureKind(d);
    info.rect = d.linear;
    auto tit = targets_.find(TargetMapKey(d.data, fi.depth));
    if (tit != targets_.end() && !d.cube && d.depth == 1 && !fi.compressed)
        return BindTargetTexture(s, stage, d, tit->second, true, stages);
    return BindGuestTexture(s, stage, d, fi, stages);
}

bool VulkanBackend::BindStageTextures(const State& s, DrawTextures& stages) {
    for (int i = 0; i < 4; i++) stages.view[i] = BindTexture(s, i, stages);
    // a stage without a texture reads a black one of its kind
    for (int i = 0; i < 4; i++) {
        if (stages.view[i]) continue;
        stages.layered &= ~(1u << i);
        uint8_t kind = stages.info[i].kind;
        stages.view[i] = dummy_[kind == kTex3D ? 1 : kind == kTexCube ? 2 : 0].view;
        if (stages.info[i].shadow) stages.info[i].shadow = 0;
    }
    return true;
}

constexpr float kDepth24Max = 16777215.0f;

void VulkanBackend::KeyDepthStencil(const State& s, const Assembled& a, PsoKey& k) {
    k.zen = s.rs[kRsZEnable] != 0;
    if (k.zen) {
        k.zwrite = SimpleState(s, kMZWriteEnable) != 0;
        k.zfunc = SimpleState(s, kMZFunc);
    }
    k.sten = s.rs[kRsStencilEnable] != 0;
    if (k.sten) {
        k.sfunc = SimpleState(s, kMStencilFunc);
        k.smask = SimpleState(s, kMStencilMask) & 0xFF;
        k.swmask = SimpleState(s, kMStencilWriteMask) & 0xFF;
        k.sfail = s.rs[kRsStencilFail];
        k.szfail = SimpleState(s, kMStencilZFail);
        k.spass = SimpleState(s, kMStencilPass);
    }
    if (a.topology == Topology::Triangles && SimpleState(s, kMSolidOffsetEnable)) {
        // (set as the draw's made, not part of its pipeline: the slope goes with the resolution, and each change of it
        // had made every such pipeline again, in play)
        bias_[0] = float(std::lround(Bits(SimpleState(s, kMDepthOffset)) * kDepth24Max / s.zscale));
        bias_[1] = Bits(SimpleState(s, kMSlopeScale)) * (draw_ds_ ? float(draw_ds_->w) / draw_ds_->gw : 1.0f);
        k.zbias = bias_[0] != 0 || bias_[1] != 0;
    }
}

void VulkanBackend::BuildPipelineKey(const State& s, const Assembled& a, const DrawShaders& sh, PsoKey& k) {
    std::memset(&k, 0, sizeof(k));
    k.vs = sh.vh;
    k.ps = sh.ph;
    k.regs = a.regs;
    for (int r = 0; r < 16; r++)
        if ((a.regs >> r) & 1) {
            const VertexElement& e = a.elements[size_t(r)];
            k.elements[r] = e.format | uint32_t(e.buffer) << 8 | uint32_t(e.offset) << 16;
        }
    k.buffers = a.buffer_count;
    for (uint32_t i = 0; i < a.buffer_count; i++) k.strides[i] = a.buffers[i].stride;
    k.topo = uint32_t(a.topology) | (a.strip ? 0x10 : 0);
    k.has_rt = draw_rt_ != nullptr;
    k.has_ds = draw_ds_ != nullptr;
    k.rtfmt = draw_rt_ ? uint32_t(draw_rt_->img.fmt) : 0;
    const uint32_t samples = RendSamples(draw_rt_ ? &draw_rt_->img : nullptr, draw_ds_ ? &draw_ds_->img : nullptr);
    k.msaa = (samples > 1 ? samples : 0) | (DrawnBoth() ? kBothKey : 0);
    KeyBlend(s, k);
    if (k.has_ds) KeyDepthStencil(s, a, k);
    KeyRasterizer(s, a, k);
}

// the glow's last step: a render target at most half the frame's width added (blend ONE onto the frame) over a
// full size target. BLOOM off skips it, the glow passes before it then go unseen. A composite done any other way
// (one pass mixing both, alpha blended) is left alone, so the frame never goes black for it
bool VulkanBackend::GlowComposite(const State& s, const DrawTextures& stages) const {
    constexpr uint32_t kBlendOne = 1;
    if (!draw_rt_ || draw_rt_->gw < guest_w_ || !SimpleState(s, kMBlendEnable) || SimpleState(s, kMDestBlend) != kBlendOne)
        return false;
    for (int i = 0; i < 4; i++) {
        if (!stages.gw[i] || stages.gw[i] * 2 > draw_rt_->gw) continue;
        // each kind once in the log, to tell what it took
        static std::set<uint64_t> seen;
        uint64_t kind = uint64_t(stages.gw[i]) << 32 | SimpleState(s, kMSrcBlend) << 16 | draw_rt_->gw;
        if (seen.size() < 16 && seen.insert(kind).second)
            LOGR("vulkan: bloom off skips %u wide onto %u wide, src blend %u", stages.gw[i], draw_rt_->gw,
                 SimpleState(s, kMSrcBlend));
        return true;
    }
    return false;
}

// the left eye's draws are kept as made, the right's replay takes them in the same order (render_thread.cpp: the same
// batches twice), with its own matrix; what can't be shared is drawn in full
void VulkanBackend::Draw(const State& s, uint32_t prim, uint32_t start, uint32_t count, const uint8_t* indices) {
    g_perf_sum.draws++;
    draw_no_++;
    if (pause_ && s.transforms[4][1] < 1.0f) {
        // (counted all the same: play is still up behind the menu)
        if (eye_ == 0 && s.transforms[4][0] >= 1.0f) frame_world_++;
        return;
    }
    if (stereo_ && !both_ && !Together() && Lean('r')) {
        if (eye_ == 0) {
            Again keep;
            DrawFull(s, prim, start, count, indices, &keep);
            again_.push_back(keep);
            return;
        }
        if (eye_ == 1 && again_at_ < again_.size()) {
            const Again& a = again_[again_at_++];
            if (a.ok && a.gen == upload_gen_ && DrawAgain(s, a)) {
                g_perf_sum.again++;
                return;
            }
        }
    }
    DrawFull(s, prim, start, count, indices, nullptr);
}

// the viewport, scissor and the states set with each draw
void VulkanBackend::DrawState(const State& s, GuestExtent size, float W, float H) {
    SetViewport(0, 0, W, H);
    const float sc = W / size.w, sr = H / size.h;
    int32_t x0 = int32_t(s.viewport.x * sc), y0 = int32_t(s.viewport.y * sr);
    int32_t x1 = int32_t((s.viewport.x + s.viewport.w) * sc), y1 = int32_t((s.viewport.y + s.viewport.h) * sr);
    if (s.scissor_count) {
        x0 = std::max(x0, int32_t(s.scissors[0] * sc));
        y0 = std::max(y0, int32_t(s.scissors[1] * sr));
        x1 = std::min(x1, int32_t(s.scissors[2] * sc));
        y1 = std::min(y1, int32_t(s.scissors[3] * sr));
    }
    SetScissor(std::clamp(x0, 0, int32_t(W)), std::clamp(y0, 0, int32_t(H)), std::clamp(x1, 0, int32_t(W)),
               std::clamp(y1, 0, int32_t(H)));
    float bf[4];
    Color(SimpleState(s, kMBlendColor), bf);
    vkCmdSetBlendConstants(Cb(), bf);
    vkCmdSetStencilReference(Cb(), VK_STENCIL_FACE_FRONT_AND_BACK, SimpleState(s, kMStencilRef) & 0xFF);
}

// after a draw's rendering began
void VulkanBackend::NoteDrawn(bool real_depth) {
    if (RenderingBig()) {
        if (real_depth) pass_real_depth_ = true;
        return;
    }
    if (!draw_rt_ || !Lean('t')) return;
    Image* im = &draw_rt_->img;
    for (Image* f : fresh_)
        if (f == im) return;
    for (Image*& f : fresh_)
        if (!f) {
            f = im;
            return;
        }
}

// the right eye's way back from the pixel to the game's view space (game: that to the clip place), for both eyes' one pass:
// in fixed-function light 6's slots, as the left's are in 7's (BothHlsl)
bool BothRows(const float* eye_m2, const float* game, DrawConstants& c) {
    float m[16], inv[16];
    Mul4(eye_m2, game, m);
    if (!Invert4(m, inv)) return false;
    std::memcpy(c.lt[6][0], inv, sizeof(inv));
    return true;
}

// an explosion's light on the world's lit draws (not the additive ones: fire, flashes; not fixed-function draws
// that use light 7, whose slots carry it): the final clip back to the game's view space, and the blast there
bool VulkanBackend::BlastLight(const State& s, GuestExtent size, const float* eye_m, const float* eye_m2, bool listed, DrawConstants& c) {
    float lp[3], lc[3], lr;
    if (LightOn() && !both_ && eye_ != stereo::kScopeEye) return false;  // (the lighting pass has it: LightPass; the scope's view has no pass)
    if (!::game::ExplosionLight(lp, lc, lr)) return false;
    const float* P = s.transforms[kTsProjection].data();
    const auto& v = s.viewport;
    float pc[16], vpc[16], m[16], inv[16];
    Transpose(P, pc);
    float vpm[16] = {float(v.w) / size.w, 0, 0, 0, 0, float(v.h) / size.h, 0, 0, 0, 0, v.max_z - v.min_z, 0,
                     (2.0f * v.x + v.w) / size.w - 1, 1 - (2.0f * v.y + v.h) / size.h, v.min_z, 1};
    Transpose(vpm, vpc);
    Mul4(vpc, pc, m);
    if (DrawnBoth() && !BothRows(eye_m2, m, c)) return false;
    Mul4(eye_m, m, m);
    if (!Invert4(m, inv)) return false;
    float* L = c.lt[7][0];
    std::memcpy(L, inv, sizeof(inv));
    const float* V = s.transforms[kTsView].data();  // d3d rows: view = world · V
    for (int j = 0; j < 3; j++) L[16 + j] = lp[0] * V[j] + lp[1] * V[4 + j] + lp[2] * V[8 + j] + V[12 + j];
    L[19] = lr * kUnitsPerMetre;
    static const bool debug = std::filesystem::exists(app::ExeDir() / "dev_lightdebug");
    L[20] = lc[0], L[21] = lc[1], L[22] = lc[2], L[23] = debug ? 2.0f : 1.0f;
    std::memcpy(L + 24, g_host_vp, sizeof(g_host_vp));
    // (a check: the blast's place through the draw's own chain to the host's pixels, a few times)
    static int told = 0;
    if (told < 6 && eye_ == 0 && listed) {
        told++;
        float h[4];
        for (int r = 0; r < 4; r++) h[r] = m[r * 4] * L[16] + m[r * 4 + 1] * L[17] + m[r * 4 + 2] * L[18] + m[r * 4 + 3];
        if (h[3] != 0)
            LOGR("light: blast in view %.1f %.1f %.1f, reach %.1f; on screen at %.0f %.0f of %.0fx%.0f, depth %.4f",
                 L[16], L[17], L[18], L[19], g_host_vp[0] + (h[0] / h[3] + 1) * 0.5f * g_host_vp[2],
                 g_host_vp[1] + (1 - h[1] / h[3]) * 0.5f * g_host_vp[3], g_host_vp[2], g_host_vp[3], h[2] / h[3]);
    }
    static int lit = 0, told_lit = 0;
    static auto since = std::chrono::steady_clock::now();
    lit++;
    if (told_lit < 10 && std::chrono::steady_clock::now() - since > std::chrono::seconds(1)) {
        told_lit++, since = std::chrono::steady_clock::now();
        LOGR("light: %d draws lit in the last second (on %.0f, colour %.2f)", lit, c.lt[7][5][3], c.lt[7][5][0]);
        lit = 0;
    }
    return true;
}

// (Lean 'f') the shading rate by how far from the straight ahead a pixel is, in degrees: whole to the first, 2x1 to the second, 2x2
// past it. dev_fovea holds others. The eyes' views lean outward, each its own middle; one layer for both takes the finer
VkImageView VulkanBackend::FoveaMap(uint32_t w, uint32_t h) {
    const uint32_t mw = (w + fovea_tile_.width - 1) / fovea_tile_.width, mh = (h + fovea_tile_.height - 1) / fovea_tile_.height;
    if (fovea_ && fovea_.w == mw && fovea_.h == mh) return fovea_.view;
    // (one kept for each resolution)
    for (Image& k : fovea_kept_)
        if (k && k.w == mw && k.h == mh) return std::swap(k, fovea_), fovea_.view;
    xr::EyeView ev[2];
    if (!xr::RenderEye(0, ev[0]) || !xr::RenderEye(1, ev[1])) return VK_NULL_HANDLE;
    static const std::array<float, 2> deg = [] {
        std::array<float, 2> d{40, 50};
        if (std::ifstream f(app::ExeDir() / "dev_fovea"); f) f >> d[0] >> d[1];
        return d;
    }();
    if (fovea_) {
        Image& to = fovea_kept_[fovea_at_++ % std::size(fovea_kept_)];
        if (to) Retire(to);
        to = fovea_, fovea_ = {};
    }
    const float far1 = std::pow(std::tan(deg[0] / 57.29578f), 2.0f), far2 = std::pow(std::tan(deg[1] / 57.29578f), 2.0f);
    const uint32_t layers = fovea_layers_ ? 2 : 1;
    if (!CreateImage(fovea_, VK_FORMAT_R8_UINT, mw, mh, 1, layers, 1,
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR,
                     VK_IMAGE_VIEW_TYPE_2D_ARRAY)) {
        LOGR("vulkan: no picture for the shading rate: off");
        fovea_ok_ = false;
        return VK_NULL_HANDLE;
    }
    Alloc a = Upload(VkDeviceSize(mw) * mh * layers, 16);
    if (!a.cpu) { Retire(fovea_); return VK_NULL_HANDLE; }
    uint32_t n[3] = {};
    for (uint32_t l = 0; l < layers; l++)
        for (uint32_t y = 0; y < mh; y++)
            for (uint32_t x = 0; x < mw; x++) {
                float off = 1e9f;
                for (uint32_t e = l; e < (layers == 2 ? l + 1 : 2); e++) {
                    const float* t = ev[e].tan;
                    const float u = (x + 0.5f) * fovea_tile_.width / w, v = (y + 0.5f) * fovea_tile_.height / h;
                    const float tx = t[0] + (t[1] - t[0]) * u, ty = t[2] + (t[3] - t[2]) * v;
                    off = std::min(off, tx * tx + ty * ty);
                }
                const int k = off < far1 ? 0 : off < far2 ? 1 : 2;
                n[k]++;
                a.cpu[(size_t(l) * mh + y) * mw + x] = uint8_t(k == 0 ? 0 : k == 1 ? 1 << 2 : 1 << 2 | 1);  // log2 across << 2 | down
            }
    Transition(fovea_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy c{a.off, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, layers}, {0, 0, 0}, {mw, mh, 1}};
    vkCmdCopyBufferToImage(Cb(), a.buf, fovea_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    Transition(fovea_, VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR);
    LOGR("vulkan: shading by place, %ux%u of %ux%u pixels, whole to %.0f degrees, 2x1 to %.0f: %.0f%% whole, %.0f%% 2x1, %.0f%% 2x2", mw, mh,
         fovea_tile_.width, fovea_tile_.height, deg[0], deg[1], 100.0f * n[0] / (mw * mh * layers), 100.0f * n[1] / (mw * mh * layers),
         100.0f * n[2] / (mw * mh * layers));
    return fovea_.view;
}

// (Lean 'p') how coarse an effect (smoke, dust, fire, flashes) is shaded: 2 by 2x2 pixels, 1 by 2x1, 0 each. All by 2x2 showed
// as blocks (user 2026-12-28: "incredibly low poly compared to everything else"), each pixel whole kept the resolution down
// ("distance resolution was considerably lower": the same day). So 2x1 always, and 2x2 while the gpu is nearly full (EffectsLoad)
static uint32_t EffectRate(const State& s, bool world, bool listed) {
    if (!Lean('p') || !world || listed || !SimpleState(s, kMBlendEnable) || SimpleState(s, kMZWriteEnable)) return 0;
    static const bool old = std::filesystem::exists(app::ExeDir() / "dev_dust2x2");
    if (old) return 2;
    return g_effects_heavy ? 2 : 1;
}

// a draw's pixels shaded so: set after its pipeline's bound
void VulkanBackend::Coarse(uint32_t rate, bool world) {
    if (!shading_rate_) return;
    const VkExtent2D size = rate == 2 ? VkExtent2D{2, 2} : rate ? VkExtent2D{2, 1} : VkExtent2D{1, 1};
    // (the hud, the gun and the passes over the frame keep every pixel; smoke is as coarse as the edge already)
    const VkFragmentShadingRateCombinerOpKHR keep[2] = {VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR,
                                                        fovea_ok_ && world && !rate ? VK_FRAGMENT_SHADING_RATE_COMBINER_OP_REPLACE_KHR
                                                                                  : VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR};
    shading_rate_(Cb(), &size, keep);
    if (rate == 2) coarse_++;
}

void VulkanBackend::PushEye(const float* m, const float* m2, const float* clip) {
    float pc[36] = {};
    const bool both = DrawnBoth();
    std::memcpy(pc, m, 64);
    if (both) std::memcpy(pc + 16, m2 ? m2 : m, 64);
    if (clip) std::memcpy(pc + (both ? 32 : 16), clip, 16);
    vkCmdPushConstants(Cb(), layout_, VK_SHADER_STAGE_VERTEX_BIT, 0, both ? 144 : 80, pc);
}

bool VulkanBackend::DrawAgain(const State& s, const Again& r) {
    if (s.transforms[4][1] >= 1.0f) LightPass(eye_ & 1);
    Target* rt = r.has_rt ? EnsureTarget(s.rt, false) : nullptr;
    Target* ds = r.has_ds ? EnsureTarget(s.zs, true) : nullptr;
    if (!rt != !r.has_rt || !ds != !r.has_ds || (rt && ds && (rt->w != ds->w || rt->h != ds->h))) return false;
    if (rt && LatchCpuWrite(*rt)) UploadTarget(*rt, s.rt);
    if (r.lit >= 0 && CurrentFrame().used + 2 * kUboRange + 1024 > kUploadSize) return false;
    if (r.gen != upload_gen_) return false;  // (the upload above started the ring over)
    draw_rt_ = rt;
    draw_ds_ = ds;
    GuestExtent size;
    SurfaceSize(rt ? s.rt : s.zs, size.w, size.h);
    BeginRender(rt ? &rt->img : nullptr, ds ? &ds->img : nullptr);
    NoteDrawn(ds && !r.kept_ds);
    if (rt) rt->drawn = true;
    if (ds && !r.kept_ds) ds->drawn = true;
    if (range::Drawing() && RangeAfter(s)) RangeGlass(rt, ds);
    vkCmdBindPipeline(Cb(), VK_PIPELINE_BIND_POINT_GRAPHICS, r.pipe);
    vkCmdSetDepthBias(Cb(), r.bias[0], 0, r.bias[1]);
    const Target& bt = rt ? *rt : *ds;
    DrawState(s, size, float(bt.w), float(bt.h));
    // the camera, as DrawFull tells them apart
    float eye_m[16], bend[4] = {};
    std::memcpy(eye_m, kIdentity, sizeof(eye_m));
    const float* proj = s.transforms[kTsProjection].data();
    const bool listed = int(s.transforms[4][0]) == 1, overlay = s.transforms[4][1] >= 1.0f;
    const bool depth = s.rs[kRsZEnable] && CmpIndex(SimpleState(s, kMZFunc)) != 7;
    const bool persp = proj[11] != 0 && proj[15] == 0;
    const bool effect = !listed && scene_proj_ok_[1] && std::memcmp(proj, scene_proj_[1], 64) == 0;
    const bool world = (listed || effect) && !r.pretransformed && depth && persp;
    if (world && listed) {
        std::memcpy(scene_proj_[1], proj, 64);
        scene_proj_ok_[1] = true;
    }
    const bool hud = overlay && !last_theater_ && !world;
    if (world || hud) {
        VkExtent2D se = xr::ScreenExtent();
        bool ok = hud ? HudMatrix(eye_, float(se.width) / float(se.height), eye_m, int(s.transforms[4][1]) - 1, bend)
                      : EyeMatrix(s, size, eye_, false, eye_m);
        if (!ok) {
            std::memcpy(eye_m, kIdentity, sizeof(eye_m));
            stat_unmoved_++;
        }
    }
#if !defined(__ANDROID__)
    if (world && listed) LightKeep(eye_m, s, size, rt, ds);
#endif
    VkDeviceSize dc = r.dc;
    if (r.lit >= 0) {
        // (an explosion's light finds the pixel through the eye's own matrix)
        DrawConstants& c = again_c_[size_t(r.lit)];
        if (BlastLight(s, size, eye_m, nullptr, listed, c)) dc = Constants(&c, sizeof(c)).off;
    }
    BindSet(r.set, r.vc, dc);
    stat_draws_++;
    if (world) stat_world_++;
    if (world && !listed) stat_effect_++;
    if (hud) stat_hud_++;
    Coarse(EffectRate(s, world, listed), false);
    if (r.pretransformed && depth && !overlay) stat_flat_z_++;
    if (r.buffers) vkCmdBindVertexBuffers(Cb(), 0, r.buffers, r.vb, r.vo);
    PushEye(eye_m, nullptr, bend[3] != 0 ? bend : nullptr);
    if (r.index_count) {
        vkCmdBindIndexBuffer(Cb(), r.ib, r.io, r.index16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(Cb(), r.index_count, 1, 0, r.base, 0);
    } else {
        vkCmdDraw(Cb(), r.draw_count, 1, 0, 0);
    }
    if (world && listed) RangeSolid(eye_m, nullptr, s, size, rt, ds);
    return true;
}

// the world's eye matrix, the same for most of a frame's draws
bool VulkanBackend::WorldEye(const State& s, GuestExtent size, int eye, float* out) {
    EyeKept& k = eye_kept_[eye & 1];
    xr::EyeView ev;
    if (!xr::RenderEye(eye, ev)) return false;
    const float lift = ::game::VrViewLift(), slot[3] = {s.transforms[4][2], s.transforms[4][3], s.transforms[4][4]};
    if (!k.got || std::memcmp(&k.ev, &ev, sizeof(ev)) || k.lift != lift || std::memcmp(k.slot, slot, sizeof(slot)) ||
        std::memcmp(k.proj, s.transforms[kTsProjection].data(), 64) || std::memcmp(&k.vp, &s.viewport, sizeof(k.vp)) || k.size.w != size.w || k.size.h != size.h) {
        k.got = true, k.ev = ev, k.lift = lift, k.vp = s.viewport, k.size = size;
        std::memcpy(k.slot, slot, sizeof(slot)), std::memcpy(k.proj, s.transforms[kTsProjection].data(), 64);
        k.ok = EyeMatrix(s, size, eye, false, k.out);
    }
    if (k.ok) std::memcpy(out, k.out, 64);
    return k.ok;
}

// each 16x16 pixels' farthest depth, the left eye's picture beside the right's
// (N: how many 2x2 looks each way; COMPUTE: straight to the buffer)
const char* kFarthestHlsl = R"(
#ifdef COMPUTE
struct P { float4 size; };
[[vk::push_constant]] ConstantBuffer<P> push;
#define size push.size
RWStructuredBuffer<float> to : register(u0);
#else
cbuffer B : register(b1) { float4 size; };
#endif
Texture2D<float> dep0 : register(t0);
Texture2D<float> dep1 : register(t1);
SamplerState sam : register(s0);
struct O { float4 p : SV_Position; float2 uv : TEXCOORD0; };
O vs(uint id : SV_VertexID) {
    O o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.p = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
float Far(int2 at) {
    bool right = at.x >= int(size.z);
    if (right) at.x -= int(size.z);
    float2 px = float2(at) * 16 + 8.0 / N;
    float4 m = 0;
    [loop] for (int y = 0; y < N; y++)
        [loop] for (int x = 0; x < N; x++) {
            float2 uv = min(px + float2(x, y) * (16.0 / N), size.xy - 1) / size.xy;
            if (right) m = max(m, dep1.Gather(sam, uv)); else m = max(m, dep0.Gather(sam, uv));
        }
    return max(max(m.x, m.y), max(m.z, m.w));
}
#ifdef COMPUTE
[numthreads(8, 4, 1)] void csfar(uint3 id : SV_DispatchThreadID) {
    if (id.x < uint(size.z) * 2 && id.y < uint(size.w)) to[id.y * uint(size.z) * 2 + id.x] = Far(int2(id.xy));
}
#else
float4 psfar(O i) : SV_Target { return Far(int2(i.p.xy)); }
#endif
)";

// how the depth is read (dev_hide, letters, to compare): f all its pixels, q (the default) a quarter of them, 1 four a tile,
// c by compute, 3 every third frame
static bool HideBy(char c) {
    static const std::string by = [] {
        std::string s;
        std::ifstream f(app::ExeDir() / "dev_hide");
        return f >> s ? s : std::string("q");
    }();
    return by.find(c) != std::string::npos;
}

bool VulkanBackend::HidePipe(const std::string& hlsl) {
    auto& h = hide_;
    VkDescriptorSetLayoutBinding b[4] = {{vkshader::kBindingConstants, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                                         {vkshader::kBindingTextures, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                                         {vkshader::kBindingTextures + 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                                         {vkshader::kBindingSamplers, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}};
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 4, li.pBindings = b;
    if (vkCreateDescriptorSetLayout(dev_, &li, nullptr, &h.set_layout) != VK_SUCCESS) return false;
    VkPushConstantRange pr{VK_SHADER_STAGE_COMPUTE_BIT, 0, 16};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1, pl.pSetLayouts = &h.set_layout, pl.pushConstantRangeCount = 1, pl.pPushConstantRanges = &pr;
    if (vkCreatePipelineLayout(dev_, &pl, nullptr, &h.layout) != VK_SUCCESS) return false;
    VkDescriptorPoolSize sizes[3] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 8}, {VK_DESCRIPTOR_TYPE_SAMPLER, 4}};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 4, pi.poolSizeCount = 3, pi.pPoolSizes = sizes;
    if (vkCreateDescriptorPool(dev_, &pi, nullptr, &h.pool) != VK_SUCCESS) return false;
    const VkDescriptorSetLayout four[4] = {h.set_layout, h.set_layout, h.set_layout, h.set_layout};
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = h.pool, ai.descriptorSetCount = 4, ai.pSetLayouts = four;
    if (vkAllocateDescriptorSets(dev_, &ai, h.set) != VK_SUCCESS) return false;
    uint64_t hash;
    VkShaderModule m = Module(hlsl, "csfar", vkshader::Stage::Compute, hash);
    if (!m) return false;
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, m, "main", nullptr};
    ci.layout = h.layout;
    return vkCreateComputePipelines(dev_, VK_NULL_HANDLE, 1, &ci, nullptr, &h.pipe) == VK_SUCCESS;
}

// the world's depth, just drawn, to the processor (read some frames on)
void VulkanBackend::HideTake() {
    Image* from = std::exchange(hide_.from, nullptr);
    if (!from || hide_.busy || hide_.bad || !hide_.now.ok || hide_.frame != presents_ || !from->layer[0] || !from->layer[1] || from->samples != 1) return;
    if (HideBy('3') && presents_ % 3) return;
    auto* slot = &hide_.slot[(HideBy('3') ? presents_ / 3 : presents_) % 4];
    if (slot->fence > Completed()) return;
    const uint32_t tw = (from->w + cull::kTile - 1) / cull::kTile, th = (from->h + cull::kTile - 1) / cull::kTile;
    constexpr uint32_t kMost = 256;  // (4096 pixels)
    if (tw > kMost || th > kMost) return;
    hide_.busy = true;
    static const bool compute = HideBy('c');
    static const std::string hlsl = std::string(compute ? "#define COMPUTE 1\n" : "") + "#define N " + (HideBy('f') ? "8" : HideBy('1') ? "1" : "4") + "\n" + kFarthestHlsl;
    if (compute && !hide_.pipe && !HidePipe(hlsl)) hide_.bad = true;
    VkPipeline pipe = compute ? hide_.pipe : FullScreenPipeline(hlsl.c_str(), "psfar", VK_FORMAT_R32_SFLOAT, VK_FORMAT_UNDEFINED, false);
    if (!compute && !hide_.img && !CreateImage(hide_.img, VK_FORMAT_R32_SFLOAT, kMost * 2, kMost, 1, 1, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                                   VK_IMAGE_VIEW_TYPE_2D)) hide_.bad = true;
    if (!slot->buf.buf && !CreateBuffer(slot->buf, kMost * kMost * 2 * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true)) hide_.bad = true;
    if (!pipe || hide_.bad) {
        hide_.bad = true, hide_.busy = false;
        LOGR("sight: the depth can't be read: hidden draws stay");
        return;
    }
    Transition(*from, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    const float k[4] = {float(from->w), float(from->h), float(tw), float(th)};
    if (compute) {
        const VkDescriptorSet set = hide_.set[slot - hide_.slot];  // (its last use is done: the fence above)
        VkDescriptorBufferInfo bi{slot->buf.buf, 0, VK_WHOLE_SIZE};
        VkDescriptorImageInfo ii[3] = {{VK_NULL_HANDLE, from->layer[0], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                       {VK_NULL_HANDLE, from->layer[1], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {point_, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}};
        VkWriteDescriptorSet w[4];
        const uint32_t at[4] = {vkshader::kBindingConstants, vkshader::kBindingTextures, vkshader::kBindingTextures + 1, vkshader::kBindingSamplers};
        for (int i = 0; i < 4; i++) {
            w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w[i].dstSet = set, w[i].dstBinding = at[i], w[i].descriptorCount = 1;
            w[i].descriptorType = i == 0 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : i == 3 ? VK_DESCRIPTOR_TYPE_SAMPLER : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            if (i) w[i].pImageInfo = &ii[i - 1]; else w[i].pBufferInfo = &bi;
        }
        vkUpdateDescriptorSets(dev_, 4, w, 0, nullptr);
        const VkPipelineStageFlags pixel = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
        VkMemoryBarrier in{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_READ_BIT};
        vkCmdPipelineBarrier(Cb(), pixel, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &in, 0, nullptr, 0, nullptr);
        PassTime(true, 2);
        vkCmdBindPipeline(Cb(), VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
        vkCmdBindDescriptorSets(Cb(), VK_PIPELINE_BIND_POINT_COMPUTE, hide_.layout, 0, 1, &set, 0, nullptr);
        vkCmdPushConstants(Cb(), hide_.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 16, k);
        vkCmdDispatch(Cb(), (tw * 2 + 7) / 8, (th + 3) / 4, 1);
        PassTime(false, 0);
        VkMemoryBarrier out{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
        vkCmdPipelineBarrier(Cb(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT | pixel, 0, 1, &out, 0, nullptr, 0, nullptr);
    } else {
    Alloc cb = Constants(k, sizeof(k));
    const VkImageView views[4] = {from->layer[0], from->layer[1], VK_NULL_HANDLE, VK_NULL_HANDLE};
    const VkSampler samplers[4] = {point_, point_, point_, point_};
    VkDescriptorSet set = Set(views, samplers);
    BeginRender(&hide_.img, nullptr);
    vkCmdBindPipeline(Cb(), VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    BindSet(set, cb.off, cb.off);
    SetViewport(0, 0, float(tw * 2), float(th));
    SetScissor(0, 0, int32_t(tw * 2), int32_t(th));
    vkCmdDraw(Cb(), 3, 1, 0, 0);
    EndRender("depths");
    Transition(hide_.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy c{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {tw * 2, th, 1}};
    vkCmdCopyImageToBuffer(Cb(), hide_.img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, slot->buf.buf, 1, &c);
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(Cb(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    }
    slot->fence = value_ + 1;
    slot->of.view = hide_.now, slot->of.frame = presents_, slot->of.cams = hide_.cams;
    slot->of.w = int(from->w), slot->of.h = int(from->h), slot->of.tw = int(tw), slot->of.th = int(th);
    slot->of.size.clear();  // (not read yet)
    hide_.busy = false;
}

// once a frame: the newest depth that has come
void VulkanBackend::HideLook() {
    hide_.looked = presents_ + 1;
    hide_.use = nullptr;
    const uint64_t done = Completed();
    for (auto& s : hide_.slot) {
        if (!s.fence || s.fence > done || presents_ - s.of.frame > (HideBy('3') ? 6u : 4u)) continue;
        if (!hide_.use || s.of.frame > hide_.use->frame) hide_.use = &s.of;
    }
    if (!hide_.use || !hide_.use->size.empty()) return;
    for (auto& s : hide_.slot)
        if (&s.of == hide_.use) s.of.Fill(reinterpret_cast<const float*>(s.buf.mem.map));
    auto& k = hide_.kept[hide_.use->frame % 8];
    if (k.frame != hide_.use->frame) return;
    const uint32_t before = hide_.unproven;
    for (const auto& o : k.out) {
        bool ok = true;
        for (int e = 0; e < 2 && ok; e++) {
            double to[4][4];
            cull::On(hide_.use->view.eye[e], o.world, to);
            ok = hide_.use->Behind(e, to, o.box, 0, 0, true);
        }
        (ok ? hide_.proven : hide_.unproven)++;
    }
    if (hide_.unproven - before > 5) {
        float f = 0, n = 0;
        hide_.use->Over(0, 0, 0, hide_.use->w - 1, hide_.use->h - 1, f, n);
        LOGR("sight: frame %llu: %u of %zu not sure; its cameras %u, tiles %.1f to %.1f m, the eye at %.2f %.2f %.2f looking %.2f %.2f %.2f, %dx%d",
             (unsigned long long)hide_.use->frame, hide_.unproven - before, k.out.size(), hide_.use->cams, n, f, hide_.use->view.at[0][0], hide_.use->view.at[0][1],
             hide_.use->view.at[0][2], hide_.use->view.ahead[0][0], hide_.use->view.ahead[0][1], hide_.use->view.ahead[0][2], hide_.use->w, hide_.use->h);
    }
    k.out.clear(), k.frame = 0;
}

// a world draw wholly behind what an earlier frame's depth has in front, for both eyes
bool VulkanBackend::Hidden(const State& s, GuestExtent size, const float (*eyes)[16], cull::Mapped& m, const cull::Box& box) {
    if (!Lean('h') || hide_.rest || !DrawnBoth() || hide_.bad) return false;
    const float* V = s.transforms[kTsView].data();
    const float* P = s.transforms[kTsProjection].data();
    const auto& v = s.viewport;
    // this frame's camera
    if (s.transforms[4][0] == 1.0f) {
        float has[16 * 5 + 8] = {};
        std::memcpy(has, V, 64), std::memcpy(has + 16, P, 64), std::memcpy(has + 32, eyes, 128);
        has[64] = float(v.x), has[65] = float(v.y), has[66] = float(v.w), has[67] = float(v.h), has[68] = v.min_z, has[69] = v.max_z;
        has[70] = float(size.w), has[71] = float(size.h);
        if (std::memcmp(has, hide_.had, sizeof(has)) || hide_.frame != presents_) {
            if (std::memcmp(has, hide_.had, sizeof(has))) {
                std::memcpy(hide_.had, has, sizeof(has));
                auto of = [](const float* f, bool flip) {
                    cull::Mat o;
                    for (int i = 0; i < 16; i++) o[i] = flip ? f[i % 4 * 4 + i / 4] : f[i];
                    return o;
                };
                const double z = double(v.max_z) - v.min_z;
                const cull::Mat vp = {double(v.w) / size.w, 0, 0, (2.0 * v.x + v.w) / size.w - 1, 0, double(v.h) / size.h, 0, 1 - (2.0 * v.y + v.h) / size.h,
                                      0, 0, z, v.min_z, 0, 0, 0, 1};
                const cull::Mat g = cull::Mul(cull::Mul(vp, of(P, true)), of(V, true));
                cull::View& w = hide_.now;
                w.ok = cull::Invert(g, hide_.back);
                for (int e = 0; e < 2; e++) w.eye[e] = cull::Mul(of(eyes[e], false), g);
                w.a = z * P[10] / P[11] + v.min_z, w.b = z * P[14];
                w.ok = w.ok && cull::MakeView(w);
                hide_.gen++;
                hide_.cams = hide_.frame == presents_ ? hide_.cams + 1 : 1;
            }
            hide_.frame = presents_;
            hide_.moved_of = 0;
        }
    }
    if (hide_.frame != presents_ || !hide_.now.ok || s.rs[kRsStencilEnable]) return false;
    const uint32_t zf = CmpIndex(SimpleState(s, kMZFunc));
    if (zf < 1 || zf > 3) return false;  // (less, equal, less or equal)
    if (hide_.looked != presents_ + 1) HideLook();
    if (!hide_.use) return false;
    const cull::Depths& d = *hide_.use;
    if (hide_.moved_of != d.frame + 1) {
        hide_.moved_of = d.frame + 1;
        hide_.age += uint32_t(presents_ - d.frame), hide_.uses++;
        for (int e = 0; e < 2; e++) {
            double l = 0, dot = 0;
            for (int i = 0; i < 3; i++) l += std::pow(hide_.now.at[e][i] - d.view.at[e][i], 2), dot += hide_.now.ahead[e][i] * d.view.ahead[e][i];
            // (and a hand's width a second it may have gone on by)
            hide_.moved[e] = std::sqrt(l) + 0.01, hide_.turned[e] = std::acos(std::clamp(dot, -1.0, 1.0)) * d.w;
        }
    }
    if (hide_.moved[0] > 0.6 || hide_.moved[1] > 0.6 || hide_.turned[0] > d.w * 0.35) return false;  // (elsewhere)
    // (this matrix's own, found once for each depth)
    const uint64_t of = (hide_.gen << 24) ^ (d.frame + 1);
    if (m.old_of != of) {
        m.old_of = of;
        cull::On(hide_.back, m.col, m.world);
        for (int e = 0; e < 2; e++) cull::On(d.view.eye[e], m.world, m.old[e]);
    }
    hide_.tested++;
    static const bool check = std::filesystem::exists(app::ExeDir() / "dev_hidecheck");
    if (check && d.Behind(0, m.old[0], box, 0, 0, true) && d.Behind(1, m.old[1], box, 0, 0, true)) hide_.could++;
    for (int e = 0; e < 2; e++)
        if (!d.Behind(e, m.old[e], box, hide_.moved[e], hide_.turned[e], false)) return false;
    if (check) {
        auto& k = hide_.kept[presents_ % 8];
        if (k.frame != presents_) k.frame = presents_, k.out.clear();
        k.out.emplace_back();
        std::memcpy(k.out.back().world, m.world, sizeof(m.world)), k.out.back().box = box;
    }
    return true;
}

// a world draw outside what the eyes see. settle: draw it as far as its textures and pipeline
bool VulkanBackend::OutOfSight(const State& s, const Assembled& a, const DrawShaders& sh, bool& settle) {
    if (!stereo_ || !Lean('u') || cull_rest_ || eye_ == stereo::kScopeEye || last_theater_ || pause_) return false;
    const Target* t = draw_rt_ ? draw_rt_ : draw_ds_;
    if (!t || t->gw != guest_w_ || t->gh != guest_h_ || a.pretransformed || s.transforms[4][1] >= 1.0f) return false;
    // (the world's as DrawFull has it below)
    const float* proj = s.transforms[kTsProjection].data();
    const int mark = int(s.transforms[4][0]), pe = eye_ & 1;
    if (mark == 2 || !s.rs[kRsZEnable] || CmpIndex(SimpleState(s, kMZFunc)) == 7 || proj[11] == 0 || proj[15] != 0) return false;
    if (mark == 1) std::memcpy(scene_proj_[pe], proj, 64), scene_proj_ok_[pe] = true;
    else if (!scene_proj_ok_[pe] || std::memcmp(proj, scene_proj_[pe], 64)) return false;
    cull_n_[0]++;
    if (!sh.prog) return cull_n_[3]++, false;
    auto it = cull_progs_.find(s.vs->hash);
    if (it == cull_progs_.end()) it = cull_progs_.emplace(s.vs->hash, std::make_pair(cull::Slice(s.vs->program), cull::Maps{})).first;
    auto& [prog, maps] = it->second;
    if (!prog.ok) return cull_n_[4]++, false;
    const VertexElement& e = a.elements[0];
    if (a.topology != Topology::Triangles || !(a.regs & 1) || (e.format != 6 && e.format != 2) || (a.decode & 15) || e.buffer >= a.buffer_count ||
        (a.buffers[0].bytes == 5280 && a.index_count == 479) || (a.buffers[0].bytes == 10032 && a.index_count == 652))  // (6: three floats, 2 four; the last two the world's grenade and its crate, drawn with our M67)
    {
        static std::set<uint64_t> told;
        if (told.size() < 12 && told.insert(uint64_t(e.format) << 8 | (a.decode & 15) << 4 | uint64_t(a.topology)).second)
            LOGR("sight: a draw not told: position format %u, decode %u, topology %u, regs %x", e.format, uint32_t(a.decode & 15), uint32_t(a.topology), a.regs);
        return cull_n_[6]++, false;
    }
    const VertexBuffer& b = a.buffers[e.buffer];
    if (!b.src || b.stride < e.offset + (e.format == 2 ? 16u : 12u) || b.src == a.gathered[e.buffer].data() || b.src == reinterpret_cast<const uint8_t*>(a.vertices.data()))
        return cull_n_[6]++, false;
    GuestExtent size;
    SurfaceSize(draw_rt_ ? s.rt : s.zs, size.w, size.h);
    const float surf[3] = {float(size.w), float(size.h), 1.0f / s.zscale};
    cull::Mapped* mapped = maps.Find(prog, s.vsc.data(), surf);
    if (!mapped) return cull_n_[4]++, false;
    // (always both eyes: the right one may be drawn from the left's list)
    float eyes[2][16];
    if (!WorldEye(s, size, 0, eyes[0]) || !WorldEye(s, size, 1, eyes[1])) return false;
    const cull::Box* box = boxes_.Of(b.src + e.offset, b.stride, b.bytes / b.stride, presents_, e.format == 2);
    if (!box) return cull_n_[5]++, false;
    if (!cull::Outside(*mapped, eyes, *box)) {
        if (!Hidden(s, size, eyes, *mapped, *box)) return false;
        hide_.n++;
    } else {
        cull_n_[1]++;
    }
    for (uint32_t i = 0; i < a.buffer_count; i++) cull_n_[2] += a.buffers[i].bytes;
    cull_n_[2] += a.index_count * (a.index16 ? 2 : 4) + 2 * kUboRange;
    if (eye_ == 0) frame_world_++;
    const uint64_t key = uint64_t(uintptr_t(b.src)) * 0x9E3779B97F4A7C15ull ^ s.vs->hash ^ uint64_t(uintptr_t(a.index_src)) << 20;
    uint64_t& last = cull_bound_.At(key, presents_);
    if ((settle = !last || presents_ - last > 200 + (key >> 32 & 127))) last = presents_;
    return true;
}

// each frame: dev_cullcheck's counts of some frames ago
void VulkanBackend::CullFrame() {
#if !defined(__ANDROID__)
    static const bool check = std::filesystem::exists(app::ExeDir() / "dev_cullcheck");
    if (!check) return;
    static const bool every = std::filesystem::exists(app::ExeDir() / "dev_cullall");
    cull_all_ = every;
    if (!cull_q_[0])
        for (VkQueryPool& q : cull_q_) {
            VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            qi.queryType = VK_QUERY_TYPE_OCCLUSION, qi.queryCount = 4096;
            if (vkCreateQueryPool(dev_, &qi, nullptr, &q) != VK_SUCCESS) return;
            vkCmdResetQueryPool(Cb(), q, 0, 4096);
        }
    cull_qi_ = (cull_qi_ + 1) % 4;
    std::vector<uint64_t> n(cull_qn_[cull_qi_]);
    if (!n.empty() && vkGetQueryPoolResults(dev_, cull_q_[cull_qi_], 0, uint32_t(n.size()), n.size() * 8, n.data(), 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) == VK_SUCCESS)
    {
        if (cull_all_) {
            // hidden: in sight, not a pixel of it drawn; over: pixels drawn over the picture's own, by solid draws and by the rest
            static double sum[8] = {};
            for (size_t i = 0; i < cull_ix_[cull_qi_].size() && i * 2 + 1 < n.size(); i++) {  // (both eyes in one pass only)
                const auto [ix, how] = cull_ix_[cull_qi_][i];
                const uint64_t px = n[i * 2] + n[i * 2 + 1];
                if (how & 1) { cull_n_[7] += px != 0; continue; }
                sum[0]++, sum[1] += ix, sum[2] += !px, sum[3] += px ? 0 : ix, sum[how & 2 ? how & 4 ? 6 : 4 : 5] += double(px);
            }
            cull_ix_[cull_qi_].clear();
            if (++sum[7] >= 120) {
                const double px = 2.0 * guest_w_ * scale_x_ * guest_h_ * scale_ * std::max(world_ms_, 1u);
                LOGR("sight: in sight %.0f draws, %.0fk indices; hidden %.0f, %.0fk; the picture covered %.2f times by solids, %.2f by cut-outs, %.2f by the rest", sum[0] / sum[7], sum[1] / sum[7] / 1000,
                     sum[2] / sum[7], sum[3] / sum[7] / 1000, sum[4] / sum[7] / px, sum[6] / sum[7] / px, sum[5] / sum[7] / px);
                std::memset(sum, 0, sizeof(sum));
            }
        } else {
            for (uint64_t v : n) cull_n_[7] += v != 0;
        }
    }
    cull_qn_[cull_qi_] = 0;
    vkCmdResetQueryPool(Cb(), cull_q_[cull_qi_], 0, 4096);
#endif
}

void VulkanBackend::DrawFull(const State& s, uint32_t prim, uint32_t start, uint32_t count, const uint8_t* indices,
                             Again* keep) {
    if (eye_ == stereo::kScopeEye && (s.transforms[4][0] == 2.0f || s.transforms[4][1] >= 1.0f)) return;
    // the lighting before the gun's and the hud's first draw (PCVR)
    // (the hud's, not the gun's: the game draws the gun right after the world's first draw, the pass then lit almost
    // nothing and a later one now and then lit it all: the flicker, user 2026-12-17)
    if (s.transforms[4][1] >= 1.0f) LightPass(eye_ & 1);
    if (DepthCopy(s)) return;
    Assembled& a = asm_;
    if (!Assemble(s, prim, start, count, indices, a)) return;

    // the targets, CPU writes to them first
    Target* rt = EnsureTarget(s.rt, false);
    Target* ds = s.rs[kRsZEnable] || s.rs[kRsStencilEnable] ? EnsureTarget(s.zs, true) : nullptr;
    if (rt && ds && (rt->w != ds->w || rt->h != ds->h)) ds = nullptr;
    if (!rt && !ds) return;
    if (rt && LatchCpuWrite(*rt)) UploadTarget(*rt, s.rt);
    draw_rt_ = rt;
    draw_ds_ = ds;

    DrawShaders sh = ClassifyShaders(s, a);
    if (sh.prog) EnsureProgramHash(s);
    // (its textures and pipeline are still seen to now and then: made as it comes into sight, they'd hold that frame up)
    bool settle = false;
    static const bool timed = std::filesystem::exists(app::ExeDir() / "dev_culltime");
    const auto t0 = timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const bool out_of_sight = OutOfSight(s, a, sh, settle);
    if (timed) cull_ms_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (out_of_sight && !settle && !cull_q_[0]) return;
    sh.vkey = VertexKey(s, a, sh);
    EnsureVertexShader(s, a, sh);

    DrawTextures stages;
    const uint32_t trades = Trades(s, a);
    trade_ = trades != 0;
    // (not drawn after all: back as they were)
    struct Back {
        VulkanBackend& b;
        ~Back() {
            if (b.traded_ && b.draw_rt_) std::swap(b.draw_rt_->img, b.draw_rt_->fb), b.draw_rt_->fb.junk = false;
            b.trade_ = b.traded_ = false;
        }
    } back{*this};
    if (!BindStageTextures(s, stages) || !draw_rt_ && !draw_ds_) return;
    trade_ = false;
    // a draw with no use for depth in a rendering that has it, or that'll want it (Lean 'd'): the depth stays attached,
    // untested, where a rendering of the colour alone would end it and load the whole eye again
    bool kept_ds = false;
    if (stereo_ && draw_rt_ && !draw_ds_ && draw_rt_->w * draw_rt_->h >= 1000000 && Lean('d')) {
        Target* z = FindTarget(s.zs, true);
        bool read = false;
        for (int i = 0; z && i < 4; i++) read |= stages.view[i] && (stages.view[i] == z->img.view || stages.view[i] == z->fb.view);
        if (z && !read && z->w == draw_rt_->w && z->h == draw_rt_->h) {
            const bool here = rendering_ && rend_color_ == &draw_rt_->img;
            if (here ? rend_depth_ == &z->img : big_no_ + 1 < 32 && want_depth_[std::clamp(eye_, 0, 2)][big_no_ + 1])
                draw_ds_ = z, kept_ds = true;
        }
    }
    if (stereo_ && s.transforms[4][0] == 2.0f && hd::On() && stages.hash[0]) {
        // the gun list's textures, once each: does the HD pack have them (user 2026-11-29: with HD on the guns
        // didn't change)
        for (int i = 0; i < 4; i++)
            if (stages.hash[i] && hd::Protect(stages.hash[i]))
                if (auto it = hd_.find(stages.hash[i]); it != hd_.end()) hd_bytes_ -= it->second.bytes, Retire(it->second.img), hd_.erase(it);
        static std::set<uint64_t> seen;
        if (seen.insert(stages.hash[0]).second)
            LOGR("hd: gun list texture %016llx (draw of %u indices): %s", (unsigned long long)stages.hash[0],
                 a.index_count, stages.hd[0] ? "the pack's" : hd::g_avail.count(stages.hash[0]) ? "the pack's, loading" : "none in the pack");
    }
    if (!game::Opt().bloom && GlowComposite(s, stages)) return;
    PixelKey pk = MakePixelKey(s, stages.info);
    PsoKey k;
    uint32_t samples = 1;
    VkPipeline pipe = VK_NULL_HANDLE;
    auto drawn_samples = [&] { return RendSamples(draw_rt_ ? &draw_rt_->img : nullptr, draw_ds_ ? &draw_ds_->img : nullptr); };
    auto make_pipe = [&] {
    samples = drawn_samples();
    sh.pkey = Hash(&pk, sizeof(pk));
    uint32_t cover = 0;
    if (draw_rt_ && samples > 1 && !pk.quad && SimpleState(s, kMAlphaTestEnable)) {
        const uint32_t f = CmpIndex(SimpleState(s, kMAlphaFunc)), ref = SimpleState(s, kMAlphaRef) & 0xFF;
        // (the forest's leaves are blended as well, cut at half and written to the depth: hard edges all the same. Smoke
        // and glass, tested against nearly nothing, aren't cut-outs)
        const bool cut = !SimpleState(s, kMBlendEnable) || (ref >= 64 && SimpleState(s, kMZWriteEnable));
        if (cut && ((f == 4 && ref < 255) || (f == 6 && ref > 0))) cover = samples;
    }
    if (cover) sh.pkey ^= 0x9E3779B97F4A7C15ull * cover;
    if (traded_) sh.pkey ^= kTradeSalt * trades;
    EnsurePixelShader(pk, sh, cover, Lean('z') && !cover && !SimpleState(s, kMAlphaTestEnable), stages.layered, traded_ ? trades : 0);
    if (!sh.vs || !sh.ps) return false;
    BuildPipelineKey(s, a, sh, k);
    if (traded_) k.blend = k.src = k.dst = k.op = 0, k.wmask = 0xF;  // (the shader's mixing)
    pipe = EnsurePipeline(k, sh.vs, sh.ps);
    return pipe != VK_NULL_HANDLE;
    };
    if (!make_pipe()) return;
    if (out_of_sight && !cull_q_[0]) return;

    // a gun mirrored or mended (vr_gun.cpp: the AK, the M249's and WA2000's right sides, ...): the draw's vertices and indices swapped for ours below,
    // after the posing (which reads the game's)
    const uint8_t* mirror_v = nullptr;
    const void* mirror_i = nullptr;
    uint32_t mirror_vbytes = 0, mirror_icount = 0;
    const bool mirror = stereo_ && s.transforms[4][0] == 2.0f && s.transforms[4][4] == 1.0f &&
                        !IsArms(a.index_count) && a.buffer_count == 1 && a.index_count &&
                        ::game::VrMirror(a.buffers[0].src, a.buffers[0].stride, a.buffers[0].bytes, a.index_src,
                                         a.index16, a.index_count, a.base_vertex, a.strip, mirror_v, mirror_vbytes, mirror_i,
                                         mirror_icount);
    // dev_dumpgun: each gun draw's texture (stage 0) saved once, decoded to BGRA (with its mesh, vr_gun.cpp)
    static const bool dump_guns = std::filesystem::exists(app::ExeDir() / "dev_dumpgun");
    if (dump_guns && stereo_ && s.transforms[4][0] == 2.0f && s.transforms[4][4] == 1.0f && !IsArms(a.index_count)) {
        // (by the gun as well: the guns' textures load at one address in turn)
        static std::set<std::pair<uint32_t, uint32_t>> saved;
        TextureDesc d;
        if (s.textures[0] && Describe(s.textures[0], d) && !d.cube && d.depth == 1 &&
            saved.insert({d.data, a.index_count}).second) {
            std::vector<uint8_t> px;
            uint32_t pitch = 0;
            DecodeLevel(d, 0, 0, static_cast<const uint8_t*>(kernel::HostPtr(d.data)), nullptr, px, pitch);
            const FormatInfo& fi = Format(d.format);
            if (fi.compressed) {
                std::vector<uint8_t> texels;
                DecodeDxt(fi.host, px, pitch, d.width, d.height, 1, texels);
                px.swap(texels);
                pitch = d.width * 4;
            }
            if (px.size() >= size_t(pitch) * d.height) ::game::VrDumpGunTexture(d.data, px.data(), pitch, d.width, d.height);
        }
    }
    // dev_dumpworld: the world list's meshes that first show up after a weapon's dropped as a pickup (its world
    // model: the G36C's stock, user 2026-12-01), each once with its constants and its texture (dumps/world_*)
    static const bool dump_world = std::filesystem::exists(app::ExeDir() / "dev_dumpworld");
    if (dump_world && s.transforms[4][0] != 2.0f && a.index_src && a.index_count && a.buffer_count >= 1 &&
        a.buffers[0].src && a.buffers[0].stride) {
        static std::set<uint64_t> before, saved;
        const uint64_t key = uint64_t(a.index_count) << 16 | a.buffers[0].stride;
        const int64_t drop = ::weapons::LastDropMs();
        const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now().time_since_epoch()).count();
        if (!drop || now < drop + 300) {
            before.insert(key);
        } else if (now < drop + 15000 && !before.count(key) && saved.size() < 40 && saved.insert(key).second) {
            auto dir = app::ExeDir() / "dumps";
            std::filesystem::create_directories(dir);
            const std::string stem = "world_" + std::to_string(a.index_count) + "_" + std::to_string(a.buffers[0].stride);
            if (FILE* f = std::fopen((dir / (stem + ".bin")).string().c_str(), "wb")) {
                int32_t head[6] = {int32_t(a.buffers[0].bytes / a.buffers[0].stride), int32_t(a.index_count), a.index16,
                                   a.base_vertex, a.strip, int32_t(a.buffers[0].stride)};
                std::fwrite(head, sizeof(head), 1, f);
                std::fwrite(a.buffers[0].src, 1, size_t(head[0]) * a.buffers[0].stride, f);
                std::fwrite(a.index_src, a.index16 ? 2 : 4, a.index_count, f);
                std::fwrite(s.vsc.data(), sizeof(s.vsc), 1, f);
                std::fclose(f);
            }
            TextureDesc d;
            if (s.textures[0] && Describe(s.textures[0], d) && !d.cube && d.depth == 1) {
                std::vector<uint8_t> px;
                uint32_t pitch = 0;
                DecodeLevel(d, 0, 0, static_cast<const uint8_t*>(kernel::HostPtr(d.data)), nullptr, px, pitch);
                const FormatInfo& fi = Format(d.format);
                if (fi.compressed) {
                    std::vector<uint8_t> texels;
                    DecodeDxt(fi.host, px, pitch, d.width, d.height, 1, texels);
                    px.swap(texels);
                    pitch = d.width * 4;
                }
                const std::string tn = stem + "_" + std::to_string(d.width) + "x" + std::to_string(d.height) + ".bgra";
                if (FILE* f = std::fopen((dir / tn).string().c_str(), "wb")) {
                    for (uint32_t y = 0; y < d.height && size_t(pitch) * (y + 1) <= px.size(); y++)
                        std::fwrite(px.data() + size_t(pitch) * y, 4, d.width, f);
                    std::fclose(f);
                }
            }
            LOGR("dev_dumpworld: %s (%u bytes of vertices, %u streams, list %.0f, stereo %d)", stem.c_str(),
                 a.buffers[0].bytes, a.buffer_count, s.transforms[4][0], int(stereo_));
        }
    }
    // everything uploaded before the rendering: a full ring flushes
    VkDeviceSize need = 2 * kUboRange + 1024;
    if (mirror) need += mirror_vbytes + VkDeviceSize(mirror_icount) * 4;
    for (uint32_t i = 0; i < a.buffer_count; i++) need += a.buffers[i].bytes + 16;
    need += VkDeviceSize(a.index_count) * 4 + 16;
    if (need < kUploadSize / 4 && CurrentFrame().used + need > kUploadSize) g_ring_over++, Submit(true, false);
    GuestExtent size;
    SurfaceSize(draw_rt_ ? s.rt : s.zs, size.w, size.h);
    DrawConstants c{};
    FillSurfaceConstants(s, size, c);
    FillFogConstants(s, c);
    FillCombinerConstants(s, c);
    FillTextureConstants(s, stages, c);
    if (sh.fixed_transform) {
        FillTransformConstants(s, size, c);
        FillLightConstants(s, sh.fk, c);
    }
    // own hands: the arms' bones posed by vr_gun.cpp, the game's own left as they are elsewhere
    Alloc vc;
    static std::array<std::array<float, 4>, 192> hand_mag;  // the extra draw's constants (VrHandMag)
    bool hand_mag_on = false, drop_gun = false, stock_on = false;
    bool dual = false;      // the left hand has the same gun (onslaught's DUAL WIELD): drawn again there, its own bones
    static std::array<std::array<float, 4>, 192> dual_c;
    bool gun_away = false;  // the gun list's own draw not drawn (its rigid parts, the game's silencer, aren't collapsed)
    const uint8_t* stock_v = nullptr;
    const uint16_t* stock_i = nullptr;
    uint32_t stock_vbytes = 0, stock_icount = 0;
    // dev_hidebone in the app folder holds a bone number: that bone collapsed in every gun list draw (to see what it
    // is). The constants are copied below, so the change goes through a local copy
    // (several numbers: each hidden; "lo-hi" ranges in steps of 3 too, written as two numbers with a minus: 0 -129)
    static const std::vector<int> hide_bones = [] {
        std::vector<int> v;
        if (FILE* f = std::fopen((app::ExeDir() / "dev_hidebone").string().c_str(), "r")) {
            int b, prev = -1;
            while (std::fscanf(f, "%d", &b) == 1) {
                if (b < 0 && prev >= 0)
                    for (int k = prev + 3; k <= -b; k += 3) v.push_back(k);
                else v.push_back(b);
                prev = b < 0 ? -1 : b;
            }
            std::fclose(f);
        }
        return v;
    }();
    static State hidden_state;  // (46 KB: not cleared for every draw)
    const State* sp = &s;
    if (!hide_bones.empty() && s.transforms[4][0] == 2.0f) {
        hidden_state = s;
        // collapsed onto bone 75's origin (the AK's body): vertices only partly weighted to it move a little, not
        // metres
        for (int hb : hide_bones)
            if (hb >= 0 && hb <= 129)
                for (int r = 0; r < 3; r++) hidden_state.vsc[60 + hb + r] = {0, 0, 0, s.vsc[60 + 75 + r][3]};
        sp = &hidden_state;
    }
    const State& sv = *sp;
    // our models' own textures (vr_gun.cpp), each made once: 1 the M67 (the hand's grenade, every grenade the world
    // draws), 2 the M433 (the grenade launcher's round)
    // 3 the AK's rounds (the user's photo unwrapped: app asset vr/ak_round.png)
    // 4 onslaught's cards and their pouch (vr/cards.png, tools/cards; the pouch's cloth put in off the disc)
    static Image own_tex[5];
    auto own_ready = [&](int id) {
        static bool tried[5] = {};
        if (!tried[id]) {
            tried[id] = true;
            std::vector<uint8_t> px;
            uint32_t w = 0, h = 0;
            bool got = false;
            if (id >= 3) {
                const char* const file = id == 3 ? "vr/ak_round.png" : "vr/cards.png";
                SDL_Surface* png = SDL_LoadPNG(file);
                SDL_Surface* sf = png ? SDL_ConvertSurface(png, SDL_PIXELFORMAT_ARGB8888) : nullptr;  // B G R A in memory
                SDL_DestroySurface(png);
                if (sf) {
                    w = uint32_t(sf->w), h = uint32_t(sf->h);
                    px.resize(size_t(w) * h * 4);
                    for (uint32_t y = 0; y < h; y++)
                        std::memcpy(&px[size_t(y) * w * 4], static_cast<const uint8_t*>(sf->pixels) + size_t(y) * sf->pitch, size_t(w) * 4);
                    SDL_DestroySurface(sf);
                    got = true;
                    if (id == 4) ::game::CardsPaint(px.data(), w, h);
                } else {
                    LOGE("vulkan: %s: %s", file, SDL_GetError());
                }
            } else {
                got = ::game::VrOwnTexture(id, px, w, h);
            }
            if (got) {
                EndRender();
                if (!PixelImage(own_tex[id], px, w * 4, w, h)) own_tex[id] = {};
            }
        }
        return own_tex[id].view != VK_NULL_HANDLE;
    };
    // those drawn below with the held gun (the AK's rounds, onslaught's cards), made now: their upload ends the pass, and
    // a draw with no pass open is the headset driver's null dereference in vkCmdDrawIndexed (the user's first Onslaught
    // with the cards, 2026-12-29; a PC's driver lets it by)
    if (stereo_ && s.transforms[4][0] == 2.0f && s.transforms[4][4] == 1.0f && !IsArms(a.index_count)) {
        own_ready(3);
        if (::game::CardsUp()) own_ready(4);
    }
    // a full upload ring submits and starts a new command buffer (Upload): after this draw's pipeline and buffers are
    // bound, its later uploads (the gun's extra mesh, the M67, the hand's and dropped magazine passes) would draw on
    // a command buffer with nothing bound: the driver's null dereference in vkCmdDrawIndexed (user 2026-11-27, a
    // crash switching to the WA2000, its right side a big extra mesh). Room made here, before anything's bound
    // (every draw, not the gun list's alone: the world's grenade swapped for the M67 uploads after its binds too; the
    // same crash in vkCmdDrawIndexed, user 2026-12-01, Draw's main emit)
    if (stereo_ && CurrentFrame().used + kDrawHeadroom > kUploadSize) g_ring_over++, Submit(true, false);
    if (stereo_ && s.transforms[4][0] == 2.0f && s.transforms[4][4] == 1.0f && IsArms(a.index_count)) {
        auto posed = sv.vsc;
        // (the draw's own first vertex, which base_vertex counts from: the stream's start was another mesh's vertices
        // whenever the arms weren't first in it, and the hands' fingers were never found on those guns, 2026-12-23)
        const uint8_t* vb = a.buffer_count ? a.buffers[0].src : nullptr;
        ::game::VrPoseArms(s.transforms[4][2], s.transforms[4][3], &s.transforms[4][5],
                           reinterpret_cast<float (*)[4]>(posed.data()), vb, vb ? a.buffers[0].stride : 0, a.index_src,
                           a.index16, a.index_count, a.base_vertex);
        // (the gun's parts aren't posed here: the arms' mesh has none, and its bones under those numbers are fingers)
        vc = Constants(posed.data(), sizeof(posed));
    } else if (stereo_ && s.transforms[4][0] == 2.0f && s.transforms[4][4] == 1.0f) {
        // the gun: its magazine bone moved by a reload by hand
        // (the gun put away: rigid parts on the gun list, the game's silencer, follow the hand unless skipped: user
        // 2026-11-29, the silencer drawn on the grenade)
        gun_away = ::game::VrGunAway();
        auto posed = sv.vsc;
        bool moved = ::game::VrPoseGun(s.transforms[4][2], s.transforms[4][3], &s.transforms[4][5],
                                       reinterpret_cast<float (*)[4]>(posed.data()),
                                       a.buffer_count ? a.buffers[0].src : nullptr, a.buffer_count ? a.buffers[0].stride : 0,
                                       a.buffer_count ? a.buffers[0].bytes : 0, a.index_src, a.index16, a.index_count,
                                       a.base_vertex);
        moved = ::game::VrShortStock(reinterpret_cast<float (*)[4]>(posed.data())) || moved;
        vc = Constants(moved ? posed.data() : sv.vsc.data(), sizeof(s.vsc));
        // (not the additive draws: the right's own flash)
        dual = !gun_away && ::game::VrDualOn() && !(SimpleState(s, kMBlendEnable) && SimpleState(s, kMDestBlend) == 1);
        if (dual) std::memcpy(dual_c.data(), sv.vsc.data(), sizeof(dual_c));
        dual = dual && ::game::VrPoseDual(s.transforms[4][2], s.transforms[4][3], &s.transforms[4][5], reinterpret_cast<float (*)[4]>(dual_c.data()), a.index_count);
        if (dual) ::game::VrShortStock(reinterpret_cast<float (*)[4]>(dual_c.data()));
        // and the magazine in the off hand: the same mesh again, everything but it collapsed (from the game's own
        // bones: the posed ones may have the magazine hidden)
        hand_mag = sv.vsc;
        ::game::VrNoteHeldGun();
        drop_gun = !IsArms(a.index_count) && a.buffer_count == 1 && a.index_count;
        // and a stock the viewmodel lacks (vr_gun.cpp), with its posed bones (only posed: the game's own put the M203's
        // spent case, on a bone of ours, half a metre under the gun, user's video 2026-12-04)
        if (moved && !IsArms(a.index_count) && a.buffer_count == 1 &&
            ::game::VrStock(a.buffers[0].src, a.buffers[0].stride, a.buffers[0].bytes, a.index_src, a.index16,
                            a.index_count, a.base_vertex, a.strip, stock_v, stock_vbytes, stock_i, stock_icount))
            stock_on = true;
        if (!IsArms(a.index_count) &&
            ::game::VrHandMag(s.transforms[4][2], s.transforms[4][3], &s.transforms[4][5],
                              reinterpret_cast<float (*)[4]>(hand_mag.data())))
            hand_mag_on = true;
    } else {
        vc = Constants(s.vsc.data(), sizeof(s.vsc));
    }
    Alloc dc = Constants(&c, sizeof(c));
    if (mirror) {
        a.buffers[0].src = mirror_v, a.buffers[0].bytes = mirror_vbytes;
        a.index_src = mirror_i, a.index_count = mirror_icount;
    }
    VkBuffer vbufs[16];
    VkDeviceSize voffs[16];
    for (uint32_t i = 0; i < a.buffer_count; i++) {
        const VertexBuffer& b = a.buffers[i];
        Alloc v = Upload(std::max<uint32_t>(b.bytes, 4), 16);
        if (b.src && b.bytes) std::memcpy(v.cpu, b.src, b.bytes);
        vbufs[i] = v.buf;
        voffs[i] = v.off;
    }
    Alloc ib{};
    if (a.index_count) {
        uint32_t ibytes = a.index_count * (a.index16 ? 2 : 4);
        ib = Upload(ibytes, 4);
        std::memcpy(ib.cpu, a.index_src, ibytes);
    }
    bool clamp = AnyStageWraps(s) && UnitTexcoords(a);
    VkSampler samplers[4];
    for (int i = 0; i < 4; i++) samplers[i] = StageSampler(s, i, stages, clamp);
    VkDescriptorSet set = Set(stages.view, samplers);
    // the stock's own texture (vr_gun.cpp paints it from the gun's, on a thread): bound in stage 0's place for the
    // stock alone; till it's ready the stock isn't drawn (its uvs are for its own texture). None for this gun (a
    // shotgun's shell): drawn with the gun's
    VkDescriptorSet stock_set = VK_NULL_HANDLE;
    Image& m67 = own_tex[1];
    auto m67_ready = [&] { return own_ready(1); };
    // the game's grenade in the world (found by a throw, dev_drawdiff: stride 24, 220 vertices, 479 indices: its
    // vertices position, packed normal, uv as the guns' less their bone words): the M67 drawn instead, with its texture
    VkDescriptorSet m67_set = VK_NULL_HANDLE;
    uint32_t m67_count = 0;
    const uint16_t* m67_idx = nullptr;
    const uint8_t* m67_v = nullptr;
    uint32_t m67_vbytes = 0;
    // the grenade pickup's crate (4BP1_HGR_AMO, found beside the weapon box with and without it: 418 vertices, 652 indices):
    // its own three are the vertices from 224 on, left out, and ours go in their places
    const bool m67_crate = a.buffer_count == 1 && a.buffers[0].stride == 24 && a.buffers[0].bytes == 10032 && a.index_count == 652 &&
                           a.strip && a.index16 && a.index_src && !a.base_vertex;
    if ((m67_crate ? ::game::VrM67Crate(m67_v, m67_vbytes, m67_idx, m67_count)
                   : a.buffer_count == 1 && a.buffers[0].stride == 24 && a.buffers[0].bytes == 5280 && a.index_count == 479 &&
                         ::game::VrM67World(m67_v, m67_vbytes, m67_idx, m67_count)) && m67_ready()) {
        VkImageView views[4];
        for (int i = 0; i < 4; i++) views[i] = stages.view[i];
        views[0] = m67.view;
        m67_set = Set(views, samplers);
    }
    if (int own = stock_on ? ::game::VrExtraOwn() : 0) {
        // the extra mesh with a texture of its own (the hand grenade, the grenade launcher's round)
        if (own_ready(own)) {
            VkImageView views[4];
            for (int i = 0; i < 4; i++) views[i] = stages.view[i];
            views[0] = own_tex[own].view;
            stock_set = Set(views, samplers);
        } else {
            stock_on = false;
        }
    } else if (stock_on) {
        struct StockTex {
            Image im;
            bool asked = false, done = false;
            Buffer rb;  // the pack's texture on its way back from the GPU, there once `at` is past
            uint64_t at = 0;
            uint32_t w = 0, h = 0;
        };
        static std::map<uint64_t, StockTex> stock_tex;
        static std::map<uint64_t, uint64_t> shown;  // a gun: its last one made, worn while another's in the making
        const uint64_t gun_id = ::game::VrStockKey(0);
        bool none = false;
        TextureDesc d;
        if (s.textures[0] && Describe(s.textures[0], d) && !d.cube && d.depth == 1) {
            const bool ours = ::game::VrStockFromPack(), pack = ours && stages.hd[0];
            // the texture's content (once a frame): it loads at any address, other guns' at the same
            static uint32_t sig_of = 0;
            static uint64_t sig = 0, sig_frame = ~0ull;
            if (sig_of != d.data || sig_frame != presents_)
                sig = MemSig(d.data, LevelSize(d, 0)), sig_of = d.data, sig_frame = presents_;
            const uint64_t key = ::game::VrStockKey(pack ? sig ^ 0x4844ull : sig);
            // asked for once the gun and the texture have been the same a while: the code changes a few frames before
            // the gun drawn does (one gun's stock was painted from the other's texture), and the pack's is still loading
            static uint64_t now_key = 0;
            static std::chrono::steady_clock::time_point since;
            const auto now = std::chrono::steady_clock::now();
            if (now_key != key) now_key = key, since = now;
            const bool loading = ours && !pack && hd::On() && stages.hash[0] && hd::g_avail.count(stages.hash[0]);
            const bool settled = now - since > std::chrono::milliseconds(loading ? 3000 : 150);
            StockTex& st = stock_tex[key];
            if (!st.asked && settled) {
                st.asked = true;
                auto hit = pack ? hd_.find(stages.hash[0]) : hd_.end();
                if (hit != hd_.end()) {
                    // the pack's (BC or ASTC): drawn small into an image of ours and copied back, no wait for it
                    Image small;
                    st.w = std::min(hit->second.img.w, d.width * 2), st.h = st.w * d.height / d.width;
                    if (CreateImage(small, kBgra, st.w, st.h, 1, 1, 1,
                                    VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                        VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_VIEW_TYPE_2D) &&
                        CreateBuffer(st.rb, VkDeviceSize(st.w) * st.h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true)) {
                        const float all[4] = {0, 0, 1, 1};
                        Blit(small, {{0, 0}, {st.w, st.h}}, hit->second.img, all, {.alpha = true});
                        EndRender("stock source");
                        Transition(small, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
                        VkBufferImageCopy bc{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {st.w, st.h, 1}};
                        vkCmdCopyImageToBuffer(Cb(), small.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, st.rb.buf, 1, &bc);
                        VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
                        mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                        mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
                        vkCmdPipelineBarrier(Cb(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0,
                                             nullptr, 0, nullptr);
                        st.at = value_ + 1;  // the next Submit carries it
                    }
                    Retire(small);
                }
                if (!st.at) {
                    std::vector<uint8_t> px;
                    uint32_t pitch = 0;
                    DecodeLevel(d, 0, 0, static_cast<const uint8_t*>(kernel::HostPtr(d.data)), nullptr, px, pitch);
                    const FormatInfo& fi = Format(d.format);
                    if (fi.compressed) {  // DXT blocks (DecodeLevel leaves them): to BGRA texels
                        std::vector<uint8_t> texels;
                        DecodeDxt(fi.host, px, pitch, d.width, d.height, 1, texels);
                        px.swap(texels);
                        pitch = d.width * 4;
                    }
                    if (px.size() >= size_t(pitch) * d.height)
                        ::game::VrStockBakeStart(key, std::move(px), pitch, d.width, d.height);
                }
            }
            if (st.rb.buf && st.at && st.at <= Completed()) {
                const uint8_t* p = reinterpret_cast<const uint8_t*>(st.rb.mem.map);
                ::game::VrStockBakeStart(key, std::vector<uint8_t>(p, p + size_t(st.w) * st.h * 4), st.w * 4, st.w, st.h);
                Retire(st.rb);
                st.at = 0;
            }
            if (st.asked && !st.done && !st.at) {
                std::vector<uint8_t> baked;
                uint32_t bw = 0, bh = 0;
                const int got = ::game::VrStockBakeTake(key, baked, bw, bh);
                if (got == 1) {
                    EndRender("stock bake");  // the copy goes outside a pass
                    if (!PixelImage(st.im, baked, bw * 4, bw, bh)) st.im = {};
                }
                if (got != 0) st.done = true;  // made or not, once
            }
            if (st.done && st.im.view) shown[gun_id] = key;
            none = st.done && !st.im.view;
        }
        if (auto it = shown.find(gun_id); it != shown.end()) {
            VkImageView views[4];
            for (int i = 0; i < 4; i++) views[i] = stages.view[i];
            views[0] = stock_tex[it->second].im.view;
            stock_set = Set(views, samplers);
        }
        if (!stock_set && !none) stock_on = false;
    }
    // dropped magazines (vr_gun.cpp keeps them in the world till every player's 15 m off): each copied once from its
    // gun's draw, only its own triangles (their top weighted bone one of its bones) and vertices, re-indexed, and its
    // texture decoded into an image of ours, so it's drawn whatever gun is in hand later (user 2026-12-02: it went
    // with a weapon switch). Its vertices keep their bone rows: VrDropBones sets every row to where it lies
    struct DropCopy {
        std::vector<uint8_t> v;
        std::vector<uint32_t> list;
        uint32_t stride = 0;
        Image tex;
    };
    static std::map<uint32_t, DropCopy> drop_copies;
    // the held gun's texture decoded into a copy's image
    auto copy_texture = [&](DropCopy& cp, uint32_t& tw, uint32_t& th) {
        TextureDesc d;
        if (!s.textures[0] || !Describe(s.textures[0], d) || d.cube || d.depth != 1) return -1;
        std::vector<uint8_t> px, texels;
        uint32_t pitch = 0;
        DecodeLevel(d, 0, 0, static_cast<const uint8_t*>(kernel::HostPtr(d.data)), nullptr, px, pitch);
        const FormatInfo& fi = Format(d.format);
        if (fi.compressed) {
            DecodeDxt(fi.host, px, pitch, d.width, d.height, 1, texels);
        } else if (pitch >= d.width * 4) {
            texels.resize(size_t(d.width) * d.height * 4);
            for (uint32_t y = 0; y < d.height && size_t(y + 1) * pitch <= px.size(); y++)
                std::memcpy(&texels[size_t(y) * d.width * 4], &px[size_t(y) * pitch], d.width * 4);
        }
        EndRender("dropped magazine");  // the copy goes outside a pass
        tw = d.width, th = d.height;
        return int(texels.size() >= size_t(d.width) * d.height * 4 && PixelImage(cp.tex, texels, d.width * 4, d.width, d.height));
    };
    // this draw's triangles on those bones
    auto copy_part = [&](DropCopy& cp, const int* rows, int nrows) {
            const VertexBuffer& vbuf = a.buffers[0];
            cp.stride = vbuf.stride;
            std::map<uint32_t, uint32_t> remap;
            auto mine = [&](int64_t v) {
                if (v < 0 || !vbuf.src || (uint64_t(v) + 1) * vbuf.stride > vbuf.bytes || vbuf.stride < 24) return false;
                const uint8_t* p = vbuf.src + size_t(v) * vbuf.stride;
                int16_t ix[4];
                std::memcpy(ix, p + 16, 8);
                int top = 0;
                for (int k = 1; k < 4; k++)
                    if (p[12 + k] > p[12 + top]) top = k;
                for (int r = 0; r < nrows; r++)
                    if (ix[top] == rows[r] && p[12 + top] >= 128) return true;
                return false;
            };
            auto index = [&](uint32_t i) {
                return int64_t(a.index16 ? static_cast<const uint16_t*>(a.index_src)[i]
                                         : static_cast<const uint32_t*>(a.index_src)[i]) + a.base_vertex;
            };
            auto add = [&](int64_t v) {
                auto [it, fresh] = remap.try_emplace(uint32_t(v), uint32_t(cp.v.size() / cp.stride));
                if (fresh) cp.v.insert(cp.v.end(), vbuf.src + size_t(v) * cp.stride, vbuf.src + size_t(v + 1) * cp.stride);
                cp.list.push_back(it->second);
            };
            const uint32_t step = a.strip ? 1 : 3;
            for (uint32_t i = 0; i + 2 < a.index_count; i += step) {
                int64_t t[3] = {index(i), index(i + 1), index(i + 2)};
                if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2]) continue;  // a strip's joins
                if (!mine(t[0]) || !mine(t[1]) || !mine(t[2])) continue;
                if (a.strip && (i & 1)) std::swap(t[1], t[2]);  // a strip's every other triangle turns the other way
                for (int64_t v : t) add(v);
            }
    };
    if (drop_gun && stereo_) {
        uint32_t id;
        int rows[8], nrows = 0;
        if (::game::VrDropToCapture(id, rows, nrows) && !drop_copies.count(id)) {
            DropCopy cp;
            uint32_t tw = 0, th = 0;
            copy_part(cp, rows, nrows);
            if (const int ok = cp.list.empty() ? -1 : copy_texture(cp, tw, th); ok >= 0) {
                LOGR("vulkan: dropped magazine %u copied: %zu triangles, %zu vertices, its texture %ux%u%s", id,
                     cp.list.size() / 3, cp.v.size() / std::max<uint32_t>(cp.stride, 1), tw, th,
                     ok ? "" : " (not made: it goes)");
                if (ok) drop_copies.emplace(id, std::move(cp));
                ::game::VrDropCaptured(id, ok != 0);
            }
            // (none of its triangles in this draw: the pair's other draw has them)
        }
    }
    // the magazines on the chest (vr_chest.cpp): the held gun's, one model copied the same way, drawn at each place
    struct ChestCopy {
        DropCopy cp;
        std::string code;
        int own = 0;  // its own texture's number, 0 the gun's copied
        int looks = 0;  // the gun's draws still to be looked at for a fuller one (a gun is a pair of draws: the M249's
                        // box is in the other)
        float mid[3], up[3];
    };
    static ChestCopy chest;
    ::game::ChestRow chest_row;
    // (onslaught's silver is the gun's alone: the cards' pouch, magazines and rounds drawn with it keep their own look.
    // User 2026-12-31: the card holder turned silver)
    Alloc dcp = dc;
    if (c.ext[0] < 0) {
        const float silver = c.ext[0];
        c.ext[0] = 0;
        dcp = Constants(&c, sizeof(c));
        c.ext[0] = silver;
    }
    const bool chest_first = drop_gun && stereo_ && a.buffers[0].stride == 36;
    if (chest_first) {
        chest_row = ::game::VrChestRow();
        int rows[8], nrows = 0, own = 0;
        const uint8_t* mv = nullptr;
        const uint16_t* mi = nullptr;
        uint32_t mvb = 0, mic = 0;
        // (a gun just switched to: its draws may be the last one's still)
        static std::string held;
        static auto held_at = std::chrono::steady_clock::now();
        if (held != chest_row.code) held = chest_row.code, held_at = std::chrono::steady_clock::now();
        const bool more = chest.code == chest_row.code && chest.looks > 0 && !chest.own;
        if (more) chest.looks--;
        if (chest_row.n && (chest.code != chest_row.code || more) &&
            std::chrono::steady_clock::now() - held_at > std::chrono::milliseconds(700) &&
            ::game::VrChestModel(chest_row, rows, nrows, mv, mvb, mi, mic, own)) {
            DropCopy cp;
            uint32_t tw = 0, th = 0;
            if (mv) {
                cp.stride = 36;
                cp.v.assign(mv, mv + mvb);
                cp.list.assign(mi, mi + mic);
            } else {
                copy_part(cp, rows, nrows);
            }
            if (!cp.list.empty() && (!more || cp.list.size() > chest.cp.list.size()) &&
                (own ? own_ready(own) : copy_texture(cp, tw, th) == 1)) {
                Retire(chest.cp.tex);
                chest.cp = std::move(cp);
                if (!more) chest.looks = mv ? 0 : 8;
                chest.code = chest_row.code, chest.own = own;
                ::game::VrChestMeasure(chest_row.kind, chest.cp.v.data(), 36, uint32_t(chest.cp.v.size()), chest.mid, chest.up);
                LOGR("vulkan: %s on the chest: %zu triangles", chest.code.c_str(), chest.cp.list.size() / 3);
            }
        }
    }

    // the rendering
    // (an upload since may have ended the world's: what's left of it has one sample a pixel)
    if (drawn_samples() != samples && !make_pipe()) return;
    BeginRender(draw_rt_ ? &draw_rt_->img : nullptr, draw_ds_ ? &draw_ds_->img : nullptr);
    traded_ = false;  // (drawn from here on)
    NoteDrawn(draw_ds_ && !kept_ds);
    if (draw_rt_) draw_rt_->drawn = true;
    if (draw_ds_ && !kept_ds) draw_ds_->drawn = true;
    if (range::Drawing() && RangeAfter(s)) RangeGlass(draw_rt_, draw_ds_);
    vkCmdBindPipeline(Cb(), VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdSetDepthBias(Cb(), bias_[0], 0, bias_[1]);
    BindSet(set, vc.off, dc.off);
    Target& bt = draw_rt_ ? *draw_rt_ : *draw_ds_;
    float W = float(bt.w), H = float(bt.h);
    DrawState(s, size, W, H);
    // which camera a draw is through: the world's and the gun's move to the eye, the 2d layer's goes on the hud
    // plane, the rest (post passes, shadow maps, other targets' 2d) stays where the game put it
    float eye_m[16], eye_m2[16], bend[4] = {};  // (m2: the right eye's, in both's one pass)
    std::memcpy(eye_m, kIdentity, sizeof(eye_m));
    std::memcpy(eye_m2, kIdentity, sizeof(eye_m2));
    const bool two = DrawnBoth();
    const float* proj = s.transforms[kTsProjection].data();
    int mark = int(s.transforms[4][0]);  // d3d::SceneDraws: 1 the world's draw lists, 2 the gun's
    bool overlay = s.transforms[4][1] >= 1.0f;
    bool depth = s.rs[kRsZEnable] && CmpIndex(SimpleState(s, kMZFunc)) != 7;
    bool persp = proj[11] != 0 && proj[15] == 0;
    int pe = eye_ & 1;
    // effects, casings and light shafts are drawn outside the lists, through the lists' projection
    bool listed = mark == 1;
    bool effect = !listed && mark != 2 && scene_proj_ok_[pe] && std::memcmp(proj, scene_proj_[pe], 64) == 0;
    bool world = (listed || effect) && !a.pretransformed && depth && persp;
    bool gun = mark == 2 && !a.pretransformed && depth && persp;
    if (world && listed) {
        std::memcpy(scene_proj_[pe], proj, 64);
        scene_proj_ok_[pe] = true;
    }
    bool hud = overlay && !last_theater_ && !world && !gun;
    if ((hud || (pause_ && overlay)) && stereo_) {
        // brighter (kHudGain): its constants again with the gain, bound in place of the first
        c.ext[0] = kHudGain, c.ext[1] = kHudSaturation;
        dc = Constants(&c, sizeof(c));
        BindSet(set, vc.off, dc.off);
    }
    // onslaught's night (onslaught.cpp): the world's and the gun's draws darkened and turned moonlit; additive ones
    // (muzzle flashes, fire, tracers, explosions) keep their light, so they stand out in the dark
    // (the lists' draws without a depth test too: the sky)
    constexpr uint32_t kBlendOneXbox = 1;  // the xbox's D3DBLEND_ONE
    if (gun && drop_gun && stereo_ && ::game::OnslaughtSilver() && !(SimpleState(s, kMBlendEnable) && SimpleState(s, kMDestBlend) == kBlendOneXbox)) {
        c.ext[0] = -1;  // (before the night's, which takes it along)
        dc = Constants(&c, sizeof(c));
        BindSet(set, vc.off, dc.off);
    }
    if (float night = ::game::OnslaughtNight();
        night > 0 && (world || gun || (listed && !a.pretransformed && !overlay)) &&
        !(SimpleState(s, kMBlendEnable) && SimpleState(s, kMDestBlend) == kBlendOneXbox)) {
        // the gun in the hand a little lit, as by the eye (by day: as the world)
        c.ext[2] = gun && night < 1 ? std::min(1.0f, night * 1.6f) : night;
        c.ext[3] = ::game::OnslaughtNightTint();
        dc = Constants(&c, sizeof(c));
        BindSet(set, vc.off, dc.off);
    }
    // debug: a file named stereo_noeye in the app's folder keeps both eyes but leaves draws where the game put them
    static const bool noeye = std::filesystem::exists(app::ExeDir() / "stereo_noeye");
    if (stereo_ && !noeye && (world || gun || hud)) {
        VkExtent2D se = xr::ScreenExtent();
        bool ok = hud ? HudMatrix(eye_, float(se.width) / float(se.height), eye_m, int(s.transforms[4][1]) - 1, bend)
                      : gun || eye_ == stereo::kScopeEye ? EyeMatrix(s, size, eye_, gun, eye_m) : WorldEye(s, size, eye_, eye_m);
        if (ok && two)
            ok = hud ? HudMatrix(1, float(se.width) / float(se.height), eye_m2, int(s.transforms[4][1]) - 1, bend)
                     : gun ? EyeMatrix(s, size, 1, gun, eye_m2) : WorldEye(s, size, 1, eye_m2);
        if (!ok) {
            std::memcpy(eye_m, kIdentity, sizeof(eye_m));
            std::memcpy(eye_m2, kIdentity, sizeof(eye_m2));
            stat_unmoved_++;
        }
    }
#if !defined(__ANDROID__)  // (user 2026-12-17: off on the quest, too dear: 36-50 fps of 72 and the governor took it off)
    if (stereo_ && !both_ && world && listed && eye_ != stereo::kScopeEye) LightKeep(eye_m, s, size, draw_rt_, draw_ds_);
#endif
    bool blast = false, moon = false;
    // (a fixed-function draw whose own lights are in the slots: 7, and 6 in both eyes' one pass)
    const bool slots_free = !(sh.fixed_transform && ((sh.fk.types >> (two ? 12 : 14)) & (two ? 15 : 3)));
    if (world && !(SimpleState(s, kMBlendEnable) && SimpleState(s, kMDestBlend) == kBlendOneXbox) &&
        slots_free && BlastLight(s, size, eye_m, eye_m2, listed, c)) {
        blast = true;
        dc = Constants(&c, sizeof(c));
        BindSet(set, vc.off, dc.off);
    }
    // onslaught's moon, on the sky's own draws (its dome: the world's one solid draw that writes no depth), so whatever
    // stands before the sky covers it: the same way back to the view space as the blast's light, in the same slots
    if (float md[3]; world && !gun && !overlay && !SimpleState(s, kMZWriteEnable) &&
                     !SimpleState(s, kMBlendEnable) && slots_free &&
                     ::game::OnslaughtMoon(md)) {
        const auto& v = s.viewport;
        float pc[16], vpc[16], m[16], inv[16];
        Transpose(proj, pc);
        float vpm[16] = {float(v.w) / size.w, 0, 0, 0, 0, float(v.h) / size.h, 0, 0, 0, 0, v.max_z - v.min_z, 0,
                         (2.0f * v.x + v.w) / size.w - 1, 1 - (2.0f * v.y + v.h) / size.h, v.min_z, 1};
        Transpose(vpm, vpc);
        Mul4(vpc, pc, m);
        const bool right = !two || BothRows(eye_m2, m, c);
        Mul4(eye_m, m, m);
        if (right && Invert4(m, inv)) {
            float* L = c.lt[7][0];
            std::memcpy(L, inv, sizeof(inv));
            const float* V = s.transforms[kTsView].data();
            float mv[3], n = 0;
            for (int j = 0; j < 3; j++) mv[j] = md[0] * V[j] + md[1] * V[4 + j] + md[2] * V[8 + j], n += mv[j] * mv[j];
            for (int j = 0; j < 3; j++) L[16 + j] = mv[j] / std::sqrt(std::max(n, 1e-9f));
            L[23] = -1.0f;
            moon = true;
            std::memcpy(L + 24, g_host_vp, sizeof(g_host_vp));
            dc = Constants(&c, sizeof(c));
            BindSet(set, vc.off, dc.off);
            static int told = 0;
            if (told < 3) told++, LOGR("onslaught: the moon on a sky draw, %u indices, in view %.2f %.2f %.2f", a.index_count, L[16], L[17], L[18]);
        }
    }
    stat_draws_++;
    if (world) stat_world_++;
    if (world && !listed) stat_effect_++;
    if (gun) stat_gun_++;
    if (hud) stat_hud_++;
    // (cut-outs keep every pixel: leaves and fences by blocks show even at the edge)
    const uint32_t rate = EffectRate(s, world, listed);
    if (Lean('p') && world && !listed && rate < 2 && SimpleState(s, kMBlendEnable) && !SimpleState(s, kMZWriteEnable)) dust_++;
    Coarse(rate, world && !SimpleState(s, kMAlphaTestEnable));
    if (a.pretransformed && depth && !overlay) stat_flat_z_++;
    // (once a frame: the left eye's pass)
    if ((world || gun) && eye_ == 0) frame_world_++;
    // dev_drawdiff: the world draws' kinds (stride, vertex bytes, indices) each frame, to find what a throw adds
    static const bool drawdiff = std::filesystem::exists(app::ExeDir() / "dev_drawdiff");
    if (drawdiff && world && eye_ == 0 && a.buffer_count)
        dev_kinds_.insert({a.buffers[0].stride, a.buffers[0].bytes, a.index_count});
    if (stereo_ && world && listed && eye_ == 0) std::memcpy(stat_proj_, proj, sizeof(stat_proj_));
    if (a.buffer_count) vkCmdBindVertexBuffers(Cb(), 0, a.buffer_count, vbufs, voffs);
    if (a.index_count)
        vkCmdBindIndexBuffer(Cb(), ib.buf, ib.off, a.index16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
    // the world's grenade swapped for the M67 (above): its vertices, its indices (a strip's as the stock's), its texture
    uint32_t m67_draw = 0;
    Alloc crate_ix{}, m67_vb{}, m67_ib{};
    if (m67_set && m67_crate) {
        // (each of theirs taken back to the last of the crate's: triangles of no size, the strip's turns kept)
        crate_ix = Upload(a.index_count * 2, 4);
        const auto* in = reinterpret_cast<const uint16_t*>(a.index_src);
        auto* out = reinterpret_cast<uint16_t*>(crate_ix.cpu);
        uint16_t last = 0;
        for (uint32_t i = 0; i < a.index_count; i++) out[i] = in[i] < 224 ? last = in[i] : last;
    }
    if (m67_set) {
        Alloc v = Upload(m67_vbytes, 16);
        std::memcpy(v.cpu, m67_v, m67_vbytes);
        VkDeviceSize voff = v.off;
        vkCmdBindVertexBuffers(Cb(), 0, 1, &v.buf, &voff);
        static std::vector<uint16_t> strips[2];
        std::vector<uint16_t>& strip = strips[m67_crate];
        const uint16_t* ind = m67_idx;
        uint32_t icount = m67_count;
        if (a.strip) {
            if (strip.empty())
                for (uint32_t i = 0; i + 2 < m67_count; i += 3)
                    strip.insert(strip.end(), {m67_idx[i], m67_idx[i], m67_idx[i + 1], m67_idx[i + 2], m67_idx[i + 2]});
            ind = strip.data(), icount = uint32_t(strip.size());
        }
        Alloc ix = Upload(icount * 2, 4);
        std::memcpy(ix.cpu, ind, icount * 2);
        vkCmdBindIndexBuffer(Cb(), ix.buf, ix.off, VK_INDEX_TYPE_UINT16);
        BindSet(m67_set, vc.off, dc.off);
        m67_draw = icount, m67_vb = v, m67_ib = ix;
    }
    // the eye matrix and a clip plane (none: zero) with each draw (EyeHlsl)
    auto emit = [&](const float* m, const float* clip) {
        PushEye(m, eye_m2, clip);
        // (dev_cullcheck: a draw left out covers no pixel)
        struct Count {
            VkCommandBuffer cb = VK_NULL_HANDLE;
            VkQueryPool q;
            uint32_t at;
            ~Count() { if (cb) vkCmdEndQuery(cb, q, at); }
        } count;
        // (dev_cullall: every world draw's, its pixels and its indices kept)
        const bool all = cull_all_ && world && !m67_draw;
        if ((out_of_sight || all) && cull_qn_[cull_qi_] + 2 <= 4096) {
            if (all) cull_ix_[cull_qi_].push_back({a.index_count, uint8_t(out_of_sight | (listed && SimpleState(s, kMZWriteEnable) ? 2 : 0) | (SimpleState(s, kMAlphaTestEnable) ? 4 : 0))});
            count.q = cull_q_[cull_qi_], count.at = cull_qn_[cull_qi_], cull_qn_[cull_qi_] += DrawnBoth() ? 2 : 1;  // (a view each)
            vkCmdBeginQuery(count.cb = Cb(), count.q, count.at, 0);
        }
        if (m67_draw && m67_crate) {
            vkCmdBindVertexBuffers(Cb(), 0, a.buffer_count, vbufs, voffs);
            vkCmdBindIndexBuffer(Cb(), crate_ix.buf, crate_ix.off, VK_INDEX_TYPE_UINT16);
            BindSet(set, vc.off, dc.off);
            vkCmdDrawIndexed(Cb(), a.index_count, 1, 0, 0, 0);
            VkDeviceSize voff = m67_vb.off;
            vkCmdBindVertexBuffers(Cb(), 0, 1, &m67_vb.buf, &voff);
            vkCmdBindIndexBuffer(Cb(), m67_ib.buf, m67_ib.off, VK_INDEX_TYPE_UINT16);
            BindSet(m67_set, vc.off, dc.off);
        }
        if (m67_draw) vkCmdDrawIndexed(Cb(), m67_draw, 1, 0, 0, 0);
        else if (a.index_count) vkCmdDrawIndexed(Cb(), a.index_count, 1, 0, a.base_vertex, 0);
        else vkCmdDraw(Cb(), a.draw_count, 1, 0, 0);
    };
    // dev_dumpreload (phase 5): each gun list mesh's vertices once (dumps/mesh_<indices>.bin: stride, vertex count,
    // vertices), and while vr_body records, every gun list draw's 192 constants with its index count and the
    // time (dumps/reload.bin): which bones a reload moves
    if (s.transforms[4][0] == 2.0f && s.streams[0].vb && a.index_src && a.index_count && ::game::VrRecording()) {
        static std::set<uint32_t> meshes;
        auto dir = app::ExeDir() / "dumps";
        if (meshes.insert(a.index_count).second) {
            std::filesystem::create_directories(dir);
            uint32_t data = mem::VirtualFromPhysical(kernel::R32(s.streams[0].vb + 4));
            uint32_t top = 0;
            for (uint32_t i = 0; i < a.index_count; i++) {
                uint32_t ix = a.index16 ? reinterpret_cast<const uint16_t*>(a.index_src)[i]
                                        : reinterpret_cast<const uint32_t*>(a.index_src)[i];
                top = std::max(top, uint32_t(int32_t(ix) + a.base_vertex + 1));
            }
            if (FILE* f = std::fopen((dir / ("mesh_" + std::to_string(a.index_count) + ".bin")).string().c_str(), "wb")) {
                uint32_t head[2] = {s.streams[0].stride, top};
                std::fwrite(head, 4, 2, f);
                if (data) std::fwrite(kernel::HostPtr(data), 1, size_t(top) * s.streams[0].stride, f);
                std::fclose(f);
            }
        }
        static FILE* rec = nullptr;
        if (!rec) rec = std::fopen((dir / "reload.bin").string().c_str(), "wb");
        if (rec) {
            static const auto t0 = std::chrono::steady_clock::now();
            float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - t0).count();
            uint32_t head[2] = {a.index_count, 0};
            std::memcpy(&head[1], &t, 4);
            std::fwrite(head, 4, 2, rec);
            std::fwrite(s.vsc.data(), 16, 192, rec);
            std::fflush(rec);
        }
    }
    if (!gun_away || m67_draw) emit(eye_m, bend[3] != 0 ? bend : nullptr);
    if (keep && mark != 2 && !m67_set && !moon && !stages.rt[0] && !stages.rt[1] && !stages.rt[2] && !stages.rt[3]) {
        keep->ok = true, keep->gen = upload_gen_;
        keep->pipe = pipe, keep->set = set;
        keep->bias[0] = bias_[0], keep->bias[1] = bias_[1];
        keep->vc = vc.off, keep->dc = dc.off;
        keep->buffers = a.buffer_count;
        std::copy(vbufs, vbufs + a.buffer_count, keep->vb);
        std::copy(voffs, voffs + a.buffer_count, keep->vo);
        keep->ib = ib.buf, keep->io = ib.off, keep->index16 = a.index16;
        keep->index_count = a.index_count, keep->draw_count = a.draw_count, keep->base = a.base_vertex;
        keep->has_rt = draw_rt_ != nullptr, keep->has_ds = draw_ds_ != nullptr, keep->kept_ds = kept_ds;
        keep->pretransformed = a.pretransformed;
        if (blast) keep->lit = int32_t(again_c_.size()), again_c_.push_back(c);
    }
    if (stereo_ && world && listed) RangeSolid(eye_m, eye_m2, s, size, draw_rt_, draw_ds_);
    // the extra mesh's buffers, kept for the hand pass (a shotgun's shell is drawn in the hand too)
    Alloc stock_vb{}, stock_ib{};
    uint32_t stock_draw_count = 0;
    if (stock_on) {
        Alloc v = Upload(stock_vbytes, 16);
        stock_vb = v;
        std::memcpy(v.cpu, stock_v, stock_vbytes);
        VkDeviceSize voff = v.off;
        vkCmdBindVertexBuffers(Cb(), 0, 1, &v.buf, &voff);
        PushEye(eye_m, eye_m2, nullptr);
        if (stock_set) BindSet(stock_set, vc.off, dc.off);
        {
            static std::set<uint32_t> told;  // once a mesh: drawn, with its own texture or the gun's
            if (told.insert(stock_icount).second)
                LOGR("vulkan: extra mesh drawn, %u indices, %s texture, strip %d", stock_icount,
                     stock_set ? "its own" : "the gun's", a.strip);
        }
        // the stock is a triangle list, the gun's pipeline may draw strips (the M16's does): a list read as a strip
        // joins each triangle to the next, a sliver from the stock's last part to its first. As a strip, each
        // triangle alone between repeated indices (a a b c c: the joins have no area). Both windings still: a
        // strip's culling flips with each triangle's place in it
        // (made once per index list: the stocks' are fixed)
        static std::map<std::pair<const uint16_t*, uint32_t>, std::vector<uint16_t>> strips;
        const uint16_t* ind = stock_i;
        uint32_t icount = stock_icount;
        if (a.strip) {
            auto& strip = strips[{stock_i, stock_icount}];
            if (strip.empty())
                // (six a triangle, so each starts at an odd place: all flipped alike, and a triangle and its
                // reverse face opposite ways wherever they sit; five put every other one on the other parity)
                for (uint32_t i = 0; i + 2 < stock_icount; i += 3)
                    strip.insert(strip.end(), {stock_i[i], stock_i[i], stock_i[i + 1], stock_i[i + 2], stock_i[i + 2],
                                               stock_i[i + 2]});
            ind = strip.data(), icount = uint32_t(strip.size());
        }
        Alloc ix = Upload(icount * 2, 4);
        std::memcpy(ix.cpu, ind, icount * 2);
        stock_ib = ix, stock_draw_count = icount;
        vkCmdBindIndexBuffer(Cb(), ix.buf, ix.off, VK_INDEX_TYPE_UINT16);
        vkCmdDrawIndexed(Cb(), icount, 1, 0, 0, 0);
        // the gun's own buffers and textures back for the magazine passes
        if (stock_set) BindSet(set, vc.off, dc.off);
        if (a.buffer_count) vkCmdBindVertexBuffers(Cb(), 0, a.buffer_count, vbufs, voffs);
        if (a.index_count)
            vkCmdBindIndexBuffer(Cb(), ib.buf, ib.off, a.index16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
    }
    if (dual) {
        float left[16], left2[16], right2[16];
        if (EyeMatrix(s, size, eye_, gun, left, 2) && (!two || EyeMatrix(s, size, 1, gun, left2, 2))) {
            std::memcpy(right2, eye_m2, sizeof(right2));
            if (two) std::memcpy(eye_m2, left2, sizeof(left2));
            Alloc vcl = Constants(dual_c.data(), sizeof(dual_c));
            BindSet(set, vcl.off, dc.off);
            emit(left, nullptr);
            if (stock_draw_count) {
                VkDeviceSize voff = stock_vb.off;
                if (stock_set) BindSet(stock_set, vcl.off, dc.off);
                vkCmdBindVertexBuffers(Cb(), 0, 1, &stock_vb.buf, &voff);
                vkCmdBindIndexBuffer(Cb(), stock_ib.buf, stock_ib.off, VK_INDEX_TYPE_UINT16);
                vkCmdDrawIndexed(Cb(), stock_draw_count, 1, 0, 0, 0);
                if (a.buffer_count) vkCmdBindVertexBuffers(Cb(), 0, a.buffer_count, vbufs, voffs);
                if (a.index_count) vkCmdBindIndexBuffer(Cb(), ib.buf, ib.off, a.index16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
            }
            std::memcpy(eye_m2, right2, sizeof(right2));
            BindSet(set, vc.off, dc.off);
            PushEye(eye_m, eye_m2, nullptr);
        }
    }
    if (hand_mag_on) {
        Alloc vc2 = Constants(hand_mag.data(), sizeof(hand_mag));
        BindSet(set, vc2.off, dc.off);
        emit(eye_m, nullptr);
        // a shell of ours (the SPAS's own is a mesh the game draws only in its reload): in the hand with the rest
        if (stock_draw_count && ::game::VrStockShell()) {
            VkDeviceSize voff = stock_vb.off;
            if (stock_set) BindSet(stock_set, vc2.off, dc.off);  // the M203's grenade: the stock's texture
            vkCmdBindVertexBuffers(Cb(), 0, 1, &stock_vb.buf, &voff);
            vkCmdBindIndexBuffer(Cb(), stock_ib.buf, stock_ib.off, VK_INDEX_TYPE_UINT16);
            vkCmdDrawIndexed(Cb(), stock_draw_count, 1, 0, 0, 0);
            if (stock_set) BindSet(set, vc2.off, dc.off);
            if (a.buffer_count) vkCmdBindVertexBuffers(Cb(), 0, a.buffer_count, vbufs, voffs);
            if (a.index_count)
                vkCmdBindIndexBuffer(Cb(), ib.buf, ib.off, a.index16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
        }
    }
    // a copied magazine, and our rounds for an AK's, in this gun draw's pipeline with their bones
    auto draw_copy = [&](const DropCopy& cp, VkImageView view, const Alloc& vcd) {
        VkImageView views[4];
        for (int i = 0; i < 4; i++) views[i] = stages.view[i];
        views[0] = view;
        BindSet(Set(views, samplers), vcd.off, dcp.off);
        Alloc vb = Upload(uint32_t(cp.v.size()), 16);
        std::memcpy(vb.cpu, cp.v.data(), cp.v.size());
        VkDeviceSize voff = vb.off;
        vkCmdBindVertexBuffers(Cb(), 0, 1, &vb.buf, &voff);
        // a strip pipeline: each triangle as i0 i0 i2 i1 i1 i1 (it lands on an odd place, which a strip turns
        // round: i2 i1 back to i1 i2, the list's winding)
        std::vector<uint32_t> strip;
        const std::vector<uint32_t>* ind = &cp.list;
        if (a.strip) {
            for (size_t i = 0; i + 2 < cp.list.size(); i += 3)
                strip.insert(strip.end(), {cp.list[i], cp.list[i], cp.list[i + 2], cp.list[i + 1], cp.list[i + 1],
                                           cp.list[i + 1]});
            ind = &strip;
        }
        Alloc ix = Upload(uint32_t(ind->size() * 4), 4);
        std::memcpy(ix.cpu, ind->data(), ind->size() * 4);
        vkCmdBindIndexBuffer(Cb(), ix.buf, ix.off, VK_INDEX_TYPE_UINT32);
        PushEye(eye_m, eye_m2, nullptr);
        vkCmdDrawIndexed(Cb(), uint32_t(ind->size()), 1, 0, 0, 0);
    };
    auto draw_rounds = [&](const uint8_t* rv, uint32_t rvb, const uint16_t* ri, uint32_t ric, const Alloc& vcd, int tex = 3) {
        VkImageView rviews[4];
        for (int i = 0; i < 4; i++) rviews[i] = stages.view[i];
        rviews[0] = own_tex[tex].view;
        BindSet(Set(rviews, samplers), vcd.off, dcp.off);
        Alloc rvbuf = Upload(rvb, 16);
        std::memcpy(rvbuf.cpu, rv, rvb);
        VkDeviceSize roff = rvbuf.off;
        vkCmdBindVertexBuffers(Cb(), 0, 1, &rvbuf.buf, &roff);
        std::vector<uint16_t> rstrip;
        const uint16_t* rind = ri;
        uint32_t rcount = ric;
        if (a.strip) {
            for (uint32_t i = 0; i + 2 < ric; i += 3)
                rstrip.insert(rstrip.end(), {ri[i], ri[i], ri[i + 1], ri[i + 2], ri[i + 2], ri[i + 2]});
            rind = rstrip.data(), rcount = uint32_t(rstrip.size());
        }
        Alloc rix = Upload(rcount * 2, 4);
        std::memcpy(rix.cpu, rind, rcount * 2);
        vkCmdBindIndexBuffer(Cb(), rix.buf, rix.off, VK_INDEX_TYPE_UINT16);
        vkCmdDrawIndexed(Cb(), rcount, 1, 0, 0, 0);
    };
    static std::pair<uint64_t, const void*> chest_drawn{~0ull, nullptr};
    if (chest_first && chest_row.n && chest.code == chest_row.code &&
        chest_drawn != std::pair<uint64_t, const void*>{presents_, draw_rt_}) {
        chest_drawn = {presents_, draw_rt_};
        for (int k = 0; k < chest_row.n; k++) {
            auto posed = sv.vsc;
            if (!::game::VrChestBones(chest_row, k, chest.mid, chest.up, s.transforms[4][2], s.transforms[4][3],
                                      &s.transforms[4][5], reinterpret_cast<float (*)[4]>(posed.data())))
                break;
            Alloc vcd = Constants(posed.data(), sizeof(posed));
            draw_copy(chest.cp, chest.own ? own_tex[chest.own].view : chest.cp.tex.view, vcd);
            const uint8_t* rv = nullptr;
            const uint16_t* ri = nullptr;
            uint32_t rvb = 0, ric = 0;
            if (::game::VrChestAkRounds(chest_row, rv, rvb, ri, ric) && own_ready(3)) draw_rounds(rv, rvb, ri, ric, vcd);
        }
    }
    // onslaught's cards on the left forearm, the same way
    static std::pair<uint64_t, const void*> cards_drawn{~0ull, nullptr};
    if (chest_first && ::game::CardsUp() && cards_drawn != std::pair<uint64_t, const void*>{presents_, draw_rt_}) {
        const uint8_t* rv = nullptr;
        const uint16_t* ri = nullptr;
        uint32_t rvb = 0, ric = 0;
        auto posed = sv.vsc;
        if (own_ready(4) && ::game::CardsMesh(rv, rvb, ri, ric) &&
            ::game::VrCardsBones(s.transforms[4][2], s.transforms[4][3], &s.transforms[4][5], reinterpret_cast<float (*)[4]>(posed.data()))) {
            cards_drawn = {presents_, draw_rt_};
            Alloc vcd = Constants(posed.data(), sizeof(posed));
            PushEye(eye_m, eye_m2, nullptr);
            draw_rounds(rv, rvb, ri, ric, vcd, 4);
        }
    }
    // (once a frame in each target: the gun is a pair of draws)
    static std::pair<uint64_t, const void*> drops_drawn{~0ull, nullptr};
    if (drop_gun && stereo_ && drops_drawn != std::pair<uint64_t, const void*>{presents_, draw_rt_}) {
        drops_drawn = {presents_, draw_rt_};
        // the dropped magazines, each with its own vertices and texture, in this gun draw's pipeline (every gun's
        // vertices are alike: stride 36); the copies of ones no longer listed freed
        uint32_t ids[16];
        const int n = ::game::VrDropsLive(ids, 16);
        for (auto it = drop_copies.begin(); it != drop_copies.end();) {
            if (std::find(ids, ids + n, it->first) == ids + n) {
                Retire(it->second.tex);
                it = drop_copies.erase(it);
            } else {
                ++it;
            }
        }
        for (int k = 0; k < n; k++) {
            auto it = drop_copies.find(ids[k]);
            if (it == drop_copies.end() || it->second.stride != a.buffers[0].stride) continue;
            const DropCopy& cp = it->second;
            auto posed = sv.vsc;
            if (!::game::VrDropBones(ids[k], s.transforms[4][2], s.transforms[4][3], &s.transforms[4][5],
                                     reinterpret_cast<float (*)[4]>(posed.data())))
                continue;
            Alloc vcd = Constants(posed.data(), sizeof(posed));
            draw_copy(cp, cp.tex.view, vcd);
            // an AK's magazine: our rounds on it too, with their own texture (the user's photo)
            const uint8_t* rv = nullptr;
            const uint16_t* ri = nullptr;
            uint32_t rvb = 0, ric = 0;
            if (::game::VrDropAkRounds(ids[k], rv, rvb, ri, ric) && own_ready(3)) {
                draw_rounds(rv, rvb, ri, ric, vcd);
            }
        }
    }
}

VkRect2D ScaledRect(const Target& t, int x0, int y0, int x1, int y1) {
    float sc = float(t.w) / t.gw, sr = float(t.h) / t.gh;
    int32_t l = std::clamp(int32_t(x0 * sc), 0, int32_t(t.w)), tp = std::clamp(int32_t(y0 * sr), 0, int32_t(t.h));
    int32_t r = std::clamp(int32_t(x1 * sc), 0, int32_t(t.w)), b = std::clamp(int32_t(y1 * sr), 0, int32_t(t.h));
    return {{l, tp}, {uint32_t(std::max(r - l, 0)), uint32_t(std::max(b - tp, 0))}};
}

void VulkanBackend::ClearTarget(Target& t, Image* pair, const State& s, uint32_t count, const uint8_t* rects, uint32_t flags,
                                uint32_t color, float z, uint32_t stencil) {
    std::vector<VkClearRect> rs;
    auto add = [&](const VkRect2D& r) {
        if (r.extent.width && r.extent.height) rs.push_back({r, 0, 1});
    };
    if (count && rects) {
        for (uint32_t i = 0; i < count; i++) {
            int32_t r[4];
            std::memcpy(r, rects + size_t(i) * sizeof(r), sizeof(r));
            add(ScaledRect(t, r[0], r[1], r[2], r[3]));
        }
    } else {
        const auto& v = s.viewport;
        add(ScaledRect(t, int(v.x), int(v.y), int(v.x + v.w), int(v.y + v.h)));
    }
    t.drawn = true;
    if (rs.empty()) return;
    // the whole target, with no rendering of it under way: kept for the next one's load op, which costs a tiled GPU
    // nothing (and lets it reject hidden pixels early), where a clear drawn into it loads the old picture first
    const bool whole = rs.size() == 1 && !rs[0].rect.offset.x && !rs[0].rect.offset.y && rs[0].rect.extent.width == t.w &&
                       rs[0].rect.extent.height == t.h;
    if (whole && dynamic_ && stereo_ && Lean('c') && !(rendering_ && (rend_color_ == &t.img || rend_depth_ == &t.img))) {
        if (!t.depth) {
            if (LatchCpuWrite(t)) t.sig = MemSig(t.data, t.bytes);
            Color(color, t.img.clear_to.color.float32);
            t.img.clear = 1;
            return;
        }
        const uint8_t bits = uint8_t(((flags & kClearZ) ? 1 : 0) | ((flags & kClearStencil) && t.img.stencil ? 2 : 0));
        if (bits & 1) t.img.clear_to.depthStencil.depth = std::clamp(z, 0.0f, 1.0f);
        if (bits & 2) t.img.clear_to.depthStencil.stencil = stencil & 0xFF;
        if (!t.img.clear_asked) t.img.clear = 0;
        t.img.clear |= bits, t.img.clear_asked = true;
        return;
    }
    VkClearAttachment ca{};
    if (t.depth) {
        ca.aspectMask = ((flags & kClearZ) ? VK_IMAGE_ASPECT_DEPTH_BIT : 0) |
                        ((flags & kClearStencil) && t.img.stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
        if (!ca.aspectMask) return;
        ca.clearValue.depthStencil = {std::clamp(z, 0.0f, 1.0f), stencil & 0xFF};
        BeginRender(pair, &t.img);
        pass_real_depth_ = true;
    } else {
        // pixels the CPU wrote before this clear go in first, a later upload would paint over the clear
        if (LatchCpuWrite(t)) UploadTarget(t, s.rt);
        ca.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        Color(color, ca.clearValue.color.float32);
        BeginRender(&t.img, pair);
    }
    vkCmdClearAttachments(Cb(), 1, &ca, uint32_t(rs.size()), rs.data());
}

void VulkanBackend::Clear(const State& s, uint32_t count, const uint8_t* rects, uint32_t flags, uint32_t color,
                          float z, uint32_t stencil) {
    // the lighting before a clear: the game clears the depth for the gun (the pass then saw no world: it lit some
    // frames and not others, user 2026-12-17)
    Target* rt = (flags & kClearTarget) ? EnsureTarget(s.rt, false) : nullptr;
    Target* ds = (flags & (kClearZ | kClearStencil)) ? EnsureTarget(s.zs, true) : nullptr;
    for (int e = 0; e < 2; e++)
        if (light_pending_[e] && ((rt && rt == light_rt_[e]) || (ds && ds == light_ds_[e]))) LightPass(e);
    // cleared in one rendering with the other attachment the draws use (same size): the draws after carry on in it,
    // where a rendering of each alone ended and reloaded the whole scene target twice an eye (the frame rate, NOTES
    // 2026-11-25)
    Target* prt = rt ? rt : FindTarget(s.rt, false);
    Target* pds = ds ? ds : FindTarget(s.zs, true);
    bool same = prt && pds && prt->w == pds->w && prt->h == pds->h;
    if (rt) ClearTarget(*rt, same ? &pds->img : nullptr, s, count, rects, flags, color, z, stencil);
    if (ds) ClearTarget(*ds, same ? &prt->img : nullptr, s, count, rects, flags, color, z, stencil);
}

void VulkanBackend::Copy(const Surface& src, const Surface& dst, uint32_t count, uint32_t src_rects,
                         uint32_t dst_points) {
    LightPasses();  // (and before the frame is copied anywhere)
    Target* src_t = FindTarget(src, false);
    // pixels the CPU made: the copy happens in memory, textures and targets pick it up from there
    if (!src_t || !src_t->drawn) {
        if (!CopySurfaceMemory(src, dst, count, src_rects, dst_points)) {
            LOG_FIRST(8, "vulkan: CopyRects %08X to %08X skipped", src.data, dst.data);
        } else if (Target* dst_t = FindTarget(dst, false)) {
            UploadTarget(*dst_t, dst);
        }
        return;
    }
    Target* dst_t = EnsureTarget(dst, false);
    src_t = FindTarget(src, false);
    if (!dst_t || !src_t || src_t == dst_t) return;
    if (seq_left_ > 0)
        LOGR("vulkan: seq:   copy %08X %ux%u to %08X %ux%u, %u rects", src.data, src_t->w, src_t->h, dst.data, dst_t->w, dst_t->h, src_rects ? count : 0);
    // (between two of the frame's size every sample goes along; else the one sample copy is what's read)
    Image* from = src_t->img.samples == dst_t->img.samples ? &src_t->img : Flat(*src_t);
    if (!from) return;
    const float dst_scale = float(dst_t->w) / dst_t->gw, dst_down = float(dst_t->h) / dst_t->gh;
    const float src_scale = float(src_t->w) / src_t->gw, src_down = float(src_t->h) / src_t->gh;
    if (std::fabs(src_scale - dst_scale) > 0.01f || std::fabs(src_down - dst_down) > 0.01f) {
        // the two at different scales (Lean: the small targets at the game's size): resampled
        std::vector<VkImageBlit> blits;
        for (uint32_t i = 0; i < (count && src_rects ? count : 1); i++) {
            GuestRect g{0, 0, int32_t(std::min(src_t->gw, dst_t->gw)), int32_t(std::min(src_t->gh, dst_t->gh))};
            int32_t px = 0, py = 0;
            if (count && src_rects) {
                g = ReadGuestRect(src_rects, i);
                px = g.left, py = g.top;
                if (dst_points) ReadGuestPoint(dst_points, i, px, py);
            }
            g.left = std::max(g.left, 0), g.top = std::max(g.top, 0), px = std::max(px, 0), py = std::max(py, 0);
            const int32_t w = std::min({g.right - g.left, int32_t(src_t->gw) - g.left, int32_t(dst_t->gw) - px});
            const int32_t h = std::min({g.bottom - g.top, int32_t(src_t->gh) - g.top, int32_t(dst_t->gh) - py});
            if (w <= 0 || h <= 0) continue;
            VkImageBlit b{};
            b.srcSubresource = b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, dst_t->img.layers};
            b.srcOffsets[0] = {int32_t(g.left * src_scale), int32_t(g.top * src_down), 0};
            b.srcOffsets[1] = {int32_t((g.left + w) * src_scale), int32_t((g.top + h) * src_down), 1};
            b.dstOffsets[0] = {int32_t(px * dst_scale), int32_t(py * dst_down), 0};
            b.dstOffsets[1] = {int32_t((px + w) * dst_scale), int32_t((py + h) * dst_down), 1};
            blits.push_back(b);
        }
        if (!blits.empty() && dst_t->img.samples > 1) {
            // (no blit writes a multisampled image: drawn)
            from = Flat(*src_t);
            for (size_t i = 0; from && i < blits.size(); i++) {
                const VkOffset3D *a = blits[i].srcOffsets, *b = blits[i].dstOffsets;
                const float uv[4] = {float(a[0].x) / from->w, float(a[0].y) / from->h, float(a[1].x - a[0].x) / from->w,
                                     float(a[1].y - a[0].y) / from->h};
                Blit(dst_t->img, {{b[0].x, b[0].y}, {uint32_t(b[1].x - b[0].x), uint32_t(b[1].y - b[0].y)}}, *from, uv, {.alpha = true});
            }
            dst_t->drawn = true;
            return;
        }
        Transition(*from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        Transition(dst_t->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        if (!blits.empty())
            vkCmdBlitImage(Cb(), from->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst_t->img.image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(blits.size()), blits.data(), VK_FILTER_LINEAR);
        dst_t->drawn = true;
        return;
    }
    bool listed = count && src_rects;
    uint32_t n = listed ? count : 1;
    std::vector<VkImageCopy> regions;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t l = 0, t = 0, r = std::min(src_t->w, dst_t->w), b = std::min(src_t->h, dst_t->h), dx = 0, dy = 0;
        if (listed) {
            GuestRect g = ReadGuestRect(src_rects, i);
            l = ScaleUnsigned(g.left, dst_scale);
            t = ScaleUnsigned(g.top, dst_down);
            r = std::min(ScaleUnsigned(g.right, dst_scale), src_t->w);
            b = std::min(ScaleUnsigned(g.bottom, dst_down), src_t->h);
            dx = l;
            dy = t;
            if (dst_points) {
                int32_t px, py;
                ReadGuestPoint(dst_points, i, px, py);
                dx = ScaleUnsigned(px, dst_scale);
                dy = ScaleUnsigned(py, dst_down);
            }
        }
        if (r <= l || b <= t || dx >= dst_t->w || dy >= dst_t->h) continue;
        r = std::min(r, l + dst_t->w - dx);
        b = std::min(b, t + dst_t->h - dy);
        regions.push_back({{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, dst_t->img.layers},
                           {int32_t(l), int32_t(t), 0},
                           {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, dst_t->img.layers},
                           {int32_t(dx), int32_t(dy), 0},
                           {r - l, b - t, 1}});
    }
    if (dst_t->img.samples > 1 && dst_t->img.samples != from->samples) {
        for (const VkImageCopy& c : regions) {
            const float uv[4] = {float(c.srcOffset.x) / from->w, float(c.srcOffset.y) / from->h, float(c.extent.width) / from->w,
                                 float(c.extent.height) / from->h};
            Blit(dst_t->img, {{c.dstOffset.x, c.dstOffset.y}, {c.extent.width, c.extent.height}}, *from, uv, {.alpha = true});
        }
        dst_t->drawn = true;
        return;
    }
    Transition(*from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    Transition(dst_t->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (!regions.empty())
        vkCmdCopyImage(Cb(), from->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst_t->img.image,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(regions.size()), regions.data());
    dst_t->drawn = true;
}

// ---- read-backs

void VulkanBackend::Sync(uint32_t data, uint32_t) {
    auto it = targets_.find(TargetMapKey(data, false));
    if (it == targets_.end() || !it->second.drawn) return;
    Target& t = it->second;
    Image down;
    Image* src = CopySource(t, down);
    std::vector<uint8_t> px;
    bool ok = src && ReadBack(*src, t.gw, t.gh, px);
    Destroy(down);  // ReadBack waited for the GPU
    if (!ok) return;
    uint32_t pitch = GuestPitch(t.gw);
    uint8_t* guest = static_cast<uint8_t*>(kernel::HostPtr(data));
    for (uint32_t y = 0; y < t.gh; y++) std::memcpy(guest + size_t(y) * pitch, &px[size_t(y) * t.gw * 4], t.gw * 4);
    t.read = std::move(px);
    t.drawn = false;
    t.sig = MemSig(t.data, t.bytes);
    // the other eye's copy matches guest memory as this read-back left it: not a cpu write to upload
    if (auto o = other_targets_.find(it->first); o != other_targets_.end() && o->second.gw == t.gw && o->second.gh == t.gh) {
        o->second.read = t.read;
        o->second.drawn = false;
        o->second.sig = t.sig;
    }
}

void VulkanBackend::SyncLate(uint32_t data) {
    if (!DeliverLate(data)) Sync(data, 0);
    RecordLate(data);
}

bool VulkanBackend::DeliverLate(uint32_t data) {
    std::lock_guard lock(late_lock_);
    auto it = late_.find(data);
    if (it == late_.end()) return false;
    Late& l = it->second;
    uint64_t done = Completed(), now = presents_seen_.load();
    int best = -1;
    for (int i = 0; i < kFrames; i++) {
        bool finished = l.fence[i] && l.fence[i] <= done;
        bool recent = now - l.frame[i] <= uint64_t(kFrames) + 1;
        if (finished && recent && (best < 0 || l.fence[i] > l.fence[best])) best = i;
    }
    if (best < 0) return false;
    if (l.fence[best] > l.delivered) {
        const uint8_t* p = l.rb[best].mem.map;
        uint32_t pitch = GuestPitch(l.gw);
        uint8_t* dst = static_cast<uint8_t*>(kernel::HostPtr(data));
        for (uint32_t y = 0; y < l.gh; y++) std::memcpy(dst + size_t(y) * pitch, p + size_t(y) * l.gw * 4, l.gw * 4);
        l.delivered = l.fence[best];
    }
    return true;
}

void VulkanBackend::RecordLate(uint32_t data) {
    auto it = targets_.find(TargetMapKey(data, false));
    if (it == targets_.end()) return;
    Target& t = it->second;
    t.sig = MemSig(t.data, t.bytes);
    t.read.clear();
    std::lock_guard lock(late_lock_);
    Late& l = late_[data];
    if (l.gw != t.gw || l.gh != t.gh) {
        for (Buffer& b : l.rb) Retire(b);
        Retire(l.down);
        l = Late{};
        l.gw = t.gw;
        l.gh = t.gh;
    }
    uint32_t slot = l.next;
    if (l.fence[slot] > Completed()) return;
    Image* src = CopySource(t, l.down);
    if (!src) return;
    if (!l.rb[slot].buf && !CreateBuffer(l.rb[slot], VkDeviceSize(t.gw) * t.gh * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true))
        return;
    EndRender("readback");
    VkBufferImageCopy c{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {t.gw, t.gh, 1}};
    vkCmdCopyImageToBuffer(Cb(), src->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, l.rb[slot].buf, 1, &c);
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(Cb(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    l.fence[slot] = value_ + 1;  // the next Submit carries it
    l.frame[slot] = presents_;
    l.next = (slot + 1) % kFrames;
}

// ---- present

// the swap chain made again when Android gave a new window, the size or vsync changed; the surface too when the
// window is new, lost, or could not be made last time. false: nothing to show on, the frame is dropped
bool VulkanBackend::AcquireImage(uint32_t& index) {
    if (!host::Foreground()) return false;
    if (!surface_ || surface_lost_ || host::SurfaceEpoch() != surface_epoch_) {
        if (surface_) LOGI("vulkan: new surface (%s)", surface_lost_ ? "lost" : "new window");
        DestroySwapchain();
        if (surface_) vkDestroySurfaceKHR(instance_, surface_, nullptr);
        surface_ = VK_NULL_HANDLE;
        if (!CreateSurface()) return false;
        swap_stale_ = true;
    }
    int w, h;
    host::WindowPixels(w, h);
    if (!swap_ || swap_stale_ || uint32_t(w) != swap_extent_.width || uint32_t(h) != swap_extent_.height ||
        app::Get().vsync != vsync_) {
        if (!CreateSwapchain()) return false;
    }
    // a bounded wait: a window Android is taking away may never hand an image back
    constexpr uint64_t kAcquireTimeout = 500'000'000;
    for (int tries = 0; tries < 2; tries++) {
        VkResult r = vkAcquireNextImageKHR(dev_, swap_, kAcquireTimeout, CurrentFrame().acquire, VK_NULL_HANDLE, &index);
        // suboptimal is left alone: Android says so every frame on a turned screen, where only the compositor's
        // rotation differs, and making the chain again each frame freed images the GPU was still drawing (Mali)
        if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) return true;
        if (r == VK_TIMEOUT || r == VK_NOT_READY) return false;
        if (r == VK_ERROR_SURFACE_LOST_KHR) {
            surface_lost_ = true;
            return false;
        }
        if (r != VK_ERROR_OUT_OF_DATE_KHR || !CreateSwapchain()) return false;
    }
    return false;
}

void VulkanBackend::DrawFrame(Target* t, uint32_t index) {
    // openxr's images differ in size (eyes, theater screen): this one's for the draw, the screen's again after
    VkExtent2D keep = swap_extent_;
    if (xr_) swap_extent_ = xr::ImageExtent(index);
    struct Restore {
        VkExtent2D& e;
        VkExtent2D v;
        ~Restore() { e = v; }
    } restore{swap_extent_, keep};
    bool eye_image = stereo_ && xr::ImageEye(index) < xr::kTheater;
    if (eye_image) {
        const bool own = t && dynamic_ && Lean('x');
        swap_extent_ = xr::EyeRect(index, own ? t->w : 0, own ? t->h : 0);
        static VkExtent2D told{};
        if (own && told.width != swap_extent_.width) told = swap_extent_, LOGR("vulkan: the eye's %ux%u to the headset as %ux%u", t->w, t->h, told.width, told.height);
    }
    EndRender("to the eye image");
    VkCommandBuffer cb = Cb();
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = swap_images_[index];
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &b);
    // the frame letterboxed to the game's aspect over black
    float aspect = game::Aspect();
    float w = float(swap_extent_.width), h = float(swap_extent_.height);
    float vw = std::min(w, h * aspect), vh = vw / aspect;
    // an eye: the frame is drawn for that eye's whole field of view
    if (eye_image) vw = w, vh = h;
    uint32_t filter = std::min(game::Opt().screen_filter, 8u);
    uint32_t crt = filter <= 2 ? filter : 0;
    bool fxaa = game::Opt().anti_aliasing == 1, ssaa = game::Opt().anti_aliasing == 2;
    // dev_bright (a gamma, 2 if empty) lifts the frame's shadows, for looking at models in test shots
    static const float bright = [] {
        std::ifstream f(app::ExeDir() / "dev_bright");
        if (!f) return 0.0f;
        float g = 0;
        return f >> g && g > 0 ? g : 2.0f;
    }();
    float vignette = eye_image ? ::game::VrVignette() : 0.0f;
    // the scope's glass, its picture from the last frame or two
    float lens[8] = {};
    bool scoped = eye_image && scope_img_ && scope_frame_ + 2 >= presents_ &&
                  ::game::VrScopeLens(xr::ImageEye(index), lens);
    // the game's sniper skin on it, read from the disc once (vr_scope.cpp)
    // (tried again each second, 20 times: the disc's read failed once on the render thread, user 2026-12-02 test)
    const int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now().time_since_epoch()).count();
    if (scoped && !scope_skin_ && scope_skin_tries_ < 20 && now_ms >= scope_skin_next_) {
        scope_skin_tries_++, scope_skin_next_ = now_ms + 1000;
        std::vector<uint8_t> px;
        uint32_t n = 0;
        if (::game::VrScopeSkin(px, n) && !PixelImage(scope_skin_, px, n * 4, n, n)) LOGR("vulkan: the scope skin's image failed");
    }
    if (scoped && scope_skin_) lens[5] = 1;
    // dev_scopeview (by name): the glass large in the middle of each eye, as with the eye up to the eyepiece, for test
    // shots through the scope (with dev_scope_any, test hands)
    static const bool scope_view = std::filesystem::exists(app::ExeDir() / "dev_scopeview");
    // dev_scopeshot: where the glass goes, for the eye's picture is taken before it (eyeshot.ppm)
    static const bool scope_told = std::filesystem::exists(app::ExeDir() / "dev_scopeshot");
    if (static uint64_t at[2]; scoped && scope_told && now_ms - at[xr::ImageEye(index) & 1] > 1000) {
        at[xr::ImageEye(index) & 1] = now_ms;
        LOGR("vr scope: eye %d the glass at %.4f %.4f, radius %.4f %.4f", xr::ImageEye(index), lens[0], lens[1], lens[2], lens[3]);
    }
    if (scoped && scope_view) lens[0] = 0.5f, lens[1] = 0.5f, lens[2] = 0.32f, lens[3] = 0.32f * 4 / 3, lens[4] = 0;
    // the barrel's reticle (the game's crosshair hidden: hud.cpp)
    float ret[4] = {};
    bool aimed = eye_image && !last_theater_ && ::game::VrReticle(xr::ImageEye(index), ret);
    float ret2[4] = {};
    const bool aimed2 = eye_image && !last_theater_ && ::game::VrReticle(xr::ImageEye(index), ret2, true);
    // our silencer (in the eye's space) and its icon under the hud's ammunition
    float sil[16] = {}, icon[4] = {}, icon_bright = 0;
    bool silenced = false, iconed = false, beam_shown = false;
    if (eye_image && !last_theater_) {
        xr::EyeView ev;
        float rear[3], front[3], radius;
        int e = xr::ImageEye(index);
        // the menus' laser (user 2026-11-26): a thin bright beam from the right controller to the paused menu or the
        // settings panel, the game's dot where it lands; drawn as the silencer's tube was (silB.w 2: lit, not matte)
        float beam_from[3], beam_to[3];
        bool beam = ::game::VrMenuOverPlay() && xr::PointerBeam(beam_from, beam_to);
        if (beam && xr::RenderEye(e, ev)) {
            float R[9];
            QuatMatrix(ev.quat, R);
            auto toEye = [&](const float* p, float* o) {
                float d[3] = {p[0] - ev.pos[0], p[1] - ev.pos[1], p[2] - ev.pos[2]};
                for (int i = 0; i < 3; i++) o[i] = R[0 * 3 + i] * d[0] + R[1 * 3 + i] * d[1] + R[2 * 3 + i] * d[2];
            };
            toEye(beam_from, sil);
            sil[3] = 0.0022f;
            toEye(beam_to, sil + 4);
            sil[7] = 2;
            sil[8] = ev.tan[0], sil[9] = ev.tan[1], sil[10] = ev.tan[2], sil[11] = ev.tan[3];
            silenced = true;
            // the dot: the hit's point in the eye's frame, 1 cm across
            float z = -sil[6];
            if (z > 0.05f) {
                float sx = sil[4] / z, sy = sil[5] / z;
                ret[0] = (sx - ev.tan[0]) / (ev.tan[1] - ev.tan[0]);
                ret[1] = (sy - ev.tan[2]) / (ev.tan[3] - ev.tan[2]);
                ret[2] = 0.012f / z / (ev.tan[1] - ev.tan[0]);
                ret[3] = 0.012f / z / (ev.tan[2] - ev.tan[3]);
                aimed = beam_shown = true;
            }
        } else if (xr::RenderEye(e, ev) && ::game::VrSilencerPose(rear, front, &radius)) {
            float R[9];
            QuatMatrix(ev.quat, R);
            auto toEye = [&](const float* p, float* o) {
                float d[3] = {p[0] - ev.pos[0], p[1] - ev.pos[1], p[2] - ev.pos[2]};
                for (int i = 0; i < 3; i++) o[i] = R[0 * 3 + i] * d[0] + R[1 * 3 + i] * d[1] + R[2 * 3 + i] * d[2];
            };
            toEye(rear, sil);
            sil[3] = radius;
            toEye(front, sil + 4);
            sil[7] = 1;
            sil[8] = ev.tan[0], sil[9] = ev.tan[1], sil[10] = ev.tan[2], sil[11] = ev.tan[3];
            silenced = true;
        }
        int icon_state = ::game::VrSilencerIcon();
        icon[0] = 0;
        if (icon_state >= 0 && !::game::VrMenuOverPlay() && !::game::VrHudWorn()) {
            // under the ammunition and grenades (the hud's 640x480: about x 588, y 94), through the hud's own plane
            VkExtent2D se = xr::ScreenExtent();
            float m[16];
            if (HudMatrix(e, float(se.width) / float(se.height), m)) {
                auto toUv = [&](float px, float py, float* o) {
                    float x = px / 320.0f - 1, y = 1 - py / 240.0f;
                    float cx = m[0] * x + m[1] * y + m[3], cy = m[4] * x + m[5] * y + m[7], cw = m[12] * x + m[13] * y + m[15];
                    o[0] = 0.5f + 0.5f * cx / cw;
                    o[1] = 0.5f - 0.5f * cy / cw;
                };
                float c0[2], c1[2];
                toUv(588, 96, c0);  // (y 78 overlapped the grenade count's digits: headset shot 2026-11-24)
                toUv(612, 104, c1);  // (half size 24 x 8: the icon is long)  // (its half size: 20 x 8 of the hud's pixels)
                icon[0] = c0[0], icon[1] = c0[1], icon[2] = std::fabs(c1[0] - c0[0]), icon[3] = std::fabs(c1[1] - c0[1]);
                iconed = icon[2] > 0 && icon[3] > 0;
                icon_bright = icon_state > 0 ? 1.0f : 0.0f;
            }
        }
    }
    // the theater screen (the title's menus): the laser's dot on the game's frame where the ray meets it
    if (!eye_image && xr::Active()) {
        float u, v;
        bool theater, trig;
        if (xr::GameMenuPointer(u, v, theater, trig) && theater) {
            float qw = 16, qh = 9, fw = std::min(qw, qh * aspect), fh = fw / aspect;
            ret[0] = (u * qw - (qw - fw) * 0.5f) / fw;
            ret[1] = (v * qh - (qh - fh) * 0.5f) / fh;
            ret[2] = 0.012f, ret[3] = 0.012f * aspect;
            aimed = beam_shown = ret[0] >= 0 && ret[0] <= 1 && ret[1] >= 0 && ret[1] <= 1;
        }
    }
    bool post = game::Opt().hdr || fxaa || bright > 0 || vignette > 0.01f || scoped || aimed || aimed2 || silenced || iconed;
    // opts.z: the taps a side over each screen pixel, 2 averaging SSAA's samples
    float c[60] = {0, 0, 1, 1, gamma_ ? 1.0f : 0.0f, 0, ssaa ? 2.0f : 1.0f, 1};
    c[52] = icon_bright;
    if (silenced) std::memcpy(c + 36, sil, 12 * sizeof(float));
    if (iconed) std::memcpy(c + 48, icon, sizeof(icon));
    if (scoped) std::memcpy(c + 24, lens, sizeof(lens));
    if (aimed2) std::memcpy(c + 56, ret2, sizeof(ret2));
    if (aimed || aimed2) {
        if (aimed) std::memcpy(c + 32, ret, sizeof(ret));
        // the game's crosshair colour (hud.cpp), its green if it hasn't drawn lately
        float rgb[3] = {0.35f, 0.9f, 0.4f};
        if (beam_shown) rgb[0] = rgb[1] = rgb[2] = 0.95f;  // the menus' pointer: the game's dot, white
        else ::game::VrDotColour(rgb);
        c[53] = rgb[0], c[54] = rgb[1], c[55] = rgb[2];
    }
    c[20] = game::Opt().hdr ? 1.0f : 0.0f;
    c[21] = fxaa ? 1.0f : 0.0f;
    c[22] = bright;
    c[23] = vignette > 0.01f ? vignette : 0.0f;
    if (t) {
        // a texel of the frame, seconds that wrap before a float loses them, the colour look (4 vibrant on)
        using clock = std::chrono::steady_clock;
        float secs = std::fmod(std::chrono::duration<float>(clock::now().time_since_epoch()).count(), 1000.0f);
        float src[4] = {1.0f / float(t->img.w), 1.0f / float(t->img.h), secs, float(filter >= 4 ? filter - 4 : 0)};
        std::memcpy(c + 16, src, sizeof(src));
    }
    if (crt) {
        // light, then strong: the gaps' darkness, the curve, the mask's dimming, the corners' shade
        constexpr float kGap[] = {0.35f, 0.6f};
        constexpr float kCurve[] = {0.02f, 0.045f};
        constexpr float kMask[] = {0.15f, 0.3f};
        constexpr float kCorner[] = {0.1f, 0.2f};
        int k = int(crt) - 1;
        // the game's lines, as many screen pixels each as come nearest
        float per = std::max(1.0f, std::round(vh / float(guest_h_)));
        float lines = std::floor(vh / per);
        // on average a line keeps 1 - gap / 2 and the mask 1 - 2 mask / 3: that much taken back, most of it
        float kept = (1 - kGap[k] / 2) * (1 - 2 * kMask[k] / 3);
        float rest[8] = {lines, kGap[k], kCurve[k], kMask[k], kCorner[k], 1 + (1 / kept - 1) * 0.8f, 0, 0};
        std::memcpy(c + 8, rest, sizeof(rest));
    }
    Alloc cbuf = Constants(c, sizeof(c));
    const char* hlsl = filter || post ? kFilterHlsl : kBlitHlsl;
    const char* entry = crt ? "pscrt" : filter == 3 ? "pssharpen" : filter ? "pscolor" : post ? "psplain" : "psmain";
    VkPipeline pipe = t ? FullScreenPipeline(hlsl, entry, swap_fmt_, VK_FORMAT_UNDEFINED, false) : VK_NULL_HANDLE;
    // the overlays' shader over all of an eye was 3.4 of the Quest's 13.9 ms (user 2026-12-23): the frame plain, then
    // that shader in the overlays' own rectangles only (0..1 of the frame), the same pixels
    VkPipeline base = VK_NULL_HANDLE;
    std::vector<std::array<float, 4>> spots;
    if (pipe && eye_image && !filter && post && !game::Opt().hdr && !fxaa && bright <= 0 && vignette <= 0.01f && !final_whole_ && Lean('o')) {
        auto spot = [&](float x, float y, float rx, float ry) { spots.push_back({x - rx, y - ry, x + rx, y + ry}); };
        if (scoped) spot(lens[0], lens[1], std::fabs(lens[2]), std::fabs(lens[3]));
        if (aimed) spot(ret[0], ret[1], std::fabs(ret[2]), std::fabs(ret[3]));
        if (aimed2) spot(ret2[0], ret2[1], std::fabs(ret2[2]), std::fabs(ret2[3]));
        if (iconed) spot(icon[0], icon[1], icon[2] * 1.8f, icon[3] * 1.8f);  // (its glow past the edge)
        bool small = true;
        if (silenced) {
            // the tube's two ends as spheres, seen from the eye: all of it lies between them
            float box[4] = {1e9f, 1e9f, -1e9f, -1e9f};
            const float rad = sil[3];
            for (int k = 0; k < 2; k++) {
                const float* q = sil + 4 * k;
                float near_z = -q[2] - rad, far_z = -q[2] + rad;
                if (near_z < 0.03f) { small = false; break; }  // at the eye itself: all of the frame
                for (float z : {near_z, far_z})
                    for (float s : {-rad, rad}) {
                        float fx = ((q[0] + s) / z - sil[8]) / (sil[9] - sil[8]), fy = ((q[1] + s) / z - sil[10]) / (sil[11] - sil[10]);
                        box[0] = std::min(box[0], fx), box[2] = std::max(box[2], fx);
                        box[1] = std::min(box[1], fy), box[3] = std::max(box[3], fy);
                    }
            }
            if (small) spots.push_back({box[0], box[1], box[2], box[3]});
        }
        if (small) base = FullScreenPipeline(hlsl, "psbase", swap_fmt_, VK_FORMAT_UNDEFINED, false);
    }
    VkDescriptorSet set = VK_NULL_HANDLE;
    Image* frame = pipe ? Flat(*t) : nullptr;
    if (!frame) pipe = base = VK_NULL_HANDLE;
    if (pipe) {
        Transition(*frame, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        Transition(lut_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        if (scoped) Transition(scope_img_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        const VkImageView views[4] = {frame->Of(eye_image ? xr::ImageEye(index) : 0), lut_.view, scoped ? scope_img_.view : dummy_[0].view,
                                      scoped && scope_skin_ ? scope_skin_.view : VK_NULL_HANDLE};
        const VkSampler samplers[4] = {linear_, point_, point_, linear_};
        set = Set(views, samplers);
    }
    VkRenderingAttachmentInfoKHR ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO_KHR};
    ca.imageView = swap_views_[index];
    ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    ca.clearValue.color = {{0, 0, 0, panel_ ? 0.0f : 1.0f}};  // the panel's quad is blended over the eyes
    VkRenderingInfoKHR ri{VK_STRUCTURE_TYPE_RENDERING_INFO_KHR};
    ri.renderArea = {{0, 0}, swap_extent_};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    PassTime(true, panel_ ? 5 : 3);
    if (dynamic_) {
        begin_rendering_(cb, &ri);
    } else {
        VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        bi.renderPass = Pass(swap_fmt_, VK_FORMAT_UNDEFINED, true);
        bi.framebuffer = Framebuffer(swap_fmt_, VK_FORMAT_UNDEFINED, swap_views_[index], VK_NULL_HANDLE,
                                     swap_extent_.width, swap_extent_.height);
        bi.renderArea = ri.renderArea;
        bi.clearValueCount = 1;
        bi.pClearValues = &ca.clearValue;
        vkCmdBeginRenderPass(cb, &bi, VK_SUBPASS_CONTENTS_INLINE);
    }
    if (pipe) {
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, base ? base : pipe);
        BindSet(set, cbuf.off, cbuf.off);
        SetViewport((w - vw) / 2, (h - vh) / 2, vw, vh);
        SetScissor(0, 0, int32_t(w), int32_t(h));
        vkCmdDraw(cb, 3, 1, 0, 0);
        if (base && !spots.empty()) {
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
            for (const auto& s : spots) {
                auto at = [](float f, float lo, float size, float all, int past) {
                    return int32_t(std::clamp(lo + f * size + float(past), 0.0f, all));
                };
                int32_t x0 = at(s[0], (w - vw) / 2, vw, w, -2), x1 = at(s[2], (w - vw) / 2, vw, w, 3);
                int32_t y0 = at(s[1], (h - vh) / 2, vh, h, -2), y1 = at(s[3], (h - vh) / 2, vh, h, 3);
                if (x1 <= x0 || y1 <= y0) continue;
                SetScissor(x0, y0, x1, y1);
                vkCmdDraw(cb, 3, 1, 0, 0);
            }
            SetScissor(0, 0, int32_t(w), int32_t(h));
        }
    }
    // imgui makes one frame per call: on the theater screen, or over play on the panel, never in an eye
    // (the settings panel shown, imgui runs in its pass alone: another pass would take its clicks with no window)
    if (!eye_image && (panel_ || !xr_ || !app::MenuOpen())) RenderUi();
    if (dynamic_)
        end_rendering_(cb);
    else
        vkCmdEndRenderPass(cb);
    PassTime(false, 3);
    b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    b.dstAccessMask = 0;
    b.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    // openxr takes its images back in the attachment layout
    b.newLayout = xr_ ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0,
                         nullptr, 0, nullptr, 1, &b);
#if !defined(__ANDROID__)
    // dev_finalshot (PC): the same frame's last step once in parts and once by the whole shader, compared pixel by pixel
    static int look = 0;
    if (xr_ && base && !final_whole_ && !spots.empty() && ++look % 40 == 0 && std::filesystem::exists(app::ExeDir() / "dev_finalshot")) {
        Image im;
        im.image = swap_images_[index];
        std::vector<uint8_t> px[2];
        auto take = [&](std::vector<uint8_t>& out) {
            VkImageMemoryBarrier m = b;
            m.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, m.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            m.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, m.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            vkCmdPipelineBarrier(Cb(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &m);
            ReadBack(im, swap_extent_.width, swap_extent_.height, out);
            std::swap(m.oldLayout, m.newLayout);
            m.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT, m.dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
            vkCmdPipelineBarrier(Cb(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &m);
        };
        take(px[0]);
        final_whole_ = true;
        DrawFrame(t, index);
        final_whole_ = false;
        take(px[1]);
        size_t differ = 0, first = 0;
        int most = 0;
        for (size_t i = 0; i < px[0].size() && i < px[1].size(); i++)
            if (int d = std::abs(int(px[0][i]) - int(px[1][i]))) {
                if (!differ++) first = i / 4;
                most = std::max(most, d);
            }
        LOGR("dev_finalshot: eye %d, %u spots (scope %d, reticle %d, silencer %d, icon %d): %u values differ, by %d at most, first at %u %u",
             xr::ImageEye(index), uint32_t(spots.size()), scoped, aimed, silenced, iconed, uint32_t(differ), most,
             uint32_t(first % swap_extent_.width), uint32_t(first / swap_extent_.width));
    }
#endif
}

// the ui's shapes, colours and textures: the same, and it would draw the same picture
uint64_t VulkanBackend::UiHash() const {
    const ImDrawData* d = ImGui::GetDrawData();
    if (!d || !d->Valid) return 0;
    uint64_t h = Hash(&d->DisplaySize, sizeof(d->DisplaySize), 0x1CE5ull);
    for (const ImDrawList* l : d->CmdLists) {
        h = Hash(l->VtxBuffer.Data, size_t(l->VtxBuffer.size_in_bytes()), h);
        h = Hash(l->IdxBuffer.Data, size_t(l->IdxBuffer.size_in_bytes()), h);
        for (const ImDrawCmd& c : l->CmdBuffer) {
            const uint64_t k[2] = {uint64_t(c.GetTexID()), uint64_t(c.ElemCount)};
            h = Hash(&c.ClipRect, sizeof(c.ClipRect), Hash(k, sizeof(k), h));
        }
    }
    return h ? h : 1;
}

void VulkanBackend::RenderUi() {
    if (!ui_) return;
    std::lock_guard lock(app::UiLock());
    if (!std::exchange(ui_built_, false)) BuildUi();
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), Cb());
}

void VulkanBackend::BuildUi() {
    ImGui_ImplVulkan_NewFrame();
    ui::NewFrame(float(swap_extent_.width), float(swap_extent_.height));
    ImGui::NewFrame();
    if (app::kGame.ui) app::kGame.ui(fps_);
    if (!xr_) touch::Draw();  // no touch screen in the headset
    ImGui::Render();
}

void VulkanBackend::UploadGammaRamp() {
    ramp_dirty_ = false;
    Alloc a = Upload(256 * 4, 16);
    bool identity = true;
    for (int i = 0; i < 256; i++) {
        uint8_t* p = a.cpu + i * 4;
        p[0] = ramp_[512 + i];
        p[1] = ramp_[256 + i];
        p[2] = ramp_[i];
        p[3] = 255;
        identity &= ramp_[i] == i && ramp_[256 + i] == i && ramp_[512 + i] == i;
    }
    gamma_ = !identity;
    Transition(lut_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy c{a.off, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {256, 1, 1}};
    vkCmdCopyBufferToImage(Cb(), a.buf, lut_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    Transition(lut_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

// the touch controls' skins as an ImGui texture; without them the controls keep their drawn icons
void VulkanBackend::UploadSkin() {
    skin_tried_ = true;
    std::vector<uint8_t> rgba;
    uint32_t w = 0, h = 0;
    if (!ui_ || !touch::LoadSkin(rgba, w, h)) return;
    constexpr VkImageUsageFlags kSampled = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (!CreateImage(skin_, VK_FORMAT_R8G8B8A8_UNORM, w, h, 1, 1, 1, kSampled, VK_IMAGE_VIEW_TYPE_2D)) return;
    Alloc a = Upload(rgba.size(), 16);
    if (!a.cpu) {
        Destroy(skin_);
        return;
    }
    std::memcpy(a.cpu, rgba.data(), rgba.size());
    Transition(skin_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy c{a.off, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {w, h, 1}};
    vkCmdCopyBufferToImage(Cb(), a.buf, skin_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    Transition(skin_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    std::lock_guard lock(app::UiLock());
    VkDescriptorSet set = ImGui_ImplVulkan_AddTexture(linear_, skin_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    touch::SetSkinTexture(uint64_t(reinterpret_cast<uintptr_t>(set)));
}

// the body's icons as imgui textures (vr_icons.cpp): from the app's assets, once
void VulkanBackend::UploadIcons() {
    icons_tried_ = true;
    if (!ui_) return;
    static const char* const kFiles[2] = {"vr/ammo.png", "vr/grenade.png"};
    for (int i = 0; i < 2; i++) {
        SDL_Surface* png = SDL_LoadPNG(kFiles[i]);
        SDL_Surface* s = png ? SDL_ConvertSurface(png, SDL_PIXELFORMAT_ABGR8888) : nullptr;  // R G B A in memory
        SDL_DestroySurface(png);
        if (!s) {
            LOGE("vulkan: icon %s: %s", kFiles[i], SDL_GetError());
            continue;
        }
        const uint32_t w = uint32_t(s->w), h = uint32_t(s->h);
        constexpr VkImageUsageFlags kSampled = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        Alloc a{};
        if (CreateImage(icon_[i], VK_FORMAT_R8G8B8A8_UNORM, w, h, 1, 1, 1, kSampled, VK_IMAGE_VIEW_TYPE_2D))
            a = Upload(size_t(w) * h * 4, 16);
        if (!a.cpu) {
            Destroy(icon_[i]);
            SDL_DestroySurface(s);
            continue;
        }
        for (uint32_t y = 0; y < h; y++)
            std::memcpy(static_cast<uint8_t*>(a.cpu) + size_t(y) * w * 4, static_cast<const uint8_t*>(s->pixels) + size_t(y) * s->pitch,
                        size_t(w) * 4);
        SDL_DestroySurface(s);
        Transition(icon_[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy c{a.off, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {w, h, 1}};
        vkCmdCopyBufferToImage(Cb(), a.buf, icon_[i].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        Transition(icon_[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        std::lock_guard lock(app::UiLock());
        VkDescriptorSet set = ImGui_ImplVulkan_AddTexture(linear_, icon_[i].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        ::game::VrSetIconTexture(i, uint64_t(reinterpret_cast<uintptr_t>(set)));
        LOGR("vulkan: icon %s %ux%u", kFiles[i], w, h);
    }
}

void VulkanBackend::ReleaseOldTextures() {
    constexpr uint64_t kSweepEvery = 60;
    constexpr size_t kTexturesKept = 1024;  // a phone has less memory than a PC: fewer kept
    constexpr uint64_t kIdleFrames = 600;
    if (presents_ % kSweepEvery != 0 || textures_.size() <= kTexturesKept) return;
    for (auto it = textures_.begin(); it != textures_.end();) {
        if (it->second.frame + kIdleFrames < presents_) {
            Retire(it->second.img);
            it = textures_.erase(it);
        } else {
            ++it;
        }
    }
}

// the view's targets are the game's 4:3 stretched over a nearly square eye: a sixth more columns than the eye's image has,
// at 85% and up all of them averaged away. In the eye's own shape: the rows kept, the columns no closer than the rows
float VulkanBackend::ScaleAcross(float scale) const {
    if (!stereo_ || !Lean('s')) return scale;
    const VkExtent2D e = xr::ScreenExtent();
    if (!e.width || !e.height) return scale;
    return scale * std::min(1.0f, float(e.width) / float(e.height) * float(guest_h_) / float(guest_w_));
}

void VulkanBackend::ApplySettings() {
    float want = app::RenderScale(guest_h_);
    const uint32_t msaa = MsaaWanted();
    if (std::fabs(want - scale_) <= 1e-4f && msaa == msaa_set_) return;
    perf::Scope timed(perf::kRemake);
    const auto from = std::chrono::steady_clock::now();
    // (the old targets go with this frame's garbage, once the gpu is past it: nothing here needs it idle)
    if (!Lean('w')) Submit(true, false);
    // (what the change before this one left unused)
    for (const auto& a : alloc_.TakeKept()) {
        Image old;
        old.mem = a;
        CurrentFrame().images.push_back(old);
    }
    auto drop = [&](Image& im) {
        if (rend_color_ == &im || rend_depth_ == &im) EndRender("resolution");
        alloc_.Keep(im.mem);
        if (im) Retire(im);
    };
    for (auto* map : {&targets_, &other_targets_, &scope_targets_}) {
        for (auto it = map->begin(); it != map->end();) {
            Target& t = it->second;
            if (t.fixed && msaa == msaa_set_) {
                ++it;
                continue;
            }
            drop(t.img), drop(t.fb), drop(t.spare);
            it = map->erase(it);
        }
    }
    draw_rt_ = draw_ds_ = nullptr;
    Retire(ms_color_), Retire(ms_depth_);
    if (msaa != msaa_set_) SetMsaa();
    scale_ = want;
    scale_x_ = ScaleAcross(scale_);
    LOGI("vulkan: render scale %.3f, %.3f across", scale_, scale_x_);
    g_resizes++;
    g_resize_worst = std::max(g_resize_worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
}

// the driver's cache and this run's keys to disk, on a thread: megabytes, written in play, held a frame up
void VulkanBackend::SavePipelineCache() {
    if (used_keys_.size() == cache_saved_ || saving_.exchange(true)) return;
    cache_saved_ = used_keys_.size();
    // this run's first, then the earlier ones not drawn with yet: the oldest fall off
    std::vector<PsoKey> keys = used_keys_;
    std::set<uint64_t> have;
    for (const PsoKey& k : keys) have.insert(Hash(&k, sizeof(k)));
    for (const PsoKey& k : warm_keys_)
        if (keys.size() < 3000 && have.insert(Hash(&k, sizeof(k))).second) keys.push_back(k);
    std::thread([this, keys = std::move(keys)] {
        const std::filesystem::path dir = app::ExeDir() / "shadercache";
        auto write = [&](const char* name, const void* head, size_t head_size, const void* data, size_t size) {
            std::filesystem::path p = dir / name, tmp = p;
            tmp += ".tmp";
            {
                std::ofstream f(tmp, std::ios::binary);
                f.write(static_cast<const char*>(head), std::streamsize(head_size));
                f.write(static_cast<const char*>(data), std::streamsize(size));
                if (!f) return;
            }
            std::error_code ec;
            std::filesystem::rename(tmp, p, ec);
        };
        size_t size = 0;
        std::vector<char> blob;
        if (vkGetPipelineCacheData(dev_, cache_, &size, nullptr) == VK_SUCCESS) {
            blob.resize(size);
            if (vkGetPipelineCacheData(dev_, cache_, &size, blob.data()) == VK_SUCCESS)
                write("pipelines.bin", nullptr, 0, blob.data(), size);
        }
        const bool both = std::any_of(keys.begin(), keys.end(), [](const PsoKey& k) { return (k.msaa & kBothKey) != 0; });
        const uint32_t head[4] = {both ? kBothKeysMagic : kKeysMagic, uint32_t(sizeof(PsoKey)), uint32_t(depth_fmt_), uint32_t(keys.size())};
        write("pipelines.keys", head, sizeof(head), keys.data(), keys.size() * sizeof(PsoKey));
        saving_ = false;
    }).detach();
}

void VulkanBackend::Present(const Surface& front) {
    LightPasses();  // (an eye with no hud drawn after its world)
    LightGovern();
    light_frame_++;
    if (stereo_ && eye_ == stereo::kScopeEye) {
        if (Target* t = EnsureTarget(front, false)) KeepScope(*t);
        return;
    }
    Target* t = EnsureTarget(front, false);
    if (t && LatchCpuWrite(*t)) UploadTarget(*t, front);
    // dev_eyeshot in the app's folder: this eye's frame written once to eyeshot.ppm, the marker taken away (test runs
    // without a headset or the desktop's picture)
    // (and the same frame's other eye to eyeshot2.ppm). On the headset only where dev_control was there at the start
#if defined(__ANDROID__)
    static const bool shots = std::filesystem::exists(app::ExeDir() / "dev_control");
#else
    constexpr bool shots = true;
#endif
    if (static int look = 0; shots && stereo_ && t && t->img && ++look % 20 == 0 && std::filesystem::exists(app::ExeDir() / "dev_eyeshot")) {
        EndRender("eyeshot");
        std::vector<uint8_t> px;
        // dev_scopeshot: the scope's picture too, to scopeshot.ppm
        if (std::filesystem::exists(app::ExeDir() / "dev_scopeshot") && scope_img_) {
            Transition(scope_img_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            if (ReadBack(scope_img_, scope_img_.w, scope_img_.h, px))
                if (FILE* f = std::fopen((app::ExeDir() / "scopeshot.ppm").string().c_str(), "wb")) {
                    std::fprintf(f, "P6 %u %u 255\n", scope_img_.w, scope_img_.h);
                    for (size_t i = 0; i + 3 < px.size(); i += 4) {
                        const uint8_t rgb[3] = {px[i + 2], px[i + 1], px[i]};
                        std::fwrite(rgb, 1, 3, f);
                    }
                    std::fclose(f);
                }
            Transition(scope_img_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        std::swap(targets_, other_targets_);
        Target* o = FindTarget(front, false);
        std::swap(targets_, other_targets_);
        if (both_) o = t;
        for (int k = 0; k < 2; k++) {
            Target* e = k ? o : t;
            Image* from = e && e->img ? Flat(*e) : nullptr;
            if (!from) continue;
            Transition(*from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            if (!ReadBack(*from, e->w, e->h, px, both_ && !k)) continue;  // (the right eye's first, as when they take turns)
            if (FILE* f = std::fopen((app::ExeDir() / (!k ? "eyeshot.ppm" : "eyeshot2.ppm")).string().c_str(), "wb")) {
                std::fprintf(f, "P6 %u %u 255\n", e->w, e->h);
                for (size_t i = 0; i + 3 < px.size(); i += 4) {
                    const uint8_t rgb[3] = {px[i + 2], px[i + 1], px[i]};
                    std::fwrite(rgb, 1, 3, f);
                }
                std::fclose(f);
            }
        }
        std::error_code ec;
        std::filesystem::remove(app::ExeDir() / "dev_eyeshot", ec);
    }
#if !defined(__ANDROID__)
    // dev_eyefilm there at the start: while a folder eyefilm is there too, the middle of every other frame of this eye goes
    // into it as <unix ms>.ppm (a picture for native/audio.cpp's dev_recsound)
    static const bool film = std::filesystem::exists(app::ExeDir() / "dev_eyefilm");
    if (static int frame = 0; film && stereo_ && t && t->img && ++frame % 2 == 0 && std::filesystem::exists(app::ExeDir() / "eyefilm")) {
        using namespace std::chrono;
        const long long now = duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
        EndRender("eyefilm");
        Image* from = Flat(*t);
        if (from) Transition(*from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        std::vector<uint8_t> px;
        if (from && ReadBack(*from, t->w, t->h, px) && px.size() >= size_t(t->w) * t->h * 4) {
            const uint32_t w = t->w * 3 / 5 & ~1u, h = t->h * 3 / 5 & ~1u, x0 = (t->w - w) / 2, y0 = (t->h - h) / 2;
            std::vector<uint8_t> rgb(size_t(w) * h * 3);
            for (uint32_t y = 0; y < h; y++)
                for (uint32_t x = 0; x < w; x++)
                    for (uint32_t c = 0; c < 3; c++) rgb[(size_t(y) * w + x) * 3 + c] = px[(size_t(y + y0) * t->w + x + x0) * 4 + 2 - c];
            if (FILE* f = std::fopen((app::ExeDir() / "eyefilm" / (std::to_string(now) + ".ppm")).string().c_str(), "wb")) {
                std::fprintf(f, "P6\n%u %u\n255\n", w, h);
                std::fwrite(rgb.data(), 1, rgb.size(), f);
                std::fclose(f);
            }
        }
    }
#endif
    if (ramp_dirty_) UploadGammaRamp();
    if (!skin_tried_) UploadSkin();
    if (!icons_tried_ && stereo_) UploadIcons();
    uint32_t index = 0;
    if (stereo_) {
        // both eyes' fronts: this eye's t, the other's from its own targets
        Target* eyes[2] = {};
        eyes[eye_] = t;
        std::swap(targets_, other_targets_);
        eyes[1 - eye_] = both_ ? t : FindTarget(front, false);  // (both's: a layer each of the one)
        std::swap(targets_, other_targets_);
        bool begun = xr::BeginFrame();
        // no world this frame (menus, films, loading): the left eye's frame on the theater screen instead
        // and the paused game's menu there, in the dark (user 2026-12-26, as blackVR): from the frame after it's seen
        // to be up, drawn without the world, and that frame shown so too when play goes on
        const bool world_up = frame_world_ != 0, pause = pause_ && world_up;
        bool theater = !world_up || pause;
        frame_world_ = 0;
        static const bool over_play = std::filesystem::exists(app::ExeDir() / "dev_pauseover");  // (as it was, over play)
        const bool next_pause = world_up && !over_play && ::game::VrPausePage();
        if (next_pause != pause_) LOGR("vulkan: the pause menu %s", next_pause ? "alone on the theater screen" : "away: play again");
        pause_ = next_pause;
        xr::SetPauseScreen(pause);
        {
            // dev_drawdiff: the kinds a throw added (seen within 2 s after it, not in the frame before it), once each
            static std::set<std::array<uint32_t, 3>> before, told;
            static int64_t thrown_seen = 0;
            int64_t thrown = ::game::VrThrownMs();
            int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
                              std::chrono::steady_clock::now().time_since_epoch()).count();
            if (thrown != thrown_seen && now - thrown < 2000) {
                for (const auto& k : dev_kinds_)
                    if (!before.count(k) && told.insert(k).second)
                        LOGR("dev_drawdiff: after the throw: stride %u, %u vertex bytes (%u vertices), %u indices", k[0],
                             k[1], k[0] ? k[1] / k[0] : 0, k[2]);
            } else {
                before = dev_kinds_;
            }
            if (thrown != thrown_seen && now - thrown >= 2000) thrown_seen = thrown;
            dev_kinds_.clear();
        }
        last_theater_ = !world_up || pause_;  // (the next frame's 2d layer: flat, or on the hud's plane)
        if (theater) scene_proj_ok_[0] = scene_proj_ok_[1] = false;
        bool got[2] = {};
        uint32_t idx[2] = {};
        bool room_eyes = false;
        if (theater) {
            card_hash_ = 0;  // (the same swapchain: the card's picture is gone)
            got[0] = got[1] = begun && xr::AcquireScreen(xr::kTheater, idx[0]);
            if (got[0]) DrawFrame(eyes[0], idx[0]);
            // the room around it (room.h): both eyes, the game's frame then on the folder or the TV (xr.cpp)
            if (got[0] && !pause && room::Enabled()) {
                static auto last = std::chrono::steady_clock::now();
                auto now_t = std::chrono::steady_clock::now();
                room::Update(std::chrono::duration<float>(now_t - last).count());
                last = now_t;
                uint32_t ei[2] = {};
                room_eyes = xr::AcquireScreen(0, ei[0]);
                if (room_eyes && !xr::AcquireScreen(1, ei[1])) xr::ReleaseScreen(0), room_eyes = false;
                // (a room that failed to load or draw: its eyes released undrawn and not shown, the plain screen)
                if (room_eyes && !(DrawRoom(ei[0], 0) && DrawRoom(ei[1], 1))) xr::ReleaseScreen(0), xr::ReleaseScreen(1), room_eyes = false;
                if (room_eyes) RoomCapture(eyes[0]);  // a still for the papers, now and then
            }
        } else {
            room::Leave();
            for (int e = 0; e < 2; e++) {
                got[e] = begun && xr::AcquireScreen(e, idx[e]);
                if (got[e]) DrawFrame(eyes[e], idx[e]);
            }
        }
        const int drawn_mask = theater ? 3 : (got[0] ? 1 : 0) | (got[1] ? 2 : 0);
        xr::SetEyesDrawn(drawn_mask);
        // the settings panel beside the game's menus: imgui on its own swapchain (xr.cpp places its quad)
        uint32_t pidx = 0, cidx = 0;
        bool panel = begun && app::MenuOpen() && xr::AcquireScreen(xr::kPanel, pidx);
        if (panel) {
            panel_ = true;
            app::SetPanelPass(true);
            DrawFrame(nullptr, pidx);
            app::SetPanelPass(false);
            panel_ = false;
        }
        // the test checklist's card (the screen's swapchain in play, its corner on a quad at the left wrist)
        bool want_card = false, want_tip = false;
        bool want_tags = false, want_icons = false, want_score = false;
        if (!theater && begun && !app::MenuOpen()) {
            ::game::VrHudWanted(want_card, want_tip);
            want_score = xr::Stereo() && ::game::OnslaughtScoreWanted();
            want_tags = ::game::VrTagsWanted();
            want_icons = ::game::VrIconsWanted();
        } else {
            xr::SetTags(nullptr, nullptr, 0);
            xr::SetIcons(nullptr, nullptr);
        }
        const bool any_card = want_card || want_tip || want_tags || want_icons || want_score;
        // (Lean 'i': a quad shows the last picture given to its swapchain, so the same one needn't be drawn and handed over again.
        // Each frame it was a 1920x1080 picture for an icon or two. Once a second anyway)
        bool same_card = false;
        if (any_card && ui_ && Lean('i')) {
            const VkExtent2D keep = std::exchange(swap_extent_, VkExtent2D{xr::kScreenPxW, xr::kScreenPxH});
            ::game::VrTotestCardPass(true);
            uint64_t h = 0;
            {
                std::lock_guard lock(app::UiLock());
                BuildUi();
                h = UiHash();
            }
            ::game::VrTotestCardPass(false);
            swap_extent_ = keep;
            h ^= uint64_t(xr::ScreenMade()) * 0x9E3779B97F4A7C15ull;
            same_card = h == card_hash_ && ++card_age_ < 72;
            if (!same_card) ui_built_ = true, card_hash_ = h, card_age_ = 0;
        }
        const bool card_drawn = any_card && !same_card && xr::AcquireScreen(xr::kTheater, cidx);
        if (!card_drawn && !same_card) ui_built_ = false, card_hash_ = 0;
        bool card = card_drawn || same_card;
        if (!card) xr::SetTags(nullptr, nullptr, 0), xr::SetIcons(nullptr, nullptr);  // nothing drawn to show
        if (card_drawn) {
            cards_++;
            panel_ = true;
            ::game::VrTotestCardPass(true);
            DrawFrame(nullptr, cidx);
            ::game::VrTotestCardPass(false);
            panel_ = false;
        }
        Submit(false, false);
        if ((theater && got[0]) || card_drawn) xr::ReleaseScreen(xr::kTheater);
        if (panel) xr::ReleaseScreen(xr::kPanel);
        for (int e = 0; e < 2 && !theater; e++)
            if (got[e]) xr::ReleaseScreen(e);
        if (room_eyes) xr::ReleaseScreen(0), xr::ReleaseScreen(1);
        xr::SetRoomEyes(room_eyes);
        xr::EndFrame(got[0] && got[1], theater, panel, card && want_card,
                     card && want_tip, card && want_score);
        if (presents_ % 360 == 0) {
            const float* p = stat_proj_;
            // flat z: pretransformed depth-tested draws off the 2d layer (cpu-projected effects would show here)
            LOGR("stereo: %u draws, %u world (%u effects), %u gun, %u hud, %u flat z, %u unmoved; front %ux%u; "
                 "proj %.3f %.3f %.3f %.3f | %.3f %.3f",
                 stat_draws_, stat_world_, stat_effect_, stat_gun_, stat_hud_, stat_flat_z_, stat_unmoved_,
                 eyes[0] ? eyes[0]->w : 0, eyes[0] ? eyes[0]->h : 0, p[0], p[5], p[10], p[11], p[14], p[15]);
            stat_draws_ = stat_world_ = stat_unmoved_ = stat_effect_ = stat_gun_ = stat_hud_ = stat_flat_z_ = 0;
        }
    } else if (xr_) {
        // the headset's frame: waits for its slot (72 hz), the game's frame on the screen quad, handed back after
        // the submit so the compositor reads finished pixels
        bool shown = xr::BeginFrame() && xr::AcquireScreen(0, index);
        if (shown) DrawFrame(t, index);
        Submit(false, false);
        if (shown) xr::ReleaseScreen(0);
        xr::EndFrame(shown);
    }
    bool shown = !xr_ && AcquireImage(index);
    if (shown) {
        present_index_ = index;
        DrawFrame(t, index);
    }
    if (!xr_) Submit(false, shown);
    g_ring_peak = std::max<uint64_t>(g_ring_peak, CurrentFrame().used);
    present_value_[presents_ % (kFrames + 1)].store(value_);
    if (shown) {
        VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &swap_done_[index];
        pi.swapchainCount = 1;
        pi.pSwapchains = &swap_;
        pi.pImageIndices = &index;
        VkResult r = vkQueuePresentKHR(queue_, &pi);
        if (r == VK_ERROR_OUT_OF_DATE_KHR) swap_stale_ = true;
        if (r == VK_ERROR_SURFACE_LOST_KHR) surface_lost_ = true;
    }
    presents_++;
    presents_seen_.store(presents_);
    frame_++;
    Frame& next = CurrentFrame();
    ResetFrame(next);
    FrameTimesTake(next);
    vkResetCommandPool(dev_, next.pool, 0);
    Begin();
    FrameTimesBegin();
    FrameSpread();
    again_.clear(), again_c_.clear();
    again_at_ = 0;
    big_no_ = 0;
    PerfReport();
    ReleaseOldTextures();
    fps_n_++;
    auto now = std::chrono::steady_clock::now();
    double el = std::chrono::duration<double>(now - fps_t_).count();
    if (el >= 0.5) {
        fps_ = fps_n_ / el;
        fps_n_ = 0;
        fps_t_ = now;
    }
    if (presents_ % 600 == 0) {
        perf::Scope timed(perf::kSaveCache);
        SavePipelineCache();
    }
    dynres::Frame();
    hide_.from = nullptr, hide_.world = false;
    ApplySettings();
    CullFrame();
}

// the slot is not reused before the caller's wait: the title runs at most one present ahead
void VulkanBackend::WaitGpuFrame(uint64_t n) { WaitValue(present_value_[n % (kFrames + 1)].load()); }

void VulkanBackend::BeginEye(int eye) {
    if (Together()) {
        // both eyes' one set of targets, the scope's swapped in for them and back
        const bool scope = eye == stereo::kScopeEye;
        if (scope == (eye_ == stereo::kScopeEye)) return;
        EndRender("scope");
        draw_rt_ = draw_ds_ = nullptr;
        big_no_ = 0;
        std::swap(targets_, scope_targets_);
        eye_ = scope ? stereo::kScopeEye : 0;
        both_ = !scope;
        return;
    }
    if (!stereo_ || eye == eye_) return;
    EndRender("eye");
    draw_rt_ = draw_ds_ = nullptr;
    big_no_ = 0;
    // (the left eye's draws are the right's for the batches just replayed: a new set each time it's the left's turn)
    if (eye == 0) again_.clear(), again_c_.clear();
    if (eye != stereo::kScopeEye) again_at_ = 0;
    {
        const double cpu = ThreadCpuMs();
        if (cpu_eye_mark_ > 0 && eye_ < 2) g_perf_sum.eye[eye_] += cpu - cpu_eye_mark_;
        cpu_eye_mark_ = cpu;
    }
    // the scope's view comes after the right eye, its targets swapped in for the right's and back
    if (eye_ == stereo::kScopeEye) {
        std::swap(targets_, scope_targets_);
        eye_ = 1;
        if (eye == 1) return;
    }
    if (eye == stereo::kScopeEye) {
        if (eye_ == 0) std::swap(targets_, other_targets_);
        std::swap(targets_, scope_targets_);
        eye_ = eye;
        return;
    }
    std::swap(targets_, other_targets_);
    eye_ = eye;
}

// the scope's view's front, copied for the eyes to draw on its glass
void VulkanBackend::KeepScope(Target& t) {
    if (!scope_img_ || scope_img_.w != t.w || scope_img_.h != t.h) {
        Retire(scope_img_);
        if (!CreateImage(scope_img_, kBgra, t.w, t.h, 1, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                             VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                         VK_IMAGE_VIEW_TYPE_2D))
            return;
    }
    EndRender("scope copy");
    Image* from = Flat(t);
    if (!from) return;
    Transition(*from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    Transition(scope_img_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageCopy c{{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0},
                  {t.w, t.h, 1}};
    vkCmdCopyImage(Cb(), from->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, scope_img_.image,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    Transition(scope_img_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    scope_frame_ = presents_;
}

VulkanBackend* g_vulkan = nullptr;

}  // namespace

std::unique_ptr<Backend> CreateBackend() {
    auto backend = std::make_unique<VulkanBackend>();
    g_vulkan = backend.get();
    return backend;
}

void WaitGpuFrame(uint64_t n) {
    if (g_vulkan) g_vulkan->WaitGpuFrame(n);
}

// the game may start its next frame with the gpu one frame behind, or two while the headset's wait runs short (the Quest's
// fights, 2026-12-23: the game held till the gpu was through tied its 6 ms and the render thread's 11 to the gpu's 12, and
// 72 fps slipped to 63-70 with none of them over its own 13.9). Not always: it's a frame more from the trigger to the picture
uint32_t TitleAhead() {
    if (!Lean('q') || !xr::Short()) return 1;
    g_title_ahead++;
    return 2;
}
void TitleWaited(uint64_t us) { g_title_gpu_us += us, g_perf_wait_ns += us * 1000; }

#include "room_draw.inc"
#include "range_draw.inc"

}  // namespace gpu

namespace perf {
static std::atomic<int> g_title_tid{0};  // the game's thread (Android)
bool Governed() { return gpu::Lean('v'); }
bool Threads() { return gpu::Lean('m'); }
int TitleThread() { return g_title_tid.load(std::memory_order_relaxed); }
// a loader's or converter's own thread, as it starts: behind the game's
void Background() {
#ifdef __ANDROID__
    if (Threads()) setpriority(PRIO_PROCESS, 0, 10);  // (this thread's alone)
#endif
}
// the last frames' averages since the last call: the gpu's, and the render thread's cpu, ms a frame
bool Take(float& gpu, float& cpu) {
    gpu::PerfSum& s = gpu::g_perf_ask;
    const bool ok = s.gpu_n > 5 && s.frames > 5;
    if (ok) gpu = float(s.gpu / s.gpu_n), cpu = float(s.cpu / s.frames);
    s = {};
    return ok;
}
void TitleFrame() {
#ifdef __ANDROID__
    g_title_tid.store(int(gettid()), std::memory_order_relaxed);
#endif
    static double last = 0;
    const double now = gpu::ThreadCpuMs();
    static auto wall = Clock::now();
    static uint64_t waited = 0;
    const auto t = Clock::now();
    const uint64_t w = gpu::g_perf_wait_ns;
    g_title_all = uint32_t(std::min(Ms(t - wall), 4000.0) * 1000), g_title_wait = uint32_t((w - waited) / 1000);
    g_title_cpu = uint32_t(std::max(now - last, 0.0) * 1000);
    wall = t, waited = w;
    if (last > 0 && now > last) gpu::g_title_us += uint64_t((now - last) * 1000);
    last = now;
}
}  // namespace perf

namespace stereo {
bool LeanHere(char part) { return gpu::Lean(part); }

bool MsaaHere() {
#if defined(__ANDROID__)
    return gpu::Lean('b');
#else
    return true;
#endif
}
int Eyes() { return gpu::g_vulkan && gpu::g_vulkan->Stereo() ? 2 : 1; }
bool Scope() { return Eyes() == 2 && ::game::VrScopeWanted(); }
bool Together() { return gpu::g_vulkan && gpu::g_vulkan->Together(); }
void BeginEye(int eye) {
    if (gpu::g_vulkan) gpu::g_vulkan->BeginEye(eye);
}
}  // namespace stereo
