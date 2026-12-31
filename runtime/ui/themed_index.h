// The players index and IE2's index of techniques in the looks of themes.h, over the same views and with the same areas as
// index_page.h and binder_page.h. Included by ui.cpp only, after themed_techniques.h.

namespace {

// How many are known, at the right of the title's bar; where it starts.
constexpr float kIndexCountX = 976, kIndexCountW = 260;
void themed_known(const Big& b, const char* text, int known, int all) {
    const float cy = b.orange ? 20 : 28;
    b.say(kIndexCountX, cy, b.orange ? 24 : 22, IM_COL32_WHITE, text, kIndexCountW, 1, b.orange ? Say::Plain : Say::Bold);
    b.box(kIndexCountX, cy + 17, kIndexCountW, 8, b.orange ? kEmberDeep : rgba(0, 0, 0, 0.4f), 4);
    b.box(kIndexCountX, cy + 17, kIndexCountW * std::clamp(float(known) / float(std::max(all, 1)), 0.0f, 1.0f), 8, b.orange ? b.look.title : rgba(255, 211, 77), 4);
}

void themed_index_search(const Big& b, const IndexView& v, float x, float y, float w, float h) {
    const bool typing = v.mode == IndexMode::Typing, some = !v.search.empty();
    const float cy = y + h / 2;
    const bool clear = some && b.zone(x + w - h, y, h, h, kTeamSearchClear), hover = !clear && !typing && b.zone(x, y, w, h, kTeamSearch);
    b.box(x, y, w, h, b.orange ? hover ? b.look.row : kEmberDeep : hover ? b.look.card_lit : b.look.border, b.orange ? 0 : 6);
    b.frame(x, y, w, h, 2, typing ? rgba(255, 180, 0) : b.orange ? b.look.line : b.look.accent, b.orange ? 0 : 6);
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.ink, soft = b.orange ? kEmberSoft : b.look.soft;
    b.mark("search", x + 18, cy, 20, soft, b.orange ? kEmberDeep : b.look.border);
    const float used = some ? b.say(x + 36, cy, b.orange ? 24 : 21, ink, v.search, w - 40 - h) : typing ? 0 : b.say(x + 36, cy, b.orange ? 24 : 20, soft, L("Search a name"), w - 44);
    if (typing && std::fmod(ImGui::GetTime(), 1.0) < 0.6) b.box(x + 38 + used, cy - 10, 3, 20, ink);
    if (some) b.say(x + w - h, cy, 24, clear ? b.orange ? b.look.title : b.look.accent : soft, "x", h, 0.5f, Say::Bold);
}

// Who was not looked at yet.
void themed_index_new(const Big& b, float cx, float cy, float r) {
    b.dl->AddCircleFilled(b.at(cx, cy), (r + 2) * b.s, b.orange ? rgba(24, 24, 24) : IM_COL32_WHITE);
    b.dl->AddCircleFilled(b.at(cx, cy), r * b.s, rgba(255, 180, 0));
}

// The letters, or the names of the teams and of the places.
void themed_index_groups(const Big& b, const IndexView& v, float x, float y, float w, float h) {
    const bool names = v.tab != kIndexClub;
    const int all = int(v.groups.size()), shown = std::min(all, names ? kIndexGroupsShown : all);
    if (!shown) return;
    const bool more = all > shown;
    const float step = std::min(h / float(shown), 60.0f), wide = more ? w - 14 : w;
    big_box(b, x, y, w, step * float(shown) - 4);
    for (int i = 0; i < shown && v.group_scroll + i < all; i++) {
        const int number = v.group_scroll + i;
        const IndexGroup& group = v.groups[size_t(number)];
        const float at = y + step * float(i), high = step - 4, cy = at + high / 2 - (b.orange ? 2 : 0);
        const bool on = number == v.group, here = on && v.mode == IndexMode::Groups, hover = group.on && !here && b.zone(x, at, wide, high, kIndexGroup + number);
        if (names) b.row(x, at, wide, high, here, group.on, hover);
        else big_place(b, x, at, wide, high, here, true, hover);
        if (on && !here) b.frame(x, at, wide, high, 3, b.orange ? IM_COL32_WHITE : b.look.accent, 4);
        const bool dot = group.on && group.fresh;
        const float left = names ? x + 20 : x, room = names ? wide - 34 - (dot ? 16 : 0) : wide;
        b.say(left, cy, names ? b.orange ? 24 : 20 : 24, !group.on ? b.look.off : here || b.orange ? IM_COL32_WHITE : b.look.ink, group.on ? group.name.c_str() : "?", room, names ? 0 : 0.5f, names && b.orange ? Say::Plain : Say::Bold);
        if (dot) themed_index_new(b, x + wide - (names ? 14.0f : 8.0f), names ? at + high / 2 : at + 8, names ? 5 : 4);
    }
    if (more) big_scroll(b, x + w - 8, y, step * float(shown) - 4, v.group_scroll, shown, all, false);  // it follows the cursor
}

void themed_index_cell(const Big& b, SDL_Renderer* renderer, const IndexCell& cell, float x, float y, float w, float h, bool chosen, bool here, int area) {
    const bool hover = b.zone(x, y, w, h, area) && !chosen, known = cell.known != IndexCell::Known::No;
    const float band = 25;
    if (!known) {
        b.box(x, y, w, h, b.orange ? kEmber : hover ? b.look.card_lit : b.look.tile, b.orange ? 0 : 7);
        b.say(x, y + h / 2, b.orange ? 36 : 32, b.orange ? b.look.off : b.look.off, "?", w, 0.5f, Say::Bold);
    } else {
        if (b.orange) b.box(x, y, w, h, b.look.line), b.box(x + 2, y + 2, w - 4, h - band - 2, kEmberFace);
        else b.card(x, y, w, h, 7), card_ground(b, x, y, w, h - band, cell.who.element, 7, ImDrawFlags_RoundCornersTop);
        const float side = std::min(w - 8, (h - band - 2) * 1.3f);
        b.picture(renderer, cell.who, x + (w - side) / 2, y + 2, side, h - band - 2);
        if (b.orange) b.box(x + 2, y + h - band, w - 4, band - 2, chosen || hover ? b.look.chosen : b.look.row);
        else if (hover) b.box(x, y + h - band, w, band, b.look.card_lit, 5);
        b.say(x + 4, y + h - band / 2 - (b.orange ? 1 : 0), b.orange ? 24 : 18, b.orange ? IM_COL32_WHITE : b.look.title, cell.who.name, w - 8, 0.5f, b.orange ? Say::Plain : Say::Bold);
        if (cell.fresh) themed_index_new(b, x + w - 10, y + 10, 5);
    }
    if (chosen) b.frame(x - 3, y - 3, w + 6, h + 6, 4, here ? b.look.chosen_edge : faded(b.look.chosen_edge, 0.5f), b.orange ? 0 : 9);
}

// The player under the cursor.
void themed_index_sheet(const Big& b, SDL_Renderer* renderer, const IndexView& v, float x, float y, float w, float h) {
    const bool met = v.chosen.known != IndexCell::Known::No, whole = v.chosen.known == IndexCell::Known::Whole;
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title, text = b.orange ? IM_COL32_WHITE : b.look.ink, soft = b.orange ? kEmberSoft : b.look.soft;
    big_card(b, x, y, w, h);
    if (!met) {
        const char* const why = v.count ? v.tab == kIndexRivals ? L("You have not played against them yet.") : L("You have not met this player yet.") : L("Nobody.");
        b.say(x + 24, y + h / 2, 24, soft, why, w - 48, 0.5f);
        return;
    }
    const TeamPlayer& who = v.chosen.who;
    const float inset = b.orange ? 4 : 8, side = h - 2 * inset;
    big_face(b, renderer, who, x + inset, y + inset, side);
    const float left = x + inset + side + 18, room = x + w - 18 - left, top = y + 26;
    float at = left + b.say(left, top, b.orange ? 24 : 27, ink, v.full_name.empty() ? who.name : v.full_name, room * 0.42f, 0, Say::Bold) + 14;
    if (who.element >= 1 && who.element <= 4) {
        const ImU32 colour = kCard[who.element][1];
        b.box(at, top - 13, 26, 26, colour, b.orange ? 0 : 5);
        if (b.orange) b.frame(at, top - 13, 26, 26, 2, IM_COL32_WHITE);
        b.mark(kBigElements[who.element], at + 13, top, 18, IM_COL32_WHITE, colour);
        at += 38;
    }
    if (b.orange) orange_position(b, at, top, who.position, rgba(255, 206, 90), rgba(107, 49, 8)), at += 58;
    else at += b.say(at, top, 21, b.look.accent, kit_position(who.position, true), room * 0.2f, 0, Say::Bold) + 20;
    if (!v.full_name.empty()) {
        const char* const years[4] = {"", L("First year"), L("Second year"), L("Third year")};
        const std::string from = v.school + (v.year >= 1 && v.year <= 3 ? (v.school.empty() ? "" : ", ") + std::string(years[v.year]) : "");
        b.say(at, top, b.orange ? 24 : 21, soft, from, left + room - at, 1);
    }
    std::string about = whole ? v.about : L("Recruit this player to know more.");
    std::replace(about.begin(), about.end(), '\n', ' ');
    b.lines(left, y + 58, b.orange ? 24 : 21, 27, text, about, room, 2);
}

// A number under its column.
void themed_binder_number(const Big& b, float right, float w, float cy, int value, ImU32 ink, const char* before = "") {
    char text[24];
    std::snprintf(text, sizeof text, "%s%d", before, value);
    b.say(right - w, cy, b.orange ? 24 : 22, faded(ink, value ? 1 : 0.45f), text, w, 1, Say::Bold);
}

TeamTechnique binder_technique(const BinderLine& line, int tab) {
    constexpr int kKinds[kBinderTabs] = {3, 1, 2, 4, 5};
    TeamTechnique t;
    t.name = line.name, t.kind = kKinds[std::clamp(tab, 0, kBinderTabs - 1)], t.element = line.element, t.cost = line.cost, t.sign = line.sign;
    return t;
}

}  // namespace

