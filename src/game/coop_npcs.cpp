// Co-op world sync, stage 4: the host's enemies as the joining copy's puppets.
// A character's think is its AI controller's vf0 0x1E5F70 (from the AI manager 0x1B3420); the body then follows
// the controller in the pool update 0x1CCBB0 -> 0x1F08D0: its yaw +0x10, torso +0x14, aim +0x18 and pitch +0x1C in
// degrees, the move vector +0x70 and rate +0x84 for the locomotion blend, crouch +0x40 and the pad bytes +0x41..
// for the weapon. A puppet skips its think, has those written from the host's, is kinematic (+0x3A7: no gravity,
// no physics write back, no ground snap) and is put where the host's is after the pool update.
// The partner's body is made the way the ally spawn 0x1B29D0 makes an ally (0x1AF880 with a squad mate's type) and
// played the same way from the partner's states. The enemies' perception 0x1AD440 takes the nearest seen of the
// four squad slots [AI]+0x22974 (the player one of them) for its target: on the host the body is in an empty one
// for that call, so they turn on it and shoot; the joining copy's puppets of them then shoot from the host's aim,
// at the player the body stands for.
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

#include "app/app.h"
#include "core/log.h"
#include "game/coop.h"
#include "game/coop_motion.h"
#include "game/coop_npcs.h"
#include "game/ragdoll.h"
#include "game/coop_shots.h"
#include "game/coop_world.h"
#include "game/layout.h"
#include "game/onslaught.h"
#include "xdk/hle.h"

namespace weapons { bool DiscFile(const std::string& path, std::vector<uint8_t>& out); }  // weapons.cpp
namespace weapons { bool EnsurePartnerGunModel(X86Context& ctx, const std::string& code); }  // weapons.cpp

using namespace kernel;
using layout::kWorld;

