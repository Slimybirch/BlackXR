#pragma once
// where the render thread's frames go: each long one in the log ("hitch:") with what it waited on, and every 5 s how
// the frames spread, not only their average. A Scope is two reads of the clock, around waits and things made, never a
// plain draw. The render thread's only, but for the title's part (g_title_)
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <vector>

namespace perf {

// kGame: no batch of the game's to draw. The rest the renderer's: things made, and its waits
enum Cause { kGame, kGpu, kWaitFrame, kEndFrame, kSwapchain, kReadBack, kShader, kPipeline, kTexture, kHd, kRemake, kSaveCache, kCauses };
inline constexpr const char* kCauseName[kCauses] = {"no batch", "gpu fence", "xrWaitFrame", "xrEndFrame", "swapchain", "read-back", "shaders",
                                                    "pipelines", "textures", "hd textures", "targets remade", "cache saved"};

using Clock = std::chrono::steady_clock;
inline double Ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }

inline double g_cause[kCauses];     // this frame's, ms
inline uint32_t g_cause_n[kCauses];
inline uint64_t g_upload_bytes = 0;  // textures', this frame

struct Scope {
    Cause c;
    Clock::time_point t = Clock::now();
    explicit Scope(Cause cause) : c(cause) {}
    ~Scope() { g_cause[c] += Ms(Clock::now() - t), g_cause_n[c]++; }
    Scope(const Scope&) = delete;
};

// the title's thread, each present: its frame, us (all of it, its cpu, its wait for the renderer)
inline std::atomic<uint32_t> g_title_all{0}, g_title_cpu{0}, g_title_wait{0};

// one kind of time over the window, for its percentiles
struct Spread {
    std::vector<float> v;
    float At(double p) {
        if (v.empty()) return 0;
        size_t i = std::min(v.size() - 1, size_t(p * double(v.size())));
        std::nth_element(v.begin(), v.begin() + ptrdiff_t(i), v.end());
        return v[i];
    }
};

}  // namespace perf
