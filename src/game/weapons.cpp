// The weapons page of the F10 panel: any of the game's player weapons in any level.
//
// Every level's weapon table holds all seventeen player weapons, but a level ships only the first person banks
// (Levels\Level_NN\fpguns\<weapon>.db and .wdd: the gun, arms, animations and sounds) and the world models
// (Guns.bin, the "<weapon>_LOD" models a dropped gun shows) of the guns it uses. So a weapon is given the game's way:
// created from the table, put in the slot not in hand, and switched to as the d-pad does; a bank the level lacks is
// read from another level's folder, and a world model it lacks from another level's Guns.bin.
#include "game/coop_npcs.h"
#include "game/weapons.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <deque>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "app/app.h"
#include "core/log.h"
#include "game/layout.h"
#include "game/onslaught.h"
#include "game/vr_world_stock.h"
#include "game/world_guns.h"
#include "kernel/disc.h"
#include "kernel/memory.h"
#include "xdk/hle.h"
#include "xr.h"

using namespace kernel;
using namespace layout;
namespace fs = std::filesystem;

namespace {

// the weapon manager: +0 the weapon table, +4 the weapon objects (0x110 each), +8 their in use flags
constexpr uint32_t kWeaponManager = 0x2D12D0;
constexpr uint32_t kTableCount = 1;  // byte
constexpr uint32_t kTableEntries = 4;
constexpr uint32_t kEntrySize = 0x20;  // name key (8 bytes), weapon data, ...
// resource manager: the TEXTURE and MODELS dictionaries looked up by name, 11 of each
constexpr uint32_t kResources = 0x2D45D8;
constexpr uint32_t kTextureDicts = 0xC64;
constexpr uint32_t kModelDicts = 0xC90;
constexpr int kDictSlots = 11;
constexpr int kDictSlotsKept = 3;  // left free for the level's own later loads
int g_slots_kept = kDictSlotsKept;  // (onslaught keeps 1 or 2; NOTES 2026-12-22)
// guest functions
constexpr uint32_t kCreateWeapon = 0x1CEE10;  // edi the manager; (owner, type, 0) -> the weapon
constexpr uint32_t kFreeWeapon = 0x1C9B90;    // edi the manager, edx the weapon
constexpr uint32_t kFindModel = 0x1F83E0;     // (resources, key low, key high) -> the model or 0
constexpr uint32_t kFixGuns = 0xB5F20;        // eax a Guns.bin in memory: relocated and its dictionaries registered
// world
constexpr uint32_t kWorldState = 0x5AE0;  // the level loader's step
constexpr uint32_t kStatePlaying = 0x1C;
constexpr uint32_t kWorldSilver = 0x5CB0;  // byte: the level loaded Guns_s.bin
// player
constexpr uint32_t kPlayerKind = 0xC4;
constexpr uint32_t kKindPlayer = 2;
constexpr uint32_t kPlayerInventory = 0x278;
// inventory: the ammunition of each type (words) first
constexpr uint32_t kInvOwner = 0x1C;
constexpr uint32_t kInvSlots = 0x20;     // the weapons, one a slot
constexpr uint32_t kInvHeld = 0x24;      // the weapon in hand
constexpr uint32_t kInvSwitchTo = 0x28;  // the weapon a switch brings out
constexpr uint32_t kInvRequest = 0x38;   // 2 asks to switch to the other slot, as the d-pad does
constexpr uint32_t kInvBusy = 0xB4;       // 0x13 while the suppressor animation runs
constexpr uint32_t kInvSlotCount = 0x42;  // byte
constexpr uint32_t kInvSlotHeld = 0x43;   // byte
constexpr bool kProbe = false;  // true: the old per word probe writes weapons_diag.log
constexpr bool kTrack = true;   // true: what each pickup (suppressor, medkit...) changes in memory is logged
constexpr uint32_t kPickupManager = 0x2D0D64;  // the pickup manager (or a pointer to it)
constexpr uint32_t kPickupTable = 0x5844;      // its pickups, 0x160 bytes each: +0x140 kind, +0x148 type, +0x154 collected
constexpr uint32_t kPickupSize = 0x160;
constexpr uint32_t kStaticAt = 0x2D0000;   // game globals around the managers (track: ownership flags may live here)
constexpr uint32_t kStaticBytes = 0x2000;
constexpr int kPickupMax = 96;
constexpr int kAmmoTypes = 10;
constexpr uint32_t kPlayerMedkits = 0x8E1;  // byte in the player: the medkits held (found by the pickup tracker), the game holds 3
constexpr int kMedkitMax = 3;
constexpr uint32_t kAmmoMax = 999;
// weapon and its data
constexpr uint32_t kWeaponType = 0;  // byte: index in the table
constexpr uint32_t kWeaponAnim = 0xD8;        // the first person animation id, 0 when idle (0x19 attach, 0x1A detach)
constexpr uint32_t kWeaponSuppressed = 0x108;  // 1 while the suppressor is on (found by diffing snapshots); a byte: the next, +0x109,
                                               // is 1 through an automatic's burst (read as a word, any gun was "silenced" firing)
constexpr uint32_t kWeaponData = 0xEC;
constexpr uint32_t kWeaponMagazine = 0xF4;  // the main fire's magazine, +0xF8 the alternate fire's
constexpr uint32_t kMagazineData = 8;
constexpr uint32_t kDataClip = 0x60;
constexpr uint32_t kDataAmmoType = 0x64;

// the game's files under D:, the disc image when it runs from one, else the game's folder
const std::string kDiscRoot = "D:\\";

// names as the game keeps them: twelve characters of " -/0-9A-Z_" in base 40
std::string Decode(uint64_t key) {
    char s[13] = {};
    for (int i = 11; i >= 0; i--) {
        int c = int(key % 40);
        key /= 40;
        s[i] = c == 0 ? ' ' : c == 1 ? '-' : c == 2 ? '/' : c < 13 ? char('0' + c - 3) : c < 39 ? char('A' + c - 13) : '_';
    }
    std::string out = s;
    out.erase(out.find_last_not_of(' ') + 1);
    return out;
}

uint64_t Encode(const std::string& name) {
    uint64_t key = 0;
    for (size_t i = 0; i < 12; i++) {
        char ch = i < name.size() ? char(std::toupper(uint8_t(name[i]))) : ' ';
        int c = ch == '-' ? 1 : ch == '/' ? 2 : ch >= '0' && ch <= '9' ? 3 + ch - '0' : ch >= 'A' && ch <= 'Z' ? 13 + ch - 'A' : ch == '_' ? 39 : 0;
        key = key * 40 + uint64_t(c);
    }
    return key;
}

// the names the game's own text gives them, told apart by clip and ammunition; the silver ones end in 5
const std::map<std::string, std::string> kNames = {
    {"PST", "Pistol"},         {"PS5", "Pistol (Silenced)"},  {"GK1", "Glock"},        {"GK5", "Glock (Silenced)"},
    {"MGN", "Magnum"},         {"MG5", "Magnum"},             {"SMG", "Uzi"},          {"SM5", "Uzi"},
    {"SM3", "MAC-10"},         {"MC5", "MAC-10"},             {"MP1", "MP5"},          {"MP5", "MP5 (Suppressed)"},
    {"P90", "P90"},            {"P95", "P90"},                {"AK1", "AK-47"},        {"AK5", "AK-47"},
    {"ASR", "G36C"},           {"AS5", "G36C"},               {"M16", "M16"},          {"M45", "M16"},
    {"BNS", "M16A2 + M203"},   {"SHG", "SPAS 12"},            {"SH5", "SPAS 12"},      {"RM1", "Remington 870"},
    {"RM5", "Remington 870"},  {"SNR", "Walther 2000"},       {"SN5", "Walther 2000 (Silenced)"}, {"HVY", "M249"},
    {"HV5", "M249"},           {"RPG", "RPG"},                {"GRL", "Grenade launcher"},
};

std::string Label(const std::string& key_name) {
    std::string code = key_name.size() > 4 && key_name.compare(0, 4, "BG1_") == 0 ? key_name.substr(4) : key_name;
    auto it = kNames.find(code);
    return it == kNames.end() ? code : it->second;
}

// ---- automatic suppressor: weapon+0x108 is 1 while the suppressor is on ----------------------------------------
// Weapons whose table code is listed get it set once when they are in hand and idle. The default list is what the
// tests proved (Glock, AK-47, Pistol, MP5, Walther 2000, Uzi, G36C, MAC-10, P90, M16); suppressor_codes.txt beside the log (codes separated by spaces, e.g. "GK1 AK1 MP1")
// replaces it, to try other weapons.
std::atomic<bool> g_auto_suppressor{false};  // the panel offers both versions of each weapon; true also forces it on pickups
std::set<std::string> g_supp_codes;
std::map<uint32_t, int> g_applied;  // weapon object -> type it was handled as
uint32_t g_swap_back = 0;           // a weapon to bring back out once the other one is in hand

std::string CodeOf(const std::string& key_name) {
    return key_name.size() > 4 && key_name.compare(0, 4, "BG1_") == 0 ? key_name.substr(4) : key_name;
}

// the save-data folder: the shared Black folder on android, the host's files dir elsewhere
static std::string SaveDataPath(const char* name) {
#ifdef __ANDROID__
    return std::string("/storage/emulated/0/Black/SaveData/") + name;
#else
    std::error_code ec;
    std::filesystem::path dir = app::ExeDir() / "SaveData";
    std::filesystem::create_directories(dir, ec);
    return (dir / name).string();
#endif
}

// black.log takes none of the LOGI lines, so the weapons' own diagnostics also go to a file beside it
void DiagLog(const char* fmt, ...) {
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    LOGI("%s", line);
    static std::mutex lock;
    std::lock_guard<std::mutex> guard(lock);
    static const std::string diag = SaveDataPath("weapons_diag.log");
    static const char* path = diag.c_str();
    static bool first = true;
    static int lines = 0;
    if (first) {  // every run starts a fresh file; the run before is kept as weapons_diag_prev.log
        first = false;
        std::rename(path, SaveDataPath("weapons_diag_prev.log").c_str());
    }
    if (lines >= 3000) return;  // a runaway probe cannot fill the storage
    lines++;
    if (FILE* f = std::fopen(path, "a")) {
        std::fputs(line, f);
        std::fputc('\n', f);
        std::fclose(f);
    }
}

void LoadSuppressorCodes() {
    static bool done;
    if (done) return;
    done = true;
    g_supp_codes = {"GK1", "AK1", "PST", "MP1", "SNR", "SMG", "ASR", "SM3", "P90", "M16", "BNS"};  // checked in game; BNS (M16A2 + M203) still to check
    std::ifstream f(SaveDataPath("suppressor_codes.txt"));
    std::set<std::string> codes;
    std::string tok;
    while (f >> tok) {
        for (char& c : tok) c = char(std::toupper(uint8_t(c)));
        codes.insert(CodeOf(tok));
    }
    if (!codes.empty()) g_supp_codes = codes;
    std::string all;
    for (const std::string& c : g_supp_codes) all += c + " ";
    DiagLog("weapons: auto suppressor for %s", all.c_str());
}

bool SuppSupportedCode(const std::string& code) {
    LoadSuppressorCodes();
    return g_supp_codes.count(code) != 0;
}

// does `type` of this manager's table take a suppressor?
bool SuppSupportedType(uint32_t manager, int type) {
    uint32_t table = manager ? R32(manager) : 0;
    if (!table || type < 0) return false;
    int count = G<uint8_t>(table + kTableCount);
    uint32_t entries = R32(table + kTableEntries);
    if (!entries || type >= count || count > 64) return false;
    uint32_t e = entries + uint32_t(type) * kEntrySize;
    return SuppSupportedCode(CodeOf(Decode(R32(e) | uint64_t(R32(e + 4)) << 32)));
}

// what the game thread found and the panel shows
std::mutex g_lock;
weapons::View g_view;
std::atomic<int> g_give{-1};
std::atomic<bool> g_fill{false};
std::atomic<bool> g_medkits{false};

void SetStatus(const std::string& text) {
    std::lock_guard<std::mutex> lock(g_lock);
    g_view.status = text;
    DiagLog("weapons: %s", text.c_str());
}

std::string Lower(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}

// a file of the game, by its path under D:
bool GameFileExists(const std::string& path) {
    if (const Disc* disc = MountedDisc()) {
        const Disc::Entry* e = disc->Find(path);
        return e && !e->dir;
    }
    std::string host = ResolvePath(kDiscRoot + path, 0);
    std::error_code ec;
    return !host.empty() && fs::is_regular_file(host, ec);
}

// a file of the game, read whole: from the disc image when it runs from one, else from the game's folder
bool LoadGameFile(const std::string& path, std::vector<uint8_t>& out) { return ReadGameFile(kDiscRoot + path, out); }

int LevelNumber(std::string name) {
    name = Lower(name);
    bool ok = name.size() == 8 && name.compare(0, 6, "level_") == 0 && std::isdigit(uint8_t(name[6])) &&
              std::isdigit(uint8_t(name[7]));
    return ok ? (name[6] - '0') * 10 + (name[7] - '0') : -1;
}

// the level folders the game has, by number
const std::vector<int>& Levels() {
    static const std::vector<int> levels = [] {
        std::vector<int> out;
        if (const Disc* disc = MountedDisc()) {
            if (const Disc::Entry* dir = disc->Find("Levels"))
                for (const Disc::Entry& e : dir->children)
                    if (e.dir && LevelNumber(e.name) >= 0) out.push_back(LevelNumber(e.name));
        } else {
            std::error_code ec;
            for (const auto& e : fs::directory_iterator(ResolvePath(kDiscRoot + "Levels", 0), ec))
                if (e.is_directory(ec) && LevelNumber(e.path().filename().string()) >= 0)
                    out.push_back(LevelNumber(e.path().filename().string()));
        }
        std::sort(out.begin(), out.end());
        return out;
    }();
    return levels;
}

// ---- first person banks: Level_NN\fpguns\ a level lacks is read from another level's -----------------------------

// in place, the same length: the level number of a bank path to one that has the file
void RedirectBank(uint32_t path_va) {
    std::string path = ReadCString(path_va, 260);
    std::string low = Lower(path);
    size_t at = low.find("level_");
    if (at == std::string::npos || low.find("\\fpguns\\", at) != at + 8 || !std::isdigit(uint8_t(low[at + 6])) ||
        !std::isdigit(uint8_t(low[at + 7])))
        return;
    static std::mutex lock;
    static std::map<std::string, int> chosen;  // lowercase path -> the level to read it from, -1 as it is
    std::lock_guard<std::mutex> guard(lock);
    auto it = chosen.find(low);
    if (it == chosen.end()) {
        size_t root = path.find(":\\");
        size_t skip = root == std::string::npos ? 0 : root + 2;  // a D:\ in front
        std::string rel = path.substr(skip);
        int level = -1;
        if (!GameFileExists(rel)) {
            for (int n : Levels()) {
                char digits[3];
                std::snprintf(digits, sizeof(digits), "%02d", n);
                std::string other = rel;
                other.replace(at - skip + 6, 2, digits);
                if (GameFileExists(other)) {
                    level = n;
                    break;
                }
            }
            if (level < 0) LOGW("weapons: no level has %s", path.c_str());
            else LOGI("weapons: %s from Level_%02d", path.c_str(), level);
        }
        it = chosen.emplace(low, level).first;
    }
    if (it->second < 0) return;
    char* s = static_cast<char*>(HostPtr(path_va));
    s[at + 6] = char('0' + it->second / 10);
    s[at + 7] = char('0' + it->second % 10);
}

// ---- world models: another level's Guns.bin for the "_LOD" models this one lacks ----------------------------------

struct GunsFile {
    std::string path;  // Levels\Level_NN\Stg_0001\Guns.bin
    bool silver;       // Guns_s.bin
    std::vector<uint64_t> models;
    uint32_t buffer = 0;     // guest copy, made the first time it is needed
    uint32_t dicts[2] = {};  // its TEXTURE and MODELS dictionaries while registered, this level
};

std::vector<GunsFile>& GunsFiles() {
    static std::vector<GunsFile> files = [] {
        std::vector<GunsFile> out;
        for (int n : Levels()) {
            for (const char* name : {"Guns.bin", "Guns_s.bin"}) {
                char path[64];
                std::snprintf(path, sizeof(path), "Levels\\Level_%02d\\Stg_0001\\%s", n, name);
                std::vector<uint8_t> d;
                if (!GameFileExists(path) || !LoadGameFile(path, d)) continue;
                auto u32 = [&](size_t at) {
                    uint32_t v = 0;
                    if (at + 4 <= d.size()) std::memcpy(&v, &d[at], 4);
                    return v;
                };
                // +4 the MODELS dictionary: +8 its count, +0xC its entries, 16 bytes each from the name key
                uint32_t dict = u32(4);
                uint32_t count = u32(dict + 8), entries = dict + u32(dict + 0xC);
                GunsFile g{path, name[4] == '_', {}};
                for (uint32_t i = 0; i < count && i < 64; i++) {
                    uint64_t key = u32(entries + i * 16) | uint64_t(u32(entries + i * 16 + 4)) << 32;
                    if (key) g.models.push_back(key);
                }
                out.push_back(std::move(g));
            }
        }
        return out;
    }();
    return files;
}

int FreeSlots(uint32_t list) {
    int free = 0;
    for (int i = 0; i < kDictSlots; i++) free += R32(list + i * 4) == 0;
    return free;
}

void Unregister(uint32_t list, uint32_t dict) {
    for (int i = 0; i < kDictSlots; i++)
        if (dict && R32(list + i * 4) == dict) W32(list + i * 4, 0);
}

// the models of the files brought in, all in one dictionary of ours (user 2026-12-29: every gun in onslaught's box; a
// level has 11 places and a file took one each). 0x17FC0 walks a dictionary's entries (+8 how many, +0xC where, 16 bytes
// each: the name's key, the model) in order: a file's are copied into it once the game has set it up, and its own two
// places given back (its textures are bound by then, and sub_001FBCE0 below still looks in dicts[0])
constexpr uint32_t kPoolMost = 96;
uint32_t g_pool = 0;
bool PoolGuns(uint32_t res, GunsFile& g) {
    if (!g_pool) g_pool = mem::AllocContiguous(0x20 + kPoolMost * 16, 0, 0xFFFFFFFF, 0x1000);
    if (!g_pool) return false;
    bool in = false;
    for (int i = 0; i < kDictSlots; i++) in |= R32(res + kModelDicts + i * 4) == g_pool;
    if (!in) {
        // (its place: the one the file's own had)
        std::memset(HostPtr(g_pool), 0, 0x20);
        W32(g_pool + 0xC, g_pool + 0x20);
        for (int i = 0; i < kDictSlots && !in; i++)
            if (R32(res + kModelDicts + i * 4) == g.dicts[1]) W32(res + kModelDicts + i * 4, g_pool), in = true;
        if (!in) return false;
    }
    const uint32_t n = R32(g.dicts[1] + 8), from = R32(g.dicts[1] + 0xC);
    uint32_t have = R32(g_pool + 8);
    for (uint32_t i = 0; i < n && n <= 64 && have < kPoolMost; i++) {
        bool there = false;
        for (uint32_t k = 0; k < have && !there; k++) there = !std::memcmp(HostPtr(g_pool + 0x20 + k * 16), HostPtr(from + i * 16), 8);
        if (!there) std::memcpy(HostPtr(g_pool + 0x20 + have++ * 16), HostPtr(from + i * 16), 16);
    }
    W32(g_pool + 8, have);
    Unregister(res + kTextureDicts, g.dicts[0]);
    Unregister(res + kModelDicts, g.dicts[1]);
    LOGR("weapons: %s's models in ours, %u there; dictionaries free %d %d", g.path.c_str(), have, FreeSlots(res + kTextureDicts), FreeSlots(res + kModelDicts));
    return true;
}

// a level is loading: what this one registered goes, the game may have cleared it already
void ForgetExtraGuns() {
    uint32_t res = R32(kResources);
    if (res && g_pool) Unregister(res + kModelDicts, g_pool);
    for (GunsFile& g : GunsFiles()) {
        if (res) {
            Unregister(res + kTextureDicts, g.dicts[0]);
            Unregister(res + kModelDicts, g.dicts[1]);
        }
        g.dicts[0] = g.dicts[1] = 0;
    }
}

// a level's Guns.bin added to this level's: false when there's no room
bool LoadGuns(X86Context& ctx, GunsFile* pick) {
    const uint32_t res = R32(kResources);
    // (with ours in, a file needs a place only while it's set up)
    bool ours = false;
    for (int i = 0; i < kDictSlots && g_pool; i++) ours |= R32(res + kModelDicts + i * 4) == g_pool;
    const int keep = ours ? 0 : g_slots_kept;
    if (FreeSlots(res + kTextureDicts) <= keep || FreeSlots(res + kModelDicts) <= keep) {
        LOGR("weapons: no room for %s: dictionaries free %d %d", pick->path.c_str(), FreeSlots(res + kTextureDicts), FreeSlots(res + kModelDicts));
        return false;
    }
    std::vector<uint8_t> d;
    if (!LoadGameFile(pick->path, d) || d.size() < 16) return false;
    if (!pick->buffer) pick->buffer = mem::AllocContiguous(uint32_t(d.size()), 0, 0xFFFFFFFF, 0x1000);
    if (!pick->buffer) return false;
    std::memcpy(HostPtr(pick->buffer), d.data(), d.size());  // as on disc again: the game relocates it in place
    // known before the fix up: its models look their textures up while it runs (sub_001FBCE0 below)
    pick->dicts[0] = pick->buffer + R32(pick->buffer);
    pick->dicts[1] = pick->buffer + R32(pick->buffer + 4);
    uint32_t eax = ctx.eax;
    ctx.eax = pick->buffer;
    CallGuest(ctx, kFixGuns, {});
    ctx.eax = eax;
    PoolGuns(res, *pick);
    LOGI("weapons: world models from %s", pick->path.c_str());
    return true;
}
// a world model, from another level's Guns.bin when this level lacks it; false when there is no room
bool EnsureModel(X86Context& ctx, uint64_t key, bool silver) {
    uint32_t res = R32(kResources);
    if (!res) return false;
    if (CallGuest(ctx, kFindModel, {res, uint32_t(key), uint32_t(key >> 32)})) return true;
    GunsFile* pick = nullptr;
    for (GunsFile& g : GunsFiles()) {
        if (g.dicts[1] || std::find(g.models.begin(), g.models.end(), key) == g.models.end()) continue;
        if (!pick || (g.silver == silver && pick->silver != silver)) pick = &g;
    }
    if (!pick) return false;
    return LoadGuns(ctx, pick) && CallGuest(ctx, kFindModel, {res, uint32_t(key), uint32_t(key >> 32)}) != 0;
}
bool EnsureWorldModel(X86Context& ctx, const std::string& weapon_name, bool silver) {
    return EnsureModel(ctx, Encode(weapon_name + "_LOD"), silver);
}

// A dropped weapon becomes a pickup with its world model, a null one crashes: it is loaded now if it can be, else
// the drop makes none, as when the game's pickups are all in use. pm the pickup manager: +0x5844 the pickup table
// (count byte, +8 entries of 0x18: weapon key, model key, weapon type byte at +0x10), +0x5800 its models found
constexpr uint32_t kPickupModels = 0x5800;
constexpr uint32_t kDropEntrySize = 0x18;
bool DropHasModel(X86Context& ctx, uint32_t pm, uint8_t type) {
    uint32_t table = pm ? R32(pm + kPickupTable) : 0;
    if (!table) return true;
    uint32_t entries = R32(table + 8);
    int count = G<uint8_t>(table);
    int found = -1;
    for (int i = 0; i < count && found < 0; i++)
        if (G<uint8_t>(entries + uint32_t(i) * kDropEntrySize + 0x10) == type) found = i;
    if (found < 0) return false;
    uint32_t models = R32(pm + kPickupModels);
    if (models && R32(models + uint32_t(found) * 4)) return true;
    uint32_t e = entries + uint32_t(found) * kDropEntrySize;
    uint64_t key = R32(e + 8) | uint64_t(R32(e + 12)) << 32;
    uint32_t world = R32(kWorld);
    return EnsureModel(ctx, key, world && G<uint8_t>(world + kWorldSilver) != 0);
}

// ---- the player and the level's weapon table ---------------------------------------------------------------------

struct Level {
    uint32_t world, player, inventory, manager, entries;
    int count;
};

bool ReadLevel(Level& l) {
    l.world = R32(kWorld);
    if (!l.world || R32(l.world + kWorldState) != kStatePlaying) return false;
    l.player = l.world + kWorldPlayer;
    l.inventory = l.player + kPlayerInventory;
    if (R32(l.player + kPlayerKind) != kKindPlayer || R32(l.inventory + kInvOwner) != l.player ||
        !R32(l.inventory + kInvSlots))
        return false;
    l.manager = R32(kWeaponManager);
    uint32_t table = l.manager ? R32(l.manager) : 0;
    if (!table || !R32(l.manager + 4)) return false;
    l.count = G<uint8_t>(table + kTableCount);
    l.entries = R32(table + kTableEntries);
    return l.entries && l.count > 0 && l.count <= 64;
}

uint64_t EntryKey(const Level& l, int type) {
    uint32_t e = l.entries + uint32_t(type) * kEntrySize;
    return R32(e) | uint64_t(R32(e + 4)) << 32;
}

uint32_t Slot(const Level& l, int i) { return R32(R32(l.inventory + kInvSlots) + uint32_t(i) * 4); }

void WorldMuzzles(const Level& l);
bool WorldBarrel(uint32_t type, float out[3]);

void Refresh() {
    Level l;
    weapons::View v;
    v.in_level = ReadLevel(l);
    if (v.in_level) {
        WorldMuzzles(l);
        static uint32_t dumped_manager;  // once a level: every type of the table, to see which ones are suppressed
        if (l.manager != dumped_manager) {
            dumped_manager = l.manager;
            for (int t = 0; t < l.count; t++)
                DiagLog("weapons: table %d = %s", t, Decode(EntryKey(l, t)).c_str());
        }
        int slots = std::min<int>(G<uint8_t>(l.inventory + kInvSlotCount), 2);
        for (int t = 0; t < l.count; t++) {
            std::string name = Decode(EntryKey(l, t));
            if (name.empty()) continue;
            bool plain = false, supp = false;
            for (int i = 0; i < slots; i++)
                if (uint32_t w = Slot(l, i))
                    if (G<uint8_t>(w + kWeaponType) == t) (G<uint8_t>(w + kWeaponSuppressed) ? supp : plain) = true;
            bool can = SuppSupportedCode(CodeOf(name));
            v.choices.push_back({Label(name), t, can ? plain : plain || supp});
            if (can) v.choices.push_back({Label(name) + " + Suppressor", t | 0x100, supp});  // 0x100: with the suppressor
        }
        std::sort(v.choices.begin(), v.choices.end(), [](const auto& a, const auto& b) { return a.label < b.label; });
    }
    std::lock_guard<std::mutex> lock(g_lock);
    v.status = g_view.status;
    g_view = std::move(v);
}

// the type's ammunition to at least five clips
void FillType(const Level& l, uint32_t data, bool top_up) {
    if (!data) return;
    uint32_t type = R32(data + kDataAmmoType), clip = G<uint16_t>(data + kDataClip);
    if (type >= kAmmoTypes) return;
    uint16_t& ammo = G<uint16_t>(l.inventory + type * 2);
    uint32_t want = std::min(kAmmoMax, top_up ? kAmmoMax : std::max(clip * 5, 1u));
    if (ammo < want) ammo = uint16_t(want);
}

void FillWeapon(const Level& l, uint32_t weapon, bool top_up) {
    for (uint32_t m = 0; m < 2; m++)
        if (uint32_t mag = R32(weapon + kWeaponMagazine + m * 4)) FillType(l, R32(mag + kMagazineData), top_up);
}

void DoFillMedkits() {
    Level l;
    if (!ReadLevel(l)) return SetStatus("Only during a level");
    uint8_t& n = G<uint8_t>(l.player + kPlayerMedkits);
    if (n >= kMedkitMax) return SetStatus("Medkits already full (" + std::to_string(kMedkitMax) + ")");
    n = uint8_t(kMedkitMax);
    SetStatus("Medkits filled (" + std::to_string(kMedkitMax) + "/" + std::to_string(kMedkitMax) + ")");
}

void DoGive(X86Context& ctx, int code) {
    Level l;
    if (!ReadLevel(l)) return SetStatus("Only during a level");
    int type = code & 0xFF;
    bool suppressed = (code & 0x100) != 0;
    if (code < 0 || type >= l.count) return;
    std::string name = Decode(EntryKey(l, type));
    if (G<uint8_t>(l.inventory + kInvSlotCount) < 2) return SetStatus("The player has a single weapon slot here");
    if (R32(l.inventory + kInvRequest) || R32(l.inventory + kInvHeld) != R32(l.inventory + kInvSwitchTo))
        return SetStatus("Wait for the weapon switch to end");
    int held = G<int8_t>(l.inventory + kInvSlotHeld);
    int other = held == 0 ? 1 : 0;
    uint32_t slots = R32(l.inventory + kInvSlots);
    uint32_t old = R32(slots + uint32_t(other) * 4);
    if (old && old == R32(l.inventory + kInvHeld)) return SetStatus("Wait for the weapon switch to end");
    // the game never keeps two of one gun: the one in hand only changes its suppressor (the sound follows at the next
    // weapon switch), and one in the other slot with the same suppressor state is left alone
    std::string shown = Label(name) + (suppressed ? " + Suppressor" : "");
    if (uint32_t in_hand = R32(l.inventory + kInvHeld); in_hand && G<uint8_t>(in_hand + kWeaponType) == type) {
        if ((G<uint8_t>(in_hand + kWeaponSuppressed) != 0) == suppressed) return SetStatus(shown + " is already in hand");
        G<uint8_t>(in_hand + kWeaponSuppressed) = suppressed ? 1 : 0;
        g_applied[in_hand] = type;
        if (!old) return SetStatus(shown + " set in hand (sound changes after a weapon switch)");
        W32(l.inventory + kInvRequest, 2);  // out and back in: the sound is chosen when a weapon comes out
        g_swap_back = in_hand;
        return SetStatus(shown + " set");
    }
    if (old && G<uint8_t>(old + kWeaponType) == type && (G<uint8_t>(old + kWeaponSuppressed) != 0) == suppressed)
        return SetStatus(shown + " is already in the other slot");
    // the gun made first: a full pool keeps the old one
    uint32_t edi = ctx.edi;
    ctx.edi = l.manager;
    uint32_t weapon = CallGuest(ctx, kCreateWeapon, {l.player, uint32_t(type), 0});
    ctx.edi = edi;
    if (!weapon) return SetStatus("The game has no room for another weapon");
    if (old) {
        uint32_t edx = ctx.edx;
        ctx.edi = l.manager;
        ctx.edx = old;
        CallGuest(ctx, kFreeWeapon, {});
        ctx.edi = edi;
        ctx.edx = edx;
    }
    W32(slots + uint32_t(other) * 4, weapon);
    G<uint8_t>(weapon + kWeaponSuppressed) = suppressed ? 1 : 0;  // before it comes out: the sound is chosen then
    g_applied[weapon] = type;
    FillWeapon(l, weapon, false);
    W32(l.inventory + kInvRequest, 2);  // out it comes, as the d-pad brings it
    bool model = EnsureWorldModel(ctx, name, G<uint8_t>(l.world + kWorldSilver) != 0);
    SetStatus(Label(name) + (suppressed ? " + Suppressor" : "") + (model ? " given" : " given (dropped, it will vanish)"));
    Refresh();
}

void DoFill() {
    Level l;
    if (!ReadLevel(l)) return SetStatus("Only during a level");
    for (int i = 0; i < 2; i++)
        if (uint32_t w = Slot(l, i)) FillWeapon(l, w, true);
        SetStatus("Ammunition full");
}

}  // namespace

