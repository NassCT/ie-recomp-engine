// The two teams before a match (native_prematch.h), in the look of theme.h: both formations on one pitch, ours on the left,
// a line between those who will meet when an element has the better of the other, and below what that makes, one of these
// duels, and the two ways out. Then the player's controls, just before the kick-off. Included by ui.cpp only, after match_hud.h.

namespace {

ImU32 prematch_colour(int wins) { return wins > 0 ? rgba(46, 224, 104) : wins < 0 ? rgba(255, 74, 52) : kTheme.soft; }

// A player on the pitch: the face, and under it the element and the name on the team's colour.
void prematch_player(ImDrawList* dl, SDL_Renderer* renderer, const TeamPlayer& p, int side, ImVec2 c, float w, float h, int wins, bool chosen) {
    const float tag = U(22), face = h - tag, round = U(7);
    const ImVec2 lo(std::floor(c.x - face / 2), std::floor(c.y - h / 2)), hi(lo.x + face, lo.y + face);
    const ImVec2 a(std::floor(c.x - w / 2), hi.y - U(2)), b(a.x + w, a.y + tag);
    dl->AddRectFilled(ImVec2(a.x, a.y + U(3)), ImVec2(b.x, b.y + U(3)), kTheme.shadow, U(5));
    team_face(dl, renderer, p, lo, hi, face * 0.12f, round, ImDrawFlags_RoundCornersTop, false, 1, side == 1);
    if (chosen || wins) dl->AddRect(lo, hi, chosen ? kTheme.on : prematch_colour(wins), round, ImDrawFlags_RoundCornersTop, U(chosen ? 4 : 3));
    dl->AddRectFilled(a, b, chosen ? kTheme.on : kHudTeam[side][0], U(5));
    dl->AddRect(a, b, chosen ? kTheme.on_edge : kTheme.edge, U(5), 0, U(1));
    const float cy = (a.y + b.y) / 2, mark = U(16), room = w - mark - U(13);
    const float text = std::min(text_size(g_fonts.heavy, 15, p.name.c_str()).x, room), x = c.x - (mark + U(4) + text) / 2;
    const int element = hud_element(p.element);
    if (element) team_element_icon(dl, element, ImVec2(x + mark / 2, cy), mark, chosen ? kTheme.on_ink : kHudElement[element], chosen ? kTheme.on : kHudTeam[side][0]);
    kit_text(dl, g_fonts.heavy, 15, x + mark + U(4), cy, chosen ? kTheme.on_ink : IM_COL32_WHITE, p.name.c_str(), room);
}

// One of the two of a duel, in the panel below: `side` 1 has the face on the right.
void prematch_one(ImDrawList* dl, SDL_Renderer* renderer, const TeamPlayer& p, int side, ImVec2 lo, ImVec2 hi) {
    const float face = std::min(hi.y - lo.y, (hi.x - lo.x) * 0.45f), pad = U(9);
    theme_box(dl, lo, hi, kTheme.round_button, kHudTeam[side][0], team_shade(kHudTeam[side][0], kTheme.ground, 0.45f), kTheme.edge, 1);
    const float at = side ? hi.x - face : lo.x;
    team_face(dl, renderer, p, ImVec2(at, lo.y), ImVec2(at + face, hi.y), U(8), U(kTheme.round_button), side ? ImDrawFlags_RoundCornersRight : ImDrawFlags_RoundCornersLeft, false, 1, side == 1);
    const float x = side ? lo.x + pad : lo.x + face + pad, room = hi.x - lo.x - face - 2 * pad, h = hi.y - lo.y;
    kit_text(dl, g_fonts.heavy, 18, x, lo.y + h * 0.3f, IM_COL32_WHITE, p.name.c_str(), room, float(side));
    char level[24] = "";
    if (p.level > 0) std::snprintf(level, sizeof level, "%s %d", L("Lv."), p.level);
    const float mark = U(20), cy = lo.y + h * 0.72f, lw = std::min(text_size(g_fonts.label, 15, level).x, room - mark - U(6));
    const float from = side ? x + room - mark - U(6) - lw : x;
    if (const int element = hud_element(p.element)) team_element_icon(dl, element, ImVec2(from + mark / 2, cy), mark, kHudElement[element], kHudTeam[side][0]);
    kit_text(dl, g_fonts.label, 15, from + mark + U(6), cy, kTheme.ink, level, lw);
}

}  // namespace

