// the cheats panel, on the touch controls' gear button or F10
#include <array>
#include <filesystem>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <map>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>

#include "core/log.h"
#include "app/app.h"
#include "audio/output.h"
#include "common/keys.h"
#include "common/menu.h"
#include "common/mouse_keyboard.h"
#include "common/options.h"
#include "common/translations.h"
#include "d3d/stereo.h"
#include "game/onslaught.h"
#include "game/coop_voice.h"
#include "game/weapons.h"
#include "xr.h"

// native/gyro.cpp: aiming by turning the phone
namespace gyro {
uint32_t CurrentMode();
const char* ModeName();
void SetMode(uint32_t mode);
float Sensitivity();
void SetSensitivity(float s);
bool InvertX();
bool InvertY();
void SetInvert(bool x, bool y);
}  // namespace gyro
namespace game {
void VrTotestUi();  // src/game/vr_totest.cpp: the test checklist's card
void VrCalibrateHeight();     // src/game/vr_body.cpp: the head's height now is standing
float VrStandingHeight();     // src/game/vr_body.cpp: 1 once the standing height's calibrated, else 0
}  // namespace game

// native/touch.cpp: the touch controls' layout
namespace touch {
const char* LayoutName();
void StepLayout(int step);
uint32_t ControlsOpacity();
void StepOpacity(int step);
uint32_t ControlsSize();
void StepSize(int step);
void EditLayout();
const char* SkinName();
void StepSkin(int step);
const char* StickModeName();
void StepStickMode(int step);
}  // namespace touch

// native/dynamic_resolution.cpp: the render resolution in use, percent of the screen's
namespace dynres {
uint32_t Percent(); bool OnBattery();
}  // namespace dynres

// native/update.cpp: the activity asks GitHub for a newer release and says what it found
namespace host {
void CheckForUpdates();
bool StartupCheck();  // whether each launch asks GitHub
void SetStartupCheck(bool on);
}  // namespace host

namespace game {
void VrCoopTab(float em);  // vr_coop.cpp: the panel's CO-OP tab (phase 9)
void VrCoopBelowPanel(float em);  // vr_coop.cpp: under the title menu's CO-OP page
bool VrCoopBelow();               // vr_body.cpp: that page is up
// vr_coop.cpp: the title menu's CO-OP page, a row's value (row: kCoopStatus on), acted on when step isn't 0
void CoopRow(int row, int step, bool confirm, char (&text)[64]);
bool CoopOnslaught();  // its MODE is ONSLAUGHT
bool VrSilencerGive();     // vr_silencer.cpp: a silencer laid on the ground ahead (the test button)
int VrSilencerWhere();     // 0 none, 1 on the ground, 2 in the inventory
}

namespace app {
std::string UpdateNotice();  // native/ui.cpp: an update's notice for the panel (a Quest), "" none
}  // namespace app
namespace host {  // native/update.cpp: pcvr's update from the headset
bool CanUpdateHere();
void StartUpdate();
int UpdateState(std::string& what);  // -1 none, 0..100, 101 done, -2 failed
bool UpdateOffer(std::string& tag, std::vector<std::string>& changes);  // pcvr: a newer release to offer now
void DismissUpdate();  // LATER: not asked again this run
bool Updating();  // an update under way (its progress shown)
}  // namespace host
namespace app {


Settings DefaultSettings();  // native/main.cpp: a phone's first run, unlimited frame rate and vsync off

namespace {

std::atomic<bool> g_open{false};

// the cover art's brass on black
constexpr ImVec4 kPanelBg{0.035f, 0.03f, 0.025f, 0.94f};
constexpr ImVec4 kBorder{0.72f, 0.58f, 0.30f, 0.85f};
constexpr ImVec4 kText{0.90f, 0.88f, 0.84f, 1.0f};
constexpr ImVec4 kHighlight{0.30f, 0.23f, 0.10f, 1.0f};
constexpr ImVec4 kHeading{0.86f, 0.69f, 0.34f, 1.0f};
constexpr ImVec4 kDim{0.62f, 0.58f, 0.50f, 1.0f};
constexpr ImVec4 kTab{0.12f, 0.10f, 0.07f, 1.0f};
constexpr ImVec4 kTabHovered{0.20f, 0.16f, 0.09f, 1.0f};
constexpr ImVec4 kButton{0.17f, 0.14f, 0.08f, 1.0f};
// lighter than the highlight, so it shows on a selected row
constexpr ImVec4 kButtonHovered{0.40f, 0.31f, 0.14f, 1.0f};
constexpr ImVec4 kLine{0.86f, 0.69f, 0.34f, 0.35f};
constexpr std::pair<ImGuiCol, ImVec4> kPanelColors[] = {
    {ImGuiCol_WindowBg, kPanelBg}, {ImGuiCol_Border, kBorder}, {ImGuiCol_Text, kText},
    {ImGuiCol_Header, kHighlight}, {ImGuiCol_HeaderHovered, kHighlight}, {ImGuiCol_HeaderActive, kHighlight},
    {ImGuiCol_Button, kButton}, {ImGuiCol_ButtonHovered, kButtonHovered}, {ImGuiCol_ButtonActive, kButtonHovered},
    {ImGuiCol_FrameBg, kTab}, {ImGuiCol_FrameBgHovered, kTabHovered}, {ImGuiCol_FrameBgActive, kHighlight},
    {ImGuiCol_ScrollbarGrab, kHighlight}, {ImGuiCol_ScrollbarGrabHovered, kButtonHovered},
    {ImGuiCol_ScrollbarGrabActive, kHeading}, {ImGuiCol_Separator, kLine}, {ImGuiCol_NavHighlight, kHeading},
};

constexpr uint32_t kAnisoValues[] = {0, 2, 4, 8, 16};
const char* const kAnisoNames[] = {"GAME DEFAULT", "2x", "4x", "8x", "16x"};
constexpr uint32_t kDistances[] = {1, 2, 4, 8};
const char* const kDistanceNames[] = {"GAME DEFAULT", "2x", "4x", "8x"};
constexpr uint32_t kAntiAliasings[] = {0, 1, 3, 4, 2};
const char* const kAntiAliasingNames[] = {"OFF", "FXAA", "MSAA 2X", "MSAA 4X", "SSAA 2X"};
constexpr uint32_t kPlainAntiAliasings[] = {0, 1, 2};  // (a quest without MSAA: stereo::MsaaHere)
const char* const kPlainAntiAliasingNames[] = {"OFF", "FXAA", "SSAA 2X"};
constexpr uint32_t kFmvScales[] = {0, 1};
const char* const kFmvScaleNames[] = {"FILL", "4:3"};
constexpr uint32_t kScreenFilters[] = {0, 1, 2, 3, 4, 5, 6, 7, 8};
const char* const kScreenFilterNames[] = {"OFF",  "CRT LIGHT", "CRT STRONG",   "SHARPEN", "VIBRANT",
                                          "NOIR", "SEPIA",     "NIGHT VISION", "VHS"};
constexpr uint32_t kAudioOutputs[] = {audio::kOutputAuto, audio::kOutputMono, audio::kOutputStereo,
                                      audio::kOutputSurround};
const char* const kAudioOutputNames[] = {"AUTOMATIC", "MONO", "2.0 STEREO", "5.1 SURROUND"};
const char* const kLanguageNames[] = {"ENGLISH", "FRENCH", "GERMAN", "ITALIAN", "SPANISH",
                                      "INDONESIAN"};  // as game::kLanguages
constexpr uint32_t kFpsCaps[] = {30, 60, 75, 90, 120, 144, 165, 240, 360, kFpsCapRefresh, 0};

int StepIndex(int index, int step, int count) {
    if (count <= 0) return 0;
    index = (index + step) % count;
    return index < 0 ? index + count : index;
}

int NearestIndex(const uint32_t* values, int count, uint32_t value) {
    int best = 0;
    uint32_t best_d = UINT32_MAX;
    for (int i = 0; i < count; i++) {
        uint32_t d = values[i] > value ? values[i] - value : value - values[i];
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

// index nearest value, stepped first
template <size_t N>
int StepTable(const uint32_t (&values)[N], uint32_t& value, int step) {
    int i = NearestIndex(values, int(N), value);
    if (step) {
        i = StepIndex(i, step, int(N));
        value = values[i];
    }
    return i;
}

// value clamped to lo to hi, stepped by inc through the values StepIndex wraps over
int StepRange(int value, int lo, int hi, int inc, int step) {
    int count = (hi - lo) / inc + 1;
    return lo + inc * StepIndex((std::clamp(value, lo, hi) - lo) / inc, step, count);
}

void Section(const char* title) {
    float em = ImGui::GetFontSize();
    ImGui::Dummy(ImVec2(0, em * 0.5f));
    ImGui::PushStyleColor(ImGuiCol_Text, kHeading);
    ImGui::TextUnformatted(Ui(title).c_str());
    ImGui::PopStyleColor();
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, em * 0.2f));
}

constexpr float kValueEms = 12.0f;  // the value column's width

// a row's place and size: the label left, the value block (an arrow each side of the value) right
struct RowBox {
    float em;
    float row_w;
    float row_h;
    float value_w;
    float block_w;
    float row_x;
    float row_y;
};

RowBox MeasureRow() {
    const ImGuiStyle& style = ImGui::GetStyle();
    RowBox box;
    box.em = ImGui::GetFontSize();
    box.row_w = ImGui::GetContentRegionAvail().x;
    box.row_h = ImGui::GetFrameHeight();
    box.value_w = box.em * kValueEms;
    box.block_w = box.row_h * 2 + box.value_w + style.ItemSpacing.x * 2;
    box.row_x = ImGui::GetCursorPosX();
    box.row_y = ImGui::GetCursorPosY();
    return box;
}

void RowLabel(const RowBox& box, const char* label) {
    ImGui::SetCursorPos(ImVec2(box.row_x + ImGui::GetStyle().ItemInnerSpacing.x, box.row_y));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(Ui(label).c_str());
}

// the cursor back to the row's start, then past the whole row
void EndRow(const RowBox& box) {
    ImGui::SetCursorPos(ImVec2(box.row_x, box.row_y));
    ImGui::Dummy(ImVec2(box.row_w, box.row_h));
}

void FillItem() {
    ImGui::GetWindowDrawList()->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                              ImGui::GetColorU32(ImGuiCol_Header));
}

// label left, arrows and value right, the row is the only nav stop
int OptionRow(const char* label, const char* value) {
    const ImGuiStyle& style = ImGui::GetStyle();
    RowBox box = MeasureRow();
    ImGui::PushID(label);
    int step = 0;
    ImGui::Selectable("##row", false, ImGuiSelectableFlags_AllowOverlap, ImVec2(box.row_w, box.row_h));
    if (ImGui::IsItemFocused()) {
        FillItem();
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft)) step = -1;
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight)) step = 1;
    }
    RowLabel(box, label);
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav | ImGuiItemFlags_ButtonRepeat, true);  // held arrows keep stepping
    float block_x = box.row_x + box.row_w - box.block_w;
    ImGui::SetCursorPos(ImVec2(block_x, box.row_y));
    if (ImGui::ArrowButton("##dec", ImGuiDir_Left)) step = -1;
    float value_x = block_x + box.row_h + style.ItemSpacing.x;
    float pad = (box.value_w - ImGui::CalcTextSize(value).x) * 0.5f;
    ImGui::SetCursorPos(ImVec2(value_x + std::max(pad, 0.0f), box.row_y));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(value);
    ImGui::SetCursorPos(ImVec2(value_x + box.value_w + style.ItemSpacing.x, box.row_y));
    if (ImGui::ArrowButton("##inc", ImGuiDir_Right)) step = 1;
    ImGui::PopItemFlag();
    ImGui::PopID();
    EndRow(box);
    return step;
}

