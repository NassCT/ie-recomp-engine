// The "Players" screen of the team as one page (native_team.h), drawn over the whole window in Solo's blue.
// Included by ui.cpp only, after native_kit.h, whose parts it uses. On the left the page of 16 players in the game's own
// order (two columns of eight, so the arrows move as they do on a DS), on the right everything about the chosen one.
// The host gives the mouse and gets back the touch area of the game that was clicked.

namespace {

void team_row(ImDrawList* dl, SDL_Renderer* renderer, const TeamView& v, int i, ImVec2 lo, ImVec2 hi, bool asking) {
    const TeamPlayer& p = v.cells[i];
    const float h = hi.y - lo.y, cy = (lo.y + hi.y) / 2, lean = 0.16f;
    const bool chosen = v.cell == i, carried = v.carried_page == v.page && v.carried_cell == i;
    const bool free = v.mode == TeamMode::List || v.mode == TeamMode::Carry;
    const bool hover = free && kit_zone(lo, hi, kTeamCell + i);
    const ImVec2 in_lo(lo.x, lo.y + U(2)), in_hi(hi.x, hi.y - U(2));
    kit_ground(dl, in_lo, in_hi, lean, !chosen ? 0 : asking ? 0.3f : 1, hover);
    if (!chosen && !hover && p.uid && p.walking) fill(dl, in_lo, in_hi, lean, rgba(120, 190, 255, 0.10f), rgba(120, 190, 255, 0.04f), -1, U(3));
    if (carried) outline(dl, in_lo, in_hi, lean, kOrange, U(2.5f), -1, U(3));
    if (chosen && !asking) outline(dl, in_lo, in_hi, lean, carried ? kOrange : kYellow, U(g_high_contrast ? 3 : 2), -1, U(3));
    if (!chosen && !carried) dl->AddLine(ImVec2(lo.x + U(4), hi.y), ImVec2(hi.x - U(4), hi.y), kLine, 1);
    if (!p.uid) return;
    const float fade = asking ? 0.22f : carried && !chosen ? 0.55f : 1.0f;
    float x = lo.x + U(10);
    const float face = h - U(4);
    if (SDL_Texture* t = kit_picture(renderer, p))
        dl->AddImage(as_texture_ref(t), ImVec2(x, hi.y - U(2) - face), ImVec2(x + face, hi.y - U(2)), ImVec2(0, 0), ImVec2(1, 1),
                     faded(IM_COL32_WHITE, fade));
    x += face + U(8);
    // Position, name, level on one line; in a narrow column the name has the first line to itself.
    const bool two = hi.x - lo.x < U(272);
    const float line = two ? h * 0.2f : 0, right = hi.x - U(12), tag = U(42);
    const float under = cy + line, over = cy - line;
    kit_tag(dl, x, under, tag, 12.5f, faded(kKitPosition[std::clamp(p.position, 0, 4)], fade), kit_position(p.position, false));
    char level[16];
    std::snprintf(level, sizeof level, "%d", p.level);
    const float level_w = U(32), label_w = U(30);
    kit_text(dl, g_fonts.heavy, 20, right - level_w, under, faded(IM_COL32_WHITE, fade), level, level_w, 1);
    kit_text(dl, g_fonts.text, 13, right - level_w - label_w, under + U(1), faded(chosen ? kSkInk : kMute, fade), L("Lv."), label_w - U(4), 1);
    const float mark = p.captain || p.key ? U(24) : U(4);
    const float name_x = two ? x + U(2) : x + tag + U(10);
    const float room = (two ? right : right - level_w - label_w) - name_x - mark;
    const float w = std::min(room, kit_text(dl, g_fonts.label, 18, name_x, over, faded(IM_COL32_WHITE, fade), p.name.c_str(), room));
    if (p.captain) {  // an armband's C
        const ImVec2 c(name_x + w + U(14), over);
        dl->AddCircleFilled(c, U(8), faded(kYellow, fade));
        kit_text(dl, g_fonts.heavy, 10, c.x - U(8), over, faded(kKitDark, fade), "C", U(15), 0.5f);
    } else if (p.key) {
        icon(dl, "lock", ImVec2(name_x + w + U(12), over), U(12), faded(chosen ? kSkInk : kIconBlue, 0.7f * fade), kKitDark, 0);
    }
}

// Everything about the chosen player, in the box lo..hi.
void team_sheet(ImDrawList* dl, SDL_Renderer* renderer, const TeamView& v, ImVec2 lo, ImVec2 hi) {
    const TeamPlayer& p = v.cells[v.cell];
    if (!p.uid) return;
    const float w = hi.x - lo.x, h = hi.y - lo.y;
    const float face = std::min(h * 0.34f, w * 0.40f);
    if (SDL_Texture* t = kit_picture(renderer, p)) dl->AddImage(as_texture_ref(t), lo, ImVec2(lo.x + face, lo.y + face));
    dl->AddRectFilledMultiColor(ImVec2(lo.x, lo.y + face), ImVec2(hi.x, lo.y + face + U(1.5f)), kCyan, faded(kCyan, 0), faded(kCyan, 0), kCyan);

    const float x = lo.x + face + U(18), room = hi.x - x;
    float y = lo.y + face * 0.17f;
    kit_text(dl, g_fonts.heavy, 32, x, y, IM_COL32_WHITE, v.full_name.empty() ? p.name.c_str() : v.full_name.c_str(), room);
    y = lo.y + face * 0.42f;
    float at = x;
    const char* position = kit_position(p.position, true);
    const float tag = std::min(room * 0.42f, text_size(g_fonts.label, 14, position).x + U(16));
    kit_tag(dl, at, y, tag, 14, kKitPosition[std::clamp(p.position, 0, 4)], position);
    at += tag + U(12);
    const char* const elements[5] = {"", L("Wind"), L("Wood"), L("Fire"), L("Earth")};
    constexpr ImU32 element_col[5] = {rgba(0, 0, 0, 0), rgba(143, 211, 255), rgba(126, 220, 126), rgba(255, 130, 80), rgba(232, 178, 92)};
    const int element = v.element >= 1 && v.element <= 4 ? v.element : 0;
    at += kit_text(dl, g_fonts.label, 15.5f, at, y, element_col[element], elements[element], room * 0.24f) + U(12);
    char level[48], number[24];
    std::snprintf(level, sizeof level, "%d", p.level);
    at += kit_text(dl, g_fonts.text, 15, at, y, kMute, L("Lv."), U(40)) + U(4);
    at += kit_text(dl, g_fonts.heavy, 21, at, y, IM_COL32_WHITE, level, U(44)) + U(12);
    if (v.number > 0) {
        std::snprintf(number, sizeof number, L("No. %d"), v.number);
        kit_text(dl, g_fonts.text, 15, at, y, kMute, number, std::max(U(10), hi.x - at));
    }
    const float gauge = (room - U(18)) / 2;
    kit_gauge(dl, x, lo.y + face * 0.62f, gauge, L("FP"), v.fp, v.fp_max, kYellow);
    kit_gauge(dl, x + gauge + U(18), lo.y + face * 0.62f, gauge, L("TP"), v.tp, v.tp_max, rgba(110, 224, 130));

    // Stats beside techniques, then what the player wears and the profile.
    const float foot = h * 0.215f, top = lo.y + face + U(14), step = (hi.y - foot - top) / 7;
    const bool wide = w * 0.40f - U(150) > U(50);  // no room for the bars: it goes to the techniques' names
    const float left = wide ? w * 0.40f : std::min(w * 0.40f, U(136)), tx = lo.x + left + U(wide ? 26 : 20);
    for (int i = 0; i < 7; i++) {
        const float cy = top + step * (float(i) + 0.5f);
        char value[16];
        std::snprintf(value, sizeof value, "%d", v.stats[i]);
        const float name_w = wide ? U(100) : left - U(44);
        kit_text(dl, g_fonts.text, 17, lo.x, cy, kSkInk, kit_stat(i), name_w);
        kit_text(dl, g_fonts.heavy, 18, lo.x + name_w, cy, IM_COL32_WHITE, value, U(40), 1);
        if (!wide) continue;
        const ImVec2 b(lo.x + U(152), cy - U(3));
        fill(dl, b, ImVec2(lo.x + left, cy + U(3)), kSkew, rgba(255, 255, 255, 0.10f), rgba(255, 255, 255, 0.10f));
        fill(dl, b, ImVec2(b.x + (lo.x + left - b.x) * std::clamp(float(v.stats[i]) / 99.0f, 0.02f, 1.0f), cy + U(3)), kSkew, kBlue, kCyan);
    }
    const char* const kinds[6] = {"", L("DRIBBLE"), L("BLOCK"), L("SHOT"), L("CATCH"), L("SKILL")};
    float kind_w = 0;
    for (const char* k : kinds) kind_w = std::max(kind_w, text_size(g_fonts.label, 11.5f, k).x + U(14));
    kind_w = std::min(kind_w, U(76));
    const int lines = int(v.techniques.size()) + v.unknown;
    const float line = std::min(step * 7 / 6, U(42));
    for (int i = 0; i < std::min(lines, 6); i++) {
        const float cy = top + line * (float(i) + 0.5f), name_x = tx + kind_w + U(12);
        if (i >= int(v.techniques.size())) {  // still to learn
            kit_tag(dl, tx, cy, kind_w, 11.5f, rgba(90, 108, 150), "?");
            kit_text(dl, g_fonts.bold, 17, name_x, cy, faded(kMute, 0.6f), L("To learn"), hi.x - name_x);
            continue;
        }
        const TeamTechnique& t = v.techniques[size_t(i)];
        kit_tag(dl, tx, cy, kind_w, 11.5f, kKitKind[std::clamp(t.kind, 0, 5)], kinds[std::clamp(t.kind, 0, 5)]);
        float right = hi.x;
        if (t.kind != 5 && t.cost > 0) {
            char cost[32];
            std::snprintf(cost, sizeof cost, "%s %d", L("TP"), t.cost);
            const float cost_w = text_size(g_fonts.text, 14, cost).x;
            kit_text(dl, g_fonts.text, 14, right - cost_w, cy, kMute, cost, cost_w);
            right -= cost_w + U(8);
        }
        if (t.level > 0) {
            char grown[32];
            std::snprintf(grown, sizeof grown, "%s%d", L("Lv."), t.level);
            const float gw = text_size(g_fonts.label, 13, grown).x;
            kit_text(dl, g_fonts.label, 13, right - gw, cy, kYellow, grown, gw);
            right -= gw + U(8);
        }
        const float used = kit_text(dl, g_fonts.bold, 18, name_x, cy, IM_COL32_WHITE, t.name.c_str(), right - name_x - (t.blocks ? U(16) : 0));
        if (t.blocks) kit_text(dl, g_fonts.heavy, 12, name_x + used + U(4), cy - U(6), kKitKind[2], "B", U(14));
    }
    const float bottom = hi.y - foot + U(8);
    dl->AddLine(ImVec2(lo.x, bottom), ImVec2(hi.x, bottom), kLine, 1);
    std::string worn = v.boots;
    for (const std::string& a : v.accessories)
        if (!a.empty()) worn += (worn.empty() ? "" : "  ·  ") + a;
    char xp[64];
    std::snprintf(xp, sizeof xp, "%s %u", L("Experience"), unsigned(v.experience));
    const float xp_w = text_size(g_fonts.text, 15, xp).x, wy = bottom + U(18);
    kit_text(dl, g_fonts.bold, 15.5f, lo.x, wy, kSkInk, worn.c_str(), w - xp_w - U(20));
    kit_text(dl, g_fonts.text, 15, hi.x - xp_w, wy, kMute, xp, xp_w);
    dl->PushClipRect(ImVec2(lo.x, wy + U(12)), hi, true);
    text_at(dl, g_fonts.text, 15.5f, ImVec2(lo.x, wy + U(14)), kInk, v.profile.c_str(), w);
    dl->PopClipRect();
}

}  // namespace

