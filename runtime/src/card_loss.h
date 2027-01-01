// A graphics card that stops answering (a driver reset, VK_ERROR_DEVICE_LOST): how it is recognised, and what the next
// start of the game does about it. No driver gives the card back to a process that lost it: the game is kept as when
// the app goes to the background (savestate slot 0), the program starts again, and goes on from there (host.cpp).
//
// Header-only and SDL-independent, for the unit test. The 3DS engine has the same (video/gpu/card_loss.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace ntr::card_loss {

// SDL's words for it: "vkQueueSubmit VK_ERROR_DEVICE_LOST", or with Direct3D 12 "Failed to ...! Error Code: ...
// (0x887A0005)": removed, hung, reset, or an error inside the driver.
inline bool says_lost(std::string_view sdl_error) {
    for (const char* code : {"ERROR_DEVICE_LOST", "0x887A0005", "0x887A0006", "0x887A0007", "0x887A0020"})
        if (sdl_error.find(code) != std::string_view::npos) return true;
    return false;
}

// Left in a small file for the next start: "<losses close to one another, this one included> <1: the game was stopped,
// by the menu, the pause or photo mode> <when, in seconds since 1970>". A file: the launcher may start the game again.
struct CardLoss {
    int times = 0;  // 0: the program starts as any other
    bool stopped = false;
};
inline constexpr int64_t kFresh = 120;  // seconds: an older one is of a start that never came
inline std::string text_of(const CardLoss& loss, int64_t now) {
    return std::to_string(loss.times) + (loss.stopped ? " 1 " : " 0 ") + std::to_string(now) + "\n";
}
inline CardLoss read(const std::string& text, int64_t now) {
    int times = 0, stopped = 0;
    long long when = 0;
    if (std::sscanf(text.c_str(), "%d %d %lld", &times, &stopped, &when) != 3 || times < 1 || times > 99) return {};
    if (now < when || now - when > kFresh) return {};
    return {times, stopped == 1};
}

// Lost again sooner than this, the card is not to be counted on: the next start is drawn another way.
inline constexpr uint64_t kSteadyMs = 10 * 60 * 1000;
inline int in_a_row(int before, uint64_t ms_since_start) {
    return ms_since_start >= kSteadyMs || before < 0 ? 1 : before < 99 ? before + 1 : 99;
}
// 1: as in the settings, the driver has reset the card. 2: not through Vulkan nor Direct3D 12. Then: the processor only.
enum class Draw { AsSet, OlderApi, Processor };
inline Draw draw_after(int losses) { return losses < 2 ? Draw::AsSet : losses == 2 ? Draw::OlderApi : Draw::Processor; }

}  // namespace ntr::card_loss
