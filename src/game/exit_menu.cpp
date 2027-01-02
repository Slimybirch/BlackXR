// Quit on the main menu, as the SCDA recomp has: a QUIT button under the title menu's own opens the game's
// ConfirmWarning page with its unused "are you sure you want to quit?" text. Yes closes the app, No goes back.
// CREDITS between the title menu's own and QUIT opens the options page as the credits (options_menu.cpp).
// Back on the title menu, which did nothing on the console, opens the same page. The page is the pause menu's and
// imports its sounds from PAudio, so on the front end its sound clips take the title menu's FEAudio ones.
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

#include <strings.h>

#include <SDL3/SDL.h>

#include "game/arena_select.h"
#include "game/checkpoints.h"
#include "game/coop.h"
#include "game/onslaught.h"
#include "game/range.h"
#include "app/app.h"
#include "common/translations.h"
#include "core/log.h"
#include "game/flash.h"
#include "game/layout.h"
#include "xdk/hle.h"

using namespace kernel;
using namespace layout;
using flash::kClipData;
using flash::kDataCharacter;
using flash::kSprite;
using flash::Member;

namespace game {
void TestEvent(const std::string& name);  // vr_totest.cpp
bool TakeCoopBack();  // vr_coop.cpp
void OpenCredits(const char* title_page);  // options_menu.cpp
void OpenTitlePage(const char* title_page, int mode);  // options_menu.cpp: 7 CO-OP, 8 CHEATS
void CoopMenuTick(X86Context& ctx, uint32_t ui, uint32_t root, const char* page, const char* title_page);  // vr_coop.cpp
}

