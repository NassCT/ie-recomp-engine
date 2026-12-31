// Where the street lamps of the towns are, for the light they give at night (sky.h; a trial, NTR_WEATHER_VOLUME=1): their
// glass, in the lengths of the places' models. Read on the shapes that carry the pictures of lamps, in the models of all
// the outdoor places of IE1 and IE2; the other places have none.
#pragma once

#include <cstddef>
#include <span>
#include <string_view>

namespace ntr::sky {

struct Lamp {
    float x, y, z;
};
inline constexpr size_t kMostLamps = 10;  // of a place

inline std::span<const Lamp> lamps_of(std::string_view place, bool ie2) {
    static constexpr Lamp tower[] = {{-17, 1.73f, 9.5f}, {-2, 2.48f, 23}, {-2, 2.73f, 9.5f}, {14.5f, 3.58f, 3.02f}, {22.1f, 3.98f, -6.5f}};
    static constexpr Lamp street[] = {{-4.01f, 2.29f, 5.13f}, {4.09f, 2.16f, -0.4f}, {-8.03f, 2.16f, -23.65f}, {8.31f, 2.16f, -23.65f}};
    static constexpr Lamp street_ie2[] = {{-4.01f, 3.39f, 5.13f}, {4.09f, 3.25f, -0.4f}, {-8.03f, 3.25f, -23.65f}, {8.31f, 3.25f, -23.65f}};
    static constexpr Lamp hokkaido[] = {{-4.77f, 3.12f, -11.48f}, {4.77f, 3.12f, -11.48f}, {11.49f, 3.12f, -4.76f}, {11.49f, 3.12f, 4.76f},
                                        {4.76f, 3.12f, 11.5f}, {-4.76f, 3.12f, 11.5f}, {-11.49f, 3.12f, 4.77f}, {-11.5f, 3.12f, -4.75f},
                                        {2.21f, 1.79f, 24.56f}, {-2.21f, 1.79f, 24.56f}};
    static constexpr Lamp park[] = {{0.48f, 4.01f, 0.76f}, {-5.5f, 4.01f, 3.93f}, {-12.6f, 4.01f, 6.45f}, {3.17f, 4.01f, -6.56f},
                                    {8.05f, 4.01f, -6.65f}, {6.83f, 4.01f, 4.66f}, {-5.87f, 4.01f, 10.6f}};
    static constexpr Lamp quay[] = {{-3.28f, 4.09f, 3.93f}, {-21.92f, 4.09f, 3.93f}, {-46.82f, 4.09f, 3.93f}, {-67.15f, 4.09f, 3.93f}, {-7.28f, 3.1f, -54.8f}};
    if (place == "mr02b02") return tower;
    if (place == "mr02b07") return ie2 ? std::span<const Lamp>(street_ie2) : street;
    if (!ie2) return {};
    if (place == "mr10b01") return hokkaido;
    if (place == "mr13b03") return park;
    if (place == "mr18b02") return quay;
    return {};
}

}  // namespace ntr::sky
