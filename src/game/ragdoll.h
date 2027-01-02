#pragma once
// ragdoll deaths and hit reactions (ragdoll.cpp): our own small verlet ragdoll, the game has no physics for bodies.
// all on the game thread, called from the game's functions other files already wrap
#include <cstdint>

#include "xdk/hle.h"

namespace ragdoll {

bool Enabled();  // the test build (its package), or the ragdoll option; dev_ragdoll_off turns it off
// vr_ally_arms.cpp, 0x97410's wrapper: a character's bones just made (model space, [pose+0x50])
void Composed(uint32_t ch, uint32_t pose);
// cheats.cpp, TakeDamage 0x1E74B0 before the game (ecx the victim; hit record, &dir, damage, part, type, attacker)
void Hit(X86Context& ctx, bool waits = false);  // waits: its victim is another copy's, its death still to come from there
// coop_world.cpp: the death 0x205C60 (victim, &dir, damage), to a corpse 0x1DA240 (after it), let go 0x1DA1A0
void Death(uint32_t ch, uint32_t dir, float dmg);
void Start(X86Context& ctx, uint32_t ch);
void Release(uint32_t ch);
// coop_npcs.cpp, the blast 0x1DF830 (ecx the victim; [esp+0xC] damage, [esp+0x10] &centre), living or dead
void Blast(uint32_t ch, uint32_t centre, float dmg);
// a living one thrown off its balance and catching itself (onslaught's alone: ons_ai.cpp, coop_npcs.cpp for a partner's):
// its body leans the way it was struck, the arms fly out, and it comes back up over kStumbleMs. way: across the ground
constexpr float kStumbleMs = 950;
void Stumble(uint32_t ch, const float way[3]);
bool LastHit(uint32_t ch, float way[3], float& up);  // what last hit it, within 0.4 s: its way, and how far over the feet
// coop_shots.cpp, the player's bullet 0x1DB7B0 after the aim (ecx &origin, [esp+8] &dir, [esp+0xC] range)
void Shot(X86Context& ctx);
// coop_world.cpp, the logic tick 0x1E7FF0 after the game (after the characters' update, before the draw)
void Tick(X86Context& ctx, float dt);
// dev_ragdoll_test: where its target is (world), for the shots, launched rounds and throws (vr_gun.cpp,
// vr_grenade.cpp); false when none. DevFire: the trigger pulled for it (vr_body.cpp DevPad)
bool DevTarget(float* at);
bool DevFire();
bool DevThrowFrom(float* at);  // where a test throw starts (vr_grenade.cpp, the dev hands having no place)

}  // namespace ragdoll
