// The cheats page's god mode, one-hit kill and infinite grenades. The rest live where the game
// already has a hook: infinite ammo, rapid fire and no recoil with the weapon's, game speed with the frame time
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <string>

#include "game/onslaught.h"
#include "game/range.h"
#include "common/options.h"
#include "game/layout.h"
#include "game/ragdoll.h"
#include "xdk/hle.h"
#include "app/app.h"

using namespace kernel;
using namespace layout;

namespace weapons { std::string HeldCode(); }  // weapons.cpp: the gun in hand's code

namespace {

// character: the player is the one in the world container, its kind 2
constexpr uint32_t kCharKind = 0xC4;
constexpr uint32_t kCharGrenades = 0x286;  // uint16
constexpr uint32_t kCharHealth = 0x2F0;    // float, the difficulty's full at most
constexpr uint32_t kCharDying = 0x384;     // not 0 once it is killed
// byte the scripts set: the player's damage calls (its class's 0x1ED990, 0x1ED700, 0x1ED2B0, 0x1ED5D0, and
// 0x1ED1E0) take nothing while it is
constexpr uint32_t kCharInvulnerable = 0x8F2;
constexpr uint32_t kPlayerKind = 2;

constexpr uint32_t kDifficulty = 0x2014C;  // in the game object, 0 easy to 3 black ops
// full health, as 0x13F10 scales 1.0: easy and normal, then hard and black ops
constexpr float kFullHealth[] = {1200.0f, 750.0f};

uint32_t Player() { return R32(kWorld) ? R32(kWorld) + kWorldPlayer : 0; }

float FullHealth() { return kFullHealth[R32(R32(kGame) + kDifficulty) >= 2]; }

// One-hit kill: a hit of the player's on another character starts from a sliver of health, any damage kills.
// A hit that took nothing gives the health back
constexpr float kSliver = 0.001f;
constexpr float kAkDamage = 0.2f;  // the AK-47's hits take this much more again

struct Doomed {
    uint32_t who = 0;
    float health = 0;
};

Doomed Doom(uint32_t victim, uint32_t attacker) {
    uint32_t me = Player();
    // (onslaught's ONE SHOT card, a partner's too; with HEADSHOTS ONLY the hit's judged after)
    const bool card = me && victim != me && onslaught::ShooterFx(attacker, onslaught::cOneShot) && !onslaught::ShooterFx(attacker, onslaught::kDeckCards + onslaught::uHeads);
    if (!card && (!game::Opt().one_hit_kill || onslaught::CheatsOff() || !me || attacker != me || victim == me)) return {};
    if (R32(victim + kCharDying)) return {};
    float& health = G<float>(victim + kCharHealth);
    if (!(health > kSliver)) return {};
    Doomed kept{victim, health};
    health = kSliver;
    return kept;
}

void Spare(const Doomed& kept) {
    if (!kept.who || R32(kept.who + kCharDying)) return;
    float& health = G<float>(kept.who + kCharHealth);
    if (health > 0) health = kept.health - (kSliver - health);
}

bool g_invulnerable;  // the flag is ours, cleared when god mode goes off

}  // namespace

// the directions two bodies may be pushed apart in (arg 1 the list, args 2 and 3 the shapes; eax the list's end). Two
// upright ones on the very same spot have none, and it returns 0: its caller (0x71CC0) takes the list's start from that
// and counts 0xF.. of them, off the end of the stack (2026-12-21: enemies made on one spot, 10 dumps). Given one, sideways
X86_EXTERN_FUNC(__imp__sub_00071770);
X86_FUNC(sub_00071770) {
    const uint32_t list = R32(ctx.esp + 4);
    __imp__sub_00071770(ctx, base);
    if (ctx.eax) return;
    const float side[4] = {1, 0, 0, 0};
    std::memcpy(HostPtr(list), side, 16);
    ctx.eax = list + 16;
    static int told = 0;
    if (told++ < 5) LOGR("collision: two bodies on one spot, pushed apart sideways");
}