namespace coop::npcs {

namespace {

constexpr uint32_t kPool = 0x2D1980;
constexpr uint32_t kAliveList = 0x79B0;  // flags, cap +4, count +8, array +0xC (holes allowed)
constexpr uint32_t kCharName = 0x08;
constexpr uint32_t kCharPos = 0xA0;
constexpr uint32_t kCharWeapon = 0x29C;
constexpr uint32_t kCharHealth = 0x2F0;
constexpr uint32_t kCharControl = 0x324;
constexpr uint32_t kCharState = 0x384;
constexpr uint32_t kCharTeam = 0x39C;
constexpr uint32_t kCharKinematic = 0x3A7;
constexpr uint32_t kCharHit = 0x3AB;
constexpr uint32_t kControlChar = 0x8C;  // the AI controller's character
constexpr uint32_t kControlAngles = 0x10;  // yaw, torso yaw, aim yaw, pitch
constexpr uint32_t kControlSpeed = 0x20;
constexpr uint32_t kControlCrouch = 0x40;
constexpr uint32_t kControlFire = 0x41;
constexpr uint32_t kControlMove = 0x60;     // the displacement's direction, times +0x20 a second
constexpr uint32_t kControlMoveDir = 0x70;  // for the locomotion's direction
constexpr uint32_t kControlRate = 0x84;
constexpr uint32_t kControlLocomotion = 0x4A; // selects gait instead of S_MVI in 0x17FDF0
constexpr uint32_t kWeaponAim = 0x10;
constexpr uint32_t kWeaponState = 0xD8;   // 4 reloading, 0x1B..0x1D a melee swing
constexpr uint32_t kWeaponBarrel = 0xF4;  // its +0x18 the rounds left in the clip (int16)
constexpr uint32_t kCharAnim = 0x328;     // the animation controller: requests by 0x17F270 (ecx it, eax &request)
constexpr uint32_t kControlReload = 0x44;
constexpr uint32_t kControlMelee = 0x4B;
constexpr uint32_t kControlThrow = 0x4C;
constexpr uint32_t kAnimRequest = 0x17F270;
constexpr uint32_t kWorldLevel = 0x5AEC;
// spawners: the logic manager's two arrays, counts u16 +0x18 and +0x1A
constexpr uint32_t kLogic = 0x2D45D0;
constexpr uint32_t kSpawnerName = 0x08;

constexpr uint32_t kSpawn = 0x1B3030;     // esi the spawner; plain ret: its character at +0x24
constexpr uint32_t kSetPos = 0x1CE660;    // ecx the entity, eax &pos16; plain ret
constexpr uint32_t kTeleport = 0x1CCCA0;  // esi the character, ebx &{x, y, z, yaw degrees}; plain ret
constexpr uint32_t kRelease = 0x1DA1A0;   // stdcall (pool, character); ret 8

constexpr uint64_t kFreshMs = 1500;     // a snapshot older: the host paused or gone, the puppets stand
constexpr uint64_t kSpawnRetryMs = 500;
constexpr uint64_t kGoneMs = 1200;      // absent from the host's that long: let go here
constexpr float kTeleportFar = 2.0f;

#pragma pack(push, 1)
struct Entry {
    uint32_t name_lo, name_hi;
    uint8_t life, crouch, fire, bits;  // bits: 1 a melee swing; 2-8 its alert (0-7); 0x70 the player whose copy runs it
    float pos[3];
    float angles[4];
    float move[3];
    float rate;
    float health;
    float aim[3];
    // its last hit reaction (an animation request 5): counted, its clip, the part hit, from behind
    uint8_t hit_seq, hit_code, hit_part, hit_back;
};
#pragma pack(pop)

struct Puppet {
    Entry e;
    uint64_t at = 0;          // the snapshot it was in
    uint64_t tried = 0;       // the last spawn asked of its spawner
    uint8_t missing = 0;      // why it isn't here (Missing), told once a change
    uint64_t missing_since = 0;
    bool known = false;       // a snapshot had it before: its hit count is the one played
    uint8_t hit_played = 0;
    bool melee = false;       // the host's swing, to start here
    bool melee_was = false;
};

// the host's: each character's last hit reaction
struct Hit {
    uint8_t seq = 0, code = 0, part = 0, back = 0;
};
std::unordered_map<uint64_t, Hit> g_hits;
constexpr uint8_t kStumble = 0xE0;  // a hit reaction's clip from here up: none of the game's, off its balance, the way in 16ths

bool g_host = false, g_puppets = false, g_bodies = false;

// Each enemy run by one player's copy (user 2026-12-22): its AI, its walk and its shots. The host picks whose (Elect:
// the player clearly nearest it, once it fights) and says so in its snapshot; that copy runs the game's own think and
// sends what it does (kNpcOwn), the host's own then a puppet of it and, through the host's snapshot, everyone else's.
// Harm, deaths, spawns and waves stay the host's
struct Owner {
    int player = 0, close = 0;       // whose it is; who has been clearly nearer, since close_at
    uint64_t since = 0, close_at = 0;
    int shut = -1;                   // a player whose copy never answered for it (its unit not there), until
    uint64_t shut_until = 0;
    bool driven = false;             // the owner's states play it here
};
std::unordered_map<uint64_t, Owner> g_owners;    // the host's
std::unordered_map<uint64_t, uint64_t> g_mine;   // joining copy: the ones it runs, since
constexpr uint64_t kOwnerFreshMs = 400;    // the owner's last state older: the host's own AI takes over
constexpr uint64_t kOwnerAnswerMs = 1500;  // and unheard this long: the enemy is the host's again
constexpr uint64_t kOwnerShutMs = 10000;
constexpr uint64_t kOwnerHoldMs = 2500;    // no second change of hands sooner
constexpr uint64_t kOwnerCloseMs = 700;    // nearer this long first
constexpr float kOwnerRatio = 0.7f, kOwnerMargin = 3.0f;  // nearer: under 0.7 of the owner's distance and 3 m less
constexpr uint32_t kCharAlert = 0x398, kControlTarget = 0x280;  // its alert; its chosen target, -1 none
constexpr uint32_t kFightAlert = 3;
bool g_attacker_fix = true;  // a partner's bullet's hit is its body's (the test channel turns it off to compare)

// the partner's body: an ally made here (as the ally spawn 0x1B29D0 makes one, 0x1AF880) and driven from the
// partner's states, the host's enemies seeing it as one of the squad (an empty squad slot during their perception)
constexpr uint32_t kMakeCharacter = 0x1AF880;  // ecx the source, edi the AI's counter; 12 stack args; ret 0x30
constexpr uint32_t kMakeRoom = 0x1E6860;       // edx the pool; al room in the living list (culls one if full)
constexpr uint32_t kAi = 0x2D1988;
constexpr uint32_t kAiCounter = 0xFA4;
constexpr uint32_t kAiFreeControl = 0x22CDC;
constexpr uint32_t kAiSquad = 0x22974;  // four characters, the player among them
constexpr uint32_t kAiBehaviourPool = 0x22C48 + 0x7C; // pointers, used bytes, count; distinct from controllers/living list
constexpr uint32_t kPoolTypes = 0x7A20;  // the character types of 0x40, +0 their model when loaded
constexpr uint32_t kBodyName = 0xC0FFEE00, kBodyNameHi = 0x00C00B0D;
// the squad mates, a soldier: the first loaded; then, for a mission with none of them (the last, 8), one of its own
// soldiers' (an ally all the same: team 0)
constexpr uint32_t kBodyTypes[] = {0x1F, 0x1E, 0x1D, 0x25, 0x24, 0x26, 0x27, 0x29, 0x2A, 0x28};
constexpr uint64_t kBodyRetryMs = 2000;
constexpr uint64_t kBodyGoneMs = 3000;  // the partner gone from this level that long (not paused in it): let go
constexpr float kBodyRun = 6.5f;
struct BodyState {
    uint32_t character = 0, source = 0, sub = 0;
    uint64_t tried = 0, seen = 0;
    float direction[3] = {0, 0, 1}, rate = 0;
    float off[3] = {};  // (Walked's)
    double placed = 0;
    uint64_t gun = 0;  // blackquest: the weapon name its gun model was last asked for (0: the ally's own)
    uint64_t shown = 0;   // the gun whose model it holds (a plain one for a gold, a like one where there's no room)
    uint64_t weapon = 0;  // the weapon to make it with (0: the ally's rifle), and whether it was made with a pistol
    bool pistol = false;
    uint64_t asked = 0;  // the pistol its model was last asked for
};
std::array<BodyState, coop::kMaxPlayers> g_body_states;
BodyState& CurrentBody() { return g_body_states[coop::CurrentPartner()]; }
#define g_body (CurrentBody().character)
#define g_body_src (CurrentBody().source)
#define g_body_sub (CurrentBody().sub)
#define g_body_tried (CurrentBody().tried)
#define g_body_seen (CurrentBody().seen)
#define g_body_dir (CurrentBody().direction)
#define g_body_rate (CurrentBody().rate)
int BodyIndex(uint32_t character) {
    if (!character) return -1;
    for (int i = 0; i < coop::kMaxPlayers; i++)
        if (g_body_states[i].character == character && R32(character + kCharName) == kBodyName + uint32_t(i) &&
            R32(character + kCharName + 4) == kBodyNameHi) return i;
    return -1;
}
std::unordered_map<uint64_t, Puppet> g_state;  // the host's, by spawner name
std::unordered_map<uint64_t, Puppet> g_from_owner;  // on the host: what the owners' copies sent, by the same
std::unordered_map<uint64_t, uint64_t> g_absent;  // this copy's enemies the host has not, since
std::unordered_map<uint64_t, uint64_t> g_died;    // puppets died here, when: the host's older states still have them
constexpr uint64_t kDeadHoldMs = 300;
uint64_t Name(uint32_t lo, uint32_t hi);
// each one's states over its sender's time (coop_motion.h): place, angles, aim, walk, its rate
using Walk = motion::Track<14>;
struct Walked {
    Walk track;
    float turn[4] = {};   // its angles as last taken, whole turns counted
    int from = -1;        // whose copy sent them
    float off[3] = {};    // where it stood from there as it came to be shown, taken back in a moment
    double shown = 0;     // coop::FrameMs when last placed
    uint64_t at = 0;
};
std::unordered_map<uint64_t, Walked> g_walks;
void Walks(const Entry& e, int from, double stamp, uint64_t now) {
    Walked& w = g_walks[Name(e.name_lo, e.name_hi)];
    if (w.from != from) w.track.Clear(), w.from = from, w.shown = 0;
    w.at = now;
    std::array<float, 14> v;
    std::memcpy(&v[0], e.pos, 12);
    for (int i = 0; i < 4; i++) v[size_t(3 + i)] = w.turn[i] = motion::Near(e.angles[i], w.turn[i]);
    std::memcpy(&v[7], e.aim, 12);
    std::memcpy(&v[10], e.move, 12);
    v[13] = e.rate;
    w.track.Add(stamp, v);
}
// its state as shown this frame. On the host an owner's is run on to now: its player's shots, played here as they
// come, were aimed at it where it is by then
Entry Shown(const Puppet& pp) {
    Entry e = pp.e;
    auto it = g_walks.find(Name(e.name_lo, e.name_hi));
    double behind, now;
    if (it == g_walks.end() || !it->second.track.Any() || !coop::SenderTime(it->second.from, behind, now)) return e;
    const auto v = it->second.track.At(g_host ? now : behind);
    std::memcpy(e.pos, &v[0], 12);
    for (int i = 0; i < 4; i++) e.angles[i] = motion::Near(v[size_t(3 + i)], 0);
    std::memcpy(e.aim, &v[7], 12);
    motion::Unit(e.aim);
    std::memcpy(e.move, &v[10], 12);
    e.rate = std::max(v[13], 0.0f);
    return e;
}
uint64_t g_snap_at = 0;
int8_t g_snap_level = -1;
Counters g_count;
uint32_t g_pos = 0;  // 16 aligned scratch

uint64_t NowMs() {
    using namespace std::chrono;
    return uint64_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

uint64_t Name(uint32_t lo, uint32_t hi) { return uint64_t(lo) | uint64_t(hi) << 32; }

uint64_t NameOf(uint32_t ch) { return Name(R32(ch + kCharName), R32(ch + kCharName + 4)); }

// the pool's living characters
template <class F>
void Living(F f) {
    uint32_t pool = R32(kPool);
    if (!pool) return;
    uint32_t list = pool + kAliveList;
    uint32_t cap = std::min(R32(list + 4), 64u);
    uint32_t array = R32(list + 0xC);
    for (uint32_t i = 0; array && i < cap; i++) {
        uint32_t ch = R32(array + i * 4);
        if (ch && R32(ch + kCharState) == 0 && R32(ch + kCharControl) && NameOf(ch)) f(ch);
    }
}

// The bodies' own slots ([0x2D45F4]+0x2960, twenty bytes: 0x1E688B looks for a free one, none and nothing is made),
// living and corpses alike. The game has at most a few living beside its corpses; a co-op's partners, allies and
// both players' enemies fill them, and an enemy of the host's was then refused on the joining copy
constexpr uint32_t kBodyTable = 0x2D45F4, kBodyUsed = 0x2960, kBodySlots = 20;
constexpr uint32_t kCorpseList = 0x79C0;  // of the pool (0x1DA24D), as the living's: count +8, room +4
constexpr uint32_t kPickCorpse = 0x1C4A90;  // edx the list; eax the one to go (the game's own pick, 0x1DA265)
uint32_t g_cleared = 0;
int BodiesTaken() {
    const uint32_t t = R32(kBodyTable);
    int n = 0;
    for (uint32_t i = 0; t && i < kBodySlots; i++) n += G<uint8_t>(t + kBodyUsed + i) != 0;
    return n;
}

// the host's latest is of now: recent, of this level, the host in play in it
bool Fresh(uint64_t now) {
    coop::PartnerScope host(0);
    uint32_t world = R32(kWorld);
    float feet[3];
    return g_snap_at && now - g_snap_at < kFreshMs && world && g_snap_level == G<int8_t>(world + kWorldLevel) &&
           coop::PartnerFeet(feet);
}

// On the joining copy every living AI character of a spawner is the host's, in the host's latest or not (its
// latest may already miss one the host has just killed while the host's bullets still fly here)
// the host's enemies are its while it is heard; allies (team 0) are each copy's own
bool Owning() { return g_puppets && coop::HostHeard(); }

bool HostOwned(uint32_t ch) {
    return Owning() && ch && !IsBody(ch) && R32(ch + kCharState) == 0 && R32(ch + kCharTeam) != 0 &&
           R32(ch + kCharControl) && NameOf(ch) && R32(R32(ch + kCharControl) + kControlChar) == ch;
}

bool BodyAlive() { return g_body && R32(g_body + kCharState) == 0 && NameOf(g_body) == Name(kBodyName + uint32_t(coop::CurrentPartner()), kBodyNameHi); }

// The AI characters' behaviour slots ([AI]+0x22C48+0x7C: pointers, used bytes, count; sixteen). Every AI character
// takes one in 0x1899F0, which writes slot+0x20 even when its search found none (0x189A23-0x189A33: a write at 0x20,
// the crash of a full pool). The game never has sixteen AI characters alive; the partners' bodies (one each, up to
// seven) and the puppets make it reachable
int BehaviourFree(uint32_t ai) {
    uint32_t pool = ai + kAiBehaviourPool;
    uint32_t pointers = R32(pool), used = R32(pool + 4), count = R32(pool + 8);
    int n = 0;
    for (uint32_t i = 0; pointers && used && i < std::min(count, 64u); i++)
        if (!G<uint8_t>(used + i) && R32(pointers + i * 4)) n++;
    return n;
}

bool BehaviourRoom(uint32_t ai) { return BehaviourFree(ai) > 0; }

constexpr int kBodyHeadroom = 2;  // a body is made only with this many free: the level's own enemies keep theirs

// why no body was made (every 10 s at most)
void NoBody(const char* why) {
    static uint64_t at = 0;
    if (NowMs() - at < 10000) return;
    at = NowMs();
    LOGR("coop: no partner's body yet: %s", why);
}

// ---- the co-op body from Naszran Town on every level (user 2026-12-15: its squad mate CAE, type 0x1F) -------------
// CAE's definition, model, textures and animations are only in level 5's Levels\Level_05\Stg_0001\StLevel.bin. On
// another level that package is read into a guest buffer of our own and treated as the level loader treats its own
// (0x1EE057..0x1EE107): 0xB6030 (ebx the package) relocates it in place and registers its TEXTURE and MODELS
// dictionaries in the resource manager's lists (0x2D45D8 +0xC64 / +0xC90, 11 slots each); not 0x144FC0, which the
// loader calls next: it makes the package the level's own ([obj+0x288], its sections); then the type loader 0x1C4C30 (pool, the package's
// resource set [+0xC], 0): with 0 it fills only the pool's types the level's own set lacks, CAE among them, and
// leaves the level's own soldiers as they are. Once a level; the dictionaries it registered go at the next level
constexpr uint32_t kCaeType = 0x1F;
constexpr uint32_t kResourceManager = 0x2D45D8;
struct Package {
    const char* what;
    int from;  // the level it's read from
    uint32_t buf = 0, cap = 0, size = 0;
    uint32_t textures = 0;  // its TEXTURE dictionary (PackageTexture)
    int level = -100;  // the level it was loaded for
    bool in = false;
    bool Holds(uint32_t va) const { return buf && va >= buf && va < buf + size; }
};
Package g_cae{"naszran body", 5};
// onslaught's enemy classes (user 2026-12-21): SHK, SHD, COM and ELT, all four in level 8's package, the way the
// body's is loaded. A spawner's class c (3 REG .. 9 ELT) is type 0x21 + c
Package g_enemies{"enemy classes", 8};

// the package read, relocated and its types given to the pool where the level has none: once a level
bool LoadPackage(X86Context& ctx, uint32_t pool, Package& p) {
    uint32_t world = R32(kWorld);
    int level = world ? G<int8_t>(world + 0x5AEC) : -1;
    if (level == p.level) return p.in;
    p.level = level, p.in = false, p.textures = 0;
    uint32_t res = R32(kResourceManager);
    if (!res || level < 0 || level == p.from) return false;
    // the last level's registrations, if the game hasn't cleared them
    for (uint32_t list : {0xC64u, 0xC90u})
        for (int i = 0; i < 11; i++)
            if (p.Holds(R32(res + list + i * 4))) W32(res + list + i * 4, 0);
    auto free_slots = [&](uint32_t list) { int n = 0; for (int i = 0; i < 11; i++) n += R32(res + list + i * 4) == 0; return n; };
    const int textures = free_slots(0xC64), models = free_slots(0xC90);
    char path[64];
    std::snprintf(path, sizeof path, "Levels\\Level_%02d\\Stg_0001\\StLevel.bin", p.from);
    std::vector<uint8_t> d;
    if (!weapons::DiscFile(path, d) || d.size() < 0x20) {
        LOGR("coop: %s: level %d's StLevel.bin not read", p.what, p.from);
        return false;
    }
    if (p.cap < d.size()) {
        p.buf = mem::AllocContiguous(uint32_t(d.size()), 0, 0xFFFFFFFF, 0x1000);
        p.cap = p.buf ? uint32_t(d.size()) : 0;
    }
    if (!p.buf) {
        LOGR("coop: %s: no memory for %zu bytes", p.what, d.size());
        return false;
    }
    p.size = uint32_t(d.size());
    std::memcpy(HostPtr(p.buf), d.data(), d.size());  // as on disc: relocated in place
    // known before the fix up: its models look their textures up while it runs (the set's own dictionary, relocated just
    // before its models; the package's outer pair, +0x14/+0x18, is empty in these)
    if (const uint32_t set = p.buf + R32(p.buf + 0x0C); !R32(p.buf + 0x14)) p.textures = set + R32(set + 0x1C);
    static constexpr hle::Map kFix = hle::Make({hle::ebx});
    hle::Call(ctx, 0xB6030, kFix, {p.buf});
    static constexpr hle::Map kTypes = hle::Make({hle::stack, hle::stack, hle::stack});
    // (the loader fills every type the level's own set lacks, ones the other package gave included: the body's, loaded
    // when a partner is first seen, put level 5's commando over the enemies': theirs put back)
    std::vector<uint8_t> had(0x2C * 0x40);
    std::memcpy(had.data(), HostPtr(pool + kPoolTypes), had.size());
    hle::Call(ctx, 0x1C4C30, kTypes, {pool, R32(p.buf + 0x0C), 0});
    if (&p == &g_cae && g_enemies.in && g_enemies.level == level)
        for (uint32_t t = 0; t < 0x2C; t++) {
            uint32_t def;
            std::memcpy(&def, had.data() + t * 0x40 + 0x38, 4);
            if (g_enemies.Holds(def)) std::memcpy(HostPtr(pool + kPoolTypes + t * 0x40), had.data() + t * 0x40, 0x40);
        }
    p.in = true;
    // a slot each is taken in the two lists of 11: given back when that leaves the game's own streaming under two (its
    // types are in the pool by now, its textures found through PackageTexture)
    if (free_slots(0xC64) < 2 || free_slots(0xC90) < 2)
        for (uint32_t list : {0xC64u, 0xC90u})
            for (int i = 0; i < 11; i++)
                if (p.Holds(R32(res + list + i * 4))) W32(res + list + i * 4, 0);
    LOGR("coop: %s: level %d's package loaded for level %d (%u bytes at %08X; dictionaries free %d %d, now %d %d)", p.what,
         p.from, level, p.size, p.buf, textures, models, free_slots(0xC64), free_slots(0xC90));
    return true;
}

bool EnsureCae(X86Context& ctx, uint32_t pool) {
    const bool fresh = !g_cae.in;
    if (!LoadPackage(ctx, pool, g_cae)) return false;
    // (either package's: the enemies' one may hold it too, loaded after)
    const uint32_t t = pool + kPoolTypes + kCaeType * 0x40;
    const bool ok = R32(t) && R32(t + 0x38);
    if (fresh) LOGR("coop: naszran body: CAE %s", ok ? "ready" : "not found");
    return ok;
}

void MakeBody(X86Context& ctx, const float feet[3]) {
    uint32_t pool = R32(kPool), ai = R32(kAi);
    if (!pool || !ai || !R32(ai + kAiFreeControl) || BehaviourFree(ai) < kBodyHeadroom) return NoBody("no ai room");
    if (R32(pool + kAliveList + 4) == R32(pool + kAliveList + 8)) return NoBody("pool full");  // full: 0x1E6860 would cull one for it
    uint32_t resources = R32(pool + 0x8528);
    if (!resources || !R32(resources + 0x24)) return NoBody("no resources");
    static constexpr hle::Map kFindType = hle::Make({hle::ecx, hle::stack, hle::stack});
    uint32_t type = 0;
    for (uint32_t t : kBodyTypes) {
        // The pool keeps nonzero pointers for types from previous missions,
        // even after those models have been freed. Require the type in this
        // mission's resource table, as the native type loader (0x1C4C30) does.
        uint32_t definition = hle::Call(ctx, 0x17FC0, kFindType,
                                       {R32(resources + 0x24), R32(0x288A10 + t * 8), R32(0x288A14 + t * 8)});
        if (definition && R32(pool + kPoolTypes + t * 0x40)) {
            type = t;
            break;
        }
    }
    // CAE (Naszran Town's) on every level: the level's own when it has it (level 5), else level 5's package's
    if (type != kCaeType && EnsureCae(ctx, pool)) type = kCaeType;
    if (!type) return NoBody("no body type in this level");
    static constexpr hle::Map kRoomMap = hle::Make({hle::edx});
    if (!(hle::Call(ctx, kMakeRoom, kRoomMap, {pool}) & 0xFF)) return NoBody("no room");  // a free entry of [0x2D45F4]+0x2960
    if (!g_body_src) g_body_src = mem::AllocSystem(0x40, 16), g_body_sub = mem::AllocSystem(0x40, 16);
    std::memset(HostPtr(g_body_src), 0, 0x40);
    std::memset(HostPtr(g_body_sub), 0, 0x40);
    W32(g_body_src + 0x08, kBodyName + uint32_t(coop::CurrentPartner()));
    W32(g_body_src + 0x0C, kBodyNameHi);
    float pos[4] = {feet[0], feet[1], feet[2], 1};
    std::memcpy(HostPtr(g_body_sub + 0x10), pos, 16);
    static constexpr hle::Map kMakeMap = hle::Make({hle::ecx, hle::edi, hle::stack, hle::stack, hle::stack, hle::stack,
                                                    hle::stack, hle::stack, hle::stack, hle::stack, hle::stack,
                                                    hle::stack, hle::stack, hle::stack});
    // the arguments 0x1B29D0 gives it, its weapon's name included
    uint32_t ctl = hle::Call(ctx, kMakeCharacter, kMakeMap,
                             {g_body_src, ai + kAiCounter, type, 1, 0, 0, g_body_sub,
                              CurrentBody().weapon ? uint32_t(CurrentBody().weapon) : 0xD7970000u,
                              CurrentBody().weapon ? uint32_t(CurrentBody().weapon >> 32) : 0x5446127Au, 0, 0, 0,
                              0xFFFFFFFF, 0});
    uint32_t ch = ctl ? R32(ctl + kControlChar) : 0;
    if (!ch) NoBody("not made");
    if (!ch) return;
    G<float>(ch + kCharHealth) = 3.4028235e38f;  // as 0x1B29D0 leaves an ally (0x2B2A39)
    W32(ch + kCharTeam, 0);
    g_body = ch;
    CurrentBody().gun = CurrentBody().shown = 0;  // its gun model is the ally's until the partner's is shown
    CurrentBody().pistol = CurrentBody().weapon != 0;
    g_count.bodies++;
    LOGR("coop: the partner's body %08X made, type %02X, at %.1f %.1f %.1f", ch, type, double(feet[0]),
         double(feet[1]), double(feet[2]));
}

// blackquest (user 2026-12-04): the body shows the gun in the partner's hand. An ally's gun model is the weapon's name
// joined with a suffix (0x1DA8B2 -> 0x1C5CD0: name + 0xE69A1DD748000000 by 0xC09F0, found by 0x1F83E0 in the level's
// resources), set on the character without touching its weapon (its fire is the partner's, replayed by coop_shots).
// a gun this level has no third person model for keeps the last one shown
constexpr uint32_t kResources = 0x2D45D8;
constexpr uint32_t kFindResource = 0x1F83E0;  // stdcall (resources, name lo, name hi): 0 when the level has none
constexpr uint32_t kShowGun = 0x1C5CD0;       // ebx the character; name lo, hi; ret 8
constexpr uint64_t kThirdPerson = 0xE69A1DD748000000ull;

// 0xC09F0: names are 12 base-40 letters, the first the highest digit; b goes after a's last letter
uint64_t JoinNames(uint64_t a, uint64_t b) {
    int empty = 0;  // a's unused letters at the low end
    for (uint64_t p = 40; empty < 12 && a % p == 0; empty++) p = empty < 11 ? p * 40 : p;
    if (empty == 0) return a;
    if (empty == 12) return b;
    uint64_t d = 1;
    for (int k = 0; k < 12 - empty; k++) d *= 40;
    return a + b / d;
}

// a name as the game packs it: '0'-'9' 3-12, 'a'-'z' 13-38, '_' 39 (read off bg1_pst, bg1_asr and the suffix _lod)
constexpr uint64_t PackName(const char* t) {
    uint64_t n = 0, p = 1;
    for (int k = 0; k < 11; k++) p *= 40;
    for (int k = 0; k < 12 && t[k]; k++, p /= 40) {
        char c = t[k];
        uint64_t d = c >= '0' && c <= '9' ? uint64_t(c - '0' + 3) : c >= 'a' && c <= 'z' ? uint64_t(c - 'a' + 13) : 39;
        n += d * p;
    }
    return n;
}
static_assert(PackName("bg1_asr") == 0x5446127AD7970000ull && PackName("_lod") == kThirdPerson);
// the gold guns (weapon variant) have no third person model of their own in any level's guns.bin: the plain one's
constexpr struct { uint64_t gold, plain; } kGoldGuns[] = {
    {PackName("bg1_ak5"), PackName("bg1_ak1")}, {PackName("bg1_as5"), PackName("bg1_asr")},
    {PackName("bg1_hv5"), PackName("bg1_hvy")}, {PackName("bg1_ps5"), PackName("bg1_pst")},
    {PackName("bg1_sh5"), PackName("bg1_shg")}, {PackName("bg1_sm5"), PackName("bg1_smg")},
    {PackName("bg1_sn5"), PackName("bg1_snr")}, {PackName("bg1_gk5"), PackName("bg1_gk1")},
    {PackName("bg1_mg5"), PackName("bg1_mgn")}, {PackName("bg1_mc5"), PackName("bg1_sm3")},
    {PackName("bg1_mp5"), PackName("bg1_mp1")}, {PackName("bg1_p95"), PackName("bg1_p90")},
    {PackName("bg1_m45"), PackName("bg1_m16")}, {PackName("bg1_rm5"), PackName("bg1_rm1")}};

// what's shown for a gun whose model can't be had here, the likest first
constexpr struct { uint64_t gun, like; } kStandIns[] = {
    {PackName("bg1_mgn"), PackName("bg1_pst")}, {PackName("bg1_mgn"), PackName("bg1_gk1")},
    {PackName("bg1_gk1"), PackName("bg1_pst")}, {PackName("bg1_pst"), PackName("bg1_gk1")},
    {PackName("bg1_sm3"), PackName("bg1_smg")}, {PackName("bg1_sm3"), PackName("bg1_mp1")},
    {PackName("bg1_smg"), PackName("bg1_sm3")}, {PackName("bg1_smg"), PackName("bg1_mp1")},
    {PackName("bg1_mp1"), PackName("bg1_smg")}, {PackName("bg1_p90"), PackName("bg1_mp1")},
    {PackName("bg1_p90"), PackName("bg1_smg")}, {PackName("bg1_m16"), PackName("bg1_asr")},
    {PackName("bg1_asr"), PackName("bg1_m16")}, {PackName("bg1_bns"), PackName("bg1_m16")},
    {PackName("bg1_bns"), PackName("bg1_asr")}, {PackName("bg1_rm1"), PackName("bg1_shg")},
    {PackName("bg1_shg"), PackName("bg1_rm1")}, {PackName("bg1_grl"), PackName("bg1_shg")},
    {PackName("bg1_grl"), PackName("bg1_rm1")}, {PackName("bg1_hvy"), PackName("bg1_asr")},
    {PackName("bg1_snr"), PackName("bg1_ak1")}, {PackName("bg1_mp1"), PackName("bg1_ak1")},
    {PackName("bg1_p90"), PackName("bg1_ak1")}, {PackName("bg1_m16"), PackName("bg1_ak1")},
    {PackName("bg1_asr"), PackName("bg1_ak1")}, {PackName("bg1_bns"), PackName("bg1_ak1")},
    {PackName("bg1_rm1"), PackName("bg1_ak1")}, {PackName("bg1_shg"), PackName("bg1_ak1")},
    {PackName("bg1_grl"), PackName("bg1_ak1")}, {PackName("bg1_hvy"), PackName("bg1_ak1")}};

uint64_t Plain(uint64_t name) {
    for (const auto& g : kGoldGuns)
        if (name == g.gold) return g.plain;
    return name;
}
// this level has the gun's third person model
bool HasThirdPerson(X86Context& ctx, uint64_t name) {
    uint64_t model = JoinNames(name, kThirdPerson);
    static constexpr hle::Map kFindMap = hle::Make({hle::stack, hle::stack, hle::stack});
    uint32_t resources = R32(kResources);
    return resources && hle::Call(ctx, kFindResource, kFindMap, {resources, uint32_t(model), uint32_t(model >> 32)});
}
// a gun's world model (a dropped one's): the pickup manager's (*0x2D0D64) table at +0x5844 (count byte; +8 entries
// of 0x18: +0 the gun's name, +8 its pickup model's, +0x10 the pickup type), found as 0x1E0EB0 finds it. 0 without
// one in this level, or with dev_coop_lodgun (the old third person model)
uint32_t WorldModel(X86Context& ctx, uint64_t name) {
    static const bool off = std::filesystem::exists(app::ExeDir() / "dev_coop_lodgun");
    uint32_t mgr = R32(0x2D0D64), table = mgr ? R32(mgr + 0x5844) : 0, resources = R32(kResources);
    if (off || !table || !resources) return 0;
    uint32_t n = G<uint8_t>(table), entries = R32(table + 8);
    for (uint32_t i = 0; entries && i < n; i++) {
        uint32_t e = entries + i * 0x18;
        if ((uint64_t(R32(e)) | uint64_t(R32(e + 4)) << 32) != name) continue;
        static constexpr hle::Map kFindMap = hle::Make({hle::stack, hle::stack, hle::stack});
        return hle::Call(ctx, kFindResource, kFindMap, {resources, R32(e + 8), R32(e + 12)});
    }
    return 0;
}
// (user 2026-12-04: a pistol held like a pistol) an ally holds its gun as its weapon's type says, not as the model
// shown: with a pistol in the partner's hand the body is made with that pistol (the beretta, glock, magnum; the gold
// beretta as the plain), and made again when the partner goes between a pistol and a long gun
constexpr uint64_t kPistols[] = {PackName("bg1_pst"), PackName("bg1_gk1"), PackName("bg1_gk5"), PackName("bg1_mgn"),
                                 PackName("bg1_mg5")};
bool IsPistol(uint64_t name) {
    for (uint64_t p : kPistols)
        if (name == p) return true;
    return false;
}

// "PST" of bg1_pst
std::string CodeOfName(uint64_t name) {
    std::string code;
    for (uint64_t n = name, k = 0; k < 12; k++, n /= 40)
        if (const int d = int(n % 40); k >= 5 && k <= 7) code.insert(0, 1, char(d >= 13 ? 'A' + d - 13 : '0' + d - 3));
    return code;
}

void ShowPartnerGun(X86Context& ctx) {
    uint32_t lo, hi;
    if (!coop::PartnerWeapon(lo, hi)) return;
    uint64_t name = uint64_t(lo) | uint64_t(hi) << 32;
    BodyState& b = CurrentBody();
    if (name == b.gun) return;
    b.gun = name;
    uint32_t world = WorldModel(ctx, name);
    if (!world) world = WorldModel(ctx, Plain(name));
    name = Plain(name), lo = uint32_t(name), hi = uint32_t(name >> 32);
    // (a gun of another level's: its model from there, else the body went on holding the last gun shown)
    if (!world && !HasThirdPerson(ctx, name)) {
        if (weapons::EnsurePartnerGunModel(ctx, CodeOfName(name))) world = WorldModel(ctx, name);
        // no room for it: the nearest gun there is
        for (const auto& s : kStandIns) {
            if (world || HasThirdPerson(ctx, name)) break;
            if (s.gun != name) continue;
            world = WorldModel(ctx, s.like);
            if (world || HasThirdPerson(ctx, s.like)) {
                LOGR("coop: no room for the partner's gun %08X:%08X, one like it shown", hi, lo);
                name = s.like, lo = uint32_t(name), hi = uint32_t(name >> 32);
            }
        }
    }
    b.shown = name;
    if (!world && !HasThirdPerson(ctx, name)) {
        LOGR("coop: the partner's gun %08X:%08X has no third person model in this level", hi, lo);
        return;
    }
    // (user 2026-12-10: the _lod model is flat) the dropped gun's model, as 0x1C5CD0 sets a found one, when the level has it
    if (world) {
        uint32_t look = R32(g_body + 0x258);
        W32(look + 0x0C, world);
        G<uint8_t>(look + 0x1A) = std::max<uint8_t>(G<uint8_t>(look + 0x1A), 1);
        G<uint8_t>(g_body + 0x3A5) = 1;
        G<uint8_t>(g_body + 0x3AC) = 0;
        LOGR("coop: the partner's body holds %08X:%08X (its world model %08X)", hi, lo, world);
        return;
    }
    static constexpr hle::Map kShowMap = hle::Make({hle::ebx, hle::stack, hle::stack});
    hle::Call(ctx, kShowGun, kShowMap, {g_body, lo, hi});
    LOGR("coop: the partner's body holds %08X:%08X", hi, lo);
}

void ReleaseBody(X86Context& ctx) {
    if (BodyAlive()) {
        static constexpr hle::Map kReleaseMap = hle::Make({hle::stack, hle::stack});
        hle::Call(ctx, kRelease, kReleaseMap, {R32(kPool), g_body});
        LOGR("coop: the partner's body let go");
    }
    g_body = 0;
}

// the partner's state to its body's controller: its view's heading for the body, torso and aim, the elevation for
// the pitch, its walk for the locomotion
void DriveBody(uint32_t ctl) {
    const float* f = coop::PartnerForward();
    float h = std::sqrt(f[0] * f[0] + f[2] * f[2]);
    float heading = std::atan2(f[0], f[2]) * 57.2957795f;
    float pitch = h > 0.01f ? -std::atan2(f[1], h) * 57.2957795f : 0.0f;
    float angles[4] = {heading, heading, heading, pitch};
    // blackquest (user): a VR partner's body faces where it walks (its head's way when it stands), its torso and its
    // weapon where its gun in the hand points, the barrel's elevation for the pitch
    float aim[3];
    if (coop::PartnerAim(aim)) {
        float ah = std::sqrt(aim[0] * aim[0] + aim[2] * aim[2]);
        float aim_heading = std::atan2(aim[0], aim[2]) * 57.2957795f;
        float body = heading;
        if (g_body_rate > 0.15f && (g_body_dir[0] != 0 || g_body_dir[2] != 0)) body = std::atan2(g_body_dir[0], g_body_dir[2]) * 57.2957795f;
        angles[0] = body;
        angles[1] = angles[2] = aim_heading;
        angles[3] = ah > 0.01f ? -std::atan2(aim[1], ah) * 57.2957795f : pitch;
    }
    std::memcpy(HostPtr(ctl + kControlAngles), angles, 16);
    G<float>(ctl + kControlSpeed) = 0;
    std::memset(HostPtr(ctl + kControlMove), 0, 16);
    float move[4] = {g_body_dir[0], g_body_dir[1], g_body_dir[2], 0};
    std::memcpy(HostPtr(ctl + kControlMoveDir), move, 16);
    G<float>(ctl + kControlRate) = g_body_rate;
    G<uint8_t>(ctl + kControlCrouch) = coop::PartnerCrouch() ? 1 : 0;
    for (uint32_t b = 0x41; b <= 0x45; b++) G<uint8_t>(ctl + b) = 0;
    G<uint8_t>(ctl + 0x4B) = 0, G<uint8_t>(ctl + 0x4C) = 0;
    G<uint8_t>(g_body + kCharKinematic) = 1;
}

// Once a logic tick: use the sender's locomotion, holding it between packets.
void BodyTick(X86Context& ctx) {
    uint64_t now = NowMs();
    float feet[3];
    bool here = coop::PartnerFeet(feet);
    if (g_body && !BodyAlive()) g_body = 0;
    if (coop::PartnerInLevel()) g_body_seen = now;  // paused in it too: its body stands where it was
    if (coop::PartnerDown()) {  // dead: no body for the enemies to shoot until it is revived
        if (coop::CurrentPartner() == 1) NoBody("the partner down");
        if (g_body) ReleaseBody(ctx);
        return;
    }
    if (!here) {
        if (coop::CurrentPartner() == 1) NoBody("the partner not in this level");
        if (g_body && now - g_body_seen > kBodyGoneMs) ReleaseBody(ctx);
        g_body_rate = 0;  // it stands
        return;
    }
    g_body_seen = now;
    if (!g_body && now - g_body_tried > kBodyRetryMs) {
        g_body_tried = now;
        MakeBody(ctx, feet);
    }
    coop::PartnerMotion(g_body_dir, g_body_rate);
    {
        // a pistol in the partner's hand: the body made with it (its hold), again when that changes
        uint32_t lo, hi;
        uint64_t want = 0;
        if (coop::PartnerWeapon(lo, hi)) {
            uint64_t name = Plain(uint64_t(lo) | uint64_t(hi) << 32);
            if (IsPistol(name)) {
                // (its model brought in first, once a change of gun: the hold comes with it)
                BodyState& b = CurrentBody();
                if (b.asked != name && !HasThirdPerson(ctx, name)) weapons::EnsurePartnerGunModel(ctx, CodeOfName(name));
                b.asked = name;
                if (HasThirdPerson(ctx, name)) want = name;
                // not to be had: any pistol here, for the hold
                for (uint64_t p : kPistols)
                    if (!want && HasThirdPerson(ctx, p)) want = p;
            } else CurrentBody().asked = 0;
        }
        BodyState& b = CurrentBody();
        b.weapon = want;
        if (BodyAlive() && b.pistol != (want != 0)) {
            LOGR("coop: the partner's body made again for its %s", want ? "pistol" : "long gun");
            ReleaseBody(ctx);
            g_body_tried = 0;  // made again at once
            MakeBody(ctx, feet);
        }
    }
    if (BodyAlive()) ShowPartnerGun(ctx);
}

// its state from the host, if the host's latest has it
Puppet* PuppetOf(uint32_t ch) {
    if (!HostOwned(ch)) return nullptr;
    auto it = g_state.find(NameOf(ch));
    return it == g_state.end() ? nullptr : &it->second;
}

int OwnerOf(const Entry& e) { return (e.bits >> 4) & 7; }

// joining copy: the host gave this one to this copy to run
bool Mine(uint32_t ch) {
    Puppet* pp = PuppetOf(ch);
    return pp && OwnerOf(pp->e) == coop::LocalPlayer() && Fresh(NowMs());
}

// on the host: the owner's state of an enemy another copy runs, null when it is the host's to run
Puppet* FromOwner(uint32_t ch) {
    if (!g_host || !ch || IsBody(ch)) return nullptr;
    const uint64_t name = NameOf(ch);
    auto o = g_owners.find(name);
    if (o == g_owners.end() || o->second.player == 0) return nullptr;
    auto it = g_from_owner.find(name);
    if (it == g_from_owner.end() || OwnerOf(it->second.e) != o->second.player ||
        NowMs() - it->second.at > kOwnerFreshMs) return nullptr;
    return &it->second;
}

// run by this copy's AI from here on: its body its own again, its mover from where it stands (it held a goal of
// before), alert as it was where it came from
void TakeOver(X86Context& ctx, uint32_t ch, uint32_t alert) {
    const uint32_t ctl = R32(ch + kCharControl);
    if (!ctl) return;
    G<uint8_t>(ch + kCharKinematic) = 0;
    static uint32_t at = 0;
    if (!at) at = mem::AllocSystem(16, 16);
    std::memcpy(HostPtr(at), HostPtr(ch + kCharPos), 12);
    G<float>(at + 12) = 1.0f;
    static constexpr hle::Map kMoveMap = hle::Make({hle::ecx, hle::eax, hle::stack, hle::stack});
    hle::Call(ctx, 0x18D4B0, kMoveMap, {ctl + 0x820, at, 0, 0});
    static constexpr hle::Map kAlertMap = hle::Make({hle::eax, hle::stack});
    if (alert) hle::Call(ctx, 0x1BE350, kAlertMap, {ch, std::min(alert, 4u)});
}

Entry Pack(uint32_t ch) {
    uint32_t ctl = R32(ch + kCharControl);
    Entry e{};
    e.name_lo = R32(ch + kCharName), e.name_hi = R32(ch + kCharName + 4);
    e.life = uint8_t(onslaught::KindOf(ch) + 1);  // onslaught's kind and gun (4 bits each) + 1, 0 none
    e.crouch = G<uint8_t>(ctl + kControlCrouch);
    e.fire = G<uint8_t>(ctl + kControlFire);
    uint32_t weapon = R32(ch + kCharWeapon);
    uint32_t wstate = weapon ? R32(weapon + kWeaponState) : 0;
    e.bits = (G<uint8_t>(ctl + kControlMelee) || (wstate >= 0x1B && wstate <= 0x1D)) ? 1 : 0;
    e.bits |= uint8_t(std::min(R32(ch + kCharAlert), 7u) << 1);
    if (auto h = g_hits.find(NameOf(ch)); h != g_hits.end())
        e.hit_seq = h->second.seq, e.hit_code = h->second.code, e.hit_part = h->second.part,
        e.hit_back = h->second.back;
    std::memcpy(e.pos, HostPtr(ch + kCharPos), 12);
    std::memcpy(e.angles, HostPtr(ctl + kControlAngles), 16);
    std::memcpy(e.move, HostPtr(ctl + kControlMoveDir), 12);
    e.rate = G<float>(ctl + kControlRate);
    e.health = G<float>(ch + kCharHealth);
    if (weapon) std::memcpy(e.aim, HostPtr(weapon + kWeaponAim), 12);
    return e;
}

bool FiniteEntry(const Entry& e) {
    for (float f : e.pos) if (!std::isfinite(f)) return false;
    for (float f : e.angles) if (!std::isfinite(f)) return false;
    for (float f : e.move) if (!std::isfinite(f)) return false;
    for (float f : e.aim) if (!std::isfinite(f)) return false;
    return std::isfinite(e.rate) && std::isfinite(e.health);
}

// the host's pick for each enemy, five times a second. Given away only once it fights (alert, or a target chosen):
// the level's scripts still walk it about before that (onslaught's always hunt). Back to the host the moment its owner can't have it
void Elect(X86Context& ctx, uint64_t now) {
    // dev_coop_hostai: all of them the host's, as before
    static const bool off = std::filesystem::exists(app::ExeDir() / "dev_coop_hostai");
    static uint64_t at = 0;
    if (off || now - at < 200) return;
    at = now;
    const uint32_t world = R32(kWorld);
    if (!world) return;
    float feet[coop::kMaxPlayers][3];
    bool here[coop::kMaxPlayers] = {};
    const uint32_t me = world + layout::kWorldPlayer;
    here[0] = R32(me + kCharState) == 0;
    std::memcpy(feet[0], HostPtr(me + kCharPos), 12);
    for (int i = 1; i < coop::kMaxPlayers; i++) {
        if (!coop::Connected(i)) continue;
        coop::PartnerScope scope(i);
        here[i] = BodyAlive() && !coop::PartnerDown() && coop::PartnerFeet(feet[i]);
    }
    std::unordered_map<uint64_t, Owner> next;
    Living([&](uint32_t ch) {
        if (IsBody(ch) || R32(ch + kCharTeam) == 0) return;
        const uint64_t name = NameOf(ch);
        Owner o;
        if (auto it = g_owners.find(name); it != g_owners.end()) o = it->second;
        const uint32_t ctl = R32(ch + kCharControl);
        const float* p = &G<float>(ch + kCharPos);
        auto dist = [&](int i) {
            const float d[3] = {feet[i][0] - p[0], feet[i][1] - p[1], feet[i][2] - p[2]};
            return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        };
        auto give = [&](int to, const char* why) {
            LOGR("npc: %016llX from player %d to %d: %s (%.0f m, alert %u)", (unsigned long long)name, o.player, to, why,
                 double(dist(to)), R32(ch + kCharAlert));
            o.player = to, o.since = now, o.close_at = 0;
            g_from_owner.erase(name);
            g_count.handed++;
        };
        if (o.player && !here[o.player]) give(0, "its player is gone");
        else if (o.player) {
            auto s = g_from_owner.find(name);
            const uint64_t heard = s == g_from_owner.end() ? o.since : std::max(o.since, s->second.at);
            if (now - heard > kOwnerAnswerMs) {
                o.shut = o.player, o.shut_until = now + kOwnerShutMs;
                give(0, "its player's copy is silent on it");
            }
        }
        const bool fights = o.player || onslaught::Active() || R32(ch + kCharAlert) >= kFightAlert || R32(ctl + kControlTarget) != 0xFFFFFFFFu;
        int best = -1;
        for (int i = 0; i < coop::kMaxPlayers; i++)
            if (here[i] && !(i == o.shut && now < o.shut_until) && (best < 0 || dist(i) < dist(best))) best = i;
        const float mine = here[o.player] ? dist(o.player) : 1e9f;
        if (fights && best >= 0 && best != o.player && dist(best) < mine * kOwnerRatio && dist(best) < mine - kOwnerMargin) {
            if (o.close != best || !o.close_at) o.close = best, o.close_at = now;
            if (now - o.close_at >= kOwnerCloseMs && (!o.since || now - o.since >= kOwnerHoldMs)) give(best, "nearer it");
        } else o.close_at = 0;
        // played here from its owner's states or run by this copy's AI: the change from one to the other
        auto s = g_from_owner.find(name);
        const bool driven = o.player && s != g_from_owner.end() && now - s->second.at <= kOwnerFreshMs;
        if (o.driven && !driven) TakeOver(ctx, ch, std::max(R32(ch + kCharAlert), 4u));
        o.driven = driven;
        next[name] = o;
    });
    g_owners.swap(next);
    std::erase_if(g_from_owner, [&](const auto& s) { return !g_owners.count(s.first); });
}

// a joining copy: an enemy of the host's not here, and why, each change (user 2026-12-24: the second player's enemies
// weren't there, and no log said so)
void Missing(uint64_t name, Puppet& pp, uint8_t why, uint64_t now) {
    static constexpr const char* kWhy[] = {"", "no spawner of it loaded", "no behaviour slot", "the living full", "its spawn refused"};
    if (pp.missing == why) return;
    if (why && !pp.missing) pp.missing_since = now;
    pp.missing = why;
    if (why) LOGR("npc: %016llX is not here: %s (at %.0f %.0f %.0f)", (unsigned long long)name, kWhy[why], double(pp.e.pos[0]), double(pp.e.pos[1]), double(pp.e.pos[2]));
}

uint32_t Spawner(uint64_t name) {
    uint32_t mgr = R32(kLogic);
    if (!mgr) return 0;
    for (uint32_t list = 0; list < 2; list++) {
        uint32_t n = G<uint16_t>(mgr + 0x18 + list * 2);
        uint32_t array = R32(mgr + 0x78 + list * 4);
        for (uint32_t i = 0; array && i < n && i < 4096; i++) {
            uint32_t s = R32(array + i * 4);
            if (s && Name(R32(s + kSpawnerName), R32(s + kSpawnerName + 4)) == name) return s;
        }
    }
    return 0;
}

// a puppet without the host's think: it stands
void Stand(uint32_t ctl) {
    G<uint8_t>(ctl + kControlFire) = 0;
    G<float>(ctl + kControlRate) = 0;
    G<float>(ctl + kControlSpeed) = 0;
    std::memset(HostPtr(ctl + kControlMove), 0, 16);
    for (uint32_t b = 0x42; b <= 0x45; b++) G<uint8_t>(ctl + b) = 0;
    G<uint8_t>(ctl + kControlMelee) = 0, G<uint8_t>(ctl + kControlThrow) = 0;
}

// the host's think written for the puppet's body
void PlayHit(X86Context& ctx, uint32_t ch, Puppet& pp);
void Drive(X86Context& ctx, uint32_t ch, uint32_t ctl, Puppet& pp, bool host_says) {
    const Entry e = Shown(pp);
    std::memcpy(HostPtr(ctl + kControlAngles), e.angles, 16);
    G<float>(ctl + kControlSpeed) = 0;  // no displacement of its own: its place is the host's
    std::memset(HostPtr(ctl + kControlMove), 0, 16);
    float move[4] = {e.move[0], e.move[1], e.move[2], 0};
    std::memcpy(HostPtr(ctl + kControlMoveDir), move, 16);
    G<float>(ctl + kControlRate) = e.rate;
    G<uint8_t>(ctl + kControlCrouch) = e.crouch;
    G<uint8_t>(ctl + kControlFire) = e.fire;
    for (uint32_t b = 0x42; b <= 0x45; b++) G<uint8_t>(ctl + b) = 0;
    G<uint8_t>(ctl + kControlMelee) = 0, G<uint8_t>(ctl + kControlThrow) = 0;  // its grenades come as the host's
    uint32_t weapon = R32(ch + kCharWeapon);
    if (weapon) {
        std::memcpy(HostPtr(weapon + kWeaponAim), e.aim, 12);
        // its own clip: reloaded when empty, as the AI asks (0x1A1114)
        uint32_t barrel = R32(weapon + kWeaponBarrel);
        uint32_t state = R32(weapon + kWeaponState);
        if (barrel && state != 4 && G<int16_t>(barrel + 0x18) <= 0) G<uint8_t>(ctl + kControlReload) = 1;
        // the host's swing, asked until this one swings
        if (pp.melee) {
            if (state >= 0x1B && state <= 0x1D) pp.melee = false;
            else G<uint8_t>(ctl + kControlMelee) = 1;
        }
    }
    if (host_says) {  // (an owner's state says nothing of harm: the host's own)
        PlayHit(ctx, ch, pp);
        G<float>(ch + kCharHealth) = e.health;
    }
    G<uint8_t>(ch + kCharKinematic) = 1;
    g_count.driven++;
}

// the host's hit reaction, once each
void PlayHit(X86Context& ctx, uint32_t ch, Puppet& pp) {
    const Entry& e = pp.e;
    if (pp.hit_played != e.hit_seq) {
        pp.hit_played = e.hit_seq;
        if (e.hit_code >= kStumble) {
            const float a = float(e.hit_code - kStumble) * 0.3926991f, way[3] = {std::sin(a), 0, std::cos(a)};
            return ragdoll::Stumble(ch, way);
        }
        static uint32_t request = 0;
        if (!request) request = mem::AllocSystem(0x20, 16);
        std::memset(HostPtr(request), 0, 0x20);
        W32(request + 0x00, 5);
        W32(request + 0x04, e.hit_code);
        W32(request + 0x0C, e.hit_part);
        G<uint8_t>(request + 0x10) = e.hit_back;
        static constexpr hle::Map kAnimMap = hle::Make({hle::ecx, hle::eax});
        if (R32(ch + kCharAnim)) hle::Call(ctx, kAnimRequest, kAnimMap, {R32(ch + kCharAnim), request});
        // one this copy runs: hurt, it knows (TakeDamage tells its AI only on the host)
        static constexpr hle::Map kAlertMap = hle::Make({hle::eax, hle::stack});
        if (Mine(ch)) hle::Call(ctx, 0x1BE350, kAlertMap, {ch, 4});
    }
}

}  // namespace

bool IsBody(uint32_t ch) { return BodyIndex(ch) >= 0; }

int BodyOf(uint32_t ch) { return BodyIndex(ch); }
uint64_t BodyGun() { return CurrentBody().shown; }

uint32_t Body() { return BodyAlive() ? g_body : 0; }

// a point within r metres (across the ground, its height up to 2.2 m over the feet) of any partner's body
bool NearBody(const float* p, float r) {
    for (int i = 0; i < coop::kMaxPlayers; i++) {
        uint32_t ch = g_body_states[i].character;
        if (BodyIndex(ch) != i) continue;
        const float* f = &G<float>(ch + kCharPos);
        float dx = p[0] - f[0], dz = p[2] - f[2], dy = p[1] - f[1];
        if (dx * dx + dz * dz <= r * r && dy > -0.5f && dy < 2.2f) return true;
    }
    return false;
}

bool Puppets() { return Owning(); }

// weapons.cpp's texture lookup (0x1FBCE0): the packages' dictionaries, which the game passes over (not in its heaps)
int PackageTextures(uint32_t out[2]) {
    int n = 0;
    for (const Package* p : {&g_cae, &g_enemies})
        if (p->textures) out[n++] = p->textures;
    return n;
}

// a spawner's class (3-9) can be made here: its type is the level's own (the native loader's test, as MakeBody's) or
// the enemies' package's
bool ClassReady(uint32_t cls) {
    const uint32_t pool = R32(kPool), resources = pool ? R32(pool + 0x8528) : 0, world = R32(kWorld);
    if (cls < 3 || cls > 9 || !resources || !R32(resources + 0x24) || !world) return false;
    const uint32_t type = 0x21 + cls, t = pool + kPoolTypes + type * 0x40, def = R32(t + 0x38);
    if (!R32(t) || !def) return false;
    if (g_enemies.in && g_enemies.level == G<int8_t>(world + 0x5AEC) && g_enemies.Holds(def)) return true;
    // the level's own: its definition is in the level's table (sorted or not, looked through: +8 a count, +0xC rows of
    // name, pointer)
    const uint32_t dict = R32(resources + 0x24), n = R32(dict + 8), rows = R32(dict + 0xC);
    for (uint32_t i = 0; rows && i < n && i < 4096; i++)
        if (R32(rows + i * 0x10) == R32(0x288A10 + type * 8) && R32(rows + i * 0x10 + 4) == R32(0x288A14 + type * 8)) return true;
    return false;
}

void EnsureEnemies(X86Context& ctx) {
    static const bool off = std::filesystem::exists(app::ExeDir() / "dev_onslaught_ownclasses");
    const uint32_t pool = R32(kPool);
    if (off || !pool || (ClassReady(5) && ClassReady(7) && ClassReady(8) && ClassReady(9))) return;
    LoadPackage(ctx, pool, g_enemies);
    LOGR("onslaught: enemy classes here: SHK %d SHD %d COM %d ELT %d", ClassReady(5), ClassReady(7), ClassReady(8), ClassReady(9));
}

bool HostsEnemies() { return g_host; }

void SetAttackerFix(bool on) { g_attacker_fix = on; }

bool IsHostOwned(uint32_t ch) { return HostOwned(ch); }

void SetMode(bool host, bool puppets, bool body) {
    g_host = host;
    g_puppets = puppets && !host;
    g_bodies = body;
}

void Stop(X86Context& ctx) {
    // Give enemies their physics back before releasing ownership.
    Living([](uint32_t ch) {
        if (g_puppets && !IsBody(ch) && R32(ch + kCharTeam) != 0)
            G<uint8_t>(ch + kCharKinematic) = 0;
    });
    if (g_host) Living([](uint32_t ch) { if (FromOwner(ch)) G<uint8_t>(ch + kCharKinematic) = 0; });
    for (int i = 0; i < coop::kMaxPlayers; i++) { coop::PartnerScope scope(i); ReleaseBody(ctx); }
    SetMode(false, false, false);
    LevelReset();
}

int Snapshot(uint8_t* out, int cap, int& bytes) {
    bytes = 0;
    if (!g_host || !R32(kWorld)) return 0;
    int n = 0;
    // (a datagram holds 15 of up to 16 living: the ones he runs, then the nearest to him; it was the pool's order, and
    // the last one was never told of)
    float feet[3];
    const bool near = coop::PartnerFeet(feet);
    const int to = coop::CurrentPartner();
    std::vector<std::pair<float, uint32_t>> order;
    Living([&](uint32_t ch) {
        if (IsBody(ch) || R32(ch + kCharTeam) == 0) return;
        const float* p = &G<float>(ch + kCharPos);
        float d = near ? (p[0] - feet[0]) * (p[0] - feet[0]) + (p[1] - feet[1]) * (p[1] - feet[1]) + (p[2] - feet[2]) * (p[2] - feet[2]) : 0;
        if (auto o = g_owners.find(NameOf(ch)); o != g_owners.end() && o->second.player == to) d = -1;
        order.emplace_back(d, ch);
    });
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [d, ch] : order) {
        if (bytes + int(sizeof(Entry)) > cap) break;
        Entry e = Pack(ch);
        if (auto o = g_owners.find(NameOf(ch)); o != g_owners.end()) e.bits |= uint8_t(o->second.player << 4);
        std::memcpy(out + bytes, &e, sizeof e);
        bytes += int(sizeof e);
        n++;
    }
    return n;
}

int OwnedSnapshot(uint8_t* out, int cap, int& bytes) {
    bytes = 0;
    if (!Owning() || !R32(kWorld)) return 0;
    int n = 0;
    Living([&](uint32_t ch) {
        if (bytes + int(sizeof(Entry)) > cap || !Mine(ch) || !g_mine.count(NameOf(ch))) return;
        Entry e = Pack(ch);
        e.bits |= uint8_t(coop::LocalPlayer() << 4);
        std::memcpy(out + bytes, &e, sizeof e);
        bytes += int(sizeof e);
        n++;
    });
    return n;
}

void OnOwned(const uint8_t* p, int bytes, int count, int8_t level, int player, double stamp, uint64_t now) {
    const uint32_t world = R32(kWorld);
    if (!g_host || !world || level != G<int8_t>(world + kWorldLevel)) return;
    for (int i = 0; i < count && (i + 1) * int(sizeof(Entry)) <= bytes; i++) {
        Entry e;
        std::memcpy(&e, p + i * sizeof(Entry), sizeof e);
        const uint64_t name = Name(e.name_lo, e.name_hi);
        auto o = g_owners.find(name);
        if (!FiniteEntry(e) || OwnerOf(e) != player || o == g_owners.end() || o->second.player != player) continue;
        Puppet& pp = g_from_owner[name];
        pp.e = e, pp.at = now;
        Walks(e, player, stamp, now);
        const bool swing = e.bits & 1;
        if (swing && !pp.melee_was) pp.melee = true;
        pp.melee_was = swing;
    }
}

void Stumbled(uint32_t ch, const float way[3]) {
    if (!g_host) return;
    Hit& h = g_hits[NameOf(ch)];
    h.seq++, h.code = uint8_t(kStumble + (int(std::lround(std::atan2(way[0], way[2]) / 0.3926991f)) & 15));
}

bool Elsewhere(uint32_t ch) { return FromOwner(ch) != nullptr; }

int MineNow(uint32_t* chars, int* kinds, int cap) {
    int n = 0;
    if (!g_mine.empty()) Living([&](uint32_t ch) {
        Puppet* pp = PuppetOf(ch);
        if (n >= cap || !pp || !g_mine.count(NameOf(ch)) || !Mine(ch)) return;
        chars[n] = ch, kinds[n] = int(pp->e.life) - 1, n++;
    });
    return n;
}

// the room for characters, for the test channel: behaviour slots free, who holds the taken ones, the living list
std::string RoomLines() {
    const uint32_t ai = R32(kAi), pool = R32(kPool);
    if (!ai || !pool) return "none";
    const uint32_t bp = ai + kAiBehaviourPool, pointers = R32(bp), used = R32(bp + 4), count = R32(bp + 8);
    char b[160];
    std::snprintf(b, sizeof b, "behaviours free %d of %u; living list %u of %u; states %d, mine %d\n", BehaviourFree(ai), count,
                  R32(pool + kAliveList + 8), R32(pool + kAliveList + 4), int(g_state.size()), int(g_mine.size()));
    std::string out = b;
    // the bodies' own twenty (0x1E688B: none free, no character is made): living and corpses alike
    if (const uint32_t bodies = R32(0x2D45F4)) {
        int controllers = 0;
        for (uint32_t c = R32(ai + 0x22CDC); c && controllers < 64; c = R32(c + 0x1F00)) controllers++;
        std::snprintf(b, sizeof b, "bodies %d of %d; corpses %u of %u; controllers free %d; corpses cleared for room %u\n", BodiesTaken(),
                      int(kBodySlots), R32(pool + kCorpseList + 8), R32(pool + kCorpseList + 4), controllers, g_cleared);
        out += b;
    }
    for (uint32_t i = 0; pointers && used && i < std::min(count, 64u); i++) {
        if (!G<uint8_t>(used + i)) continue;
        const uint32_t slot = R32(pointers + i * 4), ch = slot ? R32(slot + 0x20) : 0;
        std::snprintf(b, sizeof b, "  slot %u at %08X: character %08X %016llX state %d team %u\n", i, slot, ch, (unsigned long long)(ch ? NameOf(ch) : 0),
                      ch ? int(R32(ch + kCharState)) : -1, ch ? R32(ch + kCharTeam) : 0);
        out += b;
    }
    return out;
}

// whose copy runs each, for the test channel
std::string OwnerLines() {
    std::string s;
    Living([&](uint32_t ch) {
        if (IsBody(ch) || R32(ch + kCharTeam) == 0) return;
        const uint64_t name = NameOf(ch);
        int owner = 0;
        if (g_host) { if (auto o = g_owners.find(name); o != g_owners.end()) owner = o->second.player; }
        else if (Puppet* pp = PuppetOf(ch)) owner = OwnerOf(pp->e);
        const uint32_t ctl = R32(ch + kCharControl), wc = R32(ch + kCharWeapon);
        const float* p = &G<float>(ch + kCharPos);
        char b[200];
        std::snprintf(b, sizeof b, "%016llX owner=%d here=%s alert=%u target=%d hp=%.0f fire=%u ws=%u kin=%u at=%.1f,%.1f,%.1f\n",
                      (unsigned long long)name, owner, g_host ? (FromOwner(ch) ? "played" : "runs") : (Mine(ch) ? "runs" : "played"),
                      R32(ch + kCharAlert), int(R32(ctl + kControlTarget)), double(G<float>(ch + kCharHealth)),
                      G<uint8_t>(ctl + kControlFire), wc ? R32(wc + kWeaponState) : 0, G<uint8_t>(ch + kCharKinematic),
                      double(p[0]), double(p[1]), double(p[2]));
        s += b;
    });
    return s.empty() ? "none" : s;
}

// a rocket or launched grenade of an enemy starting at `at`: its shooter, the nearest one, is run by this copy
bool ShooterRunHere(const float* at) {
    uint32_t best = 0;
    float best_d = 16.0f;
    Living([&](uint32_t ch) {
        if (IsBody(ch) || R32(ch + kCharTeam) == 0) return;
        const float* p = &G<float>(ch + kCharPos);
        const float d[3] = {p[0] - at[0], p[1] + 1.4f - at[1], p[2] - at[2]};
        const float dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (dd < best_d) best_d = dd, best = ch;
    });
    if (g_host) return !best || !FromOwner(best);
    return best && Mine(best);
}

void OnSnapshot(const uint8_t* p, int bytes, int count, int8_t level, double stamp, uint64_t now) {
    if (!g_puppets) return;
    g_snap_at = now;
    g_snap_level = level;
    g_count.snapshots++;
    std::unordered_map<uint64_t, Puppet> next;
    for (int i = 0; i < count && (i + 1) * int(sizeof(Entry)) <= bytes; i++) {
        Entry e;
        std::memcpy(&e, p + i * sizeof(Entry), sizeof e);
        if (!FiniteEntry(e)) continue;
        uint64_t name = Name(e.name_lo, e.name_hi);
        if (auto d = g_died.find(name); d != g_died.end() && now - d->second < kDeadHoldMs) continue;
        Puppet pp{};
        auto it = g_state.find(name);
        if (it != g_state.end()) pp = it->second;
        pp.e = e;
        pp.at = now;
        Walks(e, 0, stamp, now);
        if (!pp.known) pp.hit_played = e.hit_seq, pp.known = true;  // a hit of before it was here is not played
        bool swing = e.bits & 1;
        if (swing && !pp.melee_was) pp.melee = true;
        pp.melee_was = swing;
        next[name] = pp;
    }
    g_state.swap(next);
    std::erase_if(g_walks, [&](const auto& w) { return now - w.second.at > 2000; });
}

void LogicTick(X86Context& ctx) {
    if (g_bodies) for (int i = 0; i < coop::kMaxPlayers; i++) {
        if (i == coop::LocalPlayer()) continue;
        coop::PartnerScope scope(i);
        BodyTick(ctx);
    }
    uint64_t now = NowMs();
    if (g_host) Elect(ctx, now);
    if (!g_puppets) return;
    // the host not heard: its enemies here are this copy's own again, its spawners and AI theirs
    static bool owning = false;
    bool own = Owning();
    if (owning && !own) {
        Living([&](uint32_t ch) {
            if (!IsBody(ch) && R32(ch + kCharTeam) != 0) G<uint8_t>(ch + kCharKinematic) = 0;
        });
        g_state.clear();
        g_absent.clear();
        g_died.clear();
        g_mine.clear();
        LOGR("npc: the host is not heard, its enemies are this copy's own again");
    } else if (!owning && own) {
        LOGR("npc: the host is heard, its enemies are its own");
    }
    owning = own;
    if (!own || !Fresh(now)) return;
    uint32_t pool = R32(kPool);
    static constexpr hle::Map kReleaseMap = hle::Make({hle::stack, hle::stack});
    // the ones the host gave this copy to run, and the ones it took back
    for (auto& [name, pp] : g_state) {
        const uint32_t ch = world::LiveCharacter(name);
        const bool mine = ch && Mine(ch);
        if (mine && g_mine.try_emplace(name, now).second) {
            TakeOver(ctx, ch, (pp.e.bits >> 1) & 7);
            LOGR("npc: %016llX run here now", (unsigned long long)name);
        } else if (!mine && g_mine.erase(name)) LOGR("npc: %016llX no longer run here", (unsigned long long)name);
    }
    std::erase_if(g_mine, [](const auto& m) { return !g_state.count(m.first); });
    // the host's that are not here: their spawners make them
    for (auto& [name, pp] : g_state) {
        if (world::LiveCharacter(name) || now - pp.tried < kSpawnRetryMs) continue;
        if (auto d = g_died.find(name); d != g_died.end()) {
            if (now - d->second < kDeadHoldMs) continue;  // a state the host sent before it died
            g_died.erase(d);
        }
        uint32_t s = Spawner(name);
        if (!s) {  // its unit is not here yet
            pp.tried = now;
            Missing(name, pp, 1, now);
            continue;
        }
        uint32_t ai = R32(kAi);
        if (!ai || !BehaviourRoom(ai)) {
            pp.tried = now;
            Missing(name, pp, 2, now);
            continue; // replicated enemies need a behaviour slot as well
        }
        // the living list full: the spawn would make 0x1E6860 cull one, maybe one the host has. One the host has
        // not goes first, else it waits
        if (pool && R32(pool + kAliveList + 8) >= R32(pool + kAliveList + 4)) {
            uint32_t extra = 0;
            uint64_t since = now;
            Living([&](uint32_t ch) {
                uint64_t n = NameOf(ch);
                if (IsBody(ch) || R32(ch + kCharTeam) == 0 || g_state.count(n)) return;
                auto a = g_absent.find(n);
                uint64_t at = a == g_absent.end() ? now : a->second;
                if (!extra || at < since) extra = ch, since = at;
            });
            if (!extra) {
                Missing(name, pp, 3, now);
                continue;
            }
            LOGR("npc: %016llX let go for room, the host has none", (unsigned long long)NameOf(extra));
            g_absent.erase(NameOf(extra));
            hle::Call(ctx, kRelease, kReleaseMap, {pool, extra});
            g_count.let_go++;
            if (R32(pool + kAliveList + 8) >= R32(pool + kAliveList + 4)) continue;
        }
        pp.tried = now;
        onslaught::SpawnAs(ctx, s, int(pp.e.life) - 1);  // (the host's class and gun, a plain spawn elsewhere)
        if (const uint32_t made = world::LiveCharacter(name)) {
            g_count.made++;
            LOGR("npc: puppet %016llX made by its spawner (type %02X), %.1f s after it was missed", (unsigned long long)name, R32(made + 0x394),
                 pp.missing ? double(now - pp.missing_since) / 1000 : 0.0);
            pp.missing = 0;
        } else {
            g_count.refused++;
            Missing(name, pp, 4, now);
        }
    }
    // this copy's that the host has not: let go once a while absent
    std::vector<uint32_t> gone;
    Living([&](uint32_t ch) {
        uint64_t name = NameOf(ch);
        if (IsBody(ch) || R32(ch + kCharTeam) == 0 || g_state.count(name)) {
            g_absent.erase(name);
            return;
        }
        auto [it, fresh] = g_absent.try_emplace(name, now);
        if (!fresh && now - it->second > kGoneMs) gone.push_back(ch);
    });
    for (uint32_t ch : gone) {
        uint64_t name = NameOf(ch);
        LOGR("npc: %016llX let go, the host has none", (unsigned long long)name);
        g_absent.erase(name);
        hle::Call(ctx, kRelease, kReleaseMap, {pool, ch});
        g_count.let_go++;
    }
}

void Died(uint64_t name) {
    if (!g_puppets) return;
    g_died[name] = NowMs();
    g_state.erase(name);
}

void LevelReset() {
    g_hits.clear();
    g_walks.clear();
    for (auto& body : g_body_states) {
        // Scratch records are ours and can be reused; guest characters cannot.
        auto source = body.source, sub = body.sub;
        body = {};
        body.source = source; body.sub = sub;
    }
    g_state.clear();
    g_owners.clear();
    g_from_owner.clear();
    g_mine.clear();
    g_absent.clear();
    g_died.clear();
    g_snap_at = 0;
}

const Counters& Count() { return g_count; }

// blackquest, ragdoll.cpp's dev_ragdoll_test: a dead enemy made again by its own spawner (as a host's puppet is)
bool DevRespawn(X86Context& ctx, uint64_t name) {
    const uint32_t s = Spawner(name);
    if (!s) return false;
    static constexpr hle::Map kMap = hle::Make({hle::esi});
    hle::Call(ctx, kSpawn, kMap, {s});
    return world::LiveCharacter(name) != 0;
}

}  // namespace coop::npcs

