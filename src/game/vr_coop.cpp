// Phase 9: the VR settings panel's CO-OP tab (menu.cpp draws it), over black-seamless-coop's session (coop.h).
// Host: this headset's internet address and port shown, COPY puts "ip:port" on the clipboard (the user: shared in
// the headset's messaging, pasted by the others). Join: PASTE, or typed on a number pad, or a game found on this
// network. Every player's name listed, the host marked. A name is picked on a letter pad (no text keyboard in VR).
// The internet address is asked of api.ipify.org (plain HTTP, its one line) when hosting starts, and only then
#ifdef _WIN32
#include "bsd_net.h"
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netdb.h>
#include <net/if.h>
#include <sys/socket.h>
#include <unistd.h>
inline int CloseSocket(int s) { return ::close(s); }
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <iterator>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

#include <SDL3/SDL_clipboard.h>
#include <imgui.h>

#include "app/app.h"
#include "common/options.h"
#include "core/log.h"
#include "game/arena_select.h"
#include "game/coop.h"
#include "game/coop_net.h"
#include "game/coop_voice.h"
#include "game/flash.h"
#include "game/layout.h"
#include "game/onslaught.h"
#include "game/range.h"
#include "xdk/hle.h"

using namespace kernel;

namespace game {
void OpenTitlePage(const char* title_page, int mode);  // options_menu.cpp
void OptionsFocus(int row);
namespace {

std::mutex g_lock;
std::string g_public;            // this headset's internet address, "" not known yet
std::atomic<bool> g_asking{false};
std::string g_address;           // the JOIN row's ip:port
int g_pad = 0;                   // 0 none, 1 the address's number pad, 2 the name's letter pad
std::string g_name_edit;
std::string g_code;              // ROOM CODE's join code, eight of the add-on's letters (coop_online.cpp)

// a room code typed or pasted: the add-on's letters (no I, O, 0 or 1), upper case, at most eight
std::string CodeOf(const std::string& text) {
    static const std::string kAlphabet = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    std::string out;
    for (char c : text) {
        c = char(std::toupper(uint8_t(c)));
        if (kAlphabet.find(c) != std::string::npos && out.size() < 8) out += c;
    }
    return out;
}
// shown in two halves, easier read out and typed
std::string ShowCode(const std::string& code) { return code.size() > 4 ? code.substr(0, 4) + "-" + code.substr(4) : code; }
bool RoomCodes() { return Opt().coop_room_codes; }

// the internet address as the world sees it: a plain HTTP GET of api.ipify.org on a thread
void AskPublicAddress() {
    if (g_asking.exchange(true)) return;
    std::thread([] {
        std::string ip;
        addrinfo hints{}, *found = nullptr;
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo("api.ipify.org", "80", &hints, &found) == 0 && found) {
            int s = ::socket(found->ai_family, found->ai_socktype, found->ai_protocol);
            timeval tv{5, 0};
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
            if (s >= 0 && ::connect(s, found->ai_addr, found->ai_addrlen) == 0) {
                const char req[] = "GET / HTTP/1.0\r\nHost: api.ipify.org\r\nUser-Agent: BlackQuest\r\n\r\n";
                ::send(s, req, sizeof req - 1, 0);
                std::string reply;
                char buf[512];
                for (ssize_t n; (n = ::recv(s, buf, sizeof buf, 0)) > 0;) reply.append(buf, size_t(n));
                size_t body = reply.find("\r\n\r\n");
                if (body != std::string::npos) {
                    std::string b = reply.substr(body + 4);
                    for (char c : b)
                        if ((c >= '0' && c <= '9') || c == '.') ip += c;
                }
            }
            if (s >= 0) CloseSocket(s);
            freeaddrinfo(found);
        }
        LOGR("coop: internet address %s", ip.empty() ? "not found" : ip.c_str());
        std::lock_guard lock(g_lock);
        g_public = ip;
        g_asking = false;
    }).detach();
}

// this headset's address on its own network (Wi-Fi), for players in the same house
std::string LocalAddress() {
    std::string out;
#ifdef _WIN32
    // a real adapter first: not WSL, Hyper-V, a VPN or a VM's (coop_net.cpp)
    for (const coop::net::LanInterface& l : coop::net::LanInterfaces()) {
        in_addr a{};
        a.s_addr = l.addr;
        char ip[INET_ADDRSTRLEN] = {};
        inet_ntop(AF_INET, &a, ip, sizeof ip);
        return ip;
    }
#endif
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return out;
    for (ifaddrs* i = list; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_LOOPBACK)) continue;
        char ip[INET_ADDRSTRLEN] = {};
        inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(i->ifa_addr)->sin_addr, ip, sizeof ip);
        out = ip;
        break;
    }
    freeifaddrs(list);
    return out;
}

// "host:port" or "host" (the port's default)
bool SplitAddress(const std::string& text, std::string& host, uint16_t& port) {
    std::string t;
    for (char c : text)
        if (c != ' ' && c != '\n' && c != '\r' && c != '\t') t += c;
    if (t.empty()) return false;
    port = uint16_t(game::Opt().coop_port);
    size_t colon = t.rfind(':');
    if (colon != std::string::npos) {
        int p = std::atoi(t.c_str() + colon + 1);
        if (p <= 0 || p > 65535) return false;
        port = uint16_t(p);
        t = t.substr(0, colon);
    }
    host = t;
    return !host.empty();
}

bool Wide(const char* label, float w) { return ImGui::Button(label, ImVec2(w, 0)); }
// the last address joined, once (an emptied field stays empty: CLEAR refilled it, user 2026-12-09)
void LoadAddress() {
    static bool loaded = false;
    if (!loaded) loaded = true, g_address = Opt().coop_host;
}

// a pad of keys in rows; returns the key pressed, 0 none
char Pad(const char* const* rows, int count, float em) {
    char hit = 0;
    for (int r = 0; r < count; r++) {
        for (const char* k = rows[r]; *k; k++) {
            char label[8];
            std::snprintf(label, sizeof label, "%c##k%d", *k == ' ' ? '_' : *k, r * 64 + int(k - rows[r]));
            if (k != rows[r]) ImGui::SameLine();
            if (ImGui::Button(label, ImVec2(em * 2.6f, em * 2.2f))) hit = *k;
        }
    }
    return hit;
}

