// The gallery of the title's menu (native_gallery.h), in the look of theme.h: the films as a grid with the chosen one large
// beside it, IE2's music in three lists. Included by ui.cpp only, after page_parts.h.

namespace {

void gallery_picture(ImDrawList* dl, SDL_Renderer* renderer, const GalleryView::Film& film, ImVec2 lo, ImVec2 hi, float round) {
    dl->AddRectFilled(lo, hi, kTheme.gauge, round);
    if (SDL_Texture* const t = film.seen ? kit_texture(renderer, film.picture_id, film.picture, kFilmWidth, kFilmHeight) : nullptr)
        dl->AddImageRounded(as_texture_ref(t), lo, hi, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, round);
    if (!film.seen) icon(dl, "lock", ImVec2((lo.x + hi.x) / 2, (lo.y + hi.y) / 2), (hi.y - lo.y) * 0.34f, kTheme.off_ink, kTheme.gauge, 0);
}

void gallery_films(const KitFrame& f, SDL_Renderer* renderer, const GalleryView& v, float top, float bottom) {
    ImDrawList* const dl = f.dl;
    const float fit = f.fit, gap = 10 * fit;
    const int count = int(v.films.size()), rows = (count + kFilmColumns - 1) / kFilmColumns;
    const float slim = rows > kFilmRows ? 14 * fit : 0, most = f.cw * 0.6f - slim;
    const float h = std::min((most - gap * (kFilmColumns - 1)) / kFilmColumns * 4 / 7, (bottom - top - gap * (kFilmRows - 1)) / kFilmRows), w = h * 7 / 4;
    const float side = w * kFilmColumns + gap * (kFilmColumns - 1), low = top + h * kFilmRows + gap * (kFilmRows - 1), round = U(kTheme.round_button);
    char text[48];
    for (int i = v.scroll * kFilmColumns; i < std::min(count, (v.scroll + kFilmRows) * kFilmColumns); i++) {
        const GalleryView::Film& film = v.films[size_t(i)];
        const ImVec2 lo(std::floor(f.x0 + (w + gap) * float(i % kFilmColumns)), std::floor(top + (h + gap) * float(i / kFilmColumns - v.scroll))), hi(lo.x + std::floor(w), lo.y + std::floor(h));
        const bool on = i == v.film, hover = !v.loading && kit_zone(lo, hi, kGalleryFilm + i) && !on;
        gallery_picture(dl, renderer, film, lo, hi, round);
        std::snprintf(text, sizeof text, "%d", film.number);
        const float wide = text_size(g_fonts.heavy, 16, text).x + U(14);
        dl->AddRectFilled(ImVec2(lo.x, hi.y - U(24)), ImVec2(lo.x + wide, hi.y), on ? kTheme.on : faded(kTheme.ground, 0.85f), round, ImDrawFlags_RoundCornersTopRight | ImDrawFlags_RoundCornersBottomLeft);
        kit_text(dl, g_fonts.heavy, 16, lo.x + U(7), hi.y - U(12), on ? kTheme.on_ink : film.seen ? kTheme.title : kTheme.off_ink, text, wide);
        if (on || hover) outline(dl, ImVec2(lo.x - 1, lo.y - 1), ImVec2(hi.x + 1, hi.y + 1), 0, on ? kTheme.on : kTheme.title, U(on ? 3.5f : 2), -1, round);
    }
    if (slim > 0) page_scroll(dl, f.x0 + side + slim - U(4), top, low, v.scroll, kFilmRows, rows);

    // The chosen one.
    const GalleryView::Film& film = v.films[size_t(v.film)];
    const float left = f.x0 + side + slim + 22 * fit, pad = 20 * fit, inner = left + pad, wide = f.x1 - pad - inner, tall = wide * 4 / 7;
    theme_panel(dl, ImVec2(left, top), ImVec2(f.x1, low));
    gallery_picture(dl, renderer, film, ImVec2(inner, top + pad), ImVec2(f.x1 - pad, top + pad + tall), round);
    float y = top + pad + tall + 28 * fit;
    std::snprintf(text, sizeof text, L("Video %d"), film.number);
    kit_text(dl, g_fonts.heavy, 19, inner, y, kTheme.accent, text, wide);
    y += 20 * fit;
    text_at(dl, g_fonts.heavy, 26, ImVec2(inner, y), film.seen ? kTheme.title : kTheme.off_ink, film.seen ? film.title.c_str() : "?????", wide);
    if (!film.seen) text_at(dl, g_fonts.text, 19, ImVec2(inner, y + 42 * fit), kTheme.soft, L("You will see it in the story."), wide);
}

void gallery_music(const KitFrame& f, const GalleryView& v, float top, float bottom) {
    ImDrawList* const dl = f.dl;
    const char* const names[kMusicGroups] = {L("Places"), L("Matches"), L("Scenes")};
    const float fit = f.fit, gap = 14 * fit, w = (f.x1 - f.x0 - gap * (kMusicGroups - 1)) / kMusicGroups, between = 5 * fit, list = top + 40 * fit;
    const float h = (bottom - list + between) / float(std::max({v.in_group[0], v.in_group[1], v.in_group[2], 1}));
    int song = 0;
    for (int group = 0; group < kMusicGroups; group++) {
        const float x = f.x0 + (w + gap) * float(group);
        kit_text(dl, g_fonts.heavy, 21, x + U(4), top + 14 * fit, kTheme.accent, names[group], w);
        for (int i = 0; i < v.in_group[group]; i++, song++) {
            const ImVec2 lo(std::floor(x), std::floor(list + h * float(i))), hi(std::floor(x + w), std::floor(lo.y + h - between));
            const bool on = song == v.song, plays = song == v.playing, hover = !v.loading && kit_zone(lo, hi, kGallerySong + song) && !on;
            theme_plate(dl, lo, hi, on ? Plate::Chosen : hover ? Plate::Hover : Plate::Normal, kTheme.round_line);
            const float cy = (lo.y + hi.y) / 2;
            const ImU32 ink = on ? kTheme.on_ink : plays ? kTheme.accent : kTheme.title;
            char number[8];
            std::snprintf(number, sizeof number, "%d", i + 1);
            if (plays) icon(dl, "note", ImVec2(lo.x + U(20), cy), U(18), ink, ink, 0);
            else kit_text(dl, g_fonts.heavy, 16, lo.x + U(8), cy, on ? kTheme.on_soft : kTheme.soft, number, U(24), 0.5f);
            kit_text(dl, g_fonts.text, 18, lo.x + U(42), cy, ink, v.songs[size_t(song)].c_str(), w - U(50));
        }
    }
}

}  // namespace