const char* OnOff(bool on) { return on ? "ON" : "OFF"; }

void Flip(bool& on, int step) {
    if (step) on = !on;
}

// applies and saves
void Changed() {
    audio::SetOutputMode(game::Opt().audio_output);
    Save();
}

enum RowId { kRenderResolution, kMaxFps, kVsync, kFpsCounter, kAniso, kReloadBlur, kSkipIntros, kSensitivity,
             kInvertMouse, kWalkSpeed, kFov, kViewmodelFov, kHoldAim, kDrawDistance, kAudioOutput, kLanguage,
             kFmvScale, kGyro, kGyroSensitivity, kTouchLayout, kTouchOpacity, kTouchSize, kTouchEdit,
             kInfiniteAmmo, kRapidFire, kNoRecoil, kGameSpeed, kGodMode, kOneHitKill, kInfiniteGrenades,
             kCheckUpdates, kTouchSensitivity, kLeftDeadzone, kRightDeadzone, kLeftSensitivity, kRightSensitivity,
             kScreenFilter, kGyroInvertX, kGyroInvertY, kUnlockLevels, kUnlockBlackOps, kTouchSkin, kCredit, kBloom,
             kFog, kAntiAliasing, kHdr, kEsp, kAimbot, kTouchStick, kDynamicRes, kDynamicTarget, kDynamicMin,
             kDynamicMax, kDynamicHold, kAutoUpdate, kVrTurn, kVrGrip, kVrReload, kVrTotest, kVrGunstock, kVrGunAngle,
             kVrStockHeight, kVrTurnSpeed, kVrViewHeight, kVrHdTextures, kVrVignette, kVrSeated,
             kVrCalibrate, kVrRefresh, kVrDumpTextures, kVrReticle, kVrWristHud, kVrWallPull, kVrSetup, kVrGiveSilencer, kVrArms, kVrDynamicRes, kVrShake, kVrSteady, kVrRagdoll, kVrAkMirror, kVrElbows, kVrMic, kVrVoiceVolume, kVrPause, kVrLighting, kVrSharpening, kMenuVideos, kIntroFilm,
             // the title menu's CO-OP page (vr_coop.cpp CoopRow)
             kCoopStatus, kCoopName, kCoopKey, kCoopHost, kCoopShare, kCoopAddress, kCoopPaste, kCoopConnect,
             kCoopFind, kCoopPort, kCoopMission, kCoopStart, kCoopMode, kModeStandard, kModeOnslaught,
             kOnsDifficulty, kOnsBest, kOnsGo, kOnsSpare, kCoopConnection, kOnsSpare2, kOnsAi, kOnsStart, kOnsWaves, kCoopWaves };

using rows::Kind;
using rows::Row;

// the recomp's settings in pages of their own, grouped within; the game's options menu shows the headings too
constexpr Row kGraphicsRows[] = {
    {Kind::Heading, -1, "DISPLAY"},
    {Kind::Value, kRenderResolution, "RENDER RESOLUTION"},
    {Kind::Value, kFov, "FIELD OF VIEW"},
    {Kind::Value, kViewmodelFov, "VIEWMODEL FIELD OF VIEW"},
    {Kind::Value, kFmvScale, "FMV SCALE"},
    {Kind::Value, kScreenFilter, "SCREEN FILTER"},
    {Kind::Heading, -1, "PERFORMANCE"},
    {Kind::Value, kVsync, "VERTICAL SYNC"},
    {Kind::Value, kMaxFps, "MAX FRAME RATE"},
    {Kind::Value, kFpsCounter, "FPS COUNTER"},
    {Kind::Value, kDynamicRes, "DYNAMIC RESOLUTION"},
    {Kind::Value, kDynamicTarget, "TARGET FRAME RATE"},
    {Kind::Value, kDynamicMin, "MIN RESOLUTION"},
    {Kind::Value, kDynamicMax, "MAX RESOLUTION"},
    {Kind::Value, kDynamicHold, "HOLD BEFORE RAISING"},
    {Kind::Heading, -1, "QUALITY"},
    {Kind::Value, kAniso, "ANISOTROPIC FILTERING"},
    {Kind::Value, kDrawDistance, "DRAW DISTANCE"},
    {Kind::Value, kReloadBlur, "RELOAD BLUR"},
    {Kind::Value, kBloom, "BLOOM"},
    {Kind::Value, kFog, "FOG"},
    {Kind::Value, kAntiAliasing, "ANTI-ALIASING"},
    {Kind::Value, kHdr, "HDR"},
};

constexpr Row kTouchRows[] = {
    {Kind::Heading, -1, "TOUCH"},
    {Kind::Value, kTouchSensitivity, "TOUCH SENSITIVITY"},
    {Kind::Value, kTouchLayout, "CONTROLS LAYOUT"},
    {Kind::Value, kTouchOpacity, "CONTROLS OPACITY"},
    {Kind::Value, kTouchSize, "CONTROLS SIZE"},
    {Kind::Value, kTouchSkin, "BUTTON STYLE"},
    {Kind::Value, kTouchStick, "ANALOG STICK"},
    {Kind::Value, kTouchEdit, "EDIT CONTROLS POSITION"},
    {Kind::Heading, -1, "MOTION CONTROLS"},
    {Kind::Value, kGyro, "GYROSCOPE"},
    {Kind::Value, kGyroSensitivity, "GYRO SENSITIVITY"},
    {Kind::Value, kGyroInvertX, "GYRO INVERT X"},
    {Kind::Value, kGyroInvertY, "GYRO INVERT Y"},
};

// on the game's control setup page, under its own rows
constexpr Row kControllerRows[] = {
    {Kind::Value, kLeftDeadzone, "LEFT STICK DEADZONE"},
    {Kind::Value, kRightDeadzone, "RIGHT STICK DEADZONE"},
    {Kind::Value, kLeftSensitivity, "LEFT STICK SENSITIVITY"},
    {Kind::Value, kRightSensitivity, "RIGHT STICK SENSITIVITY"},
};

// LANGUAGE always shows: Indonesian is there whatever the disc
constexpr Row kGeneralRows[] = {
    {Kind::Value, kLanguage, "LANGUAGE"},
    {Kind::Value, kSkipIntros, "SKIP INTROS"},
    {Kind::Value, kIntroFilm, "INTRO FILM EVERY TIME"},  // (else a player's first run only)
    {Kind::Value, kAudioOutput, "AUDIO OUTPUT"},
    {Kind::Heading, -1, "UPDATES"},
    {Kind::Value, kCheckUpdates, "CHECK FOR UPDATES"},
    {Kind::Value, kAutoUpdate, "STARTUP UPDATE CHECK"},
};


// the VR settings as pages of the game's own options in the headset (user 2026-12-09: the side panel keeps only the
// cheats; options_menu.cpp's VR SETTINGS, CONTROLS and GRAPHICS buttons)
constexpr Row kVrRows[] = {
    {Kind::Heading, -1, "COMFORT"},
    {Kind::Value, kVrVignette, "VIGNETTE WHILE MOVING"},
    {Kind::Value, kVrShake, "SCREEN SHAKE"},
    {Kind::Value, kNoRecoil, "RECOIL"},  // (was the cheats' NO RECOIL, the same setting)
    {Kind::Value, kVrSteady, "STEADY GUNS"},
    {Kind::Value, kVrSeated, "SEATED MODE"},
    {Kind::Heading, -1, "HEIGHT"},
    {Kind::Value, kVrCalibrate, "STAND STRAIGHT AND PRESS"},
    {Kind::Value, kVrSetup, "FIRST LAUNCH SETUP"},
    {Kind::Value, kVrViewHeight, "VIEW HEIGHT"},
    {Kind::Heading, -1, "ENEMIES"},
    {Kind::Value, kVrRagdoll, "RAGDOLL DEATHS"},
    {Kind::Heading, -1, "WEAPONS"},
    {Kind::Value, kVrAkMirror, "AK-47"},
    {Kind::Value, kVrElbows, "ELBOW TRACKING"},
    {Kind::Heading, -1, "CO-OP VOICE CHAT"},
    {Kind::Value, kVrMic, "MICROPHONE"},
    {Kind::Value, kVrVoiceVolume, "VOICE VOLUME"},
    {Kind::Heading, -1, "TESTING"},
    {Kind::Value, kVrTotest, "TEST CHECKLIST"},
};
constexpr Row kControlsRows[] = {
    {Kind::Heading, -1, "TURNING"},
    {Kind::Value, kVrTurn, "TURNING"},
    {Kind::Value, kVrTurnSpeed, "SMOOTH TURN SPEED"},
    {Kind::Heading, -1, "HANDS"},
    {Kind::Value, kVrGrip, "OFF-HAND GRIP"},
    {Kind::Value, kVrReload, "RELOAD"},
    {Kind::Value, kVrReticle, "RETICLE"},
    {Kind::Value, kVrWristHud, "HEALTH AND AMMO"},
    {Kind::Value, kVrArms, "ARMS"},
    {Kind::Value, kVrWallPull, "GUN AT WALLS"},
    {Kind::Heading, -1, "GUNSTOCK"},
    {Kind::Value, kVrGunstock, "PHYSICAL GUNSTOCK"},
    {Kind::Value, kVrGunAngle, "GUN ANGLE"},
    {Kind::Value, kVrStockHeight, "OFF-HAND HEIGHT"},
#ifndef __ANDROID__
    // pcvr / steam frame: steamvr keeps the menu button (xr.cpp ApplyPad: the pause on both sticks)
    {Kind::Heading, -1, "BUTTONS"},
    {Kind::Value, kVrPause, "PAUSE"},
#endif
};
constexpr Row kVrGraphicsRows[] = {
    {Kind::Value, kVrRefresh, "REFRESH RATE"},
    {Kind::Value, kRenderResolution, "RENDER RESOLUTION"},
    {Kind::Value, kVrDynamicRes, "DYNAMIC RESOLUTION"},
    {Kind::Value, kDrawDistance, "DRAW DISTANCE"},
    {Kind::Value, kVrHdTextures, "TEXTURES"},
    {Kind::Value, kMenuVideos, "MENU VIDEOS"},
#ifndef __ANDROID__
    // pcvr / steam frame only: the quest draws no sun and moon lighting
    {Kind::Value, kVrLighting, "LIGHTING"},
    {Kind::Value, kAntiAliasing, "ANTI-ALIASING"},
#else
    {Kind::Value, kVrSharpening, "SHARPENING"},
#endif
};