// voice chat (user 2026-12-24): a button beside each name, your own microphone's or that player's voice; a light:
// green talking, dim green its mic on, red muted, grey none; the state in words under it
void DrawMembers(const coop::Session& s, float em) {
    namespace v = coop::voice;
    const ImU32 green = IM_COL32(110, 230, 100, 255), on = IM_COL32(70, 140, 75, 255), red = IM_COL32(235, 80, 70, 255),
                grey = IM_COL32(95, 100, 105, 255);
    const float w = ImGui::GetContentRegionAvail().x, bw = std::min(em * 7.5f, w * 0.42f), h = em * 2;
    for (const auto& m : s.members) {
        std::string name = m.nickname;
        if (m.host) name += "  (HOST)";
        if (m.local) name += "  (YOU)";
        const v::Mic mic = v::MicState();
        const v::Peer peer = v::PeerState(m.player);
        const char* state;
        ImU32 light;
        if (m.local) {
            const bool muted = Opt().coop_mic_muted;
            state = muted ? "your mic is muted" : mic == v::Mic::Off ? "mic off till a player connects"
                  : mic == v::Mic::Live ? "your mic is live" : mic == v::Mic::Talking ? "talking"
                  : mic == v::Mic::Refused ? "the mic isn't allowed: press to ask again, or allow it in the headset's settings"
                  : mic == v::Mic::Asking ? "allow the microphone in the headset's question" : mic == v::Mic::None ? "no microphone found"
                  : "mic starting";
            light = muted || mic == v::Mic::Refused ? red : mic == v::Mic::Talking ? green : mic == v::Mic::Live ? on : grey;
        } else {
            state = peer == v::Peer::Muted ? "muted by you" : peer == v::Peer::Talking ? "talking" : peer == v::Peer::Quiet
                  ? "mic on" : peer == v::Peer::MicOff ? "their mic is off" : "no voice chat (an older version?)";
            light = peer == v::Peer::Muted ? red : peer == v::Peer::Talking ? green : peer == v::Peer::Quiet ? on : grey;
        }
        ImGui::PushID(m.player);
        const char* label = m.local ? (mic == v::Mic::Refused ? "ALLOW MIC" : Opt().coop_mic_muted ? "UNMUTE MIC" : "MUTE MIC")
                                    : (peer == v::Peer::Muted ? "UNMUTE" : "MUTE");
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::BeginDisabled(!m.local && peer == v::Peer::NoVoice);
        if (ImGui::Button(label, ImVec2(bw, h))) {
            if (m.local) v::PressMic();
            else v::SetPeerMuted(m.player, peer != v::Peer::Muted);
        }
        ImGui::EndDisabled();
        const float line = ImGui::GetTextLineHeight(), r = em * 0.32f, x = at.x + bw + em * 0.9f;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddCircleFilled(ImVec2(x, at.y + line * 0.5f), light == green ? r * 1.25f : r, light);
        ImGui::SameLine();
        ImGui::SetCursorScreenPos(ImVec2(x + em * 0.7f, at.y));
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(0);
        ImGui::TextUnformatted(name.c_str());
        ImGui::TextColored(light == green ? ImVec4(0.43f, 0.9f, 0.4f, 1) : light == red ? ImVec4(0.95f, 0.42f, 0.36f, 1)
                                                                       : ImVec4(0.65f, 0.7f, 0.72f, 1.0f), "%s", state);
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        ImGui::PopID();
    }
    auto volume = [&](int by) {
        std::lock_guard<std::recursive_mutex> ui(app::UiLock());
        Opt().coop_voice_volume = uint32_t(std::clamp(int(Opt().coop_voice_volume) + by, 0, 200));
        app::Save();
    };
    if (ImGui::Button("-##voice", ImVec2(h, h))) volume(-10);
    ImGui::SameLine();
    if (ImGui::Button("+##voice", ImVec2(h, h))) volume(10);
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::Text("VOICE VOLUME  %u%%", unsigned(Opt().coop_voice_volume));
}

void DrawPlayers(const coop::Session& s, float em) {
    ImGui::Text("PLAYERS  %d / %d", s.players, s.capacity);
    DrawMembers(s, em);
    // (user 2026-11-27): every player's log kept as it is now, for a problem to look at later
    if (ImGui::Button("SAVE LOGS (ALL PLAYERS)")) coop::SaveAllLogs();
}

}  // namespace

// the co-op page's mission: the game's 8 missions (0x288648 maps them to level ids; each level's name is the
// strings file's FE_LEVELNAME<level>, read from the disc), its difficulty, and what the page asked of the game thread
constexpr int8_t kMissionLevel[8] = {0, 1, 5, 3, 4, 6, 7, 8};
constexpr const char* kMissionName[8] = {"VEBLENSK CITY STREET", "TRENESKA BORDER CROSSING", "NASZRAN TOWN",
                                         "NASZRAN FOUNDRY",      "TIVLIZ ASYLUM",            "VRATSKA DOCKYARD",
                                         "GRAZNEI BRIDGE",       "SPETRINIV GULAG"};
constexpr const char* kDifficultyName[4] = {"EASY", "NORMAL", "HARD", "BLACK OPS"};
std::atomic<int> g_mission{0}, g_difficulty{1};
std::atomic<int> g_ask{0};  // 1 the game's mission select, 2 start the mission, 3 on to Difficulty, 4 on to ONSLAUGHT's
                            // difficulty page, 5 start its pick (g_ons_difficulty)
