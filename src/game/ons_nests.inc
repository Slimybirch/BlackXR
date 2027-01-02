// onslaught.cpp's: the snipers' and rocketeers' places (user 2026-12-31: elevated if possible, seen and seeing, no way to the
// player needed; behind the edge between shots), looked for a few lines a tick round the players: down onto what's high,
// from there toward the player to its edge, back from it to where nobody sees. And who's under the ground.
std::vector<NestSpot> g_nests;
NestSpot g_nest_new;     // one found, its way back being looked for
int g_nest_way = -1;     // which of them is next; -1 none
int g_nest_tries = 0, g_nest_ticks = 0;
float g_nest_us = 0, g_nest_worst = 0;
std::vector<std::array<float, 3>> g_nest_bad;  // where one fell, this level
// a floor to a body too, not to bullets alone (a rocketeer put on such a ledge was dead the next frame, 2026-12-31)
bool Floored(X86Context& ctx, const float* p) {
    const float a[3] = {p[0], p[1] + 0.6f, p[2]}, b[3] = {p[0], p[1] - 1.2f, p[2]};
    return !ai::Clear(ctx, a, b);
}

// a head there and a player's eyes: each sees the other (the world's faces stop a line from their front alone)
bool Sees(X86Context& ctx, const float* feet, const float* eye) {
    const float head[3] = {feet[0], feet[1] + 1.55f, feet[2]}, chest[3] = {feet[0], feet[1] + 1.15f, feet[2]};
    return ClearLine(ctx, head, eye) && ClearLine(ctx, eye, head) && ClearLine(ctx, eye, chest);
}
// a step on over the same ground, nothing in the way
bool LevelStep(X86Context& ctx, const float* from, float* to) {
    const float a[3] = {to[0], from[1] + 1.1f, to[2]}, b[3] = {to[0], from[1] - 0.6f, to[2]};
    float y;
    if (!GroundOn(ctx, a, b, y) || std::fabs(y - from[1]) > 0.35f) return false;
    to[1] = y;
    const float h0[3] = {from[0], from[1] + 0.9f, from[2]}, h1[3] = {to[0], y + 0.9f, to[2]};
    return ClearLine(ctx, h0, h1) && ClearLine(ctx, h1, h0);
}
bool NestGood(X86Context& ctx, const NestSpot& s, const std::vector<Person>& people, bool to_place, uint32_t but = 0) {
    bool seen = false;
    for (const Person& a : people) {
        const float eye[3] = {a.feet[0], a.feet[1] + 1.6f, a.feet[2]}, d = Dist(a.feet, s.at);
        if (d < 16) return false;
        if (to_place && s.open && std::fabs(Turned(std::atan2(s.at[0] - a.feet[0], s.at[2] - a.feet[2]) - a.yaw)) < 1.9f) return false;
        if (!seen && d < 80 && s.at[1] - a.feet[1] > 2.4f) seen = Sees(ctx, s.at, eye);
    }
    if (!seen || !to_place) return seen;
    for (const Foe& f : g_foes)
        if (f.ch != but && Alive(f) && Dist(&G<float>(f.ch + kCharPos), s.at) < 5) return false;
    return s.open || !SeenByAny(ctx, s.back);
}
bool LookForNest(X86Context& ctx, const Person& to, NestSpot& s) {
    std::uniform_real_distribution<float> u(0, 1);
    static constexpr float kUp[] = {5, 8, 12, 17, 24, 34};
    const float a = u(g_rng) * 6.2832f, r = 20 + 45 * u(g_rng), up = kUp[g_rng() % 6];
    const float* pl = to.feet;
    const float top[3] = {pl[0] + std::sin(a) * r, pl[1] + up, pl[2] + std::cos(a) * r}, low[3] = {top[0], pl[1] + 2.6f, top[2]};
    float at[3] = {top[0], 0, top[2]};
    g_nest_tries++;
    if (!GroundOn(ctx, top, low, at[1]) || at[1] - pl[1] > r * 0.85f || at[1] - pl[1] < 2.6f) return false;
    // to its edge, as far as the player's in sight from
    const float dx = (pl[0] - at[0]) / r, dz = (pl[2] - at[2]) / r, eye[3] = {pl[0], pl[1] + 1.6f, pl[2]};
    bool sees = false;
    for (int i = 0; i < 9 && !(sees = Sees(ctx, at, eye)); i++) {
        float n[3] = {at[0] + dx * 0.9f, at[1], at[2] + dz * 0.9f};
        if (!LevelStep(ctx, at, n)) return false;
        std::memcpy(at, n, 12);
    }
    if (!sees) return false;
    // room to stand: not a wall's top, a pole or a wire, nor under a low beam
    for (int i = 0; i < 4; i++) {
        float n[3] = {at[0] + (i < 2 ? (i ? 0.4f : -0.4f) : 0), at[1], at[2] + (i >= 2 ? (i == 3 ? 0.4f : -0.4f) : 0)};
        if (!LevelStep(ctx, at, n)) return false;
    }
    const float knee[3] = {at[0], at[1] + 0.3f, at[2]}, over[3] = {at[0], at[1] + 2.0f, at[2]};
    if (!ClearLine(ctx, knee, over) || BuriedAt(ctx, at)) return false;
    if (!Floored(ctx, at)) return false;
    for (const auto& b : g_nest_bad) if (Dist(b.data(), at) < 5) return false;
    std::memcpy(s.at, at, 12), std::memcpy(s.back, at, 12);
    s.open = true, s.looked = NowMs();
    return true;
}
// back from its edge to where no player sees: one of seven ways a frame (all of them in one took up to 3 ms on a pc)
constexpr float kBackTurns[] = {3.1416f, 2.5f, -2.5f, 1.75f, -1.75f, 1.2f, -1.2f};
void BackFrom(X86Context& ctx, const float* pl, NestSpot& s, float turn) {
    const float r = std::max(1.0f, std::hypot(pl[0] - s.at[0], pl[2] - s.at[2])), dx = (pl[0] - s.at[0]) / r, dz = (pl[2] - s.at[2]) / r;
    const float sn = std::sin(turn), cs = std::cos(turn), bx = dx * cs + dz * sn, bz = dz * cs - dx * sn;
    float p[3] = {s.at[0], s.at[1], s.at[2]};
    for (int i = 0; i < 9 && s.open; i++) {
        float n[3] = {p[0] + bx, p[1], p[2] + bz};
        if (!LevelStep(ctx, p, n)) break;
        std::memcpy(p, n, 12);
        if (i && !SeenByAny(ctx, p) && Floored(ctx, p) && ai::Clear(ctx, p, s.at)) std::memcpy(s.back, p, 12), s.open = false;
    }
}
// a few tries a tick while there may be any of them; the ones known looked at again, one each half second
void NestTick(X86Context& ctx, const std::vector<Person>& people, uint64_t now) {
    static const bool none = Dev("dev_ons_nonests");
    if (none || people.empty() || (g_wave < 2 && g_foes.empty())) return;
    static uint64_t look = 0;
    if (now - look > 500 && !g_nests.empty()) {
        look = now;
        auto it = std::min_element(g_nests.begin(), g_nests.end(), [](auto& a, auto& b) { return a.looked < b.looked; });
        it->looked = now;
        if (!NestGood(ctx, *it, people, false)) g_nests.erase(it);
    }
    // (most looks are one line: 12 till there are a few; a place that has given none for long, one now and then till
    // the players are elsewhere)
    static float from[3] = {};
    if (Dist(from, people[0].feet) > 5) std::memcpy(from, people[0].feet, 12), g_nest_tries = 0;
    const auto t0 = std::chrono::steady_clock::now();
    if (g_nest_way >= 0) {
        NestSpot& s = g_nest_new;
        BackFrom(ctx, people[0].feet, s, kBackTurns[g_nest_way]);
        if (s.open && ++g_nest_way < int(std::size(kBackTurns))) {
        } else {
            g_nest_way = -1;
            // (one with an edge to step behind in the place of one without)
            if (!s.open) std::erase_if(g_nests, [&](const NestSpot& o) { return o.open && Dist(o.at, s.at) < 6; });
            bool twice = false;
            for (const NestSpot& o : g_nests) twice |= Dist(o.at, s.at) < 6;
            if (!twice) {
                g_nests.push_back(s);
                static int told = 0;
                if (told++ < 60) LOGR("nests: one at %.1f %.1f %.1f, %.1f m up, %.0f m off, %s (after %d looks)", double(s.at[0]), double(s.at[1]), double(s.at[2]),
                                      double(s.at[1] - people[0].feet[1]), double(Dist(s.at, people[0].feet)), s.open ? "nothing to step behind" : "its edge to step behind", g_nest_tries);
                g_nest_tries = 0;
            }
        }
    } else for (int i = 0, n = g_nest_tries > 5000 ? 1 : g_nests.size() < 3 ? 12 : 4; i < n && g_nests.size() < 8; i++) {
        // (at most about 0.15 ms of a frame: 0.05 on a pc, a few times that on a quest)
        if (i && std::chrono::steady_clock::now() - t0 > std::chrono::microseconds(150)) break;
        NestSpot s;
        if (!LookForNest(ctx, people[g_rng() % people.size()], s)) continue;
        bool twice = false;
        for (const NestSpot& o : g_nests) twice |= !o.open && Dist(o.at, s.at) < 6;
        if (twice) continue;
        g_nest_new = s, g_nest_way = 0;
        break;
    }
    const float us = std::chrono::duration<float, std::micro>(std::chrono::steady_clock::now() - t0).count();
    g_nest_us += us, g_nest_worst = std::max(g_nest_worst, us), g_nest_ticks++;
}
bool PickNest(X86Context& ctx, NestSpot& out, uint32_t but) {
    const auto people = People();
    std::vector<size_t> by(g_nests.size());
    for (size_t i = 0; i < by.size(); i++) by[i] = i;
    std::shuffle(by.begin(), by.end(), g_rng);
    std::stable_sort(by.begin(), by.end(), [](size_t a, size_t b) { return g_nests[a].open < g_nests[b].open; });
    for (size_t i : by)
        if (NestGood(ctx, g_nests[i], people, true, but)) return out = g_nests[i], true;
    return false;
}
// one put at its nest: made or moved behind the edge, it walks out from there
void SetInNest(X86Context& ctx, Foe& f, const NestSpot& s, const float* feet, const char* how) {
    PlaceAt(ctx, f.ch, s.back, feet);
    ai::Nest(f.ch, s.at, s.back);
    f.dry_at = 0, f.nested_at = NowMs(), std::memcpy(f.nest, s.at, 12);
    LOGR("nests: a %s %s at %.1f %.1f %.1f, %.1f m up, %.0f m off%s", kKinds[f.kind].label, how, double(s.at[0]), double(s.at[1]), double(s.at[2]),
         double(s.at[1] - feet[1]), double(Dist(s.at, feet)), s.open ? ", in the open" : "");
    game::TestEvent("onslaught_nest");
}
void NestsReset() { g_nests.clear(), g_nest_bad.clear(), g_nest_tries = 0, g_nest_way = -1; }
void NestFell(const Foe& f) {
    g_nest_bad.push_back({f.nest[0], f.nest[1], f.nest[2]});
    std::erase_if(g_nests, [&](const NestSpot& o) { return Dist(o.at, f.nest) < 5; });
    LOGR("nests: that one was no good: %.1f %.1f %.1f left out from now on", double(f.nest[0]), double(f.nest[1]), double(f.nest[2]));
}
// one with nobody in sight, up there or on the ground (95 m off for good, 2026-12-31): to a nest, else somewhere on the
// ground it can walk from. Unseen both ways. (true: put on the ground)
bool NestMoves(X86Context& ctx, Foe& f, const float* feet, uint64_t now, bool soon) {
    const bool up = ai::Nested(f.ch);
    if (up ? !ai::NestDry(f.ch) : ai::Target(f.ch) != 0) { f.dry_at = 0; return false; }
    if (!f.dry_at) f.dry_at = now;
    if (!up && now - f.dry_at < 7000) return false;
    if (now - f.nest_look < 700 || SeenByAny(ctx, &G<float>(f.ch + kCharPos))) return false;
    f.nest_look = now;
    NestSpot s;
    if (PickNest(ctx, s, f.ch)) { SetInNest(ctx, f, s, feet, "moves on"); return false; }
    float spot[3];
    if (now - f.dry_at < (soon ? 6000u : 15000u) || !RandomSpot(ctx, feet, spot)) return false;
    LOGR("nests: a %s %s: nothing high in sight of the player", kKinds[f.kind].label, up ? "comes down" : "put elsewhere");
    PlaceAt(ctx, f.ch, spot, feet);
    ai::Moved(f.ch);
    f.dry_at = 0, f.near_at = now;
    return true;
}
// is it under the ground, or in a ditch or a culvert with nobody in sight (River Road, 2026-12-31: the last one 73 s under
// the road, 7 m from the player)? Looked at twice in three seconds
bool Under(X86Context& ctx, Foe& f, const std::vector<Person>& people, uint64_t now) {
    if (now - f.depth_look > 700) {
        f.depth_look = now;
        const float* at = &G<float>(f.ch + kCharPos);
        const float a[3] = {at[0], at[1] + 1, at[2]}, b[3] = {at[0], at[1] - 15, at[2]};
        float y;
        const bool falls = !GroundOn(ctx, a, b, y);
        const bool seen = !falls && SeenByAny(ctx, at);
        // (standing there: one on its way under an arch with no underside to it is no such thing)
        const bool stays = Dist(f.depth_at, at) < 0.7f;
        std::memcpy(f.depth_at, at, 12);
        f.deep = falls ? f.deep + 4 : stays && !seen && BuriedAt(ctx, at) ? f.deep + 1 : 0;
        bool level = false;
        for (const Person& p : people) level |= std::fabs(p.feet[1] - at[1]) < 2.5f;
        if (seen || level || ai::Nested(f.ch) || !ai::Pit(at)) f.pit_at = 0;
        else if (!f.pit_at) f.pit_at = now;
        if (f.deep == 5 || (falls && f.deep == 8)) LOGR("onslaught: a %s %s at %.1f %.1f %.1f", kKinds[f.kind].label, falls ? "falling, no ground under it," : "under the ground", double(at[0]), double(at[1]), double(at[2]));
    }
    return f.deep >= 5 || (f.pit_at && now - f.pit_at > 10000);
}
