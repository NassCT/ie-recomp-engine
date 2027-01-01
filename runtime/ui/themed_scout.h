// The players a search found and what is asked of it, in the looks of themes.h, over the same views and with the same areas as
// scout_page.h and search_page.h.

namespace {

void themed_found(const Big& b, SDL_Renderer* renderer, const ScoutView& v, int i, float x, float y, float w, float h, bool free) {
    const ScoutPlayer& p = v.players[i];
    const bool orange = b.orange, on = v.line == i, off = p.why == ScoutWhy::Member, hover = free && b.zone(x, y, w, h, (on ? kScoutTake : kScoutLook) + i);
    const float cy = y + h / 2 - (orange ? 2 : 0), face = h - 12, left = x + 18 + face + 14, right = x + w - 20;
    b.row(x, y, w, h, on, !off, hover);
    big_face(b, renderer, p.who, x + 18, cy - face / 2, face, off ? 0.5f : 1);
    const ImU32 ink = b.row_ink(on, !off), soft = orange || on ? ink : b.look.soft, less = orange ? rgba(84, 14, 0) : on ? rgba(255, 214, 208) : b.look.less;
    char text[64];
    const float price = off ? 130 : 84;
    b.say(left, cy - 15, 24, ink, p.who.name, right - price - 8 - left, 0, orange ? Say::Plain : Say::Bold);
    std::snprintf(text, sizeof text, "%s   %s %d", kit_position(p.who.position, false), L("Lv."), p.who.level);
    b.say(left, cy + 17, orange ? 24 : 19, soft, text, right - price - 8 - left);
    if (off) b.say(right - price, cy, orange ? 24 : 18, soft, L("In the team"), price, 1);
    else b.say(right - price, cy, 27, p.why == ScoutWhy::Points ? less : ink, std::to_string(p.price), price, 1, Say::Bold);
}

// The one shown: who they are, their stats, their techniques, what the game says of them.
void themed_found_sheet(const Big& b, SDL_Renderer* renderer, const ScoutView& v, float x, float y, float w, float h) {
    const TeamView& s = v.sheet;
    big_card(b, x, y, w, h);
    if (!s.chosen.uid) return;
    constexpr float head = 96, step = 33, left = 312;
    const bool orange = b.orange;
    const float in = x + 20, css = orange ? 24 : 21, top = y + head + 52;
    char text[64];
    big_newcomer(b, renderer, s, x, y, w, head);
    b.say(in, y + head + 22, css, big_quiet(b), v.from, w - 40, 0, orange ? Say::Plain : Say::Bold);
    for (int i = 0; i < 9; i++) {
        const float cy = top + step * float(i) + 8;
        const int value = i < 7 ? s.stats[i] : i == 7 ? s.fp_max : s.tp_max, most = i < 7 ? 99 : 255;
        b.say(in, cy, css, i < 7 ? big_quiet(b) : i == 7 ? b.look.fp : b.look.tp, i < 7 ? kit_stat(i) : i == 7 ? L("FP") : L("TP"), 126, 0, orange ? Say::Plain : Say::Bold);
        big_part(b, in + 134, cy - 4, left - 134 - 54, 8, float(value) / float(most));
        std::snprintf(text, sizeof text, "%d", value);
        b.say(in + left - 48, cy, css, big_strong(b), text, 48, 1, Say::Bold);
    }
    const int known = int(s.techniques.size()), lines = std::min(known + s.unknown, 6);
    const float tx = in + left + 24, tw = x + w - 16 - tx;
    for (int i = 0; i < lines; i++) big_known(b, i < known ? &s.techniques[size_t(i)] : nullptr, tx, top - 8 + 48 * float(i), tw, 42);
    const float from = top + step * 9 + 2, room = y + h - 8 - from;
    b.lines(in, from + 14, css, 25, big_ink(b), on_one_line(s.profile), w - 40, std::max(1, int(room / 25)));
}

// One thing to choose: `on` it is asked for, `here` the cursor is on it. The colour of its words.
ImU32 themed_choice(const Big& b, float x, float y, float w, float h, bool on, bool here, bool free, int area) {
    const bool hover = free && b.zone(x, y, w, h, area), orange = b.orange;
    if (orange) b.box(x, y, w, h, on || hover ? b.look.chosen : b.look.row), b.box(x, y + h - 4, w, 4, b.look.line);
    else if (on) b.row(x, y, w, h, true, true, false);
    else b.box(x, y, w, h, hover ? b.look.card_lit : b.look.cell, 7);
    if (here) b.frame(x - 4, y - 4, w + 8, h + 8, 4, on && !orange ? b.look.title : b.look.chosen_edge, orange ? 0 : 10);
    return orange ? IM_COL32_WHITE : on ? b.look.on_ink : b.look.ink;
}

void themed_conditions(const Big& b, const SearchView& v) {
    constexpr float x = 44, y = 94, w = 664, h = 528, in = x + 22, wide = w - 44, line = h / float(1 + kSearchKinds), word = 46, gap = 14;
    const bool orange = b.orange, free = !v.ending;
    const Say face = orange ? Say::Plain : Say::Bold;
    big_card(b, x, y, w, h);
    const auto title = [&](int row, const char* text) { b.say(in, y + line * float(row) + 26, orange ? 24 : 21, big_heading(b), text, wide, 0, Say::Bold); };
    const float high = line - word - 20;

    title(0, L("Name"));
    const float name_w = v.relations ? wide * 0.62f : wide, top = y + word;
    ImU32 ink = themed_choice(b, in, top, name_w, high, !v.name.empty(), v.cell == 0, free, kSearchCell);
    b.say(in + 20, top + high / 2 - (orange ? 2 : 0), 24, v.name.empty() && !orange ? b.look.soft : ink, v.name.empty() ? L("Any name") : v.name.c_str(), name_w - 40, 0, face);
    if (v.relations) {
        ink = themed_choice(b, in + name_w + gap, top, wide - name_w - gap, high, false, v.cell == 1, free, kSearchCell + 1);
        b.say(in + name_w + gap + 10, top + high / 2 - (orange ? 2 : 0), orange ? 24 : 21, ink, L("By relations"), wide - name_w - gap - 20, 0.5f, face);
    }
    const float each = (wide + gap) / kSearchChoices, cw = each - gap;
    for (int kind = 0; kind < kSearchKinds; kind++) {
        title(kind + 1, search_kind(kind));
        const float ry = y + line * float(kind + 1) + word, cy = ry + high / 2 - (orange ? 2 : 0);
        for (int i = 0; i < kSearchChoices; i++) {
            const int cell = kSearchChoices * (kind + 1) + i;
            const float cx = in + each * float(i);
            const bool on = v.chosen[kind] == i + 1;
            ink = themed_choice(b, cx, ry, cw, high, on, v.cell == cell, free, kSearchCell + cell);
            float left = 10;
            if (kind == int(SearchKind::Element)) {
                const ImU32 colour = kCard[i + 1][1];
                b.box(cx + 16, cy - 14, 28, 28, colour, orange ? 0 : 6), b.mark(kBigElements[i + 1], cx + 30, cy, 20, IM_COL32_WHITE, colour);
                if (orange) b.frame(cx + 16, cy - 14, 28, 28, 2, IM_COL32_WHITE);
                left = 52;
            }
            b.say(cx + left, cy, orange ? 24 : 20, ink, search_choice(kind, i), cw - left - 8, left > 10 ? 0 : 0.5f, face);
        }
    }

    // The clubs or the places.
    constexpr float px = 732, pw = 504, head = 46, pin = px + 20, proom = pw - 40;
    constexpr int kAcross = 2;
    big_card(b, px, y, pw, h);
    b.say(pin, y + 26, orange ? 24 : 21, big_heading(b), v.by_club ? L("Club") : L("Place"), proom, 0, Say::Bold);
    const int count = int(v.places.size()), rows = std::max(1, (count + kAcross - 1) / kAcross);
    const float small = 10, bw = (proom + small) / kAcross, bh = std::min((h - head - 14 + small) / float(rows), 64.0f);
    for (int i = 0; i < count; i++) {
        const float cx = pin + bw * float(i % kAcross), ry = y + head + bh * float(i / kAcross);
        const int cell = kSearchChoices * (1 + kSearchKinds) + i;
        ink = themed_choice(b, cx, ry, bw - small, bh - small, v.place == i, v.cell == cell, free, kSearchCell + cell);
        b.say(cx + 8, ry + (bh - small) / 2 - (orange ? 2 : 0), orange ? 24 : 20, ink, v.places[size_t(i)], bw - small - 16, 0.5f, face);
    }
    if (!count) b.say(pin, y + h / 2, 24, big_quiet(b), L("None for now"), proom, 0.5f);
}

void themed_search_teams(const Big& b, SDL_Renderer* renderer, const SearchView& v) {
    constexpr float x = 44, y = 96, w = 1192, h = 526, gap = 14, foot = 32;
    const bool orange = b.orange, free = !v.ending && !v.asking;
    const int count = int(v.teams.size()), across = std::max(v.across, 1), rows = std::max((count + across - 1) / across, 1);
    const float cw = (w + gap) / float(across) - gap, ch = (h + gap) / float(rows) - gap;
    for (int i = 0; i < count; i++) {
        const SearchTeam& team = v.teams[size_t(i)];
        const float cx = x + (cw + gap) * float(i % across), cy = y + (ch + gap) * float(i / across), mid = cx + cw / 2, pic = cy + (ch - foot) / 2 + 3;
        const bool here = v.cell == i, hover = free && team.open && b.zone(cx, cy, cw, ch, kSearchCell + i);
        if (orange) b.box(cx, cy, cw, ch, kEmberLine), b.box(cx + 2, cy + 2, cw - 4, ch - 4, team.open ? hover ? kEmberFace : kEmber : kEmberDeep), b.box(cx + 2, cy + ch - foot, cw - 4, foot - 2, team.open ? here || hover ? b.look.chosen : b.look.row : kEmberBand);
        else if (team.open) b.card(cx, cy, cw, ch, 8), hover ? b.box(cx, cy, cw, ch, b.look.card_lit, 8) : void();
        else b.box(cx, cy, cw, ch, b.look.tile, 8);
        const float css = orange ? 24 : 19;
        if (!team.open) {
            b.mark("lock", mid, pic, 30, b.look.off, orange ? kEmberDeep : b.look.tile);
            b.say(cx + 8, cy + ch - foot / 2, css, b.look.off, L("Not met yet"), cw - 16, 0.5f);
        } else {
            const float side = std::min(cw, ch - foot) - 14;
            if (SDL_Texture* const t = kit_picture(renderer, team.crest)) b.dl->AddImage(as_texture_ref(t), b.at(mid - side / 2, pic - side / 2), b.at(mid + side / 2, pic + side / 2));
            b.say(cx + 8, cy + ch - foot / 2, css, big_strong(b), team.name, cw - 16, 0.5f, orange ? Say::Plain : Say::Bold);
        }
        if (here) b.frame(cx - 4, cy - 4, cw + 8, ch + 8, 4, b.look.chosen_edge, orange ? 0 : 11);
    }
}

}  // namespace

