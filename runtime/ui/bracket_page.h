// IE1's tournament as one page (native_bracket.h), in the look of theme.h: the teams on both sides, the way of those still
// in lit, and the next match in the middle. Included by ui.cpp only, after page_parts.h.

int themed_bracket_page(Config& config, const BracketView& v, const PageMouse& mouse);  // themed_friendly.h

int bracket_page(Config& config, SDL_Renderer*, const BracketView& v, const PageMouse& mouse) {
    if (v.theme != PageTheme::None) return themed_bracket_page(config, v, mouse);
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1;
    const float x = page_title(f, L("Tournament"));
    if (!v.ready) return f.end(v.dark);
    kit_text(dl, g_fonts.label, 20, x, 50 * fit, kTheme.soft, v.national ? L("National tournament") : L("Qualifiers"), x1 - x);

    const float top = 100 * fit, bottom = f.H - 70 * fit, row = std::min((bottom - top) / 8, 76 * fit), box = std::min(row - 10 * fit, 50 * fit);
    const float wide = f.cw * 0.18f, step = f.cw * 0.036f, line = U(3);
    auto in_race = [&](int i) { return v.team[i].name && v.team[i].wins >= v.round; };

    // Three rounds on each side, two places meet in the middle of theirs: from the names to the semi-final.
    for (int side = 0; side < 2; side++) {
        const float edge = side ? x1 - wide : x0 + wide, way = side ? -step : step;
        float y[8];  // of what comes out of each match, then of the next round's
        int who[8];  // who comes out, -1: not played yet
        for (int i = 0; i < 8; i++) {
            const int place = side * 8 + i, other = place ^ 1;
            const bool alone = !v.team[place].name || !v.team[other].name;
            y[i] = top + row * (float(i) + 0.5f);
            if (alone) y[i] = top + row * float(i / 2 * 2 + 1);
            who[i] = place;
            if (!v.team[place].name) continue;
            const ImVec2 lo(side ? edge : x0, y[i] - box / 2), hi(lo.x + wide, y[i] + box / 2);
            const bool us = place == v.us, next = place == v.against, on = in_race(place);
            theme_plate(dl, lo, hi, us ? Plate::Chosen : on ? Plate::Normal : Plate::Off);
            if (next) outline(dl, lo, hi, kTheme.lean, kTheme.level, U(2.5f), -1, U(kTheme.round_line));
            kit_text(dl, g_fonts.heavy, 18, lo.x + U(12), y[i], us ? kTheme.on_ink : on ? kTheme.title : kTheme.off_ink, v.team[place].name, wide - U(24), side ? 1.0f : 0.0f);
        }
        for (int pass = 0; pass < 2; pass++) {  // the lit ways over the others
            float at[8];
            int from[8];
            std::copy(std::begin(y), std::end(y), at), std::copy(std::begin(who), std::end(who), from);
            float sx = edge;
            for (int round = 0, count = 8; round < 3; round++, count /= 2) {
                for (int m = 0; m < count / 2; m++) {
                    const int a = from[2 * m], b = from[2 * m + 1];
                    const bool bye = round == 0 && (!v.team[a].name || !v.team[b].name);
                    const float middle = (at[2 * m] + at[2 * m + 1]) / 2;
                    int out = -1;
                    for (const int i : {2 * m, 2 * m + 1}) {
                        const int team = from[i];
                        if (team >= 0 && v.team[team].name && v.team[team].wins > round) out = team;
                        if (team >= 0 && !v.team[team].name) continue;
                        const bool lit = team >= 0 && in_race(team);
                        if (lit != (pass == 1)) continue;
                        const ImU32 col = lit ? kTheme.on : faded(kTheme.level, 0.35f);
                        const float turn = sx + way;
                        dl->AddLine(ImVec2(sx, at[i]), ImVec2(turn, at[i]), col, line);
                        if (!bye) dl->AddLine(ImVec2(turn, at[i] + (at[i] < middle ? -line : line) / 2), ImVec2(turn, middle), col, line);
                    }
                    at[m] = middle, from[m] = out;
                }
                sx += way;
            }
            // Towards the final.
            const bool lit = from[0] >= 0 && in_race(from[0]);
            if (lit == (pass == 1)) dl->AddLine(ImVec2(sx, at[0]), ImVec2(sx + way * 0.7f, at[0]), lit ? kTheme.on : faded(kTheme.level, 0.35f), line);
        }
    }

    // The next match.
    const float reach = wide + step * 3.7f, left = x0 + reach + 14 * fit, right = x1 - reach - 14 * fit, w = right - left, mid = top + row * 4, half = 105 * fit;
    const char* const rounds[kBracketRounds] = {L("First round"), L("Quarter-final"), L("Semi-final"), L("Final")};
    const bool over = v.round >= kBracketRounds || v.against < 0;
    theme_panel(dl, ImVec2(left, mid - half), ImVec2(right, mid + half));
    outline(dl, ImVec2(left, mid - half), ImVec2(right, mid + half), kTheme.lean, kTheme.on, U(2), -1, U(kTheme.round_panel));
    kit_text(dl, g_fonts.heavy, 20, left + U(14), mid - 70 * fit, kTheme.accent, over ? L("Winner") : rounds[v.round], w - U(28), 0.5f);
    if (over) {
        kit_text(dl, g_fonts.heavy, 38, left + U(14), mid + 10 * fit, kTheme.title, v.team[v.us].name, w - U(28), 0.5f);
    } else {
        kit_text(dl, g_fonts.heavy, 32, left + U(14), mid - 24 * fit, kTheme.title, v.team[v.us].name, w - U(28), 0.5f);
        kit_text(dl, g_fonts.text, 18, left + U(14), mid + 16 * fit, kTheme.soft, L("against"), w - U(28), 0.5f);
        kit_text(dl, g_fonts.heavy, 32, left + U(14), mid + 58 * fit, kTheme.title, v.team[v.against].name, w - U(28), 0.5f);
    }
    f.action("b", L("Leave"), kBracketBack, true);
    return f.end(v.dark);
}