using namespace coop::npcs;

// The joining copy's spawners make nothing of their own (eax the spawner, plain ret): the host says what lives.
// Onslaught's neither: its waves make the enemies (onslaught.cpp)
X86_EXTERN_FUNC(__imp__sub_001B3070);
X86_FUNC(sub_001B3070) {
    if (Owning() || onslaught::BlockSpawners()) return Return(ctx, ctx.eax, 0);
    __imp__sub_001B3070(ctx, base);
}

// An AI controller's think (ecx the controller, plain ret): a puppet's is the host's
X86_EXTERN_FUNC(__imp__sub_001E5F70);
X86_FUNC(sub_001E5F70) {
    uint32_t ctl = ctx.ecx;
    uint32_t ch = R32(ctl + kControlChar);
    int player = BodyIndex(ch);
    if (player >= 0) {
        coop::PartnerScope scope(player);
        if (!BodyAlive()) return Return(ctx, ctx.eax, 0);
        DriveBody(ctl);
        return Return(ctx, ctx.eax, 0);
    }
    if (Mine(ch)) {
        // this copy's to run: its own think, its health and hurts the host's
        Puppet* pp = PuppetOf(ch);
        G<float>(ch + kCharHealth) = pp->e.health;
        PlayHit(ctx, ch, *pp);
        ctx.ecx = ctl;
        __imp__sub_001E5F70(ctx, base);
        return;
    }
    if (Puppet* pp = FromOwner(ch)) {  // on the host: another copy runs it
        Drive(ctx, ch, ctl, *pp, false);
        return Return(ctx, ctx.eax, 0);
    }
    if (HostOwned(ch)) {
        // the host's think, or none while the host has not sent it (it stands until it comes or is let go)
        Puppet* pp = PuppetOf(ch);
        if (pp && Fresh(NowMs())) Drive(ctx, ch, ctl, *pp, true);
        else Stand(ctl);
        return Return(ctx, ctx.eax, 0);
    }
    __imp__sub_001E5F70(ctx, base);
}