std::atomic<int> g_ons_difficulty{0};
std::atomic<bool> g_from_level{false};  // a level played since the front end was last here (co-op: back to CO-OP)
// onslaught's difficulties: the waves to win (0 until death), and unlocked once the one before was won
int OnsWaves(int d) { return d == 3 ? 0 : std::clamp(int(Opt().onslaught_waves) / 5 * 5, 5, 25); }
bool OnsUnlocked(int d) { return d == 0 || (Opt().onslaught_won >> (d - 1) & 1u); }
std::string OnsLabel(int d) { return OnsWaves(d) ? std::to_string(OnsWaves(d)) + " WAVES" : std::string("UNLIMITED WAVES"); }
std::atomic<bool> g_onslaught{false};  // CO-OP's MODE
constexpr int kPickRow = 5;            // MISSION's or ARENA's place on the page (menu.cpp kCoopRows)
std::atomic<int> g_arena{0};           // and its ARENA (onslaught::ArenaAt)
std::atomic<bool> g_picking{false};  // the mission select opened from here: its pick comes back, not started

// the title menu's CO-OP page (user 2026-12-09: the panel's functions in the game's own menu, its font and colours,
// every row selectable): a row's value, acted on when stepped. KEYS is the keyboard: left and right pick a key, A types
// it into the field being edited (YOUR NAME or JOIN ADDRESS, A on either starts and ends its editing)
void CoopRow(int row, int step, bool confirm, char (&text)[64]) {
    static const char* const kKeys[] = {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P",
                                        "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z", "0", "1", "2", "3", "4", "5",
                                        "6", "7", "8", "9", ".", ":", "-", "DELETE", "DONE"};
    constexpr int kKeyCount = int(std::size(kKeys));
    static int key = 0, server = 0;
    static int64_t copied_ms = 0;
    auto now_ms = [] {
        return int64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now().time_since_epoch()).count());
    };
    coop::Session s = coop::GetSession();
    LoadAddress();
    const bool hosting = s.running && s.role == coop::Role::Host, joined = (s.running || s.pending) && !hosting;
    auto put = [&](const std::string& v) { std::snprintf(text, sizeof(text), "%s", v.c_str()); };
    switch (row) {
        case 0:  // STATUS
            put(s.error.empty() ? s.status : s.error);
            break;
        case 1:  // YOUR NAME (typed on the panel's keyboard beside the menu: user 2026-12-09, KEYS here didn't work)
            put(s.nickname);
            break;
        case 2:  // KEYS
            if (step && !g_pad) g_pad = 1;  // (nothing being edited: the address)
            if (step && !confirm) key = (key + kKeyCount + step) % kKeyCount;
            if (step && confirm) {
                std::string& field = g_pad == 2 ? g_name_edit : RoomCodes() ? g_code : g_address;
                const std::string k = kKeys[key];
                if (k == "DONE") {
                    if (g_pad == 2) coop::RequestNickname(g_name_edit);
                    g_pad = 0;
                } else if (k == "DELETE") {
                    if (!field.empty()) field.pop_back();
                } else if (g_pad != 2 && RoomCodes()) {
                    g_code = CodeOf(g_code + k);
                } else if (field.size() < (g_pad == 2 ? size_t(coop::kNicknameCharacters) : size_t(40))) {
                    field += g_pad == 2 ? k : std::string(1, char(std::tolower(uint8_t(k[0]))));
                }
            }
            put(g_pad ? kKeys[key] : "-");
            break;
        case 3:  // HOST: start, stop, or leave a game joined
            if (step && hosting) coop::RequestStop();
            else if (step && joined) coop::RequestStop();
            else if (step && RoomCodes()) {
                coop::RequestOnline(coop::Role::Host);
            } else if (step) {
                {
                    std::lock_guard lock(g_lock);
                    g_public.clear();
                }
                coop::RequestStart(coop::Role::Host, {}, uint16_t(Opt().coop_port));
                AskPublicAddress();
            }
            put(hosting ? "STOP HOSTING" : joined ? "LEAVE" : "START HOSTING");
            break;
        case 4: {  // YOUR ADDRESS: A copies it (ROOM CODE: the room's code)
            if (RoomCodes()) {
                const std::string code = hosting && s.online ? ShowCode(s.room_code) : "";
                if (step && !code.empty()) SDL_SetClipboardText(code.c_str()), copied_ms = now_ms();
                put(!hosting ? "-" : code.empty() ? "MAKING THE ROOM..." : now_ms() - copied_ms < 1500 ? "COPIED" : code);
                break;
            }
            std::string pub;
            {
                std::lock_guard lock(g_lock);
                pub = g_public;
            }
            if (hosting && pub.empty() && !g_asking) AskPublicAddress();
            std::string share = hosting && !pub.empty() ? pub + ":" + std::to_string(s.port) : "";
            if (step && !share.empty()) SDL_SetClipboardText(share.c_str()), copied_ms = now_ms();
            put(!hosting ? "-" : share.empty() ? "FINDING..." : now_ms() - copied_ms < 1500 ? "COPIED" : share);
            break;
        }
        case 5:  // JOIN ADDRESS (typed on the panel's keyboard beside the menu; ROOM CODE: the code)
            if (RoomCodes()) put(g_code.empty() ? "-" : ShowCode(g_code));
            else put(g_address.empty() ? "-" : g_address);
            break;
        case 6:  // PASTE ADDRESS
            if (step && RoomCodes()) {
                if (char* clip = SDL_GetClipboardText()) g_code = CodeOf(clip), SDL_free(clip);
            } else if (step) {
                if (char* clip = SDL_GetClipboardText()) {
                    g_address.clear();
                    for (const char* c = clip; *c && g_address.size() < 40; c++)
                        if (std::isalnum(uint8_t(*c)) || *c == '.' || *c == ':' || *c == '-') g_address += *c;
                    SDL_free(clip);
                }
            }
            put("PRESS A");
            break;
        case 7: {  // CONNECT (ROOM CODE: JOIN ROOM)
            if (RoomCodes()) {
                const bool ok = g_code.size() == 8;
                if (step && ok && !s.running && !s.pending) g_pad = 0, coop::RequestOnline(coop::Role::Join, g_code);
                put(!ok ? "TYPE OR PASTE A CODE" : s.running || s.pending ? "-" : "PRESS A");
                break;
            }
            std::string host;
            uint16_t port = 0;
            const bool ok = SplitAddress(g_address, host, port);
            if (step && ok && !s.running && !s.pending) {
                {
                    std::lock_guard<std::recursive_mutex> ui(app::UiLock());
                    Opt().coop_host = g_address;
                    app::Save();
                }
                g_pad = 0;
                coop::RequestStart(coop::Role::Join, host, port);
            }
            put(!ok ? "TYPE OR PASTE AN ADDRESS" : s.running || s.pending ? "-" : "PRESS A");
            break;
        }
        case 8: {  // GAMES ON THIS WI-FI: left and right pick one, A searches or joins it
            const int n = int(s.servers.size());
            if (step && !confirm && n) server = (server + n + step) % n;
            if (step && confirm) {
                if (!n && !s.searching) coop::RequestSearch(uint16_t(Opt().coop_port));
                else if (n && !s.servers[size_t(server % n)].busy) {
                    const auto& sv = s.servers[size_t(server % n)];
                    coop::RequestStart(coop::Role::Join, sv.address, sv.port);
                }
            }
            put(s.searching ? "SEARCHING..." : !n ? "SEARCH" : s.servers[size_t(server % n)].name +
                (s.servers[size_t(server % n)].busy ? " (FULL)" : ""));
            break;
        }
        case 9:  // PORT
            if (step && !confirm)
                Opt().coop_port = uint32_t(std::clamp(int(Opt().coop_port) + step, 1024, 65535));
            put(std::to_string(Opt().coop_port));
            break;
        case 10:  // MISSION, or ONSLAUGHT's ARENA: left and right step through them, A opens the map select
            if (step && confirm) g_ask = 1;
            if (g_onslaught) {
                const int n = onslaught::Arenas();
                if (step && !confirm) g_arena = (g_arena + n + step) % n;
                const onslaught::ArenaSpot a = onslaught::ArenaAt(g_arena);
                put(std::string(a.name) + " - " + a.mission);
                break;
            }
            if (step && !confirm) g_mission = (g_mission + 8 + step) % 8;
            put(kMissionName[g_mission]);
            break;
        case 12:  // MODE
            if (step) g_onslaught = !g_onslaught;
            put(g_onslaught ? "ONSLAUGHT" : "CO-OP CAMPAIGN");
            break;
        case 15:  // ONSLAUGHT's difficulty page: DIFFICULTY, the locked ones shown as such
            if (step) g_ons_difficulty = (g_ons_difficulty + 4 + step) % 4;
            put(std::string(kDifficultyName[g_ons_difficulty]) + (OnsUnlocked(g_ons_difficulty) ? "" : " (LOCKED)"));
            break;
        case 16: {  // YOUR BEST there
            const uint32_t game = R32(layout::kGame);
            int wave = 0, score = 0;
            const bool best = game && onslaught::BestOf(int(G<int8_t>(game + 0x2020C)), onslaught::Section(), g_ons_difficulty, wave, score);
            put(best ? "WAVE " + std::to_string(wave) + ", " + std::to_string(score) : "NONE YET");
            break;
        }
        case 17: {  // PRESS HERE TO START
            const int d = g_ons_difficulty;
            if (!OnsUnlocked(d)) {
                put("WIN " + std::string(kDifficultyName[d - 1]) + " FIRST");
                break;
            }
            if (step && confirm) g_ask = 5;
            put(" ");
            break;
        }
        case 11:  // START MISSION: left and right the difficulty, A starts it (the host's: a partner follows)
            if (joined) {
                put("THE HOST STARTS IT");
                break;
            }
            if (step && !confirm) g_difficulty = (g_difficulty + 4 + step) % 4;
            if (g_onslaught) {
                // (onslaught: its waves after the difficulty, locked till the one before is won)
                const int d = g_difficulty;
                if (!OnsUnlocked(d)) {
                    put(std::string(kDifficultyName[d]) + " - LOCKED");
                    break;
                }
                if (step && confirm) g_ask = 2;
                put(std::string(kDifficultyName[d]) + " - " + OnsLabel(d));
                break;
            }
            if (step && confirm) g_ask = 2;
            put(std::string(kDifficultyName[g_difficulty]) + " - PRESS A");
            break;
        case 23:  // WAVES: 5 to 25 (user 2026-12-29); black ops has no end
            if (step) {
                std::lock_guard<std::recursive_mutex> ui(app::UiLock());
                const int n = std::clamp(int(Opt().onslaught_waves) / 5, 1, 5) - 1;
                Opt().onslaught_waves = uint32_t((n + 5 + (step > 0 ? 1 : -1)) % 5 + 1) * 5;
                app::Save();
            }
            put(std::to_string(OnsWaves(0)) + (OnsWaves(0) < 10 ? " (10 OR MORE UNLOCKS)" : ""));
            break;
        case 24:  // CO-OP's: the difficulty in the campaign, the waves in ONSLAUGHT
            if (joined) { put("THE HOST'S"); break; }
            if (g_onslaught) return CoopRow(23, step, confirm, text);
            if (step) g_difficulty = (g_difficulty + 4 + step) % 4;
            put(kDifficultyName[g_difficulty]);
            break;
        case 22: {  // FIRST WAVE: 1, or 5 on an arena where it's been passed
            const uint32_t game = R32(layout::kGame);
            const int level = game ? int(G<int8_t>(game + 0x2020C)) : -1;
            const bool may = onslaught::PassedFive(level, onslaught::Section());
            if (step && may) onslaught::SetStartWave(onslaught::StartWaveAt() > 1 ? 1 : 5);
            put(!may ? "1 (PASS 5 TO START THERE)" : onslaught::StartWaveAt() > 1 ? "5, WITH $3000" : "1");
            break;
        }
        case 19:  // CONNECTION: DIRECT IP or ROOM CODE (user 2026-12-16), changed while not in a game
            if (step && !s.running && !s.pending) {
                std::lock_guard<std::recursive_mutex> ui(app::UiLock());
                Opt().coop_room_codes = !Opt().coop_room_codes;
                app::Save();
                g_pad = 0;
            }
            put(!RoomCodes() ? "DIRECT IP" : s.online_available ? "ROOM CODE" : "ROOM CODE (NOT IN THIS BUILD)");
            break;
        default:
            break;
    }
}

