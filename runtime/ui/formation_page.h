// The "Formation" screen of the menu as one page (native_formation.h), in the look of theme.h: the pitch from our goal on
// the left, each player in their real place, the bench on the right, and the club's formations below, each with its own
// small pitch. A formation looked at shows on the big one, with the way each player would go. Included by ui.cpp only,
// after page_parts.h and team_page.h, whose stadium and plates it uses.

namespace {

// The mouse between two pictures: a card pressed, then dragged.
struct FormDrag {
    int place = -1, over = -1, before = -1;
    bool moving = false;
    ImVec2 from;
} g_form_drag;

ImVec2 form_at(ImVec2 lo, ImVec2 hi, FormSpot s) { return ImVec2(lo.x + (hi.x - lo.x) * s.x, lo.y + (hi.y - lo.y) * s.y); }

// The pitch of a formation's card: points alone.
void form_small(ImDrawList* dl, ImVec2 lo, ImVec2 hi, const FormSpot (&at)[kFormEleven], ImU32 edge, ImU32 dot) {
    dl->AddRect(lo, hi, edge, U(4), 0, U(1.5f));
    const float mx = (hi.x - lo.x) * 0.12f, my = (hi.y - lo.y) * 0.14f;
    for (const FormSpot& s : at)
        if (s.x >= 0) dl->AddCircleFilled(form_at(ImVec2(lo.x + mx, lo.y + my), ImVec2(hi.x - mx, hi.y - my), s), U(3), dot);
}

// A formation's name goes on several lines, never in the middle of a word.
float form_name_px(const std::string& name, float wrap) {
    float widest = 1;
    for (size_t at = 0; at < name.size();) {
        const size_t end = std::min(name.find(' ', at), name.size());
        widest = std::max(widest, text_size(g_fonts.heavy, 16, name.substr(at, end - at).c_str()).x);
        at = end + 1;
    }
    return std::clamp(16 * wrap / widest, 14.0f, 16.0f);
}

void form_trace(ImDrawList* dl, ImVec2 from, ImVec2 to) {  // a dotted line
    const float dx = to.x - from.x, dy = to.y - from.y, length = std::hypot(dx, dy), step = U(11);
    for (float d = 0; d < length; d += step) {
        const float e = std::min(d + step * 0.55f, length);
        dl->AddLine(ImVec2(from.x + dx * d / length, from.y + dy * d / length), ImVec2(from.x + dx * e / length, from.y + dy * e / length), kTheme.accent, U(3));
    }
}

// A player, on the plate of the Players page, with what this page adds: how tired they are, and the key player's star.
void form_card(ImDrawList* dl, SDL_Renderer* renderer, const FormationView& v, const TeamView& team, int place, ImVec2 lo, ImVec2 hi) {
    const TeamPlayer& p = v.players[place];
    const bool hover = v.mode != FormMode::Options && kit_hovered(lo, hi);
    if (hover) {
        g_form_drag.over = place;
        if (g_kit.mouse.menu) g_kit.clicked = kFormMenu + place;
    }
    team_plate(dl, renderer, team, place, lo, hi, false);
    if (!p.uid) return;
    if (hover && place != team.place) {
        dl->AddRectFilled(lo, hi, kTheme.hover, U(kTheme.round_player));
        if (v.dragged && !p.refuses) team_outline(dl, lo, hi, kCyan, 3);
    }
    if (v.fp[place] < v.fp_max[place]) {  // only of who is tired
        const float high = U(3), w = (hi.y - lo.y) * 1.2f - U(4), left = lo.x + U(2), low = hi.y - U(1);
        dl->AddRectFilled(ImVec2(left, low - high - U(1)), ImVec2(left + w, low), rgba(0, 0, 0, 0.6f));
        dl->AddRectFilled(ImVec2(left, low - high), ImVec2(left + w * float(v.fp[place]) / float(v.fp_max[place]), low), kTheme.fp);
    }
    const bool held = p.locked && p.captain;  // the plate shows the padlock of the others
    if ((held || v.key == place) && !p.rated) {
        const ImVec2 c(hi.x - U(4), lo.y + U(3));
        const ImU32 ground = held ? kTheme.soft : kTheme.on;
        dl->AddCircleFilled(c, U(11), kTheme.ground);
        dl->AddCircleFilled(c, U(9.5f), ground);
        icon(dl, held ? "lock" : "star", c, U(13), kTheme.on_ink, ground, 0);
    }
}

// What the mouse does with a card between two pictures. True: the one carried follows it.
bool form_drag(const FormationView& v) {
    FormDrag& d = g_form_drag;
    const PageMouse& m = g_kit.mouse;
    if (!m.inside) return false;
    const int over = std::exchange(d.over, -1);
    if ((m.clicked || m.grab) && !m.lost) {  // before the button's end: a quick click can hold both
        if (v.mode == FormMode::Carry && over >= 0 && !m.grab) g_kit.clicked = kFormPick + over;
        d.place = v.mode != FormMode::Carry && v.mode != FormMode::Options ? over : -1;
        d.moving = false;
        d.from = ImVec2(m.x, m.y);
    }
    if (m.lost || !m.held) {
        if (d.place >= 0 && d.moving) g_kit.clicked = !m.lost && over >= 0 && over != d.place ? kFormDrop + over : int(kFormLetGo);
        else if (d.place >= 0 && !m.lost && over == d.place) g_kit.clicked = kFormPick + over;  // pressed and let go: a click
        d.place = -1;
        d.moving = false;
        return false;
    }
    if (d.place < 0) return false;
    if (!d.moving) {
        if (std::hypot(m.x - d.from.x, m.y - d.from.y) < U(6)) return false;
        d.moving = true;
        d.before = d.place;
        g_kit.clicked = kFormDrag + d.place;
        return false;
    }
    if (!v.dragged || v.carried < 0) return false;  // not yet, or refused
    if (over >= 0 && over != d.before) g_kit.clicked = kFormOver + (d.before = over);
    return true;
}

// The plate that follows the mouse.
void form_held(ImDrawList* dl, SDL_Renderer* renderer, const FormationView& v, float side) {
    const PageMouse& m = g_kit.mouse;
    const float high = side * 0.31f;
    const ImVec2 lo(m.x - side * 0.3f, m.y - high * 0.6f), hi(lo.x + side, lo.y + high);
    TeamView held;
    held.team[0] = v.players[v.carried];
    held.place = -1;
    glow(dl, lo, hi, 0, rgba(0, 0, 0, 0.55f), U(18), U(8));
    team_plate(dl, renderer, held, 0, lo, hi, false);
    team_outline(dl, lo, hi, kOrange, 3);
}

}  // namespace

