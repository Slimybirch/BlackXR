// onslaught's buff cards (user 2026-12-29, in the wrist store's place): after every wave two cards dealt into the pouch on the
// left forearm (vr_cards.cpp draws it), one of them picked, free (user 2026-12-30: the choice is the thing, the cash is for the
// box), eaten to take effect. Each has a rarity (a number card, a face, an ace, the joker), and most a drawback drawn at random. Included in onslaught.cpp, in its unnamed
// namespace, after ons_director.inc. Game thread
// (their waves: twice what they were as the cards came every wave, so a card still meets the next deal's)
std::atomic<bool> g_dry{false};  // TAG TEAM: the held gun's magazine is empty (g_dev_dry: a test's)
bool g_dev_dry = false;
extern uint8_t g_my_kills;       // (ons_coop.inc's)
int LastTheirs();
bool CoopFits(int card);
bool CoopEvent(int e);
int SharedDraw();
void Ate(int card);
// (user 2027-01-01: those with no set number work for 1 to 4 waves, drawn as they're dealt, 1 the most often)
constexpr int kAny = -1;
constexpr int kAnyPct[4] = {40, 30, 20, 10};
constexpr CardInfo kDeck[kDeckCards + kEvents] = {
    {"BODY ARMOR", 0, 0}, {"VEST", 0, kAny}, {"QUICK HANDS", 0, kAny}, {"HARD KNUCKLES", 0, kAny}, {"BOUNTY", 0, kAny},
    {"DEAD STRAIGHT", 1, kAny}, {"GHOST", 1, 1}, {"FIELD MEDIC", 1, kAny}, {"SOFT TARGETS", 1, kAny}, {"RADAR", 1, kAny}, {"SILVER", 1, 1},
    {"ONE SHOT", 2, 1}, {"SILVER STORM", 2, 6}, {"BOTTOMLESS", 2, kAny}, {"SECOND LIFE", 2, 0},
    {"GOD MODE", 3, 1},
    // (user 2026-12-29: "add them all in")
    {"VAMPIRE", 1, kAny}, {"LAST STAND", 1, kAny}, {"CHAIN REACTION", 1, kAny}, {"SCAVENGER", 0, kAny}, {"SLOW BLOOD", 0, kAny}, {"BIG GAME", 0, kAny},
    {"PICKPOCKET", 0, kAny}, {"HOUSE MONEY", 1, kAny}, {"DEAD MAN'S HAND", 3, kAny}, {"DUAL WIELD", 1, 1},
    // co-op's (user 2026-12-30, ons_coop.inc)
    {"BUDDY SYSTEM", 0, kAny}, {"CROSSFIRE", 1, kAny}, {"BLOOD BROTHERS", 0, kAny}, {"TAG TEAM", 1, kAny}, {"SPOTTER", 0, kAny}, {"COMBAT MEDIC", 0, kAny}, {"ADRENALINE", 0, kAny},
    {"GUARDIAN ANGEL", 2, kAny}, {"JOINT ACCOUNT", 0, 1}, {"COPYCAT", 0, 0}, {"SPLIT THE DECK", 3, 4},
    // (user 2026-12-29) never picked: onto the flap by themselves, for the next wave, twice a run each at most
    {"YOUR SHADOW", 3, 1}, {"GRENADIERS", 3, 1}, {"PERFECT AIM", 3, 1}, {"ALL ROCKETS", 3, 1}, {"ALL M249S", 3, 1},
    {"LIGHTS OUT", 3, 1}, {"BOUNTY HUNTER", 3, 1}, {"MARTYRS", 3, 1}, {"SILENT NIGHT", 3, 1},
    {"CHAINED", 3, 1}, {"FRIENDLY FIRE", 3, 1}, {"HOT POTATO", 3, 1}, {"RADIO SILENCE", 3, 1}};
// their suits and ranks (tools/cards/cards.html draws the same): the hands on the flap. 0 spades 1 hearts 2 diamonds 3 clubs, -1 none
constexpr struct { int suit, rank; } kFace[kDeckCards] = {{0, 7}, {3, 5}, {2, 9}, {1, 8}, {2, 10}, {0, 11}, {0, 12}, {1, 12}, {2, 11}, {3, 13}, {2, 13}, {0, 14}, {2, 14}, {3, 14}, {1, 14}, {-1, 0},
                                                          {1, 11}, {0, 13}, {1, 13}, {3, 9}, {2, 7}, {0, 10}, {1, 5}, {2, 12}, {-1, 0}, {3, 8},
                                                          {1, 9}, {3, 11}, {1, 10}, {3, 12}, {0, 9}, {1, 7}, {2, 8}, {-1, 0}, {3, 10}, {3, 7}, {-1, 0}};
constexpr const char* kEventSays[kEvents] = {"YOUR SHADOW COMES NEXT WAVE", "TWICE THE GRENADES NEXT WAVE", "THEY DON'T MISS NEXT WAVE", "THEY ALL HAVE ROCKETS NEXT WAVE", "THEY ALL HAVE M249S NEXT WAVE",
                                             "LIGHTS OUT NEXT WAVE", "A BOUNTY HUNTER COMES FOR YOU: $2000 IF YOU GET IT FIRST", "THEY DROP A LIVE GRENADE NEXT WAVE", "NEXT WAVE YOU WON'T HEAR THEM",
                                             "CHAINED NEXT WAVE: STAY WITHIN 15 METERS", "FRIENDLY FIRE NEXT WAVE: YOUR SHOTS HURT EACH OTHER", "HOT POTATO NEXT WAVE: THEY ALL HUNT ONE OF YOU", "RADIO SILENCE NEXT WAVE: NO VOICES, NO NAMES"};
constexpr float kEventPct[kEvents] = {0.3f, 0.7f, 0.7f, 0.7f, 0.7f, 0.7f, 0.7f, 0.7f, 0.7f, 1.2f, 1.2f, 1.2f, 1.2f};  // (a deal's chance, of 100; the joker's is about 6)
constexpr int kEventMost = 2;
// (user 2026-12-29) the difficulty is in the draw: how often a card has no drawback (a number card's, the others'), how often a
// bad one comes, times, and the rarities' weights. Black ops: anything from easy to hard, a new draw each deal
struct Odds { float clean[2], bad, rarity[4]; };
constexpr Odds kOdds[3] = {{{65, 45}, 0.5f, {44, 36, 16, 4}}, {{50, 30}, 1, {50, 34, 13, 3}}, {{35, 18}, 2, {58, 31, 9.5f, 1.5f}}};
Odds OddsNow() {
    if (g_difficulty < 3) return kOdds[g_difficulty];
    const float at = std::uniform_real_distribution<float>(0, 2)(g_rng), k = at - float(int(at));
    const Odds &a = kOdds[std::min(int(at), 1)], &b = kOdds[std::min(int(at), 1) + 1];
    Odds o = a;
    for (int i = 0; i < 2; i++) o.clean[i] += (b.clean[i] - a.clean[i]) * k;
    for (int i = 0; i < 4; i++) o.rarity[i] += (b.rarity[i] - a.rarity[i]) * k;
    o.bad += (b.bad - a.bad) * k;
    return o;
}
constexpr const char* kCurseName[kCurses] = {"HEADSHOTS ONLY", "30% MORE HARM", "NO MEDKITS", "HALF PAY", "THEY HEAR YOU", "MORE OF THEM", "NO GRENADES", "NO RETICLE",
                                              "BUTTERFINGERS", "ONE GUN", "BLEEDER", "$50 A RELOAD", "BLIND: NO HUD", "RECESSION: LESS AMMO"};
constexpr int kForGood = 1 << 20;
int g_until[kEventBit + kEvents];  // the last wave it works in
int g_stash_medkits = 0, g_stash_grenades = 0;
uint64_t g_harmed_at = 0;