namespace {

// ConfirmWarning's title and message, text bindings as SetupConfirmWarning (0x11A660) fills them
constexpr uint32_t kConfirmTitle = 0x2EC600;
constexpr uint32_t kConfirmMessage = 0x2EC8F8;
constexpr uint32_t kSetBindingText = 0x11A4A0;  // eax binding, ebx UTF-8 text
constexpr uint32_t kStrings = 0x2D45D8;
constexpr uint32_t kLookup = 0x1F3A80;   // thiscall strings (string id): UTF-8 text, 0 before they load
constexpr uint32_t kQuitId = 0x4A8272D7;         // FE_QUIT
constexpr uint32_t kQuitQuestionId = 0x50756353;  // "are you sure you want to quit?"

// character and its movie: imports {path, name, character, loaded movie}.
// A loaded movie +0 counts the imports holding it; at none it is freed and its characters unrelocated (0xFC360).
constexpr uint32_t kCharacterMovie = 0x04;
constexpr uint32_t kImportCount = 0x28;
constexpr uint32_t kImports = 0x2C;
constexpr uint32_t kImportSize = 0x10;
constexpr uint32_t kImportName = 0x04;
constexpr uint32_t kImportLoaded = 0x0C;
constexpr uint32_t kMaxImports = 256;

constexpr char kConfirmPage[] = "ConfirmWarning";
constexpr char kQuitText[] = "$FE_QUIT";
constexpr char kButtonName[] = "QuitButton";
constexpr char kButtonDepth[] = "100";
constexpr char kCreditsName[] = "CreditsButton";
constexpr char kCreditsDepth[] = "101";
constexpr char kCreditsText[] = "$RC_CREDITS";  // a string of ours, game::MenuText
constexpr char kOptionsPage[] = "OptionsMenuXbox";
// the front end plan (user 2026-12-09): the first stock button (CONTINUE MISSION, or NEW GAME with no save) shows
// SINGLEPLAYER, which opens it as itself in place of the list; CO-OP under it, CHEATS (those set before a mission)
// over QUIT, the stock ones moved down
constexpr char kCoopName[] = "CoopButton";
constexpr char kCoopDepth[] = "102";
constexpr char kCoopText[] = "$RC_COOP";
constexpr char kOnsName[] = "OnslaughtButton";  // under SINGLEPLAYER (user 2026-12-29), its arena select
constexpr char kOnsDepth[] = "106";
constexpr char kRangeName[] = "RangeButton";
constexpr char kRangeDepth[] = "104";
constexpr char kRangeText[] = "$RC_RANGE";  // the shooting range (user 2026-12-24), under CO-OP
constexpr char kCheatsName[] = "CheatsButton";
constexpr char kCheatsDepth[] = "103";
constexpr char kCheatsText[] = "$RC_CHEATS";
constexpr char kSingleText[] = "$RC_SINGLEPLAYER";
constexpr char kLoadName[] = "LoadMissionButton";  // under CONTINUE MISSION, which loads the save (checkpoints.cpp)
constexpr char kLoadDepth[] = "105";
constexpr char kLoadText[] = "$RC_LOADMISSION";
constexpr char kSelectPage[] = "MissionModeSelect";  // where continue led
constexpr int kCoopMode = 7, kCheatsMode = 8;  // options_menu.cpp's title pages
constexpr float kPitch = 25.0f;  // between the stock buttons

struct TitleMenu {
    const char* page;
    const char* last_clip;  // in Main.TextAnim, ours goes under it
    const char* first;      // the ring's first and last button objects
    const char* last;
};
// as the game loads them (0x1F8BF2, 0x1F8C04); longest name first, they are compared by prefix
constexpr TitleMenu kTitleMenus[] = {
    {"blacktitlemenu2", "options_text", "startButton", "optionsButton"},
    {"blacktitlemenu", "operatorprofile_text", "continueButton", "profileButton"},
};

// the root sound clips every page script plays
constexpr const char* kSoundClips[] = {"SNDBack", "SNDChange", "SNDClose", "SNDError", "SNDOpen", "SNDSelect"};
constexpr size_t kSounds = std::size(kSoundClips);

const TitleMenu* g_return = &kTitleMenus[1];  // the title menu No goes back to
bool g_confirm_ready = false;  // the page's No and back lead there
bool g_quitting = false;
bool g_reported = false;  // a failure is logged once
uint32_t g_title_sounds[kSounds] = {};  // the characters of the title menu's sound clips
uint32_t g_held_audio = 0;  // FEAudio, held loaded while ConfirmWarning plays its clips

// page names differ in case between the game and the scripts
bool HasPrefix(const char* text, const char* prefix) { return strncasecmp(text, prefix, std::strlen(prefix)) == 0; }

const TitleMenu* FindTitleMenu(const char* page) {
    for (const TitleMenu& menu : kTitleMenus)
        if (HasPrefix(page, menu.page)) return &menu;
    return nullptr;
}

bool InFrontEnd() {
    uint32_t game = R32(kGame);
    return game && R32(game + kGameState) == game + kFrontEnd;
}

void SetConfirmText(X86Context& ctx, uint32_t binding, uint32_t id) {
    ctx.ecx = R32(kStrings);
    uint32_t text = CallGuest(ctx, kLookup, {id});
    ctx.eax = binding;
    ctx.ebx = text;
    CallGuest(ctx, kSetBindingText, {});
}

// a stopped copy of the last stock button
uint32_t CopyButton(X86Context& ctx, const TitleMenu& title, uint32_t holder, const char* name, const char* depth) {
    std::string path = std::string("_level4.Main.TextAnim.") + title.last_clip;
    uint32_t function = flash::Text("duplicateMovieClip");
    ctx.eax = flash::Text(path.c_str());
    CallGuest(ctx, flash::kCall, {function, 0, 2, flash::Text(name), flash::Text(depth)});
    uint32_t clip = Member(ctx, holder, name);
    if (flash::Type(clip) != kSprite) return 0;
    uint32_t data = R32(clip + kClipData);
    W32(data + flash::kDataFlags, R32(data + flash::kDataFlags) & ~flash::kDataPlaying);
    return clip;
}

// it keeps its place under the last stock button, which the page fades in, rows down
void Follow(uint32_t button, uint32_t lead, int rows = 1) {
    G<float>(button + flash::kClipX) = G<float>(lead + flash::kClipX);
    G<float>(button + flash::kClipY) = G<float>(lead + flash::kClipY) + kPitch * float(rows);
    std::memcpy(HostPtr(button + flash::kClipColours), HostPtr(lead + flash::kClipColours), flash::kColoursSize);
}

// the button joins the ring and asks the question; back asks it too
bool JoinRing(X86Context& ctx, const TitleMenu& title, uint32_t root, uint32_t button) {
    uint32_t first = Member(ctx, root, title.first);
    uint32_t last = Member(ctx, root, title.last);
    uint32_t menu = Member(ctx, root, "MyMenu");
    if (!first || !last || !menu || !flash::Button(ctx, button, first)) return false;
    if (!flash::Set(ctx, button, "actionSelectPage", flash::String(ctx, kConfirmPage))) return false;
    flash::Link(ctx, last, button);
    flash::Link(ctx, button, first);
    return flash::Set(ctx, menu, "mstrPageBack", flash::String(ctx, kConfirmPage));
}

// the step that failed, null once the button is in
const char* AddButton(X86Context& ctx, const TitleMenu& title, uint32_t root, uint32_t holder, uint32_t lead) {
    uint32_t button = CopyButton(ctx, title, holder, kButtonName, kButtonDepth);
    if (!button) return "copy";
    uint32_t field = flash::FindField(button, nullptr);
    if (!field || !flash::Set(ctx, field, "variable", flash::String(ctx, kQuitText))) return "label";
    Follow(button, lead, 2);
    CallGuest(ctx, flash::kRunActions, {R32(flash::kPlayer)});
    return JoinRing(ctx, title, root, button) ? nullptr : "ring";
}

// CREDITS between the last stock button and QUIT, in the ring too; it goes to the options page, which UpdateCredits
// has load as the credits
const char* AddCredits(X86Context& ctx, const TitleMenu& title, uint32_t root, uint32_t holder, uint32_t lead,
                       uint32_t quit) {
    uint32_t button = CopyButton(ctx, title, holder, kCreditsName, kCreditsDepth);
    if (!button) return "credits copy";
    uint32_t field = flash::FindField(button, nullptr);
    if (!field || !flash::Set(ctx, field, "variable", flash::String(ctx, kCreditsText))) return "credits label";
    Follow(button, lead, 1);
    CallGuest(ctx, flash::kRunActions, {R32(flash::kPlayer)});
    uint32_t first = Member(ctx, root, title.first);
    uint32_t last = Member(ctx, root, title.last);
    if (!first || !last || !flash::Button(ctx, button, first)) return "credits ring";
    if (!flash::Set(ctx, button, "actionSelectPage", flash::String(ctx, kOptionsPage))) return "credits page";
    flash::Link(ctx, last, button);
    flash::Link(ctx, button, quit);
    return nullptr;
}

void ReportOnce(const char* page, const char* what) {
    if (g_reported) return;
    g_reported = true;
    LOGE("quit: %s, %s failed", page, what);
}

// (the front end plan, user 2026-12-09: the title menu's clips and buttons named once, a clip's place with it)
void DumpMembers(X86Context& ctx, uint32_t value, const char* what) {
    uint32_t members = flash::Members(ctx, value);
    uint32_t slots = members ? R32(members + flash::kMemberSlots) : 0, table = members ? R32(members + flash::kMemberTable) : 0;
    std::string line;
    for (uint32_t i = 0; table && slots <= 0x1000 && i < slots; i++) {
        uint32_t key = R32(table + i * flash::kMemberSize), v = R32(table + i * flash::kMemberSize + 4);
        if (!key || key == flash::kDeletedName) continue;
        char one[96];
        if (flash::IsClip(v))
            std::snprintf(one, sizeof one, " %s(clip %.0f,%.0f)", flash::NameText(key), double(G<float>(v + flash::kClipX)),
                          double(G<float>(v + flash::kClipY)));
        else
            std::snprintf(one, sizeof one, " %s(%u)", flash::NameText(key), flash::Type(v));
        line += one;
        if (line.size() > 900) LOGR("menus: %s:%s", what, line.c_str()), line.clear();
    }
    if (!line.empty()) LOGR("menus: %s:%s", what, line.c_str());
}

// the title menu as made for this page load: its stock buttons in ring order, ours, SINGLEPLAYER opened or not
struct Title {
    uint32_t first_clip = 0;            // the first stock button's clip: another means the page loaded again
    std::vector<uint32_t> stock;        // the stock button objects, top to bottom
    std::string label;                  // the first's own text binding (CONTINUE MISSION or NEW GAME)
    uint32_t ons = 0, coop = 0, range = 0, cheats = 0, credits = 0, quit = 0;
    uint32_t load = 0;                  // LOAD MISSION, in SINGLEPLAYER; none where the first is NEW GAME
    bool sub = false;                   // SINGLEPLAYER opened: only the stock first shows
    bool ready = false;
    int relight = 0;                    // ticks till the first is lit again: a new label comes in unlit
};
Title g_title;

uint32_t ClipOf(X86Context& ctx, uint32_t button) { return Member(ctx, button, "movieClip"); }

// a clip put at that many rows under the first, in its colours (the page fades them in together); far off when hidden
void Place(uint32_t clip, uint32_t first, int rows, bool hidden) {
    if (!flash::IsClip(clip)) return;
    G<float>(clip + flash::kClipX) = G<float>(first + flash::kClipX);
    G<float>(clip + flash::kClipY) = hidden ? 4000.0f : G<float>(first + flash::kClipY) + kPitch * float(rows);
    if (clip != first) std::memcpy(HostPtr(clip + flash::kClipColours), HostPtr(first + flash::kClipColours), flash::kColoursSize);
}

void SetLabel(X86Context& ctx, uint32_t clip, const char* binding) {
    if (uint32_t field = flash::FindField(clip, nullptr)) flash::Set(ctx, field, "variable", flash::String(ctx, binding));
}

// the ring as shown: the open SINGLEPLAYER alone, or every button top to bottom and round
void Relink(X86Context& ctx) {
    Title& t = g_title;
    if (t.sub) {
        flash::Link(ctx, t.stock[0], t.load ? t.load : t.stock[0]);
        if (t.load) flash::Link(ctx, t.load, t.stock[0]);
        return;
    }
    std::vector<uint32_t> ring = {t.stock[0], t.ons, t.coop, t.range};
    ring.insert(ring.end(), t.stock.begin() + 1, t.stock.end());
    ring.insert(ring.end(), {t.credits, t.cheats, t.quit});
    for (size_t i = 0; i < ring.size(); i++) flash::Link(ctx, ring[i], ring[(i + 1) % ring.size()]);
}

uint32_t AddCopy(X86Context& ctx, const TitleMenu& title, uint32_t root, uint32_t holder, const char* name,
                 const char* depth, const char* text, const char* page) {
    uint32_t button = Member(ctx, holder, name);
    if (!button) button = CopyButton(ctx, title, holder, name, depth);
    if (!button) return 0;
    SetLabel(ctx, button, text);
    CallGuest(ctx, flash::kRunActions, {R32(flash::kPlayer)});
    uint32_t first = Member(ctx, root, title.first);
    if (!first || !flash::Button(ctx, button, first)) return 0;
    flash::Set(ctx, button, "actionSelectPage", flash::String(ctx, page));
    return button;
}

void UpdateButton(X86Context& ctx, uint32_t ui, const TitleMenu& title, uint32_t root) {
    uint32_t holder = Member(ctx, Member(ctx, root, "Main"), "TextAnim");
    {
        static std::string dumped;
        if (flash::IsClip(holder) && dumped != title.page) {
            dumped = title.page;
            DumpMembers(ctx, root, (std::string(title.page) + " root").c_str());
            DumpMembers(ctx, holder, (std::string(title.page) + " TextAnim").c_str());
        }
    }
    uint32_t lead = Member(ctx, holder, title.last_clip);
    // none until Main places TextAnim
    if (!flash::IsClip(lead)) return;
    Title& t = g_title;
    uint32_t first = Member(ctx, root, title.first);
    uint32_t first_clip = first ? ClipOf(ctx, first) : 0;
    if (!flash::IsClip(first_clip)) return;
    if (first_clip != t.first_clip) {
        // a new load of the page: its stock buttons in their ring's order, read before ours change it
        t = {};
        t.first_clip = first_clip;
        if (range::Asked()) onslaught::SetRequested(false);  // (back from the range: CONTINUE MISSION is the mission again)
        uint32_t last = Member(ctx, root, title.last);
        for (uint32_t b = first; b && t.stock.size() < 8; b = Member(ctx, b, "buttonDown")) {
            t.stock.push_back(b);
            if (b == last) break;
        }
        if (uint32_t field = flash::FindField(first_clip, nullptr))
            t.label = flash::NameText(R32(R32(field + kClipData) + flash::kFieldString));  // ("$FE_...")
    }
    if (!t.ready) {
        if (R32(ui + kPageLeaving) || R32(ui + kPageAsked) == 1) return;
        const char* failed = nullptr;
        if (!Member(ctx, holder, kButtonName)) failed = AddButton(ctx, title, root, holder, lead);
        t.quit = Member(ctx, holder, kButtonName);
        if (!failed && t.quit) {
            t.credits = AddCopy(ctx, title, root, holder, kCreditsName, kCreditsDepth, kCreditsText, kOptionsPage);
            t.ons = AddCopy(ctx, title, root, holder, kOnsName, kOnsDepth, arena_select::kTitleText, kSelectPage);
            t.coop = AddCopy(ctx, title, root, holder, kCoopName, kCoopDepth, kCoopText, kOptionsPage);
            t.range = AddCopy(ctx, title, root, holder, kRangeName, kRangeDepth, kRangeText, title.page);
            t.cheats = AddCopy(ctx, title, root, holder, kCheatsName, kCheatsDepth, kCheatsText, kOptionsPage);
        }
        if (!failed && t.quit && std::strcmp(title.first, "continueButton") == 0) {
            // CONTINUE MISSION starts the save's mission (0x20DE00) in place of opening the mission select
            t.load = AddCopy(ctx, title, root, holder, kLoadName, kLoadDepth, kLoadText, kSelectPage);
            if (!t.load) failed = "load mission";
            flash::Set(ctx, first, "actionSelectGameCode", flash::String(ctx, "StartGame"));
            flash::Set(ctx, first, "actionSelectPage", 0);
        }
        if (failed || !t.quit || !t.credits || !t.ons || !t.coop || !t.range || !t.cheats || t.stock.empty()) {
            ReportOnce(title.page, failed ? failed : "the title buttons");
            return;
        }
        SetLabel(ctx, first_clip, kSingleText);
        Relink(ctx);
        t.ready = true;
        LOGR("menus: %s: SINGLEPLAYER, ONSLAUGHT, CO-OP, %zu stock, CREDITS, CHEATS, QUIT (its first's own text %s)", title.page,
             t.stock.size(), t.label.c_str());
    }
    // the places, each tick (the page fades its clips in)
    const int n = int(t.stock.size());
    if (t.load) Place(t.load, first_clip, 1, !t.sub);
    Place(t.ons, first_clip, 1, t.sub);
    Place(t.coop, first_clip, 2, t.sub);
    Place(t.range, first_clip, 3, t.sub);
    for (int k = 1; k < n; k++) Place(ClipOf(ctx, t.stock[size_t(k)]), first_clip, k + 3, t.sub);
    Place(t.credits, first_clip, n + 3, t.sub);
    Place(t.cheats, first_clip, n + 4, t.sub);
    Place(t.quit, first_clip, n + 5, t.sub);
}

// SINGLEPLAYER opens in place (only the stock first, its own text and action), back closes it; CO-OP, CHEATS and
// CREDITS go to the options page, loaded as theirs
void UpdateCredits(X86Context& ctx, uint32_t ui, const TitleMenu& title, uint32_t root) {
    Title& t = g_title;
    if (!t.ready || R32(ui + kPageLeaving) || R32(ui + kPageAsked) == 1 || !InputTaken(ui)) return;
    const uint32_t id = R32(ui + kMenuInput);
    uint32_t focus = Member(ctx, Member(ctx, root, "MyMenu"), "mFocusButton");
    if (t.relight && !--t.relight && id == kNoInput && focus == t.stock[0]) {
        if (const uint32_t other = t.sub && t.load ? t.load : t.coop) flash::Focus(ctx, other), flash::Focus(ctx, t.stock[0]);
    }
    if (id == kInputConfirm && !t.sub && focus == t.stock[0]) {
        W32(ui + kMenuInput, 0);
        t.sub = true;
        SetLabel(ctx, t.first_clip, t.label.c_str());
        Relink(ctx);
        flash::Focus(ctx, t.stock[0]);
        t.relight = 6;
        LOGR("menus: SINGLEPLAYER opened");
        return;
    }
    if (id == kInputBack && t.sub) {
        W32(ui + kMenuInput, 0);
        t.sub = false;
        SetLabel(ctx, t.first_clip, kSingleText);
        Relink(ctx);
        flash::Focus(ctx, t.stock[0]);
        t.relight = 6;
        return;
    }
    if (id != kInputConfirm) return;
    if (focus == t.range) {
        // no page of its own: straight to its level
        W32(ui + kMenuInput, 0);
        onslaught::SetRange();
        LOGR("menus: SHOOTING RANGE%s", coop::LoadMission(ctx, range::Level(), 1) ? "" : " refused (the game busy)");
        return;
    }
    if (focus == t.ons) arena_select::Open();
    if (focus == t.credits) game::OpenCredits(title.page);
    if (focus == t.coop) game::OpenTitlePage(title.page, kCoopMode);
    if (focus == t.cheats) game::OpenTitlePage(title.page, kCheatsMode);
}

uint32_t ClipCharacter(X86Context& ctx, uint32_t root, const char* name) {
    uint32_t clip = Member(ctx, root, name);
    if (flash::Type(clip) != kSprite) return 0;
    return R32(R32(clip + kClipData) + kDataCharacter);
}

// the loaded FEAudio the title movie's sound clips are imported from, found through its Main clip's character
uint32_t TitleAudio(X86Context& ctx, uint32_t root) {
    uint32_t main = ClipCharacter(ctx, root, "Main");
    uint32_t movie = main ? R32(main + kCharacterMovie) : 0;
    uint32_t count = movie ? R32(movie + kImportCount) : 0;
    for (uint32_t i = 0; i < count && i < kMaxImports; i++) {
        uint32_t entry = R32(movie + kImports) + i * kImportSize;
        const char* name = static_cast<const char*>(HostPtr(R32(entry + kImportName)));
        if (strcasecmp(name, kSoundClips[0]) == 0) return R32(entry + kImportLoaded);
    }
    return 0;
}

// one more import's hold keeps FEAudio loaded after the title movie lets go of it
void LatchTitleSounds(X86Context& ctx, uint32_t root) {
    for (size_t i = 0; i < kSounds; i++) g_title_sounds[i] = ClipCharacter(ctx, root, kSoundClips[i]);
    if (g_held_audio) return;
    g_held_audio = TitleAudio(ctx, root);
    if (g_held_audio) W32(g_held_audio, R32(g_held_audio) + 1);
}

// back on a title menu, which holds FEAudio again, so ours never frees it
void ReleaseTitleAudio() {
    if (!g_held_audio || R32(g_held_audio) < 2) return;
    W32(g_held_audio, R32(g_held_audio) - 1);
    g_held_audio = 0;
}

// only the front end page's own clips change, the pause menu's ConfirmWarning makes new ones with PAudio's
void ApplyTitleSounds(X86Context& ctx, uint32_t root) {
    if (!g_held_audio) {
        ReportOnce(kConfirmPage, "FEAudio");
        return;
    }
    for (size_t i = 0; i < kSounds; i++) {
        uint32_t clip = Member(ctx, root, kSoundClips[i]);
        if (flash::Type(clip) != kSprite || !g_title_sounds[i]) {
            ReportOnce(kConfirmPage, kSoundClips[i]);
            continue;
        }
        W32(R32(clip + kClipData) + kDataCharacter, g_title_sounds[i]);
    }
}

// as the question is asked, before the page loads and reads its text
void ApplyQuestion(X86Context& ctx, uint32_t ui, const TitleMenu& title, uint32_t root) {
    const char* target = static_cast<const char*>(HostPtr(ui + kTargetPage));
    if (R32(ui + kPageAsked) != 1 || !HasPrefix(target, kConfirmPage)) return;
    SetConfirmText(ctx, kConfirmTitle, kQuitId);
    SetConfirmText(ctx, kConfirmMessage, kQuitQuestionId);
    LatchTitleSounds(ctx, root);
    g_return = &title;
}

// No and back lead to the title menu; the page took them from what the last pause menu left, or none
bool PointBack(X86Context& ctx, uint32_t root) {
    uint32_t menu = Member(ctx, root, "MyMenu");
    uint32_t no = Member(ctx, root, "noButton");
    if (!menu || !no) return false;
    return flash::Set(ctx, no, "actionSelectPage", flash::String(ctx, g_return->page)) &&
           flash::Set(ctx, menu, "mstrPageBack", flash::String(ctx, g_return->page));
}

// Yes is answered here and its input taken, so the game code a pause menu left on it never runs
void UpdateConfirm(X86Context& ctx, uint32_t ui, uint32_t root) {
    if (!g_confirm_ready) g_confirm_ready = PointBack(ctx, root);
    if (R32(ui + kPageLeaving) || R32(ui + kPageAsked) == 1 || !InputTaken(ui)) return;
    if (R32(ui + kMenuInput) != kInputConfirm) return;
    uint32_t yes = Member(ctx, root, "yesButton");
    uint32_t focus = Member(ctx, Member(ctx, root, "MyMenu"), "mFocusButton");
    if (!yes || focus != yes) return;
    W32(ui + kMenuInput, 0);
    if (g_quitting) return;
    g_quitting = true;
    LOGI("quit: closing the app");
    SDL_Event quit{};
    quit.type = SDL_EVENT_QUIT;
    SDL_PushEvent(&quit);
}

void Tick(X86Context& ctx, uint32_t ui) {
    const char* page = static_cast<const char*>(HostPtr(ui + kPageName));
    bool confirm = HasPrefix(page, kConfirmPage) && InFrontEnd();
    if (!confirm) g_confirm_ready = false;
    if (R32(flash::kPlayerReady) != 1 || !R32(flash::kPlayer) || R32(ui + kPageReady) != kPageRunning) return;
    uint32_t root = flash::Level(flash::kMenuLevel);
    if (!root) return;
    static const char* last_title = kTitleMenus[1].page;  // the title menu the CO-OP page goes back to
    if (const TitleMenu* title = FindTitleMenu(page)) last_title = title->page;
    static bool again = false;  // the title menu on its way to a page of ours by itself
    if (!FindTitleMenu(page)) again = false;
    // onslaught's end page, its QUIT: out at once, as the "are you sure" page's yes (user 2026-12-31), and back to the
    // difficulty page (in co-op each to the CO-OP page, as ever)
    if (static bool told = false; !told && onslaught::EndPage() && HasPrefix(page, "MissionFailed") && Member(ctx, root, "MyMenu"))
        told = true, DumpMembers(ctx, root, "MissionFailed");
    if (onslaught::EndPage() && HasPrefix(page, "MissionFailed") && !R32(ui + kPageLeaving) && R32(ui + kPageAsked) != 1 && InputTaken(ui) &&
        R32(ui + kMenuInput) == kInputConfirm) {
        const uint32_t quit = Member(ctx, root, "quitButton"), focus = Member(ctx, Member(ctx, root, "MyMenu"), "mFocusButton");
        if (quit && focus == quit) {
            constexpr uint32_t kQuitFailed = 0x124750;  // "QuitFromMissionFailed", its page's own callback (0x12483D)
            W32(ui + kMenuInput, 0);
            LOGR("menus: ONSLAUGHT quit from its end page, not asked again");
            game::TestEvent("onslaught_quit");
            const uint32_t world = R32(0x2D45D4);  // its level, +0x5AEC
            if (!coop::Networked()) arena_select::Again(world ? G<int8_t>(world + 0x5AEC) : 0);
            CallGuest(ctx, kQuitFailed, {});
            return;
        }
    }
    if (InFrontEnd()) game::CoopMenuTick(ctx, ui, root, page, last_title);
    if (const TitleMenu* title = FindTitleMenu(page)) {
        ReleaseTitleAudio();
        if (!again && !R32(ui + kPageLeaving) && R32(ui + kPageAsked) != 1) arena_select::Closed();
        UpdateButton(ctx, ui, *title, root);
        UpdateCredits(ctx, ui, *title, root);
        // back from a run or a co-op match: on to its page by the title menu's own button (its back asks to quit the app)
        if (!again && g_title.ready && !R32(ui + kPageLeaving) && R32(ui + kPageAsked) != 1 && InputTaken(ui)) {
            uint32_t button = 0;
            if (game::TakeCoopBack()) game::OpenTitlePage(title->page, kCoopMode), button = g_title.coop;
            else if (arena_select::TakeAgain()) button = g_title.ons, flash::Set(ctx, button, "actionSelectPage", flash::String(ctx, kOptionsPage));
            if (button) again = true, flash::Focus(ctx, button), W32(ui + kMenuInput, kInputConfirm);
        }
        ApplyQuestion(ctx, ui, *title, root);
    }
    if (confirm) UpdateConfirm(ctx, ui, root);
}

}  // namespace