int themed_scout_page(Config& config, SDL_Renderer* renderer, const ScoutView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(!v.ready ? "" : v.transfer ? L("Transfers") : L("Recruitment"), v.transfer ? "swap" : "search");
    if (!v.ready) return b.end(v.dark);
    char text[256];
    std::snprintf(text, sizeof text, "%s  %d", v.points_word.c_str(), v.points);
    big_aside(b, text, 500);

    constexpr float x = 44, y = 96, w = 456, h = 526, step = (h + 10) / kScoutPlayers, left = x + w + 28;
    const bool list = v.mode == ScoutMode::List;
    if (v.count) {
        big_box(b, x, y, w, step * float(v.count) - 10);
        for (int i = 0; i < v.count; i++) themed_found(b, renderer, v, i, x, y + step * float(i), w, step - 10, list && !v.ending);
        themed_found_sheet(b, renderer, v, left, y, 1236 - left, h);
    } else {
        b.say(x, y + h / 2, 24, big_ink(b), L("Nobody was found."), 1192, 0.5f, Say::Bold);
    }
    if (v.ending) return b.end(v.dark);

    const ScoutPlayer& p = v.players[v.line];
    b.action("b", list ? L("Leave") : L("Back"), kScoutBack);
    if (list) {
        b.action("a", L("Recruit"), kScoutOk, v.count && p.why == ScoutWhy::Fine);
        b.action("y", L("Find others"), kScoutAgain);
        b.action("x", L("Change the search"), kScoutChange);
        const char* const why = !v.count ? "" : p.why == ScoutWhy::Member ? L("Already in the team") : p.why == ScoutWhy::Points ? L("Not enough points") : "";
        b.say(56, b.orange ? 661 : 675, 24, b.look.less, why, b.right - 76);
        return b.end(v.dark);
    }
    if (v.mode == ScoutMode::Sure) std::snprintf(text, sizeof text, L("Recruit %s for %d?"), p.who.name.c_str(), p.price);
    else std::snprintf(text, sizeof text, "%s", L("Find other players? These ones will no longer be on the list."));
    const int before = g_kit.clicked;
    b.question(text, v.yes, {.yes = kScoutYes, .no = kScoutNo});
    big_elsewhere(before, kScoutBack);
    return b.end(v.dark);
}

