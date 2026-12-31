// The "Blog" page: the posts the story has given, who writes, what is read (native_blog.h). Its rules are blog_rules.h,
// what it shares with the other pages native_game.h.
//
// What the screen does was read in its overlays, 17 (the list) and 68 (the post) of IE1, 17 and 73 of IE2: four bytes a
// post, its number, what is known of it, and whom it is about. docs/features/NATIVE-SCREENS.md.
#include <ntr/native_blog.h>

#include <algorithm>
#include <iterator>
#include <optional>

#include "blog_rules.h"
#include "game_text.h"
#include "native_game.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kScene = 0x63;
constexpr uint32_t kMark = kept_mark(kScene, 2);  // the version goes up when blog::Page changes
constexpr uint32_t kPosts = per_game(0x020D4280u, 0x020D3B60u) + 0x648u, kMostPosts = 188;
constexpr uint32_t kDsPage = per_game(0x020CB540u, 0x020CAC80u) + (kIe1 ? 0xF4u : 0xFCu);  // where the DS screen opens: four posts a page
constexpr uint8_t kFresh = 1, kCommented = 2;

constexpr const char* kPostFile = "/data_iz/script/" NTR_LANGUAGE "/blogpost.dat";
constexpr const char* kCommentFile = "/data_iz/script/" NTR_LANGUAGE "/blogres.dat";
constexpr size_t kPostLine = 0x248, kPostText = 0x44, kPostComment = 0x246, kCommentLine = 0x108, kCommentText = per_game(4, 2);

// Numbers the French IE1 left as drafts ("Dummy"): its screen never shows them.
constexpr uint8_t kDrafts[] = {0x11, 0x12, 0x13, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x25, 0x26, 0x27, 0x2F, 0x30, 0x31, 0x39, 0x3A, 0x3B, 0x42,
                               0x43, 0x44, 0x45, 0x4E, 0x4F, 0x57, 0x58, 0x59, 0x5F, 0x60, 0x61, 0x62, 0x69, 0x6A, 0x6B, 0x6C, 0x6D};

struct Post {
    uint32_t at = 0;  // in the game's memory
    int number = 0, about = 0;
    uint8_t is = 0;
};
std::vector<Post> posts() {
    std::vector<Post> out;
    for (uint32_t i = 0; i < kMostPosts; i++) {
        const uint32_t at = kPosts + 4 * i;
        const int number = rd8(at);
        if (!number || !cartridge_line(kPostFile, kPostLine, size_t(number - 1))) continue;
        if (kIe1 && std::find(std::begin(kDrafts), std::end(kDrafts), number) != std::end(kDrafts)) continue;
        out.push_back({at, number, rd16(at + 2), rd8(at + 1)});
    }
    return out;
}
std::vector<uint8_t> fresh(const std::vector<Post>& all) {
    std::vector<uint8_t> out;
    for (const Post& p : all) out.push_back(p.is & kFresh);
    return out;
}

// Whom a post is about, for its "%s": an item for those that say it was given over the air, a player for the others.
void about(const Post& post, std::string (&name)[2]) {
    const bool item = kIe1 ? post.number == 6 || post.number == 8 : post.number == 10 || post.number == 12;
    if (item) {
        for (uint32_t i = 1; post.about && i < 0x400; i++) {
            const uint32_t at = state().item_name_at(i);
            if (!at || rd8(at + 0x29u) != post.about) continue;
            name[0] = name[1] = item_name(i);
            return;
        }
    } else if (const int unit = unit_of(post.about)) {
        name[0] = cartridge_unit(unit)->text(0, 32), name[1] = cartridge_unit(unit)->text(0x20, 16);  // the second time, the nickname
    }
}

std::string words(const Post& post, const Line& line) {
    std::string text = line.text(kPostText, kPostComment - kPostText), name[2];
    about(post, name);
    size_t from = 0;
    for (int i = 0; (from = text.find("%s", from)) != std::string::npos; i ^= 1) {
        text.replace(from, 2, name[i]);
        from += name[i].size();
    }
    for (size_t two; (two = text.find("  ")) != std::string::npos;) text.erase(two, 1);  // a line that ended with a space
    return text;
}