namespace game {

// prompts.cpp's string lookup: CREDITS's text, 0 for any other id
uint32_t MenuText(uint32_t id) {
    // CREDITS and the front end plan's buttons (user 2026-12-09)
    static const struct { const char* binding; const char* text; } kTexts[] = {
        {kCreditsText, "CREDITS"}, {kSingleText, "SINGLEPLAYER"}, {arena_select::kTitleText, "ONSLAUGHT"}, {kCoopText, "CO-OP"}, {kCheatsText, "CHEATS"}, {kRangeText, "SHOOTING RANGE"}, {kLoadText, "LOAD MISSION"}};
    static uint32_t made[std::size(kTexts)] = {};
    for (size_t i = 0; i < std::size(kTexts); i++) {
        if (id != flash::StringId(kTexts[i].binding + 1)) continue;
        if (!made[i]) {
            std::string text = app::Ui(kTexts[i].text);
            made[i] = mem::AllocSystem(uint32_t(text.size() + 1));
            std::memcpy(HostPtr(made[i]), text.c_str(), text.size() + 1);
        }
        return made[i];
    }
    return 0;
}

}  // namespace game

// ebp the front end, after the cursor's input and before the Flash player runs the page's script
void ExitMenu(X86Context& ctx, uint8_t*) {
    X86Context saved = ctx;
    game::CheckpointButton(ctx, saved.ebp);
    ctx = saved;
    Tick(ctx, ctx.ebp);
    ctx = saved;
}

// ebp the front end, a page just loaded and its Prepare, which plays SNDOpen, not yet called
void ExitMenuSounds(X86Context& ctx, uint8_t*) {
    X86Context saved = ctx;
    const char* page = static_cast<const char*>(HostPtr(ctx.ebp + kPageName));
    uint32_t root = flash::Level(flash::kMenuLevel);
    if (root && HasPrefix(page, kConfirmPage) && InFrontEnd()) ApplyTitleSounds(ctx, root);
    ctx = saved;
}
