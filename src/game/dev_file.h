#pragma once
// a dev marker file that tests put there and take away while the game runs, looked for twice a second: looked for every
// frame, these took the game's thread and the renderer's each half a millisecond
#include <chrono>
#include <filesystem>
#include <unordered_map>
#include "app/app.h"

namespace game {

inline bool DevFile(const char* name) {  // (a literal: known by its address)
    struct Seen {
        std::chrono::steady_clock::time_point next{};
        bool there = false;
    };
    thread_local std::unordered_map<const char*, Seen> seen;
    Seen& s = seen[name];
    const auto now = std::chrono::steady_clock::now();
    if (now >= s.next) {
        std::error_code ec;
        s.there = std::filesystem::exists(app::ExeDir() / name, ec), s.next = now + std::chrono::milliseconds(500);
    }
    return s.there;
}

}  // namespace game
