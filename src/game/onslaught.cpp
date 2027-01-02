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
#include <bit>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <thread>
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
#include "game/coop_shots.h"
#include "game/coop_world.h"
#include "game/layout.h"
#include "game/ons_ai.h"
#include "kernel/disc.h"
#include "sound/host_voice.h"
#include "game/range_extra.h"
#include "game/range_models.h"
#include "game/range_objects.h"
#include "game/range_props.h"
#include "game/vr_cards.h"
#include "game/vr_dual.h"
namespace game { bool VrGunAway(); }  // vr_grenade.cpp
namespace game { bool VrHandAxesWorld(int hand, float* pos, float* right, float* up, float* fwd); }  // vr_gun.cpp
namespace game { int EspNearest(const float* from, float (*at)[3], float* dist, int most); }  // esp.cpp
#include "kernel/memory.h"
#include "xdk/hle.h"
#include "xr.h"

using namespace kernel;
using layout::kWorld;
using layout::kWorldPlayer;

namespace weapons {
bool GiveCode(X86Context& ctx, const std::string& code);  // weapons.cpp
bool GiveAs(X86Context& ctx, const std::string& code, bool suppressed);
bool InTable(const std::string& code);
bool CarriedSuppressed(const std::string& code);
bool DevSwap();
uint32_t InvBusy();
bool DiscFile(const std::string& path, std::vector<uint8_t>& out);
int HeldType(int& size);
bool RequestSuppressorAnim(bool attach);
bool EnsureGunModel(X86Context& ctx, const std::string& code);
bool HasGunModel(X86Context& ctx, const std::string& code);
void KeepSlots(int n);  // (0: as ever)
std::string HeldCode();
uint32_t HeldWeapon();
std::vector<std::string> CarriedCodes();
bool OnlyHeld(X86Context& ctx, int magazines);
int RackExtra(X86Context& ctx, const char* what, const float* m);  // the game's own medkit ("med") or grenades ("hgr")
int RackGun(X86Context& ctx, const std::string& code, const float* m, int keep);  // a gun laid as a pickup, held there
bool EnsureGunModels(X86Context& ctx, const std::vector<std::string>& codes, const char* must = nullptr);
bool RackHolds(int rec, const float* m);
void RackClear(int rec);
void RackReclaim(X86Context& ctx);
int RackRoom(X86Context& ctx, const float* from, int want, uint64_t keep);
int ClearMapPickups(X86Context& ctx, bool keep_shotguns);
void RackSpares();
}  // namespace weapons
namespace game {
void VrMagSoundsLoad();  // vr_magsound.cpp
void TestEvent(const std::string& name);  // vr_totest.cpp
}

namespace game {
void VrFace(float yaw);  // vr_body.cpp
bool VrHandWorld(int hand, float* pos, float* vel);  // vr_gun.cpp
bool VrShellGun();                                   // vr_reload.cpp
int VrMagState();
void VrKnockMag();                                   // the magazine out of the gun, by a hit
float OnslaughtNight();
bool VrRackOwed();
void VrMagSoundAt(const float* at, float pitch, float volume);  // vr_magsound.cpp
enum class BoxClip { Touch, Creak, Slam, Squeak };
void VrBoxSoundAt(const float* at, BoxClip clip, float volume);
void VrWaveSound();
}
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
constexpr uint64_t kReadyMs = 30000;  // from play: the first wave by itself, or as soon as the player fires
constexpr uint64_t kShieldMs = 3000;  // back up: no harm taken this long, or till the first shot
constexpr uint64_t kDryMs = 20000;    // a wave with none alive and none to be made this long is cut short
constexpr float kSafeDist = 25.0f;    // back up this far from any enemy
constexpr uint64_t kBreakMs = 9000;
constexpr uint64_t kSpawnGapMs = 1300;
constexpr uint64_t kRespawnMs = 4500;     // dead, then up again at the start
constexpr uint64_t kPrizeTimeoutMs = 60000;
constexpr uint64_t kLostMs = 50000;  // an enemy never within kNear of the player this long is let go, the same kind made again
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
    // the player's shadow (user 2026-12-22, a surprise): only by its card (2026-12-29; was each 5th wave too), never picked
    {"shadow", 9, false, "ASR", 3.0f, 9999, 1, 0, 0, false, 1000},
    // the BOUNTY HUNTER's card's, the elite's ways (AiKind), after the one who drew it alone
    {"bounty hunter", 9, false, "ASR", 5.0f, 9999, 1, 0, 0, false, 500},
};
constexpr int kKindCount = int(sizeof(kKinds) / sizeof(kKinds[0]));

// the score (user 2026-12-10): a kill its kind's points, a head shot's twice them, a melee kill's two and a half
// times (the riskier); each wave cleared 50 a wave reached. The points earned are also cash for the shop, every 3rd
// wave; spending takes from the cash, never the score. The waves to win by the mission's difficulty (user 2026-12-10:
// easy 9, normal 15, hard 21, black ops until death, 0); each won unlocks the next (Opt().onslaught_won, a bit each)
constexpr int kHeadshotPct = 200, kMeleePct = 250, kWaveBonus = 50;
constexpr uint32_t kGameDifficulty = 0x2014C;  // game+: 0 easy .. 3 black ops (coop.cpp LoadMission)
int g_waves = 10, g_difficulty = 0;  // this run's (Start)
// (user 2026-12-29) the waves are the player's pick, 5 to 25 (black ops: no end); the difficulty is in the cards, the pay and
// the medkits for sale. kPayPct: what kills and waves pay (halved 2026-12-30: 33000 unspent by wave 10); kMedkitEvery: the box has a medkit one wave in so many
constexpr int kPayPct[4] = {62, 50, 40, 50}, kMedkitEvery[4] = {1, 3, 5, 3}, kUnlockWaves = 10;
// (user: silently) the good guns come up in the box a little more on the harder ones
constexpr float kBoxLuck[4] = {1, 1.2f, 1.4f, 1.2f};
constexpr uint64_t kEndMs = 5000;  // the game over's hint, then the end page
// the waves' cards (2026-12-29): from wave 4 one drawn from a shuffled deck, never the same twice running; the shadow's
// waves (each 5th) keep theirs. of, alive: times the wave's own total, and how many at once at most
enum Card { kNoCard, kSnipers, kRush, kNightFalls, kRockets, kHunted, kPlain, kCards };
struct CardOf { const char* name; int from; float of; int alive; };
constexpr CardOf kCardOf[kCards] = {{"", 1, 1, 99}, {"SNIPERS", 4, 0.5f, 6}, {"RUSH", 4, 0.8f, 99}, {"NIGHT FALLS", 4, 1, 99},
                                    {"ROCKETS", 6, 0.65f, 8}, {"HUNTED", 7, 0, 8}, {"", 4, 1, 99}};
