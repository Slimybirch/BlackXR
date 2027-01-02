#pragma once
// BlackQuest: the headset through OpenXR (xr.cpp). Phase 1, "theater mode": the game's finished 2D frame on a
// quad in front of the player, Touch controllers as the game's pad. Without an OpenXR runtime (a phone) Init fails
// and the flat Android path runs as before.
#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>
#include <vector>

namespace input {
struct Pad;
}

namespace xr {

// render thread, before Vulkan: loader, instance, system. False: no headset, stay flat
bool Init();
bool Active();
bool Focused();     // the headset's input is this app's: no system menu over it, worn
bool Short();  // any thread: the headset hardly waits on us, a late frame is near (held 10 s)
float DisplayHz();  // the headset's frame rate (72 before the first frame)
uint32_t MissedFrames();  // display periods with no new frame of ours since the last call
void SetEyesDrawn(int mask);  // render thread, before EndFrame: 1 left, 2 right, 3 both

// Vulkan made through the runtime (XR_KHR_vulkan_enable2): it adds the extensions it needs and picks the GPU
bool CreateVkInstance(const VkInstanceCreateInfo& ci, VkInstance& out);
bool PhysicalDevice(VkInstance instance, VkPhysicalDevice& out);
bool CreateVkDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo& ci, VkDevice& out);

// once the device and its queue exist: session, input, the virtual screen's swapchain
bool CreateSession(VkInstance instance, VkPhysicalDevice pd, VkDevice dev, uint32_t queue_family);