// the cards kept on the flap (user 2026-12-29): those that last more than a wave, three at once, their effects together
struct Kept { int card = -1, curse = -1, from = -1; uint64_t at = 0; bool spent = false; };  // (from: the pocket it came up from, at that time)
Kept g_kept[game::kKeptCards];
Kept g_brief;  // and the one on for this wave alone, shown there till it's over (user 2026-12-31: GHOST, eaten, was nowhere)
int g_event_seen[kEvents];  // in this run, any player's
int g_deals = 0;
uint64_t g_theirs[coop::kMaxPlayers];
constexpr uint64_t Bit(int b) { return uint64_t(1) << b; }
constexpr uint64_t kEventBits = (Bit(kEvents) - 1) << kEventBit, kSharedBits = Bit(cSoft) | Bit(cRadar) | Bit(cSpot) | Bit(cBuddy) | Bit(cCross) | Bit(cBlood) | Bit(cTag) | Bit(cAdren) | Bit(cJoint) | Bit(kDeckCards + uCrowd) | kEventBits;
int BitOf(int card) { return card < kDeckCards ? card : kEventBit + card - kDeckCards; }
const char* BitName(int bit) { return bit < kDeckCards ? kDeck[bit].name : bit < kEventBit ? kCurseName[bit - kDeckCards] : kDeck[kDeckCards + bit - kEventBit].name; }
bool Keeps(int card) { return card >= kDeckCards || (kDeck[card].waves != 1 && card != cLife && card != cCopy); }
bool Brief(int card) { return card < kDeckCards && !Keeps(card) && kDeck[card].waves == 1; }
int WavesOf(int card) {
    if (kDeck[card].waves != kAny) return kDeck[card].waves;
    int r = int(g_rng() % 100), n = 0;
    while (n < 3 && r >= kAnyPct[n]) r -= kAnyPct[n++];
    return n + 1;
}
int g_cards_wave = 1;  // the one played, or the next between them
// how many more it has, this one too; 0 as long as it takes
int WavesLeft(int card) {
    const int until = g_until[BitOf(card)];
    return until >= kForGood || !(g_fx >> BitOf(card) & 1) ? 0 : std::max(0, until - g_cards_wave + 1);
}
// (user 2027-01-02) a card run out stays on the flap, faded, till the next deal's pick: one of its suit or its rank wakes it for its
// own waves, and adds them to one still on. Only those with random waves (the silver guns, GOD MODE and such never go on and on)
constexpr int kWavesMost = 8;
bool Links(int card) { return card >= 0 && card < kDeckCards && kDeck[card].waves == kAny && kFace[card].suit >= 0; }
bool Match(int a, int b) { return a != b && Links(a) && Links(b) && (kFace[a].suit == kFace[b].suit || kFace[a].rank == kFace[b].rank); }
bool MatchesAny(int card) {
    for (const Kept& k : g_kept) if (Match(card, k.card)) return true;
    return false;
}
bool OnFlap(int card) {
    for (const Kept& k : g_kept) if (k.card == card) return true;
    return false;
}
void DropSpent(int card) {  // (card: the one eaten, those it wakes stay; -1 none do)
    for (Kept& k : g_kept)
        if (k.spent && !Match(card, k.card)) LOGR("cards: %s, spent, gone", kDeck[k.card].name), k = Kept{};
}
int FreeSlot() {
    for (int i = 0; i < game::kKeptCards; i++) if (g_kept[i].card < 0) return i;
    return -1;
}
void LetGo(int i) {  // off the flap, what it did over
    Kept& k = g_kept[i];
    if (k.card < 0) return;
    if (k.spent) return void(k = Kept{});  // (it does nothing now; its drawback may be another's too)
    g_fx &= ~Bit(BitOf(k.card));
    if (k.curse >= 0) g_fx &= ~Bit(kDeckCards + k.curse);
    if (k.card == cArmor) g_armor = 0;
    LOGR("cards: %s off the flap", kDeck[k.card].name);
    k = Kept{};
}
void KeptSync() {  // those run out leave it, a drawback that's over its card
    for (Kept& k : g_kept) {
        if (k.spent) continue;
        if (k.card >= 0 && !(g_fx >> BitOf(k.card) & 1)) k = Kept{};
        if (k.curse >= 0 && !Cursed(k.curse)) k.curse = -1;
    }
    if (g_brief.card >= 0 && !(g_fx >> g_brief.card & 1)) g_brief = Kept{};
}

struct Deal {
    int card[2] = {-1, -1}, curse[2] = {-1, -1}, waves[2] = {};
    int held = -1;           // the one in the hand
    bool gone[2] = {};       // that pocket is empty
    int event = -1;          // the pocket with the bad one in it, till it has gone up
    uint64_t event_at = 0;
    int swap = -1;           // eaten, the flap full: that pocket's waits for one of the three to go
    int torn = -1, torn_curse = -1, torn_from = 0, torn_waves = 0;  // the one taken off the flap, in the hand
    uint64_t fell_at = 0, done_at = 0;
    bool told_eat = false;
};
Deal g_deal;
// the pouch itself, on the arm all the run (user 2026-12-29: the kept cards to look at whenever; its pockets empty in a wave)
struct Pouch {
    bool open = false, flap = false, free = false, pinch_was = true, sounded = false;
    bool grip_was = true;
    int gripped = -1;  // the card the grip closed over
    float angle = 0, squeeze = 0;
    // (user 2026-12-31: "snappy": the hand goes onto the flap from this near, a grip begun a little early counts)
    bool near = false, parted = true;  // by it; been away since it was let go (else not drawn back onto it at once)
    float snap = 0, snap_x = 0;
    float from[2] = {}, edge[2] = {};  // y and z of the hand and of the flap's edge as it was taken
    uint64_t press_at = 0;             // the press not used for anything yet
    int hover = -1;  // 0, 1 a pocket's, 2.. the flap's
    int told = -1;   // the first cards' tips: 0 the gun, 1 the flap
    uint64_t told_at = 0;
};
Pouch g_pouch;
bool g_shut_now = false;  // the prize just over