int themed_index_page(Config& config, SDL_Renderer* renderer, const IndexView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(L("Index"), "book");
    if (!v.ready) return b.end(v.dark);
    const bool orange = b.orange, club = v.tab == kIndexClub, typing = v.mode == IndexMode::Typing;
    constexpr float x = 44, right = 1236, top = 140, bottom = 622, high = 112;
    char text[96];
    std::snprintf(text, sizeof text, L("%d players out of %d"), v.seen, v.all);
    themed_known(b, text, v.seen, v.all);

    const char* const tabs[kIndexTabs] = {L("Raimon"), L("Rival teams"), L("By place")};
    const ImU32 ink = orange ? IM_COL32_WHITE : b.look.title;
    b.key("l", x, 109, ink);
    float at = x + 34;
    for (int i = 0; i < kIndexTabs; i++)
        if (v.tabs[i]) big_tab(b, at, 90, 224, 38, tabs[i], v.tab == i, true, kIndexTab + i), at += 230;
    b.key("r", at + 2, 109, ink);
    themed_index_search(b, v, kIndexCountX, 90, kIndexCountW, 36);

    const float side = club ? 48 : 214;
    themed_index_groups(b, v, x, top, side, bottom - top);

    const int columns = index_columns(v.tab), rows = (v.count + columns - 1) / columns;
    const float gx = x + side + (orange ? 24 : 16), gw = right - gx - (rows > kIndexRows ? 16 : 0), end = bottom - high - (orange ? 16 : 12), gap = 8;
    const float cw = (gw + gap) / float(columns), ch = (end - top + gap) / float(kIndexRows);
    for (int i = 0; i < columns * kIndexRows; i++) {
        const int number = v.scroll * columns + i;
        if (number >= v.count) break;
        themed_index_cell(b, renderer, v.shown[i], gx + cw * float(i % columns), top + ch * float(i / columns), cw - gap, ch - gap, number == v.line, v.mode != IndexMode::Groups, kIndexCell + i);
    }
    big_scroll(b, right - 8, top, end - top, v.scroll, kIndexRows, rows, !typing);
    themed_index_sheet(b, renderer, v, gx, bottom - high, right - gx, high);

    b.action("b", v.only_new || !v.search.empty() || typing ? L("Back") : L("Leave"), typing ? int(kTeamSearchEnd) : int(kIndexBack));
    if (!typing) {
        b.action("y", v.only_new ? L("Everyone") : L("New ones only"), kIndexNew);
        b.action("x", L("Search"), kTeamSearch);
    }
    return b.end(v.dark);
}

