// Onslaught's hud banks in the game's own fonts (user 2026-12-10): the score at the top middle, the lives
// under the health, the wave and the enemies left under the ammo; the words small in the game's text font, the
// numbers in the ammo count's.
// - words: the game's text draw 0xD8B80 (cdecl (frame, text): frame +0 x +4 y +8/+0xC scale +0x10 rgba floats; text
//   +0 font, +4 UTF-16; 0xCBA00 lays out, 0xD6C00 draws a shadow then the colour), its first call's frame and text
//   copied, ours at half its size
// - numbers: the ammo's callback 0xD84B0 (cdecl (frame, item): item +0 UTF-16, +4 a style: +0/+4 an offset, +8 the
//   font, +0xC a turn; 0xCB6B0 lays out), its first all-digits call's frame, item and style copied (the style's offset
//   zeroed), our digits through it
// Drawn inside the hud items' callbacks (health 0xD8D90, ammo 0xD84B0, the top middle's text 0x1355B0: cdecl, plain
// ret), each once a frame, so hud.cpp places and grows them with that corner. Till the game has drawn a text and an ammo count, the imgui strips stand in
#include <atomic>
#include <chrono>
#include <cctype>
#include <cstring>
#include <algorithm>
#include <cstdio>
#include <string>

#include "game/onslaught.h"
#include "game/range.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

using namespace kernel;

namespace game {
bool OnslaughtHudLines(int& score, int& cash, int& lives, int& wave, int& waves, int& enemies);  // onslaught.cpp
bool VrHudWorn();                                   // hud.cpp: the wrist hud on
int HudPlace(X86Context& ctx, int place);           // hud.cpp
bool VrHudMagCount(int& rounds, int& rest, int* size = nullptr);         // vr_reload.cpp: a magazine in the hand, what's in it, the rest
std::atomic<bool> g_hud_font{false};
bool OnslaughtGameFont() { return g_hud_font.load(std::memory_order_relaxed) && !range::Active(); }
}  // namespace game

X86_EXTERN_FUNC(__imp__sub_000D84B0);

namespace {
uint32_t g_tframe = 0, g_text = 0;               // the game's text draw's, copied
uint32_t g_nframe = 0, g_nitem = 0, g_nstyle = 0;  // the ammo count's
bool g_inside = false;                           // our own draws through the wrapped callbacks
int g_health_calls = 0;                          // (the health's callback runs twice a frame: the lives once)
bool g_score_due = false;

uint32_t Wide(const std::string& s) {
    static uint32_t bufs[8] = {}, at = 0;
    uint32_t& buf = bufs[at++ & 7];
    if (!buf) buf = mem::AllocSystem(128, 16);
    for (uint32_t i = 0; i < 63; i++) G<uint16_t>(buf + i * 2) = i < s.size() ? uint16_t(uint8_t(s[i])) : 0;
    return buf;
}

// a word, small, in the text font
void Word(X86Context& ctx, const std::string& s, float x, float y) {
    if (!g_tframe) return;
    static uint32_t f = 0, t = 0;
    if (!f) f = mem::AllocSystem(0x40, 16), t = mem::AllocSystem(0x40, 16);
    std::memcpy(HostPtr(f), HostPtr(g_tframe), 0x40);
    std::memcpy(HostPtr(t), HostPtr(g_text), 0x40);
    G<float>(f) = x, G<float>(f + 4) = y;
    G<float>(f + 8) *= 0.46f, G<float>(f + 12) *= 1.35f;  // (user: half the size it was; 2026-12-29 too flat: taller)
    G<float>(f + 0x10) = 0.85f, G<float>(f + 0x14) = 0.85f, G<float>(f + 0x18) = 0.85f, G<float>(f + 0x1C) = 1;
    W32(t + 4, Wide(s));
    CallGuest(ctx, 0xD8B80, {f, t});
}

// a number in the ammo count's font and size
void Number(X86Context& ctx, uint8_t* base, int n, float x, float y, float size = 1.0f) {
    if (!g_nframe) return;
    static uint32_t f = 0, it = 0, st = 0;
    if (!f) f = mem::AllocSystem(0x40, 16), it = mem::AllocSystem(0x40, 16), st = mem::AllocSystem(0x40, 16);
    std::memcpy(HostPtr(f), HostPtr(g_nframe), 0x40);
    std::memcpy(HostPtr(it), HostPtr(g_nitem), 0x40);
    std::memcpy(HostPtr(st), HostPtr(g_nstyle), 0x40);
    G<float>(f) = x, G<float>(f + 4) = y;
    G<float>(f + 8) *= size, G<float>(f + 12) *= size;
    W32(it, Wide(std::to_string(n)));
    W32(it + 4, st);
    g_inside = true;
    CallGuest(ctx, 0xD84B0, {f, it});
    g_inside = false;
}

}  // namespace


