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
#include "game/onslaught.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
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
#include "game/coop_life.h"
#include "game/coop_npcs.h"
#include "game/coop_world.h"
#include "game/layout.h"
#include "kernel/memory.h"
#include "xdk/hle.h"
#include "xr.h"

using namespace kernel;
using layout::kWorld;
using layout::kWorldPlayer;

namespace weapons {
bool GiveCode(X86Context& ctx, const std::string& code);  // weapons.cpp
bool EnsureGunModel(X86Context& ctx, const std::string& code);
std::string HeldCode();
}  // namespace weapons
namespace game {
void TestEvent(const std::string& name);  // vr_totest.cpp
}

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

// the stand-ins for other missions' enemies (they can't be loaded here: ENDLESS.md, Needs)
struct Kind {
    const char* label;
    const char* gun;  // its code, nullptr: the spawner's own
    float health;     // times the spawner's
    int from_wave, max_alive;
    float weight, per_wave;  // its chance's weight, and the more each wave after its first
    bool far;                // likes the far spawners
    int points;              // its kill's score (user 2026-12-10: the tougher, the more)
};
constexpr Kind kKinds[] = {
    {"rifleman", nullptr, 1.0f, 1, 99, 10.0f, 0.0f, false, 100},
    {"shotgunner", "SHG", 1.6f, 3, 4, 2.0f, 0.6f, false, 150},
    {"sniper", "SNR", 1.0f, 4, 2, 1.5f, 0.2f, true, 200},
    {"machine gunner", "HVY", 2.5f, 5, 2, 1.0f, 0.35f, false, 250},
    {"rocketeer", "RPG", 1.3f, 7, 1, 0.8f, 0.15f, true, 300},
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
    int kind = 0;
    Role role = Role::Cover;
    Order order = Order::None;
    float goal[3] = {}, last_at[3] = {}, hp_was = 0;
    uint64_t seen_at = 0, hit_at = 0, order_at = 0, moved_at = 0, crouch_at = 0, think_at = 0, rest_until = 0;
    bool sees = false, arrived = false;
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

// the level's enemy spawners (descriptor kind 3-9)
std::vector<uint32_t> EnemySpawners() {
    std::vector<uint32_t> out;
    uint32_t mgr = R32(kLogic);
    if (!mgr) return out;
    for (uint32_t list = 0; list < 2; list++) {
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
uint32_t PickSpawner(X86Context& ctx, const float* feet, bool far) {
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
        {
            float d = Dist(at, feet);
            weight = far ? (d < 25 ? 0.5f : d < 80 ? 5.0f : 0.5f)
                         : (d < 45 ? 8.0f : d < 70 ? 2.0f : d < 110 ? 0.3f : 0.05f);
        }
        w.push_back({s, weight});
        sum += weight;
    }
    if (w.empty() || sum <= 0) return 0;
    float r = std::uniform_real_distribution<float>(0, sum)(g_rng);
    for (auto& [s, x] : w) {
        if (r < x) return s;
        r -= x;
    }
    return w.back().first;
}

int PickKind(int wave) {
    int alive[kKindCount] = {};
    for (const Foe& f : g_foes)
        if (Alive(f)) alive[f.kind]++;
    float weights[kKindCount] = {}, sum = 0;
    for (int k = 0; k < kKindCount; k++) {
        const Kind& kd = kKinds[k];
        if (wave < kd.from_wave || alive[k] >= kd.max_alive) continue;
        weights[k] = kd.weight + kd.per_wave * float(wave - kd.from_wave);
        sum += weights[k];
    }
    float r = std::uniform_real_distribution<float>(0, std::max(sum, 1e-3f))(g_rng);
    for (int k = 0; k < kKindCount; k++) {
        if (r < weights[k]) return k;
        r -= weights[k];
    }
    return 0;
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

void Alert(X86Context& ctx, uint32_t ch) {
    static constexpr hle::Map kMap = hle::Make({hle::eax, hle::stack});
    // (idle, no action: brought in where it sees the player, else turned to it)
    if (const uint32_t ctl = R32(ch + kCharControl); ctl && !R32(ctl + 0x648) && !BringIn(ctx, ch)) FacePlayer(ctx, ch);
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
bool FindCover(X86Context& ctx, const Foe& f, const float* eye, float* out) {
    const float* at = &G<float>(f.ch + kCharPos);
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
void Think(X86Context& ctx, Foe& f, uint64_t now) {
    // (on since 2026-12-10, user: the spawns hidden from every player need it to come and find them;
    // dev_onslaught_noai leaves the game's own AI alone)
    static const bool off = Dev2("dev_onslaught_noai");
    const uint32_t p = Player();
    if (off || !p || !R32(f.ch + kCharControl)) return;
    const float* at = &G<float>(f.ch + kCharPos);
    const float* pl = &G<float>(p + kCharPos);
    const float eye[3] = {pl[0], pl[1] + 1.6f, pl[2]}, head[3] = {at[0], at[1] + 1.6f, at[2]};
    const float d = Dist(at, pl);
    // seen: the game's own perception has a target (controller +0x280, -1 none: its root action 34 fights then,
    // 0x19C0E0), or a clear line within 60 m; heard: the player firing within 35 m
    const uint32_t ctl = R32(f.ch + kCharControl);
    const bool engaged = R32(ctl + 0x280) != 0xFFFFFFFFu;
    f.sees = engaged || (d < 60.0f && ClearLine(ctx, head, eye));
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
            const uint32_t st = R32(ctl + 0x850);
            if (st == 2 || st == 3) f.rest_until = now + 3000;
            f.order = Order::None;
        }
        if (engaged && running && (f.order == Order::Search || now - f.order_at > 4000)) {
            Arrive(f);
            f.order = Order::None;
        }
    }
    float to[3];
    if (now < f.rest_until) return;
    // 1. the player weak: the rushers (and anyone within 15 m who sees it) close in
    if (PlayerWeak(p) && (f.role == Role::Rush || (f.sees && d < 25.0f)) && d > 4.0f) {
        if (f.order != Order::Rush || now - f.order_at > 1500) {
            const float k = 3.0f / d;
            const float c[3] = {pl[0] + (at[0] - pl[0]) * k, pl[1], pl[2] + (at[2] - pl[2]) * k};
            MoveTo(ctx, f, c, Order::Rush);
        }
        return;
    }
    // 2. not seen for 1.5 s: search, the last known place first, then round it
    if (!f.sees && now - f.seen_at > 1500) {
        const bool known = g_known_at && now - g_known_at < 45000;
        const float* target = known ? g_known : pl;  // (nothing known: toward the player's part of the map)
        if (f.order != Order::Search || f.arrived || now - f.order_at > 12000) {
            if (f.order == Order::Search && f.arrived && AroundPoint(ctx, target, to)) MoveTo(ctx, f, to, Order::Search);
            else if (known) MoveTo(ctx, f, target, Order::Search);
            else if (AroundPoint(ctx, target, to)) MoveTo(ctx, f, to, Order::Search);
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
        if (ch == p || R32(ch + kCharState) != 0 || !R32(ch + 0x394) || R32(ch + kCharTeam) != mine ||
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
        LOGR("onslaught: the level's ally %08X (type %u) taken out (%d squad slots emptied)", ch, R32(ch + 0x394), slots);
    }
}

// one enemy made: a random spawner's, of a kind for this wave
bool SpawnOne(X86Context& ctx, int wave) {
    uint32_t p = Player();
    if (!p) return false;
    const float* feet = &G<float>(p + kCharPos);
    int kind = PickKind(wave);
    const Kind& kd = kKinds[kind];
    uint32_t s = PickSpawner(ctx, feet, kd.far);
    if (!s) {
        static uint64_t told = 0;
        if (NowMs() - told > 5000) told = NowMs(), LOGR("onslaught: no spawner free (%zu enemy spawners)", EnemySpawners().size());
        return false;
    }
    uint64_t name = Name(s + kSpawnerName);
    uint32_t old_lo = R32(s + kSpawnerGun), old_hi = R32(s + kSpawnerGun + 4);
    bool armed = false;
    if (kd.gun && weapons::EnsureGunModel(ctx, kd.gun)) {
        uint64_t key = GunKey(kd.gun);
        W32(s + kSpawnerGun, uint32_t(key)), W32(s + kSpawnerGun + 4, uint32_t(key >> 32));
        armed = true;
    }
    static constexpr hle::Map kSpawnMap = hle::Make({hle::esi});
    bool made = (hle::Call(ctx, kSpawn, kSpawnMap, {s}) & 0xFF) != 0;
    W32(s + kSpawnerGun, old_lo), W32(s + kSpawnerGun + 4, old_hi);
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
    float tough = kd.health * std::min(2.0f, 1.0f + 0.05f * float(wave - 1));
    G<float>(ch + kCharHealth) *= tough;
    const float* at = &G<float>(ch + kCharPos);
    g_spawner_at[name] = {at[0], at[1], at[2]};
    Foe f;
    f.ch = ch, f.spawner = s, f.name = name, f.kind = kind;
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
    BringIn(ctx, ch);
    Alert(ctx, ch);
    LOGR("onslaught: wave %d #%d a %s%s (class %u, health %.0f) from %016llX at %.1f %.1f %.1f, %.0f m away", wave,
         g_made + 1, kd.label, kd.gun && !armed ? " (its gun unloaded: the spawner's own)" : "",
         R32(R32(s + kSpawnerDesc)), double(G<float>(ch + kCharHealth)), (unsigned long long)name, double(at[0]),
         double(at[1]), double(at[2]), double(Dist(at, feet)));
    return true;
}

int WaveTotal(int wave) { return std::min(kWaveMax, 4 + 2 * (wave - 1)); }
int WaveAlive(int wave) { return std::min(kMaxAlive, 2 + wave); }

void StartWave(int wave) {
    g_wave = wave;
    g_total = WaveTotal(wave);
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

// the first frame of play: where the mission starts
void Start() {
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

void WaveTick(X86Context& ctx, uint64_t now) {
    uint32_t p = Player();
    if (!p) return;
    g_cover_this_tick = 0;
    if (now - g_play_at < 20000) {
        // (the level's allies may come in with its first units: taken out over the first 20 s)
        static uint64_t dropped = 0;
        if (now - dropped > 2000) dropped = now, DropAllies(ctx);
    }
    const float* feet = &G<float>(p + kCharPos);
    // our enemies: deaths counted, the far ones kept hunting, the lost ones let go for another
    for (auto it = g_foes.begin(); it != g_foes.end();) {
        Foe& f = *it;
        if (!Alive(f) || G<float>(f.ch + kCharHealth) <= 0) {
            if (const uint32_t ctl = R32(f.ch + kCharControl); ctl && g_hold.erase(ctl + kBrain)) DropRun(ctl + kBrain);
            g_killed++;
            LOGR("onslaught: wave %d: a %s down (%d of %d)", g_wave.load(), kKinds[f.kind].label, g_killed, g_total);
            Award(f);
            it = g_foes.erase(it);
            continue;
        }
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
        if (now - f.near_at > kLostMs && !kKinds[f.kind].far && !SeenByAny(ctx, &G<float>(f.ch + kCharPos))) {
            LOGR("onslaught: a %s %.0f m off for %llu s: let go, another made", kKinds[f.kind].label, double(d),
                 (unsigned long long)(kLostMs / 1000));
            if (const uint32_t ctl = R32(f.ch + kCharControl); ctl && g_hold.erase(ctl + kBrain)) DropRun(ctl + kBrain);
            static constexpr hle::Map kReleaseMap = hle::Make({hle::stack, hle::stack});
            hle::Call(ctx, kRelease, kReleaseMap, {R32(kPool), f.ch});
            g_made--;
            it = g_foes.erase(it);
            continue;
        }
        ++it;
    }
    g_left = g_total - g_killed;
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
        int pick = g_picked.exchange(-1);
        // dev_onslaught_prize_<n>: choice n bought 3 s in, the shop closed 3 s after
        static int dev_step = 0;
        static uint64_t dev_phase = 0;
        if (dev_phase != g_phase_at) dev_phase = g_phase_at, dev_step = 0;
        if (pick < 0 && DevPrize() >= 0 && dev_step == 0 && now - g_phase_at > 3000) pick = DevPrize(), dev_step = 1;
        else if (pick < 0 && DevPrize() >= 0 && dev_step == 1 && now - g_phase_at > 6000) pick = 7, dev_step = 2;
        if (pick < 0 && (now - g_phase_at > kPrizeTimeoutMs || !xr::Stereo() && now - g_phase_at > 20000)) pick = 7;
        if (pick >= 0 && TakePrize(ctx, pick)) SetPhase(Phase::Break);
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

void SetRequested(bool on) {
    g_requested = on;
    LOGR("onslaught: %s for the next load", on ? "asked" : "off");
}

bool Requested() {
    static const bool dev = Dev("dev_onslaught");
    // the ragdoll test build (its files folder named so, as ragdoll.cpp's Enabled): mission 1 is always onslaught's
    static const bool test_build = app::ExeDir().string().find("blackquest.ragdoll") != std::string::npos &&
                                   !Dev("dev_onslaught_off");  // (the test build's mission 1 as it is)
    return g_requested || dev || test_build;
}

bool Available(int level) { return level == 0; }

bool Active() { return g_active; }

void Status(int& wave, int& left, int& lives, bool& over) {
    wave = g_wave, left = g_left, lives = g_lives, over = g_over;
}

bool BlockSpawners() { return g_active; }

bool BlockScript() { return g_active; }

bool Finishing() { return g_active && g_finishing; }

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
    if (!g_active) return "onslaught not active";
    if (what == "spawn") {
        if (g_wave == 0) StartWave(1);
        if (!SpawnOne(ctx, std::max(1, g_wave.load()))) return "not made";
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
           std::to_string(g_melees.load()) + " wave " + std::to_string(g_wave.load());
}

bool NoAllies() {
    static const bool keep = Dev2("dev_onslaught_allies");
    return g_active && !keep;
}

// every death held (user 2026-12-10): the last life's ends in the end page (Finish)
bool HoldDeath() { return g_active && PlayerDown() && !g_finishing; }

void BeforeLogic(uint32_t mgr) {
    static const bool keep = Dev("dev_onslaught_keep_triggers");  // (to compare: the level's triggers left armed)
    if (!g_active || !mgr || keep) return;
    // the level's triggers disarmed (its script's way in), each tick: a script may arm one again
    for (uint32_t list = 0; list < 2; list++) {
        uint32_t n = G<uint16_t>(mgr + list * 2), triggers = R32(mgr + 0x48 + list * 4);
        for (uint32_t i = 0; triggers && i < n && i < 8192; i++) {
            uint32_t t = R32(triggers + i * 4);
            if (!t || !G<uint8_t>(t + kTriggerArmed) || R32(t + kTriggerMode) == 4) continue;
            bool look = false;
            uint32_t outs = R32(t + 0x10), k = G<uint8_t>(t + 0x14);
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
    bool want = Requested() && Available(Level()) && InPlay();
    if (want && !g_active) {
        g_active = true;
        g_started = false;
    }
    if (!g_active) return;
    if (!InPlay()) return;  // paused, a menu, loading: all waits
    uint64_t now = NowMs();
    if (!g_started) Start();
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
        if (coop::OnslaughtHostScore(score, kills)) g_score = score, g_kills = kills;
    }
    const bool all_out = g_down && g_lives == 0 && coop::OnslaughtPartnersOut();
    if (!g_over && (from_host ? host_over : all_out)) {
        g_over = true, g_over_at = now;
        SetPhase(Phase::Over);
        Hint("GAME OVER AT WAVE " + std::to_string(g_wave.load()) + ": SCORE " + std::to_string(Score()));
        game::TestEvent("onslaught_game_over");
        LOGR("onslaught: game over at wave %d%s: score %d, kills %d", g_wave.load(), from_host ? " (the host's)" : "",
             Score(), Kills());
    }
    if (!down && g_down && !g_over) g_down = false;  // up some other way (co-op's revive)
    if (g_down && !g_over && g_lives > 0 && now - g_down_at > kRespawnMs) Respawn(ctx);
    // (user 2026-12-10) over, won or lost: the end page, its title the kills and the score (Text)
    if (g_over && !g_finishing && now - g_over_at > kEndMs) Finish(ctx);
    if (g_over || !RunsWaves()) return;
    WaveTick(ctx, now);
}

void LevelReset() {
    if (g_active) LOGR("onslaught: the level loads again: reached wave %d", g_wave.load());
    g_active = false;
    g_started = false;
    g_foes.clear();
    g_spawner_at.clear();
    g_refused.clear();
    g_hints.clear();
    g_down = false;
    g_over = false;
    g_prize_up = false;
    g_wave = 0, g_left = 0, g_lives = kLives;
    g_deaths.clear();
    g_finishing = false;  // (the end page closed: restart or quit)
    g_disarmed = 0;
    g_known_at = 0;
    g_hold.clear();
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
    if (!Requested() || (R32(kWorld) && !Available(Level()))) return 0;
    // the loading screen (user 2026-12-10: as the mode): its tips ("black intel: ...") one line of onslaught's, and
    // the ids it asks for logged (to find the rest of its lines)
    if (!InPlay() && !g_finishing) {
        static std::set<uint32_t> asked;
        if (asked.size() < 60 && asked.insert(id).second)
            LOGR("onslaught: loading text %08X asked: \"%.60s\"", id, original ? static_cast<const char*>(HostPtr(original)) : "");
        if (original && std::strncmp(static_cast<const char*>(HostPtr(original)), "black intel", 11) == 0) {
            static uint32_t tip = 0;
            if (!tip) {
                static const char kTip[] = "onslaught: survive the waves. after every 3rd wave, the shop: change your loadout or heal";
                tip = mem::AllocSystem(128);
                if (tip) std::memset(HostPtr(tip), 0, 128), std::memcpy(HostPtr(tip), kTip, sizeof kTip - 1);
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
    const char* text = id == kDaysEarlier ? "onslaught" : id == kTime ? "23:40hrs" : id == kFindShotgun ? "survive the waves" : nullptr;
    if (!text) return 0;
    // in guest memory once each, 128 bytes at least: the hud's message box copies 127 (prompts.cpp)
    static std::unordered_map<uint32_t, uint32_t> copies;
    auto [it, made] = copies.try_emplace(id, 0);
    if (made) {
        it->second = mem::AllocSystem(128);
        if (it->second) {
            std::memset(HostPtr(it->second), 0, 128);
            std::memcpy(HostPtr(it->second), text, std::strlen(text));
        }
        LOGR("onslaught: string %08X is \"%s\"", id, text);
    }
    return it->second;
}

}  // namespace onslaught

namespace game {

using namespace onslaught;

float OnslaughtNight() {
    // (user 2026-12-10: the loading screen after quitting flickered: the night stayed on while Active() outlived play)
    if (!onslaught::Active() || !InPlay()) return 0.0f;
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

float OnslaughtNightTint() { return 0.8f; }  // (mostly the moon's blue: was 0.55)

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
bool OnslaughtCash() { return RunsWaves(); }  // (a joining co-op copy has none)

// ons_hud.cpp's numbers (game thread, in the hud's draw): false when onslaught isn't on; cash -1 none
bool OnslaughtHudLines(int& score, int& cash, int& lives, int& wave, int& waves, int& enemies) {
    if (!onslaught::Active()) return false;
    score = Score(), cash = RunsWaves() ? g_cash.load() : -1, lives = g_lives, wave = g_wave, waves = g_waves;
    enemies = std::max(0, g_left.load());
    return true;
}
void OnslaughtScoreLine(std::string& score, std::string& award) {
    score = "SCORE " + std::to_string(Score());
    if (RunsWaves()) score += "   $" + std::to_string(g_cash.load());
    std::lock_guard lock(g_prize_lock);
    award = NowMs() - g_award_at < 2500 ? g_award : std::string();
}

// the lives left, for the hud's strip under the health (render thread)
int OnslaughtLives() { return onslaught::Active() && !OnslaughtGameFont() ? g_lives.load() : -1; }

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
