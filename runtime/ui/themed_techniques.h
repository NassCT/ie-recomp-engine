// The "Techniques" page in the looks of themes.h, over the same view and with the same areas as techniques_page.h: the team on
// a line, the chosen player with their six techniques, and beside them the manuals of the bag, or who can be a partner.

namespace {

// The kind of a technique on its colour, then its element; where its name starts.
float big_technique(const Big& b, const TeamTechnique& t, float x, float y, float h, bool lit, bool off = false) {
    const size_t kind = size_t(std::clamp(t.kind, 0, 5)), element = size_t(std::clamp(t.element, 0, 4));
    const float cy = y + h / 2, side = std::min(h - 10, 34.0f), light = off ? 0.55f : 1.0f;
    const ImU32 ground = faded(team_shade(kKitKind[kind], IM_COL32_BLACK, 0.25f), light);
    b.box(x, cy - side / 2, side, side, ground, 5);
    b.mark(kTeamKindIcons[kind], x + side / 2, cy, side * 0.72f, faded(IM_COL32_WHITE, light), ground);
    float at = x + side + 8;
    if (element) {
        const ImU32 colour = kCard[element][1];
        if (b.orange) b.box(at, cy - 13, 26, 26, faded(colour, light)), b.frame(at, cy - 13, 26, 26, 2, faded(IM_COL32_WHITE, light));
        b.mark(kBigElements[element], at + 13, cy, b.orange ? 18 : 24, b.orange || lit ? faded(IM_COL32_WHITE, light) : faded(kCard[element][0], light), b.orange ? colour : b.look.border);
    }
    return at + 34;
}

// What it costs, against the right side; where that starts.
float big_cost(const Big& b, const TeamTechnique& t, float right, float cy, ImU32 ink, ImU32 soft) {
    if (t.kind == 5 || t.cost <= 0) return right;
    char text[16];
    std::snprintf(text, sizeof text, "%d", t.cost);
    const float css = b.orange ? 24 : 22, number = b.wide(css, text, Say::Bold), unit = b.wide(b.orange ? 16 : 18, L("TP"), b.orange ? Say::Small : Say::Bold);
    b.say(right - number, cy, css, ink, text, number + 2, 0, Say::Bold);
    b.say(right - std::max(number, 32.0f) - 6 - unit, cy, b.orange ? 16 : 18, soft, L("TP"), unit + 2, 0, b.orange ? Say::Small : Say::Bold);
    return right - std::max(number, 32.0f) - 6 - unit - 12;
}

void themed_tech_slot(const Big& b, SDL_Renderer* renderer, const TechView& v, int i, float x, float y, float w, float h, bool free) {
    const TechSlot& s = v.slots[i];
    const bool on = i == v.slot, active = v.mode == TechMode::Slots || v.mode == TechMode::Forget, lit = on && active, hover = free && b.zone(x, y, w, h, kTechSlot + i);
    big_place(b, x, y, w, h, on, active, hover);
    if (on && v.fresh > 0) b.box(x, y, w, h, faded(b.look.more, 0.5f * v.fresh), 6);
    const float cy = y + h / 2 - (b.orange ? 2 : 0);
    const ImU32 ink = b.orange || lit ? IM_COL32_WHITE : b.look.title, quiet = b.orange ? rgba(255, 224, 190) : lit ? IM_COL32_WHITE : b.look.soft;
    if (!s.known) {
        b.say(x + 92, cy, b.orange ? 24 : 20, b.orange || lit ? quiet : b.look.off, i < kTechOwn ? L("Not learned yet") : L("Free: a manual can teach one"), w - 104);
        return;
    }
    const float name = big_technique(b, s.what, x + 12, cy - h / 2, h, lit);
    float right = big_cost(b, s.what, x + w - 14, cy, ink, quiet);
    if (s.what.level > 0) {
        char text[24];
        std::snprintf(text, sizeof text, "%s %d", L("Lv."), s.what.level);
        const float lw = b.wide(b.orange ? 24 : 19, text, Say::Bold);
        b.say(right - lw, cy, b.orange ? 24 : 19, b.orange ? rgba(255, 224, 140) : lit ? IM_COL32_WHITE : b.look.accent, text, lw + 2, 0, Say::Bold), right -= lw + 12;
    }
    const float side = h - 10;
    for (int k = s.needs - 1; k >= 0; k--) {  // who does it with them; a "+" for a place to give
        const float at = right - side, top = cy - side / 2;
        const int who = s.mate[k];
        if (who >= 0) {
            big_face(b, renderer, v.players[who], at, top, side, s.fits[k] ? 1.0f : 0.5f);
        } else {
            b.box(at, top, side, side, b.orange ? kEmberDeep : lit ? rgba(255, 255, 255, 0.2f) : b.look.track, 5);
            b.box(at + side * 0.25f, cy - 2, side * 0.5f, 4, lit || b.orange ? IM_COL32_WHITE : b.look.accent), b.box(at + side / 2 - 2, cy - side * 0.25f, 4, side * 0.5f, lit || b.orange ? IM_COL32_WHITE : b.look.accent);
        }
        if (who >= 0 && !s.fits[k]) b.frame(at, top, side, side, 2, b.look.less, 5);
        right = at - 6;
    }
    const float badge = s.what.sign ? 20 : 0, used = b.say(name, cy, b.orange ? 24 : 22, ink, s.what.name, right - 6 - name - badge, 0, b.orange ? Say::Plain : Say::Bold);
    if (badge > 0) b.say(name + used + 5, cy - (b.orange ? 0 : 5), b.orange ? 16 : 16, b.orange ? rgba(255, 224, 140) : lit ? IM_COL32_WHITE : b.look.accent, technique_badge(s.what.sign), badge, 0, b.orange ? Say::Small : Say::Bold);
}

void themed_tech_manual(const Big& b, const TechManual& m, float x, float y, float w, float h, bool chosen, int line, bool free, bool moved) {
    const bool can = m.can == TechCan::Yes, hover = free && b.zone(x, y, w, h, kTechLearn + line);
    if (hover && !chosen && moved && g_kit.clicked < 0) g_kit.clicked = kTechOver + line;
    b.row(x, y, w, h, chosen, can, hover && can);
    const float cy = y + h / 2 - (b.orange ? 2 : 0), css = b.orange ? 24 : 22, name = big_technique(b, m.what, x + 18, cy - h / 2, h, chosen, !can);
    const ImU32 ink = chosen ? faded(IM_COL32_WHITE, can ? 1 : 0.75f) : b.orange ? faded(IM_COL32_WHITE, can ? 1 : 0.65f) : can ? b.look.ink : b.look.off, soft = chosen || b.orange || !can ? ink : b.look.soft;
    float right = x + w - 18;
    if (can) {
        right = big_cost(b, m.what, right, cy, ink, soft);
    } else {
        const char* const why = m.can == TechCan::Known ? L("Already known") : L("Cannot learn it");
        const float room = std::min(b.wide(b.orange ? 24 : 18, why), w * 0.34f);
        b.say(right - room, cy, b.orange ? 24 : 18, soft, why, room + 1), right -= room + 12;
    }
    char text[16] = "";
    if (m.count > 1) std::snprintf(text, sizeof text, "x%d", m.count);
    const float badge = m.what.sign ? 20 : 0, times = *text ? b.wide(css, text, Say::Bold) + 10 : 0;
    const float used = b.say(name, cy, css, ink, m.what.name, right - name - badge - times - 4, 0, b.orange ? Say::Plain : Say::Bold);
    if (badge > 0) b.say(name + used + 5, cy - (b.orange ? 0 : 5), 16, soft, technique_badge(m.what.sign), badge, 0, b.orange ? Say::Small : Say::Bold);
    if (*text) b.say(name + used + badge + 8, cy, css, soft, text, times, 0, Say::Bold);
}

// Someone, on a line: the face and the name; nobody without one.
void themed_tech_mate(const Big& b, SDL_Renderer* renderer, const TeamPlayer* who, float x, float y, float w, float h, bool chosen, bool can, bool here, int area) {
    const bool hover = can && b.zone(x, y, w, h, area);
    b.row(x, y, w, h, chosen, can, hover);
    const float cy = y + h / 2 - (b.orange ? 2 : 0), side = h - (b.orange ? 4 : 0);
    float at = x + 22;
    if (who) big_face(b, renderer, *who, x + 14, y, side, can ? 1.0f : 0.5f), at = x + 14 + side + 10;
    float right = x + w - 18;
    if (here) b.dl->AddCircleFilled(b.at(right - 5, cy), 6 * b.s, chosen || b.orange ? IM_COL32_WHITE : b.look.accent), right -= 18;
    b.say(at, cy, b.orange ? 24 : 21, b.row_ink(chosen, can), who ? who->name.c_str() : L("Nobody"), right - at, 0, b.orange ? Say::Plain : Say::Bold);
}

}  // namespace

