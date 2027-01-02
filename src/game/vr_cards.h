#pragma once
// the buff cards' pouch on the left forearm and the card in the gun hand (user 2026-12-29): vr_cards.cpp holds how they look
// now and their meshes, ons_cards.inc what they do, vr_gun.cpp puts them and the hand in the gun's draw
#include <cstdint>

namespace game {
constexpr float kPouchHalfW = 0.078f, kPouchHalfH = 0.052f, kFlapH = 0.100f, kCardX = 0.0325f;
constexpr int kKeptCards = 3;            // on the flap's inside, side by side: x apart, y down from the hinge, their size
constexpr float kKeptX = 0.0455f, kKeptY = -0.051f, kKeptSize = 0.76f;
// (the numbers on the cards' corners: to 8)
constexpr float kCardW = 0.057f, kCardH = 0.080f;
struct CardsLook {
    int card[2] = {-1, -1}, curse[2] = {-1, -1};  // the pockets', -1 empty
    int hover = -1;                                // 0, 1 a pocket's, 2.. the flap's
    int held = -1, held_curse = -1, held_from = 0;  // the one in the hand, and where from (as hover)
    // the flap's; the pocket each came from. The fourth: the one on for this wave alone, in the first place free (3: over the three)
    int kept[4] = {-1, -1, -1, -1}, kept_curse[4] = {-1, -1, -1, -1}, kept_from[4] = {-1, -1, -1, -1}, brief_at = 0;
    float kept_t[4] = {1, 1, 1, 1};  // on their way up, 0..1
    int waves[7] = {};             // how long each works (1 to 4 shown in its corner): the pockets', the hand's, the flap's
    bool spent[3] = {}, gold[5] = {};  // the flap's run out, faded; a gold edge: the pockets', the flap's (they match)
    float fall = -1;               // the hand's let fall, seconds since
    float snap = 0, snap_x = 0;    // the gun hand drawn on the flap's edge: how far there, where along it
    float angle = 0, squeeze = 0;  // the flap's, radians open; the fingers' on a card
    bool free = false;             // the gun hand empty for them
    bool busy = false;             // a card in it
    bool hud = false;              // the run's numbers on the flap: the wave, lives, enemies, money, score
    int info[5] = {};
    int tabs[9] = {-1, -1, -1, -1, -1, -1, -1, -1, -1};  // what's on now, on the flap's lower half: effect bits, -1 none
    bool twice = false;            // (all of it paid twice: a 2x by the money)
};
void CardsShow(const CardsLook* look);    // game thread: as they are now (nullptr: away)
bool CardsUp();                           // any thread: the pouch is on the arm
bool CardsOpen();                         // any thread: and its flap is up
bool CardsHand(float& squeeze);           // the gun hand is the cards' (false: the gun's)
bool CardsPouch(float* at, float* axes);  // local space: its middle, its x, y, z in columns
bool CardsSnap(float* off);               // what moves the drawn hand onto the flap (local space); false: it isn't by it
bool CardsPinch(float* p);                // local space: between the gun hand's thumb and fingers
void CardsHeldAt(float* p);               // and the middle of a card held there
void CardsLift();                         // the flap's sound
bool CardsBusy();                         // any thread: a card in the gun hand
void VrStow();                            // vr_grenade.cpp: the gun put away, the hand free (VrStowed)
bool VrStowed();
void VrUnstow();
void CardsTake();                         // a card drawn out
void CardsBite();                         // the paper and the chewing
void CardsLoadCloth();                    // game thread: the game's own black cloth off the disc
// render thread, vr_gun.cpp and vulkan.cpp
constexpr int kCardParts = 9;             // the pouch, its flap, the two cards, the hand's, the flap's three and the wave's: bones 0, 3, 6 ..
bool CardsParts(float (*m)[12]);          // each one's place in local space (rows of 3 x 4); false: none up
bool CardsMesh(const uint8_t*& verts, uint32_t& vbytes, const uint16_t*& idx, uint32_t& count);
void CardsPaint(uint8_t* bgra, uint32_t w, uint32_t h);  // the cloth into its place in the deck's picture
bool VrHandPose(int h, float* A, float* pos);            // vr_gun.cpp: a controller's axes (columns) and place, local space
bool VrPouchArm(float* wrist, float* way, float* palm);  // vr_gun.cpp: the left arm as drawn, carried with its hand
}  // namespace game
