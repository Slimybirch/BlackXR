// Onslaught, the waves mode (ENDLESS.md; user 2026-12-09), on mission 1's map (level 0) for now.
// - the player starts where the mission starts, with its loadout; the level's weapon pickups stay where they are
// - the level's script off: its triggers disarmed each logic tick (all but the visibility zones, mode 4, and the
//   ones setting the scene's look), its objective actions (0x1C2290) and level complete (0x1F45B0) skipped, its
//   spawners' own ticks (0x1B3070) making nothing
// - enemies made by the level's own spawners (0x1B3030, esi the spawner), one picked at random per enemy among the
//   enemy ones (descriptor kind 3-9) with none alive; tougher stand-ins as the waves go (another gun through the
//   spawner's weapon override +0x40/+0x44, more health): the level carries only SOL and LRG of the seven enemy classes
// - waves: more each wave, at most kMaxAlive at once (the living list holds 16, the AI's behaviour slots 16); the
//   next after the last dies and a short break; every 3rd a prize on the left wrist's card (a gun of another
//   mission's, health packs or grenades), the next wave waiting for the choice
// - 3 lives: a death with one left is held (as co-op's down) and the player revived at the level's start
// - night: the renderer darkens the world's draws (vulkan.cpp, OnslaughtNight); the caption's time a night one
#include "game/range.h"
#include "game/onslaught.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <random>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "app/app.h"
#include "common/options.h"
#include "core/log.h"
#include "game/audible.h"
#include "game/coop.h"
#include "game/coop_control.h"
#include "game/coop_life.h"
#include "game/coop_npcs.h"
#include "game/coop_world.h"
#include "game/layout.h"
#include "game/ons_ai.h"
#include "kernel/memory.h"
#include "xdk/hle.h"
#include "xr.h"

using namespace kernel;
using layout::kWorld;
using layout::kWorldPlayer;

namespace weapons {
bool GiveCode(X86Context& ctx, const std::string& code);  // weapons.cpp
bool EnsureGunModel(X86Context& ctx, const std::string& code);
bool HasGunModel(X86Context& ctx, const std::string& code);
void KeepSlots(int n);  // (0: as ever)
std::string HeldCode();
}  // namespace weapons
namespace game {
void TestEvent(const std::string& name);  // vr_totest.cpp
}

