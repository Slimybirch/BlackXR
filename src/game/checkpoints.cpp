// The last save, one a profile: the mission begun last, its checkpoint once it has one, or the next mission after one
// is finished. The game only kept a checkpoint in memory until the mission was left. The title menu's CONTINUE MISSION
// loads the save, or the furthest mission without one; LOAD MISSION (exit_menu.cpp) picks a mission as it did before.
// From black-xberecomp by TGP482 (MIT, src/game/checkpoints.cpp, 2026-12-28). Theirs hooks into the middle of the game's
// functions; here the functions beside those places are wrapped, so the game isn't recompiled for it. Onslaught, the
// range and a mission played as a partner's guest keep nothing: the save stays the campaign's.
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>

#include <strings.h>

#include "common/translations.h"
#include "core/log.h"
#include "game/checkpoints.h"
#include "game/coop.h"
#include "game/flash.h"
#include "game/layout.h"
#include "game/onslaught.h"
#include "game/range.h"
#include "xdk/hle.h"

using namespace kernel;
using namespace layout;
namespace fs = std::filesystem;

namespace {

constexpr char kFile[] = "T:\\checkpoint.bin";  // the title's own data, beside its saves
constexpr uint32_t kVersion = 2;
constexpr uint32_t kNotBegun = 0;  // a save's unit: the mission starts with its briefing
constexpr uint32_t kFirstUnit = 1;

// game object
constexpr uint32_t kGameMission = 0x2020C;  // byte
constexpr uint32_t kGameStage = 0x2020E;    // byte, 1 in every mission
constexpr uint32_t kGameDifficulty = 0x2014C;
constexpr uint32_t kMissionState = 0x20F78;  // kGameState in a mission

constexpr uint32_t kNextState = 0x2D0D68;
constexpr uint32_t kEnterNextState = 0x20DDD0;  // cdecl (film skipped)
constexpr uint32_t kSetTargetText = 0x11C3C0;   // the loading screen's objectives target
constexpr uint32_t kSetPage = 0x14240;          // eax a page's name, esi the front end: the page asked for
constexpr uint32_t kTitleWithContinue = 0x28E5FC, kMissionSelect = 0x28E4B8;  // "blacktitlemenu", "MissionModeSelect"

constexpr uint32_t kMissionOrder = 0x288648;  // the mission numbers in the order they are played, bytes
constexpr uint32_t kMissions = 8;
constexpr uint32_t kUnlocked = 0x2D0D9E;  // profile, a byte for each mission in order
constexpr uint32_t kUnlockedStep = 0x20;
constexpr uint32_t kUnlockedDifficulty = 0x100;

// what the checkpoint itself keeps (0x1C8D20)
constexpr uint32_t kMissionTime = 0x2F3BF4;
constexpr uint32_t kMissionStats = 0x2F3C00;
constexpr uint32_t kKeptObjectives = 0x2F3BFC;
constexpr uint32_t kWorldRespawn = 0x3F0;  // the player's guns, ammo and health
constexpr uint32_t kRespawnOwned = 0x50;   // a byte for each gun of the game's table
constexpr uint32_t kGunTable = 0x2D12D0;
constexpr uint32_t kGunCount = 1;  // byte

// the world's objectives: the array and its count; an entry its definition, state and progress
constexpr uint32_t kWorldObjectives = 0x930;
constexpr uint32_t kObjectiveSize = 12;
constexpr uint32_t kObjectiveState = 4;
constexpr uint32_t kMostObjectives = 32;  // no mission has more than 16
constexpr uint32_t kWorldLoadState = 0x5AE0;  // the world loader's step (0x1EDC90)
constexpr uint32_t kObjectivesLoaded = 0x0A;

constexpr uint32_t kQuitWarning = 0x66427585;  // FE_QUITWARNING

// the file; all below guns is a checkpoint's, past the first unit
struct Save {
    uint32_t version;  // 0 for no save
    uint32_t mission;
    uint32_t difficulty;
    uint32_t unit;
    uint32_t guns;
    uint32_t time;
    uint8_t stats[16];
    uint8_t respawn[kRespawnOwned];
    uint8_t owned[256];
    uint64_t objectives[kMostObjectives];  // state and progress
};

bool g_resuming = false;  // the mission being entered goes on from the save's checkpoint
bool g_ending = false;    // in the in-level state's tick, where a mission done goes into the profile

// read once, on the title menu
Save& Kept() {
    static Save save = [] {
        Save read = {};
        std::ifstream in(ResolvePath(kFile, 0), std::ios::binary);
        bool whole = bool(in.read(reinterpret_cast<char*>(&read), sizeof(read)));
        if (whole && read.version == kVersion)
            LOGR("save: read: mission %u, difficulty %u, unit %u", read.mission, read.difficulty, read.unit);
        return whole && read.version == kVersion ? read : Save{};
    }();
    return save;
}

// under another name first, so a crash never leaves half a file
void Write() {
    const Save& save = Kept();
    fs::path file = ResolvePath(kFile, 0);
    fs::path fresh = file;
    fresh += ".tmp";
    std::error_code error;
    fs::create_directories(file.parent_path(), error);
    error.clear();
    std::ofstream out(fresh, std::ios::binary);
    out.write(reinterpret_cast<const char*>(&save), sizeof(save));
    out.close();
    if (out) fs::rename(fresh, file, error);
    if (!out || error) LOGE("save: %s not written", file.string().c_str());
    else LOGR("save: mission %u, difficulty %u, unit %u", save.mission, save.difficulty, save.unit);
}

void Drop() {
    Kept() = {};
    std::error_code error;
    fs::remove(ResolvePath(kFile, 0), error);
    LOGR("save: dropped");
}

uint32_t Mission() { return G<uint8_t>(R32(kGame) + kGameMission); }
uint32_t Difficulty() { return R32(R32(kGame) + kGameDifficulty); }
uint32_t GunCount() { return G<uint8_t>(R32(R32(kGunTable)) + kGunCount); }
uint32_t ObjectiveCount() { return std::min(R32(R32(kWorld) + kWorldObjectives + 4), kMostObjectives); }

void KeepStart(uint32_t mission, uint32_t unit) {
    Save& save = Kept();
    save = {};
    save.version = kVersion;
    save.mission = mission;
    save.difficulty = Difficulty();
    save.unit = unit;
    Write();
}

void KeepCheckpoint() {
    Save& save = Kept();
    save = {};
    save.version = kVersion;
    save.mission = Mission();
    save.difficulty = Difficulty();
    save.unit = R32(kCheckpointUnit);
    save.guns = GunCount();
    save.time = R32(kMissionTime);
    uint32_t respawn = R32(kWorld) + kWorldRespawn;
    std::memcpy(save.stats, HostPtr(kMissionStats), sizeof(save.stats));
    std::memcpy(save.respawn, HostPtr(respawn), sizeof(save.respawn));
    std::memcpy(save.owned, HostPtr(R32(respawn + kRespawnOwned)), save.guns);
    for (uint32_t i = 0; i < ObjectiveCount(); i++)
        save.objectives[i] = R64(R32(kKeptObjectives) + i * kObjectiveSize + kObjectiveState);
    Write();
}

bool Unlocked(uint32_t at) {
    return G<uint8_t>(kUnlocked + Difficulty() * kUnlockedDifficulty + at * kUnlockedStep);
}

// for a profile older than the save: its furthest mission, on the difficulty it was left on
Save FurthestMission() {
    uint32_t at = kMissions - 1;
    while (at && (!Unlocked(at) || game::OpenByCheat(Difficulty(), at))) at--;
    Save save = {};
    save.mission = G<uint8_t>(kMissionOrder + at);
    save.difficulty = Difficulty();
    save.unit = kNotBegun;
    return save;
}

const char* PageAt(uint32_t ui, uint32_t at) { return static_cast<const char*>(HostPtr(ui + at)); }

// a profile with no mission finished gets the title menu without CONTINUE MISSION, and its mission select isn't shown;
// a save gives it both
void WithSave(X86Context& ctx, uint32_t page) {
    const uint32_t ui = R32(kUi);
    if (!Kept().version || !ui || strcasecmp(PageAt(ui, kTargetPage), "blacktitlemenu2") != 0) return;
    X86Context saved = ctx;
    ctx.esi = ui, ctx.eax = page;
    CallGuest(ctx, kSetPage, {});
    ctx = saved;
}

}  // namespace