namespace {

// ---- temporary: finds where the game keeps "suppressor on" ----------------------------------------------------
// Logs the words of the held weapon, its data, its magazine and the inventory that settle on a new value and stay
// there. A word that keeps changing (positions, animation clocks) is muted after a few changes: a flag is not one.
// Lines carry the seconds since the level began and a "mark" every five seconds, to tell what was done when.
struct Probe {
    uint32_t cur, stable;
    int changes;
    std::chrono::steady_clock::time_point since;
};

double Seconds() {
    static const auto start = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

// the M16+M203's "fired" byte to clear once its shot's sound is under way (game thread): the gun, when
uint32_t g_m203_clear_w = 0;
double g_m203_clear_at = 0;
// and the game's own fire animation after the M203's shot (busy 0xC, FP_bns_S_126, 2.8 s: user 2026-12-06, the gun
// played it after each grenade) ended when (its sound and the launch are out by then)
double g_m203_busy_at = 0;

struct Region {
    std::vector<Probe> words;
    void Scan(const char* name, uint32_t at, uint32_t size) {
        auto now = std::chrono::steady_clock::now();
        if (words.empty()) {
            words.resize(size / 4);
            for (uint32_t i = 0; i < words.size(); i++) words[i] = {R32(at + i * 4), R32(at + i * 4), 0, now};
            return;
        }
        for (uint32_t i = 0; i < words.size(); i++) {
            Probe& p = words[i];
            uint32_t v = R32(at + i * 4);
            if (v != p.cur) {
                p.cur = v;
                p.since = now;
                p.changes++;
            } else if (p.cur != p.stable && now - p.since > std::chrono::milliseconds(1200)) {
                if (p.changes <= 6)
                    DiagLog("t=%.1f probe %s+0x%X: %08X -> %08X", Seconds(), name, unsigned(i * 4), unsigned(p.stable),
                            unsigned(p.cur));
                p.stable = p.cur;
            }
        }
    }
};

void SuppressorProbe() {
    static uint32_t last_weapon, last_data;
    static int last_type = -1, last_mark = -1;
    static Region object, data, magazine, inventory;
    Level l;
    if (!ReadLevel(l)) {
        last_weapon = 0;
        return;
    }
    uint32_t w = R32(l.inventory + kInvHeld);
    if (!w) return;
    int mark = int(Seconds() / 5);
    if (mark != last_mark) {
        last_mark = mark;
        DiagLog("t=%.1f mark %d", Seconds(), mark * 5);
    }
    int type = G<uint8_t>(w + kWeaponType);
    if (w != last_weapon || type != last_type) {
        last_weapon = w;
        last_type = type;
        object.words.clear();
        data.words.clear();
        magazine.words.clear();
        inventory.words.clear();
        std::string name = type < l.count ? Label(Decode(EntryKey(l, type))) : "?";
        DiagLog("t=%.1f probe: weapon %08X type %d %s", Seconds(), unsigned(w), type, name.c_str());
    }
    uint32_t d = R32(w + kWeaponData);
    if (d != last_data) {
        last_data = d;
        data.words.clear();
        DiagLog("t=%.1f probe: data pointer %08X", Seconds(), unsigned(d));
    }
    object.Scan("weapon", w, 0x110);
    if (d) data.Scan("data", d, 0x100);
    if (uint32_t mag = R32(w + kWeaponMagazine)) magazine.Scan("magazine", mag, 0x80);
    inventory.Scan("inventory", l.inventory, 0x100);
}

// ---- temporary: what a pickup changes ------------------------------------------------------------------------------
// The game's pickup message (sub_0012B510: ecx the kind, 4 the suppressors, al the type) marks the moment. The words of
// the world, the player, the weapon pool, the weapon table and the pickup manager that held still for two seconds before
// it and differ a second after are logged, so no timing is needed. A medkit is told by the kind and type it shows.
struct Watch {
    std::vector<uint32_t> addr, now, before;
    std::deque<std::vector<uint32_t>> hist;  // the last ticks, the oldest is the state before the pickup
    std::vector<double> changed;             // seconds of each word's last change
    std::vector<char> quiet;
    double event = -1;
    uint32_t kind = 0, type = 0;
};
Watch g_watch;

// the pickup manager: the global itself or a pointer to it
uint32_t PickupManager() {
    uint32_t v = R32(kPickupManager);
    return v >= 0x10000000 ? v : kPickupManager;
}

// the heap objects the game's globals point to: (object, the global holding the pointer). A suppressor owned may live in
// one of them, away from everything watched so far
std::vector<std::pair<uint32_t, uint32_t>> g_static_ptrs;
constexpr uint32_t kPtrBytes = 0x800;
constexpr uint32_t kDataBytes = 0x200;
// per weapon type data blocks (pointed to by the table entries and the weapons): "suppressor owned" may live there
std::vector<std::pair<uint32_t, std::string>> g_data_ptrs;

bool DataName(uint32_t a, char* s, size_t n) {
    for (const auto& p : g_data_ptrs)
        if (a >= p.first && a < p.first + kDataBytes) {
            std::snprintf(s, n, "%s%08X+0x%X", p.second.c_str(), unsigned(p.first), unsigned(a - p.first));
            return true;
        }
    return false;
}

bool StaticPtrName(uint32_t a, char* s, size_t n) {
    for (const auto& p : g_static_ptrs)
        if (a >= p.first && a < p.first + kPtrBytes) {
            std::snprintf(s, n, "via global %08X -> %08X+0x%X", unsigned(p.second), unsigned(p.first), unsigned(a - p.first));
            return true;
        }
    return false;
}

void WatchGather(const Level& l, std::vector<uint32_t>& addr) {
    addr.clear();
    auto range = [&](uint32_t at, uint32_t bytes) {
        for (uint32_t i = 0; at && i < bytes / 4; i++) addr.push_back(at + i * 4);
    };
    range(l.world, 0x6000);
    range(l.player, 0x1000);
    range(R32(l.manager + 4), 8 * 0x110);
    range(l.manager, 0x100);
    range(R32(l.manager), 0x40);
    range(l.entries, uint32_t(l.count) * kEntrySize);
    range(PickupManager(), 0x800);
    range(kStaticAt, kStaticBytes);
    g_static_ptrs.clear();
    for (uint32_t a = kStaticAt; a < kStaticAt + kStaticBytes; a += 4) {
        uint32_t v = R32(a);
        if (v >= 0x81000000 && v < 0x83F00000 && !(v & 3) && g_static_ptrs.size() < 160) {
            g_static_ptrs.push_back({v, a});
            range(v, kPtrBytes);
        }
    }
    g_data_ptrs.clear();
    auto is_ptr = [](uint32_t v) { return v >= 0x81000000 && v < 0x83F00000 && !(v & 3); };
    auto add_block = [&](uint32_t v, const char* fmt, int a, unsigned b) {
        if (!is_ptr(v) || g_data_ptrs.size() >= 150) return;
        char tag[64];
        std::snprintf(tag, sizeof(tag), fmt, a, b);
        g_data_ptrs.push_back({v, tag});
        range(v, kDataBytes);
    };
    for (int t = 0; t < l.count; t++)  // +0 the name key (8 bytes), then the type's data
        for (uint32_t o = 8; o < kEntrySize; o += 4)
            add_block(R32(l.entries + uint32_t(t) * kEntrySize + o), "table[%d]+0x%X -> ", t, unsigned(o));
    uint32_t pool_base = R32(l.manager + 4);
    for (int i = 0; pool_base && i < 8; i++)
        for (uint32_t o : {0xE8u, 0xECu})
            add_block(R32(pool_base + uint32_t(i) * 0x110 + o), "weapon[%d]+0x%X -> ", i, unsigned(o));
    std::sort(addr.begin(), addr.end());
    addr.erase(std::unique(addr.begin(), addr.end()), addr.end());
}

std::string WatchName(const Level& l, uint32_t a) {
    char s[64];
    auto in = [&](uint32_t at, uint32_t bytes) { return at && a >= at && a < at + bytes; };
    uint32_t pool = R32(l.manager + 4), pm = PickupManager();
    if (in(pool, 8 * 0x110)) std::snprintf(s, sizeof(s), "weapon[%u]+0x%X", (a - pool) / 0x110, (a - pool) % 0x110);
    else if (in(l.inventory, 0x200)) std::snprintf(s, sizeof(s), "inventory+0x%X", a - l.inventory);
    else if (in(l.entries, uint32_t(l.count) * kEntrySize))
        std::snprintf(s, sizeof(s), "table[%u]+0x%X", (a - l.entries) / kEntrySize, (a - l.entries) % kEntrySize);
    else if (in(l.manager, 0x100)) std::snprintf(s, sizeof(s), "manager+0x%X", a - l.manager);
    else if (in(pm + kPickupTable, kPickupMax * kPickupSize))
        std::snprintf(s, sizeof(s), "pickup[%u]+0x%X", (a - pm - kPickupTable) / kPickupSize, (a - pm - kPickupTable) % kPickupSize);
    else if (in(pm, 0x800)) std::snprintf(s, sizeof(s), "pickups+0x%X", a - pm);
    else if (in(l.player, 0x1000)) std::snprintf(s, sizeof(s), "player+0x%X", a - l.player);
    else if (a >= kStaticAt && a < kStaticAt + kStaticBytes) std::snprintf(s, sizeof(s), "global %08X", a);
    else if (a >= l.world && a < l.world + 0x6000) std::snprintf(s, sizeof(s), "world+0x%X", a - l.world);
    else if (DataName(a, s, sizeof(s))) {}
    else if (!StaticPtrName(a, s, sizeof(s))) std::snprintf(s, sizeof(s), "word %08X", a);
    return s;
}

// once a level: the pickups the game placed (kind, type, state and the first words, where the position is)
void PickupDump() {
    uint32_t pm = PickupManager();
    DiagLog("pickups: manager %08X, table %08X: %08X %08X %08X %08X", unsigned(pm), unsigned(pm + kPickupTable),
            unsigned(R32(pm + kPickupTable)), unsigned(R32(pm + kPickupTable + 4)), unsigned(R32(pm + kPickupTable + 8)),
            unsigned(R32(pm + kPickupTable + 12)));
    int shown = 0;
    for (int i = 0; i < kPickupMax && shown < 100; i++) {
        uint32_t o = pm + kPickupTable + uint32_t(i) * kPickupSize;
        uint32_t kind = R32(o + 0x140);
        if (kind < 1 || kind > 4) continue;
        char line[256];
        size_t len = size_t(std::snprintf(line, sizeof(line), "pickup[%d] kind %u type %u collected %u:", i, unsigned(kind),
                                          unsigned(G<uint8_t>(o + 0x148)), unsigned(R32(o + 0x154))));
        for (uint32_t w = 0; w < 12; w++)
            len += size_t(std::snprintf(line + len, sizeof(line) - len, " %08X", unsigned(R32(o + w * 4))));
        DiagLog("%s", line);
        shown++;
    }
    DiagLog("pickups: %d listed", shown);
}

// the weapon in hand: all its words, once it is idle after it came out and again when its suppressor flag changes, to
// compare a weapon the game made (a pickup) with one the panel gave
void WeaponDump(const Level& l) {
    static uint32_t last_w = 0, last_flag = 0xFFFFFFFF;
    static double since = 0;
    static bool dumped = false;
    uint32_t w = R32(l.inventory + kInvHeld);
    if (!w) {
        last_w = 0;
        return;
    }
    double t = Seconds();
    if (w != last_w) {
        last_w = w;
        since = t;
        dumped = false;
        last_flag = 0xFFFFFFFF;
    }
    uint32_t flag = G<uint8_t>(w + kWeaponSuppressed);
    bool idle = !R32(w + kWeaponAnim) && R32(l.inventory + kInvBusy) != 0x13;  // +0xB4 is 6 for a rifle at rest
    if (!idle || t - since < 2.5) return;
    if (dumped && flag == last_flag) return;
    dumped = true;
    last_flag = flag;
    int type = G<uint8_t>(w + kWeaponType);
    std::string name = type < l.count ? Label(Decode(EntryKey(l, type))) : "?";
    DiagLog("t=%.1f WEAPON %08X type %d %s flag %u:", t, unsigned(w), type, name.c_str(), unsigned(flag));
    for (uint32_t o = 0; o < 0x110; o += 32)
        DiagLog("  +%03X: %08X %08X %08X %08X %08X %08X %08X %08X", unsigned(o), unsigned(R32(w + o)), unsigned(R32(w + o + 4)),
                unsigned(R32(w + o + 8)), unsigned(R32(w + o + 12)), unsigned(R32(w + o + 16)), unsigned(R32(w + o + 20)),
                unsigned(R32(w + o + 24)), unsigned(R32(w + o + 28)));
}

void PickupWatch() {
    static bool dumped = false;
    static uint32_t last_med = 0xFFFFFFFF, last_cnt = 0xFFFFFFFF;
    Watch& w = g_watch;
    Level l;
    if (!ReadLevel(l)) {
        w = Watch();
        dumped = false;
        last_med = last_cnt = 0xFFFFFFFF;
        return;
    }
    WeaponDump(l);
    if (uint32_t med = R32(l.inventory + 4); med != last_med) {  // medkit candidate: logged on every change (use too)
        if (last_med != 0xFFFFFFFF) DiagLog("t=%.1f MEDKIT? inventory+4: %08X -> %08X", Seconds(), unsigned(last_med), unsigned(med));
        last_med = med;
    }
    if (uint32_t cnt = R32(l.player + 0x8E0); cnt != last_cnt) {  // medkit count candidate: byte +0x8E1
        if (last_cnt != 0xFFFFFFFF) DiagLog("t=%.1f MEDKIT? player+0x8E0: %08X -> %08X", Seconds(), unsigned(last_cnt), unsigned(cnt));
        last_cnt = cnt;
    }
    if (!dumped) {
        dumped = true;
        PickupDump();
    }
    double t = Seconds();
    static std::vector<uint32_t> last_key;  // the pointers the watched words come from; rebuilt only when they move
    std::vector<uint32_t> key = {l.world, l.player, R32(l.manager + 4), l.manager, R32(l.manager), l.entries,
                                 uint32_t(l.count), PickupManager()};
    if (key != last_key || w.addr.empty()) {
        last_key = key;
        w = Watch();
        WatchGather(l, w.addr);
        w.now.resize(w.addr.size());
        for (size_t i = 0; i < w.addr.size(); i++) w.now[i] = R32(w.addr[i]);
        w.changed.assign(w.addr.size(), -100.0);
        w.quiet.assign(w.addr.size(), 0);
        return;
    }
    const std::vector<uint32_t>& addr = w.addr;
    std::vector<uint32_t> now(addr.size());
    for (size_t i = 0; i < addr.size(); i++) now[i] = R32(addr[i]);
    for (size_t i = 0; i < addr.size(); i++)
        if (now[i] != w.now[i]) w.changed[i] = t;
    w.now = now;
    w.hist.push_back(now);
    if (w.hist.size() > 8) w.hist.pop_front();
    if (w.event >= 0 && t - w.event > 1.0) {
        int shown = 0;
        for (int pass = 0; pass < 2; pass++)  // small numbers (flags, counts, bits) first, then the rest
            for (size_t i = 0; i < addr.size() && shown < 250; i++) {
                if (!w.quiet[i] || now[i] == w.before[i] || t - w.changed[i] < 0.4) continue;
                bool small = w.before[i] < 0x10000 && now[i] < 0x10000;
                if (small != (pass == 0)) continue;
                DiagLog("t=%.1f PICKUP kind %u type %u %s%s: %08X -> %08X", t, unsigned(w.kind), unsigned(w.type),
                        small ? "[small] " : "", WatchName(l, addr[i]).c_str(), unsigned(w.before[i]), unsigned(now[i]));
                shown++;
            }
        DiagLog("t=%.1f PICKUP end, %d words", t, shown);
        std::vector<uint32_t> objs;  // heap objects the changed words now point to: items may be list nodes, not flags
        for (size_t i = 0; i < addr.size() && objs.size() < 10; i++) {
            uint32_t v = now[i];
            if (!w.quiet[i] || v == w.before[i] || v < 0x81000000 || v >= 0x84000000) continue;
            if (std::find(objs.begin(), objs.end(), v) == objs.end()) objs.push_back(v);
        }
        for (uint32_t o : objs)
            DiagLog("t=%.1f PICKUP obj %08X: %08X %08X %08X %08X %08X %08X %08X %08X %08X %08X", t, unsigned(o), unsigned(R32(o)),
                    unsigned(R32(o + 4)), unsigned(R32(o + 8)), unsigned(R32(o + 12)), unsigned(R32(o + 16)),
                    unsigned(R32(o + 20)), unsigned(R32(o + 24)), unsigned(R32(o + 28)), unsigned(R32(o + 32)),
                    unsigned(R32(o + 36)));
        w.event = -1;
    }
}

void PickupEvent(uint32_t category, uint32_t type, uint32_t ret) {
    Level l;
    if (!kTrack || category > 4 || !ReadLevel(l)) return;  // kind 0 too: the medkit may be it
    if (category == 0 && ret != 0x001BEDF8) return;  // kind 0 from another caller comes by the hundred (healing)
    DiagLog("t=%.1f pickup message: kind %u, type %u, caller %08X", Seconds(), category, type, unsigned(ret));
    Watch& w = g_watch;
    if (w.event >= 0 || w.addr.empty() || w.hist.empty()) return;
    w.event = Seconds();
    w.kind = category;
    w.type = type;
    w.before = w.hist.front();
    for (size_t i = 0; i < w.addr.size(); i++) w.quiet[i] = w.event - w.changed[i] > 2.0;
}

// the weapon in hand, once it is idle: its suppressor goes on, if its type is on the list and it is not on already
void AutoSuppressor(const Level& l) {
    if (!g_auto_suppressor) return;
    LoadSuppressorCodes();
    uint32_t w = R32(l.inventory + kInvHeld);
    if (!w || R32(l.inventory + kInvRequest) || w != R32(l.inventory + kInvSwitchTo)) return;  // a switch is on
    if (R32(w + kWeaponAnim) || R32(l.inventory + kInvBusy)) return;                            // an animation runs
    int type = G<uint8_t>(w + kWeaponType);
    auto it = g_applied.find(w);
    if (it != g_applied.end() && it->second == type) return;
    g_applied[w] = type;
    if (type >= l.count) return;
    std::string code = CodeOf(Decode(EntryKey(l, type)));
    if (!g_supp_codes.count(code) || G<uint8_t>(w + kWeaponSuppressed)) return;
    G<uint8_t>(w + kWeaponSuppressed) = 1;
    DiagLog("weapons: suppressor on for %s (weapon %08X)", code.c_str(), unsigned(w));
}

// the weapon whose suppressor was changed in hand went out; once the other one is in hand it is brought back
void SwapBack(const Level& l) {
    if (!g_swap_back) return;
    uint32_t held = R32(l.inventory + kInvHeld);
    if (R32(l.inventory + kInvRequest) || held != R32(l.inventory + kInvSwitchTo)) return;  // still switching
    if (held != g_swap_back && (Slot(l, 0) == g_swap_back || Slot(l, 1) == g_swap_back))
        W32(l.inventory + kInvRequest, 2);
    g_swap_back = 0;
}

// logs the level loader's step whenever it changes: shows that the tick runs and why a level is not read
void Heartbeat() {
    static uint32_t last_state = 0xFFFFFFFF;
    static int last_ok = -1;
    uint32_t world = R32(kWorld);
    uint32_t state = world ? R32(world + kWorldState) : 0xFFFFFFFE;
    Level l;
    int ok = ReadLevel(l) ? 1 : 0;
    if (state == last_state && ok == last_ok) return;
    last_state = state;
    last_ok = ok;
    DiagLog("weapons: tick world=%08X state=%X level=%d", unsigned(world), unsigned(state), ok);
    if (world && !ok && state == kStatePlaying) {
        uint32_t player = world + kWorldPlayer, inv = player + kPlayerInventory;
        DiagLog("weapons: kind=%u owner=%08X (player %08X) slots=%08X manager=%08X", unsigned(R32(player + kPlayerKind)),
             unsigned(R32(inv + kInvOwner)), unsigned(player), unsigned(R32(inv + kInvSlots)),
             unsigned(R32(kWeaponManager)));
    }
}

}  // namespace

namespace weapons {

View Current() {
    std::lock_guard<std::mutex> lock(g_lock);
    return g_view;
}

void Give(int type) { g_give = type; }

void FillAmmo() { g_fill = true; }
std::atomic<int> g_add_mags{0};
void AddMagazines(int n) { g_add_mags += n; }
std::string HeldCode();
uint32_t HeldWeapon();
// the gun in the hand: its number in the level's table (-1 none), and its magazine's size
int HeldType(int& size) {
    Level l;
    const std::string code = HeldCode();
    const uint32_t gun = HeldWeapon(), ammo = gun ? R32(gun + 0xF4) : 0, kind = ammo ? R32(ammo + 0x08) : 0;
    if (code.empty() || !kind || !ReadLevel(l)) return -1;
    size = int(std::min(R32(kind + 0x60), 200u));
    for (int t = 0; t < l.count; t++)
        if (CodeOf(Decode(EntryKey(l, t))) == code) return t;
    return -1;
}
void FillMedkits() { g_medkits = true; }

void SetAutoSuppressor(bool on) { g_auto_suppressor = on; }  // add its declaration to game/weapons.h

// the weapon object in the player's hand (its state machine's controller), 0 when none; game thread (vr_reload.cpp)
uint32_t HeldWeapon() {
    Level l;
    return ReadLevel(l) ? R32(l.inventory + kInvHeld) : 0;
}

// a first person gun's sounds file (Levels\Level_NN\fpguns\bg1_<code>.wdd, the same in every level that has it),
// read whole from the first level with it; false if none
// any file from the disc, its path from the root ("sound\\pcm\\GrdPin.dav": the grenade's throw, vr_grenade.cpp)
bool DiscFile(const std::string& path, std::vector<uint8_t>& out) { return LoadGameFile(path, out); }

bool GunWaves(const std::string& code, std::vector<uint8_t>& out) {
    for (int n : Levels()) {
        char path[64];
        std::snprintf(path, sizeof(path), "Levels\\Level_%02d\\fpguns\\bg1_%s.wdd", n, Lower(code).c_str());
        if (GameFileExists(path)) return LoadGameFile(path, out);
    }
    return false;
}

// the gun's first-person .db (its skeleton, mesh, animations and its sounds' dictionary), from the disc
bool GunDb(const std::string& code, std::vector<uint8_t>& out) {
    for (int n : Levels()) {
        char path[64];
        std::snprintf(path, sizeof(path), "Levels\\Level_%02d\\fpguns\\bg1_%s.db", n, Lower(code).c_str());
        if (GameFileExists(path)) return LoadGameFile(path, out);
    }
    return false;
}

// the table code of the weapon in the player's hand ("AK1", "PST"...), empty when none; game thread (vr_gun.cpp)
// the player inventory's busy word (vr_attachprobe.cpp), ~0 out of a level
uint32_t InvBusy() {
    Level l;
    return ReadLevel(l) ? R32(l.inventory + kInvBusy) : ~0u;
}

// the silencer by hand (vr_silencer.cpp), game thread: -1 the held gun takes none, else whether it's on
uint8_t WeaponType(uint32_t weapon) { return weapon ? G<uint8_t>(weapon + kWeaponType) : 0; }
int SuppressorHeld(uint32_t& weapon) {
    Level l;
    weapon = ReadLevel(l) ? R32(l.inventory + kInvHeld) : 0;
    if (!weapon || R32(l.inventory + kInvRequest) || weapon != R32(l.inventory + kInvSwitchTo)) return -1;  // switching
    LoadSuppressorCodes();
    if (!SuppSupportedType(l.manager, G<uint8_t>(weapon + kWeaponType))) return -1;
    return G<uint8_t>(weapon + kWeaponSuppressed) ? 1 : 0;
}

// the game's pickup message (0x12B510: ecx the kind, al the type, dl 0, the hud's message list pushed, as 0x1BEDE5
// calls it when a pickup is taken): its sound and its line. 4 the suppressors. Any thread: done at the next tick
std::atomic<int> g_pickup_message{-1};
void PickupMessage(int kind) { g_pickup_message = kind; }

// the game's attach on the gun in hand called off (a suppressor pickup goes to the inventory, vr_silencer.cpp): its
// animation request or run (0x17, 0x19) back to idle and the flag off; false if none. Game thread
// the held gun's first person animation (+0xD8: 0x17 the attach asked for, 0x19 it running), 0 none. Game thread
uint32_t HeldAnim() {
    Level l;
    uint32_t w = ReadLevel(l) ? R32(l.inventory + kInvHeld) : 0;
    return w ? R32(w + kWeaponAnim) : 0;
}

bool CancelSuppressorAttach() {
    Level l;
    uint32_t w = ReadLevel(l) ? R32(l.inventory + kInvHeld) : 0;
    if (!w) return false;
    uint32_t anim = R32(w + kWeaponAnim);
    bool running = anim == 0x17 || anim == 0x19;
    if (running) W32(w + kWeaponAnim, 0);
    bool on = G<uint8_t>(w + kWeaponSuppressed) != 0;
    if (on) G<uint8_t>(w + kWeaponSuppressed) = 0;
    return running || on;
}

// the game's own attach (or detach) on the gun in hand: its state switch (0x1EF08D) takes +0xD8 = 0x17 to start
// the attach (busy 0x13, the suppressor flag on half a second in, the sound with it), 0x18 the detach; false while
// another animation runs. Game thread
// (user 2026-12-31: its first part alone, over within 2 s; it ran 3.0. hooks.cpp SkipInspection asks each frame, and then
// runs the clip to its end: the game's own way out of it. The flag, the detach's comes at 2.3 s, is set here; a sound goes on)
constexpr double kSuppCut = 1.75;
static double g_supp_cut = 0;
static bool g_supp_to = false;
static uint32_t g_supp_gun = 0;
bool SuppressorAnimCut() {
    if (!g_supp_cut || Seconds() < g_supp_cut) return false;
    Level l;
    const uint32_t w = ReadLevel(l) ? R32(l.inventory + kInvHeld) : 0, anim = w ? R32(w + kWeaponAnim) : 0;
    if (w != g_supp_gun || (anim != 0x19 && anim != 0x1A)) return g_supp_cut = 0, false;
    if (bool(G<uint8_t>(w + kWeaponSuppressed)) != g_supp_to) G<uint8_t>(w + kWeaponSuppressed) = g_supp_to;
    return true;
}
bool RequestSuppressorAnim(bool attach) {
    Level l;
    uint32_t w = ReadLevel(l) ? R32(l.inventory + kInvHeld) : 0;
    if (!w || R32(w + kWeaponAnim) || R32(l.inventory + kInvBusy)) return false;
    W32(w + kWeaponAnim, attach ? 0x17 : 0x18);
    g_supp_cut = Seconds() + kSuppCut, g_supp_to = attach, g_supp_gun = w;
    return true;
}

// on or off on the gun in hand (its sound follows at the next weapon switch, as the panel's)
void SetSuppressorHeld(bool on) {
    Level l;
    uint32_t w = ReadLevel(l) ? R32(l.inventory + kInvHeld) : 0;
    if (w) G<uint8_t>(w + kWeaponSuppressed) = on ? 1 : 0;
}

// this level's play: seconds since its weapon manager was first seen (each load makes a new one; a pause keeps it),
// -1 before any; game thread
uint32_t g_level_manager = 0;
double g_level_since = 0;
double LevelSeconds() { return g_level_manager ? Seconds() - g_level_since : -1; }
// the level in play (world +0x5AEC: Levels\Level_%02u), and mission m's (0..7: the table at 0x288648, difficulty.cpp)
int LevelId() {
    uint32_t w = R32(kWorld);
    return w ? G<int8_t>(w + 0x5AEC) : -1;
}
int MissionLevel(int m) { return G<int8_t>(0x288648 + uint32_t(m)); }

// (for coop_shots.cpp)
bool WorldMuzzle(uint32_t type, float out[3]) { return WorldBarrel(type, out); }
// a weapon type's code (a hit's: whose gun it came from)
std::string TypeCode(uint32_t type) {
    Level l;
    return ReadLevel(l) && type < uint32_t(l.count) ? CodeOf(Decode(EntryKey(l, int(type)))) : std::string();
}
std::string HeldCode() {
    Level l;
    if (!ReadLevel(l)) return {};
    uint32_t held = R32(l.inventory + kInvHeld);
    if (!held) return {};
    int type = G<uint8_t>(held + kWeaponType);
    return type < l.count ? CodeOf(Decode(EntryKey(l, type))) : std::string();
}

}  // namespace weapons

// dev testing in the headset without the controllers: dev_give in the app's folder holds weapon codes ("AK1", or
// several: each for 10 s, then the next), given once a level has run a few seconds, retried till it's in hand.
// With dev_ragdoll_test the next comes when ragdoll.cpp asks (a kill seen with this one), not by time
std::atomic<bool> g_give_next{false};
void DevGiveNext() { g_give_next.store(true); }
std::atomic<bool> g_give_done{false};
bool DevGiveDone() { return g_give_done.load(); }  // the list's last given (or given up on)
void DevGive(X86Context& ctx) {
    static const bool by_kill = std::filesystem::exists(app::ExeDir() / "dev_ragdoll_test");
    static std::vector<std::string> list = [] {
        std::ifstream f(app::ExeDir() / "dev_give");
        std::vector<std::string> v;
        for (std::string c; f >> c;) v.push_back(c);
        // dev_give_<CODE> (the name: the app can't read the files adb's shell writes in its folder)
        std::error_code ec;
        if (v.empty())
            for (const auto& e : std::filesystem::directory_iterator(app::ExeDir(), ec)) {
                const std::string n = e.path().filename().string();
                if (n.rfind("dev_give_", 0) == 0 && n.size() > 9) v.push_back(n.substr(9));
            }
        // (the ragdoll test: the pistol, mission 1's own, first: once another is given it sits in the other slot,
        // which a give leaves alone)
        if (std::filesystem::exists(app::ExeDir() / "dev_ragdoll_test"))
            std::stable_partition(v.begin(), v.end(), [](const std::string& c) { return c == "PST"; });
        return v;
    }();
    static double since = 0, last = 0, got = 0;
    static int tries = 0;
    static size_t at = 0;
    Level l;
    static bool told_list = false, told_level = false;
    if (!list.empty() && !told_list) told_list = true, LOGR("weapons: dev_give list of %zu", list.size());
    if (by_kill && tries >= 10) {
        // (the ragdoll test: a gun that won't come is skipped, not the end of the list)
        if (at + 1 < list.size()) LOGR("weapons: dev_give %s skipped", list[at].c_str()), at++, tries = 0;
        else g_give_done.store(true);
    }
    if (list.empty() || tries >= 10 || !ReadLevel(l)) {
        if (!list.empty() && tries < 10 && !told_level) told_level = true, LOGR("weapons: dev_give waits for a level");
        since = 0;
        return;
    }
    double now = Seconds();
    if (!since) since = now;
    if (now - since < 4 || now - last < 2) return;
    // "MP1+S": that gun with its suppressor on (a silencer's dump and tests)
    std::string want = list[at];
    bool supp = want.size() > 2 && want.compare(want.size() - 2, 2, "+S") == 0;
    if (supp) want.resize(want.size() - 2);
    uint32_t held = R32(l.inventory + kInvHeld);
    if (weapons::HeldCode() == want && (!supp || (held && G<uint8_t>(held + kWeaponSuppressed)))) {
        if (!got) got = now;
        // (20 s each while the game's reloads are recorded, dev_dumpreload: three of its reload taps a gun)
        static const double hold = std::filesystem::exists(app::ExeDir() / "dev_dumpreload") ? 20 : 10;
        if (by_kill ? at + 1 < list.size() && g_give_next.exchange(false) : now - got > hold && at + 1 < list.size())
            at++, got = 0, tries = 0;
        else if (at + 1 >= list.size() && (!by_kill || g_give_next.exchange(false)))
            tries = 10, g_give_done.store(true);  // the last one given: done (a test may change it after)
        return;
    }
    last = now;
    tries++;
    for (int t = 0; t < l.count; t++)
        if (CodeOf(Decode(EntryKey(l, t))) == want) {
            LOGR("weapons: dev_give %s%s (try %d)", want.c_str(), supp ? " with its suppressor" : "", tries);
            DoGive(ctx, t | (supp ? 0x100 : 0));
            return;
        }
    LOGR("weapons: dev_give %s: not in this level's table", want.c_str());
    if (at + 1 < list.size()) at++, tries = 0;
    else tries = 10;
}

std::atomic<int64_t> g_drop_ms{0};  // (dev_dumpworld)
// the shooting range's rack (range.cpp): the game's own drop (as DevDropPickup below) at a place of ours, then held there
namespace weapons {
std::vector<std::string> RackCodes() {
    std::vector<std::string> out;
    Level l;
    if (ReadLevel(l))
        for (int t = 0; t < l.count; t++) out.push_back(CodeOf(Decode(EntryKey(l, t))));
    return out;
}
// the player's guns, in hand and away
std::vector<std::string> CarriedCodes() {
    std::vector<std::string> out;
    Level l;
    if (!ReadLevel(l)) return out;
    for (int i = 0; i < std::min<int>(G<uint8_t>(l.inventory + kInvSlotCount), 4); i++)
        if (const uint32_t w = Slot(l, i)) out.push_back(CodeOf(Decode(EntryKey(l, G<uint8_t>(w + kWeaponType)))));
    return out;
}
// onslaught's start: the gun in hand stays, the other slots' are freed, and the spares are so many magazines of its own
// (nothing of any other kind). false: a switch is under way, or no gun yet
bool OnlyHeld(X86Context& ctx, int magazines) {
    Level l;
    if (!ReadLevel(l)) return false;
    const uint32_t held = R32(l.inventory + kInvHeld);
    if (!held || R32(l.inventory + kInvRequest) || held != R32(l.inventory + kInvSwitchTo)) return false;
    std::string gone;
    for (int i = 0; i < std::min<int>(G<uint8_t>(l.inventory + kInvSlotCount), 4); i++) {
        const uint32_t w = Slot(l, i);
        if (!w || w == held) continue;
        gone += " " + CodeOf(Decode(EntryKey(l, G<uint8_t>(w + kWeaponType))));
        W32(R32(l.inventory + kInvSlots) + uint32_t(i) * 4, 0);
        const uint32_t edi = ctx.edi, edx = ctx.edx;
        ctx.edi = l.manager, ctx.edx = w;
        CallGuest(ctx, kFreeWeapon, {});
        ctx.edi = edi, ctx.edx = edx;
        g_applied.erase(w);
    }
    for (int t = 0; t < kAmmoTypes; t++) G<uint16_t>(l.inventory + uint32_t(t) * 2) = 0;
    const uint32_t mag = R32(held + kWeaponMagazine), data = mag ? R32(mag + kMagazineData) : 0;
    const uint32_t type = data ? R32(data + kDataAmmoType) : kAmmoTypes, clip = data ? G<uint16_t>(data + kDataClip) : 0;
    if (type < uint32_t(kAmmoTypes)) G<uint16_t>(l.inventory + type * 2) = uint16_t(clip * uint32_t(magazines));
    LOGR("weapons: onslaught starts with %s and %u spare rounds (%d x %u); taken away:%s", CodeOf(Decode(EntryKey(l, G<uint8_t>(held + kWeaponType)))).c_str(),
         clip * uint32_t(magazines), magazines, clip, gone.empty() ? " nothing" : gone.c_str());
    Refresh();
    return true;
}
constexpr uint32_t kPickupsUsed = 0x5804, kPickupPlace = 0xA0, kPickupTaken = 0x154, kPickupLink = 0x158;
int RackGun(X86Context& ctx, const std::string& code, const float* m, int keep) {
    Level l;
    const uint32_t pm = R32(0x2D0D64);
    if (!pm || !ReadLevel(l)) return -1;
    int type = -1;
    for (int t = 0; t < l.count && type < 0; t++)
        if (CodeOf(Decode(EntryKey(l, t))) == code) type = t;
    if (type < 0) return LOGR("range: %s: not in this level's table", code.c_str()), -1;
    const int was = g_slots_kept;
    g_slots_kept = keep;  // (the range's 1: nothing else is loaded there later, no enemies, no script)
    const bool model = DropHasModel(ctx, pm, uint8_t(type));
    g_slots_kept = was;
    if (!model) return LOGR("range: %s: no world model", code.c_str()), -1;
    static uint32_t buf = 0;
    if (!buf) buf = mem::AllocSystem(96, 16);
    if (!buf) return -1;
    const float still[8] = {0, 0, 0, 0, 0, 0, 1, 0};
    std::memcpy(HostPtr(buf), m, 64);
    std::memcpy(HostPtr(buf + 64), still, 32);
    uint8_t used[64];
    std::memcpy(used, HostPtr(pm + kPickupsUsed), 64);
    const uint32_t eax = ctx.eax;
    ctx.eax = pm;
    CallGuest(ctx, 0x1E0EB0, {uint32_t(type), buf, buf + 64, buf + 80, 300});
    ctx.eax = eax;
    for (int i = 0; i < 64; i++) {
        const uint32_t rec = pm + uint32_t(i) * kPickupSize;
        if (used[i] || !G<uint8_t>(pm + kPickupsUsed + uint32_t(i))) continue;
        LOGR("range: %s on the rack, pickup %d", code.c_str(), i);
        std::memcpy(HostPtr(rec + kPickupPlace - 48), m, 64);
        return i;
    }
    return LOGR("range: %s: the drop made none", code.c_str()), -1;
}
// the game's own medkit or grenades laid as a gun's pickup is (0x1E0EB0 makes guns alone), then given their model (the record's
// +0x118; found with the table's others at [pm+0x5800]: the guns', the ammo's, the medkits') and a kind nothing collects: 5, past
// the touch test's five (0x1EAD59). It was 4, the suppressors': standing by the box took them for nothing (user 2026-12-31)
int RackExtra(X86Context& ctx, const char* what, const float* m) {
    const uint32_t pm = R32(0x2D0D64), table = pm ? R32(pm + kPickupTable) : 0, models = pm ? R32(pm + kPickupModels) : 0;
    if (!table || !models) return -1;
    const int guns = G<uint8_t>(table), ammo = G<uint8_t>(table + 1), meds = G<uint8_t>(table + 2);
    uint32_t model = 0;
    std::string name;
    for (int i = 0; i < ammo + meds && !model; i++) {
        const uint32_t e = i < ammo ? R32(table + 0xC) + uint32_t(i) * kDropEntrySize : R32(table + 0x10) + uint32_t(i - ammo) * kDropEntrySize;
        name = Decode(R32(e) | uint64_t(R32(e + 4)) << 32) + Decode(R32(e + 8) | uint64_t(R32(e + 12)) << 32);  // (an ammo row's own name is its number)
        if (name.find(what) == std::string::npos) continue;
        model = R32(models + uint32_t(guns + i) * 4);
        if (model) break;
        // (this level's own files lack it: another's, as a gun's)
        const uint64_t key = R32(e + 8) | uint64_t(R32(e + 12)) << 32;
        const uint32_t res = R32(kResources);
        if (EnsureModel(ctx, key, false)) model = CallGuest(ctx, kFindModel, {res, uint32_t(key), uint32_t(key >> 32)});
        LOGR("box: %s's model %s %s", name.c_str(), Decode(key).c_str(), model ? "from another level" : "on no disc file that fits");
    }
    if (!model) {
        std::string all;
        for (int i = 0; i < ammo + meds; i++) {
            const uint32_t e = i < ammo ? R32(table + 0xC) + uint32_t(i) * kDropEntrySize : R32(table + 0x10) + uint32_t(i - ammo) * kDropEntrySize;
            all += " " + Decode(R32(e + 8) | uint64_t(R32(e + 12)) << 32);
        }
        return LOGR("box: no %s in this level, of%s", what, all.c_str()), -1;
    }
    int rec = -1;
    for (const char* code : {"PST", "GK1", "AK1", "M16", "SMG"})
        if (rec = RackGun(ctx, code, m, 1); rec >= 0) break;
    if (rec < 0) return -1;
    static const int kind = [] { FILE* f = std::fopen((app::ExeDir() / "dev_extra_kind").string().c_str(), "r"); int k = 5; if (f) { if (std::fscanf(f, "%d", &k) != 1) k = 5; std::fclose(f); } return k; }();
    const uint32_t r = pm + uint32_t(rec) * kPickupSize;
    W32(r + 0x118, model);
    W32(r + 0x140, uint32_t(kind));
    LOGR("box: %s beside it, pickup %d", name.c_str(), rec);
    return rec;
}
bool RackHolds(int i, const float* m) {
    const uint32_t pm = R32(0x2D0D64);
    if (!pm || i < 0 || i >= 64) return false;
    const uint32_t rec = pm + uint32_t(i) * kPickupSize;
    if (!G<uint8_t>(pm + kPickupsUsed + uint32_t(i)) || G<uint8_t>(rec + kPickupTaken)) return false;
    std::memcpy(HostPtr(rec + kPickupPlace - 48), m, 64);
    return true;
}
// the guns lying about (a swap drops one): a bit a pickup
uint64_t RackLoose() {
    const uint32_t pm = R32(0x2D0D64);
    uint64_t out = 0;
    for (uint32_t i = 0; pm && i < 64; i++)
        if (G<uint8_t>(pm + kPickupsUsed + i) && R32(pm + i * kPickupSize + 0x140) == 2 && !G<uint8_t>(pm + i * kPickupSize + kPickupTaken))
            out |= uint64_t(1) << i;
    return out;
}
// the range's rounds: the magazine holds what it should (the rack's drop put its 300 in it: never empty, and a shotgun
// took no shell, "waiting 292 of 8", user 2026-12-25) and the spares (the controller's reserves, +0xFC, a word a kind)
// run down to a magazine's worth, then are four magazines again
void RackSpares() {
    const uint32_t gun = HeldWeapon(), pool = gun ? R32(gun + 0xFC) : 0;
    if (!pool) return;
    for (uint32_t at : {0xF4u, 0xF8u}) {
        const uint32_t ammo = R32(gun + at), kind = ammo ? R32(ammo + 0x08) : 0;
        if (!kind) continue;
        const uint32_t size = R32(kind + 0x60);
        if (size == 0 || size >= 1000) continue;
        uint16_t& spare = G<uint16_t>(pool + R32(kind + 0x64) * 2);
        const uint32_t full = std::max(size * 4, 12u);
        if (at == 0xF4u && G<uint16_t>(ammo + 0x18) > size + 1) {
            LOGR("range: %s's magazine %u rounds, made %u", HeldCode().c_str(), uint32_t(G<uint16_t>(ammo + 0x18)), size);
            G<uint16_t>(ammo + 0x18) = uint16_t(size);
        }
        if (spare > full || spare < size || !spare) spare = uint16_t(full);
    }
}
void RackClear(int i) {  // gone, as one taken is
    if (const uint32_t pm = R32(0x2D0D64)) G<uint8_t>(pm + uint32_t(i) * kPickupSize + kPickupTaken) = 1, G<uint8_t>(pm + kPickupsUsed + uint32_t(i)) = 0;
}
// a gone pickup's record is never used again by the game (0x1CE380 wants both its bytes 0, its removal 0x1BED90 leaves the
// taken one 1): 64 swaps and it took the rack's own guns for new ones (user's log 2026-12-25: "the drop made none")
// (one still in the world's list, +0x13B, is taken out of it first, as the game does before using it again (0x1CE43F): put in
// twice, the list went round for ever and the game hung, 2026-12-30)
void RackReclaim(X86Context& ctx) {
    const uint32_t pm = R32(0x2D0D64), world = R32(0x2D45D4);
    for (uint32_t i = 0; pm && world && i < 64; i++) {
        if (G<uint8_t>(pm + kPickupsUsed + i)) continue;
        const uint32_t rec = pm + i * kPickupSize;
        if (G<uint8_t>(rec + 0x13B)) {
            const uint32_t eax = ctx.eax, ebx = ctx.ebx, ecx = ctx.ecx, edx = ctx.edx, esi = ctx.esi, edi = ctx.edi, ebp = ctx.ebp;
            ctx.esi = rec, ctx.edi = world;
            CallGuest(ctx, 0x1CE270, {0});
            ctx.eax = eax, ctx.ebx = ebx, ctx.ecx = ecx, ctx.edx = edx, ctx.esi = esi, ctx.edi = edi, ctx.ebp = ebp;
        }
        // its map id and the scripts linked to it, a mission's own: a drop's setup (0x1DDE90) leaves the link as it was, and the
        // gun, taken, ran the scripts of a unit long unloaded (a crash in 0x1B7FF0, user 2026-12-30)
        W32(rec + 0x08, 0), W32(rec + 0x0C, 0), W32(rec + kPickupLink, 0);
        G<uint8_t>(rec + kPickupTaken) = 0;
    }
}
// the records the level itself placed (0x1DDEF0 sets one up; a record taken for anything, 0x1CE380, is no more the level's
// till then): its guns, ammo and suppressors go in onslaught, only what enemies drop and the box sells is left (user
// 2026-12-31). Its medkits stay (kind 0: he likes the search for them), and level 0's shotguns, the way out of there
bool g_mapped[64] = {};
void MapPickup(uint32_t rec, bool on) {
    const uint32_t pm = R32(0x2D0D64);
    if (pm && rec >= pm && (rec - pm) / kPickupSize < 64) g_mapped[(rec - pm) / kPickupSize] = on;
}
int ClearMapPickups(X86Context& ctx, bool keep_shotguns) {
    const uint32_t pm = R32(0x2D0D64), table = pm ? R32(pm + kPickupTable) : 0, rows = table ? R32(table + 8) : 0;
    if (!rows) return 0;
    int gone = 0;
    std::string names;
    for (uint32_t i = 0; i < 64; i++) {
        const uint32_t rec = pm + i * kPickupSize, kind = R32(rec + 0x140);
        if (!g_mapped[i] || !G<uint8_t>(pm + kPickupsUsed + i) || G<uint8_t>(rec + kPickupTaken)) continue;
        if (kind != 1 && kind != 2 && kind != 4) continue;
        std::string name = kind == 1 ? "ammo" : "suppressor";
        if (kind == 2) {
            const uint32_t row = rows + G<uint8_t>(rec + 0x148) * 24u;
            name = CodeOf(Decode(uint64_t(R32(row)) | uint64_t(R32(row + 4)) << 32));
            if (keep_shotguns && (name == "SHG" || name == "SH5" || name == "RM1" || name == "RM5")) {
                LOGR("weapons: the map's %s left at %.1f %.1f %.1f", name.c_str(), double(G<float>(rec + kPickupPlace)),
                     double(G<float>(rec + kPickupPlace + 4)), double(G<float>(rec + kPickupPlace + 8)));
                g_mapped[i] = false;
                continue;
            }
        }
        names += " " + name;
        RackClear(int(i));
        g_mapped[i] = false, gone++;
    }
    if (gone) RackReclaim(ctx), LOGR("weapons: %d of the map's own pickups gone:%s", gone, names.c_str());
    return gone;
}
// room for new ones: a mission's own fill the 64 (Bombed Square's: the box's gun, its medkit and the enemies' guns never came,
// 2026-12-30), so the farthest from there go till so many are free. keep: those never to go, a bit each
int RackRoom(X86Context& ctx, const float* from, int want, uint64_t keep) {
    const uint32_t pm = R32(0x2D0D64);
    if (!pm) return 0;
    RackReclaim(ctx);
    int left = want, gone = 0;
    std::vector<std::pair<float, int>> far_ones;  // (the medkits after all else: they're to be found)
    auto medkit = [&](int i) { return R32(pm + uint32_t(i) * kPickupSize + 0x140) == 0; };
    for (int i = 0; i < 64; i++) {
        if (!G<uint8_t>(pm + kPickupsUsed + uint32_t(i))) { left--; continue; }
        if (keep >> i & 1) continue;
        const float* p = &G<float>(pm + uint32_t(i) * kPickupSize + kPickupPlace);
        far_ones.push_back({std::hypot(p[0] - from[0], p[1] - from[1], p[2] - from[2]), i});
    }
    std::sort(far_ones.begin(), far_ones.end(), [&](const auto& a, const auto& b) {
        const bool ma = medkit(a.second), mb = medkit(b.second);
        return ma != mb ? mb : a.first > b.first;
    });
    float near_one = 1e9f;
    for (const auto& [d, i] : far_ones) {
        if (left <= 0) break;
        if (d <= 15) continue;
        RackClear(i), left--, gone++, near_one = std::min(near_one, d);
    }
    if (gone) RackReclaim(ctx), LOGR("weapons: %d far pickups gone, the nearest %.0f m away: room for %d", gone, double(near_one), want);
    return gone;
}
}  // namespace weapons

// the frame's contacts ([0x2D45F4]+0x2980, 0x30 each, the two things at +0x24 and +0x28, their count at +0x8B00), handled at the
// frame's end: a pickup a blast touched and RackReclaim then took out of the world has no body any more (+0xB4), and 0x14B5F0
// read it (kinds +0xC4 of 3, 4 and 7) through null: a crash, every scripted fight on the Quest 2026-12-31. Those are left out
X86_EXTERN_FUNC(__imp__sub_001780B0);
X86_FUNC(sub_001780B0) {
    const uint32_t game = R32(0x2D45F4), count = game ? R32(game + 0x8B00) : 0;
    auto bodiless = [](uint32_t thing) {
        if (!thing) return false;
        const uint32_t kind = R32(thing + 0xC4);
        return (kind == 3 || kind == 4 || kind == 7) && !R32(thing + 0xB4);
    };
    uint32_t kept = 0;
    for (uint32_t i = 0; count <= 520 && i < count; i++) {
        const uint32_t at = game + 0x2980 + i * 0x30;
        if (bodiless(R32(at + 0x24)) || bodiless(R32(at + 0x28))) continue;
        if (kept != i) std::memcpy(HostPtr(game + 0x2980 + kept * 0x30), HostPtr(at), 0x30);
        kept++;
    }
    if (count <= 520 && kept != count) {
        W32(game + 0x8B00, kept);
        LOG_FIRST(20, "weapons: %u contacts of things gone from the world left out", count - kept);
    }
    __imp__sub_001780B0(ctx, base);
}

// dev (the control channel's droppickup <CODE>): the game's own drop of that gun as a pickup 1.5 m ahead of the eye,
// as the player's swap drops one (0x1E2A45: eax the pickup manager *0x2D0D64; type, &position, &velocity,
// &direction, rounds): its world model to see and dump (dev_dumpworld; the G36C's stock, user 2026-12-01)
std::string DevDropPickup(X86Context& ctx, const std::string& want) {
    Level l;
    if (!ReadLevel(l)) return "error no level";
    int type = -1;
    for (int t = 0; t < l.count && type < 0; t++)
        if (CodeOf(Decode(EntryKey(l, t))) == want) type = t;
    if (type < 0) return "error " + want + " not in this level's table";
    const uint32_t pm = R32(0x2D0D64);
    if (!pm) return "error no pickup manager";
    static uint32_t buf = 0;
    if (!buf) buf = mem::AllocSystem(96, 16);
    float m[16];
    std::memcpy(m, HostPtr(l.player + 0xD0), 64);  // right, up, forward, the eye
    // (its place is a matrix: right, up, forward, position; the position alone fell out of the level from 0 0 0)
    float v[24] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, m[12] + m[8] * 1.5f, m[13] - 1.0f, m[14] + m[10] * 1.5f, 1,
                   0, 0, 0, 0, m[8], m[9], m[10], 0};
    std::memcpy(HostPtr(buf), v, sizeof(v));
    // (as the hook does: its world model loaded first, and the drop's time for dev_dumpworld)
    if (!DropHasModel(ctx, pm, uint8_t(type))) return "error no world model for " + want;
    g_drop_ms.store(std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now().time_since_epoch()).count());
    const uint32_t eax = ctx.eax;
    ctx.eax = pm;
    uint32_t r = CallGuest(ctx, 0x1E0EB0, {uint32_t(type), buf, buf + 64, buf + 80, 30});
    ctx.eax = eax;
    LOGR("weapons: dev drop of %s (type %d) as a pickup at %.2f %.2f %.2f: %08X", want.c_str(), type, v[12], v[13], v[14], r);
    return "dropped " + want;
}