namespace game { void VrFace(float yaw); }  // vr_body.cpp
namespace onslaught { bool Range(); }  // below: the shooting range asked for
namespace onslaught {
namespace {

// the game
constexpr uint32_t kGame = 0x2D45F0, kGameState = 0x21070, kInLevel = 0x20F78;
constexpr uint32_t kWorldLevel = 0x5AEC;   // int8: Levels\Level_%02u
constexpr uint32_t kWorldState = 0x5AE0;   // the level loader's step, 0x1C in play
constexpr uint32_t kStatePlaying = 0x1C;
constexpr uint32_t kWorldLastPos = 0x1C0;  // the player's position a frame ago (the triggers sweep from it)
constexpr uint32_t kWorldController = 0x520, kControllerYaw = 0x18;
constexpr uint32_t kPool = 0x2D1980, kAliveList = 0x79B0;  // flags, cap +4, count +8, array +0xC
constexpr uint32_t kAi = 0x2D1988, kAiBehaviourPool = 0x22C48 + 0x7C;
constexpr uint32_t kLogic = 0x2D45D0;  // spawners: arrays +0x78/+0x7C, counts u16 +0x18/+0x1A; triggers +0x48/+0x4C, +0/+2
// a character
constexpr uint32_t kCharName = 0x08, kCharPos = 0xA0, kCharGrenades = 0x286, kCharHealth = 0x2F0;
constexpr uint32_t kCharControl = 0x324, kCharState = 0x384, kCharTeam = 0x39C;
constexpr uint32_t kPlayerMedkits = 0x8E1;  // byte, the game holds 3 (weapons.cpp)
constexpr int kMedkitMax = 3;
// a spawner (0x1B3030 / its tick 0x1B3070): +0x08 its name, +0x18 its descriptor ([+0] the kind: 0-2 squad mates,
// 3-9 the enemy classes REG SOL SHK LRG SHD COM ELT, types 0x24-0x2A), +0x24 its last character, +0x40/+0x44 a weapon
// name over the descriptor's own (0 none: 0x1B2640 then takes the descriptor's +0x20/+0x24)
constexpr uint32_t kSpawnerName = 0x08, kSpawnerDesc = 0x18, kSpawnerChar = 0x24, kSpawnerGun = 0x40;
constexpr uint32_t kSpawn = 0x1B3030;     // esi the spawner; al made
constexpr uint32_t kRelease = 0x1DA1A0;   // stdcall (pool, character)
constexpr uint32_t kAlert = 0x1BE350;     // eax the character; the level (0-4); ret 4: its AI's alert raised to it
// the level's triggers: armed +0x11C, mode +0x120 (4 a visibility zone), outputs +0x10 (count byte +0x14); outputs of
// these vtables set the scene's look (coop_world.cpp SetsTheScene)
constexpr uint32_t kTriggerArmed = 0x11C, kTriggerMode = 0x120;
constexpr uint32_t kLookOutputs[] = {0x28F0A4, 0x28F0E0};
// string ids (Language\Strings\MainUS.bin: an id, then the text, at each offset of its table)
constexpr uint32_t kDaysEarlier = 0x13578A67;  // "4 days earlier", the caption's first line
constexpr uint32_t kTime = 0x3B12312A;         // "07:36hrs", after "veblensk city street" (0xCF4A7AD1)
constexpr uint32_t kFindShotgun = 0x06DD643B;  // "find the shotgun", mission 1's first objective

constexpr int kLives = 3;
constexpr int kMaxAlive = 10;       // at once: the pool's 16 living, the AI's 16 behaviour slots, the frame rate
constexpr int kWaveMax = 40;        // a wave's most in all
constexpr uint64_t kFirstWaveMs = 14000;  // from play: the caption and the start's hint first
constexpr uint64_t kBreakMs = 9000;
constexpr uint64_t kSpawnGapMs = 1300;
constexpr uint64_t kRespawnMs = 4500;     // dead, then up again at the start
constexpr uint64_t kPrizeTimeoutMs = 60000;
constexpr uint64_t kLostMs = 50000;  // an enemy never within kNear of the player this long is let go, another made
// (they hold where they come out: one this far off is in no fight)
constexpr float kNear = 45.0f;

// the waves' enemies: the level's own, stand-ins of them, and other missions' classes
struct Kind {
    const char* label;
    uint32_t cls;     // its class (a spawner descriptor's kind: 5 SHK, 7 SHD, 8 COM, 9 ELT), 0: the spawner's own
    bool only;        // not made at all without its class (else a stand-in of the spawner's)
    const char* gun;  // its code, nullptr: the spawner's own
    float health;     // times the spawner's
    int from_wave, max_alive;
    float weight, per_wave;  // its chance's weight, and the more each wave after its first
    bool far;                // likes the far spawners
    int points;              // its kill's score (user 2026-12-10: the tougher, the more)
};
constexpr Kind kKinds[] = {
    {"rifleman", 0, false, nullptr, 1.0f, 1, 99, 10.0f, 0.0f, false, 100},
    {"shotgunner", 5, false, "SHG", 1.6f, 3, 4, 2.0f, 0.6f, false, 150},
    {"sniper", 0, false, "SNR", 1.0f, 4, 2, 1.5f, 0.2f, true, 200},
    {"machine gunner", 0, false, "HVY", 2.5f, 5, 2, 1.0f, 0.35f, false, 250},
    {"rocketeer", 0, false, "RPG", 1.3f, 7, 1, 0.8f, 0.15f, true, 300},
    // (user 2026-12-21) the later missions' own: the last level's package loaded beside this one's (EnsureEnemies)
    {"commando", 8, true, nullptr, 1.3f, 4, 3, 1.5f, 0.4f, false, 200},
    {"riot shield", 7, true, nullptr, 1.0f, 5, 2, 1.2f, 0.25f, false, 250},
    {"elite", 9, true, nullptr, 1.6f, 7, 3, 1.0f, 0.4f, false, 300},
    // the player's shadow (user 2026-12-22, a surprise): one each 5th wave (SpawnOne), never picked
    {"shadow", 9, false, "ASR", 3.0f, 9999, 1, 0, 0, false, 1000},
};
constexpr int kKindCount = int(sizeof(kKinds) / sizeof(kKinds[0]));

// the score (user 2026-12-10): a kill its kind's points, a head shot's twice them, a melee kill's two and a half
// times (the riskier); each wave cleared 50 a wave reached. The points earned are also cash for the shop, every 3rd
// wave; spending takes from the cash, never the score. The waves to win by the mission's difficulty (user 2026-12-10:
// easy 9, normal 15, hard 21, black ops until death, 0); each won unlocks the next (Opt().onslaught_won, a bit each)
constexpr int kHeadshotPct = 200, kMeleePct = 250, kWaveBonus = 50;
constexpr int kWavesBy[4] = {9, 15, 21, 0};
constexpr uint32_t kGameDifficulty = 0x2014C;  // game+: 0 easy .. 3 black ops (coop.cpp LoadMission)
int g_waves = 9, g_difficulty = 0;  // this run's (Start)
constexpr uint64_t kEndMs = 5000;  // the game over's hint, then the end page
// the shop's guns: none of them in mission 1's own banks (Levels\Level_00\fpguns); weapons.cpp reads a bank from
// another level's folder. Priced by how much they do: about a wave's kills for a pistol, three for the launcher
// (the SPAS, Walther and RPG: user 2026-12-10)
constexpr const char* kPrizeGuns[] = {"GK1", "MGN", "M16", "MP1", "P90", "RM1", "SM3", "GRL", "SHG", "SNR", "RPG"};
int GunPrice(const std::string& code) {
    static const std::unordered_map<std::string, int> prices = {
        {"GK1", 400},  {"MGN", 700},  {"SM3", 800},  {"MP1", 1000}, {"RM1", 1000},  {"SHG", 1100},
        {"P90", 1200}, {"M16", 1400}, {"GRL", 2000}, {"SNR", 2500}, {"RPG", 3000}};
    auto it = prices.find(code);
    return it == prices.end() ? 1000 : it->second;
}
constexpr int kHealthPrice = 300;    // one health pack
constexpr int kGrenadesPrice = 250;  // two grenades
constexpr int kGrenadesMax = 9;
constexpr int kLifePrice = 5000;  // an extra life (user 2026-12-10)
constexpr int kLivesMax = 9;
const char* GunName(const std::string& code) {
    static const std::unordered_map<std::string, const char*> names = {
        {"GK1", "GLOCK"}, {"MGN", "MAGNUM"}, {"M16", "M16"},      {"MP1", "MP5"},
        {"P90", "P90"},   {"RM1", "REMINGTON 870"}, {"SM3", "MAC-10"}, {"GRL", "GRENADE LAUNCHER"},
        {"SHG", "SPAS 12"}, {"SNR", "WALTHER 2000"}, {"RPG", "RPG"}};
    auto it = names.find(code);
    return it == names.end() ? code.c_str() : it->second;
}

// what an enemy is doing for onslaught's own AI (Think, below)
enum class Role { Cover, Flank, Rush };
enum class Order { None, Search, Cover, Flank, Rush };
struct Foe {
    uint32_t ch = 0, spawner = 0;
    uint64_t name = 0, born = 0, near_at = 0, alerted = 0;
    int kind = 0, gun = 0;  // (gun: kGuns' step, 0 its kind's own)
    Role role = Role::Cover;
    Order order = Order::None;
    float goal[3] = {}, last_at[3] = {}, hp_was = 0;
    uint64_t seen_at = 0, hit_at = 0, order_at = 0, moved_at = 0, crouch_at = 0, think_at = 0, rest_until = 0;
    bool sees = false, arrived = false;
    bool los = false;   // a clear line to a player now (the nearest seen: target, its eye target_eye)
    bool fire = false;  // in its burst: the game's fight, the target forced on its perception (SeenTarget)
    uint32_t target = 0;
    float target_eye[3] = {};
    uint64_t burst_at = 0, burst_ms = 0, cover_until = 0;  // the burst's start and length; to cover until
    uint64_t around_until = 0, stand_at = 0, grenade_at = 0;
    float chase[3] = {};  // the player's place its straight run was given for (the steps toward it, MoveTo)  // round the player to another side (as near as its way goes, no line there)
};

enum class Phase { Waiting, Spawning, Fighting, Prize, Break, Over };

std::atomic<bool> g_requested{false};
std::atomic<bool> g_active{false};
std::atomic<int> g_wave{0}, g_left{0}, g_lives{kLives};
std::atomic<bool> g_over{false};
// the score: earned (never less), cash (earned less spent), kills and how
std::atomic<int> g_score{0}, g_cash{0}, g_kills{0}, g_headshots{0}, g_melees{0};
std::atomic<bool> g_won{false};
bool g_finishing = false;  // the end page asked for (Finish)
int g_shop_wave = 0;       // a joining copy: the wave its shop last opened after
uint64_t g_over_at = 0;
// the last award, for the hud's strip (render thread reads under g_prize_lock)
std::string g_award;
uint64_t g_award_at = 0;
// how each character died (the death 0x205C60, game thread): its killer one of the players' team, by melee or a head
// shot (the kill's score flag 0x20, TakeDamage 0x1E78F9, just before the death)
struct Death {
    bool ours, head, melee;
};
std::unordered_map<uint32_t, Death> g_deaths;
bool g_head_pending = false;
int g_dev_how = 0;  // ctl "onslaught kill head|melee": the next dev kill counted as that (1 head, 2 melee)

Phase g_phase = Phase::Waiting;
bool g_started = false;      // the level's first frame of play seen
uint64_t g_play_at = 0, g_phase_at = 0, g_last_spawn = 0;
float g_start[3] = {}, g_start_yaw = 0, g_start_health = 100;
int g_total = 0, g_made = 0, g_killed = 0;
std::vector<Foe> g_foes;
std::unordered_map<uint64_t, std::array<float, 3>> g_spawner_at;  // where each spawner's last one came out
std::unordered_set<uint64_t> g_refused;                            // spawners that made nothing (or an ally)
bool g_down = false;
uint64_t g_down_at = 0;
std::deque<std::string> g_hints;
std::mt19937 g_rng{std::random_device{}()};
uint32_t g_disarmed = 0;
bool g_museum_open = false;  // level 0: its door blown (before wave 4)
// onslaught anywhere (user 2026-12-16): on any level but Veblensk City Street (level 0, left as it is), the fight at a
// random place among the level's enemy spawners, inside an invisible wall (100 m, smaller on small levels); the
// enemies come from spawners outside it and hunt inward (Think). A joining copy takes the host's place
bool g_anywhere = false, g_center_set = false;
float g_center[3] = {}, g_radius = 100.0f;
// the time of day (user 2026-12-16: random, not always night): 0 night, 1 an overcast morning, 2 mid afternoon; picked
// as each level loads (the host's or offline), a joining copy taking the host's (coop's onslaught byte, 2 + it)
std::atomic<int> g_look{0}, g_look_now{0};
bool g_look_pending = false;
// a wave's groups (user 2026-12-16: they all came from near each other; a few here and a few there): 2-3 places
// round the fight, 60 degrees apart at least; each spawn from near the next group in turn
std::vector<std::array<float, 3>> g_groups;
uint32_t g_group_next = 0;
uint32_t g_unit_target = 0;  // onslaught's section: the unit stepped on to before the arena is picked (0 none)
uint64_t g_unit_since = 0;  // the arena set: the scene's look of its place to apply (BeforeLogic)
constexpr const char* kLookTime[] = {"23:40hrs", "07:10hrs", "15:20hrs"};
constexpr const char* kLookName[] = {"night", "an overcast morning", "mid afternoon"};
// the levels lit as night by the game itself (user 2026-12-16: the border crossing, mission 2): night left as theirs,
// the day looks a lift
bool NightLevel(int level) { return level == 1; }
uint64_t g_wall_hint = 0;

// the prize: its choices (render thread draws them, the gun hand's ray picks one)
std::mutex g_prize_lock;
std::vector<std::string> g_choices;  // "GUN:GK1", "HEALTH", "GRENADES"
std::atomic<int> g_picked{-1};
std::atomic<bool> g_prize_up{false};

uint64_t NowMs() {
    using namespace std::chrono;
    return uint64_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

bool Dev(const char* name) {
    std::error_code ec;
    return std::filesystem::exists(app::ExeDir() / name, ec);
}

uint64_t Name(uint32_t at) { return uint64_t(R32(at)) | uint64_t(R32(at + 4)) << 32; }

uint32_t Player() {
    uint32_t world = R32(kWorld);
    return world ? world + kWorldPlayer : 0;
}

int Level() {
    uint32_t world = R32(kWorld);
    return world ? G<int8_t>(world + kWorldLevel) : -1;
}

bool InPlay() {
    uint32_t world = R32(kWorld), game = R32(kGame);
    return world && game && R32(world + kWorldState) == kStatePlaying && R32(game + kGameState) == game + kInLevel;
}

// the waves are this copy's: offline, or the co-op host (the joining copy plays the host's enemies)
bool RunsWaves() { return !coop::Networked() || coop::npcs::HostsEnemies(); }

bool Alive(const Foe& f) { return R32(f.ch + kCharState) == 0 && Name(f.ch + kCharName) == f.name; }

float Dist(const float* a, const float* b) {
    float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

// the game's enemies alive (allies, team 0, and co-op bodies not counted)
int LivingEnemies() {
    uint32_t pool = R32(kPool);
    if (!pool) return 0;
    uint32_t list = pool + kAliveList, cap = std::min(R32(list + 4), 64u), array = R32(list + 0xC);
    int n = 0;
    for (uint32_t i = 0; array && i < cap; i++) {
        uint32_t ch = R32(array + i * 4);
        if (ch && R32(ch + kCharState) == 0 && R32(ch + kCharTeam) != 0 && Name(ch + kCharName) &&
            !coop::npcs::IsBody(ch))
            n++;
    }
    return n;
}

int BehaviourFree() {
    uint32_t ai = R32(kAi);
    if (!ai) return 0;
    uint32_t pool = ai + kAiBehaviourPool, pointers = R32(pool), used = R32(pool + 4), count = R32(pool + 8);
    int n = 0;
    for (uint32_t i = 0; pointers && used && i < std::min(count, 64u); i++)
        if (!G<uint8_t>(used + i) && R32(pointers + i * 4)) n++;
    return n;
}

// the level's enemy spawners (descriptor kind 3-9); anywhere: only the current unit's list (g_unit_list: the manager's
// two lists are the two loaded units', as the triggers'; simulator 2026-12-16, section 2: the arena at a unit 1
// spawner's place, the enemies from unit 2's 218 m off with no way between)
int g_unit_list = -1;
std::vector<uint32_t> EnemySpawners() {
    std::vector<uint32_t> out;
    uint32_t mgr = R32(kLogic);
    if (!mgr) return out;
    for (uint32_t list = 0; list < 2; list++) {
        if (g_unit_list >= 0 && int(list) != g_unit_list) continue;
        uint32_t n = G<uint16_t>(mgr + 0x18 + list * 2), array = R32(mgr + 0x78 + list * 4);
        for (uint32_t i = 0; array && i < n && i < 4096; i++) {
            uint32_t s = R32(array + i * 4);
            uint32_t desc = s ? R32(s + kSpawnerDesc) : 0;
            if (!desc || !Name(s + kSpawnerName)) continue;
            uint32_t kind = R32(desc);
            if (kind >= 3 && kind <= 9) out.push_back(s);
        }
    }
    return out;
}

void Hint(const std::string& text) {
    g_hints.push_back(text);
    LOGR("onslaught: \"%s\"", text.c_str());
}

// the hud's hint box (as vr_silencer.cpp's ShowGameHint): hud *0x2D12E4 +0x0C, +0x2114 the text (UTF-16, 0xC8),
// +0x22A4 its number (ours none of the pausing five at 0x28AA80), +0x22B0 its colour. Only while no hint waits
bool ShowHint(const std::string& text) {
    uint32_t list = R32(0x2D12E4), hud = list ? R32(list + 0x0C) : 0;
    if (!hud || G<uint16_t>(hud + 0x2114) || !G<uint8_t>(0x2F3B0E)) return false;
    size_t n = std::min<size_t>(text.size(), 0xC7);
    for (size_t i = 0; i < n; i++) G<uint16_t>(hud + 0x2114 + uint32_t(i) * 2) = uint8_t(text[i]);
    G<uint16_t>(hud + 0x2114 + uint32_t(n) * 2) = 0;
    W32(hud + 0x22A4, 0x7F01);
    const float colour[4] = {0.85f, 0.32f, 0.25f, 1.0f};  // onslaught's: a red, not the game's green
    for (int i = 0; i < 4; i++) G<float>(hud + 0x22B0 + uint32_t(i) * 4) = colour[i];
    return true;
}

void SetPhase(Phase p) {
    g_phase = p;
    g_phase_at = NowMs();
}

// the world's line test (0x1DAFF0: eax &from, ecx &to; world, flags, passes, 0, &result; as ragdoll.cpp's): true when
// nothing of the static world is between
bool ClearLine(X86Context& ctx, const float* from, const float* to) {
    const uint32_t world = R32(layout::kWorld);
    if (!world) return false;
    static uint32_t buf = 0;
    if (!buf) buf = mem::AllocSystem(256, 16);
    std::memset(HostPtr(buf), 0, 256);
    std::memcpy(HostPtr(buf), from, 12);
    std::memcpy(HostPtr(buf + 16), to, 12);
    static constexpr hle::Map kMap =
        hle::Make({hle::eax, hle::ecx, hle::stack, hle::stack, hle::stack, hle::stack, hle::stack});
    return !(hle::Call(ctx, 0x1DAFF0, kMap, {buf, buf + 16, world, 1, 0, 0, buf + 32}) & 0xFF);
}

// every player's eyes: this copy's and each co-op partner's in the level (user 2026-12-10: enemies never appear
// where any player could see it, all the way round)
int PlayerEyes(float (*out)[3]) {
    int n = 0;
    if (const uint32_t p = Player()) {
        const float* f = &G<float>(p + kCharPos);
        out[n][0] = f[0], out[n][1] = f[1] + 1.6f, out[n][2] = f[2], n++;
    }
    for (int i = 0; i < coop::kMaxPlayers && n < coop::kMaxPlayers + 1; i++) {
        coop::PartnerScope scope(i);
        float f[3];
        if (coop::PartnerFeet(f)) out[n][0] = f[0], out[n][1] = f[1] + 1.6f, out[n][2] = f[2], n++;
    }
    return n;
}

constexpr float kHiddenNear = 12.0f;  // never this close to a player, seen or not (round a corner at arm's length)

// a body standing at feet seen by any player: a clear line from an eye to its head, chest or knees (within 150 m),
// or within kHiddenNear of one
bool SeenByAny(X86Context& ctx, const float* feet) {
    float eyes[coop::kMaxPlayers + 1][3];
    const int n = PlayerEyes(eyes);
    for (int i = 0; i < n; i++) {
        const float d = Dist(eyes[i], feet);
        if (d < kHiddenNear) return true;
        if (d > 150.0f) continue;
        for (float h : {1.6f, 1.0f, 0.3f}) {
            const float at[3] = {feet[0], feet[1] + h, feet[2]};
            if (ClearLine(ctx, eyes[i], at)) return true;
        }
    }
    return false;
}

// a spawner for the next one, at random: none of its own alive, weighted by where its last came out (not on the
// player, not too far; a far one for the snipers). The ones with a clear line to the player far ahead (user
// 2026-12-09: the enemies idled: a level's own idle too till they see the player; one in sight fights, the ragdoll
// test's pinned enemies shot at once)
float Flat(const float* a, const float* b) { return std::hypot(a[0] - b[0], a[2] - b[2]); }

uint32_t PickSpawner(X86Context& ctx, const float* feet, bool far, bool inside_ok = false) {
    std::vector<uint32_t> all = EnemySpawners();
    std::vector<std::pair<uint32_t, float>> w;
    float sum = 0;
    for (uint32_t s : all) {
        uint64_t name = Name(s + kSpawnerName);
        if (g_refused.count(name)) continue;
        uint32_t last = R32(s + kSpawnerChar);
        if (last && R32(last + kCharState) == 0 && Name(last + kCharName) == name) continue;  // one alive a spawner
        bool used = false;
        for (const Foe& f : g_foes) used |= f.spawner == s && Alive(f);
        if (used) continue;
        // where it makes its one: its place record (+0x20, the descriptor's data too) +0x10, x y z and the yaw in
        // degrees (headset: a spawner's place and its character's first place agreed to 0.02 m), else where its last
        // came out. Near ones are wanted: the enemies hold where they come out (headset 2026-12-09, alert 4 or not)
        float weight = 1.0f;
        const float* at = nullptr;
        uint32_t place = R32(s + 0x20);
        if (place && std::isfinite(G<float>(place + 0x10)) && std::isfinite(G<float>(place + 0x18)) &&
            std::fabs(G<float>(place + 0x10)) < 1e5f)
            at = &G<float>(place + 0x10);
        else if (auto it = g_spawner_at.find(name); it != g_spawner_at.end())
            at = it->second.data();
        // (user 2026-12-10: none made where any player can see it, 360 degrees: a spawner whose place is unknown, or
        // seen by a player, or within 12 m of one, is skipped; it was the reverse, the ones in sight wanted)
        if (!at || SeenByAny(ctx, at)) continue;
        if (g_anywhere && g_center_set) {
            // (anywhere: from outside the wall, the nearer it the likelier; inside only when outside has none free)
            const float out = Flat(at, g_center) - g_radius;
            if (out < 0 && !inside_ok) continue;
            weight = out < 40 ? 8.0f : out < 80 ? 2.0f : 0.3f;
        } else {
            float d = Dist(at, feet);
            weight = far ? (d < 25 ? 0.5f : d < 80 ? 5.0f : 0.5f)
                         : (d < 45 ? 8.0f : d < 70 ? 2.0f : d < 110 ? 0.3f : 0.05f);
        }
        if (!g_groups.empty()) weight *= Flat(at, g_groups[g_group_next % g_groups.size()].data()) < 30.0f ? 12.0f : 0.15f;
        w.push_back({s, weight});
        sum += weight;
    }
    if (w.empty() || sum <= 0) return 0;
    g_group_next++;
    float r = std::uniform_real_distribution<float>(0, sum)(g_rng);
    for (auto& [s, x] : w) {
        if (r < x) return s;
        r -= x;
    }
    return w.back().first;
}

int g_dev_kind = -1, g_dev_gun = 0;
// the riflemen's guns as the waves go (user 2026-12-22: AKs first, then stronger): each one's first wave, its chance's
// weight there and how that moves a wave. The index goes to the other copies with the kind (coop_npcs.cpp), 0 the kind's own
// (power: what its rounds take, times: the game's take the same 26 from any but the M249, 70)
struct GunStep { const char* code; int from_wave; float weight, per_wave, power; };
constexpr GunStep kGuns[] = {
    {"", 9999, 0, 0, 1},
    {"AK1", 1, 10, -0.9f, 1.0f},    // (some to the end: AtLeast)
    {"SMG", 1, 4, -0.8f, 0.8f},
    {"MP1", 3, 4, -0.2f, 1.0f},
    {"ASR", 4, 3, 0.4f, 1.15f},
    {"P90", 6, 3, 0.5f, 1.2f},
    {"BNS", 8, 3, 0.7f, 1.4f},      // (the M16 with the M203: every mission has it; the plain one only two)
    {"HVY", 11, 1.0f, 0.3f, 1.0f},
    {"SHG", 9999, 0, 0, 1.0f},      // (the shadow's only, these two)
    {"SNR", 9999, 0, 0, 1.0f},
};
constexpr float kAkAtLeast = 1.5f;
constexpr int kGunCount = int(sizeof(kGuns) / sizeof(kGuns[0]));
static_assert(kGunCount <= 16);  // (4 bits)
std::string Unpack(uint64_t n) {  // a packed name's letters
    std::string t;
    for (; n; n /= 40) {
        const int d = int(n % 40);
        if (d || !t.empty()) t += d >= 3 && d <= 12 ? char('0' + d - 3) : d >= 13 && d <= 38 ? char('a' + d - 13) : '_';
    }
    return std::string(t.rbegin(), t.rend());
}
int PickKind(int wave) {
    int alive[kKindCount] = {};
    for (const Foe& f : g_foes)
        if (Alive(f)) alive[f.kind]++;
    float weights[kKindCount] = {}, sum = 0;
    for (int k = 0; k < kKindCount; k++) {
        const Kind& kd = kKinds[k];
        if (wave < kd.from_wave || alive[k] >= kd.max_alive) continue;
        if (kd.only && !coop::npcs::ClassReady(kd.cls)) continue;
        weights[k] = (kd.weight + kd.per_wave * float(wave - kd.from_wave)) * ai::Want(k);
        sum += weights[k];
    }
    float r = std::uniform_real_distribution<float>(0, std::max(sum, 1e-3f))(g_rng);
    for (int k = 0; k < kKindCount; k++) {
        if (r < weights[k]) return k;
        r -= weights[k];
    }
    return 0;
}

// a rifleman's gun for this wave
int PickGun(X86Context& ctx, int wave) {
    float w[kGunCount] = {}, sum = 0;
    for (int k = 1; k < kGunCount; k++)
        if (wave >= kGuns[k].from_wave && weapons::HasGunModel(ctx, kGuns[k].code)) sum += w[k] = std::max(k == 1 ? kAkAtLeast : 0.0f, kGuns[k].weight + kGuns[k].per_wave * float(wave - kGuns[k].from_wave));
    float r = std::uniform_real_distribution<float>(0, std::max(sum, 1e-3f))(g_rng);
    for (int k = 1; k < kGunCount; k++) {
        if (r < w[k]) return k;
        r -= w[k];
    }
    return 0;
}

// the shadow's gun: the player's own favourite, or the nearest to it that's loaded here
int ShadowGun(X86Context& ctx) {
    static const std::unordered_map<std::string, int> as = {{"ak1", 1}, {"smg", 2}, {"sm3", 2}, {"pst", 2}, {"gk1", 2}, {"mp1", 3}, {"asr", 4}, {"mgn", 4}, {"p90", 5},
                                                            {"m16", 6}, {"bns", 6}, {"grl", 6}, {"rpg", 6}, {"hvy", 7}, {"shg", 8}, {"rm1", 8}, {"snr", 9}};
    const std::string name = Unpack(ai::FavouriteGun());
    const auto it = name.size() >= 7 ? as.find(name.substr(4, 3)) : as.end();
    const int k = it == as.end() ? 4 : it->second;
    return weapons::HasGunModel(ctx, kGuns[k].code) ? k : 4;
}

// a gun's name as the game packs it (coop_npcs.cpp PackName): BG1_<code>
uint64_t GunKey(const char* code) {
    std::string t = std::string("bg1_") + code;
    uint64_t n = 0, p = 1;
    for (int k = 0; k < 11; k++) p *= 40;
    for (size_t k = 0; k < 12 && k < t.size(); k++, p /= 40) {
        char c = char(std::tolower(uint8_t(t[k])));
        uint64_t d = c >= '0' && c <= '9' ? uint64_t(c - '0' + 3) : c >= 'a' && c <= 'z' ? uint64_t(c - 'a' + 13) : 39;
        n += d * p;
    }
    return n;
}

// an enemy's brain started (user 2026-12-09, Onslaught's enemies idled): the brain sits at its controller +0xED0, its
// stack of actions' count at +0x4C0 (0x1874E0 pushes, 0x187290 runs the top). A level's own enemy gets base action 34
// as it's set up (0x18D920: esi the brain, the action; the stack cleared, that pushed; ret 4, called at 0x1959F6,
// 0x1CC970, 0x1D2464), then the AI pushes its own (22, 12, 35, 37, 15...: seen with dev_onslaught_aitrace). A spawner's
// enemy made outside the level's own flow never had it: no action, no fight
constexpr uint32_t kBrain = 0xED0, kBrainCount = 0x4C0, kBrainReset = 0x18D920;
constexpr uint32_t kEnemyBaseAction = 34;
void StartBrain(X86Context& ctx, uint32_t ch) {
    const uint32_t ctl = R32(ch + kCharControl);
    if (!ctl) return;
    {
        const uint32_t b = ctl + kBrain, n = R32(b + kBrainCount);
        static int seen = 0;
        if (seen++ < 8)
            LOGR("onslaught: %08X's brain %08X: %u on its stack, top %u, action now %08X", ch, b, n,
                 n && n < 16 ? R32(b + (n - 1) * 4) : 99, R32(ctl + 0x648));
        // (controllers are pooled: a new enemy's brain held a dead one's stack, 4 deep, its action 0, nothing ran.
        // 0x18D920 ends each of them first, then pushes the base: always, at the spawn)
    }
    // (0x18D920 called with the brain left it 4 deep: the stale stack dropped here, then the base pushed by 0x1874E0,
    // eax the action, the brain its argument)
    const uint32_t b = ctl + kBrain;
    for (uint32_t i = 0; i < 8; i++) W32(b + i * 4, 0x4A);
    W32(b + kBrainCount, 0);
    W32(ctl + 0x648, 0);
    static constexpr hle::Map kPush = hle::Make({hle::eax, hle::stack});
    hle::Call(ctx, 0x1874E0, kPush, {kEnemyBaseAction, b});
    static int told = 0;
    if (told++ < 6)
        LOGR("onslaught: %08X's brain started (action %u, %u on its stack)", ch, kEnemyBaseAction,
             R32(ctl + kBrain + kBrainCount));
}

// its behaviour set to fighting (user 2026-12-09: Onslaught's enemies idled): 0x1CC930, edi the controller, eax the
// behaviour; it keeps it at the character's +0x394 and the controller's +0xCA8, pushes that behaviour's base action
// (0x1813D0) on the brain (+0xED0) and sets up +0xD20 (0x18B310). TakeDamage (0x1E76FC) and 0x1AA15C set 0x29 there:
// a hit enemy's. A spawner's enemy made outside the level's own flow never had one set
constexpr uint32_t kSetBehaviour = 0x1CC930, kBehaviourFight = 0x29;
void Fight(X86Context& ctx, uint32_t ch) {
    const uint32_t ctl = R32(ch + kCharControl);
    if (!ctl) return;
    static constexpr hle::Map kMap = hle::Make({hle::eax, hle::edi});
    hle::Call(ctx, kSetBehaviour, kMap, {kBehaviourFight, ctl});
    static int told = 0;
    if (told++ < 4)
        LOGR("onslaught: %08X set to fight (behaviour %X), %u on its brain, action now %08X", ch, kBehaviourFight,
             R32(ctl + kBrain + kBrainCount), R32(ctl + 0x648));
}

// turned to face the player where it stands (the ragdoll test's enemies, set facing the player, shot at once; these,
// facing their spawners' way, never saw the player): the game's teleport (0x1CCCA0, esi the character, ebx &{x, y, z,
// yaw degrees}), its place kept
void FacePlayer(X86Context& ctx, uint32_t ch) {
    const uint32_t p = Player();
    if (!p || !R32(ch + kCharControl)) return;
    const float* at = &G<float>(ch + kCharPos);
    const float* pl = &G<float>(p + kCharPos);
    static uint32_t place = 0;
    if (!place) place = mem::AllocSystem(16, 16);
    float to[4] = {at[0], at[1], at[2], std::atan2(pl[0] - at[0], pl[2] - at[2]) * 57.2957795f};
    // dev_onslaught_near (a test: does one in plain sight fight?): put 6 m in front of the player, facing it
    static const bool near = std::filesystem::exists(app::ExeDir() / "dev_onslaught_near");
    if (near) {
        const float* f = &G<float>(p + 0xD0 + 32);
        const float l = std::sqrt(f[0] * f[0] + f[2] * f[2]);
        if (l > 0.1f) {
            to[0] = pl[0] + f[0] / l * 6.0f, to[1] = pl[1], to[2] = pl[2] + f[2] / l * 6.0f;
            to[3] = std::atan2(-f[0], -f[2]) * 57.2957795f;
        }
    }
    std::memcpy(HostPtr(place), to, 16);
    static constexpr hle::Map kMap = hle::Make({hle::esi, hle::ebx});
    hle::Call(ctx, 0x1CCCA0, kMap, {ch, place});
}

// brought in from its spawner's side to where it sees the player (user 2026-12-09: in plain sight they fight at once,
// the headset run put them 6 m ahead and the player went from 1200 to 8 in 10 s; at their spawners they never saw
// the player): along the line from the player to it, the first of 18, 14, 10 m with ground under it (a line down) and
// a clear line to the player's eyes, facing the player. None: left where it came out
// a place to put one, clear of the others: two bodies on the very same spot are 0 apart, and the game's contact code
// (0x71CC0, its clipped points from 0x71770) ran off the end of its stack on them (2026-12-21, 8 dumps: the last two made
// stood on one spot each time). `at` moved to the nearest of a few rings with ground and a clear way to it, else aside
bool FloorAt(X86Context& ctx, float x, float y, float z, float& out);
void ClearOfOthers(X86Context& ctx, uint32_t ch, float* at) {
    auto taken = [&](const float* c) {
        for (const Foe& f : g_foes)
            if (f.ch != ch && Alive(f)) {
                const float* o = &G<float>(f.ch + kCharPos);
                if (Flat(c, o) < 1.2f && std::fabs(c[1] - o[1]) < 2.0f) return true;
            }
        return false;
    };
    // dev_onslaught_stack: left on one spot (the collision fix's test, cheats.cpp 0x71770)
    static const bool stack = std::filesystem::exists(app::ExeDir() / "dev_onslaught_stack");
    if (stack || !taken(at)) return;
    static uint32_t turn = 0;
    const float a0 = float(turn++ % 8) * 0.7854f;
    for (float ring : {1.5f, 3.0f, 4.5f})
        for (int i = 0; i < 8; i++) {
            const float a = a0 + float(i) * 0.7854f;
            float c[3] = {at[0] + std::sin(a) * ring, at[1], at[2] + std::cos(a) * ring};
            if (taken(c) || !FloorAt(ctx, c[0], at[1] + 1.0f, c[2], c[1]) || std::fabs(c[1] - at[1]) > 1.0f) continue;
            const float k0[3] = {at[0], at[1] + 0.6f, at[2]}, k1[3] = {c[0], c[1] + 0.6f, c[2]};
            if (!ClearLine(ctx, k0, k1) || SeenByAny(ctx, c)) continue;
            std::memcpy(at, c, 12);
            return;
        }
    // (no room: a hand's breadth aside, a new way each time, never dead on another)
    at[0] += std::sin(a0 + 0.3f) * 0.25f, at[2] += std::cos(a0 + 0.3f) * 0.25f;
}

bool BringIn(X86Context& ctx, uint32_t ch) {
    const uint32_t p = Player();
    if (!p) return false;
    const float* at = &G<float>(ch + kCharPos);
    const float* pl = &G<float>(p + kCharPos);
    float d[2] = {at[0] - pl[0], at[2] - pl[2]};
    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1]);
    if (l < 20.0f) return false;
    d[0] /= l, d[1] /= l;
    // (user 2026-12-10: never in anyone's sight: moved only while no player sees it, to a place no player sees, nearer
    // along its side; it was put where the player saw it, 18-10 m ahead)
    if (SeenByAny(ctx, at)) return false;
    // (user 2026-12-10: they came through walls: a spot along the line to the player could be inside a building or
    // past a wall. Now only where an enemy has come out of a spawner before, a place on the level's own ground)
    float best[3] = {}, best_score = 1e9f;
    for (const auto& [name, sp] : g_spawner_at) {
        const float c[3] = {sp[0], sp[1], sp[2]};
        const float dp = Dist(c, pl);
        if (dp < 14.0f || dp > 35.0f || dp > l - 5.0f || SeenByAny(ctx, c)) continue;
        const float score = std::fabs(dp - 20.0f);
        if (score < best_score) best_score = score, std::memcpy(best, c, 12);
    }
    if (best_score < 1e8f) {
        ClearOfOthers(ctx, ch, best);
        static uint32_t buf = 0;
        if (!buf) buf = mem::AllocSystem(16, 16);
        const float to[4] = {best[0], best[1], best[2], std::atan2(pl[0] - best[0], pl[2] - best[2]) * 57.2957795f};
        std::memcpy(HostPtr(buf), to, 16);
        static constexpr hle::Map kTp = hle::Make({hle::esi, hle::ebx});
        hle::Call(ctx, 0x1CCCA0, kTp, {ch, buf});
        static int told = 0;
        if (told++ < 6)
            LOGR("onslaught: %08X brought in to a spawn spot %.0f m from the player, out of sight (from %.0f m)", ch,
                 double(Dist(best, pl)), double(l));
        return true;
    }
    return false;
}

void Alert(X86Context& ctx, uint32_t ch, bool placed = false) {
    static constexpr hle::Map kMap = hle::Make({hle::eax, hle::stack});
    if (ai::Runs(ch)) return;  // (its own senses: ons_ai.cpp)
    // (idle, no action: brought in where it sees the player, else turned to it)
    if (const uint32_t ctl = R32(ch + kCharControl); ctl && !R32(ctl + 0x648) && (placed || !BringIn(ctx, ch))) FacePlayer(ctx, ch);
    if (R32(ch + kCharControl)) hle::Call(ctx, kAlert, kMap, {ch, 4});
}

// ---- onslaught's own AI (user 2026-12-10: smarter than the campaign's: they search, take cover, flank, rush) ----
// Found with dev_aiwatch on mission 1 (NOTES): the game's combat runs as brain actions 35/36 -> 37, under which 15
// (fires standing), 20 (fires walking), 3 (crouches: stops the mover, 0x1871A0), 10 (runs to its target's place,
// controller +0x130, through 0x18D4B0 on the mover, controller +0x820). The game keeps choosing those; on top of it
// each of ours is given a place to go (0x18D4B0) by what the team knows: the player's place when one of them sees it
// or hears it fire, else where it was last known, searched around. A role each: cover (a spot the player can't see
// crouched, close enough to fight from), flank (round the player's side), rush (in when the player reloads or is hurt)
constexpr uint32_t kMoveTo = 0x18D4B0, kMover = 0x820, kStopMove = 0x1871A0, kActionCrouch = 3;
float g_known[3] = {};      // where the player was last seen or heard
// brains on our orders and till when (game thread): the game's switches below our run held off meanwhile
// (headset 2026-12-10: one that died under a hold kept its death's pushes and cuts held off and our run on its stack;
// the next one made in its controller crashed in 0x18D7F0 on a top with no action object. The hold now ends the
// moment its character is no longer the living one it was given for, and our run is marked done)
struct Hold { uint64_t until; uint32_t ch; uint64_t name; };
std::unordered_map<uint32_t, Hold> g_hold;
constexpr uint64_t kHoldMs = 3500;
// our run (action 0) on a brain marked done wherever it sits in the stack: 0x187290 pops it once on top
void DropRun(uint32_t brain) {
    const uint32_t n = std::min<uint32_t>(R32(brain + 0x4C0), 8);
    for (uint32_t i = 0; i < n; i++)
        if (R32(brain + i * 4) == 0) G<uint8_t>(brain + 0x20 + i * 0x94 + 8) = 1;
}
uint64_t g_known_at = 0;    // when (0: never)
int g_cover_this_tick = 0;  // cover searches this tick (one at a time: up to ~130 line tests each)

bool Dev2(const char* n) { return Dev(n); }

// the floor under x z near y (a line down from 2 m over to 3 m under), false: none
bool FloorAt(X86Context& ctx, float x, float y, float z, float& out) {
    const uint32_t world = R32(layout::kWorld);
    if (!world) return false;
    static uint32_t rb = 0;
    if (!rb) rb = mem::AllocSystem(256, 16);
    std::memset(HostPtr(rb), 0, 256);
    const float top[3] = {x, y + 2.0f, z}, low[3] = {x, y - 3.0f, z};
    std::memcpy(HostPtr(rb), top, 12);
    std::memcpy(HostPtr(rb + 16), low, 12);
    static constexpr hle::Map kMap = hle::Make({hle::eax, hle::ecx, hle::stack, hle::stack, hle::stack, hle::stack, hle::stack});
    if (!(hle::Call(ctx, 0x1DAFF0, kMap, {rb, rb + 16, world, 1, 0, 0, rb + 32}) & 0xFF)) return false;
    out = G<float>(rb + 32 + 4);
    return true;
}

// the brain's top action id (0x4A none) and its index
uint32_t TopAction(uint32_t ctl, uint32_t& index) {
    const uint32_t b = ctl + kBrain, n = std::min(R32(b + kBrainCount), 8u);
    index = n ? n - 1 : 0;
    return n ? R32(b + (n - 1) * 4) : 0x4A;
}

// sent to a place (user 2026-12-10). The game's own actions set the mover's goal every turn (its idle wait 12, its
// fight 37's), so a bare 0x18D4B0 was undone at once (headset: ordered, none moved). Action 10 (run to the target's
// place) moves to controller +0x130 as it starts and does nothing after (an empty tick): the place written there and
// 10 pushed on top, the move is ours till it's popped (Arrive). Already on top: the mover's goal changed (0x18D4B0)
// (then 10 ended within a second whatever the goal: its update, 0x1A5FD0, finishes it on the mover's idle states,
// and the mover reads idle right after a new goal. Action 0 does nothing at all (its enter and update return): pushed
// on top it holds the brain while the mover, given our goal, walks there)
constexpr uint32_t kActionRun = 0, kTargetPlace = 0x130;
void MoveTo(X86Context& ctx, Foe& f, const float* goal, Order why) {
    const uint32_t ctl = R32(f.ch + kCharControl);
    if (!ctl) return;
    uint32_t top_i;
    // (action 10's update, 0x1A5FD0, ends it at once on mover states 2, 3, 6 (controller +0x850): headset, orders 30-97
    // m off ended within 0.8 s every time. A step of at most 12 m on a floor, never onto the player's own spot)
    const float* at = &G<float>(f.ch + kCharPos);
    float to[3] = {goal[0], goal[1], goal[2]};
    {
        const float* pl = &G<float>(Player() + kCharPos);
        // (the mover refuses a goal within 3 m of the player when the player is nearer it than the enemy, 0x18CDF0:
        // state 2, the run ended at once: every goal kept 5 m off the player, on the enemy's side)
        const float dp = Dist(to, pl), da = Dist(at, pl);
        if (dp < 5.0f && da > 0.01f) {
            const float k = std::min(5.0f, da) / da;
            to[0] = pl[0] + (at[0] - pl[0]) * k, to[2] = pl[2] + (at[2] - pl[2]) * k;
            float y;
            if (FloorAt(ctx, to[0], pl[1], to[2], y)) to[1] = y;
        }
        const float dd = Dist(at, to);
        for (float step : {12.0f, 8.0f, 5.0f}) {
            if (dd <= step) break;
            float c[3] = {at[0] + (to[0] - at[0]) * step / dd, to[1], at[2] + (to[2] - at[2]) * step / dd}, y;
            if (FloorAt(ctx, c[0], at[1] + (to[1] - at[1]) * step / dd, c[2], y)) {
                c[1] = y;
                std::memcpy(to, c, 12);
                break;
            }
        }
    }
    const float v[4] = {to[0], to[1], to[2], 1.0f};
    g_hold[ctl + kBrain] = {NowMs() + kHoldMs, f.ch, f.name};
    if (TopAction(ctl, top_i) != kActionRun) {
        static constexpr hle::Map kPush = hle::Make({hle::eax, hle::stack});
        hle::Call(ctx, 0x1874E0, kPush, {kActionRun, ctl + kBrain});
    }
    if (TopAction(ctl, top_i) == kActionRun) {
        // its record's time (brain +0x20 + index * 0x94: +0 the span, +4 the deadline in the world's seconds, world
        // +0x20; the game's own actions set theirs as they start, as 23 does at 0x199473; 0 never did and timed out
        // within a second), and the mover's gait (walk or run by the target: what 10's enter does, 0x19DC20, its
        // action object only for its owner: the mover sat in state 2 without it)
        const uint32_t rec = ctl + kBrain + 0x20 + top_i * 0x94, world = R32(layout::kWorld);
        G<float>(rec) = float(kHoldMs) / 1000.0f;
        if (world) G<float>(rec + 4) = G<float>(world + 0x20) + float(kHoldMs) / 1000.0f;
        if (const uint32_t run10 = R32(ctl + kBrain + 0x718 + 10 * 4)) {
            static constexpr hle::Map kGait = hle::Make({hle::ecx});
            hle::Call(ctx, 0x19DC20, kGait, {run10});
        }
    }
    {
        static uint32_t buf = 0;
        if (!buf) buf = mem::AllocSystem(16, 16);
        std::memcpy(HostPtr(buf), v, 16);
        static constexpr hle::Map kMap = hle::Make({hle::ecx, hle::eax, hle::stack, hle::stack});
        hle::Call(ctx, kMoveTo, kMap, {ctl + kMover, buf, 0, 0});
    }
    std::memcpy(f.goal, to, 12);
    if (why != f.order) {
        static const char* kNames[] = {"none", "search", "cover", "flank", "rush"};
        LOGR("onslaught ai: %08X %s to %.1f %.1f %.1f (%.0f m off), top action %u", f.ch, kNames[int(why)], double(to[0]),
             double(to[1]), double(to[2]), double(Dist(&G<float>(f.ch + kCharPos), to)), TopAction(ctl, top_i));
    }
    f.order = why, f.order_at = NowMs(), f.arrived = false;
}

// a grenade thrown at a player's feet (user 2026-12-16: enemies throw them too): the game's maker 0x1DD000 (stdcall
// mtx, velocity, 3, 0; edi the pool [0x2D1998]: hooks.cpp's for the player's), from its hand 1.6 m up, on a path
// that lands at the feet in 0.9-1.8 s
uint64_t g_grenade_at = 0;
bool ThrowAt(X86Context& ctx, Foe& f, const float* feet) {
    const uint32_t pool = R32(0x2D1998);
    if (!pool) return false;
    // (simulator 2026-12-16: one blew up another enemy in cover 8 m from the player) none near where it lands
    for (const Foe& o : g_foes)
        if (o.ch != f.ch && Alive(o) && Dist(&G<float>(o.ch + kCharPos), feet) < 8.0f) return false;
    const float* at = &G<float>(f.ch + kCharPos);
    float from[3] = {at[0], at[1] + 1.6f, at[2]};
    const float dx = feet[0] - from[0], dy = feet[1] + 0.2f - from[1], dz = feet[2] - from[2];
    const float flat = std::hypot(dx, dz);
    if (flat < 1) return false;
    from[0] += dx / flat * 0.5f, from[2] += dz / flat * 0.5f;  // (out of its own body)
    const float t = std::clamp(flat / 12.0f, 0.9f, 1.8f), g = 9.81f;
    const float v[4] = {(dx - dx / flat * 0.5f) / t, (dy + 0.5f * g * t * t) / t, (dz - dz / flat * 0.5f) / t, 0};
    static uint32_t buf = 0;
    if (!buf) buf = mem::AllocSystem(0x80, 16);
    const float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, from[0], from[1], from[2], 1};
    std::memcpy(HostPtr(buf), m, sizeof m);
    std::memcpy(HostPtr(buf + 0x40), v, sizeof v);
    static constexpr hle::Map kMake = hle::Make({hle::edi, hle::stack, hle::stack, hle::stack, hle::stack});
    hle::Call(ctx, 0x1DD000, kMake, {pool, buf, buf + 0x40, 3, 0});
    static int told = 0;
    if (told++ < 30)
        LOGR("onslaught ai: %08X throws a grenade %.0f m (%.1f s, v %.1f %.1f %.1f)", f.ch, double(flat), double(t),
             double(v[0]), double(v[1]), double(v[2]));
    return true;
}

// the mover given its own place: it stands (the gun's readying, action 31, waits for that)
void StandStill(X86Context& ctx, Foe& f) {
    const uint32_t ctl = R32(f.ch + kCharControl);
    if (!ctl) return;
    static uint32_t buf = 0;
    if (!buf) buf = mem::AllocSystem(16, 16);
    const float* at = &G<float>(f.ch + kCharPos);
    const float v[4] = {at[0], at[1], at[2], 1.0f};
    std::memcpy(HostPtr(buf), v, 16);
    static constexpr hle::Map kMap = hle::Make({hle::ecx, hle::eax, hle::stack, hle::stack});
    hle::Call(ctx, kMoveTo, kMap, {ctl + kMover, buf, 0, 0});
}

// there: our run popped (its record's done byte, brain +0x20 + index * 0x94 + 8: 0x187290 pops a done top), the
// game's own fight goes on from there
void Arrive(Foe& f) {
    const uint32_t ctl = R32(f.ch + kCharControl);
    uint32_t i;
    if (ctl) g_hold.erase(ctl + kBrain);
    if (ctl && TopAction(ctl, i) == kActionRun) G<uint8_t>(ctl + kBrain + 0x20 + i * 0x94 + 8) = 1;
}

void Crouch(X86Context& ctx, Foe& f) {
    const uint32_t ctl = R32(f.ch + kCharControl);
    if (!ctl) return;
    static constexpr hle::Map kPush = hle::Make({hle::eax, hle::stack});
    hle::Call(ctx, 0x1874E0, kPush, {kActionCrouch, ctl + kBrain});
    f.crouch_at = NowMs();
}

// a spot near the enemy the player can't see it at crouched, from where it can still fight: 16 ways round it at 3-9 m,
// on a floor, 8-35 m from the player, not where another of ours is going. Half cover (seen standing, hidden
// crouched) best, then full; the nearer the better
bool FindCover(X86Context& ctx, const Foe& f, const float* eye, float* out, bool toward = false) {
    const float* at = &G<float>(f.ch + kCharPos);
    const float now_d = Dist(at, eye);
    float best = 1e9f;
    const float a0 = std::uniform_real_distribution<float>(0, 6.2832f)(g_rng);
    for (float r : {3.0f, 5.0f, 7.0f, 9.0f})
        for (int k = 0; k < 16; k++) {
            const float a = a0 + float(k) * 0.3927f;
            float c[3] = {at[0] + std::sin(a) * r, at[1], at[2] + std::cos(a) * r}, y;
            if (!FloorAt(ctx, c[0], c[1], c[2], y) || std::fabs(y - at[1]) > 2.5f) continue;
            c[1] = y;
            const float dp = Dist(c, eye);
            if (dp < 8.0f || dp > 35.0f) continue;
            if (toward && dp > now_d - 1.0f) continue;  // (after a burst: nearer the player)
            bool taken = false;
            for (const Foe& o : g_foes)
                taken |= &o != &f && o.order == Order::Cover && Dist(o.goal, c) < 2.0f;
            if (taken) continue;
            const float low[3] = {c[0], y + 0.8f, c[2]}, high[3] = {c[0], y + 1.65f, c[2]};
            if (ClearLine(ctx, low, eye)) continue;  // seen crouched: no cover
            // half cover wanted; nearer the player better (user 2026-12-10: more aggressive)
            const float score = r + (ClearLine(ctx, high, eye) ? 0.0f : 6.0f) + dp * 0.25f;
            if (score < best) best = score, std::memcpy(out, c, 12);
        }
    return best < 1e8f;
}

// a place at the player's side, 12 m off, a way round from where the enemy is, with a line to the player
bool FindFlank(X86Context& ctx, const Foe& f, const float* pl, const float* eye, float* out) {
    const float* at = &G<float>(f.ch + kCharPos);
    const float base = std::atan2(at[0] - pl[0], at[2] - pl[2]);
    const float side = (f.ch >> 4) & 1 ? 1.0f : -1.0f;  // (each its own way round)
    for (float turn : {1.4f, 1.1f, 1.8f, 0.8f})
        for (float r : {12.0f, 9.0f, 15.0f}) {
            const float a = base + side * turn;
            float c[3] = {pl[0] + std::sin(a) * r, pl[1], pl[2] + std::cos(a) * r}, y;
            if (!FloorAt(ctx, c[0], c[1], c[2], y) || std::fabs(y - pl[1]) > 3.0f) continue;
            c[1] = y;
            const float head[3] = {c[0], y + 1.6f, c[2]};
            if (!ClearLine(ctx, head, eye)) continue;
            std::memcpy(out, c, 12);
            return true;
        }
    return false;
}

// a point round a place, 4-12 m, on a floor (the search's next look)
bool AroundPoint(X86Context& ctx, const float* c, float* out) {
    for (int t = 0; t < 8; t++) {
        const float a = std::uniform_real_distribution<float>(0, 6.2832f)(g_rng);
        const float r = std::uniform_real_distribution<float>(4.0f, 12.0f)(g_rng);
        float p[3] = {c[0] + std::sin(a) * r, c[1], c[2] + std::cos(a) * r}, y;
        if (!FloorAt(ctx, p[0], p[1], p[2], y) || std::fabs(y - c[1]) > 3.0f) continue;
        p[1] = y;
        std::memcpy(out, p, 12);
        return true;
    }
    return false;
}

// the player reloading (its weapon's state: 4 a magazine, 8 its end, 5/6 shells) or hurt
bool PlayerWeak(uint32_t p) {
    const uint32_t wc = R32(p + 0x29C), ws = wc ? R32(wc + 0xD8) : 0;
    return ws == 4 || ws == 5 || ws == 6 || ws == 8 || G<float>(p + kCharHealth) < g_start_health * 0.35f;
}

// one enemy's turn (about every 0.8 s each)
// every player an enemy may shoot: this copy's (up) and each co-op partner's body on this copy (user 2026-12-16),
// their characters and eyes
int Targets(uint32_t* chars, float (*eyes)[3]) {
    int n = 0;
    if (const uint32_t p = Player(); p && R32(p + kCharState) == 0) {
        const float* f = &G<float>(p + kCharPos);
        chars[n] = p, eyes[n][0] = f[0], eyes[n][1] = f[1] + 1.6f, eyes[n][2] = f[2], n++;
    }
    for (int i = 0; i < coop::kMaxPlayers && coop::Networked(); i++) {
        coop::PartnerScope scope(i);
        const uint32_t body = coop::npcs::Body();
        float f[3];
        if (!body || R32(body + kCharState) != 0 || !coop::PartnerFeet(f)) continue;
        chars[n] = body, eyes[n][0] = f[0], eyes[n][1] = f[1] + 1.6f, eyes[n][2] = f[2], n++;
    }
    return n;
}

constexpr uint64_t kBurstMs = 5000, kBurstMoreMs = 3000, kReloadMs = 4000;

void Think(X86Context& ctx, Foe& f, uint64_t now) {
    // (on since 2026-12-10, user: the spawns hidden from every player need it to come and find them;
    // dev_onslaught_noai leaves the game's own AI alone)
    static const bool off = Dev2("dev_onslaught_noai");
    const uint32_t p = Player();
    if (off || !p || !R32(f.ch + kCharControl) || ai::Runs(f.ch)) return;
    const float* at = &G<float>(f.ch + kCharPos);
    const float* pl = &G<float>(p + kCharPos);
    const float eye[3] = {pl[0], pl[1] + 1.6f, pl[2]}, head[3] = {at[0], at[1] + 1.6f, at[2]};
    const float d = Dist(at, pl);
    // seen: the game's own perception has a target (controller +0x280, -1 none: its root action 34 fights then,
    // 0x19C0E0), or a clear line within 60 m; heard: the player firing within 35 m
    const uint32_t ctl = R32(f.ch + kCharControl);
    const bool engaged = R32(ctl + 0x280) != 0xFFFFFFFFu;
    // its gun readied (action 31, 0x19D470: weapon +0x04 with the character, only once the mover stands, +0x850 0 or
    // 8): no order of ours, the mover stopped (user 2026-12-16, headset: they came in and never fired, 31 on top for
    // 20 s at 4-18 m while our chase kept them moving; the simulator's player stood still and they fired)
    {
        uint32_t ti;
        if (TopAction(ctl, ti) == 31) {
            const uint32_t st = R32(ctl + 0x850);
            if (st != 0 && st != 8 && now - f.stand_at > 700) StandStill(ctx, f), f.stand_at = now;
            f.order = Order::None;
            return;
        }
    }
    // (user 2026-12-16: every enemy a player can see shoots) the nearest player with a clear line within 45 m
    {
        uint32_t chars[coop::kMaxPlayers + 1];
        float eyes[coop::kMaxPlayers + 1][3];
        const int n = Targets(chars, eyes);
        // (within 45 m: simulator 2026-12-16, open ground, in sight at 110-118 m they stood and never came; past it
        // they come on as unseen; was 150 m)
        float best = 45.0f;
        f.target = 0;
        for (int i = 0; i < n; i++) {
            const float di = Dist(head, eyes[i]);
            if (di < best && ClearLine(ctx, head, eyes[i])) best = di, f.target = chars[i], std::memcpy(f.target_eye, eyes[i], 12);
        }
        f.los = f.target != 0;
    }
    f.sees = engaged || f.los;
    const uint32_t wc = R32(p + 0x29C);
    const bool heard = d < 35.0f * audible::HearScale() && wc && R32(wc + 0xD8) == 1;
    if (f.sees || heard) {
        std::memcpy(g_known, pl, 12);
        g_known_at = now;
        if (f.sees) f.seen_at = now;
    }
    const float hp = G<float>(f.ch + kCharHealth);
    if (f.hp_was > 0 && hp < f.hp_was) f.hit_at = now;
    f.hp_was = hp;
    if (Dist(at, f.last_at) > 0.4f) f.moved_at = now, std::memcpy(f.last_at, at, 12);
    if (f.order != Order::None && !f.arrived && Dist(at, f.goal) < 1.5f) {
        f.arrived = true;
        Arrive(f);
        static int told = 0;
        if (told++ < 30) LOGR("onslaught ai: %08X arrived (%.0f m from the player)", f.ch, double(d));
    }
    // stuck on the way (unreachable or blocked) 6 s: dropped, chosen again
    if (f.order != Order::None && !f.arrived && now - f.moved_at > 6000 && now - f.order_at > 6000) {
        Arrive(f);
        f.order = Order::None;
    }
    // (our run on top keeps the game's fight from its turn: headset, they walked to 5 m and never fired. So the game
    // fights whenever its perception has the player: a search ends there, any run within 4 s; one the game ended
    // itself is over)
    {
        uint32_t i;
        const bool running = TopAction(ctl, i) == kActionRun;
        if (f.order != Order::None && !f.arrived && !running && now - f.order_at > 500) {
            static int told = 0;
            if (told++ < 40)
                LOGR("onslaught ai: %08X run ended by the game after %.1f s, %.1f m from its goal, mover state %u", f.ch,
                     double(now - f.order_at) / 1000.0, double(Dist(at, f.goal)), R32(ctl + 0x850));
            // (refused, state 2 blocked or 3 busy firing: left to the game's own fight 3 s, not ordered again each
            // turn)
            // (user 2026-12-16, headset: sent again at once they looked confused) left to the game's fight 3 s when
            // it can shoot; else sent again (stop, go, stop)
            if (engaged && f.los) f.rest_until = now + 3000;
            f.order = Order::None;
        }
        if (engaged && f.los && running && now >= f.cover_until && (f.order == Order::Search || now - f.order_at > 4000)) {
            Arrive(f);
            f.order = Order::None;
        }
    }
    float to[3];
    // (user 2026-12-16) in sight: a burst of 5-8 s, no run of ours over the game's fight (it fires only from under
    // none), the seen player forced as its perception's target (SeenTarget); then 4 s to cover nearer that player
    // (to reload), then again. The moves below only for the ones out of sight
    if (f.los && now >= f.cover_until) {
        if (!f.burst_at) {
            f.burst_at = now, f.burst_ms = kBurstMs + std::uniform_int_distribution<uint64_t>(0, kBurstMoreMs)(g_rng);
            // a grenade as a burst starts: 8-28 m, 35%, one an enemy each 15 s, one in all each 5 s
            const float dt = Dist(at, f.target_eye);
            if (dt > 8 && dt < 28 && now - f.grenade_at > 15000 && now - g_grenade_at > 5000 &&
                std::uniform_int_distribution<int>(0, 99)(g_rng) < 35) {
                const float feet[3] = {f.target_eye[0], f.target_eye[1] - 1.6f, f.target_eye[2]};
                if (ThrowAt(ctx, f, feet)) f.grenade_at = g_grenade_at = now;
            }
        }
        if (now - f.burst_at < f.burst_ms) {
            f.fire = true;
            {
                static int told = 0;
                static std::unordered_map<uint32_t, uint64_t> said;
                uint32_t ti;
                if (told < 120 && now - said[f.ch] > 1500) {
                    told++, said[f.ch] = now;
                    const uint32_t top = TopAction(ctl, ti);
                    LOGR("onslaught ai: %08X firing? top action %u, +0x280 %d, perception %08X, %.0f m, its health %.0f", f.ch,
                         top, int(R32(ctl + 0x280)), R32(ctl + 0x704), double(Dist(at, f.target_eye)), double(hp));
                }
            }
            if (f.order != Order::None) Arrive(f), f.order = Order::None;
            return;
        }
        f.fire = false, f.burst_at = 0, f.cover_until = now + kReloadMs;
        const float* te = f.target_eye;
        const float dt = Dist(at, te);
        if (FindCover(ctx, f, te, to, true)) MoveTo(ctx, f, to, Order::Cover);
        else if (dt > 12.0f) {
            const float k = 5.0f / dt;  // none nearer: 5 m in
            const float c[3] = {at[0] + (te[0] - at[0]) * k, at[1], at[2] + (te[2] - at[2]) * k};
            MoveTo(ctx, f, c, Order::Cover);
        } else Crouch(ctx, f);
        static int told = 0;
        if (told++ < 30) LOGR("onslaught ai: %08X burst over, to cover %.0f m from its target", f.ch, double(dt));
        return;
    }
    f.fire = false;
    if (!f.los) f.burst_at = 0;
    if (now < f.cover_until) {  // on its way to cover, or down behind it
        if (f.order == Order::Cover && f.arrived && now - f.crouch_at > 2000) Crouch(ctx, f);
        return;
    }
    if (now < f.rest_until) return;
    // the game's own fight has it (its perception, no clear line of ours) within 40 m: left to it (user 2026-12-16,
    // headset: our rushes over it were ended by the game within a second and sent again, back and forth)
    // (simulator 2026-12-16: left to it they stood 40 s at 27 m with no line, never firing) no line of ours: the game's
    // chosen one dropped (+0x280 -1: its fight stands it still) and on at the player below; forced back once in sight
    // (within 20 m the game's fight kept: simulator 2026-12-16, 12-14 m below a ledge, our line blocked, they never
    // shot while dropped)
    if (engaged && !f.los && d > 20.0f) W32(ctl + 0x280, 0xFFFFFFFFu);
    if (engaged && !f.los && d <= 20.0f) {
        if (f.order != Order::None) Arrive(f), f.order = Order::None;
        return;
    }
    // 1. the player weak: the rushers (and anyone within 15 m who sees it) close in
    if (PlayerWeak(p) && (f.role == Role::Rush || (f.sees && d < 25.0f)) && d > 4.0f) {
        if (f.order != Order::Rush || now - f.order_at > 1500) {
            const float k = 3.0f / d;
            const float c[3] = {pl[0] + (at[0] - pl[0]) * k, pl[1], pl[2] + (at[2] - pl[2]) * k};
            MoveTo(ctx, f, c, Order::Rush);
        }
        return;
    }
    // 2. not seen: straight at the nearest player, the goal kept fresh (user 2026-12-16: no stop, go, stop; was the
    // last known place, then round it)
    if (!f.los) {
        const float* goal = pl;
        {
            uint32_t chars[coop::kMaxPlayers + 1];
            float eyes[coop::kMaxPlayers + 1][3];
            const int n = Targets(chars, eyes);
            float best = 1e9f;
            for (int i = 0; i < n; i++)
                if (const float di = Dist(at, eyes[i]); di < best) best = di, goal = &G<float>(chars[i] + kCharPos);
        }
        // (simulator 2026-12-16: they stopped 14-19 m off, as near as their way went, with no line) stalled there 3 s:
        // round to another side of the player 6 s
        if (now < f.around_until && !f.arrived) return;
        if (f.order == Order::Search && now - f.order_at > 2000 && (f.arrived || now - f.moved_at > 3000) &&
            now >= f.around_until) {
            float to2[3];
            if (AroundPoint(ctx, goal, to2)) {
                MoveTo(ctx, f, to2, Order::Search);
                f.around_until = now + 6000;
                return;
            }
        }
        // (the next 12 m step given before the last one ends: no stop between them)
        if (f.order != Order::Search || f.arrived || now - f.order_at > 2500 || Dist(f.chase, goal) > 4.0f ||
            Dist(at, f.goal) < 5.0f) {
            MoveTo(ctx, f, goal, Order::Search);
            std::memcpy(f.chase, goal, 12);
        }
        return;
    }
    if (!f.sees) return;  // (just lost: the game's own fight a moment)
    // 3. seen: by role
    switch (f.role) {
    case Role::Flank:
        if ((f.order != Order::Flank || now - f.order_at > 6000) && FindFlank(ctx, f, pl, eye, to)) {
            MoveTo(ctx, f, to, Order::Flank);
            return;
        }
        if (f.order == Order::Flank) return;
        [[fallthrough]];
    case Role::Cover: {
        // a new spot: none yet, hit (moves to another), the spot seen crouched now, or a while there
        bool exposed = false;
        if (f.order == Order::Cover && f.arrived) {
            const float low[3] = {f.goal[0], f.goal[1] + 0.8f, f.goal[2]};
            exposed = ClearLine(ctx, low, eye);
        }
        const bool want = f.order != Order::Cover || exposed || (now - f.hit_at < 800 && now - f.order_at > 2500) ||
                          now - f.order_at > 8000;
        static uint64_t cover_at = 0;
        if (want && g_cover_this_tick == 0 && d < 45.0f && now - cover_at > 400) {
            g_cover_this_tick++;
            cover_at = now;
            if (FindCover(ctx, f, eye, to)) MoveTo(ctx, f, to, Order::Cover);
            else if (d > 18.0f) {
                const float k = (d - 12.0f) / d;  // none here: closer, to find some
                const float c[3] = {at[0] + (pl[0] - at[0]) * k, at[1], at[2] + (pl[2] - at[2]) * k};
                MoveTo(ctx, f, c, Order::Cover);
            }
        }
        // at its spot: down behind it now and then (the game's fight stands it up to shoot)
        if (f.order == Order::Cover && f.arrived && now - f.crouch_at > 4000) Crouch(ctx, f);
        break;
    }
    case Role::Rush:
        if (d > 8.0f && (f.order != Order::Rush || now - f.order_at > 2000)) {
            const float k = 6.0f / d;
            const float c[3] = {pl[0] + (at[0] - pl[0]) * k, pl[1], pl[2] + (at[2] - pl[2]) * k};
            MoveTo(ctx, f, c, Order::Rush);
        }
        break;
    }
}

// the level's allies (mission 1's two squad mates) taken out of onslaught (user 2026-12-09: they kill the enemies,
// not a fair fight); co-op partners' bodies kept. dev_onslaught_allies keeps them
void DropAllies(X86Context& ctx) {
    static const bool keep = Dev2("dev_onslaught_allies");
    const uint32_t p = Player(), pool = R32(kPool);
    if (keep || !p || !pool) return;
    const uint32_t mine = R32(p + kCharTeam);
    for (int i = 0; i < 32; i++) {
        const uint32_t ch = pool + 0xA0 + uint32_t(i) * 0x3C0;
        // (the shooting range: nobody else at all, the mission starts with two of the enemy's, who shot at the player)
        if (ch == p || R32(ch + kCharState) != 0 || !R32(ch + 0x394) || (R32(ch + kCharTeam) != mine && !range::Active()) ||
            coop::npcs::IsBody(ch))
            continue;
        // (headset 2026-12-10: a released ally stayed in the player's squad, the AI manager (*0x2D1988) +0x22900, its
        // members at +0x70..+0x7C (0x189560 reads each one's controller, skipping an empty slot); the next character
        // made in its place, an enemy or the partner's body, crashed the AI on it. Its slot emptied first)
        int slots = 0;
        if (const uint32_t ai = R32(0x2D1988))
            for (uint32_t squad : {0x22900u, 0x22BE0u})
                for (uint32_t o = 0x70; o <= 0x7C; o += 4)
                    if (R32(ai + squad + o) == ch) W32(ai + squad + o, 0), slots++;
        static constexpr hle::Map kReleaseMap = hle::Make({hle::stack, hle::stack});
        hle::Call(ctx, kRelease, kReleaseMap, {pool, ch});
        LOGR("onslaught: the level's own %08X (type %u) taken out (%d squad slots emptied)", ch, R32(ch + 0x394), slots);
    }
}

// ---- random spawn spots (user 2026-12-17: section 5 of mission 1 sent every enemy from the same 3 spawners, 105-217 m
// off, outside the 100 m wall, and none found a way in: "can you randomly spawn enemies?"). A spawner still makes
// each one (only it can), then it's moved at once to a random spot 30-70 m from the player, on its group's side:
// ground under it, open sky over it (no building's inside), inside the wall, out of every player's sight, and joined
// by open ground (a clear line at knee and chest height) to a place a player has walked, so its way to the player
// is the player's own. None of 40 tries: left at the spawner, brought in as before
// (user 2026-12-17) the wave's last enemy marked in the headset (vr_tags.cpp draws it as a red tag through walls):
// over its head, set each wave tick while it's the only one left; stale after 0.5 s
std::mutex g_last_lock;
float g_last_at[3] = {}, g_last_dist = 0;
uint64_t g_last_set = 0;
std::vector<std::array<float, 3>> g_trail;  // where the player has stood, every 4 m (and the start)
void Trail(const float* feet) {
    if (!g_trail.empty() && Dist(g_trail.back().data(), feet) < 4.0f) return;
    for (const auto& t : g_trail)
        if (Dist(t.data(), feet) < 3.0f) return;
    if (g_trail.size() >= 600) g_trail.erase(g_trail.begin());
    g_trail.push_back({feet[0], feet[1], feet[2]});
}
bool Outdoors(X86Context& ctx, const float* p);
bool RandomSpot(X86Context& ctx, const float* pl, float* out) {
    float aim = -10;  // the group's side (radians), none: all round
    if (!g_groups.empty()) {
        const auto& g = g_groups[(g_group_next + g_groups.size() - 1) % g_groups.size()];
        aim = std::atan2(g[0] - pl[0], g[2] - pl[2]);
    }
    // (user 2026-12-22) on the level's own walking graph, joined to where the player is: one put where the graph has no
    // point in sight had no way out, and stood there for good
    if (ai::SpotOnGraph(pl, 30, 70, aim, [](X86Context& c, const float* p) {
            return !(g_anywhere && g_center_set && Flat(p, g_center) > g_radius - 5.0f) && Outdoors(c, p) && !SeenByAny(c, p);
        }, ctx, out)) return true;
    std::uniform_real_distribution<float> u(0, 1);
    for (int t = 0; t < 40; t++) {
        const float a = aim > -9 && t < 28 ? aim + (u(g_rng) - 0.5f) * 1.4f : u(g_rng) * 6.2832f;  // (+-40 degrees)
        const float r = 30.0f + 40.0f * u(g_rng);
        float c[3] = {pl[0] + std::sin(a) * r, pl[1], pl[2] + std::cos(a) * r};
        if (g_anywhere && g_center_set && Flat(c, g_center) > g_radius - 5.0f) continue;
        bool ground = false;
        for (float up : {8.0f, 3.0f, -2.0f})
            if (FloorAt(ctx, c[0], pl[1] + up, c[2], c[1])) { ground = true; break; }
        if (!ground || !Outdoors(ctx, c) || SeenByAny(ctx, c)) continue;
        bool joined = false;
        for (const auto& w : g_trail) {
            if (Dist(w.data(), c) > 30.0f) continue;
            const float k0[3] = {c[0], c[1] + 0.6f, c[2]}, k1[3] = {w[0], w[1] + 0.6f, w[2]};
            const float h0[3] = {c[0], c[1] + 1.4f, c[2]}, h1[3] = {w[0], w[1] + 1.4f, w[2]};
            if (ClearLine(ctx, k0, k1) && ClearLine(ctx, h0, h1)) { joined = true; break; }
        }
        if (!joined) continue;
        std::memcpy(out, c, 12);
        return true;
    }
    return false;
}
void PlaceAt(X86Context& ctx, uint32_t ch, const float* at, const float* pl) {
    static uint32_t buf = 0;
    if (!buf) buf = mem::AllocSystem(16, 16);
    float to[4] = {at[0], at[1], at[2], std::atan2(pl[0] - at[0], pl[2] - at[2]) * 57.2957795f};
    ClearOfOthers(ctx, ch, to);
    std::memcpy(HostPtr(buf), to, 16);
    static constexpr hle::Map kTp = hle::Make({hle::esi, hle::ebx});
    hle::Call(ctx, 0x1CCCA0, kTp, {ch, buf});
}

// the spawner's one call with the kind's class and gun in place of its own (put back after): 0x1B2BC0 goes by the
// descriptor's kind, all else in it is every class's (0x1B2640)
int g_shadow_wave = 0;  // the wave the last shadow came in
void ShadowHere() {
    Hint("YOUR SHADOW IS HERE: IT FIGHTS LIKE YOU");
    Hint(ai::Style());
    game::TestEvent("onslaught_shadow");
}
// its tag: as it comes, then while it and the player see each other (g_last_lock)
float g_shadow_at[3] = {}, g_shadow_dist = 0;
uint64_t g_shadow_set = 0;
void MarkShadow(uint64_t now, const float* feet) {
    if (ai::ShadowTook()) Hint("YOUR SHADOW TOOK THAT ONE. IT COMES BACK STRONGER");
    for (const Foe& f : g_foes) {
        if (f.kind != ai::kShadowKind || !Alive(f) || (now - f.born > 7000 && !ai::Target(f.ch))) continue;
        const float* e = &G<float>(f.ch + kCharPos);
        std::lock_guard lock(g_last_lock);
        g_shadow_at[0] = e[0], g_shadow_at[1] = e[1] + 2.1f, g_shadow_at[2] = e[2], g_shadow_dist = Dist(e, feet), g_shadow_set = now;
    }
}
uint64_t g_spawn_gun = 0;  // the one being made's, for 0x1DA4F0 (vr_attachprobe.cpp)
bool MakeAs(X86Context& ctx, uint32_t s, int kind, bool& armed, int step = 0) {
    armed = false;
    const Kind* kd = kind >= 0 && kind < kKindCount ? &kKinds[kind] : nullptr;
    const uint32_t old_lo = R32(s + kSpawnerGun), old_hi = R32(s + kSpawnerGun + 4), desc = R32(s + kSpawnerDesc);
    const uint32_t old_cls = desc ? R32(desc) : 0;
    const char* gun = step > 0 && step < kGunCount ? kGuns[step].code : kd ? kd->gun : nullptr;
    if (gun && weapons::EnsureGunModel(ctx, gun)) {
        uint64_t key = GunKey(gun);
        W32(s + kSpawnerGun, uint32_t(key)), W32(s + kSpawnerGun + 4, uint32_t(key >> 32));
        armed = true;
    }
    const bool cls = kd && kd->cls && desc && old_cls >= 3 && old_cls <= 9 && coop::npcs::ClassReady(kd->cls);
    if (cls) W32(desc, kd->cls);
    static constexpr hle::Map kSpawnMap = hle::Make({hle::esi});
    g_spawn_gun = armed ? GunKey(gun) : 0;
    const bool made = (hle::Call(ctx, kSpawn, kSpawnMap, {s}) & 0xFF) != 0;
    g_spawn_gun = 0;
    if (cls) W32(desc, old_cls);
    W32(s + kSpawnerGun, old_lo), W32(s + kSpawnerGun + 4, old_hi);
    return made;
}

// one enemy made: a random spawner's, of a kind for this wave
bool SpawnOne(X86Context& ctx, int wave) {
    uint32_t p = Player();
    if (!p) return false;
    const float* feet = &G<float>(p + kCharPos);
    const bool shadow = g_dev_kind < 0 && wave % 5 == 0 && g_shadow_wave != wave && g_made >= g_total / 3 && ai::On();
    int kind = g_dev_kind >= 0 && g_dev_kind < kKindCount ? g_dev_kind : shadow ? ai::kShadowKind : PickKind(wave);
    const Kind& kd = kKinds[kind];
    uint32_t s = PickSpawner(ctx, feet, kd.far);
    if (!s && g_anywhere) s = PickSpawner(ctx, feet, kd.far, true);
    if (!s) {
        static uint64_t told = 0;
        if (NowMs() - told > 5000) told = NowMs(), LOGR("onslaught: no spawner free (%zu enemy spawners)", EnemySpawners().size());
        return false;
    }
    uint64_t name = Name(s + kSpawnerName);
    bool armed = false;
    const int step = g_dev_gun ? g_dev_gun : kind == ai::kShadowKind ? ShadowGun(ctx) : kind == 0 || ((kind == 5 || kind == 7) && wave >= 10) ? PickGun(ctx, wave) : 0;  // (the commandos and elites their own till then)
    bool made = MakeAs(ctx, s, kind, armed, step);
    uint32_t ch = R32(s + kSpawnerChar);
    if (!made || !ch || R32(ch + kCharState) != 0 || Name(ch + kCharName) != name) {
        g_refused.insert(name);
        LOGR("onslaught: spawner %016llX made nothing, left out", (unsigned long long)name);
        return false;
    }
    if (SeenByAny(ctx, &G<float>(ch + kCharPos))) {
        // (came out somewhere else than its record said, in a player's sight: taken back the same tick, never drawn)
        static constexpr hle::Map kReleaseMap = hle::Make({hle::stack, hle::stack});
        hle::Call(ctx, kRelease, kReleaseMap, {R32(kPool), ch});
        static int told = 0;
        if (told++ < 10) LOGR("onslaught: spawner %016llX made one in a player's sight: taken back", (unsigned long long)name);
        return false;
    }
    if (R32(ch + kCharTeam) == 0) {  // an ally's: not ours to fight
        static constexpr hle::Map kReleaseMap = hle::Make({hle::stack, hle::stack});
        hle::Call(ctx, kRelease, kReleaseMap, {R32(kPool), ch});
        g_refused.insert(name);
        LOGR("onslaught: spawner %016llX made an ally, left out", (unsigned long long)name);
        return false;
    }
    float tough = kd.health * (kind == ai::kShadowKind ? 1 + 0.25f * float(std::min(4, ai::ShadowLives())) : 1.0f) * std::min(2.0f, 1.0f + 0.05f * float(wave - 1));
    G<float>(ch + kCharHealth) *= tough;
    const float* at = &G<float>(ch + kCharPos);
    g_spawner_at[name] = {at[0], at[1], at[2]};
    Foe f;
    f.ch = ch, f.spawner = s, f.name = name, f.kind = kind, f.gun = step;
    f.born = f.near_at = f.alerted = f.moved_at = NowMs();
    {
        // (roles in turn: rush, flank, cover, rush; user 2026-12-10: more aggressive, was cover, flank, cover, rush)
        static int n = 0;
        static constexpr Role kRoles[] = {Role::Rush, Role::Flank, Role::Cover, Role::Rush};
        f.role = kRoles[n++ % 4];
    }
    g_foes.push_back(f);
    // (StartBrain left out: it filled the brain as the level's own enemies' are, 4 deep, and they still idled)
    if (std::filesystem::exists(app::ExeDir() / "dev_onslaught_brain")) StartBrain(ctx, ch);
    // (Fight left out: 0x29 is the dead's class: TakeDamage sets it at a death; a level's REG is 36, 37)
    if (std::filesystem::exists(app::ExeDir() / "dev_onslaught_fight")) Fight(ctx, ch);
    float spot[3];
    bool placed = false;
    if (RandomSpot(ctx, feet, spot)) {
        placed = true;
        PlaceAt(ctx, ch, spot, feet);
        static int told = 0;
        if (told++ < 20) LOGR("onslaught: placed at random %.0f m from the player (%zu trail places)", double(Dist(spot, feet)), g_trail.size());
    } else {
        static int told = 0;
        if (told++ < 10) LOGR("onslaught: no random spot, from its spawner (%zu trail places)", g_trail.size());
        BringIn(ctx, ch);
    }
    // (user 2026-12-22: the alert brought the one just placed in to the nearest spawner in sight: five at one spot)
    if (ai::Takes(kind)) ai::Add(ch, name, kind, kGuns[step].power, step);
    if (kind == ai::kShadowKind) g_shadow_wave = wave, ShadowHere();
    Alert(ctx, ch, placed);
    LOGR("onslaught: wave %d #%d a %s%s, %s (class %u, health %.0f) from %016llX at %.1f %.1f %.1f, %.0f m away", wave,
         g_made + 1, kd.label, (kd.gun || step) && !armed ? " (its gun unloaded: the spawner's own)" : "", step ? kGuns[step].code : kd.gun ? kd.gun : "its own",
         R32(ch + 0x394) - 0x21, double(G<float>(ch + kCharHealth)), (unsigned long long)name, double(at[0]),
         double(at[1]), double(at[2]), double(Dist(at, feet)));
    return true;
}

int WaveTotal(int wave) { return std::min(kWaveMax, 4 + 2 * (wave - 1)); }
int WaveAlive(int wave) { return std::min(kMaxAlive, 2 + wave); }

void PickGroups();
void StartWave(int wave) {
    g_wave = wave;
    g_total = WaveTotal(wave);
    PickGroups();
    g_made = g_killed = 0;
    g_left = g_total;
    g_foes.clear();
    SetPhase(Phase::Spawning);
    Hint("WAVE " + std::to_string(wave) + ": " + std::to_string(g_total) + " ENEMIES");
    LOGR("onslaught: wave %d, %d enemies, %d at once", wave, g_total, WaveAlive(wave));
    game::TestEvent("onslaught_wave");
}

// the shop (user 2026-12-10, was a free prize): four guns not in hand, a health pack, grenades, an extra life and
// DONE; each bought with the cash, as many as it pays for, until DONE or the time's up
void OfferPrize() {
    std::vector<std::string> guns;
    std::string held = weapons::HeldCode();
    for (const char* g : kPrizeGuns)
        if (held != g) guns.push_back(g);
    std::shuffle(guns.begin(), guns.end(), g_rng);
    {
        std::lock_guard lock(g_prize_lock);
        g_choices = {"GUN:" + guns[0], "GUN:" + guns[1], "GUN:" + guns[2], "GUN:" + guns[3],
                     "HEALTH",         "GRENADES",       "LIFE",           "DONE"};
    }
    g_picked = -1;
    g_prize_up = true;
    SetPhase(Phase::Prize);
    Hint("WAVE " + std::to_string(g_wave.load()) + " CLEARED: THE SHOP IS ON YOUR LEFT WRIST");
    LOGR("onslaught: shop open: %s, %s, %s, %s, health pack, grenades, a life; cash %d", guns[0].c_str(),
         guns[1].c_str(), guns[2].c_str(), guns[3].c_str(), g_cash.load());
}

// a choice's price, and whether it can be bought now (its reason if not)
int Price(const std::string& c) {
    return c.rfind("GUN:", 0) == 0 ? GunPrice(c.substr(4)) : c == "HEALTH" ? kHealthPrice : c == "GRENADES" ? kGrenadesPrice
           : c == "LIFE" ? kLifePrice : 0;
}
const char* CantBuy(const std::string& c) {
    if (c == "DONE") return nullptr;
    if (c.rfind("BOUGHT:", 0) == 0) return "BOUGHT";
    uint32_t p = Player();
    if (p && c == "HEALTH" && G<uint8_t>(p + kPlayerMedkits) >= kMedkitMax) return "FULL";
    if (p && c == "GRENADES" && G<uint16_t>(p + kCharGrenades) >= kGrenadesMax) return "FULL";
    if (c == "LIFE" && g_lives >= kLivesMax) return "FULL";
    if (g_cash < Price(c)) return "NOT ENOUGH";
    return nullptr;
}

// one choice taken: true when the shop closes
bool TakePrize(X86Context& ctx, int pick) {
    std::string c;
    {
        std::lock_guard lock(g_prize_lock);
        if (pick >= 0 && pick < int(g_choices.size())) c = g_choices[size_t(pick)];
    }
    uint32_t p = Player();
    if (c.empty() || c == "DONE" || !p) {
        g_prize_up = false;
        LOGR("onslaught: shop closed, cash %d", g_cash.load());
        return true;
    }
    if (const char* why = CantBuy(c)) {
        LOGR("onslaught: shop: %s not bought (%s, cash %d)", c.c_str(), why, g_cash.load());
        return false;
    }
    const int price = Price(c);
    if (c.rfind("GUN:", 0) == 0) {
        std::string code = c.substr(4);
        bool ok = weapons::GiveCode(ctx, code);
        if (!ok) {
            LOGR("onslaught: shop: %s not in the table", code.c_str());
            return false;
        }
        Hint(std::string("BOUGHT: ") + GunName(code));
        std::lock_guard lock(g_prize_lock);
        g_choices[size_t(pick)] = "BOUGHT:" + code;
    } else if (c == "GRENADES") {
        G<uint16_t>(p + kCharGrenades) = uint16_t(std::min(kGrenadesMax, G<uint16_t>(p + kCharGrenades) + 2));
        Hint("BOUGHT: 2 GRENADES");
    } else if (c == "LIFE") {
        g_lives = std::min(kLivesMax, g_lives + 1);
        Hint("BOUGHT: AN EXTRA LIFE (" + std::to_string(g_lives.load()) + " LIVES)");
    } else {
        G<uint8_t>(p + kPlayerMedkits) = uint8_t(std::min(kMedkitMax, G<uint8_t>(p + kPlayerMedkits) + 1));
        Hint("BOUGHT: A HEALTH PACK");
    }
    g_cash -= price;
    LOGR("onslaught: shop: %s bought for %d, cash %d (medkits %u, grenades %u)", c.c_str(), price, g_cash.load(),
         G<uint8_t>(p + kPlayerMedkits), G<uint16_t>(p + kCharGrenades));
    game::TestEvent("onslaught_prize");
    return false;
}

// a foe's death scored: its kind's points, more for a head shot or a melee kill; nothing if no player did it
void Award(const Foe& f) {
    Death d{true, false, false};
    if (auto it = g_deaths.find(f.ch); it != g_deaths.end()) d = it->second, g_deaths.erase(it);
    else LOGR("onslaught: a %s's death not seen: counted as the players'", kKinds[f.kind].label);
    if (!d.ours) {
        LOGR("onslaught: a %s died, no player's kill: no score", kKinds[f.kind].label);
        return;
    }
    const int base = kKinds[f.kind].points;
    const int pts = d.melee ? base * kMeleePct / 100 : d.head ? base * kHeadshotPct / 100 : base;
    g_score += pts, g_cash += pts, g_kills++;
    if (d.head) g_headshots++;
    if (d.melee) g_melees++;
    {
        std::lock_guard lock(g_prize_lock);
        g_award = "+" + std::to_string(pts) + (d.melee ? " MELEE" : d.head ? " HEADSHOT" : "");
        g_award_at = NowMs();
    }
    LOGR("onslaught: score +%d (a %s, %s): score %d, cash %d, kills %d", pts, kKinds[f.kind].label,
         d.melee ? "melee" : d.head ? "head shot" : "plain", g_score.load(), g_cash.load(), g_kills.load());
    game::TestEvent(d.melee ? "onslaught_melee_kill" : d.head ? "onslaught_headshot" : "onslaught_kill");
}

// a difficulty won: the next one's onslaught unlocked (kept in the options)
void Unlock(int difficulty) {
    std::lock_guard<std::recursive_mutex> ui(app::UiLock());
    const uint32_t was = game::Opt().onslaught_won;
    game::Opt().onslaught_won |= 1u << difficulty;
    if (game::Opt().onslaught_won != was) app::Save();
    LOGR("onslaught: difficulty %d won, unlocks now %X", difficulty, game::Opt().onslaught_won);
}

// the team's score and kills (a joining copy in co-op takes the host's: Tick)
int Score() { return g_score.load(); }
int Kills() { return g_kills.load(); }

void WaveBonus(int wave) {
    const int pts = kWaveBonus * wave;
    g_score += pts, g_cash += pts;
    {
        std::lock_guard lock(g_prize_lock);
        g_award = "+" + std::to_string(pts) + " WAVE";
        g_award_at = NowMs();
    }
    LOGR("onslaught: score +%d (wave %d cleared): score %d, cash %d", pts, wave, g_score.load(), g_cash.load());
}

// the player back up at the level's start
void Respawn(X86Context& ctx) {
    if (!coop::life::Revive(ctx, "onslaught: a life left")) return;
    uint32_t world = R32(kWorld), p = Player();
    if (!world || !p) return;
    float* feet = &G<float>(p + kCharPos);
    float* last = &G<float>(world + kWorldLastPos);
    for (int i = 0; i < 3; i++) feet[i] = g_start[i], last[i] = g_start[i];
    G<float>(world + kWorldController + kControllerYaw) = g_start_yaw;
    G<float>(p + kCharHealth) = g_start_health;  // (the start's: 1200 on the headset, not 100)
    g_down = false;
    Hint("BACK IN: " + std::to_string(g_lives.load()) + (g_lives == 1 ? " LIFE LEFT" : " LIVES LEFT"));
    game::TestEvent("onslaught_respawn");
}

bool PlayerDown() {
    uint32_t p = Player();
    uint32_t st = p ? R32(p + kCharState) : 0;
    return InPlay() && (st == 2 || st == 3);
}

// --- anywhere: the arena
std::vector<std::array<float, 3>> SpawnerPlaces() {
    std::vector<std::array<float, 3>> out;
    for (uint32_t s : EnemySpawners()) {
        uint32_t place = R32(s + 0x20);
        if (!place) continue;
        const float* at = &G<float>(place + 0x10);
        if (std::isfinite(at[0]) && std::isfinite(at[1]) && std::isfinite(at[2]) && std::fabs(at[0]) < 1e5f &&
            std::fabs(at[2]) < 1e5f)
            out.push_back({at[0], at[1], at[2]});
    }
    return out;
}

void PickGroups() {
    g_groups.clear(), g_group_next = 0;
    const uint32_t p = Player();
    if (!p) return;
    const float* c = g_anywhere && g_center_set ? g_center : &G<float>(p + kCharPos);
    std::vector<std::array<float, 3>> ok;
    for (auto& q : SpawnerPlaces()) {
        const float d = Flat(q.data(), c);
        if (g_anywhere && g_center_set ? (d > g_radius && d < g_radius + 80) : (d > 25 && d < 110)) ok.push_back(q);
    }
    if (ok.empty()) return;
    auto angle = [&](const std::array<float, 3>& q) { return std::atan2(q[0] - c[0], q[2] - c[2]); };
    const size_t want = g_total >= 6 ? 3 : 2;
    g_groups.push_back(ok[std::uniform_int_distribution<size_t>(0, ok.size() - 1)(g_rng)]);
    while (g_groups.size() < want) {
        float best = 0;
        size_t pick = ok.size();
        for (size_t i = 0; i < ok.size(); i++) {
            float sep = 10;
            for (auto& g : g_groups) {
                float a = std::fabs(angle(ok[i]) - angle(g));
                sep = std::min(sep, std::min(a, 6.2832f - a));
            }
            if (sep > best) best = sep, pick = i;
        }
        if (pick == ok.size() || best < 1.05f) break;  // (60 degrees)
        g_groups.push_back(ok[pick]);
    }
    std::string s;
    for (auto& g : g_groups) s += " " + std::to_string(int(std::lround(angle(g) * 57.3f))) + "deg";
    LOGR("onslaught: wave %d's groups:%s (of %zu places)", g_wave.load(), s.c_str(), ok.size());
}

// the wall's radius: 100 m always (user 2026-12-16: the level's own edges stop it where it can't reach 100 m; was the
// 40th percentile of the spawners' distances, 25-100 m, too small)
float ArenaRadius(const float*, const std::vector<std::array<float, 3>>&) { return 100.0f; }

void TeleportTo(const float* at) {
    uint32_t world = R32(kWorld), p = Player();
    if (!world || !p) return;
    float* feet = &G<float>(p + kCharPos);
    float* last = &G<float>(world + kWorldLastPos);
    for (int i = 0; i < 3; i++) feet[i] = last[i] = at[i];
}

void SetArena(const float* c, const std::vector<std::array<float, 3>>& places, const char* how) {
    std::memcpy(g_center, c, 12);
    g_radius = ArenaRadius(c, places);
    g_center_set = true;
    g_look_pending = true;
    std::memcpy(g_start, c, 12);  // (lives come back here)
    TeleportTo(c);
    LOGR("onslaught: anywhere on level %d at %.1f %.1f %.1f, the wall %.0f m (%s; %zu enemy spawners)", Level(),
         double(c[0]), double(c[1]), double(c[2]), double(g_radius), how, places.size());
    game::TestEvent("onslaught_anywhere");
}

// the host's (or offline) pick: a spawner's place with the most others within 100 m, at random among the top half
// open sky over a place: no roof within 30 m up (user 2026-12-16: put in a building whose doors only the script
// opens, no way out)
bool Outdoors(X86Context& ctx, const float* p) {
    const float a[3] = {p[0], p[1] + 1.7f, p[2]}, b[3] = {p[0], p[1] + 30.0f, p[2]};
    return ClearLine(ctx, a, b);
}

}  // namespace
void ShutSection(int level, int s);
int Section();
namespace {
void PickArena(X86Context& ctx) {
    {
        // the current unit's slot: its list of spawners
        g_unit_list = -1;
        const uint32_t world = R32(kWorld), current = world ? R32(world + 0x5AF0) : 0;
        int list = -1;
        for (uint32_t k = 0; world && k < 2; k++)
            if (R32(world + 0x49D0 + k * 0x880 + 0x08) == current) list = int(k);
        g_unit_list = list;
        const uint32_t mgr = R32(kLogic);
        LOGR("onslaught: anywhere: unit %u in slot %d; spawner lists %u and %u long", current, list,
             mgr ? G<uint16_t>(mgr + 0x18) : 0, mgr ? G<uint16_t>(mgr + 0x1A) : 0);
    }
    auto places = SpawnerPlaces();
    {
        std::vector<std::array<float, 3>> out;
        for (auto& q : places) if (Outdoors(ctx, q.data())) out.push_back(q);
        LOGR("onslaught: anywhere: %zu of %zu spawner places under open sky", out.size(), places.size());
        if (!out.empty()) places.swap(out);
        // (user 2026-12-17: level 5's section 6 put the player in three basement rooms with no way out: none of its
        // places under open sky) a section with none is left out of the picker from now on
        else if (!places.empty()) ShutSection(Level(), Section());
    }
    if (places.empty()) {
        LOGR("onslaught: anywhere: no spawner places, the level's start kept");
        return;
    }
    std::vector<std::pair<int, size_t>> by;
    for (size_t i = 0; i < places.size(); i++) {
        int n = 0;
        for (auto& q : places) n += Flat(places[i].data(), q.data()) < 100.0f;
        by.push_back({n, i});
    }
    std::sort(by.begin(), by.end(), [](auto& a, auto& b) { return a.first > b.first; });
    const size_t top = std::max<size_t>(1, by.size() / 2);
    const size_t pick = by[std::uniform_int_distribution<size_t>(0, top - 1)(g_rng)].second;
    SetArena(places[pick].data(), places, "picked");
}

// every tick: a joining copy finds the host's place (the spawner place nearest the host once its waves run); the wall
void ArenaTick(uint64_t now) {
    if (!g_center_set) {
        int wave = 0, left = 0;
        bool over = false;
        float f[3];
        if (RunsWaves() || !coop::OnslaughtHost(wave, left, over) || wave < 1) return;
        {
            coop::PartnerScope scope(0);  // (the host is player 0)
            if (!coop::PartnerFeet(f)) return;
        }
        auto places = SpawnerPlaces();
        if (places.empty()) return;
        size_t best = 0;
        for (size_t i = 1; i < places.size(); i++)
            if (Flat(places[i].data(), f) < Flat(places[best].data(), f)) best = i;
        SetArena(places[best].data(), places, "the host's");
        return;
    }
    uint32_t world = R32(kWorld), p = Player();
    if (!world || !p || PlayerDown()) return;
    float* feet = &G<float>(p + kCharPos);
    const float d = Flat(feet, g_center);
    if (d <= g_radius) return;
    // past the wall: held at it
    const float k = g_radius / d;
    float* last = &G<float>(world + kWorldLastPos);
    feet[0] = last[0] = g_center[0] + (feet[0] - g_center[0]) * k;
    feet[2] = last[2] = g_center[2] + (feet[2] - g_center[2]) * k;
    if (now - g_wall_hint > 6000) {
        g_wall_hint = now;
        Hint("THE FIGHT IS HERE: TURN BACK");
        game::TestEvent("onslaught_wall");
    }
}

// the first frame of play: where the mission starts
// the player to the firing line, the rack and the targets out
void OpenRange(X86Context& ctx) {
    float feet[3], yaw;
    if (range::Feet(feet, yaw)) {
        std::memcpy(g_start, feet, 12), std::memcpy(g_center, feet, 12);
        g_look_pending = true;
        TeleportTo(feet);
        G<float>(R32(kWorld) + kWorldController + kControllerYaw) = yaw;
        if (xr::Stereo()) game::VrFace(yaw);
    }
    range::Begin(ctx, g_start, G<float>(R32(kWorld) + kWorldController + kControllerYaw));
}

void Start(X86Context& ctx) {
    uint32_t world = R32(kWorld), p = Player();
    std::memcpy(g_start, &G<float>(p + kCharPos), 12);
    g_start_yaw = G<float>(world + kWorldController + kControllerYaw);
    g_start_health = std::max(1.0f, G<float>(p + kCharHealth));
    g_play_at = NowMs();
    g_started = true;
    g_lives = kLives;
    g_difficulty = std::clamp(int(R32(R32(kGame) + kGameDifficulty)), 0, 3);
    g_waves = kWavesBy[g_difficulty];
    g_over = false, g_won = false, g_finishing = false;
    g_score = 0, g_cash = 0, g_kills = 0, g_headshots = 0, g_melees = 0;
    g_deaths.clear();
    g_wave = 0;
    g_left = 0;
    SetPhase(Phase::Waiting);
    Hint(g_waves ? "ONSLAUGHT  -  SURVIVE " + std::to_string(g_waves) + " WAVES" : std::string("ONSLAUGHT  -  SURVIVE"));
    LOGR("onslaught: difficulty %d, %d waves to win (0: until death)", g_difficulty, g_waves);
    LOGR("onslaught: on, mission 1 at %.1f %.1f %.1f facing %.0f; %zu enemy spawners; %s", double(g_start[0]),
         double(g_start[1]), double(g_start[2]), double(g_start_yaw), EnemySpawners().size(),
         RunsWaves() ? "this copy runs the waves" : "the host runs the waves");
    game::TestEvent("onslaught_start");
    // (user 2026-12-16: the border crossing's "day" was a lighter night: its sky stays night) night levels: night
    if (NightLevel(Level()) && RunsWaves()) g_look = 0, g_look_now = 0;
    if (Range()) {
        g_look = 2, g_look_now = 2;  // (the afternoon: light to shoot by)
        g_hints.clear();
        g_anywhere = false, g_unit_target = 0;
        const uint32_t unit = world ? R32(world + 0x5AF0) : 0;
        if (range::Section() > 1 && unit) g_unit_target = unit + uint32_t(range::Section() - 1), g_unit_since = NowMs();
        else OpenRange(ctx);
        return;
    }
    coop::npcs::EnsureEnemies(ctx);  // (now, not in the middle of a wave: a few MB read)
    // (the riflemen's: missions 3, 4, 7 and 8 have no AK of their own. One place is kept for what the level loads later:
    // 4 and 7 do, and with none kept all 11 were taken)
    weapons::KeepSlots(1);
    if (!weapons::EnsureGunModel(ctx, "AK1")) LOGR("onslaught: no room for the AK's model");
    weapons::KeepSlots(3);
    if (!weapons::EnsureGunModel(ctx, "P90")) LOGR("onslaught: no room for the P90's model");
    weapons::KeepSlots(2);
    LOGR("onslaught: the time of day %s (%s)", kLookName[g_look_now.load()], kLookTime[g_look_now.load()]);
    g_anywhere = Level() != 0, g_center_set = false, g_unit_list = -1;
    g_unit_target = 0;
    if (g_anywhere && RunsWaves()) {
        // (user 2026-12-16: anywhere in the level, sections 1-3 in the menu) section n: n - 1 units on from the start
        const uint32_t unit = world ? R32(world + 0x5AF0) : 0;
        if (const uint32_t info = world ? R32(world + 0x5AF4) : 0) LearnUnits(Level(), G<uint8_t>(info + 0x11));
        if (Section() > 1 && unit) {
            g_unit_target = unit + uint32_t(Section() - 1), g_unit_since = NowMs();
            LOGR("onslaught: section %d: from unit %u on to %u", Section(), unit, g_unit_target);
        } else PickArena(ctx);
    }
}

// dev_onslaught_prize_<n>: the prize card's choice n (0-3) made 3 s after it's up, for tests without hands
int DevPrize() {
    static const int pick = [] {
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator(app::ExeDir(), ec)) {
            std::string n = e.path().filename().string();
            if (n.rfind("dev_onslaught_prize_", 0) == 0 && n.size() > 20) return std::atoi(n.c_str() + 20);
        }
        return -1;
    }();
    return pick;
}