// the virtual screen's swapchain: its images, the format to make their views with (raw bytes, the game's colours
// are already gamma encoded), its size. in stereo the eyes' swapchains instead: the left eye's images, then the
// right's, at one eye's size
const std::vector<VkImage>& ScreenImages();
VkFormat ScreenViewFormat();
VkExtent2D ScreenExtent();
constexpr uint32_t kScreenPxW = 1920, kScreenPxH = 1080;  // the quad screen's and the panel's size
uint32_t ScreenMade();  // how many times the quad screen's swapchain was created
bool Stereo();
// the head's height in local space (metres), any thread; false before the first located view or without stereo
bool HeadHeight(float& y);
// desktop: how far over the floor local space's origin is (stage space; false none: the Quest)
bool LocalOriginHeight(float& y);
bool HeightRebased();  // once after the space the head's height is read in moved (desktop: a steamvr recentre)
// the head's look in local space (radians): yaw about +y, left positive; pitch, up positive
bool HeadAngles(float& yaw, float& pitch);
// dev (the control's "view"): the head turned to yaw, pitch (radians; left, up positive) whatever the headset does
void SetDevView(bool on, float yaw = 0, float pitch = 0);
// the hands' grips and the head's middle in local space (metres, metres a second), from the last frame's sync
struct Hand {
    bool ok;
    float pos[3];
    float vel[3];
    bool aim_ok;     // the aim pose's orientation (x y z w): -z where the controller points, +y its top
    float aim[4];
    float grip;      // the grip button, 0..1
    float trigger;   // 0..1
    bool thumb_touch;    // the thumb on the rest, the stick or a face button
    bool trigger_touch;  // the index finger on the trigger
    bool primary;        // A (right) or X (left)
};
bool Hands(Hand& left, Hand& right, float head[3]);
// hand h's elbow and shoulder from the headset's body tracking (local space), fresh within 0.1 s; false none (xr.cpp)
void SetHandsAway(bool away);  // play's hands taken away (onslaught's end page): Hands says none
bool Elbow(int h, float* elbow, float* shoulder);
void DevElbows(const float* v);  // the tests: left elbow, left shoulder, right elbow, right shoulder; null off
// the settings panel over the menu rather than beside it (the update's prompt, menu.cpp)
void SetPanelFront(bool on);
// dev (dev_reload's script, game thread): hands Hands gives in place of the controllers' (positions, aims, buttons);
// null: the controllers again
void SetDevHands(const Hand* left, const Hand* right);
// the hand steadied as Hands gives it (the gun in it): 0 as it is, 1 low, 2 high, and both hands on the one gun (firmer)
void SetSteady(int hand, int level, bool both);
// (tests: a tremble of so many degrees put on the dev hands; the right one's jitter before and after, since last asked)
std::string SteadyReport(float tremble);
// the view's raise over the headset's own height (user: 15 cm was too much, 5 cm); shared by the renderer and the
// gun in the hand, which must agree on where the room is
constexpr float kEyeRaise = 0.05f;
// the paused game's menu (user 2026-11-26): a window fixed in the room ahead of the head as the pause comes up,
// whichever way the game has turned; 2.5 ft wide 5 ft away (user: half the 5 ft at 2.5 ft, twice as far), then 30%
// bigger (user 2026-11-26)
// (user 2026-12-09: the same size as the title's menus: the theater screen's 3.2 m at 2.6 m, xr.cpp; 2026-12-10:
// half that, 1.6 m at 2.6 m)
constexpr float kMenuDistance = 2.6f, kMenuHalfWidth = 0.8f;
// the settings panel beside it stays where the 5 ft menu at 2.5 ft had it (user: the panel is fine)
constexpr float kPanelMenuDistance = 0.76f, kPanelMenuHalfWidth = 0.762f;
// game thread: the game's rumble on the controllers (left motor the left hand, right the right), 0..65535
void Rumble(uint16_t left, uint16_t right);
// any thread: a short buzz on a hand (0 left, 1 right), over the game's rumble: a shot's kick
void Pulse(int hand, float amplitude, float seconds);
// game thread: the left grip holds the gun (the left hand is at it or on it): kept from the game's white button
void TakeLeftGrip(bool taken);
// game thread: the left trigger pinches a shotgun's shell (at the chest, or one held): kept from the game's grenade
void TakeLeftTrigger(bool taken);
// which an image of ScreenImages is: eye 0 or 1, or the theater screen; and its size
constexpr int kTheater = 2;
constexpr int kPanel = 3;  // the settings panel's own swapchain (beside the game's menus)
bool LastTheater();
// the theater screen holds the paused game's menu, play still up behind it (vulkan.cpp Present)
void SetPauseScreen(bool on);
bool PauseScreen();
// game thread: the panel goes under the theater screen, not beside it (the title menu's CO-OP page)
void SetPanelBelow(bool below);  // the last frame went to the theater screen (menus, films, loading), not the eyes
int ImageEye(uint32_t index);
VkExtent2D ImageExtent(uint32_t index);
// render thread: the part of an eye's image its picture goes in this frame, from the corner, as big as asked or as fits
// (Lean 'x'; 0 0: the eye's own size), which EndFrame then shows
VkExtent2D EyeRect(uint32_t index, uint32_t w, uint32_t h);

// an eye as the frame being drawn sees it, in the local space (openxr: metres, y up, -z ahead): position,
// orientation (x y z w), tangents of the fov's left right up down angles (left and down negative)
struct EyeView {
    float pos[3];
    float quat[4];
    float tan[4];
};
// render thread; false before the headset is first tracked
bool RenderEye(int eye, EyeView& out);

// render thread, each present, in this order. BeginFrame polls the runtime's events, waits for the headset's next
// frame (this paces the game at the display's rate) and says whether to draw one. AcquireScreen gives the image
// to draw (eye 0 or 1, or kTheater); after the draw's submit, ReleaseScreen; EndFrame always, with the screen shown
// when it was drawn: the theater screen, or in stereo both eyes
// render thread, before EndFrame: this frame's eye images hold the interrogation room (native/room.h)
void SetRoomEyes(bool on);
bool BeginFrame();
bool AcquireScreen(int eye, uint32_t& index);
void ReleaseScreen(int eye);
void EndFrame(bool drawn, bool theater = true, bool panel = false, bool card = false, bool tip = false,
              bool score = false);