int team_page(Config& config, SDL_Renderer* renderer, const TeamView& v, const PageMouse& mouse) {
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, cw = f.cw, x0 = f.x0, x1 = f.x1;
    if (v.ready) {
        // The title and the pages: the team, then the reserve.
        const float ty = 38 * fit;
        const char* title = L("Players");
        float x = x0 + kit_text(dl, g_fonts.heavy, 31, x0, ty, IM_COL32_WHITE, title, cw * 0.3f) + U(26);
        const bool pages_free = v.mode == TeamMode::List || v.mode == TeamMode::Carry;
        auto tab = [&](const char* label, int page) { x = f.tab(x, ty, label, 16, v.page == page, pages_free, kTeamPage + page); };
        const float before = f.key("l", x, ty);
        x += before + (before > 0 ? U(8) : 0);
        tab(L("Team"), 0);
        x += U(6);
        x += kit_text(dl, g_fonts.text, 16, x, ty, kMute, L("Reserve"), U(130)) + U(4);
        for (int page = 1; page < v.pages; page++) {
            const char number[2] = {char('0' + page), 0};
            tab(number, page);
        }
        x += U(6);
        f.key("r", x, ty);

        const float top = 72 * fit, bottom = f.H - 62 * fit, list_w = cw * 0.50f, gap = 10 * fit;
        const float col = (list_w - gap) / 2, row = (bottom - top) / 8;
        // A menu or a question is open: the list steps back and only the menu takes the mouse.
        const bool asking = v.mode != TeamMode::List && v.mode != TeamMode::Carry && v.mode != TeamMode::Swapping;
        for (int i = 0; i < 16; i++) {
            const float rx = x0 + float(i / 8) * (col + gap), ry = top + row * float(i % 8);
            team_row(dl, renderer, v, i, ImVec2(rx, ry), ImVec2(rx + col, ry + row), asking);
        }
        team_sheet(dl, renderer, v, ImVec2(x0 + list_w + 30 * fit, top), ImVec2(x1, bottom));

        const ImVec2 middle(x0 + list_w / 2, (top + bottom) / 2);
        const int cell = kTeamCell + v.cell;
        switch (v.mode) {
            case TeamMode::List:
                f.action("b", v.sorted ? L("Usual order") : L("Leave"), kTeamBack, true);
                f.action("y", L("Options"), kTeamOptions, v.cells[v.cell].uid != 0);
                f.action("a", L("Swap"), cell, v.can_move);
                break;
            case TeamMode::Carry: {
                f.action("b", L("Cancel"), kTeamBack, true);
                f.action("a", L("Put here"), cell, true);
                break;
            }
            case TeamMode::Confirm:
            case TeamMode::CannotMove:
            case TeamMode::TooFew:
            case TeamMode::Swapping: break;
            default: f.action("b", L("Back"), kTeamBack, true); break;
        }
        const char* const options[] = {L("Sort"), L("Exclude"), L("Equipment"), L("Techniques"), L("Items")};
        const bool can[] = {true, v.can_exclude, true, true, true};
        const char* const sorts[] = {L("Name"), L("Nickname"), L("Level"), L("Stats")};
        const char* stats[7];
        for (int i = 0; i < 7; i++) stats[i] = kit_stat(i);
        const std::string& name = v.cells[v.cell].name;
        char text[256];
        switch (v.mode) {
            case TeamMode::Options:
                kit_menu(dl, name.c_str(), options, 5, v.option, kTeamOption, can, middle);
                break;
            case TeamMode::Sort: kit_menu(dl, L("Sort"), sorts, 4, v.sort, kTeamSort, nullptr, middle); break;
            case TeamMode::SortStat: kit_menu(dl, L("Stats"), stats, 7, v.stat, kTeamStat, nullptr, middle); break;
            case TeamMode::Confirm:
                std::snprintf(text, sizeof text, L("Do you really want to exclude %s from the team?"), name.c_str());
                kit_question(dl, text, v.yes, {.yes = kTeamYes, .no = kTeamNo}, middle, list_w);
                break;
            case TeamMode::CannotMove:
                std::snprintf(text, sizeof text, L("%s cannot be moved for now."), name.c_str());
                kit_question(dl, text, false, {.ok = kTeamOk}, middle, list_w);
                break;
            case TeamMode::TooFew: kit_question(dl, L("The team needs at least 11 players."), false, {.ok = kTeamOk}, middle, list_w); break;
            default: break;
        }
    }
    return f.end(v.dark);
}
