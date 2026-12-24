// What the closed online services gave (native_extras.h), in the look of theme.h: the things for the shops and the players to
// look for on one panel, IE2's link under it. A panel is a line of the page. Included by ui.cpp only, after page_parts.h.

namespace {

// The panel of a line, framed when it is the chosen one; its title, and « in your save » once it is.
void extras_panel(const KitFrame& f, const ExtrasView& v, int line, const char* title, ImVec2 lo, ImVec2 hi) {
    const float fit = f.fit, cy = lo.y + 32 * fit, pad = 22 * fit;
    const bool on = v.line == line, hover = !v.saving && kit_zone(lo, hi, kExtrasLine + line) && !on;
    theme_panel(f.dl, lo, hi);
    if (on || hover) outline(f.dl, ImVec2(lo.x - 1, lo.y - 1), ImVec2(hi.x + 1, hi.y + 1), 0, on ? kTheme.on : kTheme.title, U(on ? 3.5f : 2), -1, U(kTheme.round_panel));
    const char* const state = v.have[line] ? L("In your save") : v.saving && on ? L("Saving...") : nullptr;
    float wide = 0;
    if (state) {
        wide = text_size(g_fonts.heavy, 19, state).x;
        kit_text(f.dl, g_fonts.heavy, 19, hi.x - pad - wide, cy, v.have[line] ? kTheme.more : kTheme.soft, state, wide + 1);
    }
    kit_text(f.dl, g_fonts.heavy, 24, lo.x + pad, cy, kTheme.title, title, hi.x - lo.x - 3 * pad - wide);
}

}  // namespace

int extras_page(Config& config, SDL_Renderer* renderer, const ExtrasView& v, const PageMouse& mouse) {
    KitFrame f(config, mouse);
    ImDrawList* const dl = f.dl;
    page_title(f, L("Bonus"));
    if (!v.ready) return f.end(v.dark);
    const float fit = f.fit, top = 96 * fit, bottom = f.H - 74 * fit, pad = 22 * fit, gap = 10 * fit;
    const float low = v.has_link ? bottom - 118 * fit : bottom;
    char text[96];

    extras_panel(f, v, 0, L("Nintendo Wi-Fi gifts"), ImVec2(f.x0, top), ImVec2(f.x1, low));
    const float middle = f.x0 + (f.x1 - f.x0) * 0.56f, head = top + 74 * fit, first = head + 26 * fit, end = low - pad;
    std::snprintf(text, sizeof text, L("%d items in the shops"), v.item_count);
    kit_text(dl, g_fonts.heavy, 19, f.x0 + pad, head, kTheme.accent, text, middle - f.x0 - 2 * pad);
    const int rows = (v.item_count + 1) / 2;
    const float w = (middle - f.x0 - 2 * pad - gap) / 2, h = (end - first + gap) / float(std::max(rows, 1));
    for (int i = 0; i < v.item_count; i++) {
        const ImVec2 lo(std::floor(f.x0 + pad + (w + gap) * float(i / rows)), std::floor(first + h * float(i % rows))), hi(lo.x + std::floor(w), std::floor(lo.y + h - gap));
        theme_box(dl, lo, hi, kTheme.round_line, kTheme.plate_top, kTheme.plate_bottom, kTheme.edge, 1);
        const float cy = (lo.y + hi.y) / 2;
        icon(dl, page_item_icon(v.items[i].kind), ImVec2(lo.x + U(26), cy), std::min(U(24), (hi.y - lo.y) * 0.6f), kTheme.title, kTheme.plate_bottom, 0);
        kit_text(dl, g_fonts.text, 20, lo.x + U(52), cy, kTheme.ink, v.items[i].name.c_str(), w - U(60));
    }

    std::snprintf(text, sizeof text, L("%d players to look for"), v.player_count + kExtraOthers);
    const float left = middle + pad / 2, wide = f.x1 - pad - left;
    kit_text(dl, g_fonts.heavy, 19, left, head, kTheme.accent, text, wide);
    constexpr int kAcross = 4;
    const float others = 34 * fit, name = 26 * fit, most = (end - others - first) / 2;
    const float side = std::floor(std::min(most - name - gap, (wide - gap * (kAcross - 1)) / kAcross)), step = (wide - side) / (kAcross - 1), line = std::min(most, side + name + 18 * fit);
    for (int i = 0; i < v.player_count; i++) {
        const ImVec2 lo(std::floor(left + step * float(i % kAcross)), std::floor(first + line * float(i / kAcross))), hi(lo.x + side, lo.y + side);
        const TeamPlayer& who = v.players[i];
        if (!who.uid) continue;
        page_face(dl, renderer, who, lo, hi, U(kTheme.round_button), 1, ImDrawFlags_RoundCornersAll);
        const float room = std::min(step, side + 2 * gap) - U(4), long_ = std::min(text_size(g_fonts.text, 18, who.name.c_str()).x, room);
        kit_text(dl, g_fonts.text, 18, (lo.x + hi.x - long_) / 2, hi.y + name / 2, kTheme.ink, who.name.c_str(), room);
    }
    std::snprintf(text, sizeof text, L("And %d others"), kExtraOthers);
    kit_text(dl, g_fonts.text, 20, left, first + 2 * line + others / 2, kTheme.soft, text, wide);

    if (v.has_link) {
        const ImVec2 lo(f.x0, low + 16 * fit), hi(f.x1, bottom);
        extras_panel(f, v, 1, L("The other version's team"), lo, hi);
        kit_text(dl, g_fonts.text, 20, f.x0 + pad, lo.y + 70 * fit, kTheme.ink, L("A mighty team will wait on the pitch of the Royal Academy, until you beat it."), f.x1 - f.x0 - 2 * pad);
    }

    if (v.saving) return f.end(v.dark);
    f.action("b", L("Back"), kExtrasBack, true);
    if (!v.have[v.line]) f.action("a", L("Add and save"), kExtrasAdd, true);
    return f.end(v.dark);
}
