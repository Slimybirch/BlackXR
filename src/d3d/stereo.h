#pragma once
// blackquest: the headset's two eyes for the render thread. render_thread.cpp replays each batch once per eye;
// native/vulkan.cpp keeps a set of render targets per eye and the eye's matrix for world draws
namespace stereo {

// 2 while drawing both eyes for the headset, else 1 (flat, or theater mode)
int Eyes();
// render thread: the eye the commands from here on draw for (2: the scope's view, kScopeEye)
void BeginEye(int eye);
constexpr int kScopeEye = 2;
// render thread, each frame's right-eye replay: a scoped gun held near the eye, the frame replayed a third time from
// its scope (vr_gun.cpp VrScopeWanted)
bool Scope();
// render thread, at a frame's first batch: the eye this frame draws alone (the eyes in turns: EYES DRAWN), -1 both
int AltEye();
// render thread: this frame's replay is one eye's alone (the present then draws that eye only)
void SetAltFrame(bool on);

}  // namespace stereo

namespace perf {
void TitleFrame();  // the game's thread, each present: its cpu time for the frame report (vulkan.cpp)
}  // namespace perf
