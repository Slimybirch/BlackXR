// onslaught.cpp's: the game's own music through the waves (user 2026-12-31): low as one starts, up and brighter as the
// fight gets hot and the wave wears on, out in its lulls and between waves. Played by sound/music.cpp from the player's
// disc: each level's Music.bks, its tracks' table (starts and lengths, in 2048s) in its leveldat.bin behind the header a
// stream's .ssh has; the menu's in FEMusic.ssh. The game's own music volume holds. Tests: dev_ons_nomusic
struct Tune {
    int level, track;  // level -1: the menu's
    float skip;        // seconds of near silence it opens with
    float loud;        // its loudness, dB
};
// (measured 2026-12-31; the menu's own rumble, short stings and one that's mostly silence left out)
constexpr Tune kScores[] = {{1, 2, 0, -15}, {1, 3, 8, -17}, {1, 4, 8, -19}, {1, 5, 0, -17}, {3, 1, 0, -21}, {3, 3, 22, -20}, {5, 0, 22, -22}, {5, 3, 0, -20},
                             {6, 0, 4, -19}, {6, 2, 0, -18}, {8, 0, 0, -18}, {8, 1, 0, -15}, {-1, 1, 8, -19}, {-1, 2, 36, -18}, {0, 1, 8, -20}};
constexpr Tune kBigScores[] = {{8, 5, 4, -16}, {7, 1, 0, -15}, {6, 3, 0, -14}};  // every fifth wave's, the loudest
constexpr uint32_t kScorePiece = 0x8000;  // both channels' 16 KB, 0.862 s
constexpr float kScoreMost = 0.33f,  // (user 2026-12-31, twice: a little loud; was 0.62, 0.46)
                kScoreLoud = -17;

// part of a file of the game's (0 bytes asked: the whole size alone)
uint32_t DiscPart(const std::string& path, uint64_t from, uint32_t bytes, std::vector<uint8_t>& out) {
    if (const kernel::Disc* disc = kernel::MountedDisc()) {
        const kernel::Disc::Entry* e = disc->Find(path);
        if (!e || e->dir) return 0;
        if (!bytes) return e->size;
        out.resize(bytes);
        out.resize(disc->Read(*e, from, out.data(), bytes));
        return e->size;
    }
    std::ifstream f(kernel::ResolvePath("D:\\" + path, 0), std::ios::binary | std::ios::ate);
    if (!f) return 0;
    const uint32_t size = uint32_t(f.tellg());
    if (!bytes) return size;
    out.resize(bytes);
    f.seekg(std::streamoff(from));
    f.read(reinterpret_cast<char*>(out.data()), bytes);
    out.resize(size_t(std::max<std::streamsize>(0, f.gcount())));
    return size;
}

std::mutex g_score_lock;
std::shared_ptr<const std::vector<uint8_t>> g_score_got;
std::atomic<int> g_score_job{0};     // the newest asked for
std::atomic<bool> g_score_busy{false};

void LoadScore(Tune s, int job) {
    char at[64], table[64];
    if (s.level < 0) std::snprintf(at, sizeof at, "Sound\\Streams\\FEMusic.bks"), std::snprintf(table, sizeof table, "Sound\\Streams\\FEMusic.ssh");
    else std::snprintf(at, sizeof at, "Levels\\Level_%02d\\Music.bks", s.level), std::snprintf(table, sizeof table, "Levels\\Level_%02d\\leveldat.bin", s.level);
    auto got = std::make_shared<std::vector<uint8_t>>();
    std::vector<uint8_t> t;
    const uint32_t whole = DiscPart(at, 0, 0, t);
    if (whole && weapons::DiscFile(table, t)) {
        static constexpr uint8_t kHead[] = {5, 0, 0, 0, 0, 0x40, 0, 0, 1, 2};  // (then the tracks, 0x2000, 0; and 8 bytes each)
        for (auto it = t.begin(); (it = std::search(it, t.end(), std::begin(kHead), std::end(kHead))) != t.end(); ++it) {
            const size_t i = size_t(it - t.begin());
            const int n = i + 20 < t.size() ? t[i + 10] : 0;
            if (n <= s.track || i + 20 + size_t(n) * 8 > t.size()) continue;
            uint32_t sum = 0, from = 0, len = 0;
            for (int k = 0; k < n; k++) {
                uint16_t e[2];
                std::memcpy(e, &t[i + 20 + size_t(k) * 8], 4);
                if (e[0] != sum) { sum = ~0u; break; }
                if (k == s.track) from = e[0], len = e[1];
                sum += e[1];
            }
            if (sum == ~0u || uint64_t(sum) * 2048 != whole) continue;
            const uint32_t skip = uint32_t(s.skip / 0.862f) * kScorePiece;
            uint32_t bytes = std::min(len * 2048, 110 * kScorePiece + skip);  // (one is the same minute and a half four times over)
            if (bytes > skip) DiscPart(at, uint64_t(from) * 2048 + skip, bytes - skip, *got);
            break;
        }
    }
    static std::atomic<int> told{0};
    if (told++ < 30 || got->empty()) LOGR("onslaught: music: level %d track %d, %.1f MB, %.0f s", s.level, s.track, double(got->size()) / 1048576, double(got->size() / kScorePiece) * 0.862);
    std::lock_guard lock(g_score_lock);
    if (job == g_score_job) g_score_got = got;  // (busy till it's taken: the one before is over, not this one)
}

