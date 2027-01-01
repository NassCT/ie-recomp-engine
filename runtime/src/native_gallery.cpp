// The page of the gallery (native_gallery.h). Under it go on the scenes of the cartridge: the films (0x19, overlay 3 of both
// games) and, for IE2, the menu of the two (0x24, overlay 24) and the music (0x25, overlay 22). The page puts their cursor on
// what is chosen and presses A. docs/features/NATIVE-SCREENS.md.
#include <ntr/native_gallery.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include <ntr/savedata.h>

#include "native_game.h"
#include "save_summary.h"
#include "team_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

// The scenes, by their functions.
constexpr uint32_t kFilms = per_game(0x0211DBC0u, 0x02121740u), kMenu = kIe1 ? 0 : moved(0x0216A150u), kMusic = kIe1 ? 0 : moved(0x0216AFF0u);

// The films: where the scene is (4: it takes the buttons, 5 to 7: it plays one, 8 and 9: it leaves), the cursor among the
// eight shown (0 to 3 above, 4 to 7 below), how far they are turned, which ones were seen.
constexpr uint32_t kState = 8, kSpot = kIe1 ? 0xAA8 : 0x1208, kTurned = kIe1 ? 0xAAC : 0x120C, kSeen = kIe1 ? 0xAB4 : 0x1214;
constexpr uint32_t kReady = 4, kPlaying = 6, kPlayed = 7, kLeaves = 8;
constexpr int kAcross = kIe1 ? 11 : 19, kCount = 2 * kAcross;  // films in each of its two rows
constexpr size_t kFilmLine = 0x72, kFilmTitle = 0x42;

// The menu: the same, its line (2 the films, 3 the music).
constexpr uint32_t kMenuState = 0x50, kMenuLine = 0x54, kMenuReady = 5, kMenuFilms = 2, kMenuMusic = 3;

// The music: the same (9: it is silent, 10: it plays), the cursor and its number, the tab, what plays (a hundred a tab, -1:
// nothing), the frames before it can be changed.
constexpr uint32_t kMusicState = 0x4C, kNumber = 0x50, kColumn = 0x54, kRow = 0x58, kTab = 0x5C, kNow = 0x68, kHeld = 0x6C;
constexpr uint32_t kSilent = 9, kSounds = 10, kMusicLeaves = 11;
constexpr int kInGroup[kMusicGroups] = {13, 11, 15};
constexpr size_t kSongLine = 0x90, kSongTitle = 0x10;
constexpr int kMusicFrom = 11;  // the chapter of the save's summary: the end of the story

constexpr const char* kFilmPictures = "/data_iz/pic2d/menu/" NTR_LANGUAGE "/menu_MovieViewSub.SPF_";
constexpr uint32_t kSoundMove = 8, kSoundRefused = 4;

enum class To : uint8_t { Here, Films, Music, Title };

struct State {  // of the page: nothing of the game
    GalleryView view;
    std::vector<int> number_of;  // by the film's place on the page, its number in the cartridge's list
    int frames = 0, leaving = 0, waited = 0;
    To to = To::Here;                    // where the player goes, through the menu for IE2
    bool between = false;                // no scene for a moment, on the way to another one of the page's
    int song = -1;                       // asked for
} g;

uint32_t scene_of(uint32_t table) {
    const uint32_t object = table ? scene_object_of(0) : 0;
    return valid(object) && rd32(object) == table ? object : 0;
}

bool plays_film(uint32_t films) {
    const uint32_t now = rd32(films + kState);
    return now == kPlaying || now == kPlayed;
}

void read_lists() {
    GalleryView& v = g.view;
    std::vector<std::pair<int, int>> order;  // the film's number, its place in the list
    for (int i = 0; i < kCount; i++)
        if (const std::optional<Line> l = cartridge_line("/data_iz/logic/" NTR_LANGUAGE "/movie_view.dat", kFilmLine, size_t(i))) order.push_back({l->u16(0), i});
    std::sort(order.begin(), order.end());
    for (const auto& [number, i] : order) {
        GalleryView::Film film;
        film.number = number;
        film.title = cartridge_line("/data_iz/logic/" NTR_LANGUAGE "/movie_view.dat", kFilmLine, size_t(i))->text(kFilmTitle, kFilmLine - kFilmTitle);
        v.films.push_back(std::move(film));
        g.number_of.push_back(i);
    }
    v.has_music = !kIe1;
    if (kIe1) return;
    for (int group = 0; group < kMusicGroups; group++)
        for (int i = 0; i < kInGroup[group]; i++)
            if (const std::optional<Line> l = cartridge_line("/data_iz/logic/" NTR_LANGUAGE "/bgm_collection.bin", kSongLine, v.songs.size())) {
                v.songs.push_back(l->text(kSongTitle, kSongLine - kSongTitle));
                v.in_group[group]++;
            }
    constexpr size_t kSummaryAt = 0x40;
    const std::vector<uint8_t>& file = card_save_data();
    v.music_open = file.size() > kSummaryAt + 0x20 && save::Summary(file.data() + kSummaryAt).chapter() >= kMusicFrom;
}

