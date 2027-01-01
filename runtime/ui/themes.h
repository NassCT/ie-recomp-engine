// The looks of [video] theme, for the pages that have them (themed_team.h, themed_menu.h, themed_items.h): "arcade", the DS
// game's orange lines and letters on one large page, "victory_light", a light page with cards, "victory_dark", those cards
// in dark blue, and "inazuma", the same layout with the launcher's glass, lines and slanted letters. Both are laid out on a sheet of 1280 x 720
// that fills the window's height or width; the ground goes on around it. Included by ui.cpp only, after team_page.h.

namespace {

// The colours a look gives to what both have: the panels that open over a page, their lines, their words.
struct Look {
    ImU32 veil, panel, border, edge;          // behind what opens, its ground, the line around it, the one around that
    ImU32 row, cell, line, chosen, chosen_edge;
    ImU32 ink, on_ink, title, soft, off;      // words: on a row, on the chosen one, above, quieter, of what cannot be done
    ImU32 more, less, fp, tp;
    // Of the pages with cards (Victory, Inazuma), whose cards are in `border` and their shadow in `edge`:
    ImU32 card_end, card_lit, tile, track, accent, reserve, mesh, fog, gold;  // a line's right end, under the mouse; a box in a card, behind a gauge, a sign or a heading, the reserve, the stats' web, over what cannot be chosen, a legend
};
constexpr Look kArcadeLook = {
    rgba(16, 24, 32, 0.55f), kEmberList, rgba(24, 24, 24), rgba(231, 231, 231),
    rgba(222, 82, 0), rgba(198, 66, 0), rgba(107, 49, 8), rgba(255, 140, 28), IM_COL32_WHITE,
    IM_COL32_WHITE, IM_COL32_WHITE, rgba(247, 165, 16), kEmberSoft, rgba(168, 124, 100),
    rgba(140, 247, 107), rgba(255, 150, 130), rgba(255, 181, 49), rgba(140, 247, 107)};
constexpr Look kLightLook = {
    rgba(23, 35, 58, 0.45f), rgba(246, 249, 252), rgba(255, 255, 255), rgba(142, 165, 191),
    rgba(227, 233, 240), rgba(210, 219, 229), rgba(195, 207, 220), rgba(10, 95, 226), rgba(27, 224, 160),
    rgba(38, 55, 77), IM_COL32_WHITE, rgba(21, 55, 107), rgba(70, 86, 108), rgba(150, 163, 178),
    rgba(24, 140, 62), rgba(204, 48, 40), rgba(200, 98, 0), rgba(38, 138, 52),
    rgba(241, 244, 248), rgba(210, 226, 246), rgba(238, 243, 248), rgba(214, 223, 233), rgba(10, 95, 226), rgba(91, 63, 176), rgba(169, 186, 203),
    rgba(226, 234, 242, 0.6f), rgba(168, 104, 0)};
constexpr Look kInazumaLook = {
    rgba(2, 6, 18, 0.6f), rgba(10, 24, 62), rgba(17, 36, 88), rgba(3, 8, 24),
    rgba(24, 46, 100), rgba(30, 54, 114), rgba(52, 88, 160), rgba(31, 95, 232), rgba(255, 211, 77),
    rgba(234, 241, 255), IM_COL32_WHITE, IM_COL32_WHITE, rgba(159, 180, 220), rgba(104, 122, 166),
    rgba(110, 230, 160), rgba(255, 140, 130), rgba(255, 174, 46), rgba(110, 230, 140),
    rgba(11, 25, 64), rgba(30, 72, 160), rgba(11, 25, 66), rgba(6, 14, 40), rgba(88, 184, 255), rgba(190, 168, 255), rgba(66, 98, 164),
    rgba(6, 13, 36, 0.62f), rgba(255, 211, 77)};

constexpr ImU32 kCard[5][2] = {{rgba(157, 177, 199), rgba(130, 151, 176)}, {rgba(79, 178, 245), rgba(28, 108, 196)}, {rgba(111, 203, 82), rgba(44, 138, 53)},
                               {rgba(255, 106, 80), rgba(196, 43, 34)}, {rgba(243, 169, 60), rgba(199, 115, 18)}};  // none, wind, wood, fire, earth
constexpr Look kDarkLook = {
    rgba(3, 8, 24, 0.6f), rgba(18, 38, 88), rgba(22, 45, 102), rgba(5, 12, 34),
    rgba(15, 31, 74), rgba(30, 58, 124), rgba(46, 78, 152), rgba(10, 95, 226), rgba(27, 224, 160),
    rgba(236, 240, 247), IM_COL32_WHITE, IM_COL32_WHITE, rgba(172, 192, 228), rgba(116, 140, 188),
    rgba(108, 226, 142), rgba(255, 138, 128), rgba(255, 176, 60), rgba(112, 222, 128),
    rgba(18, 37, 86), rgba(36, 84, 176), rgba(15, 31, 74), rgba(9, 20, 52), rgba(96, 170, 255), rgba(188, 168, 255), rgba(74, 108, 184),
    rgba(8, 17, 46, 0.62f), rgba(255, 200, 70)};
enum class Say { Plain, Bold, Small };  // Small: the 8 dots letters of the orange look

struct Big {
    Config& config;
    ImDrawList* const dl = ImGui::GetBackgroundDrawList();
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    const PageTheme theme;
    const bool orange, glass;  // Arcade, Inazuma
    const Look& look;
    const bool finger = g_kit.touch.finger, part = g_kit.touch.w > 0 && g_kit.touch.h > 0;  // `part`: a phone covers some of the window
    const ImVec2 room = part ? ImVec2(g_kit.touch.w, g_kit.touch.h) : size;
    const float s = std::min(room.x / 1280, room.y / 720), ox = std::floor((part ? g_kit.touch.x : 0) + (room.x - 1280 * s) / 2), oy = std::floor((part ? g_kit.touch.y : 0) + (room.y - 720 * s) / 2);
    const float saved_u = g_u;
    const bool gamepad = gamepad_used_last();
    const Family family = family_of(connected_pad());
    float right = 1246;  // where the next key of the last line ends

