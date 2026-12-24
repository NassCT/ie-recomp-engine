// The order of the shooters of a shoot-out (native_order.h), in the look of theme.h: the five of the first kicks large, the
// others under them. Two of them change places with a click on each, or one dropped on the other. Included by ui.cpp only,
// after stats_page.h.

namespace {

// A shooter: the number of the kick, the face, the name, the element, the stat of the kick and how tired.
void order_card(ImDrawList* dl, SDL_Renderer* renderer, const OrderPlayer& p, int number, ImVec2 lo, ImVec2 hi, bool focus, bool carried, bool hover) {
    const bool large = number <= kOrderFirst;
    const float w = hi.x - lo.x, h = hi.y - lo.y, round = U(kTheme.round_line);
    theme_plate(dl, lo, hi, carried ? Plate::Off : hover ? Plate::Hover : Plate::Normal);
    const float face = std::floor(large ? std::min(w - 2, h * 0.60f) : std::min(h - 2, w * 0.40f));
    const ImVec2 a(lo.x + 1, lo.y + 1), b(large ? hi.x - 1 : a.x + face, large ? a.y + face : hi.y - 1);
    if (large) {  // the colour of the element behind the whole width, the face in the middle
        TeamPlayer ground;
        ground.element = p.who.element;
        team_face(dl, renderer, ground, a, b, 0, round, ImDrawFlags_RoundCornersTop, false, carried ? 0.35f : 1.0f);
        const float x = std::floor((a.x + b.x - face) / 2);
        if (SDL_Texture* t = kit_picture(renderer, p.who)) dl->AddImage(as_texture_ref(t), ImVec2(x, a.y), ImVec2(x + face, b.y), ImVec2(0, 0), ImVec2(1, 1), faded(IM_COL32_WHITE, carried ? 0.35f : 1.0f));
    } else {
        team_face(dl, renderer, p.who, a, b, 0, round, ImDrawFlags_RoundCornersLeft, false, carried ? 0.35f : 1.0f);
    }
    char text[16];
    std::snprintf(text, sizeof text, "%d", number);
    const float tag = U(large ? 38 : 28);
    dl->AddRectFilled(lo, ImVec2(lo.x + tag, lo.y + tag), large ? kTheme.accent : kTheme.ground, round, ImDrawFlags_RoundCornersTopLeft | ImDrawFlags_RoundCornersBottomRight);
    kit_text(dl, g_fonts.heavy, large ? 25 : 18, lo.x, lo.y + tag / 2, large ? kTheme.on_ink : IM_COL32_WHITE, text, tag, 0.5f);
    const float x = large ? lo.x + U(12) : b.x + U(10), right = hi.x - U(12), room = right - x;
    const float y0 = large ? b.y : lo.y, tall = hi.y - y0, name = y0 + tall * 0.27f, line = y0 + tall * 0.60f, bar = std::floor(y0 + tall * 0.84f);
    const float mark = p.who.element ? U(large ? 28 : 24) : 0;
    if (p.who.element) team_element_icon(dl, p.who.element, ImVec2(x + mark / 2 - U(3), name), mark - U(6), kTheme.element[p.who.element], kTheme.ground);
    kit_text(dl, g_fonts.heavy, large ? 22 : 18, x + mark, name, IM_COL32_WHITE, p.who.name.c_str(), room - mark);
    if (p.kick) {
        std::snprintf(text, sizeof text, "%d", p.kick);
        const float value = text_size(g_fonts.heavy, large ? 22 : 18, text).x;
        kit_text(dl, g_fonts.text, large ? 17 : 15, x, line, kTheme.soft, L("Kick"), room - value - U(6));
        kit_text(dl, g_fonts.heavy, large ? 22 : 18, right - value, line, kTheme.accent, text, value + 1);
    }
    if (p.fp_max > 0) {
        const float share = std::clamp(float(p.fp) / float(p.fp_max), 0.0f, 1.0f), thick = U(6);
        dl->AddRectFilled(ImVec2(x, bar), ImVec2(right, bar + thick), kTheme.gauge, thick / 2);
        if (share > 0) dl->AddRectFilled(ImVec2(x, bar), ImVec2(x + std::max(thick, room * share), bar + thick), kTheme.fp, thick / 2);
    }
    if (focus || carried) outline(dl, lo, hi, kTheme.lean, carried ? IM_COL32_WHITE : kTheme.accent, U(3), -1, round);
}

}  // namespace

