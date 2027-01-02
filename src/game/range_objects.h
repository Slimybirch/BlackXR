// the shooting range's own things to shoot at: steel silhouettes that swing on their hooks and ring, bottles, cans and
// panes (range_objects.cpp; their meshes tools/range_models.py, their drawing native/range_draw.inc)
#pragma once
#include <cstdint>
#include <string>

#include "xdk/hle.h"

namespace range {

enum class ObjKind { Steel, SteelSmall, Bottle, Can, Pane, Board, Bench, Wall };

// pos: the point on the floor or shelf it stands on, in the game's world. yaw: the way its front faces, degrees, as the
// view's (0 toward +z, 90 toward +x): the firing line's yaw + 180 faces the shooter.
// Steel hangs from a post 1.35 m up (56 cm over it the head's top), SteelSmall (half its size) 1.20 m; both posts stand
// on the floor. Pane: a glass 50 x 70 cm, its middle 1.25 m up, in a frame standing on the floor. A bottle is 24.5 cm,
// a can 12.
// Board: the gun wall, 6 m wide, its planks 0.27 to 1.77 m up, its face 3 cm ahead of pos; two pegs reach 10 cm out of it
// 4.5 cm under each gun's place (6 across 0.95 m apart, 3 up 0.42 m apart from 0.65 m). Bench: 1.8 x 0.6 m, its top
// 0.95 m up: bottles and cans stand on it with pos 0.95 m over its floor; a
// bullet goes through its boards and leaves its hole. Wall: one of the street's concrete walls (range_extra.h kWalls), its
// missing back: stops bullets
struct ObjPlace {
    ObjKind kind;
    float pos[3];
    float yaw;
};
constexpr int kMaxObjects = 64;

// all on the game thread. Start copies the places (the first kMaxObjects) and takes the last ones' away
void ObjectsStart(const ObjPlace* places, int count);
void ObjectsStop();
void ObjectsReset();  // everything stood up again, the plates still and clean
// a tick: already called after the game's logic (coop_world.cpp 0x1E7FF0); a second call in the same frame does nothing
void ObjectsTick(X86Context& ctx, float dt);
// a place on the ground moved out of the benches, the gun wall and the concrete walls; true: it was in one
bool KeepOut(float* feet);

struct ObjHit {
    int index;  // in the places given
    ObjKind kind;
    float point[3];
    float distance;  // m, from the muzzle
    bool head;       // a silhouette's head
};
int ObjectsTakeHits(ObjHit* out, int max);  // since the last call, the oldest first
bool ObjectDown(int index);                 // a bottle or pane broken, a can knocked off its place

// the player's bullet or pellet, before the game has it (coop_shots.cpp 0x1DB7B0, after the aim): what's in its way is
// hit when it gets there, and steel stops it (its range cut there)
void Shot(X86Context& ctx);
void Blast(const float* at, float radius);  // vr_lights.cpp 0x1E0970: the game's explosions

std::string DevCommand(X86Context& ctx, const std::string* args, int count);  // coop_control.cpp "rangeobjects"

// the render thread's: what to draw, a copy
struct Instance {
    float m[12];     // rows of its 3x4 to the world
    float tint[4];   // colour and opacity
    float extra[4];  // the sun on it 0..1, a seed, a mark's kind (1 lead on steel, 2 a hole)
};
constexpr int kMaxInstances = 640;
// onslaught's weapon box: two ammo crates under one with a lid (0 shut .. 1 open); null: away. Game thread
struct BoxLook { float at[3], yaw, lid; };
void BoxShow(X86Context& ctx, const BoxLook* look);
bool BoxShown();  // (any thread)
void BoxAway();
bool Drawing();
int DrawList(Instance* out, uint8_t* mesh, int max);  // sorted by mesh

}  // namespace range
