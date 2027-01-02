#pragma once
// onslaught's DUAL WIELD card (user 2026-12-31): the held smg again in the left hand, for a wave. vr_dual.cpp its trigger
// and shots. Both are silver and endless, no reloads (hooks.cpp KeepAmmo, vr_reload.cpp DualLoaded);
// vr_gun.cpp where it is; vulkan.cpp its second draw; ons_cards.inc the guns given and taken back
#include <cstdint>
#include <string>

struct X86Context;
namespace game {
const char* VrDualKind(const std::string& code);  // the plain gun's code of an smg (SM5: SMG), nullptr any other gun's
bool VrDualOn();                                  // any thread: a gun's in the left hand now
int VrDualShots();                                // how many it has fired
float VrDualKick();                               // degrees, now
float VrDualBolt();                               // 0 forward .. 1 back, now
void VrDualFrame(const std::string& code, bool hand);               // game thread, each gun frame
void VrDualFire(X86Context& ctx, uint32_t weapon, float dt, float faster);  // and each tick of the held gun's
void VrDualRightShot();                           // the right gun fired: the left keeps its pace
void VrDualReset();                               // the card eaten anew, or over
int VrDualDev();  // tests: 1 its trigger held
void VrDualDevSet(int bits);
// vr_gun.cpp's
std::string VrDualWays();                         // tests: each drawn barrel, degrees off its own controller
void VrAimLeft(bool left);                        // game thread: the shot being made is the left gun's
}  // namespace game