int themed_techniques_page(Config& config, SDL_Renderer* renderer, const TechView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(L("Techniques"), "technique");
    const bool moved = big_mouse_moved(), orange = b.orange;
    if (!v.ready) return b.end(v.dark);
    if (!v.count && !v.alone) {
        b.action("b", L("Leave"), kTechBack);
        return b.end(v.dark);
    }
    const bool asks = v.mode == TechMode::Options || v.mode == TechMode::Sure, forget = v.mode == TechMode::Forget;
    const bool mates = v.mode == TechMode::Places || v.mode == TechMode::Mates;
    big_team(b, renderer, v.alone ? v.players + v.player : v.players, v.alone ? 1 : v.count, v.alone ? 0 : v.player, v.alone, !asks && !forget, kTechPlayer, 90);

    // Who, what they have to do them with, and the six.
    constexpr float x = 44, y = 170, w = 580, h = 390, head = 92;
    const TeamPlayer& who = v.players[v.player];
    char text[160];
    big_card(b, x, y, w, h);
    const float left = big_who(b, renderer, who, x, y, w, head) + 110, gauge = y + head * 0.36f + 32, end = x + w - 18;
    std::snprintf(text, sizeof text, "%d/%d", v.tp, v.tp_max);
    const float says = b.wide(24, text, Say::Bold), unit = b.say(left, gauge, orange ? 24 : 22, IM_COL32_WHITE, L("TP"), 40, 0, Say::Bold) + 8;
    b.say(end - says, gauge, 24, IM_COL32_WHITE, text, says + 2, 0, Say::Bold);
    const float bar = end - says - 14 - left - unit;
    b.box(left + unit, gauge - 5, bar, 10, orange ? kEmberDeep : rgba(0, 0, 0, 0.35f), 4);
    b.box(left + unit + 2, gauge - 3, (bar - 4) * std::clamp(float(v.tp) / float(std::max(1, v.tp_max)), 0.0f, 1.0f), 6, orange ? b.look.tp : IM_COL32_WHITE, 3);
    for (int i = 0; i < kTechSlots; i++) themed_tech_slot(b, renderer, v, i, x + 12, y + head + 8 + 48 * float(i), w - 24, 43, !asks && (!forget || i >= kTechOwn));
    big_words(b, x, 578, w, orange ? 48 : 56, v.about, 2);

    constexpr float lx = 652, lw = 584, title = 184;
    if (mates) {
        // The places, then who could take the chosen one: nobody, and the team two by two.
        const TechSlot& s = v.slots[v.slot];
        std::snprintf(text, sizeof text, L("Partners: %s"), s.what.name.c_str());
        b.say(lx, title, orange ? 24 : 25, b.look.title, text, lw, 0, Say::Bold);
        const float half = (lw - 10) / 2, top = 210 + (s.needs > 1 ? 66.0f : 0.0f), step = (622 - top) / float(kTechPlayers / 2 + 1);
        for (int k = 0; k < s.needs && s.needs > 1; k++) {
            const float at = lx + float(k) * (half + 10);
            const bool on = k == v.place, active = v.mode == TechMode::Places, hover = b.zone(at, 208, half, 50, kTechPlace + k);
            const int player = s.mate[k];
            big_place(b, at, 208, half, 50, on, active, hover);
            if (player >= 0) big_face(b, renderer, v.players[player], at + 14, 210, 44, s.fits[k] ? 1.0f : 0.5f);
            b.say(at + 68, 231, orange ? 24 : 22, orange || (on && active) ? IM_COL32_WHITE : player < 0 ? b.look.soft : s.fits[k] ? b.look.title : b.look.less, player >= 0 ? v.players[player].name.c_str() : L("Nobody"), half - 80, 0, orange ? Say::Plain : Say::Bold);
        }
        for (int i = 0; i <= v.count; i++) {
            const float at = i && i % 2 == 0 ? lx + half + 10 : lx, ty = top + step * float(i ? (i + 1) / 2 : 0);
            const bool here = i ? s.mate[v.place] == i - 1 : s.mate[v.place] < 0;
            themed_tech_mate(b, renderer, i ? &v.players[i - 1] : nullptr, at, ty, i ? half : lw, step - 6, v.mode == TechMode::Mates && i == v.mate, v.can_mate[i], here, kTechMate + i);
        }
    } else {
        constexpr float step = 52, first = 210;
        b.say(lx, title, orange ? 24 : 25, b.look.title, L("Manuals"), lw, 0, Say::Bold);
        big_box(b, lx, first, lw, step * float(kTechLines) - 6);
        for (int i = 0; i < kTechLines; i++) {
            if (!v.shown[i].there) continue;
            const bool on = v.mode != TechMode::Slots && v.mode != TechMode::Options && v.scroll + i == v.line;
            themed_tech_manual(b, v.shown[i], lx, first + step * float(i), lw - 16, step - 6, on, v.scroll + i, !asks && !forget, moved);
        }
        if (!v.lines) b.say(lx, first + 40, 24, orange ? IM_COL32_WHITE : b.look.soft, L("No manual in the bag."), lw, 0.5f);
        big_scroll(b, lx + lw - 8, first, step * float(kTechLines) - 8, v.scroll, kTechLines, v.lines, !asks && !forget);
    }

    const int before = g_kit.clicked, shown = v.line - v.scroll;
    b.action("b", v.mode == TechMode::Slots ? L("Leave") : L("Back"), kTechBack);
    switch (v.mode) {
        case TechMode::Slots: {
            const bool empty = v.slot >= kTechOwn && !v.slots[v.slot].known;
            b.action("y", L("Options"), kTechOptionsOpen);
            if (v.other_form) b.action("x", L("Change form"), kTechForm);
            b.action("a", empty ? L("Learn") : L("Partners"), kTechOk, empty ? v.lines > 0 : v.slots[v.slot].needs && v.slots[v.slot].can_set);
            break;
        }
        case TechMode::Manuals:
            b.action("a", L("Learn"), kTechOk, shown >= 0 && shown < kTechLines && v.shown[shown].there && v.shown[shown].can == TechCan::Yes);
            break;
        case TechMode::Forget:
            b.action("a", L("Forget"), kTechOk);
            std::snprintf(text, sizeof text, L("Which one goes, for %s?"), v.learning.c_str());
            b.say(44, orange ? 661 : 675, 24, orange ? b.look.title : b.look.accent, text, b.right - 60, 0, Say::Bold);
            break;
        case TechMode::Places: case TechMode::Mates: b.action("a", L("Choose"), kTechOk, v.mode == TechMode::Places || v.can_mate[v.mate]); break;
        case TechMode::Sure:
            if (v.forgetting.empty()) std::snprintf(text, sizeof text, L("Teach %s to %s?"), v.learning.c_str(), who.name.c_str());
            else std::snprintf(text, sizeof text, L("Forget %s and learn %s?"), v.forgetting.c_str(), v.learning.c_str());
            b.veil();
            b.question(text, v.yes, {.yes = kTechYes, .no = kTechNo}, v.forgetting.empty() ? x + w / 2 : lx + lw / 2);  // off what was clicked: a manual, or the one that goes
            break;
        case TechMode::Options: {
            const char* const options[kTechOptions] = {L("Learn"), L("Items"), L("Equipment"), L("Formation")};
            const bool can[kTechOptions] = {v.lines > 0, !v.alone && v.bag_open, !v.alone, !v.alone};
            b.veil();
            b.menu(who.name.c_str(), options, kTechOptions, v.option, kTechOption, can, x + w / 2, 366);
            big_elsewhere(before, kTechBack);
        }
    }
    return b.end(v.dark);
}
