// Guest addresses of the game engine's own data (not the NitroSDK), one header per game:
// game_<game>.h, picked by CMake with NTR_GAME like known_dumps_<game>.h (IE2, ie2fr, by default).
#pragma once

#ifdef NTR_GAME_HEADER
#include NTR_GAME_HEADER
#else
#include "game_ie2fr.h"
#endif