bool Fits(int card, int curse) {
    switch (curse) {
    case uBlind: return card != cRadar;
    case uRecession: return card != cScav;
    case uTaxes: return card != cDual && card != cSilver && card != cStorm;
    case uButter: return card != cDual && card != cSilver && card != cStorm && card != cGod;
    case uBleeder: return card != cGod && card != cArmor;
    case uOneGun: return card != cHouse && card != cDual;
    case uGlass: return card != cArmor && card != cVest && card != cGod;
    case uNoMedkits: return card != cGod && card != cMedic;
    case uHalfPay: return card != cBounty;
    case uLoud: return card != cGhost;
    case uNoGrenades: return card != cFrags && card != cPick;
    case uNoReticle: return game::Opt().vr_reticle;  // (user: never with the reticle off in the settings)
    default: return true;
    }
}
void DealCards(int a = -1, int b = -1, int ca = -2, int cb = -2, int event = -2, bool quiet = false) {
    g_deal = Deal{};
    auto rnd = [] { return std::uniform_real_distribution<float>(0, 1)(g_rng); };
    const int want[2] = {a, b}, wantc[2] = {ca, cb};
    const Odds odds = OddsNow();
    const int shared = quiet ? -1 : SharedDraw();
    const float whole = odds.rarity[0] + odds.rarity[1] + odds.rarity[2] + odds.rarity[3];
    const auto good = std::count_if(std::begin(g_kept), std::end(g_kept), [](const Kept& q) { return q.card >= 0 && q.card < kDeckCards && !q.spent; });
    if (!quiet) LOGR("cards: the draw: no drawback %.0f/%.0f%%, bad ones x%.1f, rarities %.0f %.0f %.0f %.1f", double(odds.clean[0]), double(odds.clean[1]), double(odds.bad),
                     double(odds.rarity[0]), double(odds.rarity[1]), double(odds.rarity[2]), double(odds.rarity[3]));
    for (int k = 0; k < 2; k++) {
        int card = want[k];
        // (now and then both players are dealt the same one, or a half each of the split deck)
        const bool both = k == 0 && a < 0 && shared >= 0 && !((g_fx | g_shared) >> shared & 1) && !(shared == cLife && g_lives >= kLivesMax) &&
                          !((shared == cSilver || shared == cStorm) && (g_fx & (Bit(cSilver) | Bit(cStorm))));
        if (both) card = shared;
        // (neither matches the flap by luck: the second looks for one that does, half the time, as rare as it would have been)
        const bool look = k && a < 0 && !MatchesAny(g_deal.card[0]) && rnd() < 0.5f;
        for (int tries = 0; card < 0 && tries < 200; tries++) {
            float r = rnd() * whole;
            int rarity = 0;
            while (rarity < 3 && r >= odds.rarity[rarity]) r -= odds.rarity[rarity++];
            const int c = int(g_rng() % kDeckCards);
            // (one that slows the time is for one alone; the dead man's hand copies two)
            if ((c == cSlow && coop::Networked()) || (c == cDead && good < 2) || !CoopFits(c)) continue;
            if (kDeck[c].rarity != rarity || (k && c == g_deal.card[0])) continue;
            if (c == cLife ? g_lives >= kLivesMax : c == cSilver || c == cStorm ? (g_fx & (Bit(cSilver) | Bit(cStorm))) != 0 : ((g_fx | g_shared) >> c & 1) != 0) continue;
            if (OnFlap(c) || (look && tries < 120 && !MatchesAny(c))) continue;
            if (k && (c == cSilver || c == cStorm) && (g_deal.card[0] == cSilver || g_deal.card[0] == cStorm)) continue;
            card = c;
        }
        if (card < 0) card = k && g_deal.card[0] == cBounty ? cArmor : cBounty;
        int curse = wantc[k];
        if (curse < -1) {
            curse = -1;
            if (card != cSplit && card != cCopy && rnd() * 100 >= odds.clean[kDeck[card].rarity > 0])
                for (int tries = 0; tries < 40 && curse < 0; tries++) {
                    const int u = int(g_rng() % kCurses);
                    if (Fits(card, u) && !Cursed(u) && std::none_of(std::begin(g_kept), std::end(g_kept), [u](const Kept& q) { return q.curse == u; }) && !(k && u == g_deal.curse[0])) curse = u;
                }
        }
        g_deal.card[k] = card, g_deal.curse[k] = curse, g_deal.waves[k] = WavesOf(card);
        if (!quiet) LOGR("cards: %s, %s, waves %d", kDeck[card].name, curse < 0 ? "no drawback" : kCurseName[curse], g_deal.waves[k]);
    }
    // now and then a bad one in the place of either
    if (event == -2 && a < 0 && g_wave >= 2) {
        float r = rnd() * 100;
        for (int e = 0; e < kEvents && event < 0; r -= kEventPct[e++] * odds.bad)
            if (r >= 0 && r < kEventPct[e] * odds.bad && g_event_seen[e] < kEventMost && (!CoopEvent(e) || Partners()) && !Shared(kEventBit + e)) event = e;
    }
    if (event < 0) return;
    const int k = g_deal.card[0] == shared ? 1 : int(g_rng() & 1);  // (never over the one both were dealt)
    g_deal.event = k, g_deal.card[k] = kDeckCards + std::min(event, kEvents - 1), g_deal.curse[k] = -1, g_deal.waves[k] = 1;
    if (!quiet) LOGR("cards: %s drawn in pocket %d", kDeck[g_deal.card[k]].name, k);
}
std::string For(int n) {
    return !n ? "" : n == 1 ? " FOR 1 WAVE" : " FOR " + std::to_string(n) + " WAVES";
}
// (from: the pocket its twin comes up from. A full flap: its oldest makes room, the pouch asks first)
void Eat(int card, int curse, int from = -1, int waves = -1) {
    if (card == cCopy) {
        const int theirs = LastTheirs();
        LOGR("cards: copycat: %s", theirs < 0 ? "nothing to copy" : kDeck[theirs].name);
        game::TestEvent("card_copycat");
        return Eat(theirs < 0 ? int(cBounty) : theirs, -1, from);
    }
    Ate(card);
    const uint32_t p = Player();
    if (waves < 0) waves = WavesOf(card);
    DropSpent(card);
    std::string woken;
    for (Kept& k : g_kept)
        if (k.card == card) k = Kept{};  // (a partner's copied, the same one: its place again)
    if (Keeps(card)) {
        int slot = FreeSlot();
        if (slot < 0) {
            slot = 0;
            for (int i = 1; i < game::kKeptCards; i++) if (g_kept[i].at < g_kept[slot].at) slot = i;
            LetGo(slot);
        }
        g_kept[slot] = {card, curse, from, NowMs()};
        game::TestEvent("card_kept");
    }
    // those of its suit or rank: the spent work again as long as it does, the others that much longer, their drawbacks with them
    for (Kept& k : g_kept) {
        if (!Match(card, k.card) || waves <= 0) continue;
        const int until = std::min(g_wave + kWavesMost, std::max(g_wave.load(), k.spent ? 0 : g_until[k.card]) + waves);
        const bool was = std::exchange(k.spent, false);
        g_until[k.card] = until, g_fx |= Bit(k.card);
        if (k.curse >= 0) g_until[kDeckCards + k.curse] = std::max(until, Cursed(k.curse) ? g_until[kDeckCards + k.curse] : 0), g_fx |= Bit(kDeckCards + k.curse);
        if (k.card == cMedic) g_harmed_at = 0;
        woken += std::string(woken.empty() ? "" : ", ") + kDeck[k.card].name + (was ? " IS BACK" : ":") + " " + std::to_string(until - g_wave) + (until - g_wave == 1 ? " WAVE" : " WAVES");
        LOGR("cards: %s %s by %s, %d waves", kDeck[k.card].name, was ? "woken" : "kept on", kDeck[card].name, until - g_wave);
        game::TestEvent(was ? "card_woken" : "card_longer");
    }
    if (Brief(card)) g_brief = {card, curse, from, NowMs()}, game::TestEvent("card_brief");
    if (card == cLife) g_lives = std::min(kLivesMax, g_lives + 1);
    else {
        if (card == cArmor) g_armor = 0.6f * g_start_health;
        g_until[card] = waves ? g_wave + waves : kForGood;
        g_fx |= Bit(card);
        if (card == cMedic && p) g_harmed_at = 0;
        // (the dead man's hand: what's left of the others' waves twice too)
        if (card == cDead)
            for (const Kept& k : g_kept)
                if (k.card >= 0 && k.card < kDeckCards && k.card != cDead && g_until[k.card] < kForGood) g_until[k.card] += std::max(0, g_until[k.card] - g_wave.load());
    }
    if (curse >= 0) g_until[kDeckCards + curse] = g_wave + std::max(1, waves ? waves : card == cLife ? 1 : 2), g_fx |= Bit(kDeckCards + curse);
    HintNow(std::string(kDeck[card].name) + For(waves) + (curse >= 0 ? std::string(". BUT ") + kCurseName[curse] : ""));
    if (!woken.empty()) Hint(woken);
    else if (Links(card) && g_deals <= 3) Hint("A CARD OF ITS SUIT OR RANK NEXT TIME KEEPS IT GOING");
    LOGR("cards: %s eaten%s%s, wave %d, cash %d, on now %012llX", kDeck[card].name, curse >= 0 ? ", with " : "", curse >= 0 ? kCurseName[curse] : "", g_wave.load(), g_cash.load(), (unsigned long long)g_fx.load());
    game::TestEvent("card_eaten");
    if (card == cSplit) Hint("YOUR PARTNER HAS THE OTHER HALF: IT WORKS ONCE YOU'VE BOTH EATEN");
    if (card >= cBuddy) game::TestEvent("card_coop");
    else if (card >= cVampire) game::TestEvent("card_new");
}

