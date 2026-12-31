// IE2's index of techniques as one page (native_binder.h), in the look of theme.h: the list on the left, the technique
// under the cursor and who knows it on the right. Included by ui.cpp only, after page_parts.h.

namespace {

void binder_number(ImDrawList* dl, float right, float cy, int value, ImU32 ink, float light, const char* before = "") {
    char text[24];
    std::snprintf(text, sizeof text, "%s%d", before, value);
    kit_text(dl, g_fonts.heavy, 19, right - U(60), cy, faded(ink, value ? light : light * 0.45f), text, U(60), 1);
}

}  // namespace

int themed_binder_page(Config& config, SDL_Renderer* renderer, const BinderView& v, const PageMouse& mouse);  // themed_index.h

int binder_page(Config& config, SDL_Renderer* renderer, const BinderView& v, const PageMouse& mouse) {
    if (v.theme != PageTheme::None) return themed_binder_page(config, renderer, v, mouse);
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1;
    float x = page_title(f, L("Techniques")), head = 46 * fit;
    if (!v.ready) return f.end(v.dark);

    const char* const tabs[kBinderTabs] = {L("SHOT"), L("DRIBBLE"), L("BLOCK"), L("CATCH"), L("SKILL")};
    float all = 0;
    for (const char* const tab : tabs) all += text_size(g_fonts.heavy, 18, tab).x + U(42);
    const bool under = x + all > x1;  // a narrow window: the tabs have a line of their own
    if (under) x = x0, head += 58 * fit;
    for (int i = 0; i < kBinderTabs; i++) x = page_tab(dl, x, head, tabs[i], v.tab == i, true, kBinderTab + i);
    if (under) head -= 58 * fit, x = x0 + f.cw * 0.5f;
    const float count_w = std::min(f.cw * (under ? 0.4f : 0.2f), x1 - x - U(12));
    if (count_w > U(60)) {
        char text[64];
        std::snprintf(text, sizeof text, L("%d known out of %d"), v.known, v.count);
        kit_text(dl, g_fonts.heavy, 18, x1 - count_w, head - U(10), kTheme.title, text, count_w, 1);
        page_gauge(dl, ImVec2(x1 - count_w, head + U(8)), count_w, U(8), v.known, 0, v.count, kTheme.on);
    }

    // The list, its columns named above it.
    const float side = f.cw * 0.54f, slim = v.count > kBinderLines ? 14 * fit : 0, gap = 8 * fit;
    const float top = (under ? 174 : 116) * fit, bottom = f.H - 62 * fit, h = std::min((bottom - top + gap) / kBinderLines, 74 * fit);
    const float right = x0 + side - slim - U(16), step = std::min(U(86), side * 0.15f);
    const bool cost = v.tab != kBinderTabs - 1;
    const char* const columns[3] = {L("Manuals"), L("Players"), L("TP")};
    for (int i = 0; i < (cost ? 3 : 2); i++) kit_text(dl, g_fonts.label, 15, right - step * float(i + 1) + U(8), top - U(15), kTheme.soft, columns[i], step - U(8), 1);
    for (int i = 0; i < kBinderLines && v.scroll + i < v.count; i++) {
        const BinderLine& line = v.shown[i];
        const ImVec2 lo(x0, top + h * float(i)), hi(x0 + side - slim, lo.y + h - gap);
        const bool on = v.scroll + i == v.line, hover = !on && kit_zone(lo, hi, kBinderLine + i);
        theme_plate(dl, lo, hi, on ? Plate::Chosen : hover ? Plate::Hover : line.known ? Plate::Normal : Plate::Off);
        const float cy = (lo.y + hi.y) / 2, at = lo.x + U(52);
        if (!line.known) {
            kit_text(dl, g_fonts.heavy, 20, at, cy, on ? kTheme.on_ink : kTheme.off_ink, "?????", side);
            continue;
        }
        const ImU32 ink = on ? kTheme.on_ink : kTheme.title;
        const int element = std::clamp(line.element, 0, 4);
        team_element_icon(dl, element, ImVec2(lo.x + U(28), cy), U(26), on ? team_shade(kTheme.element[element], kTheme.ground, 0.25f) : kTheme.element[element],
                          on ? kTheme.on : kTheme.plate_bottom);
        const float room = right - step * (cost ? 3.0f : 2.0f) - at - (line.sign ? U(18) : 0);
        const float used = kit_text(dl, g_fonts.heavy, 20, at, cy, ink, line.name.c_str(), room);
        if (line.sign) kit_text(dl, g_fonts.heavy, 13, at + used + U(4), cy - U(6), on ? kTheme.on_ink : kTheme.level, technique_badge(line.sign), U(14));
        binder_number(dl, right, cy, line.manuals, ink, 1, "x");
        binder_number(dl, right - step, cy, line.players, ink, 1);
        if (cost) binder_number(dl, right - 2 * step, cy, line.cost, ink, 1);
    }
    if (slim > 0) page_scroll(dl, x0 + side - U(4), top, top + h * kBinderLines - gap, v.scroll, kBinderLines, v.count);

    // The technique under the cursor.
    const float left = x0 + side + 22 * fit, pad = 24 * fit, inner = left + pad, wide = x1 - pad - inner;
    theme_panel(dl, ImVec2(left, top), ImVec2(x1, bottom));
    float y = top + 40 * fit;
    if (!v.chosen.known) {
        const char* const text = L("Neither known by one of your players nor in one of your manuals yet.");
        text_at(dl, g_fonts.text, 19, ImVec2(inner, top + pad), kTheme.soft, v.count ? text : "", wide);
        y = 0;
    } else {
        const BinderLine& t = v.chosen;
        char text[48] = "";
        if (t.cost) std::snprintf(text, sizeof text, "%d %s", t.cost, L("TP"));
        const float cost_w = text_size(g_fonts.heavy, 21, text).x, mark = t.element ? U(34) : 0, badge = t.sign ? U(24) : 0;
        const float used = kit_text(dl, g_fonts.heavy, 27, inner, y, kTheme.title, t.name.c_str(), wide - cost_w - mark - badge - U(12));
        if (t.element) team_element_icon(dl, t.element, ImVec2(inner + used + U(24), y), U(26), kTheme.element[std::clamp(t.element, 0, 4)], kTheme.panel_top);
        if (t.sign) kit_text(dl, g_fonts.heavy, 16, inner + used + mark + U(8), y, kTheme.level, technique_badge(t.sign), badge);
        kit_text(dl, g_fonts.heavy, 21, x1 - pad - cost_w, y, kTheme.tp, text, cost_w);
        y += 26 * fit;
        text_at(dl, g_fonts.text, 19, ImVec2(inner, y), kTheme.ink, v.about.c_str(), wide);
        y += std::max(text_size(g_fonts.text, 19, v.about.c_str(), wide).y, 48 * fit) + 24 * fit;
        kit_text(dl, g_fonts.heavy, 19, inner, y, kTheme.accent, L("They know it"), wide * 0.7f);
        if (v.pages > 1) {
            std::snprintf(text, sizeof text, "%d / %d", v.page + 1, v.pages);
            kit_text(dl, g_fonts.label, 16, inner + wide * 0.7f, y, kTheme.soft, text, wide * 0.3f, 1);
        }
        y += 18 * fit;
        if (v.people.empty()) kit_text(dl, g_fonts.text, 18, inner, y + U(16), kTheme.soft, L("Nobody."), wide);
        constexpr int kRows = kBinderPeople / 2;
        const float g = 8 * fit, w = (wide - g) / 2, ch = std::min((bottom - pad - y + g) / kRows, 70 * fit);
        for (size_t i = 0; i < v.people.size(); i++) {
            const TeamPlayer& who = v.people[i];
            const ImVec2 lo(inner + (w + g) * float(i % 2), y + ch * float(i / 2)), hi(lo.x + w, lo.y + ch - g);
            theme_plate(dl, lo, hi, Plate::Normal);
            const float face = hi.y - lo.y, at = lo.x + face + U(10), room = hi.x - at - U(6);
            page_face(dl, renderer, who, ImVec2(lo.x + 1, lo.y + 1), ImVec2(lo.x + face, hi.y - 1), U(kTheme.round_line));
            kit_text(dl, g_fonts.heavy, 18, at, lo.y + face * 0.33f, kTheme.title, who.name.c_str(), room);
            const float used_by = kit_text(dl, g_fonts.label, 14, at, lo.y + face * 0.72f, kKitPosition[std::clamp(who.position, 0, 4)], kit_position(who.position, false), room * 0.45f);
            std::snprintf(text, sizeof text, "%s%d", L("Lv."), who.level);
            kit_text(dl, g_fonts.label, 14, at + used_by + U(8), lo.y + face * 0.72f, kTheme.soft, text, room - used_by - U(8));
        }
    }

    const char* const sorts[kBinderSorts] = {L("TP"), L("Name"), L("Element")};
    char sort[96];
    std::snprintf(sort, sizeof sort, L("Sort: %s"), sorts[std::clamp(v.sort, 0, kBinderSorts - 1)]);
    f.action("b", L("Leave"), kBinderBack, true);
    f.action("y", sort, kBinderSortNext, true);
    if (v.pages > 1) f.action("a", L("More players"), kBinderMore, true);
    return f.end(v.dark);
}
