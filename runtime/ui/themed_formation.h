// The "Formation" page in the looks of themes.h, over the same view and with the same areas as formation_page.h: the pitch with
// each player in their place, the bench beside it, the club's formations below. A formation looked at shows on the pitch.

namespace {

constexpr float kPlateWide = 160, kPlateHigh = 48;

// The pitch, our goal on the left.
void big_pitch(const Big& b, float x, float y, float w, float h) {
    constexpr ImU32 kGrass[2] = {rgba(38, 138, 66), rgba(32, 124, 58)}, chalk = rgba(255, 255, 255, 0.6f);
    if (b.orange) b.box(x - 8, y - 8, w + 16, h + 16, rgba(24, 24, 24)), b.box(x - 4, y - 4, w + 8, h + 8, rgba(231, 231, 231));
    else if (b.glass) b.frame(x - 2, y - 2, w + 4, h + 4, 2, rgba(120, 190, 255, 0.5f));
    else b.box(x, y + 4, w, h, b.look.edge, 10);
    const float round = b.orange ? 0 : 10;
    b.box(x, y, w, h, kGrass[0], round);
    constexpr int kStripes = 12;
    for (int i = 1; i < kStripes - 1; i += 2) b.box(x + w * float(i) / kStripes, y, w / kStripes, h, kGrass[1]);
    const float in = 14, l = x + in, t = y + in, r = x + w, low = y + h - in, mid = (t + low) / 2, middle = x + w * 0.62f;
    const auto line = [&](float ax, float ay, float bx, float by) { b.box(ax, ay, std::max(2.0f, bx - ax), std::max(2.0f, by - ay), chalk); };
    line(l, t, r, t), line(l, low, r, low), line(l, t, l, low), line(middle, t, middle, low);
    for (const auto& [deep, half] : {std::pair{130.0f, 104.0f}, std::pair{50.0f, 52.0f}}) line(l, mid - half, l + deep, mid - half), line(l, mid + half, l + deep, mid + half), line(l + deep, mid - half, l + deep, mid + half + 2);
    b.dl->AddCircle(b.at(middle, mid), 62 * b.s, chalk, 48, 2 * b.s);
}

// A player in their place: the face, the name, the position, the level or what their going there makes.
void themed_form_plate(const Big& b, SDL_Renderer* renderer, const TeamView& team, const TeamPlayer& p, int place, float x, float y, float w, float h, bool key, float tired, bool hover) {
    if (!p.uid) {
        const bool card = place >= kFormEleven && b.theme == PageTheme::VictoryLight;  // the bench is on white
        b.box(x, y, w, h, card ? b.look.track : rgba(0, 0, 0, 0.28f), 7), b.frame(x, y, w, h, 2, card ? b.look.line : rgba(255, 255, 255, 0.45f), 7);
        if (place >= 0) place_marks(b, team, p, place, x - 3, y - 3, w + 6, h + 6, hover, 9);
        return;
    }
    const bool dim = p.refuses || (team.carried == place && place >= 0);
    if (b.orange) {
        b.box(x, y, w, h, b.look.line);
        b.box(x, y, h, h - 4, b.look.cell), b.box(x + h + 3, y, w - h - 3, h - 4, place >= kFormEleven ? rgba(176, 62, 8) : b.look.row);
        b.picture(renderer, p, x + 1, y, h - 2, h - 4);
    } else {
        b.box(x, y + 3, w, h, rgba(0, 0, 0, 0.3f), 7);
        b.glass ? b.shade(x, y, w, h, rgba(17, 40, 100), rgba(9, 20, 56)) : b.box(x, y, w, h, b.look.border, 7);
        card_ground(b, x, y, h, h, p.element, 7, ImDrawFlags_RoundCornersLeft);
        b.picture(renderer, p, x + 1, y + 1, h - 2, h - 1);
        if (b.glass) b.frame(x, y, w, h, 1, rgba(120, 190, 255, 0.5f));
    }
    if (hover) b.box(x, y, w, h, rgba(255, 255, 255, 0.16f), 7);
    if (tired < 1) b.box(x + 2, y + h - 9, h - 4, 6, rgba(0, 0, 0, 0.7f)), b.box(x + 3, y + h - 8, (h - 6) * std::max(tired, 0.0f), 4, rgba(255, 176, 60));
    const float left = x + h + 8, right = x + w - 8, up = y + (b.orange ? 12 : 14) * h / kPlateHigh, low = y + (b.orange ? 32.0f : 34.0f) * h / kPlateHigh;
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title;
    b.say(left, up, b.orange ? 22 : 20, ink, p.name, right - left - (key ? 12 : 0), 0, b.orange ? Say::Plain : Say::Bold);
    float at = left;
    if (!b.orange && p.element >= 1 && p.element <= 4) b.mark(kBigElements[p.element], at + 8, low, 17, kCard[p.element][b.theme == PageTheme::VictoryLight], b.look.border), at += 22;
    if (b.orange && p.element >= 1 && p.element <= 4) b.box(at, low - 8, 17, 17, kCard[p.element][1]), b.mark(kBigElements[p.element], at + 8.5f, low + 0.5f, 13, IM_COL32_WHITE, kCard[p.element][1]), at += 21;
    const char* const post = kit_position(p.position, false);
    float widest = 29;  // the four posts at one size, though a small window's letters are larger than asked for
    for (int i = 1; i <= 4 && !b.orange; i++) widest = std::max(widest, b.wide(17, kit_position(i, false), Say::Bold));
    b.say(at, low, b.orange ? 16 : 17, b.orange ? rgba(255, 224, 140) : b.look.soft, post, b.orange ? 34 : std::max(1.0f, std::min(29.0f, b.wide(17, post, Say::Bold) * 29 / widest)), 0, b.orange ? Say::Small : Say::Bold);
    const PlaceNumber n = place_number(team, p, place);
    const float css = b.orange ? 24 : 20, nw = b.wide(css, n.text, Say::Bold);
    if (b.orange) {  // on the face's corner: the game's letters leave no room beside the position
        if (p.locked) b.box(x, y, 17, 17, b.look.cell), b.mark("lock", x + 8.5f, y + 8, 14, IM_COL32_WHITE, b.look.cell);
        else if (p.captain) b.box(x, y, 17, 17, kSun), b.say(x, y + 8, 16, kNight, "C", 17, 0.5f, Say::Small);
    } else if (at + 48 <= right - nw - (n.gain ? 6 : 0)) {  // room beside the number
        const float beside = std::min(at + 33, right - nw - (n.gain ? 6 : 0) - 20);
        if (p.locked) b.mark("lock", beside + 9, low, 15, b.look.soft, b.look.border);
        else if (p.captain) b.box(beside, low - 9, 18, 18, kSun, 9), b.say(beside, low, 16, kNight, "C", 18, 0.5f, Say::Bold);
    }
    if (n.gain && n.sign) b.box(right - nw - 5, low - 11, nw + 10, 22, n.sign > 0 ? rgba(20, 130, 60) : rgba(196, 40, 34), 4);
    b.say(right - nw, low, css, n.gain && n.sign ? IM_COL32_WHITE : ink, n.text, nw + 2, 0, Say::Bold);
    if (key) b.dl->AddCircleFilled(b.at(x + w - 6, y + 4), 12 * b.s, kSun), b.mark("star", x + w - 6, y + 4, 16, kNight, kSun);
    if (dim) b.box(x, y, w, h, b.orange ? rgba(16, 24, 32, 0.55f) : rgba(8, 17, 46, 0.5f), 7);
    if (place >= 0) place_marks(b, team, p, place, x - 4, y - 4, w + 8, h + 8, hover, 10);
}

void themed_form_player(const Big& b, SDL_Renderer* renderer, const FormationView& v, const TeamView& team, int place, float x, float y, float w, float h = kPlateHigh) {
    const bool hover = v.mode != FormMode::Options && b.over(x, y, w, h);
    if (hover) {
        g_form_drag.over = place;
        if (g_kit.mouse.menu && v.players[place].uid) g_kit.clicked = kFormMenu + place;
    }
    themed_form_plate(b, renderer, team, v.players[place], place, x, y, w, h, v.key == place, float(v.fp[place]) / float(std::max(1, v.fp_max[place])), hover);
}

}  // namespace

