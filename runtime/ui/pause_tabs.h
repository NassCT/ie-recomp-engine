// The pause menu and the field's menu as one screen (docs/features/PAUSE-TABS.md), three tabs that the L and R buttons
// change: the team (the game's own menu, field_menu.h, while the game runs), the game (resume, quick saves,
// achievements...) and the settings. Here: the tabs, a line of the left column and the first page. The pages of settings
// are those of ui.cpp, in the look of theme.h. Included by ui.cpp only, before the pause screen.

// --- The tabs --------------------------------------------------------------------------------------------------------

struct TabBar {
    ImVec2 lo[3] = {{-1, -1}}, hi[3] = {{-1, -1}};
    int first = 0;
    float left = 0, cy = 0;
};
const char* tab_name(int i) { return i == int(PauseTab::Team) ? L("Team") : i == int(PauseTab::Game) ? L("Game") : L("Settings"); }

// The first button of the game's L or R, as the player's device shows it.
bool shoulder(const char* button, InputView& out) {
    const bool gamepad = gamepad_used_last();
    const std::vector<std::string> bound = list_items(get(binding_section(gamepad), button));
    if (bound.empty()) return false;
    out = input_view(bound.front(), gamepad, family_of(connected_pad()));
    return true;
}

// `team`: there is a tab of the team, not with a cartridge whose menu is not read.
TabBar tab_bar(float left, float cy, bool team = true) {
    TabBar bar;
    bar.left = left, bar.cy = cy, bar.first = team ? 0 : int(PauseTab::Game);
    InputView key;
    float x = left + (shoulder("L", key) ? view_width(key) + U(12) : 0);
    for (int i = bar.first; i < 3; i++) {
        const float w = text_size(g_fonts.heavy, 20, tab_name(i)).x + U(44);
        bar.lo[i] = ImVec2(x, cy - U(23)), bar.hi[i] = ImVec2(x + w, cy + U(23));
        x += w + U(8);
    }
    return bar;
}

// `team`: the game can open its menu now; else its tab is grey.
void draw_tabs(ImDrawList* dl, const TabBar& bar, PauseTab chosen, int hover, bool team) {
    const Family family = family_of(connected_pad());
    InputView key;
    if (shoulder("L", key)) draw_view(dl, bar.left, bar.cy, key, family, kTheme.ink);
    if (shoulder("R", key)) draw_view(dl, bar.hi[2].x + U(12), bar.cy, key, family, kTheme.ink);
    for (int i = bar.first; i < 3; i++) {
        const bool on = i == int(chosen), can = team || i != int(PauseTab::Team);
        const ImU32 bg = on ? kTheme.on : i == hover && can ? kTheme.hover : kTheme.unset;
        fill(dl, bar.lo[i], bar.hi[i], kTheme.lean, bg, bg, -1, U(kTheme.round_line));
        const ImVec2 ts = text_size(g_fonts.heavy, 20, tab_name(i));
        text_at(dl, g_fonts.heavy, 20, ImVec2((bar.lo[i].x + bar.hi[i].x - ts.x) / 2, bar.cy - ts.y / 2),
                on ? kTheme.on_ink : can ? kTheme.ink : kTheme.off_ink, tab_name(i));
    }
}

// --- The left column ---------------------------------------------------------------------------------------------------

// A line: `current`: its page is on the right; `here`: the column has the cursor. `rail`: the picture alone.
bool pause_line(const char* id, const char* label, const char* icon_name, const std::string& more, float w, float h, bool current, bool here,
                bool rail, bool red = false) {
    const ImVec2 lo = ImGui::GetCursorScreenPos(), hi(lo.x + w, lo.y + h);
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(w, h), kNavButton);
    const bool focused = nav_focused(), hovered = ImGui::IsItemHovered(), on = current ? here : focused && !red;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (red) {
        theme_box(dl, lo, hi, kTheme.round_line, kTheme.leave, kTheme.leave, focused ? kTheme.on_edge : kTheme.edge, focused ? 3 : 1);
        if (hovered) fill(dl, lo, hi, kTheme.lean, kTheme.hover, kTheme.hover, -1, U(kTheme.round_line));
    } else {
        theme_plate(dl, lo, hi, on ? Plate::Chosen : hovered ? Plate::Hover : Plate::Normal);
        if (current && !on) outline(dl, lo, hi, kTheme.lean, kTheme.on, U(3), -1, U(kTheme.round_line));
    }
    const ImU32 ink = on ? kTheme.on_ink : current ? kTheme.accent : kTheme.title;
    const float cy = (lo.y + hi.y) / 2, size = std::min(h * 0.45f, U(30)), pad = U(18);
    if (rail && !*icon_name) {  // a cross
        const ImVec2 c((lo.x + hi.x) / 2, cy);
        const float r = size * 0.3f;
        dl->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), ink, U(3));
        dl->AddLine(ImVec2(c.x - r, c.y + r), ImVec2(c.x + r, c.y - r), ink, U(3));
    }
    if (rail) {
        icon(dl, icon_name, ImVec2((lo.x + hi.x) / 2, cy), size, ink, kTheme.on_band, 0);
        if (hovered) ImGui::SetTooltip("%s", label);
        return pressed;
    }
    if (*icon_name) icon(dl, icon_name, ImVec2(lo.x + pad + U(14), cy), size, ink, on ? kTheme.on : kTheme.on_band, 0);
    const float x = lo.x + pad + (*icon_name ? U(42) : 0), ms = more.empty() ? 0 : text_size(g_fonts.text, 17, more.c_str()).x;
    if (ms > 0) text_at(dl, g_fonts.text, 17, ImVec2(hi.x - pad - ms, cy - text_size(g_fonts.text, 17, more.c_str()).y / 2), on ? kTheme.on_soft : kTheme.soft, more.c_str());
    float css = h > U(70) ? 26.0f : 20.0f;
    const float room = hi.x - pad - ms - (ms > 0 ? U(12) : 0) - x, wide = text_size(g_fonts.heavy, css, label).x;
    if (wide > room) css *= std::max(0.6f, room / wide);
    text_at(dl, g_fonts.heavy, css, ImVec2(x, cy - text_size(g_fonts.heavy, css, label).y / 2), ink, label);
    return pressed;
}