// the shop's tick while it's up, every copy's: the choice made on the wrist, its end
void ShopTick(X86Context& ctx, uint64_t now) {
    if (!g_prize_up) return;
    int pick = g_picked.exchange(-1);
    // dev_onslaught_prize_<n>: choice n bought 3 s in, the shop closed 3 s after
    static int dev_step = 0;
    static uint64_t dev_phase = 0;
    if (dev_phase != g_phase_at) dev_phase = g_phase_at, dev_step = 0;
    if (pick < 0 && DevPrize() >= 0 && dev_step == 0 && now - g_phase_at > 3000) pick = DevPrize(), dev_step = 1;
    else if (pick < 0 && DevPrize() >= 0 && dev_step == 1 && now - g_phase_at > 6000) pick = 7, dev_step = 2;
    if (pick < 0 && (now - g_phase_at > kPrizeTimeoutMs || !xr::Stereo() && now - g_phase_at > 20000)) pick = 7;
    if (pick >= 0) TakePrize(ctx, pick);
}

// our orders to one taken back: run by another copy now, or its last
void Forget(Foe& f) {
    ai::Drop(f.ch);
    if (const uint32_t ctl = R32(f.ch + kCharControl); ctl && g_hold.erase(ctl + kBrain)) DropRun(ctl + kBrain);
    f.order = Order::None, f.fire = f.los = f.sees = f.arrived = false;
    f.burst_at = f.cover_until = f.rest_until = f.around_until = 0, f.target = 0;
}

