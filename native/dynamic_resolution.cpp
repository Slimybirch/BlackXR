// The render resolution following the frame rate (issue #66): each second of play is measured, a second under the
// target lowers the resolution at once by what it would take to reach it, and the target held for the hold time raises
// it a step. A step that brings the drop straight back is not tried again for a while, so a frame rate held at its cap
// does not swing between two resolutions. Every change costs the renderer a wait and its targets made again
// (vulkan.cpp's ApplySettings), hence a second's measure at least between changes
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>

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
constexpr uint32_t kStep = 5;                                // percent, as the RENDER RESOLUTION row steps
constexpr float kLow = 0.92f;   // of the target: under this the resolution goes down
constexpr float kHeld = 0.98f;  // and at this the target is held

std::atomic<uint32_t> g_percent{0};  // 0 until play starts it, then the resolution in use

// the vulkan thread's own
clock::time_point g_start, g_last, g_changed, g_ceiling_until;
uint32_t g_frames = 0;
uint32_t g_ceiling = 0;  // a step up to this or past it brought the drop back
bool g_raised = false;   // the last change was up

uint32_t Floor(uint32_t p) { return p / kStep * kStep; }

void Restart(clock::time_point now) {
    g_start = now;
    g_frames = 0;
}

void Change(uint32_t to, bool up, clock::time_point now) {
    LOGR("dynres: %u%% -> %u%%", g_percent.load(), to);
    g_percent = to;
    g_raised = up;
    g_changed = now;
    Restart(now + kSettle);
}

}  // namespace

// in vr (blackquest, user 2026-12-07: 29-44 fps in a big fight): on by IN HEAVY FIGHTS, aiming at the headset's own
// refresh rate, never above RENDER RESOLUTION (the quiet scenes look as chosen), down to the minimum
bool Vr() { return xr::Active() && game::Opt().vr_dynamic_res; }
bool On() { return game::Opt().dynamic_resolution || Vr(); }
// the eyes in turns (vr, EYES DRAWN): on when a second at the lowest resolution still falls short of the rate; off
// again once the headset waited on us over kAltBackShare of each frame for kAltBackFor in a row (both eyes, twice the
// work, then fit), and not back on for kAltCooldown after (a scene at the edge doesn't flip each second)
std::atomic<bool> g_alt{false};
constexpr float kAltBackShare = 0.55f;
constexpr int kAltBackFor = 3;
constexpr auto kAltCooldown = std::chrono::seconds(4);
int g_alt_easy = 0;
clock::time_point g_alt_left;
// (user 2026-12-18: steady it; the quest log flipped turns/both every 3-8 s, a hitch each time) Black-VR's ceiling
// (MIT): both eyes again that fell short within kAltFailedIn isn't tried for g_alt_backoff, doubled each time it fails
// again up to kAltBackoffMax, back to kAltBackoffMin once both eyes held for kAltSettled
constexpr auto kAltFailedIn = std::chrono::seconds(8), kAltSettled = std::chrono::seconds(60);
constexpr auto kAltBackoffMin = std::chrono::seconds(30), kAltBackoffMax = std::chrono::seconds(240);
clock::duration g_alt_backoff = kAltBackoffMin;
clock::time_point g_alt_hold_until;
bool AltEyes() { return g_alt.load(std::memory_order_relaxed); }

// in vr no lower than 80% of RENDER RESOLUTION, a step at a time (user 2026-12-07: down to 40% it looked terrible)
uint32_t VrFloor(uint32_t base) { return std::min(base, (base * 4 / 5 + kStep - 1) / kStep * kStep); }

// the percent at which a cost of ms, measured at p, comes to budget: a fifth of it doesn't go with the pixels (the last
// step to the headset's own size, the small targets)
float Fit(uint32_t p, float ms, float budget) {
    return float(p) * std::sqrt(std::max(budget / std::max(ms, 0.1f) - 0.2f, 0.0f) / 0.8f);
}
int g_alt_short = 0;  // seconds in a row that only the eyes in turns would help

