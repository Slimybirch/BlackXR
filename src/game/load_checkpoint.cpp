// LOAD CHECKPOINT on the pause menu, under the restart button once the mission has a checkpoint. It asks on the page
// restart asks on, then the mission starts again from the checkpoint as it does after a death.
// From black-xberecomp by TGP482 (MIT, src/game/load_checkpoint.cpp, 2026-12-28), the functions wrapped where theirs has
// hooks inside them (checkpoints.cpp).
#include <cstring>
#include <iterator>

#include "common/translations.h"
#include "core/log.h"
#include "game/checkpoints.h"
#include "game/flash.h"
#include "game/layout.h"
#include "xdk/hle.h"

using namespace kernel;
using namespace layout;
using flash::Member;

namespace {

// string ids
constexpr char kButtonBinding[] = "$RC_CHECKPOINT";  // our own
constexpr uint32_t kRestartTitle = 0xA51DED91;       // FE_RESTART
constexpr uint32_t kRestartWarning = 0x1C86549F;     // FE_RESTARTWARNING

constexpr char kPage[] = "PauseMenu";
constexpr char kButtonName[] = "LoadCheckpoint";
constexpr int kButtonDepth = 100;
constexpr float kPitch = 25.0f;  // between the stock buttons
constexpr const char* kBelow[] = {"Options", "Quit", "SelectPrompt", "ConfirmPrompt", "BackPrompt"};

// where a clip was put, to tell when the timeline has moved it again
struct Moved {
    uint32_t clip = 0;
    float y = 0;
};
Moved g_moved[std::size(kBelow)];
bool g_asked = false;    // the restart asked for is ours
bool g_put_back = false;  // in RestartLevel for ours: what it forgets goes back
uint32_t g_unit = 0, g_allow = 0;

bool OnPage(uint32_t ui) {
    if (!ui || R32(flash::kPlayerReady) != 1 || !R32(flash::kPlayer) || R32(ui + kPageReady) != kPageRunning) return false;
    return std::strcmp(static_cast<const char*>(HostPtr(ui + kPageName)), kPage) == 0;
}
bool Shows() { return G<uint8_t>(kHasCheckpoint) && !game::CheckpointsOff(); }

// a copy of the restart button, between it and options in the ring
bool AddButton(X86Context& ctx, uint32_t root, uint32_t holder) {
    uint32_t restart = Member(ctx, root, "restartButton");
    uint32_t options = Member(ctx, root, "optionsButton");
    uint32_t ask = Member(ctx, restart, "actionSelectFunction");
    if (!options || !ask) return false;
    uint32_t button = flash::Copy(ctx, holder, "_level4.Main.Restart", kButtonName, kButtonDepth);
    uint32_t field = flash::FindField(button, nullptr);
    if (!field || !flash::Set(ctx, field, "variable", flash::String(ctx, kButtonBinding))) return false;
    CallGuest(ctx, flash::kRunActions, {R32(flash::kPlayer)});
    if (!flash::Button(ctx, button, restart) || !flash::Set(ctx, button, "actionSelectFunction", ask)) return false;
    flash::Link(ctx, restart, button);
    flash::Link(ctx, button, options);
    LOGR("menus: LOAD CHECKPOINT on the pause menu (unit %u)", R32(kCheckpointUnit));
    return true;
}

void Tick(X86Context& ctx, uint32_t ui) {
    uint32_t root = flash::Level(flash::kMenuLevel);
    uint32_t holder = Member(ctx, root, "Main");
    if (!flash::IsClip(Member(ctx, holder, "Restart"))) return;
    if (R32(ui + kPageLeaving) || R32(ui + kPageAsked) == 1) return;
    uint32_t button = Member(ctx, holder, kButtonName);
    if (!button) {
        static bool told = false;
        if (!AddButton(ctx, root, holder) && !told) told = true, LOGE("menus: no LOAD CHECKPOINT on the pause menu");
        return;
    }
    if (!InputTaken(ui) || R32(ui + kMenuInput) != kInputConfirm) return;
    g_asked = Member(ctx, Member(ctx, root, "MyMenu"), "mFocusButton") == button;
}

void MoveDown(uint32_t clip, Moved& moved) {
    if (!clip) return;
    float& y = G<float>(clip + flash::kClipY);
    if (moved.clip == clip && moved.y == y) return;
    y += kPitch;
    moved = {clip, y};
}

// the button keeps its place under restart as the page slides, what was there goes down a row
void MoveRows(X86Context& ctx) {
    uint32_t holder = Member(ctx, flash::Level(flash::kMenuLevel), "Main");
    uint32_t button = Member(ctx, holder, kButtonName);
    uint32_t restart = Member(ctx, holder, "Restart");
    if (!button || !restart) return;
    G<float>(button + flash::kClipX) = G<float>(restart + flash::kClipX);
    G<float>(button + flash::kClipY) = G<float>(restart + flash::kClipY) + kPitch;
    std::memcpy(HostPtr(button + flash::kClipColours), HostPtr(restart + flash::kClipColours), flash::kColoursSize);
    for (size_t i = 0; i < std::size(kBelow); i++) MoveDown(Member(ctx, holder, kBelow[i]), g_moved[i]);
}

}  // namespace

// the front end's tick, the Flash player's in it: the timeline has just put the stock clips in their places
X86_EXTERN_FUNC(__imp__sub_00124330);
X86_FUNC(sub_00124330) {
    __imp__sub_00124330(ctx, base);
    if (!Shows() || !OnPage(R32(kUi))) return;
    X86Context saved = ctx;
    MoveRows(ctx);
    ctx = saved;
}

// RestartLevel, asked by the pause menu: it forgets the checkpoint, then starts the mission again (0x20DBC0)
X86_EXTERN_FUNC(__imp__sub_00124250);
X86_FUNC(sub_00124250) {
    g_put_back = g_asked && Shows();
    g_asked = false;
    if (g_put_back) g_unit = R32(kCheckpointUnit), g_allow = R32(kAllowContinue);
    else game::MissionRestarted();
    LOGR("menus: the mission again from %s", g_put_back ? "its checkpoint" : "its start");
    __imp__sub_00124250(ctx, base);
    g_put_back = false;
}
X86_EXTERN_FUNC(__imp__sub_0020DBC0);
X86_FUNC(sub_0020DBC0) {
    if (g_put_back) {
        g_put_back = false;
        G<uint8_t>(R32(kGame) + kGameUnit) = uint8_t(g_unit);
        G<uint8_t>(kHasCheckpoint) = 1;
        W32(kCheckpointUnit, g_unit);
        W32(kAllowContinue, g_allow);
    }
    __imp__sub_0020DBC0(ctx, base);
}

namespace game {

void CheckpointButton(X86Context& ctx, uint32_t ui) {
    if (Shows() && OnPage(ui)) Tick(ctx, ui);
}

// the button's text, and restart's question while it is ours
uint32_t CheckpointText(uint32_t id) {
    static const uint32_t button = flash::StringId(kButtonBinding + 1);
    const char* text = nullptr;
    if (id == button || (g_asked && id == kRestartTitle)) text = "load checkpoint";
    if (g_asked && id == kRestartWarning)
        text = "Progress since the last checkpoint will be lost!  are you sure you want to load it?";
    return text ? flash::Text(app::Ui(text, false).c_str()) : 0;
}

}  // namespace game
