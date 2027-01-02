// onslaught's stage 2 (2026-12-29; plan S:\BlackQuest\.claude\onslaught-research\PLAN.md): who comes when and from where, the
// weapon box, the buffs, getting a partner up. Included in onslaught.cpp, in its unnamed namespace. Game thread.

// ---- who's playing, and how hard it is on each
struct Person {
    int who;  // 0 this copy's player, a partner's slot + 1
    float feet[3], yaw, hp;
};
std::vector<Person> People() {
    std::vector<Person> out;
    const uint32_t p = Player(), world = R32(kWorld);
    if (p && R32(p + kCharState) == 0) {
        Person a{0, {}, G<float>(world + kWorldController + kControllerYaw) * 0.0174533f, std::clamp(G<float>(p + kCharHealth) / g_start_health, 0.0f, 1.0f)};
        std::memcpy(a.feet, &G<float>(p + kCharPos), 12);
        out.push_back(a);
    }
    for (int i = 0; i < coop::kMaxPlayers && coop::Networked(); i++) {
        Net n;
        uint32_t session;
        if (!coop::OnslaughtNet(i, n, session)) continue;
        coop::PartnerScope scope(i);
        Person a{i + 1, {}, 0, n.hp ? std::min(1.0f, float(n.hp - 1) / 100) : 1.0f};
        if (coop::PartnerDown() || !coop::PartnerFeet(a.feet)) continue;
        if (const float* f = coop::PartnerForward()) a.yaw = std::atan2(f[0], f[2]);
        out.push_back(a);
    }
    return out;
}
int Partners() {  // those in the fight with this one
    int n = 0;
    for (int i = 0; i < coop::kMaxPlayers && coop::Networked(); i++) {
        Net net;
        uint32_t session;
        n += coop::OnslaughtNet(i, net, session);
    }
    return n;
}
float Turned(float a) { return std::remainder(a, 6.2831853f); }

struct Stress { float v = 0, hp = 1; uint64_t calm_at = 0; };
Stress g_stress[coop::kMaxPlayers + 1];

// ---- the director: when and where a wave's enemies come, never how many or how good (the user likes the difficulty)
enum class Stage { Build, Peak, Fade, Rest };
constexpr const char* kStageName[] = {"build", "peak", "fade", "rest"};
constexpr float kStressPeak = 70, kStressCalm = 40, kOneFight = 30;  // (players this near each other are one fight)
constexpr uint64_t kFadeMostMs = 25000;
// where a group may set out, looser each time none is found: its walk to the player, never nearer than, from another side
// than the last, not behind a player with nothing in front, under the sky
struct Rule { float walk0, walk1, near_by; bool side, behind, sky; };
constexpr Rule kRules[] = {{35, 110, 25, true, true, true}, {35, 110, 25, false, true, true}, {25, 160, 22, false, true, true}, {25, 160, 25, false, false, true}, {14, 200, 18, false, false, false}};
struct Director {
    Stage stage = Stage::Build;
    uint64_t at = 0, rest_ms = 0, sound_at = 0;
    int rests = 0, groups = 0;
    // the group setting out
    int left = 0, size = 0;
    float spot[3] = {}, side = 0;
    bool sided = false;
    uint64_t done_at = 0;
    // the search for the next
    std::vector<ai::WayIn> ways;
    size_t next = 0;
    int rule = -1;
    Person target{};
    uint64_t retry_at = 0;
    int dry = 0;
};
Director g_dir;

