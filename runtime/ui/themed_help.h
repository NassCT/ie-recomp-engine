// The game's help in the looks of themes.h, over the same view and with the same areas as help_page.h: the subjects on the left,
// the one chosen beside them.

namespace {

// What each element beats: the next one, clockwise.
void themed_wheel(const Big& b, float x, float y, float w, float h) {
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title, arrow = b.orange ? b.look.title : b.look.accent;
    b.say(x + 30, y + 40, 34, ink, L("The elements"), w - 60, 0, b.orange ? Say::Plain : Say::Bold);
    const int used = b.lines(x + 30, y + 82, 24, 30, b.orange ? kEmberSoft : b.look.ink, L("Every player and every technique has an element. Each one beats the next:"), w - 60, 3);
    constexpr int kOrder[4] = {3, 2, 1, 4};  // fire, wood, wind, earth
    constexpr float side = 100;
    const float top = y + 82 + 30 * float(used), mx = x + w / 2, my = (top + y + h) / 2, ax = 180, ay = std::min(130.0f, (y + h - top) / 2 - side / 2 - 14);
    const float at[4][2] = {{mx - ax, my - ay}, {mx + ax, my - ay}, {mx + ax, my + ay}, {mx - ax, my + ay}};
    for (int i = 0; i < 4; i++) {
        const float *from = at[i], *to = at[(i + 1) % 4];
        const bool left = i == 0 || i == 3;
        const ImU32 colour = kCard[kOrder[i]][1];
        if (b.orange) b.box(from[0] - side / 2 - 4, from[1] - side / 2 - 4, side + 8, side + 8, IM_COL32_WHITE);
        b.box(from[0] - side / 2, from[1] - side / 2, side, side, colour, b.orange ? 0 : 16);
        b.mark(kBigElements[kOrder[i]], from[0], from[1], 62, IM_COL32_WHITE, colour);
        b.say(left ? from[0] - side / 2 - 16 - 130 : from[0] + side / 2 + 16, from[1], b.orange ? 24 : 26, ink, team_element(kOrder[i]), 130, left ? 1.0f : 0.0f, Say::Bold);
        const float dx = to[0] > from[0] ? 1.0f : to[0] < from[0] ? -1.0f : 0.0f, dy = to[1] > from[1] ? 1.0f : to[1] < from[1] ? -1.0f : 0.0f, clear = side / 2 + 14;
        const float sx = from[0] + dx * clear, sy = from[1] + dy * clear, ex = to[0] - dx * clear, ey = to[1] - dy * clear;
        b.dl->AddLine(b.at(sx, sy), b.at(ex - dx * 14, ey - dy * 14), arrow, 7 * b.s);
        b.dl->AddTriangleFilled(b.at(ex, ey), b.at(ex - dx * 20 - dy * 16, ey - dy * 20 + dx * 16), b.at(ex - dx * 20 + dy * 16, ey - dy * 20 - dx * 16), arrow);
    }
}

}  // namespace

int themed_help_page(Config& config, SDL_Renderer* renderer, const HelpView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(L("Help"), "help");
    if (!v.ready) return b.end(v.dark);
    const bool orange = b.orange, more = v.pages > 1;
    help_picture_changed(v.picture_id);

    constexpr float x = 44, w = 340, top = 138, step = 40.5f;
    // The longer word takes the wider tab.
    const float one = b.wide(24, L("Controls"), Say::Bold), two = b.wide(24, L("System"), Say::Bold), tabs = w - 72;
    const float tab = std::clamp((tabs + one - two) / 2, tabs * 0.4f, tabs * 0.6f);
    b.key("l", x, 110, orange ? IM_COL32_WHITE : b.look.title), b.key("r", x + w - 26, 110, orange ? IM_COL32_WHITE : b.look.title);
    big_tab(b, x + 34, 90, tab, 38, L("Controls"), v.tab == 0, true, kHelpTab);
    big_tab(b, x + 38 + tab, 90, tabs - tab, 38, L("System"), v.tab == 1, true, kHelpTab + 1);
    big_box(b, x, top, w, step * kHelpSubjects - 4);
    for (int i = 0; i < v.count; i++) {
        const float ry = top + step * float(i), h = step - 4;
        const bool on = i == v.subject, hover = !on && b.zone(x, ry, w, h, kHelpSubject + i);
        b.row(x, ry, w, h, on, v.known[i], hover);
        b.say(x + 26, ry + h / 2 - (orange ? 2 : 0), orange ? 24 : 21, b.row_ink(on, v.known[i]), v.known[i] ? help_subject(v.ie1, v.tab, v.number[i]) : "?", w - 48, 0, orange ? Say::Plain : Say::Bold);
    }

    // The page keeps the shape of a DS screen, in the middle of its card.
    constexpr float px = 416, py = 94, pw = 820, ph = 530;
    big_card(b, px, py, pw, ph);
    if (v.count && !v.known[v.subject]) {
        b.say(px + 30, py + ph / 2, 24, orange ? IM_COL32_WHITE : b.look.soft, L("The story has not explained this yet."), pw - 60, 0.5f);
    } else {
        const float high = ph - (more ? 46 : 24);
        if (v.wheel) {
            themed_wheel(b, px, py, pw, high);
        } else {
            const float tall = high - 14, wide = tall * 4 / 3;
            const ImVec2 lo = b.at(px + (pw - wide) / 2, py + 14), hi = b.at(px + (pw + wide) / 2, py + 14 + tall);
            help_picture(config, renderer, v, lo, hi, b.corner(6) * b.s);
        }
        if (more) {
            b.zone(px, py, pw, high, kHelpNext);
            for (int i = 0; i < v.pages; i++)  // where we are in the subject: a dot a page
                b.dl->AddCircleFilled(b.at(px + pw / 2 + 24 * (float(i) - float(v.pages - 1) / 2), py + ph - 19), (i == v.page ? 8 : 5) * b.s, i == v.page ? orange ? b.look.title : b.look.accent : orange ? kEmberLine : b.look.line);
        }
    }
    b.action("b", L("Leave"), kHelpBack);
    if (more) b.action("a", L("Next page"), kHelpNext);
    return b.end(v.dark);
}
