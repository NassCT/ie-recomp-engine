// The friendly matches and IE1's tournament in the looks of themes.h, over the same views and with the same areas as
// friendly_page.h and bracket_page.h: the whole tree of the teams, then the chosen match under it with who plays it.

namespace {

// Where the teams are on the sheet, at the size the closest of them allow.
struct FriendlySheet {
    static constexpr float kName = 30;  // under a picture
    int left = 9999, high = 9999;
    float across = 1, down = 1, side = 0, room = 0, x0 = 0, y0 = 0, wide = 0, tall = 0;
    bool ready = false;

    FriendlySheet(const FriendlyView& v, float x, float y, float w, float h) {
        int right = 0, low = 0, step = 9999;
        std::vector<int> heights;
        for (const FriendlySpot& a : v.spots) {
            if (a.kind == FriendlyKind::None) continue;
            left = std::min(left, a.x), right = std::max(right, a.x), high = std::min(high, a.y), low = std::max(low, a.y);
            heights.push_back(a.y);
            for (const FriendlySpot& b : v.spots)
                if (a.kind != FriendlyKind::Start && b.kind != FriendlyKind::None && b.kind != FriendlyKind::Start && b.y == a.y && b.x > a.x) step = std::min(step, b.x - a.x);
        }
        if (right <= left || low <= high || step > right) return;
        std::sort(heights.begin(), heights.end());
        int rows = 0;
        for (size_t i = 1; i < heights.size(); i++) rows += heights[i] - heights[i - 1] > 20;  // some of IE2's are a little out of their row
        across = float(right - left), down = float(low - high);
        const auto fits = [&](float size) {
            for (size_t i = 0; i < v.spots.size(); i++)
                for (size_t j = 0; j < i; j++) {
                    const FriendlySpot &a = v.spots[i], &b = v.spots[j];
                    if (a.kind == FriendlyKind::None || b.kind == FriendlyKind::None) continue;
                    if ((w - 1.5f * size) * float(std::abs(a.x - b.x)) / across < size * 1.2f && (h - size - kName) * float(std::abs(a.y - b.y)) / down < size + kName) return false;
                }
            return true;
        };
        side = 96;
        while (side > 36 && !fits(side)) side -= 2;
        wide = w - 1.5f * side, tall = std::min(h - side - kName, side * float(std::max(rows, 1)) * 3);
        x0 = x + 0.75f * side, y0 = y + side / 2 + (h - side - kName - tall) / 2;
        room = std::min(wide * float(step) / across - 8, side * 1.9f);
        ready = true;
    }
    ImVec2 center(const FriendlySpot& s) const { return ImVec2(x0 + wide * float(s.x - left) / across, y0 + tall * float(s.y - high) / down); }
};

void themed_friendly_picture(const Big& b, SDL_Renderer* renderer, const FriendlySpot& s, float x, float y, float side, bool open) {
    const float round = b.orange ? 0 : 9, cx = x + side / 2, cy = y + side / 2;
    const ImU32 ground = b.orange ? open ? kEmberFace : kEmber : open ? b.look.card_lit : b.look.tile;
    b.box(x, y, side, side, ground, round), b.frame(x, y, side, side, 2, b.orange ? kEmberLine : b.look.line, round);
    if (s.kind == FriendlyKind::Chest) b.mark("trophy", cx, cy, side * 0.56f, !open ? b.look.off : !s.prizes[1].empty() ? b.look.soft : b.orange ? kSun : b.look.gold, ground);
    else if (SDL_Texture* const t = kit_picture(renderer, s.crest)) b.dl->AddImage(as_texture_ref(t), b.at(x + side * 0.05f, y + side * 0.05f), b.at(x + side * 0.95f, y + side * 0.95f), ImVec2(0, 0), ImVec2(1, 1), faded(IM_COL32_WHITE, open ? 1.0f : 0.3f));
    if (!open && s.kind != FriendlyKind::Chest) b.mark("lock", cx, cy, side * 0.36f, big_quiet(b), ground);
}

// The best result there: B, A or S.
void themed_friendly_rank(const Big& b, int rank, float cx, float cy, float side) {
    const char* const ranks[4] = {"", "B", "A", "S"};
    if (rank < 1 || rank > 3) return;
    b.box(cx - side / 2 - 2, cy - side / 2 - 2, side + 4, side + 4, b.orange ? kEmberDeep : b.look.border, 7);
    b.box(cx - side / 2, cy - side / 2, side, side, rank == 3 ? kSun : rgba(28, 142, 68), 5);
    b.say(cx - side / 2, cy, b.orange ? 24 : 19, rank == 3 ? kNight : IM_COL32_WHITE, ranks[rank], side, 0.5f, Say::Bold);
}

void themed_friendly_tree(const Big& b, SDL_Renderer* renderer, const FriendlyView& v, float x, float y, float w, float h, bool free) {
    const FriendlySheet tree(v, x, y, w, h);
    if (!tree.ready) return;
    const bool orange = b.orange;
    for (const bool lit : {false, true})  // the open ways over the others
        for (size_t i = 0; i < v.spots.size(); i++)
            for (const int to : v.spots[i].links) {
                if (to <= int(i) || (v.spots[i].open && v.spots[size_t(to)].open) != lit) continue;
                const ImVec2 from = tree.center(v.spots[i]), there = tree.center(v.spots[size_t(to)]);
                b.dl->AddLine(b.at(from.x, from.y), b.at(there.x, there.y), lit ? big_heading(b) : orange ? kEmberLine : faded(b.look.soft, 0.45f), (lit ? 6.0f : 4.0f) * b.s);
            }
    for (size_t i = 0; i < v.spots.size(); i++) {
        const FriendlySpot& s = v.spots[i];
        if (s.kind == FriendlyKind::None) continue;
        const bool here = int(i) == v.spot, start = s.kind == FriendlyKind::Start;
        const ImVec2 c = tree.center(s);
        const float sw = start ? tree.side * 1.2f : tree.side, sh = start ? tree.side * 0.5f : tree.side, lx = c.x - sw / 2, ly = c.y - sh / 2, css = orange ? 24 : 18;
        const bool hover = s.open && free && b.zone(lx, ly, sw, sh, kFriendlySpot + int(i));
        if (start) {
            b.box(lx, ly, sw, sh, orange ? kEmberFace : b.look.accent, orange ? 0 : 9);
            b.say(lx + 6, c.y, orange ? 24 : 20, orange ? IM_COL32_WHITE : b.glass || b.theme == PageTheme::VictoryDark ? kNight : IM_COL32_WHITE, L("Kick-off"), sw - 12, 0.5f, orange ? Say::Plain : Say::Bold);
        } else {
            themed_friendly_picture(b, renderer, s, lx, ly, tree.side, s.open);
            const char* const word = s.kind == FriendlyKind::Chest ? L("Reward") : s.open ? s.name.c_str() : "";
            if (*word) {
                const float cy = ly + sh + FriendlySheet::kName / 2 + 2, tall = 24, used = std::min(tree.room, b.wide(css, word, Say::Bold)) + 8;
                b.box(c.x - used / 2, cy - tall / 2, used, tall, orange ? kEmberDeep : b.look.border, 4);  // a way goes down behind it
                b.say(c.x - tree.room / 2, cy, css, here ? big_heading(b) : s.open ? big_strong(b) : b.look.off, word, tree.room, 0.5f, orange ? Say::Plain : Say::Bold);
            }
        }
        if (here || hover) b.frame(lx - 4, ly - 4, sw + 8, sh + 8, 4, here ? b.look.chosen_edge : faded(b.look.chosen_edge, 0.5f), orange ? 0 : 12);
        themed_friendly_rank(b, s.rank, lx + sw - 4, ly + 4, std::min(28.0f, tree.side * 0.4f));
    }
}

// Ours, then the multiplayer's: IE1 has one team of it, under ours beside the two consoles; IE2 three, under both.
void themed_friendly_ways(const Big& b, const FriendlyView& v, float x, float y, float w, float h, bool free) {
    constexpr float gap = 10;
    const int together = v.teams + 1;
    const bool one = v.teams == 1, orange = b.orange;
    const float high = (h - gap) / 2, css = orange ? 24 : 20;
    for (int i = 0; i <= together; i++) {
        const bool upper = i == 0 || (i == together && !one), mine = i == v.way || (v.with && i == together), off = v.with && i == 0;
        const float cw = one ? (i ? (w - gap) / 2 : w) : upper ? (w - gap) / 2 : (w - gap * float(v.teams - 1)) / float(v.teams);
        const float bx = x + (cw + gap) * float(i == together ? 1 : i ? i - 1 : 0), by = y + (upper ? 0 : high + gap), cy = by + high / 2 - (orange ? 2 : 0);
        const bool hover = !off && free && b.zone(bx, by, cw, high, kFriendlyWay + i);
        b.row(bx, by, cw, high, mine, !off, hover);
        const ImU32 ink = b.row_ink(mine, !off);
        char team[64];
        std::snprintf(team, sizeof team, L("Multiplayer team %d"), i);
        const char* const words = i == 0 ? L("Play with my team") : i == together ? L("Together") : one ? L("With the multiplayer team") : team;
        const float up = i == together ? 12 : 0;
        const Say face = orange ? Say::Plain : Say::Bold;
        if (!upper && b.wide(css, words, face) * 0.75f > cw - 32) b.lines(bx + 18, cy - css * 0.5f, css * 0.9f, css, ink, words, cw - 32, 2, 0.5f, face);  // Polish
        else b.say(bx + 18, cy - up, upper ? 24 : css, ink, words, cw - 32, 0.5f, face);
        if (up > 0) b.say(bx + 18, cy + 13, orange ? 24 : 18, ink, L("Two consoles"), cw - 32, 0.5f);
    }
}

void themed_friendly_chosen(const Big& b, SDL_Renderer* renderer, const FriendlyView& v, float x, float y, float w, float h, bool free) {
    constexpr float pad = 14;
    const FriendlySpot& s = v.spots[size_t(v.spot)];
    const bool orange = b.orange, match = s.kind == FriendlyKind::Match;
    const Say face = orange ? Say::Plain : Say::Bold;
    big_card(b, x, y, w, h);
    if (s.kind == FriendlyKind::Start) return void(b.say(x + pad, y + h / 2, orange ? 36 : 28, big_strong(b), L("Choose a team"), w - 2 * pad, 0.5f, face));
    const float side = h - 2 * pad, tx = x + pad + side + 24, split = x + w * 0.5f, room = (match ? split - 22 : x + w - pad) - tx, css = orange ? 24 : 20;
    themed_friendly_picture(b, renderer, s, x + pad, y + pad, side, true);
    b.say(tx, y + 30, orange ? 36 : 30, big_strong(b), match ? s.name.c_str() : L("Reward"), room, 0, face);
    if (!match) {
        const char* const kinds[2] = {L("Every match won"), L("An S everywhere")};
        for (int i = 0; i < 2; i++) {
            const float cy = y + 78 + 40 * float(i);
            b.say(tx, cy, orange ? 24 : 22, big_heading(b), kinds[i], 300, 0, face);
            b.say(tx + 316, cy, 24, big_ink(b), s.prizes[i].empty() ? "?????" : s.prizes[i].c_str(), room - 316, 0, face);
        }
        return;
    }
    const float after = tx + b.say(tx, y + 64, css, big_quiet(b), L("Wins"), room * 0.6f) + 12;
    const float end = after + b.say(after, y + 64, css, big_strong(b), std::to_string(s.wins), tx + room - after, 0, Say::Bold);
    const std::string asks = on_one_line(v.condition);
    const bool longer = b.lines(tx, y, css, 23, 0, asks, room, 9) > 2;  // counted, not drawn
    if (longer) {  // three lines, and what they are beside the wins
        b.say(end + 36, y + 64, css, big_heading(b), L("To win"), tx + room - end - 36, 0, face);
        b.lines(tx, y + 92, orange ? 20 : 17, 20, big_ink(b), asks, room, 3);
    } else {
        b.say(tx, y + 92, css, big_heading(b), L("To win"), room, 0, face);
        b.lines(tx, y + 117, css, 23, big_ink(b), asks, room, 2);
    }
    themed_friendly_ways(b, v, split, y + pad, x + w - pad - split, h - 2 * pad, free);
}

}  // namespace