void ToStage(Stage s, uint64_t now) {
    float top = 0;
    for (const Stress& x : g_stress) top = std::max(top, x.v);
    LOGR("director: wave %d %s -> %s after %.1f s, stress %.0f, %d made of %d, %zu alive", g_wave.load(), kStageName[int(g_dir.stage)], kStageName[int(s)],
         double(now - g_dir.at) / 1000, double(top), g_made, g_total, g_foes.size());
    g_dir.stage = s, g_dir.at = now;
    if (s != Stage::Rest) return;
    g_dir.rests++, g_dir.rest_ms = 8000 + g_rng() % 7001, g_dir.sound_at = now + 2000;
    game::TestEvent("onslaught_rest");
}
bool Fighting(const Foe& f) { return f.fire || ai::Target(f.ch) != 0; }
void StressTick(const std::vector<Person>& people, uint64_t now) {
    const float dt = float(g_tick_ms) / 1000;
    for (const Person& a : people) {
        Stress& s = g_stress[a.who];
        const float lost = std::max(0.0f, s.hp - a.hp);
        s.hp = a.hp;
        float up = 0;
        for (const Foe& f : g_foes) {
            if (!Alive(f)) continue;
            const float d = Dist(&G<float>(f.ch + kCharPos), a.feet);
            const bool other = coop::npcs::Elsewhere(f.ch);  // (another copy runs it: near its player is fighting it)
            if (other ? d < 30 && a.who : Fighting(f) && d < 90) up += d < 12 ? 7.0f : d < 25 ? 4.0f : 1.5f;
        }
        if (lost > 0.005f || up > 0) s.calm_at = now;
        s.v += lost * 120 + std::min(up, 14.0f) * dt - (now - s.calm_at > 3000 ? 7 * dt : 0);
        s.v = std::clamp(s.v, 0.0f, 100.0f);
    }
}
void CloseKill(const float* at) {
    for (const Person& a : People()) if (Dist(a.feet, at) < 12) g_stress[a.who].v = std::min(100.0f, g_stress[a.who].v + 6);
}
bool OldSpawns() {
    static const bool old = Dev("dev_ons_oldspawns");  // (as v0.11.0's, to compare)
    return old;
}
const char* SideName(float side) {  // from where they look
    const float a = Turned(side) * 57.2958f;
    return std::fabs(a) < 45 ? "ahead" : std::fabs(a) > 135 ? "behind" : a > 0 ? "the right" : "the left";
}
// a place for the next group looked for, a few a tick; true: found, in g_dir.spot
bool Search(X86Context& ctx, const std::vector<Person>& people, uint64_t now) {
    Director& d = g_dir;
    if (d.rule < 0) {
        if (now < d.retry_at || people.empty()) return false;
        // whose they are: the calmer one's mostly, any of those fighting side by side
        const Person* to = &people[g_rng() % people.size()];
        for (const Person& a : people)
            if (Dist(a.feet, to->feet) > kOneFight && g_stress[a.who].v < g_stress[to->who].v && g_rng() % 4) to = &a;
        d.target = *to, d.rule = 0, d.next = 0, d.ways.clear();
    }
    const Rule& r = kRules[d.rule];
    if (!d.next) {
        ai::WaysTo(d.target.feet, r.walk0, r.walk1, d.ways);
        std::shuffle(d.ways.begin(), d.ways.end(), g_rng);
    }
    bool ahead = false;  // one in front already has the player's eyes
    for (const Foe& f : g_foes) {
        if (!Alive(f) || !Fighting(f)) continue;
        const float* e = &G<float>(f.ch + kCharPos);
        ahead |= std::fabs(Turned(std::atan2(e[0] - d.target.feet[0], e[2] - d.target.feet[2]) - d.target.yaw)) < 1.4f;
    }
    for (int rays = 0; d.next < d.ways.size() && rays < 2;) {
        const ai::WayIn& w = d.ways[d.next++];
        float near_by = 1e9f;
        for (const Person& a : people) near_by = std::min(near_by, Dist(a.feet, w.at));
        if (near_by < r.near_by || !InArena(w.at, 5)) continue;
        const float side = std::atan2(w.at[0] - d.target.feet[0], w.at[2] - d.target.feet[2]);
        if (r.side && d.sided && std::fabs(Turned(side - d.side)) < 1.2f) continue;
        if (r.behind && std::fabs(Turned(side - d.target.yaw)) > 1.9f && !(d.groups && ahead)) continue;
        rays++;
        float c[3] = {w.at[0], w.at[1], w.at[2]};
        if (!FloorAt(ctx, w.at[0], w.at[1], w.at[2], c[1]) || ai::Pit(c) || (r.sky && !g_indoor && !Outdoors(ctx, c)) || SeenByAny(ctx, c) || BuriedAt(ctx, c)) continue;
        std::memcpy(d.spot, c, 12);
        d.side = side, d.sided = true;
        LOGR("director: wave %d group %d from %s, %.0f m to walk, %.0f m off the nearest player, rule %d, stress %.0f, for player %d, %zu of %zu looked at",
             g_wave.load(), d.groups + 1, SideName(side - d.target.yaw), double(w.walk), double(near_by), d.rule, double(g_stress[d.target.who].v), d.target.who,
             d.next, d.ways.size());
        d.rule = -1, d.dry = 0;
        return true;
    }
    if (d.next >= d.ways.size() && (d.next = 0, ++d.rule) >= int(std::size(kRules))) {
        d.rule = -1, d.retry_at = now + 1500;
        // (nowhere three times over: found as before the director, one at a time)
        if (++d.dry >= 3) LOGR("director: no way in found: the old way for this wave");
    }
    return false;
}
// far-off shots from out there, beyond where they come from
void FarSound(float side, int shots) {
    const uint32_t p = Player();
    if (!p) return;
    const float* f = &G<float>(p + kCharPos);
    const float at[3] = {f[0] + std::sin(side) * 170, f[1] + 4, f[2] + std::cos(side) * 170};
    audible::Far(at, shots);
}
// a tick of a wave with more to come: true when one was made
bool Direct(X86Context& ctx, uint64_t now, bool room) {
    Director& d = g_dir;
    const auto people = People();
    StressTick(people, now);
    float top = 0;
    for (const Person& a : people) top = std::max(top, g_stress[a.who].v);
    const uint64_t in = now - d.at;
    const int alive = int(g_foes.size()), left = g_total - g_made;
    // (every wave of any size has a rest, a wave that never got hot too: past its middle)
    const bool owed = !d.rests && g_total >= 8 && g_made * 9 >= g_total * 5 && d.left <= 0;
    switch (d.stage) {
    case Stage::Build:
        if (top >= kStressPeak && alive) d.left = 0, ToStage(Stage::Peak, now);
        else if (owed) ToStage(Stage::Fade, now);
        break;
    case Stage::Peak:
        if (in > 4000) ToStage(Stage::Fade, now);
        return false;
    case Stage::Fade:
        if (alive <= 2 || top < kStressCalm || in > kFadeMostMs) ToStage(Stage::Rest, now);
        return false;
    case Stage::Rest:
        if (now > d.sound_at) FarSound(float(g_rng() % 628) / 100, 2 + int(g_rng() % 4)), d.sound_at = now + 3500 + g_rng() % 3000;
        if (in > d.rest_ms || (!alive && in > d.rest_ms / 2)) {
            for (Stress& s : g_stress) s.v = std::min(s.v, kStressCalm);
            ToStage(Stage::Build, now);
        }
        return false;
    }
    if (d.left <= 0) {
        const int free = std::min(WaveAlive(g_wave) - alive, left), want = std::min(left, g_wave >= 6 ? 3 : 2);
        if (!room || free < want || now - d.done_at < 2500) return false;
        if (!Search(ctx, people, now)) return false;
        d.groups++;
        d.left = d.size = std::min(free, want + int(g_rng() % 2));
        if (d.groups == 1 || d.rests) FarSound(d.side, 2);
        return false;
    }
    if (!room || now - g_last_spawn < kSpawnGapMs) return false;
    g_last_spawn = now;
    // (seen into since: no more of them there)
    if (SeenByAny(ctx, d.spot)) return d.left = 0, d.done_at = now, false;
    const bool made = SpawnOne(ctx, g_wave, d.spot, d.target.feet);
    if (--d.left <= 0) d.done_at = now;
    return made;
}

