// The "Players" screen of the team as one page (native_team.h), drawn over the whole window in Solo's blue.
// Included by ui.cpp only, after native_kit.h, whose parts it uses. The team's 16 above, the reserve under it, eight
// cards a row, and on the right everything about the chosen player, or the panel that sorts and filters the reserve. A
// player is dragged to another one's place; the arrows and the buttons do the same. The host gives the mouse and gets back
// what it did, one of the page's areas (TeamArea).

namespace {

constexpr ImU32 kTeamElement[5] = {rgba(0, 0, 0, 0), rgba(143, 211, 255), rgba(126, 220, 126), rgba(255, 130, 80), rgba(232, 178, 92)};
constexpr ImU32 kTeamMore = rgba(110, 224, 130), kTeamLess = rgba(255, 120, 120);

const char* team_element(int element) {
    const char* const names[5] = {"", L("Wind"), L("Wood"), L("Fire"), L("Earth")};
    return names[element];
}

// The element's icon, on a ground of the colour `cut`.
void team_element_icon(ImDrawList* dl, int element, ImVec2 center, float size, ImU32 col, ImU32 cut) {
    const char* const names[5] = {"", "wind", "wood", "fire", "earth"};
    if (element >= 1 && element <= 4) icon(dl, names[element], center, size, col, cut, 0);
}

const char* team_sort(int sort) {
    const char* const names[kTeamByStat] = {L("Usual"), L("Name"), L("Level"), L("Position"), L("Element"), L("FP"), L("TP")};
    return sort < kTeamByStat ? names[sort] : kit_stat(sort - kTeamByStat);
}

// The mouse between two pictures: a card pressed, then dragged, or the bar of the reserve.
struct TeamDrag {
    int place = -1, over = -1;  // the card pressed, the one under the mouse
    bool moving = false, bar = false;
    ImVec2 from;
    double scrolled = 0;  // when the reserve last moved by itself
    TeamPlayer face;      // the carried one: their card may have scrolled away
} g_team_drag;

// A player's card: the face, the position, the level (or what the reserve is sorted by), the nickname.
void team_card(ImDrawList* dl, SDL_Renderer* renderer, const TeamView& v, const TeamPlayer& p, int place, ImVec2 lo, ImVec2 hi, bool free) {
    const float w = hi.x - lo.x, round = U(5), strip = U(21);
    const bool chosen = v.place == place, carried = v.carried == place;
    const bool hover = free && (p.uid || place < kTeamPlayers) && kit_hovered(lo, hi);
    if (hover) {
        g_team_drag.over = place;
        if (g_kit.mouse.menu) g_kit.clicked = kTeamMenu + place;
        else if (g_kit.mouse.clicked) g_kit.clicked = kTeamPick + place;
    }
    if (!p.uid) {  // a free place of the team
        const bool here = v.carried >= 0 && !p.refuses;
        dl->AddRect(lo, hi, here ? kCyan : rgba(120, 190, 255, 0.18f), round, 0, U(here ? 2 : 1));
        if (chosen) dl->AddRect(lo, hi, kYellow, round, 0, U(2.5f));
        return;
    }
    const float fade = carried ? 0.35f : p.refuses ? 0.3f : 1.0f;
    dl->AddRectFilled(lo, hi, chosen ? kOnLeft : g_high_contrast ? rgba(20, 20, 20) : rgba(6, 16, 44, 0.62f), round);
    if (hover && !chosen) dl->AddRectFilled(lo, hi, rgba(120, 190, 255, 0.16f), round);
    dl->PushClipRect(lo, hi, true);
    const float face = std::min(w, hi.y - lo.y - strip + U(6)), left = std::floor(lo.x + (w - face) / 2), foot = hi.y - strip + U(1);
    if (SDL_Texture* t = kit_picture(renderer, p))
        dl->AddImage(as_texture_ref(t), ImVec2(left, foot - face), ImVec2(left + face, foot), ImVec2(0, 0), ImVec2(1, 1), faded(IM_COL32_WHITE, fade));
    dl->AddRectFilled(ImVec2(lo.x, hi.y - strip), hi, chosen ? rgba(8, 28, 96) : rgba(5, 12, 34), round, ImDrawFlags_RoundCornersBottom);
    const ImU32 colour = kKitPosition[std::clamp(p.position, 0, 4)];
    dl->AddRectFilled(ImVec2(lo.x, hi.y - strip), ImVec2(hi.x, hi.y - strip + U(2)), faded(colour, fade));
    kit_text(dl, g_fonts.label, 14, lo.x + U(4), hi.y - strip / 2 + U(1), faded(IM_COL32_WHITE, fade), p.name.c_str(), w - U(8), 0.5f);
    dl->PopClipRect();
    kit_tag(dl, lo.x + U(4), lo.y + U(12), U(28), 10.5f, faded(colour, fade), kit_position(p.position, false));
    char number[16];
    const bool sorted = place >= kTeamPlayers && v.sort >= kTeamByFp;
    std::snprintf(number, sizeof number, "%d", sorted ? p.value : p.level);
    const float nw = text_size(g_fonts.heavy, 15, number).x + U(8);
    dl->AddRectFilled(ImVec2(hi.x - nw - U(3), lo.y + U(3)), ImVec2(hi.x - U(3), lo.y + U(21)), rgba(5, 12, 34, 0.75f), U(3));
    kit_text(dl, g_fonts.heavy, 15, hi.x - nw - U(3), lo.y + U(12), faded(sorted ? kYellow : IM_COL32_WHITE, fade), number, nw, 0.5f);
    if (p.element >= 1 && p.element <= 4) {
        const ImVec2 c(lo.x + U(14), lo.y + U(32));
        dl->AddCircleFilled(c, U(10), rgba(5, 12, 34, 0.8f));
        team_element_icon(dl, p.element, c, U(15), faded(kTeamElement[p.element], fade), rgba(5, 12, 34));
    }
    if (p.captain) {  // an armband's C
        const ImVec2 c(hi.x - U(12), lo.y + U(32));
        dl->AddCircleFilled(c, U(8), faded(kYellow, fade));
        kit_text(dl, g_fonts.heavy, 10, c.x - U(8), c.y, faded(kKitDark, fade), "C", U(15), 0.5f);
    } else if (p.locked) {
        icon(dl, "lock", ImVec2(hi.x - U(12), lo.y + U(32)), U(14), faded(kIconBlue, fade), kKitDark, 0);
    }
    if (p.walking) dl->AddRectFilled(ImVec2(lo.x + U(6), lo.y - U(1)), ImVec2(hi.x - U(6), lo.y + U(2)), kCyan, U(1));
    if (carried) dl->AddRect(lo, hi, kOrange, round, 0, U(2.5f));
    else if (chosen) dl->AddRect(lo, hi, kYellow, round, 0, U(g_high_contrast ? 3.5f : 2.5f));
    else if (hover && v.dragged && !p.refuses) dl->AddRect(lo, hi, kCyan, round, 0, U(2.5f));
    if (v.fresh > 0 && (v.swapped[0] == place || v.swapped[1] == place)) dl->AddRectFilled(lo, hi, rgba(180, 230, 255, 0.75f * v.fresh), round);
}

// A choice that stays lit: a filter, a sort. `cursor`: the arrows are on it; `element`: its icon, alone when `label` is empty.
void team_chip(ImDrawList* dl, ImVec2 lo, ImVec2 hi, const char* label, float css, bool on, bool cursor, ImU32 colour, int area,
               int element = 0) {
    const bool hover = kit_zone(lo, hi, area);
    fill(dl, lo, hi, kSkew, on ? faded(colour, 0.95f) : rgba(6, 16, 44, 0.7f), on ? faded(colour, 0.95f) : rgba(6, 16, 44, 0.7f), -1, U(3));
    outline(dl, lo, hi, kSkew, cursor ? kYellow : faded(colour, on ? 1.0f : hover ? 0.9f : 0.4f), U(cursor ? 2.5f : 1), -1, U(3));
    const float cy = (lo.y + hi.y) / 2, mark = element ? U(18) : 0, lead = element && *label ? mark + U(5) : 0;
    const float w = hi.x - lo.x - U(8), tw = std::min(text_size(g_fonts.label, css, label).x, w - lead);
    const float x = lo.x + U(4) + (w - tw - lead) / 2;
    if (element) team_element_icon(dl, element, ImVec2(*label ? x + mark / 2 : (lo.x + hi.x) / 2, cy), mark, on ? kKitDark : colour, on ? colour : kKitDark);
    kit_text(dl, g_fonts.label, css, x + lead, cy, on ? kKitDark : colour, label, tw);
}

void team_arrow(ImDrawList* dl, float x, float cy, bool up, ImU32 col) {
    const float r = U(4.5f), d = up ? -r : r;
    dl->AddTriangleFilled(ImVec2(x - r, cy - d * 0.6f), ImVec2(x + r, cy - d * 0.6f), ImVec2(x, cy + d * 0.8f), col);
}

bool team_up(const TeamView& v) {  // the arrow of the sort: numbers start from the highest, names and kinds from the first
    return (v.sort == kTeamByName || v.sort == kTeamByPosition || v.sort == kTeamByElement) != v.reversed;
}

// The search, in the title's line.
void team_search(ImDrawList* dl, const TeamView& v, ImVec2 lo, ImVec2 hi, bool free) {
    const bool typing = v.mode == TeamMode::Typing;
    const float cy = (lo.y + hi.y) / 2, h = hi.y - lo.y;
    const ImVec2 cross(hi.x - h / 2, cy);
    const bool clear = !v.search.empty() && free && kit_zone(ImVec2(hi.x - h, lo.y), hi, kTeamSearchClear);
    const bool hover = !clear && free && kit_zone(lo, hi, kTeamSearch);
    dl->AddRectFilled(lo, hi, rgba(5, 12, 34, 0.8f), U(4));
    dl->AddRect(lo, hi, typing ? kYellow : rgba(120, 190, 255, hover ? 0.7f : 0.3f), U(4), 0, U(typing ? 2 : 1));
    const ImVec2 glass(lo.x + U(16), cy - U(1));
    dl->AddCircle(glass, U(5), kIconBlue, 0, U(2));
    dl->AddLine(ImVec2(glass.x + U(4), glass.y + U(4)), ImVec2(glass.x + U(8), glass.y + U(8)), kIconBlue, U(2));
    const float x = lo.x + U(32), room = hi.x - x - h;
    float w = 0;
    if (!v.search.empty()) w = kit_text(dl, g_fonts.label, 16, x, cy, IM_COL32_WHITE, v.search.c_str(), room);
    else if (!typing) kit_text(dl, g_fonts.text, 15, x, cy, kMute, L("Search a name"), room + h - U(8));
    if (typing && std::fmod(ImGui::GetTime(), 1.0) < 0.6) dl->AddLine(ImVec2(x + w + U(2), cy - U(9)), ImVec2(x + w + U(2), cy + U(9)), kYellow, U(2));
    if (v.search.empty()) return;
    const float r = U(5);
    const ImU32 col = clear ? IM_COL32_WHITE : kMute;
    dl->AddLine(ImVec2(cross.x - r, cross.y - r), ImVec2(cross.x + r, cross.y + r), col, U(2));
    dl->AddLine(ImVec2(cross.x - r, cross.y + r), ImVec2(cross.x + r, cross.y - r), col, U(2));
}

// The panel in the place of the sheet: the reserve changes as the choices do.
void team_arrange(ImDrawList* dl, const TeamView& v, ImVec2 lo, ImVec2 hi) {
    const float gap = U(8), w = (hi.x - lo.x - 3 * gap) / 4, h = U(36);
    float y = lo.y;
    auto title = [&](const char* text) {
        kit_text(dl, g_fonts.heavy, 19, lo.x, y + U(14), IM_COL32_WHITE, text, hi.x - lo.x);
        y += U(36);
    };
    auto chips = [&](int first, int count, auto&& label, auto&& on, auto&& colour, bool elements = false) {
        for (int i = 0; i < count; i++) {
            const ImVec2 a(lo.x + float(i % 4) * (w + gap), y + float(i / 4) * (h + gap)), b(a.x + w, a.y + h);
            team_chip(dl, a, b, label(i), 14, on(i), v.line == first + i, colour(i), kTeamArrangeItem + first + i,
                      elements ? i + 1 : 0);
            if (first == 0 && i && on(i)) team_arrow(dl, b.x - U(9), a.y + U(9), team_up(v), kKitDark);
        }
        y += float((count + 3) / 4) * (h + gap) + U(12);
    };
    title(L("Sort the reserve"));
    chips(0, kTeamSorts, team_sort, [&](int i) { return v.sort == i; }, [](int) { return kSkInk; });
    title(L("Position"));
    chips(kTeamArrangePosition, 4, [](int i) { return kit_position(i + 1, true); }, [&](int i) { return v.position == i + 1; },
          [](int i) { return kKitPosition[i + 1]; });
    title(L("Element"));
    chips(kTeamArrangeElement, 4, [](int i) { return team_element(i + 1); }, [&](int i) { return v.element_shown == i + 1; },
          [](int i) { return kTeamElement[i + 1]; }, true);
    team_chip(dl, ImVec2(lo.x, y), ImVec2(lo.x + 2 * w + gap, y + h), L("Show everyone"), 14, false, v.line == kTeamArrangeAll, kSkInk,
              kTeamArrangeItem + int(kTeamArrangeAll));
}

// Everything about the chosen player, in the box lo..hi.
void team_sheet(ImDrawList* dl, SDL_Renderer* renderer, const TeamView& v, ImVec2 lo, ImVec2 hi) {
    const TeamPlayer& p = v.chosen;
    if (!p.uid) return;
    const float w = hi.x - lo.x, h = hi.y - lo.y;
    const float face = std::min(h * 0.34f, w * 0.40f);
    if (SDL_Texture* t = kit_picture(renderer, p)) dl->AddImage(as_texture_ref(t), lo, ImVec2(lo.x + face, lo.y + face));
    dl->AddRectFilledMultiColor(ImVec2(lo.x, lo.y + face), ImVec2(hi.x, lo.y + face + U(1.5f)), kCyan, faded(kCyan, 0), faded(kCyan, 0), kCyan);

    const float x = lo.x + face + U(18), room = hi.x - x;
    float y = lo.y + face * 0.17f;
    kit_text(dl, g_fonts.heavy, 32, x, y, IM_COL32_WHITE, v.full_name.empty() ? p.name.c_str() : v.full_name.c_str(), room);
    if (v.compared) {
        char text[128];
        std::snprintf(text, sizeof text, L("compared with %s"), v.carried_name.c_str());
        kit_text(dl, g_fonts.text, 14, x, lo.y + U(2), kMute, text, room);
    }
    y = lo.y + face * 0.42f;
    float at = x;
    const char* position = kit_position(p.position, true);
    const float tag = std::min(room * 0.42f, text_size(g_fonts.label, 14, position).x + U(16));
    kit_tag(dl, at, y, tag, 14, kKitPosition[std::clamp(p.position, 0, 4)], position);
    at += tag + U(12);
    const int element = v.element >= 1 && v.element <= 4 ? v.element : 0;
    if (element) {  // its name too where there is room
        team_element_icon(dl, element, ImVec2(at + U(10), y), U(20), kTeamElement[element], kKitDark);
        at += U(25);
        if (hi.x - at > U(170)) at += kit_text(dl, g_fonts.label, 15.5f, at, y, kTeamElement[element], team_element(element), room * 0.24f);
        at += U(10);
    }
    char level[48], number[24];
    std::snprintf(level, sizeof level, "%d", p.level);
    at += kit_text(dl, g_fonts.text, 15, at, y, kMute, L("Lv."), U(40)) + U(4);
    at += kit_text(dl, g_fonts.heavy, 21, at, y, IM_COL32_WHITE, level, U(44)) + U(12);
    if (v.number > 0 && hi.x - at > U(26)) {
        std::snprintf(number, sizeof number, L("No. %d"), v.number);
        kit_text(dl, g_fonts.text, 15, at, y, kMute, number, hi.x - at);
    }
    const float gauge = (room - U(18)) / 2;
    kit_gauge(dl, x, lo.y + face * 0.62f, gauge, L("FP"), v.fp, v.fp_max, kYellow);
    kit_gauge(dl, x + gauge + U(18), lo.y + face * 0.62f, gauge, L("TP"), v.tp, v.tp_max, rgba(110, 224, 130));

    // Stats beside techniques, then what the player wears and the profile.
    const float foot = h * 0.215f, top = lo.y + face + U(14), step = (hi.y - foot - top) / 7;
    const bool wide = w * 0.40f - U(150) > U(50);  // no room for the bars: it goes to the techniques' names
    const float left = v.compared ? std::min(w * 0.45f, U(172)) : wide ? w * 0.40f : std::min(w * 0.40f, U(136)), tx = lo.x + left + U(wide ? 26 : 20);
    for (int i = 0; i < 7; i++) {
        const float cy = top + step * (float(i) + 0.5f);
        char value[16];
        std::snprintf(value, sizeof value, "%d", v.stats[i]);
        const float name_w = v.compared ? left - U(84) : wide ? U(100) : left - U(44);
        kit_text(dl, g_fonts.text, 17, lo.x, cy, kSkInk, kit_stat(i), name_w);
        kit_text(dl, g_fonts.heavy, 18, lo.x + name_w, cy, IM_COL32_WHITE, value, U(40), 1);
        if (v.compared) {
            const int more = v.stats[i] - v.other[i];
            std::snprintf(value, sizeof value, "%+d", more);
            kit_text(dl, g_fonts.label, 15, lo.x + name_w + U(46), cy, !more ? kMute : more > 0 ? kTeamMore : kTeamLess, more ? value : "=", U(38));
            continue;
        }
        if (!wide) continue;
        const ImVec2 b(lo.x + U(152), cy - U(3));
        fill(dl, b, ImVec2(lo.x + left, cy + U(3)), kSkew, rgba(255, 255, 255, 0.10f), rgba(255, 255, 255, 0.10f));
        fill(dl, b, ImVec2(b.x + (lo.x + left - b.x) * std::clamp(float(v.stats[i]) / 99.0f, 0.02f, 1.0f), cy + U(3)), kSkew, kBlue, kCyan);
    }
    const char* const kinds[6] = {"", L("DRIBBLE"), L("BLOCK"), L("SHOT"), L("CATCH"), L("SKILL")};
    float kind_w = 0;
    for (const char* k : kinds) kind_w = std::max(kind_w, text_size(g_fonts.label, 11.5f, k).x + U(14));
    kind_w = std::min(kind_w, U(w < U(360) ? 58 : 76));
    const int lines = int(v.techniques.size()) + v.unknown;
    const float line = std::min(step * 7 / 6, U(42));
    for (int i = 0; i < std::min(lines, 6); i++) {
        const float cy = top + line * (float(i) + 0.5f), name_x = tx + kind_w + U(12);
        if (i >= int(v.techniques.size())) {  // still to learn
            kit_tag(dl, tx, cy, kind_w, 11.5f, rgba(90, 108, 150), "?");
            kit_text(dl, g_fonts.bold, 17, name_x, cy, faded(kMute, 0.6f), L("To learn"), hi.x - name_x);
            continue;
        }
        const TeamTechnique& t = v.techniques[size_t(i)];
        kit_tag(dl, tx, cy, kind_w, 11.5f, kKitKind[std::clamp(t.kind, 0, 5)], kinds[std::clamp(t.kind, 0, 5)]);
        char cost[32] = "", grown[32] = "";
        if (t.kind != 5 && t.cost > 0) std::snprintf(cost, sizeof cost, "%s %d", L("TP"), t.cost);
        if (t.level > 0) std::snprintf(grown, sizeof grown, "%s%d", L("Lv."), t.level);
        const float cost_w = text_size(g_fonts.text, 14, cost).x, grown_w = text_size(g_fonts.label, 13, grown).x;
        // What it costs and its level are at the end of the line, or under the name where the sheet is narrow.
        const bool under = hi.x - name_x < U(200) && (*cost || *grown);
        const float up = under ? cy - U(8) : cy, low = under ? cy + U(9) : cy;
        float right = hi.x;
        if (under) {
            kit_text(dl, g_fonts.text, 14, name_x, low, kMute, cost, cost_w);
            kit_text(dl, g_fonts.label, 13, name_x + cost_w + (*cost ? U(10) : 0), low, kYellow, grown, grown_w);
        } else {
            if (*cost) kit_text(dl, g_fonts.text, 14, right -= cost_w, cy, kMute, cost, cost_w), right -= U(8);
            if (*grown) kit_text(dl, g_fonts.label, 13, right -= grown_w, cy, kYellow, grown, grown_w), right -= U(8);
        }
        const float used = kit_text(dl, g_fonts.bold, 18, name_x, up, IM_COL32_WHITE, t.name.c_str(), right - name_x - (t.blocks ? U(16) : 0));
        if (t.blocks) kit_text(dl, g_fonts.heavy, 12, name_x + used + U(4), up - U(6), kKitKind[2], "B", U(14));
    }
    const float bottom = hi.y - foot + U(8);
    dl->AddLine(ImVec2(lo.x, bottom), ImVec2(hi.x, bottom), kLine, 1);
    std::string worn = v.boots;
    for (const std::string& a : v.accessories)
        if (!a.empty()) worn += (worn.empty() ? "" : "  ·  ") + a;
    char xp[64];
    std::snprintf(xp, sizeof xp, "%s %u", L("Experience"), unsigned(v.experience));
    const float xp_w = text_size(g_fonts.text, 15, xp).x, wy = bottom + U(18);
    kit_text(dl, g_fonts.bold, 15.5f, lo.x, wy, kSkInk, worn.c_str(), w);
    kit_text(dl, g_fonts.text, 15, lo.x, wy + U(21), kMute, xp, xp_w);
    dl->PushClipRect(ImVec2(lo.x, wy + U(32)), hi, true);
    text_at(dl, g_fonts.text, 15.5f, ImVec2(lo.x, wy + U(34)), kInk, v.profile.c_str(), w);
    dl->PopClipRect();
}

// The bar of the reserve: how far it is, and the mouse moves it.
void team_bar(ImDrawList* dl, const TeamView& v, ImVec2 lo, ImVec2 hi, bool free) {
    const int hidden = v.rows - kTeamRows;
    if (hidden <= 0) return;
    const PageMouse& m = g_kit.mouse;
    const float all = hi.y - lo.y, size = std::max(U(28), all * float(kTeamRows) / float(v.rows)), room = all - size;
    const bool hover = free && kit_hovered(ImVec2(lo.x - U(4), lo.y), ImVec2(hi.x + U(4), hi.y));
    if (hover && m.clicked) g_team_drag.bar = true;
    if (g_team_drag.bar && m.held) {
        const int row = std::clamp(int(std::lround((m.y - lo.y - size / 2) / std::max(1.0f, room) * float(hidden))), 0, hidden);
        static int asked = -1;  // once for each row: the game takes one a frame, there may be more pictures
        if (m.clicked) asked = -1;
        if (row != (asked < 0 ? v.scroll : asked)) g_kit.clicked = kTeamScroll + (asked = row);
    }
    const float y = lo.y + room * float(v.scroll) / float(hidden);
    dl->AddRectFilled(lo, hi, rgba(120, 190, 255, 0.10f), U(3));
    dl->AddRectFilled(ImVec2(lo.x, y), ImVec2(hi.x, y + size), rgba(120, 190, 255, hover || g_team_drag.bar ? 0.9f : 0.5f), U(3));
}

// What the mouse does with a card between two pictures, and the card that follows it.
void team_drag(ImDrawList* dl, SDL_Renderer* renderer, const TeamView& v, bool free, float card_w, ImVec2 list_lo, ImVec2 list_hi) {
    TeamDrag& d = g_team_drag;
    const PageMouse& m = g_kit.mouse;
    if (!m.inside) return;  // drawn for a picture: the mouse is not there
    const int over = std::exchange(d.over, -1);
    if (m.lost) {
        if (d.place >= 0 && d.moving) g_kit.clicked = kTeamLetGo;
        d.place = -1;
        d.moving = d.bar = false;
        return;
    }
    static int before = -1;
    if (m.clicked) {
        d.place = free && over >= 0 && v.mode != TeamMode::Carry ? over : -1;
        d.moving = false;
        d.from = ImVec2(m.x, m.y);
    }
    if (!m.held) {
        if (d.place >= 0 && d.moving) g_kit.clicked = over >= 0 && over != d.place ? kTeamDrop + over : kTeamLetGo;
        d.place = -1;
        d.moving = d.bar = false;
        return;
    }
    if (d.place < 0) return;
    if (!d.moving) {
        if (std::hypot(m.x - d.from.x, m.y - d.from.y) < U(6)) return;
        d.moving = true;
        before = d.place;
        g_kit.clicked = kTeamDrag + d.place;
        return;
    }
    if (!v.dragged) return;  // not yet, or refused
    if (over >= 0 && over != before) g_kit.clicked = kTeamOver + (before = over);
    // Held over the edge of the reserve: it moves.
    const double now = ImGui::GetTime();
    const bool up = m.y < list_lo.y + U(14) && m.y > list_lo.y - U(24), down = m.y > list_hi.y - U(14);
    if ((up || down) && now - d.scrolled > 0.16 && g_kit.clicked < 0) {
        d.scrolled = now;
        g_kit.clicked = up ? kTeamPrevious : kTeamNext;
    }
    const TeamPlayer* who = nullptr;
    for (int i = 0; i < kTeamPlayers; i++)
        if (i == v.carried) who = &v.team[i];
    for (int i = 0; i < kTeamShown; i++)
        if (v.shown[i].uid && v.shown_place[i] == v.carried) who = &v.shown[i];
    if (who) d.face = *who;
    const float side = card_w * 1.05f;
    const ImVec2 lo(m.x - side / 2, m.y - side * 0.6f), hi(lo.x + side, lo.y + side);
    glow(dl, lo, hi, 0, rgba(0, 0, 0, 0.55f), U(18), U(8));
    dl->AddRectFilled(lo, hi, rgba(31, 95, 232, 0.92f), U(6));
    if (SDL_Texture* t = kit_picture(renderer, d.face)) dl->AddImage(as_texture_ref(t), lo, hi);
    dl->AddRectFilled(ImVec2(lo.x, hi.y - U(21)), hi, rgba(5, 12, 34, 0.85f), U(6), ImDrawFlags_RoundCornersBottom);
    kit_text(dl, g_fonts.label, 15, lo.x + U(4), hi.y - U(10), IM_COL32_WHITE, v.carried_name.c_str(), side - U(8), 0.5f);
    dl->AddRect(lo, hi, kOrange, U(6), 0, U(2.5f));
}

}  // namespace