// game thread, each menu and HUD tick (hooks.cpp MenuTick)
namespace game { void VrSilencerTick(); }  // vr_silencer.cpp
namespace game { void SkyLightTick(X86Context& ctx); }  // vr_lights.cpp: whether the sky's light reaches the player
namespace game { void VrReticleTick(X86Context& ctx); }  // vr_gun.cpp: the reticle's ray
namespace game { void VrWallTick(X86Context& ctx); }  // vr_gun.cpp: the gun out of walls
// dev_invreq N: once 25 s into a level, the inventory's request (+0x38) set to N, then the request, its busy word
// (+0xB4) and the held gun's suppressor flag logged as they change for 6 s (finding the suppressor's attach)
void DevInvReq() {
    static const int want = [] {
        std::ifstream f(app::ExeDir() / "dev_invreq");
        int n = -1;
        f >> n;
        return n;
    }();
    if (want < 0) return;
    static double start = 0, fired = 0;
    static uint32_t last[3] = {~0u, ~0u, ~0u};
    Level l;
    if (!ReadLevel(l)) return;
    double now = Seconds();
    if (!start) start = now;
    // (0: nothing written, a watch from the level's start for 60 s: what the game does by itself)
    if (want == 0 && !fired) fired = now;
    // dev_invbusy N (with dev_invreq 0 to watch): the busy word itself set to N once, 25 s in
    static const int busy = [] {
        std::ifstream f(app::ExeDir() / "dev_invbusy");
        int n = -1;
        f >> std::hex >> n;
        return n;
    }();
    static bool busy_done = false;
    // dev_weapanim N (hex): the held gun's first person animation (+0xD8) set to N once, 25 s in (0x19 attach)
    static const int anim = [] {
        std::ifstream f(app::ExeDir() / "dev_weapanim");
        int n = -1;
        f >> std::hex >> n;
        return n;
    }();
    static bool anim_done = false;
    if (anim >= 0 && !anim_done && now - start > 25) {
        anim_done = true;
        uint32_t w = R32(l.inventory + kInvHeld);
        LOGR("weapons: dev_weapanim: 0x%X (was 0x%X)", anim, w ? R32(w + kWeaponAnim) : 0);
        if (w) W32(w + kWeaponAnim, uint32_t(anim));
    }
    if (busy >= 0 && !busy_done && now - start > 25) {
        busy_done = true;
        LOGR("weapons: dev_invbusy: busy 0x%X (was 0x%X)", busy, R32(l.inventory + kInvBusy));
        W32(l.inventory + kInvBusy, uint32_t(busy));
    }
    if (!fired && now - start > 25) {
        fired = now;
        LOGR("weapons: dev_invreq: request %d (was %u, busy %u)", want, R32(l.inventory + kInvRequest), R32(l.inventory + kInvBusy));
        W32(l.inventory + kInvRequest, uint32_t(want));
    }
    if (fired && now - fired < (want == 0 ? 60 : 6)) {
        uint32_t w = R32(l.inventory + kInvHeld);
        uint32_t v[3] = {R32(l.inventory + kInvRequest), R32(l.inventory + kInvBusy), w ? uint32_t(G<uint8_t>(w + kWeaponSuppressed)) : 0u};
        if (std::memcmp(v, last, sizeof(v))) {
            std::memcpy(last, v, sizeof(v));
            LOGR("weapons: dev_invreq +%.2f s: request %u busy 0x%X suppressed %u", now - fired, v[0], v[1], v[2]);
        }
    }
}