// ---- what the newer ones do (user 2026-12-29)
bool Suited(int card) { return card >= 0 && card < kDeckCards && kFace[card].suit >= 0; }
bool TwiceIn(uint64_t fx, int flags, int card, uint64_t pairs) {
    if (!(fx >> card & 1) || !Keeps(card) || card == cDead || card == cSplit) return false;
    return (pairs >> card & 1) || (fx >> cDead & 1) || ((flags & 8) && Suited(card));  // (three of a suit: the three on the flap)
}
bool Twice(int card) { return g_active && TwiceIn(g_fx, g_suited ? 8 : 0, card, MyPairs()); }
float SoftFactor() {
    float f = Fx(cSoft) ? Twice(cSoft) ? 0.36f : 0.6f : 1.0f;
    for (int i = 0; i < coop::kMaxPlayers && coop::Networked(); i++) {
        Net n;
        uint32_t session;
        if (coop::OnslaughtNet(i, n, session) && (n.fx >> cSoft & 1)) f = std::min(f, TwiceIn(n.fx, n.flags, cSoft, n.pairs) ? 0.36f : 0.6f);
    }
    return f;
}
std::set<int> g_hands_paid;  // this run's, each once
void HandsTick() {
    int card[3], n = 0, bad = 0;
    for (const Kept& k : g_kept) {
        if (k.card < 0 || k.spent) continue;
        bad += k.curse >= 0 || k.card >= kDeckCards;
        if (Suited(k.card)) card[n++] = k.card;
    }
    if (const bool on = bad == 3; on != g_cursed_flap) {
        g_cursed_flap = on;
        HintNow(on ? "THE CURSED FLAP: EVERYTHING PAYS DOUBLE" : "THE CURSE IS LIFTED: PAY AS IT WAS");
        LOGR("cards: the cursed flap %s", on ? "on" : "off");
        if (on) game::TestEvent("flap_cursed");
    }
    if (const bool on = n == 3 && kFace[card[0]].suit == kFace[card[1]].suit && kFace[card[0]].suit == kFace[card[2]].suit; on != g_suited) {
        g_suited = on;
        if (on) HintNow("THREE OF A SUIT: ALL THREE ARE TWICE AS STRONG"), game::TestEvent("hand_suit");
        LOGR("cards: three of a suit %s", on ? "on" : "off");
    }
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++) {
            const int lo = std::min(card[i], card[j]), hi = std::max(card[i], card[j]);
            if (kFace[lo].rank != kFace[hi].rank || !g_hands_paid.insert(lo * 100 + hi).second) continue;
            const int pays = 1000 * (g_cursed_flap ? 2 : 1);
            Earn(pays);
            HintNow("A PAIR: $" + std::to_string(pays));
            LOGR("cards: a pair, %s and %s: $%d", kDeck[lo].name, kDeck[hi].name, pays);
            game::TestEvent("hand_pair");
        }
    if (n == 3 && std::all_of(card, card + 3, [](int c) { return kFace[c].rank >= 11 && kFace[c].rank <= 13; })) {
        std::sort(card, card + 3);
        if (g_hands_paid.insert(1000000 + card[0] * 10000 + card[1] * 100 + card[2]).second) {
            g_lives = std::min(kLivesMax, g_lives + 1);
            HintNow("THREE FACES: ONE MORE LIFE");
            LOGR("cards: three faces: %d lives", g_lives.load());
            game::TestEvent("hand_faces");
        }
    }
}
void LiveGrenade(X86Context& ctx, const float* at) {
    const uint32_t pool = R32(0x2D1998);
    static uint32_t buf = 0;
    if (!buf) buf = mem::AllocSystem(0x60, 16);
    if (!pool || !buf) return;
    std::uniform_real_distribution<float> u(-0.8f, 0.8f);
    const float m[20] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, at[0], at[1], at[2], 1, u(g_rng), 0.5f, u(g_rng), 0};
    std::memcpy(HostPtr(buf), m, sizeof m);
    static constexpr hle::Map kMake = hle::Make({hle::edi, hle::stack, hle::stack, hle::stack, hle::stack});
    hle::Call(ctx, 0x1DD000, kMake, {pool, buf, buf + 0x40, 3, 0});
}
// a blast there now, the player's: the grenade's own (0x1E3700: 0x1E0970, eax the kind 3, edx the attacker, xmm2 the radius [0x2888F4];
// the world, &place, &normal, the harm, the effect's hash, 0, 1, its side). harm 0: only seen and heard (a joining copy's)
bool g_booming = false;
void Blast(X86Context& ctx, const float* at, float harm) {
    static uint32_t buf = 0;
    if (!buf) buf = mem::AllocSystem(16, 16);
    if (!buf) return;
    const float place[4] = {at[0], at[1], at[2], 1};
    std::memcpy(HostPtr(buf), place, sizeof place);
    static constexpr hle::Map kBlast = hle::Make({hle::eax, hle::edx, hle::stack, hle::stack, hle::stack, hle::stack, hle::stack, hle::stack, hle::stack, hle::stack, hle::stack});
    const auto was = ctx.xmm[2];
    ctx.xmm[2].f[0] = harm > 0 ? 5.0f : 0.1f;
    uint32_t bits;
    std::memcpy(&bits, &harm, 4);
    g_booming = true, g_boom_until = NowMs() + 100;
    hle::Call(ctx, 0x1E0970, kBlast, {3, Player(), R32(0x2D45D4), buf, 0x2AF560, bits, 0x5E980000, 0x6855DD90, 0, 1, 3});
    g_booming = false, g_boom_until = 0;
    ctx.xmm[2] = was;
}
void BoomTick(X86Context& ctx, uint64_t now) {
    for (size_t i = 0; i < g_booms.size();) {
        const BoomAt b = g_booms[i];
        if (now < b.when) { i++; continue; }
        g_booms.erase(g_booms.begin() + std::ptrdiff_t(i));
        if (b.grenade) { LiveGrenade(ctx, b.at); game::TestEvent("martyr_grenade"); continue; }
        const size_t before = g_booms.size();
        Blast(ctx, b.at, RunsWaves() ? 400.0f : 0.0f);
        LOGR("cards: chain reaction at %.1f %.1f %.1f (%zu waiting)", double(b.at[0]), double(b.at[1]), double(b.at[2]), before);
        game::TestEvent("chain_reaction");
    }
}
uint64_t g_bleed_after = 0;
void CardKill(bool melee) {
    g_my_kills++;
    const uint32_t p = Player();
    if (!p || R32(p + kCharState) != 0) return;
    float& h = G<float>(p + kCharHealth);
    if (Fx(cVampire) && h > 0 && h < g_start_health) {
        const float was = h;
        h = std::min(g_start_health, h + g_start_health * (Twice(cVampire) ? 0.16f : 0.08f));
        LOGR("cards: vampire: %.0f health to %.0f", double(was), double(h));
        game::TestEvent("vampire");
    }
    if (melee && Fx(cPick) && !Cursed(uNoGrenades)) {
        uint16_t& nades = G<uint16_t>(p + kCharGrenades);
        nades = uint16_t(std::min(kGrenadesMax, nades + (Twice(cPick) ? 2 : 1)));
        Hint("PICKPOCKET: A GRENADE");
        LOGR("cards: pickpocket: %u grenades", nades);
        game::TestEvent("pickpocket");
    }
    g_bleed_after = NowMs() + 10000;
}
void DropEvent(int e) {
    g_fx &= ~Bit(kEventBit + e);
    KeptSync();
}
void HunterDown(bool mine) {
    LOGR("cards: the bounty hunter is dead%s", mine ? ", this player's kill" : "");
    if (!Fx(kEventBit + eHunter)) return;
    const int pays = kHunterPays * (g_cursed_flap ? 2 : 1);
    Earn(pays);
    DropEvent(eHunter);
    HintNow("THE BOUNTY HUNTER IS DEAD: $" + std::to_string(pays));
    game::TestEvent("hunter_down");
}
// the harm the player takes: the magazine knocked out by a hard one, the hunter's kill
void HarmDone(uint32_t by, float lost, bool killed) {
    static float sum = 0;
    static uint64_t from = 0, knocked = 0;
    const uint64_t now = NowMs();
    if (now - from > 800) from = now, sum = 0;
    sum += std::max(0.0f, lost);
    if (Cursed(uButter) && !killed && sum > g_start_health * 0.08f && now - knocked > 5000) {
        sum = 0, knocked = now;
        if (g_rng() % 100 < 60) game::VrKnockMag(), LOGR("cards: butterfingers");
    }
    if (killed && by && g_hunters.count(by) && Fx(kEventBit + eHunter)) {
        const int half = g_cash / 2;
        g_cash -= half;
        DropEvent(eHunter);
        HintNow("THE BOUNTY HUNTER GOT YOU: $" + std::to_string(half) + " GONE, AND SO IS IT");
        LOGR("cards: the bounty hunter's kill: $%d taken, %d left", half, g_cash.load());
        game::TestEvent("hunter_won");
    }
}
// a reload: the rounds in the gun going up after a shot or a change of magazine. $50 with the tax; the next shot's BIG GAME's
std::string g_load_gun;
int g_load_clip = -1;
float g_loaded = 0;
bool g_load_paid = false, g_big_next = false;
void LoadTick() {
    const std::string gun = weapons::HeldCode();
    const uint32_t w = weapons::HeldWeapon(), ammo = w ? R32(w + 0xF4) : 0;
    g_dry = g_dev_dry || (!gun.empty() && ammo && !G<uint16_t>(ammo + 0x18));
    if (gun.empty() || !ammo) return;
    const int clip = int(G<uint16_t>(ammo + 0x18));
    if (gun != g_load_gun) {
        g_load_gun = gun, g_load_clip = clip, g_loaded = 0, g_load_paid = g_big_next = false;
        return;
    }
    const int more = clip - g_load_clip;
    g_load_clip = clip;
    if (more <= 0) return;
    g_loaded += float(more);
    if (Cursed(uTaxes) && !g_load_paid) {
        const int tax = std::min(50, g_cash.load());
        g_cash -= tax;
        LOGR("cards: a reload taxed: $%d", tax);
        game::TestEvent("reload_taxed");
    }
    g_load_paid = true;
    // (a shell gun's: four of them)
    if (more > 1 || g_loaded >= 4) g_big_next = true;
}
void LoadShot() {
    g_load_paid = false, g_loaded = 0;
    if (g_big_next && Fx(cBig)) g_big_until = NowMs() + 400, game::TestEvent("big_game"), LOGR("cards: big game's shot");
    g_big_next = false;
}
// SLOW BLOOD: two seconds at under a third, once a wave
int g_slow_wave = 0;
void SlowTick(float h, uint64_t now) {
    if (!Fx(cSlow) || coop::Networked() || g_slow_wave == g_wave || h <= 0 || h > g_start_health * 0.2f) return;
    g_slow_wave = g_wave, g_slow_until = now + (Twice(cSlow) ? 4000 : 2000);
    xr::Pulse(0, 0.6f, 0.2f), xr::Pulse(1, 0.6f, 0.2f);
    LOGR("cards: slow blood at %.0f health", double(h));
    game::TestEvent("slow_blood");
}
// SILENT NIGHT: their guns silenced, all they sound like next to nothing (sound/mixer.cpp asks by place)
struct HushAt { uint32_t ch; float at[3]; uint64_t shot; };
std::mutex g_quiet_lock;
std::vector<HushAt> g_quiet;
std::atomic<bool> g_quiet_on{false};
void QuietTick() {
    const bool on = Shared(kEventBit + eSilent);
    if (!on && !g_quiet_on) return;
    std::vector<HushAt> now;
    const uint32_t pool = R32(kPool), list = pool + kAliveList;
    const uint32_t cap = pool ? std::min(R32(list + 4), 64u) : 0, array = pool ? R32(list + 0xC) : 0;
    for (uint32_t i = 0; array && i < cap; i++) {
        const uint32_t ch = R32(array + i * 4);
        if (!ch || R32(ch + kCharTeam) == 0 || !Name(ch + kCharName) || coop::npcs::IsBody(ch) || ch == Player()) continue;
        if (const uint32_t w = R32(ch + 0x29C)) G<uint8_t>(w + 0x108) = on;
        const float* at = &G<float>(ch + kCharPos);
        now.push_back({ch, {at[0], at[1], at[2]}, 0});
    }
    std::lock_guard lock(g_quiet_lock);
    for (HushAt& a : now)
        for (const HushAt& b : g_quiet) if (a.ch == b.ch) a.shot = b.shot;
    g_quiet.swap(now), g_quiet_on = on;
}
// DUAL WIELD (user 2026-12-31): an smg in the hand is doubled; one in the other slot is brought up; with none, one this level
// has, its silencer on, in the other slot's place, and what was there comes back once the wave is over
std::string g_dual_gun, g_dual_back;
bool g_dual_done = false, g_dual_back_quiet = false;
uint64_t g_dual_next = 0;
void DualTick(X86Context& ctx, uint64_t now) {
    const bool on = Fx(cDual);
    static bool was = false;
    if (on && !was) game::VrDualReset();  // (a full one each time)
    was = on;
    if (now < g_dual_next || (!on && !g_dual_done && g_dual_back.empty())) return;
    g_dual_next = now + 250;
    const uint32_t p = Player();
    const std::string held = weapons::HeldCode();
    if (!p || R32(p + kCharState) != 0 || held.empty() || g_prize_up || game::VrGunAway() || weapons::InvBusy()) return;
    const std::vector<std::string> mine = weapons::CarriedCodes();
    if (on) {
        if (g_dual_done) return;
        if (game::VrDualKind(held)) {
            g_dual_done = true;
            Hint("SILVER GUNS: NO RELOADS. EACH TRIGGER FIRES ITS OWN");
            return;
        }
        g_dual_next = now + 1500;
        for (const std::string& c : mine)
            if (game::VrDualKind(c)) return LOGR("dual: the %s brought up", c.c_str()), void(weapons::DevSwap());
        std::vector<const char*> can;
        for (const char* c : {"SMG", "SM3", "MP1", "P90"}) if (weapons::InTable(c)) can.push_back(c);
        if (can.empty()) return;
        g_dual_gun = can[(uint32_t(now) * 2654435761u >> 16) % can.size()], g_dual_back.clear();
        for (const std::string& c : mine) if (c != held) g_dual_back = c, g_dual_back_quiet = weapons::CarriedSuppressed(c);
        LOGR("dual: no smg: a silenced %s given, %s to come back", g_dual_gun.c_str(), g_dual_back.empty() ? "nothing" : g_dual_back.c_str());
        weapons::GiveAs(ctx, g_dual_gun, true);
        return;
    }
    g_dual_done = false;
    if (g_dual_back.empty()) return;
    auto has = [&](const std::string& c) { return std::find(mine.begin(), mine.end(), c) != mine.end(); };
    if (!has(g_dual_gun) || has(g_dual_back)) return g_dual_back.clear();  // (let go of since: the player's own choice)
    g_dual_next = now + 1500;
    // (it goes into the slot not in the hand: the smg's, with the other gun up)
    if (held == g_dual_gun && mine.size() > 1) return void(weapons::DevSwap());
    LOGR("dual: the %s back for the %s", g_dual_back.c_str(), g_dual_gun.c_str());
    weapons::GiveAs(ctx, g_dual_back, g_dual_back_quiet);
    g_dual_back.clear();
}
// (run: a new one. Else the last life's end: the bad ones are the enemies', they stay)
void CardsReset(bool run) {
    const uint64_t stay = run ? 0 : g_fx & kEventBits;
    for (Kept& k : g_kept) k.spent = false;  // (off it, all of them: KeptSync)
    g_fx = stay, g_armor = 0, g_stash_medkits = g_stash_grenades = 0;
    if (run) {
        std::memset(g_until, 0, sizeof g_until), std::memset(g_event_seen, 0, sizeof g_event_seen), std::memset(g_theirs, 0, sizeof g_theirs);
        g_shared = 0, g_drawn_shadow = 0, g_deals = 0, g_hunter_wave = 0, g_slow_wave = 0, g_house_wave = g_house_used = 0;
        g_cards_wave = 1, g_hands_paid.clear(), g_hunters.clear(), g_booms.clear();
        g_suited = g_cursed_flap = false, g_quiet_on = false, g_load_gun.clear();
    }
    KeptSync();
    CoopReset(run);
    if (run) g_dual_back.clear(), g_dual_gun.clear(), g_dual_done = false;
    g_deal = Deal{};
    if (run) g_pouch = Pouch{}, game::CardsShow(nullptr);
}
// a wave starts, or its cards are dealt: those run out are gone
void CardsWave(int wave) {
    if (wave < kForGood) g_cards_wave = wave;
    for (int i = 0; i < kEventBit + kEvents; i++)
        if ((g_fx >> i & 1) && g_until[i] < wave) {
            g_fx &= ~Bit(i);
            LOGR("cards: %s over", BitName(i));
            bool spent = false;
            for (Kept& k : g_kept) if (i < kDeckCards && k.card == i && Links(i) && wave < kForGood) k.spent = spent = true;
            if (spent) game::TestEvent("card_spent");
            if (i < kDeckCards) Hint(std::string(BitName(i)) + (!spent ? " IS OVER" : g_deals <= 3 ? " IS SPENT: ITS SUIT OR RANK WAKES IT" : " IS SPENT"));
        }
    if (wave >= kForGood) DropSpent(-1);
    KeptSync();
}
// what works on the enemies works for everyone: the partners' as they come on, told of
void SharedTick() {
    uint64_t all = g_fx & kSharedBits;
    for (int i = 0; i < coop::kMaxPlayers; i++) {
        Net net;
        uint32_t session;
        uint64_t fx = 0;
        if (coop::Networked() && coop::OnslaughtNet(i, net, session)) fx = net.fx & kSharedBits;
        for (int b = 0; b < kEventBit + kEvents; b++) {
            if (!((fx & ~g_theirs[i]) >> b & 1)) continue;
            if (b >= kEventBit) g_event_seen[b - kEventBit]++;
            Hint(b >= kEventBit ? std::string("YOUR PARTNER DREW A BAD ONE: ") + kEventSays[b - kEventBit] : std::string("YOUR PARTNER\'S CARD, FOR ALL: ") + BitName(b));
        }
        g_theirs[i] = fx, all |= fx;
    }
    g_shared = all;
}
// each tick: the health that comes back, the armor spent, what a drawback keeps from the player put by
void CardsTick(uint64_t now) {
    SharedTick();
    HandsTick();
    LoadTick();
    QuietTick();
    const uint32_t p = Player();
    if (!p || R32(p + kCharState) != 0) return;
    if (Fx(cArmor) && g_armor <= 0) g_fx &= ~Bit(cArmor), KeptSync(), Hint("THE ARMOR IS SPENT");
    float& h = G<float>(p + kCharHealth);
    if (Fx(cMedic) && h > 0 && h < g_start_health && now - g_harmed_at > 2500) h = std::min(g_start_health, h + g_start_health * (Twice(cMedic) ? 0.1f : 0.05f) * float(g_tick_ms) / 1000);
    SlowTick(h, now);
    // BLEEDER: a kill stops it for ten seconds; it never kills
    if (Cursed(uBleeder) && g_left > 0 && g_wave > 0 && now > g_bleed_after && h > g_start_health * 0.08f) h -= g_start_health * 0.012f * float(g_tick_ms) / 1000;
    uint8_t& med = G<uint8_t>(p + kPlayerMedkits);
    uint16_t& nades = G<uint16_t>(p + kCharGrenades);
    if (Cursed(uNoMedkits)) {
        // (said: taken with nothing to show for it, they looked broken, user 2026-12-31)
        if (med) Hint("NO MEDKITS CARD: YOURS ARE KEPT TILL IT ENDS"), LOGR("cards: %u medkits put by", unsigned(med));
        g_stash_medkits += med, med = 0;
    }
    else if (g_stash_medkits) med = uint8_t(std::min(kMedkitMax, med + g_stash_medkits)), g_stash_medkits = 0;
    if (Cursed(uNoGrenades)) g_stash_grenades += nades, nades = 0;
    else if (g_stash_grenades) nades = uint16_t(std::min(kGrenadesMax, nades + g_stash_grenades)), g_stash_grenades = 0;
    if (Fx(cFrags) && nades < 2) nades = 2;
    if (Shared(cRadar)) {
        float at[7][3], d[7];
        const int n = game::EspNearest(&G<float>(p + kCharPos), at, d, 7);
        std::lock_guard lock(g_last_lock);
        std::memcpy(g_radar_at, at, sizeof at), std::memcpy(g_radar_dist, d, sizeof d), g_radar_n = n, g_radar_set = now;
    }
}

