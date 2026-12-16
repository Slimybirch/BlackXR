// The interrogation room (UPDATE_ROOM.md; the prototype in out/room): the headset's surroundings while the game is
// in its menus, films and loading screens. room.cpp keeps its state (where it stands around the player, the folder,
// the film on the TV, the fan); vulkan.cpp draws it (room_draw.inc) into the eyes; xr.cpp puts the game's screen on
// the folder (the menus) or the CRT (films) and the co-op panel on the folder's right page. All on the render thread.
#pragma once
#include <cstddef>
#include <cstdint>

namespace room {

// column-major 4x4, as the exporter wrote the pivots
struct Mat4 {
    float m[16];
};
Mat4 Identity();
Mat4 Mul(const Mat4& a, const Mat4& b);

// an embedded file of the room's (assets_room: meshes.z, texNN.png, hum.pcm), vulkan.cpp
bool Asset(const char* name, const unsigned char*& data, size_t& size);

// the room is shown (stereo, the game in theater mode, not turned off by dev_noroom)
bool Enabled();
// each theater frame, before drawing: the head, the right pointer and the film playing (sets everything below)
void Update(float dt);
// the game left theater mode (play): the next theater frame places the room around the head again
void Leave();

// the room's space to the headset's local space (metres; the room's -z ahead of the player's chair)
const Mat4& ToLocal();
// a moving part's transform in the room's space (meshes of that part are in its pivot's space): part 1 the fan,
// 2 the folder's left side, 3 its right side (the spine), 5 a reel (times the exported pivot)
Mat4 PartMatrix(int part, const Mat4& exported_pivot);
float Ember();      // the cigarette's glow, 0..1
float Dim();        // the room dimmed for a film on the TV, 0..1
void TvColour(float rgb[3]);

// the quads (local space: position, orientation x y z w, width and height in metres); false: not shown
bool ScreenQuad(float pos[3], float quat[4], float size[2]);
bool PanelQuad(float pos[3], float quat[4], float size[2]);
// the folder's down arrow (room space, drawn by room_draw.inc): its centre and orientation, false when hidden
bool DownButton(Mat4& at, float& size);

// the room's clock (s), for the smoke
float Time();
// the room shown (any thread): the game's thread stops the menus' background film under it (hooks.cpp)
bool Shown();
// a still from the story film now on the TV, for the papers' pictures (room_draw.inc keeps them)
bool StillDue();

}  // namespace room