// the test checklist's card (vr_totest.cpp): imgui drawn into the screen swapchain's top left kCardW x kCardH, shown
// (card) on a small quad over the left wrist facing the head, when the settings panel isn't open; a hint (tip: the
// launchers' "grip over your left shoulder") the strip under it, kTipH high from kTipY, on a smaller quad just over
// the off hand
constexpr uint32_t kCardW = 768, kCardH = 432, kTipY = 448, kTipH = 112;
// the partners' name tags in co-op (vr_tags.cpp): tag i drawn by imgui into the same swapchain at (kTagX, i * kTagStep),
// kTagW x kTagH, in the same pass as the card; SetTags (render thread, before EndFrame, n 0 for none) gives each one's
// place in local space and width in metres, and EndFrame shows it there on a quad turned to the head
constexpr uint32_t kTagX = 800, kTagW = 640, kTagH = 128, kTagStep = 144, kMaxTags = 7;
void SetTags(const float (*at)[3], const float* width, int n);
// the body's icons (vr_icons.cpp: ammo at the chest, grenades at the hip; the third a ring round a weapon in reach): icon i drawn by imgui into the same swapchain
// at (kIconX[i], kIconY), kIconSize square, in the card's pass; SetIcons (render thread, before EndFrame) gives each
// one's place in local space and its size in metres (0: not shown), and EndFrame shows it there turned to the head
constexpr uint32_t kIconY = 600, kIconSize = 240, kIcons = 3;
constexpr uint32_t kIconX[kIcons] = {0, 260, 520};
void SetIcons(const float (*at)[3], const float* size);
// onslaught's score (vr_totest.cpp): a strip drawn by imgui into the same swapchain at (0, kScoreY), kScoreW x kScoreH,
// in the card's pass; EndFrame (score) shows it head-locked at the hud's top middle, between health and ammo
constexpr uint32_t kScoreY = 870, kScoreW = 640, kScoreH = 120;
// the shooting range's longer line: a strip as wide as it needs (to kScoreMaxW), shown at kScoreLong the size (no lives
// beside it then); 0 the usual one
constexpr uint32_t kScoreMaxW = 1440;
constexpr float kScoreLong = 0.72f;
void SetScoreWidth(uint32_t w);
// and its lives (user 2026-12-10) beside it in the swapchain, shown under the hud's health
constexpr uint32_t kLivesX = 660, kLivesW = 320;
// render thread: where the right controller's ray meets the card (0..1 across and down); false: off it or not shown
bool CardPointer(float& u, float& v);
// the settings panel over play (stereo): the screen's swapchain on a quad 1 m ahead of where the head looked when it
// opened, alpha blended over the eyes
// render thread: the touch controllers for the settings panel's navigation (left stick, A), and the right
// controller's pointer: where its ray meets the quad imgui was last shown on (0..1 across and down; false: off it)
// and its trigger. false when not live
struct MenuInput {
    float stick[2];
    float right_y;  // the right stick's up (+) and down: the settings panel scrolls by it
    bool a;
    bool pointing;
    float u, v;
    bool trigger;
};
bool MenuControls(MenuInput& in);
// the game's own menus by a laser (user 2026-11-26, as the settings panel's): the paused menu's plane in play (its
// centre, its level forward x z, its half sizes; null: none), set by the renderer each frame it's up
void SetMenuPlane(const float* centre, const float* fwd, float half_w, float half_h);
// where the right aim ray meets the game's menu (the theater screen, or the paused menu's plane): 0..1 across and
// down; theater: the 16:9 screen (the game's frame inside it), else the frame itself. false when it points at the
// settings panel, or at neither
bool GameMenuPointer(float& u, float& v, bool& theater, bool& trigger);
// the laser's ends (local space) while a menu is up and the ray meets the game's menu plane or the settings panel
bool PointerBeam(float* from, float* to);
// the right controller's pointer (local space: origin, unit direction), its trigger and A; false untracked (room.cpp)
bool RightAim(float origin[3], float dir[3], float& trigger, bool& a);

// the app quitting (sdl's thread): the session and instance handed back to the runtime first
void Shutdown();

// game thread, inside input::Poll: the Touch controllers onto port 0's pad
void ApplyPad(int port, input::Pad& pad);

}  // namespace xr