int themed_formation_page(Config& config, SDL_Renderer* renderer, const FormationView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    const std::string title = v.team.empty() ? std::string(L("Formation")) : std::string(L("Formation")) + " : " + v.team;
    b.ground(title.c_str(), "pitch");
    const bool moved = big_mouse_moved(), orange = b.orange;
    if (!v.ready) return b.end(v.dark);
    const bool free = v.mode == FormMode::Team || v.mode == FormMode::Shapes;
    const float bar = orange ? 29 : 38;
    float x = orange ? 60 + b.wide(36, title.c_str()) : (b.glass ? 122 : 160) + b.wide(b.glass ? 38 : 34, title.c_str(), Say::Bold) + 44;
    x += b.say(x, bar, orange ? 24 : 26, orange || b.glass ? b.look.gold ? b.look.gold : b.look.title : IM_COL32_WHITE, v.name, 300, 0, Say::Bold) + 22;
    std::string about = v.about;
    std::replace(about.begin(), about.end(), '\n', ' ');
    b.say(x, orange ? 41 : bar, orange ? 24 : 20, orange ? kEmberSoft : rgba(255, 255, 255, 0.85f), about, 1250 - x);

    // The pitch, the strength of the lines, the bench.
    const bool bench = v.pitch == kFormEleven;
    constexpr float px = 44, py = 92, ph = 346, bench_x = 1040, bench_w = 196;
    const float pw = bench ? 976 : 1192, plate_w = bench ? kPlateWide : 212, plate_h = bench ? kPlateHigh : 60;  // room for the four of a challenge
    big_pitch(b, px, py, pw, ph);
    TeamView team;
    std::copy(std::begin(v.players), std::end(v.players), team.team);
    team.place = v.mode == FormMode::Shapes ? -1 : v.place, team.carried = v.carried, team.dragged = v.dragged;
    std::copy(std::begin(v.swapped), std::end(v.swapped), team.swapped), team.fresh = v.moved;
    const team::PitchBox box = {px + plate_w / 2 + (bench ? 24 : 16), px + pw - plate_w / 2 - (bench ? 20 : 16), py + 12 + plate_h / 2, py + ph - (bench ? 42 : 12) - plate_h / 2, plate_w + (bench ? 14 : 10), plate_h + 9};
    const auto spots = team::lay_pitch(v.next, box);
    if (v.changes) {
        const auto before = team::lay_pitch(v.now, box);
        for (int i = 0; i < v.pitch; i++) {
            const ImVec2 from = b.at(before[size_t(i)].x, before[size_t(i)].y), to = b.at(spots[size_t(i)].x, spots[size_t(i)].y);
            if (std::hypot(from.x - to.x, from.y - to.y) < U(6)) continue;
            form_trace(b.dl, from, to);
            b.dl->AddCircleFilled(from, U(7), kTheme.accent);
        }
    }
    std::array<int, kFormEleven> order;  // the nearest last: they are in front
    for (int i = 0; i < kFormEleven; i++) order[size_t(i)] = i;
    std::sort(order.begin(), order.end(), [&](int i, int k) { return spots[size_t(i)].y < spots[size_t(k)].y; });
    for (const int i : order)
        if (i < v.pitch) themed_form_player(b, renderer, v, team, i, std::floor(spots[size_t(i)].x - plate_w / 2), std::floor(spots[size_t(i)].y - plate_h / 2), plate_w, plate_h);
    char text[96];
    for (int k = 0; k < 3 && !v.nobody && bench; k++) {  // a challenge's four are in no line
        float sum = 0;  // under the line it is about
        int n = 0;
        for (int i = 0; i < v.pitch; i++)
            if (spots[size_t(i)].role == k + 2) sum += spots[size_t(i)].x, n++;
        if (!n) continue;
        const float w = 190, at = std::clamp(sum / float(n) - w / 2, px + 8, px + pw - w - 8), cy = py + ph - 20;
        b.box(at, cy - 14, w, 28, rgba(8, 17, 46, 0.72f), 6);
        const float css = orange ? 24 : 20, used = b.say(at + 12, cy, css, rgba(226, 234, 242), team_line(k), 96, 0, orange ? Say::Plain : Say::Bold) + 10;
        std::snprintf(text, sizeof text, "%d", v.strength_after[k]);
        const float number = b.say(at + 12 + used, cy, css, IM_COL32_WHITE, text, 40, 0, Say::Bold) + 6;
        const int more = v.strength_after[k] - v.strength[k];
        if (more) std::snprintf(text, sizeof text, "%+d", more), b.say(at + 12 + used + number, cy, css, more > 0 ? rgba(140, 247, 107) : rgba(255, 150, 130), text, w - 22 - used - number, 0, Say::Bold);
    }
    if (bench) {
        big_card(b, bench_x, py, bench_w, ph);
        b.say(bench_x + 16, py + 24, 24, orange ? b.look.title : b.look.accent, L("Bench"), bench_w - 32, 0, Say::Bold);
        for (int i = kFormEleven; i < kFormPlaces; i++) themed_form_player(b, renderer, v, team, i, bench_x + 14, py + 46 + 59 * float(i - kFormEleven), bench_w - 28);
    }
    if (v.nobody) b.box(px + pw / 2 - 200, py + ph / 2 - 26, 400, 52, rgba(8, 17, 46, 0.8f), 8), b.say(px + pw / 2 - 190, py + ph / 2, 24, IM_COL32_WHITE, L("Nobody chosen yet"), 380, 0.5f, Say::Bold);

    // The club's formations.
    constexpr float list = 456, step_x = 236, step_y = 86;
    for (int i = 0; i < kFormShown; i++) {
        const FormShape& s = v.shown[i];
        if (!s.item) continue;
        const int line = v.scroll + i;
        const float fx = 44 + step_x * float(i % kFormColumns), fy = list + step_y * float(i / kFormColumns), w = step_x - 8, h = step_y - 8;
        const bool on = v.mode == FormMode::Shapes && line == v.line, taken = line == v.current, hover = free && b.zone(fx, fy, w, h, kFormSet + line);
        if (hover && !on && moved && g_kit.clicked < 0 && g_form_drag.place < 0) g_kit.clicked = kFormLook + line;
        b.row(fx, fy, w, h, on, true, hover);
        if (taken && !on) b.frame(fx, fy, w, orange ? h - 4 : h, 3, orange ? rgba(255, 224, 140) : b.look.accent, 4);
        const ImU32 ink = b.row_ink(on, true), dot = on || orange ? IM_COL32_WHITE : taken ? b.look.accent : b.look.title;
        form_small(b.dl, b.at(fx + 14, fy + 10), b.at(fx + 98, fy + h - 12), s.at, on || orange ? rgba(255, 255, 255, 0.7f) : b.look.line, dot);
        const float css = orange ? 24 : 20, room = w - 122, row = orange ? 24 : 22;
        const int used = b.lines(fx + 108, 0, css, row, 0, s.name, room, 3, 0, orange ? Say::Plain : Say::Bold);
        b.lines(fx + 108, fy + h / 2 - 1 - row * float(used - 1) / 2, css, row, ink, s.name, room, 3, 0, orange ? Say::Plain : Say::Bold);
    }
    big_scroll(b, 1228, list, step_y * kFormRows - 8, v.scroll, kFormShown, (v.count + kFormColumns - 1) / kFormColumns * kFormColumns, free);

    if (form_drag(v)) {  // the plate that follows the mouse
        TeamView held;
        held.place = held.carried = -1;
        themed_form_plate(b, renderer, held, v.players[v.carried], -1, (mouse.x - b.ox) / b.s - 48, (mouse.y - b.oy) / b.s - 28, plate_w, plate_h, false, 1, false);
        b.frame((mouse.x - b.ox) / b.s - 52, (mouse.y - b.oy) / b.s - 32, plate_w + 8, plate_h + 8, 4, rgba(255, 211, 77), 10);
    }

    const TeamPlayer& who = v.players[v.place];
    const int before = g_kit.clicked;
    b.action("b", v.mode == FormMode::Team ? L("Leave") : L("Back"), kFormBack);
    if (v.mode == FormMode::Team) {
        b.action("y", L("Options"), kFormOptionsOpen);
        b.action("x", L("Formations"), kFormShapes, v.count > 0);
        b.action("a", L("Move"), kFormOk, who.uid && !v.locked[v.place]);
        if (v.other_form) b.action("r", L("Change form"), kFormChange);
    } else if (v.mode == FormMode::Carry) {
        b.action("a", L("Put here"), kFormOk, !v.refuses[v.place]);
    } else if (v.mode == FormMode::Shapes) {
        b.action("a", L("Choose"), kFormOk);
    } else {
        const char* const options[kFormOptions] = {L("Formations"), L("Key player"), L("Equipment"), L("Techniques"), L("Items"), L("Players")};
        const bool can[kFormOptions] = {v.count > 0, who.uid != 0, v.can_screens, v.can_screens, v.can_screens && v.bag_open, v.can_players};
        b.veil();
        b.menu(who.uid ? who.name.c_str() : L("Formation"), options, v.options, v.option, kFormOption, can, 640, 340);
        big_elsewhere(before, kFormBack);
    }
    const char* const says = v.refused ? L("This team cannot play like this.") : v.mode == FormMode::Team && !b.gamepad && !v.nobody ? L("Drag a player onto another to swap them.") : "";
    const float css = orange ? 24 : 20, room = b.right - 60;
    if (v.refused || b.wide(css, says) <= room) b.say(44, orange ? 661 : 675, css, v.refused ? b.look.less : b.look.soft, says, room, 0, v.refused ? Say::Bold : Say::Plain);
    return b.end(v.dark);
}
