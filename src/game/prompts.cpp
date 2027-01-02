// Button legends on keyboard and mouse: a menu prompt's icon goes and its text leads with the key, "(ENTER) confirm".
// Texts naming the pad's buttons name the keys, a hint in play the key bound to its button. A change of device sets
// the texts on screen again. Texts naming the console name the PC, whatever the device. On a touch screen (Android) the
// hints in play name the touch control that presses the button, "HOLD USE TO SWAP", a menu prompt's icon goes as on
// the keyboard and its text leads with the touch, "(TAP) CONFIRM", and the title's "PRESS START" is a tap anywhere.
#include <strings.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

#include "app/app.h"
#include "common/mouse_keyboard.h"
#include "common/translations.h"
#include "core/log.h"
#include "game/flash.h"
#include "game/onslaught.h"
#include "xdk/hle.h"
#include "xr.h"

using namespace kernel;

namespace game {
uint32_t OptionsText(uint32_t id);  // options_menu.cpp
uint32_t MenuText(uint32_t id);     // exit_menu.cpp
uint32_t CheckpointText(uint32_t id);  // load_checkpoint.cpp
uint32_t MissionText(uint32_t id);  // checkpoints.cpp
uint32_t SaveName(uint32_t id);  // save_name.cpp
bool Translated();  // language.cpp
const char* IndonesianString(uint32_t id);  // language.cpp
}

