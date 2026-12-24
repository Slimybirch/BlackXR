// The body's icons (user 2026-12-07): where the hands take things, a small black icon on a quad facing the head,
// growing a little while the hand that takes it is there: ammo at the chest (the off hand: magazines, shells, the
// launchers' rounds), grenades at the right hip (the gun hand). The pictures are the user's (app assets vr/ammo.png,
// vr/grenade.png, made black), loaded as imgui textures by the renderer (vulkan.cpp UploadIcons) and drawn into the
// screen swapchain's strip in the card's pass; xr.cpp shows each on its quad (SetIcons)
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>

#include "app/app.h"
#include "game/vr_chest.h"
#include "xr.h"

namespace game {
bool VrPickupMark(float* local);  // vr_pickup.cpp
bool VrAmmoZone(const xr::Hand& h, const float* head);     // vr_reload.cpp: the chest's
bool VrGrenadeZone(const xr::Hand& h, const float* head);  // vr_grenade.cpp: the hip's
bool VrCrouchedLast();                                     // vr_grenade.cpp

namespace {
// where each sits from the head in its yaw frame (metres: right, forward, down) and how big: the chest's zone is a
// column under the head (vr_reload.cpp NearChest: 15-50 cm down, 13 cm round), the icon on its front; the hip's
// (vr_grenade.cpp AtWaist: 12-32 cm right, 55-85 down standing, 40-70 crouched) in its middle
constexpr float kAmmoRight = 0.0f, kAmmoFwd = 0.095f, kAmmoDown = 0.32f;  // (an inch nearer the chest: 0.12, user)
constexpr float kNadeRight = 0.22f, kNadeFwd = 0.0f, kNadeDown = 0.70f, kNadeDownCrouch = 0.55f;
constexpr float kIconMetres = 0.06f;  // across (2.4 in)
constexpr float kHoverGrow = 1.3f;    // the hand on it
constexpr float kEase = 0.25f;        // of the way a frame toward the size wanted
constexpr uint32_t kAmmo = 0, kNade = 1, kGun = 2;  // (kGun: a ring round a weapon in reach, vr_pickup.cpp)
constexpr float kRingMetres = 0.22f;

uint64_t g_tex[xr::kIcons] = {};
float g_scale[xr::kIcons] = {1, 1, 1};
bool g_shown = false;
}  // namespace

// render thread: the icons' textures (vulkan.cpp), 0 none
void VrSetIconTexture(int i, uint64_t texture) {
    if (i >= 0 && i < int(xr::kIcons)) g_tex[i] = texture;
}

// render thread, before the card's pass: the icons placed for this frame (false: none to draw)
bool VrIconsWanted() {
    g_shown = false;
    static const bool dev_hands = std::filesystem::exists(app::ExeDir() / "dev_fakehands");
    xr::Hand left{}, right{};
    float head[3], yaw, pitch;
    if (!xr::Stereo() || !g_tex[kAmmo] || !g_tex[kNade] || !xr::Hands(left, right, head) ||
        !xr::HeadAngles(yaw, pitch)) {
        xr::SetIcons(nullptr, nullptr);
        return false;
    }
    // the yaw frame: right (cos, 0, -sin), back (sin, 0, cos)
    const float rx = std::cos(yaw), rz = -std::sin(yaw), fx = -std::sin(yaw), fz = -std::cos(yaw);
    auto at = [&](float right_m, float fwd_m, float down_m, float* p) {
        p[0] = head[0] + rx * right_m + fx * fwd_m;
        p[1] = head[1] - down_m;
        p[2] = head[2] + rz * right_m + fz * fwd_m;
    };
    float pos[xr::kIcons][3], size[xr::kIcons];
    at(kAmmoRight, kAmmoFwd, kAmmoDown, pos[kAmmo]);
    at(kNadeRight, kNadeFwd, VrCrouchedLast() ? kNadeDownCrouch : kNadeDown, pos[kNade]);
    const bool over[xr::kIcons] = {left.ok && VrAmmoZone(left, head), right.ok && VrGrenadeZone(right, head), false};
    for (uint32_t i = 0; i < xr::kIcons; i++) {
        g_scale[i] += ((over[i] ? kHoverGrow : 1.0f) - g_scale[i]) * kEase;
        size[i] = kIconMetres * g_scale[i];
    }
    size[kGun] = VrPickupMark(pos[kGun]) ? kRingMetres : 0.0f;
    if (dev_hands) size[kAmmo] = size[kNade] = 0;
    if (VrChestShown()) size[kAmmo] = 0;  // the magazines themselves are there (vr_chest.cpp)
    xr::SetIcons(pos, size);
    g_shown = true;
    return true;
}

// render thread, in the card's imgui frame: each icon in its square of the strip
void VrIconsUi() {
    if (!g_shown) return;
    const float S = float(xr::kIconSize);
    for (uint32_t i = 0; i < xr::kIcons; i++) {
        char id[16];
        std::snprintf(id, sizeof id, "##icon%u", i);
        ImGui::SetNextWindowPos(ImVec2(float(xr::kIconX[i]), float(xr::kIconY)));
        ImGui::SetNextWindowSize(ImVec2(S, S));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 0));
        ImGui::Begin(id, nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 o = ImGui::GetWindowPos();
        if (i == kGun) {
            dl->AddCircle(ImVec2(o.x + S / 2, o.y + S / 2), S * 0.44f, IM_COL32(255, 255, 255, 150), 64, S * 0.035f);
            ImGui::End();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar(2);
            continue;
        }
        // a faint light disc behind the black picture, so it reads against the dark body and floor
        dl->AddCircleFilled(ImVec2(o.x + S / 2, o.y + S / 2), S * 0.48f, IM_COL32(235, 235, 235, 40), 48);  // (70 was, user: lighter)
        const float m = S * 0.12f;
        dl->AddImage(ImTextureID(uintptr_t(g_tex[i])), ImVec2(o.x + m, o.y + m), ImVec2(o.x + S - m, o.y + S - m));
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
    }
}

}  // namespace game