    // `over`: what goes over a page already drawn in this frame, whose pictures have to stay.
    Big(Config& c, const PageMouse& mouse, PageTheme theme, bool over = false) : config(c), theme(theme), orange(theme == PageTheme::Arcade), glass(theme == PageTheme::Inazuma),
        look(orange ? kArcadeLook : glass ? kInazumaLook : theme == PageTheme::VictoryDark ? kDarkLook : kLightLook) {
        if (!g_session.config) g_session.config = &config;
        g_kit.mouse = mouse;
        g_kit.clicked = -1;
        if (!over && g_kit.pictures.size() > 160) native_kit_forget();  // before drawing, never between that and the frame
        g_u = s;
        g_key_theme = theme;
        g_sheet = true;
    }
    int end(float dark) const {  // the area clicked
        if (dark > 0) dl->AddRectFilled(ImVec2(0, 0), size, rgba(0, 0, 0, dark));
        g_u = saved_u;
        g_key_theme = PageTheme::None;
        g_sheet = false;
        return g_kit.clicked;
    }

    ImVec2 at(float x, float y) const { return ImVec2(std::floor(ox + x * s + 0.5f), std::floor(oy + y * s + 0.5f)); }
    void box(float x, float y, float w, float h, ImU32 col, float round = 0) const { dl->AddRectFilled(at(x, y), at(x + w, y + h), col, corner(round) * s); }
    float corner(float round) const { return glass ? std::min(round, 3.0f) : round; }
    // A card on the ground, `round` its corners: with a shadow, or the launcher's glass.
    void card(float x, float y, float w, float h, float round) const {
        if (!glass) {
            box(x, y + (round > 9 ? 4.0f : 3.0f), w, h, look.edge, round), box(x, y, w, h, look.border, round);
            return;
        }
        shade(x, y, w, h, rgba(14, 32, 82), rgba(7, 16, 46));
        frame(x, y, w, h, 1, rgba(120, 190, 255, 0.34f));
        if (h > 100) shade(x, y, w * 0.55f, 2.5f, rgba(58, 208, 255), rgba(42, 107, 255), true);
    }
    void shade(float x, float y, float w, float h, ImU32 from, ImU32 to, bool across = false) const {
        dl->AddRectFilledMultiColor(at(x, y), at(x + w, y + h), from, across ? to : from, to, across ? from : to);
    }
    void frame(float x, float y, float w, float h, float thick, ImU32 col, float round = 0) const {  // inside x, y, w, h
        const ImVec2 a = at(x, y), b = at(x + w, y + h);
        const float t = std::max(1.0f, std::floor(thick * s + 0.5f));
        if (round > 0) {
            dl->AddRect(ImVec2(a.x + t / 2, a.y + t / 2), ImVec2(b.x - t / 2, b.y - t / 2), col, std::max(0.0f, corner(round) - thick / 2) * s, 0, t);
            return;
        }
        dl->AddRectFilled(a, ImVec2(b.x, a.y + t), col), dl->AddRectFilled(ImVec2(a.x, b.y - t), b, col);
        dl->AddRectFilled(ImVec2(a.x, a.y + t), ImVec2(a.x + t, b.y - t), col), dl->AddRectFilled(ImVec2(b.x - t, a.y + t), ImVec2(b.x, b.y - t), col);
    }
    // A parallelogram that leans by `lean` over its height, shaded from left to right.
    void leaning(float x, float y, float w, float h, float lean, ImU32 left, ImU32 to) const {
        const ImVec2 a = at(x + lean, y), b = at(x + w, y), c = at(x + w - lean, y + h), d = at(x, y + h);
        const ImVec2 quad[4] = {a, b, c, d};
        const int first = dl->VtxBuffer.Size;
        dl->AddConvexPolyFilled(quad, 4, left);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, ImVec2(d.x, a.y), ImVec2(b.x, a.y), left, to);
    }
    bool zone(float x, float y, float w, float h, int area) const { return kit_zone(at(x, y), at(x + w, y + h), area); }
    bool over(float x, float y, float w, float h) const { return kit_hovered(at(x, y), at(x + w, y + h)); }
    void mark(const char* name, float cx, float cy, float side, ImU32 col, ImU32 cut) const { icon(dl, name, at(cx, cy), side * s, col, cut, 0); }
    void picture(SDL_Renderer* renderer, const TeamPlayer& p, float x, float y, float w, float h, float fade = 1, float zoom = 1) const {
        SDL_Texture* const t = kit_picture(renderer, p);
        if (!t) return;
        // The width of the box, or more with `zoom`, the top of the head at its top.
        const float high = std::min(1.0f, h / w / zoom), wide = high * w / h, u = (1 - wide) / 2, v = std::min(0.02f, 1 - high);
        dl->AddImage(as_texture_ref(t), at(x, y), at(x + w, y + h), ImVec2(u, v), ImVec2(u + wide, v + high), faded(IM_COL32_WHITE, fade));
    }

