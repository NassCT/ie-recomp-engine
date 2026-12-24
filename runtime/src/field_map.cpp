// The words over the field's map (ntr/field_map.h). Both games write them with sprites in front of the map, the people
// and the flag of the objective with others behind: gpu2d_map_words tells them apart, and which are there.
#include <ntr/field_map.h>

#include "../game/state.h"
#include "game.h"
#include "game_address.h"
#include "runtime.h"

namespace ntr {

#ifdef NTR_EUROPEAN

namespace {
bool g_on = false;
}

void field_map_frame(bool on) {
    const game::State* state = on ? game_state() : nullptr;
    g_on = state && state->on_field();
    gpu2d_hide_map_words(g_on);
}

bool field_map_view(FieldMapView& out) {
    out = {};
    const game::State* state = g_on ? game_state() : nullptr;
    if (!state) return false;
    const MapWords there = gpu2d_map_words();
    if (there.place) out.place = state->place_name();
    if (there.objective) out.objective = state->objective();
    out.light = there.light;
    return !out.place.empty() || !out.objective.empty();
}

#else

void field_map_frame(bool) {}
bool field_map_view(FieldMapView&) { return false; }

#endif

}  // namespace ntr