int team_page(Config& config, SDL_Renderer* renderer, const TeamView& v, const PageMouse& mouse) {
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, cw = f.cw, x0 = f.x0, x1 = f.x1;
    if (v.ready) {
        const bool free = v.mode == TeamMode::List || v.mode == TeamMode::Carry || v.mode == TeamMode::Typing;
        const bool filters = free || v.mode == TeamMode::Arrange;
        const float list_w = cw * 0.655f, bar = 7 * fit, gap = 6 * fit, x_end = x0 + list_w;
        const float col = (list_w - bar - gap - gap * (kTeamColumns - 1)) / kTeamColumns;
        // Down the page: the title, the team's two rows, the reserve's line, its rows.
        const float top = 66 * fit, tools = 46 * fit, bottom = f.H - 58 * fit;
        const float row = (bottom - top - tools) / float(kTeamPlayers / kTeamColumns + kTeamRows), card = row - gap;
        const float reserve = top + row * 2 + tools;

        const float ty = 36 * fit;
        float x = x0 + kit_text(dl, g_fonts.heavy, 30, x0, ty, IM_COL32_WHITE, L("Players"), list_w * 0.3f) + U(18);
        int members = 0;
        bool walking = false;
        for (const TeamPlayer& p : v.team) members += p.uid != 0, walking = walking || p.walking;
        char text[256];
        std::snprintf(text, sizeof text, "%s %d/%d", L("Team"), members, kTeamPlayers);
        x += kit_text(dl, g_fonts.label, 17, x, ty + U(3), kSkInk, text, list_w * 0.2f) + U(18);
        const float search_x = x_end - std::min(U(230), list_w * 0.34f);
        if (walking) {
            dl->AddRectFilled(ImVec2(x, ty + U(2)), ImVec2(x + U(16), ty + U(5)), kCyan, U(1));
            kit_text(dl, g_fonts.text, 14, x + U(22), ty + U(3), kMute, L("walks with you"), search_x - x - U(34));
        }
        team_search(dl, v, ImVec2(search_x, ty - U(16)), ImVec2(x_end, ty + U(16)), free);

        g_team_drag.over = -1;
        for (int i = 0; i < kTeamPlayers; i++) {
            const ImVec2 lo(x0 + float(i % kTeamColumns) * (col + gap), top + row * float(i / kTeamColumns));
            team_card(dl, renderer, v, v.team[i], i, lo, ImVec2(lo.x + col, lo.y + card), free);
        }

        // The reserve's line: how many, the filters, the sort.
        const float cy = reserve - tools / 2 - gap / 2, chip = U(26);
        std::snprintf(text, sizeof text, v.found == v.reserve ? "%s %d" : "%s %d/%d", L("Reserve"), v.found, v.reserve);
        x = x0 + kit_text(dl, g_fonts.heavy, 20, x0, cy, IM_COL32_WHITE, text, list_w * 0.21f);
        const float sort_w = list_w * 0.24f, sort_x = x_end - sort_w;
        const float from = x0 + list_w * 0.23f, wide = std::min(U(54), (sort_x - U(14) - from) / 7.4f), small = wide * 0.78f;
        for (int i = 0; i < 8; i++) {  // the positions by their letters, the elements by their icons
            const bool place = i < 4;
            const float at = from + (place ? wide * float(i) : wide * 4.3f + small * float(i - 4));
            const ImVec2 lo(at, cy - chip / 2), hi(at + (place ? wide : small) - U(5), cy + chip / 2);
            const bool on = place ? v.position == i + 1 : v.element_shown == i - 3;
            const int area = kTeamArrangeItem + (place ? kTeamArrangePosition + i : kTeamArrangeElement + i - 4);
            team_chip(dl, lo, hi, place ? kit_position(i + 1, false) : "", 13, on, false,
                      place ? kKitPosition[i + 1] : kTeamElement[i - 3], filters ? area : -1, place ? 0 : i - 3);
        }
        std::snprintf(text, sizeof text, L("Sort: %s"), team_sort(v.sort));
        team_chip(dl, ImVec2(sort_x, cy - chip / 2), ImVec2(x_end, cy + chip / 2), text, 14, false, false, kSkInk,
                  v.mode == TeamMode::Arrange ? kTeamBack : free ? kTeamArrangeOpen : -1);
        if (v.sort) team_arrow(dl, x_end - U(16), cy, team_up(v), kSkInk);

        for (int i = 0; i < kTeamShown; i++) {
            if (!v.shown[i].uid) continue;
            const ImVec2 lo(x0 + float(i % kTeamColumns) * (col + gap), reserve + row * float(i / kTeamColumns));
            team_card(dl, renderer, v, v.shown[i], v.shown_place[i], lo, ImVec2(lo.x + col, lo.y + card), free);
        }
        if (!v.found && v.reserve) kit_text(dl, g_fonts.bold, 18, x0, reserve + U(40), kMute, L("No player matches."), list_w, 0.5f);
        team_bar(dl, v, ImVec2(x_end - bar, reserve), ImVec2(x_end, bottom - gap), free);

        const ImVec2 side(x_end + 26 * fit, top - 8 * fit), corner(x1, bottom);
        if (v.mode == TeamMode::Arrange) team_arrange(dl, v, side, corner);
        else team_sheet(dl, renderer, v, side, corner);

        switch (v.mode) {
            case TeamMode::List:
                f.action("b", L("Leave"), kTeamBack, true);
                f.action("x", L("Sort and filter"), kTeamArrangeOpen, true);
                f.action("y", L("Options"), kTeamMenu + v.place, v.chosen.uid != 0);
                f.action("a", L("Swap"), kTeamCarry, v.can_move);
                break;
            case TeamMode::Carry:
                f.action("b", L("Cancel"), kTeamLetGo, true);
                f.action("x", L("Sort and filter"), kTeamArrangeOpen, !v.dragged);
                f.action("a", L("Put here"), kTeamPick + v.place, v.place != v.carried);
                break;
            case TeamMode::Options: case TeamMode::Arrange: f.action("b", L("Back"), kTeamBack, true); break;
            default: break;
        }
        const float hint = f.right - x0 - U(10);
        if (v.mode == TeamMode::Carry) {
            std::snprintf(text, sizeof text, L("%s: choose who to swap with"), v.carried_name.c_str());
            kit_text(dl, g_fonts.label, 16, x0, f.H - 30 * fit, kOrange, text, hint);
        } else if (v.mode == TeamMode::List && !f.gamepad) {
            kit_text(dl, g_fonts.text, 15, x0, f.H - 30 * fit, kMute, L("Drag a player onto another to swap them."), hint);
        }

        // The menu of a player beside their card, the questions in the middle.
        const ImVec2 middle(x0 + list_w / 2, (top + bottom) / 2);
        ImVec2 beside = middle;
        auto at_card = [&](int i, float y0) {
            const float cx = x0 + float(i % kTeamColumns) * (col + gap) + col;
            beside = ImVec2(std::min(cx + U(136), x1 - U(136)), std::clamp(y0 + row * float(i / kTeamColumns) + card / 2, U(120), f.H - U(120)));
        };
        if (v.place < kTeamPlayers) at_card(v.place, top);
        for (int i = 0; i < kTeamShown; i++)
            if (v.shown[i].uid && v.shown_place[i] == v.place) at_card(i, reserve);
        const char* const options[] = {L("Equipment"), L("Techniques"), L("Items"), L("Exclude")};
        const bool can[] = {true, true, true, v.can_exclude};
        const std::string& name = v.chosen.name;
        const int menu_before = g_kit.clicked;
        switch (v.mode) {
            case TeamMode::Options: kit_menu(dl, name.c_str(), options, 4, v.option, kTeamOption, can, beside); break;
            case TeamMode::Confirm:
                std::snprintf(text, sizeof text, L("Do you really want to exclude %s from the team?"), name.c_str());
                kit_question(dl, text, v.yes, {.yes = kTeamYes, .no = kTeamNo}, middle, list_w);
                break;
            case TeamMode::CannotMove:
                std::snprintf(text, sizeof text, L("%s cannot be moved for now."), name.c_str());
                kit_question(dl, text, false, {.ok = kTeamOk}, middle, list_w);
                break;
            case TeamMode::TooFew: kit_question(dl, L("The team needs at least 11 players."), false, {.ok = kTeamOk}, middle, list_w); break;
            default: break;
        }
        // A click beside what is open closes it.
        if (!free && (mouse.clicked || mouse.menu) && menu_before < 0 && g_kit.clicked < 0) g_kit.clicked = kTeamBack;
        team_drag(dl, renderer, v, free, col, ImVec2(x0, reserve), ImVec2(x_end, bottom));
    }
    return f.end(v.dark);
}