// ---- two of the cards' (ons_cards.inc)
// QUICK HANDS: from a magazine out (or a shell gun's three shells) to ready in 3 s: its first five shots hit harder
void QuickTick(uint64_t now) {
    static std::string was;
    static uint64_t from = 0, shells[3] = {};
    static int clip_was = 0;
    if (!Fx(cQuick) || !xr::Stereo()) return;
    const std::string gun = weapons::HeldCode();
    const uint32_t w = weapons::HeldWeapon(), ammo = w ? R32(w + 0xF4) : 0;
    const int clip = ammo ? int(G<uint16_t>(ammo + 0x18)) : 0;
    bool done = false;
    if (gun != was) was = gun, from = 0, shells[0] = shells[1] = shells[2] = 0;
    else if (game::VrShellGun()) {
        if (clip > clip_was) shells[0] = shells[1], shells[1] = shells[2], shells[2] = now, done = shells[0] && now - shells[0] < 3000;
        if (done) shells[0] = shells[1] = shells[2] = 0;
    } else if (const int mag = game::VrMagState(); mag) {
        if (!from) from = now;
    } else if (from && !game::VrRackOwed() && clip > 0) {
        done = now - from < 3000;
        LOGR("onslaught: a reload in %.1f s%s", double(now - from) / 1000, done ? ": quick" : "");
        from = 0;
    }
    clip_was = clip;
    if (!done) return;
    g_quick_shots = 5;
    xr::Pulse(0, 0.7f, 0.08f), xr::Pulse(1, 0.7f, 0.08f);
    game::TestEvent("onslaught_quick");
}
void KnucklesHeal() {
    const uint32_t p = Player();
    if (!p || !Fx(cKnuckles) || R32(p + kCharState) != 0) return;
    float& h = G<float>(p + kCharHealth);
    const float was = h;
    h = std::min(std::max(g_start_health, h), h + g_start_health * (Twice(cKnuckles) ? 0.5f : 0.25f));
    LOGR("onslaught: a melee kill gives back %.0f health: %.0f", double(h - was), double(h));
    game::TestEvent("onslaught_knuckles");
}

// ---- the weapon box: the game's own ammo crate (range_objects.cpp BoxShow), paid for and lifted open by hand
// (every gun, user 2026-12-29)
constexpr const char* kBoxGuns[] = {"GK1", "MGN", "M16", "MP1", "P90", "RM1", "SM3", "GRL", "SHG", "SNR", "RPG", "HVY", "ASR", "PST", "SMG", "AK1", "BNS"};
constexpr float kBoxWeight[] = {0.6f, 0.8f, 1, 1, 1, 1, 0.8f, 0.45f, 1, 0.45f, 0.45f, 0.8f, 1, 0.4f, 0.8f, 1, 0.8f};
constexpr int kBoxGunCount = int(std::size(kBoxGuns)), kBoxSpots = 6;
// (user 2026-12-30: the cards are free, the guns dear) dearer with each one bought in a run
constexpr int kBoxPrice = 1500, kBoxMore = 500, kBoxMost = 5000;
static_assert(std::size(kBoxWeight) == std::size(kBoxGuns));
constexpr uint64_t kBoxGoneMs = 12000;
std::vector<std::string> BoxCodes() { return {std::begin(kBoxGuns), std::end(kBoxGuns)}; }
// HOUSE MONEY: its first turn in a wave free (twice as strong: two)
int g_house_wave = 0, g_house_used = 0;
int BoxPrice() { return Fx(cHouse) && (g_house_wave != g_wave || g_house_used < (Twice(cHouse) ? 2 : 1)) ? 0 : std::min(kBoxMost, kBoxPrice + kBoxMore * g_spent_on_box); }
// a medkit for sale at the box: every wave on easy, one in three on normal and black ops, one in five on hard; which, by the
// place, the same on every copy
bool MedkitWave(int wave) {
    const int n = kMedkitEvery[g_difficulty];
    if (n == 1) return true;
    if (wave < 1) return false;
    const uint32_t block = uint32_t(wave - 1) / uint32_t(n);
    return (wave - 1) % n == int(((block + 1) * 2654435761u + uint32_t(Level() * 31 + Here()) * 40503u) >> 13) % n;
}
bool Good(int g) {
    for (const char* c : {"HVY", "ASR", "SHG", "M16", "AK1", "BNS", "GRL", "SNR", "RPG"}) if (!std::strcmp(kBoxGuns[g], c)) return true;
    return false;
}
bool Top(int g) { return !std::strcmp(kBoxGuns[g], "GRL") || !std::strcmp(kBoxGuns[g], "SNR") || !std::strcmp(kBoxGuns[g], "RPG"); }
constexpr float kBoxFloor = 2 * range::kCrateH, kBoxHinge = kBoxFloor + range::kCrateHingeY;
struct Box {
    bool on = false;
    float at[3] = {}, yaw = 0, lid = 0;
    std::vector<std::array<float, 4>> spots;
    bool told_on = false;
    int house_waits = 0;
    uint64_t since_level = 0;
    int looked = 0, spot = -1, uses = 0, until = 5;
    uint64_t look_at = 0, moved_at = 0, told_at = 0, refused_at = 0;
    // this copy's turn: 0 none, 1 paid (the lid in a hand or let go of), 2 open
    int state = 0, gun = 0, rec = -1, hand = -1, last = -1, plain = 0;
    float grabbed = 0, lid_peak = 0;
    bool creaked = false, closing = false;  // (its sounds, once each a turn)
    // the medkit at one end and the grenades at the other (user 2026-12-29), one of each a wave: pickups, the wave bought in
    int extra[2] = {-1, -1}, extra_wave[2] = {-1, -1};
    uint8_t extra_tries[2] = {};
    uint8_t seq = 0;
    uint64_t since = 0;
    bool grip_was[2] = {true, true};
    // a partner's
    int theirs = -1, their_rec = -1;
    uint8_t their_seq = 0, their_state = 0;
    uint32_t took = 0;
    uint8_t took_seq = 0;
    // the gun just taken out: its rounds put right
    std::string filled;
    uint64_t fill_until = 0;
};
Box g_box;
std::atomic<int> g_lid_hands{0};
std::mutex g_box_lock;  // (the tag's: render thread)
std::atomic<uint64_t> g_box_ready{0};  // when it could last be opened by this player: shut, nobody at it, the money there

