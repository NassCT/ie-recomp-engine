// What is asked of the search for new players (native_search.h), in the look of theme.h: the conditions of the recruiting on
// one page, or the teams of the transfers by their crests. Included by ui.cpp only, after scout_page.h.

namespace {

// One thing to choose: `on` it is asked for, `here` the cursor is on it.
ImU32 search_plate(ImDrawList* dl, ImVec2 lo, ImVec2 hi, bool on, bool here, bool free, int area, bool open = true) {
    const bool hover = free && kit_zone(lo, hi, area);
    theme_plate(dl, lo, hi, on ? Plate::Chosen : !open ? Plate::Off : hover ? Plate::Hover : Plate::Normal);
    if (here) dl->AddRect(ImVec2(lo.x - U(4), lo.y - U(4)), ImVec2(hi.x + U(4), hi.y + U(4)), kTheme.title, U(kTheme.round_line) + U(4), 0, U(2.5f));
    return on ? kTheme.on_ink : open ? kTheme.title : kTheme.off_ink;
}

const char* search_kind(int kind) {
    const char* const names[kSearchKinds] = {L("Position"), L("Element"), L("Quality")};
    return names[kind];
}
const char* search_choice(int kind, int i) {
    const char* const qualities[kSearchChoices] = {L("Clever"), L("Fast"), L("Physical"), L("Skilful")};
    return kind == int(SearchKind::Position) ? kit_position(kSearchChoices - i, true) : kind == int(SearchKind::Element) ? team_element(i + 1) : qualities[i];
}

void search_conditions(const KitFrame& f, const SearchView& v, float top, float bottom) {
    ImDrawList* const dl = f.dl;
    const bool free = !v.ending;
    const float fit = f.fit, gap = 14 * fit, split = f.x0 + f.cw * 0.58f, wide = split - f.x0 - gap;
    const float line = (bottom - top + gap) / float(1 + kSearchKinds), word = 24 * fit;
    const auto plates = [&](int row) { return std::pair(top + line * float(row) + word, top + line * float(row + 1) - gap); };

    const auto [name_top, name_bottom] = plates(0);
    const float middle = (name_top + name_bottom) / 2, name_end = v.relations ? f.x0 + wide * 0.62f : f.x0 + wide;
    kit_text(dl, g_fonts.label, 17, f.x0, top + word * 0.4f, kTheme.soft, L("Name"), wide * 0.5f);
    ImU32 ink = search_plate(dl, ImVec2(f.x0, name_top), ImVec2(name_end, name_bottom), !v.name.empty(), v.cell == 0, free, kSearchCell);
    kit_text(dl, g_fonts.heavy, 22, f.x0 + U(18), middle, v.name.empty() ? kTheme.soft : ink, v.name.empty() ? L("Any name") : v.name.c_str(), name_end - f.x0 - U(36));
    if (v.relations) {
        const float x = name_end + gap;
        ink = search_plate(dl, ImVec2(x, name_top), ImVec2(f.x0 + wide, name_bottom), false, v.cell == 1, free, kSearchCell + 1);
        kit_text(dl, g_fonts.label, 18, x + U(10), middle, ink, L("By relations"), f.x0 + wide - x - U(20), 0.5f);
    }

    const float each = (wide + gap) / kSearchChoices;
    for (int kind = 0; kind < kSearchKinds; kind++) {
        const auto [lo_y, hi_y] = plates(kind + 1);
        const float cy = (lo_y + hi_y) / 2;
        kit_text(dl, g_fonts.label, 17, f.x0, lo_y - word * 0.6f, kTheme.soft, search_kind(kind), wide);
        for (int i = 0; i < kSearchChoices; i++) {
            const int cell = kSearchChoices * (kind + 1) + i;
            const ImVec2 lo(f.x0 + each * float(i), lo_y), hi(lo.x + each - gap, hi_y);
            const bool on = v.chosen[kind] == i + 1;
            ink = search_plate(dl, lo, hi, on, v.cell == cell, free, kSearchCell + cell);
            float x = lo.x + U(12);
            if (kind == int(SearchKind::Element)) {
                team_element_icon(dl, i + 1, ImVec2(x + U(12), cy), U(26), kTheme.element[i + 1], on ? kTheme.on : kTheme.plate_top);
                x += U(32);
            } else if (kind == int(SearchKind::Position)) {
                dl->AddRectFilled(ImVec2(x, cy - U(13)), ImVec2(x + U(5), cy + U(13)), kKitPosition[kSearchChoices - i], U(2.5f));
                x += U(14);
            }
            const bool bare = kind == int(SearchKind::Quality);  // no mark before it
            kit_text(dl, g_fonts.label, 18, x, cy, ink, search_choice(kind, i), hi.x - (bare ? U(12) : U(8)) - x, bare ? 0.5f : 0.0f);
        }
    }

    const ImVec2 lo(split + gap, top), hi(f.x1, bottom);
    const float pad = 16 * fit, head = 40 * fit;
    theme_panel(dl, lo, hi);
    kit_text(dl, g_fonts.label, 17, lo.x + pad, lo.y + head * 0.6f, kTheme.soft, v.by_club ? L("Club") : L("Place"), hi.x - lo.x - 2 * pad);
    constexpr int kAcross = 2;
    const int count = int(v.places.size()), lines = (count + kAcross - 1) / kAcross;
    const float small = 10 * fit, w = (hi.x - lo.x - 2 * pad + small) / kAcross, h = std::min((hi.y - pad - lo.y - head + small) / float(std::max(lines, 1)), 66 * fit);
    for (int i = 0; i < count; i++) {
        const ImVec2 a(lo.x + pad + w * float(i % kAcross), lo.y + head + h * float(i / kAcross)), b(a.x + w - small, a.y + h - small);
        const int cell = kSearchChoices * (1 + kSearchKinds) + i;
        ink = search_plate(dl, a, b, v.place == i, v.cell == cell, free, kSearchCell + cell);
        kit_text(dl, g_fonts.label, 18, a.x + U(8), (a.y + b.y) / 2, ink, v.places[size_t(i)].c_str(), b.x - a.x - U(16), 0.5f);
    }
    if (!count) kit_text(dl, g_fonts.text, 18, lo.x + pad, (lo.y + hi.y) / 2, kTheme.soft, L("None for now"), hi.x - lo.x - 2 * pad, 0.5f);
}

void search_teams(const KitFrame& f, SDL_Renderer* renderer, const SearchView& v, float top, float bottom) {
    ImDrawList* const dl = f.dl;
    const int count = int(v.teams.size()), across = std::max(v.across, 1), lines = std::max((count + across - 1) / across, 1);
    const bool free = !v.ending && !v.asking;
    const float gap = 12 * f.fit, w = (f.cw + gap) / float(across), h = (bottom - top + gap) / float(lines);
    for (int i = 0; i < count; i++) {
        const SearchTeam& team = v.teams[size_t(i)];
        const ImVec2 lo(f.x0 + w * float(i % across), top + h * float(i / across)), hi(lo.x + w - gap, lo.y + h - gap);
        const float middle = (lo.x + hi.x) / 2, foot = std::max(34 * f.fit, U(28)), side = std::min(hi.x - lo.x, hi.y - lo.y - foot) - 14 * f.fit, cy = (lo.y + hi.y - foot) / 2 + 4 * f.fit;
        const ImU32 ink = search_plate(dl, lo, hi, false, v.cell == i, free && team.open, kSearchCell + i, team.open);
        if (!team.open) {
            icon(dl, "lock", ImVec2(middle, cy), U(28), kTheme.off_ink, kTheme.plate_bottom, 0);
            kit_text(dl, g_fonts.label, 15, lo.x + U(8), hi.y - foot / 2 - U(2), ink, L("Not met yet"), hi.x - lo.x - U(16), 0.5f);
            continue;
        }
        if (SDL_Texture* const t = kit_picture(renderer, team.crest))
            dl->AddImage(as_texture_ref(t), ImVec2(std::floor(middle - side / 2), std::floor(cy - side / 2)), ImVec2(std::floor(middle + side / 2), std::floor(cy + side / 2)));
        kit_text(dl, g_fonts.label, 17, lo.x + U(8), hi.y - foot / 2 - U(2), ink, team.name.c_str(), hi.x - lo.x - U(16), 0.5f);
    }
}

}  // namespace

