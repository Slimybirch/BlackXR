// the magazines on the chest (vr_chest.cpp)
#pragma once
#include <cstdint>
#include <string>
namespace game {
enum class ChestKind { kNone, kMagazine, kFlat /* the P90's, long */, kShell, kLoader, kBox, kGrenade };
constexpr int kChestSlots = 6;
struct ChestRow {
    std::string code;
    ChestKind kind = ChestKind::kNone;
    float yaw = 0;  // the body's
    int n = 0;
    float at[kChestSlots][3];
};
void VrChestSupply(const std::string& code, ChestKind kind, int left, bool in_hand);
void VrChestTaken(const float* hand, const float* head);
bool VrChestReach(const float* hand, const float* head);
bool VrChestShown();
ChestRow VrChestRow();
void VrChestWidth(float w);
}  // namespace game