// the title menu's CO-OP page (user 2026-12-09: the co-op panel's functions in the game's own menu, every row
// selectable): vr_coop.cpp CoopRow gives each row's value and acts on it
constexpr Row kCoopRows[] = {
    {Kind::Value, kCoopStatus, "STATUS"},
    {Kind::Value, kCoopConnection, "CONNECTION"},
    {Kind::Value, kCoopHost, "HOST"},
    {Kind::Value, kCoopShare, "YOUR ADDRESS"},
    {Kind::Value, kCoopMode, "MODE"},  // CO-OP CAMPAIGN or ONSLAUGHT, its pick under it (user 2026-12-29)
    {Kind::Value, kCoopMission, "MISSION"},
    {Kind::Value, kCoopWaves, "DIFFICULTY"},  // (ONSLAUGHT: WAVES)
    {Kind::Value, kCoopStart, "START MISSION"},
    {Kind::Heading, -1, "JOIN"},
    {Kind::Value, kCoopAddress, "JOIN ADDRESS"},
    {Kind::Value, kCoopPaste, "PASTE ADDRESS"},
    {Kind::Value, kCoopConnect, "CONNECT"},
    {Kind::Value, kCoopFind, "GAMES ON THIS WI-FI"},
    {Kind::Heading, -1, "YOU"},
    {Kind::Value, kCoopName, "YOUR NAME"},
    {Kind::Value, kCoopPort, "PORT"},
};
// the same rows with ROOM CODE as the CONNECTION (user 2026-12-16: both kept, picked at the top): the code in place
// of the addresses; the same length, so the page swaps them in place
constexpr Row kCoopCodeRows[] = {
    {Kind::Value, kCoopStatus, "STATUS"},
    {Kind::Value, kCoopConnection, "CONNECTION"},
    {Kind::Value, kCoopHost, "HOST"},
    {Kind::Value, kCoopShare, "ROOM CODE"},
    {Kind::Value, kCoopMode, "MODE"},  // CO-OP CAMPAIGN or ONSLAUGHT, its pick under it (user 2026-12-29)
    {Kind::Value, kCoopMission, "MISSION"},
    {Kind::Value, kCoopWaves, "DIFFICULTY"},  // (ONSLAUGHT: WAVES)
    {Kind::Value, kCoopStart, "START MISSION"},
    {Kind::Heading, -1, "JOIN"},
    {Kind::Value, kCoopAddress, "JOIN CODE"},
    {Kind::Value, kCoopPaste, "PASTE CODE"},
    {Kind::Value, kCoopConnect, "JOIN ROOM"},
    {Kind::Value, kCoopFind, "GAMES ON THIS WI-FI"},
    {Kind::Heading, -1, "YOU"},
    {Kind::Value, kCoopName, "YOUR NAME"},
    {Kind::Value, kCoopPort, "PORT"},
};
static_assert(std::size(kCoopRows) == std::size(kCoopCodeRows));
// and both as MODE's ONSLAUGHT has them
constexpr auto OnslaughtRows(const Row (&from)[std::size(kCoopRows)]) {
    std::array<Row, std::size(kCoopRows)> rows{};
    for (size_t i = 0; i < rows.size(); i++) {
        rows[i] = from[i];
        if (rows[i].id == kCoopMission) rows[i].label = "ARENA";
        if (rows[i].id == kCoopWaves) rows[i].label = "WAVES";
        if (rows[i].id == kCoopStart) rows[i].label = "START ONSLAUGHT";
    }
    return rows;
}
constexpr auto kCoopOnsRows = OnslaughtRows(kCoopRows), kCoopCodeOnsRows = OnslaughtRows(kCoopCodeRows);
// ONSLAUGHT's own difficulty page (user 2026-12-10), after its arena select: the arena is locked in there, and a button
// that says what it does starts it (user 2026-12-29; it was an A on one of four difficulties)
constexpr Row kOnsRows[] = {
    {Kind::Value, kOnsDifficulty, "DIFFICULTY"},  // (each locked till the one before is won)
    {Kind::Value, kOnsBest, "YOUR BEST"},
    {Kind::Value, kOnsWaves, "WAVES"},      // (user 2026-12-29: 5 to 25, whatever the difficulty)
    {Kind::Value, kOnsStart, "FIRST WAVE"},  // (2026-12-29: 5 where it's been passed)
    {Kind::Value, kOnsGo, "PRESS HERE TO START"},
};
// the title menu's CHEATS page: what can be set before a mission starts (user 2026-12-09)
constexpr Row kTitleCheatRows[] = {
    {Kind::Heading, -1, "MISSIONS"},
    {Kind::Value, kUnlockLevels, "UNLOCK ALL MISSIONS"},
    {Kind::Value, kUnlockBlackOps, "UNLOCK BLACK OPS"},
    {Kind::Heading, -1, "WEAPONS"},
    {Kind::Value, kInfiniteAmmo, "INFINITE AMMO"},
    {Kind::Value, kInfiniteGrenades, "INFINITE GRENADES"},
    {Kind::Value, kRapidFire, "RAPID FIRE"},
    {Kind::Heading, -1, "PLAYER"},
    {Kind::Value, kGodMode, "GOD MODE"},
    {Kind::Value, kOneHitKill, "ONE-HIT KILL"},
    {Kind::Heading, -1, "GAME"},
    {Kind::Value, kGameSpeed, "GAME SPEED"},
};

// a page of its own, apart from the recomp's settings: the cheats (in the headset the side panel beside the pause
// menu shows only these, and the tools a mission's tests use)
constexpr Row kCheatRows[] = {
    {Kind::Heading, -1, "TESTING"},
    {Kind::Value, kVrDumpTextures, "DUMP TEXTURES"},
    {Kind::Value, kVrGiveSilencer, "SPAWN A SILENCER"},
    {Kind::Heading, -1, "WEAPONS"},
    {Kind::Value, kInfiniteAmmo, "INFINITE AMMO"},
    {Kind::Value, kInfiniteGrenades, "INFINITE GRENADES"},
    {Kind::Value, kRapidFire, "RAPID FIRE"},
    {Kind::Heading, -1, "PLAYER"},
    {Kind::Value, kGodMode, "GOD MODE"},
    {Kind::Value, kOneHitKill, "ONE-HIT KILL"},
    {Kind::Value, kEsp, "ESP LINES"},
    {Kind::Value, kAimbot, "AIMBOT (WHILE AIMING IN)"},  // esp.cpp turns the view only at a zoom above 1
    {Kind::Heading, -1, "GAME"},
    {Kind::Value, kGameSpeed, "GAME SPEED"},
    // (the unlocks: the title menu's CHEATS page, set before a mission)
};

// the title menu's CREDITS page: who and what, and the links, which open in the browser. Its rows take no step; a
// row's id is kCredit and its place in kCredits
struct Credit {
    const char* label;  // a heading when there is no value
    const char* value;
    const char* url;
};
constexpr Credit kCredits[] = {
    {"CONTRIBUTORS", nullptr, nullptr},
    {"Rangga Casper", "ANDROID PORT", "https://github.com/RanggaCasper"},
    {"DATFOOLDIVE", "ANY WEAPON IN ANY LEVEL", "https://github.com/datfooldive"},
    {"BAGASROMADON", "BUTTON SKIN", "https://github.com/bagasromadon"},
    {"Zukiru", "HDR SHADER", nullptr},
    {"BUILT WITH", nullptr, nullptr},
    {"XBOXXBE-RECOMP", "TGP482", nullptr},
    {"SDL3, GLSLANG, TOML++", "LIBRARIES", nullptr},
    {"DEAR IMGUI", "LIBRARY", nullptr},
    {"XEMU, CXBX-RELOADED", "REFERENCES", nullptr},
    {"LINKS", nullptr, nullptr},
    {"YOUTUBE", "OPEN", "https://youtube.com/c/@RanggaCasper"},
    {"GITHUB", "OPEN", "https://github.com/RanggaCasper"},
};

const std::vector<Row>& CreditRows() {
    static const std::vector<Row> list = [] {
        std::vector<Row> out;
        for (const Credit& c : kCredits) out.push_back({c.value ? Kind::Value : Kind::Heading, kCredit, c.label});
        return out;
    }();
    return list;
}

const Credit* CreditOf(const Row& row) {
    for (const Credit& c : kCredits)
        if (row.label == c.label) return &c;
    return nullptr;
}

const std::vector<Row>& InputRows() {
    static const std::vector<Row> list = [] {
        std::vector<Row> out = {{Kind::Heading, -1, "MOUSE"},
                                {Kind::Value, kSensitivity, "MOUSE SENSITIVITY"},
                                {Kind::Value, kInvertMouse, "INVERT LOOK"},
                                {Kind::Value, kHoldAim, "HOLD TO AIM"},
                                {Kind::Heading, -1, "KEYBOARD"}};
        size_t count = 0;
        const input::Action* actions = input::Actions(&count);
        for (size_t i = 0; i < count; i++) out.push_back({Kind::Bind, int(i), actions[i].label});
        out.push_back({Kind::Value, kWalkSpeed, "WALK SPEED"});
        return out;
    }();
    return list;
}

// the setting an ON / OFF row flips, nullptr for any other row
bool* ToggleFlag(Settings& s, int id) {
    game::Options& o = game::Opt();
    switch (id) {
        case kVsync: return &s.vsync;
        case kFpsCounter: return &o.fps_counter;
        case kReloadBlur: return &o.reload_blur;
        case kBloom: return &o.bloom;
        case kFog: return &o.fog;
        case kHdr: return &o.hdr;
        case kSkipIntros: return &o.skip_intros;
        case kIntroFilm: return &o.intro_film;
        case kInvertMouse: return &o.invert_mouse;
        case kHoldAim: return &o.hold_aim;
        case kInfiniteAmmo: return &o.infinite_ammo;
        case kGodMode: return &o.god_mode;
        case kOneHitKill: return &o.one_hit_kill;
        case kInfiniteGrenades: return &o.infinite_grenades;
        case kUnlockLevels: return &o.unlock_levels;
        case kUnlockBlackOps: return &o.unlock_black_ops;
        case kEsp: return &o.esp;
        case kAimbot: return &o.aimbot;
        case kDynamicRes: return &o.dynamic_resolution;
        default: return nullptr;
    }
}

// both field of view rows: 45 to 140 in steps of 1, 70 the game's own
constexpr int kFovMin = 45;
constexpr int kFovMax = 140;
constexpr uint32_t kGameFov = 70;

void FovText(uint32_t fov, char (&text)[64]) {
    std::snprintf(text, sizeof(text), fov == kGameFov ? "%u (DEFAULT)" : "%u", fov);
}

