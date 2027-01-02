// ONSLAUGHT on the title menu (user 2026-12-29): the game's mission select page as an arena select. Its satellite map is
// one long picture behind a column, and each mission has its spot on it; here the picture flies from arena to arena,
// close in, with the page's own marker held in the middle. Every arena is open, as on the CO-OP page: the page's own
// stepping (the missions reached only) never sees left and right.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>

#include <strings.h>

#include "core/log.h"
#include "game/arena_select.h"
#include "game/flash.h"
#include "game/layout.h"
#include "game/onslaught.h"
#include "xdk/hle.h"

using namespace kernel;

namespace game {
void OpenTitlePage(const char* title_page, int mode);  // options_menu.cpp
}

namespace arena_select {
namespace {

constexpr char kPage[] = "MissionModeSelect";
constexpr char kOptionsPage[] = "OptionsMenuXbox";
constexpr int kDifficultyMode = 10;                  // options_menu.cpp's ONSLAUGHT DIFFICULTY
constexpr uint32_t kNameBindings[] = {0x2EC928, 0x2EC6EC};  // the mission's name as the page shows it (0x11B9BB) and as it is (0x11B9C7)
constexpr uint32_t kSetBindingText = 0x11A4A0;       // eax binding, ebx UTF-8 text
constexpr float kMidX = 162.0f, kMidY = 240.0f;      // the middle of the column, in the Map clip
constexpr float kBoxX = 81.0f, kBoxY = -42.0f;       // a mission's marker: its box's middle from its clip's place
constexpr float kZoom = 4.0f, kFar = 1.4f;           // close in; and the least on a long flight
constexpr float kFlight = 0.8f;                      // seconds
constexpr float kAway = 4000.0f;

struct View { float x = 0, y = 0, zoom = 1; };
bool g_on = false;
bool g_pick = false;                // opened by CO-OP's ARENA row: the choice goes back to it
int g_at = 0;                       // the arena shown (onslaught::ArenaAt)
bool g_again = false;               // Again's, till the title menu's there
int g_run_level = 0;
int g_was_level = -1;               // the level picked before, given back at the title menu
uint32_t g_strip = 0;               // the page load's picture; another: loaded again
int g_named = -1;
float g_t = 1;                      // the flight, 0 to 1
View g_from, g_now;
std::chrono::steady_clock::time_point g_last;

View Goal(int i) {
    const onslaught::ArenaSpot a = onslaught::ArenaAt(i);
    // (the picture's top edge kept out of the column)
    return {a.x, std::max(a.y, kMidY / kZoom + 1), kZoom};
}

void Fly(int to) {
    g_at = to;
    g_from = g_now;
    g_t = 0;
}

uint32_t GuestText(const std::string& text) {
    static uint32_t at = 0;
    if (!at) at = mem::AllocSystem(128);
    std::snprintf(static_cast<char*>(HostPtr(at)), 128, "%s", text.c_str());
    return at;
}

void Hold(uint32_t clip, float x, float y, float scale) {
    W32(clip + flash::kClipFlags, R32(clip + flash::kClipFlags) | flash::kClipPlaced);
    G<float>(clip + flash::kClipX) = x, G<float>(clip + flash::kClipY) = y;
    G<float>(clip + flash::kClipScaleX) = G<float>(clip + flash::kClipScaleY) = scale;
}

void Show(X86Context& ctx, uint32_t root) {
    const uint32_t map = flash::Member(ctx, flash::Member(ctx, root, "Main"), "Map");
    const uint32_t strip = flash::IsClip(map) ? flash::FirstChild(map) : 0;
    if (!strip || flash::Type(strip) != flash::kSprite) return;
    const auto now = std::chrono::steady_clock::now();
    if (strip != g_strip) {
        // the page just loaded: in from above the arena, its title ours
        g_strip = strip, g_named = -1;
        g_now = Goal(g_at), g_now.zoom = 1;
        Fly(g_at);
        g_last = now;
        if (uint32_t field = flash::FindField(flash::Member(ctx, root, "Main"), "$FE_MISSIONMODESELECTSTATUSSCREEN"))
            flash::Set(ctx, field, "variable", flash::String(ctx, kTitleText));
    }
    g_t = std::min(1.0f, g_t + std::min(0.1f, std::chrono::duration<float>(now - g_last).count()) / kFlight);
    g_last = now;
    const View to = Goal(g_at);
    const float s = g_t * g_t * (3 - 2 * g_t), far = std::hypot(to.x - g_from.x, to.y - g_from.y);
    // out on the way when it's a way, then in
    const float dip = std::min(1.0f, far / 250.0f) * (kZoom - kFar) * std::sin(3.14159f * g_t);
    g_now = {g_from.x + (to.x - g_from.x) * s, g_from.y + (to.y - g_from.y) * s,
             std::max(1.0f, g_from.zoom + (to.zoom - g_from.zoom) * s - dip)};
    g_now.y = std::max(g_now.y, kMidY / g_now.zoom + 1);
    Hold(strip, kMidX - g_now.x * g_now.zoom, kMidY - g_now.y * g_now.zoom, g_now.zoom);
    // the marker the page opened (its clip has played on) is the sight in the middle; the other missions' dots away
    uint32_t box = 0, most = 0;
    uint32_t points[8] = {};
    for (int i = 0; i < 8; i++) {
        const char name[] = {'P', 'o', 'i', 'n', 't', char('1' + i), 0};
        points[i] = flash::Member(ctx, map, name);
        if (flash::Type(points[i]) != flash::kSprite) { points[i] = 0; continue; }
        const uint32_t frame = R32(R32(points[i] + flash::kClipData) + flash::kDataFrame) & 0xFFFF;
        if (frame > most) most = frame, box = points[i];
    }
    for (uint32_t p : points)
        if (p) Hold(p, p == box ? kMidX - kBoxX : kAway, p == box ? kMidY - kBoxY : 0, 1);
    if (g_named != g_at) {
        g_named = g_at;
        const onslaught::ArenaSpot a = onslaught::ArenaAt(g_at);
        X86Context saved = ctx;
        for (uint32_t binding : kNameBindings) {
            ctx.eax = binding;
            ctx.ebx = GuestText(std::string(a.name) + "\n" + a.mission);
            CallGuest(ctx, kSetBindingText, {});
        }
        ctx = saved;
    }
}

// the campaign's own sound for another level (user 2026-12-29), as its level select's 0x11B890 plays it at 0x11BA0B: the
// one still going stopped, then the front end bank's sound by its number for a name
void LevelSound(X86Context& ctx) {
    constexpr uint32_t kSoundHolder = 0x2D0D60, kBanks = 0xD3C8, kMenuBank = 0x38, kLevelSound = 0x2F4128, kStereo = 0x254;
    const uint32_t holder = R32(kSoundHolder), banks = holder ? R32(holder + kBanks) : 0, bank = banks ? R32(banks + kMenuBank) : 0;
    if (!bank) return;
    const uint32_t id = R32(kLevelSound);
    X86Context saved = ctx;
    ctx.eax = id, ctx.ecx = bank;
    CallGuest(ctx, 0x13E460, {});
    ctx = saved;
    ctx.eax = GuestText(std::to_string(int32_t(id)));
    const bool pair = G<uint8_t>(bank + kStereo) != 0;
    (pair ? ctx.ecx : ctx.edi) = bank;
    CallGuest(ctx, pair ? 0x1489D0 : 0x148BF0, {});
    ctx = saved;
}

int StepMission(int step) {
    // the next mission's first arena, or the one before's
    const int n = onslaught::Arenas(), level = onslaught::ArenaAt(g_at).level;
    int i = g_at;
    do i = (i + n + step) % n; while (onslaught::ArenaAt(i).level == level);
    while (i && onslaught::ArenaAt(i - 1).level == onslaught::ArenaAt(i).level) i--;
    return i;
}

}  // namespace

bool On() { return g_on; }

int At() { return g_at; }

void Open(int pick) {
    if (const uint32_t game = R32(layout::kGame); game && !g_on) g_was_level = int(G<int8_t>(game + 0x2020C));
    g_on = true, g_strip = 0, g_pick = pick >= 0;
    if (g_pick) g_at = pick;
    LOGR("menus: ONSLAUGHT, the arena select");
}

void Closed() {
    if (!g_on) return;
    g_on = false;
    onslaught::SetRequested(false);
    // the mission select opens on the level left here: the one the player had, not an arena's never reached
    if (const uint32_t game = R32(layout::kGame); game && g_was_level >= 0) G<int8_t>(game + 0x2020C) = int8_t(g_was_level);
}

// the arena shown is the pick: its difficulty page set up
void Difficulty() {
    const onslaught::ArenaSpot a = onslaught::ArenaAt(g_at);
    if (const uint32_t game = R32(layout::kGame)) G<int8_t>(game + 0x2020C) = int8_t(a.level);
    onslaught::SetSection(a.section);
    onslaught::SetRequested(true);
    game::OpenTitlePage(kPage, kDifficultyMode);
    LOGR("menus: ONSLAUGHT: %s, level %d section %d, its difficulty page", a.name, a.level, a.section);
}

void Again(int level) { g_again = true, g_run_level = level; }

bool TakeAgain() {
    if (!g_again) return false;
    g_again = false;
    if (!g_on) Open();
    g_pick = false;
    for (int i = 0; i < onslaught::Arenas(); i++)
        if (onslaught::ArenaAt(i).level == g_run_level && onslaught::ArenaAt(i).section == onslaught::Section()) g_at = i;
    Difficulty();
    return true;
}

bool Tick(X86Context& ctx, uint32_t ui, uint32_t root, uint32_t menu) {
    if (!g_on || !root || !menu) return false;
    // back from the difficulty page or a game: on the arena picked
    if (!g_strip && !g_pick) {
        const onslaught::ArenaSpot a = onslaught::ArenaAt(g_at);
        for (int i = 0; i < onslaught::Arenas(); i++)
            if (onslaught::ArenaAt(i).level == a.level && onslaught::ArenaAt(i).section == onslaught::Section()) g_at = i;
    }
    if (layout::InputTaken(ui)) {
        const uint32_t id = R32(ui + layout::kMenuInput);
        const int n = onslaught::Arenas();
        const int from = g_at;
        int to = g_at;
        if (id == layout::kInputLeft) to = (g_at + n - 1) % n;
        if (id == layout::kInputRight) to = (g_at + 1) % n;
        if (id == layout::kInputUp) to = StepMission(-1);
        if (id == layout::kInputDown) to = StepMission(1);
        if (to != g_at) {
            W32(ui + layout::kMenuInput, 0);
            Fly(to);
            LOGR("menus: arena select: %s (input %u, from %d to %d, strip %08X)", onslaught::ArenaAt(to).name, id, from, to, g_strip);
            LevelSound(ctx);
        } else if (id == layout::kInputConfirm) {
            if (g_pick) return true;
            Difficulty();
            flash::Set(ctx, menu, "mstrPageBack", flash::String(ctx, kOptionsPage));
            W32(ui + layout::kMenuInput, layout::kInputBack);
        }
    }
    Show(ctx, root);
    return false;
}

void PageGone() { g_strip = 0; }

}  // namespace arena_select