// a joining copy: the host's enemies this copy runs, given onslaught's orders here as the host's tick gives its own
void OwnTick(X86Context& ctx, uint64_t now) {
    uint32_t chars[32];
    int kinds[32];
    const int n = coop::npcs::MineNow(chars, kinds, 32);
    ai::Tick(ctx);
    g_cover_this_tick = 0;
    for (auto it = g_foes.begin(); it != g_foes.end();) {
        const bool kept = Alive(*it) && std::find(chars, chars + n, it->ch) != chars + n;
        if (kept) { ++it; continue; }
        Forget(*it);
        it = g_foes.erase(it);
    }
    for (int i = 0; i < n; i++) {
        if (std::any_of(g_foes.begin(), g_foes.end(), [&](const Foe& f) { return f.ch == chars[i]; })) continue;
        Foe f;
        f.ch = chars[i], f.name = Name(chars[i] + kCharName), f.kind = kinds[i] < 0 ? 0 : kinds[i] & 15, f.gun = kinds[i] < 0 ? 0 : kinds[i] >> 4;
        f.born = f.near_at = f.moved_at = f.alerted = now;
        static constexpr Role kRoles[] = {Role::Rush, Role::Flank, Role::Cover, Role::Rush};
        static int turn = 0;
        f.role = kRoles[turn++ % 4];
        g_foes.push_back(f);
        if (ai::Takes(f.kind)) ai::Add(f.ch, f.name, f.kind, kGuns[f.gun < kGunCount ? f.gun : 0].power, f.gun);
    }
    if (const uint32_t p = Player()) MarkShadow(now, &G<float>(p + kCharPos));
    for (Foe& f : g_foes) {
        if (now - f.alerted > 5000) f.alerted = now, Alert(ctx, f.ch);
        if (now - f.think_at > 800) f.think_at = now + uint64_t(std::uniform_int_distribution<int>(0, 200)(g_rng)), Think(ctx, f, now);
    }
}

