// The dumps this build accepts, and the game's code and title. CMake (and the launcher, from the
// kit's game.txt) defines NTR_KNOWN_DUMPS_HEADER for -DNTR_GAME=<game>; without it, it is IE2
// (ie2fr). The headers come from tools/gen_known_dumps.py.
#pragma once

#ifdef NTR_KNOWN_DUMPS_HEADER
#include NTR_KNOWN_DUMPS_HEADER
#else
#include "known_dumps_ie2fr.h"
#endif
