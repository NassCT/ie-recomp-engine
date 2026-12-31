// The rules of the blog's page (runtime/src/blog_rules.h), without the game.
#include <cstdio>

#include "blog_rules.h"

using namespace ntr;
using namespace ntr::blog;

namespace {

int g_failed = 0;
void check(bool ok, const char* what, int line) {
    if (ok) return;
    std::printf("line %d: %s\n", line, what);
    g_failed++;
}
#define CHECK(x) check((x), #x, __LINE__)

void cursor() {
    std::vector<uint8_t> fresh(20, 0);
    Page p;
    CHECK(press(p, fresh, kUp, 0).sound == 0);
    CHECK(press(p, fresh, kDown, 0).sound == list::kSoundMove && p.at.line == 1);
    press(p, fresh, kR, 0), keep_in_range(p, 20);
    CHECK(p.at.line == 1 + kBlogLines && p.at.scroll == 2);
    press(p, fresh, 0, kRight), press(p, fresh, 0, kRight), keep_in_range(p, 20);
    CHECK(p.at.line == 19 && p.at.scroll == 20 - kBlogLines);
    CHECK(click(p, fresh, kBlogLine).sound == list::kSoundMove && p.at.line == 20 - kBlogLines);
    click(p, fresh, kPagePrevious), keep_in_range(p, 20);
    CHECK(p.at.line == 19 - kBlogLines && p.at.scroll == p.at.line);
    CHECK(press(p, fresh, kB, 0).leave && click(p, fresh, kBlogBack).leave);
    p.at = {-3, 900};  // another savestate's
    keep_in_range(p, 3);
    CHECK(p.at.line == 0 && p.at.scroll == 0);
    CHECK(click(p, {0, 0, 0}, kBlogLine + 3).sound == 0 && p.at.line == 0);
}

void unread_ones() {
    std::vector<uint8_t> fresh{0, 1, 0, 1, 0};
    Page p;
    CHECK(next_fresh(fresh, -1) == 1);
    press(p, fresh, kA, 0);
    CHECK(p.at.line == 1);
    click(p, fresh, kBlogNext);
    CHECK(p.at.line == 3);
    press(p, fresh, kY, 0);
    CHECK(p.at.line == 1);  // from the start again
    fresh = {0, 0, 0};
    CHECK(press(p, fresh, kA, 0).sound == list::kSoundNo && p.at.line == 1);
}

void read_ones() {
    std::vector<uint8_t> fresh(20, 1);
    Page p;
    for (int i = 0; i < kReadFrames - 1; i++) stay(p);
    CHECK(!is_read(p));
    stay(p);
    CHECK(is_read(p));  // stopped at
    for (int i = 0; i < 60; i++) {  // the bar pulled down: nothing it goes past is read
        if (i % 4 == 0) click(p, fresh, kPageNext), keep_in_range(p, 20);
        else stay(p);
        CHECK(p.at.line == 19 || !is_read(p));
    }
    p = {};
    press(p, fresh, 0, kDown);
    CHECK(p.at.line == 1 && !is_read(p));
    click(p, fresh, kBlogLine + 3);
    CHECK(p.at.line == 3 && is_read(p));  // a line clicked is
    press(p, fresh, kA, 0);
    CHECK(p.at.line == 4 && is_read(p));
}

void none() {
    Page p;
    keep_in_range(p, 0);
    CHECK(press(p, {}, kDown, 0).sound == 0 && press(p, {}, kA, 0).sound == list::kSoundNo && p.at.line == 0);
    CHECK(press(p, {}, kB, 0).leave);
}

}  // namespace

int main() {
    cursor();
    unread_ones();
    read_ones();
    none();
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
