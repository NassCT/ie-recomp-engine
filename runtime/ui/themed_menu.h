// The field's menu in the looks of themes.h: the lists and the cursor are the game's (field_menu.h), beside them the chosen
// line, large, and a note of who walks with the hero. It covers the game's picture.

namespace {

// The lines of one list; `path` leads to it, `chosen` is its line, `last` says the cursor is in it. Its bottom.
float big_list(const Big& b, const std::vector<FieldMenuLine>& all, std::vector<int> path, int chosen, bool last, float x, float y, float w, float step) {
    const float h = step - 8;
    const int n = int(all.size());
    const float high = step * float(n) + 10;
    kit_zone(b.at(x - 12, y - 14), b.at(x + w + 12, y + high), -1);  // between two lines: nothing, not back
    if (b.orange) {
        b.box(x - 12, y - 14, w + 24, high + 12, rgba(24, 24, 24), 8), b.box(x - 8, y - 10, w + 16, high + 4, rgba(231, 231, 231), 6), b.box(x - 4, y - 6, w + 8, high - 4, rgba(24, 24, 24), 3);
    }
    path.push_back(0);
    for (int i = 0; i < n; i++) {
        const FieldMenuLine& line = all[size_t(i)];
        const float ry = y + step * float(i), cy = ry + h / 2 - (b.orange ? 2 : 0);
        path.back() = i;
        const bool hover = b.zone(x, ry, w, h, field_menu_area(path)), here = i == chosen, on = here && last;
        b.row(x, ry, w, h, on, line.available, (hover || here) && line.available);
        const char* const sign = menu_icon(line.item);
        const ImU32 ink = b.row_ink(on, line.available);
        const float side = h * 0.56f, tx = x + 16 + (*sign ? side + 12 : 0);
        if (*sign) b.mark(sign, x + 18 + side / 2, cy, side, b.orange || on ? ink : line.available ? b.look.accent : b.look.off, b.row_ground(on));
        b.say(tx, cy, b.orange ? 36 : 28, ink, line.label, x + w - 12 - tx, 0, b.orange ? Say::Plain : Say::Bold);
        if (!line.lines.empty()) {  // it opens a list
            const ImVec2 at = b.at(x + w - 18, cy);
            const float r = 6 * b.s;
            b.dl->AddTriangleFilled(ImVec2(at.x - r * 0.6f, at.y - r), ImVec2(at.x + r * 0.8f, at.y), ImVec2(at.x - r * 0.6f, at.y + r), ink);
        }
    }
    return y + step * float(n);
}

// The chosen line, large: its sign and its name.
void big_menu_sign(const Big& b, const FieldMenuLine& line, float x, float y, float w, float h) {
    if (b.orange) b.box(x - 12, y - 14, w + 24, h + 28, rgba(24, 24, 24), 8), b.box(x - 8, y - 10, w + 16, h + 20, rgba(231, 231, 231), 6), b.box(x - 4, y - 6, w + 8, h + 12, b.look.row, 3);
    else if (b.glass) b.card(x, y, w, h, 10);
    else b.box(x, y + 4, w, h, b.look.edge, 10), b.shade(x, y, w, h, kBar[0], kBar[1]);
    const float side = std::min(w, h) * 0.52f;
    b.mark(menu_icon(line.item), x + w / 2, y + h * 0.43f, side, line.available ? IM_COL32_WHITE : faded(IM_COL32_WHITE, 0.5f), b.orange ? b.look.row : b.glass ? rgba(10, 24, 62) : kBar[1]);
    b.say(x + 10, y + h - 40, b.orange ? 36 : 32, line.available ? IM_COL32_WHITE : faded(IM_COL32_WHITE, 0.5f), line.label, w - 20, 0.5f, b.orange ? Say::Plain : Say::Bold);
}

// The team of the wireless games, while its line is chosen.
void big_menu_team(const Big& b, SDL_Renderer* renderer, const FieldMenuView& v, float x, float y, float w, float h) {
    const bool orange = b.orange;
    if (orange) b.box(x - 4, y - 4, w + 8, h + 8, kEmberList), b.box(x, y, w, h, kEmberLine), b.box(x + 4, y + 4, w - 8, h - 8, kEmber);
    else b.card(x, y, w, h, 10);
    const float side = 150, cx = x + w / 2;
    if (SDL_Texture* const t = kit_picture(renderer, v.team.crest)) b.dl->AddImage(as_texture_ref(t), b.at(cx - side / 2, y + 28), b.at(cx + side / 2, y + 28 + side));
    else b.mark("player", cx, y + 28 + side / 2, 96, faded(orange ? kEmberSoft : b.look.accent, 0.5f), orange ? kEmber : b.look.border);
    const ImU32 ink = orange ? IM_COL32_WHITE : b.look.title;
    b.say(x + 20, y + 216, 36, ink, v.team.name, w - 40, 0.5f, orange ? Say::Plain : Say::Bold);
    b.say(x + 20, y + 256, 24, b.look.soft, v.team.title, w - 40, 0.5f);
    char text[64];
    std::snprintf(text, sizeof text, "%s %d", L("Level"), v.team.level);
    b.say(x + 20, y + 314, 26, ink, v.team.level >= 60 ? L("Expert") : text, w - 40, 0.5f, Say::Bold);  // as the DS screen says it
    std::snprintf(text, sizeof text, "%s %d", L("Wins"), v.team.wins);
    b.say(x + 20, y + 354, 26, ink, text, w - 40, 0.5f, Say::Bold);
}

// The four who walk with the hero, as a note: no card, no frame, nothing that looks like a button.
void big_menu_walkers(const Big& b, SDL_Renderer* renderer, const FieldMenuView& v, float x, float y, float w) {
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.ink, quiet = b.orange ? kEmberSoft : b.look.soft;
    b.zone(x, y, w, 46 + 62 * 4, -1);  // a click on them does nothing: not back
    b.say(x, y + 12, 22, quiet, L("Walks with you"), w);
    b.box(x, y + 32, w, 2, b.orange ? kEmberLine : b.look.line);
    char text[48];
    for (int i = 0; i < 4; i++) {
        const TeamPlayer& p = v.walkers[i];
        if (!p.uid) continue;
        const float ry = y + 46 + 62 * float(i), cy = ry + 28;
        b.picture(renderer, p, x, ry, 56, 56);
        b.say(x + 72, cy, 24, ink, p.name, 116, 0, Say::Bold);
        for (int k = 0; k < 2; k++) {
            const float end = x + w - 112 * float(1 - k);
            b.say(end - 74, cy, 20, quiet, k ? L("TP") : L("FP"), 36);
            std::snprintf(text, sizeof text, "%d", k ? v.tp[i][0] : v.fp[i][0]);
            b.say(end - 46, cy, 22, ink, text, 46, 1);
        }
    }
}

}  // namespace

