// onslaught's DUAL WIELD card: the left hand's gun (vr_dual.h). The game has one gun in hand: this one is the same weapon
// fired again through the game's own shot (0x1DBD50, stdcall: the gun, the weapon's +0xF4; it takes no round itself, its
// caller 0x1EEFD0 does), its bullet turned onto the left hand (VrAimShot). Silver, both of them: no rounds to count.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>

#include "core/log.h"
#include "game/layout.h"
#include "game/onslaught.h"
#include "game/range.h"
#include "game/vr_cards.h"
#include "game/vr_dual.h"
#include "kernel/memory.h"
#include "xdk/hle.h"
#include "xr.h"

using namespace kernel;
using namespace layout;

namespace weapons {
std::string HeldCode();
}
namespace game {
bool VrGunAway();      // vr_grenade.cpp
bool VrMeleeHidden();  // vr_body.cpp
void TestEvent(const std::string& name);

namespace {
constexpr uint32_t kGun = 0xF4, kAmmoMode = 0x20, kData = 0xEC, kEntry = 0xE8, kSilenced = 0x108, kRecoil = 0x4C4;
constexpr uint32_t kFire = 0x1DBD50, kEffects = 0x2D1990;
constexpr uint32_t kSprite = 0x4E1F0, kSpriteSize = 0xD0, kSpriteFrame = 0xC9;  // the flash at the gun, in the effects; frames since its shot, 3 over
constexpr float kKickShot = 1.1f, kKickMost = 4.0f, kKickFall = 0.09f, kBoltMs = 55.0f;

uint32_t Player() { return R32(kWorld) + kWorldPlayer; }
int64_t Now() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
std::atomic<bool> g_on{false};
std::atomic<int64_t> g_seen{0}, g_shot{0};
std::atomic<float> g_kick{0};
std::atomic<int> g_dev{0};
std::atomic<float> g_right{0};  // seconds between the right gun's own shots, its trigger held
std::string g_code;
float g_wait = 0;
int g_fired = 0;
int g_pull = 0;  // the shots since the trigger went down
bool g_held = false;
bool g_making = false;  // the left gun's shot is in the game's hands now

// the left gun's flash: an object of our own beside the game's one, its corners as the game made them
uint32_t Sprite() {
    static uint32_t own = 0;
    if (!own && R32(kEffects)) {
        own = mem::AllocSystem(kSpriteSize, 16);
        std::memcpy(HostPtr(own), HostPtr(R32(kEffects) + kSprite), kSpriteSize);
        G<uint8_t>(own + kSpriteFrame) = 3;
    }
    return own;
}
}  // namespace

const char* VrDualKind(const std::string& c) {
    return c == "SMG" || c == "SM5" ? "SMG" : c == "SM3" || c == "MC5" ? "SM3" : c == "MP1" || c == "MP5" ? "MP1" : c == "P90" || c == "P95" ? "P90" : nullptr;
}
bool VrDualOn() { return g_on.load(std::memory_order_relaxed) && Now() - g_seen.load(std::memory_order_relaxed) < 300; }
int VrDualShots() { return g_fired; }
float VrDualKick() {
    const float t = float(Now() - g_shot.load(std::memory_order_relaxed)) / 1000;
    return t > 1 ? 0.0f : g_kick.load(std::memory_order_relaxed) * std::exp(-t / kKickFall);
}
float VrDualBolt() { return std::clamp(1 - float(Now() - g_shot.load(std::memory_order_relaxed)) / kBoltMs, 0.0f, 1.0f); }
int VrDualDev() { return g_dev.load(std::memory_order_relaxed); }
void VrDualDevSet(int bits) { g_dev = bits; }
void VrDualRightShot() {
    static int64_t last = 0;
    static float mean = 0;
    static int n = 0;
    const int64_t now = Now();
    const float gap = float(now - last) / 1000;
    last = now;
    if (gap > 0.13f) return void(n = 0);
    mean = n ? mean + (gap - mean) / float(std::min(n + 1, 20)) : gap;
    if (++n >= 6) g_right = mean;
}
void VrDualReset() { g_code.clear(), g_on = false, g_right = 0; }

void VrDualFrame(const std::string& code, bool hand) {
    const bool on = hand && onslaught::Fx(onslaught::cDual) && VrDualKind(code) && !VrGunAway() && !CardsOpen();
    g_seen = Now();
    g_code = code;
    if (on != g_on.exchange(on)) {
        g_held = true, g_wait = 0;  // (a trigger already down isn't a pull)
        LOGR("dual: the left gun %s (%s)", on ? "out" : "away", code.c_str());
        if (on) xr::Pulse(0, 0.5f, 0.06f), TestEvent("dual_out");
    }
}

void VrDualFire(X86Context& ctx, uint32_t weapon, float dt, float faster) {
    g_wait = std::max(g_wait - dt, -dt);
    if (!VrDualOn() || VrMeleeHidden()) return;
    xr::Hand l, r;
    float head[3];
    const bool dev = VrDualDev() & 1;
    if (!xr::Hands(l, r, head) && !dev) return;
    const bool down = dev || l.trigger > (g_held ? 0.35f : 0.55f), edge = down && !g_held;
    g_held = down;
    if (!down) {
        g_pull = 0;
        return;
    }
    if (edge) g_pull = 0;
    const uint32_t gun = R32(weapon + kGun), data = R32(weapon + kData), entry = R32(weapon + kEntry);
    if (!gun || !data || !entry) return;
    if (g_wait > 0) return;
    const uint8_t mode = G<uint8_t>(gun + kAmmoMode);  // 0 full auto, 1 burst, 2 single, as the right's
    if (const int most = mode == 2 ? 1 : mode == 1 ? 3 : 0; most && g_pull >= most) return;
    float every = G<float>(data + 0x20);
    if (!(every > 0.03f && every < 0.5f)) every = 0.08f;
    every /= std::max(faster, 1.0f);
    // (as fast as the right one really goes: its wait, 0.04 s the uzi's, and the ticks its states take on top: 0.068 s)
    if (const float right = g_right.load(std::memory_order_relaxed); right > 0) every = right;
    else every = std::max(every, 0.068f / std::max(faster, 1.0f));
    g_wait += every;

    const X86Context keep = ctx;
    float& recoil = G<float>(Player() + kRecoil);
    const float recoil_was = recoil;
    // all of the game's own shot, its sound and flash with it (user 2027-01-01: the left's own sounded and looked
    // different): the flash is sent to the left hand on its way (the overrides below)
    VrAimLeft(true);
    g_making = true;
    CallGuest(ctx, kFire, {gun});
    g_making = false;
    recoil = recoil_was;  // (the right hand's)
    VrAimLeft(false);
    ctx = keep;

    g_fired++;
    g_kick = std::min(VrDualKick() + kKickShot, kKickMost);
    g_shot = Now();
    g_pull++;
    range::OnShot(), onslaught::OnShot();
    TestEvent("dual_fire");
    static int told = 0;
    if (told++ % 40 == 0) LOGR("dual: the left %s fired, %d so far, every %.3f s, mode %u%s", g_code.c_str(), g_fired, double(every), mode, G<uint8_t>(weapon + kSilenced) ? ", silenced" : "");
}
}  // namespace game