bool CoopOnslaught() { return g_onslaught; }

// coop_world.cpp, the level's logic tick (game thread): a level is played
void NoteInLevel() { g_from_level = true; }

// the same from the title menu (exit_menu.cpp): once a match over in co-op
bool TakeCoopBack() {
    if (!g_from_level || !coop::Networked()) return false;
    g_from_level = false;
    LOGR("menus: co-op: the match over, back to CO-OP (from the title menu)");
    return true;
}

// exit_menu.cpp's front end tick (the game thread, every page): the CO-OP page's asks served. The mission select is
// reached as the options page's back (its mstrPageBack, then a back); its pick is taken as the Difficulty page comes
// up and the options page loaded as CO-OP again in its place
void CoopMenuTick(X86Context& ctx, uint32_t ui, uint32_t root, const char* page, const char* title_page) {
    const bool options = std::strncmp(page, "OptionsMenuXbox", 15) == 0;
    uint32_t menu = root ? flash::Member(ctx, root, "MyMenu") : 0;
    if (std::strncmp(page, "MissionModeSelect", 17) != 0) arena_select::PageGone();
    if (options && g_ask == 2) {
        g_ask = 0;
        const int m = g_mission;
        const onslaught::ArenaSpot a = onslaught::ArenaAt(g_arena);
        const bool ons = g_onslaught;
        if (ons) onslaught::SetSection(a.section);
        onslaught::SetRequested(ons);
        if (coop::LoadMission(ctx, ons ? a.level : kMissionLevel[m], g_difficulty)) {
            LOGR("menus: co-op START %s: %s, %s", ons ? "ONSLAUGHT" : "MISSION", ons ? a.name : kMissionName[m], kDifficultyName[g_difficulty.load()]);
        } else {
            LOGR("menus: co-op START MISSION refused (the game busy)");
        }
    } else if (options && g_ask == 1 && menu) {
        g_ask = 0;
        g_picking = true;
        if (g_onslaught) arena_select::Open(g_arena);
        flash::Set(ctx, menu, "mstrPageBack", flash::String(ctx, "MissionModeSelect"));
        W32(ui + layout::kMenuInput, layout::kInputBack);
        LOGR("menus: co-op %s select", g_onslaught ? "ARENA: the arena" : "MISSION: the game's mission");
    } else if (g_picking && arena_select::On() && std::strncmp(page, "MissionModeSelect", 17) == 0 && menu) {
        // ONSLAUGHT's ARENA on the map: its pick back to CO-OP
        if (!arena_select::Tick(ctx, ui, root, menu)) return;
        g_picking = false;
        g_arena = arena_select::At();
        arena_select::Closed();
        OptionsFocus(kPickRow);
        LOGR("menus: co-op ARENA picked: %s", onslaught::ArenaAt(g_arena).name);
        OpenTitlePage(title_page, 7);
        flash::Set(ctx, menu, "mstrPageBack", flash::String(ctx, "OptionsMenuXbox"));
        W32(ui + layout::kMenuInput, layout::kInputBack);
    } else if (g_picking && std::strncmp(page, "MissionModeSelect", 17) == 0 && menu && layout::InputTaken(ui) &&
               R32(ui + layout::kMenuInput) == layout::kInputConfirm) {
        // its A: the mission it shows is the pick (the game's, at +0x2020C as it steps), back to CO-OP with it
        g_picking = false;
        const uint32_t game = R32(layout::kGame);
        const int level = game ? int(G<int8_t>(game + 0x2020C)) : -1;
        for (int m = 0; m < 8; m++)
            if (kMissionLevel[m] == level) g_mission = m;
        OptionsFocus(kPickRow);
        LOGR("menus: co-op MISSION picked: level %d, %s", level, kMissionName[g_mission.load()]);
        OpenTitlePage(title_page, 7);
        flash::Set(ctx, menu, "mstrPageBack", flash::String(ctx, "OptionsMenuXbox"));
        W32(ui + layout::kMenuInput, layout::kInputBack);
    } else if (options && g_ask == 5) {
        // its pick: the map picked in the mission select, at that difficulty
        g_ask = 0;
        const uint32_t game = R32(layout::kGame);
        const int level = game ? int(G<int8_t>(game + 0x2020C)) : 0, d = g_ons_difficulty;
        onslaught::SetRequested(true);
        if (coop::LoadMission(ctx, level, d)) LOGR("menus: ONSLAUGHT on level %d, %s, %s", level, kDifficultyName[d], OnsLabel(d).c_str());
        else LOGR("menus: ONSLAUGHT start refused (the game busy)");
    } else if (!g_picking && std::strncmp(page, "MissionModeSelect", 17) == 0 && menu && (arena_select::On() || (g_from_level && !coop::Networked() && onslaught::Requested() && !range::Asked()))) {
        // the title menu's ONSLAUGHT (or back from its game): the page is its arena select
        if (!arena_select::On()) arena_select::Open();
        g_from_level = false;
        arena_select::Tick(ctx, ui, root, menu);
        return;
    } else if (!g_picking && std::strncmp(page, "MissionModeSelect", 17) == 0 && menu && layout::InputTaken(ui) &&
               R32(ui + layout::kMenuInput) == layout::kInputConfirm) {
        onslaught::SetRequested(false);  // LOAD MISSION's pick: the mission (ONSLAUGHT has its own select)
    } else if (g_picking && std::strncmp(page, "blacktitlemenu", 14) == 0) {
        g_picking = false;  // (backed out of the mission select)
    } else if (g_from_level && menu && coop::Networked() && std::strncmp(page, "MissionModeSelect", 17) == 0) {
        // (user 2026-12-10) in co-op, after a match (a mission's end, or quit), each player back to the CO-OP page
        g_from_level = false;
        OpenTitlePage(title_page, 7);
        flash::Set(ctx, menu, "mstrPageBack", flash::String(ctx, "OptionsMenuXbox"));
        W32(ui + layout::kMenuInput, layout::kInputBack);
        LOGR("menus: co-op: the match over, back to CO-OP (from %s)", page);
    }
    if (std::strncmp(page, "OptionsMenuXbox", 15) == 0) g_from_level = false;
}