// one of its guns: never one carried, never the last again, a top one by the sixth try
int RollBox(X86Context& ctx) {
    Box& b = g_box;
    const auto have = weapons::CarriedCodes();
    bool no[kBoxGunCount] = {};
    for (int g = 0; g < kBoxGunCount; g++) no[g] = g == b.last || std::find(have.begin(), have.end(), kBoxGuns[g]) != have.end();
    for (int tries = 0; tries < kBoxGunCount; tries++) {
        float w[kBoxGunCount] = {}, sum = 0;
        for (int pass = b.plain >= 5 ? 0 : 1; pass < 2 && sum <= 0; pass++)
            for (int g = 0; g < kBoxGunCount; g++) if (!no[g] && (pass || Top(g))) sum += w[g] = kBoxWeight[g] * (Good(g) ? kBoxLuck[g_difficulty] : 1.0f);
        if (sum <= 0) break;
        float r = std::uniform_real_distribution<float>(0, sum)(g_rng);
        int g = 0;
        while (g < kBoxGunCount - 1 && (w[g] <= 0 || r >= w[g])) r -= w[g++];
        while (g > 0 && w[g] <= 0) g--;
        weapons::KeepSlots(2);
        const bool model = weapons::EnsureGunModel(ctx, kBoxGuns[g]);
        weapons::KeepSlots(2);
        if (!model) { no[g] = true, LOGR("box: no room for the %s's model", kBoxGuns[g]); continue; }
        b.plain = Top(g) ? 0 : b.plain + 1, b.last = g;
        return g;
    }
    return -1;
}
void BoxAxes(float* x, float* z) {
    const float a = g_box.yaw * 0.0174533f;
    z[0] = std::sin(a), z[1] = 0, z[2] = std::cos(a), x[0] = z[2], x[1] = 0, x[2] = -z[0];
}
int LayBoxGun(X86Context& ctx, int gun, float* m) {
    float x[3], z[3];
    BoxAxes(x, z);
    // on its side in the box, the muzzle along it (a rack's: its left the first row, its top the second)
    const float back = 0.18f;
    const float f[16] = {0, 1, 0, 0, z[0], 0, z[2], 0, x[0], 0, x[2], 0, g_box.at[0] - x[0] * back, g_box.at[1] + kBoxFloor + 0.09f, g_box.at[2] - x[2] * back, 1};
    std::memcpy(m, f, sizeof f);
    weapons::RackReclaim(ctx);
    return weapons::RackGun(ctx, kBoxGuns[gun], m, 1);
}
float g_box_m[2][16];
void BoxSound(float pitch, float volume) {
    const float at[3] = {g_box.at[0], g_box.at[1] + 0.6f, g_box.at[2]};
    game::VrMagSoundAt(at, pitch, volume);
}
void LidSound(game::BoxClip clip, float volume = 1) {
    const float at[3] = {g_box.at[0], g_box.at[1] + 0.6f, g_box.at[2]};
    game::VrBoxSoundAt(at, clip, volume);
}
// where the box stands first, in a house picked by hand: level, section, a place in it (the rest of its places are found)
struct BoxHouse { int level, section; float at[3]; };
constexpr BoxHouse kBoxHouses[] = {
    {5, 7, {-25.2f, 13.2f, 294.5f}},  // the bombed square's far end, the wrecked house's ground floor (user 2026-12-29)
};
const BoxHouse* House() {
    for (const auto& h : kBoxHouses) if (h.level == Level() && h.section == Here()) return &h;
    return nullptr;
}
// a place by a wall next to the ways, off them, 20 m from the start and 15 from the others
bool BoxPlace(X86Context& ctx, std::array<float, 4>& out) {
    static float best[4], by[3];  // (and the way it was found from)
    static bool in_house;
    const BoxHouse* house = g_box.spots.empty() && g_box.looked <= 40 ? House() : nullptr;
    in_house = house;
    auto good = [](X86Context& c, const float* way) {
        float p[3] = {way[0], way[1], way[2]};
        if (!FloorAt(c, way[0], way[1] + 0.3f, way[2], p[1])) return false;  // (a way's height isn't the ground's)
        if (!InArena(p, 8) || (!g_indoor && !in_house && !Outdoors(c, p)) || !ai::OnMain(p)) return false;
        for (const auto& s : g_box.spots) if (Dist(s.data(), p) < 15) return false;
        float wall = 99;
        const float eye[3] = {p[0], p[1] + 0.45f, p[2]};
        for (int k = 0; k < 8; k++) {
            const float a = float(k) * 0.7854f, dx = std::sin(a), dz = std::cos(a);
            float hit = 99;
            for (float r = 1.2f; r <= 3.2f && hit > 90; r += 0.25f) {
                const float to[3] = {p[0] + dx * r, eye[1], p[2] + dz * r};
                if (!ClearLine(c, eye, to)) hit = r;
            }
            // (few walls stand 1 to 3 m from a way: past the first looks, 1.5 m off it in the open does)
            const bool open = !in_house && g_box.looked > 32 && hit > 90;
            if ((hit > 90 && !open) || hit >= wall) continue;
            const float r = open ? 1.5f : std::max(hit - 0.55f, 0.6f);
            if (open) hit = 80;
            float y, at[3] = {p[0] + dx * r, p[1], p[2] + dz * r};
            // (level under its two ends, and room for them)
            bool ok = true;
            float lo = 99, hi = -99;
            for (float e : {-0.75f, 0.0f, 0.75f}) {
                const float q[3] = {at[0] + dz * e, p[1], at[2] - dx * e};
                if (!FloorAt(c, q[0], q[1] + 0.3f, q[2], y) || std::fabs(y - p[1]) > 0.2f) { ok = false; break; }
                lo = std::min(lo, y), hi = std::max(hi, y);
                const float a0[3] = {at[0], p[1] + 0.45f, at[2]}, a1[3] = {q[0] + dz * e * 0.15f, p[1] + 0.45f, q[2] - dx * e * 0.15f};
                if (e != 0.0f && !ClearLine(c, a0, a1)) { ok = false; break; }
            }
            // (gravestones and the like: a line goes by them, a body doesn't)
            const float a0[3] = {at[0] + dz * 0.6f, lo, at[2] - dx * 0.6f}, a1[3] = {at[0] - dz * 0.6f, lo, at[2] + dx * 0.6f}, mid[3] = {at[0], lo, at[2]};
            if (!ok || hi - lo > 0.12f || !ai::Clear(c, p, mid) || !ai::Clear(c, a0, a1) || !ai::Clear(c, a1, a0)) continue;
            std::memcpy(by, p, 12);
            wall = hit, best[0] = at[0], best[1] = lo, best[2] = at[2], best[3] = (a + 3.14159f) * 57.2958f;  // (its front to the way)
        }
        return wall < 90;
    };
    // (by the walk there, and not a roof's: a player has no ladder)
    static std::vector<ai::WayIn> ways;
    static float from[3] = {};
    static bool small = false;
    if (ways.empty() || Dist(from, g_start) > 1 || small != (g_radius < 45)) {
        std::memcpy(from, g_start, 12), small = g_radius < 45;
        ai::WaysTo(g_start, small ? 8.0f : 20.0f, 150, ways, true);  // (from the start: a ledge is only left, user 2026-12-29)
        float lo = 1e9f, hi = -1e9f;
        for (const auto& w : ways) lo = std::min(lo, w.at[1]), hi = std::max(hi, w.at[1]);
        if (ways.empty()) return g_box.looked--, false;  // (not loaded yet)
        std::erase_if(ways, [](const ai::WayIn& w) { return std::fabs(w.at[1] - g_start[1]) >= 6; });
        LOGR("box: %zu places within a walk of the start (%.1f), heights %.1f to %.1f", ways.size(), double(g_start[1]), double(lo), double(hi));
    }
    bool found = false;
    int why[5] = {};
    if (house) {
        std::vector<const float*> in;
        // (however near the start is to it)
        static std::vector<ai::WayIn> near_in;
        if (near_in.empty() || g_box.house_waits % 20 == 0) ai::WaysTo(g_start, 3, 150, near_in, true);
        for (const auto& w : near_in) if (Dist(w.at, house->at) < 7 && std::fabs(w.at[1] - house->at[1]) < 1.2f) in.push_back(w.at);
        for (int tries = 0; tries < 3 && !found && !in.empty(); tries++) found = good(ctx, in[g_rng() % in.size()]) && !Outdoors(ctx, best);
        // (its end of the map loads later than the start's: the ways looked for again, those looks not counted, 20 s)
        if (in.empty() && ++g_box.house_waits < 400) {
            return g_box.looked--, false;
        }
        if (!found) return false;  // (its forty looks out: as anywhere)
    }
    for (int tries = 0; tries < 3 && !found && !ways.empty(); tries++) {
        const float* q = ways[g_rng() % ways.size()].at;
        found = std::fabs(q[1] - g_start[1]) < 6 && good(ctx, q);
        if (!found) why[std::fabs(q[1] - g_start[1]) >= 6 ? 0 : !InArena(q, 8) ? 1 : !g_indoor && !Outdoors(ctx, q) ? 2 : !ai::OnMain(q) ? 3 : 4]++;
    }
    if (!found) {
        if (g_box.looked % 40 == 0) LOGR("box: none of 3: %d too high or low, %d by the wall, %d under a roof, %d off the ways, %d no room", why[0], why[1], why[2], why[3], why[4]);
        return false;
    }
    if (!ai::PlayerWay(ctx, g_start, by, FloorAt)) {
        if (static int told = 0; told++ < 40) LOGR("box: %.1f %.1f %.1f: a player can't walk there", double(best[0]), double(best[1]), double(best[2]));
        return false;
    }
    out = {best[0], best[1], best[2], best[3]};
    return true;
}
// the medkit and the grenades: the game's own, on the ground at the box's ends
void ExtrasAway() {
    for (int& r : g_box.extra)
        if (r >= 0) weapons::RackClear(r), r = -1;
}
void ExtrasTick(X86Context& ctx, uint64_t now, const xr::Hand* h, const bool* edge, bool hands) {
    Box& b = g_box;
    const uint32_t p = Player();
    float x[3], z[3];
    BoxAxes(x, z);
    static constexpr const char* kWhat[2] = {"_MED", "_HGR"};
    static uint64_t told[2] = {}, look_at = 0;
    for (int e = 0; e < 2; e++) {
        const float side = (e ? 1.0f : -1.0f) * (range::kCrateHalfW + (e ? 0.42f : 0.38f));
        const float at[3] = {b.at[0] + x[0] * side, b.at[1] + 0.02f, b.at[2] + x[2] * side};
        const float m[16] = {x[0], 0, x[2], 0, 0, 1, 0, 0, z[0], 0, z[2], 0, at[0], at[1], at[2], 1};
        const bool here = b.extra_wave[e] != g_wave.load() && (e || MedkitWave(g_wave));
        if (!here) { if (b.extra[e] >= 0) weapons::RackClear(b.extra[e]), b.extra[e] = -1; continue; }
        if (b.extra[e] >= 0 && !weapons::RackHolds(b.extra[e], m)) b.extra[e] = -1;
        if (b.extra[e] < 0) {
            if (now < look_at || b.extra_tries[e] > 5) continue;
            look_at = now + 500, b.extra_tries[e]++;
            weapons::RackReclaim(ctx);
            b.extra[e] = weapons::RackExtra(ctx, kWhat[e], m);
            continue;
        }
        const int price = e ? kGrenadesPrice : kHealthPrice + kHealthMore * g_healths;
        const std::string name = e ? "TWO GRENADES" : "MEDKIT";
        if (!hands || g_over) continue;
        for (int k = 0; k < 2; k++) {
            float q[3], v[3];
            if (!h[k].ok || !game::VrHandWorld(k, q, v)) continue;
            const float up = q[1] - at[1], flat = Flat(q, at);
            if (flat > 0.42f || up < -0.3f || up > 0.75f) continue;
            if (now - told[e] > 12000) told[e] = now, Hint(name + ", $" + std::to_string(price) + ": GRIP TO BUY");
            if (!edge[k] || (g_lid_hands >> k & 1)) continue;
            const char* why = Cursed(e ? uNoGrenades : uNoMedkits) ? "NOT WITH THE CARD YOU ATE" : g_cash < price ? "NOT ENOUGH MONEY"
                              : e ? (G<uint16_t>(p + kCharGrenades) >= kGrenadesMax ? "YOU CARRY ALL YOU CAN" : nullptr)
                                  : G<uint8_t>(p + kPlayerMedkits) >= kMedkitMax ? "YOU CARRY ALL YOU CAN" : nullptr;
            if (why) { Hint(why), xr::Pulse(k, 0.4f, 0.12f); continue; }
            g_cash -= price;
            if (e) G<uint16_t>(p + kCharGrenades) = uint16_t(std::min(kGrenadesMax, G<uint16_t>(p + kCharGrenades) + 2));
            else g_healths++, G<uint8_t>(p + kPlayerMedkits) = uint8_t(std::min(kMedkitMax, G<uint8_t>(p + kPlayerMedkits) + 1));
            weapons::RackClear(b.extra[e]), b.extra[e] = -1, b.extra_wave[e] = g_wave;
            xr::Pulse(k, 0.6f, 0.05f);
            game::VrMagSoundAt(at, 1.1f, 0.8f);
            Hint("BOUGHT: " + name);
            LOGR("box: %s bought for %d, cash %d (medkits %u, grenades %u)", name.c_str(), price, g_cash.load(), G<uint8_t>(p + kPlayerMedkits), G<uint16_t>(p + kCharGrenades));
            game::TestEvent(e ? "box_grenades" : "box_medkit");
            break;
        }
    }
}
void PutBox(int spot, uint64_t now, bool moved) {
    Box& b = g_box;
    std::lock_guard lock(g_box_lock);
    ExtrasAway();
    const auto& s = b.spots[size_t(spot)];
    std::memcpy(b.at, s.data(), 12), b.yaw = s[3], b.spot = spot, b.on = true, b.lid = 0, b.uses = 0, b.until = 4 + int(g_rng() % 4), b.moved_at = now;
    LOGR("box: %s %.1f %.1f %.1f facing %.0f, place %d of %zu, moves after %d", moved ? "moved to" : "stands at", double(b.at[0]), double(b.at[1]), double(b.at[2]), double(b.yaw), spot,
         b.spots.size(), b.until);
}
bool BoxBuy(X86Context& ctx, uint64_t now) {
    Box& b = g_box;
    const int price = BoxPrice();
    if (g_cash < price) {
        // (at once, each time: said behind other hints, and with the hand's own sound, it felt like a box that wouldn't open,
        // user 2026-12-30)
        if (now - b.refused_at > 1500) b.refused_at = now, HintNow("YOU NEED $" + std::to_string(price - g_cash) + " MORE: THE BOX COSTS $" + std::to_string(price));
        LOGR("box: locked: %d of %d", g_cash.load(), price);
        return false;
    }
    const int g = RollBox(ctx);
    if (g < 0) return false;
    if (!price) {
        if (g_house_wave != g_wave) g_house_wave = g_wave, g_house_used = 0;
        g_house_used++;
        Hint("ON THE HOUSE");
        game::TestEvent("house_money");
    }
    g_cash -= price, g_spent_on_box += price > 0;
    b.gun = g, b.state = 1, b.seq = uint8_t(b.seq + 1), b.since = now, b.rec = -1;
    LOGR("box: paid %d, cash %d: a %s in it", price, g_cash.load(), kBoxGuns[g]);
    return true;
}
void BoxOpen(X86Context& ctx, uint64_t now) {
    Box& b = g_box;
    b.state = 2, b.since = now, b.hand = -1;
    b.rec = LayBoxGun(ctx, b.gun, g_box_m[0]);
    Hint(std::string("THE BOX: ") + GunName(kBoxGuns[b.gun]));
    game::TestEvent("box_open");
    if (b.rec < 0) weapons::GiveCode(ctx, kBoxGuns[b.gun]), b.state = 0, LOGR("box: the %s couldn't be laid in it: given", kBoxGuns[b.gun]);
}
void BoxDone(uint64_t now, const char* how) {
    Box& b = g_box;
    LOGR("box: the %s %s", kBoxGuns[b.gun], how);
    if (b.rec >= 0) weapons::RackClear(b.rec);
    b.rec = -1, b.state = 0, b.since = now, b.uses++;
}
void BoxTaken(uint64_t now, int gun) {
    g_box.filled = kBoxGuns[gun], g_box.fill_until = now + 4000;
    game::TestEvent("box_taken");
}
void BoxGone(X86Context& ctx) {
    std::lock_guard lock(g_box_lock);
    const uint8_t seq = g_box.seq;
    g_lid_hands = 0;
    range::BoxShow(ctx, nullptr);
    g_box = Box{};
    g_box.seq = seq;
}
void BoxTick(X86Context& ctx, uint64_t now) {
    Box& b = g_box;
    const uint32_t p = Player(), world = R32(kWorld);
    static const bool off = Dev("dev_ons_nobox");
    if (!p || off || !range::HasMesh(range_models::kCrateLid)) return;
    float* feet = &G<float>(p + kCharPos);
    const bool up = R32(p + kCharState) == 0;
    const float dt = float(g_tick_ms) / 1000;
    // where: the host's to say
    b.theirs = -1;
    Net net;
    for (int i = 0; i < coop::kMaxPlayers && coop::Networked(); i++) {
        Net n;
        uint32_t session;
        if (!coop::OnslaughtNet(i, n, session)) continue;
        if (!RunsWaves() && i == 0) {
            const bool there = n.box_on && std::isfinite(n.box_at[0]) && std::isfinite(n.box_at[1]) && std::isfinite(n.box_at[2]) && std::isfinite(n.box_yaw);
            if (there && (!b.on || Dist(n.box_at, b.at) > 0.05f)) {
                std::lock_guard lock(g_box_lock);
                if (b.on) Hint("THE WEAPON BOX HAS MOVED");
                ExtrasAway();
                std::memcpy(b.at, n.box_at, 12), b.yaw = n.box_yaw, b.on = true, b.lid = 0, b.moved_at = now;
                LOGR("box: the host's stands at %.1f %.1f %.1f", double(b.at[0]), double(b.at[1]), double(b.at[2]));
            }
        }
        if (n.box_state && b.theirs < 0) b.theirs = i, net = n;
        // (this copy's gun taken out by that one)
        if (b.state == 2 && n.took == coop::OwnSession() && n.took_seq == b.seq) BoxDone(now, "taken by a partner");
    }
    // (it stands at one of the first three; the rest are looked for after)
    if (RunsWaves() && (!b.on || (b.looked < 120 && int(b.spots.size()) < kBoxSpots)) && now >= b.look_at && (g_center_set || !g_anywhere)) {
        b.look_at = now + 50;  // (three places a look: no hitch)
        // (the blocked ways first: a box behind a shut door else. 15 s at most: the old enemies' brain never looks)
        if (!b.since_level) b.since_level = now;
        if (!ai::LinksKnown() && now - b.since_level < 15000) return;
        std::array<float, 4> s;
        if (b.looked < 120 && int(b.spots.size()) < kBoxSpots && (b.looked++, BoxPlace(ctx, s))) b.spots.push_back(s);
        if (b.spots.empty() || (b.looked < 120 && b.spots.size() < 3)) {
            if (b.looked == 120 && !b.told_on) b.told_on = true, LOGR("box: no place for it here");
            return;
        }
        if (!b.on) PutBox(House() && Dist(b.spots[0].data(), House()->at) < 10 ? 0 : int(g_rng() % b.spots.size()), now, false);
        if (!b.told_on) b.told_on = true, Hint("A WEAPON BOX IS IN THE ARENA: $" + std::to_string(BoxPrice()));
    }
    if (!b.on) return;
    // (the pickups' 64 places: some always free, for its gun, its medkit and what the enemies drop)
    static uint64_t room_at = 0;
    if (now - room_at > 1000) {
        room_at = now;
        uint64_t keep = 0;
        for (int r : {b.rec, b.their_rec, b.extra[0], b.extra[1]}) if (r >= 0) keep |= uint64_t(1) << r;
        weapons::RackRoom(ctx, feet, 12, keep);
    }
    float x[3], z[3];
    BoxAxes(x, z);
    auto local = [&](const float* q, float* l) {
        const float r[3] = {q[0] - b.at[0], q[1] - b.at[1], q[2] - b.at[2]};
        l[0] = r[0] * x[0] + r[2] * x[2], l[1] = r[1], l[2] = r[0] * z[0] + r[2] * z[2];
    };
    // the lid by hand
    float want = b.state == 2 ? 1.0f : 0.0f;
    xr::Hand h[2];
    float head[3];
    const bool hands = xr::Stereo() && xr::Hands(h[0], h[1], head);
    bool edges[2] = {};
    for (int k = 0; k < 2; k++) {
        const bool grip = hands && h[k].ok && h[k].grip > (b.grip_was[k] ? 0.35f : 0.6f), edge = grip && !b.grip_was[k];
        b.grip_was[k] = grip || !hands || !h[k].ok;  // (a hand lost and seen again isn't a new grip)
        edges[k] = edge && up;
        if (!grip) g_lid_hands &= ~(1 << k);
        float at[3], vel[3], l[3];
        if (!hands || !h[k].ok || !up || !game::VrHandWorld(k, at, vel)) { if (b.hand == k) b.hand = -1; continue; }
        local(at, l);
        const float angle = std::atan2(l[1] - kBoxHinge, l[2] - range::kCrateHingeZ);
        if (b.hand == k) {
            if (!grip || l[2] > 1.2f) { b.hand = -1; continue; }
            const float open = std::clamp((angle - b.grabbed) / 1.9f, 0.0f, 1.0f);
            want = std::max(want, open);
            if (int(open * 12) != int(b.lid * 12)) xr::Pulse(k, 0.3f, 0.02f);
            continue;
        }
        if (edge && l[0] * l[0] + l[2] * l[2] < 2.2f && std::fabs(l[1]) < 1.8f)
            LOGR("box: a grip by it at %.2f %.2f %.2f (state %d, partner %d)", double(l[0]), double(l[1]), double(l[2]), b.state, b.theirs);
        const bool at_lid = std::fabs(l[0]) < 0.85f && l[1] > 0.35f && l[1] < 0.95f && l[2] > -0.3f && l[2] < 0.5f;
        if (!edge || !at_lid || (b.state == 0 && now - b.since < 2500) || b.hand >= 0 || b.state == 2 || b.theirs >= 0 || g_over) continue;
        // (refused: the lid knocks shut in the hand, no sound of a lid taken)
        if (b.state == 0 && !BoxBuy(ctx, now)) { LidSound(game::BoxClip::Slam, 0.35f), xr::Pulse(k, 0.8f, 0.12f); continue; }
        LidSound(game::BoxClip::Touch);
        b.hand = k, b.grabbed = angle, g_lid_hands |= 1 << k;
        xr::Pulse(k, 0.5f, 0.05f);
        LOGR("box: the lid in the %s hand at %.2f %.2f %.2f", k ? "right" : "left", double(l[0]), double(l[1]), double(l[2]));
    }
    ExtrasTick(ctx, now, h, edges, hands);
    if (b.state == 1 && (b.lid > 0.47f || (b.hand < 0 && now - b.since > 20000))) BoxOpen(ctx, now), want = 1;
    if (b.state == 2) {
        if (!weapons::RackHolds(b.rec, g_box_m[0])) b.rec = -1, BoxTaken(now, b.gun), BoxDone(now, "taken out");
        else if (now - b.since > kBoxGoneMs) BoxDone(now, "left in it: gone");
    }
    // a partner's turn: its lid, and the gun here to be taken too
    if (b.theirs >= 0) {
        want = float(net.box_lid) / 255;
        if (net.box_state == 2 && net.box_gun < kBoxGunCount && b.their_rec < 0 && b.their_seq != net.box_seq) {
            b.their_seq = net.box_seq;
            b.their_rec = LayBoxGun(ctx, net.box_gun, g_box_m[1]);
        }
        if (b.their_rec >= 0 && net.box_state == 2 && !weapons::RackHolds(b.their_rec, g_box_m[1])) {
            Net n;
            uint32_t session = 0;
            coop::OnslaughtNet(b.theirs, n, session);
            b.their_rec = -1, b.took = session, b.took_seq = net.box_seq;
            BoxTaken(now, net.box_gun);
            LOGR("box: the partner's %s taken out here", kBoxGuns[net.box_gun]);
        }
    }
    if (b.their_rec >= 0 && (b.theirs < 0 || net.box_state != 2)) weapons::RackClear(b.their_rec), b.their_rec = -1;
    if (b.their_state && b.theirs < 0) b.uses++;
    if (!b.their_state && b.theirs >= 0) LidSound(game::BoxClip::Touch);
    b.their_state = b.theirs >= 0;
    // (shut by itself in 0.45 s, slow then faster: the squeak, then the slam)
    const float was = b.lid, up_rate = b.hand >= 0 ? 6.0f : 2.2f, down_rate = b.hand >= 0 || b.state || b.theirs >= 0 ? up_rate : 1.5f + 1.8f * (1 - b.lid);
    b.lid += std::clamp(want - b.lid, -down_rate * dt, up_rate * dt);
    // the lid's sounds (the user's open-box and close-box, 2026-12-30): the creak as it lifts, the hinge's squeak as it shuts, the slam
    b.lid_peak = std::max(b.lid_peak, b.lid);
    if (b.lid > was && b.lid > 0.05f && !b.creaked) b.creaked = true, LidSound(game::BoxClip::Creak), LOGR("box: the lid creaks open");
    if (b.lid < was && was > 0.6f && !b.closing && !b.state && b.theirs < 0) b.closing = true, LidSound(game::BoxClip::Squeak), LOGR("box: the lid squeaks shut");
    if (b.lid <= 0.001f && b.lid_peak > 0) {
        // (user 2026-12-30: the slam felt, by anyone near it)
        if (b.lid_peak > 0.1f && up && Dist(feet, b.at) < 2.5f)
            for (int k = 0; k < 2; k++) xr::Pulse(k, 0.4f + 0.5f * std::min(1.0f, b.lid_peak), 0.07f);
        if (b.lid_peak > 0.1f) LidSound(game::BoxClip::Slam, 0.5f + 0.5f * std::min(1.0f, b.lid_peak * 2)), LOGR("box: the lid down");
        b.lid_peak = 0, b.creaked = b.closing = false;
    }
    // its rounds: the pickup's 300 made a magazine's, four spare
    if (!b.filled.empty() && now > b.fill_until - 3300) {
        if (weapons::HeldCode() == b.filled) weapons::RackSpares();
        if (now > b.fill_until) b.filled.clear();
    }
    // moved after its uses
    if (RunsWaves() && b.uses >= b.until && b.state == 0 && b.theirs < 0 && b.lid < 0.02f && now - b.since > 3000) {
        BoxSound(0.6f, 1);
        if (b.spots.size() > 1) PutBox(int((size_t(b.spot) + 1 + g_rng() % (b.spots.size() - 1)) % b.spots.size()), now, true), BoxSound(0.6f, 1), Hint("THE WEAPON BOX HAS MOVED");
        else b.uses = 0;
    }
    if (up && !g_over && b.state == 0 && b.theirs < 0 && now - b.since >= 2500 && g_cash >= BoxPrice()) g_box_ready = now;
    // solid to the player
    float l[3];
    local(feet, l);
    if (up && l[1] > -0.8f && l[1] < 0.9f) {
        const float X = range::kCrateHalfW + 0.22f, Z = range::kCrateHalfD + 0.22f;
        if (std::fabs(l[0]) < X && std::fabs(l[2]) < Z) {
            const float ex = X - std::fabs(l[0]), ez = Z - std::fabs(l[2]);
            const float mx = ex < ez ? std::copysign(ex, l[0]) : 0, mz = ex < ez ? 0 : std::copysign(ez, l[2]);
            float* last = &G<float>(world + kWorldLastPos);
            for (int i = 0; i < 3; i += 2) feet[i] = last[i] = feet[i] + x[i] * mx + z[i] * mz;
        }
    }
    if (up && Dist(feet, b.at) < 3.5f && now - b.told_at > 45000 && b.state == 0) b.told_at = now, Hint((BoxPrice() ? "WEAPON BOX, $" + std::to_string(BoxPrice()) : std::string("WEAPON BOX, FREE THIS TIME")) + ": GRIP THE LID AND LIFT IT");
    const range::BoxLook look{{b.at[0], b.at[1], b.at[2]}, b.yaw, b.lid};
    range::BoxShow(ctx, &look);
}