// the dynamic resolution's frame rates to hold
constexpr uint32_t kDynamicTargets[] = {30, 45, 60, 90, 120};

// a resolution as percent of the screen's and its pixels
void PercentText(uint32_t percent, char (&text)[64]) {
    Mode out = Output();
    std::snprintf(text, sizeof(text), "%u%% (%ux%u)", percent, out.width * percent / 100, out.height * percent / 100);
}

// the display rows that are no ON / OFF, stepped first; false for another row
bool StepDisplayRow(int id, int step, Settings& s, char (&text)[64]) {
    game::Options& o = game::Opt();
    switch (id) {
        case kRenderResolution: {
            // 20% to 200% in steps of 5; greyed while the dynamic resolution has it, which it shows as it is now
            if (step) s.render_percent = uint32_t(StepRange(int(s.render_percent), 20, 200, 5, step));
            PercentText(o.dynamic_resolution ? dynres::Percent() : s.render_percent, text);
            return true;
        }
        case kDynamicTarget:
            std::snprintf(text, sizeof(text), "%u FPS", kDynamicTargets[StepTable(kDynamicTargets, o.dynamic_target_fps, step)]);
            return true;
        case kDynamicMin:
            // 20% up to the max, the max down to the min
            if (step) o.dynamic_min_percent = uint32_t(StepRange(int(o.dynamic_min_percent), 20, int(o.dynamic_max_percent), 5, step));
            PercentText(o.dynamic_min_percent, text);
            return true;
        case kDynamicMax:
            if (step) o.dynamic_max_percent = uint32_t(StepRange(int(o.dynamic_max_percent), int(o.dynamic_min_percent), 200, 5, step));
            PercentText(o.dynamic_max_percent, text);
            return true;
        case kDynamicHold:
            // 1 to 30 seconds
            if (step) o.dynamic_hold = uint32_t(StepRange(int(o.dynamic_hold), 1, 30, 1, step));
            std::snprintf(text, sizeof(text), "%u S", o.dynamic_hold);
            return true;
        case kFmvScale:
            std::snprintf(text, sizeof(text), "%s", kFmvScaleNames[StepTable(kFmvScales, o.fmv_scale, step)]);
            return true;
        case kAntiAliasing:
            std::snprintf(text, sizeof(text), "%s",
                          stereo::MsaaHere() ? kAntiAliasingNames[StepTable(kAntiAliasings, o.anti_aliasing, step)]
                                             : kPlainAntiAliasingNames[StepTable(kPlainAntiAliasings, o.anti_aliasing, step)]);
            return true;
        case kScreenFilter:
            std::snprintf(text, sizeof(text), "%s",
                          kScreenFilterNames[StepTable(kScreenFilters, o.screen_filter, step)]);
            return true;
        case kFov:
            if (step) o.fov = uint32_t(StepRange(int(o.fov), kFovMin, kFovMax, 1, step));
            FovText(o.fov, text);
            return true;
        case kViewmodelFov:
            if (step) o.viewmodel_fov = uint32_t(StepRange(int(o.viewmodel_fov), kFovMin, kFovMax, 1, step));
            FovText(o.viewmodel_fov, text);
            return true;
        case kMaxFps: {
            uint32_t cap = kFpsCaps[StepTable(kFpsCaps, s.fps_cap, step)];
            if (cap == kFpsCapRefresh) std::snprintf(text, sizeof(text), "REFRESH RATE");
            else if (cap) std::snprintf(text, sizeof(text), "%u", cap);
            else std::snprintf(text, sizeof(text), "UNLIMITED (DEFAULT)");
            return true;
        }
        default:
            return false;
    }
}

// the graphics rows that are no ON / OFF, stepped first; false for another row
bool StepGraphicsRow(int id, int step, Settings& s, char (&text)[64]) {
    game::Options& o = game::Opt();
    switch (id) {
        case kAniso:
            std::snprintf(text, sizeof(text), "%s", kAnisoNames[StepTable(kAnisoValues, s.aniso, step)]);
            return true;
        case kDrawDistance:
            std::snprintf(text, sizeof(text), "%s", kDistanceNames[StepTable(kDistances, o.draw_distance, step)]);
            return true;
        default:
            return false;
    }
}

