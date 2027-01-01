// Which place the picture shows, for the hour and the weather. At a door the games name the next place some twenty
// frames before the picture of this one is black: the night would leave the street, or come into the room, in full view.
#pragma once

#include <array>

namespace ntr::sky {

using PlaceName = std::array<char, 8>;

class ShownPlace {
public:
    const PlaceName& name() const { return name_; }

    // screen: what the game has loaded, the towns or a match. light: what the fade leaves of the picture, 1 for all.
    void frame(int screen, const PlaceName& named, float light) {
        constexpr int kLongest = 60;  // frames: a place may change without a fade
        const bool rises = light > light_;
        light_ = light;
        if (named == name_) {
            waited_ = 0;
        } else if (screen != screen_ || name_[0] == 0 || light < 0.05f || rises || ++waited_ > kLongest) {
            name_ = named, waited_ = 0;
        }
        screen_ = screen;
    }

    // In the savestates: at a door, the place shown is not the one the game names.
    void state(auto& io) { io.value(name_), io.value(screen_), io.value(waited_), io.value(light_); }

private:
    PlaceName name_{};
    int screen_ = -1, waited_ = 0;
    float light_ = 1;
};

}  // namespace ntr::sky
