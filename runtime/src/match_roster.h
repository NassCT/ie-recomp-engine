// The players of a match, for a cartridge whose match is known (NTR_MATCH_ROSTER).
#pragma once

#include <cstdint>

#include "runtime.h"

#ifdef NTR_MATCH_ROSTER

namespace ntr {

// A rank in the roster is no slot: a loaded save puts our players first, and each match played without leaving the
// game puts its rivals 11 or 16 entries further (IE1: from the 15th, the 26th, ... the 70th; IE2: the 16th, the 32nd,
// the 43rd, the 59th). One of ours who joins after that is past them (IE1: the 69th). The game keeps pointers by slot
// after it. IE1 Japan numbers nobody: by rank there.
#ifdef NTR_MATCH_ROSTER_OURS
constexpr uint32_t kRosterEntries = NTR_MATCH_ROSTER_COUNT;
inline uint32_t roster_entry(uint32_t i) { return NTR_MATCH_ROSTER + i * NTR_MATCH_ROSTER_SIZE; }
#else
constexpr uint32_t kRosterEntries = 0x84;
constexpr uint32_t kRosterBySlot = NTR_MATCH_ROSTER + kRosterEntries * NTR_MATCH_ROSTER_SIZE;
// The entry of slot `i` (0-15 our team, 16-31 the rivals), 0: nobody.
inline uint32_t roster_entry(uint32_t i) {
    const uint32_t e = rd32(kRosterBySlot + 4 * i);
    return e >= NTR_MATCH_ROSTER && e < kRosterBySlot ? e : 0;
}
#endif

}  // namespace ntr

#endif