// the cheat rows that are no ON / OFF, stepped first; false for another row
bool StepCheatRow(int id, int step, char (&text)[64]) {
    game::Options& o = game::Opt();
    switch (id) {
        case kRapidFire:
            // off, then 2 to 4 times the rate
            if (step) o.rapid_fire = uint32_t(StepRange(int(o.rapid_fire), 1, 4, 1, step));
            if (o.rapid_fire <= 1) std::snprintf(text, sizeof(text), "OFF");
            else std::snprintf(text, sizeof(text), "%uX", o.rapid_fire);
            return true;
        case kVrTurn: {
            // blackquest: smooth (the game's own turn), or a step a flick
            constexpr uint32_t kTurns[] = {0, 30, 45, 90};
            size_t at = 0;
            for (size_t i = 0; i < std::size(kTurns); i++)
                if (kTurns[i] == o.vr_snap_turn) at = i;
            if (step) o.vr_snap_turn = kTurns[(at + std::size(kTurns) + size_t(step)) % std::size(kTurns)];
            if (o.vr_snap_turn) std::snprintf(text, sizeof(text), "SNAP %u", o.vr_snap_turn);
            else std::snprintf(text, sizeof(text), "SMOOTH");
            return true;
        }
        case kVrReload:
            // blackquest: magazines by hand (where the gun's is known), or the game's button reload
            if (step) o.vr_manual_reload = !o.vr_manual_reload;
            std::snprintf(text, sizeof(text), o.vr_manual_reload ? "BY HAND" : "BUTTON");
            return true;
        case kVrTotest:
            // blackquest: the hand-test checklist's card on the left wrist (TOTEST.md)
            if (step) o.vr_totest = !o.vr_totest;
            std::snprintf(text, sizeof(text), o.vr_totest ? "ON" : "OFF");
            return true;
        case kVrTurnSpeed:
            // blackquest: the smooth turn's speed (the right stick's push scaled), 50% to 200%
            if (step) o.vr_turn_speed = uint32_t(StepRange(int(o.vr_turn_speed), 50, 200, 10, step));
            std::snprintf(text, sizeof(text), "%u%%", o.vr_turn_speed);
            return true;
        case kVrViewHeight: {
            // blackquest: the view and the hands raised or lowered against the headset's own height
            if (step) o.vr_view_height = uint32_t(StepRange(int(o.vr_view_height), 0, 40, 1, step));
            int cm = int(o.vr_view_height) - 20;
            std::snprintf(text, sizeof(text), cm ? "%+d CM" : "0 CM", cm);
            return true;
        }
        case kVrVignette: {
            // blackquest: the view's edges darkened while the stick moves or turns the player (comfort)
            constexpr const char* kNames[] = {"OFF", "LOW", "MEDIUM", "HIGH"};
            if (step) o.vr_vignette = (o.vr_vignette + 4 + uint32_t(step)) % 4;
            std::snprintf(text, sizeof(text), "%s", kNames[std::min(o.vr_vignette, 3u)]);
            return true;
        }
        case kVrRagdoll:
            // blackquest: enemies die as ragdolls, pushed by where and with what they're hit (ragdoll.cpp), or the
            // game's own death animations
            if (step) o.ragdoll = !o.ragdoll;
            std::snprintf(text, sizeof(text), o.ragdoll ? "ON" : "OFF");
            return true;
        case kVrSeated:
            // blackquest: sitting: the view raised to standing height, no real crouch
            if (step) o.vr_seated = !o.vr_seated;
            std::snprintf(text, sizeof(text), o.vr_seated ? "ON" : "OFF");
            return true;
        case kVrCalibrate: {
            // blackquest: standing straight, a press takes the head's height now as standing (real crouch's)
            // (the head's height is from where the session began, not the floor: no metres to show)
            if (step) ::game::VrCalibrateHeight();
            std::snprintf(text, sizeof(text), ::game::VrStandingHeight() > 0 ? "DONE" : "PRESS");
            return true;
        }
        case kVrRefresh: {
            // blackquest: the headset's refresh rate (the ones it offers; xr.cpp asks for it)
            constexpr uint32_t kRates[] = {0, 72, 80, 90, 120};
            size_t at = 0;
            for (size_t i = 0; i < std::size(kRates); i++)
                if (kRates[i] == o.vr_refresh) at = i;
            if (step) o.vr_refresh = kRates[(at + std::size(kRates) + size_t(step)) % std::size(kRates)];
            if (o.vr_refresh) std::snprintf(text, sizeof(text), "%u HZ", o.vr_refresh);
            else std::snprintf(text, sizeof(text), "HEADSET'S");
            return true;
        }
        case kVrGiveSilencer:
            // blackquest (user): a silencer on the ground ahead, to test the pickup and fitting it by hand
            if (step) game::VrSilencerGive();
            {
                int where = game::VrSilencerWhere();
                std::snprintf(text, sizeof(text), where == 2 ? "IN THE INVENTORY" : where == 1 ? "ON THE GROUND" : "PRESS");
            }
            return true;
        case kVrWristHud:
            // blackquest (user 2026-12-23): the health and rounds before the eyes, or worn: the health inside the left
            // wrist, the rounds on a magazine in the hand or the side of any gun
            if (step) o.vr_wrist_hud = !o.vr_wrist_hud;
            std::snprintf(text, sizeof(text), o.vr_wrist_hud ? "ON YOUR WRIST" : "ON SCREEN");
            return true;
        case kVrReticle:
            // blackquest: a reticle where the barrel points (the game's head-fixed crosshair hidden), or none
            // (user 2026-12-23: its size too: off, small, medium, large)
            if (step) {
                const int at = ((o.vr_reticle ? int(std::min(o.vr_reticle_size, 2u)) + 1 : 0) + (step > 0 ? 1 : 3)) % 4;
                o.vr_reticle = at > 0;
                if (at) o.vr_reticle_size = uint32_t(at - 1);
            }
            {
                constexpr const char* kSize[] = {"SMALL", "MEDIUM", "LARGE"};
                std::snprintf(text, sizeof(text), "%s", o.vr_reticle ? kSize[std::min(o.vr_reticle_size, 2u)] : "OFF");
            }
            return true;
        case kNoRecoil:
            // blackquest (user 2026-12-26): the kick of the gun in the hand, or none; the setting is the other way round
            if (step) o.no_recoil = !o.no_recoil;
            std::snprintf(text, sizeof(text), o.no_recoil ? "OFF" : "ON");
            return true;
        case kVrSteady: {
            // blackquest (user 2027-01-01): a still hand's tremble kept from the gun (native/xr.cpp SteadyHands)
            constexpr const char* kLevels[] = {"OFF", "LOW", "HIGH"};
            o.vr_steady = std::min(o.vr_steady, 2u);
            if (step) o.vr_steady = (o.vr_steady + (step > 0 ? 1 : 2)) % 3;
            std::snprintf(text, sizeof(text), "%s", kLevels[o.vr_steady]);
            return true;
        }
        case kVrShake:
            // blackquest: the game's shake of its camera (explosions, hits; hooks.cpp sub_00202080), none by default
            // (user 2026-12-26), or a little less than its own (user 2026-12-08)
            if (step) o.vr_screen_shake = !o.vr_screen_shake;
            std::snprintf(text, sizeof(text), o.vr_screen_shake ? "ON (A LITTLE LESS)" : "OFF");
            return true;
        case kMenuVideos: {
            // blackquest (user 2026-12-24): the films behind the menus, or none (hooks.cpp SkipVideo)
            // (a stopped film isn't begun again till the menus load anew)
            static bool stopped = false;
            stopped |= !o.menu_videos;
            if (step) o.menu_videos = !o.menu_videos;
            std::snprintf(text, sizeof(text), !o.menu_videos ? "OFF" : stopped ? "ON (NEXT START)" : "ON");
            return true;
        }
        case kVrAkMirror:
            // blackquest (user 2026-12-18): the AK's handle and port on the right as the real rifle's, or as the game has it
            if (step) o.vr_ak_original = !o.vr_ak_original;
            std::snprintf(text, sizeof(text), o.vr_ak_original ? "ORIGINAL GAME DESIGN" : "HANDLE ON THE RIGHT");
            return true;
        case kVrElbows:
            // blackquest (user 2026-12-18): the elbows from the headset's body tracking (a little of its processor), or placed
            if (step) o.vr_elbow_tracking = !o.vr_elbow_tracking;
            std::snprintf(text, sizeof(text), o.vr_elbow_tracking ? "BODY TRACKING" : "OFF (PLACED)");
            return true;
        case kVrMic:
            // the co-op page's own mic button, for in a mission (coop_voice.cpp)
            if (step) coop::voice::PressMic();
            std::snprintf(text, sizeof(text), "%s", o.coop_mic_muted ? "MUTED" : coop::voice::MicState() == coop::voice::Mic::Off
                          ? "ON (IN A CO-OP GAME)" : coop::voice::MicText(coop::voice::MicState()));
            return true;
        case kVrVoiceVolume:
            if (step) o.coop_voice_volume = uint32_t(StepRange(int(o.coop_voice_volume), 0, 200, 10, step));
            std::snprintf(text, sizeof(text), "%u%%", o.coop_voice_volume);
            return true;
        case kVrLighting:
            // blackquest (user 2026-12-20): the sun and moon lighting with its shadows, or the game's own light
            if (step) o.vr_lighting = !o.vr_lighting;
            std::snprintf(text, sizeof(text), o.vr_lighting ? "SUN AND MOON" : "ORIGINAL");
            return true;
        case kVrSharpening: {
            static const char* kSharp[] = {"OFF", "NORMAL", "STRONG"};
            if (step) o.vr_sharpening = (o.vr_sharpening + 3 + uint32_t(step)) % 3;
            std::snprintf(text, sizeof(text), "%s", kSharp[o.vr_sharpening % 3]);
            return true;
        }
        case kVrPause:
            std::snprintf(text, sizeof(text), "CLICK BOTH STICKS TOGETHER");
            return true;
        case kVrDynamicRes:
            // blackquest (user 2026-12-07: low fps in a big fight): the render resolution lowered while frames run late,
            // back up to RENDER RESOLUTION once they hold (native/dynamic_resolution.cpp), or kept as it is
            if (step) o.vr_dynamic_res = !o.vr_dynamic_res;
            if (o.vr_dynamic_res) std::snprintf(text, sizeof(text), "ON (NOW %u%%%s)", dynres::Percent(), dynres::OnBattery() ? ", BATTERY" : "");
            else std::snprintf(text, sizeof(text), "OFF");
            return true;
        case kVrArms: {
            // blackquest (user 2026-12-04, the forearms trailing the hands): the whole arms, half the forearm, or the
            // hands alone
            static const char* kArms[] = {"FULL", "SHORT", "HANDS ONLY"};
            if (step) o.vr_arms = (o.vr_arms + 3 + uint32_t(step)) % 3;
            std::snprintf(text, sizeof(text), "%s", kArms[o.vr_arms % 3]);
            return true;
        }
        case kVrSetup:
            // blackquest (user): the first launch's cards again, in place of the settings
            if (step) o.vr_setup_done = false;
            std::snprintf(text, sizeof(text), "RUN AGAIN");
            return true;
        case kVrWallPull:
            // blackquest (user): the gun pulled back from a wall it would go into, or through it as the game has it
            if (step) o.vr_wall_pull = !o.vr_wall_pull;
            std::snprintf(text, sizeof(text), o.vr_wall_pull ? "PULLED BACK" : "THROUGH");
            return true;
        case kVrDumpTextures:
            // blackquest (phase 8): every texture the game uploads saved once as a PNG under its hash, for the HD
            // pack's matching (textures_dump/ in the app's folder)
            if (step) o.vr_dump_textures = !o.vr_dump_textures;
            std::snprintf(text, sizeof(text), o.vr_dump_textures ? "ON" : "OFF");
            return true;
        case kVrHdTextures:
            // blackquest: the HD texture pack (when it comes, Phase 8) or the game's own, as it shipped
            if (step) o.vr_hd_textures = !o.vr_hd_textures;
            std::snprintf(text, sizeof(text), o.vr_hd_textures ? "HD PACK" : "ORIGINAL");
            return true;
        case kVrGunstock:
            // blackquest: a physical stock holds both controllers: the barrel aims at the off hand, no grip
            if (step) o.vr_gunstock = !o.vr_gunstock;
            std::snprintf(text, sizeof(text), o.vr_gunstock ? "ON" : "OFF");
            return true;
        case kVrGunAngle: {
            // blackquest: the gun's pitch on the controller (a stock's mount, or the hand's taste), 5 degrees a step
            if (step) o.vr_gun_angle = uint32_t(StepRange(int(o.vr_gun_angle), 0, 90, 5, step));
            int deg = int(o.vr_gun_angle) - 45;
            std::snprintf(text, sizeof(text), deg ? "%+d DEG" : "0 DEG", deg);
            return true;
        }
        case kVrStockHeight: {
            // blackquest: on a stock, the off controller this far over (or under) the barrel's line
            if (step) o.vr_stock_height = uint32_t(StepRange(int(o.vr_stock_height), 0, 20, 1, step));
            int cm = int(o.vr_stock_height) - 10;
            std::snprintf(text, sizeof(text), cm ? "%+d CM" : "0 CM", cm);
            return true;
        }
        case kVrGrip:
            // blackquest: the off hand holds the gun while the grip is held, or a press takes it and the next lets go
            if (step) o.vr_grip_toggle = !o.vr_grip_toggle;
            std::snprintf(text, sizeof(text), o.vr_grip_toggle ? "TOGGLE" : "HOLD");
            return true;
        case kGameSpeed:
            // 25% to 200% in steps of 25
            if (step) o.game_speed = uint32_t(StepRange(int(o.game_speed), 25, 200, 25, step));
            std::snprintf(text, sizeof(text), o.game_speed == 100 ? "%u%% (DEFAULT)" : "%u%%", o.game_speed);
            return true;
        default:
            return false;
    }
}

// the general, mouse and keyboard rows that are no ON / OFF, stepped first
void StepInputRow(int id, int step, char (&text)[64]) {
    game::Options& o = game::Opt();
    switch (id) {
        case kAudioOutput:
            std::snprintf(text, sizeof(text), "%s", kAudioOutputNames[StepTable(kAudioOutputs, o.audio_output, step)]);
            break;
        case kSensitivity:
            // 0.1 to 5.0 in steps of 0.1
            if (step) {
                int tenths = StepRange(int(std::lround(o.mouse_sensitivity * 10.0f)), 1, 50, 1, step);
                o.mouse_sensitivity = float(tenths) / 10.0f;
            }
            std::snprintf(text, sizeof(text), "%.1f", o.mouse_sensitivity);
            break;
        case kTouchSensitivity:
            // as the mouse's: 0.1 to 5.0 in steps of 0.1
            if (step) {
                int tenths = StepRange(int(std::lround(o.touch_sensitivity * 10.0f)), 1, 50, 1, step);
                o.touch_sensitivity = float(tenths) / 10.0f;
            }
            std::snprintf(text, sizeof(text), "%.1f", o.touch_sensitivity);
            break;
        case kWalkSpeed:
            // 10% to 100% in steps of 5
            if (step) o.walk_speed = uint32_t(StepRange(int(o.walk_speed), 10, 100, 5, step));
            std::snprintf(text, sizeof(text), "%u%%", o.walk_speed);
            break;
        case kGyro:
            // off, always on, while firing
            if (step) gyro::SetMode(uint32_t(StepIndex(int(gyro::CurrentMode()), step, 3)));
            std::snprintf(text, sizeof(text), "%s", gyro::CurrentMode() == 0 ? "OFF"
                                                    : gyro::CurrentMode() == 1 ? "ALWAYS"
                                                                               : "WHILE FIRING");
            break;
        case kTouchLayout:
            // the presets, CUSTOM once a control was moved
            if (step) touch::StepLayout(step);
            std::snprintf(text, sizeof(text), "%s", touch::LayoutName());
            break;
        case kTouchOpacity:
            if (step) touch::StepOpacity(step);
            std::snprintf(text, sizeof(text), "%u%%", touch::ControlsOpacity());
            break;
        case kTouchSize:
            if (step) touch::StepSize(step);
            std::snprintf(text, sizeof(text), "%u%%", touch::ControlsSize());
            break;
        case kTouchSkin:
            if (step) touch::StepSkin(step);
            std::snprintf(text, sizeof(text), "%s", touch::SkinName());
            break;
        case kTouchStick:
            // under the thumb where it comes down, or fixed in its place
            if (step) touch::StepStickMode(step);
            std::snprintf(text, sizeof(text), "%s", touch::StickModeName());
            break;
        case kTouchEdit:
            // any step opens the editor over the screen
            if (step) touch::EditLayout();
            std::snprintf(text, sizeof(text), "OPEN");
            break;
        case kCheckUpdates:
            // any step asks; the answer comes in a dialog over the game
            if (step) host::CheckForUpdates();
            std::snprintf(text, sizeof(text), "CHECK");
            break;
        case kGyroSensitivity:
            // 0.1 to 5.0 in steps of 0.1
            if (step) gyro::SetSensitivity(float(StepRange(int(std::lround(gyro::Sensitivity() * 10.0f)), 1, 50, 1, step)) / 10.0f);
            std::snprintf(text, sizeof(text), "%.1f", gyro::Sensitivity());
            break;
        case kGyroInvertX:
        case kGyroInvertY: {
            // kept with the gyro's other settings in android.toml, so not one of ToggleFlag's
            bool x = gyro::InvertX(), y = gyro::InvertY();
            if (step) (id == kGyroInvertX ? x : y) ^= true;
            if (step) gyro::SetInvert(x, y);
            std::snprintf(text, sizeof(text), "%s", OnOff(id == kGyroInvertX ? x : y));
            break;
        }
        case kLeftDeadzone:
        case kRightDeadzone: {
            // 0% to 50% of the stick's travel in steps of 1, 0 leaves the game's own
            uint32_t& dz = id == kLeftDeadzone ? o.left_deadzone : o.right_deadzone;
            if (step) dz = uint32_t(StepRange(int(dz), 0, 50, 1, step));
            std::snprintf(text, sizeof(text), dz ? "%u%%" : "%u%% (DEFAULT)", dz);
            break;
        }
        case kLeftSensitivity:
        case kRightSensitivity: {
            // 0.1 to 3.0 in steps of 0.1
            float& s = id == kLeftSensitivity ? o.left_sensitivity : o.right_sensitivity;
            if (step) s = float(StepRange(int(std::lround(s * 10.0f)), 1, 30, 1, step)) / 10.0f;
            std::snprintf(text, sizeof(text), "%.1f", s);
            break;
        }
        case kLanguage: {
            int count = int(std::size(game::kLanguages));
            int i = 0;
            while (i < count - 1 && o.language != game::kLanguages[i]) i++;
            // past the languages this disc has no strings for; English and Indonesian are always there
            if (step) {
                do i = StepIndex(i, step, count);
                while (!game::LanguageAvailable(game::kLanguages[i]));
                o.language = game::kLanguages[i];
            }
            const char* format = o.language == game::BootLanguage() ? "%s" : "%s (RESTART)";
            std::snprintf(text, sizeof(text), format, kLanguageNames[i]);
            break;
        }
        case kAutoUpdate:
            // kept in the activity's preferences: it is read at launch, before the game's settings
            if (step) host::SetStartupCheck(!host::StartupCheck());
            std::snprintf(text, sizeof(text), "%s", OnOff(host::StartupCheck()));
            break;
    }
}

