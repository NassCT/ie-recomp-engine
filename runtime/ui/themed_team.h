// The "Players" page in the two looks of themes.h, over the same view and with the same areas as team_page.h.

namespace {

// What a place shows beside the player: the level, what the reserve is sorted by, or what the team wins or loses there.
struct PlaceNumber {
    char text[16] = "";
    int sign = 0;  // of a gain
    bool gain = false;
};
PlaceNumber place_number(const TeamView& v, const TeamPlayer& p, int place) {
    PlaceNumber out;
    out.gain = p.rated && v.carried != place;
    if (out.gain) out.sign = (p.gain > 0) - (p.gain < 0), std::snprintf(out.text, sizeof out.text, p.gain ? "%+d" : "=", p.gain);
    else std::snprintf(out.text, sizeof out.text, "%d", place >= kTeamPlayers && v.sort >= kTeamByFp ? p.value : p.level);
    return out;
}

// The marks of a place, the same in both looks: chosen, carried, under the mouse, changed a moment ago.
void place_marks(const Big& b, const TeamView& v, const TeamPlayer& p, int place, float x, float y, float w, float h, bool hover, float round) {
    const bool chosen = v.place == place, carried = v.carried == place;
    if (p.arriving) b.frame(x, y, w, h, 4, b.look.more, round);
    if (carried) b.frame(x, y, w, h, 4, rgba(255, 211, 77), round);
    else if (chosen) b.frame(x, y, w, h, 4, b.look.chosen_edge, round);
    else if (hover && v.dragged && !p.refuses) b.frame(x, y, w, h, 4, b.orange ? kEmberSoft : rgba(132, 224, 248), round);
    if (v.fresh > 0 && (v.swapped[0] == place || v.swapped[1] == place)) b.box(x, y, w, h, rgba(255, 255, 255, 0.75f * v.fresh), round);
}

// Of the energy or the technique points, what the chosen player has more than the carried one, or less.
void gauge_change(const Big& b, const TeamView& v, int tp, float x, float cy, float room) {
    if (!v.compared) return;
    const int more = tp ? v.tp_max - v.other_tp : v.fp_max - v.other_fp;
    char text[16];
    std::snprintf(text, sizeof text, more ? "%+d" : "=", more);
    b.say(x, cy, b.orange ? 16 : 20, !more ? b.look.soft : more > 0 ? b.look.more : b.look.less, text, room, 0, b.orange ? Say::Small : Say::Bold);
}

// --- Orange ---

void orange_position(const Big& b, float x, float cy, int position, ImU32 ink, ImU32 ground) {
    b.box(x, cy - 13, 44, 26, ink);
    b.box(x + 3, cy - 10, 38, 20, ground);
    std::string word = kit_position(position, false);
    if (const size_t accent = word.find("\u00C9"); accent != std::string::npos) word.replace(accent, 2, "E");  // too small for one
    b.say(x + 3, cy, 16, ink, word, 38, 0.5f, Say::Small);
}

// A row of the lists: the position and the face, the name, the number. `kind`: 0 the first four, 1 the team, 2 its bench, 3 the reserve.
void orange_place(const Big& b, SDL_Renderer* renderer, const TeamView& v, const TeamPlayer& p, int place, float x, float y, float w, int kind, bool free) {
    constexpr ImU32 kRow[4] = {rgba(255, 140, 28), rgba(222, 82, 0), rgba(176, 62, 8), kAsh};
    constexpr ImU32 kCell[4] = {rgba(247, 122, 16), rgba(198, 66, 0), rgba(150, 48, 6), kAshCell};
    const float h = 46, face = kind == 3 ? 84 : 96, number = 44;
    const ImU32 line = kind == 3 ? kAshDeep : b.look.line;
    const bool hover = place >= 0 && team_touch(p, place, b.at(x, y), b.at(x + w, y + h), free);
    const bool carried = v.carried == place && place >= 0, dim = p.uid && (carried || p.refuses);
    b.box(x, y, w, h, line);
    b.box(x, y, face, h - 4, kCell[kind]), b.box(x + face + 4, y, w - face - number - 8, h - 4, kRow[kind]), b.box(x + w - number, y, number, h - 4, kCell[kind]);
    if (hover) b.box(x, y, w, h - 4, rgba(255, 255, 255, 0.16f));
    if (p.uid) {
        const float cy = y + 21;
        orange_position(b, x + 4, cy, p.position, kind == 3 ? kAshInk : rgba(255, 206, 90), kind == 3 ? kAshDeep : line);
        b.picture(renderer, p, x + (kind == 3 ? 46 : 48), y, kind == 3 ? 38 : 46, 42, 1, 1.12f);
        const float name_x = x + face + (kind == 3 ? 6 : 12), room = x + w - number - 4 - name_x;
        const bool sign = p.captain || p.locked;
        b.say(name_x, cy, 36, IM_COL32_WHITE, p.name, room - (sign ? 18 : 0));
        if (p.locked) b.mark("lock", x + w - number - 14, cy, 18, IM_COL32_WHITE, kRow[kind]);
        else if (p.captain) b.say(x + w - number - 22, cy, 24, rgba(255, 224, 140), "C", 16, 0.5f, Say::Bold);
        const PlaceNumber n = place_number(v, p, place);
        if (n.gain && n.sign) b.box(x + w - number, y, number, h - 4, n.sign > 0 ? rgba(24, 132, 58) : rgba(140, 16, 24));
        b.say(x + w - number, cy, 24, IM_COL32_WHITE, n.text, number, 0.5f, Say::Bold);
        if (dim) b.box(x, y, w, h - 4, rgba(16, 24, 32, 0.55f));
    }
    if (place >= 0) place_marks(b, v, p, place, x, y - 4, w, h + 4, hover, 0);
}

// The chosen player: who they are, the seven stats, the techniques; beside the carried one, what changes.
void orange_sheet(const Big& b, SDL_Renderer* renderer, const TeamView& v) {
    constexpr float x = 852, y = 92, w = 392, h = 532;
    b.box(x - 4, y - 4, w + 8, h + 8, kEmberList);
    b.box(x, y, w, h, kEmberLine), b.box(x + 4, y + 4, w - 8, h - 8, kEmber);
    const TeamPlayer& p = v.chosen;
    if (!p.uid) return;
    b.box(x + 4, y + 4, 150, 150, kEmberLine), b.box(x + 4, y + 4, 146, 146, kEmberFace);
    b.picture(renderer, p, x + 4, y + 4, 146, 146);
    const float left = x + 166, room = x + w - 14 - left, mark = 28;
    const ImU32 soft = kEmberSoft;
    b.say(left, y + 26, 36, IM_COL32_WHITE, p.name, room);
    orange_position(b, left, y + 62, p.position, rgba(255, 206, 90), rgba(107, 49, 8));
    if (p.element >= 1 && p.element <= 4) {
        const float ex = left + 56;
        b.box(ex, y + 62 - mark / 2, mark, mark, kCard[p.element][1]), b.frame(ex, y + 62 - mark / 2, mark, mark, 2, IM_COL32_WHITE);
        b.mark(std::array{"", "wind", "wood", "fire", "earth"}[size_t(p.element)], ex + mark / 2, y + 62, 20, IM_COL32_WHITE, kCard[p.element][1]);
        b.say(ex + mark + 8, y + 62, 24, soft, team_element(p.element), x + w - 14 - ex - mark - 8);
    }
    char text[96], level[32];
    const float used = b.say(left, y + 94, 24, soft, L("Lv."), 60) + 6;
    std::snprintf(text, sizeof text, "%d", p.level);
    b.say(left + used, y + 94, 24, IM_COL32_WHITE, text, 50, 0, Say::Bold);
    if (v.number > 0) {
        std::snprintf(text, sizeof text, L("No. %d"), v.number);
        b.say(left + 110, y + 94, 24, soft, text, room - 110, 1);
    }
    for (int i = 0; i < 2; i++) {
        const float gx = left + float(i) * 112;
        b.say(gx, y + 122, 24, i ? b.look.tp : b.look.fp, i ? L("TP") : L("FP"), 34, 0, Say::Bold);
        std::snprintf(text, sizeof text, "%d", i ? v.tp_max : v.fp_max);
        b.say(gx + 40, y + 122, 24, IM_COL32_WHITE, text, 60);
        gauge_change(b, v, i, gx + 78, y + 122, 34);
        const float full = 96, part = float(i ? v.tp : v.fp) / float(std::max(1, i ? v.tp_max : v.fp_max));
        b.box(gx, y + 138, full, 8, kEmberDeep), b.box(gx + 2, y + 140, (full - 4) * std::clamp(part, 0.0f, 1.0f), 4, i ? b.look.tp : b.look.fp);
    }
    const float top = y + 158, step = 27;
    for (int i = 0; i < 7; i++) {
        const float cy = top + step * float(i) + step / 2;
        if (i % 2 == 0) b.box(x + 8, cy - step / 2, w - 16, step, kEmberBand);
        b.say(x + 16, cy, 24, kEmberSoft, kit_stat(i), 150);
        std::snprintf(text, sizeof text, "%d", v.stats[i]);
        b.say(x + 164, cy, 24, IM_COL32_WHITE, text, 44, 1, Say::Bold);
        if (v.compared) {
            const int more = v.stats[i] - v.other[i];
            std::snprintf(text, sizeof text, more ? "%+d" : "=", more);
            b.say(x + 226, cy, 24, !more ? soft : more > 0 ? b.look.more : b.look.less, text, 60, 0, Say::Bold);
            continue;
        }
        b.box(x + 226, cy - 6, 150, 12, kEmberDeep);
        b.box(x + 228, cy - 4, 146 * std::clamp(float(v.stats[i]) / 99, 0.02f, 1.0f), 8, rgba(247, 165, 16));
    }
    const int lines = std::min(int(v.techniques.size()) + v.unknown, 6);
    const float first = top + step * 7 + 6, high = std::min(30.0f, (y + h - 6 - first) / 6);
    for (int i = 0; i < lines; i++) {
        const float cy = first + high * float(i) + high / 2;
        if (i % 2 == 0) b.box(x + 8, cy - high / 2, w - 16, high, kEmberBand);
        if (i >= int(v.techniques.size())) {
            b.say(x + 52, cy, 24, b.look.off, L("To learn"), 260);
            continue;
        }
        const TeamTechnique& t = v.techniques[size_t(i)];
        const size_t kind = size_t(std::clamp(t.kind, 0, 5));
        b.box(x + 14, cy - 12, 26, 24, team_shade(kKitKind[kind], IM_COL32_BLACK, 0.25f));
        b.mark(kTeamKindIcons[kind], x + 27, cy, 19, IM_COL32_WHITE, team_shade(kKitKind[kind], IM_COL32_BLACK, 0.25f));
        std::snprintf(text, sizeof text, "%d", t.cost);
        const bool costs = t.kind != 5 && t.cost > 0;
        std::snprintf(level, sizeof level, "%s%s%s%.0d", technique_badge(t.sign), t.sign && t.level > 0 ? " " : "", t.level > 0 ? L("Lv.") : "", std::max(0, t.level));
        const float grown = b.wide(16, level, Say::Small), name_w = b.say(x + 52, cy, 24, IM_COL32_WHITE, t.name, w - 74 - grown - (costs ? 72 : 10));
        b.say(x + 60 + name_w, cy, 16, b.look.title, level, grown + 2, 0, Say::Small);
        if (!costs) continue;
        const float cost = b.wide(24, text, Say::Bold);
        b.say(x + w - 18 - cost, cy, 24, b.look.tp, text, cost + 2, 0, Say::Bold);
        b.say(x + w - 18 - cost - 22, cy, 16, b.look.tp, L("TP"), 20, 0, Say::Small);
    }
}

// --- White ---

void card_ground(const Big& b, float x, float y, float w, float h, int element, float round, ImDrawFlags corners = ImDrawFlags_RoundCornersAll, float dim = 0) {
    const ImU32* const colour = kCard[std::clamp(element, 0, 4)];
    const int first = b.dl->VtxBuffer.Size;
    b.dl->AddRectFilled(b.at(x, y), b.at(x + w, y + h), IM_COL32_WHITE, b.corner(round) * b.s, corners);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(b.dl, first, b.dl->VtxBuffer.Size, b.at(x, y), b.at(x + w * 0.4f, y + h), team_shade(colour[0], kNight, dim), team_shade(colour[1], kNight, dim));
}

void white_place(const Big& b, SDL_Renderer* renderer, const TeamView& v, const TeamPlayer& p, int place, float x, float y, bool free) {
    constexpr float w = 112, h = 104;
    const bool hover = place >= 0 && team_touch(p, place, b.at(x, y), b.at(x + w, y + h), free);
    if (!p.uid) {
        b.box(x, y, w, h, faded(b.look.mesh, b.theme == PageTheme::VictoryLight ? 0.75f : 0.28f), 8);
        b.frame(x, y, w, h, 3, b.look.track, 8);
        if (place >= 0) place_marks(b, v, p, place, x - 2, y - 2, w + 4, h + 4, hover, 9);
        return;
    }
    const bool dim = p.refuses || (v.carried == place && place >= 0);
    b.box(x, y + 3, w, h, b.look.edge, 9);
    b.box(x, y, w, h, b.look.border, 9);
    card_ground(b, x + 3, y + 3, w - 6, h - 6, p.element, 6);
    b.picture(renderer, p, x + 16, y + 3, 80, 76);
    if (hover) b.box(x + 3, y + 3, w - 6, h - 6, rgba(255, 255, 255, 0.2f), 6);
    b.dl->AddRectFilled(b.at(x + 3, y + h - 29), b.at(x + w - 3, y + h - 3), rgba(13, 27, 48, 0.87f), b.corner(6) * b.s, ImDrawFlags_RoundCornersBottom);
    if (p.element >= 1 && p.element <= 4) b.mark(std::array{"", "wind", "wood", "fire", "earth"}[size_t(p.element)], x + 16, y + h - 16, 17, IM_COL32_WHITE, kNight);
    b.say(x + 28, y + h - 16, 20, IM_COL32_WHITE, p.name, w - 34, 0, Say::Bold);
    const PlaceNumber n = place_number(v, p, place);
    const float nw = b.wide(22, n.text, Say::Bold) + 10;
    b.box(x + 3, y + 3, nw, 25, !n.gain || !n.sign ? rgba(13, 27, 48, 0.8f) : n.sign > 0 ? rgba(20, 130, 60) : rgba(196, 40, 34), 5);
    b.say(x + 3, y + 15, 22, IM_COL32_WHITE, n.text, nw, 0.5f, Say::Bold);
    const char* const where = kit_position(p.position, false);
    const float pw = b.wide(17, where, Say::Bold) + 8;
    b.box(x + w - 3 - pw, y + 3, pw, 22, p.bench ? rgba(255, 180, 0) : rgba(13, 27, 48, 0.8f), 5);
    b.say(x + w - 3 - pw, y + 14, 17, p.bench ? kNight : IM_COL32_WHITE, where, pw, 0.5f, Say::Bold);
    if (p.locked) b.mark("lock", x + w - 15, y + 40, 18, IM_COL32_WHITE, kNight);
    else if (p.captain) b.box(x + w - 25, y + 29, 20, 20, kSun, 10), b.say(x + w - 25, y + 39, 16, kNight, "C", 20, 0.5f, Say::Bold);
    if (dim) b.box(x, y, w, h, b.look.fog, 9);
    if (place >= 0) place_marks(b, v, p, place, x - 4, y - 4, w + 8, h + 8, hover, 12);
}

// The seven stats around a centre, the carried player's under the chosen one's.
void white_radar(const Big& b, const TeamView& v, float cx, float cy, float r) {
    const auto corner = [&](int i, float from) {
        const float a = -IM_PI / 2 + float(i) * 2 * IM_PI / 7;
        return ImVec2(b.ox + (cx + from * std::cos(a)) * b.s, b.oy + (cy + from * std::sin(a)) * b.s);
    };
    ImVec2 at[7];
    const auto ring = [&](float from) {
        for (int i = 0; i < 7; i++) at[i] = corner(i, from);
    };
    ring(r);
    b.dl->AddConvexPolyFilled(at, 7, b.look.tile);
    for (const float part : {1.0f, 0.75f, 0.5f, 0.25f}) ring(r * part), b.dl->AddPolyline(at, 7, b.look.mesh, ImDrawFlags_Closed, 1.5f * b.s);
    for (int i = 0; i < 7; i++) b.dl->AddLine(corner(i, 0), corner(i, r), b.look.mesh, b.s);
    int most = 40;  // the scale: the best of the stats seen, at least this
    for (int i = 0; i < 7; i++) most = std::max({most, v.stats[i], v.compared ? v.other[i] : 0});
    const auto shape = [&](const int (&stats)[7], ImU32 col) {
        for (int i = 0; i < 7; i++) at[i] = corner(i, r * std::clamp(float(stats[i]) / float(most), 0.04f, 1.0f));
        b.dl->AddConcavePolyFilled(at, 7, faded(col, 0.45f));
        b.dl->AddPolyline(at, 7, col, ImDrawFlags_Closed, 3 * b.s);
    };
    if (v.compared) shape(v.other, rgba(240, 130, 20));
    shape(v.stats, b.look.accent);
    char text[32];
    for (int i = 0; i < 7; i++) {
        const float a = -IM_PI / 2 + float(i) * 2 * IM_PI / 7, dx = std::cos(a), room = 96;
        const float x = cx + (r + 11) * dx, y = cy + (r + 12) * std::sin(a) + (i == 0 ? -26.0f : i == 3 || i == 4 ? 8.0f : -8.0f);
        const float left = i == 0 ? x - room / 2 : dx > 0 ? x : x - room, align = i == 0 ? 0.5f : dx > 0 ? 0.0f : 1.0f;
        b.say(left, y, 18, b.look.soft, kit_stat(i), room, align, Say::Bold);
        const int more = v.stats[i] - v.other[i];
        if (v.compared) std::snprintf(text, sizeof text, more ? "%d (%+d)" : "%d (=)", v.stats[i], more);
        else std::snprintf(text, sizeof text, "%d", v.stats[i]);
        b.say(left, y + 20, 23, !v.compared || !more ? b.look.title : more > 0 ? b.look.more : b.look.less, text, room, align, Say::Bold);
    }
}

void white_sheet(const Big& b, SDL_Renderer* renderer, const TeamView& v, const std::string& words) {
    constexpr float x = 712, y = 92, w = 540, h = 536;
    b.card(x, y, w, h, 10);
    const TeamPlayer& p = v.chosen;
    if (!p.uid) return;
    card_ground(b, x, y, w, 112, p.element, 10, ImDrawFlags_RoundCornersTop);
    b.picture(renderer, p, x + 14, y, 112, 112);
    const std::string& name = v.full_name.empty() ? p.name : v.full_name;
    char text[96];
    std::snprintf(text, sizeof text, "%d", p.level);
    const float level = b.wide(46, text, Say::Bold);
    b.say(x + w - 20 - level, y + 38, 46, IM_COL32_WHITE, text, level + 2, 0, Say::Bold);
    b.say(x + w - 28 - level - 60, y + 44, 24, IM_COL32_WHITE, L("Lv."), 60, 1, Say::Bold);
    b.say(x + 140, y + 34, 36, IM_COL32_WHITE, name, w - 256 - level, 0, Say::Bold);
    float at = x + 140;
    if (p.element >= 1 && p.element <= 4) {
        b.mark(std::array{"", "wind", "wood", "fire", "earth"}[size_t(p.element)], at + 13, y + 78, 26, IM_COL32_WHITE, kCard[p.element][1]);
        at += 34 + b.say(at + 34, y + 78, 24, IM_COL32_WHITE, team_element(p.element), 90, 0, Say::Bold) + 12;
    }
    const char* const where = kit_position(p.position, true);
    const float pw = b.wide(22, where, Say::Bold) + 20;
    b.box(at, y + 63, pw, 30, rgba(13, 27, 48, 0.67f), 5), b.say(at, y + 78, 22, IM_COL32_WHITE, where, pw, 0.5f, Say::Bold);
    at += pw + 12;
    if (v.number > 0) std::snprintf(text, sizeof text, L("No. %d"), v.number), b.say(at, y + 78, 24, IM_COL32_WHITE, text, x + w - 20 - at, 0, Say::Bold);
    for (int i = 0; i < 2; i++) {
        const float gx = x + 22 + float(i) * 140, used = b.say(gx, y + 134, 24, i ? b.look.tp : b.look.fp, i ? L("TP") : L("FP"), 40, 0, Say::Bold) + 8;
        std::snprintf(text, sizeof text, "%d/%d", i ? v.tp : v.fp, i ? v.tp_max : v.fp_max);
        const float shown = b.say(gx + used, y + 134, 24, b.look.ink, text, 100, 0, Say::Bold);
        gauge_change(b, v, i, gx + used + shown + 6, y + 134, 146 - used - shown - 8);
    }
    white_radar(b, v, x + 162, y + 294, 58);
    const int lines = std::min(int(v.techniques.size()) + v.unknown, 6);
    const char* const kinds[6] = {"", L("DRIBBLE"), L("BLOCK"), L("SHOT"), L("CATCH"), L("SKILL")};
    for (int i = 0; i < lines; i++) {
        const float tx = x + 314, tw = w - 330, high = 48, ty = y + 124 + 52 * float(i);
        b.box(tx, ty, tw, high, b.look.tile, 6);
        if (i >= int(v.techniques.size())) {
            b.say(tx + 48, ty + high / 2, 22, b.look.off, L("To learn"), tw - 56, 0, Say::Bold);
            continue;
        }
        const TeamTechnique& t = v.techniques[size_t(i)];
        const size_t kind = size_t(std::clamp(t.kind, 0, 5));
        card_ground(b, tx, ty, 38, high, t.element, 6, ImDrawFlags_RoundCornersLeft);
        b.mark(kTeamKindIcons[kind], tx + 19, ty + high / 2, 24, IM_COL32_WHITE, kCard[std::clamp(t.element, 0, 4)][1]);
        b.say(tx + 46, ty + 14, 21, b.look.ink, t.name, tw - 52, 0, Say::Bold);
        if (t.kind != 5 && t.cost > 0) std::snprintf(text, sizeof text, "%s · %s %d", kinds[kind], L("TP"), t.cost);
        else std::snprintf(text, sizeof text, "%s", kinds[kind]);
        std::string line = text;
        if (t.level > 0) line += std::string(" · ") + L("Lv.") + std::to_string(t.level);
        if (t.sign) line += std::string(" · ") + technique_badge(t.sign);
        b.say(tx + 46, ty + 35, 18, b.look.soft, line, tw - 52, 0, Say::Bold);
    }
    b.box(x + 22, y + 444, w - 44, 2, b.look.track);
    b.lines(x + 22, y + 464, 21, 26, b.look.ink, words, w - 44, 3);
}

// --- Both: what opens over the page ---

// What sorts and filters, over the team: the reserve changes as the choices do.
void big_arrange(const Big& b, const TeamView& v) {
    constexpr float x = 40, y = 96, w = 536, h = 464, cell = 126, gap = 8, high = 36;
    b.panel(x, y, w, h);
    float at = y + 14;
    const auto title = [&](const char* text) { b.say(x + 14, at + 14, 24, b.look.title, text, w - 28, 0, Say::Bold), at += 34; };
    const auto chip = [&](int i, float cx, float cw, const char* label, bool on, int element) {
        const bool hover = b.zone(cx, at, cw, high, kTeamArrangeItem + i), here = v.line == i;
        b.box(cx, at, cw, high, on ? b.look.chosen : hover ? b.look.cell : b.look.row, b.orange ? 0.0f : 6.0f);
        if (here) b.frame(cx - 3, at - 3, cw + 6, high + 6, 3, b.look.chosen_edge, b.orange ? 0.0f : 8.0f);
        if (element) b.mark(std::array{"", "wind", "wood", "fire", "earth"}[size_t(element)], cx + 18, at + high / 2, 20, on ? b.look.on_ink : b.look.ink, b.look.row);
        const float from = element ? 32.0f : 5.0f;
        b.say(cx + from, at + high / 2, b.orange ? 24 : 20, on ? b.look.on_ink : b.look.ink, label, cw - from - 5, 0.5f, Say::Plain);
        if (i && i < kTeamSorts && on) team_arrow(b.dl, b.at(cx + cw - 9, 0).x, b.at(0, at + 9).y, team_up(v), b.look.on_ink);
    };
    const auto chips = [&](int first, int count, auto&& label, auto&& on, bool elements) {
        for (int i = 0; i < count; i++) {
            chip(first + i, x + 11 + float(i % 4) * (cell + 3), cell, label(i), on(i), elements ? i + 1 : 0);
            if (i % 4 == 3 || i == count - 1) at += high + gap;
        }
        at += 6;
    };
    title(L("Sort the reserve"));
    chips(0, kTeamSorts, team_sort, [&](int i) { return v.sort == i; }, false);
    title(L("Position"));
    chips(kTeamArrangePosition, 4, [](int i) { return kit_position(i + 1, false); }, [&](int i) { return v.position == i + 1; }, false);
    title(L("Element"));
    chips(kTeamArrangeElement, 4, [](int i) { return team_element(i + 1); }, [&](int i) { return v.element_shown == i + 1; }, true);
    chip(kTeamArrangeAll, x + 11, 2 * cell + 3, L("Show everyone"), false, 0);
}

// The line-ups, beside the team: its list shows the one under the marker.
void big_lineups(const Big& b, const TeamView& v) {
    constexpr float x = 584, y = 96, w = 664, h = 316, half = 314, high = 50;
    b.panel(x, y, w, h);
    b.say(x + 16, y + 26, 24, b.look.title, L("Best team"), half - 10, 0, Say::Bold), b.say(x + 342, y + 26, 24, b.look.title, L("Your line-ups"), half - 10, 0, Say::Bold);
    const char* const kinds[3] = {L("Balanced"), L("Attack first"), L("Defense first")};
    static ImVec2 mouse;  // the marker follows it only when it moves: the arrows may have gone elsewhere
    const bool moved = g_kit.mouse.inside && (mouse.x != g_kit.mouse.x || mouse.y != g_kit.mouse.y);
    if (g_kit.mouse.inside) mouse = ImVec2(g_kit.mouse.x, g_kit.mouse.y);
    for (int i = 0; i < kTeamLineups; i++) {
        const bool kept = i >= kTeamKept && i < kTeamUndo, here = v.line == i, on = v.lineups[i].on || kept;
        const float rx = x + (kept ? 338.0f : 12.0f), ry = y + 48 + 56 * float(i == kTeamUndo ? 3 : i % 3), save = kept ? 146.0f : 0;
        const bool over = b.over(rx, ry, half, high);
        if (over && !here && g_kit.clicked < 0 && moved) g_kit.clicked = kTeamLineupOver + i;
        b.row(rx, ry, half - save, high, here, on, over);
        char text[96];
        if (kept) std::snprintf(text, sizeof text, L("Line-up %d"), i - kTeamKept + 1);
        const char* const label = kept ? text : i == kTeamUndo ? L("As it was before") : kinds[i];
        const float cy = ry + high / 2 - 2, room = half - save - 32;
        if (kept) {
            b.say(rx + 18, cy - 10, b.orange ? 24 : 20, b.row_ink(here, true), label, room, 0, b.orange ? Say::Plain : Say::Bold);
            b.say(rx + 18, cy + 12, b.orange ? 16 : 18, here ? b.look.on_ink : b.look.soft, v.lineups[i].on ? v.lineups[i].formation.c_str() : L("Empty"), room, 0, b.orange ? Say::Small : Say::Plain);
            const bool saves = b.zone(rx + half - save + 6, ry + 4, save - 8, high - 10, kTeamLineupSave + i - kTeamKept);
            b.box(rx + half - save + 6, ry + 4, save - 8, high - 10, saves ? b.look.chosen : b.look.cell, b.orange ? 0.0f : 6.0f);
            b.say(rx + half - save + 9, cy, b.orange ? 24 : 20, saves ? b.look.on_ink : b.look.ink, v.lineups[i].on ? L("Replace") : L("Save"), save - 14, 0.5f, b.orange ? Say::Plain : Say::Bold);
        } else {
            b.say(rx + 18, cy, 24, b.row_ink(here, on), label, room, 0, b.orange ? Say::Plain : Say::Bold);
        }
        if (over && g_kit.mouse.clicked && !(kept && g_kit.mouse.x > b.at(rx + half - save, 0).x)) g_kit.clicked = kTeamLineup + i;
    }
    char text[128];
    if (v.missing) std::snprintf(text, sizeof text, L("Players who cannot take their place: %d"), v.missing), b.say(x + 342, y + 240, 18, b.look.less, text, half - 10);
    b.say(x + 16, y + h - 24, b.orange ? 24 : 18, b.look.soft, L("These numbers are our own reckoning, not the game's."), w - 32);
}

// The strength of the three lines, our own reckoning, under the team.
void big_strengths(const Big& b, const TeamView& v, float x, float cy, float w) {
    for (int k = 0; k < 3; k++) {
        const float at = x + w / 3 * float(k), used = b.say(at, cy, b.orange ? 24 : 21, b.look.soft, team_line(k), w / 3 - 80, 0, b.orange ? Say::Plain : Say::Bold) + 8;
        char text[16];
        std::snprintf(text, sizeof text, "%d", v.strength_after[k]);
        const float number = b.say(at + used, cy, b.orange ? 24 : 23, b.orange ? IM_COL32_WHITE : b.look.title, text, 40, 0, Say::Bold) + 6;
        const int more = v.strength_after[k] - v.strength[k];
        if (!more) continue;
        std::snprintf(text, sizeof text, "%+d", more);
        b.say(at + used + number, cy, b.orange ? 24 : 21, more > 0 ? b.look.more : b.look.less, text, w / 3 - used - number, 0, Say::Bold);
    }
}

}  // namespace

