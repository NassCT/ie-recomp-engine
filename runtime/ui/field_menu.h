// The field's menu and the button that opens it (ntr/field_menu.h), in the colours of theme.h. Included by ui.cpp only,
// after native_kit.h, whose parts it uses. The host gives the mouse and gets back the line that was clicked.

namespace {

const char* menu_icon(FieldMenuItem item) {
    switch (item) {
        case FieldMenuItem::Players: return "player";
        case FieldMenuItem::Techniques: return "technique";
        case FieldMenuItem::Inventory: return "bottle";
        case FieldMenuItem::Formation: return "pitch";
        case FieldMenuItem::Infos: return "star";
        case FieldMenuItem::System: return "gear";
        case FieldMenuItem::Save: return "save";
        case FieldMenuItem::Items: return "bottle";
        case FieldMenuItem::Equipment: return "boot";
        case FieldMenuItem::Kits: return "shirt";
        case FieldMenuItem::Match: return "pitch";
        case FieldMenuItem::Duel: return "fist";
        case FieldMenuItem::Multiplayer: return "globe";
        case FieldMenuItem::Blog: return "blog";
        case FieldMenuItem::Index: return "book";
        case FieldMenuItem::TechniqueIndex: return "technique";
        case FieldMenuItem::Recruitment: return "search";
        case FieldMenuItem::Transfer: return "swap";
        case FieldMenuItem::Records: return "star";
        case FieldMenuItem::Status: return "info";
        case FieldMenuItem::Results: return "globe";
        case FieldMenuItem::Tournament: return "trophy";
        case FieldMenuItem::Help: return "help";
        case FieldMenuItem::Settings: return "sliders";
        default: return "";
    }
}

// What a line leads to, in small below its name.
std::string menu_under(const FieldMenuLine& line) {
    std::string out;
    for (const FieldMenuLine& l : line.lines)
        if (l.available) out += (out.empty() ? "" : ", ") + l.label;
    return out;
}

void menu_hint(ImDrawList* dl, float& right, float cy, const char* button, const char* word) {
    const bool gamepad = gamepad_used_last();
    const std::vector<std::string> bound = list_items(get(binding_section(gamepad), button));
    if (bound.empty()) return;
    const Family family = family_of(connected_pad());
    const InputView key = input_view(bound.front(), gamepad, family);
    const ImVec2 ts = text_size(g_fonts.label, 17, word);
    right -= ts.x;
    text_at(dl, g_fonts.label, 17, ImVec2(right, cy - ts.y / 2), kTheme.ink, word);
    right -= U(8) + view_width(key);
    draw_view(dl, right, cy, key, family, kTheme.ink);
    right -= U(26);
}

// The lines of the main list, each a plate with its picture.
void menu_main(ImDrawList* dl, const FieldMenuView& v, ImVec2 lo, ImVec2 hi) {
    const int n = int(v.lines.size());
    const float gap = U(10), h = std::min(U(82), (hi.y - lo.y - gap * float(n - 1)) / float(std::max(n, 1)));
    const int chosen = v.cursor.empty() ? -1 : v.cursor[0];
    for (int i = 0; i < n; i++) {
        const FieldMenuLine& line = v.lines[size_t(i)];
        const ImVec2 a(lo.x, lo.y + (h + gap) * float(i)), b(hi.x, a.y + h);
        const bool hover = kit_zone(a, b, field_menu_area({i})), here = i == chosen;
        const bool on = here && v.cursor.size() == 1;  // else its list has the cursor
        const Plate state = on ? Plate::Chosen : !line.available ? Plate::Off : hover ? Plate::Hover : Plate::Normal;
        theme_plate(dl, a, b, state);
        if (here && !on) outline(dl, a, b, kTheme.lean, kTheme.on, U(3), -1, U(kTheme.round_line));
        const float band = h * 1.05f;
        dl->AddRectFilled(a, ImVec2(a.x + band, b.y), on ? kTheme.on_band : kTheme.band, U(kTheme.round_line), ImDrawFlags_RoundCornersLeft);
        icon(dl, menu_icon(line.item), ImVec2(a.x + band / 2, (a.y + b.y) / 2), h * 0.48f, line.available ? kTheme.title : kTheme.off_ink, kTheme.on_band, 0);
        const std::string under = menu_under(line);
        const float x = a.x + band + U(20), room = b.x - U(18) - x, mid = (a.y + b.y) / 2;
        const ImU32 ink = on ? kTheme.on_ink : here ? kTheme.accent : line.available ? kTheme.title : kTheme.off_ink;
        kit_text(dl, g_fonts.heavy, 24, x, under.empty() ? mid : mid - h * 0.16f, ink, line.label.c_str(), room);
        if (!under.empty()) kit_text(dl, g_fonts.text, 17, x, mid + h * 0.22f, on ? kTheme.on_soft : kTheme.soft, under.c_str(), room);
    }
}

// The list a line opens, under its name; `path` leads to it, `chosen` is its line once it is open. Returns its bottom.
float menu_under_list(ImDrawList* dl, const FieldMenuLine& of, std::vector<int> path, int chosen, bool last, ImVec2 lo, float right) {
    const float row = U(46), head = U(48);
    const ImVec2 hi(right, lo.y + head + row * float(of.lines.size()) + U(10));
    theme_panel(dl, lo, hi);
    kit_zone(lo, hi, -1);
    kit_text(dl, g_fonts.label, 19, lo.x + U(22), lo.y + head / 2 + U(2), kTheme.accent, of.label.c_str(), right - lo.x - U(44));
    path.push_back(0);
    for (int i = 0; i < int(of.lines.size()); i++) {
        const FieldMenuLine& line = of.lines[size_t(i)];
        const ImVec2 a(lo.x + U(10), lo.y + head + row * float(i)), b(right - U(10), a.y + row - U(4));
        path.back() = i;
        const bool hover = kit_zone(a, b, field_menu_area(path)), here = i == chosen, on = here && last;
        // The line on the way to a deeper list keeps its edge only.
        theme_plate(dl, a, b, on ? Plate::Chosen : !line.available ? Plate::Off : hover ? Plate::Hover : Plate::Normal, kTheme.round_button);
        if (here && !on) outline(dl, a, b, kTheme.lean, kTheme.on, U(2), -1, U(kTheme.round_button));
        const char* const mark = menu_icon(line.item);
        const float x = a.x + U(*mark ? 48.0f : 16.0f);
        const ImU32 ink = on ? kTheme.on_ink : line.available ? kTheme.title : kTheme.off_ink;
        if (*mark) icon(dl, mark, ImVec2(a.x + U(26), (a.y + b.y) / 2), U(22), ink, on ? kTheme.on : kTheme.plate_bottom, 0);
        kit_text(dl, g_fonts.heavy, 19, x, (a.y + b.y) / 2, ink, line.label.c_str(), b.x - x - U(16));
    }
    return hi.y;
}

}  // namespace