// under the title menu's CO-OP page (user 2026-12-09: a keyboard under the main menu for addresses, a copy button for
// the address to share, the players connected; two columns, short instructions at the bottom). Left: your address
// and COPY, the join address on a keyboard the pointer types on, PASTE, CONNECT. Right: the players, then how to
// connect
void VrCoopBelowPanel(float em) {
    coop::Session s = coop::GetSession();
    LoadAddress();
    const bool hosting = s.running && s.role == coop::Role::Host, in_game = s.running || s.pending;
    static int64_t copied_ms = 0;
    static int editing = 0;  // the keyboard on: 1 the name, 2 the join address
    static std::string edit;  // what's being typed
    const int64_t now = int64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now().time_since_epoch()).count());
    const ImVec4 gold(1.0f, 0.85f, 0.3f, 1.0f), dim(0.65f, 0.7f, 0.72f, 1.0f);
    const bool codes = RoomCodes();
    ImGui::TextColored(ImVec4(0.6f, 0.9f, 1.0f, 1.0f), "CO-OP  (%s)   %s", codes ? "ROOM CODE" : "DIRECT IP",
                       s.error.empty() ? s.status.c_str() : s.error.c_str());
    ImGui::Separator();
    if (!ImGui::BeginTable("##coopcols", 2, ImGuiTableFlags_BordersInnerV)) return;
    ImGui::TableSetupColumn("##l", ImGuiTableColumnFlags_WidthStretch, 1.15f);
    ImGui::TableSetupColumn("##r", ImGuiTableColumnFlags_WidthStretch, 0.85f);
    ImGui::TableNextColumn();
    {
        const float w = ImGui::GetContentRegionAvail().x;
        // your address, to send to the others
        std::string pub;
        {
            std::lock_guard lock(g_lock);
            pub = g_public;
        }
        if (codes) {
            // ROOM CODE: the room the host made, its code to send (no address, no router)
            const std::string code = hosting && s.online ? ShowCode(s.room_code) : "";
            ImGui::TextUnformatted("YOUR ROOM CODE");
            if (!s.online_available) ImGui::TextColored(gold, "(room codes aren't in this build: use DIRECT IP)");
            else ImGui::TextColored(gold, "%s", !hosting ? "(start hosting to get one)" : code.empty() ? "(making the room...)" : code.c_str());
            ImGui::BeginDisabled(code.empty());
            if (ImGui::Button(now - copied_ms < 1500 ? "COPIED##code" : "COPY##code", ImVec2(w * 0.48f, em * 2)))
                SDL_SetClipboardText(code.c_str()), copied_ms = now;
            ImGui::EndDisabled();
        }
        if (hosting && !codes && pub.empty() && !g_asking) AskPublicAddress();
        const std::string lan = LocalAddress(), port = std::to_string(hosting ? s.port : Opt().coop_port);
        const std::string share = hosting && !pub.empty() ? pub + ":" + port : "";
        if (!codes) {
        ImGui::TextUnformatted("YOUR ADDRESS");
        ImGui::TextColored(gold, "%s", !hosting ? "(start hosting to get it)" : share.empty() ? "(finding it...)" : share.c_str());
        ImGui::BeginDisabled(share.empty());
        if (ImGui::Button(now - copied_ms < 1500 ? "COPIED##share" : "COPY##share", ImVec2(w * 0.48f, em * 2)))
            SDL_SetClipboardText(share.c_str()), copied_ms = now;
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("COPY WI-FI ADDRESS##lan", ImVec2(w * 0.5f, em * 2)) && !lan.empty())
            SDL_SetClipboardText((lan + ":" + port).c_str()), copied_ms = now;
        ImGui::TextColored(dim, "same Wi-Fi: %s:%s", lan.empty() ? "-" : lan.c_str(), port.c_str());
        }
        ImGui::Separator();
        // the name and the join address, each changed on its own (user 2026-12-10): CHANGE opens the keyboard on a
        // copy of it, SAVE writes it (the name to the options and the game's menu's YOUR NAME row), CANCEL leaves it
        const float bw = (w - 8) / 3;
        auto open = [&](int which) {
            editing = which;
            edit = which == 1 ? (s.nickname == "Player" ? std::string() : s.nickname) : codes ? g_code : g_address;
        };
        ImGui::TextUnformatted("YOUR NAME");
        ImGui::TextColored(gold, "%s", editing == 1 ? (edit + "_").c_str() : s.nickname.c_str());
        if (ImGui::Button(editing == 1 ? "CANCEL##nm" : "CHANGE NAME##nm", ImVec2(bw, em * 2)))
            editing == 1 ? (void)(editing = 0) : open(1);
        ImGui::Separator();
        if (codes) {
            // ROOM CODE: the host's code, typed or pasted, then JOIN ROOM
            ImGui::TextUnformatted("JOIN CODE");
            ImGui::TextColored(gold, "%s", editing == 2 ? (ShowCode(edit) + "_").c_str() : g_code.empty() ? "-" : ShowCode(g_code).c_str());
            if (ImGui::Button(editing == 2 ? "CANCEL##cd" : "CHANGE CODE##cd", ImVec2(bw, em * 2)))
                editing == 2 ? (void)(editing = 0) : open(2);
            ImGui::SameLine(0, 4);
            if (ImGui::Button("PASTE##cd", ImVec2(bw, em * 2))) {
                if (char* clip = SDL_GetClipboardText()) {
                    (editing == 2 ? edit : g_code) = CodeOf(clip);
                    SDL_free(clip);
                }
            }
            ImGui::SameLine(0, 4);
            ImGui::BeginDisabled(g_code.size() != 8 || in_game || editing || !s.online_available);
            if (ImGui::Button("JOIN ROOM##cd", ImVec2(bw, em * 2))) {
                g_pad = 0;
                LOGR("coop: JOIN ROOM %s (the panel)", g_code.c_str());
                coop::RequestOnline(coop::Role::Join, g_code);
            }
            ImGui::EndDisabled();
        } else {
        ImGui::TextUnformatted("JOIN ADDRESS");
        ImGui::TextColored(gold, "%s", editing == 2 ? (edit + "_").c_str() : g_address.empty() ? "-" : g_address.c_str());
        if (ImGui::Button(editing == 2 ? "CANCEL##ad" : "CHANGE ADDRESS##ad", ImVec2(bw, em * 2)))
            editing == 2 ? (void)(editing = 0) : open(2);
        ImGui::SameLine(0, 4);
        if (ImGui::Button("PASTE##ad", ImVec2(bw, em * 2))) {
            if (char* clip = SDL_GetClipboardText()) {
                std::string got;
                for (const char* c = clip; *c && got.size() < 40; c++)
                    if (std::isalnum(uint8_t(*c)) || *c == '.' || *c == ':' || *c == '-') got += *c;
                SDL_free(clip);
                if (editing == 2) edit = got;
                else g_address = got;
            }
        }
        ImGui::SameLine(0, 4);
        std::string host;
        uint16_t jport = 0;
        const bool ok = SplitAddress(g_address, host, jport);
        ImGui::BeginDisabled(!ok || in_game || editing);
        if (ImGui::Button("CONNECT##ad", ImVec2(bw, em * 2))) {
            {
                std::lock_guard<std::recursive_mutex> ui(app::UiLock());
                Opt().coop_host = g_address;
                app::Save();
            }
            g_pad = 0;
            LOGR("coop: CONNECT to %s (the panel)", g_address.c_str());
            coop::RequestStart(coop::Role::Join, host, jport);
        }
        ImGui::EndDisabled();
        }
        if (editing) {
            ImGui::Separator();
            const bool naming = editing == 1;
            const size_t most = naming ? size_t(coop::kNicknameCharacters) : codes ? size_t(8) : size_t(40);
            static const char* const kRows[] = {"1234567890", "qwertyuiop", "asdfghjkl:", "zxcvbnm.-"};
            const float key = std::min(w / 10.4f, em * 2.6f);
            for (int r = 0; r < 4; r++) {
                for (const char* k = kRows[r]; *k; k++) {
                    char label[16];
                    std::snprintf(label, sizeof label, "%c##ck%d", char(std::toupper(uint8_t(*k))), r * 16 + int(k - kRows[r]));
                    if (k != kRows[r]) ImGui::SameLine(0, 2);
                    if (ImGui::Button(label, ImVec2(key, em * 2)) && edit.size() < most) {
                        if (codes && !naming) edit = CodeOf(edit + *k);  // (the code's letters alone)
                        else edit += naming ? char(std::toupper(uint8_t(*k))) : *k;
                    }
                }
            }
            if (ImGui::Button("DELETE##ck", ImVec2(bw, em * 2)) && !edit.empty()) edit.pop_back();
            ImGui::SameLine(0, 4);
            if (ImGui::Button("CLEAR##ck", ImVec2(bw, em * 2))) edit.clear();
            ImGui::SameLine(0, 4);
            ImGui::BeginDisabled(naming && edit.empty());
            if (ImGui::Button(naming ? "SAVE NAME##ck" : codes ? "SAVE CODE##ck" : "SAVE ADDRESS##ck", ImVec2(bw, em * 2))) {
                if (naming) {
                    coop::RequestNickname(edit);
                    LOGR("coop: name changed to %s (the panel)", edit.c_str());
                } else if (codes) {
                    g_code = CodeOf(edit);
                } else {
                    g_address = edit;
                    std::lock_guard<std::recursive_mutex> ui(app::UiLock());
                    Opt().coop_host = g_address;
                    app::Save();
                    LOGR("coop: join address set to %s (the panel)", g_address.c_str());
                }
                editing = 0;
            }
            ImGui::EndDisabled();
        }
    }
    ImGui::TableNextColumn();
    {
        ImGui::Text("PLAYERS  %d / %d", in_game ? s.players : 0, s.capacity);
        if (!in_game) ImGui::TextColored(dim, "not connected");
        else DrawMembers(s, em);
        if (in_game && ImGui::Button("SAVE LOGS (ALL PLAYERS)")) coop::SaveAllLogs();
        ImGui::Separator();
        ImGui::TextUnformatted("HOW TO CONNECT");
        ImGui::PushTextWrapPos(0);
        if (codes) {
            ImGui::TextColored(dim, "1. One player hosts: HOST in the menu to the left. A room code shows: COPY it and send it to the others.");
            ImGui::TextColored(dim, "2. The others type or PASTE it under JOIN CODE and press JOIN ROOM.");
            ImGui::TextColored(dim, "3. Works over any internet connection: no router setup, no addresses.");
            ImGui::TextColored(dim, "4. Everyone needs a build from the same disc. Quest, PCVR and Steam Frame can play together.");
            ImGui::TextColored(dim, "5. The host picks the mission and starts it; everyone follows.");
        } else {
        ImGui::TextColored(dim, "1. One player hosts: HOST in the menu to the left, then COPY and send the address to the others.");
        ImGui::TextColored(dim, "2. The others type or PASTE it under JOIN ADDRESS and press CONNECT.");
        ImGui::TextColored(dim, "3. Same Wi-Fi: use the Wi-Fi address, or GAMES ON THIS WI-FI in the menu to the left.");
        ImGui::TextColored(dim, "4. Over the internet the host forwards UDP port %u on the router to the host's headset.",
                           unsigned(Opt().coop_port));
        ImGui::TextColored(dim, "5. The host picks the mission and starts it; everyone follows.");
        }
        ImGui::PopTextWrapPos();
    }
    ImGui::EndTable();
}

