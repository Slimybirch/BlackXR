#pragma once
#include <cstdint>

struct X86Context;

// the title menu's ONSLAUGHT: the mission select page as an arena select (arena_select.cpp); game thread
namespace arena_select {
constexpr char kTitleText[] = "$RC_ONSLAUGHT";
bool On();
void Open(int pick = -1);  // before the mission select page is gone to; pick: CO-OP's ARENA, that one shown first
int At();       // the arena shown
void Closed();  // back on the title menu
void Again(int level);  // a run quit from its end page: the next title menu goes on to that arena's difficulty page
bool TakeAgain();  // on the title menu, once: true, its difficulty page set up, to be gone to now
bool Tick(X86Context& ctx, uint32_t ui, uint32_t root, uint32_t menu);  // on that page; true: CO-OP's was picked
void PageGone();
}