    // --- Words ---
    static const GameFont* face_of(Say face) { return g_game_font ? g_game_font(face == Say::Bold ? GameFace::Bold : face == Say::Small ? GameFace::Small : GameFace::Plain) : nullptr; }
    // The size of a dot of the game's letters, in pixels of the window: whole, or some lines of a letter would be thicker.
    int dot_of(float css, Say face) const { return std::max(1, int(css / (face == Say::Small ? 8.0f : 12.0f) * s + 0.4f)); }
    float wide(float css, const char* text, Say face = Say::Plain) const {  // of the sheet
        if (const GameFont* const font = orange ? face_of(face) : nullptr) {
            float w = 0;
            if (game_letters(*font, text, nullptr, [&](const GameLetter* l) { w += letter_dots(l); })) return std::max(0.0f, w - 1) * float(dot_of(css, face)) / s;
        }
        return text_size(letters(face, css), css * fit(face), text).x / s;
    }
    // Without the game's letters: the launcher's slanted ones for Inazuma's names and titles.
    ImFont* letters(Say face, float css) const { return face == Say::Plain && !orange ? g_fonts.text : !glass ? g_fonts.bold : css >= 30 ? g_fonts.heavy : g_fonts.label; }
    float fit(Say face) const { return orange ? 0.86f : glass && face != Say::Plain ? 0.84f : 1.0f; }  // they are wider
    // Centred on cy, narrower when it has no `room`. Its width.
    float say(float x, float cy, float css, ImU32 col, const char* text, float room, float align = 0, Say face = Say::Plain) const {
        if (room <= 0 || !*text) return 0;
        const GameFont* const font = orange ? face_of(face) : nullptr;
        float w = 0;
        if (!font || !game_letters(*font, text, nullptr, [&](const GameLetter* l) { w += letter_dots(l); }))
            return std::min(room, kit_text(dl, letters(face, css), css * fit(face), ox + x * s, oy + cy * s, col, text, room * s, align) / s);
        w = std::max(0.0f, w - 1);
        int dot = dot_of(css, face);
        while (dot > 1 && w * float(dot) > room * s + 1) dot--;
        if (face != Say::Small && dot < dot_of(css, face)) {  // the game's small letters rather than tiny ones
            const float less = css * 2 / 3;
            if (dot_of(less, Say::Small) * 8 > dot * 12 && wide(less, text, Say::Small) <= room) return say(x, cy, less, col, text, room, align, Say::Small);
        }
        if ((dot == 1 && dot_of(css, face) > 1) || w * float(dot) > room * s + float(dot)) return std::min(room, kit_text(dl, g_fonts.bold, css * 0.86f, ox + x * s, oy + cy * s, col, text, room * s, align) / s);  // ours, narrower, rather than a word cut or tiny
        const float d = float(dot), left = ox + x * s + (room * s - w * d) * align;
        const float py = std::floor(oy + cy * s - float(font->top + font->bottom) * d / 2);
        draw_letters(dl, *font, std::floor(left), py, d, col, text, nullptr, ox + (x + room) * s + d);  // what still has no room is cut
        return w * d / s;
    }
    float say(float x, float cy, float css, ImU32 col, const std::string& text, float room, float align = 0, Say face = Say::Plain) const {
        return say(x, cy, css, col, text.c_str(), room, align, face);
    }
    // On at most `most` lines, each `step` below the last. How many.
    int lines(float x, float y, float css, float step, ImU32 col, const std::string& text, float room, int most, float align = 0, Say face = Say::Plain) const {
        std::vector<std::string> out(1);
        for (size_t i = 0; i < text.size();) {
            size_t next = std::min(text.find_first_of(" \n", i), text.size());
            while (next + 1 < text.size() && text[next] == ' ' && std::strchr("!?:;", text[next + 1])) next = std::min(text.find_first_of(" \n", next + 1), text.size());  // a French sign stays with its word
            const std::string word = text.substr(i, next - i), longer = out.back().empty() ? word : out.back() + " " + word;
            if (!out.back().empty() && int(out.size()) < most && wide(css, longer.c_str(), face) > room) out.push_back(word);
            else out.back() = longer;
            if (next < text.size() && text[next] == '\n' && int(out.size()) < most) out.emplace_back();
            i = next + 1;
        }
        for (size_t i = 0; i < out.size(); i++) say(x, y + step * float(i), css, col, out[i], room, align, face);
        return int(out.size());
    }