std::atomic<int> g_card{0};
std::vector<int> g_deck;
int g_last_card = 0, g_next_card = -1, g_day_look = -1;  // (g_next_card: a test's; g_day_look: the light NIGHT FALLS took)
// the buff cards on now, a bit each (Buff), and the drawbacks above them (Curse): ons_cards.inc
struct CardInfo { const char* name; int rarity, waves; };  // (0 a number card .. 3 the joker; waves 0: the run's, or at once)
std::atomic<uint64_t> g_fx{0};
std::atomic<uint64_t> g_shared{0};  // the enemies' ones, every player's (user 2026-12-29: they count for everyone)
int g_drawn_shadow = 0;  // the wave the card's shadow came in
int g_hunter_wave = 0;   // and the bounty hunter
constexpr int kHunterKind = 9, kHunterPays = 2000;
std::unordered_set<uint32_t> g_hunters;  // on this copy
int AiKind(int kind) { return kind == kHunterKind ? 7 : kind; }  // (the elite's way)
std::atomic<uint64_t> g_big_until{0};    // BIG GAME's shot in the air
std::atomic<bool> g_suited{false}, g_cursed_flap{false};  // the hands on the flap: three of a suit, three drawbacks
std::atomic<uint64_t> g_slow_until{0}, g_flash_at{0}, g_boom_until{0};
struct BoomAt { float at[3]; uint64_t when; bool grenade; };
std::vector<BoomAt> g_booms;             // to go off (the copy that runs the waves)
bool Twice(int card);                    // DEAD MAN'S HAND or three of a suit: that card does twice as much
float SoftFactor();
void Earn(int pays);                     // (ons_coop.inc)
int CoopLevel(int card);
bool HotOne(uint32_t player);
void AdrenalineOn(int level);
uint64_t HelpNeed();
uint64_t MyPairs();
void CoopReset(bool run);
void CoopCards(X86Context& ctx, uint64_t now);
void BoomTick(X86Context& ctx, uint64_t now);
void CardKill(bool melee);
void HunterDown(bool mine);
bool MedkitWave(int wave);
int BoxPrice();
std::atomic<float> g_armor{0};  // BODY ARMOR's, on top of the health
std::atomic<int> g_quick_shots{0};
std::atomic<uint64_t> g_quick_until{0};
int g_healths = 0, g_spent_on_box = 0;
bool AnyFx(int bit);  // (any player's)
void CardsReset(bool run = false);
constexpr int kHeadStartCash = 2500;  // started at wave 5: about what four waves bring
std::atomic<int> g_start_wave{1};
// down in co-op, a partner's hand can still get it up (ons_director.inc)
bool g_fallen = false;
int g_out_wave = 0;
uint32_t g_help = 0;
uint64_t g_help_ms = 0, g_help_pulse = 0;
std::atomic<int> g_look_was{-1};
std::atomic<uint64_t> g_look_at{0};
constexpr uint64_t kLookFadeMs = 6000;
constexpr int kHealthPrice = 300, kHealthMore = 100;  // one health pack, dearer each time in a run
constexpr int kGrenadesPrice = 250;  // two grenades
constexpr int kGrenadesMax = 9;
constexpr int kLivesMax = 9;
const char* GunName(const std::string& code) {
    static const std::unordered_map<std::string, const char*> names = {
        {"GK1", "GLOCK"}, {"MGN", "MAGNUM"}, {"M16", "M16"},      {"MP1", "MP5"},
        {"P90", "P90"},   {"RM1", "REMINGTON 870"}, {"SM3", "MAC-10"}, {"GRL", "GRENADE LAUNCHER"},
        {"SHG", "SPAS 12"}, {"SNR", "WALTHER 2000"}, {"RPG", "RPG"}, {"PST", "PISTOL"}, {"PS5", "PISTOL"},
        {"GK5", "GLOCK"}, {"MG5", "MAGNUM"}, {"SMG", "UZI"}, {"SM5", "UZI"}, {"MC5", "MAC-10"}, {"MP5", "MP5"}, {"P95", "P90"},
        {"AK1", "AK-47"}, {"AK5", "AK-47"}, {"ASR", "G36C"}, {"AS5", "G36C"}, {"M45", "M16"}, {"BNS", "M16 + M203"},
        {"SH5", "SPAS 12"}, {"RM5", "REMINGTON 870"}, {"SN5", "WALTHER 2000"}, {"HVY", "M249"}, {"HV5", "M249"}};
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
    uint64_t shift_at = 0;  // the last try at moving it out of a place it can't get on from
    int shifts = 0;         // tries that found no place
    uint64_t nested_at = 0; float nest[3] = {};
    uint64_t dry_at = 0, nest_look = 0;             // up high with nobody in sight since (ons_nests.inc)
    uint64_t depth_look = 0, pit_at = 0; int deep = 0; float depth_at[3] = {};  // under the ground, or down where nobody sees it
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
bool g_indoor = false;  // the arena has no spawner place under open sky: its fights are inside
std::atomic<bool> g_ready{false};         // the player fired: the first wave may come
std::atomic<uint64_t> g_shield_until{0};  // just back up (kShieldMs)
std::atomic<int> g_shop_secs{0};          // the shop's seconds left, on its card
uint64_t g_tick_ms = 0, g_run_id = 0, g_last_made = 0;
std::map<std::string, int> g_gun_kills;  // this run's, by the gun held
bool g_new_best = false;                 // this run beat a best that was there
int g_run_secs = 0;                      // how long it lasted
uint64_t g_dry_ms = 0;  // how long the wave has had none alive and more to come
uint64_t g_last_tick = 0, g_run_at = 0;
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

// the unit in play: its section, 1 the level's first
int Here() {
    const uint32_t world = R32(kWorld);
    return world ? std::max(1, int(R32(world + 0x5AF0))) : 1;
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
void HintNow(const std::string& text) { g_hints.clear(), Hint(text); }  // (those waiting are out of date)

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

uint32_t PickSpawner(X86Context& ctx, const float* feet, bool far, bool seen_ok = false) {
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
        // (seen_ok, 2026-12-29: one moved to an unseen place the same tick, before it's ever drawn: SpawnOne)
        if (!seen_ok && (!at || SeenByAny(ctx, at))) continue;
        if (at) {
            float d = Dist(at, feet);
            weight = far ? (d < 25 ? 0.5f : d < 80 ? 5.0f : 0.5f)
                         : (d < 45 ? 8.0f : d < 70 ? 2.0f : d < 110 ? 0.3f : 0.05f);
        }
        if (at && !g_groups.empty()) weight *= Flat(at, g_groups[g_group_next % g_groups.size()].data()) < 30.0f ? 12.0f : 0.15f;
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
// how much more of a kind a card's wave has (0 none), and how many at once: -1 the kind's own
float CardWants(int k) {
    static constexpr float kWants[kCards][9] = {{1, 1, 1, 1, 1, 1, 1, 1, 1}, {0.5f, 0, 12, 0, 0, 0.6f, 0, 0, 0}, {0.1f, 8, 0, 0, 0, 0.2f, 6, 0, 0},
                                                {1, 1, 1, 1, 1, 1, 1, 1, 1}, {0.6f, 0, 0, 0.3f, 14, 1.2f, 0, 0, 0}, {0, 0, 0, 0, 0, 0.001f, 0, 10, 0}, {1, 1, 1, 1, 1, 1, 1, 1, 1}};
    return kWants[g_card][k];
}
int CardMost(int k) {
    switch (g_card) {
    case kSnipers: return k == 2 ? 4 : -1;
    case kRush: return k == 1 ? 7 : k == 6 ? 3 : -1;
    case kRockets: return k == 4 ? 2 : -1;
    case kHunted: return k == 7 || k == 5 ? 8 : -1;
    default: return -1;
    }
}
int PickKind(int wave) {
    int alive[kKindCount] = {};
    for (const Foe& f : g_foes)
        if (Alive(f)) alive[f.kind]++;
    float weights[kKindCount] = {}, sum = 0;
    for (int k = 0; k < kKindCount; k++) {
        const Kind& kd = kKinds[k];
        const int most = CardMost(k);
        if ((most < 0 && wave < kd.from_wave) || alive[k] >= (most < 0 ? kd.max_alive : most)) continue;
        if (kd.only && !coop::npcs::ClassReady(kd.cls)) continue;
        weights[k] = (kd.weight + kd.per_wave * float(wave - kd.from_wave)) * ai::Want(k) * CardWants(k);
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

// the first of the static world from a down (or anywhere) to b: its height, false: nothing
bool GroundOn(X86Context& ctx, const float* a, const float* b, float& y) {
    const uint32_t world = R32(layout::kWorld);
    if (!world) return false;
    static uint32_t rb = 0;
    if (!rb) rb = mem::AllocSystem(256, 16);
    std::memset(HostPtr(rb), 0, 256);
    std::memcpy(HostPtr(rb), a, 12), std::memcpy(HostPtr(rb + 16), b, 12);
    static constexpr hle::Map kMap = hle::Make({hle::eax, hle::ecx, hle::stack, hle::stack, hle::stack, hle::stack, hle::stack});
    if (!(hle::Call(ctx, 0x1DAFF0, kMap, {rb, rb + 16, world, 1, 0, 0, rb + 32}) & 0xFF)) return false;
    y = G<float>(rb + 32 + 4);
    return true;
}
// a place under the ground: the world's faces are met from their front alone, so from down there the way up is clear, and
// from high over it the ground comes first. (Under a roof the way up isn't clear)
bool BuriedAt(X86Context& ctx, const float* p) {
    float y;
    const float a[3] = {p[0], p[1] + 1.0f, p[2]}, up[3] = {p[0], p[1] + 30.0f, p[2]};
    return ClearLine(ctx, a, up) && GroundOn(ctx, up, p, y) && y > p[1] + 1.9f;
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
        // (nor in onslaught before its first wave, 2026-12-29: the Foundry starts with six of the enemy's, uncounted, who held
        // the room of the wave's own: 6 alive at once, not 10)
        const bool all = range::Active() || (RunsWaves() && g_wave == 0 && g_foes.empty());
        if (ch == p || R32(ch + kCharState) != 0 || !R32(ch + 0x394) || (R32(ch + kCharTeam) != mine && !all) || coop::npcs::IsBody(ch))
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
float g_radar_at[7][3], g_radar_dist[7];  // the RADAR card's, the same way
int g_radar_n = 0;
uint64_t g_radar_set = 0;
std::vector<std::array<float, 3>> g_trail;  // where the player has stood, every 4 m (and the start)
void Trail(const float* feet) {
    if (!g_trail.empty() && Dist(g_trail.back().data(), feet) < 4.0f) return;
    for (const auto& t : g_trail)
        if (Dist(t.data(), feet) < 3.0f) return;
    if (g_trail.size() >= 600) g_trail.erase(g_trail.begin());
    g_trail.push_back({feet[0], feet[1], feet[2]});
}
bool Outdoors(X86Context& ctx, const float* p);
bool InArena(const float* p, float in) { return !g_anywhere || !g_center_set || Flat(p, g_center) <= g_radius - in; }
bool RandomSpot(X86Context& ctx, const float* pl, float* out) {
    float aim = -10;  // the group's side (radians), none: all round
    if (!g_groups.empty()) {
        const auto& g = g_groups[(g_group_next + g_groups.size() - 1) % g_groups.size()];
        aim = std::atan2(g[0] - pl[0], g[2] - pl[2]);
    }
    // (user 2026-12-22) on the level's own walking graph, joined to where the player is: one put where the graph has no
    // point in sight had no way out, and stood there for good
    // (nearer in a small arena: 30 m from its middle was past its edge)
    const float near_m = g_anywhere && g_center_set ? std::clamp(g_radius * 0.6f, 18.0f, 30.0f) : 30.0f;
    if (ai::SpotOnGraph(pl, near_m, 70, aim, [](X86Context& c, const float* p) {
            return InArena(p, 5) && !ai::Pit(p) && (g_indoor || Outdoors(c, p)) && !SeenByAny(c, p) && !BuriedAt(c, p);
        }, ctx, out)) return true;
    // (none for a while, 2026-12-29: nearer, farther and under a roof too, rather than a wave that can't end)
    if (g_dry_ms > kDryMs / 4 && ai::SpotOnGraph(pl, 14, 120, -10, [](X86Context& c, const float* p) {
            return InArena(p, 2) && !SeenByAny(c, p) && !BuriedAt(c, p);
        }, ctx, out)) return true;
    if (g_indoor) return false;
    std::uniform_real_distribution<float> u(0, 1);
    for (int t = 0; t < 40; t++) {
        const float a = aim > -9 && t < 28 ? aim + (u(g_rng) - 0.5f) * 1.4f : u(g_rng) * 6.2832f;  // (+-40 degrees)
        const float r = 30.0f + 40.0f * u(g_rng);
        float c[3] = {pl[0] + std::sin(a) * r, pl[1], pl[2] + std::cos(a) * r};
        if (!InArena(c, 5)) continue;
        bool ground = false;
        for (float up : {8.0f, 3.0f, -2.0f})
            if (FloorAt(ctx, c[0], pl[1] + up, c[2], c[1])) { ground = true; break; }
        if (!ground || !Outdoors(ctx, c) || SeenByAny(ctx, c) || BuriedAt(ctx, c)) continue;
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
    if (made && kind == kHunterKind) g_hunters.insert(R32(s + kSpawnerChar));
    W32(s + kSpawnerGun, old_lo), W32(s + kSpawnerGun + 4, old_hi);
    return made;
}

// how much tougher they get with the waves: twice at wave 21; dev_ons_soft: a third at most, by wave 11 (a test: the user
// likes the difficulty as it is)
float Growth(int wave) {
    static const bool soft = Dev("dev_ons_soft");
    return soft ? std::min(1.3f, 1.0f + 0.03f * float(wave - 1)) : std::min(2.0f, 1.0f + 0.05f * float(wave - 1));
}
// those let go with no place for them (UpdateWave): the next made are these again, as hurt as they were
struct Again { int kind, gun; float health; };
std::vector<Again> g_again;
struct NestSpot { float at[3], back[3]; bool open; uint64_t looked; };  // (up high; open: nowhere to step back to)
bool PickNest(X86Context& ctx, NestSpot& out, uint32_t but = 0);
void NestFell(const Foe& f);
void NestsReset();
void SetInNest(X86Context& ctx, Foe& f, const NestSpot& s, const float* feet, const char* how);
// one enemy made: a random spawner's, of a kind for this wave
// (at: where, unseen, and whose feet it comes for: the director's; none: found here)
bool SpawnOne(X86Context& ctx, int wave, const float* at_spot = nullptr, const float* to = nullptr) {
    uint32_t p = Player();
    if (!p) return false;
    const float* feet = to ? to : &G<float>(p + kCharPos);
    // (the cards': a shadow at the wave's start, everyone's gun)
    const bool drawn = g_dev_kind < 0 && Shared(kEventBit + eShadow) && g_drawn_shadow != wave && ai::On();
    const bool hunter = g_dev_kind < 0 && !drawn && Shared(kEventBit + eHunter) && g_hunter_wave != wave;
    const Again again = g_dev_kind < 0 && !drawn && !hunter && !g_again.empty() ? g_again.back() : Again{-1, 0, 0};
    bool rockets = Shared(kEventBit + eRockets), gunners = Shared(kEventBit + eGunners);
    if (rockets && gunners) rockets = (g_rng() & 1) != 0, gunners = !rockets;
    int kind = g_dev_kind >= 0 && g_dev_kind < kKindCount ? g_dev_kind : drawn ? ai::kShadowKind : hunter ? kHunterKind : again.kind >= 0 ? again.kind : rockets ? 4 : PickKind(wave);
    gunners = gunners && g_dev_kind < 0 && again.kind < 0 && kind != ai::kShadowKind && kind != kHunterKind;
    if (gunners && (kind == 1 || kind == 2 || kind == 4 || kind == 6)) kind = 0;  // (those with a way of their own gun's)
    const Kind& kd = kKinds[kind];
    float spot[3];
    bool have_spot = at_spot != nullptr;
    if (at_spot) std::memcpy(spot, at_spot, 12);
    // (a sniper or a rocketeer: up high, when there's a place)
    NestSpot nest;
    const bool nested = kd.far && PickNest(ctx, nest);
    if (nested) std::memcpy(spot, nest.back, 12), have_spot = true, at_spot = spot;
    uint32_t s = at_spot ? PickSpawner(ctx, feet, kd.far, true) : g_dry_ms > kDryMs / 4 ? 0 : PickSpawner(ctx, feet, kd.far);
    if (!s && !have_spot && (have_spot = RandomSpot(ctx, feet, spot))) s = PickSpawner(ctx, feet, kd.far, true);
    if (!s) {
        static uint64_t told = 0;
        if (NowMs() - told > 5000) told = NowMs(), LOGR("onslaught: no spawner free (%zu enemy spawners)", EnemySpawners().size());
        return false;
    }
    uint64_t name = Name(s + kSpawnerName);
    bool armed = false;
    const int step = g_dev_gun ? g_dev_gun : again.kind >= 0 ? again.gun : gunners ? 7 : kind == ai::kShadowKind ? ShadowGun(ctx) : kind == 0 || ((kind == 5 || kind == 7) && wave >= 10) ? PickGun(ctx, wave) : 0;  // (the commandos and elites their own till then)
    bool made = MakeAs(ctx, s, kind, armed, step);
    uint32_t ch = R32(s + kSpawnerChar);
    if (!made || !ch || R32(ch + kCharState) != 0 || Name(ch + kCharName) != name) {
        g_refused.insert(name);
        LOGR("onslaught: spawner %016llX made nothing, left out", (unsigned long long)name);
        return false;
    }
    if (!have_spot && SeenByAny(ctx, &G<float>(ch + kCharPos))) {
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
    const float soft = SoftFactor();
    float tough = soft * kd.health * (kind == ai::kShadowKind ? 1 + 0.25f * float(std::min(4, ai::ShadowLives())) : 1.0f) * Growth(wave);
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
    if (again.kind >= 0) G<float>(ch + kCharHealth) = std::min(G<float>(ch + kCharHealth), again.health), g_again.pop_back();
    // (StartBrain left out: it filled the brain as the level's own enemies' are, 4 deep, and they still idled)
    if (std::filesystem::exists(app::ExeDir() / "dev_onslaught_brain")) StartBrain(ctx, ch);
    // (Fight left out: 0x29 is the dead's class: TakeDamage sets it at a death; a level's REG is 36, 37)
    if (std::filesystem::exists(app::ExeDir() / "dev_onslaught_fight")) Fight(ctx, ch);
    bool placed = false;
    if (have_spot || RandomSpot(ctx, feet, spot)) {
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
    if (ai::Takes(AiKind(kind))) ai::Add(ch, name, AiKind(kind), kGuns[step].power, step);
    if (nested) SetInNest(ctx, g_foes.back(), nest, feet, "made");
    if (kind == ai::kShadowKind) g_drawn_shadow = wave, ShadowHere();
    if (kind == kHunterKind) g_hunter_wave = wave, LOGR("cards: the bounty hunter is here");
    Alert(ctx, ch, placed);
    LOGR("onslaught: wave %d #%d a %s%s, %s (class %u, health %.0f) from %016llX at %.1f %.1f %.1f, %.0f m away", wave,
         g_made + 1, kd.label, (kd.gun || step) && !armed ? " (its gun unloaded: the spawner's own)" : "", step ? kGuns[step].code : kd.gun ? kd.gun : "its own",
         R32(ch + 0x394) - 0x21, double(G<float>(ch + kCharHealth)), (unsigned long long)name, double(at[0]),
         double(at[1]), double(at[2]), double(Dist(at, feet)));
    return true;
}

int Partners();
int WaveTotal(int wave) {
    // (half as many again for each partner, 2026-12-29)
    const int all = std::min(kWaveMax, int(float(4 + 2 * (wave - 1)) * (1 + 0.5f * float(Partners())) * (AnyFx(kDeckCards + uCrowd) ? 1.25f : 1.0f)));
    if (g_card == kHunted) return std::min(8, 5 + wave / 6 + Partners());
    return std::max(4, int(std::lround(float(all) * kCardOf[g_card].of)));
}
bool AnyFx(int bit) {
    if (Fx(bit)) return true;
    for (int i = 0; i < coop::kMaxPlayers && coop::Networked(); i++) {
        Net net;
        uint32_t session;
        if (coop::OnslaughtNet(i, net, session) && (net.fx >> bit & 1)) return true;
    }
    return false;
}
int WaveAlive(int wave) { return std::min({kMaxAlive, 2 + wave, kCardOf[g_card].alive, Shared(kEventBit + eRockets) ? 6 : 99}); }

// the light changed slowly
void SetLook(int look) {
    if (look == g_look_now) return;
    g_look_was = g_look_now.load(), g_look_at = NowMs();
    g_look = g_look_now = look;
}
int DevCard() {
    static const int n = [] {
        for (int i = 1; i < kCards; i++) if (Dev(("dev_ons_card_" + std::to_string(i)).c_str())) return i;
        return -1;
    }();
    return n;
}
void DrawCard(int wave) {
    auto fits = [&](int c) {
        if (wave < kCardOf[c].from) return false;
        if (c == kNightFalls) return g_look_now != 0 && !NightLevel(Level());
        if (c == kHunted) return coop::npcs::ClassReady(9) || coop::npcs::ClassReady(8);
        return true;
    };
    int card = kNoCard;
    if (g_next_card >= 0) card = g_next_card, g_next_card = -1;
    else if (DevCard() > 0) card = DevCard();
    else if (wave >= 4 && wave % 5 != 0) {
        for (int tries = 0; tries < 2 && card == kNoCard; tries++) {
            if (g_deck.empty()) {
                g_deck = {kSnipers, kRush, kNightFalls, kRockets, kHunted, kPlain, kPlain};
                std::shuffle(g_deck.begin(), g_deck.end(), g_rng);
            }
            for (size_t i = 0; i < g_deck.size(); i++) {
                const int c = g_deck[i];
                if (!fits(c) || c == g_last_card) continue;
                card = c, g_deck.erase(g_deck.begin() + std::ptrdiff_t(i));
                break;
            }
            if (card == kNoCard) g_deck.clear();
        }
        g_last_card = card;
    }
    g_card = card;
    if (card == kNightFalls && g_day_look < 0 && g_look_now != 0) g_day_look = g_look_now, SetLook(0);
}
std::string WaveWords(int wave, int total) {
    const char* name = kCardOf[g_card].name;
    return "WAVE " + std::to_string(wave) + (*name ? std::string(": ") + name + (total ? ", " + std::to_string(total) + " ENEMIES" : "") : total ? ": " + std::to_string(total) + " ENEMIES" : "");
}
void DirectorReset();
void BoxGone(X86Context& ctx);
std::vector<std::string> BoxCodes();

void PickGroups();
void CardsWave(int wave);
void StartWave(int wave) {
    g_again.clear();
    g_wave = wave;
    CardsWave(wave);
    DrawCard(wave);
    DirectorReset();
    g_total = WaveTotal(wave);
    PickGroups();
    g_made = g_killed = 0;
    g_left = g_total;
    g_dry_ms = 0, g_last_made = NowMs();
    g_refused.clear();  // (one that made nothing once was left out for the whole run)
    g_foes.clear();
    SetPhase(Phase::Spawning);
    Hint(WaveWords(wave, g_total));
    game::VrWaveSound();
    LOGR("onslaught: wave %d, %d enemies, %d at once%s%s", wave, g_total, WaveAlive(wave), *kCardOf[g_card].name ? ", card " : "", kCardOf[g_card].name);
    game::TestEvent("onslaught_wave");
}

// what a kill or a wave pays this player: BOUNTY twice, HALF PAY half
// (three drawbacks on the flap: all of it twice), and by the difficulty
int Pay(int pts) { return pts * (Fx(cBounty) ? Twice(cBounty) ? 4 : 2 : 1) * (g_cursed_flap ? 2 : 1) * kPayPct[g_difficulty] / 100 / (Cursed(uHalfPay) ? 2 : 1); }

// a foe's death scored: its kind's points, more for a head shot or a melee kill; nothing if no player did it
void Award(const Foe& f) {
    Death d{true, false, false};
    if (auto it = g_deaths.find(f.ch); it != g_deaths.end()) d = it->second, g_deaths.erase(it);
    else LOGR("onslaught: a %s's death not seen: counted as the players'", kKinds[f.kind].label);
    if (!d.ours && NowMs() < g_boom_until) d.ours = true;  // (CHAIN REACTION's)
    if (!d.ours) {
        LOGR("onslaught: a %s died, no player's kill: no score", kKinds[f.kind].label);
        return;
    }
    const int base = kKinds[f.kind].points;
    const int pts = d.melee ? base * kMeleePct / 100 : d.head ? base * kHeadshotPct / 100 : base;
    g_score += pts, Earn(Pay(pts)), g_kills++;
    if (d.head) g_headshots++;
    if (d.melee) g_melees++;
    else if (const std::string gun = weapons::HeldCode(); !gun.empty()) g_gun_kills[gun]++;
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

// (a short run doesn't open the next)
void UnlockNext() {
    if (!g_waves || g_waves >= kUnlockWaves) Unlock(g_difficulty);
    else if (g_difficulty < 3 && !(game::Opt().onslaught_won >> g_difficulty & 1)) Hint("WIN " + std::to_string(kUnlockWaves) + " WAVES OR MORE TO UNLOCK THE NEXT DIFFICULTY");
}

// the best wave and score of each arena at each difficulty: onslaught_best.txt, "level section difficulty wave score" lines
struct Best { int wave = 0, score = 0; };
std::mutex g_best_lock;
std::map<std::array<int, 3>, Best>& Bests() {
    static std::map<std::array<int, 3>, Best> m = [] {
        std::map<std::array<int, 3>, Best> r;
        if (FILE* f = std::fopen((app::ExeDir() / "onslaught_best.txt").string().c_str(), "r")) {
            std::array<int, 3> k;
            Best b;
            while (std::fscanf(f, "%d %d %d %d %d", &k[0], &k[1], &k[2], &b.wave, &b.score) == 5) r[k] = b;
            std::fclose(f);
        }
        return r;
    }();
    return m;
}
// each wave cleared and the run's end: kept at once, so a run quit halfway counts
void KeepBest() {
    if (g_wave < 1) return;
    std::lock_guard lock(g_best_lock);
    Best& b = Bests()[{Level(), Here(), g_difficulty}];
    const int wave = g_wave, score = g_score;
    if (wave <= b.wave && score <= b.score) return;
    static uint64_t run = 0;
    static bool had = false;
    if (run != g_run_id) run = g_run_id, had = b.wave > 0;
    g_new_best |= had;
    b.wave = std::max(b.wave, wave), b.score = std::max(b.score, score);
    if (FILE* f = std::fopen((app::ExeDir() / "onslaught_best.txt").string().c_str(), "w")) {
        for (auto& [k, v] : Bests()) std::fprintf(f, "%d %d %d %d %d\n", k[0], k[1], k[2], v.wave, v.score);
        std::fclose(f);
    }
    LOGR("onslaught: best on level %d section %d difficulty %d: wave %d, score %d%s", Level(), Here(), g_difficulty, b.wave, b.score,
         g_new_best ? " (new)" : "");
}

// the team's score and kills (a joining copy in co-op takes the host's: Tick)
int Score() { return g_score.load(); }
int Kills() { return g_kills.load(); }

void WaveBonus(int wave) {
    const int pts = kWaveBonus * wave;
    g_score += pts, Earn(Pay(pts));
    {
        std::lock_guard lock(g_prize_lock);
        g_award = "+" + std::to_string(pts) + " WAVE";
        g_award_at = NowMs();
    }
    LOGR("onslaught: score +%d (wave %d cleared): score %d, cash %d", pts, wave, g_score.load(), g_cash.load());
}

// back up out of the fight (2026-12-29: at the start, whoever stood there): a place on the walking graph in the arena,
// kSafeDist from every enemy and in none's sight, near where the player fell if it can be
std::vector<std::array<float, 3>> g_enemies_at;
void EnemiesNow() {
    g_enemies_at.clear();
    const uint32_t pool = R32(kPool), list = pool + kAliveList;
    if (!pool) return;
    const uint32_t cap = std::min(R32(list + 4), 64u), array = R32(list + 0xC);
    for (uint32_t i = 0; array && i < cap; i++) {
        const uint32_t ch = R32(array + i * 4);
        if (!ch || R32(ch + kCharState) != 0 || R32(ch + kCharTeam) == 0 || !Name(ch + kCharName) || coop::npcs::IsBody(ch)) continue;
        const float* at = &G<float>(ch + kCharPos);
        g_enemies_at.push_back({at[0], at[1], at[2]});
    }
}
bool SafeSpot(X86Context& ctx, const float* fell, float* out) {
    EnemiesNow();
    static int pass, looked, indoors;
    static float best[4];  // (the farthest from an enemy of those looked at, for when none is far enough: a crowded arena)
    looked = indoors = 0, best[3] = 0;
    auto good = [](X86Context& c, const float* p) {
        looked++;
        if (!InArena(p, 5)) return false;
        if (!g_indoor && !Outdoors(c, p)) return indoors++, false;
        float d = 999;
        for (const auto& e : g_enemies_at) d = std::min(d, Dist(e.data(), p));
        if (d > best[3]) best[0] = p[0], best[1] = p[1], best[2] = p[2], best[3] = d;
        for (const auto& e : g_enemies_at) {
            if (Dist(e.data(), p) < (pass < 2 ? kSafeDist : 15.0f)) return false;
            const float eye[3] = {e[0], e[1] + 1.6f, e[2]}, head[3] = {p[0], p[1] + 1.6f, p[2]};
            if (!pass && Dist(eye, head) < 150 && ClearLine(c, eye, head)) return false;
        }
        return true;
    };
    // (each try looks at 40 places at most: a few tries before a looser rule)
    for (pass = 0; pass < 3; pass++)
        for (int i = 0; i < 4; i++)
            if (ai::SpotOnGraph(fell, 0, 110, -10, good, ctx, out) || ai::SpotOnGraph(g_start, 0, 110, -10, good, ctx, out)) return true;
    float start = 999;
    for (const auto& e : g_enemies_at) start = std::min(start, Dist(e.data(), g_start));
    LOGR("onslaught: no safe place: %d looked at, %d indoors, the farthest %.0f m from an enemy, the start %.0f m", looked, indoors, double(best[3]), double(start));
    if (best[3] <= start) return false;
    std::memcpy(out, best, 12);
    return true;
}

// the player back up, some of the old lives' start
void Respawn(X86Context& ctx) {
    if (!coop::life::Revive(ctx, "onslaught: a life left")) return;
    uint32_t world = R32(kWorld), p = Player();
    if (!world || !p) return;
    float* feet = &G<float>(p + kCharPos);
    float* last = &G<float>(world + kWorldLastPos);
    float at[3];
    const bool safe = SafeSpot(ctx, feet, at);
    if (!safe) std::memcpy(at, g_start, 12);
    float near_d = 999;
    for (auto& e : g_enemies_at) near_d = std::min(near_d, Dist(e.data(), at));
    LOGR("onslaught: back up at %.1f %.1f %.1f (%s), the nearest enemy %.0f m off", double(at[0]), double(at[1]), double(at[2]),
         safe ? "a safe place" : "the start", double(near_d));
    for (int i = 0; i < 3; i++) feet[i] = last[i] = at[i];
    g_shield_until = NowMs() + kShieldMs;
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
    // (round the player on every level: outside the wall, as they were, there's nothing with the wall fitted)
    const float* c = &G<float>(p + kCharPos);
    std::vector<std::array<float, 3>> ok;
    for (auto& q : SpawnerPlaces()) {
        const float d = Flat(q.data(), c);
        if (d > 25 && d < 110) ok.push_back(q);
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

void TeleportTo(const float* at) {
    uint32_t world = R32(kWorld), p = Player();
    if (!world || !p) return;
    float* feet = &G<float>(p + kCharPos);
    float* last = &G<float>(world + kWorldLastPos);
    for (int i = 0; i < 3; i++) feet[i] = last[i] = at[i];
}

// the start, and the wall round the arena's own middle, as wide as its ground (2026-12-29: 100 m round the start cut off
// up to 60% of the big ones)
void SetArena(const float* c, const std::vector<std::array<float, 3>>& places, const char* how) {
    if (!ai::Bounds(c, g_center, g_radius)) std::memcpy(g_center, c, 12), g_radius = 160.0f;
    g_center_set = true;
    g_look_pending = true;
    std::memcpy(g_start, c, 12);  // (lives come back here)
    TeleportTo(c);
    LOGR("onslaught: anywhere on level %d section %d at %.1f %.1f %.1f, the wall %.0f m round %.1f %.1f, %.0f m off (%s; %zu "
         "enemy spawners)", Level(), Here(), double(c[0]), double(c[1]), double(c[2]), double(g_radius), double(g_center[0]),
         double(g_center[2]), double(Flat(c, g_center)), how, places.size());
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
        g_indoor = out.empty();
        if (!out.empty()) places.swap(out);
        // on the arena's own ground: not in a room its walking graph doesn't reach, nor past the wall
        float c[3], r;
        if (!places.empty() && ai::Bounds(nullptr, c, r)) {
            std::vector<std::array<float, 3>> in;
            for (auto& q : places) if (Flat(q.data(), c) < r - 8 && ai::OnMain(q.data()) && !ai::Pit(q.data())) in.push_back(q);
            LOGR("onslaught: anywhere: %zu of %zu on the arena's ground%s", in.size(), places.size(), g_indoor ? ", indoors" : "");
            if (!in.empty()) places.swap(in);
        }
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
    // (one the enemies can walk to: the Bunker had one with ways out and none in, 2026-12-29)
    std::shuffle(by.begin(), by.begin() + std::ptrdiff_t(top), g_rng);
    size_t pick = by[0].second;
    int shut = 0;
    std::vector<ai::WayIn> ways;
    for (const auto& [n, i] : by) {
        ai::WaysTo(places[i].data(), 20, 110, ways);
        if (ways.size() >= 30) { pick = i; break; }
        shut++;
    }
    if (shut) LOGR("onslaught: anywhere: %d places nobody can walk to passed over", shut);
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

bool g_dev_noplace = false;
uint32_t g_dev_lost = 0;    // (tests: "onslaught lost")
uint64_t g_strip_from = 0;  // the run's start: the mission's other gun and spare rounds still to be taken
void Start(X86Context& ctx) {
    uint32_t world = R32(kWorld), p = Player();
    std::memcpy(g_start, &G<float>(p + kCharPos), 12);
    g_start_yaw = G<float>(world + kWorldController + kControllerYaw);
    g_start_health = std::max(1.0f, G<float>(p + kCharHealth));
    g_play_at = NowMs();
    g_started = true;
    g_lives = kLives;
    g_difficulty = std::clamp(int(R32(R32(kGame) + kGameDifficulty)), 0, 3);
    g_waves = g_difficulty == 3 ? 0 : std::clamp(int(game::Opt().onslaught_waves) / 5 * 5, 5, 25);
    g_ready = false, g_shield_until = 0, g_dry_ms = 0, g_indoor = false;
    NestsReset();
    g_run_at = g_last_tick = g_play_at;
    g_gun_kills.clear(), g_new_best = false, g_run_id++;
    CardsReset(true);
    g_quick_shots = 0, g_healths = g_spent_on_box = 0;
    g_card = kNoCard, g_deck.clear(), g_last_card = 0, g_day_look = -1, g_look_was = -1;
    g_fallen = false, g_out_wave = 0, g_help = 0, g_help_ms = 0;
    if (!Range()) BoxGone(ctx), range::LoadWood();
    g_over = false, g_won = false, g_finishing = false;
    g_score = 0, g_cash = 0, g_kills = 0, g_headshots = 0, g_melees = 0;
    g_deaths.clear();
    g_wave = 0;
    g_left = g_total = g_made = g_killed = 0;  // (the last run's count showed till the first wave)
    g_strip_from = Range() ? 0 : NowMs();
    SetPhase(Phase::Waiting);
    Hint(g_waves ? "ONSLAUGHT  -  SURVIVE " + std::to_string(g_waves) + " WAVES" : std::string("ONSLAUGHT  -  SURVIVE"));
    LOGR("onslaught: difficulty %d, %d waves to win (0: until death)", g_difficulty, g_waves);
    LOGR("onslaught: on, mission 1 at %.1f %.1f %.1f facing %.0f; %zu enemy spawners; %s", double(g_start[0]),
         double(g_start[1]), double(g_start[2]), double(g_start_yaw), EnemySpawners().size(),
         RunsWaves() ? "this copy runs the waves" : "the host runs the waves");
    game::TestEvent("onslaught_start");
    // (user 2026-12-16: the border crossing's "day" was a lighter night: its sky stays night) night levels: night
    if (NightLevel(Level()) && RunsWaves()) g_look = 0, g_look_now = 0;
    if (!Range()) {
        if (RunsWaves()) Hint("FIRE A SHOT WHEN YOU'RE READY");
        const game::Options& o = game::Opt();
        if (o.god_mode || o.one_hit_kill || o.infinite_ammo || o.infinite_grenades || o.rapid_fire > 1 || o.esp || o.aimbot || o.game_speed != 100)
            Hint("CHEATS ARE OFF IN ONSLAUGHT");
    }
    if (Range()) {
        g_look = 2, g_look_now = 2;  // (the afternoon: light to shoot by)
        g_hints.clear();
        g_anywhere = false, g_unit_target = 0;
        const uint32_t unit = world ? R32(world + 0x5AF0) : 0;
        if (range::Section() > int(unit) && unit) g_unit_target = uint32_t(range::Section()), g_unit_since = NowMs();
        else OpenRange(ctx);
        return;
    }
    coop::npcs::EnsureEnemies(ctx);  // (now, not in the middle of a wave: a few MB read)
    // (the riflemen's: missions 3, 4, 7 and 8 have no AK of their own. One place is kept for what the level loads later:
    // 4 and 7 do, and with none kept all 11 were taken)
    weapons::KeepSlots(1);
    if (!weapons::EnsureGunModel(ctx, "AK1")) LOGR("onslaught: no room for the AK's model");
    weapons::KeepSlots(2);
    // (the P90 first, the shadow's and the elites', in the file with the most of the box's other guns; then one for those)
    if (!weapons::EnsureGunModels(ctx, BoxCodes(), "P90")) LOGR("onslaught: no room for the P90's model");
    weapons::EnsureGunModels(ctx, BoxCodes());
    game::CardsLoadCloth();
    game::VrMagSoundsLoad();
    LOGR("onslaught: the time of day %s (%s)", kLookName[g_look_now.load()], kLookTime[g_look_now.load()]);
    g_anywhere = Level() != 0, g_center_set = false, g_unit_list = -1;
    g_unit_target = 0;
    if (!Range() && !ArenaName(Level(), Section())) SetSection(StepArena(Level(), Section(), 0));  // (picked for another mission)
    if (g_anywhere && RunsWaves()) {
        // (user 2026-12-16: anywhere in the level, sections 1-3 in the menu) section n: n - 1 units on from the start
        const uint32_t unit = world ? R32(world + 0x5AF0) : 0;
        // (sections are units; a level loaded again starts from its last checkpoint's: River Road played again came up in
        // unit 4, with no enemies, 2026-12-31: it counted on from unit 2)
        if (Section() > int(unit) && unit) {
            g_unit_target = uint32_t(Section()), g_unit_since = NowMs();
            LOGR("onslaught: section %d: from unit %u on to %u", Section(), unit, g_unit_target);
        } else PickArena(ctx);
    }
}

#include "game/ons_director.inc"
#include "game/ons_cards.inc"
#include "game/ons_coop.inc"
#include "game/ons_music.inc"
#include "game/ons_nests.inc"
void DirectorReset() {
    g_dir = Director{};
    g_dir.at = NowMs();
    for (Stress& s : g_stress) s.v = 0;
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
        if (ai::Takes(AiKind(f.kind))) ai::Add(f.ch, f.name, AiKind(f.kind), kGuns[f.gun < kGunCount ? f.gun : 0].power, f.gun);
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
    const auto people = People();
    const bool last_two = g_made >= g_total && g_total - g_killed <= 2;  // (a wave's end is never a search)
    ai::Finish(last_two);
    NestTick(ctx, people, now);
    // our enemies: deaths counted, the far ones kept hunting, the lost ones let go for another
    for (auto it = g_foes.begin(); it != g_foes.end();) {
        Foe& f = *it;
        if (!Alive(f) || G<float>(f.ch + kCharHealth) <= 0) {
            if (const uint32_t ctl = R32(f.ch + kCharControl); ctl && g_hold.erase(ctl + kBrain)) DropRun(ctl + kBrain);
            ai::Drop(f.ch);
            g_killed++;
            LOGR("onslaught: wave %d: a %s down (%d of %d)", g_wave.load(), kKinds[f.kind].label, g_killed, g_total);
            if (f.nested_at && now - f.nested_at < 2500) NestFell(f);
            Award(f);
            CloseKill(&G<float>(f.ch + kCharPos));
            if (Shared(kEventBit + eMartyrs)) {
                const float* at = &G<float>(f.ch + kCharPos);
                g_booms.push_back({{at[0], at[1] + 0.9f, at[2]}, now, true});
            }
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
        if (ai::Takes(AiKind(f.kind)) && !ai::Runs(f.ch)) ai::Add(f.ch, f.name, AiKind(f.kind), kGuns[f.gun < kGunCount ? f.gun : 0].power, f.gun);  // (back from another copy)
        float d = Dist(&G<float>(f.ch + kCharPos), feet);
        // dev_onslaught_kill: each one killed 8 s after it came (the waves run on without hands)
        static const bool dev_kill = Dev("dev_onslaught_kill");
        if (dev_kill && now - f.born > 8000) {
            const float dir[4] = {0, 0, 1, 0};
            if (coop::world::DevKill(ctx, f.ch, dir)) LOGR("onslaught: dev kill of a %s %.0f m away", kKinds[f.kind].label, double(d));
            f.born = now;  // (tried again in 8 s if it didn't take)
        }
        // (to any player: one fighting round a partner was "lost" here)
        for (const Person& a : people) d = std::min(d, Dist(&G<float>(f.ch + kCharPos), a.feet));
        if (d < kNear || ai::Nested(f.ch)) f.near_at = now;
        const bool under = Under(ctx, f, people, now);
        if ((ai::Nested(f.ch) || kKinds[f.kind].far) && !under) NestMoves(ctx, f, feet, now, last_two);
        if (now - f.alerted > 5000) f.alerted = now, Alert(ctx, f.ch);
        if (now - f.think_at > 800) f.think_at = now + uint64_t(std::uniform_int_distribution<int>(0, 200)(g_rng)), Think(ctx, f, now);
        // (the bounty hunter: it has got the one it came for, gone)
        if (f.kind == kHunterKind && now - f.born > 3000 && !AnyFx(kEventBit + eHunter)) {
            LOGR("cards: the bounty hunter leaves");
            g_hunters.erase(f.ch);
            if (const uint32_t ctl = R32(f.ch + kCharControl); ctl && g_hold.erase(ctl + kBrain)) DropRun(ctl + kBrain);
            static constexpr hle::Map kReleaseMap = hle::Make({hle::stack, hle::stack});
            hle::Call(ctx, kRelease, kReleaseMap, {R32(kPool), f.ch});
            ai::Drop(f.ch);
            g_killed++;
            it = g_foes.erase(it);
            continue;
        }
        if ((now - f.near_at > (last_two ? kLostMs / 2 : kLostMs) || ai::Lost(f.ch) || f.ch == g_dev_lost || under) && (!kKinds[f.kind].far || last_two || under || ai::Lost(f.ch)) && !SeenByAny(ctx, &G<float>(f.ch + kCharPos))) {
            // (user 2026-12-30: walked away from a riot shield, another enemy stood in for it: an exploit) the same one, hurt
            // as it is, put where nobody sees it; let go only when a minute's tries find no such place
            if (now - f.shift_at < 5000) { ++it; continue; }
            f.shift_at = now;
            float best[3] = {}, best_d = 1e9f;
            const float* was = &G<float>(f.ch + kCharPos);
            // (a spot as a new one's; else nearer, farther and under a roof too; else where one came out before)
            if (RandomSpot(ctx, feet, best) || ai::SpotOnGraph(feet, 14, 120, -10, [](X86Context& c, const float* q) { return InArena(q, 2) && !ai::Pit(q) && !SeenByAny(c, q) && !BuriedAt(c, q); }, ctx, best))
                best_d = Dist(best, was);
            else
                for (const auto& [name, sp] : g_spawner_at) {
                    const float c[3] = {sp[0], sp[1], sp[2]};
                    if (const float dw = Dist(c, was); dw > 10 && dw < best_d && InArena(c, 2) && Dist(c, feet) < 90 && !SeenByAny(ctx, c)) best_d = dw, std::memcpy(best, c, 12);
                }
            if (best_d < 1e8f && !g_dev_noplace) {
                LOGR("onslaught: a %s stuck %.0f m off (health %.0f): the same one put %.0f m from there, %.0f m off", kKinds[f.kind].label, double(d),
                     double(G<float>(f.ch + kCharHealth)), double(best_d), double(Dist(best, feet)));
                Forget(f);
                PlaceAt(ctx, f.ch, best, feet);
                ai::Moved(f.ch);
                f.near_at = now, f.shifts = 0, g_dev_lost = 0, f.deep = 0, f.pit_at = 0;
                if (under) game::TestEvent("onslaught_dug_out");
                game::TestEvent("onslaught_same_enemy");
                ++it;
                continue;
            }
            if (++f.shifts < 12) { ++it; continue; }
            const float hp_left = std::max(1.0f, G<float>(f.ch + kCharHealth));
            LOGR("onslaught: a %s %.0f m off for %llu s: let go, the same kind made again", kKinds[f.kind].label, double(d),
                 (unsigned long long)(kLostMs / 1000));
            if (const uint32_t ctl = R32(f.ch + kCharControl); ctl && g_hold.erase(ctl + kBrain)) DropRun(ctl + kBrain);
            static constexpr hle::Map kReleaseMap = hle::Make({hle::stack, hle::stack});
            hle::Call(ctx, kRelease, kReleaseMap, {R32(kPool), f.ch});
            ai::Drop(f.ch);
            if (f.kind == ai::kShadowKind) g_drawn_shadow = 0;  // (it comes again)
            if (f.kind == kHunterKind) g_hunter_wave = 0;
            if (f.kind != ai::kShadowKind && f.kind != kHunterKind) g_again.push_back({f.kind, f.gun, hp_left});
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
        if (now - g_play_at > (g_ready ? 2000 : kReadyMs)) {
            const bool ahead = g_start_wave > 1 && (!g_waves || g_waves > 5) && PassedFive(Level(), Here());
            if (ahead) g_cash += kHeadStartCash;
            StartWave(ahead ? 5 : 1);
        }
        break;
    case Phase::Spawning: {
        int alive = int(g_foes.size());
        // dev_onslaught_manual: none made but by the control's "onslaught spawn" (tests of the score, one at a time)
        static const bool manual = Dev("dev_onslaught_manual");
        const bool room = alive < WaveAlive(g_wave) && LivingEnemies() < kMaxAlive + 2 && BehaviourFree() >= 2;
        if (!manual && g_made < g_total && !OldSpawns() && g_dir.dry < 3 && g_dry_ms <= kDryMs / 4) {
            if (Direct(ctx, now, room)) g_made++, g_last_made = now;
            else if (g_dir.stage != Stage::Build) g_last_made = now;  // (a lull's not a wave gone dry)
        } else if (!manual && g_made < g_total && room && now - g_last_spawn > kSpawnGapMs) {
            g_last_spawn = now;
            if (SpawnOne(ctx, g_wave)) g_made++, g_last_made = now;
        }
        // more to come and none could be made: looser places first (RandomSpot), and with none alive the wave isn't left
        // waiting for ones that can't come
        if (!manual && g_made < g_total && alive < WaveAlive(g_wave) && now - g_last_made > (OldSpawns() ? kSpawnGapMs * 2 : 12000)) g_dry_ms += g_tick_ms;
        else g_dry_ms = 0;
        if (g_dry_ms > kDryMs && g_foes.empty()) {
            LOGR("onslaught: wave %d: none could be made for %llu s, %d of %d came: %s", g_wave.load(), (unsigned long long)(kDryMs / 1000),
                 g_made, g_total, g_made ? "cut short" : "another start");
            game::TestEvent("onslaught_dry");
            if (g_made) g_total = g_made;
            else if (g_anywhere) PickArena(ctx), PickGroups();
            g_dry_ms = kDryMs / 4 + 1;
        }
        if (g_made >= g_total && g_foes.empty()) {
            LOGR("onslaught: wave %d cleared", g_wave.load());
            game::TestEvent("onslaught_cleared");
            if (g_card == kNightFalls && g_day_look > 0) SetLook(g_day_look), g_day_look = -1;
            g_card = kNoCard;
            WaveBonus(g_wave);
            KeepBest();
            if (g_waves > 0 && g_wave >= g_waves) {
                g_won = true, g_over = true, g_over_at = now;
                SetPhase(Phase::Over);
                UnlockNext();
                Hint("ALL " + std::to_string(g_waves) + " WAVES SURVIVED: SCORE " + std::to_string(g_score.load()));
                LOGR("onslaught: won: score %d, kills %d", g_score.load(), g_kills.load());
                game::TestEvent("onslaught_won");
            } else if (DealsAfter(g_wave)) OfferPrize();
            else NoPrize(), SetPhase(Phase::Break);
        }
        break;
    }
    case Phase::Prize: {
        ShopTick(ctx, now);
        if (g_prize_up) break;
        const bool was = std::exchange(g_shut_now, false);
        // (user 2026-12-21: every player has a shop) the next wave waits for the partners' too, to the shop's own end;
        // 2 s at least, for theirs to open and say so
        if (coop::Networked() && now - g_phase_at < kPrizeTimeoutMs &&
            (now - g_phase_at < 2000 || coop::OnslaughtPartnersShopping())) {
            if (was) Hint("YOUR PARTNER IS STILL CHOOSING");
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
            if (n.rfind("dev_onslaught_section_", 0) == 0 && n.size() > 22) return std::clamp(std::atoi(n.c_str() + 22), 1, 8);
        }
        return 0;
    }();
    return dev ? dev : g_section.load();
}
void SetSection(int s) { g_section = std::clamp(s, 1, 8); }

// the arenas (2026-12-29, measured off the disc: 23 of the 42 sections; the rest are the corridors the next part loads
// behind, or have next to no enemy spawners: a wave there never came, or never ended). By level, in the mission's order
struct Arena { int level, section; const char* name; float x, y; };  // x, y: on the mission select's satellite picture, by eye
constexpr Arena kArenas[] = {
    {0, 1, "CITY STREET", 140, 126},
    {1, 1, "BORDER POST", 481, 184},
    {1, 3, "RIVER ROAD", 441, 157},
    {1, 5, "RUINED FARM", 499, 206},
    {5, 1, "OLD CEMETERY", 832, 407},
    {5, 3, "BROKEN HALL", 794, 409},
    {5, 5, "ROOFTOPS", 815, 437},
    {5, 7, "BOMBED SQUARE", 851, 420},
    {3, 1, "QUARRY", 1063, 541},
    {3, 3, "TANK YARD", 1110, 583},
    {3, 5, "FOUNDRY FLOOR", 1084, 579},
    {4, 1, "ASYLUM GROUNDS", 1267, 46},
    {4, 3, "GRAND HALL", 1229, 99},
    {4, 7, "TILED WARD", 1208, 151},
    {6, 1, "CRANE DOCK", 1401, 381},
    {6, 3, "LOADING BAY", 1386, 356},
    {6, 5, "CONTAINER YARD", 1399, 458},
    {7, 1, "NEAR SPAN", 1652, 318},
    {7, 3, "FAR SPAN", 1680, 331},
    {8, 1, "PRISON YARD", 1723, 357},
    {8, 3, "UNDERPASS", 1704, 395},
    {8, 5, "TUNNELS", 1719, 427},
    {8, 7, "BUNKER", 1749, 295},
};
int Arenas() { return int(std::size(kArenas)); }
ArenaSpot ArenaAt(int i) {
    static constexpr const char* kMission[9] = {"VEBLENSK CITY STREET", "TRENESKA BORDER CROSSING", "", "NASZRAN FOUNDRY", "TIVLIZ ASYLUM",
                                                "NASZRAN TOWN", "VRATSKA DOCKYARD", "GRAZNEI BRIDGE", "SPETRINIV GULAG"};
    const Arena& a = kArenas[std::clamp(i, 0, Arenas() - 1)];
    return {a.level, a.section, a.name, kMission[a.level], a.x, a.y};
}
const char* ArenaName(int level, int section) {
    for (const Arena& a : kArenas) if (a.level == level && a.section == section) return a.name;
    return nullptr;
}
int StepArena(int level, int section, int step) {
    std::vector<int> of;
    for (const Arena& a : kArenas) if (a.level == level) of.push_back(a.section);
    if (of.empty()) return 1;
    const auto it = std::find(of.begin(), of.end(), section);
    if (it == of.end()) return of[0];
    const int n = int(of.size());
    return of[size_t((int(it - of.begin()) + step % n + n) % n)];
}
bool BestOf(int level, int section, int difficulty, int& wave, int& score) {
    std::lock_guard lock(g_best_lock);
    const auto it = Bests().find({level, section, difficulty});
    if (it == Bests().end()) return false;
    wave = it->second.wave, score = it->second.score;
    return true;
}

bool PassedFive(int level, int section) {
    std::lock_guard lock(g_best_lock);
    for (const auto& [k, b] : Bests()) if (k[0] == level && k[1] == section && b.wave > 5) return true;
    return false;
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

bool CheatsOff() { return g_active && !Range(); }
bool Shielded() { return Fx(cGod) || (g_active && g_shield_until && NowMs() < g_shield_until); }
bool BoxGun(int pickup) { return g_active && (pickup == g_box.rec || pickup == g_box.their_rec); }
bool LidHand(int hand) { return g_lid_hands.load(std::memory_order_relaxed) >> hand & 1; }
void OnShot() {
    g_ready = true, g_shield_until = 0;
    if (g_quick_shots > 0) g_quick_shots--, g_quick_until = NowMs() + 500;
    LoadShot();
    if (const uint32_t w = weapons::HeldWeapon(); w && !G<uint8_t>(w + 0x108)) Flash(0);
}
// (user 2026-12-30: survived too easily) 75% of the health, the hud's 100% still full
float Frail() { return g_active && !Range() ? 0.75f : 1.0f; }
float Vest() { return (CoopLevel(cBuddy) && g_buddy ? CoopLevel(cBuddy) > 1 ? 0.5f : 0.75f : 1.0f) * (g_whole ? 0.5f : 1.0f) * (Fx(cVest) ? Twice(cVest) ? 0.4444f : 0.6667f : 1.0f) * (Cursed(uGlass) ? 1.3f : 1.0f); }
void Hurt(uint32_t by, float lost, bool killed) { if (g_active && !Range()) HarmDone(by, lost, killed); }
bool Hunts(uint32_t ch) { return !g_hunters.empty() && g_hunters.count(ch) != 0; }
bool MayTarget(uint32_t ch, uint32_t player) { return Hunts(ch) ? CharFx(player, kEventBit + eHunter) : HotOne(player); }
void Flash(uint32_t by) {
    if (!g_active) return;
    const uint64_t now = NowMs();
    g_flash_at = now;
    if (!by || !g_quiet_on) return;
    std::lock_guard lock(g_quiet_lock);
    for (HushAt& a : g_quiet) if (a.ch == by) a.shot = now;
}
int DropRounds(int& type, int rounds) {
    const int was = type, had = rounds;
    if (Fx(cScav)) {
        int size = 0;
        if (const int t = weapons::HeldType(size); t >= 0 && size > 0) type = t, rounds = std::max(size, std::min(size * 3, 60)) * (Twice(cScav) ? 2 : 1), game::TestEvent("scavenged");
    }
    if (Cursed(uRecession)) rounds = std::max(1, rounds / 4);
    if (Fx(cScav) || Cursed(uRecession)) LOGR("cards: a dead one leaves type %d, %d rounds (had %d, %d)", type, rounds, was, had);
    return rounds;
}
float Slow() { return g_active && NowMs() < g_slow_until ? 0.3f : 1.0f; }
void Say(const char* text) {
    static uint64_t at = 0;
    if (g_active && NowMs() - at > 3000) at = NowMs(), HintNow(text);
}
bool Boom() { return g_active && NowMs() < g_boom_until; }
float Armor() { return Fx(cArmor) ? g_armor.load() : 0.0f; }
void ArmorTook(float harm) {
    g_harmed_at = NowMs();
    if (harm > 0 && Fx(cArmor)) g_armor = std::max(0.0f, g_armor - harm);
}
void Harmed() { g_harmed_at = NowMs(); }
// whose card counts for this bullet: the player's, or the partner's whose step it is
bool ShooterFx(uint32_t by, int bit) {
    if (!g_active || !by) return false;
    if (!coop::shots::SteppingPartner()) return by == Player() && (g_fx >> bit & 1);
    Net n;
    uint32_t session;
    return coop::OnslaughtNet(coop::CurrentPartner(), n, session) && (n.fx >> bit & 1);
}
float HitFactor(uint32_t by, uint32_t victim) {
    if (!g_active || !by) return 1;
    const bool mine = by == Player() && !coop::shots::SteppingPartner();
    if (!mine && !coop::shots::SteppingPartner()) return 1;
    Net n{};
    uint32_t session;
    float health = 1;
    if (mine) FillNet(n), health = G<float>(by + kCharHealth) / std::max(1.0f, g_start_health);
    else if (!coop::OnslaughtNet(coop::CurrentPartner(), n, session)) return 1;
    else health = n.hp ? float(n.hp - 1) / 100 : 1.0f;
    auto on = [&](int c) { return (n.fx >> c & 1) != 0; };
    auto twice = [&](int c) { return TwiceIn(n.fx, n.flags, c, n.pairs); };
    float f = n.flags & 1 ? twice(cQuick) ? 2.0f : 1.5f : 1.0f;
    if (on(cSilver)) f *= 1.25f;
    if (on(cStorm)) f *= twice(cStorm) ? 1.5f : 1.25f;
    if (on(cLast) && health < (twice(cLast) ? 0.5f : 0.25f)) f *= 2;
    if (n.flags & 4) f *= twice(cBig) ? 5.0f : 3.0f;
    if (!coop::Networked()) return f;
    // the co-op ones: both have hit it; another's magazine is empty; both halves of the deck are eaten
    if (const int level = victim ? CoopLevel(cCross) : 0)
        if (const auto it = g_touched.find(victim); it != g_touched.end() && (it->second & (it->second - 1))) {
            f *= level > 1 ? 3.0f : 2.0f;
            static uint32_t told = 0;
            if (told != victim) told = victim, LOGR("cards: crossfire on %08X", victim), game::TestEvent("card_crossfire");
        }
    const int shooter = mine ? -1 : coop::CurrentPartner();
    bool dry = !mine && g_dry, other = !mine && Fx(cSplit);
    Each([&](int i, const Net& q, uint32_t) { if (i != shooter) dry = dry || (q.flags & 16), other = other || (q.fx >> cSplit & 1); });
    if (const int level = dry ? CoopLevel(cTag) : 0) f *= level > 1 ? 2.0f : 1.5f;
    if (on(cSplit) && other) f *= 2;
    return f;
}
// a player's body (this copy's or a partner's as it stands here) with that card on
bool CharFx(uint32_t ch, int bit) {
    if (!g_active) return false;
    if (ch == Player()) return g_fx >> bit & 1;
    for (int i = 0; i < coop::kMaxPlayers && coop::Networked(); i++) {
        Net n;
        uint32_t session;
        coop::PartnerScope scope(i);
        if (coop::npcs::Body() == ch) return coop::OnslaughtNet(i, n, session) && (n.fx >> bit & 1);
    }
    return false;
}
bool Fx(int buff) { return g_active && (g_fx >> buff & 1); }
bool Cursed(int curse) { return Fx(kDeckCards + curse); }
bool Shared(int bit) { return g_active && (g_shared.load(std::memory_order_relaxed) >> bit & 1); }
void Touched(uint32_t ch, int who) { if (g_active && coop::Networked()) g_touched[ch] |= 1u << who; }
bool MayShoot(uint32_t ch) { return Shared(kEventBit + eFriendly) && coop::npcs::IsBody(ch); }

void FriendHit(int player, float worth) {
    if (!Shared(kEventBit + eFriendly) || worth <= 0) return;
    Net n;
    uint32_t session;
    if (!coop::OnslaughtNet(player, n, session)) return;
    g_ff_who = session, g_ff_sum = uint16_t(g_ff_sum + std::clamp(int(worth * 0.5f / g_start_health * 1000), 5, 60));
}
float FullHealth() { return g_start_health; }
float Angel() { return AngelFor() ? g_start_health * 4 : 0.0f; }
void AngelSaved() {
    int slot = 0;
    g_saved_by = AngelFor(&slot), g_saved_seq++;
    g_was[slot].angel_wave = g_wave;
    g_shield_until = NowMs() + 1500;
    HintNow("YOUR PARTNER'S GUARDIAN ANGEL SAVED YOU");
    LOGR("cards: saved by a partner's angel");
    game::TestEvent("card_angel_saved");
}
bool Adrenaline() { return AdrenalineNow(); }
uint32_t g_hit_by_me = 0, g_shot_by_me = 0;
uint64_t g_hit_at = 0, g_shot_at = 0;
bool g_shot_head = false, g_dev_hits = false;
void MyHit(uint32_t ch, int part) { g_shot_by_me = ch, g_shot_head = part == 0, g_shot_at = NowMs(); }
void MeleeHit(uint32_t ch) { g_hit_by_me = ch, g_hit_at = NowMs(); }
void FillNet(Net& n) {
    n = {};
    if (!g_active) return;
    n.card = uint8_t(g_card.load());
    n.fx = g_fx;
    n.waves = uint8_t(g_waves);
    n.flags = uint8_t((NowMs() < g_quick_until ? 1 : 0) | (g_fallen ? 2 : 0) | (NowMs() < g_big_until ? 4 : 0) | (g_suited ? 8 : 0) | (g_dry ? 16 : 0) |
                      (Fx(cAngel) && g_angel_wave != g_wave ? 32 : 0) | (NowMs() - g_spot_at < 300 && Fx(cSpot) ? 64 : 0));
    n.pairs = g_pairs, n.last = g_last, n.last_wave = g_last_wave, n.kills = g_my_kills, n.earned = g_earned;
    n.saved_by = g_saved_by, n.saved_seq = g_saved_seq, n.ff_who = g_ff_who, n.ff_sum = g_ff_sum;
    std::memcpy(n.spot, g_spot, 12), n.hot = g_hot;
    const Box& b = g_box;
    n.box_on = b.on;
    std::memcpy(n.box_at, b.at, 12), n.box_yaw = b.yaw;
    n.box_seq = b.seq, n.box_state = uint8_t(b.state), n.box_gun = uint8_t(b.gun), n.box_lid = uint8_t(b.lid * 255);
    n.took = b.took, n.took_seq = b.took_seq;
    n.help = g_help, n.help_pct = uint8_t(std::min<uint64_t>(100, g_help_ms * 100 / HelpNeed()));
}
int StartWaveAt() { return g_start_wave; }
void SetStartWave(int w) { g_start_wave = w > 1 ? 5 : 1; }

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

void OnDeath(uint32_t ch, uint32_t by, uint32_t from, int part) {
    if (!g_active) return;
    const uint32_t p = Player();
    const bool ours = by && p && (by == p || R32(by + kCharTeam) == R32(p + kCharTeam));
    Death d{ours, g_head_pending || g_dev_how == 1, from == 0x1DFBF5 || g_dev_how == 2};  // (0x1DFBF5: the melee hit's)
    g_head_pending = false, g_dev_how = 0;
    g_deaths[ch] = d;
    const uint64_t now = NowMs();
    const bool melee = (by == p && d.melee) || (!RunsWaves() && ch == g_hit_by_me && now - g_hit_at < 1500);
    const bool mine = melee || (g_dev_hits && !RunsWaves()) || (RunsWaves() ? by == p && !coop::shots::SteppingPartner() : ch == g_shot_by_me && now - g_shot_at < 1500);
    g_touched.erase(ch);
    if (melee) g_hit_by_me = 0, KnucklesHeal();
    if (mine) g_shot_by_me = 0, CardKill(melee);
    if (g_hunters.erase(ch)) HunterDown(mine);
    // CHAIN REACTION: a head shot's kill goes off where it stood
    if ((RunsWaves() ? ours && !d.melee && (d.head || part == 0) && by && CharFx(by, cChain) : mine && !melee && (g_shot_head || g_dev_hits) && Fx(cChain)) && !g_booming) {
        const float* at = &G<float>(ch + kCharPos);
        for (int k = 0; k < (by == p && Twice(cChain) ? 2 : 1); k++) g_booms.push_back({{at[0], at[1] + 1.0f, at[2]}, now + 60 + uint64_t(k) * 350, false});
    }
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
    if (what == "section") return SetSection(std::atoi(arg.c_str())), "section " + std::to_string(Section());  // (the next load's)
    if (!g_active) return "onslaught not active";
    if (what == "card") return g_next_card = std::clamp(std::atoi(arg.c_str()), 0, kCards - 1), "the next wave's";
    if (what == "lives") return g_lives = std::atoi(arg.c_str()), "lives";
    if (what == "first") return SetStartWave(std::atoi(arg.c_str())), PassedFive(Level(), Here()) ? "passed" : "not passed here";
    if (what == "cash") return g_cash = std::atoi(arg.c_str()), "cash";
    if (what == "eat") {  // eat <card>[,<drawback>]: its effect at once
        int c = 0, u = -1, n = -1;  // (and for how many waves)
        std::sscanf(arg.c_str(), "%d,%d,%d", &c, &u, &n);
        return Eat(std::clamp(c, 0, kDeckCards - 1), std::clamp(u, -1, kCurses - 1), -1, n), "eaten";
    }
    if (what == "deal") {  // deal [<card>,<card>[,<drawback>,<drawback>]]: the pouch now
        int a = -1, b = -1, u = -2, v = -2, e = -2;  // (and the bad one that goes up by itself: Event, -1 none)
        std::sscanf(arg.c_str(), "%d,%d,%d,%d,%d", &a, &b, &u, &v, &e);
        OfferPrize();
        DealCards(a, b, u, v, e);
        return "dealt";
    }
    if (what == "stow") return game::VrStow(), "stowed";
    if (what == "kept") {
        std::string s;
        for (const Kept& k : g_kept) s += (k.card < 0 ? "-" : kDeck[k.card].name) + std::string(k.spent ? " spent" : k.card < 0 ? "" : " " + std::to_string(WavesLeft(k.card))) + std::string(k.curse >= 0 ? std::string(" (") + kCurseName[k.curse] + ")" : "") + ", ";
        s += "swap " + std::to_string(g_deal.swap) + " torn " + std::to_string(g_deal.torn) + " fx " + std::to_string(g_fx.load()) + " shared " + std::to_string(g_shared.load()) + " seen";
        for (int n : g_event_seen) s += " " + std::to_string(n);
        return s + " wave " + std::to_string(g_wave.load());
    }
    if (what == "deals") {  // deals <n>: what that many would be, nothing changed (tests of the chances)
        const int n = std::atoi(arg.c_str());
        const Deal was = g_deal;
        int events[kEvents] = {}, clean[4] = {}, all[4] = {}, lasts[7] = {}, matched = 0;
        for (int i = 0; i < n; i++) {
            DealCards(-1, -1, -2, -2, -2, true);
            matched += MatchesAny(g_deal.card[0]) || MatchesAny(g_deal.card[1]);
            for (int k = 0; k < 2; k++) {
                const int c = g_deal.card[k];
                if (c < kDeckCards && kDeck[c].waves == kAny) lasts[std::clamp(g_deal.waves[k], 0, 6)]++;
                if (c >= kDeckCards) events[c - kDeckCards]++;
                else all[kDeck[c].rarity]++, clean[kDeck[c].rarity] += g_deal.curse[k] < 0;
            }
        }
        g_deal = was;
        std::string s = "events";
        for (int e : events) s += " " + std::to_string(e);
        for (int r = 0; r < 4; r++) s += " | " + std::to_string(clean[r]) + "/" + std::to_string(all[r]) + " clean";
        s += " | matched " + std::to_string(matched) + " | waves";
        for (int l : lasts) s += " " + std::to_string(l);
        return s;
    }
    if (what == "coop") {  // the co-op cards' own state (tests)
        char b[400];
        std::snprintf(b, sizeof b, "partners %d pairs %012llX last %d after %d kills %u earned %u ff %u saved %u hot %08X own %08X dry %d buddy %d whole %d adren %d spotted %zu angel %d hit x%.2f vest x%.2f draw %d", Partners(),
                      (unsigned long long)g_pairs, g_last - 1, g_last_wave, g_my_kills, g_earned, g_ff_sum, g_saved_seq, g_hot.load(), coop::OwnSession(), int(g_dry), int(g_buddy), int(g_whole),
                      int(AdrenalineNow()), g_spotted.size(), int(Angel()), double(HitFactor(Player())), double(Vest()), SharedDraw());
        return b;
    }
    if (what == "dual") {  // dual [<bits>]: vr_dual.h VrDualDev
        if (!arg.empty()) game::VrDualDevSet(std::atoi(arg.c_str()));
        const uint32_t w = weapons::HeldWeapon(), am = w ? R32(w + 0xF4) : 0;
        return "on " + std::to_string(int(game::VrDualOn())) + " held " + weapons::HeldCode() + " silenced " + std::to_string(int(weapons::CarriedSuppressed(weapons::HeldCode()))) + " clip " + std::to_string(am ? G<uint16_t>(am + 0x18) : 0) + " left shots " + std::to_string(game::VrDualShots()) + " back " + g_dual_back + game::VrDualWays();
    }
    if (what == "dry") return g_dev_dry = arg == "1", "set";
    if (what == "over") return CardsWave(1 << 21), "all run out";
    if (what == "cards") {
        float at[3] = {}, ax[9] = {}, q[3] = {};
        const bool pouch = game::CardsPouch(at, ax), hand = game::CardsPinch(q);
        const Deal& d = g_deal;
        char b[420];
        std::snprintf(b, sizeof b, "up %d fx %012llX armor %.0f cash %d cards %d,%d drawbacks %d,%d open %d angle %.2f flap %d free %d hover %d held %d squeeze %.2f pouch %d %.3f %.3f %.3f x %.2f %.2f %.2f y %.2f %.2f %.2f z %.2f %.2f %.2f pinch %d %.3f %.3f %.3f health %.0f radar %d",
                      int(g_prize_up), (unsigned long long)g_fx.load(), double(g_armor.load()), g_cash.load(), d.card[0], d.card[1], d.curse[0], d.curse[1], int(g_pouch.open), double(g_pouch.angle), int(g_pouch.flap), int(g_pouch.free), g_pouch.hover, d.held, double(g_pouch.squeeze),
                      int(pouch), double(at[0]), double(at[1]), double(at[2]), double(ax[0]), double(ax[3]), double(ax[6]), double(ax[1]), double(ax[4]), double(ax[7]), double(ax[2]), double(ax[5]), double(ax[8]), int(hand), double(q[0]), double(q[1]), double(q[2]),
                      double(Player() ? G<float>(Player() + kCharHealth) : 0), NowMs() - g_radar_set < 500 ? g_radar_n : 0);
        return b;
    }
    if (what == "quick") return g_quick_shots = 5, "five";
    if (what == "night") return SetLook(std::clamp(std::atoi(arg.c_str()), 0, 2)), "fading";
    if (what == "stage") {
        std::string s = std::string(kStageName[int(g_dir.stage)]) + " rests " + std::to_string(g_dir.rests) + " groups " + std::to_string(g_dir.groups) + " stress";
        for (const Person& a : People()) s += " " + std::to_string(int(g_stress[a.who].v));
        return s + " cash " + std::to_string(g_cash.load()) + " lives " + std::to_string(g_lives.load()) + " cards " + std::to_string(g_fx.load()) + " fallen " + std::to_string(g_fallen);
    }
    if (what == "box") {
        Box& b = g_box;
        const uint64_t now = NowMs();
        if (arg == "rolls") {
            std::string s;
            const Box was = b;
            for (int i = 0; i < 20; i++) { const int g = RollBox(ctx); s += std::string(g < 0 ? "-" : kBoxGuns[g]) + " "; }
            b.last = was.last, b.plain = was.plain;
            return s;
        }
        if (arg == "buy" && b.on && b.state == 0) return BoxBuy(ctx, now) ? "paid" : "not";
        if (arg == "open" && b.state == 1) return BoxOpen(ctx, now), "open";
        if (arg == "move") return b.uses = b.until, "moving";
        if (arg == "sold" || arg == "stock") return b.extra_wave[0] = b.extra_wave[1] = arg == "sold" ? g_wave.load() : -1, b.extra_tries[0] = b.extra_tries[1] = 0, "set";
        if (arg.rfind("way", 0) == 0) {  // box way: from the start to where the player stands
            const float* f = &G<float>(Player() + kCharPos);
            float at[3];
            if (std::sscanf(arg.c_str(), "way:%f:%f:%f:%f", &at[0], &at[1], &at[2], &ai::g_rise) >= 3) f = at;  // (to there, by steps so high)
            return std::string(ai::PlayerWay(ctx, g_start, f, FloorAt) ? "a way" : "no way");
        }
        if (arg == "houses") {  // the places under a roof a player can walk to
            std::vector<ai::WayIn> ways;
            ai::WaysTo(g_start, 5, 400, ways, true);
            std::string s = std::to_string(ways.size()) + " places:";
            std::vector<std::array<float, 3>> got;
            for (const auto& w : ways) {
                float q[3] = {w.at[0], w.at[1], w.at[2]};
                if (!FloorAt(ctx, q[0], q[1] + 0.3f, q[2], q[1]) || !InArena(q, 4) || Outdoors(ctx, q)) continue;
                bool near_one = false;
                for (const auto& o : got) near_one |= Dist(o.data(), q) < 4;
                if (near_one || !ai::PlayerWay(ctx, g_start, q, FloorAt)) continue;
                got.push_back({q[0], q[1], q[2]});
                char t[60];
                std::snprintf(t, sizeof t, "\n%.1f %.1f %.1f walk %.0f", double(q[0]), double(q[1]), double(q[2]), double(w.walk));
                s += t;
            }
            return s;
        }
        if (arg == "near" || arg == "nades") {  // (nades: at the grenades beside it)
            const float side = arg == "nades" ? range::kCrateHalfW + 0.42f : 0, off = side ? 0.75f : 1.1f;
            float x[3], z[3];
            BoxAxes(x, z);
            const float to[3] = {b.at[0] + z[0] * off + x[0] * side, b.at[1] + 0.05f, b.at[2] + z[2] * off + x[2] * side};
            TeleportTo(to);
            game::VrFace(b.yaw + 180);
        }
        if (arg == "take" && b.rec >= 0) return weapons::GiveCode(ctx, kBoxGuns[b.gun]), weapons::RackClear(b.rec), "taken";
        float q[2][3] = {}, v[3];
        for (int k = 0; k < 2; k++) {
            float w[3], x[3], z[3];
            BoxAxes(x, z);
            if (!game::VrHandWorld(k, w, v)) continue;
            const float r[3] = {w[0] - b.at[0], w[1] - b.at[1], w[2] - b.at[2]};
            q[k][0] = r[0] * x[0] + r[2] * x[2], q[k][1] = r[1], q[k][2] = r[0] * z[0] + r[2] * z[2];
        }
        char t[300];
        std::snprintf(t, sizeof t, "hands %.2f %.2f %.2f, %.2f %.2f %.2f on %d at %.2f %.2f %.2f yaw %.0f state %d gun %s lid %.2f rec %d uses %d of %d spots %zu theirs %d their_rec %d", double(q[0][0]), double(q[0][1]), double(q[0][2]), double(q[1][0]), double(q[1][1]), double(q[1][2]), b.on, double(b.at[0]), double(b.at[1]), double(b.at[2]),
                      double(b.yaw), b.state, kBoxGuns[b.gun], double(b.lid), b.rec, b.uses, b.until, b.spots.size(), b.theirs, b.their_rec);
        float tag[3] = {}, far = 0;
        int price = 0;
        const bool shown = game::OnslaughtBox(tag, far, price);
        return std::string(t) + " tag " + (shown ? price ? "ready" : "plain" : "none") + " " + std::to_string(int(far * 10));
    }
    if (what == "go") return OnShot(), "ready";  // (as a shot fired)
    if (what == "spots") {  // (tests: why the graph's places won't do for one to come out at)
        std::vector<ai::WayIn> all;
        const float* pl = &G<float>(Player() + kCharPos);
        ai::WaysTo(pl, 0, 400, all);
        int n[8] = {};
        for (const auto& w : all) {
            const float d = Dist(w.at, pl);
            const int k = d < 14 ? 0 : d > 120 ? 1 : !InArena(w.at, 2) ? 2 : SeenByAny(ctx, w.at) ? 3 : ai::Pit(w.at) ? 4 : BuriedAt(ctx, w.at) ? 5 : !Outdoors(ctx, w.at) ? 6 : 7;
            n[k]++;
        }
        char b[200];
        std::snprintf(b, sizeof b, "of %zu: near %d far %d past the wall %d seen %d low %d buried %d roofed %d good %d", all.size(), n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7]);
        return b;
    }
    if (what == "nests") {  // (tests)
        std::string s = std::to_string(g_nests.size()) + " known, " + std::to_string(g_nest_tries) + " looks since, us a tick " + std::to_string(int(g_nest_us / float(std::max(1, g_nest_ticks)))) + ", worst " + std::to_string(int(g_nest_worst));
        char b[120];
        for (const NestSpot& n : g_nests) std::snprintf(b, sizeof b, "\n%.1f,%.1f,%.1f from %.1f,%.1f,%.1f open %d", double(n.at[0]), double(n.at[1]), double(n.at[2]), double(n.back[0]), double(n.back[1]), double(n.back[2]), int(n.open)), s += b;
        return s;
    }
    if (what == "column") {  // (tests: column <x>,<y>,<z>: the ground down from 40, 20, 10, 5 m over there and there itself, and what's clear up from it)
        float c[3] = {}, y;
        std::sscanf(arg.c_str(), "%f,%f,%f", c, c + 1, c + 2);
        std::string s;
        for (float up : {40.0f, 20.0f, 10.0f, 5.0f, 0.0f}) {
            const float a[3] = {c[0], c[1] + up + 1, c[2]}, b[3] = {c[0], c[1] - 3, c[2]};
            s += " " + std::to_string(int(up)) + ":" + (GroundOn(ctx, a, b, y) ? std::to_string(y) : "none");
        }
        for (float up : {40.0f, 20.0f, 10.0f, 5.0f, 2.5f}) {
            const float a[3] = {c[0], c[1] + 1, c[2]}, b[3] = {c[0], c[1] + up, c[2]};
            s += " up" + std::to_string(int(up)) + ":" + std::to_string(int(ClearLine(ctx, a, b)));
        }
        return s;
    }
    if (what == "under") {  // (tests: the walking graph's points a player's ground is over)
        std::vector<ai::WayIn> all;
        const uint32_t p = Player();
        if (p) ai::WaysTo(&G<float>(p + kCharPos), 0, 400, all);
        int n = 0;
        std::string s;
        for (const auto& w : all) {
            if (!BuriedAt(ctx, w.at)) continue;
            if (n++ < 12) { char b[64]; std::snprintf(b, sizeof b, " %.1f,%.1f,%.1f", double(w.at[0]), double(w.at[1]), double(w.at[2])); s += b; }
        }
        return std::to_string(n) + " of " + std::to_string(all.size()) + s;
    }
    if (what == "arena") {
        char b[260];
        const uint32_t p = Player();
        const float* f = p ? &G<float>(p + kCharPos) : g_start;
        std::snprintf(b, sizeof b, "level %d section %d set %d middle %.1f %.1f radius %.0f feet %.1f %.1f %.1f indoor %d made %d of %d alive %zu dry %llu shield %d living %d slots %d of %u",
                      Level(), Here(), int(g_center_set), double(g_center[0]), double(g_center[2]), double(g_radius), double(f[0]), double(f[1]),
                      double(f[2]), int(g_indoor), g_made, g_total, g_foes.size(), (unsigned long long)g_dry_ms, int(Shielded()), LivingEnemies(), BehaviourFree(), R32(kAi) ? R32(R32(kAi) + kAiBehaviourPool + 8) : 0);
        return b;
    }
    if (what == "look") return g_look = g_look_now = std::clamp(std::atoi(arg.c_str()), 0, 2), kLookName[g_look_now.load()];  // (tests)
    if (what == "shadow") return Unpack(ai::FavouriteGun()) + " step " + std::to_string(ShadowGun(ctx)) + ", " + ai::Style();
    if (what == "ai") return ai::Lines();
    if (what == "silencer") return weapons::RequestSuppressorAnim(arg != "0") ? "asked" : "busy";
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
    if (what == "event") return DealCards(0, 1, -1, -1, std::clamp(std::atoi(arg.c_str()), 0, kEvents - 1)), EventNow(NowMs()), g_deal = Deal{}, "on";  // (tests: that bad one on now)
    if (what == "lost") {  // (tests: the first enemy as if out of the fight for a minute)
        if (g_foes.empty()) return "none alive";
        g_dev_lost = g_foes.front().ch, g_foes.front().shift_at = 0;
        if ((g_dev_noplace = arg == "1")) g_foes.front().shifts = 11;  // (lost 1: with no place for it)
        return "lost";
    }
    if (what == "onegun") return weapons::OnlyHeld(ctx, 3) ? "done" : "busy";
    if (what == "health") return G<float>(Player() + kCharHealth) = g_start_health * float(std::atof(arg.c_str())), "set";
    if (what == "waves") return g_waves = std::atoi(arg.c_str()), "set";
    if (what == "state2") {
        char b[260];
        std::snprintf(b, sizeof b, "waves %d diff %d suited %d cursed %d pay100 %d box %d medkit", g_waves, g_difficulty, int(g_suited), int(g_cursed_flap), Pay(100), BoxPrice());
        std::string s = b;
        for (int w = 1; w <= 15; w++) s += MedkitWave(w) ? " " + std::to_string(w) : "";
        std::snprintf(b, sizeof b, " health %.0f of %.0f grenades %u hunters %zu slow %.1f light %.2f hit %.2f quiet %d", double(G<float>(Player() + kCharHealth)), double(g_start_health), G<uint16_t>(Player() + kCharGrenades), g_hunters.size(),
                      double(Slow()), double(game::OnslaughtNight()), double(HitFactor(Player())), int(g_quiet_on));
        return s + b;
    }
    if (what == "myhits") {  // (a joining copy's tests: all of the host's as if its own head shot just hit them; the next to die is its kill)
        g_dev_hits = !arg.empty() && arg[0] == '1';
        return "set";
    }
    if (what == "clip") {
        const uint32_t w = weapons::HeldWeapon(), ammo = w ? R32(w + 0xF4) : 0;
        if (ammo && !arg.empty()) G<uint16_t>(ammo + 0x18) = uint16_t(std::atoi(arg.c_str()));
        return ammo ? std::to_string(G<uint16_t>(ammo + 0x18)) : "none";
    }
    if (what == "hurt") return HarmDone(uint32_t(std::strtoul(arg.c_str(), nullptr, 16)), g_start_health * 0.2f, false), "hurt";
    if (what == "difficulty") return g_difficulty = std::clamp(std::atoi(arg.c_str()), 0, 3), "set";  // (tests)
    if (what == "hit") {  // (tests: hit <part>,<worth>[,<type>[,<last>]]: a bullet of the player's in the first alive, as 0x1E74B0 is given one)
        int part = 1, type = 1, last = 0;
        float worth = 20;
        std::sscanf(arg.c_str(), "%d,%f,%d,%d", &part, &worth, &type, &last);
        static uint32_t buf = 0;
        if (!buf) buf = mem::AllocSystem(0x80, 16);
        for (const Foe& f : g_foes) {
            if (!Alive(f)) continue;
            const float* at = &G<float>(f.ch + kCharPos);
            const float v[8] = {at[0], at[1] + 1.3f, at[2], 1, 0, 0, 1, 0};
            std::memset(HostPtr(buf), 0, 0x80), std::memcpy(HostPtr(buf), v, 16), std::memcpy(HostPtr(buf + 0x40), v + 4, 16);
            const float was = G<float>(f.ch + kCharHealth);
            static constexpr hle::Map kHit = hle::Make({hle::ecx, hle::stack, hle::stack, hle::stack, hle::stack, hle::stack, hle::stack, hle::stack});
            hle::Call(ctx, 0x1E74B0, kHit, {f.ch, buf, buf + 0x40, std::bit_cast<uint32_t>(worth), uint32_t(part), uint32_t(type), Player(), uint32_t(last)});
            char b[96];
            std::snprintf(b, sizeof b, "health %.1f -> %.1f%s", double(was), double(G<float>(f.ch + kCharHealth)), !Alive(f) ? ", dead" : "");
            return b;
        }
        return "none alive";
    }
    if (what == "put") {  // (tests: the first alive set down <m> from the player, along +z)
        const uint32_t p = Player();
        for (const Foe& f : g_foes) {
            if (!p || !Alive(f)) continue;
            const float* pl = &G<float>(p + kCharPos);
            float* at = &G<float>(f.ch + kCharPos);
            at[0] = pl[0], at[1] = pl[1] + 0.05f, at[2] = pl[2] + float(std::atof(arg.c_str()));
            char b[64];
            std::snprintf(b, sizeof b, "%08X health %.0f", f.ch, double(G<float>(f.ch + kCharHealth)));
            return b;
        }
        return "none alive";
    }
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
    if (what == "pick") {  // (tests: card 0 or 1 of the pouch, bought and eaten)
        const int k = std::clamp(std::atoi(arg.c_str()), 0, 1);
        if (!g_prize_up) return "no cards";
        if (g_deal.card[k] >= kDeckCards) return "a bad one";
        TakeCard(k);
        return CardsShut("picked"), "eaten";
    }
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
    g_run_secs = int((g_over_at - std::min(g_over_at, g_run_at)) / 1000);
    uint32_t game = R32(kGame);
    LOGR("onslaught: %s: the end page (score %d, kills %d, head shots %d, melee %d)", g_won ? "won" : "over", Score(),
         Kills(), g_headshots.load(), g_melees.load());
    if (!game) return;
    // (the page's own CONTINUE stays grey, with the run's numbers: live, from the arena's checkpoint, it was a blank row
    // that started the level again, user 2026-12-31)
    W32(layout::kAllowContinue, 0);
    static constexpr hle::Map kOne = hle::Make({hle::ecx, hle::stack});
    hle::Call(ctx, kEndPage, kOne, {game + kInLevel, 0});
}

float g_fell_at[3] = {};
void LoseLife() {
    g_lives = std::max(0, g_lives - 1);
    game::TestEvent("onslaught_life_lost");
    LOGR("onslaught: down in wave %d, %d lives left", g_wave.load(), g_lives.load());
    if (g_lives > 0) return;
    if (g_fx) LOGR("onslaught: the cards gone with the last life");
    CardsReset(), g_quick_shots = 0;
    if (coop::Networked() && !coop::OnslaughtPartnersOut()) Hint("OUT OF LIVES: BACK WITH THE NEXT WAVE");
}
// got up by a partner's hand: where it fell, half its health
void GetUp(X86Context& ctx) {
    if (!coop::life::Revive(ctx, "onslaught: a partner's hand")) return;
    TeleportTo(g_fell_at);
    // (COMBAT MEDIC: all of it back)
    bool medic = false;
    Each([&](int, const Net& n, uint32_t) { medic = medic || (n.help == coop::OwnSession() && (n.fx >> cRescue & 1)); });
    G<float>(Player() + kCharHealth) = g_start_health * (medic ? 1.0f : 0.5f);
    g_shield_until = NowMs() + kShieldMs;
    g_down = false;
    Hint("YOUR PARTNER GOT YOU UP");
    AdrenalineOn(CoopLevel(cAdren));
    if (medic) LOGR("cards: a combat medic's hand"), game::TestEvent("card_medic");
    LOGR("onslaught: got up by a partner");
    game::TestEvent("onslaught_helped");
}

void Tick(X86Context& ctx) {
    AiWatchTick();
    bool want = Wanted(Level()) && InPlay();
    if (want && !g_active) {
        g_active = true;
        g_started = false;
    }
    if (!g_active) return;
    if (const int host = coop::OnslaughtHostLook(); host >= 0 && host != g_look_now) {  // (the host's time of day)
        if (g_wave > 0) g_look_was = g_look_now.load(), g_look_at = NowMs();
        g_look_now = host;
    }
    if (!InPlay()) return;  // paused, a menu, loading: all waits
    uint64_t now = NowMs();
    if (!g_started) Start(ctx);
    // (each tick: a section further on loads with its own)
    if (g_started && !Range() && weapons::ClearMapPickups(ctx, Level() == 0)) game::TestEvent("onslaught_map_cleared");
    // (user 2026-12-30) every arena starts with the mission's first gun alone, and three magazines
    if (g_strip_from && g_started && (weapons::OnlyHeld(ctx, 3) || NowMs() - g_strip_from > 15000)) g_strip_from = 0, game::TestEvent("onslaught_one_gun");
    // the clocks stand still while the game's paused (the shop shut, the wave came)
    g_tick_ms = now - g_last_tick;
    if (g_tick_ms > 500) {
        for (uint64_t* t : {&g_play_at, &g_phase_at, &g_last_spawn, &g_down_at, &g_over_at, &g_unit_since, &g_run_at}) if (*t) *t += g_tick_ms;
        if (g_shield_until) g_shield_until += g_tick_ms;
        for (Foe& f : g_foes) f.near_at += g_tick_ms;
        g_tick_ms = 0;
    }
    g_last_tick = now;
    // (the level's allies may come in with its first units, before onslaught is on: taken out over the first 30 s. On
    // every copy: the waves' tick had it, the host's alone, and player two kept mission 1's squad, user 2026-12-14)
    if (now - g_play_at < 30000) {
        static uint64_t dropped = 0;
        if (now - dropped > 1000) dropped = now, DropAllies(ctx);
    }
    if (g_unit_target) {
        // (the waves wait: the first one's clock starts once the arena is picked)
        const bool there = coop::world::StepToUnit(ctx, g_unit_target);
        if (there || (now > g_unit_since && now - g_unit_since > 40000)) {
            if (!there) LOGR("onslaught: section: unit %u not reached in 40 s, the arena where it got", g_unit_target);
            g_unit_target = 0;
            if (Range()) OpenRange(ctx);
            else PickArena(ctx);
            g_play_at = g_run_at = now, g_ready = false;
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
        std::memcpy(g_fell_at, &G<float>(Player() + kCharPos), 12);
        g_fallen = !g_over && PartnerUp();
        if (g_fallen) Hint("DOWN: YOUR PARTNER HAS 20 SECONDS TO GET YOU UP"), LOGR("onslaught: down in wave %d, a partner may get it up", g_wave.load());
        else LoseLife();
    }
    if (g_fallen && !down) g_fallen = false;
    if (g_fallen && Helped()) {
        g_fallen = false;
        GetUp(ctx);
        down = false;
    } else if (g_fallen && (now - g_down_at > kFallenMs || !PartnerUp())) {
        g_fallen = false;
        LoseLife();
        g_down_at = now - std::min(now, kRespawnMs - 1000);  // (it has lain there long enough)
    }
    HelpTick(now);
    QuickTick(now);
    CardsTick(now);
    DualTick(ctx, now);
    CoopCards(ctx, now);
    BoomTick(ctx, now);
    PouchTick(now);
    BoxTick(ctx, now);
    // (user's picks 2026-12-29) out of lives: back as the next wave starts, for half the cash
    if (g_down && !g_fallen && g_lives == 0 && !g_over) {
        if (!g_out_wave) g_out_wave = std::max(1, g_wave.load());
        else if (g_wave > g_out_wave) {
            g_out_wave = 0, g_lives = 1;
            const int half = g_cash / 2;
            g_cash -= half;
            Respawn(ctx);
            Hint("BACK FOR WAVE " + std::to_string(g_wave.load()) + ": $" + std::to_string(half) + " GONE");
            game::TestEvent("onslaught_back");
            down = PlayerDown();
        }
    } else g_out_wave = 0;
    // (user 2026-12-10, co-op) the host's waves shown here; over when every player is out of lives (the host says
    // so for all: a joining copy takes it from the host)
    int host_wave = 0, host_left = 0;
    bool host_over = false;
    const bool from_host = !RunsWaves() && coop::OnslaughtHost(host_wave, host_left, host_over);
    if (from_host) {
        Net net;
        uint32_t session;
        if (coop::OnslaughtNet(0, net, session)) g_waves = net.waves;
        if (host_wave != g_wave) {
            g_card = coop::OnslaughtNet(0, net, session) && net.card < kCards ? net.card : 0;
            if (host_wave > 0) Hint(WaveWords(host_wave, 0)), game::VrWaveSound();
            if (g_wave == 0 && host_wave == 5) g_cash += kHeadStartCash;
            g_wave = host_wave;
            CardsWave(host_wave);
        }
        g_left = host_left;
        int score = 0, kills = 0;
        if (coop::OnslaughtHostScore(score, kills)) {
            // (user 2026-12-21: no store for player two) the team's points are this player's cash too, as the host's:
            // each has all of them, to spend on their own
            const int more = score - g_score;
            if (more > 0) {
                Earn(Pay(more));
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
    ScoreTick(now);
    const bool all_out = g_down && !g_fallen && g_lives == 0 && coop::OnslaughtPartnersOut();
    if (!g_over && (from_host ? host_over : all_out)) {
        g_over = true, g_over_at = now;
        if (g_prize_up) CardsShut("it's over");
        SetPhase(Phase::Over);
        // (the host's win is every player's: its words here, and the next difficulty unlocked)
        g_won = from_host && coop::OnslaughtHostWon();
        if (g_won) UnlockNext();
        KeepBest();
        Hint((g_won ? "ALL " + std::to_string(g_waves) + " WAVES SURVIVED" : "GAME OVER AT WAVE " + std::to_string(g_wave.load())) +
             ": SCORE " + std::to_string(Score()));
        if (g_new_best) Hint("NEW BEST HERE");
        game::TestEvent("onslaught_game_over");
        LOGR("onslaught: game over at wave %d%s: score %d, kills %d", g_wave.load(), from_host ? " (the host's)" : "",
             Score(), Kills());
    }
    if (from_host && !g_over) {
        // the pouch here as the host's opens (every other wave), shut as the next wave starts
        if (g_prize_up && host_wave != g_shop_wave) CardsShut("the host's next wave");
        if (host_wave > 0 && host_left == 0 && g_shop_wave != host_wave) {
            g_shop_wave = host_wave;
            if (DealsAfter(host_wave)) OfferPrize();
            else NoPrize();
        }
        ShopTick(ctx, now);
    }
    if (!down && g_down && !g_over) g_down = false;  // up some other way (co-op's revive)
    if (g_down && !g_fallen && !g_over && g_lives > 0 && now - g_down_at > kRespawnMs) Respawn(ctx);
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
    CardsReset(true);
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
    g_card = kNoCard, g_fallen = false, g_help = 0, g_look_was = -1;
    {
        std::lock_guard lock(g_box_lock);
        g_box = Box{};
    }
    range::BoxAway();
}

// the end page's words (the mission failed page's, MainUS.bin's ids; user 2026-12-10: only the kills and the score):
// its title the kills and the score, its greyed "continue mission" how it ended; restart and quit stay
constexpr uint32_t kMissionFailed = 0xAC132742, kContinueMission = 0x89BE6887;
std::string ResultsText(uint32_t id) {
    if (id == kMissionFailed)
        return "wave " + std::to_string(g_wave.load()) + "   score " + std::to_string(Score()) + "   kills " + std::to_string(Kills());
    if (id == kContinueMission) {
        // (user's screenshot 2026-12-30: run off the page's edge, and against RESTART under it: shorter, and EndLine's place)
        char t[16];
        std::snprintf(t, sizeof t, "%d:%02d", g_run_secs / 60, g_run_secs % 60);
        std::string s = (g_new_best ? "new best!   " : g_won ? std::to_string(g_waves) + " waves survived in " : std::string("lasted ")) + t;
        // (whose kills are counted here: the copy that runs the waves)
        if (RunsWaves()) s += "   head shots " + std::to_string(g_headshots.load()) + "   melee " + std::to_string(g_melees.load());
        return s;
    }
    return "\x01";  // (none of ours)
}
bool EndPage() { return g_active && g_finishing; }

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
                static const char kTip[] = "onslaught: survive the waves. every other wave, take a card off your left arm and eat it";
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
    // (stepping on to a section passes the mission's checkpoints and objectives: their words left out)
    if (InPlay() && !g_finishing && !Range()) {
        std::string low(orig, strnlen(orig, 64));
        for (char& c : low) c = char(std::tolower(uint8_t(c)));
        if (low.find("checkpoint") != std::string::npos || low.find("secondary objective") != std::string::npos) {
            static uint32_t none = 0;
            if (!none) none = mem::AllocSystem(128), std::memset(HostPtr(none), 0, 128);
            static std::set<uint32_t> told;
            if (told.insert(id).second) LOGR("onslaught: \"%s\" (%08X) not shown", low.c_str(), id);
            return none;
        }
    }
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
    if (Cursed(uBlind)) return false;
    std::lock_guard lock(g_last_lock);
    if (!Active() || !g_last_set || NowMs() - g_last_set > 500) return false;
    std::memcpy(at, g_last_at, 12);
    distance = g_last_dist;
    return true;
}

int OnslaughtRadar(float (*at)[3], float* distance, int most) {
    using namespace onslaught;
    if (!Shared(cRadar) && !Shared(cSpot)) return 0;
    std::lock_guard lock(g_last_lock);
    if (NowMs() - g_radar_set > 500) return 0;
    const int n = std::min(most, g_radar_n);
    for (int i = 0; i < n; i++) std::memcpy(at[i], g_radar_at[i], 12), distance[i] = g_radar_dist[i];
    return n;
}
// the weapon box, between the fights: for its tag
bool OnslaughtBox(float* at, float& distance, int& price) {
    using namespace onslaught;
    if (!Active() || range::Active()) return false;
    std::lock_guard lock(g_box_lock);
    // (user 2026-12-29) marked all the while it can be opened, in a fight and close to it too; else between fights, from afar
    const uint64_t now = NowMs(), ready = g_box_ready;
    price = ready && now < ready + 300 ? std::max(1, BoxPrice()) : 0;  // (1: free)
    if (!g_box.on || (!price && g_left > 0 && now - g_box.moved_at > 15000)) return false;
    const uint32_t p = Player();
    if (!p) return false;
    std::memcpy(at, g_box.at, 12), at[1] += 1.5f;
    distance = Dist(&G<float>(p + kCharPos), g_box.at);
    if (price) at[1] -= 0.3f * std::clamp((4 - distance) / 2, 0.0f, 1.0f);  // (under the eyes close to it)
    return price || distance > 5;
}
bool OnslaughtSilver() { return onslaught::Fx(onslaught::cSilver) || onslaught::Fx(onslaught::cStorm) || game::VrDualOn(); }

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

// the light's change under way (NIGHT FALLS): 1 done
float LookFade() {
    const int was = g_look_was;
    const uint64_t now = NowMs(), at = g_look_at;
    return was < 0 || was == g_look_now || now >= at + kLookFadeMs ? 1.0f : float(now - std::min(now, at)) / float(kLookFadeMs);
}
constexpr float kLookLight[4] = {0.5f, 0.85f, 1.05f, 1.05f}, kLookTint[4] = {0.8f, 0.45f, 0.25f, 0.25f};

float OnslaughtNight() {
    // (user 2026-12-10: the loading screen after quitting flickered: the night stayed on while Active() outlived play)
    if (!onslaught::Active() || !InPlay()) return 0.0f;
    // LIGHTS OUT: next to none, and a flash of it with every shot near or far
    static uint64_t dark_from = 0;
    if (Shared(kEventBit + eLights)) {
        const uint64_t now = NowMs(), at = g_flash_at;
        if (!dark_from) dark_from = now;
        const float in = std::min(1.0f, float(now - dark_from) / 2500), flash = now >= at && now - at < 110 ? 1 - float(now - at) / 110 : 0.0f;
        return 0.5f + (0.28f - 0.5f) * in + 0.5f * flash * in;
    }
    dark_from = 0;
    // the day's looks: the light, and its colour's way (OnslaughtNightTint: 2 * the colour + the amount)
    if (const float k = LookFade(); k < 1 && !NightLevel(Level())) return kLookLight[g_look_was & 3] * (1 - k) + kLookLight[g_look_now & 3] * k;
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
// SILENT NIGHT: how much of a sound at p that began then is heard: a silenced shot some, all else of theirs next to none
float OnslaughtQuiet(const float* p, uint64_t began) {
    if (!g_quiet_on.load(std::memory_order_relaxed)) return 1;
    std::lock_guard lock(g_quiet_lock);
    for (const auto& a : g_quiet) {
        const float dx = p[0] - a.at[0], dy = p[1] - a.at[1], dz = p[2] - a.at[2];
        if (dx * dx + dz * dz > 1.7f || dy < -1 || dy > 2.6f) continue;
        const int64_t off = int64_t(began) - int64_t(a.shot);
        return off > -120 && off < 120 ? 0.45f : 0.02f;
    }
    return 1;
}
bool OnslaughtHush() { return onslaught::Active() && InPlay() && g_wave == 0; }

// a moon in onslaught's night sky (user 2026-12-10), not on the levels with a night of their own: its way in the world
// (y up; the lighting's moonlight comes from it too)
void SkyMoonSide(float* dir);  // vr_lights.cpp
bool OnslaughtMoon(float* dir) {
    if (!onslaught::Active() || !InPlay() || g_look_now.load() != 0 || NightLevel(Level()) || Shared(kEventBit + eLights)) return false;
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
    if (onslaught::Active() && InPlay()) return Shared(kEventBit + eLights) ? 0 : g_look_now.load();
    const int level = Level();
    return level == 0 ? 3 : NightLevel(level) ? 0 : 2;
}

float OnslaughtNightTint() {
    if (Shared(kEventBit + eLights)) return 0.8f;
    // 2 * the colour (vulkan.cpp: 0 the moon's blue, 1 an overcast grey, 2 the afternoon's warm) + the amount
    // (a change: the old colour out, then the new one in)
    if (const float k = LookFade(); k < 1) {
        const int look = k < 0.5f ? g_look_was & 3 : g_look_now & 3;
        return float(2 * look) + kLookTint[look] * std::fabs(1 - 2 * k);
    }
    switch (g_look_now.load()) {
    case 1: return 2 + 0.45f;
    case 2: return 4 + 0.25f;
    default: return 0.8f;  // (mostly the moon's blue: was 0.55)
    }
}  // (mostly the moon's blue: was 0.55)


std::string OnslaughtTip() {
    // (user 2026-12-10: the wave and enemy count off the left hand; the score and lives are on the hud)
    static const bool keep = Dev("dev_onslaught_tip");
    if (!onslaught::Active()) return {};
    if (std::string t = CardsTip(); !t.empty()) return t;
    if (!keep) return {};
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
bool OnslaughtScoreWanted() { return onslaught::Active() && HudShown() && !OnslaughtGameFont(); }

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
    std::lock_guard lock(g_prize_lock);
    award = NowMs() - g_award_at < 2500 ? g_award : std::string();
}

// the lives left, for the hud's strip under the health (render thread)
int OnslaughtLives() { return onslaught::Active() && !range::Active() && !OnslaughtGameFont() ? g_lives.load() : -1; }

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