void VrCoopTab(float em) {
    coop::Session s = coop::GetSession();
    const float w = ImGui::GetContentRegionAvail().x;
    LoadAddress();
    ImGui::TextColored(ImVec4(0.6f, 0.9f, 1.0f, 1.0f), "%s", s.status.c_str());
    if (!s.error.empty()) ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.4f, 1.0f), "%s", s.error.c_str());
    ImGui::Separator();

    // the name
    ImGui::Text("YOUR NAME: %s", s.nickname.c_str());
    ImGui::SameLine();
    if (ImGui::Button(g_pad == 2 ? "DONE##name" : "CHANGE##name")) {
        if (g_pad == 2) {
            coop::RequestNickname(g_name_edit);
            g_pad = 0;
        } else {
            g_name_edit = s.nickname == "Player" ? "" : s.nickname;
            g_pad = 2;
        }
    }
    if (g_pad == 2) {
        ImGui::Text("> %s_", g_name_edit.c_str());
        static const char* const kLetters[] = {"1234567890", "QWERTYUIOP", "ASDFGHJKL-", "ZXCVBNM <"};
        char k = Pad(kLetters, 4, em);
        if (k == '<') {
            if (!g_name_edit.empty()) g_name_edit.pop_back();
        } else if (k && g_name_edit.size() < size_t(coop::kNicknameCharacters)) {
            g_name_edit += k;
        }
        return;
    }
    ImGui::Separator();

    if (s.running && s.role == coop::Role::Host) {
        // hosting: the address to share
        std::string pub;
        {
            std::lock_guard lock(g_lock);
            pub = g_public;
        }
        if (pub.empty() && !g_asking) AskPublicAddress();
        std::string share = pub.empty() ? "" : pub + ":" + std::to_string(s.port);
        ImGui::TextUnformatted("SHARE THIS WITH YOUR PARTNERS:");
        ImGui::SetWindowFontScale(1.5f);
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), "%s", share.empty() ? "(finding your address...)" : share.c_str());
        ImGui::SetWindowFontScale(1.0f);
        ImGui::BeginDisabled(share.empty());
        if (Wide("COPY ADDRESS", w * 0.48f)) SDL_SetClipboardText(share.c_str());
        ImGui::EndDisabled();
        ImGui::SameLine();
        std::string lan = LocalAddress();
        ImGui::TextDisabled("same Wi-Fi: %s:%u", lan.c_str(), unsigned(s.port));
        ImGui::TextDisabled("(over the internet: UDP port %u forwarded to this headset)", unsigned(s.port));
        ImGui::Separator();
        DrawPlayers(s, em);
        ImGui::Separator();
        if (Wide("STOP HOSTING", w)) coop::RequestStop();
        return;
    }
    if (s.running || s.pending) {
        // joined, or on the way
        DrawPlayers(s, em);
        ImGui::Separator();
        if (Wide("LEAVE", w)) coop::RequestStop();
        return;
    }

    // not in a game: host, or join
    if (Wide("HOST A GAME", w)) {
        {
            std::lock_guard lock(g_lock);
            g_public.clear();
        }
        coop::RequestStart(coop::Role::Host, {}, uint16_t(Opt().coop_port));
        AskPublicAddress();
    }
    ImGui::Separator();
    ImGui::TextUnformatted("JOIN A GAME:");
    ImGui::Text("> %s%s", g_address.c_str(), g_pad == 1 ? "_" : "");
    if (Wide("PASTE", w * 0.32f)) {
        if (char* clip = SDL_GetClipboardText()) {
            g_address.clear();
            for (const char* c = clip; *c && g_address.size() < 40; c++)
                if ((*c >= '0' && *c <= '9') || *c == '.' || *c == ':' || (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || *c == '-')
                    g_address += *c;
            SDL_free(clip);
        }
    }
    ImGui::SameLine();
    if (Wide(g_pad == 1 ? "HIDE KEYS" : "TYPE IT", w * 0.32f)) g_pad = g_pad == 1 ? 0 : 1;
    ImGui::SameLine();
    std::string host;
    uint16_t port = 0;
    bool ok = SplitAddress(g_address, host, port);
    ImGui::BeginDisabled(!ok);
    if (Wide("CONNECT", w * 0.32f)) {
        {
            std::lock_guard<std::recursive_mutex> ui(app::UiLock());
            Opt().coop_host = g_address;
            app::Save();
        }
        g_pad = 0;
        coop::RequestStart(coop::Role::Join, host, port);
    }
    ImGui::EndDisabled();
    if (g_pad == 1) {
        static const char* const kDigits[] = {"123", "456", "789", ".0:", "<"};
        char k = Pad(kDigits, 5, em);
        if (k == '<') {
            if (!g_address.empty()) g_address.pop_back();
        } else if (k && g_address.size() < 40) {
            g_address += k;
        }
    }
    ImGui::Separator();
    ImGui::BeginDisabled(s.searching);
    if (Wide(s.searching ? "SEARCHING..." : "FIND GAMES ON THIS WI-FI", w)) coop::RequestSearch(uint16_t(Opt().coop_port));
    ImGui::EndDisabled();
    for (size_t i = 0; i < s.servers.size(); i++) {
        const auto& sv = s.servers[i];
        char label[160];
        std::snprintf(label, sizeof label, "JOIN %s  (%s)%s##sv%zu", sv.name.c_str(), sv.address.c_str(),
                      sv.busy ? "  FULL" : "", i);
        ImGui::BeginDisabled(sv.busy);
        if (Wide(label, w)) coop::RequestStart(coop::Role::Join, sv.address, sv.port);
        ImGui::EndDisabled();
    }
    ImGui::Separator();
    // the options that make sense here: the port (the host's, forwarded on its router)
    ImGui::Text("PORT: %u", unsigned(Opt().coop_port));
    ImGui::SameLine();
    if (ImGui::Button("-##port")) Opt().coop_port = Opt().coop_port > 1024 ? Opt().coop_port - 1 : 1024;
    ImGui::SameLine();
    if (ImGui::Button("+##port")) Opt().coop_port = Opt().coop_port < 65535 ? Opt().coop_port + 1 : 65535;
    ImGui::SameLine();
    if (ImGui::Button("DEFAULT##port")) Opt().coop_port = 45410;
}

}  // namespace game