// the settings of the action on top of a brain (ecx the brain: its count at +0x4C0, 0x94 a slot from +0x20): read with
// none there when a new enemy's first action ended as it began (2026-12-21, a null read from the spawn, 0x194E8A).
// The first slot's then, as an empty brain is run without harm (0x187290)
X86_EXTERN_FUNC(__imp__sub_0018D7F0);
X86_FUNC(sub_0018D7F0) {
    const uint32_t brain = ctx.ecx, n = R32(brain + 0x4C0);
    if (n && R32(brain + n * 4 - 4) != 0x4A) {
        __imp__sub_0018D7F0(ctx, base);
        return;
    }
    static int told = 0;
    if (told++ < 5) LOGR("brain %08X: nothing on it, its first slot's settings given", brain);
    ctx.eax = brain + 0x2C;
    ctx.esp += 4;
}

// a picture by name in a page's list (esi the list): with no list, none found. The end page of a won onslaught drew once
// more after a restart had let its pictures go (2026-12-21, 0x148C21: [page +0x24C] 0); its callers take a 0
X86_EXTERN_FUNC(__imp__sub_000BB1A0);
X86_FUNC(sub_000BB1A0) {
    if (ctx.esi) {
        __imp__sub_000BB1A0(ctx, base);
        return;
    }
    static int told = 0;
    if (told++ < 5) LOGR("a page's picture asked of a list let go (from %08X)", R32(ctx.esp));
    ctx.eax = 0;
    ctx.esp += 8;  // (ret 4)
}

// The player's update, a frame (ecx the player, its class's own): god mode fills the health and holds the flag
// its damage calls test
X86_EXTERN_FUNC(__imp__sub_001E5FA0);
X86_FUNC(sub_001E5FA0) {
    uint32_t me = ctx.ecx;
    if (me && me == Player() && R32(me + kCharKind) == kPlayerKind) {
        // dev_god: god mode for test runs without touching black.toml
        static const bool dev_god = std::filesystem::exists(app::ExeDir() / "dev_god");
        const bool god = (game::Opt().god_mode && !onslaught::CheatsOff()) || dev_god || range::Active();
        if ((god || onslaught::Shielded()) && !R32(me + kCharDying)) {
            float& health = G<float>(me + kCharHealth);
            if (god) health = std::max(health, FullHealth());
            G<uint8_t>(me + kCharInvulnerable) = 1;
            g_invulnerable = true;
        } else if (g_invulnerable) {
            G<uint8_t>(me + kCharInvulnerable) = 0;
            g_invulnerable = false;
        }
    }
    __imp__sub_001E5FA0(ctx, base);
}

