// mixer output through an SDL audio stream (AAudio underneath): the 5.1 mix folded to the stereo pair Android plays
#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <vector>

#include "app/app.h"
#include "audio/output.h"
#include "core/log.h"
#include "game/coop_voice.h"

namespace audio {

namespace {

constexpr float kCentreFold = 0.707f;
constexpr uint32_t kBlock = kRate / 100;  // frames the mixer renders a call: 10 ms

std::atomic<uint32_t> g_mode{kOutputAuto};
std::atomic<bool> g_paused{false};
SDL_AudioStream* g_stream = nullptr;

struct Pump {
    std::function<void(float*, uint32_t)> render;
    std::vector<float> mix = std::vector<float>(kBlock * kChannels);
    std::vector<float> out;  // stereo frames rendered, not yet handed to SDL
};

// L = FL + kCentreFold C + BL and R = FR + kCentreFold C + BR without the sub; mono hears the average of the two
void Fold(const float* in, uint32_t frames, bool mono, std::vector<float>& out) {
    for (uint32_t i = 0; i < frames; i++) {
        const float* f = in + size_t(i) * kChannels;
        float c = f[Centre] * kCentreFold;
        float l = f[FrontLeft] + c + f[BackLeft];
        float r = f[FrontRight] + c + f[BackRight];
        if (mono) l = r = (l + r) * 0.5f;
        out.push_back(l);
        out.push_back(r);
    }
}

// dev_recsound in the app folder at the start: what goes to the device kept in recsound.wav (stereo float, before the
// device clips), and in recsound.txt the clock (unix ms) at each second's frame, to lay a picture beside it (tests)
struct Recorder {
    FILE* wav = nullptr;
    FILE* times = nullptr;
    uint32_t frames = 0, next = 0;

    void Open() {
        std::error_code ec;
        const auto dir = app::ExeDir();
        if (!std::filesystem::exists(dir / "dev_recsound", ec)) return;
        wav = std::fopen((dir / "recsound.wav").string().c_str(), "wb");
        times = std::fopen((dir / "recsound.txt").string().c_str(), "wb");
        if (wav) Header();
    }
    void Header() {
        const uint32_t bytes = frames * 8, rate = kRate;
        const uint32_t h[11] = {0x46464952, 36 + bytes, 0x45564157, 0x20746D66, 16, 3 | 2 << 16, rate, rate * 8, 8 | 32 << 16, 0x61746164, bytes};
        std::fseek(wav, 0, SEEK_SET);
        std::fwrite(h, 4, 11, wav);
        std::fseek(wav, 0, SEEK_END);
    }
    void Add(const float* s, uint32_t n) {
        if (frames >= next) {
            // (the header kept right each second: a test run is ended by its process)
            using namespace std::chrono;
            if (times) std::fprintf(times, "%u %lld\n", frames, (long long)duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count()), std::fflush(times);
            Header();
            next = frames + kRate;
        }
        std::fwrite(s, 8, n, wav);
        frames += n;
        if (frames >= next) std::fflush(wav);
    }
};
Recorder g_rec;

void SDLCALL Feed(void* user, SDL_AudioStream* stream, int additional, int) {
    auto& p = *static_cast<Pump*>(user);
    constexpr int kFrameBytes = 2 * sizeof(float);
    size_t want = size_t(std::max(additional, 0) / kFrameBytes) * 2;
    while (p.out.size() < want) {
        p.render(p.mix.data(), kBlock);
        Fold(p.mix.data(), kBlock, g_mode == kOutputMono, p.out);
        coop::voice::Mix(p.out.data() + p.out.size() - kBlock * 2, kBlock, kRate);  // co-op's voice chat over it
        if (g_rec.wav) g_rec.Add(p.out.data() + p.out.size() - kBlock * 2, kBlock);
    }
    if (!want) return;
    SDL_PutAudioStreamData(stream, p.out.data(), int(want * sizeof(float)));
    p.out.erase(p.out.begin(), p.out.begin() + std::ptrdiff_t(want));
}

}  // namespace

// a 5.1 mix only when the player asks for it: phones and tablets play stereo
bool IsSurround() { return g_mode == kOutputSurround; }

bool IsMono() { return g_mode == kOutputMono; }

void SetOutputMode(uint32_t mode) {
    if (g_mode.exchange(mode) != mode) LOGI("audio: output %u", mode);
}

void SetPaused(bool paused) {
    if (g_paused.exchange(paused) == paused || !g_stream) return;
    if (paused) SDL_PauseAudioStreamDevice(g_stream);
    else SDL_ResumeAudioStreamDevice(g_stream);
}

void StartOutput(std::function<void(float*, uint32_t)> render) {
    if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        LOGE("audio: SDL audio unavailable, no sound: %s", SDL_GetError());
        return;
    }
    SDL_AudioSpec spec{SDL_AUDIO_F32, 2, int(kRate)};
    auto* pump = new Pump{std::move(render)};
    g_rec.Open();
    g_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, Feed, pump);
    if (!g_stream) {
        LOGE("audio: no output device, no sound: %s", SDL_GetError());
        delete pump;
        return;
    }
    LOGI("audio: %s output through %s", IsSurround() ? "5.1 folded to stereo" : "stereo", SDL_GetCurrentAudioDriver());
    if (!g_paused) SDL_ResumeAudioStreamDevice(g_stream);
}

}  // namespace audio
