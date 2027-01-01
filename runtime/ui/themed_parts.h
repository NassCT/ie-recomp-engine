// What the pages in the looks of themes.h share, beside those of themed_items.h: the team on a line, who the page is about,
// the box of a part of the page, the bar of a list. Included by ui.cpp only, after themed_items.h.

namespace {

constexpr const char* kBigElements[5] = {"", "wind", "wood", "fire", "earth"};

// The ground of a part of the page.
void big_card(const Big& b, float x, float y, float w, float h) {
    if (b.orange) b.box(x - 4, y - 4, w + 8, h + 8, kEmberList), b.box(x, y, w, h, kEmberLine), b.box(x + 4, y + 4, w - 8, h - 8, kEmber);
    else b.card(x, y, w, h, 10);
}

// A face alone.
void big_face(const Big& b, SDL_Renderer* renderer, const TeamPlayer& p, float x, float y, float side, float light = 1) {
    if (b.orange) b.box(x, y, side, side, kEmberLine), b.box(x + 2, y + 2, side - 4, side - 4, kEmberFace);
    else card_ground(b, x, y, side, side, p.element, 6);
    b.picture(renderer, p, x + 2, y + 2, side - 4, side - 4);
    if (light < 1) b.box(x, y, side, side, b.orange ? rgba(16, 24, 32, 1 - light) : faded(b.look.card_end, 1 - light), 6);
}

// The team on a line, from `y`, the chosen one framed, between the keys that turn to the one before and after: a click on
// `area` + place.
constexpr float kBigTeamHigh = 60;
void big_team(const Big& b, SDL_Renderer* renderer, const TeamPlayer* players, int count, int chosen, bool alone, bool free, int area, float y) {
    constexpr float x = 44, w = 1192, keys = 48, each = (w - 2 * keys) / 16, side = kBigTeamHigh;
    if (!alone) {
        const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title;
        b.key("l", x, y + side / 2, ink), b.key("r", x + keys + each * float(count) + 8, y + side / 2, ink);
    }
    for (int i = 0; i < count; i++) {
        const float at = x + keys + each * float(i) + (each - side) / 2;
        const bool on = i == chosen, hover = free && !on && b.zone(at - 4, y, each, side, area + i);
        big_face(b, renderer, players[i], at, y, side, on || hover ? 1.0f : 0.6f);
        if (on) b.frame(at - 4, y - 4, side + 8, side + 8, 4, b.look.chosen_edge, 9);
    }
}

// Who the page is about: the face, the name, the element, the position and the level. Where the words start.
float big_who(const Big& b, SDL_Renderer* renderer, const TeamPlayer& p, float x, float y, float w, float h, float name_part = 0.36f) {
    const float left = x + h + 16, name_y = y + h * name_part, second = name_y + 32;
    if (b.orange) {
        b.box(x + 4, y + 4, h, h - 4, kEmberLine), b.box(x + 4, y + 4, h - 4, h - 8, kEmberFace);
        b.picture(renderer, p, x + 4, y + 4, h - 4, h - 8);
    } else {
        card_ground(b, x, y, w, h, p.element, 10, ImDrawFlags_RoundCornersTop);
        b.picture(renderer, p, x + 10, y, h, h);
    }
    char text[32];
    std::snprintf(text, sizeof text, "%s %d", L("Lv."), p.level);
    const float level = b.wide(b.orange ? 24 : 28, text, Say::Bold);
    b.say(x + w - 18 - level, name_y, b.orange ? 24 : 28, IM_COL32_WHITE, text, level + 2, 0, Say::Bold);
    b.say(left, name_y, b.orange ? 36 : 32, IM_COL32_WHITE, p.name, x + w - 34 - level - left, 0, b.orange ? Say::Plain : Say::Bold);
    float at = left;
    if (p.element >= 1 && p.element <= 4) {
        if (b.orange) b.box(at, second - 13, 26, 26, kCard[p.element][1]), b.frame(at, second - 13, 26, 26, 2, IM_COL32_WHITE);
        b.mark(kBigElements[p.element], at + 13, second, b.orange ? 18 : 24, IM_COL32_WHITE, kCard[p.element][1]);
        at += 36;
    }
    if (b.orange) orange_position(b, at, second, p.position, rgba(255, 206, 90), rgba(107, 49, 8));
    else b.say(at, second, 20, IM_COL32_WHITE, kit_position(p.position, false), 60, 0, Say::Bold);
    return left;
}

// Where the lines shown are in a longer list. Held above or below the part shown, it goes there: a finger has no wheel.
void big_scroll(const Big& b, float x, float top, float high, int first, int shown, int all, bool free) {
    if (all <= shown) return;
    const float part = high * float(shown) / float(all), from = (high - part) * float(first) / float(all - shown);
    b.box(x, top, 8, high, b.orange ? rgba(24, 24, 24) : b.look.line, b.orange ? 0 : 4);
    b.box(x, top + from, 8, part, b.orange ? rgba(231, 231, 231) : b.look.accent, b.orange ? 0 : 4);
    static uint64_t next = 0;
    const uint64_t now = SDL_GetTicks();
    if (!free || !g_kit.mouse.held || g_kit.clicked >= 0 || !b.over(x - 6, top, 20, high) || now < next) return;
    const float y = (g_kit.mouse.y - b.oy) / b.s - top;
    if (y < from) g_kit.clicked = kPagePrevious;
    else if (y > from + part) g_kit.clicked = kPageNext;
    next = now + 60;
}

// The mouse chooses a line when it moves, not when the list does. Once a frame.
bool big_mouse_moved() {
    static float x = 0, y = 0;
    const PageMouse& m = g_kit.mouse;
    const bool moved = m.inside && (m.x != x || m.y != y);
    if (m.inside) x = m.x, y = m.y;
    return moved;
}

// A click that nothing took, while something is asked: back.
void big_elsewhere(int before, int back) {
    if ((g_kit.mouse.clicked || g_kit.mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = back;
}

// A part of a line, chosen or not: a place that something can take.
void big_place(const Big& b, float x, float y, float w, float h, bool chosen, bool active, bool hover) {
    if (b.orange) {
        b.row(x, y, w, h, chosen && active, true, hover || chosen);
        return;
    }
    if (chosen && active) {
        b.row(x, y, w, h, true, true, false);
        return;
    }
    b.box(x, y, w, h, hover ? b.look.card_lit : b.look.tile, 6);
    if (chosen) b.frame(x, y, w, h, 3, b.look.accent, 6);
}

ImU32 big_heading(const Big& b) { return b.orange ? b.look.title : b.look.accent; }
ImU32 big_strong(const Big& b) { return b.orange ? IM_COL32_WHITE : b.look.title; }
ImU32 big_ink(const Big& b) { return b.orange ? IM_COL32_WHITE : b.look.ink; }
ImU32 big_quiet(const Big& b) { return b.orange ? kEmberSoft : b.look.soft; }

// On the right of the title's bar.
void big_aside(const Big& b, const char* text, float room = 420) { b.say(1236 - room, b.orange ? 29 : 38, 24, IM_COL32_WHITE, text, room, 1, b.orange ? Say::Plain : Say::Bold); }

// The ground of words inside a card.
void big_band(const Big& b, float x, float y, float w, float h) { b.box(x, y, w, h, b.orange ? kEmberDeep : b.look.tile, b.orange ? 0 : 6); }

// How much of something there is, then how much more of it.
void big_part(const Big& b, float x, float y, float w, float h, float part, float more = 0) {
    const float round = b.orange ? 0 : h / 2, used = std::max(w * std::clamp(part, 0.0f, 1.0f), h);
    b.box(x, y, w, h, b.orange ? kEmberDeep : b.look.track, round);
    if (part > 0) b.box(x, y, used, h, b.orange ? rgba(247, 165, 16) : b.look.accent, round);
    if (more > 0) b.box(x + used, y, std::min(std::max(w * more, 4.0f), std::max(w - used, 4.0f)), h, b.look.more, round);
}

std::string on_one_line(std::string text) {  // the cartridge breaks its lines for a DS screen
    std::replace(text.begin(), text.end(), '\n', ' ');
    return text;
}

}  // namespace
