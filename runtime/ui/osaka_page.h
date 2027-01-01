// The training centre, Inabikari's or Osaka's (native_osaka.h), in the look of theme.h: the six sections with what each one
// raises, then the team with what it gained. Included by ui.cpp only, after page_parts.h.

namespace {

const char* osaka_section(int id) {
    const char* const names[kOsakaSections] = {L("Attack"), L("Defense"), L("Speed"), L("Technique"), L("Physique"), L("Mystery")};
    return names[id];
}

const char* osaka_stat(int stat) {
    const char* const names[] = {L("Kick"), L("Body"), L("Control"), L("Guard"), L("Speed"), L("Stamina"), L("Guts"), L("FP"), L("TP")};
    return names[stat];
}

// The picture of a stat, the two gauges by a heart and a star.
void osaka_icon(ImDrawList* dl, int stat, ImVec2 center, float size, ImU32 col, ImU32 cut) {
    icon(dl, stat < kOsakaFp ? kTeamStatIcons[stat] : stat == kOsakaFp ? "heart" : "star", center, size, col, cut, 0);
}

int osaka_stats(int id) { return kOsakaRaises[id].second < 0 ? 1 : 2; }
int osaka_raises(int id, int k) { return k ? kOsakaRaises[id].second : kOsakaRaises[id].first; }

void osaka_card(const KitFrame& f, const OsakaView& v, int i, ImVec2 lo, ImVec2 hi) {
    ImDrawList* const dl = f.dl;
    const OsakaView::Section& s = v.sections[size_t(i)];
    const float fit = f.fit, pad = 20 * fit, w = hi.x - lo.x, head = lo.y + 34 * fit;
    const bool on = i == v.chosen, hover = !on && kit_zone(lo, hi, kOsakaSection + i);
    const ImU32 ink = s.open ? kTheme.title : kTheme.off_ink, mark = s.open ? kTheme.accent : kTheme.off_ink;
    theme_plate(dl, lo, hi, hover ? Plate::Hover : Plate::Normal, kTheme.round_panel);
    if (on) outline(dl, lo, hi, 0, kTheme.on, U(3.5f), -1, U(kTheme.round_panel));
    kit_text(dl, g_fonts.heavy, 28, lo.x + pad, head, ink, osaka_section(s.id), w - 2 * pad - U(30));
    if (!s.open) icon(dl, "lock", ImVec2(hi.x - pad - U(10), head), U(22), kTheme.off_ink, kTheme.plate_top, 0);
    const int stats = osaka_stats(s.id);
    const float each = (w - 2 * pad) / float(stats), middle = (head + 20 * fit + hi.y) / 2, size = std::min(64 * fit, each * 0.5f);
    for (int k = 0; k < stats; k++) {
        const int stat = osaka_raises(s.id, k);
        const float x = lo.x + pad + each * float(k);
        osaka_icon(dl, stat, ImVec2(x + each / 2, middle - 14 * fit), size, mark, kTheme.plate_bottom);
        kit_text(dl, g_fonts.heavy, 20, x, middle + 38 * fit, s.open ? kTheme.ink : kTheme.off_ink, osaka_stat(stat), each - U(4), 0.5f);
    }
}

void osaka_player(ImDrawList* dl, SDL_Renderer* renderer, const OsakaView& v, const OsakaView::Player& p, ImVec2 lo, ImVec2 hi) {
    const float h = hi.y - lo.y, face = std::min(h, (hi.x - lo.x) * 0.32f), x = lo.x + face + U(12), room = hi.x - x - U(12);
    theme_plate(dl, lo, hi, Plate::Normal);
    team_face(dl, renderer, p.who, lo, ImVec2(lo.x + face, hi.y), 0, U(kTheme.round_line), ImDrawFlags_RoundCornersLeft, false, 1);
    const int stats = osaka_stats(v.section);
    kit_text(dl, g_fonts.heavy, 20, x, lo.y + h * (stats > 1 ? 0.2f : 0.3f), IM_COL32_WHITE, p.who.name.c_str(), room);
    for (int k = 0; k < stats; k++) {
        const float cy = lo.y + h * (stats > 1 ? 0.5f + 0.28f * float(k) : 0.68f);
        const bool more = p.gain[k] > 0;
        char now[16], gain[16];
        std::snprintf(now, sizeof now, "%d", p.before[k] + p.gain[k]);
        std::snprintf(gain, sizeof gain, "+%d", p.gain[k]);
        osaka_icon(dl, osaka_raises(v.section, k), ImVec2(x + U(9), cy), U(18), kTheme.accent, kTheme.plate_bottom);
        kit_text(dl, g_fonts.heavy, 20, x + U(26), cy, IM_COL32_WHITE, now, room * 0.5f - U(26), 1);
        kit_text(dl, g_fonts.heavy, 20, x + room * 0.5f, cy, more ? kTheme.more : kTheme.soft, gain, room * 0.5f, 1);
    }
}

}  // namespace