    // --- Parts ---
    // The player's own key for a button of the DS; its width.
    // `typed`: the keyboard's own key instead, where it writes.
    float key(const char* button, float x, float cy, ImU32 col, bool draw = true, const char* typed = nullptr) const {  // a finger has none
        if (finger) return 0;
        const std::vector<std::string> bound = typed ? std::vector<std::string>{typed} : list_items(get(binding_section(gamepad), button));
        if (bound.empty()) return 0;
        const InputView view = input_view(bound.front(), gamepad, family);
        if (draw) draw_view(dl, ox + x * s, oy + cy * s, view, family, col);
        return view_width(view) / s;
    }
    // What a key does now, clickable: from the right of the last line.
    void action(const char* button, const char* label, int area, bool on = true, const char* typed = nullptr) {
        const float css = 24, kw = key(button, 0, 0, 0, false, typed), lw = wide(css, label, Say::Bold), w = (finger ? 22 : 14) + (kw ? kw + 8 : 0) + lw + (finger ? 24 : 16), h = finger ? 62 : 50, y = orange ? 636 : finger ? 645 : 650;
        const float x = right - w;
        // For a finger, down to the edge of the sheet and as wide as the next one lets it.
        const bool hover = on && (finger ? zone(x - (orange ? 8 : 5), y - 8, w + (orange ? 16 : 10), 728 - y, area) : zone(x, y, w, h, area));
        const ImU32 ink = orange ? on ? IM_COL32_WHITE : rgba(130, 130, 130) : on ? look.ink : look.off;
        if (orange) {
            box(x - 4, y - 4, w + 8, h + 8, rgba(24, 24, 24), 17);
            box(x, y, w, h, hover ? rgba(88, 88, 88) : rgba(57, 57, 57), 14);
            frame(x, y, w, h, 4, on ? rgba(231, 231, 231) : rgba(120, 120, 120), 14);
        } else if (finger) {  // no key says it is one: a button
            box(x, y, w, h, hover ? look.card_lit : look.border, 8);
            frame(x, y, w, h, 2, on ? look.accent : look.line, 8);
        } else if (hover) {
            box(x, y + 3, w, h - 6, look.border, 8);
        }
        key(button, x + 14, y + h / 2, ink, true, typed);
        say(x + (finger ? 22 : 14) + (kw ? kw + 8 : 0), y + h / 2, css, ink, label, lw + 1, 0, Say::Bold);
        right = x - (orange ? 16 : finger ? 10 : 6);
    }

