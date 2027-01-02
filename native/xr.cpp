// BlackQuest: OpenXR on Horizon OS. Phase 1 shows the game's finished frame on a quad ("theater mode"): no
// stereo yet, the runtime composites the quad in an empty dark space and handles head tracking, reprojection and
// recentering itself. Everything here runs on the Vulkan render thread except ApplyPad (game thread), Shutdown
// (sdl's thread) and the watch thread, which reads the runtime's events while the game is paused and draws nothing.
#include "perf_frame.h"
#include "xr.h"
#include "room.h"

#ifdef __ANDROID__
#include <jni.h>
#include <unistd.h>
#endif
#include <vulkan/vulkan.h>

// desktop: vulkan_enable2 needs no window-system platform, so none is defined there
#ifdef __ANDROID__
#define XR_USE_PLATFORM_ANDROID
#endif
#define XR_USE_GRAPHICS_API_VULKAN
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
// (the steam runtime's openxr, 1.1.47, is older than this extension: the frame's build stopped here, v0.8.4 to v0.8.8)
#if !defined(XR_META_body_tracking_fidelity)
#define XR_META_BODY_TRACKING_FIDELITY_EXTENSION_NAME "XR_META_body_tracking_fidelity"
enum XrBodyTrackingFidelityMETA { XR_BODY_TRACKING_FIDELITY_LOW_META = 1, XR_BODY_TRACKING_FIDELITY_HIGH_META = 2 };
typedef XrResult(XRAPI_PTR* PFN_xrRequestBodyTrackingFidelityMETA)(XrBodyTrackerFB, const XrBodyTrackingFidelityMETA);
#endif

#if !defined(XR_META_body_tracking_calibration)
#define XR_META_BODY_TRACKING_CALIBRATION_EXTENSION_NAME "XR_META_body_tracking_calibration"
#define XR_TYPE_BODY_TRACKING_CALIBRATION_INFO_META XrStructureType(1000283002)
#define XR_TYPE_BODY_TRACKING_CALIBRATION_STATUS_META XrStructureType(1000283003)
struct XrBodyTrackingCalibrationStatusMETA { XrStructureType type; void* next; int32_t status; };
struct XrBodyTrackingCalibrationInfoMETA { XrStructureType type; const void* next; float bodyHeight; };
typedef XrResult(XRAPI_PTR* PFN_xrSuggestBodyTrackingCalibrationOverrideMETA)(XrBodyTrackerFB, const XrBodyTrackingCalibrationInfoMETA*);
typedef XrResult(XRAPI_PTR* PFN_xrResetBodyTrackingCalibrationMETA)(XrBodyTrackerFB);
#endif

#include <SDL3/SDL.h>
#include <SDL3/SDL_system.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>

#include "common/options.h"
#include "app/app.h"
#include "common/menu.h"
#include "core/input.h"
#include "core/log.h"
#include "kernel/kernel.h"
#ifdef __ANDROID__
#include "host.h"  // (BodyTrackingAllowed)
#endif

namespace stereo {
bool LeanHere(char part);  // vulkan.cpp
}