X86_EXTERN_FUNC(__imp__sub_000D8B80);
X86_FUNC(sub_000D8B80) {
    const uint32_t frame = R32(ctx.esp + 4), text = R32(ctx.esp + 8);
    if (!g_tframe && frame && text && R32(text) && R32(text + 4)) {
        g_tframe = mem::AllocSystem(0x40, 16), g_text = mem::AllocSystem(0x40, 16);
        std::memcpy(HostPtr(g_tframe), HostPtr(frame), 0x40);
        std::memcpy(HostPtr(g_text), HostPtr(text), 0x40);
        // (headset 2026-12-16: the first now the caption's, scale 0 as it grows in: every word drawn at 0, unseen;
        // waiting for a sized one left the stand-in strips up, no wave or enemies) the size of the earlier runs'
        if (G<float>(g_tframe + 8) < 1.0f) G<float>(g_tframe + 8) = G<float>(g_tframe + 12) = 5.333f;
        game::g_hud_font = g_nframe != 0;
        LOGR("ons hud: the text font borrowed (%08X, scale %.3f)", R32(text), double(G<float>(frame + 8)));
    }
    __imp__sub_000D8B80(ctx, base);
}

// the ammo: its count's font borrowed; the wave and the enemies left under it
X86_FUNC(sub_000D84B0) {
    if (g_inside) return __imp__sub_000D84B0(ctx, base);
    const uint32_t frame = R32(ctx.esp + 4), item = R32(ctx.esp + 8);
    if (!g_nframe && frame && item && R32(item) && R32(item + 4)) {
        bool digits = true;
        uint32_t n = 0;
        for (uint32_t s = R32(item); n < 8; n++) {
            const uint16_t c = G<uint16_t>(s + n * 2);
            if (!c) break;
            digits &= c >= '0' && c <= '9';
        }
        if (digits && n >= 2) {
            g_nframe = mem::AllocSystem(0x40, 16), g_nitem = mem::AllocSystem(0x40, 16), g_nstyle = mem::AllocSystem(0x40, 16);
            std::memcpy(HostPtr(g_nframe), HostPtr(frame), 0x40);
            std::memcpy(HostPtr(g_nitem), HostPtr(item), 0x40);
            std::memcpy(HostPtr(g_nstyle), HostPtr(R32(item + 4)), 0x40);
            G<float>(g_nstyle) = 0, G<float>(g_nstyle + 4) = 0;
            game::g_hud_font = g_tframe != 0;
            LOGR("ons hud: the ammo count's font borrowed (frame %.1f %.1f scale %.3f)", double(G<float>(frame)),
                 double(G<float>(frame + 4)), double(G<float>(frame + 8)));
        }
    }
    // the wrist hud, a magazine in the hand: its own rounds and the reserve without them, in the game's count's place (the
    // clip's at 557, 39; the reserve's at 557, 62; the grenades' single digit at 531)
    uint32_t text = 0;
    if (int rounds, rest; item && frame && game::VrHudWorn() && G<float>(frame) > 545 && game::VrHudMagCount(rounds, rest)) {
        char n[8];
        std::snprintf(n, sizeof n, "%03d", std::clamp(G<float>(frame + 4) < 50 ? rounds : rest, 0, 999));
        text = R32(item);
        W32(item, Wide(n));
    }
    __imp__sub_000D84B0(ctx, base);
    if (text) W32(item, text);
    static int frame_mark = -1;
    if (frame_mark == g_health_calls) return;  // (once a frame)
    frame_mark = g_health_calls;
    int score, cash, lives, wave, waves, enemies;
    if (!game::OnslaughtGameFont() || !game::OnslaughtHudLines(score, cash, lives, wave, waves, enemies) || game::VrHudWorn()) return;  // (worn: on the pouch's flap)
    const int place = game::HudPlace(ctx, 0);
    Word(ctx, "WAVE", 506, 98);
    Number(ctx, base, wave, 572, 95);
    Word(ctx, "ENEMIES", 506, 118);
    Number(ctx, base, enemies, 572, 115);
    game::HudPlace(ctx, place);
}

