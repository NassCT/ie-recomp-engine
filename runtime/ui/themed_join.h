// The new member in the looks of themes.h, over the same view and with the same areas as join_page.h: who joins on the left,
// compared with the member under the cursor, the whole club on the right, the free place first.

namespace {

void themed_join_place(const Big& b, SDL_Renderer* renderer, const TeamPlayer& p, float x, float y, float w, float h, bool chosen, bool free, int area) {
    constexpr float foot = 26;
    const bool hover = free && b.zone(x, y, w, h, area), orange = b.orange;
    const ImU32 ink = chosen && !orange ? b.look.on_ink : big_strong(b);
    if (orange) b.box(x, y, w, h, b.look.line), b.box(x + 2, y + 2, w - 4, h - foot - 2, p.uid ? kEmberFace : kEmberDeep), b.box(x + 2, y + h - foot, w - 4, foot - 2, chosen || hover ? b.look.chosen : b.look.row);
    else b.card(x, y, w, h, 7);
    if (!orange && (chosen || hover)) b.box(x, y, w, h, chosen ? b.look.chosen : b.look.card_lit, 7);
    const float cy = y + h - foot / 2 - (orange ? 1 : 0), css = orange ? 24 : 18;
    if (!p.uid) {
        const float cx = x + w / 2, my = y + (h - foot) / 2, r = 20;
        const ImU32 plus = chosen && !orange ? b.look.on_ink : b.look.more;
        b.box(cx - r, my - 3.5f, 2 * r, 7, plus), b.box(cx - 3.5f, my - r, 7, 2 * r, plus);
        b.say(x + 4, cy, css, ink, L("Free place"), w - 8, 0.5f, orange ? Say::Plain : Say::Bold);
    } else {
        const float high = h - foot - (orange ? 2 : 0), side = std::min(w - 8, high * 1.2f);
        if (!orange) card_ground(b, x, y, w, high, p.element, 7, ImDrawFlags_RoundCornersTop);
        b.picture(renderer, p, x + (w - side) / 2, y + 2, side, high - 2);
        if (p.locked) b.box(x, y, w, high, rgba(8, 14, 34, 0.6f), orange ? 0 : 7), b.mark("lock", x + w / 2, y + high / 2, 30, IM_COL32_WHITE, kNight);
        b.say(x + 4, cy, css, p.locked && !chosen && !orange ? b.look.soft : ink, p.name, w - 8, 0.5f, orange ? Say::Plain : Say::Bold);
        char level[16];
        std::snprintf(level, sizeof level, "%d", p.level);
        const float small = orange ? 24 : 17, lw = b.wide(small, level, Say::Bold) + 10;
        b.box(x + w - lw - 2, y + 2, lw, 21, rgba(8, 14, 34, 0.78f), 4), b.say(x + w - lw - 2, y + 12, small, IM_COL32_WHITE, level, lw, 0.5f, Say::Bold);
        const char* const where = kit_position(p.position, false);
        const float ww = b.wide(orange ? 16 : 15, where, orange ? Say::Small : Say::Bold) + 8;
        b.box(x + 2, y + high - 19, ww, 19, rgba(8, 14, 34, 0.78f), 4), b.say(x + 2, y + high - 10, orange ? 16 : 15, IM_COL32_WHITE, where, ww, 0.5f, orange ? Say::Small : Say::Bold);
    }
    if (chosen) b.frame(x - 3, y - 3, w + 6, h + 6, 4, b.look.chosen_edge, orange ? 0 : 9);
}

}  // namespace

int themed_join_page(Config& config, SDL_Renderer* renderer, const JoinView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(L("New member"), "shirt");
    if (!v.ready) return b.end(v.dark);
    const bool free = v.question.empty(), orange = b.orange;
    char text[160];
    std::snprintf(text, sizeof text, "%d/%d", v.members, v.most);
    big_aside(b, text);

    constexpr float x = 44, y = 94, h = 528, w = 480, left = x + w + 24, right = 1236;
    big_card(b, x, y, w, h);
    if (v.known) big_column(b, renderer, v.sheet, x, y, w, y + h - 10);

    // The club.
    const int all = int(v.places.size()), rows = (all + kJoinColumns - 1) / kJoinColumns;
    b.say(left, y + 12, 24, v.room ? big_heading(b) : orange ? IM_COL32_WHITE : b.look.less, v.room ? L("Your club") : L("The club is full: choose who leaves"), right - left, 0, Say::Bold);
    constexpr float top = y + 36, foot = 46, gap = 10;
    const float cw = (right - left - (rows > kJoinRows ? 16 : 0) + gap) / kJoinColumns, ch = (y + h - foot - top) / kJoinRows;
    for (int i = v.first_row * kJoinColumns; i < std::min(all, (v.first_row + kJoinRows) * kJoinColumns); i++)
        themed_join_place(b, renderer, v.places[size_t(i)], left + cw * float(i % kJoinColumns), top + ch * float(i / kJoinColumns - v.first_row), cw - gap, ch - gap, i == v.place, free, kJoinPlace + i);
    big_scroll(b, right - 8, top, y + h - foot - gap - top, v.first_row, kJoinRows, rows, false);

    // What the cursor is on.
    const TeamPlayer nobody, &here = v.place < all ? v.places[size_t(v.place)] : nobody;
    const std::string says = here.uid ? here.name + "  -  " + (here.locked ? L("Cannot leave the club") : v.playing ? L("Plays in your team") : L("In the reserve")) : std::string(L("There is room in the club: nobody has to leave."));
    big_band(b, left, y + h - foot + 4, right - left, foot - 4);
    b.say(left + 16, y + h - foot / 2 + 2, orange ? 24 : 21, here.locked ? b.look.less : big_ink(b), says, right - left - 32, 0, orange ? Say::Plain : Say::Bold);

    if (free) {
        if (v.can_refuse) b.action("b", L("Refuse"), kJoinBack);
        b.action("a", here.uid ? L("Replace") : L("Add to the club"), kJoinOk, !here.locked);
        return b.end(v.dark);
    }
    b.action("b", L("Back"), kJoinBack);
    b.question(v.question, v.yes, {.yes = kJoinYes, .no = kJoinNo});
    return b.end(v.dark);
}
