// The game's own music played by us (user 2026-12-31: through onslaught's waves, "the game's music is amazing"), from the
// player's disc. Its streams (levels\level_NN\Music.bks, sound\streams\*.bks; NOTES 2026-12-31): 32000 Hz, each channel in
// pieces of 16 KB by turns, a piece 862 blocks of 19 bytes: two samples whole with the predictor and the shift in their
// low bits, then 30 more of 4 bits. Kept packed as they are on the disc (1.8 MB a minute and a half) and undone as they
// play: nothing to notice on the headset
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>

#include "core/log.h"
#include "sound/host_voice.h"

namespace sound {
namespace {
constexpr uint32_t kPiece = 0x4000, kBlocks = 862, kBlock = 19, kIn = 32;
constexpr float kRateIn = 32000, kRateOut = 48000;

void Block(const uint8_t* b, float* out) {
    static constexpr int kPredict[4][2] = {{0, 0}, {240, 0}, {460, -208}, {392, -220}};
    int16_t h0, h1;
    std::memcpy(&h0, b, 2), std::memcpy(&h1, b + 2, 2);
    const int* c = kPredict[h0 & 3];
    const int shift = std::min(h1 & 15, 12);
    int p2 = int16_t(h0 & 0xFFF0), p1 = int16_t(h1 & 0xFFF0);
    *out++ = float(p2) / 32768, *out++ = float(p1) / 32768;
    for (uint32_t i = 4; i < kBlock; i++)
        for (int k = 0; k < 2; k++) {
            int x = k ? b[i] & 15 : b[i] >> 4;
            if (x & 8) x -= 16;
            const int v = std::clamp((x * (1 << (20 - shift)) + c[0] * p1 + c[1] * p2 + 128) >> 8, -32768, 32767);
            p2 = p1, p1 = v;
            *out++ = float(v) / 32768;
        }
}

std::mutex g_lock;  // the track alone
std::shared_ptr<const std::vector<uint8_t>> g_next;
bool g_new = false;
std::atomic<float> g_gain{0}, g_open{0};
std::atomic<int64_t> g_told{0};
std::atomic<bool> g_done{true};
int64_t NowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
}  // namespace

void MusicTrack(std::shared_ptr<const std::vector<uint8_t>> track) {
    std::lock_guard lock(g_lock);
    g_next = std::move(track), g_new = true;
    g_done = !g_next || g_next->size() < kPiece * 2;
}
void MusicLevel(float gain, float open) { g_gain = std::clamp(gain, 0.0f, 1.0f), g_open = std::clamp(open, 0.0f, 1.0f), g_told = NowMs(); }
bool MusicDone() { return g_done; }

// the mixer's, its output thread
void MusicMix(float* out, uint32_t frames, uint32_t outs, uint32_t left, uint32_t right) {
    static std::shared_ptr<const std::vector<uint8_t>> track;
    static uint32_t block = 0, at = 0;          // the block after those in `in`, and the sample in it
    static float in[2][kIn], h[2][4] = {}, frac = 0, gain = 0, open = 0, low[2][2] = {};
    if (std::unique_lock lock(g_lock, std::try_to_lock); lock && g_new) {
        // (the old one's let go here: small, and once a track)
        track = std::move(g_next), g_new = false, block = 0, at = kIn, frac = 0;
        std::memset(h, 0, sizeof h);
    }
    // (nothing said for a while: paused, or out of the level: down, and waiting where it is)
    const bool live = NowMs() - g_told < 300;
    const float want = live && !g_done ? g_gain.load() : 0.0f, want_open = g_open;
    if (!track || (want <= 0 && gain < 0.0002f)) {
        gain = 0;
        return;
    }
    const uint32_t blocks = uint32_t(track->size() / (kPiece * 2)) * kBlocks;
    const float ease = 1 - std::exp(-1.0f / (kRateOut * (live ? 0.35f : 0.12f))), ease_open = 1 - std::exp(-float(frames) / (kRateOut * 0.5f));
    open += (want_open - open) * ease_open;
    // (from the deep end of it alone to all of it)
    const float k = 1 - std::exp(-6.2831853f * (260.0f * std::pow(70.0f, open)) / kRateOut);
    for (uint32_t f = 0; f < frames; f++) {
        for (frac += kRateIn / kRateOut; frac >= 1; frac -= 1) {
            if (at >= kIn) {
                if (block >= blocks) {
                    g_done = true;
                    track.reset();
                    gain = 0;
                    return;
                }
                const uint8_t* p = track->data() + size_t(block / kBlocks) * kPiece * 2 + (block % kBlocks) * kBlock;
                Block(p, in[0]), Block(p + kPiece, in[1]);
                block++, at = 0;
            }
            for (int c = 0; c < 2; c++) h[c][0] = h[c][1], h[c][1] = h[c][2], h[c][2] = h[c][3], h[c][3] = in[c][at];
            at++;
        }
        gain += (want - gain) * ease;
        float s[2];
        for (int c = 0; c < 2; c++) {
            const float* q = h[c];
            const float a = 0.5f * (q[3] - q[0]) + 1.5f * (q[1] - q[2]), b = q[0] - 2.5f * q[1] + 2 * q[2] - 0.5f * q[3], d = 0.5f * (q[2] - q[0]);
            const float x = ((a * frac + b) * frac + d) * frac + q[1];
            low[c][0] += k * (x - low[c][0]), low[c][1] += k * (low[c][0] - low[c][1]);
            s[c] = low[c][1] * gain;
        }
        out[f * outs + left] += s[0], out[f * outs + right] += s[1];
    }
}
}  // namespace sound
