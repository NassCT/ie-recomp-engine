// The title's menu as one page (native_title.h), in the look of theme.h: the game's own picture and logo, and the lines in
// the middle, on a shadow that leaves the sides as they are. Included by ui.cpp only, after page_parts.h.

namespace {

// What is in the save, under « Continue ».
void title_save(ImDrawList* dl, SDL_Renderer* renderer, const SaveCard& c, ImVec2 lo, ImVec2 hi, float fit) {
    dl->AddRectFilled(lo, hi, kTheme.ground, U(kTheme.round_button));
    theme_plate(dl, lo, hi, Plate::Normal, kTheme.round_button);
    const float in = 18 * fit, x = lo.x + in, side = 58 * fit, gap = 8 * fit;
    const float faces = hi.x - in - side * kSaveFaces - gap * (kSaveFaces - 1), w = faces - x - gap;
    for (int i = 0; i < kSaveFaces; i++) {
        const ImVec2 a(faces + (side + gap) * float(i), lo.y + 14 * fit), b(a.x + side, a.y + side);
        if (c.faces[i].uid) page_face(dl, renderer, c.faces[i], a, b, U(kTheme.round_button), 1, ImDrawFlags_RoundCornersAll);
    }
    char text[96];
    kit_text(dl, g_fonts.heavy, 24, x, lo.y + 28 * fit, kTheme.title, c.player.c_str(), w);
    std::snprintf(text, sizeof text, L("Chapter %d"), std::min(c.chapter, 10));
    kit_text(dl, g_fonts.text, 20, x, lo.y + 61 * fit, kTheme.ink, text, w);
    std::snprintf(text, sizeof text, L("%d h %02d of play"), c.hours, c.minutes);
    const float played = text_size(g_fonts.text, 20, text).x;
    kit_text(dl, g_fonts.text, 20, hi.x - in - played, lo.y + 95 * fit, kTheme.ink, text, played + 1);
    std::snprintf(text, sizeof text, L("Team level %d · %d players"), c.level, c.members);
    kit_text(dl, g_fonts.text, 20, x, lo.y + 95 * fit, kTheme.ink, text, hi.x - in - played - gap - x);
}

// A wide ellipse, darker towards its middle: one mesh, each point of the window is drawn once (phones).
void title_shade(ImDrawList* dl, ImVec2 at, ImVec2 size) {
    constexpr int kBands = 15, kSides = 64;
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    dl->PrimReserve(kBands * kSides * 6, (kBands + 1) * kSides);
    const unsigned first = dl->_VtxCurrentIdx;
    for (int band = 0; band <= kBands; band++) {
        const float in = float(band) / kBands;  // 0: the edge, 1: the middle
        const ImU32 col = faded(kTheme.ground, 1 - std::pow(0.976f, 60 * in));
        for (int i = 0; i < kSides; i++) {
            const float turn = 2 * IM_PI * float(i) / kSides;
            dl->PrimWriteVtx(ImVec2(at.x + std::cos(turn) * size.x * (1 - in), at.y + std::sin(turn) * size.y * (1 - in)), uv, col);
        }
    }
    for (int band = 0; band < kBands; band++)
        for (int i = 0; i < kSides; i++) {
            const unsigned a = first + unsigned(band * kSides + i), b = first + unsigned(band * kSides + (i + 1) % kSides);
            for (const unsigned corner : {a, b, b + kSides, a, b + kSides, a + kSides}) dl->PrimWriteIdx(ImDrawIdx(corner));
        }
}

}  // namespace

int title_page(Config& config, SDL_Renderer* renderer, const TitleView& v, const PageMouse& mouse) {
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, middle = f.W / 2;
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(f.W, f.H), kTheme.ground);
    if (!v.ready) return f.end(v.dark);

    if (SDL_Texture* const t = g_high_contrast ? nullptr : kit_texture(renderer, v.ground_id, v.ground, kTitleWidth, kTitleHeight)) {
        const float scale = std::max(f.W / kTitleWidth, f.H / kTitleHeight), w = kTitleWidth * scale, h = kTitleHeight * scale;
        dl->AddImage(as_texture_ref(t), ImVec2((f.W - w) / 2, (f.H - h) / 2), ImVec2((f.W + w) / 2, (f.H + h) / 2));
        title_shade(dl, ImVec2(middle, f.H * 0.62f), ImVec2(760 * fit, 560 * fit));
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(f.W, f.H), faded(kTheme.ground, 0.25f));
    }

    const float wide = 666 * fit, x0 = std::floor(middle - wide / 2), x1 = x0 + wide, gap = 14 * fit, h = 66 * fit;
    const float card = v.any ? 137 * fit : 0, all = h * float(v.count) + card + gap * float(v.count - 1);
    const float top = std::floor(std::max(192 * fit, 410 * fit - all / 2));
    if (SDL_Texture* const t = kit_texture(renderer, v.logo_id, v.logo, kTitleWidth, kTitleHeight)) {
        const float shape = (v.logo_bottom - v.logo_top) * 0.75f;  // its height for its width
        const float tall = std::min(top - 44 * fit, 420 * fit * shape), w = tall / shape;
        const float y = std::floor((top - tall) / 2 + 4 * fit);
        dl->AddImage(as_texture_ref(t), ImVec2(middle - w / 2, y), ImVec2(middle + w / 2, y + tall), ImVec2(0, v.logo_top), ImVec2(1, v.logo_bottom));
    }

    float next = top;
    for (int i = 0; i < v.count; i++) {
        const bool with_card = v.any && v.rows[i] == TitleRow::Continue;
        const ImVec2 lo(x0, std::floor(next)), hi(x1, lo.y + h + (with_card ? card : 0));
        next = hi.y + gap;
        const bool on = i == v.cursor, hover = !on && !v.going && kit_zone(lo, hi, kTitleRow + i);
        if (on && !v.going) kit_zone(lo, hi, kTitleRow + i);
        theme_plate(dl, lo, hi, on ? Plate::Chosen : hover ? Plate::Hover : Plate::Normal);
        const char* label = "";
        switch (v.rows[i]) {
            case TitleRow::Continue: label = L("Continue"); break;
            case TitleRow::New: label = L("New game"); break;
            case TitleRow::Multiplayer: label = L("Multiplayer"); break;
            case TitleRow::Videos: label = v.gallery ? L("Gallery") : L("Videos"); break;
        }
        const float in = 24 * fit, cy = lo.y + h / 2;
        kit_text(dl, g_fonts.heavy, 26, lo.x + in, cy, on ? kTheme.on_ink : kTheme.title, label, wide * 0.6f);
        if (on && v.going) kit_text(dl, g_fonts.text, 20, lo.x + wide * 0.6f, cy, kTheme.on_soft, L("Loading..."), wide * 0.4f - in, 1.0f);
        if (with_card) title_save(dl, renderer, v.save, ImVec2(lo.x + 14 * fit, lo.y + h), ImVec2(hi.x - 14 * fit, hi.y - 14 * fit), fit);
    }

    if (!v.going) f.action("a", L("Open"), kTitleRow + v.cursor, true);
    return f.end(v.dark);
}