// Over the whole window, the game's picture darker behind it. The list of the chosen line shows before it is open, and
// a click beside the lines goes back.
// `tabs`: it is the first tab of the pause menu.
int field_menu(Config& config, SDL_Renderer* renderer, const FieldMenuView& v, const PageMouse& mouse, bool tabs) {
    if (!g_session.config) g_session.config = &config;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    const int from = dl->VtxBuffer.Size;
    const float saved_u = g_u;
    g_u = std::min(size.y / 720, size.x / 960);  // it fills the window: the size chosen for the interface would not fit
    g_kit.mouse = mouse;
    g_kit.clicked = -1;
    theme_veil(dl, size);
    kit_zone(ImVec2(0, 0), size, field_menu_area({}));

    const float width = std::min(size.x, U(1360)), left = std::floor((size.x - width) / 2 + width * 0.035f), right = std::ceil((size.x + width) / 2 - width * 0.035f);
    const float top = U(104), bottom = size.y - U(62), split = left + (right - left) * 0.54f, column = split + U(34);
    if (tabs) {
        const TabBar bar = tab_bar(left, U(47));
        int hover = -1;
        for (int i = 0; i < 3; i++)
            if (kit_zone(bar.lo[i], bar.hi[i], kFieldMenuTabs + i)) hover = i;
        draw_tabs(dl, bar, PauseTab::Team, hover, true);
    } else {
        kit_text(dl, g_fonts.heavy, 40, left, U(58), kTheme.title, L("Menu"), split - left);
    }
    menu_main(dl, v, ImVec2(left, top), ImVec2(split, bottom));

    // Beside it: the lists of the lines chosen, then what is left of the height for the team.
    float y = top;
    std::vector<int> path;
    const std::vector<FieldMenuLine>* lines = &v.lines;
    for (size_t level = 0; level < v.cursor.size(); level++) {
        const int chosen = v.cursor[level], next = level + 1 < v.cursor.size() ? v.cursor[level + 1] : -1;
        if (chosen < 0 || chosen >= int(lines->size()) || (*lines)[size_t(chosen)].lines.empty()) break;
        const FieldMenuLine& of = (*lines)[size_t(chosen)];
        path.push_back(chosen);
        y = menu_under_list(dl, of, path, next, level + 2 == v.cursor.size(), ImVec2(column, y), right) + U(14);
        lines = &of.lines;
    }
    const float inner = right - column - U(44);
    if (v.team.shown && y + U(150) <= bottom + U(8)) {  // in the place of the two others
        const ImVec2 lo(column, y), hi(right, y + U(150));
        theme_panel(dl, lo, hi);
        const float side = U(118), x = lo.x + U(20) + side + U(22), room = hi.x - U(22) - x;
        if (SDL_Texture* const t = kit_picture(renderer, v.team.crest)) dl->AddImage(as_texture_ref(t), ImVec2(lo.x + U(20), lo.y + U(16)), ImVec2(lo.x + U(20) + side, lo.y + U(16) + side));
        kit_text(dl, g_fonts.heavy, 26, x, lo.y + U(32), kTheme.title, v.team.name.c_str(), room);
        kit_text(dl, g_fonts.text, 20, x, lo.y + U(62), kTheme.ink, v.team.title.c_str(), room);
        const bool expert = v.team.level >= 60;  // as the DS screen says it
        const char* const names[2] = {expert ? "" : L("Level"), L("Wins")};
        const std::string values[2] = {expert ? L("Expert") : std::to_string(v.team.level), std::to_string(v.team.wins)};
        for (int i = 0; i < 2; i++) {
            const float at = x + room / 2 * float(i);
            const float w = *names[i] ? kit_text(dl, g_fonts.label, 18, at, lo.y + U(112), kTheme.accent, names[i], room * 0.3f) + U(10) : 0;
            kit_text(dl, g_fonts.heavy, 28, at + w, lo.y + U(111), kTheme.title, values[i].c_str(), room / 2 - w - U(8));
        }
        y = bottom;
    }
    if (!v.objective.empty() && y + U(80) <= bottom) {
        theme_panel(dl, ImVec2(column, y), ImVec2(right, y + U(80)));
        kit_text(dl, g_fonts.label, 17, column + U(22), y + U(24), kTheme.accent, L("Objective"), inner);
        kit_text(dl, g_fonts.text, 21, column + U(22), y + U(54), kTheme.ink, v.objective.c_str(), inner);
        y += U(94);
    }
    if (y + U(80) <= bottom) {
        theme_panel(dl, ImVec2(column, y), ImVec2(right, y + U(80)));
        const uint32_t points[2] = {v.motivation, v.friendship};
        for (int i = 0; i < 2; i++) {
            const float x = column + U(22) + inner * 0.5f * float(i);
            kit_text(dl, g_fonts.label, 17, x, y + U(24), kTheme.accent, v.points[i].c_str(), inner * 0.5f - U(10));
            kit_text(dl, g_fonts.heavy, 26, x, y + U(54), kTheme.ink, std::to_string(points[i]).c_str(), inner * 0.5f - U(10));
        }
    }
    float x = right;
    menu_hint(dl, x, size.y - U(32), "B", L("Back"));
    if (!v.team.shown || v.team.opens) menu_hint(dl, x, size.y - U(32), "A", L("Open"));
    kit_fade(dl, from, v.light);
    g_u = saved_u;
    return g_kit.clicked;
}

