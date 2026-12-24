// The crest of the multiplayer's team as one page (native_emblem.h), in the look of theme.h: all of them, the chosen one
// large beside them with the team's name. Included by ui.cpp only, after page_parts.h.

int emblem_page(Config& config, SDL_Renderer* renderer, const EmblemView& v, const PageMouse& mouse) {
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1, top = 92 * fit, bottom = f.H - 62 * fit;
    page_title(f, L("The team's crest"));
    if (!v.ready) return f.end(v.dark);

    const float split = x1 - std::clamp(f.cw * 0.26f, 250 * fit, 340 * fit), gap = 10 * fit;
    constexpr int kLines = kEmblems / kEmblemColumns;
    const float w = (split - 14 * fit - x0 + gap) / kEmblemColumns, h = (bottom - top + gap) / kLines;
    auto draw = [&](int i, ImVec2 at, float side) {
        if (SDL_Texture* const t = kit_picture(renderer, v.crests[i]))
            dl->AddImage(as_texture_ref(t), ImVec2(std::floor(at.x - side / 2), std::floor(at.y - side / 2)), ImVec2(std::floor(at.x + side / 2), std::floor(at.y + side / 2)));
    };
    for (int i = 0; i < kEmblems; i++) {
        const ImVec2 lo(x0 + w * float(i % kEmblemColumns), top + h * float(i / kEmblemColumns)), hi(lo.x + w - gap, lo.y + h - gap);
        const bool on = i == v.chosen, hover = !v.asking && !on && kit_zone(lo, hi, kEmblemFirst + i);
        theme_plate(dl, lo, hi, hover ? Plate::Hover : Plate::Normal, kTheme.round_panel);
        draw(i, ImVec2((lo.x + hi.x) / 2, (lo.y + hi.y) / 2), std::min(w, h) - gap - 18 * fit);
        if (on) dl->AddRect(ImVec2(lo.x - U(2), lo.y - U(2)), ImVec2(hi.x + U(2), hi.y + U(2)), kTheme.on, U(kTheme.round_panel) + U(2), 0, U(3.5f));
    }

    const ImVec2 lo(split, top), hi(x1, bottom);
    const float middle = (lo.x + hi.x) / 2, pad = 16 * fit, room = hi.x - lo.x - 2 * pad, side = std::min(room, 240 * fit);
    theme_panel(dl, lo, hi);
    draw(v.chosen, ImVec2(middle, lo.y + pad + side / 2), side);
    kit_text(dl, g_fonts.label, 17, lo.x + pad, lo.y + side + 50 * fit, kTheme.soft, L("Team's name"), room, 0.5f);
    kit_text(dl, g_fonts.heavy, 26, lo.x + pad, lo.y + side + 82 * fit, kTheme.title, v.name.c_str(), room, 0.5f);
    if (v.asking) {
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(f.W, f.H), kTheme.shadow);
        kit_question(dl, v.question.empty() ? L("Use this name and this crest?") : v.question, v.yes, {kEmblemYes, kEmblemNo, -1}, ImVec2(f.W / 2, f.H / 2), f.cw);
        f.action("a", L("Confirm"), v.yes ? kEmblemYes : kEmblemNo, true);
        f.action("b", L("Cancel"), kEmblemBack, true);
        return f.end(v.dark);
    }
    const ImVec2 a(lo.x + pad, hi.y - 66 * fit), b(hi.x - pad, hi.y - pad);
    const bool hover = kit_zone(a, b, kEmblemOk);
    theme_plate(dl, a, b, hover ? Plate::Hover : Plate::Chosen, kTheme.round_button);
    kit_text(dl, g_fonts.heavy, 22, a.x, (a.y + b.y) / 2, hover ? kTheme.title : kTheme.on_ink, L("Choose"), b.x - a.x, 0.5f);
    f.action("b", L("Back"), kEmblemBack, true);
    f.action("a", L("Choose"), kEmblemOk, true);
    return f.end(v.dark);
}