int themed_binder_page(Config& config, SDL_Renderer* renderer, const BinderView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(L("Techniques"), "technique");
    if (!v.ready) return b.end(v.dark);
    const bool orange = b.orange, cost = v.tab != kBinderTabs - 1;
    const ImU32 ink = orange ? IM_COL32_WHITE : b.look.title, soft = orange ? kEmberSoft : b.look.soft;
    char text[96];
    std::snprintf(text, sizeof text, L("%d known out of %d"), v.known, v.count);
    themed_known(b, text, v.known, v.count);

    // The list, its columns named above it.
    constexpr float x = 44, w = 650, top = 162, step = 46, col = 84;
    const char* const tabs[kBinderTabs] = {L("SHOT"), L("DRIBBLE"), L("BLOCK"), L("CATCH"), L("SKILL")};
    b.key("l", x, 109, ink), b.key("r", x + w - 26, 109, ink);
    constexpr float tab = (w - 68 + 4) / kBinderTabs;
    for (int i = 0; i < kBinderTabs; i++) big_tab(b, x + 34 + tab * float(i), 90, tab - 4, 38, tabs[i], v.tab == i, true, kBinderTab + i);
    const float right = x + w - 34;
    const char* const columns[3] = {L("Manuals"), L("Players"), L("TP")};
    for (int i = 0; i < (cost ? 3 : 2); i++) b.say(right - col * float(i + 1) + 4, 145, orange ? 16 : 17, soft, columns[i], col - 4, 1, orange ? Say::Small : Say::Plain);
    big_box(b, x, top, w, step * kBinderLines - 4);
    for (int i = 0; i < kBinderLines && v.scroll + i < v.count; i++) {
        const BinderLine& line = v.shown[i];
        const float ry = top + step * float(i), h = step - 4, cy = ry + h / 2 - (orange ? 2 : 0);
        const bool on = v.scroll + i == v.line, hover = !on && b.zone(x, ry, w - 16, h, kBinderLine + i);
        b.row(x, ry, w - 16, h, on, line.known, hover);
        const ImU32 words = b.row_ink(on, line.known);
        if (!line.known) {
            b.say(x + 94, cy, 24, words, "?????", 200, 0, Say::Bold);
            continue;
        }
        const float name = big_technique(b, binder_technique(line, v.tab), x + 18, ry, h, on), badge = line.sign ? 20 : 0;
        const float room = right - col * (cost ? 2.7f : 1.8f) - name - badge;
        const float used = b.say(name, cy, orange ? 24 : 22, words, line.name, room, 0, orange ? Say::Plain : Say::Bold);
        if (badge > 0) b.say(name + used + 5, cy - (orange ? 0 : 5), 16, orange ? rgba(255, 224, 140) : on ? IM_COL32_WHITE : b.look.accent, technique_badge(line.sign), badge, 0, orange ? Say::Small : Say::Bold);
        themed_binder_number(b, right, col - 20, cy, line.manuals, words, "x");
        themed_binder_number(b, right - col, col - 20, cy, line.players, words);
        if (cost) themed_binder_number(b, right - 2 * col, col - 20, cy, line.cost, words);
    }
    big_scroll(b, x + w - 8, top, step * kBinderLines - 6, v.scroll, kBinderLines, v.count, true);

    // The technique under the cursor, and who knows it.
    constexpr float lx = 720, lw = 516, ly = 94, lh = 528, inner = lx + 20, wide = lw - 40;
    big_card(b, lx, ly, lw, lh);
    if (!v.chosen.known) {
        if (v.count) b.lines(inner, ly + 40, 24, 32, soft, L("Neither known by one of your players nor in one of your manuals yet."), wide, 4);
    } else {
        const TeamTechnique t = binder_technique(v.chosen, v.tab);
        const float name = big_technique(b, t, inner, ly + 12, 46, false), cy = ly + 35, end = big_cost(b, t, inner + wide, cy, ink, soft), badge = t.sign ? 22 : 0;
        const float used = b.say(name, cy, orange ? 24 : 27, ink, t.name, end - 6 - badge - name, 0, Say::Bold);
        if (badge > 0) b.say(name + used + 6, cy - (orange ? 0 : 6), 16, orange ? rgba(255, 224, 140) : b.look.accent, technique_badge(t.sign), badge, 0, orange ? Say::Small : Say::Bold);
        b.lines(inner, ly + 78, orange ? 24 : 21, 27, orange ? IM_COL32_WHITE : b.look.ink, v.about, wide, 4);
        const float title = ly + 200;
        b.say(inner, title, 24, orange ? b.look.title : b.look.accent, L("They know it"), wide * 0.75f, 0, Say::Bold);
        if (v.pages > 1) {
            std::snprintf(text, sizeof text, "%d / %d", v.page + 1, v.pages);
            b.say(inner + wide * 0.75f, title, orange ? 24 : 20, soft, text, wide * 0.25f, 1, Say::Bold);
        }
        if (v.people.empty()) b.say(inner, title + 40, 24, soft, L("Nobody."), wide);
        constexpr float half = (wide - 10) / 2;
        const float first = title + 24, each = (ly + lh - 8 - first) / float(kBinderPeople / 2);
        for (size_t i = 0; i < v.people.size() && i < size_t(kBinderPeople); i++) {
            const TeamPlayer& who = v.people[i];
            const float px = inner + (half + 10) * float(i % 2), py = first + each * float(i / 2), h = each - 8;
            b.box(px, py, half, h, orange ? kEmberDeep : b.look.tile, orange ? 0 : 7);
            big_face(b, renderer, who, px + 2, py + 2, h - 4);
            const float left = px + h + 8, room = half - h - 16;
            b.say(left, py + h * (orange ? 0.25f : 0.29f), orange ? 24 : 21, ink, who.name, room, 0, Say::Bold);
            float at = left;
            if (orange) orange_position(b, at, py + h * 0.75f, who.position, rgba(255, 206, 90), rgba(107, 49, 8)), at += 52;
            else at += b.say(at, py + h * 0.73f, 17, b.look.accent, kit_position(who.position, false), room * 0.45f, 0, Say::Bold) + 8;
            std::snprintf(text, sizeof text, "%s %d", L("Lv."), who.level);
            b.say(at, py + h * 0.73f, orange ? 16 : 17, soft, text, left + room - at, 0, orange ? Say::Small : Say::Bold);
        }
    }

    const char* const sorts[kBinderSorts] = {L("TP"), L("Name"), L("Element")};
    std::snprintf(text, sizeof text, L("Sort: %s"), sorts[std::clamp(v.sort, 0, kBinderSorts - 1)]);
    b.action("b", L("Leave"), kBinderBack);
    b.action("y", text, kBinderSortNext);
    if (v.pages > 1) b.action("a", L("More players"), kBinderMore);
    return b.end(v.dark);
}
