// The players a search found as one page (native_scout.h), in the look of theme.h: each with what they ask for, and the
// whole sheet of the one shown. Included by ui.cpp only, after train_page.h.

namespace {

void scout_player(ImDrawList* dl, SDL_Renderer* renderer, const ScoutView& v, int i, ImVec2 lo, ImVec2 hi, bool free) {
    const ScoutPlayer& p = v.players[i];
    const bool on = v.line == i, off = p.why == ScoutWhy::Member, hover = free && kit_zone(lo, hi, (on ? kScoutTake : kScoutLook) + i);
    const float h = hi.y - lo.y, cy = (lo.y + hi.y) / 2, face = lo.x + std::min(h * 1.05f, (hi.x - lo.x) * 0.3f), light = off ? 0.45f : 1.0f;
    theme_plate(dl, lo, hi, on ? Plate::Chosen : off ? Plate::Off : hover ? Plate::Hover : Plate::Normal);
    page_face(dl, renderer, p.who, ImVec2(lo.x + 1, lo.y + 1), ImVec2(face, hi.y - 1), U(kTheme.round_line), light);
    const ImU32 ink = faded(on ? kTheme.on_ink : kTheme.title, light), soft = on ? kTheme.on_soft : kTheme.soft;
    const float x = face + U(14), right = hi.x - U(16), price = (right - x) * 0.34f, name = right - x - price - U(8);
    char text[64];
    kit_text(dl, g_fonts.heavy, 21, x, cy - h * 0.16f, ink, p.who.name.c_str(), name);
    std::snprintf(text, sizeof text, "%s  ·  %s %d", kit_position(p.who.position, false), L("Lv."), p.who.level);
    kit_text(dl, g_fonts.label, 15, x, cy + h * 0.2f, soft, text, name);
    if (off) {
        kit_text(dl, g_fonts.label, 14, right - price, cy, soft, L("In the team"), price, 1);
        return;
    }
    std::snprintf(text, sizeof text, "%d", p.price);
    kit_text(dl, g_fonts.heavy, 23, right - price, cy, p.why == ScoutWhy::Points ? (on ? kTheme.less_ground : kTheme.less) : ink, text, price, 1);
}

// The one shown: the portrait, then the gauges, the stats, the techniques and what the game says of them.
void scout_sheet(const KitFrame& f, SDL_Renderer* renderer, const ScoutView& v, ImVec2 lo, ImVec2 hi) {
    ImDrawList* const dl = f.dl;
    const TeamView& s = v.sheet;
    const TeamPlayer& p = s.chosen;
    theme_panel(dl, lo, hi);
    if (!p.uid) return;
    const float w = hi.x - lo.x, h = hi.y - lo.y, pad = 22 * f.fit, head = h * 0.4f, picture = std::min(w * 0.36f, head * 1.05f);
    page_portrait(dl, renderer, p, lo, ImVec2(lo.x + picture, lo.y + head), 20 * f.fit, U(kTheme.round_panel));
    float x = lo.x + picture + U(10), y = lo.y + head * 0.2f;
    const float right = hi.x - pad;
    char text[64];
    kit_text(dl, g_fonts.heavy, 28, x, y, kTheme.title, s.full_name.empty() ? p.name.c_str() : s.full_name.c_str(), right - x);
    y = lo.y + head * 0.42f;
    float at = x;
    if (p.element >= 1 && p.element <= 4) team_element_icon(dl, p.element, ImVec2(at + U(11), y), U(24), kTheme.element[p.element], kTheme.panel_top), at += U(32);
    at += kit_text(dl, g_fonts.label, 18, at, y, kKitPosition[std::clamp(p.position, 0, 4)], kit_position(p.position, true), (right - at) * 0.6f) + U(16);
    std::snprintf(text, sizeof text, L("Level %d"), p.level);
    kit_text(dl, g_fonts.heavy, 18, at, y, kTheme.title, text, right - at);
    kit_text(dl, g_fonts.label, 16, x, lo.y + head * 0.61f, kTheme.soft, v.from.c_str(), right - x);
    for (int i = 0; i < 2; i++) {
        const float each = (right - x) / 2, gx = x + each * float(i);
        std::snprintf(text, sizeof text, "%d", i ? s.tp_max : s.fp_max);
        const float used = kit_text(dl, g_fonts.label, 16, gx, lo.y + head * 0.82f, i ? kTheme.tp : kTheme.fp, i ? L("TP") : L("FP"), each * 0.4f) + U(8);
        kit_text(dl, g_fonts.heavy, 22, gx + used, lo.y + head * 0.82f, kTheme.title, text, each - used - U(8));
    }

    const float top = lo.y + head + 14 * f.fit, foot = std::max(64 * f.fit, U(58)), end = hi.y - foot, step = (end - top) / 7, middle = lo.x + w * 0.5f, number = U(34);
    for (int i = 0; i < 7; i++) {
        const float cy = top + step * (float(i) + 0.5f), left = lo.x + pad, name = (middle - left) * 0.42f, gx = left + name;
        kit_text(dl, g_fonts.label, 16, left, cy, kTheme.soft, kit_stat(i), name - U(6));
        std::snprintf(text, sizeof text, "%d", s.stats[i]);
        page_gauge(dl, ImVec2(gx, cy - U(4)), middle - U(10) - number - gx, U(8), s.stats[i], 0, 99, kTheme.level);
        kit_text(dl, g_fonts.heavy, 18, middle - number, cy, kTheme.title, text, number, 1);
    }
    const int lines = std::min(int(s.techniques.size()) + s.unknown, 6);
    const float tx = middle + 28 * f.fit, line = std::min(step * 7 / std::max(lines, 4), U(40));
    for (int i = 0; i < lines; i++) {
        const float cy = top + line * (float(i) + 0.5f);
        if (i < int(s.techniques.size())) team_technique(dl, s.techniques[size_t(i)], tx, cy, right - tx, 17);
        else kit_text(dl, g_fonts.bold, 17, tx + U(25), cy, kTheme.off_ink, L("To learn"), right - tx - U(25));
    }
    dl->PushClipRect(ImVec2(lo.x, end), hi, true);
    text_at(dl, g_fonts.text, 16, ImVec2(lo.x + pad, end + 6 * f.fit), kTheme.ink, s.profile.c_str(), w - 2 * pad);
    dl->PopClipRect();
}

}  // namespace