// ---- co-op: down, a partner has 20 s to get this one up by the hand (3 s of it): no life lost then
constexpr uint64_t kFallenMs = 20000, kHelpMs = 3000;
bool PartnerUp() {
    for (int i = 0; i < coop::kMaxPlayers && coop::Networked(); i++) {
        Net n;
        uint32_t session;
        if (!coop::OnslaughtNet(i, n, session)) continue;
        coop::PartnerScope scope(i);
        if (coop::PartnerInLevel() && !coop::PartnerDown()) return true;
    }
    return false;
}
void HelpTick(uint64_t now) {
    const uint32_t p = Player();
    static uint64_t told = 0;
    uint32_t who = 0;
    if (p && R32(p + kCharState) == 0)
        for (int i = 0; i < coop::kMaxPlayers && coop::Networked() && !who; i++) {
            Net n;
            uint32_t session;
            float at[3];
            if (!coop::OnslaughtNet(i, n, session) || !(n.flags & 2) || !coop::PartnerFallen(i, at)) continue;
            if (now - told > 20000) told = now, Hint("YOUR PARTNER IS DOWN: GRIP THEIR HAND FOR 3 SECONDS");
            bool held = !xr::Stereo() && Dist(&G<float>(p + kCharPos), at) < 1.5f;
            xr::Hand h[2];
            float head[3], q[3], v[3];
            if (xr::Stereo() && xr::Hands(h[0], h[1], head))
                for (int k = 0; k < 2; k++)
                    if (h[k].ok && h[k].grip > 0.5f && game::VrHandWorld(k, q, v) && Flat(q, at) < 1.1f && q[1] - at[1] < 1.0f && q[1] - at[1] > -0.4f) {
                        held = true;
                        if (now - g_help_pulse > 400) g_help_pulse = now, xr::Pulse(k, 0.4f, 0.05f);
                    }
            if (held) who = session;
        }
    if (who != g_help) g_help = who, g_help_ms = 0;
    else if (who) {
        const uint64_t need = HelpNeed(), was = g_help_ms;
        g_help_ms = std::min<uint64_t>(need, g_help_ms + g_tick_ms);
        if (g_help_ms >= need && was < need) AdrenalineOn(CoopLevel(cAdren));
    }
}
bool Helped() {
    for (int i = 0; i < coop::kMaxPlayers && coop::Networked(); i++) {
        Net n;
        uint32_t session;
        if (coop::OnslaughtNet(i, n, session) && n.help == coop::OwnSession() && n.help_pct >= 100) return true;
    }
    return false;
}