int themed_team_page(Config& config, SDL_Renderer* renderer, const TeamView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    const bool orange = b.orange, players = v.kind == TeamKind::Players;
    b.ground(players ? L("Players") : v.kind == TeamKind::Solo ? L("Solo") : L("Multiplayer"), "player");
    if (!v.ready) return b.end(v.dark);
    const bool free = v.mode == TeamMode::List || v.mode == TeamMode::Carry || v.mode == TeamMode::Typing;
    const bool filters = free || v.mode == TeamMode::Arrange;
    char text[256];
    int members = 0;
    for (const TeamPlayer& p : v.team) members += p.uid != 0;
    g_team_drag.over = -1;

    // The title's bar: the line-ups; who the team is for.
    {
        const float key = b.key("select", 0, 0, 0, false), w = b.wide(24, L("Line-ups"), Say::Bold), x = 1250 - w, cy = orange ? 29.0f : 38.0f;
        const bool on = v.mode == TeamMode::Lineups, hover = b.zone(x - key - 24, cy - 20, w + key + 34, 40, v.mode == TeamMode::List ? kTeamLineupsOpen : on ? kTeamBack : -1);
        if (hover || on) b.box(x - key - 24, cy - 20, w + key + 34, 40, rgba(255, 255, 255, 0.18f), 6);
        b.key("select", x - key - 12, cy, IM_COL32_WHITE);
        b.say(x, cy, 24, IM_COL32_WHITE, L("Line-ups"), w + 2, 0, Say::Bold);
        if (!players) b.say(480, cy, 24, IM_COL32_WHITE, v.team_name, 460);
    }

    // The two lists.
    const float list_x = orange ? 580 : 563, list_y = orange ? 142 : 130, list_w = orange ? 226 : 112, step = orange ? 46 : 118, list_b = list_y + step * float(v.layout.rows);
    if (orange) {
        b.box(36, 92, 792, 472, rgba(24, 24, 24)), b.box(40, 96, 784, 464, kEmberList);
        float x = 52 + b.say(52, 118, 24, IM_COL32_WHITE, L("Team"), 90) + 10;
        std::snprintf(text, sizeof text, "%d/%d", members, kTeamPlayers);
        x += b.say(x, 118, 24, b.look.title, text, 80, 0, Say::Bold) + 26;
        if (v.kind != TeamKind::Multi) {
            b.box(x, 109, 26, 18, rgba(255, 224, 140)), b.box(x + 4, 113, 18, 10, rgba(255, 140, 28));
            x += 34 + b.say(x + 34, 118, 24, b.look.title, L("With you and in challenges"), 230) + 22;
        }
        if (x < 480) b.box(x, 109, 26, 18, rgba(107, 49, 8)), b.box(x + 4, 113, 18, 10, rgba(176, 62, 8)), b.say(x + 34, 118, 24, b.look.title, L("Bench"), 570 - x - 34);
        b.box(48, 138, 258, 4, b.look.line), b.box(312, 138, 258, 4, b.look.line), b.box(580, 138, 226, 4, kAshDeep);
    } else {
        std::snprintf(text, sizeof text, "%s %d/%d", L("Team"), members, kTeamPlayers);
        const float x = 34 + b.say(34, 104, 25, b.look.title, text, 200, 0, Say::Bold) + 24;
        if (v.kind != TeamKind::Multi) {
            b.box(x, 97, 14, 14, kSun, 2), b.say(x + 22, 104, 21, b.look.gold, L("With you and in challenges"), 524 - x - 22, 0, Say::Bold);
            b.box(24, 121, 502, 122, rgba(255, 180, 0, 0.33f), 12), b.frame(24, 121, 502, 122, 3, kSun, 12);
        }
        b.box(552, 121, 146, 482, rgba(122, 92, 208, 0.2f), 12), b.frame(552, 121, 146, 482, 3, rgba(138, 111, 216), 12);
    }
    for (int i = 0; i < kTeamPlayers; i++) {
        const int kind = i < kTeamAcross && v.kind != TeamKind::Multi ? 0 : v.team[i].bench ? 2 : 1;
        if (orange) orange_place(b, renderer, v, v.team[i], i, i < 8 ? 48 : 312, 142 + 46 * float(i % 8), 258, kind, free);
        else white_place(b, renderer, v, v.team[i], i, 34 + 122.6f * float(i % 4), 130 + 118 * float(i / 4), free);
    }
    if (orange && v.kind != TeamKind::Multi && !(v.place < 4)) b.frame(44, 134, 266, 196, 4, rgba(255, 224, 140));
    const TeamPlayer nobody;
    for (int i = 0; i < v.layout.rows; i++) {
        const bool some = v.shown[i].uid != 0;
        if (orange) orange_place(b, renderer, v, some ? v.shown[i] : nobody, some ? v.shown_place[i] : -1, list_x, 142 + 46 * float(i), list_w, 3, free);
        else white_place(b, renderer, v, some ? v.shown[i] : nobody, some ? v.shown_place[i] : -1, list_x, 130 + 118 * float(i), free);
    }
    team_bar(b.dl, v, b.at(orange ? 811 : 680, list_y), b.at(orange ? 819 : 688, list_b - 14), free, orange ? kAshInk : b.look.reserve);

    // The reserve's title, or the search in its place.
    const float head_y = orange ? 118 : 104, head_w = orange ? 238 : 140;
    const ImU32 purple = orange ? kAshInk : b.look.reserve;
    if (v.mode == TeamMode::Typing || !v.search.empty()) {
        const bool typing = v.mode == TeamMode::Typing;
        b.box(list_x, head_y - 15, head_w, 30, orange ? kAshDeep : b.look.border, orange ? 0 : 6), b.frame(list_x, head_y - 15, head_w, 30, 2, typing ? rgba(255, 180, 0) : purple, orange ? 0 : 6);
        if (free) b.zone(list_x, head_y - 15, head_w, 30, kTeamSearch);
        const float used = v.search.empty() ? 0 : b.say(list_x + 8, head_y, 24, orange ? IM_COL32_WHITE : b.look.ink, v.search, head_w - 40);
        if (typing && std::fmod(ImGui::GetTime(), 1.0) < 0.6) b.box(list_x + 10 + used, head_y - 10, 3, 20, orange ? IM_COL32_WHITE : b.look.ink);
        if (!v.search.empty()) {
            if (free) b.zone(list_x + head_w - 30, head_y - 15, 30, 30, kTeamSearchClear);
            b.say(list_x + head_w - 28, head_y, 24, purple, "x", 24, 0.5f, Say::Bold);
        }
    } else {
        const float x = list_x + (orange ? 0 : -6), used = b.say(x, head_y, orange ? 24 : 23, orange ? IM_COL32_WHITE : purple, L("Reserve"), 100, 0, orange ? Say::Plain : Say::Bold) + 8;
        std::snprintf(text, sizeof text, v.found == v.reserve ? "%d" : "%d/%d", v.found, v.reserve);
        b.say(x + used, head_y, orange ? 24 : 23, purple, text, head_w - used - 26, 0, Say::Bold);
        const float sx = list_x + head_w - (orange ? 28 : 22);
        if (free && b.zone(sx - 4, head_y - 16, 32, 32, kTeamSearch)) b.box(sx - 4, head_y - 16, 32, 32, faded(purple, 0.35f), 4);
        b.mark("search", sx + 12, head_y, 20, purple, orange ? b.look.panel : b.look.border);
    }
    if (!v.found) b.lines(list_x + 6, list_y + 21, 24, 46, orange ? IM_COL32_WHITE : b.look.title, v.reserve ? L("No player matches.") : L("Nobody in the reserve."), list_w - 12, 3);

    // Under the lists: what the team is worth, how the reserve is sorted.
    const float under = orange ? 536 : 622;
    big_strengths(b, v, orange ? 52 : 34, under, orange ? 516 : 500);
    {
        const float x = orange ? 580 : 552, w = orange ? 238 : 146;
        const bool hover = filters && b.zone(x, under - 17, w, 34, v.mode == TeamMode::Arrange ? kTeamBack : kTeamArrangeOpen);
        const bool sorted = v.sort || v.position || v.element_shown;
        b.box(x, under - 17, w, 34, orange ? sorted || hover ? kAshCell : kAshDeep : sorted || hover ? rgba(138, 111, 216) : b.look.border, orange ? 0 : 6);
        const ImU32 ink = orange || sorted || hover ? IM_COL32_WHITE : purple;
        const float key = b.key("x", x + 8, under, ink) + 14;
        const char* const label = v.sort ? team_sort(v.sort) : L("Sort and filter");
        b.say(x + key, under, orange ? 24 : 19, ink, label, w - key - (v.sort ? 20 : 6), 0, orange ? Say::Plain : Say::Bold);
        if (v.sort) team_arrow(b.dl, b.at(x + w - 11, 0).x, b.at(0, under).y, team_up(v), ink);
    }

    // The chosen player, and what is said of them: the profile, what they wear, who they are beside.
    std::string words = v.profile;
    if (v.mode == TeamMode::Options) {
        words = v.boots;
        for (const std::string& a : v.accessories)
            if (!a.empty()) words += (words.empty() ? "" : ", ") + a;
        std::snprintf(text, sizeof text, "%s %u", L("Experience"), unsigned(v.experience));
        words += (words.empty() ? "" : "\n") + std::string(text);
    } else if (v.compared) {
        std::snprintf(text, sizeof text, L("compared with %s"), v.carried_name.c_str());
        words = v.chosen.name + ", " + text;
        std::string known;  // what the carried player can do
        for (const TeamTechnique& t : v.other_techniques) known += (known.empty() ? "\n" + v.carried_name + (language() == Language::French ? " : " : ": ") : ", ") + t.name;
        words += known;
    } else if (v.team_only && v.place >= kTeamPlayers) {
        words = L("Only the team's players swap here.");
    }
    if (orange) {
        orange_sheet(b, renderer, v);
        b.box(32, 580, 668, 100, kEmberDeep), b.box(36, 584, 660, 92, kEmberLine), b.box(40, 588, 652, 84, kEmber);
        b.lines(58, v.compared ? 604 : 612, 24, v.compared ? 26 : 34, IM_COL32_WHITE, words, 616, v.compared ? 3 : 2);
    } else {
        white_sheet(b, renderer, v, words);
    }

    switch (v.mode) {
        case TeamMode::List:
            b.action("b", L("Leave"), kTeamBack);
            if (players) b.action("y", L("Options"), kTeamMenu + v.place, v.chosen.uid != 0);
            if (v.kind == TeamKind::Multi) b.action("y", L("Copy the solo team"), kTeamCopy);
            b.action("a", L("Swap"), kTeamCarry, v.can_move);
            break;
        case TeamMode::Carry:
            b.action("b", L("Cancel"), kTeamLetGo);
            b.action("a", L("Put here"), kTeamPick + v.place, v.place != v.carried);
            break;
        case TeamMode::Lineups:
            b.action("b", L("Cancel"), kTeamBack);
            if (v.line >= kTeamKept && v.line < kTeamUndo) b.action("x", v.lineups[v.line].on ? L("Replace") : L("Save"), kTeamLineupSave + v.line - kTeamKept);
            b.action("a", L("Use"), kTeamLineup + v.line, v.lineups[std::clamp(v.line, 0, int(kTeamLineups) - 1)].on);
            break;
        case TeamMode::Options: case TeamMode::Arrange: b.action("b", L("Back"), kTeamBack); break;
        default: break;
    }

    const int before = g_kit.clicked;
    const char* const options[] = {L("Equipment"), L("Techniques"), L("Items"), L("Exclude")};
    const bool can[] = {v.can_screens, v.can_screens, v.can_screens, v.can_exclude};
    switch (v.mode) {
        case TeamMode::Arrange:  // the reserve beside it stays bright: it shows the choice
            orange ? b.box(40, 96, 536, 464, b.look.veil) : b.box(16, 84, 530, 560, b.look.veil, 12);
            big_arrange(b, v);
            break;
        case TeamMode::Lineups:  // and here the team
            orange ? b.box(576, 88, 680, 478, b.look.veil) : b.box(540, 84, 724, 562, b.look.veil, 12);
            big_lineups(b, v);
            break;
        case TeamMode::Options:
            orange ? b.box(40, 96, 784, 464, b.look.veil) : b.box(16, 84, 688, 560, b.look.veil, 12);
            b.menu(v.chosen.name.c_str(), options, kTeamOptions, v.option, kTeamOption, can, orange ? 432 : 360, 330);
            break;
        case TeamMode::Confirm:
            b.veil();
            std::snprintf(text, sizeof text, L("Do you really want to exclude %s from the team?"), v.chosen.name.c_str());
            b.question(text, v.yes, {.yes = kTeamYes, .no = kTeamNo});
            break;
        case TeamMode::CannotMove:
            b.veil();
            std::snprintf(text, sizeof text, L("%s cannot be moved for now."), v.chosen.name.c_str());
            b.question(text, false, {.ok = kTeamOk});
            break;
        case TeamMode::TooFew: b.veil(), b.question(L("The team needs at least 11 players."), false, {.ok = kTeamOk}); break;
        default: break;
    }
    // A click beside what is open closes it.
    if (!free && (mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kTeamBack;
    team_drag(b.dl, renderer, v, free, 266 * b.s, b.at(list_x, list_y), b.at(list_x + list_w + 20, list_b), [&](const TeamPlayer& who, ImVec2 m) {
        TeamPlayer held = who;
        held.rated = held.refuses = held.bench = false;
        TeamView alone;
        alone.place = alone.carried = -2;
        const float x = (m.x - b.ox) / b.s, y = (m.y - b.oy) / b.s;
        if (orange) b.box(x - 74, y - 24, 266, 50, rgba(0, 0, 0, 0.35f)), orange_place(b, renderer, alone, held, -1, x - 80, y - 32, 266, 0, false), b.frame(x - 80, y - 36, 266, 50, 4, IM_COL32_WHITE);
        else white_place(b, renderer, alone, held, -1, x - 56, y - 60, false), b.frame(x - 59, y - 63, 118, 110, 4, kSun, 11);
    });
    return b.end(v.dark);
}