namespace xr {

namespace {

// the virtual screen: 16:9 (the game's widescreen picture; 4:3 is pillarboxed inside it), 3.2 m wide, 2.6 m out
// at eye height. about 63 degrees across: a big cinema screen, not a wall
constexpr uint32_t kScreenW = kScreenPxW;
constexpr uint32_t kScreenH = 1080;
constexpr float kScreenMetres = 3.2f;
constexpr float kScreenDistance = 2.6f;

XrInstance g_instance = XR_NULL_HANDLE;
XrSystemId g_system = XR_NULL_SYSTEM_ID;
// body tracking (XR_FB_body_tracking; XR_META_body_tracking_fidelity: high, the Quest 3's cameras on the arms): the
// elbows (the lower arms' joints) in local space, for the arms' solver (vr_gun.cpp VrTrackedElbow). VR SETTINGS,
// ELBOW TRACKING turns it off. The Quest asks the player's leave first (com.oculus.permission.BODY_TRACKING)
bool g_body_ext = false, g_fidelity_ext = false, g_body_failed = false;
XrBodyTrackerFB g_body = XR_NULL_HANDLE;
PFN_xrCreateBodyTrackerFB g_body_create = nullptr;
PFN_xrDestroyBodyTrackerFB g_body_destroy = nullptr;
PFN_xrLocateBodyJointsFB g_body_locate = nullptr;
// the runtime gives no joint till it has measured the player by itself (4 min 20 s of play once, user 2026-12-30): told a
// height it needn't (XR_META_body_tracking_calibration)
PFN_xrSuggestBodyTrackingCalibrationOverrideMETA g_body_suggest = nullptr;
bool g_calib_ext = false;
XrSpace g_body_floor = XR_NULL_HANDLE, g_body_head = XR_NULL_HANDLE;  // the stage and the view, for that height
std::mutex g_elbow_lock;
float g_elbow[2][3], g_shoulder[2][3];
int64_t g_elbow_ms[2] = {}, g_shoulder_ms[2] = {};
float g_dev_elbow[2][6];  // (coop_control.cpp elbows: each arm's elbow and shoulder, for the tests)
std::atomic<bool> g_dev_elbows{false};
XrSession g_session = XR_NULL_HANDLE;
XrSpace g_local = XR_NULL_HANDLE;
#ifndef __ANDROID__
// pcvr / steam frame: the head's height read from the floor (stage space), not from local space, whose origin
// steamvr puts at the head and moves on every recentre (the dashboard, the overlay): there the head read ~0 m and a
// recentre left the highest head seen 0.44 m over it, a crouch held for good (the crouch button held: slow walking)
XrSpace g_stage = XR_NULL_HANDLE, g_view_space = XR_NULL_HANDLE;
#endif
std::atomic<bool> g_height_rebased{false};  // the space heights are read in moved: the body's standing height redone
XrSwapchain g_screen = XR_NULL_HANDLE;
std::vector<VkImage> g_images;
// stereo (phase 2): a swapchain per eye at the runtime's recommended size; ScreenImages is then both eyes' images,
// the left eye's first
XrSwapchain g_eye_chain[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE};
uint32_t g_eye_images = 0;
uint32_t g_screen_made = 0;    // times the quad screen was created (a new one holds no picture)
uint32_t g_screen_images = 0;  // the quad screen's, after both eyes' in g_images
// the settings panel's swapchain (user: beside the pause menu and the title's menus, no button combo): its images
// last in g_images, from g_panel_first
XrSwapchain g_panel = XR_NULL_HANDLE;
bool g_refresh_ext = false;  // XR_FB_display_refresh_rate enabled
bool g_perf_ext = false, g_thread_ext = false, g_layer_ext = false;  // XR_EXT_performance_settings, XR_KHR_android_thread_settings (Quest)
size_t g_panel_first = SIZE_MAX;
VkExtent2D g_eye_extent{};
VkExtent2D g_eye_room{};       // the eyes' images, bigger with Lean 'x'
VkExtent2D g_eye_rect[2] = {};  // what of them holds the picture
// the views the frame being drawn is drawn with (located a frame ahead: draws run before the present that waits
// for the headset), and the ones just located for the next. the layer says which pose the pixels were drawn for,
// the compositor reprojects the rest
XrView g_render_views[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
XrView g_next_views[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
// the head's height in local space, latest located, for the game thread (vr_body.cpp)
std::atomic<float> g_head_y{0};
std::atomic<float> g_local_origin{0};      // local space's origin over the floor (desktop, stage space)
std::atomic<bool> g_local_origin_ok{false};
std::atomic<float> g_head_yaw{0}, g_head_pitch{0};
std::atomic<bool> g_dev_view{false};
std::atomic<float> g_dev_yaw{0}, g_dev_pitch{0};
XrQuaternionf g_real_q[2] = {{0, 0, 0, 1}, {0, 0, 0, 1}};  // (the dev view: the headset's own, given at the end)
std::atomic<bool> g_head_valid{false};
bool g_views_valid = false;
VkFormat g_view_format = VK_FORMAT_R8G8B8A8_UNORM;
XrSessionState g_state = XR_SESSION_STATE_UNKNOWN;
std::atomic<uint32_t> g_no_render{0};  // frames the runtime said not to render (FrameReport)
std::atomic<int64_t> g_period_ns{0};
std::atomic<int64_t> g_short_until{0};  // steady clock ns: Short()
int g_eyes_drawn = 3;  // render thread: the eyes drawn this frame (1 left, 2 right), SetEyesDrawn
XrView g_shown_views[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};  // each eye's picture: the views it was drawn from
bool g_shown_ok[2] = {};  // the display's frame period, from xrWaitFrame (dynamic resolution's target)
std::atomic<uint32_t> g_wait_us{0}, g_worst_us{0}, g_slow{0};  // xrWaitFrame's hold, the longest gap, gaps > 21 ms
bool g_running = false;
bool g_frame_begun = false;
XrTime g_display_time = 0;
// one owner of the session at a time: the render thread from BeginFrame to EndFrame, else the watch thread or
// Shutdown. paused in the background the game presents nothing, and a runtime asking us to stop or quit then
// would wait on us forever (the first headset run needed a force close)
std::timed_mutex g_session_lock;
bool g_frame_locked = false;  // render thread

PFN_xrGetVulkanGraphicsRequirements2KHR g_requirements = nullptr;
PFN_xrCreateVulkanInstanceKHR g_create_instance = nullptr;
PFN_xrGetVulkanGraphicsDevice2KHR g_graphics_device = nullptr;
PFN_xrCreateVulkanDeviceKHR g_create_device = nullptr;

// input: one action per control, left and right hand as subaction paths where both have it
XrActionSet g_set = XR_NULL_HANDLE;
XrPath g_hand[2] = {XR_NULL_PATH, XR_NULL_PATH};  // left, right
XrAction g_stick = XR_NULL_HANDLE, g_trigger = XR_NULL_HANDLE, g_grip = XR_NULL_HANDLE, g_thumb = XR_NULL_HANDLE;
XrAction g_a = XR_NULL_HANDLE, g_b = XR_NULL_HANDLE, g_x = XR_NULL_HANDLE, g_y = XR_NULL_HANDLE;
XrAction g_menu = XR_NULL_HANDLE;
// capacitive touch, for the hands' fingers: the thumb on anything (rest, stick, face buttons), the index on the trigger
XrAction g_thumb_touch = XR_NULL_HANDLE, g_trigger_touch = XR_NULL_HANDLE;
XrAction g_pose = XR_NULL_HANDLE;  // grip poses, for the gestures (vr_body.cpp)
XrSpace g_hand_space[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE};
XrAction g_aim = XR_NULL_HANDLE;  // aim poses: where the gun in the hand points (vr_gun.cpp)
XrSpace g_aim_space[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE};
XrAction g_haptic = XR_NULL_HANDLE;
std::atomic<uint32_t> g_rumble{0};  // left << 16 | right, the game's last, sent by the render thread
std::atomic<uint32_t> g_pulse[2];   // a buzz asked for: amplitude (0..255) << 16 | milliseconds
std::atomic<bool> g_left_grip_taken{false};  // the left grip holds the gun, not the white button

// what the controllers last said, for the game thread
struct Controls {
    bool live = false;  // session focused and synced: else the pad gets nothing from us
    float stick[2][2] = {};
    float trigger[2] = {};
    float grip[2] = {};
    bool thumb[2] = {};
    bool thumb_touch[2] = {}, trigger_touch[2] = {};
    bool a = false, b = false, x = false, y = false, menu = false;
    // local space, metres and metres a second: the hands' grips and the head's middle
    bool hand_ok[2] = {};
    float hand[2][3] = {}, hand_vel[2][3] = {};
    bool aim_ok[2] = {};
    float aim[2][4] = {};
    float aim_pos[2][3] = {};  // the aim pose's origin (the menu's pointer)
    bool head_ok = false;
    float head[3] = {};
};
std::mutex g_controls_lock;
Controls g_controls;
// the hands steadied (user 2027-01-01: "smooth the guns in the hands so there's not so much jiggle and it's not moving with
// every little heart beat"): each pose follows the controller's with a cutoff that grows with the square of how far behind it
// is, so a still hand's tremble is taken out and a real move passes at once (a turn of 20 degrees a second 0.3 behind, a
// flick nothing). kSteady: the cutoff at rest (Hz), and its growth per degree squared; kSteadyReach metres count as a degree
constexpr float kSteady[2][2] = {{1.6f, 45.0f}, {0.7f, 18.0f}}, kSteadyBoth = 0.55f, kSteadyReach = 0.004f;
struct Steadied {
    bool ok = false;
    float pos[3] = {}, aim[4] = {0, 0, 0, 1}, raw_pos[3] = {}, raw_aim[4] = {0, 0, 0, 1};
};
bool g_dev_hands_on = false;  // under g_controls_lock
Hand g_dev_hands[2];
Steadied g_steadied[2];
std::atomic<int> g_steady_level[2]{};  // the level, + 4 with both hands on the gun
float g_tremble = 0, g_jitter[2] = {}, g_behind = 0;  // (tests)
int g_jitter_n = 0;
// the quad imgui was last shown on (the theater screen or the settings panel), for the pointer. render thread
XrPosef g_ui_pose{{0, 0, 0, 1}, {0, 0, 0}};
XrExtent2Df g_ui_size{};
// the test checklist's card as last shown (size 0: not shown). render thread
constexpr float kCardMetres = 0.17f, kTipMetres = 0.15f;
XrPosef g_card_pose{{0, 0, 0, 1}, {0, 0, 0}};
XrExtent2Df g_card_size{};
// the partners' name tags (SetTags): where each is in local space and how wide, this frame
float g_tag_at[kMaxTags][3];
float g_tag_width[kMaxTags];
int g_tag_count = 0;

const char* ResultName(XrResult r) {
    static char buf[XR_MAX_RESULT_STRING_SIZE];
    if (g_instance && xrResultToString(g_instance, r, buf) == XR_SUCCESS) return buf;
    std::snprintf(buf, sizeof(buf), "%d", int(r));
    return buf;
}

// a call that must work: the log names it and what the runtime said
#define XR_OK(call)                                              \
    do {                                                         \
        XrResult _r = (call);                                    \
        if (XR_FAILED(_r)) {                                     \
            LOGE("xr: %s failed (%s)", #call, ResultName(_r));   \
            return false;                                        \
        }                                                        \
    } while (0)

template <typename F>
bool Proc(const char* name, F& out) {
    PFN_xrVoidFunction f = nullptr;
    if (XR_FAILED(xrGetInstanceProcAddr(g_instance, name, &f)) || !f) {
        LOGE("xr: no %s", name);
        return false;
    }
    out = reinterpret_cast<F>(f);
    return true;
}

XrPath Path(const char* s) {
    XrPath p = XR_NULL_PATH;
    xrStringToPath(g_instance, s, &p);
    return p;
}

bool MakeAction(const char* name, const char* label, XrActionType type, bool both, XrAction& out) {
    XrActionCreateInfo ci{XR_TYPE_ACTION_CREATE_INFO};
    std::strncpy(ci.actionName, name, XR_MAX_ACTION_NAME_SIZE - 1);
    std::strncpy(ci.localizedActionName, label, XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
    ci.actionType = type;
    if (both) {
        ci.countSubactionPaths = 2;
        ci.subactionPaths = g_hand;
    }
    XR_OK(xrCreateAction(g_set, &ci, &out));
    return true;
}

bool CreateActions() {
    XrActionSetCreateInfo si{XR_TYPE_ACTION_SET_CREATE_INFO};
    std::strcpy(si.actionSetName, "gameplay");
    std::strcpy(si.localizedActionSetName, "Gameplay");
    XR_OK(xrCreateActionSet(g_instance, &si, &g_set));
    g_hand[0] = Path("/user/hand/left");
    g_hand[1] = Path("/user/hand/right");
    if (!MakeAction("stick", "Thumbstick", XR_ACTION_TYPE_VECTOR2F_INPUT, true, g_stick) ||
        !MakeAction("trigger", "Trigger", XR_ACTION_TYPE_FLOAT_INPUT, true, g_trigger) ||
        !MakeAction("grip", "Grip", XR_ACTION_TYPE_FLOAT_INPUT, true, g_grip) ||
        !MakeAction("thumb", "Thumbstick click", XR_ACTION_TYPE_BOOLEAN_INPUT, true, g_thumb) ||
        !MakeAction("a", "A", XR_ACTION_TYPE_BOOLEAN_INPUT, false, g_a) ||
        !MakeAction("b", "B", XR_ACTION_TYPE_BOOLEAN_INPUT, false, g_b) ||
        !MakeAction("x", "X", XR_ACTION_TYPE_BOOLEAN_INPUT, false, g_x) ||
        !MakeAction("y", "Y", XR_ACTION_TYPE_BOOLEAN_INPUT, false, g_y) ||
        !MakeAction("menu", "Menu", XR_ACTION_TYPE_BOOLEAN_INPUT, false, g_menu) ||
        !MakeAction("thumb_touch", "Thumb resting", XR_ACTION_TYPE_BOOLEAN_INPUT, true, g_thumb_touch) ||
        !MakeAction("trigger_touch", "Finger on trigger", XR_ACTION_TYPE_BOOLEAN_INPUT, true, g_trigger_touch) ||
        !MakeAction("grip_pose", "Hand", XR_ACTION_TYPE_POSE_INPUT, true, g_pose) ||
        !MakeAction("aim_pose", "Aim", XR_ACTION_TYPE_POSE_INPUT, true, g_aim) ||
        !MakeAction("haptic", "Rumble", XR_ACTION_TYPE_VIBRATION_OUTPUT, true, g_haptic))
        return false;
    // the touch profile: quest 3's touch plus controllers take it too
    const std::pair<XrAction, const char*> map[] = {
        {g_stick, "/user/hand/left/input/thumbstick"},          {g_stick, "/user/hand/right/input/thumbstick"},
        {g_trigger, "/user/hand/left/input/trigger/value"},     {g_trigger, "/user/hand/right/input/trigger/value"},
        {g_grip, "/user/hand/left/input/squeeze/value"},        {g_grip, "/user/hand/right/input/squeeze/value"},
        {g_thumb, "/user/hand/left/input/thumbstick/click"},    {g_thumb, "/user/hand/right/input/thumbstick/click"},
        {g_a, "/user/hand/right/input/a/click"},                {g_b, "/user/hand/right/input/b/click"},
        {g_x, "/user/hand/left/input/x/click"},                 {g_y, "/user/hand/left/input/y/click"},
        {g_menu, "/user/hand/left/input/menu/click"},
        {g_thumb_touch, "/user/hand/left/input/thumbrest/touch"},  {g_thumb_touch, "/user/hand/right/input/thumbrest/touch"},
        {g_thumb_touch, "/user/hand/left/input/thumbstick/touch"}, {g_thumb_touch, "/user/hand/right/input/thumbstick/touch"},
        {g_thumb_touch, "/user/hand/left/input/x/touch"},          {g_thumb_touch, "/user/hand/left/input/y/touch"},
        {g_thumb_touch, "/user/hand/right/input/a/touch"},         {g_thumb_touch, "/user/hand/right/input/b/touch"},
        {g_trigger_touch, "/user/hand/left/input/trigger/touch"},  {g_trigger_touch, "/user/hand/right/input/trigger/touch"},
        {g_pose, "/user/hand/left/input/grip/pose"},            {g_pose, "/user/hand/right/input/grip/pose"},
        {g_aim, "/user/hand/left/input/aim/pose"},              {g_aim, "/user/hand/right/input/aim/pose"},
        {g_haptic, "/user/hand/left/output/haptic"},            {g_haptic, "/user/hand/right/output/haptic"},
    };
    std::vector<XrActionSuggestedBinding> b;
    for (const auto& [action, path] : map) b.push_back({action, Path(path)});
    XrInteractionProfileSuggestedBinding sb{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    sb.interactionProfile = Path("/interaction_profiles/oculus/touch_controller");
    sb.countSuggestedBindings = uint32_t(b.size());
    sb.suggestedBindings = b.data();
    XR_OK(xrSuggestInteractionProfileBindings(g_instance, &sb));
    // pcvr / steam frame: the index and simple profiles too, only their own paths; a runtime that refuses one keeps
    // the touch bindings (steamvr remaps touch for other controllers anyway)
    const std::pair<XrAction, const char*> index[] = {
        {g_stick, "/user/hand/left/input/thumbstick"},          {g_stick, "/user/hand/right/input/thumbstick"},
        {g_trigger, "/user/hand/left/input/trigger/value"},     {g_trigger, "/user/hand/right/input/trigger/value"},
        {g_grip, "/user/hand/left/input/squeeze/value"},        {g_grip, "/user/hand/right/input/squeeze/value"},
        {g_thumb, "/user/hand/left/input/thumbstick/click"},    {g_thumb, "/user/hand/right/input/thumbstick/click"},
        {g_a, "/user/hand/right/input/a/click"},                {g_b, "/user/hand/right/input/b/click"},
        {g_x, "/user/hand/left/input/a/click"},                 {g_y, "/user/hand/left/input/b/click"},
        {g_menu, "/user/hand/left/input/system/click"},
        {g_thumb_touch, "/user/hand/left/input/thumbstick/touch"}, {g_thumb_touch, "/user/hand/right/input/thumbstick/touch"},
        {g_thumb_touch, "/user/hand/left/input/a/touch"},          {g_thumb_touch, "/user/hand/right/input/a/touch"},
        {g_trigger_touch, "/user/hand/left/input/trigger/touch"},  {g_trigger_touch, "/user/hand/right/input/trigger/touch"},
        {g_pose, "/user/hand/left/input/grip/pose"},            {g_pose, "/user/hand/right/input/grip/pose"},
        {g_aim, "/user/hand/left/input/aim/pose"},              {g_aim, "/user/hand/right/input/aim/pose"},
        {g_haptic, "/user/hand/left/output/haptic"},            {g_haptic, "/user/hand/right/output/haptic"},
    };
    const std::pair<XrAction, const char*> simple[] = {
        {g_trigger, "/user/hand/left/input/select/click"},  {g_trigger, "/user/hand/right/input/select/click"},
        {g_menu, "/user/hand/left/input/menu/click"},
        {g_pose, "/user/hand/left/input/grip/pose"},        {g_pose, "/user/hand/right/input/grip/pose"},
        {g_aim, "/user/hand/left/input/aim/pose"},          {g_aim, "/user/hand/right/input/aim/pose"},
        {g_haptic, "/user/hand/left/output/haptic"},        {g_haptic, "/user/hand/right/output/haptic"},
    };
    auto suggest = [&](const char* profile, const auto& list) {
        std::vector<XrActionSuggestedBinding> v;
        for (const auto& [action, path] : list) v.push_back({action, Path(path)});
        XrInteractionProfileSuggestedBinding s{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
        s.interactionProfile = Path(profile);
        s.countSuggestedBindings = uint32_t(v.size());
        s.suggestedBindings = v.data();
        XrResult r = xrSuggestInteractionProfileBindings(g_instance, &s);
        if (XR_FAILED(r)) LOGR("xr: %s not taken (%d)", profile, int(r));
    };
    suggest("/interaction_profiles/valve/index_controller", index);
    suggest("/interaction_profiles/khr/simple_controller", simple);
    XrSessionActionSetsAttachInfo ai{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    ai.countActionSets = 1;
    ai.actionSets = &g_set;
    XR_OK(xrAttachSessionActionSets(g_session, &ai));
    for (int h = 0; h < 2; h++) {
        XrActionSpaceCreateInfo sc{XR_TYPE_ACTION_SPACE_CREATE_INFO};
        sc.action = g_pose;
        sc.subactionPath = g_hand[h];
        sc.poseInActionSpace.orientation.w = 1;
        if (XR_FAILED(xrCreateActionSpace(g_session, &sc, &g_hand_space[h]))) g_hand_space[h] = XR_NULL_HANDLE;
        sc.action = g_aim;
        if (XR_FAILED(xrCreateActionSpace(g_session, &sc, &g_aim_space[h]))) g_aim_space[h] = XR_NULL_HANDLE;
    }
    return true;
}

float FloatOf(XrAction a, XrPath hand) {
    XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO, nullptr, a, hand};
    XrActionStateFloat s{XR_TYPE_ACTION_STATE_FLOAT};
    return XR_SUCCEEDED(xrGetActionStateFloat(g_session, &gi, &s)) && s.isActive ? s.currentState : 0.0f;
}

bool BoolOf(XrAction a, XrPath hand = XR_NULL_PATH) {
    XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO, nullptr, a, hand};
    XrActionStateBoolean s{XR_TYPE_ACTION_STATE_BOOLEAN};
    return XR_SUCCEEDED(xrGetActionStateBoolean(g_session, &gi, &s)) && s.isActive && s.currentState;
}

float Degrees(const float* a, const float* b) {  // between two turns (quaternions)
    const float d = std::fabs(a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]);
    const float x = a[3] * b[0] - a[0] * b[3] - a[1] * b[2] + a[2] * b[1], y = a[3] * b[1] - a[1] * b[3] - a[2] * b[0] + a[0] * b[2],
                z = a[3] * b[2] - a[2] * b[3] - a[0] * b[1] + a[1] * b[0];
    return 2 * std::atan2(std::sqrt(x * x + y * y + z * z), d) * 57.2958f;  // (acos has no small angles)
}
// once a frame, g_controls_lock held: the hands' poses steadied on from the last frame's
void SteadyHands() {
    using clock = std::chrono::steady_clock;
    static clock::time_point last{};
    const auto now = clock::now();
    const float dt = std::chrono::duration<float>(now - last).count();
    last = now;
    for (int h = 0; h < 2; h++) {
        Steadied& s = g_steadied[h];
        float pos[3], aim[4];
        if (g_dev_hands_on) {
            std::memcpy(pos, g_dev_hands[h].pos, 12), std::memcpy(aim, g_dev_hands[h].aim, 16);
            if (g_tremble > 0) {  // (a hand's: the heart's beat, and a quicker shake)
                const float t = std::fmod(std::chrono::duration<float>(now.time_since_epoch()).count(), 1000.0f) * 6.28319f;
                const float a = g_tremble * (0.6f * std::sin(t * 1.25f) + 0.3f * std::sin(t * 8.3f + float(h))) * 0.00872665f;
                const float q[4] = {aim[0], aim[1], aim[2], aim[3]};  // q · a turn about x
                aim[0] = q[0] + q[3] * a, aim[1] = q[1] + q[2] * a, aim[2] = q[2] - q[1] * a, aim[3] = q[3] - q[0] * a;
            }
        } else if (g_controls.live && g_controls.hand_ok[h] && g_controls.aim_ok[h]) {
            std::memcpy(pos, g_controls.hand[h], 12), std::memcpy(aim, g_controls.aim[h], 16);
        } else {
            s.ok = false;
            continue;
        }
        const int set = g_steady_level[h].load(std::memory_order_relaxed), level = set & 3;
        const Steadied was = s;
        std::memcpy(s.raw_pos, pos, 12), std::memcpy(s.raw_aim, aim, 16);
        const float off = Degrees(s.aim, aim);
        const float away = std::sqrt((pos[0] - s.pos[0]) * (pos[0] - s.pos[0]) + (pos[1] - s.pos[1]) * (pos[1] - s.pos[1]) +
                                     (pos[2] - s.pos[2]) * (pos[2] - s.pos[2])) / kSteadyReach;
        // (none, tracking lost and back, or a long frame: as it is)
        if (!level || !s.ok || dt > 0.1f || off > 20 || away > 50 || !std::isfinite(off + away)) {
            std::memcpy(s.pos, pos, 12), std::memcpy(s.aim, aim, 16);
        } else {
            const float firm = set & 4 ? kSteadyBoth : 1.0f;
            auto share = [&](float e) {
                return 1 - std::exp(-6.28319f * dt * firm * (kSteady[level - 1][0] + kSteady[level - 1][1] * e * e));
            };
            const float a = share(off), p = share(away);
            for (int i = 0; i < 3; i++) s.pos[i] += (pos[i] - s.pos[i]) * p;
            const float side = s.aim[0] * aim[0] + s.aim[1] * aim[1] + s.aim[2] * aim[2] + s.aim[3] * aim[3] < 0 ? -1.0f : 1.0f;
            float n = 0;
            for (int i = 0; i < 4; i++) s.aim[i] += (aim[i] * side - s.aim[i]) * a, n += s.aim[i] * s.aim[i];
            for (float& v : s.aim) v /= std::sqrt(n);
        }
        s.ok = true;
        if (h == 1 && was.ok && dt < 0.1f) {
            const float r = Degrees(was.raw_aim, aim), o = Degrees(was.aim, s.aim);
            g_jitter[0] += r * r / (dt * dt), g_jitter[1] += o * o / (dt * dt), g_jitter_n++;
            g_behind = std::max(g_behind, Degrees(s.aim, aim));
        }
    }
}

void ReadControls() {
    Controls c;
    if (g_state == XR_SESSION_STATE_FOCUSED) {
        XrActiveActionSet active{g_set, XR_NULL_PATH};
        XrActionsSyncInfo si{XR_TYPE_ACTIONS_SYNC_INFO};
        si.countActiveActionSets = 1;
        si.activeActionSets = &active;
        c.live = xrSyncActions(g_session, &si) == XR_SUCCESS;
    }
    if (c.live) {
        for (int h = 0; h < 2; h++) {
            XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO, nullptr, g_stick, g_hand[h]};
            XrActionStateVector2f v{XR_TYPE_ACTION_STATE_VECTOR2F};
            if (XR_SUCCEEDED(xrGetActionStateVector2f(g_session, &gi, &v)) && v.isActive) {
                c.stick[h][0] = v.currentState.x;
                c.stick[h][1] = v.currentState.y;
            }
            c.trigger[h] = FloatOf(g_trigger, g_hand[h]);
            c.grip[h] = FloatOf(g_grip, g_hand[h]);
            c.thumb[h] = BoolOf(g_thumb, g_hand[h]);
            c.thumb_touch[h] = BoolOf(g_thumb_touch, g_hand[h]);
            c.trigger_touch[h] = BoolOf(g_trigger_touch, g_hand[h]);
        }
        c.a = BoolOf(g_a);
        c.b = BoolOf(g_b);
        c.x = BoolOf(g_x);
        c.y = BoolOf(g_y);
        c.menu = BoolOf(g_menu);
        constexpr XrSpaceLocationFlags kPos = XR_SPACE_LOCATION_POSITION_VALID_BIT;
        for (int h = 0; h < 2 && g_local && g_display_time; h++) {
            if (!g_hand_space[h]) continue;
            XrSpaceVelocity v{XR_TYPE_SPACE_VELOCITY};
            XrSpaceLocation l{XR_TYPE_SPACE_LOCATION, &v};
            if (XR_FAILED(xrLocateSpace(g_hand_space[h], g_local, g_display_time, &l)) || !(l.locationFlags & kPos))
                continue;
            c.hand_ok[h] = true;
            c.hand[h][0] = l.pose.position.x, c.hand[h][1] = l.pose.position.y, c.hand[h][2] = l.pose.position.z;
            if (v.velocityFlags & XR_SPACE_VELOCITY_LINEAR_VALID_BIT)
                c.hand_vel[h][0] = v.linearVelocity.x, c.hand_vel[h][1] = v.linearVelocity.y,
                c.hand_vel[h][2] = v.linearVelocity.z;
        }
        for (int h = 0; h < 2 && g_local && g_display_time; h++) {
            XrSpaceLocation l{XR_TYPE_SPACE_LOCATION};
            if (!g_aim_space[h] || XR_FAILED(xrLocateSpace(g_aim_space[h], g_local, g_display_time, &l)) ||
                !(l.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT))
                continue;
            c.aim_ok[h] = true;
            c.aim[h][0] = l.pose.orientation.x, c.aim[h][1] = l.pose.orientation.y;
            c.aim[h][2] = l.pose.orientation.z, c.aim[h][3] = l.pose.orientation.w;
            c.aim_pos[h][0] = l.pose.position.x, c.aim_pos[h][1] = l.pose.position.y;
            c.aim_pos[h][2] = l.pose.position.z;
        }
        // haptics: a shot's buzz, else the game's rumble. Sent again every 80 ms as 120 ms buzzes while it lasts:
        // the quest runtime cuts an infinite duration short, which left the game's rumble mostly unfelt
        {
            using clock = std::chrono::steady_clock;
            static clock::time_point until[2], resend[2];
            static uint32_t sent = 0;
            auto now = clock::now();
            uint32_t rumble = g_rumble.load(std::memory_order_relaxed);
            bool changed = rumble != sent;
            sent = rumble;
            for (int h = 0; h < 2; h++) {
                XrHapticActionInfo hi{XR_TYPE_HAPTIC_ACTION_INFO, nullptr, g_haptic, g_hand[h]};
                XrHapticVibration vib{XR_TYPE_HAPTIC_VIBRATION};
                vib.frequency = XR_FREQUENCY_UNSPECIFIED;
                if (uint32_t p = g_pulse[h].exchange(0); p) {
                    vib.amplitude = float(p >> 16) / 255.0f;
                    vib.duration = int64_t(p & 0xFFFF) * 1000000;
                    until[h] = now + std::chrono::milliseconds(p & 0xFFFF);
                    xrApplyHapticFeedback(g_session, &hi, reinterpret_cast<XrHapticBaseHeader*>(&vib));
                    continue;
                }
                if (now < until[h]) continue;  // a buzz still running
                float amp = float(h ? rumble & 0xFFFF : rumble >> 16) / 65535.0f;
                if (amp <= 0) {
                    if (changed) xrStopHapticFeedback(g_session, &hi);
                    continue;
                }
                if (!changed && now < resend[h]) continue;
                resend[h] = now + std::chrono::milliseconds(80);
                vib.amplitude = std::min(amp, 1.0f);
                vib.duration = 120 * 1000000LL;
                xrApplyHapticFeedback(g_session, &hi, reinterpret_cast<XrHapticBaseHeader*>(&vib));
            }
        }
        if (g_views_valid) {
            c.head_ok = true;
            c.head[0] = 0.5f * (g_next_views[0].pose.position.x + g_next_views[1].pose.position.x);
            c.head[1] = 0.5f * (g_next_views[0].pose.position.y + g_next_views[1].pose.position.y);
            c.head[2] = 0.5f * (g_next_views[0].pose.position.z + g_next_views[1].pose.position.z);
        }
    }
    std::lock_guard lock(g_controls_lock);
    g_controls = c;
    SteadyHands();
}

// session lock held: everything given back to the runtime, so it never waits on a process that's gone
void Destroy() {
    if (g_session) xrDestroySession(g_session);
    if (g_instance) xrDestroyInstance(g_instance);
    g_session = XR_NULL_HANDLE;
    g_instance = XR_NULL_HANDLE;
    g_running = false;
}

// the runtime is done with us, or the player quit from the system menu. straight out from here: sdl's thread
// may be blocked on a paused activity and never see a quit event
[[noreturn]] void Quit(const char* why) {
    LOGR("xr: %s, closing the app", why);
    Destroy();
    kernel::Shutdown(0);
}

void PollEvents() {
    XrEventDataBuffer ev{XR_TYPE_EVENT_DATA_BUFFER};
    while (xrPollEvent(g_instance, &ev) == XR_SUCCESS) {
        if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            auto& sc = reinterpret_cast<XrEventDataSessionStateChanged&>(ev);
            g_state = sc.state;
            LOGR("xr: session state %d", int(g_state));
            switch (g_state) {
                case XR_SESSION_STATE_READY: {
                    XrSessionBeginInfo bi{XR_TYPE_SESSION_BEGIN_INFO};
                    bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                    XrResult r = xrBeginSession(g_session, &bi);
                    g_running = XR_SUCCEEDED(r);
                    if (!g_running) LOGE("xr: xrBeginSession failed (%s)", ResultName(r));
                    break;
                }
                case XR_SESSION_STATE_STOPPING:
                    xrEndSession(g_session);
                    g_running = false;
                    break;
                case XR_SESSION_STATE_EXITING:
                    Quit("session exiting");
                case XR_SESSION_STATE_LOSS_PENDING:
                    Quit("session lost");
                default:
                    break;
            }
        } else if (ev.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
            Quit("instance lost");
        }
#ifndef __ANDROID__
        else if (ev.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) {
            auto& rc = reinterpret_cast<XrEventDataReferenceSpaceChangePending&>(ev);
            // a recentre (or a new room setup): heights measured before it don't compare with those after
            if (rc.referenceSpaceType == XR_REFERENCE_SPACE_TYPE_STAGE || !g_stage) g_height_rebased = true;
            LOGR("xr: reference space %d recentred", int(rc.referenceSpaceType));
        }
#endif
        ev = {XR_TYPE_EVENT_DATA_BUFFER};
    }
}

}  // namespace

bool Init() {
#ifdef __ANDROID__
    JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) {
        LOGR("xr: no activity, flat");
        return false;
    }
    JavaVM* vm = nullptr;
    env->GetJavaVM(&vm);
    // the loader and the instance keep the activity: a global reference, never released (one per run)
    jobject keep = env->NewGlobalRef(activity);
    env->DeleteLocalRef(activity);

    PFN_xrInitializeLoaderKHR init_loader = nullptr;
    xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR", reinterpret_cast<PFN_xrVoidFunction*>(&init_loader));
    if (!init_loader) {
        LOGR("xr: no loader, flat");
        return false;
    }
    XrLoaderInitInfoAndroidKHR li{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
    li.applicationVM = vm;
    li.applicationContext = keep;
    if (XR_FAILED(init_loader(reinterpret_cast<XrLoaderInitInfoBaseHeaderKHR*>(&li)))) {
        LOGR("xr: loader init failed, flat");
        return false;
    }

    XrInstanceCreateInfoAndroidKHR ai{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
    ai.applicationVM = vm;
    ai.applicationActivity = keep;
    // (and the display's refresh rate, when the runtime offers it: VR SETTINGS)
    const char* exts[12] = {XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME, XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME};
    uint32_t ext_count = 2;
    const void* next = &ai;
#else
    // desktop: the system loader needs no init and the instance no activity
    const char* exts[12] = {XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME};
    uint32_t ext_count = 1;
    const void* next = nullptr;
#endif
    {
        uint32_t n = 0;
        xrEnumerateInstanceExtensionProperties(nullptr, 0, &n, nullptr);
        std::vector<XrExtensionProperties> props(n, {XR_TYPE_EXTENSION_PROPERTIES});
        xrEnumerateInstanceExtensionProperties(nullptr, n, &n, props.data());
        for (const auto& p : props)
            if (!std::strcmp(p.extensionName, XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME))
                exts[ext_count++] = XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME, g_refresh_ext = true;
            // (user 2026-12-18, blackVR's arms: MIT) the body, for the elbows where the headset sees them
            else if (!std::strcmp(p.extensionName, XR_FB_BODY_TRACKING_EXTENSION_NAME))
                exts[ext_count++] = XR_FB_BODY_TRACKING_EXTENSION_NAME, g_body_ext = true;
            else if (!std::strcmp(p.extensionName, XR_META_BODY_TRACKING_FIDELITY_EXTENSION_NAME))
                exts[ext_count++] = XR_META_BODY_TRACKING_FIDELITY_EXTENSION_NAME, g_fidelity_ext = true;
            else if (!std::strcmp(p.extensionName, XR_META_BODY_TRACKING_CALIBRATION_EXTENSION_NAME))
                exts[ext_count++] = XR_META_BODY_TRACKING_CALIBRATION_EXTENSION_NAME, g_calib_ext = true;
#ifdef __ANDROID__
            // the Quest's clocks and cores (user 2026-12-15, from the TimeSplitters 2 VR port's ideas: its CPU and
            // GPU held at sustained high, the renderer's thread marked for the compositor's scheduling)
            else if (!std::strcmp(p.extensionName, XR_EXT_PERFORMANCE_SETTINGS_EXTENSION_NAME))
                exts[ext_count++] = XR_EXT_PERFORMANCE_SETTINGS_EXTENSION_NAME, g_perf_ext = true;
            else if (!std::strcmp(p.extensionName, XR_KHR_ANDROID_THREAD_SETTINGS_EXTENSION_NAME))
                exts[ext_count++] = XR_KHR_ANDROID_THREAD_SETTINGS_EXTENSION_NAME, g_thread_ext = true;
            else if (!std::strcmp(p.extensionName, XR_FB_COMPOSITION_LAYER_SETTINGS_EXTENSION_NAME))
                exts[ext_count++] = XR_FB_COMPOSITION_LAYER_SETTINGS_EXTENSION_NAME, g_layer_ext = true;
#endif
    }
    XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO, next};
    std::strcpy(ci.applicationInfo.applicationName, "Black XR");
    ci.applicationInfo.applicationVersion = 1;
    std::strcpy(ci.applicationInfo.engineName, "XboxXBE-Recomp");
    ci.applicationInfo.apiVersion = XR_API_VERSION_1_0;
    ci.enabledExtensionCount = ext_count;
    ci.enabledExtensionNames = exts;
    // (the renderer's start tried again: the last try's instance given back first, or steamvr says LIMIT_REACHED)
    if (g_instance) Destroy();
    XrResult r = xrCreateInstance(&ci, &g_instance);
    if (XR_FAILED(r)) {
        LOGR("xr: no instance (%d), flat", int(r));
        g_instance = XR_NULL_HANDLE;
        return false;
    }
    XrInstanceProperties ip{XR_TYPE_INSTANCE_PROPERTIES};
    xrGetInstanceProperties(g_instance, &ip);
    LOGR("xr: runtime %s %u.%u.%u", ip.runtimeName, XR_VERSION_MAJOR(ip.runtimeVersion),
         XR_VERSION_MINOR(ip.runtimeVersion), XR_VERSION_PATCH(ip.runtimeVersion));

    XrSystemGetInfo gi{XR_TYPE_SYSTEM_GET_INFO};
    gi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XR_OK(xrGetSystem(g_instance, &gi, &g_system));
    XrSystemProperties sp{XR_TYPE_SYSTEM_PROPERTIES};
    xrGetSystemProperties(g_instance, g_system, &sp);
    LOGR("xr: system %s", sp.systemName);
    if (!Proc("xrGetVulkanGraphicsRequirements2KHR", g_requirements) ||
        !Proc("xrCreateVulkanInstanceKHR", g_create_instance) ||
        !Proc("xrGetVulkanGraphicsDevice2KHR", g_graphics_device) ||
        !Proc("xrCreateVulkanDeviceKHR", g_create_device))
        return false;
    // asked before the device is made, as the extension requires
    XrGraphicsRequirementsVulkan2KHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
    XR_OK(g_requirements(g_instance, g_system, &req));
    LOGI("xr: vulkan %u.%u to %u.%u", XR_VERSION_MAJOR(req.minApiVersionSupported),
         XR_VERSION_MINOR(req.minApiVersionSupported), XR_VERSION_MAJOR(req.maxApiVersionSupported),
         XR_VERSION_MINOR(req.maxApiVersionSupported));
    return true;
}

bool Active() { return g_instance != XR_NULL_HANDLE && g_system != XR_NULL_SYSTEM_ID; }
bool Focused() { return g_state == XR_SESSION_STATE_FOCUSED; }

bool CreateVkInstance(const VkInstanceCreateInfo& ci, VkInstance& out) {
    XrVulkanInstanceCreateInfoKHR xi{XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR};
    xi.systemId = g_system;
    xi.pfnGetInstanceProcAddr = &vkGetInstanceProcAddr;
    xi.vulkanCreateInfo = &ci;
    VkResult vr = VK_SUCCESS;
    XR_OK(g_create_instance(g_instance, &xi, &out, &vr));
    if (vr != VK_SUCCESS) {
        LOGE("xr: vkCreateInstance failed (%d)", int(vr));
        return false;
    }
    return true;
}

bool PhysicalDevice(VkInstance instance, VkPhysicalDevice& out) {
    XrVulkanGraphicsDeviceGetInfoKHR gi{XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR};
    gi.systemId = g_system;
    gi.vulkanInstance = instance;
    XR_OK(g_graphics_device(g_instance, &gi, &out));
    return true;
}

bool CreateVkDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo& ci, VkDevice& out) {
    XrVulkanDeviceCreateInfoKHR xi{XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR};
    xi.systemId = g_system;
    xi.pfnGetInstanceProcAddr = &vkGetInstanceProcAddr;
    xi.vulkanPhysicalDevice = pd;
    xi.vulkanCreateInfo = &ci;
    VkResult vr = VK_SUCCESS;
    XR_OK(g_create_device(g_instance, &xi, &out, &vr));
    if (vr != VK_SUCCESS) {
        LOGE("xr: vkCreateDevice failed (%d)", int(vr));
        return false;
    }
    return true;
}

// a swapchain per eye like the screen's, at the recommended size; false leaves the quad screen alone
bool CreateEyes(XrSwapchainCreateInfo sc) {
    uint32_t n = 0;
    xrEnumerateViewConfigurationViews(g_instance, g_system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &n, nullptr);
    if (n != 2) return false;
    XrViewConfigurationView v[2] = {{XR_TYPE_VIEW_CONFIGURATION_VIEW}, {XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    if (XR_FAILED(xrEnumerateViewConfigurationViews(g_instance, g_system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                                    2, &n, v)))
        return false;
    sc.width = v[0].recommendedImageRectWidth;
    sc.height = v[0].recommendedImageRectHeight;
    g_eye_extent = {sc.width, sc.height};
    if (stereo::LeanHere('x')) {
        // room for our picture as drawn, up to 100% (126 of the recommended). dev_eyecap: another percent, 100 the size itself
        uint32_t cap = 126;
        if (std::ifstream f(app::ExeDir() / "dev_eyecap"); f) f >> cap;
        cap = std::clamp(cap, 100u, 200u);
        sc.width = std::min((sc.width * cap / 100 + 15) & ~15u, v[0].maxImageRectWidth);
        sc.height = std::min((sc.height * cap / 100 + 15) & ~15u, v[0].maxImageRectHeight);
    }
    std::vector<VkImage> all;
    for (int e = 0; e < 2; e++) {
        if (XR_FAILED(xrCreateSwapchain(g_session, &sc, &g_eye_chain[e]))) return false;
        uint32_t count = 0;
        xrEnumerateSwapchainImages(g_eye_chain[e], 0, &count, nullptr);
        std::vector<XrSwapchainImageVulkan2KHR> images(count, {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR});
        xrEnumerateSwapchainImages(g_eye_chain[e], count, &count,
                                   reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data()));
        // both eyes index one list: the same count each
        if (e && count != g_eye_images) return false;
        g_eye_images = count;
        for (const auto& im : images) all.push_back(im.image);
    }
    g_eye_room = {sc.width, sc.height};
    g_eye_rect[0] = g_eye_rect[1] = g_eye_extent;
    // the theater screen stays for frames without a world (menus, films, loading): its images after the eyes'
    all.insert(all.end(), g_images.begin(), g_images.end());
    g_images = std::move(all);
    LOGR("xr: eyes %ux%u in %ux%u (max %ux%u), %u images each", g_eye_extent.width, g_eye_extent.height, sc.width, sc.height,
         v[0].maxImageRectWidth, v[0].maxImageRectHeight, g_eye_images);
    return true;
}

bool CreateSession(VkInstance instance, VkPhysicalDevice pd, VkDevice dev, uint32_t queue_family) {
    XrGraphicsBindingVulkan2KHR gb{XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR};
    gb.instance = instance;
    gb.physicalDevice = pd;
    gb.device = dev;
    gb.queueFamilyIndex = queue_family;
    gb.queueIndex = 0;
    XrSessionCreateInfo si{XR_TYPE_SESSION_CREATE_INFO, &gb};
    si.systemId = g_system;
    XR_OK(xrCreateSession(g_instance, &si, &g_session));

    // local space: the origin where the head was at start, recentred by the runtime (hold the meta button)
    XrReferenceSpaceCreateInfo rs{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    rs.poseInReferenceSpace.orientation.w = 1;
    XR_OK(xrCreateReferenceSpace(g_session, &rs, &g_local));
#ifndef __ANDROID__
    {
        XrReferenceSpaceCreateInfo st{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        st.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
        st.poseInReferenceSpace.orientation.w = 1;
        XrReferenceSpaceCreateInfo vw = st;
        vw.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
        if (XR_FAILED(xrCreateReferenceSpace(g_session, &st, &g_stage)) ||
            XR_FAILED(xrCreateReferenceSpace(g_session, &vw, &g_view_space)))
            g_stage = XR_NULL_HANDLE;
        LOGR("xr: head height from %s", g_stage ? "the floor (stage space)" : "local space (no stage)");
    }
#endif

    // srgb storage, written through unorm views: the game's colours are gamma encoded already, so the bytes go in
    // as they are and the compositor reads them as srgb. a plain unorm chain would show them too bright
    uint32_t n = 0;
    xrEnumerateSwapchainFormats(g_session, 0, &n, nullptr);
    std::vector<int64_t> formats(n);
    xrEnumerateSwapchainFormats(g_session, n, &n, formats.data());
    int64_t chosen = 0;
    for (int64_t want : {int64_t(VK_FORMAT_R8G8B8A8_SRGB), int64_t(VK_FORMAT_R8G8B8A8_UNORM)})
        if (!chosen && std::find(formats.begin(), formats.end(), want) != formats.end()) chosen = want;
    if (!chosen) {
        LOGE("xr: no rgba8 swapchain format");
        return false;
    }
    bool srgb = chosen == VK_FORMAT_R8G8B8A8_SRGB;
    g_view_format = VK_FORMAT_R8G8B8A8_UNORM;
    XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    sc.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT |
                    (srgb ? XR_SWAPCHAIN_USAGE_MUTABLE_FORMAT_BIT : 0);
    sc.format = chosen;
    sc.sampleCount = 1;
    sc.width = kScreenW;
    sc.height = kScreenH;
    sc.faceCount = 1;
    sc.arraySize = 1;
    sc.mipCount = 1;
    XR_OK(xrCreateSwapchain(g_session, &sc, &g_screen));
    g_screen_made++;
    xrEnumerateSwapchainImages(g_screen, 0, &n, nullptr);
    std::vector<XrSwapchainImageVulkan2KHR> images(n, {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR});
    XR_OK(xrEnumerateSwapchainImages(g_screen, n, &n, reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data())));
    g_images.clear();
    for (const auto& im : images) g_images.push_back(im.image);
    g_screen_images = n;
    LOGR("xr: screen %ux%u, %u images, %s", kScreenW, kScreenH, n, srgb ? "srgb" : "unorm");
    // debug: a file named stereo_off in the app's folder keeps theater mode
    if (std::filesystem::exists(app::ExeDir() / "stereo_off")) LOGR("xr: stereo off (stereo_off file)");
    else if (!CreateEyes(sc)) LOGR("xr: no eye swapchains, theater mode only");
    // the settings panel's (the screen's size: its layout as the theater's)
    if (XR_SUCCEEDED(xrCreateSwapchain(g_session, &sc, &g_panel))) {
        uint32_t pn = 0;
        xrEnumerateSwapchainImages(g_panel, 0, &pn, nullptr);
        std::vector<XrSwapchainImageVulkan2KHR> pim(pn, {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR});
        if (XR_SUCCEEDED(xrEnumerateSwapchainImages(g_panel, pn, &pn,
                                                    reinterpret_cast<XrSwapchainImageBaseHeader*>(pim.data())))) {
            g_panel_first = g_images.size();
            for (const auto& im : pim) g_images.push_back(im.image);
            LOGR("xr: settings panel %ux%u, %u images", kScreenW, kScreenH, pn);
        }
    }

    if (!CreateActions()) LOGR("xr: no controller input");
    // a frame takes the lock for one display period at most, so this gets in between frames
    std::thread([] {
        for (;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            std::lock_guard lock(g_session_lock);
            if (!g_instance) return;
            PollEvents();
        }
    }).detach();
    return true;
}

const std::vector<VkImage>& ScreenImages() { return g_images; }
VkFormat ScreenViewFormat() { return g_view_format; }
bool Stereo() { return g_eye_images != 0; }
void SetDevHands(const Hand* left, const Hand* right) {
    std::lock_guard lock(g_controls_lock);
    g_dev_hands_on = left && right;
    if (g_dev_hands_on) g_dev_hands[0] = *left, g_dev_hands[1] = *right;
}
void SetSteady(int hand, int level, bool both) { g_steady_level[hand & 1].store(std::clamp(level, 0, 2) | (both ? 4 : 0), std::memory_order_relaxed); }
std::string SteadyReport(float tremble) {
    std::lock_guard lock(g_controls_lock);
    char t[128];
    const float n = float(std::max(g_jitter_n, 1));
    std::snprintf(t, sizeof t, "jitter %.3f to %.3f deg/s, most behind %.3f deg, %d frames, set %d %d", double(std::sqrt(g_jitter[0] / n)),
                  double(std::sqrt(g_jitter[1] / n)), double(g_behind), g_jitter_n, g_steady_level[0].load(), g_steady_level[1].load());
    g_jitter[0] = g_jitter[1] = g_behind = 0, g_jitter_n = 0, g_tremble = tremble;
    return t;
}
int64_t BodyMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void BodyHigh() {
    if (!g_fidelity_ext) return;
    PFN_xrRequestBodyTrackingFidelityMETA fid = nullptr;
    xrGetInstanceProcAddr(g_instance, "xrRequestBodyTrackingFidelityMETA", reinterpret_cast<PFN_xrVoidFunction*>(&fid));
    if (fid) LOGR("xr: body tracking at high fidelity: %s", ResultName(fid(g_body, XR_BODY_TRACKING_FIDELITY_HIGH_META)));
}

// each frame (the frame loop's thread): the body tracker made once it's wanted and allowed, the elbows read
void LocateBody(XrTime at) {
    const bool want = g_body_ext && !g_body_failed && game::Opt().vr_elbow_tracking && g_session;
    if (!want) {
        if (g_body && g_body_destroy) g_body_destroy(g_body), g_body = XR_NULL_HANDLE, LOGR("xr: body tracking off");
        return;
    }
    // (made once the session has the player's focus: made before it, at 2 s, it was the one that stayed silent)
    // (2026-12-31, the headset just started: silent 7 min, every call XR_ERROR_RUNTIME_FAILURE, each of 6 trackers made 14 ms
    // after the last one went; live the moment the system menu closed. So: later after the focus, a rest with none before
    // the next, each try made another way, and no end to them)
    static int64_t focus_at = 0, made_at = 0, told_at = 0, gone_at = 0, seen_at = 0;
    static int tries = 0;
    static bool live = false, high = false, reset = false;
    if (g_state != XR_SESSION_STATE_FOCUSED) focus_at = 0;
    else if (!focus_at) focus_at = BodyMs();
    if (!g_body && (!focus_at || BodyMs() - focus_at < 1500 || (gone_at && BodyMs() - gone_at < 4000))) return;
    // the player's height: the highest the head has been over the floor (sat down: a middling one)
    static float tall = 0;
    if (!live) {
        if (!g_body_floor) {
            XrReferenceSpaceCreateInfo st{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
            st.poseInReferenceSpace.orientation.w = 1, st.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
            if (XR_FAILED(xrCreateReferenceSpace(g_session, &st, &g_body_floor))) g_body_floor = XR_NULL_HANDLE;
            st.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
            if (XR_FAILED(xrCreateReferenceSpace(g_session, &st, &g_body_head))) g_body_head = XR_NULL_HANDLE;
        }
        XrSpaceLocation sl{XR_TYPE_SPACE_LOCATION};
        if (g_body_floor && g_body_head && XR_SUCCEEDED(xrLocateSpace(g_body_head, g_body_floor, at, &sl)) &&
            (sl.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT))
            tall = std::max(tall, sl.pose.position.y);
    }
    if (!g_body) {
        if (!g_body_create) {
            xrGetInstanceProcAddr(g_instance, "xrCreateBodyTrackerFB", reinterpret_cast<PFN_xrVoidFunction*>(&g_body_create));
            xrGetInstanceProcAddr(g_instance, "xrDestroyBodyTrackerFB", reinterpret_cast<PFN_xrVoidFunction*>(&g_body_destroy));
            xrGetInstanceProcAddr(g_instance, "xrLocateBodyJointsFB", reinterpret_cast<PFN_xrVoidFunction*>(&g_body_locate));
            XrSystemBodyTrackingPropertiesFB bp{XR_TYPE_SYSTEM_BODY_TRACKING_PROPERTIES_FB};
            XrSystemProperties sp{XR_TYPE_SYSTEM_PROPERTIES, &bp};
            if (!g_body_create || !g_body_locate || XR_FAILED(xrGetSystemProperties(g_instance, g_system, &sp)) ||
                !bp.supportsBodyTracking) {
                g_body_failed = true;
                LOGR("xr: body tracking not offered by this headset");
                return;
            }
        }
#ifdef __ANDROID__
        if (!host::BodyTrackingAllowed()) return;  // (asked at start; till it's given, none)
#endif
        XrBodyTrackerCreateInfoFB ci{XR_TYPE_BODY_TRACKER_CREATE_INFO_FB};
        ci.bodyJointSet = XR_BODY_JOINT_SET_DEFAULT_FB;
        if (XrResult r = g_body_create(g_session, &ci, &g_body); XR_FAILED(r)) {
            g_body_failed = true, g_body = XR_NULL_HANDLE;
            LOGR("xr: body tracker not made (%s)", ResultName(r));
            return;
        }
        high = tries % 2 == 0;  // (every other try without it, asked for once it's live)
        if (high) BodyHigh();
        if (g_calib_ext && !g_body_suggest)
            xrGetInstanceProcAddr(g_instance, "xrSuggestBodyTrackingCalibrationOverrideMETA", reinterpret_cast<PFN_xrVoidFunction*>(&g_body_suggest));
        made_at = BodyMs(), told_at = 0, live = reset = false, tries++;
        LOGR("xr: body tracking on (the elbows), try %d%s", tries, g_body_suggest ? ", its height can be told" : "");
    }
    XrBodyJointLocationFB joints[XR_BODY_JOINT_COUNT_FB]{};
    XrBodyJointsLocateInfoFB li{XR_TYPE_BODY_JOINTS_LOCATE_INFO_FB};
    li.baseSpace = g_local, li.time = at;
    XrBodyJointLocationsFB out{XR_TYPE_BODY_JOINT_LOCATIONS_FB};
    out.jointCount = XR_BODY_JOINT_COUNT_FB, out.jointLocations = joints;
    XrBodyTrackingCalibrationStatusMETA cal{XR_TYPE_BODY_TRACKING_CALIBRATION_STATUS_META};
    if (g_calib_ext) out.next = &cal;
    // what the headset gives, every 10 s: frames located, and per arm those with a place and those it calls tracked
    static int frames = 0, active = 0, placed[2] = {}, seen[2] = {};
    static int64_t next = 0;
    static float confidence = 0;
    frames++;
    if (BodyMs() >= next) {
        if (next)
            LOGR("xr: body: %d frames, %d active (confidence %.2f); elbows placed left %d right %d, tracked left %d right %d",
                 frames, active, confidence, placed[0], placed[1], seen[0], seen[1]);
        next = BodyMs() + 10000, frames = active = placed[0] = placed[1] = seen[0] = seen[1] = 0;
    }
    const XrResult located = g_body_locate(g_body, &li, &out);
    if (XR_FAILED(located) || !out.isActive) {
        // silent: the height told after 1 s and every 5 s, the tracker made anew after 12 s, 5 times at most
        const int64_t now = BodyMs();
        if (!focus_at) return;
        if (live) {  // (lost in play: begun again)
            if (now - seen_at < 8000) return;
            LOGR("xr: body lost for 8 s (%s, calibration %d)", ResultName(located), int(cal.status));
            live = false, tries = 0, gone_at = now;
            g_body_destroy(g_body), g_body = XR_NULL_HANDLE;
            return;
        }
        if (g_calib_ext && !reset && tries % 3 == 0 && now - made_at > 500) {
            reset = true;
            PFN_xrResetBodyTrackingCalibrationMETA fn = nullptr;
            xrGetInstanceProcAddr(g_instance, "xrResetBodyTrackingCalibrationMETA", reinterpret_cast<PFN_xrVoidFunction*>(&fn));
            if (fn) LOGR("xr: body's calibration reset: %s", ResultName(fn(g_body)));
        }
        if (g_body_suggest && now - made_at > 1000 && (!told_at || now - told_at > 5000)) {
            told_at = now;
            XrBodyTrackingCalibrationInfoMETA info{XR_TYPE_BODY_TRACKING_CALIBRATION_INFO_META};
            info.bodyHeight = tall > 1.35f ? std::clamp(tall + 0.11f, 1.45f, 2.05f) : 1.72f;
            const XrResult r = g_body_suggest(g_body, &info);
            LOGR("xr: body silent for %lld ms (%s, calibration %d): told a height of %.2f m (head %.2f): %s", (long long)(now - made_at),
                 ResultName(located), int(cal.status), double(info.bodyHeight), double(tall), ResultName(r));
        }
        if (now - made_at > (tries < 8 ? 6000 : 20000) && g_body_destroy) {
            LOGR("xr: body still silent (%s, calibration %d): taken down, another in 4 s", ResultName(located), int(cal.status));
            g_body_destroy(g_body), g_body = XR_NULL_HANDLE, gone_at = now;
        }
        return;
    }
    seen_at = BodyMs();
    if (!live) {
        LOGR("xr: body live %lld ms after it was made (calibration %d): try %d%s%s", (long long)(seen_at - made_at), int(cal.status), tries,
             high ? ", high" : "", reset ? ", reset" : "");
        live = true, tries = 0;
        if (!high) high = true, BodyHigh();
    }
    active++, confidence = out.confidence;
    // each arm by itself, a valid place enough (as blackVR's, MIT): an arm out of the cameras' sight is still placed by
    // the headset from the hand and the head, only without the tracked bit (needed before, by both arms: 2026-12-29)
    const XrBodyJointFB lower[2] = {XR_BODY_JOINT_LEFT_ARM_LOWER_FB, XR_BODY_JOINT_RIGHT_ARM_LOWER_FB};
    const XrBodyJointFB upper[2] = {XR_BODY_JOINT_LEFT_ARM_UPPER_FB, XR_BODY_JOINT_RIGHT_ARM_UPPER_FB};
    std::lock_guard lock(g_elbow_lock);
    auto take = [&](const XrBodyJointLocationFB& j, float* p, int64_t& ms) {
        if (!(j.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT)) return false;
        p[0] = j.pose.position.x, p[1] = j.pose.position.y, p[2] = j.pose.position.z, ms = BodyMs();
        return true;
    };
    for (int h = 0; h < 2; h++) {
        placed[h] += take(joints[lower[h]], g_elbow[h], g_elbow_ms[h]);
        seen[h] += (joints[lower[h]].locationFlags & XR_SPACE_LOCATION_POSITION_TRACKED_BIT) != 0;
        take(joints[upper[h]], g_shoulder[h], g_shoulder_ms[h]);
    }
}

// any thread: hand h's elbow and shoulder from the body tracking (local space), fresh within 0.1 s; false none
bool Elbow(int h, float* elbow, float* shoulder) {
    std::lock_guard lock(g_elbow_lock);
    if (g_dev_elbows) {
        std::memcpy(elbow, g_dev_elbow[h], 12), std::memcpy(shoulder, g_dev_elbow[h] + 3, 12);
        return true;
    }
    const int64_t now = BodyMs();
    if (!g_elbow_ms[h] || now - g_elbow_ms[h] > 100 || !g_shoulder_ms[h] || now - g_shoulder_ms[h] > 100) return false;
    std::memcpy(elbow, g_elbow[h], 12), std::memcpy(shoulder, g_shoulder[h], 12);
    return true;
}
void DevElbows(const float* v) {
    std::lock_guard lock(g_elbow_lock);
    if (v) std::memcpy(g_dev_elbow, v, sizeof g_dev_elbow);
    g_dev_elbows = v != nullptr;
}

// play's hands taken away while a page stands over it (onslaught's end): no gesture, grip or shot
std::atomic<bool> g_hands_away{false};
void SetHandsAway(bool away) { g_hands_away.store(away, std::memory_order_relaxed); }
bool Hands(Hand& left, Hand& right, float head[3]) {
    if (g_hands_away.load(std::memory_order_relaxed)) return false;
    Controls c;
    bool dev;
    Hand dh[2];
    Steadied steady[2];
    {
        std::lock_guard lock(g_controls_lock);
        c = g_controls;
        dev = g_dev_hands_on;
        if (dev) dh[0] = g_dev_hands[0], dh[1] = g_dev_hands[1];
        steady[0] = g_steadied[0], steady[1] = g_steadied[1];
    }
    if (dev && c.head_ok) {
        left = dh[0], right = dh[1];
        for (int h = 0; h < 2; h++)
            if (Hand& o = h ? right : left; steady[h].ok) std::memcpy(o.pos, steady[h].pos, 12), std::memcpy(o.aim, steady[h].aim, 16);
        std::memcpy(head, c.head, sizeof(c.head));
        return true;
    }
    if (!c.live || !c.head_ok) return false;
    Hand* out[2] = {&left, &right};
    for (int h = 0; h < 2; h++) {
        out[h]->ok = c.hand_ok[h];
        std::memcpy(out[h]->pos, c.hand[h], sizeof(c.hand[h]));
        std::memcpy(out[h]->vel, c.hand_vel[h], sizeof(c.hand_vel[h]));
        out[h]->aim_ok = c.aim_ok[h];
        std::memcpy(out[h]->aim, c.aim[h], sizeof(c.aim[h]));
        if (steady[h].ok) std::memcpy(out[h]->pos, steady[h].pos, 12), std::memcpy(out[h]->aim, steady[h].aim, 16);
        out[h]->grip = c.grip[h];
        out[h]->trigger = c.trigger[h];
        out[h]->thumb_touch = c.thumb_touch[h];
        out[h]->trigger_touch = c.trigger_touch[h];
        out[h]->primary = h ? c.a : c.x;
    }
    std::memcpy(head, c.head, sizeof(c.head));
    return true;
}
void Rumble(uint16_t left, uint16_t right) {
    uint32_t v = uint32_t(left) << 16 | right;
    if (v && g_rumble.load(std::memory_order_relaxed) != v) LOG_FIRST(8, "xr: game rumble %u %u", left, right);
    g_rumble.store(v, std::memory_order_relaxed);
}
void TakeLeftGrip(bool taken) { g_left_grip_taken.store(taken, std::memory_order_relaxed); }
std::atomic<bool> g_left_trigger_taken{false};
void TakeLeftTrigger(bool taken) { g_left_trigger_taken.store(taken, std::memory_order_relaxed); }
void Pulse(int hand, float amplitude, float seconds) {
    if (hand < 0 || hand > 1) return;
    uint32_t a = uint32_t(std::clamp(amplitude, 0.0f, 1.0f) * 255), ms = uint32_t(std::clamp(seconds, 0.0f, 1.0f) * 1000);
    if (a && ms) g_pulse[hand].store(a << 16 | ms);
}
namespace {
// v rotated by the unit quaternion q (or by its inverse)
XrVector3f Rotate(const XrQuaternionf& q, XrVector3f v, bool inverse = false) {
    float qx = inverse ? -q.x : q.x, qy = inverse ? -q.y : q.y, qz = inverse ? -q.z : q.z;
    float tx = 2 * (qy * v.z - qz * v.y), ty = 2 * (qz * v.x - qx * v.z), tz = 2 * (qx * v.y - qy * v.x);
    return {v.x + q.w * tx + (qy * tz - qz * ty), v.y + q.w * ty + (qz * tx - qx * tz),
            v.z + q.w * tz + (qx * ty - qy * tx)};
}
}  // namespace

// the right aim ray where it meets a quad (z = 0 in its own space, facing +z): 0..1 across and down
bool RayOnQuad(const Controls& c, const XrPosef& p, const XrExtent2Df& size, float& u, float& v) {
    if (!c.aim_ok[1] || size.width <= 0) return false;
    XrQuaternionf aq{c.aim[1][0], c.aim[1][1], c.aim[1][2], c.aim[1][3]};
    XrVector3f d = Rotate(p.orientation, Rotate(aq, {0, 0, -1}), true);
    XrVector3f o = Rotate(p.orientation,
                          {c.aim_pos[1][0] - p.position.x, c.aim_pos[1][1] - p.position.y,
                           c.aim_pos[1][2] - p.position.z},
                          true);
    if (o.z <= 0 || d.z >= -1e-3f) return false;
    float t = -o.z / d.z;
    u = (o.x + d.x * t) / size.width + 0.5f;
    v = 0.5f - (o.y + d.y * t) / size.height;
    return u >= 0 && u <= 1 && v >= 0 && v <= 1;
}

bool CardPointer(float& u, float& v) {
    Controls c;
    {
        std::lock_guard lock(g_controls_lock);
        c = g_controls;
    }
    return c.live && RayOnQuad(c, g_card_pose, g_card_size, u, v);
}

namespace {
std::mutex g_menu_lock;
bool g_menu_plane = false;     // the paused menu's plane in play (vulkan.cpp HudMatrix)
XrPosef g_menu_pose{{0, 0, 0, 1}, {0, 0, 0}};
XrExtent2Df g_menu_size{};
bool g_theater_up = false;     // the theater screen shown (its pose: g_screen_pose)
bool g_room_eyes = false;      // this frame's eyes hold the interrogation room (room.h): the theater's layers go into it
XrPosef g_screen_pose{{0, 0, 0, 1}, {0, 0, 0}};
XrExtent2Df g_screen_size{};
bool g_panel_up = false;       // the settings panel shown (its pose: g_ui_pose)

// where the ray meets a quad, the distance along it (false: misses)
bool RayHit(const Controls& c, const XrPosef& p, const XrExtent2Df& size, float& u, float& v, float& t) {
    if (!RayOnQuad(c, p, size, u, v)) return false;
    XrQuaternionf aq{c.aim[1][0], c.aim[1][1], c.aim[1][2], c.aim[1][3]};
    XrVector3f d = Rotate(p.orientation, Rotate(aq, {0, 0, -1}), true);
    XrVector3f o = Rotate(p.orientation, {c.aim_pos[1][0] - p.position.x, c.aim_pos[1][1] - p.position.y,
                                          c.aim_pos[1][2] - p.position.z}, true);
    t = -o.z / d.z;
    return true;
}
}  // namespace

void SetMenuPlane(const float* centre, const float* fwd, float half_w, float half_h) {
    std::lock_guard lock(g_menu_lock);
    g_menu_plane = centre != nullptr;
    if (!centre) return;
    float yaw = std::atan2(-fwd[0], -fwd[2]);
    g_menu_pose = {{0, std::sin(yaw * 0.5f), 0, std::cos(yaw * 0.5f)}, {centre[0], centre[1], centre[2]}};
    g_menu_size = {half_w * 2, half_h * 2};
}

// the ray's nearest hit: 0 none, 1 the game's menu, 2 the settings panel
int PointerHit(const Controls& c, float& u, float& v, float& t, bool& theater) {
    std::lock_guard lock(g_menu_lock);
    int hit = 0;
    float pu, pv, pt;
    t = 1e9f;
    if (g_panel_up && RayHit(c, g_ui_pose, g_ui_size, pu, pv, pt) && pt < t) hit = 2, t = pt, u = pu, v = pv;
    theater = false;
    if (g_theater_up && RayHit(c, g_screen_pose, g_screen_size, pu, pv, pt) && pt < t)
        hit = 1, t = pt, u = pu, v = pv, theater = true;
    else if (!g_theater_up && g_menu_plane && RayHit(c, g_menu_pose, g_menu_size, pu, pv, pt) && pt < t)
        hit = 1, t = pt, u = pu, v = pv;
    return hit;
}

bool GameMenuPointer(float& u, float& v, bool& theater, bool& trigger) {
    Controls c;
    {
        std::lock_guard lock(g_controls_lock);
        c = g_controls;
    }
    float t;
    if (!c.live || PointerHit(c, u, v, t, theater) != 1) return false;
    trigger = c.trigger[1] > 0.5f;
    return true;
}

bool RightAim(float origin[3], float dir[3], float& trigger, bool& a) {
    Controls c;
    {
        std::lock_guard lock(g_controls_lock);
        c = g_controls;
    }
    if (!c.live || !c.aim_ok[1]) return false;
    XrQuaternionf aq{c.aim[1][0], c.aim[1][1], c.aim[1][2], c.aim[1][3]};
    XrVector3f d = Rotate(aq, {0, 0, -1});
    origin[0] = c.aim_pos[1][0], origin[1] = c.aim_pos[1][1], origin[2] = c.aim_pos[1][2];
    dir[0] = d.x, dir[1] = d.y, dir[2] = d.z;
    trigger = c.trigger[1], a = c.a;
    return true;
}

bool PointerBeam(float* from, float* to) {
    Controls c;
    {
        std::lock_guard lock(g_controls_lock);
        c = g_controls;
    }
    float u, v, t;
    bool theater;
    if (!c.live || !c.aim_ok[1] || !PointerHit(c, u, v, t, theater)) return false;
    XrQuaternionf aq{c.aim[1][0], c.aim[1][1], c.aim[1][2], c.aim[1][3]};
    XrVector3f d = Rotate(aq, {0, 0, -1}, false);
    for (int i = 0; i < 3; i++) from[i] = c.aim_pos[1][i];
    to[0] = from[0] + d.x * t, to[1] = from[1] + d.y * t, to[2] = from[2] + d.z * t;
    return true;
}

bool MenuControls(MenuInput& in) {
    Controls c;
    {
        std::lock_guard lock(g_controls_lock);
        c = g_controls;
    }
    if (!c.live) return false;
    in.stick[0] = c.stick[0][0];
    in.stick[1] = c.stick[0][1];
    in.right_y = c.stick[1][1];
    in.a = c.a;
    in.trigger = c.trigger[1] > 0.5f;
    in.pointing = RayOnQuad(c, g_ui_pose, g_ui_size, in.u, in.v);
    return true;
}
bool HeadAngles(float& yaw, float& pitch) {
    if (!Stereo() || !g_head_valid.load(std::memory_order_relaxed)) return false;
    yaw = g_head_yaw.load(std::memory_order_relaxed);
    pitch = g_head_pitch.load(std::memory_order_relaxed);
    return true;
}
std::atomic<uint32_t> g_score_w{0};  // SetScoreWidth
void SetScoreWidth(uint32_t w) { g_score_w.store(w, std::memory_order_relaxed); }
void SetDevView(bool on, float yaw, float pitch) {
    g_dev_yaw.store(yaw), g_dev_pitch.store(pitch), g_dev_view.store(on);
}
bool HeightRebased() { return g_height_rebased.exchange(false, std::memory_order_relaxed); }
bool LocalOriginHeight(float& y) {
    if (!g_local_origin_ok.load(std::memory_order_relaxed)) return false;
    y = g_local_origin.load(std::memory_order_relaxed);
    return true;
}
bool HeadHeight(float& y) {
    if (!Stereo() || !g_head_valid.load(std::memory_order_relaxed)) return false;
    y = g_head_y.load(std::memory_order_relaxed);
    return true;
}
int ImageEye(uint32_t index) {
    if (index >= g_panel_first) return kPanel;
    if (!Stereo()) return kTheater;
    return index < g_eye_images ? 0 : index < 2 * g_eye_images ? 1 : kTheater;
}
VkExtent2D ImageExtent(uint32_t index) {
    // (the panel's images are the screen's size: given the eyes', imgui laid it out at 1680x1760 in a 1920x1080
    // image, so its cursor sat at u x 0.875, v x 1.63, below and left of the laser's end: user 2026-12-02)
    const int eye = ImageEye(index);
    return eye == kTheater || eye == kPanel ? VkExtent2D{kScreenW, kScreenH} : g_eye_extent;
}
VkExtent2D EyeRect(uint32_t index, uint32_t w, uint32_t h) {
    const int eye = ImageEye(index) & 1;
    return g_eye_rect[eye] = w && h ? VkExtent2D{std::min(w, g_eye_room.width), std::min(h, g_eye_room.height)} : g_eye_extent;
}
uint32_t ScreenMade() { return g_screen_made; }
VkExtent2D ScreenExtent() { return Stereo() ? g_eye_extent : VkExtent2D{kScreenW, kScreenH}; }

bool RenderEye(int eye, EyeView& out) {
    if (!g_views_valid) return false;
    const XrView& v = g_render_views[eye & 1];
    // debug: a file named stereo_nohead in the app's folder draws with the eyes' offset alone, no head pose, so
    // a headset lying on a desk still looks down the game's camera (screenshots over adb)
    static const bool nohead = std::filesystem::exists(app::ExeDir() / "stereo_nohead");
    if (nohead) {
        const XrVector3f& a = g_render_views[0].pose.position;
        const XrVector3f& b = g_render_views[1].pose.position;
        float half = 0.5f * std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
        out.pos[0] = eye ? half : -half;
        out.pos[1] = out.pos[2] = 0;
        out.quat[0] = out.quat[1] = out.quat[2] = 0;
        out.quat[3] = 1;
        out.tan[0] = std::tan(v.fov.angleLeft);
        out.tan[1] = std::tan(v.fov.angleRight);
        out.tan[2] = std::tan(v.fov.angleUp);
        out.tan[3] = std::tan(v.fov.angleDown);
        return true;
    }
    out.pos[0] = v.pose.position.x;
    out.pos[1] = v.pose.position.y;
    out.pos[2] = v.pose.position.z;
    out.quat[0] = v.pose.orientation.x;
    out.quat[1] = v.pose.orientation.y;
    out.quat[2] = v.pose.orientation.z;
    out.quat[3] = v.pose.orientation.w;
    out.tan[0] = std::tan(v.fov.angleLeft);
    out.tan[1] = std::tan(v.fov.angleRight);
    out.tan[2] = std::tan(v.fov.angleUp);
    out.tan[3] = std::tan(v.fov.angleDown);
    return true;
}

// (timed: a few of SteamVR's tenths of a ms, 8 ms and more in the simulator, which waits for the gpu in it)
static XrResult EndTimed(const XrFrameEndInfo& ei) {
    perf::Scope timed(perf::kEndFrame);
    return xrEndFrame(g_session, &ei);
}

void ApplyRefreshRate();  // (below)
void ApplyPerformance();  // (below)

std::atomic<uint32_t> g_missed{0};
uint32_t MissedFrames() { return g_missed.exchange(0); }

bool BeginFrame() {
    g_frame_begun = false;
    g_session_lock.lock();
    g_frame_locked = true;
    if (!g_instance) return false;
    PollEvents();
    if (!g_running) {
        // no frames to wait for: the headset is off or the session is starting. don't let the game spin
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        std::lock_guard lock(g_controls_lock);
        g_controls = {};
        return false;
    }
    XrFrameState fs{XR_TYPE_FRAME_STATE};
    auto wait_from = std::chrono::steady_clock::now();
    XrResult r;
    {
        perf::Scope timed(perf::kWaitFrame);
        r = xrWaitFrame(g_session, nullptr, &fs);
    }
    {
        // how long the runtime held us (headroom: near the period when we're fast, near 0 when we're the bottleneck)
        auto t = std::chrono::steady_clock::now();
        g_wait_us.fetch_add(uint32_t(std::chrono::duration_cast<std::chrono::microseconds>(t - wait_from).count()),
                            std::memory_order_relaxed);
        // the wait's running average under a sixth of a frame: short of time, for 10 s from the last such frame
        static float held = 14000;
        const float us = float(std::chrono::duration_cast<std::chrono::microseconds>(t - wait_from).count());
        held += (us - held) / 8;
        const int64_t now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count();
        const int64_t period_ns = g_period_ns.load(std::memory_order_relaxed);
        static auto prev = t;
        uint32_t gap = uint32_t(std::chrono::duration_cast<std::chrono::microseconds>(t - prev).count());
        // (or a late frame, not a load's: a runtime that holds a late one to its next period waits long all the same)
        const int64_t gap_ns = int64_t(gap) * 1000;
        const bool late = gap_ns > period_ns * 3 / 2 && gap_ns < 250'000'000;
        if (period_ns > 0 && (late || held * 1000 < float(period_ns) / 6)) g_short_until.store(now_ns + 10'000'000'000, std::memory_order_relaxed);
        prev = t;
        uint32_t worst = g_worst_us.load(std::memory_order_relaxed);
        if (gap > worst) g_worst_us.store(gap, std::memory_order_relaxed);
        if (gap > 21000) g_slow.fetch_add(1, std::memory_order_relaxed);  // over 1.5 periods at 72 Hz
    }
    if (XR_FAILED(r)) {
        LOG_FIRST(4, "xr: xrWaitFrame failed (%s)", ResultName(r));
        return false;
    }
    if (XR_FAILED(xrBeginFrame(g_session, nullptr))) return false;
    g_frame_begun = true;
    // the headset's frames between the last one's and this one's: none drawn for them
    if (g_display_time > 0 && fs.predictedDisplayPeriod > 0) {
        const int64_t n = (fs.predictedDisplayTime - g_display_time + fs.predictedDisplayPeriod / 2) / fs.predictedDisplayPeriod;
        if (n > 1 && n < 100) g_missed.fetch_add(uint32_t(n - 1), std::memory_order_relaxed);
    }
    g_display_time = fs.predictedDisplayTime;
    if (fs.predictedDisplayPeriod > 0) g_period_ns.store(int64_t(fs.predictedDisplayPeriod), std::memory_order_relaxed);
    if (Stereo()) {
        XrViewLocateInfo li{XR_TYPE_VIEW_LOCATE_INFO};
        li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        li.displayTime = fs.predictedDisplayTime;
        li.space = g_local;
        XrViewState vs{XR_TYPE_VIEW_STATE};
        uint32_t n = 0;
        XrView v[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
        constexpr XrViewStateFlags kTracked = XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_POSITION_VALID_BIT;
        if (XR_SUCCEEDED(xrLocateViews(g_session, &li, &vs, 2, &n, v)) && n == 2 &&
            (vs.viewStateFlags & kTracked) == kTracked) {
            if (g_dev_view.load(std::memory_order_relaxed)) {
                // (dev: a headset on a desk looks where the control says: yaw then pitch, qy * qx)
                const float y = g_dev_yaw.load(), p = g_dev_pitch.load();
                const float sy = std::sin(y * 0.5f), cy = std::cos(y * 0.5f), sx = std::sin(p * 0.5f), cx = std::cos(p * 0.5f);
                for (int e = 0; e < 2; e++) g_real_q[e] = v[e].pose.orientation, v[e].pose.orientation = {cy * sx, sy * cx, -sy * sx, cy * cx};
            }
            g_next_views[0] = v[0];
            g_next_views[1] = v[1];
            float head_y = 0.5f * (v[0].pose.position.y + v[1].pose.position.y);
#ifndef __ANDROID__
            if (g_stage) {
                XrSpaceLocation sl{XR_TYPE_SPACE_LOCATION};
                if (XR_SUCCEEDED(xrLocateSpace(g_view_space, g_stage, fs.predictedDisplayTime, &sl)) &&
                    (sl.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT))
                    head_y = sl.pose.position.y;
            }
#endif
            g_head_y.store(head_y, std::memory_order_relaxed);
#ifndef __ANDROID__
            // (issue #2, ALVR's "local floor": local space's origin on the floor, the view 1.5 m up) how far over the
            // floor local space's origin is: the head's stage height less its local one (vr_body.cpp VrViewLift)
            if (g_stage) g_local_origin.store(head_y - 0.5f * (v[0].pose.position.y + v[1].pose.position.y), std::memory_order_relaxed),
                         g_local_origin_ok.store(true, std::memory_order_relaxed);
#endif
            LocateBody(fs.predictedDisplayTime);
            {
                // the head's look: forward = R (0, 0, -1); yaw about +y (left positive), pitch up positive
                const XrQuaternionf& q = v[0].pose.orientation;
                float fx = -2 * (q.x * q.z + q.w * q.y), fy = -2 * (q.y * q.z - q.w * q.x);
                float fz = -(1 - 2 * (q.x * q.x + q.y * q.y));
                g_head_yaw.store(std::atan2(-fx, -fz), std::memory_order_relaxed);
                g_head_pitch.store(std::asin(std::clamp(fy, -1.0f, 1.0f)), std::memory_order_relaxed);
            }
            g_head_valid.store(true, std::memory_order_relaxed);
            // the very first frame has nothing drawn for any pose yet
            if (!g_views_valid) {
                g_render_views[0] = v[0];
                g_render_views[1] = v[1];
                g_views_valid = true;
            }
        }
    }
    ReadControls();
    ApplyRefreshRate();
    ApplyPerformance();
    if (!fs.shouldRender) g_no_render.fetch_add(1, std::memory_order_relaxed);
    return fs.shouldRender;
}

// every 5 s: frames ended, how many had no layers (the compositor shows passthrough/home for those), how many the
// runtime said not to render, the session state. Why a capture shows the room while the game's focused
static void FrameReport(uint32_t layers) {
    static uint32_t ended, empty;
    static auto last = std::chrono::steady_clock::now();
    ended++;
    if (!layers) empty++;
    auto now = std::chrono::steady_clock::now();
    if (now - last < std::chrono::seconds(5)) return;
    last = now;
    uint32_t n = ended ? ended : 1;
    LOGR("xr: frames: %u ended, %u with no layers, %u not to render, session state %d; waited %.1f ms a frame, "
         "worst gap %.1f ms, %u gaps over 21 ms", ended, empty, g_no_render.exchange(0), int(g_state),
         g_wait_us.exchange(0) / 1000.0f / n, g_worst_us.exchange(0) / 1000.0f, g_slow.exchange(0));
    ended = empty = 0;
}

// the refresh rate VR SETTINGS asks for (0 the headset's own), when it changes and the runtime offers it: the
// nearest it has. Frame thread
void ApplyRefreshRate() {
    static uint32_t applied = ~0u;
    uint32_t want = game::Opt().vr_refresh;
    if (!g_refresh_ext || want == applied || !g_session) return;
    applied = want;
    if (!want) return;  // (the headset's own: left as it is)
    PFN_xrEnumerateDisplayRefreshRatesFB enumerate = nullptr;
    PFN_xrRequestDisplayRefreshRateFB request = nullptr;
    xrGetInstanceProcAddr(g_instance, "xrEnumerateDisplayRefreshRatesFB", reinterpret_cast<PFN_xrVoidFunction*>(&enumerate));
    xrGetInstanceProcAddr(g_instance, "xrRequestDisplayRefreshRateFB", reinterpret_cast<PFN_xrVoidFunction*>(&request));
    if (!enumerate || !request) return;
    uint32_t n = 0;
    enumerate(g_session, 0, &n, nullptr);
    std::vector<float> rates(n);
    enumerate(g_session, n, &n, rates.data());
    float best = 0;
    for (float r : rates)
        if (!best || std::fabs(r - float(want)) < std::fabs(best - float(want))) best = r;
    if (best > 0) {
        XrResult r = request(g_session, best);
        LOGR("xr: refresh rate %.0f Hz asked (%s; offered %u)", best, XR_SUCCEEDED(r) ? "ok" : ResultName(r), n);
    }
}

// once a session: the Quest's CPU and GPU asked to hold sustained high (its default lets them drop and rise, which the
// recompiled game's CPU-heavy frames feel as hitches), and this thread (the one that begins each frame: the renderer's)
// marked as the renderer's main for the headset's scheduler
void ApplyPerformance() {
#ifdef __ANDROID__
    static XrSession done = XR_NULL_HANDLE;
    // the game's own thread too, once it has presented: as long as the renderer's in a fight, and unmarked it may be put on
    // a slow core or behind another
    static XrSession title_done = XR_NULL_HANDLE;
    static int title = 0;
    if (const int tid = perf::TitleThread(); g_session && g_thread_ext && tid && perf::Threads() && (title_done != g_session || title != tid)) {
        title_done = g_session, title = tid;
        PFN_xrSetAndroidApplicationThreadKHR set = nullptr;
        xrGetInstanceProcAddr(g_instance, "xrSetAndroidApplicationThreadKHR", reinterpret_cast<PFN_xrVoidFunction*>(&set));
        if (set) LOGR("xr: game thread %d marked: %s", tid, ResultName(set(g_session, XR_ANDROID_THREAD_TYPE_APPLICATION_MAIN_KHR, uint32_t(tid))));
    }
    if (!g_session || done == g_session) return;
    done = g_session;
    if (g_perf_ext) {
        PFN_xrPerfSettingsSetPerformanceLevelEXT set = nullptr;
        xrGetInstanceProcAddr(g_instance, "xrPerfSettingsSetPerformanceLevelEXT", reinterpret_cast<PFN_xrVoidFunction*>(&set));
        if (set) {
            XrResult c = set(g_session, XR_PERF_SETTINGS_DOMAIN_CPU_EXT, XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT);
            XrResult g = set(g_session, XR_PERF_SETTINGS_DOMAIN_GPU_EXT, XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT);
            LOGR("xr: performance levels sustained high: cpu %s, gpu %s", ResultName(c), ResultName(g));
        }
    }
    if (g_thread_ext) {
        PFN_xrSetAndroidApplicationThreadKHR set = nullptr;
        xrGetInstanceProcAddr(g_instance, "xrSetAndroidApplicationThreadKHR", reinterpret_cast<PFN_xrVoidFunction*>(&set));
        if (set) {
            XrResult r = set(g_session, XR_ANDROID_THREAD_TYPE_RENDERER_MAIN_KHR, uint32_t(gettid()));
            LOGR("xr: renderer thread %d marked: %s", int(gettid()), ResultName(r));
        }
    }
#endif
}

XrSwapchain Chain(int eye) {
    if (eye == kPanel) return g_panel;
    return Stereo() && eye != kTheater ? g_eye_chain[eye & 1] : g_screen;
}

bool AcquireScreen(int eye, uint32_t& index) {
    XrSwapchain chain = Chain(eye);
    if (!chain || (eye == kPanel && g_panel_first == SIZE_MAX)) return false;
    perf::Scope timed(perf::kSwapchain);
    if (!g_frame_begun || XR_FAILED(xrAcquireSwapchainImage(chain, nullptr, &index))) return false;
    XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = XR_INFINITE_DURATION;
    if (XR_FAILED(xrWaitSwapchainImage(chain, &wi))) {
        xrReleaseSwapchainImage(chain, nullptr);
        return false;
    }
    if (eye == kPanel) index += uint32_t(g_panel_first);
    else if (Stereo()) index += eye == kTheater ? 2 * g_eye_images : uint32_t(eye & 1) * g_eye_images;
    return true;
}

void ReleaseScreen(int eye) { xrReleaseSwapchainImage(Chain(eye), nullptr); }

// the settings panel's quad to the right of a menu at `at` (its centre, upright, its yaw) of half width `half`, at
// the same height, turned to face the head
std::atomic<bool> g_panel_front{false};  // the panel over the menu (the update's prompt)
void SetPanelFront(bool on) { g_panel_front.store(on, std::memory_order_relaxed); }

XrPosef PanelBeside(const XrPosef& at, float half, float panel_w) {
    const XrQuaternionf& q = at.orientation;
    float rx = 1 - 2 * (q.y * q.y + q.z * q.z), rz = 2 * (q.x * q.z - q.w * q.y);  // the menu's +x
    float l = std::sqrt(rx * rx + rz * rz);
    if (l < 1e-3f) rx = 1, rz = 0, l = 1;
    rx /= l, rz /= l;
    // (dev_panelfront: over the menu itself, for screenshots from a headset that can't turn)
    // (and the update's prompt, user 2026-12-18: asked in front, over the menu: SetPanelFront)
    static const bool front_dev = std::filesystem::exists(app::ExeDir() / "dev_panelfront");
    const bool front = front_dev || g_panel_front.load(std::memory_order_relaxed);
    float d = front ? 0.0f : half + 0.08f + panel_w * 0.5f;
    XrPosef p;
    p.position = {at.position.x + rx * d, at.position.y, at.position.z + rz * d};
    float hx = 0.5f * (g_render_views[0].pose.position.x + g_render_views[1].pose.position.x);
    float hz = 0.5f * (g_render_views[0].pose.position.z + g_render_views[1].pose.position.z);
    float yaw = std::atan2(hx - p.position.x, hz - p.position.z);
    p.orientation = {0, std::sin(yaw * 0.5f), 0, std::cos(yaw * 0.5f)};
    return p;
}
// its width beside the paused hud, the theater (user 2026-11-26: 3 times bigger, it was too small to read everywhere)
// (beside the paused menu, now 2.5 ft away: as wide as the menu, the same look as 3 m at 1.5 m)
constexpr float kPanelBesideHud = 1.52f, kPanelBesideScreen = 4.8f;

std::atomic<bool> g_last_theater{true};
bool LastTheater() { return g_last_theater.load(std::memory_order_relaxed); }
std::atomic<bool> g_pause_screen{false};
void SetPauseScreen(bool on) { g_pause_screen.store(on, std::memory_order_relaxed); }
bool PauseScreen() { return g_pause_screen.load(std::memory_order_relaxed); }
std::atomic<bool> g_panel_below{false};
void SetPanelBelow(bool below) { g_panel_below.store(below, std::memory_order_relaxed); }
// under the theater screen (user 2026-12-09: the co-op page's keyboard and players under the main menu)
constexpr float kPanelBelowScreen = 2.6f, kPanelBelowGap = 0.05f;

void SetTags(const float (*at)[3], const float* width, int n) {
    g_tag_count = std::max(0, std::min(n, int(kMaxTags)));
    for (int i = 0; i < g_tag_count; i++) {
        std::memcpy(g_tag_at[i], at[i], sizeof g_tag_at[i]);
        g_tag_width[i] = width[i];
    }
}

float g_icon_at[kIcons][3];
float g_icon_size[kIcons] = {};
void SetIcons(const float (*at)[3], const float* size) {
    for (uint32_t i = 0; i < kIcons; i++) {
        g_icon_size[i] = at && size ? size[i] : 0.0f;
        if (at) std::memcpy(g_icon_at[i], at[i], sizeof g_icon_at[i]);
    }
}

// whether either eye sees a thing of this size there, with room to spare for the head's turn until it's shown: a layer the
// headset's compositor needn't have
bool InView(const float* p, float size) {
    for (int e = 0; e < 2; e++) {
        const XrView& v = g_shown_views[e];
        const XrQuaternionf& q = v.pose.orientation;
        const XrVector3f o = Rotate({-q.x, -q.y, -q.z, q.w}, {p[0] - v.pose.position.x, p[1] - v.pose.position.y, p[2] - v.pose.position.z});
        const float r = size * 0.75f;
        if (o.x * o.x + o.y * o.y + o.z * o.z < 4 * r * r) return true;  // (right at the eye)
        const float z = -o.z + r;
        if (z <= 0.02f) continue;
        const float x = o.x / z, y = o.y / z, m = r / z + 0.25f;
        if (x > std::tan(v.fov.angleLeft) - m && x < std::tan(v.fov.angleRight) + m && y < std::tan(v.fov.angleUp) + m &&
            y > std::tan(v.fov.angleDown) - m)
            return true;
    }
    return false;
}

void SetRoomEyes(bool on) { g_room_eyes = on; }

void EndFrame(bool drawn, bool theater, bool panel, bool card, bool tip, bool score) {
    g_last_theater.store(theater || !Stereo(), std::memory_order_relaxed);
    struct Unlock {
        ~Unlock() {
            if (g_frame_locked) g_session_lock.unlock();
            g_frame_locked = false;
        }
    } unlock;
    if (!g_frame_begun) return;
    g_frame_begun = false;
    // the theater screen goes in front of the head each time play hands over to it (user: after quitting a level the
    // menu was off to the side, where the room's forward was at the start): from play's last views, upright, its
    // yaw; and at the game's start, ahead of the head wherever it is (user 2026-12-09: not where the room's forward
    // was last run)
    static bool from_play = true;
    static XrPosef screen_at{{0, 0, 0, 1}, {0, 0, -kScreenDistance}};
    if (Stereo() && !theater) {
        from_play = true;
        // the eyes as drawn: the views they were drawn with, then the next frame's draws take the ones just located
        XrCompositionLayerProjectionView pv[2] = {{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},
                                                  {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
        for (int e = 0; e < 2; e++) {
            // (an eye not drawn this frame: its last picture, from the views it was drawn with)
            if ((g_eyes_drawn & (1 << e)) || !g_shown_ok[e]) g_shown_views[e] = g_render_views[e], g_shown_ok[e] = true;
            pv[e].pose = g_shown_views[e].pose;
            // (dev view: the compositor told the headset's own look, so it doesn't turn the picture back to it)
            if (g_dev_view.load(std::memory_order_relaxed)) pv[e].pose.orientation = g_real_q[e];
            pv[e].fov = g_shown_views[e].fov;
            pv[e].subImage.swapchain = g_eye_chain[e];
            pv[e].subImage.imageRect = {{0, 0}, {int32_t(g_eye_rect[e].width), int32_t(g_eye_rect[e].height)}};
        }
        XrCompositionLayerProjection proj{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        proj.space = g_local;
        proj.viewCount = 2;
        proj.views = pv;
        // the settings panel beside the paused game's menu: the hud plane's place in the room (vulkan.cpp HudMatrix:
        // 1.5 m ahead of the head's level forward as the pause came, 1.02 m each side), the panel to its right
        static bool placed = false;
        static XrPosef at{};
        if (!panel) placed = false;
        if (panel && !placed && g_views_valid) {
            placed = true;
            const XrPosef& h = g_render_views[0].pose;
            const XrQuaternionf& q = h.orientation;
            float fx = -2 * (q.x * q.z + q.w * q.y), fz = -(1 - 2 * (q.x * q.x + q.y * q.y));  // -z rotated
            float yaw = std::atan2(-fx, -fz), l = std::sqrt(fx * fx + fz * fz);
            if (l < 1e-3f) fx = 0, fz = -1, l = 1;
            XrPosef hud;
            hud.position = {0.5f * (h.position.x + g_render_views[1].pose.position.x) + fx / l * kPanelMenuDistance,
                            0.5f * (h.position.y + g_render_views[1].pose.position.y),
                            0.5f * (h.position.z + g_render_views[1].pose.position.z) + fz / l * kPanelMenuDistance};
            hud.orientation = {0, std::sin(yaw * 0.5f), 0, std::cos(yaw * 0.5f)};
            at = PanelBeside(hud, kPanelMenuHalfWidth, kPanelBesideHud);
        }
        XrCompositionLayerQuad over{XR_TYPE_COMPOSITION_LAYER_QUAD};
        over.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;  // imgui over clear: premultiplied
        over.space = g_local;
        over.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        over.subImage.swapchain = g_panel;
        over.subImage.imageRect = {{0, 0}, {int32_t(kScreenW), int32_t(kScreenH)}};
        over.pose = at;
        over.size = {kPanelBesideHud, kPanelBesideHud * kScreenH / kScreenW};
        // the test checklist's card over the back of the left wrist, a little up, and the hint just over the off hand:
        // each turned to face the head
        g_card_size = {};
        XrPosef tip_pose{{0, 0, 0, 1}, {0, 0, 0}};
        XrExtent2Df tip_size{};
        if ((card || tip) && !panel) {
            Controls c;
            {
                std::lock_guard lock(g_controls_lock);
                c = g_controls;
            }
            if (c.hand_ok[0] && c.aim_ok[0] && c.head_ok) {
                XrQuaternionf aq{c.aim[0][0], c.aim[0][1], c.aim[0][2], c.aim[0][3]};
                auto facing = [&](XrVector3f off, float up) {
                    XrVector3f o = Rotate(aq, off);
                    XrVector3f p{c.hand[0][0] + o.x, c.hand[0][1] + o.y + up, c.hand[0][2] + o.z};
                    float dx = c.head[0] - p.x, dy = c.head[1] - p.y, dz = c.head[2] - p.z;
                    float yaw = std::atan2(dx, dz), tilt = -std::atan2(dy, std::sqrt(dx * dx + dz * dz));
                    XrQuaternionf qy{0, std::sin(yaw * 0.5f), 0, std::cos(yaw * 0.5f)};
                    float sx = std::sin(tilt * 0.5f), cx = std::cos(tilt * 0.5f);
                    // qy * qx (the tilt about the quad's own x, then the turn)
                    return XrPosef{{qy.w * sx, qy.y * cx, -qy.y * sx, qy.w * cx}, p};
                };
                if (card) {
                    g_card_pose = facing({0, 0.02f, 0.07f}, 0.09f);  // toward the wrist from the grip
                    g_card_size = {kCardMetres, kCardMetres * kCardH / kCardW};
                }
                if (tip) {
                    tip_pose = facing({0, 0, -0.04f}, 0.04f);  // ahead of the grip, just over the hand
                    tip_size = {kTipMetres, kTipMetres * kTipH / kCardW};
                }
            }
        }
        XrCompositionLayerQuad wrist{XR_TYPE_COMPOSITION_LAYER_QUAD};
        wrist.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        wrist.space = g_local;
        wrist.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        wrist.subImage.swapchain = g_screen;
        wrist.subImage.imageRect = {{0, 0}, {int32_t(kCardW), int32_t(kCardH)}};
        wrist.pose = g_card_pose;
        wrist.size = g_card_size;
        XrCompositionLayerQuad hint = wrist;
        hint.subImage.imageRect = {{0, int32_t(kTipY)}, {int32_t(kCardW), int32_t(kTipH)}};
        hint.pose = tip_pose;
        hint.size = tip_size;
        // the partners' name tags: each strip on a quad over the partner's head, turned to face this head (upright:
        // a name reads level however the head tilts). Layers have no depth, so a tag shows through walls: where they are
        XrCompositionLayerQuad tags[kMaxTags];
        int tag_count = 0;
        if (g_tag_count > 0 && !panel) {
            Controls c;
            {
                std::lock_guard lock(g_controls_lock);
                c = g_controls;
            }
            if (c.head_ok)
                for (int i = 0; i < g_tag_count; i++) {
                    const float* p = g_tag_at[i];
                    float yaw = std::atan2(c.head[0] - p[0], c.head[2] - p[2]);
                    XrCompositionLayerQuad& q = tags[tag_count++];
                    q = wrist;
                    q.subImage.imageRect = {{int32_t(kTagX), int32_t(i * kTagStep)}, {int32_t(kTagW), int32_t(kTagH)}};
                    q.pose = {{0, std::sin(yaw * 0.5f), 0, std::cos(yaw * 0.5f)}, {p[0], p[1], p[2]}};
                    q.size = {g_tag_width[i], g_tag_width[i] * kTagH / kTagW};
                }
        }
        // the body's icons: each on a quad at its grab zone, turned to the head (upright, its tilt toward the eyes)
        XrCompositionLayerQuad icons[kIcons];
        int icon_count = 0;
        if (!panel) {
            Controls c;
            {
                std::lock_guard lock(g_controls_lock);
                c = g_controls;
            }
            if (c.head_ok)
                for (uint32_t i = 0; i < kIcons; i++) {
                    if (g_icon_size[i] <= 0) continue;
                    const float* p = g_icon_at[i];
                    if (stereo::LeanHere('i') && !InView(p, g_icon_size[i])) continue;
                    float dx = c.head[0] - p[0], dy = c.head[1] - p[1], dz = c.head[2] - p[2];
                    float yaw = std::atan2(dx, dz), tilt = -std::atan2(dy, std::sqrt(dx * dx + dz * dz));
                    XrQuaternionf qy{0, std::sin(yaw * 0.5f), 0, std::cos(yaw * 0.5f)};
                    float sx = std::sin(tilt * 0.5f), cx = std::cos(tilt * 0.5f);
                    XrCompositionLayerQuad& q = icons[icon_count++];
                    q = wrist;
                    q.subImage.imageRect = {{int32_t(kIconX[i]), int32_t(kIconY)}, {int32_t(kIconSize), int32_t(kIconSize)}};
                    q.pose = {{qy.w * sx, qy.y * cx, -qy.y * sx, qy.w * cx}, {p[0], p[1], p[2]}};
                    q.size = {g_icon_size[i], g_icon_size[i]};
                }
        }
        // onslaught's score: head-locked as the hud's plane (vulkan.cpp HudMatrix: 1.5 m ahead of the eyes as drawn),
        // at its top middle between the health and the ammunition (user 2026-12-10)
        // and the lives under the health (the health bar's middle about 0.56 m left of the middle, its health packs'
        // row 0.33 m up: the headset shot of the score's strip)
        XrCompositionLayerQuad strip = wrist, lives = wrist;
        strip.size = {}, lives.size = {};
        if (score && !panel) {
            constexpr float kAhead = 1.5f, kUp = 0.44f, kWidth = 0.46f, kLivesLeft = -0.58f, kLivesUp = 0.24f,
                            kLivesWidth = 0.23f;
            const XrPosef& a = g_shown_views[0].pose;
            const XrPosef& b = g_shown_views[1].pose;
            auto at = [&](float x, float y) {
                XrVector3f o = Rotate(a.orientation, {x, y, -kAhead});
                return XrPosef{a.orientation, {0.5f * (a.position.x + b.position.x) + o.x,
                                               0.5f * (a.position.y + b.position.y) + o.y,
                                               0.5f * (a.position.z + b.position.z) + o.z}};
            };
            strip.pose = at(0, kUp);
            const uint32_t long_w = g_score_w.load(std::memory_order_relaxed), sw = long_w ? long_w : kScoreW;
            const float per = kWidth / kScoreW * (long_w ? kScoreLong : 1.0f);  // metres a pixel
            strip.subImage.imageRect = {{0, int32_t(kScoreY)}, {int32_t(sw), int32_t(kScoreH)}};
            strip.size = {per * sw, per * kScoreH};
            lives.pose = at(kLivesLeft, kLivesUp);
            lives.subImage.imageRect = {{int32_t(kLivesX), int32_t(kScoreY)}, {int32_t(kLivesW), int32_t(kScoreH)}};
            lives.size = {kLivesWidth, kLivesWidth * kScoreH / kLivesW};
            if (long_w) lives.size = {};
        }
#ifdef __ANDROID__
        // the headset's own sharpening as it puts the eyes on its lenses (VR GRAPHICS, user 2026-12-23)
        XrCompositionLayerSettingsFB sharp{XR_TYPE_COMPOSITION_LAYER_SETTINGS_FB};
        if (const uint32_t how = game::Opt().vr_sharpening; g_layer_ext && how) {
            sharp.layerFlags = how == 1 ? XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SHARPENING_BIT_FB
                                        : XR_COMPOSITION_LAYER_SETTINGS_QUALITY_SHARPENING_BIT_FB;
            proj.next = &sharp;
        }
#endif
        const XrCompositionLayerBaseHeader* layers[6 + kMaxTags + kIcons] = {
            reinterpret_cast<XrCompositionLayerBaseHeader*>(&proj), reinterpret_cast<XrCompositionLayerBaseHeader*>(&over)};
        XrFrameEndInfo ei{XR_TYPE_FRAME_END_INFO};
        ei.displayTime = g_display_time;
        ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        ei.layerCount = drawn && g_views_valid ? (panel && placed ? 2 : 1) : 0;
        if (panel && placed) g_ui_pose = over.pose, g_ui_size = over.size;
        {
            std::lock_guard lock(g_menu_lock);
            g_panel_up = panel && placed, g_theater_up = false;
        }
        bool in_play = ei.layerCount == 1;
        for (int i = 0; in_play && i < icon_count; i++)
            layers[ei.layerCount++] = reinterpret_cast<XrCompositionLayerBaseHeader*>(&icons[i]);
        for (int i = 0; in_play && i < tag_count; i++)
            layers[ei.layerCount++] = reinterpret_cast<XrCompositionLayerBaseHeader*>(&tags[i]);
        if (in_play && g_card_size.width > 0)
            layers[ei.layerCount++] = reinterpret_cast<XrCompositionLayerBaseHeader*>(&wrist);
        if (ei.layerCount >= 1 && !(panel && placed) && tip_size.width > 0)
            layers[ei.layerCount++] = reinterpret_cast<XrCompositionLayerBaseHeader*>(&hint);
        if (in_play && strip.size.width > 0)
            layers[ei.layerCount++] = reinterpret_cast<XrCompositionLayerBaseHeader*>(&strip);
        if (in_play && lives.size.width > 0)
            layers[ei.layerCount++] = reinterpret_cast<XrCompositionLayerBaseHeader*>(&lives);
        ei.layers = layers;
        FrameReport(ei.layerCount);
        XrResult r = EndTimed(ei);
        if (XR_FAILED(r)) LOG_FIRST(4, "xr: xrEndFrame failed (%s)", ResultName(r));
        g_render_views[0] = g_next_views[0];
        g_render_views[1] = g_next_views[1];
        return;
    }
    XrCompositionLayerQuad quad{XR_TYPE_COMPOSITION_LAYER_QUAD};
    quad.space = g_local;
    quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
    quad.subImage.swapchain = g_screen;
    quad.subImage.imageRect = {{0, 0}, {int32_t(kScreenW), int32_t(kScreenH)}};
    if (g_room_eyes && g_views_valid) {
        // the interrogation room (room.h): the eyes drawn with it, the game's frame on the folder (the menus) or the
        // TV (films), the co-op panel on the folder's right page; the pointer follows the screen where it is
        from_play = true;  // (leaving the room: the plain theater screen goes in front of the head again)
        XrCompositionLayerProjectionView pv[2] = {{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},
                                                  {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
        for (int e = 0; e < 2; e++) {
            pv[e].pose = g_render_views[e].pose, pv[e].fov = g_render_views[e].fov;
            pv[e].subImage.swapchain = g_eye_chain[e];
            pv[e].subImage.imageRect = {{0, 0}, {int32_t(g_eye_extent.width), int32_t(g_eye_extent.height)}};
        }
        XrCompositionLayerProjection proj{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        proj.space = g_local, proj.viewCount = 2, proj.views = pv;
        float p[3], q[4], sz[2];
        const bool show = room::ScreenQuad(p, q, sz);
        if (show) quad.pose = {{q[0], q[1], q[2], q[3]}, {p[0], p[1], p[2]}}, quad.size = {sz[0], sz[1]};
        XrCompositionLayerQuad side = quad;
        side.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        side.subImage.swapchain = g_panel;
        const bool on_page = panel && room::PanelQuad(p, q, sz);
        if (on_page) side.pose = {{q[0], q[1], q[2], q[3]}, {p[0], p[1], p[2]}}, side.size = {sz[0], sz[1]};
        const XrCompositionLayerBaseHeader* rl[3];
        uint32_t n = 0;
        rl[n++] = reinterpret_cast<XrCompositionLayerBaseHeader*>(&proj);
        if (show) rl[n++] = reinterpret_cast<XrCompositionLayerBaseHeader*>(&quad);
        if (on_page) rl[n++] = reinterpret_cast<XrCompositionLayerBaseHeader*>(&side);
        g_ui_pose = on_page ? side.pose : quad.pose, g_ui_size = on_page ? side.size : quad.size;
        {
            std::lock_guard lock(g_menu_lock);
            g_panel_up = on_page, g_theater_up = show && drawn;
            g_screen_pose = quad.pose, g_screen_size = quad.size;
        }
        XrFrameEndInfo ei{XR_TYPE_FRAME_END_INFO};
        ei.displayTime = g_display_time;
        ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        ei.layerCount = drawn ? n : 0;
        ei.layers = rl;
        FrameReport(ei.layerCount);
        XrResult r = EndTimed(ei);
        if (XR_FAILED(r)) LOG_FIRST(4, "xr: xrEndFrame failed (%s)", ResultName(r));
        g_render_views[0] = g_next_views[0];
        g_render_views[1] = g_next_views[1];
        return;
    }
    if (from_play && g_views_valid) {
        from_play = false;
        const XrPosef& h = g_render_views[0].pose;
        const XrQuaternionf& q = h.orientation;
        float fx = -2 * (q.x * q.z + q.w * q.y), fz = -(1 - 2 * (q.x * q.x + q.y * q.y));  // -z rotated
        float l = std::sqrt(fx * fx + fz * fz);
        if (l < 1e-3f) fx = 0, fz = -1, l = 1;
        float yaw = std::atan2(-fx, -fz);
        screen_at.position = {0.5f * (h.position.x + g_render_views[1].pose.position.x) + fx / l * kScreenDistance,
                              0.5f * (h.position.y + g_render_views[1].pose.position.y),
                              0.5f * (h.position.z + g_render_views[1].pose.position.z) + fz / l * kScreenDistance};
        screen_at.orientation = {0, std::sin(yaw * 0.5f), 0, std::cos(yaw * 0.5f)};
        LOGR("xr: the theater screen placed ahead of the head (yaw %.0f deg)", yaw * 57.3f);
    }
    quad.pose = screen_at;
    quad.size = {kScreenMetres, kScreenMetres * kScreenH / kScreenW};
    g_ui_pose = quad.pose, g_ui_size = quad.size;
    // the settings panel beside the title's menus: to the right of the theater screen
    XrCompositionLayerQuad side = quad;
    side.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    side.subImage.swapchain = g_panel;
    side.size = {kPanelBesideScreen, kPanelBesideScreen * kScreenH / kScreenW};
    if (panel && g_views_valid) {
        side.pose = PanelBeside(screen_at, kScreenMetres * 0.5f, kPanelBesideScreen);
        if (g_panel_below.load(std::memory_order_relaxed)) {
            // its top just under the screen's bottom, the same way, the same distance
            side.size = {kPanelBelowScreen, kPanelBelowScreen * kScreenH / kScreenW};
            side.pose = screen_at;
            side.pose.position.y -= 0.5f * (kScreenMetres * kScreenH / kScreenW) + kPanelBelowGap + 0.5f * side.size.height;
        }
        g_ui_pose = side.pose, g_ui_size = side.size;
    }
    {
        std::lock_guard lock(g_menu_lock);
        g_panel_up = panel && g_views_valid, g_theater_up = drawn;
        g_screen_pose = quad.pose, g_screen_size = quad.size;
    }
    const XrCompositionLayerBaseHeader* layers[] = {reinterpret_cast<XrCompositionLayerBaseHeader*>(&quad),
                                                    reinterpret_cast<XrCompositionLayerBaseHeader*>(&side)};
    XrFrameEndInfo ei{XR_TYPE_FRAME_END_INFO};
    ei.displayTime = g_display_time;
    ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    ei.layerCount = drawn ? (panel && g_views_valid ? 2 : 1) : 0;
    ei.layers = layers;
    FrameReport(ei.layerCount);
    XrResult r = EndTimed(ei);
    if (XR_FAILED(r)) LOG_FIRST(4, "xr: xrEndFrame failed (%s)", ResultName(r));
    g_render_views[0] = g_next_views[0];
    g_render_views[1] = g_next_views[1];
}

// Touch → the Xbox pad. sticks and triggers as they are; A B X Y on the same letters; grips as the black (right)
// and white (left) buttons; stick clicks as the thumb buttons. the left menu button is START on a tap and BACK when
// held half a second (touch has no back button and no d-pad: the game's menus move with the stick)
void ApplyPad(int port, input::Pad& p) {
    if (port != 0 || !Active()) return;
    Controls c;
    {
        std::lock_guard lock(g_controls_lock);
        c = g_controls;
        if (g_dev_hands_on) {
            // dev hands: their buttons to the game as the controllers' would go
            c.live = true;
            for (int h = 0; h < 2; h++) c.grip[h] = g_dev_hands[h].grip, c.trigger[h] = g_dev_hands[h].trigger;
            c.a = g_dev_hands[1].primary, c.x = g_dev_hands[0].primary;
        }
    }
    using clock = std::chrono::steady_clock;
    static clock::time_point menu_down;
    static bool menu_was = false, back_sent = false;
    static clock::time_point start_until;
    auto now = clock::now();
    bool start = false, back = false;
    // the settings panel (blackquest's cheats and vr settings) comes with the game's own menus, beside them (user:
    // no button combo; vr_body.cpp), and the game keeps its input
    if (c.menu && !menu_was) {
        menu_down = now;
        back_sent = false;
    }
    if (c.menu && !back_sent && now - menu_down >= std::chrono::milliseconds(500)) back_sent = true;
    if (c.menu && back_sent) back = true;
    // a tap: START held for a few frames after the release, so the game's poll sees it
    if (!c.menu && menu_was && !back_sent) start_until = now + std::chrono::milliseconds(100);
    if (now < start_until) start = true;
#ifndef __ANDROID__
    {
        // pcvr / steam frame: steamvr keeps the left menu button (index: the system button) for its own dashboard, so
        // the pause is both sticks clicked together, a tap: both down within 300 ms of each other, let go inside
        // 600 ms (held a second they stay co-op's "get me out of here", game_info.cpp PadRescue)
        static clock::time_point down[2], both_at;
        static bool was[2] = {}, both = false;
        for (int h = 0; h < 2; h++)
            if (c.thumb[h] && !was[h]) down[h] = now;
        if (c.thumb[0] && c.thumb[1] && !both) {
            const auto apart = down[0] > down[1] ? down[0] - down[1] : down[1] - down[0];
            if (apart <= std::chrono::milliseconds(300)) both = true, both_at = now;
        }
        if (both && !c.thumb[0] && !c.thumb[1]) {
            both = false;
            if (now - both_at <= std::chrono::milliseconds(600)) start_until = now + std::chrono::milliseconds(100);
        }
        if (both && now - both_at > std::chrono::milliseconds(600)) both = false;
        was[0] = c.thumb[0], was[1] = c.thumb[1];
        if (now < start_until) start = true;
    }
#endif
    {
        // dev_pause: the menu button's tap (START) once, 40 s after the first poll (the pause menu without the
        // controllers)
        static const bool dev_pause = std::filesystem::exists(app::ExeDir() / "dev_pause");
        static const auto first = now;
        static bool tapped = false;
        static std::chrono::steady_clock::time_point dev_until{};
        if (dev_pause && !tapped && now - first > std::chrono::seconds(40)) {
            tapped = true;
            dev_until = now + std::chrono::milliseconds(150);
            LOGR("xr: dev_pause: START");
        }
        if (now < dev_until) p.buttons |= 1 << 4;  // (here: without live controllers the rest isn't reached)
    }
    menu_was = c.menu;
    if (!c.live) return;
    p.connected = true;
    auto axis = [](float v) { return int16_t(std::clamp(v, -1.0f, 1.0f) * 32767.0f); };
    auto analog = [](float v) { return uint8_t(std::clamp(v, 0.0f, 1.0f) * 255.0f); };
    // the pad's own values win when pushed further: a bluetooth controller still works next to touch
    auto further = [](int16_t a, int16_t b) { return std::abs(int(b)) > std::abs(int(a)) ? b : a; };
    p.lx = further(p.lx, axis(c.stick[0][0]));
    p.ly = further(p.ly, axis(c.stick[0][1]));
    p.rx = further(p.rx, axis(c.stick[1][0]));
    p.ry = further(p.ry, axis(c.stick[1][1]));
    // Y is the game's fire mode in play (user 2026-11-26: not on Y, its animation played; the right stick's up is
    // it), kept for the menus (the theater screen)
    const bool y = c.y && LastTheater();
    // the off hand's trigger (the M203's) as a clear press only, past 60% and let go under 40% (user 2026-12-04: the
    // M203 fired as the rifle was: a finger resting on it while gripping)
    static bool lt = false;
    lt = c.trigger[0] > (lt ? 0.4f : 0.6f);
    // a click on the settings panel isn't the game's (user 2026-12-09: CHANGE YOUR NAME on the co-op panel started the
    // mission, the trigger confirming the menu's own row too): A and the right trigger kept from the game while the
    // pointer is on the panel, and till a press begun there is let go
    static bool panel_press = false;
    bool on_panel = false;
    {
        float pu, pv, pt;
        bool th;
        on_panel = PointerHit(c, pu, pv, pt, th) == 2;
    }
    if (on_panel && (c.a || c.trigger[1] > 0.5f)) panel_press = true;
    if (!c.a && c.trigger[1] < 0.2f) panel_press = false;
    const bool panel_click = on_panel || panel_press;
    const uint8_t a[8] = {uint8_t(c.a && !panel_click ? 255 : 0), uint8_t(c.b ? 255 : 0), uint8_t(c.x ? 255 : 0),
                          uint8_t(y ? 255 : 0), analog(c.grip[1]),
                          analog(g_left_grip_taken.load(std::memory_order_relaxed) ? 0.0f : c.grip[0]),
                          analog(g_left_trigger_taken.load(std::memory_order_relaxed) || !lt ? 0.0f : 1.0f),
                          analog(panel_click ? 0.0f : c.trigger[1])};
    for (int i = 0; i < 8; i++) p.analog[i] = std::max(p.analog[i], a[i]);
    if (start) p.buttons |= 1 << 4;
    if (back) p.buttons |= 1 << 5;
    if (c.thumb[0]) p.buttons |= 1 << 6;
    if (c.thumb[1]) p.buttons |= 1 << 7;
}

void Shutdown() {
    if (!g_instance) return;
    // a render thread stuck in a frame doesn't keep the app open: the process ends either way
    std::unique_lock lock(g_session_lock, std::chrono::milliseconds(500));
    if (!lock) {
        LOGR("xr: session busy, exiting without it");
        return;
    }
    LOGR("xr: app quit, session closed");
    Destroy();
}

}  // namespace xr

namespace xr {
// the headset's frame rate (its display period from xrWaitFrame), 72 before the first frame
bool Short() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() <
           g_short_until.load(std::memory_order_relaxed);
}
float DisplayHz() {
    const int64_t p = g_period_ns.load(std::memory_order_relaxed);
    return p > 0 ? 1e9f / float(p) : 72.0f;
}
}  // namespace xr

namespace xr {
// render thread, before EndFrame: the eyes drawn this frame (1 left, 2 right; 3 both)
void SetEyesDrawn(int mask) { g_eyes_drawn = mask; }
}  // namespace xr