namespace game {

bool CheckpointsOff() {
    return onslaught::Requested() || onslaught::Active() || range::Active() || (coop::Networked() && !coop::Hosting());
}

// prompts.cpp's string lookup: quitting no longer loses the checkpoint; 0 for any other
uint32_t MissionText(uint32_t id) {
    if (id != kQuitWarning || !G<uint8_t>(kHasCheckpoint) || CheckpointsOff()) return 0;
    return flash::Text(app::Ui("Progress since the last checkpoint will be lost!  are you sure you want to quit?", false).c_str());
}

}  // namespace game

// the title menu asked for (at the boot, after a mission), and the page back from the difficulties
X86_EXTERN_FUNC(__imp__sub_001F8B50);
X86_FUNC(sub_001F8B50) {
    __imp__sub_001F8B50(ctx, base);
    WithSave(ctx, kTitleWithContinue);
}
X86_EXTERN_FUNC(__imp__sub_001138F0);
X86_FUNC(sub_001138F0) {
    __imp__sub_001138F0(ctx, base);
    WithSave(ctx, kMissionSelect);
}

// the pages' StartGame: plays the mission's briefing, then enters it. A mission already begun goes straight in
X86_EXTERN_FUNC(__imp__sub_0020DE00);
X86_FUNC(sub_0020DE00) {
    g_resuming = false;
    if (strcasecmp(PageAt(R32(kUi), kPageName), "blacktitlemenu") != 0) return __imp__sub_0020DE00(ctx, base);
    if (onslaught::Requested()) onslaught::SetRequested(false);  // (left on by an onslaught or range before it)
    const Save save = Kept().version ? Kept() : FurthestMission();
    uint32_t game = R32(kGame);
    G<uint8_t>(game + kGameMission) = uint8_t(save.mission);
    G<uint8_t>(game + kGameUnit) = kFirstUnit;
    G<uint8_t>(game + kGameStage) = 1;
    W32(game + kGameDifficulty, save.difficulty);
    g_resuming = save.unit > kFirstUnit && save.guns == GunCount();
    LOGR("save: CONTINUE MISSION: mission %u, difficulty %u, unit %u%s", save.mission, save.difficulty, save.unit,
         g_resuming ? ", from its checkpoint" : "");
    X86Context saved = ctx;
    CallGuest(ctx, kSetTargetText, {});
    ctx = saved;
    if (save.unit == kNotBegun) return __imp__sub_0020DE00(ctx, base);
    W32(kNextState, game + kMissionState);
    CallGuest(ctx, kEnterNextState, {0});
    ctx = saved;
    Return(ctx, 0, 0);
}

