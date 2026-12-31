// The club's blog ("Infos" of the field's menu) as one page of the window (native_page.h): the posts on the left, the one
// under the cursor and its comment on the right. The rules are blog_rules.h, the game's side native_blog.cpp, the drawing
// runtime/ui/blog_page.h.
#pragma once

#include <string>

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

constexpr int kBlogLines = 7;  // shown at once

enum BlogArea : int {
    kBlogBack = 1, kBlogNext,
    kBlogLine = 0x100,  // + the place in the list shown
};

struct BlogLine {
    std::string title;
    bool fresh = false;  // the game's "new"
    TeamPlayer who;      // who writes: their face and element
};

struct BlogView {
    bool ready = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;  // the look, as TeamView's
    int count = 0, fresh = 0, line = 0, scroll = 0;
    BlogLine shown[kBlogLines];
    std::string title, text, comment;  // of the post under the cursor; no comment: empty
    TeamPlayer author, reader;
};

bool native_blog_view(BlogView& out);

}  // namespace ntr