int themed_search_page(Config& config, SDL_Renderer* renderer, const SearchView& v, const PageMouse& mouse);  // themed_scout.h

int search_page(Config& config, SDL_Renderer* renderer, const SearchView& v, const PageMouse& mouse) {
    if (v.theme != PageTheme::None) return themed_search_page(config, renderer, v, mouse);
    KitFrame f(config, mouse);
    ImDrawList* const dl = f.dl;
    const float top = 88 * f.fit, bottom = f.H - 62 * f.fit;
    page_title(f, !v.ready ? "" : v.transfer ? L("Transfers: from which team?") : L("Who are you looking for?"));
    if (!v.ready) return f.end(v.dark);
    char text[256];
    std::snprintf(text, sizeof text, L("Team level: %d"), v.level);
    kit_text(dl, g_fonts.label, 18, f.x1 - f.cw * 0.3f, 48 * f.fit, kTheme.soft, text, f.cw * 0.3f, 1);
    if (v.transfer) search_teams(f, renderer, v, top, bottom);
    else search_conditions(f, v, top, bottom);
    if (v.ending) return f.end(v.dark);

    f.action("b", v.asking ? L("Back") : L("Leave"), kSearchBack, true);
    const SearchTeam* const team = v.transfer && v.cell < int(v.teams.size()) ? &v.teams[size_t(v.cell)] : nullptr;
    if (v.asking && team) {
        std::snprintf(text, sizeof text, L("Look for players who were in this team: %s?"), team->name.c_str());
        const int before = g_kit.clicked;
        kit_question(dl, text, v.yes, {.yes = kSearchYes, .no = kSearchNo}, ImVec2(f.W / 2, (top + bottom) / 2), f.cw);
        if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kSearchBack;
    } else if (v.transfer) {
        f.action("a", L("Choose"), kSearchOk, team && team->open);
        const char* const why = v.refused == 1 ? L("Enough of them are with you already") : v.refused ? L("Nobody is left to find in this team") : "";
        kit_text(dl, g_fonts.label, 16, f.x0, f.action_y, kTheme.less, why, std::max(f.right - f.x0, U(1)));
    } else {
        f.action("y", v.any ? L("Search") : L("Search for anybody"), kSearchOk, true);
        f.action("a", L("Choose"), kSearchCell + v.cell, true);
        f.action("x", L("Clear"), kSearchClear, v.any);
    }
    return f.end(v.dark);
}