int themed_osaka_page(Config& config, SDL_Renderer* renderer, const OsakaView& v, const PageMouse& mouse);  // themed_train.h

int osaka_page(Config& config, SDL_Renderer* renderer, const OsakaView& v, const PageMouse& mouse) {
    if (v.theme != PageTheme::None) return themed_osaka_page(config, renderer, v, mouse);
    KitFrame f(config, mouse);
    ImDrawList* const dl = f.dl;
    page_title(f, v.ie1 ? L("Inabikari centre") : L("Osaka centre"));
    if (!v.ready) return f.end(v.dark);
    const float fit = f.fit, top = 96 * fit, bottom = f.H - 74 * fit, gap = 14 * fit;
    if (v.done) {
        const ImVec2 lo(f.x0, top), hi(f.x1, top + 76 * fit);
        const float cy = (lo.y + hi.y) / 2, pad = 24 * fit;
        theme_panel(dl, lo, hi);
        const float name = kit_text(dl, g_fonts.heavy, 28, lo.x + pad, cy, kTheme.title, osaka_section(v.section), f.cw * 0.4f);
        float x = lo.x + pad + name + U(40);
        for (int k = 0; k < osaka_stats(v.section); k++) {
            const int stat = osaka_raises(v.section, k);
            osaka_icon(dl, stat, ImVec2(x + U(13), cy), U(26), kTheme.accent, kTheme.panel_bottom);
            x += U(34) + kit_text(dl, g_fonts.heavy, 21, x + U(34), cy, kTheme.ink, osaka_stat(stat), f.cw * 0.22f) + U(30);
        }
        const int all = int(v.players.size()), columns = all > 6 ? 4 : 2, rows = std::max(1, (all + columns - 1) / columns);
        const float first = hi.y + gap, tall = std::min((bottom - first + gap) / float(rows), 134 * fit), w = (f.cw - gap * float(columns - 1)) / float(columns);
        for (int i = 0; i < all; i++) {
            const ImVec2 a(std::floor(f.x0 + (w + gap) * float(i % columns)), std::floor(first + tall * float(i / columns)));
            osaka_player(dl, renderer, v, v.players[size_t(i)], a, ImVec2(std::floor(a.x + w), std::floor(a.y + tall - gap)));
        }
        f.action("a", L("Continue"), kOsakaGo, true);
        return f.end(v.dark);
    }

    const int all = int(v.sections.size()), columns = 3, rows = (all + columns - 1) / columns;
    const float w = (f.cw - gap * (columns - 1)) / columns, tall = std::min((bottom - top + gap) / float(rows), 290 * fit);
    for (int i = 0; i < all; i++) {
        const ImVec2 lo(std::floor(f.x0 + (w + gap) * float(i % columns)), std::floor(top + tall * float(i / columns)));
        osaka_card(f, v, i, lo, ImVec2(std::floor(lo.x + w), std::floor(lo.y + tall - gap)));
    }
    f.action("b", L("Leave"), kOsakaBack, true);
    f.action("a", L("Train"), kOsakaGo, v.sections[size_t(v.chosen)].open);
    return f.end(v.dark);
}