namespace {

constexpr uint32_t kResetTexts = 0xECA90;  // every text on screen is made again from its string
// string ids
constexpr uint32_t kConfirm = 0xE0CA7C5F;  // FE_CONFIRM
constexpr uint32_t kBack = 0x64199B75;     // FE_BACK
constexpr uint32_t kSelect = 0x12309FEF;   // FE_SELECT
constexpr uint32_t kBackspace = 0x32D594BD;
constexpr uint32_t kPressStart[] = {0x2FCCE936, 0x905E4EE0, 0x661A3A37};
// a hint's "PRESS (A) :" strings, in the order the keyboard numbers the pad: A B X Y black white, the triggers,
// dpad up down left right, start, back, the thumbs
constexpr uint32_t kButtons[] = {0x53773143, 0xCA7E60F9, 0x371C9983, 0x401BA915, 0x1C8B6988, 0xD7C11E04,
                                 0xDDC13733, 0xBCBBFDF2, 0xBB8906E1, 0xCA47AFA2, 0x53DFD8F1, 0xD4A32971,
                                 0x0A88862F, 0xDC57E320, 0x8D194B52, 0xB900C989};
constexpr uint32_t kHintSize = 32;  // the game expands a hint's button into this many characters
constexpr float kIconWidth = 28.0f;  // a prompt's text starts this far right of its icon's left edge
// "hold (X) to pick up" takes its button from four glyph strings, of Y A B X
constexpr uint32_t kPickupGlyphs = 0x2AB72C;
constexpr int kPickupButtons[] = {3, 0, 1, 2};
constexpr uint32_t kKeySize = 16;
// the HUD's message box copies a string's first 127 bytes whatever its length (0x12B800): a copy of ours has that
// room at least, or the copy reads past the end of guest memory
constexpr uint32_t kStringRoom = 128;

// text in guest memory, zero padded to kStringRoom; 0 when out of memory
uint32_t GuestString(const char* text, size_t size) {
    uint32_t room = uint32_t(std::max<size_t>(size, kStringRoom));
    uint32_t at = mem::AllocSystem(room);
    if (!at) return 0;
    std::memset(HostPtr(at), 0, room);
    std::memcpy(HostPtr(at), text, size);
    return at;
}

void Replace(std::string& text, std::string_view from, std::string_view to) {
    for (size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size())
        text.replace(at, from.size(), to);
}

bool PressStart(uint32_t id) { return std::find(std::begin(kPressStart), std::end(kPressStart), id) != std::end(kPressStart); }

// the headset: a hint is the pad button's glyph (the game expands it into kButtons' "PRESS (Y) :", worded below as
// the headset's control) and its action (" to switch weapons"). The glyph stays (a hint with none didn't show, headset
// 2026-11-27); where the control does more than press (README's table) the action says the rest (user 2026-11-27:
// the tips with the right controls). Those the button says right alone (fire, fire modes, health, weapon switch) stay
struct VrHint {
    const char* action;
    const char* says;
};
constexpr VrHint kVrHints[] = {
    {" to reload your weapon", " to drop the magazine, then LEFT GRIP at your chest for a fresh one"},
    {" to throw grenade", " for a grenade, let go as you throw"},
    {" to aim", " to aim: point the gun, LEFT GRIP on its fore-end for both hands"},
    {" to crouch", " to crouch, or crouch down for real"},
    {" to aim sniper rifle", " to aim: bring the scope up to your eye"},
    {" to use suppressor", " to use suppressor: LEFT GRIP at the end of the barrel"},
};

// the action's text after its button: the font's private glyph for the pad's button (U+F0xx, the game expands it into
// the button's "PRESS (..) :" string) and the line breaks before it skipped
std::string VrHintText(const std::string& text) {
    size_t at = 0;
    while (at < text.size() && (text[at] == 10 || text[at] == 13)) at++;  // line breaks
    if (text.size() >= at + 3 && uint8_t(text[at]) == 0xEF && (uint8_t(text[at + 1]) & 0xFC) == 0x80) at += 3;
    for (const VrHint& h : kVrHints)
        if (strcasecmp(text.c_str() + at, h.action) == 0) return text.substr(0, at) + h.says;
    return {};
}

// the pad's buttons as the headset's controls do them (README's table; xr.cpp ApplyPad, vr_body.cpp VrControls), for
// a hint's button the game expands (kButtons' order); null: the game's own. At most kHintSize - 1 characters
constexpr const char* kVrButtons[] = {
    "PRESS A :", "SWING A CONTROLLER :", "PRESS RIGHT GRIP :", "PRESS Y :",
    "PRESS RIGHT GRIP :", "PRESS LEFT GRIP :",
    "GRIP AT YOUR WAIST, THROW :",  // LT, the game's grenade: the grenade at the waist (vr_grenade.cpp)
    "PRESS RIGHT TRIGGER :",
    "RIGHT STICK UP :", "RIGHT STICK DOWN :", nullptr,
    "GRIP BEHIND RIGHT SHOULDER :",  // the d-pad's right, the weapon switch
    "PRESS MENU :", nullptr, "CLICK LEFT STICK :", "CLICK RIGHT STICK :"};
static_assert(std::size(kVrButtons) == std::size(kButtons));

// a string as this PC words it, on the keyboard with its keys, on the touch screen with its touches; empty when it
// stays. In the menus a drag moves the focus, a tap confirms, the touch controls' back button (an arrow) backs out.
std::string Wording(uint32_t id, const std::string& pad, bool keyboard, bool touch) {
    std::string text = pad;
    Replace(text, "XBOX CONSOLE", "PC");
    Replace(text, "XBOX HARD DISK", "HARD DISK");
    Replace(text, "XBOX", "PC");
    Replace(text, "Xbox", "PC");
    if (xr::Active()) {
        // the headset: the controllers' own wording (the game's), no touch hints; the title's prompt names A (user)
        if (PressStart(id)) {
            Replace(text, "START", "A");
            Replace(text, "Start", "A");
            Replace(text, "start", "A");
        }
        if (std::string says = VrHintText(text); !says.empty()) text = says;
        // the menus (user 2026-11-27): no coloured pad icons (MenuPrompts hides them), the prompt leads with the
        // controller's own buttons, plain: the laser's right trigger or A confirms, B backs out (the select prompt's
        // arrows are its text, kept)
        if (id == kConfirm) text = "(RT/A) " + text;
        else if (id == kBack || id == kBackspace) text = "(B) " + text;
        else {
            // the font's coloured A and B glyphs in a text ("press ² to save"): their letters
            Replace(text, "²", "A");
            Replace(text, "¹", "B");
        }
        // "hold (X) to swap" too: the grip's press swaps (as the pickup's)
        if (text.find("TO SWAP") != std::string::npos || text.find("to swap") != std::string::npos) {
            Replace(text, "HOLD", "PRESS");
            Replace(text, "hold", "press");
        }
        // the pickup's hint (user: "Press right grip to pick up <the weapon>"): its button glyph is the right grip
        // (MenuPrompts), its "hold" a press (the grip held is the game's held X)
        if (text.find("PICK UP") != std::string::npos || text.find("pick up") != std::string::npos ||
            text.find("Pick up") != std::string::npos) {
            Replace(text, "HOLD", "PRESS");
            Replace(text, "Hold", "Press");
            Replace(text, "hold", "press");
            static int logged = 0;
            if (logged++ < 4) LOGR("prompts: the pickup hint %08X \"%s\" -> \"%s\"", id, pad.c_str(), text.c_str());
        }
        return text == pad ? std::string() : text;
    }
    if (touch && !keyboard) {
        if (id == kSelect) text = "(DRAG) " + text;
        else if (id == kConfirm) text = "(TAP) " + text;
        else if (id == kBack || id == kBackspace) text = "(<) " + text;
        else if (PressStart(id)) {
            Replace(text, "START", "ANYWHERE");
            Replace(text, "Start", "anywhere");
            Replace(text, "start", "anywhere");
        }
        return text == pad ? std::string() : text;
    }
    if (!keyboard) return text == pad ? std::string() : text;
    if (id == kConfirm) text = "(ENTER) " + text;
    else if (id == kBack || id == kBackspace) text = "(ESC) " + text;
    else if (PressStart(id)) {
        Replace(text, "start", "enter");
        Replace(text, "START", "ENTER");
    } else {
        // the font's A and B button glyphs
        Replace(text, "\xC2\xB2", "ENTER");
        Replace(text, "\xC2\xB9", "ESC");
    }
    return text == pad ? std::string() : text;
}

std::mutex g_lock;
// string id, and in bit 0 the keyboard, in bit 1 the touch controls, to its wording in guest memory, 0 for none
std::unordered_map<uint64_t, uint32_t> g_wordings;

// a prompt is a clip of a "Button" icon and a "Text": on the keyboard the icon goes and the text takes its place
void Prompts(uint32_t clip, bool keyboard, int depth) {
    int left = 4096;
    for (uint32_t child = flash::FirstChild(clip); child && left; child = R32(child + flash::kClipNext), left--) {
        uint32_t icon = 0;
        uint32_t text = 0;
        for (uint32_t part = flash::FirstChild(child); part && left; part = R32(part + flash::kClipNext), left--) {
            if (!flash::IsClip(part)) continue;
            if (strcasecmp(flash::Name(part), "Button") == 0) icon = part;
            if (strcasecmp(flash::Name(part), "Text") == 0) text = part;
        }
        if (!icon || !text) {
            if (depth < 8) Prompts(child, keyboard, depth + 1);
            continue;
        }
        bool shown = R32(icon + flash::kClipFlags) & flash::kClipShown;
        if (shown != keyboard) continue;
        W32(icon + flash::kClipFlags, R32(icon + flash::kClipFlags) ^ flash::kClipShown);
        G<float>(text + flash::kClipX) += keyboard ? -kIconWidth : kIconWidth;
        W32(text + flash::kClipFlags, R32(text + flash::kClipFlags) | flash::kClipPlaced);
    }
}

}  // namespace