    // The ground and the title's bar. `sign`: the white look's icon.
    void ground(const char* title, const char* sign) const {
        theme_page(dl, size, theme, s, ox, oy);
        if (orange) {
            say(30, 29, 36, look.title, title, 700);
            return;
        }
        if (glass) {  // the launcher's chosen tab, then the name
            leaning(28, 14, 74, 48, 13, rgba(31, 95, 232), rgba(42, 139, 255)), leaning(28, 14, 19, 48, 13, look.gold, look.gold);
            mark(sign, 69, 38, 32, IM_COL32_WHITE, rgba(36, 117, 243));
            say(122, 38, 38, IM_COL32_WHITE, title, 600, 0, Say::Bold);
            return;
        }
        mark(sign, 50, 38, 46, IM_COL32_WHITE, kSun);
        say(160, 38, 34, IM_COL32_WHITE, title, 600, 0, Say::Bold);
    }

    // What opens over the page.
    void panel(float x, float y, float w, float h) const {
        kit_zone(at(x, y), at(x + w, y + h), -1);
        if (orange) {
            box(x - 8, y - 8, w + 16, h + 16, look.border), box(x - 4, y - 4, w + 8, h + 8, look.edge);
            box(x, y, w, h, look.panel);
        } else {
            if (!glass) box(x, y + 5, w, h, look.edge, 12);
            box(x, y, w, h, look.panel, 12), frame(x, y, w, h, 2, look.line, 12);
        }
    }
    // A line that can be chosen.
    void row(float x, float y, float w, float h, bool chosen, bool on, bool hover) const {
        if (orange) {
            box(x, y, w, h, !on ? rgba(140, 62, 20) : chosen || hover ? look.chosen : look.row);
            box(x, y + h - 4, w, 4, look.line);
            if (chosen) frame(x, y - 4, w, h + 4, 4, look.chosen_edge);
        } else if (glass) {  // the launcher's lines: slanted glass, the chosen one blue with its yellow edge
            const ImVec2 a = at(x + 11, y), c = at(x + w, y), d = at(x + w - 11, y + h), e = at(x, y + h);
            leaning(x, y, w, h, 11, chosen ? rgba(31, 95, 232) : hover ? look.card_lit : rgba(10, 24, 62), chosen ? rgba(42, 139, 255) : on ? rgba(8, 19, 52) : rgba(6, 14, 40));
            const ImVec2 edge[4] = {a, c, d, e};
            dl->AddPolyline(edge, 4, chosen ? rgba(110, 173, 251) : rgba(120, 190, 255, on ? 0.3f : 0.14f), ImDrawFlags_Closed, std::max(1.0f, s));
            if (chosen) leaning(x, y, 16, h, 11, rgba(255, 211, 77), rgba(255, 211, 77));
        } else if (chosen) {
            leaning(x, y, w, h, 9, rgba(10, 108, 240), rgba(10, 79, 214));
        } else {
            const ImU32 to = hover ? look.card_lit : look.card_end;
            leaning(x, y, w, h, 9, on ? look.border : look.tile, on ? to : look.tile);
        }
    }
    ImU32 row_ink(bool chosen, bool on) const { return !on ? chosen ? faded(look.on_ink, 0.6f) : look.off : chosen ? look.on_ink : look.ink; }