int themed_search_page(Config& config, SDL_Renderer* renderer, const SearchView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(!v.ready ? "" : v.transfer ? L("Transfers: from which team?") : L("Who are you looking for?"), v.transfer ? "swap" : "search");
    if (!v.ready) return b.end(v.dark);
    char text[256];
    std::snprintf(text, sizeof text, L("Team level: %d"), v.level);
    big_aside(b, text);
    if (v.transfer) themed_search_teams(b, renderer, v);
    else themed_conditions(b, v);
    if (v.ending) return b.end(v.dark);

    b.action("b", v.asking ? L("Back") : L("Leave"), kSearchBack);
    const SearchTeam* const team = v.transfer && v.cell < int(v.teams.size()) ? &v.teams[size_t(v.cell)] : nullptr;
    if (v.asking && team) {
        std::snprintf(text, sizeof text, L("Look for players who were in this team: %s?"), team->name.c_str());
        const int before = g_kit.clicked;
        b.question(text, v.yes, {.yes = kSearchYes, .no = kSearchNo});
        big_elsewhere(before, kSearchBack);
    } else if (v.transfer) {
        b.action("a", L("Choose"), kSearchOk, team && team->open);
        const char* const why = v.refused == 1 ? L("Enough of them are with you already") : v.refused ? L("Nobody is left to find in this team") : "";
        b.say(56, b.orange ? 661 : 675, 24, b.look.less, why, b.right - 76);
    } else {
        b.action("a", L("Choose"), kSearchCell + v.cell);
        b.action("y", v.any ? L("Search") : L("Search for anybody"), kSearchOk);
        b.action("x", L("Clear"), kSearchClear, v.any);
    }
    return b.end(v.dark);
}