int themed_friendly_page(Config& config, SDL_Renderer* renderer, const FriendlyView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(v.summit ? L("Summit matches") : L("Friendly matches"), "trophy");
    if (!v.ready || size_t(v.spot) >= v.spots.size()) return b.end(v.dark);
    big_aside(b, L("Win a match to open the next one"), 560);

    constexpr float x = 44, y = 92, w = 1192, under = 470, low = 152;
    const bool free = v.word == FriendlyWord::None;  // else the page waits behind what is said over it
    themed_friendly_tree(b, renderer, v, x, y, w, under - 12 - y, free);
    themed_friendly_chosen(b, renderer, v, x, under, w, low, free);
    if (!free) {
        std::string text;
        switch (v.word) {
            case FriendlyWord::Prize: text = L("You win:"); text += " " + v.prize; break;
            case FriendlyWord::Condition: text = L("Your team does not meet the condition of this match."); break;
            case FriendlyWord::MultiEmpty: text = L("There is nobody in the multiplayer team."); break;
            case FriendlyWord::MultiCrest: text = L("The multiplayer team has no crest yet."); break;
            case FriendlyWord::TooFew: text = L("You need eleven players."); break;
            default: text = L("The game will be saved. Go on?"); break;
        }
        KitAnswers answers{.yes = kFriendlyYes, .no = kFriendlyNo};
        if (v.word != FriendlyWord::Save) answers = {.ok = kFriendlyOk, .ready = !v.wait};
        b.question(text, v.yes, answers);
        return b.end(v.dark);
    }
    const FriendlySpot& s = v.spots[size_t(v.spot)];
    b.action("b", v.way < 0 ? L("Leave") : L("Back"), kFriendlyBack);
    if (v.way >= 0 || s.kind == FriendlyKind::Match || (s.kind == FriendlyKind::Chest && s.open && s.prizes[1].empty()))
        b.action("a", v.way >= 0 ? L("Play") : L("Choose"), v.way >= 0 ? kFriendlyWay + v.way : kFriendlySpot + v.spot);
    return b.end(v.dark);
}