// called once a mission is entered from the menu or the failed page's restart (its only caller, 0x20CE35), after the
// game forgets the last checkpoint
X86_EXTERN_FUNC(__imp__sub_001B3E80);
X86_FUNC(sub_001B3E80) {
    __imp__sub_001B3E80(ctx, base);
    if (game::CheckpointsOff()) {
        g_resuming = false;
        return;
    }
    if (!g_resuming) {
        if (!G<uint8_t>(kHasCheckpoint)) KeepStart(Mission(), kFirstUnit);
        return;
    }
    const uint32_t unit = Kept().unit;
    G<uint8_t>(kHasCheckpoint) = 1;
    W32(kCheckpointUnit, unit);
    W32(kAllowContinue, 1);
    G<uint8_t>(R32(kGame) + kGameUnit) = uint8_t(unit);
}

// the world loader's next step once its objectives are loaded (0x1EDFE8), the player not made yet
X86_EXTERN_FUNC(__imp__sub_0013EF10);
X86_FUNC(sub_0013EF10) {
    const uint32_t world = R32(kWorld);
    if (g_resuming && world && R32(world + kWorldLoadState) == kObjectivesLoaded) {
        g_resuming = false;
        const Save& save = Kept();
        const uint32_t respawn = world + kWorldRespawn;
        W32(kMissionTime, save.time);
        std::memcpy(HostPtr(kMissionStats), save.stats, sizeof(save.stats));
        // (the array's own place is this load's)
        std::memcpy(HostPtr(respawn), save.respawn, sizeof(save.respawn));
        std::memcpy(HostPtr(R32(respawn + kRespawnOwned)), save.owned, save.guns);
        // the game copies whole entries back, so each needs its definition too
        const uint32_t from = R32(world + kWorldObjectives), to = R32(kKeptObjectives);
        for (uint32_t i = 0; i < ObjectiveCount(); i++) {
            W32(to + i * kObjectiveSize, R32(from + i * kObjectiveSize));
            W64(to + i * kObjectiveSize + kObjectiveState, save.objectives[i]);
        }
        LOGR("save: the checkpoint's guns, health and objectives put back (unit %u)", save.unit);
    }
    __imp__sub_0013EF10(ctx, base);
}

// the checkpoint reached
X86_EXTERN_FUNC(__imp__sub_001C8D20);
X86_FUNC(sub_001C8D20) {
    __imp__sub_001C8D20(ctx, base);
    const uint32_t game = R32(kGame);
    if (R32(game + kGameState) == game + kMissionState && !game::CheckpointsOff()) KeepCheckpoint();
}

// The mission done: the next one's turn, once the profile has this one: the same one again when the next stays locked,
// for too few objectives, and no save after the last
X86_EXTERN_FUNC(__imp__sub_0020EB60);
X86_FUNC(sub_0020EB60) {
    g_ending = true;
    __imp__sub_0020EB60(ctx, base);
    g_ending = false;
}
X86_EXTERN_FUNC(__imp__sub_001FC5D0);
X86_FUNC(sub_001FC5D0) {
    __imp__sub_001FC5D0(ctx, base);
    if (!g_ending || game::CheckpointsOff()) return;
    g_ending = false;
    uint32_t at = 0;
    while (at < kMissions && G<uint8_t>(kMissionOrder + at) != Mission()) at++;
    const uint32_t next = at + 1;
    if (next >= kMissions) return Drop();
    if (Unlocked(next)) KeepStart(G<uint8_t>(kMissionOrder + next), kNotBegun);
    else KeepStart(Mission(), kFirstUnit);
}

// a new profile takes the place of the old one (its only caller, 0x203EAB)
X86_EXTERN_FUNC(__imp__sub_001F5A80);
X86_FUNC(sub_001F5A80) {
    Drop();
    __imp__sub_001F5A80(ctx, base);
}

namespace game {
void MissionRestarted() {
    if (!CheckpointsOff()) KeepStart(Mission(), kFirstUnit);
}
}  // namespace game
