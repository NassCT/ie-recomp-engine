// The gallery of the title's menu as one page of the window (native_page.h): the films seen, and IE2's music. As the title's
// page it is over the cartridge's scenes, which play what is chosen. The game's side is native_gallery.cpp, the drawing
// runtime/ui/gallery_page.h.
#pragma once

#include <string>
#include <vector>

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

constexpr int kFilmWidth = 112 * 4, kFilmHeight = 64 * 4;
constexpr int kFilmColumns = 4, kFilmRows = 5;
constexpr int kMusicGroups = 3;  // of the places, of the matches, of the scenes

enum GalleryArea : int { kGalleryBack = 0x10, kGalleryTab, kGalleryFilm = 0x20, kGallerySong = 0x60 };  // + the tab, the film, the song

struct GalleryView {
    bool ready = false;
    bool loading = false;  // on the way from one of the scenes to another
    float dark = 0;
    PageTheme theme = PageTheme::None;  // the look, as TeamView's
    bool has_music = false, music_open = false;  // IE2's, and only after the end of the story
    bool music = false;    // the tab shown
    struct Film {
        int number = 0;    // the cartridge's, from 1
        bool seen = false;
        std::string title;
        uint32_t picture_id = 0;
        TeamPicture picture;  // kFilmWidth x kFilmHeight, RGBA; none while it is not unpacked yet
    };
    std::vector<Film> films;  // in the order of the story
    int film = 0, scroll = 0;  // the line of the first row shown
    std::vector<std::string> songs;       // those of a group after those of the group before
    int in_group[kMusicGroups] = {};
    int song = 0, playing = -1;
};

bool native_gallery_view(GalleryView& out);
bool native_gallery_open();
bool native_gallery_here();  // the page, or the film it plays: that one is alone in the window

}  // namespace ntr