uint32_t Percent() {
    const game::Options& o = game::Opt();
    uint32_t base = app::Get().render_percent;
    if (!On()) return base;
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
    if (!On()) {
        g_percent = 0;
        return;
    }
    uint32_t p = Percent();
    if (!g_percent) {
        g_percent = p;
        g_changed = now;
        Restart(now);
    }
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
    const float both = 1 + 0.9f * (2 / perf::EyesDrawn() - 1);  // both eyes' cost over the measured one (1.9 with one)
    const float period = xr::DisplayHz() > 0 ? 1000.0f / xr::DisplayHz() : 0;
    const bool gpu_late = !measured || gpu > period * 0.80f;
    // short with neither late: a load or a hitch, nothing here helps it (the Quest's first fight, 2026-12-23: one while the
    // mission loaded, the gpu idle for 64% of the frame, put the eyes in turns for all of it)
    const bool cpu_late = !measured || cpu > period * 0.75f;
    if (measured && !gpu_late && !cpu_late && fps < xr::DisplayHz() * kLow) {
        g_alt_short = 0;
        return;
    }
    uint32_t back_to = 0;
    if (xr::Active()) {
        const uint32_t mode = o.vr_alt_eyes % 3;
        const float wait = xr::TakeWaitShare();  // the headset's wait, of its frame period, over this second
        const float rate = xr::DisplayHz();
        bool alt = g_alt.load();
        if (mode == 0) alt = false;
        else if (mode == 2) alt = true;
        else if (!alt) {
            const uint32_t floor_p = Vr() ? VrFloor(app::Get().render_percent) : 0;
            if (g_alt_left != clock::time_point{} && now - g_alt_left > kAltSettled) g_alt_backoff = kAltBackoffMin;
            const bool only = fps < rate * kLow && (!Vr() || Percent() <= floor_p || !gpu_late);
            g_alt_short = only ? g_alt_short + 1 : 0;
            if (only && g_alt_short >= (measured ? 2 : 1) && now - g_alt_left > kAltCooldown) {
                alt = true;
                if (g_alt_left != clock::time_point{} && now - g_alt_left < kAltFailedIn) {
                    g_alt_hold_until = now + g_alt_backoff;
                    LOGR("dynres: both eyes fell short again: the eyes in turns for %lld s at least",
                         (long long)std::chrono::duration_cast<std::chrono::seconds>(g_alt_backoff).count());
                    g_alt_backoff = std::min<clock::duration>(g_alt_backoff * 2, kAltBackoffMax);
                }
            }
        } else {
            // (measured: both eyes, close to twice the work, fit the frame. The right eye's cpu is under half the left's)
            // (at a lower resolution if that's what it takes: each eye at half the rate looks worse than a few percent less)
            const uint32_t base_p = app::Get().render_percent;
            const uint32_t fit = measured ? Floor(uint32_t(std::min(Fit(p, gpu * both, period * 0.86f), 1000.0f))) : 0;
            const bool fits = measured ? fit >= VrFloor(base_p) && cpu * (1 + (both - 1) * 0.55f) < period * 0.85f : wait > kAltBackShare;
            if (measured && fits) back_to = std::min(fit, p);
            g_alt_easy = fits ? g_alt_easy + 1 : 0;
            if (g_alt_easy >= kAltBackFor && now >= g_alt_hold_until) alt = false, g_alt_left = now;
        }
        if (alt != g_alt.load()) {
            g_alt_easy = 0;
            g_alt.store(alt);
            g_alt_short = 0;
            LOGR("dynres: the eyes %s (%.0f fps of %.0f, waited %.0f%% of a frame, %u%%)", alt ? "in turns" : "both every frame",
                 fps, rate, wait * 100, Percent());
        }
        if (!alt && back_to && back_to < p && g_alt_left == now) {
            Change(back_to, false, now);
            return;
        }
    } else {
        g_alt.store(false);
    }
    float target = Vr() ? xr::DisplayHz() : float(std::max(o.dynamic_target_fps, 1u));
    uint32_t lo = std::min(o.dynamic_min_percent, o.dynamic_max_percent), hi = o.dynamic_max_percent;
    if (Vr()) hi = app::Get().render_percent, lo = VrFloor(hi);
    if (fps < target * kLow) {
        if (p <= lo || !gpu_late) return;
        // the cost goes with the pixels, the square of the percent
        uint32_t to = Floor(uint32_t(float(p) * std::sqrt(fps / target)));
        if (measured) to = Floor(uint32_t(std::min(Fit(p, gpu, period * 0.86f), 1000.0f)));
        else if (Vr()) to = p - kStep;  // (gently: a step a second)
        to = std::clamp(std::min(to, p - kStep), lo, hi);
        // a step up that the drop followed straight away: that resolution is too much for now
        if (g_raised && now - g_changed < kWindow * 3) {
            g_ceiling = p;
            g_ceiling_until = now + kCeilingFor;
        }
        Change(to, false, now);
        return;
    }
    if (fps < target * kHeld || p >= hi) return;
    if (now - g_changed < std::chrono::seconds(std::max(o.dynamic_hold, 1u))) return;
    uint32_t to = std::min(p + kStep, hi);
    if (now < g_ceiling_until && to >= g_ceiling) return;
    // (only where the pixels it adds fit too: no trying it out in the player's eyes)
    if (measured && Fit(p, gpu, period * 0.84f) < float(to)) return;
    Change(to, true, now);
}

}  // namespace dynres