void ShellTrackTick();  // hooks.cpp: a thrown case followed (log)
void ShellCaseTick(X86Context& ctx);  // hooks.cpp
void WeaponsTick(X86Context& ctx) {
    static int tick;
    if (int kind = weapons::g_pickup_message.exchange(-1); kind >= 0) {
        if (uint32_t list = R32(0x2D12E4)) {
            // (the registers set here are put back after: CallGuest restores them)
            uint32_t ecx = ctx.ecx, eax = ctx.eax, edx = ctx.edx;
            ctx.ecx = uint32_t(kind), ctx.eax &= ~0xFFu, ctx.edx &= ~0xFFu;
            CallGuest(ctx, 0x12B510, {R32(list + 0x0C)});
            ctx.ecx = ecx, ctx.eax = eax, ctx.edx = edx;
            LOGR("weapons: the game's pickup message, kind %d", kind);
        }
    }
    DevInvReq();
    {
        Level ll;
        if (ReadLevel(ll) && ll.manager != weapons::g_level_manager) {
            weapons::g_level_manager = ll.manager, weapons::g_level_since = Seconds();
            LOGR("weapons: a level's play began (level %d)", weapons::LevelId());
        }
    }
    ShellTrackTick();  // hooks.cpp
    ShellCaseTick(ctx);  // hooks.cpp: a shotgun's case out as its pump opened
    game::VrSilencerTick();
    if (g_m203_busy_at && Seconds() >= g_m203_busy_at) {
        g_m203_busy_at = 0;
        Level bl;
        const uint32_t busy = ReadLevel(bl) ? R32(bl.inventory + kInvBusy) : ~0u;
        static int told = 0;
        if (told++ < 10) LOGR("weapons: BNS 0.2 s after the M203's shot: busy %X, held %s", busy, weapons::HeldCode().c_str());
        if (busy == 0xC && weapons::HeldCode() == "BNS") {
            W32(bl.inventory + kInvBusy, 0);
            if (uint32_t hw = R32(bl.inventory + kInvHeld)) W32(hw + kWeaponAnim, 0);
            LOGR("weapons: BNS's M203 fire animation ended (busy C to 0)");
        }
    }
    if (g_m203_clear_w && Seconds() >= g_m203_clear_at) {
        const uint32_t w = g_m203_clear_w;
        g_m203_clear_w = 0;
        G<uint8_t>(w + 0x10A) = 0;
        Level hl;
        const bool held = ReadLevel(hl) && R32(hl.inventory + kInvHeld) == w;
        // the hud back to the rifle (0x147FD0: al 1, its object's +0x12C4, +0x358, +0x35C; esi it), if it's in hand
        if (uint32_t g = held ? R32(0x2D0D60) : 0) {
            uint32_t h1 = R32(g + 0xD3C8), hud = h1 ? R32(h1 + 0x0C) : 0;
            if (hud >= 0x80000000u && hud < 0x84000000u) {
                const uint32_t eax = ctx.eax, ecx = ctx.ecx, edx = ctx.edx, esi = ctx.esi;
                ctx.esi = hud, ctx.ecx = R32(hud + 0x12C4), ctx.edx = R32(hud + 0x35C);
                ctx.eax = (R32(hud + 0x358) & ~0xFFu) | 1u;
                CallGuest(ctx, 0x147FD0, {R32(hud + 0x12C4), R32(hud + 0x358), R32(hud + 0x35C)});
                ctx.eax = eax, ctx.ecx = ecx, ctx.edx = edx, ctx.esi = esi;
            }
        }
        LOGR("weapons: BNS's m203 fired byte cleared after its shot's sound (held %d)", int(held));
    }
    {
        // the held gun's animation requests as they change, with its code (finding the cocking a pickup plays)
        static uint32_t last_anim = ~0u, last_w = 0;
        static int logged = 0;
        Level al;
        uint32_t w = ReadLevel(al) ? R32(al.inventory + kInvHeld) : 0;
        uint32_t anim = w ? R32(w + kWeaponAnim) : 0;
        // a gun's draw (0x9, the gun cocked, 1.3-1.9 s), picked up or switched to, skipped to idle in vr (user
        // 2026-11-26: no cocking on pickup, nor on a switch back)
        // the m16's m203 reloaded by the game after its shot (0x2, busy C: user, in the way; ours loads it by hand)
        if (w && anim == 0x2 && xr::Active() && weapons::HeldCode() == "BNS") {
            W32(w + kWeaponAnim, 0);
            // what the game's own end of that reload does (0x1EF0D1: anim 2's time up), the M203's "fired" byte +0x10A
            // cleared and the hud back to the rifle, waits 0.45 s: the shot's own sound is picked by that byte after
            // this tick (user 2026-12-06: cleared at once, the M203 fired silent). Left set, the rifle's shots kept
            // the M203's sound and its trigger could launch the next grenade (user 2026-12-04)
            g_m203_clear_w = w, g_m203_clear_at = Seconds() + 0.45;
            g_m203_busy_at = Seconds() + 0.2;
            static int skipped = 0;
            if (skipped++ < 20) LOGR("weapons: BNS's m203 reload skipped (busy %X)", R32(al.inventory + kInvBusy));
            anim = 0;
        }
        if (w && anim == 0x9 && xr::Active()) {
            W32(w + kWeaponAnim, 0);
            static int skipped = 0;
            if (skipped++ < 20) LOGR("weapons: %s's draw skipped (busy %X)", weapons::HeldCode().c_str(), R32(al.inventory + kInvBusy));
            anim = 0;
        }
        // (the shots' 0x1 and back not logged: they used up the lines)
        const bool shot = (anim == 0x1 && last_anim == 0) || (anim == 0 && last_anim == 0x1);
        if (w && (anim != last_anim || w != last_w) && !(shot && w == last_w) && logged < 200) {
            logged++;
            LOGR("weapons: held %08X (%s) anim 0x%X busy %X", w, weapons::HeldCode().c_str(), anim, R32(al.inventory + kInvBusy));
        }
        last_anim = anim, last_w = w;
    }
    game::VrWallTick(ctx);
    game::VrReticleTick(ctx);
#if !defined(__ANDROID__)
    game::SkyLightTick(ctx);
#endif
    DevGive(ctx);
    if (int type = g_give.exchange(-1); type >= 0) DoGive(ctx, type);
    if (g_fill.exchange(false)) DoFill();
    if (int n = weapons::g_add_mags.exchange(0)) {
        // a magazine handed over (co-op): the held gun's clip of rounds to its ammunition type's reserve
        Level l;
        uint32_t w = ReadLevel(l) ? R32(l.inventory + kInvHeld) : 0;
        uint32_t mag = w ? R32(w + kWeaponMagazine) : 0;
        uint32_t data = mag ? R32(mag + kMagazineData) : 0;
        if (data) {
            uint32_t type = R32(data + kDataAmmoType), clip = G<uint16_t>(data + kDataClip);
            if (type < kAmmoTypes) {
                uint16_t& ammo = G<uint16_t>(l.inventory + type * 2);
                ammo = uint16_t(std::clamp<int>(int(ammo) + n * int(clip), 0, int(kAmmoMax)));
                SetStatus("A magazine from your partner");
            }
        }
    }
    if (g_medkits.exchange(false)) DoFillMedkits();
    if (++tick % 10 == 0) Refresh();
    Heartbeat();
    Level l;
    if (ReadLevel(l)) {
        AutoSuppressor(l);
        SwapBack(l);
    } else {
        g_applied.clear();
        g_swap_back = 0;
    }
    if (kTrack) PickupWatch();
    if (kProbe) SuppressorProbe();
}

