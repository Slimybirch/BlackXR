#pragma once
// Co-op world sync, stage 4: the host's enemies. The host sends its living enemies 30 times a second; on the joining
// copy each is a puppet of the same spawner, made by that spawner when the host has it, driven from the host's
// state with its own AI off, hurt only by the host (its deaths come as world events), let go when the host's is
// gone. Allies stay each copy's own. Stage 5: each copy has the partner's body, an ally driven from the partner's
// states that takes no harm; the host's enemies see it as one of the squad and shoot at it, their puppets on the
// joining copy then shooting at that player. All of it on the game thread.
#include <cstdint>
#include <string>

#include "kernel/kernel.h"

namespace coop::npcs {
void Stop(X86Context& ctx);

void SetMode(bool host, bool puppets, bool body);  // the host sends, the joining copy plays puppets; the partner's body

// host: the living enemies, one entry each, as many as fit; returns how many
int Snapshot(uint8_t* out, int cap, int& bytes);
// joining copy: the host's latest, its level
void OnSnapshot(const uint8_t* p, int bytes, int count, int8_t level, double stamp, uint64_t now);  // stamp: coop::SenderTime's scale
// an enemy run by the copy of the player nearest it (2026-12-22). Joining copy: the ones it runs, for the host; host:
// a player's, its level; whether another copy runs this one; joining copy: the ones it runs and their onslaught kinds
int OwnedSnapshot(uint8_t* out, int cap, int& bytes);
void OnOwned(const uint8_t* p, int bytes, int count, int8_t level, int player, double stamp, uint64_t now);
bool Elsewhere(uint32_t ch);
void Stumbled(uint32_t ch, const float way[3]);  // host: one of onslaught's off its balance (ons_ai.cpp), for the partners to see
int MineNow(uint32_t* chars, int* kinds, int cap);
bool ShooterRunHere(const float* at);  // an enemy's rocket or launched grenade from there is this copy's to send
std::string OwnerLines();
std::string RoomLines();              // the test channel's "owners"
void LogicTick(X86Context& ctx);  // after the logic tick 0x1E7FF0: puppets made and let go
void Died(uint64_t name);         // a puppet of that spawner died here: the host's states of just before do not remake it
void LevelReset();
bool IsBody(uint32_t ch);  // the partner's body: no world event, no puppet
uint64_t BodyGun();       // blackquest: the name of the gun the current partner's body is shown holding (0 its own)
int BodyOf(uint32_t ch);   // blackquest: whose body it is (the partner's player number), -1 none
uint32_t Body();           // the partner's body's character, 0 when none
bool NearBody(const float* p, float r);  // blackquest: near any partner's body (its own projectiles are dropped)
bool ClassReady(uint32_t cls);          // onslaught: a spawner's class (3-9) can be made in this level
void EnsureEnemies(X86Context& ctx);    // and the classes it lacks loaded from the last level's package
int PackageTextures(uint32_t out[2]);   // the texture dictionaries of the character packages loaded here
bool Puppets();            // joining copy: the host's enemies are puppets here now (the host heard)
bool HostsEnemies();
void SetAttackerFix(bool on);  // the test channel       // host: its enemies are the partner's puppets
bool IsHostOwned(uint32_t ch);  // joining copy: a puppet of the host's

struct Counters {
    uint32_t snapshots = 0, made = 0, let_go = 0, driven = 0, refused = 0;
    uint32_t bodies = 0, seen = 0, targeted = 0;  // bodies made; perceptions it was in; the ones that took it
    uint32_t handed = 0;  // changes of hands
};
const Counters& Count();

}  // namespace coop::npcs