void WaveTick(X86Context& ctx, uint64_t now) {
    uint32_t p = Player();
    if (!p) return;
    g_cover_this_tick = 0;
    ai::Tick(ctx);
    const float* feet = &G<float>(p + kCharPos);
    Trail(feet);
    // our enemies: deaths counted, the far ones kept hunting, the lost ones let go for another
    for (auto it = g_foes.begin(); it != g_foes.end();) {
        Foe& f = *it;
        if (!Alive(f) || G<float>(f.ch + kCharHealth) <= 0) {
            if (const uint32_t ctl = R32(f.ch + kCharControl); ctl && g_hold.erase(ctl + kBrain)) DropRun(ctl + kBrain);
            ai::Drop(f.ch);
            g_killed++;
            LOGR("onslaught: wave %d: a %s down (%d of %d)", g_wave.load(), kKinds[f.kind].label, g_killed, g_total);
            Award(f);
            if (f.kind == ai::kShadowKind) Hint("YOUR SHADOW IS DOWN"), game::TestEvent("onslaught_shadow_down");
            it = g_foes.erase(it);
            continue;
        }
        // a joining player's copy runs it (coop_npcs.cpp's Elect): no orders from here, nor let go for being far from
        // this player
        if (coop::npcs::Elsewhere(f.ch)) {
            Forget(f);
            f.near_at = now;
            ++it;
            continue;
        }
        if (ai::Takes(f.kind) && !ai::Runs(f.ch)) ai::Add(f.ch, f.name, f.kind, kGuns[f.gun < kGunCount ? f.gun : 0].power, f.gun);  // (back from another copy)
        float d = Dist(&G<float>(f.ch + kCharPos), feet);
        // dev_onslaught_kill: each one killed 8 s after it came (the waves run on without hands)
        static const bool dev_kill = Dev("dev_onslaught_kill");
        if (dev_kill && now - f.born > 8000) {
            const float dir[4] = {0, 0, 1, 0};
            if (coop::world::DevKill(ctx, f.ch, dir)) LOGR("onslaught: dev kill of a %s %.0f m away", kKinds[f.kind].label, double(d));
            f.born = now;  // (tried again in 8 s if it didn't take)
        }
        if (d < kNear) f.near_at = now;
        if (now - f.alerted > 5000) f.alerted = now, Alert(ctx, f.ch);
        if (now - f.think_at > 800) f.think_at = now + uint64_t(std::uniform_int_distribution<int>(0, 200)(g_rng)), Think(ctx, f, now);
        if ((now - f.near_at > kLostMs || ai::Lost(f.ch)) && !kKinds[f.kind].far && !SeenByAny(ctx, &G<float>(f.ch + kCharPos))) {
            LOGR("onslaught: a %s %.0f m off for %llu s: let go, another made", kKinds[f.kind].label, double(d),
                 (unsigned long long)(kLostMs / 1000));
            if (const uint32_t ctl = R32(f.ch + kCharControl); ctl && g_hold.erase(ctl + kBrain)) DropRun(ctl + kBrain);
            static constexpr hle::Map kReleaseMap = hle::Make({hle::stack, hle::stack});
            hle::Call(ctx, kRelease, kReleaseMap, {R32(kPool), f.ch});
            ai::Drop(f.ch);
            if (f.kind == ai::kShadowKind) g_shadow_wave = 0;  // (it comes again)
            g_made--;
            it = g_foes.erase(it);
            continue;
        }
        ++it;
    }
    MarkShadow(now, feet);
    g_left = g_total - g_killed;
    if (g_left == 1 && g_made >= g_total && g_foes.size() == 1 && Alive(g_foes[0])) {
        const float* e = &G<float>(g_foes[0].ch + kCharPos);
        std::lock_guard lock(g_last_lock);
        g_last_at[0] = e[0], g_last_at[1] = e[1] + 2.1f, g_last_at[2] = e[2];
        g_last_dist = Dist(e, feet), g_last_set = now;
        static int told = 0;
        if (told++ < 3) LOGR("onslaught: the last enemy marked, %.0f m away", double(g_last_dist));
    }
    // every 5 s: where the player stands (user 2026-12-10: a screenshot's time finds a place on the map, the museum's
    // door to blow)
    {
        static uint64_t at = 0;
        if (now - at > 5000) at = now, LOGR("onslaught: the player at %.1f %.1f %.1f", double(feet[0]), double(feet[1]), double(feet[2]));
    }
    // every 10 s: how far each is (do they come for the player?)
    static uint64_t told = 0;
    if (!g_foes.empty() && now - told > 10000) {
        told = now;
        std::string s;
        for (const Foe& f : g_foes) {
            char b[16];
            // (a * after it: its AI has an action, controller +0x648, which the 0x18A0xx setters give; none: it idles)
            uint32_t ctl = R32(f.ch + kCharControl);
            std::snprintf(b, sizeof b, " %.0f%s", double(Dist(&G<float>(f.ch + kCharPos), feet)),
                          ctl && R32(ctl + 0x648) ? "*" : "");
            s += b;
        }
        LOGR("onslaught: wave %d, %d left, alive at (m):%s; player health %.0f", g_wave.load(), g_left.load(), s.c_str(),
             double(G<float>(p + kCharHealth)));
    }
    switch (g_phase) {
    case Phase::Waiting:
        if (now - g_play_at > kFirstWaveMs) StartWave(1);
        break;
    case Phase::Spawning: {
        int alive = int(g_foes.size());
        // dev_onslaught_manual: none made but by the control's "onslaught spawn" (tests of the score, one at a time)
        static const bool manual = Dev("dev_onslaught_manual");
        if (!manual && g_made < g_total && alive < WaveAlive(g_wave) && now - g_last_spawn > kSpawnGapMs &&
            LivingEnemies() < kMaxAlive + 2 && BehaviourFree() >= 2) {
            g_last_spawn = now;
            if (SpawnOne(ctx, g_wave)) g_made++;
        }
        if (g_made >= g_total && g_foes.empty()) {
            LOGR("onslaught: wave %d cleared", g_wave.load());
            game::TestEvent("onslaught_cleared");
            WaveBonus(g_wave);
            if (g_waves > 0 && g_wave >= g_waves) {
                g_won = true, g_over = true, g_over_at = now;
                SetPhase(Phase::Over);
                Unlock(g_difficulty);
                Hint("ALL " + std::to_string(g_waves) + " WAVES SURVIVED: SCORE " + std::to_string(g_score.load()));
                LOGR("onslaught: won: score %d, kills %d", g_score.load(), g_kills.load());
                game::TestEvent("onslaught_won");
            } else if (g_wave % 3 == 0) OfferPrize();
            else {
                Hint("WAVE " + std::to_string(g_wave.load()) + " CLEARED");
                SetPhase(Phase::Break);
            }
        }
        break;
    }
    case Phase::Prize: {
        const bool was = g_prize_up;
        ShopTick(ctx, now);
        if (g_prize_up) break;
        // (user 2026-12-21: every player has a shop) the next wave waits for the partners' too, to the shop's own end;
        // 2 s at least, for theirs to open and say so
        if (coop::Networked() && now - g_phase_at < kPrizeTimeoutMs &&
            (now - g_phase_at < 2000 || coop::OnslaughtPartnersShopping())) {
            if (was) Hint("YOUR PARTNER IS STILL SHOPPING");
            break;
        }
        SetPhase(Phase::Break);
        break;
    }
    case Phase::Break:
        if (now - g_phase_at > kBreakMs) StartWave(g_wave + 1);
        break;
    default:
        break;
    }
}

}  // namespace