// the game's file opening: a first person bank the level lacks comes from another level's folder
X86_EXTERN_FUNC(__imp__sub_000C2C50);
X86_FUNC(sub_000C2C50) {
    RedirectBank(R32(ctx.esp + 4));
    __imp__sub_000C2C50(ctx, base);
}

// A texture by name, (resources, name) stdcall: the game takes only dictionaries in its own memory heaps, so the
// ones added from other levels' Guns.bin are searched after it (their world models showed white without)
constexpr uint32_t kFindInTextures = 0x14B00;  // esi a TEXTURE dictionary; (name) -> the texture or 0
X86_EXTERN_FUNC(__imp__sub_001FBCE0);
X86_FUNC(sub_001FBCE0) {
    uint32_t name = R32(ctx.esp + 8);
    __imp__sub_001FBCE0(ctx, base);
    if (ctx.eax || !name) return;
    uint32_t packages[2];
    for (int i = 0, n = coop::npcs::PackageTextures(packages); i < n; i++) {
        uint32_t esi = ctx.esi;
        ctx.esi = packages[i];
        uint32_t texture = CallGuest(ctx, kFindInTextures, {name});
        ctx.esi = esi;
        if (texture) {
            static int told = 0;
            if (told++ < 3) LOGR("weapons: a texture found in a character package");
            ctx.eax = texture;
            return;
        }
    }
    for (const GunsFile& g : GunsFiles()) {
        if (!g.dicts[0]) continue;
        uint32_t esi = ctx.esi;
        ctx.esi = g.dicts[0];
        uint32_t texture = CallGuest(ctx, kFindInTextures, {name});
        ctx.esi = esi;
        if (texture) {
            ctx.eax = texture;
            return;
        }
    }
}

