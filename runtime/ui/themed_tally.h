// The results of the team in the looks of themes.h: IE2's friendly matches won, over the same view and with the same areas as
// tally_page.h, and the record of the wireless games (native_results.h), which the themes alone have as a page.
// Included by ui.cpp only, after themed_parts.h.

namespace {

// Who arranges the matches: how many of their teams are beaten, and how far that is.
void themed_tally_host(const Big& b, SDL_Renderer* renderer, const TallyHost& host, int i, bool chosen, float x, float y, float w, float h) {
    const bool orange = b.orange, hover = host.known && !chosen && b.zone(x, y, w, h, kTallyHost + i);
    b.row(x, y, w, h, chosen, host.known, hover);
    const float face = h - (orange ? 20 : 16), fx = x + 22, fy = y + (orange ? 8 : 8), left = fx + face + 18, room = x + w - 22 - left, cy = y + h / 2 - (orange ? 2 : 0);
    const ImU32 ink = b.row_ink(chosen, host.known);
    if (!host.known) {
        b.mark("lock", fx + face / 2, cy, face * 0.46f, ink, orange ? b.look.row : b.look.tile);
        b.say(left, cy, orange ? 24 : 22, ink, L("Not met yet"), room);
        return;
    }
    big_face(b, renderer, host.who, fx, fy, face);
    char text[64];
    std::snprintf(text, sizeof text, L("Beaten: %d of %d"), host.won, host.matches);
    b.say(left, cy - 26, orange ? 24 : 25, ink, host.who.name, room, 0, orange ? Say::Plain : Say::Bold);
    // The cartridge's two praises: half of them beaten, then all.
    const bool all = host.matches && host.won >= host.matches;
    float tag = 0;
    if (host.matches && host.won >= host.matches / 2) {
        const char* const said = all ? L("Completed!") : L("Good!");
        const float css = orange ? 16 : 17;
        tag = b.wide(css, said, orange ? Say::Small : Say::Bold) + 16;
        b.box(left + room - tag, cy - 9, tag, 24, all ? kSun : orange ? rgba(0, 120, 190) : rgba(18, 120, 200), orange ? 0 : 5);
        b.say(left + room - tag, cy + 3, css, all ? kNight : IM_COL32_WHITE, said, tag, 0.5f, orange ? Say::Small : Say::Bold);
        tag += 10;
    }
    b.say(left, cy + 3, orange ? 24 : 20, chosen || orange ? faded(ink, 0.92f) : b.look.soft, text, room - tag);
    const float part = host.matches ? std::clamp(float(host.won) / float(host.matches), 0.0f, 1.0f) : 0;
    b.box(left, cy + 23, room, 9, orange ? kEmberDeep : chosen ? rgba(0, 0, 0, 0.35f) : b.look.track, orange ? 0 : 4);
    if (part > 0) b.box(left, cy + 23, std::max(room * part, 8.0f), 9, orange ? b.look.title : part >= 1 || chosen ? rgba(255, 211, 77) : b.look.accent, orange ? 0 : 4);
}

// The best rank won against a team, on the corner of its crest.
void themed_tally_rank(const Big& b, int rank, float cx, float cy, float side) {
    const char* const ranks[4] = {"", "B", "A", "S"};
    if (rank < 1 || rank > 3) return;
    const bool best = rank == 3;
    b.box(cx - side / 2 - 2, cy - side / 2 - 2, side + 4, side + 4, b.orange ? rgba(24, 24, 24) : b.look.border, b.orange ? 0 : 6);
    b.box(cx - side / 2, cy - side / 2, side, side, best ? kSun : rank == 2 ? rgba(10, 95, 226) : rgba(84, 104, 136), b.orange ? 0 : 5);
    b.say(cx - side / 2, cy, side * 0.8f, best ? kNight : IM_COL32_WHITE, ranks[rank], side, 0.5f, Say::Bold);
}

void themed_tally_team(const Big& b, SDL_Renderer* renderer, const TallyTeam& t, float cx, float y, float side, float name_w, float name_h) {
    const bool orange = b.orange, beaten = t.wins > 0;
    const float x = cx - side / 2;
    b.box(x, y, side, side, orange ? t.known ? kEmberFace : kEmberDeep : b.look.tile, orange ? 0 : 7);
    if (!t.known) {
        b.say(x, y + side / 2, orange ? 36 : 30, b.look.off, "?", side, 0.5f, Say::Bold);
        return;
    }
    b.picture(renderer, t.crest, x + 3, y + 3, side - 6, side - 6, beaten ? 1 : 0.35f);
    b.frame(x, y, side, side, 2, beaten ? orange ? b.look.title : b.look.accent : b.look.line, orange ? 0 : 7);
const float css = orange ? 16 : 18, step = name_h / 2;
    const Say face = orange ? Say::Small : Say::Bold;
    const ImU32 ink = beaten ? orange ? IM_COL32_WHITE : b.look.title : orange ? b.look.off : b.look.soft;
    const bool two = b.wide(css, t.name.c_str(), face) * (orange ? 1 : 0.84f) > name_w;  // a little narrower rather than a letter alone
    b.lines(cx - name_w / 2, y + side + 6 + step / 2, css, step, ink, t.name, name_w, two ? 2 : 1, 0.5f, face);
    themed_tally_rank(b, t.rank, x + side - 5, y + side - 9, std::min(26.0f, side * 0.36f));
}

}  // namespace