// for the riflemen's own brain (ons_ai.cpp)
namespace ai {
bool Line(X86Context& ctx, const float* from, const float* to) { return ClearLine(ctx, from, to); }
bool Floor(X86Context& ctx, float x, float y, float z, float& out) { return FloorAt(ctx, x, y, z, out); }
int Players(uint32_t* chars, float (*eyes)[3]) { return Targets(chars, eyes); }
int Difficulty() { return g_difficulty; }
int Wave() { return g_wave.load(); }
int Level() { return onslaught::Level(); }
bool Weak(uint32_t player) { return PlayerWeak(player); }
bool Throw(X86Context& ctx, uint32_t ch, const float* feet) {
    for (Foe& f : g_foes)
        if (f.ch == ch) return ThrowAt(ctx, f, feet);
    return false;
}
}  // namespace ai

uint64_t SpawnGun() { return g_spawn_gun; }

int Look() { return g_look.load(); }
std::atomic<int> g_section{1};
int Section() {
    if (Range()) return range::Section();
    // dev_onslaught_section_<n>: that section, for tests without the menu
    static const int dev = [] {
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator(app::ExeDir(), ec)) {
            std::string n = e.path().filename().string();
            if (n.rfind("dev_onslaught_section_", 0) == 0 && n.size() > 22) return std::clamp(std::atoi(n.c_str() + 22), 1, 3);
        }
        return 0;
    }();
    return dev ? dev : g_section.load();
}
void SetSection(int s) { g_section = std::clamp(s, 1, 8); }

// each level's units (sections), learned as it loads (world+0x5AF4 +0x11), kept in onslaught_units.txt ("level
// count" lines; user 2026-12-16: every part of a mission selectable); 0 not known yet
std::mutex g_units_lock;
std::map<int, int>& UnitsKnown() {
    static std::map<int, int> m = [] {
        std::map<int, int> r;
        r[1] = 5;  // (mission 2: simulator 2026-12-16)
        if (FILE* f = std::fopen((app::ExeDir() / "onslaught_units.txt").string().c_str(), "r")) {
            int l, c;
            while (std::fscanf(f, "%d %d", &l, &c) == 2) r[l] = c;
            std::fclose(f);
        }
        return r;
    }();
    return m;
}
int SectionCount(int level) {
    std::lock_guard lock(g_units_lock);
    auto& m = UnitsKnown();
    auto it = m.find(level);
    return it == m.end() ? 0 : it->second;
}
void LearnUnits(int level, int count) {
    std::lock_guard lock(g_units_lock);
    auto& m = UnitsKnown();
    if (count <= 0 || m[level] == count) return;
    m[level] = count;
    if (FILE* f = std::fopen((app::ExeDir() / "onslaught_units.txt").string().c_str(), "w")) {
        for (auto& [l, c] : m) std::fprintf(f, "%d %d\n", l, c);
        std::fclose(f);
    }
    LOGR("onslaught: level %d has %d units (sections)", level, count);
}

// sections with no outdoor start (PickArena found none of its spawner places under open sky), kept in
// onslaught_shut.txt ("level section" lines); level 5's 6 seen 2026-12-17 (three basement rooms, no way out)
std::set<std::pair<int, int>>& Shut() {
    static std::set<std::pair<int, int>> m = [] {
        std::set<std::pair<int, int>> r{{5, 6}};
        if (FILE* f = std::fopen((app::ExeDir() / "onslaught_shut.txt").string().c_str(), "r")) {
            int l, c;
            while (std::fscanf(f, "%d %d", &l, &c) == 2) r.insert({l, c});
            std::fclose(f);
        }
        return r;
    }();
    return m;
}
bool SectionShut(int level, int s) {
    std::lock_guard lock(g_units_lock);
    return Shut().count({level, s}) != 0;
}
void ShutSection(int level, int s) {
    std::lock_guard lock(g_units_lock);
    if (!Shut().insert({level, s}).second) return;
    if (FILE* f = std::fopen((app::ExeDir() / "onslaught_shut.txt").string().c_str(), "w")) {
        for (auto& [l, c] : Shut()) std::fprintf(f, "%d %d\n", l, c);
        std::fclose(f);
    }
    LOGR("onslaught: level %d's section %d has no outdoor start: left out of the picker", level, s);
}

void SetRequested(bool on) {
    g_requested = on;
    range::Ask(false);  // (the range's ask comes after: SetRange)
    LOGR("onslaught: %s for the next load", on ? "asked" : "off");
}

// the shooting range (range.h): onslaught's quiet on its level (no script, triggers, spawners or allies), no waves
void SetRange() {
    SetRequested(true);
    range::Ask(true);
}
bool Range() {
    static const bool dev = Dev("dev_range");
    return (range::Asked() || dev) && !coop::Networked();
}
void RangeHint(const std::string& text) { Hint(text); }

bool Requested() {
    static const bool dev = Dev("dev_onslaught");
    // the ragdoll test build (its files folder named so, as ragdoll.cpp's Enabled): mission 1 is always onslaught's
    static const bool test_build = app::ExeDir().string().find("blackquest.ragdoll") != std::string::npos &&
                                   !Dev("dev_onslaught_off");  // (the test build's mission 1 as it is)
    return g_requested || dev || test_build || Range();
}

bool Available(int level) { return level >= 0 && level < 16; }

// asked for on this level: level 0 also by the dev marker and the test build (Requested), the others by the menu alone
bool Wanted(int level) {
    static const bool any = Dev("dev_onslaught_anywhere");  // (tests without hands: every level's)
    return Available(level) && (level == 0 ? Requested() : g_requested.load() || any);
}

bool Active() { return g_active; }

void Status(int& wave, int& left, int& lives, bool& over) {
    wave = g_wave, left = g_left, lives = g_lives, over = g_over;
}

uint8_t OverBits() {
    return uint8_t((g_over ? 1 : 0) | (g_over && g_won ? 2 : 0) | (g_active && g_prize_up && !RunsWaves() ? 4 : 0));
}

// (kind: its own and, from bit 4 up, its gun's step: KindOf)
bool SpawnAs(X86Context& ctx, uint32_t s, int kind) {
    bool armed = false;
    if (!g_active || kind < 0) return MakeAs(ctx, s, -1, armed);
    const bool made = MakeAs(ctx, s, kind & 15, armed, kind >> 4);
    // (a joining copy: told of the host's shadow, once a wave)
    if (made && (kind & 15) == ai::kShadowKind && g_shadow_wave != g_wave) g_shadow_wave = g_wave, Hint("A SHADOW IS HERE: IT FIGHTS LIKE ONE OF YOU");
    return made;
}

int KindOf(uint32_t ch) {
    if (g_active)
        for (const Foe& f : g_foes)
            if (f.ch == ch) return f.kind | f.gun << 4;
    return -1;
}

bool BlockSpawners() { return g_active; }

bool BlockScript() { return g_active; }

bool Finishing() { return g_active && g_finishing; }

uint32_t SeenTarget(uint32_t ch) {
    if (!g_active || !ch) return 0;
    if (ai::Runs(ch)) return ai::Target(ch);
    for (const Foe& f : g_foes)
        if (f.ch == ch && f.fire && Alive(f)) return f.target;
    return 0;
}

void Status2(int& score, int& kills) { score = g_score, kills = g_kills; }

void OnDeath(uint32_t ch, uint32_t by, uint32_t from) {
    if (!g_active) return;
    const uint32_t p = Player();
    const bool ours = by && p && (by == p || R32(by + kCharTeam) == R32(p + kCharTeam));
    Death d{ours, g_head_pending || g_dev_how == 1, from == 0x1DFBF5 || g_dev_how == 2};  // (0x1DFBF5: the melee hit's)
    g_head_pending = false, g_dev_how = 0;
    g_deaths[ch] = d;
}

void KillScored(uint32_t flags) { g_head_pending = (flags & 0x20) != 0; }

// the control's dev commands (coop_control.cpp), game thread
std::string DevCommand(X86Context& ctx, const std::string& what, const std::string& arg) {
    if (what == "classes") {
        // (on any level, onslaught or not) its enemy spawners: class, gun, and the class's own gear name (world+0x5B2C)
        std::map<std::string, int> seen;
        for (uint32_t s : EnemySpawners()) {
            const uint32_t d = R32(s + kSpawnerDesc), data = R32(d + 4), own = R32(s + kSpawnerGun) | R32(s + kSpawnerGun + 4);
            char b[96];
            std::snprintf(b, sizeof b, "class %u gun %s", R32(d),
                          Unpack(own ? Name(s + kSpawnerGun) : Name(data + 0x20)).c_str());
            seen[b]++;
        }
        std::string out;
        for (auto& [k, n] : seen) out += k + " x" + std::to_string(n) + "\n";
        if (const uint32_t t = R32(R32(kWorld) + 0x5B2C))
            for (uint32_t c = 3; c <= 9; c++)
                if (c != 6) out += "class " + std::to_string(c) + " gear " + Unpack(Name(t + 0x2C8 + (c - (c > 6 ? 4 : 3)) * 8)) + "\n";
        for (uint32_t c = 3; c <= 9; c++) out += "class " + std::to_string(c) + (coop::npcs::ClassReady(c) ? " ready\n" : " not here\n");
        return out;
    }
    if (!g_active) return "onslaught not active";
    if (what == "look") return g_look = g_look_now = std::clamp(std::atoi(arg.c_str()), 0, 2), kLookName[g_look_now.load()];  // (tests)
    if (what == "shadow") return Unpack(ai::FavouriteGun()) + " step " + std::to_string(ShadowGun(ctx)) + ", " + ai::Style();
    if (what == "ai") return ai::Lines();
    if (what == "hurts") return ai::Hurts();
    if (what == "links") {
        float c[3] = {};
        std::sscanf(arg.c_str(), "%f,%f,%f", c, c + 1, c + 2);
        return ai::Links(c);
    }
    if (what == "learn") return ai::Learnt();
    if (what == "list") {  // (tests: each one, whether the player sees it, how far)
        std::string s;
        const uint32_t p = Player();
        const float* pl = p ? &G<float>(p + kCharPos) : nullptr;
        for (const Foe& f : g_foes) {
            if (!pl || !Alive(f)) continue;
            const float* at = &G<float>(f.ch + kCharPos);
            const float eye[3] = {pl[0], pl[1] + 1.6f, pl[2]}, head[3] = {at[0], at[1] + (G<uint8_t>(f.ch + 0x3A1) ? 1.0f : 1.5f), at[2]};
            char b[160];
            std::snprintf(b, sizeof b, "%08X kind=%d los=%d d=%.1f at=%.1f,%.1f,%.1f name=%016llX\n", f.ch, f.kind, int(ClearLine(ctx, head, eye)),
                          double(Dist(at, pl)), double(at[0]), double(at[1]), double(at[2]), (unsigned long long)f.name);
            s += b;
        }
        return s.empty() ? "none" : s;
    }
    if (what == "difficulty") return g_difficulty = std::clamp(std::atoi(arg.c_str()), 0, 3), "set";  // (tests)
    if (what == "killat") {  // (tests: that one, by its address)
        const uint32_t ch = uint32_t(std::strtoul(arg.c_str(), nullptr, 16));
        const float dir[4] = {0, 0, 1, 0};
        for (const Foe& f : g_foes)
            if (f.ch == ch) return coop::world::DevKill(ctx, ch, dir) ? "killed" : "not killed";
        return "not one";
    }
    if (what == "bomb") {  // (tests: a grenade of the player's let fall 3 m to the side of that one)
        const uint32_t ch = uint32_t(std::strtoul(arg.c_str(), nullptr, 16)), pool = R32(0x2D1998);
        for (const Foe& f : g_foes) {
            if (f.ch != ch || !pool) continue;
            static uint32_t buf = 0;
            if (!buf) buf = mem::AllocSystem(0x60, 16);
            const float* at = &G<float>(ch + kCharPos);
            const float m[20] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, at[0] + 2.5f, at[1] + 1.2f, at[2], 1, -2, 0, 0, 0};
            std::memcpy(HostPtr(buf), m, sizeof m);
            static constexpr hle::Map kMake = hle::Make({hle::edi, hle::stack, hle::stack, hle::stack, hle::stack});
            hle::Call(ctx, 0x1DD000, kMake, {pool, buf, buf + 0x40, 3, 0});
            return "dropped";
        }
        return "not one";
    }
    if (what == "wave") {  // (tests: those alive stay in the count)
        const auto foes = g_foes;
        StartWave(std::atoi(arg.c_str()));
        g_foes = foes;
        return "started";
    }
    if (what == "pick") return g_picked = std::atoi(arg.c_str()), g_prize_up ? "picked" : "no shop";  // (a shop choice, 0-7)
    if (what == "spawn") {
        if (g_wave == 0) StartWave(1);
        g_dev_kind = arg.empty() ? -1 : std::atoi(arg.c_str());  // (spawn <n>: that kind; <n>:<code> with that gun)
        g_dev_gun = 0;
        if (const auto at = arg.find(':'); at != std::string::npos)
            for (int k = 1; k < kGunCount; k++) if (arg.substr(at + 1) == kGuns[k].code) g_dev_gun = k;
        const bool one = SpawnOne(ctx, std::max(1, g_wave.load()));
        g_dev_kind = -1, g_dev_gun = 0;
        if (!one) return "not made";
        g_made++;
        return "made " + std::to_string(g_foes.size()) + " alive";
    }
    if (what == "kill") {
        if (g_foes.empty()) return "none alive";
        g_dev_how = arg == "head" ? 1 : arg == "melee" ? 2 : 0;
        const float dir[4] = {0, 0, 1, 0};
        if (!coop::world::DevKill(ctx, g_foes.front().ch, dir)) return g_dev_how = 0, "not killed";
        return std::string("killed (") + (arg.empty() ? "plain" : arg) + ")";
    }
    if (what == "end") {
        g_won = arg == "win";
        if (g_won) Unlock(g_difficulty);
        g_over = true, g_over_at = NowMs();
        SetPhase(Phase::Over);
        Hint(g_won ? "ALL WAVES SURVIVED: SCORE " + std::to_string(Score()) : "GAME OVER: SCORE " + std::to_string(Score()));
        return g_won ? "won" : "over";
    }
    return "score " + std::to_string(g_score.load()) + " cash " + std::to_string(g_cash.load()) + " kills " +
           std::to_string(g_kills.load()) + " head " + std::to_string(g_headshots.load()) + " melee " +
           std::to_string(g_melees.load()) + " wave " + std::to_string(g_wave.load()) + " left " + std::to_string(g_left.load()) + " shop " +
           std::to_string(int(g_prize_up)) + " over " + std::to_string(int(g_over)) + " won " + std::to_string(int(g_won)) +
           " lives " + std::to_string(g_lives.load());
}

