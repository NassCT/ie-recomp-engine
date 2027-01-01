// The new member (native_join.h) as one page, in the look of theme.h: who joins on the left, with what they have more or less
// than the member under the cursor, and the whole club on the right, the free place first. Included by ui.cpp only, after
// relations_page.h.

namespace {

// A place of the club: a member, or the free one.
void join_place(ImDrawList* dl, SDL_Renderer* renderer, const TeamPlayer& p, ImVec2 lo, ImVec2 hi, bool chosen, bool free, int area) {
    const float w = hi.x - lo.x, round = U(kTheme.round_player), strip = U(21);
    const bool hover = free && kit_zone(lo, hi, area);
    dl->AddRectFilled(ImVec2(lo.x, lo.y + U(3)), ImVec2(hi.x, hi.y + U(3)), kTheme.shadow, round);
    dl->AddRectFilled(lo, hi, chosen ? kTheme.on : kTheme.plate_top, round);
    const float foot = hi.y - strip;
    if (!p.uid) {
        const ImVec2 c((lo.x + hi.x) / 2, (lo.y + foot) / 2);
        const float r = std::min(w, foot - lo.y) * 0.22f;
        const ImU32 col = chosen ? kTheme.on_ink : kTheme.more;
        dl->AddLine(ImVec2(c.x - r, c.y), ImVec2(c.x + r, c.y), col, U(5));
        dl->AddLine(ImVec2(c.x, c.y - r), ImVec2(c.x, c.y + r), col, U(5));
        kit_text(dl, g_fonts.heavy, 15, lo.x + U(3), hi.y - strip / 2, chosen ? kTheme.on_ink : kTheme.title, L("Free place"), w - U(6), 0.5f);
    } else {
        dl->AddRectFilled(lo, ImVec2(hi.x, foot), kTheme.plate_bottom, round, ImDrawFlags_RoundCornersTop);  // under a face that is dimmed
        page_face(dl, renderer, p, lo, ImVec2(hi.x, foot), round, p.locked ? 0.45f : 1.0f, ImDrawFlags_RoundCornersTop);
        kit_text(dl, g_fonts.bold, 15, lo.x + U(3), hi.y - strip / 2, chosen ? kTheme.on_ink : p.locked ? kTheme.off_ink : kTheme.ink, p.name.c_str(), w - U(6), 0.5f);
        char level[16];
        std::snprintf(level, sizeof level, "%d", p.level);
        const float lw = text_size(g_fonts.heavy, 15, level).x + U(9), high = U(19);
        dl->AddRectFilled(ImVec2(hi.x - lw, lo.y), ImVec2(hi.x, lo.y + high), faded(kTheme.plate_bottom, 0.9f), round, ImDrawFlags_RoundCornersTopRight);
        kit_text(dl, g_fonts.heavy, 15, hi.x - lw, lo.y + high / 2, IM_COL32_WHITE, level, lw, 0.5f);
        const char* const where = kit_position(p.position, false);
        const float ww = std::min(text_size(g_fonts.label, 14, where).x + U(8), w * 0.6f);
        dl->AddRectFilled(ImVec2(lo.x, foot - U(18)), ImVec2(lo.x + ww, foot), faded(kTheme.plate_bottom, 0.9f), U(4), ImDrawFlags_RoundCornersTopRight);
        kit_text(dl, g_fonts.label, 14, lo.x + U(4), foot - U(9), kKitPosition[std::clamp(p.position, 0, 4)], where, ww - U(6));
        if (p.locked) icon(dl, "lock", ImVec2((lo.x + hi.x) / 2, (lo.y + foot) / 2), U(28), IM_COL32_WHITE, kTheme.plate_bottom, 0);
    }
    if (hover && !chosen) dl->AddRectFilled(lo, hi, kTheme.hover, round);
    if (chosen) outline(dl, lo, hi, 0, kTheme.on_edge, U(g_high_contrast ? 4 : 3), -1, round);
}

void join_sheet(ImDrawList* dl, SDL_Renderer* renderer, const TeamView& s, ImVec2 lo, ImVec2 hi, float fit) {
    theme_panel(dl, lo, hi);
    const TeamPlayer& p = s.chosen;
    const float pad = 18 * fit, x = lo.x + pad, w = hi.x - lo.x - 2 * pad, h = hi.y - lo.y, head = std::min(h * 0.36f, w * 0.44f);
    page_portrait(dl, renderer, p, ImVec2(lo.x + 1, lo.y + 1), ImVec2(lo.x + head, lo.y + head), 26 * fit, U(kTheme.round_panel));
    const float nx = lo.x + head + 14 * fit, nw = hi.x - pad - nx;
    char text[160];
    kit_text(dl, g_fonts.heavy, 28, nx, lo.y + head * 0.20f, kTheme.title, s.full_name.empty() ? p.name.c_str() : s.full_name.c_str(), nw);
    team_element_icon(dl, p.element, ImVec2(nx + U(11), lo.y + head * 0.44f), U(22), kTheme.element[std::clamp(p.element, 0, 4)], kTheme.panel_top);
    kit_text(dl, g_fonts.label, 18, nx + U(30), lo.y + head * 0.44f, kKitPosition[std::clamp(p.position, 0, 4)], kit_position(p.position, true), nw - U(30));
    std::snprintf(text, sizeof text, "%s %d", L("Lv."), p.level);
    kit_text(dl, g_fonts.heavy, 20, nx, lo.y + head * 0.65f, kTheme.title, text, nw);
    std::snprintf(text, sizeof text, "%s %d   %s %d", L("FP"), s.fp_max, L("TP"), s.tp_max);
    kit_text(dl, g_fonts.label, 17, nx, lo.y + head * 0.84f, kTheme.ink, text, nw);

    // The seven stats under their icons, with what they have more or less than the member chosen.
    float y = lo.y + head + 16 * fit;
    const float cell = w / 7, tall = 78 * fit;
    for (int i = 0; i < 7; i++) {
        const float cx = x + cell * float(i);
        const ImVec2 a(cx + 2, y), b(cx + cell - 2, y + tall);
        dl->AddRectFilled(a, b, kTheme.ground, U(kTheme.round_button));
        icon(dl, kTeamStatIcons[i], ImVec2(cx + cell / 2, y + tall * 0.20f), U(19), kTheme.accent, kTheme.ground, 0);
        std::snprintf(text, sizeof text, "%d", s.stats[i]);
        kit_text(dl, g_fonts.heavy, 20, a.x, y + tall * 0.53f, kTheme.title, text, b.x - a.x, 0.5f);
        if (!s.compared) continue;
        const int more = s.stats[i] - s.other[i];
        std::snprintf(text, sizeof text, more ? "%+d" : "=", more);
        kit_text(dl, g_fonts.heavy, 16, a.x, y + tall * 0.82f, !more ? kTheme.soft : more > 0 ? kTheme.more : kTheme.less, text, b.x - a.x, 0.5f);
    }
    y += tall + 16 * fit;
    std::string says;
    if (s.compared) std::snprintf(text, sizeof text, L("compared with %s"), s.carried_name.c_str()), says = text;
    for (int i = 0; i < 7; i++)
        if (kit_hovered(ImVec2(x + cell * float(i), y - tall - 16 * fit), ImVec2(x + cell * float(i + 1), y - 16 * fit))) says = kit_stat(i);
    kit_text(dl, g_fonts.text, 16, x, y, kTheme.soft, says.c_str(), w);
    y += 32 * fit;
    const float line = 31 * fit;
    for (const auto& technique : s.techniques) {
        team_technique(dl, technique, x, y, w, 18);
        y += line;
    }
    if (s.unknown) {
        std::snprintf(text, sizeof text, "%s: %d", L("To learn"), s.unknown);
        kit_text(dl, g_fonts.bold, 17, x + U(24), y, kTheme.off_ink, text, w - U(24));
        y += line;
    }
    if (s.profile.empty()) return;
    dl->PushClipRect(ImVec2(lo.x, y - 8 * fit), ImVec2(hi.x, hi.y - 8 * fit), true);
    text_at(dl, g_fonts.text, 17, ImVec2(x, y - 4 * fit), kTheme.ink, s.profile.c_str(), w);
    dl->PopClipRect();
}

}  // namespace