int order_page(Config& config, SDL_Renderer* renderer, const OrderView& v, const PageMouse& mouse) {
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1, gap = 14 * fit, pad = 18 * fit;
    if (!g_high_contrast) theme_ground(dl, ImVec2(f.W, f.H));
    const float title = kit_text(dl, g_fonts.heavy, 42, x0, 46 * fit, kTheme.title, L("Penalty shoot-out"), f.cw * 0.5f) + U(22);
    kit_text(dl, g_fonts.text, 22, x0 + title, 49 * fit, kTheme.soft, L("Choose the order of the shooters."), f.cw - title);
    const int n = int(v.players.size());
    const float top = 84 * fit, split = 408 * fit, low = f.H - 62 * fit, head = 40 * fit;
    int over = -1;
    for (const bool first : {true, false}) {
        const int from = first ? 0 : kOrderFirst, to = first ? std::min(n, kOrderFirst) : n, columns = to - from;
        if (columns <= 0) continue;
        const float a = first ? top : split + gap, b = first ? split : low;
        theme_panel(dl, ImVec2(x0, a), ImVec2(x1, b));
        kit_text(dl, g_fonts.heavy, 20, x0 + pad, a + 22 * fit, kTheme.accent, first ? L("The first five") : L("If the scores are still level"), f.cw - 2 * pad);
        const int rows = first ? 1 : (columns + 2) / 3, across = first ? columns : std::min(columns, 3);
        const float w = (f.cw - 2 * pad - gap * float(across - 1)) / float(across), h = (b - a - head - pad - gap * 0.7f * float(rows - 1)) / float(rows);
        for (int i = from; i < to; i++) {
            const int column = (i - from) % across, row = (i - from) / across;
            const ImVec2 lo(std::floor(x0 + pad + float(column) * (w + gap)), std::floor(a + head + float(row) * (h + gap * 0.7f))), hi(std::floor(lo.x + w), std::floor(lo.y + h));
            const bool hover = kit_zone(lo, hi, kOrderPick + i);
            if (hover) over = i;
            order_card(dl, renderer, v.players[size_t(i)], i + 1, lo, hi, i == v.focus && v.dark < 1, i == v.carried, hover);
        }
    }
    // Pressed on one and let go on another: they change places too. Let go beside them all: nothing changes.
    static bool held = false;
    if (v.carried >= 0 && held && !mouse.held && !mouse.lost && over != v.carried && g_kit.clicked < 0) g_kit.clicked = over < 0 ? int(kOrderBack) : kOrderPick + over;
    held = mouse.held && mouse.inside;
    if (v.carried >= 0 && held) {
        const ImVec2 lo(mouse.x - U(70), mouse.y - U(24)), hi(mouse.x + U(110), mouse.y + U(24));
        const TeamPlayer& p = v.players[size_t(v.carried)].who;
        glow(dl, lo, hi, 0, rgba(0, 0, 0, 0.55f), U(18), U(8));
        theme_plate(dl, lo, hi, Plate::Chosen);
        team_face(dl, renderer, p, lo, ImVec2(lo.x + U(48), hi.y), 0, U(kTheme.round_line), ImDrawFlags_RoundCornersLeft, false, 1);
        kit_text(dl, g_fonts.heavy, 20, lo.x + U(58), mouse.y, kTheme.on_ink, p.name.c_str(), hi.x - lo.x - U(68));
    }
    f.action("start", L("Start the shoot-out"), kOrderDone, true);
    if (v.carried >= 0) f.action("b", L("Cancel"), kOrderBack, true);
    f.action("a", v.carried >= 0 ? L("Swap") : L("Choose"), kOrderPick + v.focus, true);
    return f.end(v.dark);
}
