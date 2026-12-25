// The field's menu in the two looks of themes.h: the lists and the cursor are the game's (field_menu.h), beside them the
// four who walk with the hero. It covers the game's picture.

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
        if (*sign) b.mark(sign, x + 18 + side / 2, cy, side, b.orange || on ? ink : line.available ? rgba(10, 95, 226) : b.look.off, b.orange ? b.look.row : IM_COL32_WHITE);
        b.say(tx, cy, b.orange ? 36 : 28, ink, line.label, x + w - 12 - tx, 0, b.orange ? Say::Plain : Say::Bold);
        if (!line.lines.empty()) {  // it opens a list
            const ImVec2 at = b.at(x + w - 18, cy);
            const float r = 6 * b.s;
            b.dl->AddTriangleFilled(ImVec2(at.x - r * 0.6f, at.y - r), ImVec2(at.x + r * 0.8f, at.y), ImVec2(at.x - r * 0.6f, at.y + r), ink);
        }
    }
    return y + step * float(n);
}

}  // namespace

int themed_field_menu(Config& config, SDL_Renderer* renderer, const FieldMenuView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    const bool orange = b.orange;
    const int from = b.dl->VtxBuffer.Size;
    kit_zone(ImVec2(0, 0), b.size, field_menu_area({}));  // a click beside the lines goes back
    b.ground(L("Menu"), "player");

    // The lists: the main one, then those of the chosen lines, a click on any of them is played on the game's.
    const int n = int(v.lines.size()), chosen = v.cursor.empty() ? -1 : v.cursor[0];
    const float top = orange ? 104 : 112, step = std::min(68.0f, 408.0f / float(std::max(n, 1)));
    big_list(b, v.lines, {}, chosen, v.cursor.size() == 1, 44, top, 280, step);
    const std::vector<FieldMenuLine>* lines = &v.lines;
    std::vector<int> path;
    const FieldMenuLine* last = nullptr;
    std::function<void()> deeper;  // the third list
    float x_list = 354, y = top;
    for (size_t level = 0; level < v.cursor.size(); level++) {
        const int at = v.cursor[level], next = level + 1 < v.cursor.size() ? v.cursor[level + 1] : -1;
        if (at < 0 || at >= int(lines->size())) break;
        last = &(*lines)[size_t(at)];
        if (last->lines.empty()) break;
        path.push_back(at);
        const float high = std::min(58.0f, 408.0f / float(last->lines.size()));
        deeper = [=, &b, &v, of = last] { big_list(b, of->lines, path, next, level + 2 == v.cursor.size(), x_list, y, 250, high); };
        if (!level) deeper(), deeper = nullptr;
        // The next one, over the four players, beside its line.
        if (next >= 0) x_list += 274, y = std::min(y + high * float(next), top + 200);
        lines = &last->lines;
    }

    if (v.cursor.size() == 1 && last && last->lines.empty()) {  // nothing opens beside it: what it is, large
        const float px = 354, pw = 250, ph = 250;
        if (orange) b.box(px - 12, top - 14, pw + 24, ph + 28, rgba(24, 24, 24), 8), b.box(px - 8, top - 10, pw + 16, ph + 20, rgba(231, 231, 231), 6), b.box(px - 4, top - 6, pw + 8, ph + 12, b.look.row, 3);
        else b.box(px, top + 4, pw, ph, rgba(142, 165, 191), 10), b.shade(px, top, pw, ph, kBar[0], kBar[1]);
        b.mark(menu_icon(last->item), px + pw / 2, top + 106, 132, IM_COL32_WHITE, orange ? b.look.row : kBar[1]);
        b.say(px + 10, top + ph - 34, orange ? 36 : 30, IM_COL32_WHITE, last->label, pw - 20, 0.5f, orange ? Say::Plain : Say::Bold);
    }

    // The four, or the team of the wireless games while its line is chosen.
    const float x = 640, w = 604, high = 424, box_top = orange ? 92 : 104;
    char text[64];
    if (v.team.shown) {
        if (orange) b.box(x - 4, box_top - 4, w + 8, 188, rgba(16, 56, 64)), b.box(x, box_top, w, 180, kDsBlueLine), b.box(x + 4, box_top + 4, w - 8, 172, kDsBlue);
        else b.box(x, box_top + 4, w, 180, rgba(142, 165, 191), 10), b.box(x, box_top, w, 180, IM_COL32_WHITE, 10);
        if (SDL_Texture* const t = kit_picture(renderer, v.team.crest)) b.dl->AddImage(as_texture_ref(t), b.at(x + 24, box_top + 24), b.at(x + 156, box_top + 156));
        const ImU32 ink = orange ? IM_COL32_WHITE : b.look.title;
        b.say(x + 184, box_top + 40, 36, ink, v.team.name, w - 200, 0, orange ? Say::Plain : Say::Bold);
        b.say(x + 184, box_top + 80, 24, b.look.soft, v.team.title, w - 200);
        const bool expert = v.team.level >= 60;  // as the DS screen says it
        std::snprintf(text, sizeof text, "%s %d", L("Level"), v.team.level);
        b.say(x + 184, box_top + 132, 24, ink, expert ? L("Expert") : text, 190, 0, Say::Bold);
        std::snprintf(text, sizeof text, "%s %d", L("Wins"), v.team.wins);
        b.say(x + 390, box_top + 132, 24, ink, text, 200, 0, Say::Bold);
    } else {
        const float gap = 12, cw = (w - 3 * gap) / 4;
        for (int i = 0; i < 4; i++) {
            const TeamPlayer& p = v.walkers[i];
            const float cx = x + float(i) * (cw + gap), split = box_top + 236;
            if (orange) {
                b.box(cx - 4, box_top - 4, cw + 8, high + 8, rgba(16, 56, 64)), b.box(cx, box_top, cw, high, kDsBlueLine);
                b.box(cx + 4, box_top + 4, cw - 8, split - box_top - 4, rgba(41, 132, 156)), b.box(cx + 4, split + 4, cw - 8, box_top + high - split - 8, kDsBlue);
            } else {
                b.box(cx, box_top + 4, cw, high, rgba(142, 165, 191), 10), b.box(cx, box_top, cw, high, IM_COL32_WHITE, 10);
                card_ground(b, cx, box_top, cw, split - box_top, p.element, 10, ImDrawFlags_RoundCornersTop);
            }
            if (!p.uid) continue;
            const float in = orange ? 4 : 0;
            b.picture(renderer, p, cx + in, box_top + 40, cw - 2 * in, split - box_top - 40, 1, 1.36f);
            if (p.element >= 1 && p.element <= 4) {
                if (orange) b.box(cx + 10, box_top + 10, 34, 34, IM_COL32_WHITE), b.box(cx + 12, box_top + 12, 30, 30, kCard[p.element][1]);
                b.mark(std::array{"", "wind", "wood", "fire", "earth"}[size_t(p.element)], cx + 27, box_top + 27, orange ? 22 : 30, IM_COL32_WHITE, kCard[p.element][1]);
            }
            const ImU32 ink = orange ? IM_COL32_WHITE : b.look.title;
            b.say(cx + 12, split + 26, orange ? 36 : 28, ink, p.name, cw - 24, 0, orange ? Say::Plain : Say::Bold);
            if (orange) orange_position(b, cx + 12, split + 62, p.position, rgba(255, 206, 90), rgba(107, 49, 8));
            else b.say(cx + 12, split + 60, 21, b.look.soft, kit_position(p.position, false), 60, 0, Say::Bold);
            std::snprintf(text, sizeof text, "%s %d", L("Lv."), p.level);
            b.say(cx + 60, split + 62, 24, ink, text, cw - 72, 1, orange ? Say::Plain : Say::Bold);
            for (int k = 0; k < 2; k++) {
                const int now = k ? v.tp[i][0] : v.fp[i][0], most = std::max(1, k ? v.tp[i][1] : v.fp[i][1]);
                const float gy = split + 98 + 44 * float(k);
                const ImU32 colour = k ? b.look.tp : b.look.fp;
                b.say(cx + 12, gy, 24, colour, k ? L("TP") : L("FP"), 40, 0, Say::Bold);
                std::snprintf(text, sizeof text, "%d", now);
                b.say(cx + 52, gy, 24, ink, text, cw - 64, 1, orange ? Say::Plain : Say::Bold);
                b.box(cx + 12, gy + 15, cw - 24, 9, orange ? kDsNavy : rgba(214, 223, 233), orange ? 0 : 4);
                b.box(cx + 14, gy + 17, (cw - 28) * std::clamp(float(now) / float(most), 0.0f, 1.0f), 5, colour, orange ? 0 : 2);
            }
        }
    }

    if (deeper) deeper();

    // Below: the objective, the two points, the keys.
    const float line_y = orange ? 552 : 560;
    if (orange) {
        b.box(32, line_y - 8, 1216, 68, rgba(24, 24, 24)), b.box(36, line_y - 4, 1208, 60, kDsBlueLine), b.box(40, line_y, 1200, 52, kDsBlue);
    } else {
        b.box(44, line_y + 3, 1200, 60, rgba(142, 165, 191), 10), b.box(44, line_y, 1200, 60, IM_COL32_WHITE, 10);
    }
    const float cy = line_y + (orange ? 26 : 30);
    float at = 1220;
    const uint32_t points[2] = {v.motivation, v.friendship};
    for (int i = 1; i >= 0; i--) {
        std::snprintf(text, sizeof text, "%u", unsigned(points[i]));
        const float nw = b.wide(24, text, Say::Bold), lw = b.wide(24, v.points[i].c_str());
        b.say(at - nw, cy, 24, orange ? IM_COL32_WHITE : rgba(10, 73, 207), text, nw + 2, 0, Say::Bold);
        b.say(at - nw - 10 - lw, cy, 24, orange ? b.look.title : b.look.soft, v.points[i], lw + 2);
        at -= nw + lw + 38;
    }
    if (!v.objective.empty()) {
        const float used = b.say(62, cy, 24, orange ? b.look.title : rgba(10, 95, 208), L("Objective"), 160, 0, Say::Bold) + 16;
        b.say(62 + used, cy, 24, orange ? IM_COL32_WHITE : b.look.ink, v.objective, at - 62 - used - 10);
    }
    b.action("b", L("Back"), field_menu_area({}));
    if (last && last->available && (!v.team.shown || v.team.opens)) b.action("a", L("Open"), v.cursor.empty() ? -1 : field_menu_area(v.cursor));
    kit_fade(b.dl, from, v.light);
    return b.end(0);
}
