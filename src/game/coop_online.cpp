// co-op's room codes: epic online services through the add-on beside the game (coop_eos_abi.h; built apart in
// eos_plugin/ from the co-op mod's transport, black-seamless-coop, MIT; the sdk and the product's ids never in this
// source), loaded at run time. without it ROOM CODE says so and DIRECT IP works as ever
#include "game/coop_online.h"
#include "game/coop.h"
#include "game/coop_eos_abi.h"

#include <filesystem>
#include <string>

#include <SDL3/SDL.h>

#include "app/app.h"
#include "core/log.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace coop::online {
namespace {

struct Api {
    bxe_start_fn start = nullptr;
    bxe_void_fn stop = nullptr, tick = nullptr;
    bxe_int_fn pumping = nullptr, active = nullptr;
    bxe_partner_fn partner = nullptr;
    bxe_text_fn text = nullptr;
    bxe_send_fn send = nullptr;
    bxe_receive_fn receive = nullptr;
    bxe_name_fn name = nullptr;
} g_api;
bool g_tried = false, g_ok = false;
std::string g_why = "ROOM CODES AREN'T IN THIS BUILD";

void Log(const char* line) { LOGR("coop online: %s", line); }

// the add-on: android's from the apk's libraries; a pc's beside the exe (epic's own library beside it too)
bool Load() {
    if (g_tried) return g_ok;
    g_tried = true;
#if defined(_WIN32)
    const char* base = SDL_GetBasePath();
    const std::filesystem::path path = std::filesystem::path(base ? base : "") / "blackxr_eos.dll";
    // (its own folder searched for its dependencies: EOSSDK-Win64-Shipping.dll)
    HMODULE h = LoadLibraryExW(path.wstring().c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    auto sym = [&](const char* n) { return reinterpret_cast<void*>(GetProcAddress(h, n)); };
#else
#if defined(__ANDROID__)
    void* h = dlopen("libblackxr_eos.so", RTLD_NOW);
#else
    const char* base = SDL_GetBasePath();
    void* h = dlopen((std::string(base ? base : "") + "libblackxr_eos.so").c_str(), RTLD_NOW);
#endif
    auto sym = [&](const char* n) { return dlsym(h, n); };
#endif
    if (!h) {
        LOGR("coop online: no room codes add-on (blackxr_eos): DIRECT IP only");
        return false;
    }
    auto version = reinterpret_cast<bxe_version_fn>(sym("bxe_version"));
    if (!version || version() != BXE_VERSION) {
        g_why = "THE ROOM CODES ADD-ON IS FROM ANOTHER VERSION";
        LOGR("coop online: the add-on's version %d, not %d", version ? version() : -1, BXE_VERSION);
        return false;
    }
    g_api.start = reinterpret_cast<bxe_start_fn>(sym("bxe_start"));
    g_api.stop = reinterpret_cast<bxe_void_fn>(sym("bxe_stop"));
    g_api.tick = reinterpret_cast<bxe_void_fn>(sym("bxe_tick"));
    g_api.pumping = reinterpret_cast<bxe_int_fn>(sym("bxe_pumping"));
    g_api.active = reinterpret_cast<bxe_int_fn>(sym("bxe_active"));
    g_api.partner = reinterpret_cast<bxe_partner_fn>(sym("bxe_partner"));
    g_api.text = reinterpret_cast<bxe_text_fn>(sym("bxe_text"));
    g_api.send = reinterpret_cast<bxe_send_fn>(sym("bxe_send"));
    g_api.receive = reinterpret_cast<bxe_receive_fn>(sym("bxe_receive"));
    g_api.name = reinterpret_cast<bxe_name_fn>(sym("bxe_peer_name"));
    g_ok = g_api.start && g_api.stop && g_api.tick && g_api.pumping && g_api.active && g_api.partner && g_api.text &&
           g_api.send && g_api.receive && g_api.name;
    LOGR("coop online: room codes add-on %s", g_ok ? "loaded" : "incomplete");
    return g_ok;
}

std::string Text(int which) {
    char b[512] = {};
    g_api.text(which, b, int(sizeof b));
    return b;
}

}  // namespace

bool Built() { return Load(); }

bool Start(bool host, const std::string& code, const std::string& build) {
    if (!Load()) return false;
    // (the sign-in kept per copy: a second copy on one pc, --instance, is another player)
    const std::filesystem::path cache =
        app::ExeDir() / ("hdd" + (app::Instance() ? std::to_string(app::Instance()) : std::string{})) / "eos";
    std::string name = GetSession().nickname;
    if (name.empty()) name = "Player";
    return g_api.start(host, code.c_str(), build.c_str(), name.c_str(), cache.string().c_str(), kMaxPlayers, Log) != 0;
}

void Stop() {
    if (g_ok) g_api.stop();
}
void Tick() {
    if (g_ok) g_api.tick();
}
bool Pumping() { return g_ok && g_api.pumping(); }
bool Active() { return g_ok && g_api.active(); }
net::Peer Partner() { return {0, 0, g_ok ? g_api.partner() : 0}; }
std::string Code() { return g_ok ? Text(BXE_TEXT_CODE) : std::string{}; }
std::string Status() { return g_ok ? Text(BXE_TEXT_STATUS) : g_why; }
std::string Error() { return g_ok ? Text(BXE_TEXT_ERROR) : g_why; }
bool Send(uint64_t peer, const void* data, int bytes) { return g_ok && g_api.send(peer, data, bytes); }

int Receive(net::Peer& peer, void* data, int cap) {
    if (!g_ok) return -1;
    uint64_t id = 0;
    const int n = g_api.receive(&id, data, cap);
    if (n >= 0) peer = {0, 0, id};
    return n;
}

std::string PeerName(uint64_t peer) {
    if (!g_ok) return "EOS";
    char b[128] = {};
    g_api.name(peer, b, int(sizeof b));
    return b;
}

}  // namespace coop::online