bool NoAllies() {
    static const bool keep = Dev2("dev_onslaught_allies");
    return g_active && !keep;
}

// every death held (user 2026-12-10): the last life's ends in the end page (Finish)
bool HoldDeath() { return g_active && PlayerDown() && !g_finishing; }

void BeforeLogic(X86Context& ctx, uint32_t mgr) {
    static const bool keep = Dev("dev_onslaught_keep_triggers");  // (to compare: the level's triggers left armed)
    // (from the level's first logic tick, not only once Tick turns onslaught on: the same tick in practice, simulator
    // 2026-12-16; mission 2's radio talk is not from these)
    if (!mgr || keep || !(g_active || (R32(kWorld) && Wanted(Level())))) return;
    // the arena's place: the scene's look (fog, light: 0x1C22E0 world+0x5C98, 0x1C2370 world+0x5C90) of the look
    // trigger nearest it, as walking there would have set (user 2026-12-16: things unseen until a point minutes in,
    // then all at once)
    if (g_look_pending && g_center_set) {
        g_look_pending = false;
        uint32_t best = 0;
        float best_d = 1e9f;
        for (uint32_t list = 0; list < 2; list++) {
            uint32_t n = G<uint16_t>(mgr + list * 2), triggers = R32(mgr + 0x48 + list * 4);
            for (uint32_t i = 0; triggers && i < n && i < 8192; i++) {
                uint32_t t = R32(triggers + i * 4);
                bool look = false;
                uint32_t outs = t ? R32(t + 0x10) : 0, k = t ? G<uint8_t>(t + 0x14) : 0;
                for (uint32_t o = 0; outs && o < k; o++)
                    if (uint32_t out = R32(outs + o * 4)) for (uint32_t v : kLookOutputs) look |= R32(out) == v;
                if (!look) continue;
                // its box (+0x70 the world-to-local axes, +0xA0 the offset, +0x130 the half sizes): how far outside
                float sq = 0;
                for (int a = 0; a < 3; a++) {
                    float l = G<float>(t + 0xA0 + uint32_t(a) * 4);
                    for (int j = 0; j < 3; j++) l += g_center[j] * G<float>(t + 0x70 + uint32_t(j) * 16 + uint32_t(a) * 4);
                    const float out = std::max(0.0f, std::fabs(l) - G<float>(t + 0x130 + uint32_t(a) * 4));
                    sq += out * out;
                }
                if (sq < best_d) best_d = sq, best = t;
            }
        }
        if (best) {
            static constexpr hle::Map kRun = hle::Make({hle::ecx, hle::stack});
            uint32_t outs = R32(best + 0x10), k = G<uint8_t>(best + 0x14);
            for (uint32_t o = 0; outs && o < k; o++)
                if (uint32_t out = R32(outs + o * 4); out && (R32(out) == kLookOutputs[0] || R32(out) == kLookOutputs[1]))
                    hle::Call(ctx, R32(R32(out) + 8), kRun, {out, Player()});
            LOGR("onslaught: the arena's look from trigger %016llX, %.0f m from its box", (unsigned long long)Name(best + 8),
                 double(std::sqrt(best_d)));
        }
    }
    // the level's triggers disarmed (its script's way in), each tick: a script may arm one again
    for (uint32_t list = 0; list < 2; list++) {
        uint32_t n = G<uint16_t>(mgr + list * 2), triggers = R32(mgr + 0x48 + list * 4);
        for (uint32_t i = 0; triggers && i < n && i < 8192; i++) {
            uint32_t t = R32(triggers + i * 4);
            if (!t || !G<uint8_t>(t + kTriggerArmed)) continue;
            bool look = false;
            uint32_t outs = R32(t + 0x10), k = G<uint8_t>(t + 0x14);
            {
                static std::set<uint32_t> kept;
                if (kept.size() < 60 && kept.insert(t).second) {
                    std::string v;
                    char b[12];
                    for (uint32_t o = 0; outs && o < k && o < 12; o++)
                        if (uint32_t out = R32(outs + o * 4)) std::snprintf(b, sizeof b, " %06X", R32(out)), v += b;
                    LOGR("onslaught: trigger %016llX mode %u outputs%s", (unsigned long long)Name(t + 8), R32(t + kTriggerMode), v.c_str());
                }
            }
            if (R32(t + kTriggerMode) == 4) continue;
            for (uint32_t o = 0; outs && o < k; o++) {
                uint32_t out = R32(outs + o * 4);
                for (uint32_t v : kLookOutputs) look |= out && R32(out) == v;
            }
            if (look) continue;
            G<uint8_t>(t + kTriggerArmed) = 0;
            if (g_disarmed++ < 400) LOGR("onslaught: trigger %016llX disarmed (mode %u)", (unsigned long long)Name(t + 8), R32(t + kTriggerMode));
        }
    }
}

void AiWatchTick();  // (below: dev_aiwatch)

// the mission's end page: the in-level state's vf5 (0x1F45C0, the mission failed, as the control's "flow fail"),
// won or lost; its title the kills and the score (Text). (The level's complete, vf6, has no results page: a moment's
// "Mission Complete", then mission 2 unlocked in the save and the mission select, headset 2026-12-10)
constexpr uint32_t kEndPage = 0x1F45C0;
void Finish(X86Context& ctx) {
    g_finishing = true;
    uint32_t game = R32(kGame);
    LOGR("onslaught: %s: the end page (score %d, kills %d, head shots %d, melee %d)", g_won ? "won" : "over", Score(),
         Kills(), g_headshots.load(), g_melees.load());
    if (!game) return;
    static constexpr hle::Map kOne = hle::Make({hle::ecx, hle::stack});
    hle::Call(ctx, kEndPage, kOne, {game + kInLevel, 0});
}

void Tick(X86Context& ctx) {
    AiWatchTick();
    bool want = Wanted(Level()) && InPlay();
    if (want && !g_active) {
        g_active = true;
        g_started = false;
    }
    if (!g_active) return;
    if (const int host = coop::OnslaughtHostLook(); host >= 0) g_look_now = host;  // (the host's time of day)
    if (!InPlay()) return;  // paused, a menu, loading: all waits
    uint64_t now = NowMs();
    if (!g_started) Start(ctx);
    // (the level's allies may come in with its first units, before onslaught is on: taken out over the first 30 s. On
    // every copy: the waves' tick had it, the host's alone, and player two kept mission 1's squad, user 2026-12-14)
    if (now - g_play_at < 30000) {
        static uint64_t dropped = 0;
        if (now - dropped > 2000) dropped = now, DropAllies(ctx);
    }
    if (g_unit_target) {
        // (the waves wait: the first one's clock starts once the arena is picked)
        const bool there = coop::world::StepToUnit(ctx, g_unit_target);
        if (there || (now > g_unit_since && now - g_unit_since > 40000)) {
            if (!there) LOGR("onslaught: section: unit %u not reached in 40 s, the arena where it got", g_unit_target);
            g_unit_target = 0;
            if (Range()) OpenRange(ctx);
            else PickArena(ctx);
            g_play_at = now;
        }
        return;
    }
    if (range::Active()) {
        if (!g_hints.empty() && ShowHint(g_hints.front())) g_hints.pop_front();
        range::Tick(ctx);
        // (the street's floor ends behind the line, and there's nothing past the last plate: back to the line)
        const uint32_t me = Player();
        if (!me) return;
        const float* at = &G<float>(me + kCharPos);
        const float along = at[2] - g_start[2];
        if (along < -9 || along > 60 || std::fabs(at[0] - g_start[0]) > 14 || at[1] < g_start[1] - 6) {
            LOGR("range: the player off it at %.1f %.1f %.1f: back to the line", double(at[0]), double(at[1]), double(at[2]));
            TeleportTo(g_start);
        }
        return;
    }
    if (g_anywhere) ArenaTick(now);
    // the hints, one at a time as the hud takes them
    if (!g_hints.empty() && ShowHint(g_hints.front())) g_hints.pop_front();
    // lives
    bool down = PlayerDown();
    if (down && !g_down) {
        g_down = true;
        g_down_at = now;
        g_lives = std::max(0, g_lives - 1);
        game::TestEvent("onslaught_life_lost");
        LOGR("onslaught: down in wave %d, %d lives left", g_wave.load(), g_lives.load());
        if (g_lives == 0 && coop::Networked() && !coop::OnslaughtPartnersOut())
            Hint("OUT OF LIVES: YOUR PARTNER FIGHTS ON");
    }
    // (user 2026-12-10, co-op) the host's waves shown here; over when every player is out of lives (the host says
    // so for all: a joining copy takes it from the host)
    int host_wave = 0, host_left = 0;
    bool host_over = false;
    const bool from_host = !RunsWaves() && coop::OnslaughtHost(host_wave, host_left, host_over);
    if (from_host) {
        if (host_wave != g_wave) {
            if (host_wave > 0) Hint("WAVE " + std::to_string(host_wave));
            g_wave = host_wave;
        }
        g_left = host_left;
        int score = 0, kills = 0;
        if (coop::OnslaughtHostScore(score, kills)) {
            // (user 2026-12-21: no store for player two) the team's points are this player's cash too, as the host's:
            // each has all of them, to spend on their own
            const int more = score - g_score;
            if (more > 0) {
                g_cash += more;
                std::lock_guard lock(g_prize_lock);
                g_award = "+" + std::to_string(more);
                g_award_at = now;
            }
            g_score = score, g_kills = kills;
        }
    }
    // (user 2026-12-10) Veblensk City Street: the museum's front door blown open just before wave 4, its hall then part of
    // the map: its two leaves (nothing but the campaign's script broke them) and the game's own blast between them. Every
    // copy does its own
    if (Level() == 0 && !g_museum_open && (g_wave >= 4 || (g_wave == 3 && g_phase == Phase::Break))) {
        g_museum_open = true;
        const float at[3] = {-79.95f, -2.0f, 23.3f};
        const bool a = coop::world::BreakProp(ctx, 0x90CD810C, 0x664E2800), b = coop::world::BreakProp(ctx, 0x90CD810C, 0x664D2E00);
        // (the blast hurts: not with a player at the door)
        if ((a || b) && Dist(at, &G<float>(Player() + kCharPos)) > 9) coop::control::Explode(ctx, at);
        if (a || b) Hint("THE MUSEUM IS OPEN"), game::TestEvent("museum_open");
        LOGR("onslaught: the museum's door: leaves %s, %s", a ? "blown" : "not broken", b ? "blown" : "not broken");
    }
    const bool all_out = g_down && g_lives == 0 && coop::OnslaughtPartnersOut();
    if (!g_over && (from_host ? host_over : all_out)) {
        g_over = true, g_over_at = now;
        g_prize_up = false;
        SetPhase(Phase::Over);
        // (the host's win is every player's: its words here, and the next difficulty unlocked)
        g_won = from_host && coop::OnslaughtHostWon();
        if (g_won) Unlock(g_difficulty);
        Hint((g_won ? "ALL " + std::to_string(g_waves) + " WAVES SURVIVED" : "GAME OVER AT WAVE " + std::to_string(g_wave.load())) +
             ": SCORE " + std::to_string(Score()));
        game::TestEvent("onslaught_game_over");
        LOGR("onslaught: game over at wave %d%s: score %d, kills %d", g_wave.load(), from_host ? " (the host's)" : "",
             Score(), Kills());
    }
    if (from_host && !g_over) {
        // the shop here as the host's opens (every 3rd wave cleared), shut as the next wave starts
        if (g_prize_up && host_wave != g_shop_wave) {
            g_prize_up = false;
            LOGR("onslaught: shop closed: the host's next wave");
        }
        if (host_wave > 0 && host_wave % 3 == 0 && host_left == 0 && g_shop_wave != host_wave) {
            g_shop_wave = host_wave;
            OfferPrize();
        }
        ShopTick(ctx, now);
    }
    if (!down && g_down && !g_over) g_down = false;  // up some other way (co-op's revive)
    if (g_down && !g_over && g_lives > 0 && now - g_down_at > kRespawnMs) Respawn(ctx);
    // (user 2026-12-10) over, won or lost: the end page, its title the kills and the score (Text)
    if (g_over && !g_finishing && now - g_over_at > kEndMs) Finish(ctx);
    if (from_host) OwnTick(ctx, now);
    if (g_over || !RunsWaves()) return;
    WaveTick(ctx, now);
}

void LevelReset() {
    range::End();
    {
        static std::mt19937 rng{std::random_device{}()};
        g_look = int(rng() % 3), g_look_now = g_look.load();
    }
    ai::Reset();
    if (g_active) LOGR("onslaught: the level loads again: reached wave %d", g_wave.load());
    g_active = false;
    weapons::KeepSlots(0);
    g_started = false;
    g_foes.clear();
    g_spawner_at.clear();
    g_trail.clear();
    g_refused.clear();
    g_hints.clear();
    g_down = false;
    g_over = false;
    g_prize_up = false;
    g_shop_wave = 0;
    g_score = 0, g_cash = 0, g_kills = 0, g_won = false;  // (a joining copy hears these before the host's next start)
    g_wave = 0, g_left = 0, g_lives = kLives, g_shadow_wave = 0, g_shadow_set = 0;
    g_deaths.clear();
    g_finishing = false;  // (the end page closed: restart or quit)
    g_unit_target = 0, g_unit_list = -1;
    g_disarmed = 0;
    g_museum_open = false;
    g_known_at = 0;
    g_hold.clear();
    g_anywhere = false, g_center_set = false;
}

// the end page's words (the mission failed page's, MainUS.bin's ids; user 2026-12-10: only the kills and the score):
// its title the kills and the score, its greyed "continue mission" how it ended; restart and quit stay
constexpr uint32_t kMissionFailed = 0xAC132742, kContinueMission = 0x89BE6887;
std::string ResultsText(uint32_t id) {
    if (id == kMissionFailed) return "kills " + std::to_string(Kills()) + "   score " + std::to_string(Score());
    if (id == kContinueMission)
        return g_won ? "all " + std::to_string(g_waves) + " waves survived" : "onslaught over at wave " + std::to_string(g_wave.load());
    return "\x01";  // (none of ours)
}

uint32_t Text(uint32_t id, uint32_t original) {
    if (R32(kWorld) ? !Wanted(Level()) : !Requested()) return 0;
    // the loading screen (user 2026-12-10: as the mode): its tips ("black intel: ...") one line of onslaught's, and
    // the ids it asks for logged (to find the rest of its lines)
    if (!InPlay() && !g_finishing) {
        static std::set<uint32_t> asked;
        if (asked.size() < 60 && asked.insert(id).second)
            LOGR("onslaught: loading text %08X asked: \"%.60s\"", id, original ? static_cast<const char*>(HostPtr(original)) : "");
        if (original && std::strncmp(static_cast<const char*>(HostPtr(original)), "black intel", 11) == 0) {
            static uint32_t tips[2] = {};
            uint32_t& tip = tips[Range()];
            if (!tip) {
                static const char kRange[] = "shooting range: every gun is on the rack. take one by hand and reload it as you would the real one";
                static const char kTip[] = "onslaught: survive the waves. after every 3rd wave, the shop: change your loadout or heal";
                tip = mem::AllocSystem(128);
                if (tip) std::memset(HostPtr(tip), 0, 128), std::memcpy(HostPtr(tip), Range() ? kRange : kTip, Range() ? sizeof kRange - 1 : sizeof kTip - 1);
            }
            if (tip) return tip;
        }
    }
    if (g_finishing) {
        // (the ids the end page asks for, once each)
        static std::set<uint32_t> asked;
        if (asked.size() < 80 && asked.insert(id).second) LOGR("onslaught: end page text %08X asked", id);
        std::string t = ResultsText(id);
        if (t != "\x01") {
            static std::unordered_map<uint32_t, uint32_t> lines;
            auto [it, made] = lines.try_emplace(id, 0);
            if (made) it->second = mem::AllocSystem(128);
            if (!it->second) return 0;
            std::memset(HostPtr(it->second), 0, 128);
            std::memcpy(HostPtr(it->second), t.c_str(), std::min<size_t>(t.size(), 127));
            return it->second;
        }
    }
    // the caption and the first objective (user 2026-12-16: on every level, onslaught and the time of day's)
    if (int host = coop::OnslaughtHostLook(); host >= 0) g_look_now = host;
    else g_look_now = g_look.load();
    const char* orig = original ? static_cast<const char*>(HostPtr(original)) : "";
    auto time_like = [&] {
        return std::strlen(orig) == 8 && std::strcmp(orig + 5, "hrs") == 0 && orig[2] == ':';
    };
    auto objective_like = [&] {
        for (const char* v : {"find ", "eliminate ", "destroy ", "reach ", "get to ", "rendezvous ", "cross ",
                              "gain access ", "fight your way", "secure ", "meet "})
            if (std::equal(v, v + std::strlen(v), orig, orig + std::min(std::strlen(v), std::strlen(orig)),
                           [](char a, char b) { return std::tolower(uint8_t(a)) == std::tolower(uint8_t(b)); }))
                return true;
        return false;
    };
    // the levels' names in the caption (veblensk's kept: "4 days earlier" is its first line)
    static const std::set<uint32_t> kPlaces = {0xB84D4A47, 0xBF208E5E, 0x56432B6B, 0x512EEF72, 0xC827BEC8, 0xC191F2E3};
    const char* text = id == kDaysEarlier || (InPlay() && kPlaces.count(id)) ? (Range() ? "shooting range" : "onslaught")
                       : id == kTime || (InPlay() && time_like()) ? kLookTime[g_look_now.load()]
                       : id == kFindShotgun || (InPlay() && !g_finishing && objective_like()) ? (Range() ? "take any gun from the rack" : "survive the waves")
                                                                                               : nullptr;
    if (!text) return 0;
    // in guest memory once each, 128 bytes at least: the hud's message box copies 127 (prompts.cpp); written each
    // time (the time of day's changes)
    static std::unordered_map<uint32_t, uint32_t> copies;
    auto [it, made] = copies.try_emplace(id, 0);
    if (made) it->second = mem::AllocSystem(128);
    if (it->second) {
        std::memset(HostPtr(it->second), 0, 128);
        std::memcpy(HostPtr(it->second), text, std::strlen(text));
    }
    if (made) {
        LOGR("onslaught: string %08X is \"%s\"", id, text);
    }
    return it->second;
}

}  // namespace onslaught

namespace game {
// render thread: the wave's last enemy, for its marker (false: none now)
bool OnslaughtLastEnemy(float* at, float& distance) {
    using namespace onslaught;
    std::lock_guard lock(g_last_lock);
    if (!Active() || !g_last_set || NowMs() - g_last_set > 500) return false;
    std::memcpy(at, g_last_at, 12);
    distance = g_last_dist;
    return true;
}

// and the player's shadow
bool OnslaughtShadow(float* at, float& distance) {
    using namespace onslaught;
    std::lock_guard lock(g_last_lock);
    if (!Active() || !g_shadow_set || NowMs() - g_shadow_set > 500) return false;
    std::memcpy(at, g_shadow_at, 12);
    distance = g_shadow_dist;
    return true;
}

using namespace onslaught;

float OnslaughtNight() {
    // (user 2026-12-10: the loading screen after quitting flickered: the night stayed on while Active() outlived play)
    if (!onslaught::Active() || !InPlay()) return 0.0f;
    // the day's looks: the light, and its colour's way (OnslaughtNightTint: 2 * the colour + the amount)
    if (const int look = g_look_now.load(); look != 0) {
        if (range::Active()) return 1.7f;  // (the street's evening lifted: to see the plates by)
        return look == 1 ? 0.85f : 1.05f;
    }
    if (NightLevel(Level())) return 0.0f;  // (night as the mission's own)
    // dev_onslaught_night_<percent>: the light left (0 or off: no night)
    static const float night = [] {
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator(app::ExeDir(), ec)) {
            std::string n = e.path().filename().string();
            if (n.rfind("dev_onslaught_night_", 0) == 0 && n.size() > 20) return std::atoi(n.c_str() + 20) / 100.0f;
        }
        return 0.5f;  // (user 2026-12-10: lit as mission 2's night, by the moon; was 0.34, too dark)
    }();
    return night;
}

// the mission's scripted speech unheard till the first wave (buffers.cpp: mission 2's radio talk, user 2026-12-16): no
// enemy is there to speak before it
bool OnslaughtHush() { return onslaught::Active() && InPlay() && g_wave == 0; }