// Animation needs measured speed AND the native gait flag / movement speed.
// 0x17FDF0 selects S_MVI (moving idle) when +0x4A is clear. Nonzero +0x20
// enables 0x17FC50's direction-aware gait selection (including S_MOV).
// Supply these only while selecting animations; local physics must still see
// zero movement speed because the remote position is applied after its update.
X86_EXTERN_FUNC(__imp__sub_0017E280);
X86_FUNC(sub_0017E280) {
    uint32_t ch = R32(ctx.esi);
    int player = BodyIndex(ch);
    coop::PartnerScope scope(player >= 0 ? player : coop::CurrentPartner());
    uint32_t controller = 0;
    float previous_speed = 0;
    uint8_t previous_gait = 0;
    if ((player >= 0 && BodyAlive()) || (HostOwned(ch) && !Mine(ch)) || FromOwner(ch)) {
        uint32_t ctl = R32(ch + kCharControl);
        float speed = ctl ? G<float>(ctl + kControlRate) : 0.0f;
        speed = std::isfinite(speed) ? std::clamp(speed, 0.0f, kBodyRun) : 0.0f;
        G<float>(ch + 0x2D8) = speed;
        if (ctl) {
            controller = ctl;
            previous_speed = G<float>(ctl + kControlSpeed);
            previous_gait = G<uint8_t>(ctl + kControlLocomotion);
            G<float>(ctl + kControlSpeed) = speed;
            G<uint8_t>(ctl + kControlLocomotion) = speed > 0.1f;
        }
    }
    __imp__sub_0017E280(ctx, base);
    if (controller) {
        G<float>(controller + kControlSpeed) = previous_speed;
        G<uint8_t>(controller + kControlLocomotion) = previous_gait;
    }
}