// a weapon dropped as a pickup: eax the pickup manager, (type, ...) stdcall, five arguments
X86_EXTERN_FUNC(__imp__sub_001E0EB0);
X86_FUNC(sub_001E0EB0) {
    // (a dead character's, 0x1E7213: onslaught's SCAVENGER and RECESSION cards)
    if (R32(ctx.esp) == 0x1E7218 && onslaught::Active()) {
        const int was = int(G<uint8_t>(ctx.esp + 4));
        int now = was;
        const int rounds = onslaught::DropRounds(now, int(R32(ctx.esp + 0x14) & 0xFFFF));
        if (now == was || DropHasModel(ctx, ctx.eax, uint8_t(now))) W32(ctx.esp + 4, uint32_t(now)), W32(ctx.esp + 0x14, uint32_t(rounds));
    }
    uint8_t type = G<uint8_t>(ctx.esp + 4);
    if (!DropHasModel(ctx, ctx.eax, type)) {
        LOGI("weapons: no world model for weapon %u, the drop makes no pickup", type);
        Return(ctx, 0, 5);
        return;
    }
    g_drop_ms.store(std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now().time_since_epoch()).count());
    LOGR("weapons: weapon %u dropped as a pickup", type);
    __imp__sub_001E0EB0(ctx, base);
}