    // What shows through the holes of a sign on that line.
    ImU32 row_ground(bool chosen) const { return orange ? look.row : chosen ? look.chosen : look.border; }

    // A small menu and a question, as kit_menu and kit_question.
    void menu(const char* title, const char* const* items, int n, int chosen, int first_area, const bool* can, float cx, float cy) const {
        const float w = 300, h = 58 + 56 * float(n), x = cx - w / 2, y = cy - h / 2;
        panel(x, y, w, h);
        say(x + 20, y + 28, 24, look.title, title, w - 40, 0, Say::Bold);
        for (int i = 0; i < n; i++) {
            const float ry = y + 50 + 56 * float(i);
            const bool on = !can || can[i], hover = zone(x + 10, ry, w - 20, 50, first_area + i) && on;
            row(x + 10, ry, w - 20, 50, i == chosen, on, hover);
            say(x + 34, ry + 23, orange ? 36 : 26, row_ink(i == chosen, on), items[i], w - 60, 0, glass ? Say::Bold : Say::Plain);
        }
    }
    void question(const std::string& text, bool yes, KitAnswers areas, float cx = 640) const {
        const float w = 620, h = 200, x = cx - w / 2, y = 250;
        panel(x, y, w, h);
        lines(x + 30, y + 44, 24, 34, look.ink, text, w - 60, 3, 0.5f);
        const auto button = [&](float bx, const char* label, bool on, int area) {
            const bool hover = zone(bx, y + 128, 170, 50, area);
            row(bx, y + 128, 170, 50, on, area >= 0, hover);
            say(bx, y + 151, orange ? 36 : 26, row_ink(on, area >= 0), label, 170, 0.5f, orange ? Say::Plain : Say::Bold);
        };
        if (areas.ok >= 0) button(x + w / 2 - 85, L("OK"), areas.ready, areas.ready ? areas.ok : -1);
        else button(x + w / 2 - 190, L("Yes"), yes, areas.yes), button(x + w / 2 + 20, L("No"), !yes, areas.no);
    }
    void veil() const { dl->AddRectFilled(ImVec2(0, 0), size, look.veil); }
};

}  // namespace

void use_game_fonts(const GameFont* (*font)(GameFace face)) { g_game_font = font; }