int themed_scout_page(Config& config, SDL_Renderer* renderer, const ScoutView& v, const PageMouse& mouse);  // themed_scout.h

int scout_page(Config& config, SDL_Renderer* renderer, const ScoutView& v, const PageMouse& mouse) {
    if (v.theme != PageTheme::None) return themed_scout_page(config, renderer, v, mouse);
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1, gap = 10 * fit;
    page_title(f, !v.ready ? "" : v.transfer ? L("Transfers") : L("Recruitment"));
    if (!v.ready) return f.end(v.dark);
    char text[256];
    const float room = f.cw * 0.5f;
    std::snprintf(text, sizeof text, "%d", v.points);
    const float number = std::min(text_size(g_fonts.heavy, 28, text).x + U(2), room * 0.5f);
    kit_text(dl, g_fonts.heavy, 28, x1 - number, 46 * fit, kTheme.title, text, number, 1);
    kit_text(dl, g_fonts.label, 18, x1 - room, 48 * fit, kTheme.soft, v.points_word.c_str(), room - number - U(12), 1);

    const bool list = v.mode == ScoutMode::List;
    const float top = 88 * fit, bottom = f.H - 62 * fit, split = x0 + f.cw * 0.4f, row = (bottom - top + gap) / kScoutPlayers;
    for (int i = 0; i < v.count; i++) scout_player(dl, renderer, v, i, ImVec2(x0, top + row * float(i)), ImVec2(split - gap, top + row * float(i + 1) - gap), list && !v.ending);
    if (v.count) scout_sheet(f, renderer, v, ImVec2(split + gap, top), ImVec2(x1, bottom));
    else kit_text(dl, g_fonts.text, 22, x0, (top + bottom) / 2, kTheme.soft, L("Nobody was found."), f.cw, 0.5f);

    if (v.ending) return f.end(v.dark);
    const ScoutPlayer& p = v.players[v.line];
    f.action("b", list ? L("Leave") : L("Back"), kScoutBack, true);
    if (list) {
        f.action("a", L("Recruit"), kScoutOk, v.count && p.why == ScoutWhy::Fine);
        f.action("y", L("Find others"), kScoutAgain, true);
        f.action("x", L("Change the search"), kScoutChange, true);
        const char* const why = !v.count ? "" : p.why == ScoutWhy::Member ? L("Already in the team") : p.why == ScoutWhy::Points ? L("Not enough points") : "";
        kit_text(dl, g_fonts.label, 16, x0, f.action_y, kTheme.less, why, std::max(f.right - x0, U(1)));
    } else {
        if (v.mode == ScoutMode::Sure) std::snprintf(text, sizeof text, L("Recruit %s for %d?"), p.who.name.c_str(), p.price);
        else std::snprintf(text, sizeof text, "%s", L("Find other players? These ones will no longer be on the list."));
        const int before = g_kit.clicked;
        kit_question(dl, text, v.yes, {.yes = kScoutYes, .no = kScoutNo}, ImVec2(f.W / 2, (top + bottom) / 2), f.cw);
        if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kScoutBack;
    }
    return f.end(v.dark);
}