// thiscall(id): the string of that id, UTF-8
X86_EXTERN_FUNC(__imp__sub_001F3A80);
X86_FUNC(sub_001F3A80) {
    uint32_t id = R32(ctx.esp + 4);
    __imp__sub_001F3A80(ctx, base);
    // onslaught's caption: its name for "4 days earlier", a night time, "survive" for the first objective
    if (uint32_t text = onslaught::Text(id, ctx.eax)) {
        ctx.eax = text;
        return;
    }
    if (uint32_t text = game::OptionsText(id)) {
        ctx.eax = text;
        return;
    }
    if (uint32_t text = game::MenuText(id)) {
        ctx.eax = text;
        return;
    }
    if (uint32_t text = game::CheckpointText(id)) {
        ctx.eax = text;
        return;
    }
    if (uint32_t text = game::MissionText(id)) {
        ctx.eax = text;
        return;
    }
    // the save's name, in no language's words
    if (uint32_t name = game::SaveName(id)) {
        ctx.eax = name;
        return;
    }
    if (!ctx.eax) return;
    bool keyboard = input::KeyboardActive();
    bool touch = !keyboard && input::TouchActive();
    std::lock_guard lock(g_lock);
    // Indonesian: the US string swapped for its translation in guest memory, copied once, before the wording below
    if (const char* ind = game::IndonesianString(id)) {
        static std::unordered_map<uint32_t, uint32_t> copies;
        auto [copy, made] = copies.try_emplace(id, 0);
        if (made) copy->second = GuestString(ind, std::strlen(ind) + 1);
        if (copy->second) ctx.eax = copy->second;
    }
    auto [it, fresh] = g_wordings.try_emplace(uint64_t(id) << 2 | uint64_t(touch) << 1 | keyboard, 0);
    const uint32_t* button = std::find(std::begin(kButtons), std::end(kButtons), id);
    if (xr::Active() && button != std::end(kButtons)) {
        // the headset: the controls' names, not the touch screen's (it counts as touched there)
        const char* vr = kVrButtons[button - kButtons];
        if (!vr || (!it->second && !(it->second = GuestString("", 1)))) return;
        std::snprintf(static_cast<char*>(HostPtr(it->second)), kHintSize, "%s", vr);
    } else if ((keyboard || touch) && button != std::end(kButtons)) {
        // follows the bindings and the layout: worded at every ask
        int b = int(button - kButtons);
        static const bool dev_log = std::filesystem::exists(app::ExeDir() / "dev_strlog");
        if (dev_log) LOGR("dev_strlog: button %d from %08X", b, R32(ctx.esp));
        std::string key = keyboard ? input::ButtonKey(b) : input::TouchName(b);
        if (key.empty() || (!it->second && !(it->second = GuestString("", 1)))) return;
        std::string press = game::Translated() ? app::Ui("PRESS") : "PRESS";
        std::snprintf(static_cast<char*>(HostPtr(it->second)), kHintSize, "%s %s :", press.c_str(), key.c_str());
    } else if (fresh) {
        // dev_strlog: every string as first asked for (which button's "PRESS (..) :" goes before which action)
        static const bool dev_log = std::filesystem::exists(app::ExeDir() / "dev_strlog");
        if (dev_log) LOGR("dev_strlog: %08X \"%s\" from %08X", id, ReadCString(ctx.eax, 200).c_str(), R32(ctx.esp));
        std::string text = Wording(id, ReadCString(ctx.eax, 1024), keyboard, touch);
        if (!text.empty()) it->second = GuestString(text.c_str(), text.size() + 1);
    }
    if (it->second) ctx.eax = it->second;
}

