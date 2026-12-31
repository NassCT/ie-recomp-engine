// The club's blog and IE2's records in the looks of themes.h, over the same views and with the same areas as blog_page.h and
// records_page.h.

int themed_blog_page(Config& config, SDL_Renderer* renderer, const BlogView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(L("Football blog"), "blog");
    if (!v.ready) return b.end(v.dark);
    const bool orange = b.orange;
    char text[64];
    if (v.fresh) {
        std::snprintf(text, sizeof text, v.fresh == 1 ? L("%d post not read") : L("%d posts not read"), v.fresh);
        b.say(800, orange ? 29 : 38, 24, orange ? kEmberSoft : IM_COL32_WHITE, text, 446, 1, orange ? Say::Plain : Say::Bold);
    }

    // The posts.
    constexpr float x = 44, y = 96, w = 480, step = 75;
    if (!v.count) b.say(x, y + 40, 24, orange ? IM_COL32_WHITE : b.look.soft, L("Nothing has been posted yet."), 1192, 0.5f);
    if (v.count) big_box(b, x, y, w, step * kBlogLines - 7);
    for (int i = 0; i < kBlogLines && v.scroll + i < v.count; i++) {
        const BlogLine& line = v.shown[i];
        const float ry = y + step * float(i), h = step - 7, rw = w - 16;
        const bool on = v.scroll + i == v.line, hover = !on && b.zone(x, ry, rw, h, kBlogLine + i);
        b.row(x, ry, rw, h, on, true, hover);
        big_face(b, renderer, line.who, x + 22, ry + 6, h - (orange ? 16 : 12));
        float room = rw - 100 - 18;
        if (line.fresh) {
            const float tag = b.wide(orange ? 24 : 17, L("New"), Say::Bold) + 16;
            b.box(x + rw - 18 - tag, ry + h / 2 - 14, tag, 26, kSun, 5), b.say(x + rw - 18 - tag, ry + h / 2 - 1, orange ? 24 : 17, kNight, L("New"), tag, 0.5f, Say::Bold);
            room -= tag + 10;
        }
        const float css = orange ? 24 : 21, high = orange ? 26 : 24;
        const int used = b.lines(x + 92, 0, css, high, 0, line.title, room, 2, 0, orange ? Say::Plain : Say::Bold);
        b.lines(x + 92, ry + h / 2 - (orange ? 2 : 0) - high * float(used - 1) / 2, css, high, b.row_ink(on, true), line.title, room, 2, 0, orange ? Say::Plain : Say::Bold);
    }
    big_scroll(b, x + w - 8, y, step * kBlogLines - 7, v.scroll, kBlogLines, v.count, true);

    // The chosen one, then what is said of it: the card is as high as its words.
    if (v.count) {
        constexpr float px = 556, pw = 680, inner = px + 28, wide = pw - 56, face = 130;
        const ImU32 ink = orange ? IM_COL32_WHITE : b.look.title, words = orange ? IM_COL32_WHITE : b.look.ink;
        float css = 24, high = 30;
        int said = 0, answer = 0;
        float body = 0, more = 0;
        for (;; css -= 2, high -= 2.5f) {  // smaller when they are long
            said = b.lines(0, 0, css, high, 0, v.text, wide - face - 24, 99);
            answer = v.comment.empty() ? 0 : b.lines(0, 0, css, high, 0, v.comment, wide - 106, 99);
            body = std::max(face, high * float(said)), more = answer ? 56 + std::max(76.0f, high * float(answer) + 20) : 0;
            if (84 + body + more + 24 <= 526 || css <= 14) break;
        }
        big_card(b, px, y, pw, 84 + body + more + 24);
        b.say(inner, y + 42, orange ? 36 : 32, ink, v.title, wide, 0, orange ? Say::Plain : Say::Bold);
        big_face(b, renderer, v.author, inner, y + 80, face);
        b.lines(inner + face + 24, y + 80 + high / 2 + std::max(0.0f, (face - high * float(said)) / 2), css, high, words, v.text, wide - face - 24, 99);
        if (answer) {
            const float cy = y + 84 + body + 28, box = more - 56;
            b.say(inner, cy, 24, orange ? b.look.title : b.look.accent, L("Comment"), wide, 0, Say::Bold);
            b.box(inner, cy + 20, wide, box, orange ? kEmberDeep : b.look.tile, 7);
            big_face(b, renderer, v.reader, inner + 10, cy + 20 + (box - 60) / 2, 60);
            b.lines(inner + 88, cy + 20 + box / 2 - high * float(answer - 1) / 2, css, high, words, v.comment, wide - 106, 99);
        }
    }
    b.action("b", L("Leave"), kBlogBack);
    if (v.fresh) b.action("a", L("Next one not read"), kBlogNext);
    return b.end(v.dark);
}