// a moon in onslaught's night sky (user 2026-12-10), not on the levels with a night of their own: its way in the world
// (y up; the lighting's moonlight comes from it too)
void SkyMoonSide(float* dir);  // vr_lights.cpp
bool OnslaughtMoon(float* dir) {
    if (!onslaught::Active() || !InPlay() || g_look_now.load() != 0 || NightLevel(Level())) return false;
    dir[0] = 0.50f, dir[1] = 0.60f, dir[2] = 0.62f;
#if !defined(__ANDROID__)
    if (Level() == 6) return false;  // (Vratska Dockyard's sky has its own)
    SkyMoonSide(dir);  // (vr_lights.cpp: on the side the level's baked shadows come from)
#endif
    return true;
}

// the sky's light for the screen-space lighting (vulkan.cpp): onslaught's look, or the mission's own: 3 a soft low
// evening sun on Veblensk City Street (user 2026-12-17: an evening mission), the moon on the night levels (1 the
// forest), the sun elsewhere
int SkyLook() {
    if (onslaught::Active() && InPlay()) return g_look_now.load();
    const int level = Level();
    return level == 0 ? 3 : NightLevel(level) ? 0 : 2;
}

float OnslaughtNightTint() {
    // 2 * the colour (vulkan.cpp: 0 the moon's blue, 1 an overcast grey, 2 the afternoon's warm) + the amount
    switch (g_look_now.load()) {
    case 1: return 2 + 0.45f;
    case 2: return 4 + 0.25f;
    default: return 0.8f;  // (mostly the moon's blue: was 0.55)
    }
}  // (mostly the moon's blue: was 0.55)

bool OnslaughtCardWanted() { return onslaught::Active() && g_prize_up && xr::Stereo(); }

std::string OnslaughtTip() {
    // (user 2026-12-10: the wave and enemy count off the left hand; the score and lives are on the hud)
    static const bool keep = Dev("dev_onslaught_tip");
    if (!onslaught::Active() || !keep) return {};
    char s[96];
    int wave = g_wave, left = g_left, lives = g_lives;
    if (g_over) std::snprintf(s, sizeof s, "GAME OVER  -  WAVE %d", wave);
    else if (wave == 0) std::snprintf(s, sizeof s, "ONSLAUGHT  -  LIVES %d", lives);
    else std::snprintf(s, sizeof s, "WAVE %d   ENEMIES %d   LIVES %d", wave, left, lives);
    return s;
}

// the hud's score strip (vr_totest.cpp draws it, xr.cpp shows it at the top middle between health and ammo):
// render thread
bool HudShown();  // hud.cpp
bool OnslaughtGameFont();  // ons_hud.cpp: the lines are in the game's own font now (the strips stand down)
bool OnslaughtScoreWanted() { return onslaught::Active() && HudShown(); }
bool OnslaughtCash() { return true; }  // (every copy: a joining one's from the team's score)

// ons_hud.cpp's numbers (game thread, in the hud's draw): false when onslaught isn't on; cash -1 none
bool OnslaughtHudLines(int& score, int& cash, int& lives, int& wave, int& waves, int& enemies) {
    if (!onslaught::Active() || range::Active()) return false;
    score = Score(), cash = g_cash, lives = g_lives, wave = g_wave, waves = g_waves;
    enemies = std::max(0, g_left.load());
    return true;
}
void OnslaughtScoreLine(std::string& score, std::string& award) {
    if (range::Active()) {
        score = range::Line(), award.clear();
        return;
    }
    score = "SCORE " + std::to_string(Score());
    score += "   $" + std::to_string(g_cash.load());
    std::lock_guard lock(g_prize_lock);
    award = NowMs() - g_award_at < 2500 ? g_award : std::string();
}

// the lives left, for the hud's strip under the health (render thread)
int OnslaughtLives() { return onslaught::Active() && !range::Active() && !OnslaughtGameFont() ? g_lives.load() : -1; }

// the shop: eight buttons on the wrist's card (three guns, a health pack, grenades, DONE), each bought by holding the
// gun hand's ray on it a second (as the test checklist's PASS); the cash and each price on it
void OnslaughtCardUi() {
    std::vector<std::string> choices;
    {
        std::lock_guard lock(g_prize_lock);
        choices = g_choices;
    }
    if (choices.size() < 8 || !g_prize_up) return;
    using Clock = std::chrono::steady_clock;
    const float W = float(xr::kCardW), H = float(xr::kCardH);
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 22.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(26, 20));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(16, 18, 22, 235));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(200, 70, 60, 255));
    ImGui::Begin("##onslaught_prize", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::SetWindowFontScale(1.0f);
    const float scale = 30.0f / ImGui::GetFontSize();
    ImGui::SetWindowFontScale(scale * 1.2f);
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(245, 245, 245, 255));
    ImGui::Text("SHOP   CASH $%d", g_cash.load());
    ImGui::PopStyleColor();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float top = 84, gap = 12, bw = (W - 26 * 2 - gap * 3) / 4, bh = (H - top - 22 - gap) / 2;
    float u = 0, v = 0;
    bool pointing = xr::CardPointer(u, v);
    ImVec2 pt(u * W, v * H);
    static int hover = -1;
    static Clock::time_point since;
    static bool need_leave = false;
    auto now = Clock::now();
    int h = -1;
    ImVec2 a[8], b[8];
    for (int i = 0; i < 8; i++) {
        float x = 26 + float(i % 4) * (bw + gap), y = top + float(i / 4) * (bh + gap);
        a[i] = ImVec2(x, y), b[i] = ImVec2(x + bw, y + bh);
        if (pointing && pt.x >= a[i].x && pt.x <= b[i].x && pt.y >= a[i].y && pt.y <= b[i].y) h = i;
    }
    if (h < 0) need_leave = false;
    if (need_leave) h = -1;
    if (h != hover) hover = h, since = now;
    float held = hover >= 0 ? std::chrono::duration<float>(now - since).count() : 0.0f;
    for (int i = 0; i < 8; i++) {
        const std::string& c = choices[size_t(i)];
        const bool gun = c.rfind("GUN:", 0) == 0, bought = c.rfind("BOUGHT:", 0) == 0;
        std::string label = gun ? GunName(c.substr(4)) : bought ? GunName(c.substr(7)) : c == "HEALTH" ? "HEALTH PACK"
                          : c == "GRENADES" ? "2 GRENADES" : c == "LIFE" ? "EXTRA LIFE" : "DONE";
        const char* why = CantBuy(c);  // (reads the player's medkits and grenades: a byte each, any thread)
        std::string price = c == "DONE" ? "" : why && std::string(why) != "NOT ENOUGH" ? why : "$" + std::to_string(Price(c));
        ImU32 tint = c == "DONE" ? IM_COL32(200, 70, 60, 255) : gun || bought ? IM_COL32(220, 160, 60, 255)
                   : c == "HEALTH" ? IM_COL32(60, 170, 80, 255) : c == "LIFE" ? IM_COL32(90, 150, 230, 255)
                   : IM_COL32(150, 150, 160, 255);
        if (why) tint = IM_COL32(80, 82, 90, 255);
        dl->AddRectFilled(a[i], b[i], IM_COL32(40, 44, 52, 255), 14);
        if (hover == i && !why) dl->AddRectFilled(a[i], ImVec2(a[i].x + (b[i].x - a[i].x) * std::min(held, 1.0f), b[i].y), tint, 14);
        dl->AddRect(a[i], b[i], tint, 14, 0, 3);
        const ImU32 text = why ? IM_COL32(130, 132, 140, 255) : IM_COL32(245, 245, 245, 255);
        ImGui::SetWindowFontScale(scale * (label.size() > 12 ? 0.62f : label.size() > 8 ? 0.75f : 0.9f));
        ImVec2 ts = ImGui::CalcTextSize(label.c_str());
        float cy = (a[i].y + b[i].y) / 2 - (price.empty() ? 0 : 16);
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2((a[i].x + b[i].x - ts.x) / 2, cy - ts.y / 2), text, label.c_str());
        if (!price.empty()) {
            ImGui::SetWindowFontScale(scale * 0.85f);
            ImVec2 ps = ImGui::CalcTextSize(price.c_str());
            dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2((a[i].x + b[i].x - ps.x) / 2, cy + 16 + 4),
                        why ? text : IM_COL32(240, 200, 90, 255), price.c_str());
        }
    }
    if (pointing) dl->AddCircleFilled(pt, 9, IM_COL32(255, 255, 255, 220));
    if (hover >= 0 && held >= 1.0f && !CantBuy(choices[size_t(hover)])) {
        xr::Pulse(1, 0.3f, 0.03f);
        need_leave = true;
        g_picked = hover;
        LOGR("onslaught: shop choice %d picked by hand", hover);
        hover = -1;
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);
}

}  // namespace game

namespace onslaught {
bool AiWatchPush(X86Context& ctx);
bool Held(uint32_t brain);
}
// dev_onslaught_aitrace (user 2026-12-09: Onslaught's enemies idle, their controller's action +0x648 never set): the
// game's action setters (each writes [edi+0x648], found by the stores in the recompiled code; reached through tables)
// logged with who called them (the return address on the stack) and their registers, once per caller, to find what
// gives a level's enemy its first action
namespace {
bool AiTrace() {
    static const bool on = std::filesystem::exists(app::ExeDir() / "dev_onslaught_aitrace");
    return on;
}
void TraceSetter(X86Context& ctx, uint32_t fn) {
    if (!AiTrace()) return;
    static std::set<uint64_t> seen;
    const uint32_t ret = kernel::R32(ctx.esp);
    if (seen.size() > 200 || !seen.insert(uint64_t(fn) << 32 | ret).second) return;
    LOGR("onslaught: aitrace %06X from %06X (eax %08X ecx %08X esi %08X edi %08X)", fn, ret, ctx.eax, ctx.ecx, ctx.esi,
         ctx.edi);
}
}  // namespace
#define ONS_TRACE(addr)                                \
    X86_EXTERN_FUNC(__imp__sub_00##addr);              \
    X86_FUNC(sub_00##addr) {                           \
        TraceSetter(ctx, 0x##addr);                    \
        __imp__sub_00##addr(ctx, base);                \
    }
ONS_TRACE(189FC0)
ONS_TRACE(18A050)
ONS_TRACE(18A110)
ONS_TRACE(18A600)
ONS_TRACE(18A9B0)
ONS_TRACE(191500)
ONS_TRACE(191AC0)
ONS_TRACE(1923F0)
ONS_TRACE(198970)
ONS_TRACE(199D80)
ONS_TRACE(19A370)
// (headset 2026-12-10: with the allies' squad slots emptied the game made them again within 2 s) a character made by
// a spawner's descriptor, 0x1B2BC0 (stack: ?, the descriptor ([+0] its kind), 3 more; ret 0x14; 0x1B29D0 makes kinds
// 0-2, the squad mates): none of those in Onslaught unless dev_onslaught_allies keeps them (the partner's body is
// made by 0x1AF880 itself)
X86_EXTERN_FUNC(__imp__sub_001B2BC0);
X86_FUNC(sub_001B2BC0) {
    const uint32_t desc = kernel::R32(ctx.esp + 8);
    if (desc && kernel::R32(desc) <= 2 && onslaught::NoAllies()) {
        static int told = 0;
        if (told++ < 4) LOGR("onslaught: a squad mate (kind %u) not made (from %06X)", kernel::R32(desc), kernel::R32(ctx.esp));
        ctx.eax = 0;
        ctx.esp += 0x18;
        return;
    }
    __imp__sub_001B2BC0(ctx, base);
}
// the kill's score (0x1FF640: esi the player's stats, [+4] the kill's flags, 0x20 a head shot (TakeDamage 0x1E78F9);
// plain ret), called just before the death (0x205C60) it scores: the flags kept for onslaught's score
X86_EXTERN_FUNC(__imp__sub_001FF640);
X86_FUNC(sub_001FF640) {
    onslaught::KillScored(kernel::R32(ctx.esi + 4));
    __imp__sub_001FF640(ctx, base);
}
// the brain's action requests (0x1874E0: eax the action, [esp+4] the brain; its stack's count at +0x4C0, the actions'
// objects from +0x718; 0x187290 gives the top one its turn): what the game pushes, by whom
X86_EXTERN_FUNC(__imp__sub_001874E0);
X86_FUNC(sub_001874E0) {
    if (ctx.eax != 0 && onslaught::Held(kernel::R32(ctx.esp + 4))) {
        ctx.esp += 12;  // (ret 8: skipped)
        return;
    }
    if (onslaught::AiWatchPush(ctx)) {
    } else if (AiTrace()) {
        static std::set<uint64_t> seen;
        const uint32_t ret = kernel::R32(ctx.esp), brain = kernel::R32(ctx.esp + 4);
        if (seen.size() < 300 && seen.insert(uint64_t(ctx.eax) << 32 | ret).second) {
            // whose brain: the character whose controller (+0x324) sits nearest under it
            uint32_t who = 0, off = ~0u;
            const uint32_t pool = kernel::R32(0x2D1980);
            for (int i = 0; pool && i < 32; i++) {
                const uint32_t ch = pool + 0xA0 + uint32_t(i) * 0x3C0, ctl = kernel::R32(ch + 0x324);
                if (ctl && brain >= ctl && brain - ctl < off) off = brain - ctl, who = ch;
            }
            LOGR("onslaught: aipush action %u brain %08X from %06X (character %08X team %u type %u, controller +%X)",
                 ctx.eax, brain, ret, who, who ? kernel::R32(who + 0x39C) : 0, who ? kernel::R32(who + 0xC4) : 0, off);
        }
    }
    __imp__sub_001874E0(ctx, base);
}

// dev_aiwatch (user 2026-12-10: research for Onslaught's own AI, cover and searching): mission 1 played through with
// the enemies' doings logged, each line "aiw:" with the seconds since play. Every 250 ms, each enemy within 80 m whose
// current action (controller +0x648, the object and its table), its brain's stack depth (+0xED0+0x4C0), its alert
// (character +0x398, the action's +0x60) or its crouch (+0x3A1) changed, and its place every 2 s; the player's health
// and weapon state (4/8 reloading) as they change; every action pushed (0x1874E0); the Kynapse agents' work: the hide
// agent's destination (0x49BD0), the flee agent's (0x4B360), the shooter's shot (0x48A70), by caller
namespace onslaught {
namespace {
bool AiWatch() {
    static const bool on = Dev("dev_aiwatch");
    return on;
}
double WatchT() {
    static const uint64_t t0 = NowMs();
    return double(NowMs() - t0) / 1000.0;
}
// the pool slot whose controller holds this address (its brain, its agents), -1 none
int SlotOf(uint32_t ptr) {
    const uint32_t pool = R32(kPool);
    int who = -1;
    uint32_t off = ~0u;
    for (int i = 0; pool && i < 32; i++) {
        const uint32_t ch = pool + 0xA0 + uint32_t(i) * 0x3C0, ctl = R32(ch + kCharControl);
        if (ch && ptr >= ch && ptr - ch < 0x3C0) return i;
        if (ctl && ptr >= ctl && ptr - ctl < off && ptr - ctl < 0x4000) off = ptr - ctl, who = i;
    }
    return who;
}
bool Addr(uint32_t v) { return v >= 0x10000 && v < 0x8000000; }
}  // namespace

void AiWatchTick() {
    if (!AiWatch() || !InPlay()) return;
    static uint64_t last = 0;
    const uint64_t now = NowMs();
    if (now - last < 250) return;
    last = now;
    const uint32_t p = Player(), pool = R32(kPool);
    if (!p || !pool) return;
    const float* me = &G<float>(p + kCharPos);
    {
        static float hp_was = -1;
        static uint32_t ws_was = ~0u;
        const float hp = G<float>(p + kCharHealth);
        const uint32_t wc = R32(p + 0x29C), ws = wc ? R32(wc + 0xD8) : 0;
        if (hp != hp_was || ws != ws_was)
            LOGR("aiw: %.2f player hp %.0f weapon state %u at %.1f %.1f %.1f", WatchT(), double(hp), ws, double(me[0]),
                 double(me[1]), double(me[2]));
        hp_was = hp, ws_was = ws;
        // (hits taken and logged, never killed: refilled under 300)
        if (hp > 0 && hp < 300) G<float>(p + kCharHealth) = 1200.0f;
    }
    struct Seen {
        uint32_t act = ~0u, depth = ~0u, alert = ~0u, alert2 = ~0u;
        uint8_t crouch = 0xFF;
        uint64_t pos_at = 0;
        bool dumped = false;
    };
    static std::map<uint32_t, Seen> seen;
    const uint32_t mine = R32(p + kCharTeam);
    for (int i = 0; i < 32; i++) {
        const uint32_t ch = pool + 0xA0 + uint32_t(i) * 0x3C0;
        if (ch == p || R32(ch + kCharState) != 0 || !R32(ch + 0x394)) continue;
        const uint32_t team = R32(ch + kCharTeam);
        const float* at = &G<float>(ch + kCharPos);
        const float d = Dist(at, me);
        if (d > 80) continue;
        const uint32_t ctl = R32(ch + kCharControl), brain = ctl ? ctl + kBrain : 0;
        const uint32_t act = ctl ? R32(ctl + 0x648) : 0, depth = brain ? std::min(R32(brain + kBrainCount), 8u) : 0;
        // the stack (0x1874E0: ids at the brain's +0, bottom first; each id's action object at +0x718 + id * 4)
        uint32_t stack = 0;
        std::string ids;
        for (uint32_t k = 0; k < depth; k++) {
            const uint32_t id = R32(brain + k * 4);
            stack = stack * 131 + id;
            ids += (k ? "," : "") + std::to_string(id);
        }
        const uint32_t alert = R32(ch + 0x398), alert2 = Addr(act) ? R32(act + 0x60) : 0;
        const uint8_t crouch = G<uint8_t>(ch + 0x3A1);
        const uint32_t wc = R32(ch + 0x29C), ws = wc ? R32(wc + 0xD8) : 0;
        Seen& s = seen[ch];
        const bool changed = stack != s.act || ws != s.depth || alert != s.alert || alert2 != s.alert2 || crouch != s.crouch;
        if (changed || now - s.pos_at > 2000) {
            LOGR("aiw: %.2f s%d team %u type %u hp %.0f stack [%s] gun %u alert %u/%u crouch %u at %.1f %.1f %.1f d %.1f%s",
                 WatchT(), i, team, R32(ch + 0x394), double(std::min(G<float>(ch + kCharHealth), 99999.0f)), ids.c_str(), ws,
                 alert, alert2, crouch, double(at[0]), double(at[1]), double(at[2]), double(d), team == mine ? " ally" : "");
            s.pos_at = now;
        }
        if (brain && !s.dumped) {
            // each action's object, once: its table's first 8 functions (what each id does, read later)
            s.dumped = true;
            static std::set<uint32_t> told;
            for (uint32_t id = 0; id < 0x4A; id++) {
                const uint32_t o = R32(brain + 0x718 + id * 4), vt = Addr(o) ? R32(o) : 0;
                if (!vt || !told.insert(id << 24 ^ vt).second) continue;
                std::string f;
                char b[12];
                for (uint32_t k = 0; k < 8; k++) std::snprintf(b, sizeof b, " %X", R32(vt + k * 4)), f += b;
                LOGR("aiw: action %u type %u table %08X:%s", id, R32(ch + 0x394), vt, f.c_str());
            }
        }
        s.act = stack, s.depth = ws, s.alert = alert, s.alert2 = alert2, s.crouch = crouch;
    }
}

// (user 2026-12-10, headset: our run, action 0 on top, was cut within 1-2 s: an action under it switching its child,
// 0x192490, cuts the stack above itself (0x187480) and pushes its pick. While one of ours runs (3.5 s at most a
// leg) the cuts and the game's pushes on its brain are held off)
bool Held(uint32_t brain) {
    auto it = g_hold.find(brain);
    if (it == g_hold.end()) return false;
    const Hold& h = it->second;
    const bool alive = R32(h.ch + kCharState) == 0 && Name(h.ch + kCharName) == h.name && G<float>(h.ch + kCharHealth) > 0;
    if (alive && NowMs() < h.until) return true;
    if (!alive) DropRun(brain);
    g_hold.erase(it);
    return false;
}

bool AiWatchPush(X86Context& ctx) {
    if (!AiWatch()) return false;
    const uint32_t brain = kernel::R32(ctx.esp + 4);
    LOGR("aiw: %.2f push %u s%d from %06X", WatchT(), ctx.eax, SlotOf(brain), kernel::R32(ctx.esp));
    return true;
}

void AiWatchAgent(X86Context& ctx, const char* what) {
    if (!AiWatch()) return;
    static std::map<uint64_t, uint64_t> at;
    const uint32_t ret = kernel::R32(ctx.esp);
    const uint64_t key = uint64_t(ctx.ecx) << 32 | ret, now = NowMs();
    uint64_t& t = at[key];
    if (now - t < 2000) return;
    t = now;
    LOGR("aiw: %.2f %s this %08X (s%d) esi %08X (s%d) from %06X", WatchT(), what, ctx.ecx, SlotOf(ctx.ecx), ctx.esi,
         SlotOf(ctx.esi), ret);
}
}  // namespace onslaught

X86_EXTERN_FUNC(__imp__sub_00049BD0);
X86_FUNC(sub_00049BD0) {
    onslaught::AiWatchAgent(ctx, "hide");
    __imp__sub_00049BD0(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_0004B360);
X86_FUNC(sub_0004B360) {
    onslaught::AiWatchAgent(ctx, "flee");
    __imp__sub_0004B360(ctx, base);
}
X86_EXTERN_FUNC(__imp__sub_00048A70);
X86_FUNC(sub_00048A70) {
    onslaught::AiWatchAgent(ctx, "shoot");
    __imp__sub_00048A70(ctx, base);
}

// 0x187480: the brain (esi) cut above an index (eax); held off while one of ours runs (onslaught::Held)
X86_EXTERN_FUNC(__imp__sub_00187480);
X86_FUNC(sub_00187480) {
    if (onslaught::Held(ctx.esi)) {
        ctx.esp += 4;
        return;
    }
    __imp__sub_00187480(ctx, base);
}