// The characters' update (esi the pool; dt; ret 4): then each puppet is put where the host's is
// dev_motionlog: each frame where this copy's player, the partners' bodies and the enemies stand, to motion.csv (two
// copies on one pc share its clock: the one's truth against the other's picture of it)
void MotionLog() {
    static const bool on = std::filesystem::exists(app::ExeDir() / "dev_motionlog");
    static FILE* f = on ? std::fopen((app::ExeDir() / "motion.csv").string().c_str(), "w") : nullptr;
    const uint32_t world = R32(kWorld);
    if (!f || !world) return;
    using namespace std::chrono;
    const double wall = duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
    auto line = [&](const char* what, uint64_t name, const float* p, float heading) {
        std::fprintf(f, "%.3f,%.3f,%s,%llX,%.4f,%.4f,%.4f,%.2f\n", wall, coop::FrameMs(), what, (unsigned long long)name, p[0], p[1], p[2], heading);
    };
    line("me", uint64_t(coop::LocalPlayer()), &G<float>(world + layout::kWorldPlayer + kCharPos), 0);
    for (int i = 0; i < coop::kMaxPlayers; i++) {
        coop::PartnerScope scope(i);
        if (BodyAlive()) line("body", uint64_t(i), &G<float>(g_body + kCharPos), G<float>(R32(g_body + kCharControl) + kControlAngles));
    }
    Living([&](uint32_t ch) {
        if (!IsBody(ch) && R32(ch + kCharTeam)) line(g_host ? (FromOwner(ch) ? "played" : "runs") : (Mine(ch) ? "runs" : "played"), NameOf(ch), &G<float>(ch + kCharPos), G<float>(R32(ch + kCharControl) + kControlAngles));
    });
}