int themed_gallery_page(Config&, SDL_Renderer*, const GalleryView&, const PageMouse&);  // themed_gallery.h

int gallery_page(Config& config, SDL_Renderer* renderer, const GalleryView& v, const PageMouse& mouse) {
    if (v.theme != PageTheme::None) return themed_gallery_page(config, renderer, v, mouse);
    KitFrame f(config, mouse);
    const float x = page_title(f, v.has_music ? L("Gallery") : L("Videos")), head = 46 * f.fit;
    if (!v.ready) return f.end(v.dark);
    if (v.has_music) {
        const float next = page_tab(f.dl, x, head, L("Videos"), !v.music, v.music && !v.loading, kGalleryTab);
        const float end = page_tab(f.dl, next, head, L("Music"), v.music, v.music_open && !v.music && !v.loading, kGalleryTab + 1);
        if (!v.music_open) {
            icon(f.dl, "lock", ImVec2(end + U(12), head), U(18), kTheme.soft, kTheme.ground, 0);
            kit_text(f.dl, g_fonts.text, 18, end + U(30), head, kTheme.soft, L("At the end of the story"), f.x1 - end - U(30));
        }
    }
    const float top = 96 * f.fit, bottom = f.H - 62 * f.fit;
    if (v.music) gallery_music(f, v, top, bottom);
    else gallery_films(f, renderer, v, top, bottom);

    if (v.loading) {
        const char* const text = L("Loading...");
        const float wide = text_size(g_fonts.text, 20, text).x;
        kit_text(f.dl, g_fonts.text, 20, f.x1 - wide, f.action_y, kTheme.soft, text, wide + 1);
        return f.end(v.dark);
    }
    f.action("b", L("Leave"), kGalleryBack, true);
    if (v.music) f.action("a", v.song == v.playing ? L("Stop") : L("Listen"), kGallerySong + v.song, true);
    else if (v.films[size_t(v.film)].seen) f.action("a", L("Watch"), kGalleryFilm + v.film, true);
    return f.end(v.dark);
}