// A picture a frame: each takes some milliseconds.
void read_a_picture() {
    static GalleryView::Film kept[kCount];
    for (size_t i = 0; i < g.view.films.size(); i++) {
        GalleryView::Film& film = g.view.films[i];
        if (!film.seen || film.picture) continue;
        GalleryView::Film& known = kept[g.number_of[i]];
        const bool fresh = !known.picture_id;
        if (fresh) {
            char name[24];
            std::snprintf(name, sizeof name, "MVUP_E%02d.PAC", film.number);
            std::vector<uint16_t> picture = archive_picture(kFilmPictures, name, 14, true);
            known.picture_id = 1;  // not there: not asked for again
            if (picture.size() == size_t(112 * 64)) known.picture = enlarge_screen(std::move(picture), known.picture_id, true, 112, 64);
        }
        film.picture_id = known.picture_id, film.picture = known.picture;
        if (fresh) return;
    }
}

void show_film() {
    GalleryView& v = g.view;
    const int row = v.film / kFilmColumns, most = std::max(0, (int(v.films.size()) + kFilmColumns - 1) / kFilmColumns - kFilmRows);
    v.scroll = std::clamp(v.scroll, std::max(0, row - kFilmRows + 1), std::min(row, most));
}

void start() {
    if (g.view.ready) return;
    read_lists();
    if (g.view.films.empty()) return;  // not the cartridge the page knows: the DS screen
    g.view.ready = g.view.loading = true;
}

int group_of(int song, int& first) {
    first = 0;
    int group = 0;
    while (group < kMusicGroups - 1 && song >= first + g.view.in_group[group]) first += g.view.in_group[group++];
    return group;
}

uint16_t films_frame(const Game& game, uint32_t object, const PageInput& in) {
    using enum team::Key;
    GalleryView& v = g.view;
    v.music = false, v.playing = -1;
    const uint32_t now = rd32(object + kState);
    if (now < kReady) {  // it opens, or a film ends
        if (g.leaving) g.frames = 0;
        g.leaving = 0, g.waited = 0, v.loading = true;
        return 0;
    }
    if (now != kReady) {  // to a film or out; to the music the page stays
        v.loading = true;
        if (now < kLeaves || g.to != To::Music) g.leaving = g.leaving ? std::max(g.leaving - 1, 1) : kFadeFrames;
        g.between = now >= kLeaves && g.to != To::Here;
        return 0;
    }
    if (v.loading) {
        for (size_t i = 0; i < v.films.size(); i++) v.films[i].seen = rd8(object + kSeen + uint32_t(g.number_of[i]));
        const uint32_t spot = rd32(object + kSpot);
        const int at = int((rd32(object + kTurned) + spot % 4) % uint32_t(kAcross)) + (spot >= 4 ? kAcross : 0);
        for (size_t i = 0; i < g.number_of.size(); i++)
            if (g.number_of[i] == at) v.film = int(i);
        show_film();
    }
    v.loading = false;
    g.to = To::Here, g.between = false;
    read_a_picture();

    const int count = int(v.films.size()), clicked = in.area - kGalleryFilm;
    const int step = in.repeated & kLeft ? -1 : in.repeated & kRight ? 1 : in.repeated & kUp ? -kFilmColumns : in.repeated & kDown ? kFilmColumns : 0;
    if (v.music_open && (in.area == kGalleryTab + 1 || in.pressed & (kL | kR))) {
        g.to = To::Music;
        return kB;  // through its menu
    }
    if (in.pressed & kB || in.area == kGalleryBack) {
        g.to = To::Title;
        title_returns();
        return kB;
    }
    if (in.area == kPagePrevious || in.area == kPageNext) {
        const int most = std::max(0, (count + kFilmColumns - 1) / kFilmColumns - kFilmRows);
        v.scroll = std::clamp(v.scroll + (in.area == kPageNext ? 1 : -1), 0, most);
        return 0;
    }
    if (step) {
        const int to = v.film + step;
        if (to >= 0 && (to < count || (step == kFilmColumns && v.film / kFilmColumns < (count - 1) / kFilmColumns))) {
            v.film = std::min(to, count - 1);
            sound(game, kSoundMove);
        }
        show_film();
        return 0;
    }
    if (clicked >= 0 && clicked < count) v.film = clicked;
    else if (!(in.pressed & kA)) return 0;
    if (!v.films[size_t(v.film)].seen) {
        sound(game, kSoundRefused);
        return 0;
    }
    const int at = g.number_of[size_t(v.film)];
    wr32(object + kSpot, at >= kAcross ? 4u : 0u);
    wr32(object + kTurned, uint32_t(at % kAcross));
    return kA;
}