X86_EXTERN_FUNC(__imp__sub_001CCBB0);
X86_FUNC(sub_001CCBB0) {
    struct Log {
        ~Log() { MotionLog(); }
    } log;
    __imp__sub_001CCBB0(ctx, base);
    if (!g_pos) g_pos = mem::AllocSystem(16, 16);
    static constexpr hle::Map kSetPosMap = hle::Make({hle::ecx, hle::eax});
    static constexpr hle::Map kTeleportMap = hle::Make({hle::esi, hle::ebx});
    const double frame = coop::FrameMs();
    // a place of coop_motion.h's goes evenly already: stood on, once what it was off as it came to be shown is taken back
    auto place = [&](uint32_t ch, const float* to3, float heading, float* off, double& shown) {
        const float* at = &G<float>(ch + kCharPos);
        if (!shown || frame - shown > 300)
            for (int i = 0; i < 3; i++) off[i] = at[i] - to3[i];
        const float keep = shown ? float(std::exp(-(frame - shown) / 80)) : 1.0f;
        shown = frame;
        for (int i = 0; i < 3; i++) off[i] *= keep;
        const float d[3] = {to3[0] - at[0], to3[1] - at[1], to3[2] - at[2]};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > kTeleportFar * kTeleportFar) {
            off[0] = off[1] = off[2] = 0;
            const float to[4] = {to3[0], to3[1], to3[2], heading};
            std::memcpy(HostPtr(g_pos), to, 16);
            hle::Call(ctx, kTeleport, kTeleportMap, {ch, g_pos});
        } else {
            const float to[4] = {to3[0] + off[0], to3[1] + off[1], to3[2] + off[2], at[3]};
            std::memcpy(HostPtr(g_pos), to, 16);
            hle::Call(ctx, kSetPos, kSetPosMap, {ch, g_pos});
        }
    };
    for (int player = 0; player < coop::kMaxPlayers; player++) {
        coop::PartnerScope scope(player);
    // the partner's body where the partner stands
    float feet[3];
    if (BodyAlive() && coop::PartnerFeet(feet)) {
        const float* f = coop::PartnerForward();
        BodyState& b = CurrentBody();
        place(g_body, feet, std::atan2(f[0], f[2]) * 57.2957795f, b.off, b.placed);
    }
    }
    if (!g_host && (!g_puppets || !Fresh(NowMs()))) return;
    for (auto& [name, pp] : g_host ? g_from_owner : g_state) {
        uint32_t ch = coop::world::LiveCharacter(name);
        if (!ch || (g_host ? !FromOwner(ch) : Mine(ch))) continue;
        const Entry e = Shown(pp);
        Walked& w = g_walks[name];
        place(ch, e.pos, e.angles[0], w.off, w.shown);
    }
}

