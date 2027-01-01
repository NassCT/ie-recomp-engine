// The gallery of the title in the looks of themes.h, over the same view and with the same areas as gallery_page.h: the films
// as a grid with the chosen one beside it, IE2's music in three lists. Included by ui.cpp only, after themed_parts.h.

namespace {

void themed_film(const Big& b, SDL_Renderer* renderer, const GalleryView::Film& film, float x, float y, float w, float h) {
    const float round = b.orange ? 0 : 6;
    b.box(x, y, w, h, b.orange ? kEmberDeep : b.look.tile, round);
    SDL_Texture* const t = film.seen ? kit_texture(renderer, film.picture_id, film.picture, kFilmWidth, kFilmHeight) : nullptr;
    if (t) b.dl->AddImageRounded(as_texture_ref(t), b.at(x, y), b.at(x + w, y + h), ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, round * b.s);
    if (!film.seen) b.mark("lock", x + w / 2, y + h / 2, h * 0.36f, b.look.off, b.orange ? kEmberDeep : b.look.tile);
}

void themed_films(const Big& b, SDL_Renderer* renderer, const GalleryView& v, float top) {
    const bool orange = b.orange;
    constexpr float x = 44, gap = 10, h = 90, w = h * 7 / 4;
    const int count = int(v.films.size()), rows = (count + kFilmColumns - 1) / kFilmColumns;
    char text[48];
    for (int i = v.scroll * kFilmColumns; i < std::min(count, (v.scroll + kFilmRows) * kFilmColumns); i++) {
        const GalleryView::Film& film = v.films[size_t(i)];
        const float fx = x + (w + gap) * float(i % kFilmColumns), fy = top + (h + gap) * float(i / kFilmColumns - v.scroll);
        const bool on = i == v.film, hover = !v.loading && b.zone(fx, fy, w, h, kGalleryFilm + i) && !on;
        themed_film(b, renderer, film, fx, fy, w, h);
        std::snprintf(text, sizeof text, "%d", film.number);
        const float css = orange ? 24 : 18, wide = b.wide(css, text, Say::Bold) + 14;
        b.box(fx, fy + h - 26, wide, 26, on ? b.look.chosen : rgba(8, 14, 34, 0.8f), orange ? 0 : 6);
        b.say(fx, fy + h - 13, css, film.seen || on ? IM_COL32_WHITE : rgba(255, 255, 255, 0.6f), text, wide, 0.5f, Say::Bold);
        if (on || hover) b.frame(fx - 2, fy - 2, w + 4, h + 4, on ? 4 : 2, on ? b.look.chosen_edge : orange ? IM_COL32_WHITE : b.look.accent, orange ? 0 : 7);
    }
    const float side = x + (w + gap) * kFilmColumns, high = (h + gap) * kFilmRows - gap;
    big_scroll(b, side - 2, top, high, v.scroll, kFilmRows, rows, !v.loading);

    // The chosen one.
    const GalleryView::Film& film = v.films[size_t(v.film)];
    const float left = side + 22, wide = 1236 - left, pad = 20, room = wide - 2 * pad, tall = room * 4 / 7;
    big_card(b, left, top, wide, high);
    themed_film(b, renderer, film, left + pad, top + pad, room, tall);
    const float y = top + pad + tall;
    std::snprintf(text, sizeof text, L("Video %d"), film.number);
    b.say(left + pad, y + 30, orange ? 24 : 20, big_heading(b), text, room, 0, Say::Bold);
    const int used = b.lines(left + pad, y + 64, orange ? 24 : 28, 32, film.seen ? big_strong(b) : b.look.off, film.seen ? on_one_line(film.title) : "?????", room, 3, 0, orange ? Say::Plain : Say::Bold);
    if (!film.seen) b.lines(left + pad, y + 64 + 36 * float(used), orange ? 24 : 21, 28, big_quiet(b), L("You will see it in the story."), room, 2);
}

void themed_music(const Big& b, const GalleryView& v, float top, float bottom) {
    const bool orange = b.orange;
    const char* const names[kMusicGroups] = {L("Places"), L("Matches"), L("Scenes")};
    constexpr float x = 40, gap = 10, w = (1200 - gap * (kMusicGroups - 1)) / kMusicGroups, between = 4;
    const float list = top + 36, h = (bottom - list + between) / float(std::max({v.in_group[0], v.in_group[1], v.in_group[2], 1}));
    int song = 0;
    for (int group = 0; group < kMusicGroups; group++) {
        const float cx = x + (w + gap) * float(group);
        b.say(cx + 4, top + 14, orange ? 24 : 22, orange ? b.look.title : b.look.accent, names[group], w - 8, 0, Say::Bold);
        for (int i = 0; i < v.in_group[group] && size_t(song) < v.songs.size(); i++, song++) {
            const float cy = list + h * float(i), middle = cy + (h - between) / 2;
            const bool on = song == v.song, plays = song == v.playing, hover = !v.loading && b.zone(cx, cy, w, h - between, kGallerySong + song) && !on;
            b.box(cx, cy, w, h - between, on ? b.look.chosen : hover ? b.look.card_lit : orange ? b.look.row : faded(b.look.border, 0.65f), orange ? 0 : 5);
            if (on) b.frame(cx, cy, w, h - between, 2, b.look.chosen_edge, orange ? 0 : 5);
            const ImU32 ink = orange ? IM_COL32_WHITE : on ? b.look.on_ink : plays ? b.look.accent : b.look.ink;
            if (plays) b.mark("note", cx + 20, middle, 20, ink, 0);
            else b.say(cx + 4, middle, orange ? 24 : 17, orange ? kEmberSoft : on ? ink : b.look.soft, std::to_string(i + 1), 32, 0.5f, Say::Bold);
            b.say(cx + 38, middle, orange ? 24 : 19, ink, v.songs[size_t(song)], w - 44);
        }
    }
}

}  // namespace

int themed_gallery_page(Config& config, SDL_Renderer* renderer, const GalleryView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(v.has_music ? L("Gallery") : L("Videos"), v.music ? "note" : "film");
    if (!v.ready || size_t(v.film) >= v.films.size()) return b.end(v.dark);
    if (v.has_music) {
        big_tab(b, 44, 90, 220, 38, L("Videos"), !v.music, v.music && !v.loading, kGalleryTab);
        big_tab(b, 272, 90, 220, 38, L("Music"), v.music, v.music_open && !v.music && !v.loading, kGalleryTab + 1);
        if (!v.music_open) {
            b.mark("lock", 518, 109, 20, big_quiet(b), 0);
            b.say(538, 109, b.orange ? 24 : 20, b.orange ? kEmberSoft : b.look.soft, L("At the end of the story"), 690);
        }
    }
    const float top = v.has_music ? 138 : 110;
    if (v.music) themed_music(b, v, top, 624);
    else themed_films(b, renderer, v, top);

    if (v.loading) {
        b.say(844, 666, b.orange ? 24 : 22, b.orange ? kEmberSoft : b.look.soft, L("Loading..."), 392, 1);
        return b.end(v.dark);
    }
    b.action("b", L("Leave"), kGalleryBack);
    if (v.music) b.action("a", v.song == v.playing ? L("Stop") : L("Listen"), kGallerySong + v.song);
    else if (v.films[size_t(v.film)].seen) b.action("a", L("Watch"), kGalleryFilm + v.film);
    return b.end(v.dark);
}