int prematch_page(Config& config, SDL_Renderer* renderer, const PrematchView& v, const PageMouse& mouse) {
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1, cx = (x0 + x1) / 2;
    const float top = 112 * fit, bottom = 566 * fit;
    if (!g_high_contrast) theme_ground(dl, ImVec2(f.W, f.H));
    team_stadium(dl, f.W, top, bottom, fit, true);

    // Who plays whom.
    const float half = std::min(300 * fit, f.cw * 0.31f), y = 16 * fit, h = 62 * fit, mid = 52 * fit, crest = 92 * fit;
    for (int side = 0; side < 2; side++) {
        const float in = side ? cx + mid : cx - mid, out = side ? cx + half : cx - half;
        const ImVec2 lo(std::min(in, out), y), hi(std::max(in, out), y + h);
        const int first = dl->VtxBuffer.Size;
        dl->AddRectFilled(lo, hi, IM_COL32_WHITE);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(hi.x, lo.y), kHudTeam[side][side], kHudTeam[side][1 - side]);
        const float room = hi.x - lo.x - crest * 0.5f - U(24);
        kit_text(dl, g_fonts.heavy, 32, side ? lo.x + U(14) : lo.x + crest * 0.5f + U(10), y + h / 2, IM_COL32_WHITE, v.team[side].c_str(), room, 0.5f);
        if (SDL_Texture* t = kit_picture(renderer, v.crest[side])) {
            const ImVec2 at(std::floor(out - crest / 2), std::floor(y + h / 2 - crest / 2));
            dl->AddImage(as_texture_ref(t), at, ImVec2(at.x + crest, at.y + crest));
        }
    }
    dl->AddRectFilled(ImVec2(cx - mid, y - 5 * fit), ImVec2(cx + mid, y + h + 5 * fit), kTheme.ground, U(4));
    kit_text(dl, g_fonts.heavy, 36, cx - mid + U(4), y + h / 2, kTheme.accent, "VS", 2 * mid - U(8), 0.5f);

    // The two formations, each on its half; the rivals' seen from the other side.
    const float reach = std::min(f.cw, f.W * 0.94f) / 2, high = 82 * fit;
    const float wide = std::min(122 * fit, (reach - 12 * fit) / 4.15f);
    const team::PitchBox box = {cx - reach + wide / 2, cx - 8 * fit - wide / 2, top + 14 * fit + high / 2, bottom - 8 * fit - high / 2, wide + 6 * fit, high + 4 * fit};
    std::array<team::PitchSpot, team::kEleven> spots[2];
    for (int side = 0; side < 2; side++) {
        spots[side] = team::lay_drawing(v.shape[side], box);
        if (side)
            for (team::PitchSpot& at : spots[1]) at.x = 2 * cx - at.x, at.y = box.top + box.bottom - at.y;
    }
    int wins[2][team::kEleven] = {}, duel_of[2][team::kEleven], count[3] = {}, looked = v.duel;
    std::fill(&duel_of[0][0], &duel_of[0][0] + 2 * team::kEleven, -1);
    for (size_t i = 0; i < v.duels.size(); i++) {
        const PrematchDuel& d = v.duels[i];
        wins[0][d.ours] = d.wins, wins[1][d.theirs] = -d.wins;
        duel_of[0][d.ours] = duel_of[1][d.theirs] = int(i);
        count[d.wins > 0 ? 0 : d.wins < 0 ? 1 : 2]++;
    }
    for (int side = 0; side < 2; side++) {
        for (size_t i = 0; i < spots[side].size(); i++) {
            const team::PitchSpot& at = spots[side][i];
            const ImVec2 lo(at.x - wide / 2, at.y - high / 2), hi(at.x + wide / 2, at.y + high / 2);
            if (duel_of[side][i] >= 0 && kit_hovered(lo, hi)) {
                looked = duel_of[side][i];
                if (mouse.clicked) g_kit.clicked = kPrematchDuel + looked;
            }
        }
    }
    for (size_t i = 0; i < v.duels.size(); i++) {
        const PrematchDuel& d = v.duels[i];
        const bool on = int(i) == looked;
        if (!d.wins && !on) continue;
        const team::PitchSpot &a = spots[0][size_t(d.ours)], &b = spots[1][size_t(d.theirs)];
        const ImVec2 from(a.x, a.y - 8 * fit), to(b.x, b.y - 8 * fit);
        dl->AddLine(from, to, faded(kTheme.ground, 0.5f), U(on ? 9 : 5));
        dl->AddLine(from, to, faded(prematch_colour(d.wins), on ? 1.0f : 0.45f), U(on ? 6 : 3));
    }
    for (int side = 0; side < 2; side++) {
        std::array<size_t, team::kEleven> order;  // the nearest last: they are in front
        for (size_t i = 0; i < order.size(); i++) order[i] = i;
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return spots[side][a].y < spots[side][b].y; });
        for (const size_t i : order)
            if (v.player[side][i].uid)
                prematch_player(dl, renderer, v.player[side][i], side, ImVec2(spots[side][i].x, spots[side][i].y), wide, high, wins[side][i], looked >= 0 && duel_of[side][i] == looked);
    }

    // Below: what the elements make, the wheel of them, one duel, the two ways out.
    const float a = bottom + 14 * fit, b = f.H - 16 * fit, gap = 12 * fit, ways = std::min(270 * fit, f.cw * 0.26f);
    const bool wheel = f.cw > 1160 * fit;  // else the duel would be too narrow to read
    const float counts = std::min(230 * fit, f.cw * 0.24f), turn = wheel ? 284 * fit : 0;
    float x = x0;
    const auto panel = [&](float w, const char* title) {
        theme_panel(dl, ImVec2(x, a), ImVec2(x + w, b), kTheme.round_line);
        if (title) kit_text(dl, g_fonts.heavy, 18, x + U(14), a + 22 * fit, kTheme.accent, title, w - U(28));
    };
    panel(counts, L("Element duels"));
    const char* const what[3] = {L("for you"), L("against you"), L("even")};
    for (int i = 0; i < 3; i++) {
        const float w = (counts - U(20)) / 3, at = x + U(10) + w * float(i);
        char text[8];
        std::snprintf(text, sizeof text, "%d", count[i]);
        kit_text(dl, g_fonts.heavy, 38, at, a + 64 * fit, prematch_colour(i == 0 ? 1 : i == 1 ? -1 : 0), text, w, 0.5f);
        kit_text(dl, g_fonts.text, 15, at + U(2), a + 100 * fit, kTheme.ink, what[i], w - U(4), 0.5f);
    }
    x += counts + gap;
    if (wheel) {
        panel(turn, L("What beats what"));
        constexpr int kOrder[5] = {3, 2, 1, 4, 3};
        const float step = (turn - 28 * fit) / 5, r = 19 * fit, cy = a + 78 * fit;
        for (int i = 0; i < 5; i++) {
            const ImVec2 c(x + 14 * fit + step * (float(i) + 0.5f), cy);
            dl->AddCircleFilled(c, r, kTheme.element[kOrder[i]]);
            team_element_icon(dl, kOrder[i], c, r * 1.25f, IM_COL32_WHITE, kTheme.element[kOrder[i]]);
            if (i == 4) break;
            const float m = c.x + step / 2, s = 5 * fit;
            dl->AddTriangleFilled(ImVec2(m - s * 0.7f, cy - s), ImVec2(m + s, cy), ImVec2(m - s * 0.7f, cy + s), kTheme.soft);
        }
        x += turn + gap;
    }
    const float duel = x1 - ways - gap - x;
    if (looked >= 0 && looked < int(v.duels.size())) {
        const PrematchDuel& d = v.duels[size_t(looked)];
        panel(duel, nullptr);
        kit_text(dl, g_fonts.heavy, 18, x + U(14), a + 22 * fit, prematch_colour(d.wins), d.wins > 0 ? L("Advantage") : d.wins < 0 ? L("Disadvantage") : L("No advantage"), duel - U(28));
        const float w = (duel - U(28) - 34 * fit) / 2, up = a + 46 * fit, low = b - 12 * fit, m = x + duel / 2, cy = (up + low) / 2, s = 11 * fit;
        prematch_one(dl, renderer, v.player[0][size_t(d.ours)], 0, ImVec2(x + U(14), up), ImVec2(x + U(14) + w, low));
        prematch_one(dl, renderer, v.player[1][size_t(d.theirs)], 1, ImVec2(x + duel - U(14) - w, up), ImVec2(x + duel - U(14), low));
        if (d.wins) {  // points at the one who has the worst of it
            const float way = d.wins > 0 ? s : -s;
            dl->AddTriangleFilled(ImVec2(m - way * 0.7f, cy - s), ImVec2(m + way, cy), ImVec2(m - way * 0.7f, cy + s), prematch_colour(d.wins));
        } else {
            for (const float dy : {-4.0f, 4.0f}) dl->AddRectFilled(ImVec2(m - s * 0.8f, cy + (dy - 2) * fit), ImVec2(m + s * 0.8f, cy + (dy + 2) * fit), kTheme.soft, U(1));
        }
    }
    const float left = x1 - ways, split = a + (b - a) * 0.55f;
    const auto way = [&](float y0, float y1, const char* label, const char* button, int area, bool main) {
        const ImVec2 lo(left, y0), hi(x1, y1);
        const bool hover = kit_zone(lo, hi, area);
        theme_plate(dl, lo, hi, main ? Plate::Chosen : hover ? Plate::Hover : Plate::Normal);
        const std::vector<std::string> bound = list_items(get(binding_section(f.gamepad), button));
        const float kw = bound.empty() ? 0 : view_width(input_view(bound.front(), f.gamepad, f.family)), cy = (y0 + y1) / 2;
        if (kw > 0) f.key(button, x1 - U(14) - kw, cy);
        kit_text(dl, g_fonts.heavy, main ? 24 : 20, left + U(18), cy, main ? kTheme.on_ink : IM_COL32_WHITE, label, ways - kw - U(42));
    };
    way(a + 2 * fit, split - 5 * fit, L("Play the match"), "a", kPrematchPlay, true);
    way(split + 5 * fit, b, L("Formation"), "x", kPrematchShape, false);
    return f.end(v.dark);
}