// A puppet takes no harm here: the host's decides (TakeDamage, the blast and the melee hit, thiscall ecx the victim)
X86_EXTERN_FUNC(__imp__sub_001E74B0);
void CheatTakeDamage(X86Context& ctx, uint8_t* base);  // blackquest, cheats.cpp: the god mode's, then the game's
X86_FUNC(sub_001E74B0) {
    if (IsBody(ctx.ecx)) {  // the partner's, hurt on its own copy
        static const bool dev_hits = std::filesystem::exists(app::ExeDir() / "dev_hits");
        if (dev_hits)
            LOGR("hit: a partner's body %08X (player %d), by %08X, part %u type %u, a partner's bullet %d (player %d)", ctx.ecx, BodyOf(ctx.ecx),
                 R32(ctx.esp + 0x18), R32(ctx.esp + 0x10) & 0xFF, R32(ctx.esp + 0x14) & 0xFF, int(coop::shots::SteppingPartner()),
                 coop::CurrentPartner());
        // (FRIENDLY FIRE: this player's own bullet)
        const uint32_t w = R32(kWorld);
        if (w && R32(ctx.esp + 0x18) == w + layout::kWorldPlayer && !coop::shots::SteppingPartner()) onslaught::FriendHit(BodyOf(ctx.ecx), G<float>(ctx.esp + 0xC));
        return Return(ctx, 0, 7);
    }
    if (const uint32_t w = R32(kWorld), by = R32(ctx.esp + 0x18); w && by && (by == w + layout::kWorldPlayer || IsBody(by)))
        onslaught::Touched(ctx.ecx, coop::shots::SteppingPartner() ? coop::CurrentPartner() + 1 : by == w + layout::kWorldPlayer ? 0 : BodyOf(by) + 1);
    // the attacker (its sixth argument, [ebp+0x1C]: told to the victim's AI, 0x1BE350, and the kill's score): a
    // partner's bullet here is fired with a weapon of this copy's player, yet it is the partner's body's, so the enemy
    // it hurts turns on the partner and not on the host's player
    if (g_host && g_attacker_fix && coop::shots::SteppingPartner() && BodyAlive()) {
        uint32_t world = R32(kWorld);
        if (world && R32(ctx.esp + 0x18) == world + layout::kWorldPlayer) {
            W32(ctx.esp + 0x18, g_body);
            static int told = 0;
            if (told++ < 8) LOGR("npc: %016llX hurt by partner %d's body", (unsigned long long)NameOf(ctx.ecx), coop::CurrentPartner());
        }
    }
    if (HostOwned(ctx.ecx) && !coop::world::Applying()) {
        G<uint8_t>(ctx.ecx + kCharHit) = 1;
        // its owner decides the harm; what a player's hit looks like shows here at once, as in single player: the
        // flinch, and the push kept for its death (the guest's own shotgun moved nobody on its copy, and its kills
        // dropped where they stood)
        const uint32_t world = R32(kWorld), me = world ? world + layout::kWorldPlayer : 0;
        if (me && R32(ctx.esp + 0x18) == me && coop::shots::SteppingPartner() && BodyAlive()) W32(ctx.esp + 0x18, g_body);
        if (const uint32_t by = R32(ctx.esp + 0x18); by && (by == me || IsBody(by))) {
            ragdoll::Hit(ctx, true);
            if (by == me) onslaught::MyHit(ctx.ecx, int(R32(ctx.esp + 0x10) & 0xFF));
        }
        return Return(ctx, 0, 7);
    }
    CheatTakeDamage(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_001DF830);
X86_FUNC(sub_001DF830) {
    ragdoll::Blast(ctx.ecx, R32(ctx.esp + 0x10), G<float>(ctx.esp + 0xC));  // its centre, living or dead (cosmetic)
    if (IsBody(ctx.ecx) || (HostOwned(ctx.ecx) && !coop::world::Applying())) return Return(ctx, 0, 7);
    __imp__sub_001DF830(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_001DFA90);
X86_FUNC(sub_001DFA90) {
    if (IsBody(ctx.ecx)) return Return(ctx, 0, 4);
    if (HostOwned(ctx.ecx) && !coop::world::Applying()) {
        onslaught::MeleeHit(ctx.ecx);
        coop::world::SendMelee(NameOf(ctx.ecx), R32(ctx.esp + 8));  // the host's decides; &dir its second
        return Return(ctx, 0, 4);
    }
    __imp__sub_001DFA90(ctx, base);
}

// A soldier's effect placed by the gun it holds (stack: ?, ?, its third &the character): of an AI's (controller type 1)
// it asks the held weapon ([controller+0x1EA0+4*[+0x1EA8]]) with no check. One without a weapon crashed the joining
// copy as it came back from the menu (2026-12-24, 0x180537): that one takes the way of a character with none
X86_EXTERN_FUNC(__imp__sub_001804A0);
X86_FUNC(sub_001804A0) {
    const uint32_t at = R32(ctx.esp + 0xC), ch = at ? R32(at) : 0, ctl = ch ? R32(ch + kCharControl) : 0;
    if (ctl && R32(ctl + 0x90) == 1) {
        const uint32_t held = R32(ctl + 0x1EA8), weapon = held < 2 ? R32(ctl + 0x1EA0 + held * 4) : 0;
        if (!weapon || !R32(weapon)) {
            static int told = 0;
            if (told++ < 10) LOGR("npc: %016llX (state %u) holds no weapon (slot %d): its effect without", (unsigned long long)NameOf(ch), R32(ch + kCharState), int(held));
            W32(ctl + 0x90, 0);
            __imp__sub_001804A0(ctx, base);
            W32(ctl + 0x90, 1);
            return;
        }
    }
    __imp__sub_001804A0(ctx, base);
}

// An enemy's perception (stdcall: its perception, [+0] the controller; ret 4) looks at the four squad slots and takes
// the nearest it sees for its target (+4): on the host the partner's body is in an empty slot for it
X86_EXTERN_FUNC(__imp__sub_001AD440);
X86_FUNC(sub_001AD440) {
    uint32_t ai = R32(kAi);
    uint32_t perception = R32(ctx.esp + 4);
    std::array<uint32_t, 4> original{};
    bool replaced = false;
    if ((g_host || Owning()) && g_bodies && ai) {
        std::vector<uint32_t> candidates;
        for (int i = 0; i < 4; i++) {
            original[i] = R32(ai + kAiSquad + uint32_t(i) * 4);
            if (original[i]) candidates.push_back(original[i]);
        }
        for (int player = 0; player < coop::kMaxPlayers; player++) {
            coop::PartnerScope scope(player);
            float feet[3];
            if (BodyAlive() && coop::PartnerFeet(feet) &&
                std::find(candidates.begin(), candidates.end(), g_body) == candidates.end()) candidates.push_back(g_body);
        }
        uint32_t controller = perception ? R32(perception) : 0;
        uint32_t enemy = controller ? R32(controller + kControlChar) : 0;
        if (enemy && candidates.size()) {
            const float* position = &G<float>(enemy + kCharPos);
            auto distance = [&](uint32_t ch) {
                float sum = 0;
                for (int k = 0; k < 3; k++) { float d = G<float>(ch + kCharPos + uint32_t(k) * 4) - position[k]; sum += d*d; }
                return sum;
            };
            std::stable_sort(candidates.begin(), candidates.end(), [&](uint32_t a, uint32_t b) { return distance(a) < distance(b); });
            for (int i = 0; i < 4; i++) W32(ai + kAiSquad + uint32_t(i) * 4, i < int(candidates.size()) ? candidates[i] : 0);
            replaced = true;
        }
    }
    __imp__sub_001AD440(ctx, base);
    // onslaught (user 2026-12-16): an enemy with a clear line to the player and no target of its own takes the player
    // (perception +4, the target its fight shoots at); it stayed unengaged at 25-35 m in sight (NOTES 2026-12-10)
    if (perception && !(g_bodies && replaced && IsBody(R32(perception + 4)))) {
        const uint32_t ctl = R32(perception), me = ctl ? R32(ctl + kControlChar) : 0;
        const uint32_t target = R32(perception + 4);
        if (const uint32_t player = onslaught::SeenTarget(me); player && target != player) {
            // (user 2026-12-16: some in sight never fired: their perception held another target, left as it was)
            W32(perception + 4, player);
            // the fight's own test (0x19C0E0, action 34: controller +0x280 -1 idles it, 22) reads the chosen one: the
            // target's squad slot (4 at [AI]+0x22974; 2 seen engaged), set here as perception would
            int slot = -1;
            for (int i = 0; ai && i < 4; i++)
                if (R32(ai + kAiSquad + uint32_t(i) * 4) == player) slot = i;
            if (slot >= 0 && R32(ctl + 0x280) != uint32_t(slot)) W32(ctl + 0x280, uint32_t(slot));
            static int told = 0;
            if (told++ < 40)
                LOGR("onslaught ai: %08X in sight: the player forced over %08X (perception at controller+0x%X, "
                     "squad slot %d)", me, target, perception - ctl, slot);
        }
    }
    if (replaced) {
        for (int i = 0; i < 4; i++) W32(ai + kAiSquad + uint32_t(i) * 4, original[i]);
        g_count.seen++;
        if (IsBody(R32(perception + 4))) g_count.targeted++;
    }
}

// An animation request (ecx a character's controller +0x328, eax &request; plain ret): on the host a hit reaction
// (request 5) of an enemy is counted for its puppet
X86_EXTERN_FUNC(__imp__sub_0017F270);
X86_FUNC(sub_0017F270) {
    if (g_host && ctx.ecx && ctx.eax && R32(ctx.eax) == 5) {
        uint32_t anim = ctx.ecx, request = ctx.eax;
        Living([&](uint32_t ch) {
            if (R32(ch + kCharAnim) != anim || IsBody(ch) || R32(ch + kCharTeam) == 0) return;
            Hit& h = g_hits[NameOf(ch)];
            h.seq++;
            h.code = uint8_t(R32(request + 4));
            h.part = uint8_t(R32(request + 0xC));
            h.back = G<uint8_t>(request + 0x10);
        });
    }
    __imp__sub_0017F270(ctx, base);
}

// A character hit by a moving body (vf9, thiscall ecx the victim; ret 0x10) and crushed (0x1D6000: edx the victim,
// edi the other; impulse; ret 4) dies at once: not a puppet nor the partner's body, the host's decides
X86_EXTERN_FUNC(__imp__sub_001DFC30);
X86_FUNC(sub_001DFC30) {
    if (IsBody(ctx.ecx) || (HostOwned(ctx.ecx) && !coop::world::Applying())) return Return(ctx, 0, 4);
    __imp__sub_001DFC30(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_001D6000);
X86_FUNC(sub_001D6000) {
    if (IsBody(ctx.edx) || (HostOwned(ctx.edx) && !coop::world::Applying())) return Return(ctx, ctx.eax, 1);
    __imp__sub_001D6000(ctx, base);
}

// The AI's nearest-character scans (0x1C2F30: ecx a sphere; 0x1C30D0: &pos, edx the out list; ret 4) leave out the
// squad by controller type: the body, of an enemy soldier's type where the level has no squad mate's, is left out
// too (its controller's type +0x90 not an AI's while they run). A grenade's warning then goes to a real enemy
template <class F>
void WithoutBody(F f) {
    std::array<uint32_t, coop::kMaxPlayers> controls{}, types{};
    for (int i = 0; i < coop::kMaxPlayers; i++) {
        coop::PartnerScope scope(i);
        controls[i] = BodyAlive() ? R32(g_body + kCharControl) : 0;
        if (controls[i]) { types[i] = R32(controls[i] + 0x90); W32(controls[i] + 0x90, 0); }
    }
    f();
    for (int i = 0; i < coop::kMaxPlayers; i++) if (controls[i]) W32(controls[i] + 0x90, types[i]);
}

X86_EXTERN_FUNC(__imp__sub_001C2F30);
X86_FUNC(sub_001C2F30) {
    WithoutBody([&] { __imp__sub_001C2F30(ctx, base); });
}

X86_EXTERN_FUNC(__imp__sub_001C30D0);
X86_FUNC(sub_001C30D0) {
    WithoutBody([&] { __imp__sub_001C30D0(ctx, base); });
}

// The room check every character spawn makes first (edx the pool; al: room; 0x1B25D6, 0x1B264B, 0x1B29F5, 0x1B2A85,
// 0x1B2B15 before each 0x1AF880, and MakeBody): no room either while no behaviour slot is free. The spawner tries
// again later instead of 0x1899F0 writing through a null slot. The bodies' slots full, a corpse goes first, the
// one the game's own full corpse list would let go (0x1DA263)
X86_EXTERN_FUNC(__imp__sub_001E6860);
X86_FUNC(sub_001E6860) {
    const uint32_t pool = ctx.edx;
    for (int i = 0; pool && i < 2 && BodiesTaken() >= int(kBodySlots) && R32(pool + kCorpseList + 8); i++) {
        static constexpr hle::Map kPickMap = hle::Make({hle::edx});
        static constexpr hle::Map kReleaseMap = hle::Make({hle::stack, hle::stack});
        const uint32_t corpse = hle::Call(ctx, kPickCorpse, kPickMap, {pool + kCorpseList});
        if (!corpse || R32(corpse + kCharState) != 1) break;
        hle::Call(ctx, kRelease, kReleaseMap, {pool, corpse});
        if (g_cleared++ < 20) LOGR("npc: a corpse let go for a living one's room (%d of %u bodies now)", BodiesTaken(), kBodySlots);
    }
    ctx.edx = pool;
    __imp__sub_001E6860(ctx, base);
    uint32_t ai = R32(kAi);
    if ((ctx.eax & 0xFF) && ai && !BehaviourRoom(ai)) {
        static uint64_t told = 0;
        uint64_t now = NowMs();
        if (now - told > 5000) {
            told = now;
            LOGR("npc: no behaviour slot free: a spawn waits");
        }
        ctx.eax &= ~0xFFu;
    }
}

// An AI character's behaviour slot taken (ecx [AI]+0x22C48, edi the character; plain ret, al 1). A spawn that came
// some other way with the pool full: a partner's body is let go for it (made again once there is room), else the
// character goes without one rather than the write through null
X86_EXTERN_FUNC(__imp__sub_001899F0);
X86_FUNC(sub_001899F0) {
    uint32_t ch = ctx.edi, ai = R32(kAi);
    if (ai && ctx.ecx == ai + 0x22C48 && R32(ch + 0xC4) == 1 && !BehaviourRoom(ai)) {
        int self = BodyIndex(ch);
        for (int i = 0; i < coop::kMaxPlayers && !BehaviourRoom(ai); i++) {
            if (i == self) continue;
            coop::PartnerScope scope(i);
            if (!BodyAlive()) continue;
            LOGR("npc: behaviour slots full: partner %d's body let go for %016llX", i, (unsigned long long)NameOf(ch));
            ReleaseBody(ctx);
        }
        if (!BehaviourRoom(ai)) {
            LOGR("npc: behaviour slots full: %016llX goes without one", (unsigned long long)NameOf(ch));
            W32(ch + 0x344, 0);
            return Return(ctx, (ctx.eax & ~0xFFu) | 1, 0);
        }
    }
    __imp__sub_001899F0(ctx, base);
}