namespace weapons {
int64_t LastDropMs() { return g_drop_ms.load(); }
}  // namespace weapons

// The guns on the floor, on the range's wall and in others' hands (BG1_<code>_LOD) are the hand's own, with its texture
// (world_guns.h; user 2026-12-25), put in the game's models as a Guns.bin comes in: each model's draws pointed at
// vertices and indices of ours, its texture's header at the hand's texture (the same bytes, so the HD pack's goes on
// too). A model in a Guns.bin: +0 its sphere {x, y, z, size}, +0x1C its draws' records of 28 {1, vertices' place, ..,
// +20 a vertex's size (24)}, +0x24 how many (its sizes for near and far, the most triangles near), then on a 16, 48
// each: its box's far and near corners, {6 a strip or 5 a list, indices' count, their place}. A texture: +4 its texels'
// place, +0xC its format word, +0x34 {format, width, height}, +0x44 its name
namespace game {
bool VrWorldStock(const std::string& code, worldguns::Stock& s);  // vr_gun.cpp
}
namespace {
int g_world_level = 0;
struct WorldGun {
    uint32_t va = 0, size = 0, tex = 0, word = 0, w = 0, h = 0, fmt = 0;
    struct Part {
        uint32_t v = 0, i = 0, n = 0;
        float lo[3] = {}, hi[3] = {};
    } near_, far_;
    int level = 0;
    std::vector<std::array<float, 3>> front;  // its foremost corners, for its barrel's end
};
std::map<std::string, WorldGun> g_world_guns;
constexpr uint32_t kWorldGunsRoom = 6u << 20;   // at most this much of the game's 64 MB
constexpr uint32_t kWorldGunsSpare = 4u << 20;  // and only with this much left besides

WorldGun* MakeWorldGun(const std::string& code, const std::string& skin, uint32_t model) {
    WorldGun& g = g_world_guns[skin];
    if (g.va) return g.level = g_world_level, &g;
    std::vector<uint8_t> db;
    if (!weapons::GunDb(skin, db)) return nullptr;
    game::worldguns::Stock stock;
    std::vector<float> pos, nrm;
    std::vector<uint16_t> idx;
    if (!game::VrWorldStock(code, stock)) {
        if (code == "HVY") {
            for (const auto& v : game::kM249WorldStock) {
                pos.insert(pos.end(), v.p, v.p + 3);
                nrm.insert(nrm.end(), {float(int32_t(v.n << 21) >> 21) / 1023, float(int32_t(v.n << 10) >> 21) / 1023, float(int32_t(v.n) >> 22) / 511});
            }
            idx.assign(std::begin(game::kM249WorldStockIdx), std::end(game::kM249WorldStockIdx));
        } else if (code == "SM3") {
            // the MAC-10's silencer, off the game's own model (it has one there and none in the hand)
            const auto* p = game::worldguns::PlaceOf(code);
            const uint32_t rec = model + R32(model + 0x1C), box = (rec + 28 + 15) & ~15u, n = R32(box + 36);
            const uint8_t* vb = static_cast<const uint8_t*>(HostPtr(rec + R32(rec + 4)));
            const uint16_t* ix = static_cast<const uint16_t*>(HostPtr(box + R32(box + 40)));
            for (uint32_t k = 0; k + 2 < n && n < 4000; k++) {
                float q[3][3];
                for (int j = 0; j < 3; j++) std::memcpy(q[j], vb + ix[k + j] * 24, 12);
                if (ix[k] == ix[k + 1] || ix[k + 1] == ix[k + 2] || ix[k] == ix[k + 2] || std::min({q[0][2], q[1][2], q[2][2]}) < 0.12f) continue;
                for (int j = 0; j < 3; j++) {
                    uint32_t w;
                    std::memcpy(&w, vb + ix[k + j] * 24 + 12, 4);
                    pos.insert(pos.end(), {q[j][0] / p->size, (q[j][1] - p->y) / p->size, (q[j][2] - p->z) / p->size});
                    nrm.insert(nrm.end(), {float(int32_t(w << 21) >> 21) / 1023, float(int32_t(w << 10) >> 21) / 1023, float(int32_t(w) >> 22) / 511});
                    idx.push_back(uint16_t(idx.size()));
                }
            }
        }
        stock = {pos.data(), nrm.data(), idx.data(), pos.size() / 3, idx.size()};
    }
    game::worldguns::Made m;
    if (!game::worldguns::Make(code, db, stock, m)) {
        LOGR("weapons: %s's world model left the game's: its .db isn't as known", skin.c_str());
        return nullptr;
    }
    auto round = [](size_t n) { return uint32_t((n + 0x7F) & ~size_t(0x7F)); };
    const uint32_t tex = round(m.tex.size()), nv = round(m.near_.v.size() * 24), ni = round(m.near_.i.size() * 2), fv = round(m.far_.v.size() * 24),
                   size = tex + nv + ni + fv + round(m.far_.i.size() * 2);
    // room: the ones no longer about go first
    auto total = [] { uint32_t t = 0; for (auto& [k, o] : g_world_guns) t += o.size; return t; };
    auto fits = [&] {
        if (total() + size > kWorldGunsRoom) return false;
        const uint32_t probe = mem::AllocContiguous(size + kWorldGunsSpare, 0, 0xFFFFFFFF, 0x1000);
        if (probe) mem::FreeContiguous(probe);
        return probe != 0;
    };
    for (auto it = g_world_guns.begin(); it != g_world_guns.end() && !fits();) {
        if (it->second.va && it->second.level < g_world_level) mem::FreeContiguous(it->second.va), it->second = {};
        ++it;
    }
    if (!fits() || !(g.va = mem::AllocContiguous(size, 0, 0xFFFFFFFF, 0x1000))) {
        LOGR("weapons: no room for %s's world model (%u KB, %u KB in use): left the game's", skin.c_str(), size / 1024, total() / 1024);
        return nullptr;
    }
    g.front.clear();
    for (const auto& v : m.near_.v)
        if (v.p[2] > 0.05f) g.front.push_back({v.p[0], v.p[1], v.p[2]});
    g.size = size, g.tex = g.va, g.word = m.word, g.w = m.w, g.h = m.h, g.fmt = m.fmt, g.level = g_world_level;
    std::memcpy(HostPtr(g.tex), m.tex.data(), m.tex.size());
    uint32_t at = g.va + tex;
    for (auto [mesh, part] : {std::pair{&m.near_, &g.near_}, std::pair{&m.far_, &g.far_}}) {
        part->v = at, at += round(mesh->v.size() * 24);
        part->i = at, at += round(mesh->i.size() * 2);
        part->n = uint32_t(mesh->i.size());
        std::memcpy(HostPtr(part->v), mesh->v.data(), mesh->v.size() * 24);
        std::memcpy(HostPtr(part->i), mesh->i.data(), mesh->i.size() * 2);
        for (int c = 0; c < 3; c++) part->lo[c] = 1e9f, part->hi[c] = -1e9f;
        for (const auto& v : mesh->v)
            for (int c = 0; c < 3; c++) part->lo[c] = std::min(part->lo[c], v.p[c]), part->hi[c] = std::max(part->hi[c], v.p[c]);
    }
    LOGR("weapons: %s's world model is the hand's: %zu and %zu triangles, a %u x %u texture, %u KB (%u KB for all)", skin.c_str(),
         m.near_.i.size() / 3, m.far_.i.size() / 3, m.w, m.h, size / 1024, total() / 1024);
    return &g;
}

// where its barrel ends: the foremost of what's round the line the muzzle is on, 0 none
float BarrelEnd(const WorldGun& g, const float* at) {
    float end = 0;
    for (const auto& v : g.front)
        if (std::hypot(v[0] - at[0], v[1] - at[1]) < 0.025f) end = std::max(end, v[2]);
    return end;
}

// Others' muzzle flashes: the game puts a soldier's on its gun's matrix (attachment 0) at a place of the weapon's type
// ([entry +8] +0x80, the gun's own metres; read by 0x176BD0 at 0x176D0E and by nothing else), made for its own models.
// The MP5's and the Uzi's barrels end short of it since the world models are the hand's: put on the barrel's end
void WorldMuzzles(const Level& l) {
    static std::map<uint32_t, float> told;
    static uint32_t calls = 0;
    if (calls++ % 32) return;  // (a level's models come a few at a time; nothing here is worth every call)
    for (int t = 0; t < l.count; t++) {
        const uint32_t data = R32(l.entries + uint32_t(t) * kEntrySize + 8);
        if (const auto was = told.find(data); data && was != told.end() && std::fabs(was->second - G<float>(data + 0x88)) <= 1e-4f) continue;
        const std::string code = CodeOf(Decode(EntryKey(l, t)));
        const auto it = g_world_guns.find(code);
        if (!data || it == g_world_guns.end() || !it->second.va) continue;
        float* at = &G<float>(data + 0x80);
        const float end = BarrelEnd(it->second, at);
        if (const auto was = told.find(data); was == told.end() || std::fabs(was->second - at[2]) > 1e-4f) {
            const bool ours = code == "MP1" || code == "MP5" || code == "SMG" || code == "SM5";
            LOGR("weapons: %s's flash as others see it: %.3f %.3f %.3f on the gun, its barrel's end at %.3f%s", code.c_str(), double(at[0]),
                 double(at[1]), double(at[2]), double(end), ours && end > 0.1f ? ": put there" : "");
            if (ours && end > 0.1f) at[2] = end;
            told[data] = at[2];
        }
    }
}

// the end of a type's barrel on its world model, the gun's own metres (a partner's flash): the hand's mesh's where it's
// known, else the game's place
bool WorldBarrel(uint32_t type, float out[3]) {
    Level l;
    if (!ReadLevel(l) || type >= uint32_t(l.count)) return false;
    const uint32_t data = R32(l.entries + type * kEntrySize + 8);
    if (!data) return false;
    std::memcpy(out, &G<float>(data + 0x80), 12);
    const std::string code = CodeOf(Decode(EntryKey(l, int(type))));
    const auto it = g_world_guns.find(code);
    if (code == "RPG" || code == "GRL" || it == g_world_guns.end() || !it->second.va) return true;
    if (out[2] < 0.01f) {  // (the magnum has no place of its own: the middle of its foremost corners)
        float most = 0, sum = 0;
        int n = 0;
        for (const auto& v : it->second.front) most = std::max(most, v[2]);
        for (const auto& v : it->second.front)
            if (v[2] > most - 0.004f) sum += v[1], n++;
        if (n) out[0] = 0, out[1] = sum / float(n);
    }
    if (const float end = BarrelEnd(it->second, out); end > 0.1f) out[2] = end;
    return true;
}

void SetWorldGun(const WorldGun& g, uint32_t model, uint32_t texture, uint32_t texels) {
    const uint32_t recs = model + (R32(model + 0x1C) >= model ? R32(model + 0x1C) - model : R32(model + 0x1C)), n = R32(model + 0x24);
    const uint32_t boxes = (recs + n * 28 + 15) & ~15u;
    uint32_t most = 0;
    for (uint32_t k = 0; k < n; k++) most = std::max(most, R32(boxes + k * 48 + 36));
    float far_off = 0;
    for (uint32_t k = 0; k < n; k++) {
        const uint32_t rec = recs + k * 28, box = boxes + k * 48;
        const WorldGun::Part& p = R32(box + 36) == most ? g.near_ : g.far_;
        W32(rec + 4, p.v & 0x7FFFFFFF);
        W32(box + 32, 5), W32(box + 36, p.n), W32(box + 40, p.i);
        for (int c = 0; c < 3; c++) {
            G<float>(box + c * 4) = p.hi[c], G<float>(box + 16 + c * 4) = p.lo[c];
        }
        float d = 0;
        for (int c = 0; c < 3; c++) {
            const float m = G<float>(model + c * 4), e = std::max(std::fabs(p.hi[c] - m), std::fabs(p.lo[c] - m));
            d += e * e;
        }
        far_off = std::max(far_off, std::sqrt(d));
    }
    G<float>(model + 0xC) = std::max(G<float>(model + 0xC), far_off);
    // (its place as the game wrote it: with or without the top bit)
    W32(texture + 4, R32(texture + 4) == texels ? g.tex : g.tex & 0x7FFFFFFF);
    W32(texture + 0xC, g.word), W32(texture + 0x10, 0);
    if (R32(texture + 0x34) == 0x0E || R32(texture + 0x34) == 0x0C || R32(texture + 0x34) == 0x0F)
        W32(texture + 0x34, g.fmt), W32(texture + 0x38, g.w), W32(texture + 0x3C, g.h);
}
}  // namespace

