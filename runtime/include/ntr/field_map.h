// The map of the field (the top screen of the DS while the player walks): the name of the place and the story's
// objective, that the cartridge writes over it in letters too small for a picture in a corner of the window. Left out
// of the picture of the map, for a drawing of ours beside it (runtime/ui/field_map.h).
#pragma once

#include <string>

namespace ntr {

struct FieldMapView {
    std::string place, objective;  // empty: the game does not show it now
    float light = 1;               // the screen's own fade
};

// Once a frame of the game: whether the window draws ours; off, the DS's are in the picture.
void field_map_frame(bool on);
// What the game shows now; false: neither.
bool field_map_view(FieldMapView& out);

}  // namespace ntr