int themed_field_menu(Config& config, SDL_Renderer* renderer, const FieldMenuView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    const bool orange = b.orange;
    kit_zone(ImVec2(0, 0), b.size, field_menu_area({}));  // a click beside the lines goes back
    b.ground(L("Menu"), "player");

    // The lists: the main one, then those of the chosen lines, a click on any of them is played on the game's.
    const int n = int(v.lines.size()), chosen = v.cursor.empty() ? -1 : v.cursor[0];
    const float top = orange ? 104 : 112, step = std::min(68.0f, 408.0f / float(std::max(n, 1)));
    constexpr float main_w = 368, second = 444, second_w = 376, third = 856, third_w = 388, tall = 400;
    big_list(b, v.lines, {}, chosen, v.cursor.size() == 1, 44, top, main_w, step);
    const std::vector<FieldMenuLine>* lines = &v.lines;
    std::vector<int> path;
    const FieldMenuLine *last = nullptr, *first = chosen >= 0 && chosen < n ? &v.lines[size_t(chosen)] : nullptr;
    bool over = false;  // a third list
    float y = top;
    for (size_t level = 0; level < v.cursor.size(); level++) {
        const int at = v.cursor[level], next = level + 1 < v.cursor.size() ? v.cursor[level + 1] : -1;
        if (at < 0 || at >= int(lines->size())) break;
        last = &(*lines)[size_t(at)];
        if (last->lines.empty()) break;
        path.push_back(at);
        const float high = std::min(68.0f, 408.0f / float(last->lines.size()));
        big_list(b, last->lines, path, next, level + 2 == v.cursor.size(), level ? third : second, y, level ? third_w : second_w, high);
        over = over || level;
        if (next >= 0) y = std::min(y + high * float(next), top + 200);  // the next one beside its line
        lines = &last->lines;
    }

    // Beside them: the team of the wireless games while its line is chosen, else the chosen line, large, where no list opens, and the four.
    if (v.team.shown) {
        big_menu_team(b, renderer, v, third, top, third_w, tall);
        b.zone(third, top, third_w, tall, v.team.opens ? field_menu_area(v.cursor) : -1);
    } else if (!over) {
        if (first && first->lines.empty()) {
            big_menu_sign(b, *first, second, top, second_w, tall);
            b.zone(second, top, second_w, tall, first->available ? field_menu_area(v.cursor) : -1);  // taken for a button: it is one
        }
        big_menu_walkers(b, renderer, v, third + 8, top, third_w - 8);
    }

    // Below: the objective, the two points, the keys.
    const float line_y = orange ? 552 : 560;
    if (orange) {
        b.box(32, line_y - 8, 1216, 68, rgba(24, 24, 24)), b.box(36, line_y - 4, 1208, 60, kEmberLine), b.box(40, line_y, 1200, 52, kEmber);
    } else {
        b.card(44, line_y, 1200, 60, 9);
    }
    const float cy = line_y + (orange ? 26 : 30);
    char text[64];
    float at = 1220;
    const uint32_t points[2] = {v.motivation, v.friendship};
    for (int i = 1; i >= 0; i--) {
        std::snprintf(text, sizeof text, "%u", unsigned(points[i]));
        const float nw = b.wide(24, text, Say::Bold), lw = b.wide(24, v.points[i].c_str());
        b.say(at - nw, cy, 24, orange ? IM_COL32_WHITE : b.look.accent, text, nw + 2, 0, Say::Bold);
        b.say(at - nw - 10 - lw, cy, 24, orange ? b.look.title : b.look.soft, v.points[i], lw + 2);
        at -= nw + lw + 38;
    }
    if (!v.objective.empty()) {
        const float used = b.say(62, cy, 24, orange ? b.look.title : b.look.accent, L("Objective"), 160, 0, Say::Bold) + 16;
        b.say(62 + used, cy, 24, orange ? IM_COL32_WHITE : b.look.ink, v.objective, at - 62 - used - 10);
    }
    b.action("b", L("Back"), field_menu_area({}));
    if (last && last->available && (!v.team.shown || v.team.opens)) b.action("a", L("Open"), v.cursor.empty() ? -1 : field_menu_area(v.cursor));
    return b.end(1 - v.light);  // to black with the game, which never shows through: its own menu is under this one
}
