// "Sauvegarde" in the looks of themes.h, over the same view and with the same areas as save_page.h: this game on the left, what
// is in the save on the right, and the button that puts the first in the place of the second.

namespace {

void themed_save_card(const Big& b, SDL_Renderer* renderer, const SaveCard& c, const char* title, const char* note, bool lit, float x, float y, float w, float h) {
    big_card(b, x, y, w, h);
    if (lit) b.frame(x - 4, y - 4, w + 8, h + 8, 4, b.look.chosen_edge, 12);
    const bool orange = b.orange;
    const float left = x + 26, room = w - 52;
    const ImU32 ink = orange ? IM_COL32_WHITE : b.look.title;
    const float said = std::min(b.wide(orange ? 24 : 20, note), room * 0.6f);
    b.say(left + room - said, y + 32, orange ? 24 : 20, b.look.soft, note, said + 1);
    b.say(left, y + 32, 24, orange ? b.look.title : b.look.accent, title, room - said - 14, 0, Say::Bold);
    char text[64];
    std::snprintf(text, sizeof text, L("Chapter %d"), std::min(c.chapter, 10));
    const float chapter = std::min(b.wide(26, text, Say::Bold), room * 0.45f);
    b.say(left, y + 82, 36, ink, c.player, room - chapter - 18, 0, orange ? Say::Plain : Say::Bold);
    b.say(left + room - chapter, y + 82, 26, ink, text, chapter + 1, 0, Say::Bold);
    b.say(left, y + 120, 24, b.look.soft, c.team, room);
    constexpr float side = 104;
    const float gap = (room - side * kSaveFaces) / float(kSaveFaces - 1);
    for (int i = 0; i < kSaveFaces; i++) {
        const float fx = left + (side + gap) * float(i);
        if (c.faces[i].uid) big_face(b, renderer, c.faces[i], fx, y + 146, side);
        else b.box(fx, y + 146, side, side, orange ? kEmberDeep : b.look.tile, 6);
    }
    char time[24], level[16], members[16];
    std::snprintf(time, sizeof time, "%d h %02d", c.hours, c.minutes);
    std::snprintf(level, sizeof level, "%d", c.level);
    std::snprintf(members, sizeof members, "%d", c.members);
    const char* const lines[][2] = {{L("Playing time"), time}, {L("Team level"), level}, {L("Players in the club"), members}};
    for (int i = 0; i < 3; i++) {
        const float cy = y + 282 + 38 * float(i);
        if (i) b.box(left, cy - 20, room, 2, orange ? kEmberLine : b.look.track);
        b.say(left, cy, orange ? 24 : 22, orange ? kEmberSoft : b.look.ink, lines[i][0], room * 0.66f);
        b.say(left + room * 0.66f, cy, 24, ink, lines[i][1], room * 0.34f, 1, Say::Bold);
    }
}

}  // namespace

int themed_save_page(Config& config, SDL_Renderer* renderer, const SaveView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(L("Save"), "save");
    if (!v.ready) return b.end(v.dark);
    const bool orange = b.orange, saved = v.step == SaveStep::Saved, asking = v.step == SaveStep::Asking;

    // The two games, and which way it goes.
    constexpr float y = 98, w = 552, h = 390, x1 = 684;
    themed_save_card(b, renderer, v.now, L("This game"), "", false, 44, y, w, h);
    char note[64] = "";
    if (v.any && !v.other && v.since == 0) std::snprintf(note, sizeof note, "%s", L("just now"));
    else if (v.any && !v.other && v.since > 0) std::snprintf(note, sizeof note, L("%d h %02d of play since"), v.since / 60, v.since % 60);
    if (v.any) {
        themed_save_card(b, renderer, v.last, L("Last save"), note, saved, x1, y, w, h);
    } else {
        big_card(b, x1, y, w, h);
        b.say(x1 + 24, y + h / 2, 24, orange ? IM_COL32_WHITE : b.look.soft, v.damaged ? L("The last save cannot be read.") : L("Nothing saved here yet"), w - 48, 0.5f);
    }
    const float mid = y + h / 2;
    b.dl->AddTriangleFilled(b.at(626, mid - 22), b.at(626, mid + 22), b.at(658, mid), orange ? b.look.title : b.look.accent);

    // What there is to know, then the button.
    const char* line = nullptr;
    ImU32 col = orange ? IM_COL32_WHITE : b.look.ink;
    if (saved) line = L("Your game is saved."), col = b.look.more;
    else if (v.step == SaveStep::Writing) line = L("Saving...");
    else if (v.step == SaveStep::Failed) line = L("The game could not be saved. Try again."), col = b.look.less;
    else if (v.any && v.other) line = L("The save is another player's game: it would be replaced."), col = b.look.less;
    else if (v.any && v.since < 0) line = L("The save is further than this game: it would be replaced."), col = b.look.less;
    if (line) b.say(44, 518, 24, col, line, 1192, 0.5f, Say::Bold);

    const bool open = !saved && v.step != SaveStep::Writing;
    const char* const label = saved ? L("Saved") : asking ? L("Replace it") : L("Save");
    const bool hover = open && b.zone(450, 544, 380, 64, kSaveDo);
    if (orange) b.box(442, 536, 396, 80, rgba(24, 24, 24));
    b.row(450, 544, 380, 64, open, open, hover);
    b.say(470, 575, 36, b.row_ink(open, open), label, 340, 0.5f, orange ? Say::Plain : Say::Bold);

    b.action("b", asking ? L("Cancel") : L("Back"), kSaveBack, v.step != SaveStep::Writing);
    if (open) b.action("a", label, kSaveDo);
    return b.end(v.dark);
}