// the health: the lives under it (its callback runs twice a frame, headset shot 2026-12-10: every other call drew a
// stray number apart from its word; now the first call a frame, by time)
namespace game {
float HudItemAnchorX();  // hud.cpp
float HudItemAnchorY();
}
X86_EXTERN_FUNC(__imp__sub_000D8D90);
X86_FUNC(sub_000D8D90) {
    // (BODY ARMOR on: the bar blue till it's spent, user 2026-12-29; its colour: the first argument's frame, +0x10 r g b a)
    const uint32_t frame = R32(ctx.esp + 4);
    const bool blue = frame && onslaught::Armor() > 0;
    float was[3];
    if (blue) {
        static constexpr float kBlue[3] = {0.16f, 0.45f, 1.0f};
        std::memcpy(was, HostPtr(frame + 0x10), 12), std::memcpy(HostPtr(frame + 0x10), kBlue, 12);
    }
    __imp__sub_000D8D90(ctx, base);
    if (blue) std::memcpy(HostPtr(frame + 0x10), was, 12);
    static uint64_t last = 0;
    const uint64_t now = uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
                                      std::chrono::steady_clock::now().time_since_epoch()).count());
    static int told = 0;
    if (told < 8) told++, LOGR("ons hud: health call %.1f ms after the last, anchor %.2f %.2f", double(now - last) / 1000.0,
                               double(game::HudItemAnchorX()), double(game::HudItemAnchorY()));
    const bool first = now - last > 4000;
    last = now;
    if (!first) return;
    g_health_calls++;
    g_score_due = true;
    int score, cash, lives, wave, waves, enemies;
    if (!game::OnslaughtGameFont() || !game::OnslaughtHudLines(score, cash, lives, wave, waves, enemies) || game::VrHudWorn()) return;  // (worn: on the pouch's flap)
    const int place = game::HudPlace(ctx, 0);
    Word(ctx, "LIVES", 36, 98);
    Number(ctx, base, lives, 96, 95);
    game::HudPlace(ctx, place);
}

// the top middle's text (its first call after the health): the score
X86_EXTERN_FUNC(__imp__sub_001355B0);
X86_FUNC(sub_001355B0) {
    __imp__sub_001355B0(ctx, base);
    if (!g_score_due) return;
    g_score_due = false;
    int score, cash, lives, wave, waves, enemies;
    if (!game::OnslaughtGameFont() || !game::OnslaughtHudLines(score, cash, lives, wave, waves, enemies) || game::VrHudWorn()) return;  // (worn: on the pouch's flap)
    // (user 2026-12-27: the cash off the hud, the store has it; the score alone in the middle, 320, however many digits)
    constexpr float kGap = 42, kDigit = 6;  // from the word to its number, a digit's width at this size
    const float x = 320 - (kGap + kDigit * float(std::to_string(score).size())) * 0.5f;
    Word(ctx, "SCORE", x, 18.4f);
    Number(ctx, base, score, x + kGap, 18, 0.5f);
}