bool g_row_confirm = false;  // rows::SetConfirm
// steps the value first when step is not zero
std::string RowText(int id, int step, Settings& s = Get()) {
    char text[64] = "";
    if (id >= kCoopStatus && id <= kCoopWaves) {
        ::game::CoopRow(id - kCoopStatus, step, std::exchange(g_row_confirm, false), text);
        return text;
    }
    if (bool* on = ToggleFlag(s, id)) {
        Flip(*on, step);
        std::snprintf(text, sizeof(text), "%s", OnOff(*on));
    } else if (!StepDisplayRow(id, step, s, text) && !StepGraphicsRow(id, step, s, text) &&
               !StepCheatRow(id, step, text)) {
        StepInputRow(id, step, text);
    }
    if (step && &s == &Get()) Changed();
    return text;
}

constexpr const char* kUnbound = "UNBOUND";

std::string KeyText(std::string keys) {
    if (keys.empty()) return kUnbound;
    for (char& c : keys) c = c == ',' ? '/' : char(std::toupper(uint8_t(c)));
    return keys;
}

// as options_menu.cpp's pages: 0 graphics
constexpr int kTouchPage = 1;
constexpr int kGeneralPage = 2;
constexpr int kKeyboardPage = 3;
constexpr int kCheatsPage = 4;
constexpr int kCreditsPage = 5;
constexpr int kVrPage = 6, kControlsPage = 7, kVrGraphicsPage = 8;  // the headset's (options_menu.cpp)
constexpr int kCoopPage = 9, kTitleCheatsPage = 10, kOnsPage = 12;                  // the title menu's CO-OP and CHEATS

void RestoreDefaults(int page) {
    game::Options& o = game::Opt();
    if (page == kCheatsPage) {
        game::Options none;
        o.infinite_ammo = none.infinite_ammo;
        o.rapid_fire = none.rapid_fire;
        o.game_speed = none.game_speed;
        o.god_mode = none.god_mode;
        o.one_hit_kill = none.one_hit_kill;
        o.infinite_grenades = none.infinite_grenades;
        o.unlock_levels = none.unlock_levels;
        o.unlock_black_ops = none.unlock_black_ops;
        o.esp = none.esp;
        o.aimbot = none.aimbot;
        Changed();
        return;
    }
    if (page == kKeyboardPage) {
        o.mouse_sensitivity = game::Options{}.mouse_sensitivity;
        o.invert_mouse = false;
        o.hold_aim = true;
        o.walk_speed = game::Options{}.walk_speed;
        input::ResetBindings();
        return;
    }
    game::Options keep = o;
    Get() = DefaultSettings();
    o = game::Options{};
    o.mouse_sensitivity = keep.mouse_sensitivity;
    o.invert_mouse = keep.invert_mouse;
    o.hold_aim = keep.hold_aim;
    o.walk_speed = keep.walk_speed;
    o.keys = keep.keys;
    // the cheats page has its own defaults
    o.infinite_ammo = keep.infinite_ammo;
    o.rapid_fire = keep.rapid_fire;
    o.game_speed = keep.game_speed;
    o.god_mode = keep.god_mode;
    o.one_hit_kill = keep.one_hit_kill;
    o.infinite_grenades = keep.infinite_grenades;
    o.unlock_levels = keep.unlock_levels;
    o.unlock_black_ops = keep.unlock_black_ops;
    o.esp = keep.esp;
    o.aimbot = keep.aimbot;
    Changed();
}

// the row being rebound, -1 when idle; its keys must be released before the next press binds
std::atomic<int> g_capture{-1};
int g_capture_slot = 0;  // its box: 0 the key, 1 the alternate
int g_hovered_box = -1;  // the box under the mouse or focused with a key in it, this frame
bool g_capture_armed = false;
int g_capture_done = 0;  // frame of the last bind, the key that bound must not start another
int g_page = kCheatsPage;
// the action's key and its alternate as their boxes show them, the alternate blank when there is none
std::vector<std::string> KeyBoxes(size_t action) {
    std::string keys = input::Binding(action);
    size_t comma = keys.find(',');
    std::string second;
    if (comma != std::string::npos) second = keys.substr(comma + 1);
    second = second.substr(0, second.find(','));
    if (!second.empty()) second = KeyText(second);
    return {KeyText(keys.substr(0, comma)), second};
}

constexpr float kKeyBoxEms = 10.0f;  // a key box's width when the row has two

// label left, a box per key right (the key and its alternate side by side), ending where the other rows' values do;
// Enter or click starts a box's capture, right click or Delete sets `cleared`; returns the box, -1 for none
int BindRow(const char* label, const std::vector<std::string>& keys, int capturing, int& cleared) {
    const ImGuiStyle& style = ImGui::GetStyle();
    RowBox row = MeasureRow();
    float value_end = row.row_x + row.row_w - row.block_w + row.row_h + style.ItemSpacing.x + row.value_w;
    int n = int(keys.size());
    int pressed = -1;
    float box_w = n > 1 ? row.em * kKeyBoxEms : row.value_w;
    ImGui::PushID(label);
    RowLabel(row, label);
    for (int i = 0; i < n; i++) {
        float x = value_end - float(n - i) * box_w - float(n - 1 - i) * style.ItemSpacing.x;
        ImGui::SetCursorPos(ImVec2(x, row.row_y));
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##key", ImVec2(box_w, row.row_h))) pressed = i;
        bool deleted = ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Delete, false);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right) || deleted) cleared = i;
        bool pointed = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        if (pointed && !keys[i].empty() && keys[i] != kUnbound) g_hovered_box = i;
        bool lit = capturing == i || ImGui::IsItemFocused() || ImGui::IsItemHovered();
        ImGui::GetWindowDrawList()->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                                  ImGui::GetColorU32(lit ? ImGuiCol_Header : ImGuiCol_FrameBg));
        // key names as they are
        std::string value = keys[i];
        if (capturing == i) value = Ui("PRESS A KEY");
        else if (value == kUnbound) value = Ui(kUnbound);
        float pad = (box_w - ImGui::CalcTextSize(value.c_str()).x) * 0.5f;
        ImGui::SetCursorPos(ImVec2(x + std::max(pad, 0.0f), row.row_y));
        ImGui::AlignTextToFramePadding();
        if (capturing == i) ImGui::PushStyleColor(ImGuiCol_Text, kHeading);
        ImGui::TextUnformatted(value.c_str());
        if (capturing == i) ImGui::PopStyleColor();
        ImGui::PopID();
    }
    ImGui::PopID();
    EndRow(row);
    return pressed;
}

// Escape cancels, any other bindable key or mouse button binds
void PollCapture() {
    if (g_capture < 0) return;
    int vk = input::PressedKey();
    if (!g_capture_armed) {
        g_capture_armed = !vk;
        return;
    }
    if (!vk) return;
    if (vk != VK_ESCAPE) input::Bind(size_t(g_capture.load()), vk, g_capture_slot);
    g_capture = -1;
    g_capture_done = ImGui::GetFrameCount();
}

// not under a bind or on the button that just bound
bool CaptureFree() { return g_capture < 0 && ImGui::GetFrameCount() > g_capture_done + 1; }

void ValueRow(const Row& r) {
    int step = OptionRow(r.label, Ui(RowText(r.id, 0)).c_str());
    if (step) RowText(r.id, step);
}

void KeyRow(const Row& r) {
    int cleared = -1;
    int box = BindRow(r.label, KeyBoxes(size_t(r.id)), g_capture == r.id ? g_capture_slot : -1, cleared);
    // a Delete that answered a capture is no clear
    if (cleared >= 0 && CaptureFree()) input::Bind(size_t(r.id), 0, cleared);
    if (box < 0 || !CaptureFree()) return;
    g_capture_slot = box;
    g_capture = r.id;
    g_capture_armed = false;
}

void DrawList(const Row* list, size_t count) {
    for (size_t i = 0; i < count; i++) {
        const Row& r = list[i];
        if (r.kind == Kind::Heading) Section(r.label);
        else if (r.kind == Kind::Value) ValueRow(r);
        else KeyRow(r);
    }
}

// the touch controls page ends with the sticks', which the game's options show on its control setup page
void DrawRows(int page) {
    size_t count = 0;
    const Row* list = rows::Page(page, &count);
    DrawList(list, count);
    if (page != kTouchPage) return;
    Section("CONTROLLER");
    DrawList(kControllerRows, std::size(kControllerRows));
}