int themed_formation_page(Config& config, SDL_Renderer* renderer, const FormationView& v, const PageMouse& mouse);  // themed_formation.h

int formation_page(Config& config, SDL_Renderer* renderer, const FormationView& v, const PageMouse& mouse) {
    if (v.theme != PageTheme::None) return themed_formation_page(config, renderer, v, mouse);
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1;
    static float mouse_x = 0, mouse_y = 0;  // the mouse looks at a formation when it moves
    const bool moved = mouse.inside && (mouse.x != mouse_x || mouse.y != mouse_y);
    if (mouse.inside) mouse_x = mouse.x, mouse_y = mouse.y;
    const float top = 84 * fit, bottom = 452 * fit;
    team_stadium(dl, f.W, top, bottom, fit);
    float x = x0 + kit_text(dl, g_fonts.heavy, 40, x0, 46 * fit, kTheme.title, L("Formation"), f.cw * 0.3f) + U(28);
    if (v.ready) {
        if (!v.team.empty()) x += kit_text(dl, g_fonts.heavy, 24, x, 46 * fit, kTheme.title, v.team.c_str(), f.cw * 0.2f) + U(18);
        const bool free = v.mode == FormMode::Team || v.mode == FormMode::Shapes;
        const float cy = 46 * fit;
        x += kit_text(dl, g_fonts.heavy, 24, x, cy, kTheme.accent, v.name.c_str(), (x1 - x) * 0.4f) + U(18);
        const std::string about = [&] {  // on one line
            std::string s = v.about;
            std::replace(s.begin(), s.end(), '\n', ' ');
            return s;
        }();
        kit_text(dl, g_fonts.text, 16, x, cy + U(2), kTheme.soft, about.c_str(), x1 - x);

        // The pitch, the strength of the lines, the bench: those of the Players page.
        TeamView team;
        std::copy(std::begin(v.players), std::end(v.players), team.team);
        team.place = v.mode == FormMode::Shapes ? -1 : v.place, team.carried = v.carried, team.dragged = v.dragged;
        std::copy(std::begin(v.swapped), std::end(v.swapped), team.swapped), team.fresh = v.moved;
        const bool bench = v.pitch == kFormEleven;
        const float bench_w = bench ? 178 * fit : 0, bench_x = x1 - bench_w, plate_h = 44 * fit;
        const float plate = std::min(152 * fit, (bench_x - x0) / 4.6f);
        const team::PitchBox box = {x0 + plate * 0.62f + (f.cw > 1100 * fit ? 34 * fit : 0), bench_x - plate * 0.5f - 24 * fit, top + 40 * fit, bottom - 62 * fit, plate + 14 * fit, plate_h + 13 * fit};
        const auto spots = team::lay_pitch(v.next, box);
        if (v.changes) {
            const auto before = team::lay_pitch(v.now, box);
            for (size_t i = 0; i < spots.size(); i++) {
                if (int(i) >= v.pitch) break;
                const ImVec2 from(before[i].x, before[i].y), to(spots[i].x, spots[i].y);
                if (std::hypot(from.x - to.x, from.y - to.y) < U(6)) continue;
                form_trace(dl, from, to);
                dl->AddCircleFilled(from, U(7), kTheme.accent);
            }
        }
        std::array<int, kFormEleven> order;  // the nearest last: they are in front
        for (int i = 0; i < kFormEleven; i++) order[size_t(i)] = i;
        std::sort(order.begin(), order.end(), [&](int a, int b) { return spots[size_t(a)].y < spots[size_t(b)].y; });
        for (const int i : order) {
            if (i >= v.pitch) continue;
            const team::PitchSpot& at = spots[size_t(i)];
            const ImVec2 lo(std::floor(at.x - plate / 2), std::floor(at.y - plate_h / 2));
            form_card(dl, renderer, v, team, i, lo, ImVec2(lo.x + plate, lo.y + plate_h));
        }
        if (!v.nobody && v.pitch == kFormEleven) team_strengths(dl, spots, v.strength, v.strength_after, plate, bottom, fit);
        if (bench) {
            const ImVec2 bench_lo(bench_x, top + 6 * fit), bench_hi(x1, bottom - 6 * fit);
            theme_panel(dl, bench_lo, bench_hi, kTheme.round_line);
            team_heading(dl, "shirt", L("Bench"), bench_x + 12 * fit, bench_lo.y + 18 * fit, bench_w - 24 * fit);
            const float each = (bench_hi.y - bench_lo.y - 48 * fit) / float(kFormPlaces - kFormEleven);
            for (int i = kFormEleven; i < kFormPlaces; i++) {
                const float cy = bench_lo.y + 40 * fit + each * (float(i - kFormEleven) + 0.5f);
                form_card(dl, renderer, v, team, i, ImVec2(bench_x + 10 * fit, cy - 20.5f * fit), ImVec2(x1 - 10 * fit, cy + 20.5f * fit));
            }
        }
        if (v.nobody) kit_text(dl, g_fonts.bold, 20, x0, bottom - 34 * fit, kTheme.title, L("Nobody chosen yet"), bench_x - x0 - U(20), 0.5f);

        // The club's formations.
        const float list = bottom + 18 * fit, end = f.H - 58 * fit, gap = 8 * fit;
        const float w = (x1 - 14 * fit - x0 + gap) / kFormColumns, h = (end - list + gap) / kFormRows;
        for (int i = 0; i < kFormShown; i++) {
            const FormShape& s = v.shown[i];
            if (!s.item) continue;
            const int line = v.scroll + i;
            const ImVec2 a(x0 + w * float(i % kFormColumns), list + h * float(i / kFormColumns)), b(a.x + w - gap, a.y + h - gap);
            const bool on = v.mode == FormMode::Shapes && line == v.line, taken = line == v.current;
            const bool hover = free && kit_zone(a, b, kFormSet + line);
            if (hover && !on && moved && g_kit.clicked < 0 && g_form_drag.place < 0) g_kit.clicked = kFormLook + line;
            theme_plate(dl, a, b, on ? Plate::Chosen : hover ? Plate::Hover : Plate::Normal);
            if (taken && !on) outline(dl, a, b, 0, kTheme.on, U(2), -1, U(kTheme.round_line));
            const float pw = std::min((b.y - a.y - 14 * fit) * 1.45f, (b.x - a.x) * 0.36f), ph = pw / 1.45f, py = (a.y + b.y - ph) / 2, tx = a.x + pw + 18 * fit;
            form_small(dl, ImVec2(a.x + 8 * fit, py), ImVec2(a.x + 8 * fit + pw, py + ph), s.at,
                       on ? kTheme.on_soft : kTheme.edge, on ? kTheme.on_ink : taken ? kTheme.accent : kTheme.title);
            const float wrap = b.x - tx - U(8);
            const float px = form_name_px(s.name, wrap);
            const ImVec2 ts = text_size(g_fonts.heavy, px, s.name.c_str(), wrap);
            text_at(dl, g_fonts.heavy, px, ImVec2(tx, (a.y + b.y - ts.y) / 2), on ? kTheme.on_ink : kTheme.title, s.name.c_str(), wrap);
        }
        if (v.count > kFormShown) page_scroll(dl, x1 - 5 * fit, list, end, v.scroll, kFormShown, (v.count + kFormColumns - 1) / kFormColumns * kFormColumns);

        if (form_drag(v)) form_held(dl, renderer, v, plate);
        const TeamPlayer& who = v.players[v.place];
        switch (v.mode) {
            case FormMode::Team:
                f.action("b", L("Leave"), kFormBack, true);
                f.action("y", L("Options"), kFormOptionsOpen, true);
                f.action("x", L("Formations"), kFormShapes, v.count > 0);
                f.action("a", L("Move"), kFormOk, who.uid && !v.locked[v.place]);
                if (v.other_form) f.action("r", L("Change form"), kFormChange, true);
                break;
            case FormMode::Carry:
                f.action("b", L("Back"), kFormBack, true);
                f.action("a", L("Put here"), kFormOk, !v.refuses[v.place]);
                break;
            case FormMode::Shapes:
                f.action("b", L("Back"), kFormBack, true);
                f.action("a", L("Choose"), kFormOk, true);
                break;
            case FormMode::Options: {
                f.action("b", L("Back"), kFormBack, true);
                const char* const options[kFormOptions] = {L("Formations"), L("Key player"), L("Equipment"), L("Techniques"), L("Items"), L("Players")};
                const bool can[kFormOptions] = {v.count > 0, who.uid != 0, v.can_screens, v.can_screens, v.can_screens && v.bag_open, v.can_players};
                const int before = g_kit.clicked;
                kit_menu(dl, who.uid ? who.name.c_str() : L("Formation"), options, v.options, v.option, kFormOption, can, ImVec2((x0 + x1) / 2, (top + bottom) / 2));
                if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kFormBack;
                break;
            }
        }
        const char* const says = v.refused ? L("This team cannot play like this.")
                                 : v.mode == FormMode::Team && !f.gamepad && !v.nobody ? L("Drag a player onto another to swap them.") : "";
        if (v.refused || text_size(g_fonts.text, 15, says).x <= f.right - x0)  // the hint goes when the keys take its place
            kit_text(dl, g_fonts.text, 15, x0, f.H - 30 * fit, v.refused ? kTheme.less : kTheme.soft, says, f.right - x0);
    }
    return f.end(v.dark);
}