// onslaught's end page (MissionFailed): its greyed "Continue" has the run's numbers, midway between the title (y -160) and
// RESTART (-63.8), smaller: at its own place (-88.8) the bar on RESTART ran into it
void EndLine() {
    if (!onslaught::EndPage()) return;
    for (uint32_t main = flash::FirstChild(flash::Level(flash::kMenuLevel)); main; main = R32(main + flash::kClipNext)) {
        if (!flash::IsClip(main) || !R32(main + flash::kClipName) || strcasecmp(flash::Name(main), "Main") != 0) continue;
        for (uint32_t c = flash::FirstChild(main); c; c = R32(c + flash::kClipNext)) {
            if (!flash::IsClip(c) || !R32(c + flash::kClipName) || strcasecmp(flash::Name(c), "Continue") != 0) continue;
            // (its two looks inside it, not itself: one placed no longer fades in with the page)
            for (uint32_t k = flash::FirstChild(c); k; k = R32(k + flash::kClipNext)) {
                G<float>(k + flash::kClipY) = -23.0f;
                G<float>(k + flash::kClipScaleX) = G<float>(k + flash::kClipScaleY) = 0.78f;
                W32(k + flash::kClipFlags, R32(k + flash::kClipFlags) | flash::kClipPlaced);
            }
        }
    }
}

// the front end's tick, before the Flash player runs
void MenuPrompts(X86Context& ctx, uint8_t*) {
    static int was = -1;
    bool keyboard = input::KeyboardActive();
    bool touch = !keyboard && input::TouchActive();
    int device = keyboard ? 1 : touch ? 2 : 0;
    if (device != was) {
        if (was >= 0 && R32(flash::kPlayerReady) == 1 && R32(flash::kPlayer)) {
            X86Context saved = ctx;
            CallGuest(ctx, kResetTexts, {});
            ctx = saved;
        }
        was = device;
    }
    // the pad's icons go on the touch screen too, its texts say the touch; and in the headset (its texts say the
    // controller's buttons, plain: user 2026-11-27)
    Prompts(flash::Level(flash::kMenuLevel), keyboard || touch || xr::Active(), 0);
    EndLine();
    static uint32_t glyphs[4];
    static uint32_t keys;
    if (!keys && (keys = mem::AllocSystem(4 * kKeySize)))
        for (uint32_t i = 0; i < 4; i++) glyphs[i] = R32(kPickupGlyphs + i * 4);
    for (uint32_t i = 0; keys && i < 4; i++) {
        std::string key = keyboard ? input::ButtonKey(kPickupButtons[i])
                          : touch  ? input::TouchName(kPickupButtons[i])
                          : xr::Active() && kPickupButtons[i] == 2 ? std::string("RIGHT GRIP")  // (X: the right grip)
                          : xr::Active() && kPickupButtons[i] == 0 ? std::string("A")  // (plain, not the coloured glyph)
                          : xr::Active() && kPickupButtons[i] == 1 ? std::string("B")
                                   : std::string();
        std::snprintf(static_cast<char*>(HostPtr(keys + i * kKeySize)), kKeySize, "%s", key.c_str());
        W32(kPickupGlyphs + i * 4, key.empty() ? glyphs[i] : keys + i * kKeySize);
    }
}