// under the cheats, the level's weapons as buttons (weapons.cpp: any weapon in any level); the one given goes in the
// slot not in hand and the game switches to it
void DrawWeapons() {
    weapons::View v = weapons::Current();
    Section("GIVE A WEAPON");
    if (!v.in_level) {
        ImGui::PushStyleColor(ImGuiCol_Text, kDim);
        ImGui::TextWrapped("%s", Ui("Start or continue a level to choose its weapons.", false).c_str());
        ImGui::PopStyleColor();
        // what only works in a level, shown greyed till then
        Section("SUPPLIES");
        float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
        ImGui::BeginDisabled();
        ImGui::Button(Ui("FILL AMMUNITION").c_str(), ImVec2(bw, 0));
        ImGui::SameLine();
        ImGui::Button(Ui("FILL MEDKITS").c_str(), ImVec2(bw, 0));
        ImGui::EndDisabled();
        return;
    }
    constexpr int kColumns = 3;
    float gap = ImGui::GetStyle().ItemSpacing.x;
    float w = (ImGui::GetContentRegionAvail().x - gap * (kColumns - 1)) / kColumns;
    for (size_t i = 0; i < v.choices.size(); i++) {
        const weapons::Choice& c = v.choices[i];
        if (i % kColumns) ImGui::SameLine();
        ImGui::PushID(c.type);
        if (c.held) ImGui::PushStyleColor(ImGuiCol_Text, kHeading);  // in one of the two slots now
        if (ImGui::Button(c.label.c_str(), ImVec2(w, 0))) weapons::Give(c.type);
        if (c.held) ImGui::PopStyleColor();
        ImGui::PopID();
    }
    Section("SUPPLIES");
    if (ImGui::Button(Ui("FILL AMMUNITION").c_str(), ImVec2(w, 0))) weapons::FillAmmo();
    ImGui::SameLine();
    if (ImGui::Button(Ui("FILL MEDKITS").c_str(), ImVec2(w, 0))) weapons::FillMedkits();
    if (!v.status.empty()) {
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, kDim);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(v.status.c_str());
        ImGui::PopStyleColor();
    }
}

void Defaults() {
    g_capture = -1;
    RestoreDefaults(g_page);
}

// the panel is the cheats alone, the touch button's way to them in play; every other setting is in the game's own
// options menu
void DrawTitle(const char* caption) {
    std::string title = Ui(caption);
    float title_pad = (ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(title.c_str()).x) * 0.5f;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(title_pad, 0.0f));
    ImGui::TextUnformatted(title.c_str());
}

// the hint line, then Back and Defaults on the right
void DrawFooter(float em) {
    ImGui::Separator();
    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    const char* hint = "";
    if (g_capture >= 0) hint = "Press a key or mouse button to bind, Escape cancels";
    else if (g_page == kKeyboardPage && g_hovered_box >= 0) hint = "Right click or Delete clears the key";
    else if (g_page == kCheatsPage) hint = "A weapon replaces the one not in hand, gold names are held";
    ImGui::TextUnformatted(Ui(hint, false).c_str());
    ImGui::PopStyleColor();
    float bw = em * 8;
    float buttons_pad = ImGui::GetContentRegionAvail().x - bw * 2 - ImGui::GetStyle().ItemSpacing.x;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(buttons_pad, 0.0f));
    if (ImGui::Button(Ui("Back", false).c_str(), ImVec2(bw, 0))) ToggleMenu();
    ImGui::SameLine();
    if (ImGui::Button(Ui("Defaults", false).c_str(), ImVec2(bw, 0))) Defaults();
}

// in the rows' child: a finger dragged up or down scrolls them as a phone's lists do, then glides a little when it
// lifts. Past half an em the press is the scroll's, so the row or weapon it came down on is not clicked
void DragScroll(float em) {
    constexpr float kFriction = 6.0f;  // of the glide's speed lost a second
    static bool dragging = false;
    static float glide = 0;  // pixels a second
    ImGuiIO& io = ImGui::GetIO();
    // the rows, not the scrollbar beside them: that drags as it always did
    bool inside = ImGui::GetCurrentWindow()->InnerRect.Contains(io.MouseClickedPos[0]);
    if (ImGui::IsMouseClicked(0)) {
        dragging = false;
        glide = 0;
    }
    if (ImGui::IsMouseDown(0) && inside) {
        if (!dragging && std::fabs(ImGui::GetMouseDragDelta(0).y) > em * 0.5f) dragging = true;
        if (!dragging) return;
        ImGui::SetScrollY(ImGui::GetScrollY() - io.MouseDelta.y);
        if (io.DeltaTime > 0) glide = (glide - io.MouseDelta.y / io.DeltaTime) * 0.5f;  // smoothed over frames
        ImGui::ClearActiveID();
        return;
    }
    dragging = false;
    if (std::fabs(glide) < em) {
        glide = 0;
        return;
    }
    ImGui::SetScrollY(ImGui::GetScrollY() + glide * io.DeltaTime);
    glide *= std::max(0.0f, 1.0f - kFriction * io.DeltaTime);
}

// blackquest (user): the first launch's setup, a card at a time on the panel beside the title before the first
// level: standing or seated, the height (standing only), turning. Skippable; VR SETTINGS' FIRST LAUNCH SETUP shows it
// again. Each choice is saved as it's made
int g_setup_step = 0;

bool SetupButton(const char* label, bool on, float w, float em) {
    ImGui::PushStyleColor(ImGuiCol_Button, on ? ImVec4(0.45f, 0.36f, 0.12f, 1.0f) : ImVec4(0.15f, 0.15f, 0.15f, 1.0f));
    bool pressed = ImGui::Button(label, ImVec2(w, em * 3.0f));
    ImGui::PopStyleColor();
    return pressed;
}

void SetupText(const char* text, bool dim = false) {
    if (dim) ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    if (dim) ImGui::PopStyleColor();
}

void DrawSetup(float em) {
    auto& o = ::game::Opt();
    constexpr int kSteps = 3;
    char head[48];
    std::snprintf(head, sizeof(head), "SETUP  %d / %d", g_setup_step + 1, kSteps);
    DrawTitle(head);
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, em * 0.6f));
    float w = ImGui::GetContentRegionAvail().x, half = w * 0.5f - em * 0.3f, third = w / 3.0f - em * 0.4f;
    switch (g_setup_step) {
        case 0:
            SetupText("WELCOME TO BLACKQUEST. HOW WILL YOU PLAY?");
            SetupText("Seated keeps the view at standing height, and crouching is a button rather than ducking.", true);
            ImGui::Dummy(ImVec2(0, em));
            if (SetupButton("STANDING", !o.vr_seated, half, em)) {
                o.vr_seated = false;
                Changed();
                g_setup_step = 1;
            }
            ImGui::SameLine();
            if (SetupButton("SEATED", o.vr_seated, half, em)) {
                o.vr_seated = true;
                Changed();
                g_setup_step = 2;
            }
            break;
        case 1: {
            SetupText("STAND UP STRAIGHT AND LOOK AHEAD, THEN PRESS SET HEIGHT.");
            SetupText("Your height places the view and the hands, and sets where crouching by ducking begins.", true);
            ImGui::Dummy(ImVec2(0, em));
            bool done = ::game::VrStandingHeight() > 0;
            if (SetupButton(done ? "SET AGAIN" : "SET HEIGHT", !done, half, em)) {
                ::game::VrCalibrateHeight();
                Changed();
            }
            ImGui::SameLine();
            if (SetupButton("NEXT", done, half, em)) g_setup_step = 2;
            if (done) SetupText("HEIGHT SET.");
            break;
        }
        default: {
            SetupText("HOW SHOULD THE RIGHT STICK TURN YOU?");
            SetupText("Smooth turns as the game does; snap turns jump by a step, easier on the stomach.", true);
            ImGui::Dummy(ImVec2(0, em));
            constexpr uint32_t kTurns[] = {0, 30, 45};
            constexpr const char* kNames[] = {"SMOOTH", "SNAP 30", "SNAP 45"};
            for (int i = 0; i < 3; i++) {
                if (i) ImGui::SameLine();
                if (SetupButton(kNames[i], o.vr_snap_turn == kTurns[i], third, em)) {
                    o.vr_snap_turn = kTurns[i];
                    Changed();
                }
            }
            if (!o.vr_snap_turn) {
                ImGui::Dummy(ImVec2(0, em * 0.4f));
                char speed[48];
                std::snprintf(speed, sizeof(speed), "TURN SPEED  %u%%", o.vr_turn_speed);
                if (ImGui::Button("-", ImVec2(em * 3, em * 2)) && o.vr_turn_speed > 50) o.vr_turn_speed -= 25, Changed();
                ImGui::SameLine();
                ImGui::TextUnformatted(speed);
                ImGui::SameLine();
                if (ImGui::Button("+", ImVec2(em * 3, em * 2)) && o.vr_turn_speed < 200) o.vr_turn_speed += 25, Changed();
            }
            ImGui::Dummy(ImVec2(0, em * 0.6f));
            if (SetupButton("FINISH", true, w, em)) {
                o.vr_setup_done = true;
                g_setup_step = 0;
                Changed();
                LOGR("vr setup: done (%s, turn %u, speed %u)", o.vr_seated ? "seated" : "standing", o.vr_snap_turn,
                     o.vr_turn_speed);
            }
            break;
        }
    }
    // back a card, or skip it all (the settings have every choice)
    ImGui::SetCursorPosY(ImGui::GetWindowHeight() - em * 4.2f);
    ImGui::Separator();
    if (g_setup_step > 0) {
        if (ImGui::Button("BACK", ImVec2(em * 8, em * 2.2f)))
            g_setup_step = g_setup_step == 2 && o.vr_seated ? 0 : g_setup_step - 1;
        ImGui::SameLine();
    }
    ImGui::SetCursorPosX(ImGui::GetWindowWidth() - em * 10.6f);
    if (ImGui::Button("SKIP SETUP", ImVec2(em * 9, em * 2.2f))) {
        o.vr_setup_done = true;
        g_setup_step = 0;
        Changed();
        LOGR("vr setup: skipped");
    }
}

