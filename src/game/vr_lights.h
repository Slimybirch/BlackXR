#pragma once
// the lights the game's own data and events give the renderer's lighting pass (vulkan.cpp LightPass; PCVR and Steam
// Frame): the sky's, matched to each level, and the short ones: explosions and muzzle flashes
#include <cstdint>

struct X86Context;

namespace game {

// a point light now, in the game's world
struct SceneLight {
    float pos[3];
    float reach;    // metres to where it's nothing
    float core;     // the size of what glows: full light inside it, inverse square past it
    float rgb[3];   // its colour times its strength
    float wrap;     // how much of it reaches surfaces turned away (a fireball is wide, a muzzle flash isn't)
    bool shadows;
};
// the strongest to someone at `eye`, at most `max`; returns how many. any thread
int SceneLights(const float* eye, SceneLight* out, int max);

// the sky's light: toward it (the game's world, y up, a unit), its colour times its strength, and what's left of the
// picture where it doesn't reach. indoors: the player's own sky seen or not eases it. render thread
void SkyLight(float* dir, float* rgb, float& shade);

// a shot's flash at the muzzle. any thread
void MuzzleFlash(const float* at, float strength, bool own);
// the player's shot: its barrel in the camera's axes (left, up, forward), for the flash's light on the gun and arms
void VrFlashWay(float left, float up, float forward);
// one held for tests (the control's "flash")
void TestMuzzleFlash(const float* at, float seconds);
void TestExplosionHold(const float* at, float radius, float seconds);
// game thread, each tick: whether the sky's light reaches the player
void SkyLightTick(X86Context& ctx);

}  // namespace game
