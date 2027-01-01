// IE2's friendly matches won as one page (native_tally.h), in the look of theme.h: who arranges them on the left, the teams of
// the chosen one beside them. Included by ui.cpp only, after page_parts.h.

namespace {

// The best rank won against a team, in the corner of its crest.
void tally_rank(ImDrawList* dl, int rank, ImVec2 c, float half) {
    const char* const ranks[4] = {"", "B", "A", "S"};
    if (rank < 1 || rank > 3) return;
    dl->AddRectFilled(ImVec2(c.x - half - U(2), c.y - half - U(2)), ImVec2(c.x + half + U(2), c.y + half + U(2)), kTheme.ground, U(7));
    dl->AddRectFilled(ImVec2(c.x - half, c.y - half), ImVec2(c.x + half, c.y + half), rank == 3 ? kTheme.on : kTheme.more_ground, U(5));
    kit_text(dl, g_fonts.heavy, 17, c.x - half, c.y, rank == 3 ? kTheme.on_ink : IM_COL32_WHITE, ranks[rank], 2 * half, 0.5f);
}

}  // namespace

int themed_tally_page(Config& config, SDL_Renderer* renderer, const TallyView& v, const PageMouse& mouse);  // themed_tally.h

int tally_page(Config& config, SDL_Renderer* renderer, const TallyView& v, const PageMouse& mouse) {
    if (v.theme != PageTheme::None) return themed_tally_page(config, renderer, v, mouse);
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1, top = 92 * fit, bottom = f.H - 62 * fit;
    page_title(f, L("Friendly matches won"));
    if (!v.ready) return f.end(v.dark);
    char text[64];

    const float side = std::clamp(f.cw * 0.31f, 290 * fit, 400 * fit), gap = 12 * fit, h = (bottom - top + gap) / kTallyHosts;
    for (int i = 0; i < kTallyHosts; i++) {
        const TallyHost& host = v.hosts[i];
        const ImVec2 lo(x0, top + h * float(i)), hi(x0 + side, lo.y + h - gap);
        const bool on = host.known && i == v.chosen, hover = host.known && !on && kit_zone(lo, hi, kTallyHost + i);
        theme_plate(dl, lo, hi, !host.known ? Plate::Off : hover ? Plate::Hover : Plate::Normal, kTheme.round_panel);
        if (on) outline(dl, ImVec2(lo.x - 2, lo.y - 2), ImVec2(hi.x + 2, hi.y + 2), 0, kTheme.on, U(3), -1, U(kTheme.round_panel));
        const float pad = 10 * fit, face = std::min(hi.y - lo.y - 2 * pad, side * 0.3f), cy = (lo.y + hi.y) / 2;
        if (!host.known) {
            icon(dl, "lock", ImVec2(lo.x + pad + face / 2, cy), face * 0.4f, kTheme.off_ink, kTheme.plate_bottom, 0);
            kit_text(dl, g_fonts.text, 17, lo.x + 2 * pad + face, cy, kTheme.off_ink, L("Not met yet"), hi.x - lo.x - 3 * pad - face);
            continue;
        }
        page_face(dl, renderer, host.who, ImVec2(lo.x + pad, cy - face / 2), ImVec2(lo.x + pad + face, cy + face / 2), U(6), 1, ImDrawFlags_RoundCornersAll);
        const float at = lo.x + 2 * pad + face, room = hi.x - pad - at;
        kit_text(dl, g_fonts.heavy, 19, at, cy - 24 * fit, on ? kTheme.accent : kTheme.title, host.who.name.c_str(), room);
        std::snprintf(text, sizeof text, L("Beaten: %d of %d"), host.won, host.matches);
        kit_text(dl, g_fonts.text, 16, at, cy + 2 * fit, kTheme.soft, text, room);
        const float y = cy + 22 * fit, part = host.matches ? float(host.won) / float(host.matches) : 0;
        dl->AddRectFilled(ImVec2(at, y), ImVec2(at + room, y + 8 * fit), kTheme.gauge, 4 * fit);
        if (part > 0) dl->AddRectFilled(ImVec2(at, y), ImVec2(at + std::max(room * part, 8 * fit), y + 8 * fit), part >= 1 ? kTheme.on : kTheme.level, 4 * fit);
    }

    // The teams: as many columns as leaves the largest crests.
    const float left = x0 + side + 16 * fit, name = 24 * fit;
    const ImVec2 lo(left, top), hi(x1, bottom);
    theme_panel(dl, lo, hi);
    const int count = int(v.teams.size());
    if (!count) {
        kit_text(dl, g_fonts.text, 19, lo.x + 24 * fit, (lo.y + hi.y) / 2, kTheme.soft, L("Nobody has asked you for a friendly match yet."), hi.x - lo.x - 48 * fit, 0.5f);
    } else {
        const float in = 16 * fit, wide = hi.x - lo.x - 2 * in, tall = hi.y - lo.y - 2 * in;
        int columns = 1;
        float size = 0;
        for (int c = 3; c <= 8; c++) {
            const float s = std::min({wide / float(c) - 14 * fit, tall / float((count + c - 1) / c) - name - 14 * fit, 104 * fit});
            if (s > size) size = s, columns = c;
        }
        const int rows = (count + columns - 1) / columns;
        const float w = wide / float(columns), row = tall / float(rows);
        for (int i = 0; i < count; i++) {
            const TallyTeam& t = v.teams[size_t(i)];
            const ImVec2 c(lo.x + in + w * (float(i % columns) + 0.5f), lo.y + in + row * (float(i / columns) + 0.5f) - name / 2);
            const ImVec2 a(std::floor(c.x - size / 2), std::floor(c.y - size / 2)), b(a.x + std::floor(size), a.y + std::floor(size));
            theme_plate(dl, a, b, t.wins ? Plate::Normal : Plate::Off, kTheme.round_line);
            if (!t.known) {
                kit_text(dl, g_fonts.heavy, 26, a.x, c.y, kTheme.off_ink, "?", size, 0.5f);
                continue;
            }
            if (SDL_Texture* const p = kit_picture(renderer, t.crest)) dl->AddImage(as_texture_ref(p), ImVec2(a.x + 3, a.y + 3), ImVec2(b.x - 3, b.y - 3), ImVec2(0, 0), ImVec2(1, 1), faded(IM_COL32_WHITE, t.wins ? 1 : 0.35f));
            kit_text(dl, g_fonts.label, 15, c.x - w / 2 + 3 * fit, b.y + name * 0.55f, t.wins ? kTheme.title : kTheme.off_ink, t.name.c_str(), w - 6 * fit, 0.5f);
            tally_rank(dl, t.rank, ImVec2(b.x - 4 * fit, b.y - 14 * fit), std::min(U(14), size * 0.18f));
        }
    }
    f.action("b", L("Back"), kTallyBack, true);
    return f.end(v.dark);
}
