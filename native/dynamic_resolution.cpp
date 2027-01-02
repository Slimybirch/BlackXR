// The render resolution following the frame rate (issue #66): each second of play is measured, a second under the
// target lowers the resolution at once by what it would take to reach it, and the target held for the hold time raises
// it a step. A step that brings the drop straight back is not tried again for a while, so a frame rate held at its cap
// does not swing between two resolutions. Every change costs the renderer a wait and its targets made again
// (vulkan.cpp's ApplySettings), hence a second's measure at least between changes
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <filesystem>
#include <fstream>
#include <string>

#include <SDL3/SDL.h>
#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif

#include "app/app.h"
#include "common/menu.h"
#include "common/options.h"
#include "core/log.h"
#include "host.h"
#include "xr.h"

namespace dynres {

namespace {

using clock = std::chrono::steady_clock;

constexpr auto kWindow = std::chrono::seconds(1);            // one measure
constexpr auto kHitch = std::chrono::milliseconds(250);      // a frame this long is a load or a pause: no measure
constexpr auto kSettle = std::chrono::milliseconds(500);     // after a change, its own hitch is not measured
constexpr auto kCeilingFor = std::chrono::seconds(30);       // a failed step up is not tried again this long
// by the measures (the Quest's fights, 2026-12-23: 75% and 70% in turns every 2 to 12 s, 20 times in 7 minutes, a hitch
// each): a step up that lasted under kFailedIn failed, and each failure doubles the time before the next
constexpr auto kFailedIn = std::chrono::seconds(20);
constexpr auto kCeilingMax = std::chrono::seconds(240);
constexpr uint32_t kStep = 5;                                // percent, as the RENDER RESOLUTION row steps
constexpr float kLow = 0.92f;   // of the target: under this the resolution goes down
constexpr float kHeld = 0.98f;  // and at this the target is held

std::atomic<bool> g_battery{false};
std::atomic<uint32_t> g_percent{0};  // 0 until play starts it, then the resolution in use

// the vulkan thread's own
clock::time_point g_start, g_last, g_changed, g_ceiling_until;
uint32_t g_frames = 0;
std::chrono::seconds g_ceiling_for = kCeilingFor;
uint32_t g_ceiling = 0;  // a step up to this or past it brought the drop back
bool g_raised = false;   // the last change was up
// the gpu's ms in each of the last seconds at this resolution: a step up fits the worst of them (user's logs 2026-12-31:
// raised in a lull, lowered 4 to 10 s after)
constexpr size_t kLook = 8;
std::deque<float> g_gpu;

uint32_t Floor(uint32_t p) { return p / kStep * kStep; }

void Restart(clock::time_point now) {
    g_start = now;
    g_frames = 0;
}

void Change(uint32_t to, bool up, clock::time_point now) {
    LOGR("dynres: %u%% -> %u%%", g_percent.load(), to);
    g_percent = to;
    g_gpu.clear();
    g_raised = up;
    g_changed = now;
    Restart(now + kSettle);
}

}  // namespace

// in vr (blackquest, user 2026-12-07: 29-44 fps in a big fight): on by IN HEAVY FIGHTS, aiming at the headset's own
// refresh rate, never above RENDER RESOLUTION (the quiet scenes look as chosen), down to the minimum
bool Vr() { return xr::Active() && game::Opt().vr_dynamic_res; }
// dev_dynres there at the start: the resolution swung every 2 s through 100, 82, 94 and 88% of RENDER RESOLUTION, to test
bool Swing() {
    static const bool dev = std::filesystem::exists(app::ExeDir() / "dev_dynres");
    return dev;
}
bool On() { return game::Opt().dynamic_resolution || Vr() || Swing(); }
// in vr no lower than 80% of RENDER RESOLUTION, a step at a time (user 2026-12-07: down to 40% it looked terrible)
uint32_t VrFloor(uint32_t base) { return std::min(base, (base * 4 / 5 + kStep - 1) / kStep * kStep); }

bool OnBattery() { return g_battery; }

// what the resolution may be at most: in vr on the battery a tenth under RENDER RESOLUTION (user 2026-12-31). The Quest 3's
// gpu stops at 545 MHz there, 640 with a charger in: a tenth fewer pixels each way is about what that costs
uint32_t Base() {
    const uint32_t p = app::Get().render_percent;
    return Vr() && g_battery ? std::max(uint32_t(std::lround(float(p) * 0.9f / float(kStep))) * kStep, std::min(p, 20u)) : p;
}

// every 5 s, two looks alike before it counts: a plug that's knocked doesn't change the picture twice.
// dev_battery: 1 or 0 in it, read each time, taken for the battery's word
void PowerPoll() {
    static clock::time_point next{};
    const auto now = clock::now();
    if (now < next) return;
    next = now + std::chrono::seconds(5);
    bool on = false;
#ifdef __ANDROID__
    static const bool quest3 = [] {
        char model[PROP_VALUE_MAX] = {};
        __system_property_get("ro.product.model", model);
        return std::string(model).rfind("Quest 3", 0) == 0;
    }();
    on = quest3 && SDL_GetPowerInfo(nullptr, nullptr) == SDL_POWERSTATE_ON_BATTERY;
#endif
    int dev = 0;
    if (std::ifstream f(app::ExeDir() / "dev_battery"); f >> dev) on = dev != 0;
    static bool last = false, first = true;
    const bool sure = first || on == last;
    first = false, last = on;
    if (!sure || on == g_battery) return;
    g_battery = on;
    LOGR("dynres: %s: %u%% at most", on ? "on the battery" : "charging", Base());
}

// the percent at which a cost of ms, measured at p, comes to budget: a fifth of it doesn't go with the pixels (the last
// step to the headset's own size, the small targets)
float Fit(uint32_t p, float ms, float budget) {
    return float(p) * std::sqrt(std::max(budget / std::max(ms, 0.1f) - 0.2f, 0.0f) / 0.8f);
}

uint32_t Percent() {
    const game::Options& o = game::Opt();
    uint32_t base = Base();
    if (!On()) return base;
    if (Swing()) {
        static constexpr uint32_t kOf[4] = {100, 82, 94, 88};
        return base * kOf[std::chrono::duration_cast<std::chrono::seconds>(clock::now().time_since_epoch()).count() / 2 % 4] / 100;
    }
    uint32_t lo = std::min(o.dynamic_min_percent, o.dynamic_max_percent), hi = o.dynamic_max_percent;
    if (Vr()) hi = base, lo = VrFloor(base);
    uint32_t p = g_percent;
    return std::clamp(p ? p : base, lo, hi);
}

void Frame() {
    const game::Options& o = game::Opt();
    auto now = clock::now();
    auto since = now - g_last;
    g_last = now;
    if (!On() || Swing()) {
        g_percent = 0;
        return;
    }
    uint32_t p = Percent();
    if (!g_percent) {
        g_percent = p;
        g_changed = now;
        Restart(now);
    }
    // the headset's own menu, message or boundary over the game: it slows the frames then, whatever they cost (the user's
    // run, 2026-12-27: 28 fps for 6 s with the gpu at 12 ms, and the resolution lowered for it). Not measured, nor just after
    if (Vr() && !xr::Focused()) Restart(now + kSettle);
    // the panel open, or a frame that waited on a load or the background: no measure of the game's frame rate
    if (app::MenuOpen() || since > kHitch || now < g_start) {
        Restart(std::max(now, g_start));
        return;
    }
    g_frames++;
    auto el = now - g_start;
    if (el < kWindow) return;
    float fps = float(g_frames) / std::chrono::duration<float>(el).count();
    Restart(now);
    // the Quest's (user 2026-12-23: "smooth as butter and pretty"): what's late decides. The gpu late: the resolution
    // that fits, in one step (each step remakes the targets, a hitch). The cpu late: the resolution kept, it wouldn't help
    float gpu = 0, cpu = 0;
    const bool measured = perf::Governed() && Vr() && perf::Take(gpu, cpu);
    const float period = xr::DisplayHz() > 0 ? 1000.0f / xr::DisplayHz() : 0;
    if (measured) {
        g_gpu.push_back(gpu);
        if (g_gpu.size() > kLook) g_gpu.pop_front();
    }
    const bool gpu_late = !measured || gpu > period * 0.80f;
    // short with neither late: a load or a hitch, nothing here helps it (the Quest's first fight, 2026-12-23: one while the
    // mission loaded, the gpu idle for 64% of the frame)
    const bool cpu_late = !measured || cpu > period * 0.75f;
    if (measured && !gpu_late && !cpu_late && fps < xr::DisplayHz() * kLow) return;
    float target = Vr() ? xr::DisplayHz() : float(std::max(o.dynamic_target_fps, 1u));
    uint32_t lo = std::min(o.dynamic_min_percent, o.dynamic_max_percent), hi = o.dynamic_max_percent;
    if (Vr()) hi = Base(), lo = VrFloor(hi);
    if (fps < target * kLow) {
        if (p <= lo || !gpu_late) return;
        // the cost goes with the pixels, the square of the percent
        uint32_t to = Floor(uint32_t(float(p) * std::sqrt(fps / target)));
        if (measured) to = Floor(uint32_t(std::min(Fit(p, gpu, period * 0.86f), 1000.0f)));
        else if (Vr()) to = p - kStep;  // (gently: a step a second)
        to = std::clamp(std::min(to, p - kStep), lo, hi);
        // a step up that the drop followed straight away: that resolution is too much for now
        if (g_raised && now - g_changed < (measured ? kFailedIn : kWindow * 3)) {
            g_ceiling = p;
            if (measured && now - g_ceiling_until > kCeilingMax) g_ceiling_for = kCeilingFor;  // (long since the last)
            g_ceiling_until = now + g_ceiling_for;
            if (measured) g_ceiling_for = std::min(g_ceiling_for * 2, kCeilingMax);
        }
        Change(to, false, now);
        return;
    }
    if (fps < target * kHeld || p >= hi) return;
    if (now - g_changed < std::chrono::seconds(std::max(o.dynamic_hold, 1u))) return;
    uint32_t to = std::min(p + kStep, hi);
    // (only where the pixels it adds fit too: no trying it out in the player's eyes; and all that fits at once)
    if (measured) {
        if (g_gpu.size() < kLook) return;
        const float fit = std::min(Fit(p, *std::max_element(g_gpu.begin(), g_gpu.end()), period * 0.84f), 1000.0f);
        if (fit < float(to)) return;
        to = std::clamp(Floor(uint32_t(fit)), to, hi);
        if (now < g_ceiling_until && to >= g_ceiling && g_ceiling > p + kStep) to = Floor(g_ceiling - 1);
    }
    if (now < g_ceiling_until && to >= g_ceiling) return;
    Change(to, true, now);
}

}  // namespace dynres