int themed_tally_page(Config& config, SDL_Renderer* renderer, const TallyView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(L("Friendly matches won"), "star");
    if (!v.ready) return b.end(v.dark);
    const bool orange = b.orange;
    constexpr float x = 44, w = 420, top = 96, bottom = 622, step = (bottom - top + 8) / kTallyHosts;
    for (int i = 0; i < kTallyHosts; i++) themed_tally_host(b, renderer, v.hosts[i], i, v.hosts[i].known && i == v.chosen, x, top + step * float(i), w, step - 8);

    // The teams of the chosen one: as many columns as leaves the largest crests.
    constexpr float cx = 486, cw = 750, pad = 18, name = 38;
    big_card(b, cx, top, cw, bottom - top);
    const int count = int(v.teams.size());
    if (!count) {
        b.say(cx + 24, (top + bottom) / 2, 24, orange ? IM_COL32_WHITE : b.look.soft, L("Nobody has asked you for a friendly match yet."), cw - 48, 0.5f);
    } else {
        const float wide = cw - 2 * pad, tall = bottom - top - 2 * pad;
        int columns = 1;
        float size = 0;
        for (int c = 3; c <= 8; c++) {
            const float s = std::min({wide / float(c) - 18, tall / float((count + c - 1) / c) - name - 12, 112.0f});
            if (s > size) size = s, columns = c;
        }
        const int rows = (count + columns - 1) / columns;
        const float each = wide / float(columns), row = tall / float(rows);
        for (int i = 0; i < count; i++)
            themed_tally_team(b, renderer, v.teams[size_t(i)], cx + pad + each * (float(i % columns) + 0.5f), top + pad + row * float(i / columns) + (row - size - name) / 2, size, each - 6, name);
    }
    b.action("b", L("Back"), kTallyBack);
    return b.end(v.dark);
}

// The team's card, as the cartridge's screen: its crest, its name and its title, its level and its wins.
int results_page(Config& config, SDL_Renderer* renderer, const ResultsView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme == PageTheme::None ? PageTheme::Inazuma : v.theme);
    b.ground(v.name.empty() ? L("Multiplayer") : v.name.c_str(), "globe");
    if (!v.ready) return b.end(v.dark);
    const bool orange = b.orange;
    const FieldMenuTeam& t = v.team;
    constexpr float x = 170, y = 136, w = 940, h = 440, side = 320, cx = x + 36, cy = y + (h - side) / 2, left = cx + side + 44, room = x + w - 36 - left;
    const ImU32 ink = orange ? IM_COL32_WHITE : b.look.title, soft = orange ? kEmberSoft : b.look.soft;
    big_card(b, x, y, w, h);
    b.box(cx, cy, side, side, orange ? kEmberFace : b.look.tile, orange ? 0 : 12);
    if (orange) b.frame(cx, cy, side, side, 4, kEmberLine);
    if (t.crested) b.picture(renderer, t.crest, cx + 24, cy + 24, side - 48, side - 48);
    else b.mark("player", cx + side / 2, cy + side / 2, side * 0.6f, faded(orange ? kEmberSoft : b.look.accent, 0.5f), orange ? kEmberFace : b.look.tile);

    b.say(left, cy + 16, orange ? 24 : 21, soft, L("Team name"), room);
    b.say(left, cy + 62, 48, ink, t.name, room, 0, orange ? Say::Plain : Say::Bold);
    b.box(left, cy + 98, room, 3, orange ? b.look.title : b.look.accent);
    b.say(left, cy + 134, orange ? 36 : 30, orange ? b.look.title : b.look.accent, t.title, room, 0, orange ? Say::Plain : Say::Bold);

    char text[2][24];
    std::snprintf(text[0], sizeof text[0], "%d", t.level);
    std::snprintf(text[1], sizeof text[1], "%d", t.wins);
    if (t.level >= 60) std::snprintf(text[0], sizeof text[0], "%s", L("Expert"));  // as the DS screen says it
    const float half = (room - 16) / 2, by = cy + side - 130;
    for (int i = 0; i < 2; i++) {
        const float bx = left + (half + 16) * float(i);
        b.box(bx, by, half, 130, orange ? kEmberDeep : b.look.tile, orange ? 0 : 8);
        b.say(bx, by + 32, 24, soft, i ? L("Wins") : L("Level"), half, 0.5f, orange ? Say::Plain : Say::Bold);
        b.say(bx + 12, by + 84, orange ? 60 : 56, ink, text[i], half - 24, 0.5f, Say::Bold);
    }
    b.action("b", L("Back"), kResultsBack);
    return b.end(v.dark);
}
