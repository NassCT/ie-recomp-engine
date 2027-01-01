// Someone to recruit in the looks of themes.h, as the pages of the new member, the players found and the relations show them.
// Included by ui.cpp only, after themed_techniques.h.

namespace {

// A technique someone knows, or has still to learn (none), on `h`.
void big_known(const Big& b, const TeamTechnique* t, float x, float y, float w, float h) {
    const float cy = y + h / 2, css = b.orange ? 24 : 20;
    big_band(b, x, y, w, h);
    if (!t) return void(b.say(x + 12, cy, css, b.look.off, L("To learn"), w - 24, 0, b.orange ? Say::Plain : Say::Bold));
    const float name = big_technique(b, *t, x + 4, y, h, false), end = big_cost(b, *t, x + w - 10, cy, b.look.tp, b.look.tp), badge = t->sign ? 20 : 0;
    const float used = b.say(name, cy, css, big_ink(b), t->name, end - 4 - badge - name, 0, b.orange ? Say::Plain : Say::Bold);
    if (badge > 0) b.say(name + used + 4, cy - (b.orange ? 0 : 5), 16, b.orange ? rgba(255, 224, 140) : b.look.accent, technique_badge(t->sign), badge, 0, b.orange ? Say::Small : Say::Bold);
}

// The top of the card of someone to recruit: who they are, with their whole name. `h` of it.
void big_newcomer(const Big& b, SDL_Renderer* renderer, const TeamView& s, float x, float y, float w, float h) {
    const float left = big_who(b, renderer, s.chosen, x, y, w, h) + 112;
    if (s.full_name != s.chosen.name) b.say(left, y + h * 0.36f + 32, b.orange ? 24 : 20, IM_COL32_WHITE, s.full_name, x + w - 18 - left, 1);
}

// The same in a narrow column, with the seven stats under their signs, compared or not, then the techniques and the words:
// from `y` to `bottom`, returns where it ends.
float big_column(const Big& b, SDL_Renderer* renderer, const TeamView& s, float x, float y, float w, float bottom) {
    const float in = x + 16, room = w - 32, cell = (room + 4) / 7, tall = s.compared ? 78 : 54, css = b.orange ? 24 : 21;
    char text[160];
    big_newcomer(b, renderer, s, x, y, w, 92);
    std::snprintf(text, sizeof text, "%s %d   %s %d", L("FP"), s.fp_max, L("TP"), s.tp_max);
    b.say(in, y + 111, css, big_ink(b), text, room, 0.5f, Say::Bold);
    float at = y + 130;
    std::string says;
    if (s.compared) std::snprintf(text, sizeof text, L("compared with %s"), s.carried_name.c_str()), says = text;
    for (int i = 0; i < 7; i++) {
        const float cx = in + cell * float(i), cw = cell - 4;
        big_band(b, cx, at, cw, tall);
        b.mark(kTeamStatIcons[i], cx + cw / 2, at + 16, 20, big_heading(b), b.orange ? kEmberDeep : b.look.tile);
        std::snprintf(text, sizeof text, "%d", s.stats[i]);
        b.say(cx, at + 39, css, big_strong(b), text, cw, 0.5f, Say::Bold);
        if (b.over(cx, at, cw, tall)) says = kit_stat(i);
        if (!s.compared) continue;
        const int more = s.stats[i] - s.other[i];
        std::snprintf(text, sizeof text, more ? "%+d" : "=", more);
        b.say(cx, at + 63, css, !more ? big_quiet(b) : more > 0 ? b.look.more : b.look.less, text, cw, 0.5f, Say::Bold);
    }
    at += tall + 8;
    if (s.compared) b.say(in, at + 10, b.orange ? 24 : 20, big_quiet(b), says, room), at += 28;
    const int known = std::min(int(s.techniques.size()), 6), lines = known + (s.unknown > 0);
    const float step = std::clamp((bottom - at - 60) / float(std::max(lines, 1)), 28.0f, 40.0f);
    for (int i = 0; i < known; i++) big_known(b, &s.techniques[size_t(i)], in, at, room, step - 4), at += step;
    if (s.unknown > 0) {
        std::snprintf(text, sizeof text, "%s: %d", L("To learn"), s.unknown);
        big_band(b, in, at, room, step - 4);
        b.say(in + 12, at + (step - 4) / 2, b.orange ? 24 : 20, b.look.off, text, room - 24, 0, b.orange ? Say::Plain : Say::Bold);
        at += step;
    }
    const std::string words = on_one_line(s.profile);
    if (words.empty()) return at;
    float size = b.orange ? 24 : 20, line = 25;
    int need = b.lines(in, at, size, line, 0, words, room, 9);  // counted, not drawn
    if (at + 8 + line * float(need) > bottom) {  // tighter, and smaller where the letters can be
        line = 20, size = b.orange ? 24 : 17;
        need = std::min(b.lines(in, at, size, line, 0, words, room, 9), std::max(int((bottom - at - 4) / line), 0));
    }
    if (need > 0) b.lines(in, at + 4 + line / 2, size, line, big_quiet(b), words, room, need), at += 12 + line * float(need);
    return at;
}

}  // namespace