bool wanted() { return true; }
void forget() {}

void frame(const Game& game, const PageInput& in) {
    blog::Page p = load_kept<blog::Page>();
    const std::vector<Post> all = posts();
    const std::vector<uint8_t> unread = fresh(all);
    if (p.mark != kMark) {
        p = {};
        p.mark = kMark;
        const int first = blog::next_fresh(unread, -1);
        p.at.line = int16_t(first >= 0 ? first : int(all.size()) - 1);  // the first one to read, else the latest
    }
    blog::keep_in_range(p, int(all.size()));
    p.frames = int16_t(std::clamp(p.frames + 1, 0, 100));
    if (p.leaving) {
        if (p.leaving < 0 || p.leaving > kFadeFrames) p.leaving = kFadeFrames;
        if (--p.leaving == 0) {
            wr16(kDsPage, uint16_t(p.at.line / 4));
            p.mark = 0;
            store_kept(p);
            leave_page(game, kScene, 0);
            return;
        }
    } else if (p.frames >= kFadeFrames) {
        const list::Result r = in.area >= 0 ? blog::click(p, unread, in.area) : blog::press(p, unread, in.pressed, in.repeated);
        sound(game, uint32_t(r.sound));
        if (r.leave) {
            p.leaving = kFadeFrames;
            fade_out(game);
        }
        blog::keep_in_range(p, int(all.size()));
        blog::stay(p);
        if (!all.empty() && blog::is_read(p)) {
            const Post& post = all[size_t(p.at.line)];
            if (post.is & kFresh) wr8(post.at + 1, uint8_t(post.is & ~kFresh));
        }
    }
    store_kept(p);
}

void off(const Game&) {}  // nothing waits

}  // namespace

const Page native::kBlogPage = {kScene, wanted, frame, forget, off};

bool native_blog_view(BlogView& v) {
    if (!page_shown(kScene)) return false;
    v = {};
    v.dark = 1;
    v.theme = theme_on();
    blog::Page p = load_kept<blog::Page>();
    if (p.mark != kMark) return true;
    const std::vector<Post> all = posts();
    blog::keep_in_range(p, int(all.size()));
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.count = int(all.size()), v.line = p.at.line, v.scroll = p.at.scroll;
    v.fresh = int(std::count_if(all.begin(), all.end(), [](const Post& post) { return post.is & kFresh; }));

    const uint32_t shirt = state().shirt(0).line;
    auto player = [&](int uid, TeamPlayer& out) {
        if (const int unit = unit_of(uid)) unit_player(*cartridge_unit(unit), shirt, out);
    };
    auto author = [&](const Line& line, TeamPlayer& out) {  // the three managers
        static constexpr int kWriters[] = {0, 15, 13, 14};  // Silvia, Nelly, Celia
        player(kWriters[std::clamp(line.u8(0), 0, 3)], out);
    };
    for (int i = 0; i < kBlogLines && v.scroll + i < v.count; i++) {
        const Post& post = all[size_t(v.scroll + i)];
        const Line line = *cartridge_line(kPostFile, kPostLine, size_t(post.number - 1));
        v.shown[i].title = line.text(2, kPostText - 2);
        v.shown[i].fresh = post.is & kFresh;
        author(line, v.shown[i].who);
    }
    if (all.empty()) return true;
    const Post& post = all[size_t(v.line)];
    const Line line = *cartridge_line(kPostFile, kPostLine, size_t(post.number - 1));
    v.title = line.text(2, kPostText - 2);
    v.text = words(post, line);
    author(line, v.author);
    if (const int number = line.u8(kPostComment); post.is & kCommented && number) {
        if (const std::optional<Line> said = cartridge_line(kCommentFile, kCommentLine, size_t(number - 1))) {
            v.comment = said->text(kCommentText, kCommentLine - kCommentText);
            player(kIe1 ? said->u8(0) : said->u16(0), v.reader);
        }
    }
    return true;
}

#else

bool native_blog_view(BlogView&) { return false; }

#endif

}  // namespace ntr
