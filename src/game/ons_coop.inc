// onslaught's co-op cards (user 2026-12-30): dealt only with a partner in the game. Each copy sends its own part in Net
// (onslaught.h) and does its own player's side of it. Included in onslaught.cpp, in its unnamed namespace, after
// ons_cards.inc. Game thread unless said
constexpr float kBuddyNear = 5, kChainLong = 15;  // m
constexpr uint64_t kHotMs = 20000, kSpotMs = 6000, kAdrenMs = 10000;
std::atomic<bool> g_buddy{false}, g_whole{false};
std::atomic<uint64_t> g_adren_until{0};
std::atomic<uint32_t> g_hot{0};         // HOT POTATO: the session they all hunt
uint64_t g_pairs = 0;                   // the cards both ate in the same deal: twice as strong
uint8_t g_last = 0, g_last_wave = 0;    // the last good one eaten (+ 1), after which wave
uint8_t g_my_kills = 0, g_saved_seq = 0;
uint32_t g_saved_by = 0, g_ff_who = 0;
uint16_t g_earned = 0, g_ff_sum = 0;    // this run's pay; FRIENDLY FIRE's harm done, thousandths of a full health
float g_spot[3] = {};                   // the enemy this player aims at
uint64_t g_spot_at = 0;
struct PartnerWas { uint32_t session = 0; uint8_t kills = 0, saved = 0; uint16_t earned = 0, ff = 0; int angel_wave = -1; };
PartnerWas g_was[coop::kMaxPlayers];
int g_angel_wave = -1;                  // the wave this player's GUARDIAN ANGEL was spent in
struct Spotted { uint32_t ch; uint64_t until; };
std::vector<Spotted> g_spotted;
std::unordered_map<uint32_t, uint32_t> g_touched;  // CROSSFIRE: who has hit it, a bit each