namespace {

// A ranking: each line's ground is as long as its count beside the first one's.
void themed_ranking(const Big& b, SDL_Renderer* renderer, const RecordsLine (&lines)[kRecordsRanked], const char* title, const char* one, const char* many, float x, float y, float w, float h, ImU32 bar) {
    const bool orange = b.orange;
    big_card(b, x, y, w, h);
    b.say(x + 18, y + 26, 24, orange ? b.look.title : b.look.accent, title, w - 36, 0, Say::Bold);
    if (!lines[0].count) b.say(x + 18, y + 70, 22, orange ? IM_COL32_WHITE : b.look.soft, L("Nobody."), w - 36);
    const float step = (h - 56) / kRecordsRanked;
    for (int i = 0; i < kRecordsRanked && lines[i].count; i++) {
        const RecordsLine& line = lines[i];
        const float ry = y + 46 + step * float(i), rh = step - 5, rw = w - 28, rx = x + 14, cy = ry + rh / 2;
        b.box(rx, ry, rw, rh, orange ? kEmberDeep : b.look.tile, 5);
        b.box(rx, ry, std::max(rw * float(line.count) / float(lines[0].count), 12.0f), rh, faded(bar, i ? 0.35f : 0.6f), 5);
        char text[48];
        std::snprintf(text, sizeof text, "%d", line.rank);
        const ImU32 ink = orange ? IM_COL32_WHITE : b.look.title;
        b.say(rx + 4, cy, orange ? 24 : 21, ink, text, 34, 0.5f, Say::Bold);
        big_face(b, renderer, line.who, rx + 42, ry + 2, rh - 4);
        std::snprintf(text, sizeof text, line.count == 1 ? one : many, line.count);
        const float css = orange ? 24 : 20, said = std::min(b.wide(css, text, Say::Bold), rw * 0.36f), at = rx + 42 + rh + 8;
        b.say(at, cy, orange ? 24 : 22, ink, line.who.name, rx + rw - 18 - said - at, 0, orange ? Say::Plain : Say::Bold);
        b.say(rx + rw - 10 - said, cy, css, ink, text, said + 1, 0, Say::Bold);
    }
}

}  // namespace

int themed_records_page(Config& config, SDL_Renderer* renderer, const RecordsView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(L("Records"), "star");
    if (!v.ready) return b.end(v.dark);
    const bool orange = b.orange;
    constexpr float x = 44, w = 348, top = 96, bottom = 622;
    const ImU32 ink = orange ? IM_COL32_WHITE : b.look.title, soft = orange ? kEmberSoft : b.look.ink;
    const float css = orange ? 24 : 20;
    char text[64];
    const auto part = [&](float y, float h, const char* title) {
        big_card(b, x, y, w, h);
        b.say(x + 18, y + 26, 24, orange ? b.look.title : b.look.accent, title, w - 36, 0, Say::Bold);
    };
    part(top, 104, L("Playing time"));
    std::snprintf(text, sizeof text, "%d h %02d", v.hours, v.minutes);
    b.say(x + 18, top + 68, 36, ink, text, w - 36, 0, orange ? Say::Plain : Say::Bold);

    const struct {
        const char* label;
        int value;
    } totals[] = {{L("Friendly matches played"), v.friendlies}, {L("Challenges played"), v.challenges}, {L("Players recruited in all"), v.recruited}, {L("Players in the club"), v.members}};
    part(top + 118, 218, L("Matches and team"));
    for (int i = 0; i < 4; i++) {
        const float cy = top + 118 + 66 + 40 * float(i);
        std::snprintf(text, sizeof text, "%d", totals[i].value);
        b.say(x + 18, cy, css, soft, totals[i].label, w - 100);
        b.say(x + w - 78, cy, 24, ink, text, 60, 1, Say::Bold);
    }

    const struct {
        const char* label;
        int value;
    } parts[] = {{L("Players index"), v.index}, {L("Shirts"), v.shirts}};
    part(top + 350, bottom - top - 350, L("Collections"));
    for (int i = 0; i < 2; i++) {
        const float cy = top + 350 + 62 + 56 * float(i);
        std::snprintf(text, sizeof text, "%d %%", parts[i].value);
        b.say(x + 18, cy, css, soft, parts[i].label, w - 130);
        b.say(x + w - 108, cy, 24, ink, text, 90, 1, Say::Bold);
        b.box(x + 18, cy + 18, w - 36, 9, orange ? kEmberDeep : b.look.track, 4);
        b.box(x + 18, cy + 18, (w - 36) * std::clamp(float(parts[i].value) / 100, 0.0f, 1.0f), 9, orange ? b.look.title : b.look.accent, 4);
    }

    constexpr float half = 408;
    themed_ranking(b, renderer, v.scorers, L("Best scorers"), L("%d goal"), L("%d goals"), 412, top, half, bottom - top, orange ? rgba(255, 140, 28) : b.look.accent);
    themed_ranking(b, renderer, v.players, L("Most used"), L("%d time"), L("%d times"), 412 + half + 8, top, half, bottom - top, orange ? rgba(222, 82, 0) : kSun);
    b.action("b", L("Leave"), kRecordsBack);
    return b.end(v.dark);
}