// In place of the bag, on the top right corner of a picture. Returns how much of it, from that corner.
SDL_FPoint field_button(Config& config, SDL_FPoint size, float unit) {
    if (!g_session.config) g_session.config = &config;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const float saved_u = g_u;
    g_u = unit * std::clamp(g_ui_scale, 0.85f, 1.25f);
    size.x *= g_overlay_scale, size.y *= g_overlay_scale;
    const bool gamepad = gamepad_used_last();
    const std::vector<std::string> bound = list_items(get(binding_section(gamepad), "X"));
    const Family family = family_of(connected_pad());
    const InputView key = bound.empty() ? InputView() : input_view(bound.front(), gamepad, family);
    const float text = text_size(g_fonts.heavy, 20, L("Menu")).x, keys = bound.empty() ? 0 : view_width(key) + U(12), h = U(48);
    const ImVec2 lo(size.x - text - keys - U(68), U(18)), hi(size.x + U(20), lo.y + h);
    theme_plate(dl, lo, hi, Plate::Normal);
    icon(dl, "player", ImVec2(lo.x + U(28), (lo.y + hi.y) / 2), U(24), kTheme.title, kTheme.on_band, 0);
    kit_text(dl, g_fonts.heavy, 20, lo.x + U(50), (lo.y + hi.y) / 2, kTheme.title, L("Menu"), text + 1);
    if (!bound.empty()) draw_view(dl, lo.x + U(50) + text + U(12), (lo.y + hi.y) / 2, key, family, kTheme.ink);
    g_u = saved_u;
    return {(size.x - lo.x) / g_overlay_scale, hi.y / g_overlay_scale};
}