// (user 2026-12-29) every other wave: after 2, 4.. The last pick lasts to the run's end
bool DealsAfter(int wave) { return wave > 0 && wave % 2 == 0; }
void NoPrize() {
    CardsWave(g_wave + 1);
    HintNow("WAVE " + std::to_string(g_wave.load()) + " CLEARED. CARDS AFTER THE NEXT ONE");
}
void OfferPrize() {
    CardsWave(g_wave + 1);  // (the wave is over: what lasted till its end too)
    g_deals++;
    DealCards();
    g_prize_up = true;
    SetPhase(Phase::Prize);
    HintNow("WAVE " + std::to_string(g_wave.load()) + " CLEARED: TWO CARDS ON YOUR LEFT ARM");
    game::TestEvent("onslaught_shop");
}
// the bad one up on the flap by itself; three there already: one of them, any, goes
void EventNow(uint64_t now) {
    Deal& d = g_deal;
    const int k = d.event, card = d.card[k];
    d.event = -1, d.gone[k] = true;
    int slot = FreeSlot();
    std::string lost;
    for (int i = 0; i < game::kKeptCards && slot < 0; i++) if (g_kept[i].spent) LetGo(slot = i);
    if (slot < 0) slot = int(g_rng() % game::kKeptCards), lost = kDeck[g_kept[slot].card].name, LetGo(slot);
    g_kept[slot] = {card, -1, k, now};
    g_until[BitOf(card)] = g_wave + 1, g_fx |= Bit(BitOf(card));
    g_event_seen[card - kDeckCards]++;
    HintNow(kEventSays[card - kDeckCards]);
    if (!lost.empty()) Hint("IT TOOK THE PLACE OF " + lost);
    LOGR("cards: %s on by itself%s%s, on now %012llX", kDeck[card].name, lost.empty() ? "" : ", in the place of ", lost.c_str(), (unsigned long long)g_fx.load());
    game::TestEvent("card_event");
}
void CardsShut(const char* why) {
    Deal& d = g_deal;
    if (d.event >= 0) EventNow(NowMs());
    // (in the hand: not lost; nothing off the flap the player hasn't picked)
    if (const int k = d.held >= 0 ? d.held : d.swap; k >= 0) {
        if (Keeps(d.card[k]) && (DropSpent(d.card[k]), FreeSlot() < 0)) Hint("YOUR THREE CARDS STAY");
        else Eat(d.card[k], d.curse[k], -1, d.waves[k]);
    }
    DropSpent(-1);  // (not woken: gone)
    LOGR("cards: put away (%s), cash %d", why, g_cash.load());
    g_deal = Deal{};
    g_prize_up = false, g_shut_now = true;
}
void TakeCard(int k) {
    g_deal.held = k;
    g_deal.gone[k] = !Keeps(g_deal.card[k]) && !Brief(g_deal.card[k]);  // (one that stays has a twin there, for the flap)
    LOGR("cards: %s taken", kDeck[g_deal.card[k]].name);
    game::CardsTake();
    game::TestEvent("card_taken");
}
// the cards' time, every copy's
void ShopTick(X86Context&, uint64_t now) {
    if (!g_prize_up) return;
    const uint64_t up = now - g_phase_at;
    g_shop_secs = int((kPrizeTimeoutMs - std::min(up, kPrizeTimeoutMs) + 999) / 1000);
    if (up > kPrizeTimeoutMs || (!xr::Stereo() && up > 20000)) CardsShut("the time's up");
}
// each tick of the run: the flap, the pick and the bite, by hand
void PouchTick(uint64_t now) {
    Deal& d = g_deal;
    Pouch& w = g_pouch;
    if (g_over || Range() || R32(Player() + kCharState) != 0) {
        game::VrUnstow(), w.open = w.flap = false;
        return game::CardsShow(nullptr);
    }
    const float dt = float(g_tick_ms) / 1000;
    game::CardsLook look;
    xr::Hand h[2];
    float head[3], hy, hp, at[3], ax[9], pinch[3];
    float want_angle = w.open ? 2.05f : 0, want_squeeze = 0;
    if (xr::Stereo() && xr::Hands(h[0], h[1], head) && h[1].ok && xr::HeadAngles(hy, hp) && game::CardsPouch(at, ax) && game::CardsPinch(pinch)) {
        // the pinch point in the pouch's own frame: x to the hand, y away over the arm, z out of it
        float l[3];
        const float r[3] = {pinch[0] - at[0], pinch[1] - at[1], pinch[2] - at[2]};
        for (int i = 0; i < 3; i++) l[i] = ax[i] * r[0] + ax[3 + i] * r[1] + ax[6 + i] * r[2];
        const float away = std::sqrt(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]);
        // the hand is the cards' while the gun is stowed (vr_grenade.cpp); the gun back: the flap falls shut
        float q;
        const bool free = game::CardsHand(q);
        if (free != w.free) {
            w.free = free, w.pinch_was = true, w.hover = -1, w.press_at = 0;
            if (!free) w.open = w.flap = false;
        }
        const float press = std::max(h[1].grip, h[1].trigger);
        const bool pinched = w.free && press > (w.pinch_was ? 0.35f : 0.55f), edge = pinched && !w.pinch_was;
        w.pinch_was = pinched || !w.free;
        if (edge) w.press_at = now;
        if (!pinched) w.press_at = 0;
        bool near = false;
        const bool grip = w.free && h[1].grip > (w.grip_was ? 0.35f : 0.55f), grip_edge = grip && !w.grip_was;
        w.grip_was = grip || !w.free;
        if (!grip) w.gripped = -1;
        if (w.free) want_squeeze = press * 0.9f;
        if (d.held >= 0) {
            want_squeeze = 1;
            // the mouth: under the eyes and a little ahead
            const float cp = std::cos(hp), sp = std::sin(hp), sy = std::sin(hy), cy = std::cos(hy);
            const float o[3] = {0, -0.075f, -0.05f};
            const float y = o[1] * cp - o[2] * sp, z = o[1] * sp + o[2] * cp;
            const float m[3] = {head[0] + z * sy, head[1] + y, head[2] + z * cy};
            float c[3];
            game::CardsHeldAt(c);
            const float near_c = Dist(c, m), near_p = Dist(pinch, m);
            if (std::min(near_c, near_p) < 0.115f) {
                game::CardsBite();
                xr::Pulse(1, 0.6f, 0.08f);
                const int k = std::exchange(d.held, -1), card = d.card[k];
                if (Keeps(card) && (DropSpent(card), FreeSlot() < 0)) {
                    d.swap = k;
                    HintNow("THREE IS THE MOST: TAKE ONE OFF THE FLAP TO SWAP IT");
                } else {
                    Eat(card, d.curse[k], k, d.waves[k]);
                    d.gone[k] = true, d.done_at = now;
                    if (!Keeps(card) && !Brief(card)) CardsShut("one eaten");  // (else: seen going up to the flap first)
                }
            }
        } else if (d.torn >= 0) {
            // the one off the flap: let fall
            want_squeeze = 1;
            if (press < 0.35f) d.torn = -1, d.fell_at = d.done_at = now, xr::Pulse(1, 0.2f, 0.03f);
        } else if (d.done_at) {
            w.hover = -1;
        } else if (w.flap) {
            // the flap follows the hand round its hinge
            // (its edge goes as the hand has since, a little further: taken anywhere on it, it lifts the same)
            constexpr float kGain = 1.3f;
            const float ny = w.edge[0] + (l[1] - w.from[0]) * kGain, nz = w.edge[1] + (l[2] - w.from[1]) * kGain;
            const float a = std::atan2(nz - 0.010f, -(ny - game::kPouchHalfH));
            want_angle = a < -1.6f ? 2.2f : std::clamp(a, 0.0f, 2.2f);  // (right over the back: open)
            want_squeeze = 1;
            if (!pinched) {
                w.flap = w.parted = false;
                const bool was = w.open;
                w.open = w.angle > (was ? 1.5f : 0.5f);
                want_angle = w.open ? 2.05f : 0;
                xr::Pulse(1, 0.35f, 0.04f);
                // (one kept: how they add up, in the words' place, those waiting behind others are never seen)
                if (w.open && !was && g_prize_up) HintNow(std::any_of(std::begin(g_kept), std::end(g_kept), [](const Kept& k) { return k.card >= 0; }) ? "GOLD EDGE: IT WAKES A FADED CARD, OR KEEPS ONE GOING" : "PICK ONE OF THE TWO: HOLD GRIP ON IT");
                if (w.open && !was) game::TestEvent(g_prize_up ? "pouch_open" : "pouch_looked");
                if (!w.open && was && g_prize_up) CardsShut("the flap shut");
            }
        } else if (w.free) {
            // the flap's free edge, where it is now
            const float ey = game::kPouchHalfH - std::cos(w.angle) * game::kFlapH, ez = 0.010f + std::sin(w.angle) * game::kFlapH;
            // how far the hand is from the flap, any of it: down it from the hinge and off its face
            const float ex = std::max(0.0f, std::fabs(l[0]) - game::kPouchHalfW);
            const float hy = l[1] - game::kPouchHalfH, hz = l[2] - 0.010f;
            const float down = -std::cos(w.angle) * hy + std::sin(w.angle) * hz, off = std::sin(w.angle) * hy + std::cos(w.angle) * hz;
            const float ed = down - std::clamp(down, 0.0f, game::kFlapH);
            const float to_flap = std::sqrt(ex * ex + ed * ed + off * off);
            int over = -1;
            if (d.swap >= 0 && w.open) {
                // in the flap's own frame: its cards on the inside
                const float c = std::cos(w.angle), sn = std::sin(w.angle), dy = l[1] - game::kPouchHalfH, dz = l[2] - 0.010f;
                const float fy = c * dy - sn * dz, fz = sn * dy + c * dz;
                float best = 0.06f;
                for (int i = 0; i < game::kKeptCards; i++) {
                    if (g_kept[i].card < 0 || g_kept[i].card >= kDeckCards) continue;
                    const float cx = l[0] - game::kKeptX * float(i - 1), cy = std::max(0.0f, std::fabs(fy - game::kKeptY) - 0.022f);
                    const float q = std::sqrt(cx * cx + cy * cy + fz * fz);
                    if (q < best) best = q, over = 2 + i;
                }
            } else if (w.open && d.event < 0) {
                float best = 0.075f;
                for (int k = 0; k < 2; k++) {
                    if (d.gone[k] || d.card[k] < 0) continue;
                    const float cx = l[0] - (k ? game::kCardX : -game::kCardX), cz = l[2] - 0.02f, cy = std::max(0.0f, std::fabs(l[1]) - 0.03f);
                    const float q = std::sqrt(cx * cx + cy * cy + cz * cz);
                    if (q < best) best = q, over = k;
                }
            }
            if (over != w.hover) w.hover = over, w.squeeze = std::min(w.squeeze, 0.3f), over >= 0 ? xr::Pulse(1, 0.15f, 0.02f) : void();
            // (shut, from a hand's length away; open, nearer: the cards are what's reached for then)
            near = over < 0 && to_flap < (w.open ? 0.065f : 0.12f) + (w.near ? 0.025f : 0.0f);
            if (!near) w.parted = true;
            if (over >= 0) w.press_at = 0;
            if (near && !w.near && w.parted) xr::Pulse(1, 0.3f, 0.025f);
            if (near && pinched && w.press_at && now - w.press_at < 600) {
                LOGR("cards: the flap in hand, from %.1f cm, %d ms after the press", double(to_flap) * 100, int(now - w.press_at));
                w.flap = true, w.press_at = 0;
                w.from[0] = l[1], w.from[1] = l[2], w.edge[0] = ey, w.edge[1] = ez;
                xr::Pulse(1, 0.5f, 0.04f);
                if (to_flap > 0.03f) game::TestEvent("flap_snapped");
            }
            // (user 2026-12-30: the grip takes it, closed over the card and held a quarter of a second)
            if (grip_edge) w.gripped = over;
            if (over >= 0) {
                const bool on_it = grip && w.gripped == over;
                want_squeeze = on_it ? 1.0f : 0;
                if (on_it && w.squeeze > 0.93f) {
                    w.gripped = -1;
                    if (over >= 2) {
                        // off the flap, and the one eaten up in its place
                        const int i = over - 2, k = std::exchange(d.swap, -1);
                        d.torn = g_kept[i].card, d.torn_waves = WavesLeft(d.torn), d.torn_curse = g_kept[i].curse, d.torn_from = over, w.hover = -1;
                        LetGo(i);
                        Eat(d.card[k], d.curse[k], k, d.waves[k]);
                        d.gone[k] = true;
                        game::CardsTake();
                        xr::Pulse(1, 0.6f, 0.05f);
                        game::TestEvent("card_swapped");
                    } else {
                        TakeCard(over);
                        w.hover = -1;
                        xr::Pulse(1, 0.6f, 0.05f);
                        if (!d.told_eat) d.told_eat = true, HintNow("EAT IT: BRING THE CARD TO YOUR MOUTH");
                    }
                }
            }
        } else w.hover = -1;
        w.near = near;
        const bool on = w.flap || (near && w.parted);
        if (near && !w.flap && w.parted) want_squeeze = std::max(want_squeeze, 0.35f);  // (the fingers ready round its edge)
        if (on && !w.flap) w.snap_x = std::clamp(l[0], -(game::kPouchHalfW - 0.015f), game::kPouchHalfW - 0.015f);
        w.snap += std::clamp((on ? 1.0f : 0.0f) - w.snap, -9 * dt, 11 * dt);
    } else {
        w.near = false, w.snap = 0;
    }
    w.squeeze += std::clamp(want_squeeze - w.squeeze, -6 * dt, (w.flap ? 10.0f : 3.2f) * dt);
    const float lifted = w.angle;
    w.angle += std::clamp(want_angle - w.angle, -(w.flap ? 14.0f : 6.0f) * dt, (w.flap ? 14.0f : 6.0f) * dt);
    // the flap's sound as it comes up
    if (w.flap && int(lifted * 6) != int(w.angle * 6)) xr::Pulse(1, 0.2f, 0.015f);  // (ticks as it's lifted)
    if (w.flap && w.angle > 0.25f && !w.sounded) w.sounded = true, game::CardsLift(), LOGR("cards: the flap lifted");
    if (w.angle < 0.05f) w.sounded = false;
    // the run's first cards: how to get at them, again till it's done
    if (g_prize_up && g_deals == 1 && !w.open && !w.flap && now - g_phase_at > 2500)
        if (const int step = w.free ? 1 : 0; step != w.told || now - w.told_at > 9000) {
            w.told = step, w.told_at = now;
            HintNow(step ? "LIFT THE WRIST FLAP" : "HOLD GRIP OVER YOUR SHOULDER TO STOW YOUR WEAPON");
        }
    // the bad one: seen for a moment, then up
    if (w.open && !w.flap && d.event >= 0) {
        if (!d.event_at) d.event_at = now, HintNow("A BAD CARD"), xr::Pulse(1, 0.5f, 0.15f);
        else if (now - d.event_at > 1100) EventNow(now), xr::Pulse(1, 0.7f, 0.1f);
    }
    if (d.done_at && d.torn < 0 && now - d.done_at > 1500) CardsShut("one eaten");
    for (int k = 0; k < 2; k++) if (!d.gone[k]) look.card[k] = d.card[k], look.curse[k] = d.curse[k], look.waves[k] = d.waves[k];
    for (int i = 0; i < game::kKeptCards; i++) {
        const Kept& k = g_kept[i];
        look.kept[i] = k.card, look.kept_curse[i] = k.curse, look.kept_from[i] = k.from, look.spent[i] = k.spent;
        if (k.card >= 0) look.waves[3 + i] = WavesLeft(k.card);
        look.kept_t[i] = k.from < 0 ? 1.0f : std::min(1.0f, float(now - k.at) / 550);
    }
    if (g_brief.card >= 0) {
        constexpr int i = game::kKeptCards;
        look.kept[i] = g_brief.card, look.kept_curse[i] = g_brief.curse, look.kept_from[i] = g_brief.from, look.waves[3 + i] = WavesLeft(g_brief.card);
        look.kept_t[i] = g_brief.from < 0 ? 1.0f : std::min(1.0f, float(now - g_brief.at) / 550);
        look.brief_at = FreeSlot() < 0 ? i : FreeSlot();
    }
    if (d.held >= 0) look.held = d.card[d.held], look.held_curse = d.curse[d.held], look.held_from = d.held, look.waves[2] = d.waves[d.held];
    else if (d.torn >= 0) look.held = d.torn, look.held_curse = d.torn_curse, look.held_from = d.torn_from, look.waves[2] = d.torn_waves;
    // a gold edge round what matches: the pockets' with the flap's, and the flap's with the one in the hand (else with either)
    const int mine = d.held >= 0 ? d.card[d.held] : d.swap >= 0 ? d.card[d.swap] : w.hover >= 0 && w.hover < 2 ? d.card[w.hover] : -1;
    if (g_prize_up && !d.done_at) {
        for (int k = 0; k < 2; k++) look.gold[k] = look.card[k] >= 0 && MatchesAny(look.card[k]);
        for (int i = 0; i < game::kKeptCards; i++)
            look.gold[2 + i] = mine >= 0 ? Match(mine, g_kept[i].card) : (!d.gone[0] && Match(d.card[0], g_kept[i].card)) || (!d.gone[1] && Match(d.card[1], g_kept[i].card));
    }
    look.fall = d.fell_at ? float(now - d.fell_at) / 1000 : -1;
    look.hover = w.hover, look.angle = w.angle, look.squeeze = w.squeeze, look.snap = w.snap, look.snap_x = w.snap_x, look.free = w.free;
    look.busy = d.held >= 0 || d.torn >= 0 || w.flap || w.near || w.hover >= 0;  // (its grip no grenade's nor the gun's)
    // (the hud on the wrist: the run's numbers on the flap)
    look.hud = game::Opt().vr_wrist_hud;
    if (look.hud) look.info[0] = g_wave, look.info[1] = g_lives, look.info[2] = std::max(0, g_left.load()), look.info[3] = g_cash, look.info[4] = g_score, look.twice = g_cursed_flap;
    // (what's on, a partner's that works on the enemies too: a tab each under them)
    const uint64_t on = g_fx | g_shared;
    for (int i = 0, n = 0; i < kEventBit + kEvents && n < 9; i++) if (on >> i & 1) look.tabs[n++] = i;
    game::CardsShow(&look);
}
std::string CardsTip() {
    if (!g_prize_up) return {};
    const Deal d = g_deal;
    const Pouch w = g_pouch;
    const std::string left = "  0:" + std::string(g_shop_secs < 10 ? "0" : "") + std::to_string(std::min(59, g_shop_secs.load()));
    if (d.held >= 0) return "EAT IT" + left;
    if (!w.open) return (w.free ? "LIFT THE FLAP" : "HOLD GRIP OVER YOUR SHOULDER: GUN AWAY") + left;
    if (d.event >= 0) return "A BAD CARD";
    if (d.torn >= 0) return "LET IT GO";
    if (d.swap >= 0) return w.hover >= 2 && g_kept[w.hover - 2].card >= 0 ? std::string("SWAP ") + kDeck[g_kept[w.hover - 2].card].name : "TAKE ONE OFF THE FLAP" + left;
    if (d.done_at) return {};
    if (w.hover >= 0) {
        const int card = d.card[w.hover];
        std::string s = kDeck[card].name + For(d.waves[w.hover]), with;
        int n = 0;
        for (const Kept& k : g_kept) if (Match(card, k.card) && !n++) with = (k.spent ? ": WAKES " : ": KEEPS ") + std::string(kDeck[k.card].name);
        return s + with + (n > 1 ? " +" + std::to_string(n - 1) : "");
    }
    return (d.gone[0] || d.gone[1] ? "GRIP THE CARD TO TAKE IT" : "PICK ONE: GRIP IT") + left;
}