int themed_join_page(Config& config, SDL_Renderer* renderer, const JoinView& v, const PageMouse& mouse);  // themed_join.h

int join_page(Config& config, SDL_Renderer* renderer, const JoinView& v, const PageMouse& mouse) {
    if (v.theme != PageTheme::None) return themed_join_page(config, renderer, v, mouse);
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1;
    page_title(f, L("New member"));
    if (!v.ready) return f.end(v.dark);
    const bool free = v.question.empty();
    const float top = 88 * fit, bottom = f.H - 66 * fit, split = x0 + f.cw * 0.40f;
    if (v.known) join_sheet(dl, renderer, v.sheet, ImVec2(x0, top), ImVec2(split, bottom), fit);

    // The club.
    char text[160];
    const float left = split + 22 * fit, foot = 54 * fit, head = 34 * fit;
    std::snprintf(text, sizeof text, "%d/%d", v.members, v.most);
    const float cy = top + 10 * fit, count = kit_text(dl, g_fonts.heavy, 20, x1 - U(90), cy, v.room ? kTheme.title : kTheme.less, text, U(90), 1);
    kit_text(dl, g_fonts.heavy, 20, left, cy, kTheme.accent, v.room ? L("Your club") : L("The club is full: choose who leaves"), x1 - left - count - U(16));
    const float grid = top + head, slim = 12 * fit, gap = 9 * fit, cw = (x1 - slim - left + gap) / kJoinColumns, ch = (bottom - foot - grid + gap) / kJoinRows;
    const int all = int(v.places.size());
    for (int i = v.first_row * kJoinColumns; i < std::min(all, (v.first_row + kJoinRows) * kJoinColumns); i++) {
        const ImVec2 lo(left + cw * float(i % kJoinColumns), grid + ch * float(i / kJoinColumns - v.first_row));
        join_place(dl, renderer, v.places[size_t(i)], lo, ImVec2(lo.x + cw - gap, lo.y + ch - gap), i == v.place, free, kJoinPlace + i);
    }
    const int rows = (all + kJoinColumns - 1) / kJoinColumns;
    if (rows > kJoinRows) page_scroll(dl, x1 - 4 * fit, grid, bottom - foot - gap, v.first_row, kJoinRows, rows);

    // What the cursor is on, and what A does.
    const TeamPlayer nobody, &here = v.place < all ? v.places[size_t(v.place)] : nobody;
    const ImVec2 lo(left, bottom - foot + 4 * fit), hi(x1, bottom);
    dl->AddRectFilled(lo, hi, faded(kTheme.ground, 0.55f), U(kTheme.round_button));
    std::string says = here.uid ? here.name + "  -  " + (here.locked ? L("Cannot leave the club") : v.playing ? L("Plays in your team") : L("In the reserve"))
                                : std::string(L("There is room in the club: nobody has to leave."));
    kit_text(dl, g_fonts.bold, 18, lo.x + U(16), (lo.y + hi.y) / 2, here.locked ? kTheme.less : kTheme.ink, says.c_str(), hi.x - lo.x - U(32));

    if (free) {
        f.action("a", here.uid ? L("Replace") : L("Add to the club"), kJoinOk, !here.locked);
        if (v.can_refuse) f.action("b", L("Refuse"), kJoinBack, true);
        return f.end(v.dark);
    }
    f.action("b", L("Back"), kJoinBack, true);
    kit_question(dl, v.question, v.yes, {.yes = kJoinYes, .no = kJoinNo}, ImVec2((x0 + x1) / 2, (top + bottom) / 2), f.cw * 0.8f);
    return f.end(v.dark);
}