template <class T> void Each(T&& f) {  // the partners in this onslaught
    for (int i = 0; i < coop::kMaxPlayers && coop::Networked(); i++) {
        Net n;
        uint32_t session;
        if (coop::OnslaughtNet(i, n, session)) f(i, n, session);
    }
}
uint64_t MyPairs() { return g_pairs; }
// one that works for both whoever has it: 0 nobody, 1, 2 twice as strong
int CoopLevel(int card) {
    if (!g_active || !coop::Networked()) return 0;
    int level = Fx(card) ? Twice(card) ? 2 : 1 : 0;
    Each([&](int, const Net& n, uint32_t) { if (n.fx >> card & 1) level = std::max(level, TwiceIn(n.fx, n.flags, card, n.pairs) ? 2 : 1); });
    return level;
}
int LastTheirs() {  // COPYCAT: the partner's last good one that this player hasn't on, -1 none
    int best = -1, wave = -1;
    Each([&](int, const Net& n, uint32_t) {
        const int c = int(n.last) - 1;
        if (c < 0 || c >= kDeckCards || c == cCopy || c == cSplit || (g_fx >> c & 1) || (c == cLife && g_lives >= kLivesMax) || n.last_wave < wave) return;
        best = c, wave = n.last_wave;
    });
    return best;
}
bool CoopFits(int card) {
    if (card < cBuddy) return true;
    return Partners() > 0 && card != cSplit && (card != cCopy || LastTheirs() >= 0);
}
bool CoopEvent(int e) { return e >= eChained; }
// the draw both copies make alike, by the wave and who's playing: a SPLIT DECK for each, or the same card for both
int SharedDraw() {
    if (!Partners()) return -1;
    uint32_t seed = coop::OwnSession();
    Each([&](int, const Net&, uint32_t s) { seed = std::min(seed, s); });
    std::mt19937 rng(seed ^ uint32_t(g_wave) * 0x9E3779B1u);
    const uint32_t r = rng() % 100;
    if (r < 14) return cSplit;
    if (r >= 50) return -1;
    for (int k = 0; k < 60; k++) {
        const int c = int(rng() % kDeckCards);
        if (kDeck[c].rarity < 3 && c != cCopy && c != cSplit && c != cSlow && Keeps(c)) return c;
    }
    return -1;
}
void Ate(int card) { g_last = uint8_t(card + 1), g_last_wave = uint8_t(g_wave); }
void Earn(int pays) { g_cash += pays, g_earned = uint16_t(g_earned + std::max(0, pays)); }
bool AdrenalineNow() { return g_active && NowMs() < g_adren_until; }
void AdrenalineOn(int level) {
    if (!level) return;
    g_adren_until = NowMs() + kAdrenMs * uint64_t(level);
    HintNow("ADRENALINE: YOU CAN'T RUN DRY");
    LOGR("cards: adrenaline for %d s", int(kAdrenMs / 1000) * level);
    game::TestEvent("card_adrenaline");
}
uint64_t HelpNeed() { return Fx(cRescue) ? kHelpMs / (Twice(cRescue) ? 4 : 2) : kHelpMs; }
// GUARDIAN ANGEL: whose would take a killing hit for this player now, 0 none
uint32_t AngelFor(int* slot = nullptr) {
    uint32_t who = 0;
    if (!g_active || !coop::Networked()) return 0;
    Each([&](int i, const Net& n, uint32_t s) {
        if (who || !(n.fx >> cAngel & 1) || !(n.flags & 32) || (n.flags & 2) || g_was[i].angel_wave == g_wave) return;
        who = s;
        if (slot) *slot = i;
    });
    return who;
}
void HotTick(uint64_t now) {
    static uint64_t at = 0;
    if (!Shared(kEventBit + eHot)) { g_hot = 0, at = 0; return; }
    const uint32_t was = g_hot;
    if (!RunsWaves()) {
        Each([&](int i, const Net& n, uint32_t) { if (i == 0) g_hot = n.hot; });  // (the host's word)
    } else {
        // the next one still up, every 20 s, or as the one who has it goes down
        std::vector<uint32_t> up;
        if (const uint32_t p = Player(); p && R32(p + kCharState) == 0) up.push_back(coop::OwnSession());
        Each([&](int i, const Net& n, uint32_t s) {
            coop::PartnerScope scope(i);
            if (!(n.flags & 2) && !coop::PartnerDown() && coop::PartnerInLevel()) up.push_back(s);
        });
        std::sort(up.begin(), up.end());
        const bool has = std::find(up.begin(), up.end(), was) != up.end();
        if (up.empty()) g_hot = 0;
        else if (!has || now - at > kHotMs) {
            const auto next = std::upper_bound(up.begin(), up.end(), was);
            g_hot = was ? next == up.end() ? up[0] : *next : up[g_rng() % up.size()], at = now;
        }
    }
    if (g_hot == was || !g_hot) return;
    const bool mine = g_hot == coop::OwnSession();
    HintNow(mine ? "YOU HAVE THE HOT POTATO: THEY ALL WANT YOU" : "YOUR PARTNER HAS THE HOT POTATO: COVER THEM");
    if (mine) xr::Pulse(0, 0.9f, 0.25f), xr::Pulse(1, 0.9f, 0.25f);
    LOGR("cards: the hot potato is %s", mine ? "this player's" : "a partner's");
    game::TestEvent("card_hot_potato");
}
bool HotOne(uint32_t player) {  // (nobody has it, or that one does)
    const uint32_t hot = g_hot;
    if (!hot) return true;
    if (player == Player()) return hot == coop::OwnSession();
    bool is = false;
    Each([&](int i, const Net&, uint32_t s) {
        coop::PartnerScope scope(i);
        if (coop::npcs::Body() == player) is = s == hot;
    });
    return is;
}
// SPOTTER: the enemy down this player's sights told of; the partners' kept marked for six seconds
void SpotTick(X86Context& ctx, uint64_t now) {
    static uint64_t looked = 0;
    const int level = CoopLevel(cSpot);
    if (!level) return g_spotted.clear();
    if (now - looked < 100) return;
    looked = now;
    std::vector<uint32_t> foes;
    const uint32_t pool = R32(kPool), list = pool + kAliveList, me = Player();
    const uint32_t cap = pool ? std::min(R32(list + 4), 64u) : 0, array = pool ? R32(list + 0xC) : 0;
    for (uint32_t i = 0; array && i < cap; i++) {
        const uint32_t ch = R32(array + i * 4);
        if (ch && ch != me && R32(ch + kCharTeam) != 0 && Name(ch + kCharName) && R32(ch + kCharState) == 0 && !coop::npcs::IsBody(ch)) foes.push_back(ch);
    }
    const float* eye = &G<float>(me + 0xD0 + 3 * 16);  // (coop.cpp: right, up, forward, eye)
    float at[3], r[3], u[3], f[3];
    if (!xr::Stereo() || !game::VrHandAxesWorld(1, at, r, u, f)) std::memcpy(at, eye, 12), std::memcpy(f, eye - 4, 12);
    float best = 0.9986f;  // (3 degrees)
    for (uint32_t ch : foes) {
        const float* p = &G<float>(ch + kCharPos);
        const float to[3] = {p[0], p[1] + 1.1f, p[2]}, d = std::max(0.1f, Dist(at, to));
        const float c = ((to[0] - at[0]) * f[0] + (to[1] - at[1]) * f[1] + (to[2] - at[2]) * f[2]) / d;
        if (c <= best || d > 90 || !ai::Line(ctx, eye, to)) continue;
        best = c, std::memcpy(g_spot, p, 12), g_spot_at = now;
    }
    Each([&](int, const Net& n, uint32_t) {
        if (!(n.flags & 64)) return;
        uint32_t who = 0;
        float near_by = 2.5f;
        for (uint32_t ch : foes) if (const float d = Dist(&G<float>(ch + kCharPos), n.spot); d < near_by) near_by = d, who = ch;
        if (!who) return;
        auto it = std::find_if(g_spotted.begin(), g_spotted.end(), [&](const Spotted& s) { return s.ch == who; });
        if (it == g_spotted.end()) {
            LOGR("cards: a partner spotted one, %.1f m off its word", double(near_by));
            game::TestEvent("card_spotted");
            it = g_spotted.insert(g_spotted.end(), {who, 0});
        }
        it->until = now + kSpotMs * uint64_t(level);
    });
    std::erase_if(g_spotted, [&](const Spotted& s) { return now > s.until || std::find(foes.begin(), foes.end(), s.ch) == foes.end(); });
    if (Shared(cRadar) || g_spotted.empty()) return;  // (RADAR has them all)
    std::lock_guard lock(g_last_lock);
    g_radar_n = 0, g_radar_set = now;
    for (const Spotted& s : g_spotted) {
        if (g_radar_n >= 7) break;
        const float* p = &G<float>(s.ch + kCharPos);
        g_radar_at[g_radar_n][0] = p[0], g_radar_at[g_radar_n][1] = p[1] + 2.05f, g_radar_at[g_radar_n][2] = p[2];
        g_radar_dist[g_radar_n++] = Dist(&G<float>(me + kCharPos), p);
    }
}
void CoopReset(bool run) {
    g_adren_until = 0, g_spotted.clear(), g_buddy = g_whole = false;
    if (!run) return;
    g_pairs = 0, g_last = g_last_wave = 0, g_angel_wave = -1, g_hot = 0, g_earned = 0, g_touched.clear();
    for (PartnerWas& w : g_was) w.angel_wave = -1;
}
void CoopCards(X86Context& ctx, uint64_t now) {
    if (!coop::Networked()) return;
    const uint32_t p = Player();
    if (!p) return;
    const bool up = R32(p + kCharState) == 0;
    float& h = G<float>(p + kCharHealth);
    HotTick(now);
    if (up) SpotTick(ctx, now);
    g_pairs &= g_fx;  // (over with its card)
    static int touched_wave = 0;
    if (touched_wave != g_wave) touched_wave = g_wave, g_touched.clear();
    // how far the nearest one still up is
    float near_by = 1e9f;
    bool whole = false;
    const int blood = CoopLevel(cBlood), joint = CoopLevel(cJoint);
    Each([&](int i, const Net& n, uint32_t s) {
        PartnerWas& w = g_was[i];
        if (w.session != s) w = {s, n.kills, n.saved_seq, n.earned, n.ff_sum, -1};
        {
            coop::PartnerScope scope(i);
            float feet[3];
            if (!(n.flags & 2) && !coop::PartnerDown() && coop::PartnerFeet(feet)) near_by = std::min(near_by, Dist(feet, &G<float>(p + kCharPos)));
        }
        whole = whole || (n.fx >> cSplit & 1);
        // both ate the same one after the same wave
        if (n.last && n.last == g_last && n.last_wave == g_last_wave && g_last_wave) {
            const int c = n.last - 1;
            if (c == cLife ? !(g_hands_paid.count(2000000 + g_last_wave)) : Keeps(c) && (g_fx >> c & 1) && !(g_pairs >> c & 1)) {
                if (c == cLife) g_hands_paid.insert(2000000 + g_last_wave), g_lives = std::min(kLivesMax, g_lives + 1);
                else g_pairs |= Bit(c);
                if (c == cArmor) g_armor = std::max(g_armor.load(), 1.2f * g_start_health);
                HintNow(std::string("A PAIR: YOU BOTH ATE ") + kDeck[c].name + (c == cLife ? ", ONE MORE LIFE EACH" : ". IT'S TWICE AS STRONG"));
                LOGR("cards: a pair with a partner: %s", kDeck[c].name);
                game::TestEvent("card_pair_coop");
            }
        }
        if (const uint8_t more = uint8_t(n.kills - w.kills); more && more < 100 && blood && up && h > 0 && h < g_start_health) {
            h = std::min(g_start_health, h + g_start_health * 0.1f * float(blood * more));
            LOGR("cards: blood brothers: health to %.0f", double(h));
            game::TestEvent("card_blood");
        }
        if (const uint16_t more = uint16_t(n.earned - w.earned); more && more < 30000 && joint) {
            g_cash += more;
            LOGR("cards: the joint account: $%u of a partner's", more);
            game::TestEvent("card_joint");
        }
        if (n.saved_seq != w.saved && n.saved_by == coop::OwnSession()) {
            g_angel_wave = g_wave;
            if (up && h > 0) h = std::max(1.0f, h * 0.5f);
            HintNow("GUARDIAN ANGEL: YOU TOOK THE HIT FOR YOUR PARTNER");
            xr::Pulse(0, 0.8f, 0.2f), xr::Pulse(1, 0.8f, 0.2f);
            LOGR("cards: this player's angel spent, health %.0f", double(h));
            game::TestEvent("card_angel_paid");
        }
        // (a partner's bullet: it hurts, it never downs)
        if (const uint16_t more = uint16_t(n.ff_sum - w.ff); more && more < 5000 && n.ff_who == coop::OwnSession() && Shared(kEventBit + eFriendly) && up && !Shielded()) {
            const float least = g_start_health * 0.08f;
            if (h > least) h = std::max(least, h - g_start_health * float(more) / 1000), g_harmed_at = now;
            Say("FRIENDLY FIRE: YOUR PARTNER HIT YOU");
            xr::Pulse(0, 0.6f, 0.08f), xr::Pulse(1, 0.6f, 0.08f);
            LOGR("cards: friendly fire: health %.0f", double(h));
            game::TestEvent("card_friendly_fire");
        }
        w.kills = n.kills, w.saved = n.saved_seq, w.earned = n.earned, w.ff = n.ff_sum;
    });
    g_buddy = near_by < kBuddyNear;
    whole = whole && Fx(cSplit);
    if (whole && !g_whole) HintNow("THE DECK IS WHOLE: HIT TWICE AS HARD, TAKE HALF"), LOGR("cards: the split deck is whole"), game::TestEvent("card_split_whole");
    g_whole = whole;
    // CHAINED: past 15 m both bleed; it never kills. Only in a fight
    static uint64_t beat = 0;
    if (up && Shared(kEventBit + eChained) && g_left > 0 && near_by < 1e8f && near_by > kChainLong) {
        if (h > g_start_health * 0.08f) h -= g_start_health * 0.025f * float(g_tick_ms) / 1000;
        Say("CHAINED: GET BACK TO YOUR PARTNER");
        if (now - beat > 900) beat = now, xr::Pulse(0, 0.35f, 0.08f), game::TestEvent("card_chained");
    }
}
