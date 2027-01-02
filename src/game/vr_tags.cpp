// the partners' name tags in the headset (user 2026-12-04; the flat mod draws them on the 2d overlay, which is wrong
// in stereo): each partner's name over its head on a small quad of its own (xr.cpp), drawn here by imgui into a strip
// of the screen's swapchain in the card's pass. a tag keeps about the same size in the view whatever the distance,
// and shows through walls (layers have no depth): it's where the partner is
#include <imgui.h>

#include <algorithm>
#include <cstdio>

#include "game/coop.h"
#include "xr.h"

namespace game {
bool VrWorldToLocal(const float* w, float* local);  // vr_gun.cpp
bool OnslaughtLastEnemy(float* at, float& distance);  // onslaught.cpp: the wave's last enemy
int OnslaughtRadar(float (*at)[3], float* distance, int most);  // the RADAR card's: every enemy, the nearest first
bool OnslaughtShadow(float* at, float& distance);     // the player's shadow
bool OnslaughtBox(float* at, float& distance, int& price);  // the weapon box: its price when it can be opened

namespace {
constexpr float kTagAngle = 0.075f;  // the tag's width over its distance: about 4.3 degrees across
constexpr float kTagMin = 0.22f, kTagMax = 4.0f;  // m

// render thread: this frame's tags, set by VrTagsWanted and drawn by VrTagsUi in the same frame
coop::Tag g_tags[xr::kMaxTags];
int g_count = 0;
}  // namespace

// render thread, before the card's pass: the tags to show this frame, placed in the room (false: none)
bool VrTagsWanted() {
    g_count = 0;
    float at[xr::kMaxTags][3], width[xr::kMaxTags];
    if (xr::Stereo()) {
        coop::Tag all[coop::kMaxPlayers];
        int n = coop::Tags(all, coop::kMaxPlayers);
        for (int i = 0; i < n && g_count < int(xr::kMaxTags); i++) {
            if (!VrWorldToLocal(all[i].at, at[g_count])) continue;
            width[g_count] = std::clamp(all[i].distance * kTagAngle, kTagMin, kTagMax);
            g_tags[g_count++] = all[i];
        }
        // (user 2026-12-17) onslaught's last enemy: a red tag over it, through walls
        coop::Tag e{};
        bool shadow = false;
        if (g_count < int(xr::kMaxTags) && OnslaughtShadow(e.at, e.distance) && VrWorldToLocal(e.at, at[g_count])) {
            std::snprintf(e.name, sizeof e.name, "YOUR SHADOW");
            e.health = -1, e.enemy = shadow = true;
            width[g_count] = std::clamp(e.distance * kTagAngle, kTagMin, kTagMax);
            g_tags[g_count++] = e;
        }
        coop::Tag x{};
        if (g_count < int(xr::kMaxTags) && OnslaughtBox(x.at, x.distance, x.price) && VrWorldToLocal(x.at, at[g_count])) {
            std::snprintf(x.name, sizeof x.name, "WEAPON BOX");
            x.health = -1;
            width[g_count] = std::clamp(x.distance * kTagAngle, x.price ? 0.5f : kTagMin, kTagMax);  // (big close to it)
            g_tags[g_count++] = x;
        }
        float ra[xr::kMaxTags][3], rd[xr::kMaxTags];
        const int near_n = OnslaughtRadar(ra, rd, int(xr::kMaxTags) - g_count);
        for (int i = 0; i < near_n && g_count < int(xr::kMaxTags); i++) {
            if (!VrWorldToLocal(ra[i], at[g_count])) continue;
            coop::Tag r{};
            std::snprintf(r.name, sizeof r.name, "ENEMY");
            r.health = -1, r.enemy = true, r.distance = rd[i], std::memcpy(r.at, ra[i], 12);
            width[g_count] = std::clamp(rd[i] * kTagAngle * 0.6f, kTagMin * 0.8f, kTagMax);
            g_tags[g_count++] = r;
        }
        if (!shadow && !near_n && g_count < int(xr::kMaxTags) && OnslaughtLastEnemy(e.at, e.distance) && VrWorldToLocal(e.at, at[g_count])) {
            std::snprintf(e.name, sizeof e.name, "LAST ENEMY");
            e.health = -1, e.enemy = true;
            width[g_count] = std::clamp(e.distance * kTagAngle, kTagMin, kTagMax);
            g_tags[g_count++] = e;
        }
    }
    xr::SetTags(at, width, g_count);
    return g_count > 0;
}

// render thread, in the card's imgui frame: each tag's strip, the name big and its distance (or DOWN) under it
void VrTagsUi() {
    const float W = float(xr::kTagW), H = float(xr::kTagH);
    for (int i = 0; i < g_count; i++) {
        const coop::Tag& t = g_tags[i];
        char id[16], line[32];
        std::snprintf(id, sizeof id, "##tag%d", i);
        if (t.down) std::snprintf(line, sizeof line, "DOWN  %.0f m", double(t.distance));
        else if (t.paused) std::snprintf(line, sizeof line, "PAUSED  %.0f m", double(t.distance));
        else if (t.price == 1) std::snprintf(line, sizeof line, "OPEN: FREE  %.0f m", double(t.distance));
        else if (t.price) std::snprintf(line, sizeof line, "OPEN: $%d  %.0f m", t.price, double(t.distance));
        else std::snprintf(line, sizeof line, "%.0f m", double(t.distance));
        ImGui::SetNextWindowPos(ImVec2(float(xr::kTagX), float(i * xr::kTagStep)));
        ImGui::SetNextWindowSize(ImVec2(W, H));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 24.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16, 6));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 3.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(16, 18, 22, 170));
        ImGui::PushStyleColor(ImGuiCol_Border, t.down || t.enemy ? IM_COL32(240, 85, 75, 255) : t.price ? IM_COL32(110, 230, 100, 255) : IM_COL32(90, 200, 230, 255));
        ImGui::Begin(id, nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoFocusOnAppearing);
        ImGui::SetWindowFontScale(1.0f);
        float em = ImGui::GetFontSize();
        // the name as big as fits (60 px letters at most), the line under it 30 px
        float name_w = std::max(ImGui::CalcTextSize(t.name).x, 1.0f);
        float scale = std::min(60.0f / em, (W - 40) / name_w);
        ImGui::SetWindowFontScale(scale);
        ImVec2 ns = ImGui::CalcTextSize(t.name);
        ImGui::SetWindowFontScale(30.0f / em);
        ImVec2 ls = ImGui::CalcTextSize(line);
        // (user 2026-12-15) the health bar under it: small, in segments like the game's own
        const bool bar = t.health >= 0;
        constexpr float kBarH = 16, kBarGap = 6;
        float top = (H - ns.y - ls.y - (bar ? kBarH + kBarGap : 0)) / 2;
        ImGui::SetWindowFontScale(scale);
        ImGui::SetCursorPos(ImVec2((W - ns.x) / 2, top));
        ImGui::PushStyleColor(ImGuiCol_Text, t.enemy     ? IM_COL32(250, 95, 80, 255)
                                             : t.talking || t.price ? IM_COL32(110, 230, 100, 255)  // (voice chat; the box ready)
                                                         : IM_COL32(245, 245, 245, 255));
        ImGui::TextUnformatted(t.name);
        ImGui::PopStyleColor();
        ImGui::SetWindowFontScale(30.0f / em);
        ImGui::SetCursorPos(ImVec2((W - ls.x) / 2, top + ns.y));
        ImGui::PushStyleColor(ImGuiCol_Text, t.down     ? IM_COL32(240, 85, 75, 255)
                                             : t.paused ? IM_COL32(240, 190, 80, 255)
                                             : t.price  ? IM_COL32(110, 230, 100, 255)
                                                        : IM_COL32(170, 175, 185, 255));
        ImGui::TextUnformatted(line);
        ImGui::PopStyleColor();
        if (bar) {
            // ten slanted segments, lit up to the health, green to amber to red as it falls
            constexpr int kSegments = 10;
            constexpr float kBarW = 300, kSlant = 6, kSegGap = 4;
            const ImVec2 wp = ImGui::GetWindowPos();
            const float x0 = wp.x + (W - kBarW) / 2, y0 = wp.y + top + ns.y + ls.y + kBarGap;
            const float seg = (kBarW - kSegGap * (kSegments - 1)) / kSegments;
            const int lit = (t.health * kSegments + 99) / 100;  // any health lights one
            const ImU32 on = t.health > 60 ? IM_COL32(110, 215, 90, 255) : t.health > 30 ? IM_COL32(240, 190, 60, 255)
                                                                                         : IM_COL32(240, 80, 70, 255);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            for (int k = 0; k < kSegments; k++) {
                const float x = x0 + k * (seg + kSegGap);
                const ImU32 c = k < lit ? on : IM_COL32(70, 74, 82, 200);
                dl->AddQuadFilled(ImVec2(x + kSlant, y0), ImVec2(x + seg + kSlant, y0), ImVec2(x + seg, y0 + kBarH),
                                  ImVec2(x, y0 + kBarH), c);
            }
        }
        ImGui::End();
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);
    }
}

}  // namespace game
