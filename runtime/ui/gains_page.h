// What a match won gives (native_gains.h), in the look of theme.h: the score, the experience and the points, the things
// won, and each player's level as its bar grows. Included by ui.cpp only, after stats_page.h.

namespace {

// One figure: its name on the left, what makes it, itself on the right.
void gains_line(ImDrawList* dl, float x, float cy, float w, const char* label, const char* how, int value, ImU32 ink) {
    char text[16];
    std::snprintf(text, sizeof text, "+%d", value);
    kit_text(dl, g_fonts.text, 21, x, cy, kTheme.ink, label, w * 0.4f);
    kit_text(dl, g_fonts.text, 17, x + w * 0.42f, cy, kTheme.soft, how, w * 0.36f, 1);
    kit_text(dl, g_fonts.heavy, 25, x + w * 0.8f, cy, ink, text, w * 0.2f, 1);
}

void gains_player(ImDrawList* dl, SDL_Renderer* renderer, const GainsPlayer& p, ImVec2 lo, ImVec2 hi) {
    const float h = hi.y - lo.y, face = std::min(h, (hi.x - lo.x) * 0.32f), x = lo.x + face + U(12), room = hi.x - x - U(12);
    const bool up = p.level > p.from;
    theme_plate(dl, lo, hi, Plate::Normal);
    team_face(dl, renderer, p.who, lo, ImVec2(lo.x + face, hi.y), 0, U(kTheme.round_line), ImDrawFlags_RoundCornersLeft, false, 1);
    if (up) outline(dl, lo, hi, kTheme.lean, kTheme.more, U(2.5f), -1, U(kTheme.round_line));
    const bool learned = !p.learned.empty(), points = h > U(100);
    const float y = lo.y + h * (points ? 0.18f : learned ? 0.24f : 0.35f), bar = std::floor(lo.y + h * (points ? 0.33f : learned ? 0.46f : 0.66f)), tall = U(8);
    char level[32];
    if (up && room < U(170)) std::snprintf(level, sizeof level, "%d > %d", p.from, p.level);  // the name first
    else if (up) std::snprintf(level, sizeof level, "%s %d > %d", L("Lv."), p.from, p.level);
    else std::snprintf(level, sizeof level, "%s %d", L("Lv."), p.level);
    const float wide = std::min(text_size(g_fonts.heavy, 18, level).x, room * 0.56f);
    kit_text(dl, g_fonts.heavy, 20, x, y, IM_COL32_WHITE, p.who.name.c_str(), room - wide - U(8));
    kit_text(dl, g_fonts.heavy, 18, hi.x - U(12) - wide, y, up ? kTheme.more : kTheme.ink, level, wide, 1);
    dl->AddRectFilled(ImVec2(x, bar), ImVec2(x + room, bar + tall), kTheme.gauge, U(4));
    if (p.now > 0) dl->AddRectFilled(ImVec2(x, bar), ImVec2(x + std::max(tall, room * p.now), bar + tall), p.now > p.before ? kTheme.more : kTheme.level, U(4));
    if (p.before > 0 && p.now > p.before)
        dl->AddRectFilled(ImVec2(x, bar), ImVec2(x + std::max(tall, room * p.before), bar + tall), kTheme.level, U(4), ImDrawFlags_RoundCornersLeft);
    for (int i = 0; points && i < 2; i++) {
        const int have = i ? p.tp : p.fp, most = std::max(1, i ? p.tp_max : p.fp_max);
        const float at = x + (room / 2 + U(6)) * float(i), wide_each = room / 2 - U(6), line = lo.y + h * 0.54f, under = std::floor(lo.y + h * 0.64f);
        char text[24];
        std::snprintf(text, sizeof text, "%d / %d", have, most);
        kit_text(dl, g_fonts.label, 16, at, line, kTheme.soft, i ? L("TP") : L("FP"), wide_each * 0.3f);
        kit_text(dl, g_fonts.heavy, 16, at + wide_each * 0.32f, line, kTheme.ink, text, wide_each * 0.68f, 1);
        dl->AddRectFilled(ImVec2(at, under), ImVec2(at + wide_each, under + U(6)), kTheme.gauge, U(3));
        if (have > 0) dl->AddRectFilled(ImVec2(at, under), ImVec2(at + std::max(U(6), wide_each * std::min(1.0f, float(have) / float(most))), under + U(6)), i ? kTheme.tp : kTheme.fp, U(3));
    }
    if (!learned) return;
    const float cy = lo.y + h * (points ? 0.85f : 0.79f), least = U(110);
    // As many as there is room for, the others in their turn.
    const size_t all = p.learned.size(), most = std::clamp<size_t>(size_t(room / least), 1, all), turn = all > most ? size_t(ImGui::GetTime() / 1.5) % all : 0;
    const float each = room / float(most);
    for (size_t i = 0; i < most; i++) {
        const TeamTechnique& t = p.learned[(turn + i) % all];
        const float at = x + each * float(i);
        icon(dl, kTeamKindIcons[std::clamp(t.kind, 0, 5)], ImVec2(at + U(9), cy), U(18), kTheme.accent, kTheme.plate_bottom, 0);
        kit_text(dl, g_fonts.label, 16, at + U(23), cy, kTheme.accent, t.name.c_str(), each - U(27));
    }
}

}  // namespace