namespace {

// The four directions of a keyboard as they lie on it, the others as everywhere.
void announce_control(ImDrawList* dl, ImVec2 c, float h, float room, const ControlGlyph& g) {
    if (g.move && !g.pad && g.views.size() == 4) {
        const float key = h * 0.56f, step = key * 1.1f;
        const ImVec2 at[4] = {{0, -0.5f}, {-1, 0.5f}, {0, 0.5f}, {1, 0.5f}};  // up, left, down, right
        for (int i = 0; i < 4; i++) {
            const ImVec2 lo(std::floor(c.x + at[i].x * step - key / 2), std::floor(c.y + at[i].y * step - key / 2));
            control_box(dl, lo, ImVec2(lo.x + key, lo.y + key), g.views[size_t(i)], false);
        }
        return;
    }
    const float w = control_width(g, h), k = std::min(1.0f, room / std::max(1.0f, w));
    draw_control(dl, c.x - w * k / 2, c.y, h * k, g);
}

}  // namespace

// "Match time!": each control of the player in its own square, over the pitch.
int announce_page(Config& config, const AnnounceView& v, const PageMouse& mouse) {
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, x0 = f.x0, low = f.H - 62 * fit;
    if (!g_high_contrast) theme_ground(dl, ImVec2(f.W, f.H));
    team_stadium(dl, f.W, 150 * fit, low, fit, true);

    const char* const title = L("Match time!");
    const float ball = 30 * fit, css = std::min(60.0f, 60.0f * (f.cw - 3 * ball) / std::max(1.0f, text_size(g_fonts.heavy, 60, title).x));
    const float w = text_size(g_fonts.heavy, css, title).x, left = (f.W - w - 2 * ball - 18 * fit) / 2, ty = 70 * fit;
    card_ball(dl, ImVec2(left + ball, ty), ball);
    kit_text(dl, g_fonts.heavy, css, left + 2 * ball + 18 * fit, ty, kTheme.title, title, w + U(2));

    const struct {
        const char* button;
        const char* text;
    } all[] = {{"MOVE", L("Run")},          {"A", L("Pass, go for the ball")}, {"B", L("Shoot")},
               {"X", L("Next player, techniques")}, {"SELECT", L("Time-out")},         {"L", L("Hold: burning phase")}};
    const int count = v.burst ? 6 : 5, columns = f.cw > 1000 * fit ? 3 : 2, rows = (count + columns - 1) / columns;
    const float gap = 16 * fit, top = 176 * fit, wide = std::min((f.cw - gap * float(columns - 1)) / float(columns), 390 * fit);
    const float high = (low - 22 * fit - top - gap * float(rows - 1)) / float(rows);
    for (int i = 0; i < count; i++) {
        const int row = i / columns, here = std::min(columns, count - row * columns);
        const float x = std::floor((f.W - wide * float(here) - gap * float(here - 1)) / 2 + (wide + gap) * float(i % columns));
        const ImVec2 lo(x, std::floor(top + (high + gap) * float(row))), hi(lo.x + wide, lo.y + high);
        theme_panel(dl, lo, hi);
        const float mark = std::min(high * 0.44f, 84 * fit), cx = (lo.x + hi.x) / 2;
        announce_control(dl, ImVec2(cx, lo.y + high * 0.38f), mark, wide - U(40), control_glyph(all[i].button));
        kit_text(dl, g_fonts.heavy, 24, lo.x + U(14), hi.y - high * 0.18f, kTheme.ink, all[i].text, wide - U(28), 0.5f);
    }
    f.action("a", L("Continue"), kAnnounceGoOn, true);
    return f.end(v.dark);
}
