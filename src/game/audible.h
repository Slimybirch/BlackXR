// shots heard from further away (src/game/audible.cpp)
#pragma once

namespace audible {
// once a frame of play (coop_shots.cpp's bullet step): the enemies' hearing range widened once, the distant shots due
void Frame();
// how much further than the game's own an enemy hears a shot (1: as the game); Onslaught's own hearing uses it too
float HearScale();
}  // namespace audible