int gains_page(Config& config, SDL_Renderer* renderer, const GainsView& v, const PageMouse& mouse) {
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1, gap = 12 * fit, pad = U(20);
    if (!g_high_contrast) theme_ground(dl, ImVec2(f.W, f.H));
    kit_text(dl, g_fonts.heavy, 42, x0, 44 * fit, kTheme.title, L("Victory!"), f.cw);
    stats_score(dl, renderer, v, ImVec2(x0, 80 * fit), ImVec2(x1, 168 * fit));

    const float a = 168 * fit + gap, b = a + 146 * fit, left = (f.cw - gap) * 0.54f, mid = x0 + left + gap;
    theme_panel(dl, ImVec2(x0, a), ImVec2(x0 + left, b));
    theme_panel(dl, ImVec2(mid, a), ImVec2(x1, b));
    char how[64] = "";
    if (v.fair > 0) std::snprintf(how, sizeof how, "%d + %s %d x %d", v.points, L("fair play"), v.fair_times, v.fair_count);
    const float line = 42 * fit, y = a + 31 * fit;
    gains_line(dl, x0 + pad, y, left - 2 * pad, L("Experience"), how, v.points + v.fair, kTheme.accent);
    gains_line(dl, x0 + pad, y + line, left - 2 * pad, L("Prestige"), "", v.prestige, IM_COL32_WHITE);
    gains_line(dl, x0 + pad, y + 2 * line, left - 2 * pad, L("Friendship"), "", v.friendship, IM_COL32_WHITE);
    for (size_t i = 0; i < v.items.size() && i < 3; i++) {
        const float cy = y + line * float(i);
        icon(dl, page_item_icon(v.items[i].kind), ImVec2(mid + pad + U(12), cy), U(26), kTheme.accent, kTheme.panel_top, 0);
        kit_text(dl, g_fonts.heavy, 21, mid + pad + U(36), cy, IM_COL32_WHITE, v.items[i].name.c_str(), x1 - mid - 2 * pad - U(36));
    }
    if (v.items.empty() && v.counted) kit_text(dl, g_fonts.text, 20, mid + pad, (a + b) / 2, kTheme.soft, L("No item this time"), x1 - mid - 2 * pad, 0.5f);

    const int all = int(v.players.size()), columns = all > 6 ? 4 : 2, rows = std::max(1, (all + columns - 1) / columns);
    const float top = b + 12 * fit, low = f.H - 60 * fit, tall = std::min((low - top + 8 * fit) / float(rows), (all > 6 ? 96 : 140) * fit), w = (f.cw - gap * float(columns - 1)) / float(columns);
    for (int i = 0; i < all; i++) {
        const ImVec2 lo(std::floor(x0 + (w + gap) * float(i % columns)), std::floor(top + tall * float(i / columns)));
        gains_player(dl, renderer, v.players[size_t(i)], lo, ImVec2(std::floor(lo.x + w), std::floor(lo.y + tall - 8 * fit)));
    }
    f.action("a", L("Continue"), kGainsGoOn, true);
    return f.end(v.dark);
}