// the game's flash started (esi the sprite's object, edi the gun's entry; called by the shot, 0x1DBD50): the left's on ours
X86_EXTERN_FUNC(__imp__sub_00159CD0);
X86_FUNC(sub_00159CD0) {
    const uint32_t esi = ctx.esi, own = game::g_making ? game::Sprite() : 0;
    if (own) ctx.esi = own;
    __imp__sub_00159CD0(ctx, base);
    ctx.esi = esi;
}
// moved on a frame (ecx the object), and drawn (esi), its matrix by FlashSprite (hooks.cpp): ours after the game's
X86_EXTERN_FUNC(__imp__sub_0015E6C0);
X86_FUNC(sub_0015E6C0) {
    __imp__sub_0015E6C0(ctx, base);
    const uint32_t own = game::Sprite();
    if (!own || G<uint8_t>(own + game::kSpriteFrame) >= 3) return;
    ctx.ecx = own;
    X86_PUSH32(0u);
    __imp__sub_0015E6C0(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_0016B1E0);
X86_FUNC(sub_0016B1E0) {
    __imp__sub_0016B1E0(ctx, base);
    const uint32_t own = game::Sprite();
    if (!own || !game::VrDualOn() || G<uint8_t>(own + game::kSpriteFrame) >= 3) return;
    const uint32_t esi = ctx.esi;
    ctx.esi = own;
    game::VrAimLeft(true);
    X86_PUSH32(0u);
    __imp__sub_0016B1E0(ctx, base);
    game::VrAimLeft(false);
    ctx.esi = esi;
    game::TestEvent("dual_flash");
}
// the shot's own effect at the right gun (its two calls only): not for the left. In the headset the right's isn't seen, only the
// flash; given to the left muzzle it was a glow hanging ahead of it
X86_EXTERN_FUNC(__imp__sub_00169960);
X86_FUNC(sub_00169960) {
    if (const uint32_t ret = R32(ctx.esp); game::g_making && (ret == 0x1DBE93 || ret == 0x1DBF4F)) return void(ctx.esp += 4 + 20);
    __imp__sub_00169960(ctx, base);
}
