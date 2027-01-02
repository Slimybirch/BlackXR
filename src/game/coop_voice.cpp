// Co-op voice chat (user 2026-12-24). Three threads:
//   voice worker  the microphone (opened only while a partner is connected, the mic not muted and the app in focus:
//                 opening one blocks), its gate, the encoder; made when a room first connects, asleep otherwise
//   game thread   the packets, with the co-op's own (the online add-on is called from there alone), after the game's
//   audio thread  a jitter buffer a partner, decoded and mixed over the game's sound: no lock, no allocation
// Between them single-writer rings. Wire: Head, then frames of kFrameBytes: 20 ms of 16 kHz ima adpcm, each with its
// own decoder state, so a lost one costs itself alone. 66 kbit/s to each partner while talking, 82 with the headers
#include "game/coop_voice.h"
#include "game/onslaught.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <thread>
#include <vector>

#include <SDL3/SDL.h>

#include "app/app.h"
#include "common/options.h"
#include "core/log.h"
#include "game/coop.h"
#include "game/coop_control.h"
#include "host.h"
#include "xr.h"

namespace coop::voice {

namespace {

constexpr int kRateIn = 16000;
constexpr int kSamples = 320;                        // 20 ms
constexpr int kFrameBytes = 3 + kSamples / 2;        // the decoder's state, then 4 bits a sample
constexpr int kMaxFrames = 6;                        // a packet: under the co-op's largest datagram
constexpr uint8_t kVersion = 1;
constexpr uint8_t kEnd = 0x80;                       // in a frame's step index: the last of a spell of talk
constexpr uint64_t kStatusMs = 1000;
enum Flags : uint8_t { kLive = 1, kDeaf = 2 };       // its mic is on; it doesn't want this partner's voice

#pragma pack(push, 1)
struct Head {
    uint8_t version, flags, frames, pad;
    uint16_t seq;  // the first frame's: counts the frames sent, not the time
};
#pragma pack(pop)
static_assert(sizeof(Head) == 6, "Head is on the wire");

struct Frame20 {
    uint8_t epoch = 0;
    uint16_t seq = 0;
    uint8_t data[kFrameBytes] = {};
};

// one writer, one reader
template <typename T, uint32_t N>
class Ring {
    static_assert((N & (N - 1)) == 0);
    std::array<T, N> v_{};
    std::atomic<uint32_t> w_{0}, r_{0};

public:
    bool Push(const T& t) {
        const uint32_t w = w_.load(std::memory_order_relaxed);
        if (w - r_.load(std::memory_order_acquire) >= N) return false;
        v_[w & (N - 1)] = t;
        w_.store(w + 1, std::memory_order_release);
        return true;
    }
    bool Pop(T& t) {
        const uint32_t r = r_.load(std::memory_order_relaxed);
        if (r == w_.load(std::memory_order_acquire)) return false;
        t = v_[r & (N - 1)];
        r_.store(r + 1, std::memory_order_release);
        return true;
    }
};

uint64_t NowMs() {
    using namespace std::chrono;
    return uint64_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

// ima adpcm
constexpr int16_t kStep[89] = {
    7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,
    31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,
    130,   143,   157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,
    544,   598,   658,   724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
    2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,
    9493,  10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
constexpr int8_t kIndex[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
struct Adpcm {
    int pred = 0, index = 0;
    int Apply(int code) {
        const int step = kStep[index];
        int d = step >> 3;
        if (code & 4) d += step;
        if (code & 2) d += step >> 1;
        if (code & 1) d += step >> 2;
        pred = std::clamp(code & 8 ? pred - d : pred + d, -32768, 32767);
        index = std::clamp(index + kIndex[code & 7], 0, 88);
        return pred;
    }
    int Code(int s) {
        const int step = kStep[index];
        int d = s - pred, code = 0;
        if (d < 0) code = 8, d = -d;
        if (d >= step) code |= 4, d -= step;
        if (d >= step >> 1) code |= 2, d -= step >> 1;
        if (d >= step >> 2) code |= 1;
        Apply(code);
        return code;
    }
};
void Encode(Adpcm& a, const float* in, uint8_t* out) {
    out[0] = uint8_t(a.pred), out[1] = uint8_t(a.pred >> 8), out[2] = uint8_t(a.index);
    for (int i = 0; i < kSamples; i += 2) {
        const int lo = a.Code(int(std::lround(std::clamp(in[i], -1.0f, 1.0f) * 32767)));
        const int hi = a.Code(int(std::lround(std::clamp(in[i + 1], -1.0f, 1.0f) * 32767)));
        out[3 + i / 2] = uint8_t(lo | hi << 4);
    }
}
void Decode(const uint8_t* in, float* out) {
    Adpcm a;
    a.pred = int16_t(uint16_t(in[0] | in[1] << 8));
    a.index = std::min<int>(in[2] & 0x7F, 88);  // (from the network: never past the table)
    for (int i = 0; i < kSamples; i += 2) {
        const uint8_t b = in[3 + i / 2];
        out[i] = float(a.Apply(b & 15)) / 32768.0f;
        out[i + 1] = float(a.Apply(b >> 4)) / 32768.0f;
    }
}

// ---- shared state
std::atomic<bool> g_room{false};        // a partner is connected (the game thread's word, with when it was said)
std::atomic<uint64_t> g_room_at{0};
std::atomic<bool> g_audible{false};     // the audio thread has partners to look at
std::atomic<Mic> g_mic{Mic::Off};
std::atomic<int> g_allowed{0};          // android's permission: 0 not asked, 1 asking, 2 yes, 3 no
std::atomic<uint64_t> g_talk_at{0};     // this copy's own voice last sent
std::atomic<float> g_game_env{0}, g_voice_env{0};  // what the speakers play now, for the gate
Ring<Frame20, 64> g_mic_out;            // worker -> game thread
std::mutex g_wake_lock;
std::condition_variable g_wake;

// ---- dev markers (the app's folder), read once, when a room first connects
struct Markers {
    bool off = false;             // a test run with nothing to feed: the real microphone is never opened by one
    std::string source;           // dev_voice_mic: "tone", or a wav's path; "real" the microphone in a test run
    float loss = 0;               // dev_voice_net "loss% jitter_ms drift_ppm": on what's received (the drift: sent)
    int jitter = 0, drift = 0;
    bool record = false;          // dev_voice_out: each partner as played, voice_out_p<n>.raw (48 kHz mono s16)
};
Markers g_dev;
bool g_dev_read = false;
void ReadDev() {
    if (g_dev_read) return;
    g_dev_read = true;
    const std::filesystem::path dir = app::ExeDir();
    if (std::ifstream f(dir / "dev_voice_mic"); f) std::getline(f, g_dev.source);
    while (!g_dev.source.empty() && std::isspace(uint8_t(g_dev.source.back()))) g_dev.source.pop_back();
    if (g_dev.source.empty() && control::Enabled()) g_dev.off = true;
    if (std::ifstream f(dir / "dev_voice_net"); f) f >> g_dev.loss >> g_dev.jitter >> g_dev.drift;
    std::error_code ec;
    g_dev.record = std::filesystem::exists(dir / "dev_voice_out", ec);
}

// ---- the audio thread
constexpr int kTaps = 16, kPhases = 128;
float g_sinc[kPhases + 1][kTaps];
void MakeSinc() {
    // a windowed sinc for reading 16 kHz at any place between two samples, cut at 7.4 kHz
    constexpr double kPi = 3.14159265358979, kCut = 0.925;
    for (int p = 0; p <= kPhases; p++) {
        double sum = 0, v[kTaps];
        for (int t = 0; t < kTaps; t++) {
            const double x = t - (kTaps / 2 - 1) - double(p) / kPhases;
            const double s = std::fabs(x) < 1e-9 ? kCut : std::sin(kPi * kCut * x) / (kPi * x);
            const double w = 0.5 + 0.5 * std::cos(kPi * x / (kTaps / 2 + 0.5));
            sum += v[t] = s * w;
        }
        for (int t = 0; t < kTaps; t++) g_sinc[p][t] = float(v[t] / sum);
    }
}

struct Counters {
    std::atomic<uint32_t> got{0}, played{0}, lost{0}, late{0}, waits{0}, skipped{0}, depth{0};
};

constexpr int kMinTarget = 3, kMaxTarget = 9;  // frames held back: 60 to 180 ms
struct Speaker {
    // the game thread writes
    Ring<Frame20, 64> in;
    std::atomic<uint32_t> epoch{0};
    std::atomic<bool> muted{false};
    // the audio thread writes
    std::atomic<uint64_t> heard_at{0};
    Counters count;
    std::unique_ptr<Ring<float, 65536>> tap;  // dev_voice_out

    // the audio thread's own
    uint32_t at_epoch = 0;
    struct Slot { bool have = false; uint16_t seq = 0; uint8_t data[kFrameBytes]; } slots[64];
    bool playing = false, any = false, ended = false, resumed = false;
    uint16_t next = 0, last = 0;       // the next frame to play, the newest here
    uint32_t waited = 0, since_end = 1u << 30;  // output frames
    int target = kMinTarget, hold = 0, steady = 0;
    float depth = 0;
    float buf[2048] = {};
    int count16 = 0;
    double pos = 0;
    float hist[640] = {};              // what was last played, for filling a hole
    int lag = 0, phase = 0;
    float fade = 0;

    void Reset() {
        for (Slot& s : slots) s.have = false;
        playing = any = ended = resumed = false;
        waited = 0, since_end = 1u << 30, target = kMinTarget, hold = steady = 0, depth = 0, count16 = 0, pos = 0;
        std::memset(hist, 0, sizeof hist);
    }
    int Pending() const { return any ? int(int16_t(last - next)) + 1 : 0; }

    void Take() {
        const uint32_t e = epoch.load(std::memory_order_acquire);
        if (e != at_epoch) at_epoch = e, Reset();
        Frame20 f;
        while (in.Pop(f)) {
            if (f.epoch != uint8_t(e)) continue;
            count.got.fetch_add(1, std::memory_order_relaxed);
            if (!any) {
                // (a spell's first: one a little out of order may still come before it)
                next = last = f.seq, any = true, waited = 0;
            } else if (const int d = int16_t(f.seq - next); d < 0) {
                if (!playing && d > -8 && int16_t(last - f.seq) < 48) next = f.seq;
                else if (d < -200) { Reset(); next = last = f.seq, any = true; }  // it counts anew
                else {
                    count.late.fetch_add(1, std::memory_order_relaxed);
                    if (playing) target = std::min(target + 1, kMaxTarget), steady = 0;
                    continue;
                }
            } else if (d >= 48) {  // far ahead: a long stall's burst, or many lost
                next = uint16_t(f.seq - target);
                count.skipped.fetch_add(1, std::memory_order_relaxed);
            }
            if (int16_t(f.seq - last) > 0) last = f.seq;
            Slot& s = slots[f.seq & 63];
            s.have = true, s.seq = f.seq;
            std::memcpy(s.data, f.data, kFrameBytes);
        }
    }

    // a hole filled with the voice's last pitch period again and again, fading out in 60 ms
    void Fill(float* out, int n, float step) {
        if (!lag) {
            const float* end = hist + 640;
            float best = 0;
            lag = 160;
            for (int l = 40; l <= 320; l++) {
                float c = 0, e = 1e-6f;
                for (int i = 1; i <= 240; i += 2) c += end[-i] * end[-i - l], e += end[-i - l] * end[-i - l];
                const float v = c > 0 ? c * c / e : 0;
                if (v > best) best = v, lag = l;
            }
            phase = 0, fade = 1;
        }
        for (int i = 0; i < n; i++) {
            out[i] = hist[640 - lag + phase] * std::max(fade, 0.0f);
            if (++phase >= lag) phase = 0;
            fade -= step;
        }
    }
    void Keep(const float* f) {
        std::memmove(hist, hist + kSamples, sizeof(float) * (640 - kSamples));
        std::memcpy(hist + 640 - kSamples, f, sizeof(float) * kSamples);
    }

    // the next 20 ms
    void Next(float* out) {
        constexpr float kFade = 1.0f / (3 * kSamples);
        if (!playing) { std::memset(out, 0, sizeof(float) * kSamples); return; }
        int pending = Pending();
        if (pending > target + 10) {  // far behind after a stall: on to now
            for (int k = pending - target; k > 0; k--) slots[next & 63].have = false, next++;
            count.skipped.fetch_add(1, std::memory_order_relaxed);
            pending = target;
            resumed = true;
        }
        depth += (float(std::max(pending, 0)) - depth) * 0.04f;
        Slot* s = &slots[next & 63];
        if (pending > 0 && !(s->have && s->seq == next)) {
            // lost, later ones are here: a few filled, a long hole passed over
            int hole = 1;
            while (hole < pending && !(slots[(next + hole) & 63].have && slots[(next + hole) & 63].seq == uint16_t(next + hole))) hole++;
            if (hole > 4) next = uint16_t(next + hole), s = &slots[next & 63];
            else {
                Fill(out, kSamples, kFade);
                next++, resumed = true;
                count.lost.fetch_add(1, std::memory_order_relaxed);
                return;
            }
        }
        if (pending <= 0) {
            if (ended || hold >= 3) {
                playing = any = false;
                if (!ended) since_end = 0;
                std::memset(out, 0, sizeof(float) * kSamples);
                std::memset(hist, 0, sizeof hist);
                lag = 0;
                return;
            }
            // nothing here yet: the place held, so what comes late is still played
            Fill(out, kSamples, kFade);
            hold++, resumed = true;
            return;
        }
        if (hold) {  // it came after all: more held back from now on
            target = std::min(target + 1, kMaxTarget), steady = 0, hold = 0;
            count.waits.fetch_add(1, std::memory_order_relaxed);
        } else if (++steady > 500 && target > kMinTarget) {
            target--, steady = 0;
        }
        Decode(s->data, out);
        ended = (s->data[2] & kEnd) != 0;
        s->have = false;
        next++;
        if (resumed) {
            // from the filling to the voice over 5 ms
            float tail[80];
            if (!lag) std::memset(tail, 0, sizeof tail);
            else Fill(tail, 80, kFade);
            for (int i = 0; i < 80; i++) out[i] = tail[i] + (out[i] - tail[i]) * (float(i) / 80);
            resumed = false;
        }
        lag = 0;
        Keep(out);
        count.played.fetch_add(1, std::memory_order_relaxed);
    }

    // adds this partner; false: silent
    bool Mix(float* lr, uint32_t frames, uint32_t rate, float volume, float& peak) {
        Take();
        if (!playing) {
            if (since_end < 1u << 30) since_end += frames;
            if (!any) return false;
            waited += frames;
            if (Pending() < target && waited < rate / 50 * uint32_t(target)) return false;
            // (cut off and here again within half a second: held back longer from now on)
            if (since_end < rate / 2) target = std::min(target + 1, kMaxTarget), count.waits.fetch_add(1, std::memory_order_relaxed);
            since_end = 1u << 30;
            playing = true, ended = false, resumed = true, hold = 0, lag = 0;
            depth = float(target);
            std::memset(buf, 0, sizeof(float) * kTaps);
            count16 = kTaps, pos = kTaps / 2;
        }
        // a hair faster or slower keeps the depth: the two devices' clocks, and a stall made up for
        // (left alone within most of a frame of it: the pitch steady)
        const double off = double(depth - float(target)), over = std::copysign(std::max(std::fabs(off) - 0.7, 0.0), off);
        const double speed = 1.0 + std::clamp(over * 0.008, -0.02, 0.03);
        const double step = double(kRateIn) / rate * speed;
        count.depth.store(uint32_t(std::max(depth, 0.0f) * 20), std::memory_order_relaxed);
        for (uint32_t i = 0; i < frames; i++) {
            int at = int(pos);
            if (at + kTaps / 2 >= count16) {
                if (count16 + kSamples > 2048) {
                    const int drop = at - kTaps;
                    std::memmove(buf, buf + drop, sizeof(float) * size_t(count16 - drop));
                    count16 -= drop, pos -= drop, at -= drop;
                }
                Next(buf + count16);
                count16 += kSamples;
            }
            const float* h = g_sinc[int((pos - at) * kPhases + 0.5)];
            const float* x = buf + at - (kTaps / 2 - 1);
            float v = 0;
            for (int t = 0; t < kTaps; t++) v += h[t] * x[t];
            v *= volume;
            if (const float a = std::fabs(v); a > 0.6f) v = std::copysign(0.6f + 0.3f * std::tanh((a - 0.6f) / 0.3f), v);
            if (tap) tap->Push(v);
            peak = std::max(peak, std::fabs(v));
            lr[i * 2] += v, lr[i * 2 + 1] += v;
            pos += step;
        }
        if (playing) heard_at.store(NowMs(), std::memory_order_relaxed);
        return true;
    }
};
Speaker g_speakers[kMaxPlayers];

// ---- the worker: the microphone
// the gate: open while the level stands out of the room's noise, and of what the speakers play (no echo canceller
// on a pc; the quest's takes most of it out before)
class Gate {
    float floor_ = 0.003f, gain_ = 1, low_ = 0, was_ = 0;
    int open_ = 0;
    std::deque<std::array<float, kSamples>> before_;  // the start of a word, before the gate heard it
    Adpcm coder_;
    uint16_t seq_ = 0;

    void Put(const float* f, bool end) {
        Frame20 out;
        out.seq = seq_++;
        Encode(coder_, f, out.data);
        if (end) out.data[2] |= kEnd;
        g_mic_out.Push(out);
    }

public:
    void Feed(float* f) {
        float sum = 0;
        for (int i = 0; i < kSamples; i++) {  // the rumble under 90 Hz out
            const float x = f[i];
            low_ = x - was_ + 0.965f * low_;
            was_ = x;
            f[i] = low_;
            sum += low_ * low_;
        }
        const float rms = std::sqrt(sum / kSamples);
        floor_ = rms < floor_ ? floor_ + (rms - floor_) * 0.2f : floor_ * 1.004f;
        floor_ = std::clamp(floor_, 0.0004f, 0.02f);
        const float echo = 0.03f * g_game_env.load(std::memory_order_relaxed) + 0.08f * g_voice_env.load(std::memory_order_relaxed);
        const float need = open_ ? std::max({floor_ * 1.8f, 0.002f, echo * 0.6f}) : std::max({floor_ * 3.2f, 0.0035f, echo});
        constexpr int kHang = 20;  // 400 ms
        if (rms > need) {
            open_ = kHang;
            // a quiet mic brought up, a loud one down, only on speech
            const float level = rms * gain_;
            gain_ = std::clamp(gain_ * (level > 0.14f ? 0.94f : level < 0.09f ? 1.012f : 1.0f), 0.4f, 8.0f);
        } else if (open_) {
            open_--;
        } else {
            before_.emplace_back();
            std::copy(f, f + kSamples, before_.back().begin());
            if (before_.size() > 2) before_.pop_front();
            return;
        }
        auto loud = [&](float* p) {
            for (int i = 0; i < kSamples; i++) {
                const float v = p[i] * gain_, a = std::fabs(v);
                p[i] = a < 0.7f ? v : std::copysign(0.7f + 0.3f * std::tanh((a - 0.7f) / 0.3f), v);
            }
        };
        for (auto& b : before_) loud(b.data()), Put(b.data(), false);
        before_.clear();
        loud(f);
        Put(f, open_ == 0);
        g_talk_at = NowMs();
    }
    void Close() {
        if (!open_) return;
        float quiet[kSamples] = {};
        Put(quiet, true);
        open_ = 0;
    }
};

// what stands in for the microphone in tests: a voice-like tone, or a wav; never a device
class Fake {
    std::vector<float> wav_;
    size_t at_ = 0;
    double due_ = 0;
    uint64_t n_ = 0;

public:
    bool Open() {
        due_ = double(SDL_GetTicksNS());
        if (g_dev.source == "tone") return true;
        SDL_AudioSpec spec{}, want{SDL_AUDIO_F32, 1, kRateIn};
        Uint8 *data = nullptr, *out = nullptr;
        Uint32 bytes = 0;
        int n = 0;
        if (!SDL_LoadWAV(g_dev.source.c_str(), &spec, &data, &bytes)) return false;
        if (SDL_ConvertAudioSamples(&spec, data, int(bytes), &want, &out, &n))
            wav_.assign(reinterpret_cast<float*>(out), reinterpret_cast<float*>(out) + n / 4);
        SDL_free(data), SDL_free(out);
        return !wav_.empty();
    }
    bool Read(float* f) {
        const double now = double(SDL_GetTicksNS());
        if (now < due_) return false;
        due_ += 20e6 / (1.0 + g_dev.drift * 1e-6);
        for (int i = 0; i < kSamples; i++, n_++) {
            if (!wav_.empty()) {
                f[i] = wav_[at_], at_ = (at_ + 1) % wav_.size();
                continue;
            }
            // two seconds on, one off: 220 Hz and its harmonics
            const double t = double(n_) / kRateIn;
            f[i] = 0;
            if (n_ % (3 * kRateIn) < 2 * kRateIn)
                for (int h = 1; h <= 5; h++) f[i] += float(0.12 / h * std::sin(6.283185307 * 220 * h * t));
        }
        return true;
    }
};

[[maybe_unused]] void SDLCALL Allowed(void*, const char*, bool granted) {
    g_allowed = granted ? 2 : 3;
    LOGR("voice: the microphone %s", granted ? "allowed" : "not allowed");
    g_wake.notify_all();
}

bool InFocus() { return host::Foreground() && (!xr::Active() || xr::Focused()); }
// (the game thread's word goes stale when it stops: a load that long has lost the partners anyway)
bool RoomLive() { return g_room && NowMs() - g_room_at < 5000; }

void Worker() {
    SDL_AudioStream* mic = nullptr;
    std::unique_ptr<Fake> fake;
    std::unique_ptr<Gate> gate;
    uint64_t retry_at = 0, data_at = 0;
    std::ofstream taps[kMaxPlayers];
    auto close = [&] {
        if (!mic && !fake) return;
        if (mic) SDL_DestroyAudioStream(mic);  // (its device with it)
        mic = nullptr, fake.reset();
        if (gate) gate->Close();
        LOGR("voice: microphone off");
    };
    for (;;) {
        const uint64_t now = NowMs();
        const bool room = RoomLive(), muted = game::Opt().coop_mic_muted || onslaught::Shared(onslaught::kEventBit + onslaught::eRadio), focus = InFocus();
        if (g_dev.record)
            for (int p = 0; p < kMaxPlayers; p++) {
                float v;
                while (g_speakers[p].tap && g_speakers[p].tap->Pop(v)) {
                    if (!taps[p].is_open()) taps[p].open(app::ExeDir() / ("voice_out_p" + std::to_string(p) + ".raw"), std::ios::binary);
                    const int16_t s = int16_t(std::lround(std::clamp(v, -1.0f, 1.0f) * 32767));
                    taps[p].write(reinterpret_cast<const char*>(&s), 2);
                }
                taps[p].flush();
            }
        if (!room || muted || !focus || g_dev.off) {
            close();
            g_mic = !room ? Mic::Off : muted ? Mic::Muted : g_dev.off ? Mic::None : Mic::Away;
            retry_at = 0;
            std::unique_lock lock(g_wake_lock);
            g_wake.wait_for(lock, std::chrono::milliseconds(room || g_dev.record ? 50 : 500));
            continue;
        }
        if (!mic && !fake) {
#ifdef __ANDROID__
            // asked here and not by sdl's open, which would wait for the answer inside
            if (g_allowed == 0 && (g_dev.source.empty() || g_dev.source == "real")) {
                g_allowed = 1;
                if (!SDL_RequestAndroidPermission("android.permission.RECORD_AUDIO", Allowed, nullptr)) g_allowed = 3;
            }
#else
            g_allowed = 2;
#endif
            const bool real = g_dev.source.empty() || g_dev.source == "real";
            if (real && g_allowed != 2) {
                g_mic = g_allowed == 1 ? Mic::Asking : Mic::Refused;
            } else if (now >= retry_at) {
                if (g_mic != Mic::None) g_mic = Mic::Starting;
                bool ok = false;
                if (!real) {
                    fake = std::make_unique<Fake>();
                    ok = fake->Open();
                    if (!ok) fake.reset();
                } else {
                    // android's voice communication source (7): its echo canceller and noise suppression
                    SDL_SetHint(SDL_HINT_ANDROID_AAUDIO_INPUT_PRESET, "7");
                    const SDL_AudioSpec spec{SDL_AUDIO_F32, 1, kRateIn};
                    mic = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec, nullptr, nullptr);
                    ok = mic && SDL_ResumeAudioStreamDevice(mic);
                    if (mic && !ok) SDL_DestroyAudioStream(mic), mic = nullptr;
                }
                if (ok) {
                    if (!gate) gate = std::make_unique<Gate>();
                    const char* name = mic ? SDL_GetAudioDeviceName(SDL_GetAudioStreamDevice(mic)) : g_dev.source.c_str();
                    LOGR("voice: microphone on (%s)", name ? name : "default");
                    g_mic = Mic::Live;
                    data_at = now;
                } else {
                    if (g_mic != Mic::None) LOGR("voice: no microphone: %s", SDL_GetError());
                    g_mic = Mic::None;
                    retry_at = now + 5000;
                }
            }
            if (!mic && !fake) {
                std::unique_lock lock(g_wake_lock);
                g_wake.wait_for(lock, std::chrono::milliseconds(100));
                continue;
            }
        }
        float f[kSamples];
        bool got = false;
        while (mic ? SDL_GetAudioStreamAvailable(mic) >= int(sizeof f) && SDL_GetAudioStreamData(mic, f, int(sizeof f)) == int(sizeof f)
                   : fake->Read(f)) {
            gate->Feed(f);
            got = true;
        }
        if (got) data_at = now;
        else if (now - data_at > 5000) {  // the device gave out without a word: opened again
            close();
            g_mic = Mic::None, retry_at = now + 5000;
            continue;
        }
        g_mic = now - g_talk_at < 250 ? Mic::Talking : Mic::Live;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

// ---- the game thread
struct Link {
    uint32_t session = 0;
    std::string name;
    bool voice = false;             // it sends voice packets: a version that has them
    uint64_t status_at = 0;         // this copy's status last sent
    uint8_t told = 0xFF;            // and what it said
    uint32_t sent = 0;              // of g_batch, up to this frame's count
    uint32_t logged = 0;
};
Link g_links[kMaxPlayers];
std::atomic<uint8_t> g_peer_flags[kMaxPlayers];  // Flags | 0x80: heard from (the page)
std::mutex g_names_lock;
std::set<std::string> g_muted_names;             // muted players stay so when they join again (this run)
std::deque<Frame20> g_batch;                     // the frames to send this frame, the same to everyone
uint32_t g_batch_id = 0;
uint64_t g_log_at = 0;
struct Delayed { uint64_t at; int player; std::vector<uint8_t> data; };
std::deque<Delayed> g_delayed;                   // dev_voice_net
std::mt19937 g_random{12345};

uint8_t FlagsFor(int player) {
    const Mic m = g_mic;
    return uint8_t((m == Mic::Live || m == Mic::Talking ? kLive : 0) | (g_speakers[player].muted ? kDeaf : 0));
}

void Take(int player, const uint8_t* data, int bytes) {
    Head h;
    std::memcpy(&h, data, sizeof h);
    if (!g_links[player].voice) LOGR("voice: player %d has voice chat", player);
    g_links[player].voice = true;
    g_peer_flags[player] = uint8_t(0x80 | (h.flags & (kLive | kDeaf)));
    Speaker& s = g_speakers[player];
    if (s.muted) return;
    for (int i = 0; i < h.frames; i++) {
        Frame20 f;
        f.epoch = uint8_t(s.epoch.load(std::memory_order_relaxed));
        f.seq = uint16_t(h.seq + i);
        std::memcpy(f.data, data + sizeof h + i * kFrameBytes, kFrameBytes);
        s.in.Push(f);  // (full: the sound is stopped; they are old by then)
    }
}

void Forget(int player) {
    g_links[player] = {};
    g_peer_flags[player] = 0;
    g_speakers[player].muted = false;
    g_speakers[player].epoch.fetch_add(1, std::memory_order_release);
}

}  // namespace

void Frame(const uint32_t* sessions, const std::string* names, int local, uint64_t now) {
    bool room = false;
    for (int i = 0; i < kMaxPlayers; i++) {
        const uint32_t session = i == local ? 0 : sessions[i];
        if (g_links[i].session != session) {
            Forget(i);
            g_links[i].session = session;
        }
        if (!session) continue;
        room = true;
        if (g_links[i].name != names[i]) {
            g_links[i].name = names[i];
            std::lock_guard lock(g_names_lock);
            if (g_muted_names.count(names[i])) g_speakers[i].muted = true;
        }
    }
    if (room) {
        static bool started = false;
        if (!started) {
            started = true;
            ReadDev();
            MakeSinc();
            if (g_dev.record)
                for (Speaker& s : g_speakers) s.tap = std::make_unique<Ring<float, 65536>>();
            std::thread(Worker).detach();
        }
        g_room_at = now;
        g_audible.store(true, std::memory_order_release);
    }
    if (g_room != room) {
        for (Frame20 f; g_mic_out.Pop(f);) {}  // (nothing of the last room goes into this one)
        g_room = room;
        LOGR("voice: %s", room ? "a partner connected" : "nobody connected");
        g_wake.notify_all();
    }
    // the mic's frames since the last game frame; after a stall the newest alone
    g_batch.clear();
    for (Frame20 f; g_mic_out.Pop(f);) g_batch.push_back(f);
    while (g_batch.size() > 2 * kMaxFrames) g_batch.pop_front();
    g_batch_id++;
    for (Link& l : g_links) l.sent = 0;
    while (!g_delayed.empty()) {
        auto it = std::min_element(g_delayed.begin(), g_delayed.end(), [](const Delayed& a, const Delayed& b) { return a.at < b.at; });
        if (it->at > now) break;
        if (g_links[it->player].session) Take(it->player, it->data.data(), int(it->data.size()));
        g_delayed.erase(it);
    }
    if (room && now - g_log_at > 30000) {
        g_log_at = now;
        for (int i = 0; i < kMaxPlayers; i++) {
            const Counters& c = g_speakers[i].count;
            if (c.got == g_links[i].logged) continue;
            g_links[i].logged = c.got;
            LOGR("voice: player %d: %u frames in, %u played, %u lost, %u late, %u waits, %u skips, %u ms held", i, c.got.load(),
                 c.played.load(), c.lost.load(), c.late.load(), c.waits.load(), c.skipped.load(), c.depth.load());
        }
    }
}

int Outgoing(int player, uint8_t* out, int cap, uint64_t now) {
    if (player < 0 || player >= kMaxPlayers || !g_links[player].session) return 0;
    Link& l = g_links[player];
    Head h{kVersion, FlagsFor(player), 0, 0, 0};
    const uint8_t theirs = g_peer_flags[player];
    // the voice only to those who have voice chat and want it
    if (l.voice && !(theirs & kDeaf) && l.sent < g_batch.size()) {
        h.seq = g_batch[l.sent].seq;
        while (l.sent < g_batch.size() && h.frames < kMaxFrames &&
               int(sizeof h) + (h.frames + 1) * kFrameBytes <= cap && g_batch[l.sent].seq == uint16_t(h.seq + h.frames)) {
            std::memcpy(out + sizeof h + h.frames * kFrameBytes, g_batch[l.sent].data, kFrameBytes);
            h.frames++, l.sent++;
        }
    } else if (now - l.status_at < kStatusMs && l.told == h.flags) {
        return 0;
    }
    l.status_at = now, l.told = h.flags;
    std::memcpy(out, &h, sizeof h);
    return int(sizeof h) + h.frames * kFrameBytes;
}

void Incoming(int player, const uint8_t* data, int bytes, uint64_t now) {
    if (player < 0 || player >= kMaxPlayers || !g_links[player].session || bytes < int(sizeof(Head))) return;
    Head h;
    std::memcpy(&h, data, sizeof h);
    if (h.version != kVersion || h.frames > kMaxFrames || bytes != int(sizeof h) + h.frames * kFrameBytes) return;
    if (g_dev.loss > 0 && h.frames && std::uniform_real_distribution<float>(0, 100)(g_random) < g_dev.loss) return;
    if (g_dev.jitter > 0 && h.frames) {
        g_delayed.push_back({now + g_random() % uint32_t(g_dev.jitter), player, {data, data + bytes}});
        return;
    }
    Take(player, data, bytes);
}

void Mix(float* lr, uint32_t frames, uint32_t rate) {
    if (!g_audible.load(std::memory_order_acquire) || !frames) return;
    static float duck = 1, game_env = 0, voice_env = 0;
    static bool talked = false;
    // (the partners are looked at before the game is turned down, and it stays down till they are done)
    float sum = 0, peak = 0;
    for (uint32_t i = 0; i < frames * 2; i++) sum += lr[i] * lr[i];
    const float to = talked ? 0.7f : 1.0f, step = 1.0f / (0.15f * float(rate));
    if (duck != to || duck != 1)
        for (uint32_t i = 0; i < frames; i++) {
            duck = duck < to ? std::min(to, duck + step) : std::max(to, duck - step);
            lr[i * 2] *= duck, lr[i * 2 + 1] *= duck;
        }
    // (the most a voice volume of 100 plays: a talker's level is evened out at 0.12 rms by its sender)
    const float volume = float(std::min<uint32_t>(game::Opt().coop_voice_volume, 200)) / 100 * 1.4f;
    talked = false;
    for (Speaker& s : g_speakers) talked |= s.Mix(lr, frames, rate, volume, peak);
    const float fall = std::exp(-float(frames) / float(rate) / 0.25f);
    game_env = std::max(std::sqrt(sum / float(frames * 2)) * duck, game_env * fall);
    voice_env = std::max(peak * 0.3f, voice_env * fall);
    g_game_env.store(game_env, std::memory_order_relaxed);
    g_voice_env.store(voice_env, std::memory_order_relaxed);
}

Mic MicState() { return RoomLive() ? g_mic.load() : Mic::Off; }

Peer PeerState(int player) {
    if (player < 0 || player >= kMaxPlayers) return Peer::NoVoice;
    const uint8_t f = g_peer_flags[player];
    if (g_speakers[player].muted) return Peer::Muted;
    if (!(f & 0x80)) return Peer::NoVoice;
    if (NowMs() - g_speakers[player].heard_at < 200) return Peer::Talking;
    return f & kLive ? Peer::Quiet : Peer::MicOff;
}

bool PeerMuted(int player) { return player >= 0 && player < kMaxPlayers && g_speakers[player].muted; }

void SetPeerMuted(int player, bool muted) {
    if (player < 0 || player >= kMaxPlayers) return;
    g_speakers[player].muted = muted;
    const std::string name = [&] {
        for (const auto& m : GetSession().members) if (m.player == player) return m.nickname;
        return std::string();
    }();
    LOGR("voice: player %d %s", player, muted ? "muted" : "heard again");
    if (name.empty() || name == "Player") return;  // (the name everyone starts with)
    std::lock_guard lock(g_names_lock);
    if (muted) g_muted_names.insert(name);
    else g_muted_names.erase(name);
}

void PressMic() {
    if (g_mic == Mic::Refused || g_mic == Mic::Asking) {
        g_allowed = 0;  // asked again (android answers at once when it was refused for good)
    } else {
        std::lock_guard<std::recursive_mutex> ui(app::UiLock());
        game::Opt().coop_mic_muted = !game::Opt().coop_mic_muted;
        app::Save();
        LOGR("voice: own microphone %s", game::Opt().coop_mic_muted ? "muted" : "unmuted");
    }
    g_wake.notify_all();
}

const char* MicText(Mic m) {
    switch (m) {
        case Mic::Off: return "OFF";
        case Mic::Starting: return "STARTING";
        case Mic::Live: return "MIC LIVE";
        case Mic::Talking: return "TALKING";
        case Mic::Muted: return "MUTED";
        case Mic::Asking: return "ALLOW THE MICROPHONE";
        case Mic::Refused: return "MIC NOT ALLOWED";
        case Mic::None: return "NO MICROPHONE";
        case Mic::Away: return "PAUSED";
    }
    return "";
}

std::string Dev(const std::string& what, const std::string& a, const std::string& b) {
    if (what == "mic") PressMic();
    if (what == "mute") SetPeerMuted(std::atoi(a.c_str()), b != "0");
    std::string s = std::string("mic=\"") + MicText(MicState()) + "\"";
    char line[200];
    for (int i = 0; i < kMaxPlayers; i++) {
        const Counters& c = g_speakers[i].count;
        if (!g_peer_flags[i] && !c.got) continue;
        std::snprintf(line, sizeof line, " p%d=%d in=%u played=%u lost=%u late=%u waits=%u skips=%u held=%u", i, int(PeerState(i)),
                      c.got.load(), c.played.load(), c.lost.load(), c.late.load(), c.waits.load(), c.skipped.load(), c.depth.load());
        s += line;
    }
    return s;
}

}  // namespace coop::voice