uint16_t menu_frame(uint32_t object) {
    using enum team::Key;
    GalleryView& v = g.view;
    v.loading = true, v.playing = -1;
    if (rd8(object + kMenuState) != kMenuReady) {
        g.waited = 0;
        g.between = g.to != To::Title;
        return 0;
    }
    if (g.waited++ % 4) return 0;
    if (g.to == To::Title) return kB;
    v.music = g.to == To::Music;
    wr32(object + kMenuLine, v.music ? kMenuMusic : kMenuFilms);
    return kA;
}

uint16_t music_frame(const Game& game, uint32_t object, const PageInput& in) {
    using enum team::Key;
    GalleryView& v = g.view;
    const uint32_t now = rd8(object + kMusicState);
    v.music = true;
    if (now >= kMusicLeaves) {
        v.loading = true, v.playing = -1;
        if (g.to == To::Title) g.leaving = g.leaving ? std::max(g.leaving - 1, 1) : kFadeFrames;
        g.between = true;
        return 0;
    }
    if (now != kSilent && now != kSounds) return 0;  // it opens, or goes from one to the other
    if (v.loading) g.to = To::Here, g.between = v.loading = false, g.song = -1, g.waited = 0;
    const int plays = int32_t(rd32(object + kNow)), count = int(v.songs.size());
    v.playing = -1;
    if (now == kSounds && plays >= 0 && plays / 100 < kMusicGroups) {
        v.playing = plays % 100;
        for (int group = 0; group < plays / 100; group++) v.playing += v.in_group[group];
    }
    const bool can = !(now == kSounds && int32_t(rd32(object + kHeld)) > 0);  // it takes nothing just after it starts
    if (g.to != To::Here) return can && g.waited++ % 4 == 0 ? uint16_t(kB) : uint16_t(0);  // one stops the music, the next leaves

    int first = 0;
    const int group = group_of(v.song, first), clicked = in.area - kGallerySong;
    if (in.area == kGalleryTab || in.pressed & (kL | kR)) {
        g.to = To::Films, g.waited = 0;
        return 0;
    }
    if (in.pressed & kB || in.area == kGalleryBack) {
        g.to = To::Title, g.waited = 0;
        title_returns();
        return 0;
    }
    int to = v.song;
    if (in.repeated & kUp) to = v.song > first ? v.song - 1 : first + v.in_group[group] - 1;
    else if (in.repeated & kDown) to = v.song + 1 < first + v.in_group[group] ? v.song + 1 : first;
    else if (in.repeated & (kLeft | kRight)) {
        const int next = (group + (in.repeated & kRight ? 1 : kMusicGroups - 1)) % kMusicGroups;
        int before = 0;
        for (int i = 0; i < next; i++) before += v.in_group[i];
        to = before + std::min(v.song - first, v.in_group[next] - 1);
    }
    if (to != v.song) {
        v.song = to;
        sound(game, kSoundMove);
        return 0;
    }
    if (clicked >= 0 && clicked < count) v.song = clicked;
    if ((clicked >= 0 && clicked < count) || in.pressed & kA) g.song = v.song, g.waited = 0;
    if (g.song < 0 || !can || g.waited++ % 4) return 0;
    if (g.song == v.playing) {
        g.song = -1;
        return kB;  // the same again: silence
    }
    int before = 0;
    const int tab = group_of(g.song, before), place = g.song - before;
    wr32(object + kTab, uint32_t(tab));
    wr32(object + kColumn, uint32_t(place % 5));
    wr32(object + kRow, uint32_t(place / 5));
    wr32(object + kNumber, uint32_t(place + 7));
    g.song = -1;
    return kA;
}

}  // namespace

bool native_gallery_open() {
    if (!over_on()) return false;
    if (const uint32_t films = scene_of(kFilms)) return !plays_film(films);
    if (scene_of(kMenu) || scene_of(kMusic)) return true;
    return g.between && !scene_object_of(0);
}

bool native_gallery_here() { return over_on() && (scene_of(kFilms) || native_gallery_open()); }

void native::gallery_forget() { g = {}; }

uint16_t native::gallery_frame(const Game& game, PageInput in) {
    start();
    g.frames = g.view.ready ? std::min(g.frames + 1, int(kFadeFrames)) : 0;
    if (!g.view.ready) return in.pressed;
    if (const uint32_t films = scene_of(kFilms)) return films_frame(game, films, in);
    if (const uint32_t menu = scene_of(kMenu)) return menu_frame(menu);
    if (const uint32_t music = scene_of(kMusic)) return music_frame(game, music, in);
    return 0;
}

bool native_gallery_view(GalleryView& v) {
    if (!native_gallery_open()) {
        if (g.view.ready && !scene_of(kFilms)) gallery_forget();
        return false;
    }
    v = g.view;
    v.theme = theme_on();
    v.dark = !v.ready ? 1.0f : darkness(g.frames, g.leaving);
    return true;
}

#else

bool native_gallery_view(GalleryView&) { return false; }
bool native_gallery_open() { return false; }
bool native_gallery_here() { return false; }

#endif

}  // namespace ntr