void DrawPanel() {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    float em = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    // within the panel's image (user 2026-11-26: its bottom was cut off; what's more scrolls)
    ImGui::SetNextWindowSize(ImVec2(std::min(em * 50, vp->Size.x - 4), std::min(em * 32, vp->Size.y - 4)), ImGuiCond_Always);
    for (const auto& [col, color] : kPanelColors) ImGui::PushStyleColor(col, color);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 2.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em * 1.6f, em * 1.2f));
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                                        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar;
    const bool open = ImGui::Begin("##settings", nullptr, kFlags);
    if (open && xr::Active() && !::game::Opt().vr_setup_done) {
        DrawSetup(em);  // the first launch's cards, until done or skipped
    } else if (std::string tag; open && [&] {
                   static std::vector<std::string> ch;
                   const bool offered = host::UpdateOffer(tag, ch);
                   xr::SetPanelFront(offered || host::Updating());  // (and its progress)
                   if (!offered) return false;
                   // (user 2026-12-18) the update asked, in front: what's new, then UPDATE NOW or LATER. Solid
                   // behind it (the menu showed through)
                   {
                       const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
                       ImGui::GetWindowDrawList()->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), IM_COL32(12, 13, 15, 250));
                   }
                   // this platform's lines (not the Quest's), their "All: " / "PCVR / Steam Frame: " prefix dropped
                   std::vector<std::string> mine;
                   for (const std::string& l : ch) {
                       const size_t colon = l.find(": ");
                       const std::string who = colon == std::string::npos || colon > 24 ? "" : l.substr(0, colon);
                       if (who.find("Quest") != std::string::npos && who.find("PCVR") == std::string::npos) continue;
                       mine.push_back(who.empty() ? l : l.substr(colon + 2));
                   }
                   ch.swap(mine);
                   std::string head = "BLACK XR " + tag + " IS OUT";
                   DrawTitle(head.c_str());
                   ImGui::Separator();
                   ImGui::Dummy(ImVec2(0, em * 0.4f));
                   SetupText("WHAT'S NEW");
                   const size_t shown = std::min<size_t>(ch.size(), 8);
                   for (size_t i = 0; i < shown; i++) SetupText(("- " + ch[i]).c_str(), true);
                   if (ch.size() > shown) SetupText(("...and " + std::to_string(ch.size() - shown) + " more").c_str(), true);
                   if (ch.empty()) SetupText("A newer version is ready.", true);
                   ImGui::Dummy(ImVec2(0, em * 0.6f));
                   SetupText("It rebuilds here in a few minutes and starts again by itself.", true);
                   ImGui::Dummy(ImVec2(0, em * 0.6f));
                   const float half = ImGui::GetContentRegionAvail().x * 0.5f - em * 0.3f;
                   if (SetupButton("UPDATE NOW", true, half, em)) host::StartUpdate();
                   ImGui::SameLine();
                   if (SetupButton("LATER", false, half, em)) host::DismissUpdate();
                   return true;
               }()) {
        // (drawn above)
    } else if (std::string what; open && host::UpdateState(what) != -1) {
        // the update (pcvr): on the room's TV (room.cpp), its progress
        const int pct = host::UpdateState(what);
        {
            const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();  // (solid: the menu showed through)
            ImGui::GetWindowDrawList()->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), IM_COL32(12, 13, 15, 250));
        }
        DrawTitle("UPDATING BLACK XR");
        ImGui::TextWrapped("%s", what.c_str());
        if (pct >= 0) ImGui::ProgressBar(std::min(pct, 100) / 100.0f, ImVec2(-1, em * 1.6f));
        if (pct == -2 && ImGui::Button("Try again", ImVec2(-1, em * 2.4f))) host::StartUpdate();
    } else if (open && xr::Active() && game::VrCoopBelow()) {
        game::VrCoopBelowPanel(em);
    } else if (open) {
        DrawTitle("CHEATS");  // (the VR settings are the game's options' pages now)
        // (a Quest: an update's notice, here since an Android dialog isn't seen in the headset)
        if (std::string notice = UpdateNotice(); !notice.empty())
            ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "%s", notice.c_str());
        // (pcvr: rebuilt from here by the Builder, then restarted)
        if (host::CanUpdateHere() && ImGui::Button("Update now", ImVec2(-1, ImGui::GetFrameHeight() * 1.4f))) host::StartUpdate();
        // (user 2026-12-09: the panel keeps only what the game's menus haven't: the cheats used in a mission, the guns,
        // the dev tools. Co-op is the title menu's CO-OP page now, its tab gone; dev_coop_tab still opens it)
        static const int tab = std::filesystem::exists(ExeDir() / "dev_coop_tab") ? 1 : 0;
        ImGui::Separator();
        float footer = ImGui::GetTextLineHeightWithSpacing() + ImGui::GetFrameHeightWithSpacing() + em;
        // a scrollbar a thumb can take, not the desktop's thin one
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, em * 1.4f);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, em * 2.5f);
        ImGui::BeginChild("##rows", ImVec2(0, -footer), ImGuiChildFlags_NavFlattened);
        DragScroll(em);
        {
            // the right stick scrolls the rows (user 2026-12-02): past a small dead zone, faster the further it's
            // pushed, up to about 30 lines a second
            xr::MenuInput mi{};
            if (xr::Active() && xr::MenuControls(mi) && std::fabs(mi.right_y) > 0.15f) {
                const float s = (std::fabs(mi.right_y) - 0.15f) / 0.85f;
                const float by = std::copysign(s * s, mi.right_y) * em * 40 * ImGui::GetIO().DeltaTime;
                ImGui::SetScrollY(std::clamp(ImGui::GetScrollY() - by, 0.0f, ImGui::GetScrollMaxY()));
            }
        }
        g_hovered_box = -1;
        if (tab == 1) {
            game::VrCoopTab(em);
        } else {
            if (g_page == kCheatsPage && onslaught::CheatsOff()) {
                ImGui::TextWrapped("%s", Ui("CHEATS ARE OFF IN ONSLAUGHT", false).c_str());
            } else {
                DrawRows(g_page);
                if (g_page == kCheatsPage) DrawWeapons();
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar(3);
        DrawFooter(em);
    }
    ImGui::End();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(int(std::size(kPanelColors)));
}

// the window's display's refresh rate, 0 when unreadable
uint32_t RefreshRate() {
    SDL_Window* w = static_cast<SDL_Window*>(Window());
    const SDL_DisplayMode* m = SDL_GetCurrentDisplayMode(w ? SDL_GetDisplayForWindow(w) : SDL_GetPrimaryDisplay());
    return m && m->refresh_rate > 1 ? uint32_t(std::lround(m->refresh_rate)) : 0;
}

// as app::Pace, at this cap
void PaceAt(uint32_t cap) {
    using clock = std::chrono::steady_clock;
    static clock::time_point next = clock::now();
    auto now = clock::now();
    if (!cap) {
        next = now;
        return;
    }
    auto period = std::chrono::nanoseconds(1000000000ull / cap);
    next += period;
    if (next < now - period) next = now;
    while (clock::now() + std::chrono::milliseconds(2) < next) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    while (clock::now() < next) std::this_thread::yield();
}

}  // namespace

void PaceFrame() {
    if (Get().fps_cap != kFpsCapRefresh) {
        Pace();
        return;
    }
    // a few under, so a variable refresh display stays in its range and vsync never waits a whole refresh
    constexpr uint32_t kRefreshMargin = 3;
    uint32_t rate = RefreshRate();
    PaceAt(rate > kRefreshMargin ? rate - kRefreshMargin : 0);
}

const rows::Row* rows::Page(int page, size_t* count) {
    if (page == kKeyboardPage) {
        *count = InputRows().size();
        return InputRows().data();
    }
    if (page == kCheatsPage) {
        *count = std::size(kCheatRows);
        return kCheatRows;
    }
    if (page == kCreditsPage) {
        *count = CreditRows().size();
        return CreditRows().data();
    }
    if (page == kTouchPage) {
        *count = std::size(kTouchRows);
        return kTouchRows;
    }
    if (page == kGeneralPage) {
        *count = std::size(kGeneralRows);
        return kGeneralRows;
    }
    if (page == kVrPage) {
        *count = std::size(kVrRows);
        return kVrRows;
    }
    if (page == kControlsPage) {
        *count = std::size(kControlsRows);
        return kControlsRows;
    }
    if (page == kVrGraphicsPage) {
        *count = std::size(kVrGraphicsRows);
        return kVrGraphicsRows;
    }
    if (page == kCoopPage) {
        *count = std::size(kCoopRows);
        if (::game::CoopOnslaught()) return ::game::Opt().coop_room_codes ? kCoopCodeOnsRows.data() : kCoopOnsRows.data();
        return ::game::Opt().coop_room_codes ? kCoopCodeRows : kCoopRows;
    }
    if (page == kOnsPage) {
        *count = std::size(kOnsRows);
        return kOnsRows;
    }
    if (page == kTitleCheatsPage) {
        *count = std::size(kTitleCheatRows);
        return kTitleCheatRows;
    }
    *count = std::size(kGraphicsRows);
    return kGraphicsRows;
}

const rows::Row* rows::Controller(size_t* count) {
    *count = std::size(kControllerRows);
    return kControllerRows;
}

std::string rows::Value(const Row& row, int step) {
    if (row.kind == Kind::Bind) return KeyText(input::Binding(size_t(row.id)));
    if (row.id == kCredit) {
        // a step on a link opens it
        const Credit* c = CreditOf(row);
        if (!c || !c->value) return " ";
        if (step && c->url) SDL_OpenURL(c->url);
        return c->value;
    }
    return RowText(row.id, step);
}

void rows::Defaults(int page) { RestoreDefaults(page); }
void rows::SetConfirm(bool confirm) { g_row_confirm = confirm; }

// the recomp's own pages share one set of defaults, too much to undo from one of them
bool rows::Restorable(int page) { return page == kKeyboardPage || page == kCheatsPage; }

// the dynamic resolution's rows while it is on, RENDER RESOLUTION while it is off
bool rows::Enabled(const Row& row) {
    if (row.kind != Kind::Value) return true;
    bool dynamic = game::Opt().dynamic_resolution;
    switch (row.id) {
        case kRenderResolution: return !dynamic;
        case kDynamicTarget:
        case kDynamicMin:
        case kDynamicMax:
        case kDynamicHold: return dynamic;
        default: return true;
    }
}

bool rows::Opens(const Row& row) {
    // the credits' rows have no arrows: the links open, the rest do nothing
    return row.kind == Kind::Value && (row.id == kTouchEdit || row.id == kCheckUpdates || row.id == kCredit ||
                                         row.id == kOnsBest || row.id == kOnsGo);
}

bool rows::Big(const Row& row) { return row.kind == Kind::Value && row.id == kOnsGo; }

bool MenuOpen() { return g_open.load(std::memory_order_relaxed); }

// in the headset the panel comes and goes with the game's own menus (vr_body.cpp), beside them on a swapchain of
// its own, drawn in a pass of its own (vulkan.cpp)
void SetMenuOpen(bool open) {
    if (open != g_open.exchange(open, std::memory_order_relaxed)) g_capture = -1;
}
std::atomic<bool> g_panel_pass{false};
void SetPanelPass(bool on) { g_panel_pass.store(on, std::memory_order_relaxed); }

bool Capturing() { return g_capture >= 0; }

void ToggleMenu() {
    bool open = !MenuOpen();
    g_open.store(open, std::memory_order_relaxed);
    g_capture = -1;
    if (open) input::ReleaseCursor();
}

void DrawUi(double fps) {
    game::g_fps = float(fps);
    ImGuiIO& io = ImGui::GetIO();
    if (MenuOpen()) io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
    else io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    io.KeyRepeatRate = 0.1f;  // held arrows step ten times a second, ImGui's twenty is too fast for settings
    // scale the font with the output height
    io.FontGlobalScale = std::max(1.0f, io.DisplaySize.y / 720.0f);
    // the headset's settings panel (a 1920x1080 image): the text kept at the size it's been seen at (laid out at the
    // eye images' 1760 high till 2026-12-02, which put its cursor off the laser's end)
    if (xr::Active() && g_panel_pass.load(std::memory_order_relaxed)) io.FontGlobalScale = 1760.0f / 720.0f;
    if (MenuOpen() && (!xr::Active() || g_panel_pass.load(std::memory_order_relaxed))) {
        PollCapture();
        DrawPanel();
    } else if (!MenuOpen()) {
        ::game::VrTotestUi();  // the test checklist's card, in its own pass (nothing otherwise)
    }
}

}  // namespace app