// --- The first page ------------------------------------------------------------------------------------------------------

// The latest quick saves, in pictures, and the settings changed the most often.
void home_page(const std::vector<StateSlot>& slots, PauseAction& action, int& slot) {
    static int asked = 0;
    bool ask = false;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    section(L("Quick saves"), true);
    std::vector<std::pair<std::filesystem::file_time_type, int>> latest;
    for (size_t i = 0; i < slots.size(); i++) {
        std::error_code ec;
        const auto when = std::filesystem::last_write_time(utf8_path(slots[i].thumbnail), ec);
        if (slots[i].loadable) latest.emplace_back(ec ? std::filesystem::file_time_type::min() : when, int(i));
    }
    std::sort(latest.begin(), latest.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    if (latest.empty()) {
        note(L("Nothing saved here yet"));
    } else {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x, gap = U(12), w = (width - 2 * gap) / 3, h = std::floor(w * 0.6f);
        for (size_t i = 0; i < latest.size() && i < 3; i++) {
            const StateSlot& s = slots[size_t(latest[i].second)];
            const ImVec2 lo(at.x + (w + gap) * float(i), at.y), hi(lo.x + w, lo.y + h);
            ImGui::SetCursorScreenPos(lo);
            ImGui::PushID(int(i));
            if (ImGui::InvisibleButton("##moment", ImVec2(w, h), kNavButton)) ask = true, asked = latest[i].second + 1;
            ImGui::PopID();
            const bool hovered = ImGui::IsItemHovered();
            const float round = U(kTheme.round_line), name = text_px(g_fonts.label, 14) * 1.1f;
            const float strip = U(4) + name + text_px(g_fonts.text, 13) * 1.1f + U(4);
            dl->AddRectFilled(lo, hi, kTheme.off, round);
            if (SDL_Texture* picture = s.thumbnail.empty() ? nullptr : fresh_texture(s.thumbnail)) {
                float tw = 0, th = 0;
                SDL_GetTextureSize(picture, &tw, &th);
                // As much of it as fills the card.
                const float part = (w / h) / (tw / th), u = part < 1 ? (1 - part) / 2 : 0, v = part > 1 ? (1 - 1 / part) / 2 : 0;
                dl->AddImageRounded(as_texture_ref(picture), lo, hi, ImVec2(u, v), ImVec2(1 - u, 1 - v), IM_COL32_WHITE, round);
            }
            dl->AddRectFilled(ImVec2(lo.x, hi.y - strip), hi, faded(kTheme.ground, 0.82f), round, ImDrawFlags_RoundCornersBottom);
            char numbered[64];
            std::snprintf(numbered, sizeof numbered, L("Quick save %d"), latest[i].second + 1);
            dl->PushClipRect(lo, ImVec2(hi.x - U(6), hi.y), true);
            text_at(dl, g_fonts.label, 14, ImVec2(lo.x + U(10), hi.y - strip + U(4)), kTheme.title, s.place.empty() ? numbered : s.place.c_str());
            text_at(dl, g_fonts.text, 13, ImVec2(lo.x + U(10), hi.y - strip + U(4) + name), kTheme.soft, s.text.c_str());
            dl->PopClipRect();
            outline(dl, lo, hi, 0, hovered ? kTheme.on : kTheme.edge, U(hovered ? 2 : 1), -1, round);
            if (nav_focused()) outline(dl, lo, hi, 0, kTheme.on, U(3), -1, round);
        }
        ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + h + U(4)));
        ImGui::Dummy(ImVec2(width, 0));
    }
    section(L("Common settings"));
    volume_row(true);
    text_speed_row(true);
    match_difficulty_row(true);
    char question[200];
    std::snprintf(question, sizeof question, L("Load the quick save in slot %d? Where you are now in the game is lost unless you saved it."), asked);
    if (ask) ImGui::OpenPopup("##home_load");
    if (ask_dialog("##home_load", L("Load"), question, L("Load"), true)) {
        action = PauseAction::LoadState;
        slot = asked;
    }
}