void ScoreTick(uint64_t now) {
    static const bool none = Dev("dev_ons_nomusic");
    const uint32_t profile = R32(0x2D45F0);
    const float volume = profile ? G<float>(profile + 0x20160) : 1.0f;  // (the options' music volume, 0 to 1)
    if (none || !(volume > 0.005f)) return;
    static uint64_t last = 0, wave_at = 0;
    static int wave = -1, played = 0;
    static float heat = 0, level = 0, hp = 1, up = 0, loud = 0;
    static bool on = false, asked = false;
    static uint64_t calm_at = 0, off_at = 0;
    const float dt = std::clamp(float(now - last) / 1000, 0.0f, 0.1f);
    last = now;
    if (wave != g_wave) {
        if (g_wave < wave) played = 0;
        wave = g_wave, wave_at = now, heat = 0;
    }
    // how hot it is for this player: as the director counts it (StressTick, the waves' host's alone, and not after the last came)
    const uint32_t p = Player();
    if (!p) return;
    const float now_hp = std::clamp(G<float>(p + kCharHealth) / std::max(1.0f, FullHealth()), 0.0f, 1.0f), lost = std::max(0.0f, hp - now_hp);
    hp = now_hp;
    float more = 0;
    for (const Foe& f : g_foes) if (Alive(f) && Fighting(f)) {
        const float d = Dist(&G<float>(f.ch + kCharPos), &G<float>(p + kCharPos));
        more += d < 12 ? 12.0f : d < 25 ? 8.0f : d < 90 ? 4.0f : 0.0f;
    }
    if (lost > 0.005f || more > 0) calm_at = now;
    heat = std::clamp(heat + lost * 120 + std::min(more, 20.0f) * dt - (now - calm_at > 3000 ? 9 * dt : 0), 0.0f, 100.0f);
    const bool fight = g_wave > 0 && g_left > 0 && !g_over && g_phase != Phase::Break && g_phase != Phase::Prize && g_phase != Phase::Over;
    // (a rest of the director's with the fight still hot isn't one: it went out with 7 about and the heat at 100, and once
    // after 2.4 s: 10 s of it at least, 2026-12-31)
    static uint64_t on_at = 0;
    const bool lull = RunsWaves() && g_dir.stage == Stage::Rest && g_made < g_total && heat < 35 && !(on && now - on_at < 10000);
    const float part = RunsWaves() ? float(g_killed) / float(std::max(1, g_total)) : 0.4f;
    const bool want = fight && !lull && now - wave_at > 3000;
    level = want ? std::clamp(0.15f + 0.6f * std::min(1.0f, heat / 70) + 0.25f * part, 0.0f, 1.0f) : 0.0f;
    up += (level - up) * (1 - std::exp(-dt / (!want ? 1.1f : level > up ? 2.5f : 5.0f)));
    if (want != on) {
        on = want;
        if (on) on_at = now;
        LOGR("onslaught: music %s, wave %d, heat %.0f, %.0f%% of it dead", on ? "in" : "out", g_wave.load(), double(heat), double(part * 100));
        if (on && now - off_at > 2500) asked = false, up = 0;  // (another after a lull, from its start)
        if (!on) off_at = now;
    }
    // one that's come in, or the next
    if (on && (!asked || (sound::MusicDone() && !g_score_busy)) && !g_score_busy.exchange(true)) {
        // (the same ones in the same order for every player of a game, another order in each arena)
        const bool big = g_wave % 5 == 0;
        const int n = big ? int(std::size(kBigScores)) : int(std::size(kScores));
        const int step = big ? 1 : 7, k = (g_wave * 2 + played * step + Level() * 4 + Section()) % n;
        const Tune s = big ? kBigScores[k] : kScores[k * 4 % n];
        played++, asked = true, loud = std::pow(10.0f, (kScoreLoud - s.loud) / 20);
        sound::MusicTrack(nullptr);
        std::thread(LoadScore, s, ++g_score_job).detach();
    }
    {
        std::lock_guard lock(g_score_lock);
        if (g_score_got) {
            if (!g_score_got->empty()) sound::MusicTrack(g_score_got), game::TestEvent("onslaught_music");
            g_score_got.reset(), g_score_busy = false;
        }
    }
    sound::MusicLevel(up < 0.01f ? 0.0f : volume * loud * kScoreMost * (0.25f + 0.75f * up) * std::min(1.0f, up / 0.12f), std::sqrt(up));
}
