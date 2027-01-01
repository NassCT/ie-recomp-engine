// The friendly matches as one page (native_friendly.h), in the look of theme.h: the whole tree of the teams, then
// the chosen match and who plays it. Included by ui.cpp only, after page_parts.h.

int themed_friendly_page(Config& config, SDL_Renderer* renderer, const FriendlyView& v, const PageMouse& mouse);  // themed_friendly.h

int friendly_page(Config& config, SDL_Renderer* renderer, const FriendlyView& v, const PageMouse& mouse) {
    if (v.theme != PageTheme::None) return themed_friendly_page(config, renderer, v, mouse);
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1;
    const float x = page_title(f, v.summit ? L("Summit matches") : L("Friendly matches"));
    if (!v.ready || size_t(v.spot) >= v.spots.size()) return f.end(v.dark);
    kit_text(dl, g_fonts.label, 20, x, 50 * fit, kTheme.soft, L("Win a match to open the next one"), x1 - x);

    const bool asked = v.word != FriendlyWord::None;  // the page waits behind what is said over it
    const float panel_bottom = f.H - 66 * fit, panel_top = panel_bottom - 168 * fit, top = 92 * fit, bottom = panel_top - 14 * fit;

    // The tree, at the size its closest teams allow.
    int left = 9999, right = 0, high = 9999, low = 0, step = 9999;
    std::vector<int> heights;
    for (const FriendlySpot& a : v.spots) {
        if (a.kind == FriendlyKind::None) continue;
        left = std::min(left, a.x), right = std::max(right, a.x), high = std::min(high, a.y), low = std::max(low, a.y);
        heights.push_back(a.y);
        for (const FriendlySpot& b : v.spots)
            if (a.kind != FriendlyKind::Start && b.kind != FriendlyKind::None && b.kind != FriendlyKind::Start && b.y == a.y && b.x > a.x) step = std::min(step, b.x - a.x);
    }
    if (right <= left || low <= high || step > right) return f.end(v.dark);
    std::sort(heights.begin(), heights.end());
    int rows = 0;
    for (size_t i = 1; i < heights.size(); i++) rows += heights[i] - heights[i - 1] > 20;  // some of IE2's are a little out of their row
    const float name = 30 * fit, across = f.cw - 40 * fit, down = bottom - top - name;
    auto fits = [&](float side) {
        for (size_t i = 0; i < v.spots.size(); i++) {
            for (size_t j = 0; j < i; j++) {
                const FriendlySpot &a = v.spots[i], &b = v.spots[j];
                if (a.kind == FriendlyKind::None || b.kind == FriendlyKind::None) continue;
                const float x = (across - side) * float(std::abs(a.x - b.x)) / float(right - left), y = (down - side) * float(std::abs(a.y - b.y)) / float(low - high);
                if (x < side * 1.2f && y < side + name) return false;
            }
        }
        return true;
    };
    float side = 104 * fit;
    while (side > 40 * fit && !fits(side)) side -= 2 * fit;
    const float wide = across - side, room_below = down - side, tall = std::min(room_below, side * float(std::max(rows, 1)) * 3), first = top + (room_below - tall) / 2;
    auto center = [&](const FriendlySpot& s) {
        return ImVec2(x0 + 20 * fit + side / 2 + wide * float(s.x - left) / float(right - left), first + side / 2 + tall * float(s.y - high) / float(low - high));
    };
    for (int pass = 0; pass < 2; pass++) {  // the lit ways over the others
        for (size_t i = 0; i < v.spots.size(); i++) {
            for (const int to : v.spots[i].links) {
                if (to <= int(i)) continue;
                const bool lit = v.spots[i].open && v.spots[size_t(to)].open;
                if (lit == (pass == 1)) dl->AddLine(center(v.spots[i]), center(v.spots[size_t(to)]), lit ? kTheme.level : kTheme.same, 7 * fit);
            }
        }
    }
    const float round = U(kTheme.round_line);
    auto picture = [&](const FriendlySpot& s, ImVec2 lo, ImVec2 hi, float light) {
        theme_plate(dl, lo, hi, light < 1 ? Plate::Off : Plate::Normal);
        const ImVec2 c((lo.x + hi.x) / 2, (lo.y + hi.y) / 2);
        const float size = hi.x - lo.x;
        if (s.kind == FriendlyKind::Chest) icon(dl, "trophy", c, size * 0.5f, !s.prizes[1].empty() ? kTheme.same : faded(kTheme.accent, light), kTheme.plate_bottom, 0);
        else if (SDL_Texture* const t = kit_picture(renderer, s.crest)) dl->AddImageRounded(as_texture_ref(t), lo, hi, ImVec2(0, 0), ImVec2(1, 1), faded(IM_COL32_WHITE, light), round);
    };
    auto badge = [&](int rank, ImVec2 c, float half) {
        const char* const ranks[4] = {"", "B", "A", "S"};
        if (rank < 1 || rank > 3) return;
        dl->AddRectFilled(ImVec2(c.x - half - U(2), c.y - half - U(2)), ImVec2(c.x + half + U(2), c.y + half + U(2)), kTheme.ground, U(8));
        dl->AddRectFilled(ImVec2(c.x - half, c.y - half), ImVec2(c.x + half, c.y + half), rank == 3 ? kTheme.on : kTheme.more_ground, U(6));
        kit_text(dl, g_fonts.heavy, 19, c.x - half, c.y, rank == 3 ? kTheme.on_ink : IM_COL32_WHITE, ranks[rank], 2 * half, 0.5f);
    };
    for (size_t i = 0; i < v.spots.size(); i++) {
        const FriendlySpot& s = v.spots[i];
        if (s.kind == FriendlyKind::None) continue;
        const ImVec2 c = center(s);
        const bool here = int(i) == v.spot;
        const float half = side / 2, w = s.kind == FriendlyKind::Start ? half * 1.15f : half, h = s.kind == FriendlyKind::Start ? half * 0.55f : half;
        const ImVec2 lo(std::floor(c.x - w), std::floor(c.y - h)), hi(lo.x + 2 * w, lo.y + 2 * h);
        const bool hover = s.open && !asked && kit_zone(lo, hi, kFriendlySpot + int(i));
        if (s.kind == FriendlyKind::Start) {
            theme_plate(dl, lo, hi, Plate::Normal);
            kit_text(dl, g_fonts.heavy, 20, lo.x + U(6), c.y, here ? kTheme.accent : kTheme.title, L("Kick-off"), 2 * w - U(12), 0.5f);
        } else {
            picture(s, lo, hi, s.open ? 1.0f : 0.3f);
            if (!s.open) icon(dl, "lock", c, side * 0.3f, rgba(205, 220, 255), kTheme.plate_bottom, 0);
            const float room = std::min(wide * float(step) / float(right - left) - 8 * fit, side * 1.9f);
            const char* const word = s.kind == FriendlyKind::Chest ? L("Reward") : s.open ? s.name.c_str() : "";
            const float wide_as = text_size(g_fonts.heavy, 17, word).x;  // kit_text stops at half the size
            const float cy = hi.y + name * 0.55f, w2 = *word ? std::min(wide_as, room) / 2 + U(5) : 0;
            const bool crossed = std::any_of(std::begin(s.links), std::end(s.links), [&](int to) { return to >= 0 && v.spots[size_t(to)].y > s.y && v.spots[size_t(to)].x == s.x; });
            if (w2 > 0 && crossed) dl->AddRectFilled(ImVec2(c.x - w2, cy - U(11)), ImVec2(c.x + w2, cy + U(11)), kTheme.ground, U(6));
            kit_text(dl, g_fonts.heavy, wide_as > 2 * room ? 34 * room / wide_as : 17, c.x - room / 2, cy, here ? kTheme.accent : s.open ? kTheme.title : kTheme.off_ink, word, room, 0.5f);
        }
        if (here || hover) outline(dl, ImVec2(lo.x - 2, lo.y - 2), ImVec2(hi.x + 2, hi.y + 2), kTheme.lean, here ? kTheme.on : kTheme.edge, U(3), -1, round);
        badge(s.rank, ImVec2(hi.x - U(5), hi.y - U(5)), std::min(U(15), side * 0.2f));
    }

    // The chosen one.
    const FriendlySpot& at = v.spots[size_t(v.spot)];
    const float pad = 18 * fit;
    theme_panel(dl, ImVec2(x0, panel_top), ImVec2(x1, panel_bottom));
    if (at.kind == FriendlyKind::Start) {
        kit_text(dl, g_fonts.heavy, 26, x0 + pad, (panel_top + panel_bottom) / 2, kTheme.title, L("Choose a team"), f.cw - 2 * pad, 0.5f);
    } else {
        const float box = panel_bottom - panel_top - 2 * pad, words = x0 + pad + box + 22 * fit, ways = x0 + f.cw * 0.46f;
        const bool match = at.kind == FriendlyKind::Match;
        const float room = (match ? ways - 22 * fit : x1 - pad) - words;
        picture(at, ImVec2(x0 + pad, panel_top + pad), ImVec2(x0 + pad + box, panel_top + pad + box), 1);
        kit_text(dl, g_fonts.heavy, 30, words, panel_top + 32 * fit, kTheme.title, match ? at.name.c_str() : L("Reward"), room);
        if (match) {
            const float cy = panel_top + 66 * fit, after = words + kit_text(dl, g_fonts.text, 19, words, cy, kTheme.soft, L("Wins"), room * 0.6f) + U(10);
            kit_text(dl, g_fonts.heavy, 20, after, cy, kTheme.title, std::to_string(at.wins).c_str(), words + room - after);
            kit_text(dl, g_fonts.heavy, 17, words, panel_top + 98 * fit, kTheme.accent, L("To win"), room);
            float css = 18;
            while (css > 12 && text_size(g_fonts.text, css, v.condition.c_str(), room).y > 52 * fit) css -= 1;
            text_at(dl, g_fonts.text, css, ImVec2(words, panel_top + 109 * fit), kTheme.ink, v.condition.c_str(), room);
        } else {
            const char* const kinds[2] = {L("Every match won"), L("An S everywhere")};
            for (int i = 0; i < 2; i++) {
                const float cy = panel_top + (74 + 44 * float(i)) * fit, column = std::min(room * 0.4f, U(240));
                kit_text(dl, g_fonts.heavy, 18, words, cy, kTheme.accent, kinds[i], column - U(12));
                kit_text(dl, g_fonts.text, 20, words + column, cy, kTheme.ink, at.prizes[i].empty() ? "?????" : at.prizes[i].c_str(), room - column);
            }
        }
        // Ours, then the multiplayer's: IE1 has one team of it, under ours beside the two consoles; IE2 three, under both.
        const float gap = 8 * fit, half = (panel_bottom - panel_top - 2 * pad - gap) / 2, end = x1 - pad, all = end - ways;
        const int together = v.teams + 1;
        const bool one = v.teams == 1;
        for (int i = 0; match && i <= together; i++) {
            const bool upper = i == 0 || (i == together && !one);
            const float w = one ? (i ? (all - gap) / 2 : all) : upper ? (all - gap) / 2 : (all - gap * float(v.teams - 1)) / float(v.teams);
            const int column = i == together ? 1 : i ? i - 1 : 0;
            const ImVec2 lo(ways + (w + gap) * float(column), panel_top + pad + (upper ? 0 : half + gap)), hi(lo.x + w, lo.y + half);
            const bool mine = i == v.way || (v.with && i == together), off = v.with && i == 0, hover = !mine && !off && !asked && kit_zone(lo, hi, kFriendlyWay + i);
            if (mine && !asked) kit_zone(lo, hi, kFriendlyWay + i);
            theme_plate(dl, lo, hi, mine ? Plate::Chosen : off ? Plate::Off : hover ? Plate::Hover : Plate::Normal);
            const char* const note = i == together ? L("Two consoles") : "";
            const float side_note = *note ? std::min(text_size(g_fonts.label, 15, note).x, w * 0.4f) : 0;
            if (*note) kit_text(dl, g_fonts.label, 15, hi.x - U(14) - side_note, (lo.y + hi.y) / 2, mine ? kTheme.on_ink : kTheme.off_ink, note, side_note);
            char team[64];
            std::snprintf(team, sizeof team, L("Multiplayer team %d"), i);
            const char* const words_here = i == 0 ? L("Play with my team") : i == together ? L("Together") : one ? L("With the multiplayer team") : team;
            kit_text(dl, g_fonts.heavy, i ? 18.0f : 21.0f, lo.x + U(16), (lo.y + hi.y) / 2, mine ? kTheme.on_ink : off ? kTheme.off_ink : kTheme.title, words_here, w - U(32) - (side_note > 0 ? side_note + U(10) : 0));
        }
    }

    if (asked) {
        std::string text;
        switch (v.word) {
            case FriendlyWord::Prize: text = L("You win:"); text += " " + v.prize; break;
            case FriendlyWord::Condition: text = L("Your team does not meet the condition of this match."); break;
            case FriendlyWord::MultiEmpty: text = L("There is nobody in the multiplayer team."); break;
            case FriendlyWord::MultiCrest: text = L("The multiplayer team has no crest yet."); break;
            case FriendlyWord::TooFew: text = L("You need eleven players."); break;
            default: text = L("The game will be saved. Go on?"); break;
        }
        KitAnswers answers{kFriendlyYes, kFriendlyNo, -1};
        if (v.word != FriendlyWord::Save) answers = {-1, -1, kFriendlyOk, !v.wait};
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(f.W, f.H), faded(kTheme.ground, 0.5f));
        kit_question(dl, text, v.yes, answers, ImVec2(f.W / 2, (top + bottom) / 2), f.cw * 0.6f);
    } else {
        f.action("b", v.way < 0 ? L("Leave") : L("Back"), kFriendlyBack, true);
        const bool can = v.way >= 0 || at.kind == FriendlyKind::Match || (at.kind == FriendlyKind::Chest && at.open && at.prizes[1].empty());
        if (can) f.action("a", v.way >= 0 ? L("Play") : L("Choose"), v.way >= 0 ? kFriendlyWay + v.way : kFriendlySpot + v.spot, true);
    }
    return f.end(v.dark);
}
