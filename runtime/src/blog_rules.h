// The rules of the blog's page (native_blog.cpp): where the cursor goes, what the buttons and the mouse do. No memory of
// the game here, so that they are tested alone (tools/tests/cpp/blog_rules_test.cpp).
#pragma once

#include <algorithm>
#include <cstdint>
#include <type_traits>
#include <vector>

#include <ntr/native_blog.h>

#include "list_rules.h"

namespace ntr::blog {

using enum ntr::team::Key;
using list::Result;

constexpr int kReadFrames = 10;  // of the menu's, 30 a second: the post stopped at is read: not those gone past

// The page, kept in the game's memory while it is open: plain numbers, no pointer.
struct Page {
    uint32_t mark = 0;
    list::Cursor at;
    int16_t frames = 0, leaving = 0;
    int16_t still = 0, unused = 0;  // frames on this post
};
static_assert(std::has_unique_object_representations_v<Page>);

inline void keep_in_range(Page& p, int count) { list::keep_in_range(p.at, count, kBlogLines); }

// The next post not read yet, from the start again after the last; -1: all are read.
inline int next_fresh(const std::vector<uint8_t>& fresh, int from) {
    const int n = int(fresh.size());
    for (int i = 1; i <= n; i++)
        if (const int at = (from + i) % n; fresh[size_t(at)]) return at;
    return -1;
}

inline bool is_read(const Page& p) { return p.still >= kReadFrames; }
inline void stay(Page& p) { p.still = int16_t(std::clamp(p.still + 1, 0, kReadFrames)); }  // once a frame
inline Result past(Page& p, Result r) {  // the arrows and the bar go through the posts
    if (r.sound) p.still = 0;
    return r;
}
inline Result chosen(Page& p, Result r) {  // asked for by itself: read at once
    p.still = kReadFrames;
    return r;
}

inline Result unread(Page& p, const std::vector<uint8_t>& fresh) {
    const int next = next_fresh(fresh, p.at.line);
    return next < 0 ? Result{list::kSoundNo} : chosen(p, list::to(p.at, next, int(fresh.size())));
}

inline Result press(Page& p, const std::vector<uint8_t>& fresh, uint16_t pressed, uint16_t repeated) {
    if (pressed & kB) return {list::kSoundBack, true};
    if (pressed & (kA | kY)) return unread(p, fresh);
    return past(p, list::arrows(p.at, pressed | repeated, int(fresh.size()), kBlogLines, true));
}

inline Result click(Page& p, const std::vector<uint8_t>& fresh, int area) {
    const int count = int(fresh.size());
    if (area >= kBlogLine && area < kBlogLine + kBlogLines) {
        const int line = p.at.scroll + area - kBlogLine;
        return line < count ? chosen(p, list::to(p.at, line, count)) : Result{};
    }
    switch (area) {
        case kBlogBack: return {list::kSoundBack, true};
        case kBlogNext: return unread(p, fresh);
        case kPagePrevious: case kPageNext: return past(p, list::to(p.at, p.at.line + (area == kPageNext ? 1 : -1), count));
        default: return {};
    }
}

}  // namespace ntr::blog