int themed_bracket_page(Config& config, const BracketView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(L("Tournament"), "trophy");
    if (!v.ready) return b.end(v.dark);
    big_aside(b, v.national ? L("National tournament") : L("Qualifiers"));
    const bool orange = b.orange;
    constexpr float x0 = 44, x1 = 1236, top = 98, row = 65.5f, box = 48, wide = 262, step = 42, cy = top + row * 4;
    const ImU32 ours = orange ? kSun : b.look.gold, lit = big_heading(b), idle = orange ? kEmberLine : faded(b.look.soft, 0.45f);
    const auto in_race = [&](int i) { return v.team[i].name && v.team[i].wins >= v.round; };

    // Three rounds on each side, two places meet in the middle of theirs: from the names to the semi-final.
    for (int side = 0; side < 2; side++) {
        const float edge = side ? x1 - wide : x0 + wide, way = side ? -step : step;
        float y[8];  // of what comes out of each match, then of the next round's
        int who[8];  // who comes out, -1: not played yet
        for (int i = 0; i < 8; i++) {
            const int place = side * 8 + i;
            const bool alone = !v.team[place].name || !v.team[place ^ 1].name;
            y[i] = top + row * (alone ? float(i / 2 * 2 + 1) : float(i) + 0.5f);
            who[i] = place;
        }
        for (const bool pass : {false, true}) {  // the lit ways over the others
            float at[8];
            int from[8];
            std::copy(std::begin(y), std::end(y), at), std::copy(std::begin(who), std::end(who), from);
            float sx = edge;
            for (int round = 0, count = 8; round < 3; round++, count /= 2, sx += way)
                for (int m = 0; m < count / 2; m++) {
                    const float middle = (at[2 * m] + at[2 * m + 1]) / 2;
                    int out = -1;
                    for (const int i : {2 * m, 2 * m + 1}) {
                        const int team = from[i];
                        if (team >= 0 && !v.team[team].name) continue;
                        if (team >= 0 && v.team[team].wins > round) out = team;
                        const bool on = team >= 0 && in_race(team);
                        if (on != pass) continue;
                        const ImVec2 line[] = {b.at(sx, at[i]), b.at(sx + way, at[i]), b.at(sx + way, middle)};
                        b.dl->AddPolyline(line, std::abs(at[i] - middle) < 1 ? 2 : 3, on ? team == v.us ? ours : lit : idle, 0, (on ? 5.0f : 3.0f) * b.s);
                    }
                    at[m] = middle, from[m] = out;
                }
            const bool on = from[0] >= 0 && in_race(from[0]);  // towards the final
            if (on == pass) b.dl->AddLine(b.at(sx, at[0]), b.at(sx + way, at[0]), on ? from[0] == v.us ? ours : lit : idle, (on ? 5.0f : 3.0f) * b.s);
        }
        for (int i = 0; i < 8; i++) {
            const int place = side * 8 + i;
            if (!v.team[place].name) continue;
            const float bx = side ? edge : x0, by = y[i] - box / 2;
            const bool us = place == v.us, next = place == v.against, on = in_race(place);
            if (orange) b.box(bx, by, wide, box, us ? b.look.chosen : on ? b.look.row : kEmber), b.box(bx, by + box - 4, wide, 4, b.look.line);
            else if (on) b.card(bx, by, wide, box, 8), us ? b.box(bx, by, wide, box, b.look.chosen, 8) : void();
            else b.box(bx, by, wide, box, b.look.tile, 8);
            if (us || next) b.frame(bx, by, wide, box, 3, us ? orange ? IM_COL32_WHITE : ours : orange ? kSun : b.look.accent, orange ? 0 : 8);
            b.say(bx + 14, y[i] - (orange ? 2 : 0), orange ? 24 : 22, us ? IM_COL32_WHITE : on ? big_strong(b) : orange ? rgba(196, 150, 120) : b.look.soft, v.team[place].name, wide - 28, side ? 1.0f : 0.0f, orange ? Say::Plain : Say::Bold);
        }
    }

    // The next match.
    constexpr float left = x0 + wide + 4 * step + 4, w = 1280 - 2 * left, high = 230, in = left + 14, room = w - 28;
    const char* const rounds[kBracketRounds] = {L("First round"), L("Quarter-final"), L("Semi-final"), L("Final")};
    const bool over = v.round >= kBracketRounds || v.against < 0;
    const Say face = orange ? Say::Plain : Say::Bold;
    big_card(b, left, cy - high / 2, w, high);
    b.say(in, cy - 78, 24, big_heading(b), over ? L("Winner") : rounds[v.round], room, 0.5f, Say::Bold);
    if (over) {
        b.mark("trophy", 640, cy - 16, 66, ours, orange ? kEmber : b.look.border);
        b.say(in, cy + 62, orange ? 36 : 34, big_strong(b), v.team[v.us].name, room, 0.5f, face);
    } else {
        b.say(in, cy - 28, orange ? 36 : 30, orange ? kSun : b.theme == PageTheme::VictoryLight ? b.look.accent : ours, v.team[v.us].name, room, 0.5f, face);
        b.say(in, cy + 16, 24, big_quiet(b), L("against"), room, 0.5f);
        b.say(in, cy + 60, orange ? 36 : 30, big_strong(b), v.team[v.against].name, room, 0.5f, face);
    }
    b.action("b", L("Leave"), kBracketBack);
    return b.end(v.dark);
}
