// The map to travel by as one page of the window (native_page.h): IE1's town, IE2's Japan and its regions, with the
// places drawn by us over the cartridge's picture. As the title's page it is over the cartridge's scene, which keeps
// which places are open and what each one does. The game's side is native_travel.cpp, the drawing runtime/ui/travel_page.h.
#pragma once

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

constexpr int kTravelSide = 104;  // columns of the DS beside the map in its picture, each side: up to 3440 x 1440
constexpr int kTravelWidth = (256 + 2 * kTravelSide) * 4, kTravelHeight = 192 * 4;
constexpr int kTravelPlaces = 9, kTravelJapan = 10, kTravelCaravan = 11, kTravelEntries = 12;  // the numbers of the cartridge's list, from 1

enum TravelArea : int { kTravelEntry = 0x10, kTravelBack = kTravelEntry + kTravelEntries };  // + the number of the place

struct TravelView {
    bool ready = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;  // the look, as TeamView's
    bool town = false;  // IE1's
    int region = 0;     // 0: Japan, its places are the regions
    struct Place {
        bool open = false;
        float x = 0, y = 0;  // the middle of it, in parts of the picture
        float w = 0, h = 0;
    } places[kTravelEntries];
    int cursor = 0, here = 0;  // here: where the team is, 0: not on this map
    int stay = 0, back = 0;    // the place that changes nothing, where back goes: 0: none
    std::string objective;     // of the story, for the themes only
    uint32_t ground_id = 0;
    TeamPicture ground;  // kTravelWidth x kTravelHeight, RGBA: the map in the middle, what goes on beside it
};

bool native_travel_view(TravelView& out);
bool native_travel_open();

// The cartridge's own map on the screen, whatever draws the places: its picture, for what is beside it in a wide window
// (map_sides.h). Null when it is not open.
struct TravelGround {
    uint32_t id = 0;
    bool sea = false;                // the map of Japan
    int button = 192;                // the first line of the caravan's button, in the lower right corner; 192: none
    std::vector<uint16_t> pixels;    // 256 x 192, the DS's colours
};
const TravelGround* native_travel_ground();

}  // namespace ntr