// A soldier takes a bullet (ecx the victim, the sixth of seven arguments its attacker, ret 0x1C): the
// characters' class, the player's has its own
X86_EXTERN_FUNC(__imp__sub_001E74B0);
// (co-op: coop_npcs.cpp wraps 0x1E74B0 and calls this in the game's place)
void CheatTakeDamage(X86Context& ctx, uint8_t* base) {
    const uint32_t victim = ctx.ecx, attacker = R32(ctx.esp + 0x18), esp = ctx.esp;
    // no victim (a blast on a character already freed): the game reads [victim+0x268] at once and the null page
    // is unmapped (PCVR crash 2026-12-12, 0x1E74C3), so skip the hit as its own ret 0x1C
    if (!victim) return Return(ctx, 0, 7);
    Doomed doomed = Doom(victim, attacker);
    ragdoll::Hit(ctx);  // the hit's point, way and power: a flinch, or the ragdoll's push if it kills
    // the AK-47's hits 20% harder (user 2026-11-29): the game works the damage out inside, so the health it took
    // is taken a fifth again; when that would kill, the hit runs again from a sliver (as one-hit kill), so the
    // death is the game's own (its args are only read, still on the stack)
    const std::string held = weapons::HeldCode();
    const bool ak = !doomed.who && attacker && attacker == Player() && victim != attacker && victim &&
                    (held == "AK1" || held == "AK5") && !R32(victim + kCharDying);
    // (onslaught's QUICK HANDS: half as much again on top)
    const float factor = !doomed.who && attacker && victim != attacker && !R32(victim + kCharDying) ? onslaught::HitFactor(attacker, victim) : 1.0f;
    const float more = (ak ? 1 + kAkDamage : 1.0f) * factor - 1;
    // onslaught's HEADSHOTS ONLY: the hit taken on health it can't get through, then put back, and only a head's done. A
    // head's: the bullet's stats flag 0x20 ([[0x2D12CC]+4]), set by the game's own armour table's word for it (0x1E78F9)
    const bool heads = !doomed.who && victim != Player() && !R32(victim + kCharDying) && onslaught::ShooterFx(attacker, onslaught::kDeckCards + onslaught::uHeads);
    const uint32_t stats = R32(0x2D12CC), flags = stats ? R32(stats + 4) : 0;
    if (stats) W32(stats + 4, flags & ~0x20u);
    const float before = more > 0 ? G<float>(victim + kCharHealth) : 0;
    // dev_hits: each bullet's hit on a character: whose, what it's worth, the health before and after
    static const bool dev_hits = std::filesystem::exists(app::ExeDir() / "dev_hits");
    const float had = dev_hits ? G<float>(victim + kCharHealth) : 0;
    const uint32_t part = R32(esp + 0x10), type = R32(esp + 0x14);
    const float worth = G<float>(esp + 0xC);
    constexpr float kThick = 65536;
    const float own = heads ? G<float>(victim + kCharHealth) : 0;
    if (heads) G<float>(victim + kCharHealth) = own + kThick;
    __imp__sub_001E74B0(ctx, base);
    const bool head = (stats && (R32(stats + 4) & 0x20)) || (part & 0xFF) == 0;  // (part 0 the head: the word's only for this copy's player)
    if (stats) W32(stats + 4, R32(stats + 4) | (flags & 0x20));
    if (heads && !R32(victim + kCharDying)) {
        float& health = G<float>(victim + kCharHealth);
        const float harm = (own + kThick - health) * (1 + more);
        const bool kills = head && harm > 0 && (harm >= own || onslaught::ShooterFx(attacker, onslaught::cOneShot));
        health = kills ? kSliver : head ? own - harm : own;
        if (kills) {
            const uint32_t after = ctx.esp;
            ctx.esp = esp, ctx.ecx = victim;
            __imp__sub_001E74B0(ctx, base);
            ctx.esp = after;
        }
    }
    if (dev_hits)
        LOGR("hit: %08X by %08X (kind %u%s), part %u type %u, worth %.1f, health %.1f -> %.1f, dying %u%s", victim, attacker,
             attacker ? R32(attacker + kCharKind) : 0, attacker == Player() ? ", me" : "", part & 0xFF, type & 0xFF, double(worth),
             double(had), double(G<float>(victim + kCharHealth)), R32(victim + kCharDying), head ? ", the head" : "");
    Spare(doomed);
    if (more > 0 && !heads && !R32(victim + kCharDying)) {
        float& health = G<float>(victim + kCharHealth);
        const float extra = (before - health) * more;
        if (extra > 0 && health > 0) {
            if (health > extra) {
                health -= extra;
            } else {
                const uint32_t after = ctx.esp;
                health = kSliver;
                // (PCVR crash 2026-12-18, exe 0x99a280: the first call leaves ecx as it likes, here 0, and the second
                // read [0+0x268]: the victim given again, as the hit's own thiscall had it)
                ctx.esp = esp, ctx.ecx = victim;
                __imp__sub_001E74B0(ctx, base);
                ctx.esp = after;
            }
        }
    }
}

// A character's animation event (64-bit hash, then a pointer to the character): the throw takes a grenade
// (0x1E8934), the cheat puts the player's back
X86_EXTERN_FUNC(__imp__sub_001E8830);
X86_FUNC(sub_001E8830) {
    uint32_t who = R32(ctx.esp + 0xC);
    uint32_t me = who ? R32(who) : 0;
    bool keep = ((game::Opt().infinite_grenades && !onslaught::CheatsOff()) || range::Active() || onslaught::Fx(onslaught::cFrags)) && me && me == Player();
    uint16_t grenades = keep ? G<uint16_t>(me + kCharGrenades) : 0;
    __imp__sub_001E8830(ctx, base);
    if (keep && G<uint16_t>(me + kCharGrenades) < grenades) G<uint16_t>(me + kCharGrenades) = grenades;
}
