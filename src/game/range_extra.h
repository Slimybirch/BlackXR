// the shooting range's meshes and pictures that are the game's own, read from the player's disc when it opens
// (range_props.cpp LoadWood): its paint tins, the backs its concrete walls lack, and the textures of these and the wood
#pragma once
#include <vector>

#include "game/range_models.h"

namespace range {
struct Extra {
    std::vector<range_models::Vertex> verts;
    std::vector<uint16_t> idx;                                                        // into verts
    range_models::Mesh mesh[range_models::kMeshCount - range_models::kStaticMeshes] = {};  // into idx; count 0: not there
};
const Extra& Extras();  // filled before the objects start, the same from then on
inline bool HasMesh(int m) { return m < range_models::kStaticMeshes || Extras().mesh[m - range_models::kStaticMeshes].count > 0; }
// the pictures: 0 the wood, 1 the tins' labels, 2 the walls' concrete, 3 their foot's; all DXT1 with their mips
struct Picture {
    const uint8_t* texels;
    uint32_t w, h, levels;
};
// the ammo crate (level 0's own, red): as wide, tall and deep; its lid's hinge over and behind its middle
constexpr float kCrateH = 0.216f, kCrateHingeY = 0.155f, kCrateHingeZ = -0.21f, kCrateHalfW = 0.735f, kCrateHalfD = 0.23f;
// the walls: their middle on the ground, yaw the way their missing back faces (the firing line); 5.04 m long
struct Wall { float x, y, z, yaw; };
constexpr Wall kWalls[2] = {{-73.67f, -3.78f, 16.02f, 190}, {-63.77f, -3.78f, 15.375f, 163}};
constexpr float kWallHalf = 2.52f;
constexpr float kTinR = 0.064f;  // a tin's half width
extern float g_tin_h[3];         // how tall each is
constexpr int kPictures = 5;  // (4 the ammo crate's: in the tins' place while onslaught's box stands)
bool GetPicture(int i, Picture& out);
}  // namespace range