// a Guns.bin in memory, eax (the level's, or one of ours: EnsureModel), its places still from its start
X86_EXTERN_FUNC(__imp__sub_000B5F20);
X86_FUNC(sub_000B5F20) {
    struct Job {
        const WorldGun* g;
        uint32_t model, texture, texels;
    };
    std::vector<Job> jobs;
    static const bool off = std::filesystem::exists(app::ExeDir() / "dev_worldguns_off");  // (to compare)
    const uint32_t texs = ctx.eax + R32(ctx.eax), dict = ctx.eax + R32(ctx.eax + 4), n = R32(dict + 8), entries = dict + R32(dict + 0xC);
    static constexpr const char* kSilver[][2] = {{"AK1", "AK5"}, {"ASR", "AS5"}, {"GK1", "GK5"}, {"HVY", "HV5"}, {"M16", "M45"}, {"SM3", "MC5"},
                                                 {"MGN", "MG5"}, {"MP1", "MP5"}, {"P90", "P95"}, {"PST", "PS5"}, {"RM1", "RM5"}, {"SHG", "SH5"},
                                                 {"SMG", "SM5"}, {"SNR", "SN5"}};
    for (uint32_t i = 0; i < n && n <= 64 && !off; i++) {
        const uint64_t key = R32(entries + i * 16) | uint64_t(R32(entries + i * 16 + 4)) << 32;
        for (const auto& p : game::worldguns::kPlaces) {
            const std::string code = p.code;
            if (Encode("BG1_" + code + "_LOD") != key) continue;
            const uint32_t model = dict + R32(entries + i * 16 + 8);
            // its texture here, black or silver, and the hand's gun it goes with
            std::string skin;
            uint32_t texture = 0;
            for (uint32_t t = 0, tn = R32(texs + 8); t < tn && tn <= 64; t++) {
                const uint32_t o = texs + R32(texs + R32(texs + 0xC) + t * 16 + 8);
                char name[20] = {};
                std::memcpy(name, HostPtr(o + 0x44), 19);
                for (char& c : name) c = char(std::toupper(uint8_t(c)));
                std::string other;
                for (auto& s : kSilver) if (code == s[0]) other = s[1];
                const std::string s = name;
                if (s == "BG1_" + code + "_LOD") skin = code, texture = o;
                else if (!other.empty() && s == "BG1_" + other + "_LOD") skin = other, texture = o;
            }
            const uint32_t recs = model + R32(model + 0x1C), draws = R32(model + 0x24);
            if (!texture || R32(model + 0x1C) > 0x400 || !draws || draws > 4 || R32(recs + 20) != 24 || R32(((recs + draws * 28 + 15) & ~15u) + 32) != 6) {
                LOGR("weapons: %s's world model isn't as known: left the game's", p.code);
                continue;
            }
            if (const WorldGun* g = MakeWorldGun(code, skin, model)) jobs.push_back({g, model, texture, texture + R32(texture + 4)});
        }
    }
    __imp__sub_000B5F20(ctx, base);
    for (const Job& j : jobs) SetWorldGun(*j.g, j.model, j.texture, j.texels);
}

// a level's Guns.bin is in: the world models added for the last level go first
X86_EXTERN_FUNC(__imp__sub_001D3790);
X86_FUNC(sub_001D3790) {
    g_world_level++;
    ForgetExtraGuns();
    __imp__sub_001D3790(ctx, base);
}

// A weapon created (a pickup, the level's loadout, the panel): with auto suppressor on, a player's weapon of a listed
// type gets it at once, before it is first brought out (the sound is chosen then).
// edi the weapon manager; (owner, type, 0) on the stack; eax the weapon after.
X86_EXTERN_FUNC(__imp__sub_001CEE10);
X86_FUNC(sub_001CEE10) {
    uint32_t world = R32(kWorld);
    int type = int(R32(ctx.esp + 8) & 0xFF);
    bool want = g_auto_suppressor && world && R32(ctx.esp + 4) == world + kWorldPlayer && SuppSupportedType(ctx.edi, type);
    __imp__sub_001CEE10(ctx, base);
    if (!ctx.eax) return;
    g_applied.erase(ctx.eax);
    if (want) {
        G<uint8_t>(ctx.eax + kWeaponSuppressed) = 1;
        g_applied[ctx.eax] = type;
    }
}

// the game's pickup message: (ecx kind, al type, dl, ...): a suppressor picked up is kind 4
X86_EXTERN_FUNC(__imp__sub_0012B510);
X86_FUNC(sub_0012B510) {
    PickupEvent(ctx.ecx, ctx.eax & 0xFF, R32(ctx.esp));
    __imp__sub_0012B510(ctx, base);
}

namespace weapons {
// onslaught's prize (onslaught.cpp): a gun by its table code given as the panel gives one, into the slot not in
// hand; game thread. false when there's no level or the code isn't in the table
bool DevSwap() {  // (coop_control.cpp "swap", tests)
    Level l;
    if (!ReadLevel(l)) return false;
    W32(l.inventory + kInvRequest, 2);
    return true;
}
bool GiveCode(X86Context& ctx, const std::string& code) {
    Level l;
    if (!ReadLevel(l)) return false;
    for (int t = 0; t < l.count; t++)
        if (CodeOf(Decode(EntryKey(l, t))) == code) {
            DoGive(ctx, t);
            return true;
        }
    return false;
}

bool GiveAs(X86Context& ctx, const std::string& code, bool suppressed) {  // the same, its silencer on or off
    Level l;
    if (!ReadLevel(l)) return false;
    for (int t = 0; t < l.count; t++)
        if (CodeOf(Decode(EntryKey(l, t))) == code) return DoGive(ctx, t | (suppressed ? 0x100 : 0)), true;
    return false;
}
bool InTable(const std::string& code) {  // this level has it
    Level l;
    if (!ReadLevel(l)) return false;
    for (int t = 0; t < l.count; t++)
        if (CodeOf(Decode(EntryKey(l, t))) == code) return true;
    return false;
}
bool CarriedSuppressed(const std::string& code) {  // a carried gun's silencer is on
    Level l;
    if (!ReadLevel(l)) return false;
    for (int i = 0; i < std::min<int>(G<uint8_t>(l.inventory + kInvSlotCount), 4); i++)
        if (const uint32_t w = Slot(l, i); w && CodeOf(Decode(EntryKey(l, G<uint8_t>(w + kWeaponType)))) == code) return G<uint8_t>(w + kWeaponSuppressed) != 0;
    return false;
}

// a gun's world model (BG1_<code>_LOD) for an enemy to carry: from another level's Guns.bin when this one lacks it
// a gun's world model is in already
bool HasGunModel(X86Context& ctx, const std::string& code) {
    const uint32_t res = R32(kResources);
    const uint64_t key = Encode("BG1_" + code + "_LOD");
    return res && CallGuest(ctx, kFindModel, {res, uint32_t(key), uint32_t(key >> 32)}) != 0;
}
// the file with the most of these the level still lacks (onslaught's weapon box: one place for them, not one a gun).
// must: only a file with that one, none if the level has it; true: it has now
bool EnsureGunModels(X86Context& ctx, const std::vector<std::string>& codes, const char* must) {
    const uint32_t res = R32(kResources), world = R32(kWorld);
    if (!res || !world) return false;
    const uint64_t need = must ? Encode(std::string("BG1_") + must + "_LOD") : 0;
    if (need && CallGuest(ctx, kFindModel, {res, uint32_t(need), uint32_t(need >> 32)})) return true;
    std::vector<uint64_t> missing;
    auto look = [&] {
        missing.clear();
        for (const auto& c : codes) {
            const uint64_t key = Encode("BG1_" + c + "_LOD");
            if (!CallGuest(ctx, kFindModel, {res, uint32_t(key), uint32_t(key >> 32)})) missing.push_back(key);
        }
    };
    look();
    GunsFile* pick = nullptr;
    int best = 0;
    for (GunsFile& g : GunsFiles()) {
        if (g.dicts[1] || (need && std::find(g.models.begin(), g.models.end(), need) == g.models.end())) continue;
        int n = 0;
        for (uint64_t k : missing) n += std::find(g.models.begin(), g.models.end(), k) != g.models.end();
        if (n > best || (n && n == best && g.silver == (G<uint8_t>(world + kWorldSilver) != 0) && pick->silver != g.silver)) pick = &g, best = n;
    }
    const bool in = pick && LoadGuns(ctx, pick);
    if (in) look();
    if (in && !must && !missing.empty()) return EnsureGunModels(ctx, codes, nullptr);  // (one more file, till all are there)
    LOGR("weapons: %d of %d models there (%d more by %s%s)", int(codes.size() - missing.size()), int(codes.size()), best, pick ? pick->path.c_str() : "none",
         pick && !in ? ": no room" : "");
    return in;
}
void KeepSlots(int n) { g_slots_kept = n > 0 ? n : kDictSlotsKept; }
bool EnsureGunModel(X86Context& ctx, const std::string& code) {
    uint32_t world = R32(kWorld);
    return world && EnsureWorldModel(ctx, "BG1_" + code, G<uint8_t>(world + kWorldSilver) != 0);
}
// the co-op partner's: two more of the dictionaries' places than a dropped gun may take. A mission well under way has 2
// free (3 as it starts) and all of ours share one, so one is still left for the level (user 2026-12-30: partners'
// pistols held as rifles: with 2 kept none came in after the first seconds)
bool EnsurePartnerGunModel(X86Context& ctx, const std::string& code) {
    const int was = g_slots_kept;
    g_slots_kept = std::min(was, 1);
    const bool ok = EnsureGunModel(ctx, code);
    g_slots_kept = was;
    return ok;
}
}  // namespace weapons

// a pickup's record taken for use (eax the manager; eax back the record, 0 none), then a level's own set up in it
X86_EXTERN_FUNC(__imp__sub_001CE380);
X86_FUNC(sub_001CE380) {
    __imp__sub_001CE380(ctx, base);
    if (ctx.eax) weapons::MapPickup(ctx.eax, false);
}
X86_EXTERN_FUNC(__imp__sub_001DDEF0);
X86_FUNC(sub_001DDEF0) {
    const uint32_t rec = ctx.eax;
    __imp__sub_001DDEF0(ctx, base);
    weapons::MapPickup(rec, true);
}
