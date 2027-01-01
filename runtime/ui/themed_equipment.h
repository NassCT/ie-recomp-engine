// The "Equipment" page in the looks of themes.h, over the same view and with the same areas as equipment_page.h: the team on
// a line, the chosen player with what they wear and their stats, and what the bag has for the chosen place.

namespace {

void big_stat(const Big& b, int stat, float cx, float cy, float side, ImU32 col, ImU32 cut) {
    if (const char* const name = equip_stat_icon(stat)) b.mark(name, cx, cy, side, col, cut);
    else b.say(cx - 20, cy, b.orange ? 16 : 18, col, stat == 7 ? L("FP") : L("TP"), 40, 0.5f, b.orange ? Say::Small : Say::Bold);
}

// What a thing changes, from the right: "+6" beside the picture of the stat. The width taken, at most `room`.
float big_changes(const Big& b, const int (&change)[kEquipStats], float right, float cy, float room, bool on) {
    float all = 0, x = right;
    const float full = b.orange ? 24 : 21;
    const auto said = [&](int i) { char text[16]; std::snprintf(text, sizeof text, "%+d", change[i]); return std::string(text); };
    for (int i = 0; i < kEquipStats; i++)
        if (change[i]) all += b.wide(full, said(i).c_str(), Say::Bold) + (i < 7 ? 28 : 34) + 12;
    const float k = all - 12 > room ? std::max(0.6f, room / (all - 12)) : 1;  // smaller rather than one left out
    const Say face = b.orange && k < 1 ? Say::Small : Say::Bold;
    for (int i = kEquipStats - 1; i >= 0; i--) {
        if (!change[i]) continue;
        const std::string text = said(i);
        const float css = (face == Say::Small ? 16 : full * k), number = b.wide(css, text.c_str(), face), sign = (i < 7 ? 28 : 34) * k, each = number + sign;
        if (right - x + each > room + 2) break;
        const ImU32 col = on || b.orange ? change[i] > 0 ? rgba(190, 255, 170) : rgba(255, 214, 206) : change[i] > 0 ? b.look.more : b.look.less;
        b.say(x - number, cy, css, col, text, number + 2, 0, face);
        big_stat(b, i, x - each + sign / 2 - 2, cy, 20 * k, on || b.orange ? IM_COL32_WHITE : b.look.soft, b.row_ground(on));
        x -= each + 12 * k;
    }
    return right - x;
}

void themed_equip_line(const Big& b, const EquipItem& item, float x, float y, float w, float h, bool chosen, int line, bool free, bool moved) {
    const bool hover = free && b.zone(x, y, w, h, kEquipWear + line);
    if (hover && !chosen && moved && g_kit.clicked < 0) g_kit.clicked = kEquipOver + line;
    b.row(x, y, w, h, chosen, true, hover);
    const float cy = y + h / 2 - (b.orange ? 2 : 0), css = b.orange ? 24 : 22, right = x + w - 18;
    const ImU32 ink = b.row_ink(chosen, true);
    b.mark(page_item_icon(item.kind), x + 30, cy, h * 0.58f, b.orange || chosen ? ink : b.look.accent, b.row_ground(chosen));
    char text[16] = "";
    if (item.count > 1) std::snprintf(text, sizeof text, "x%d", item.count);
    const float times = *text ? b.wide(css, text, Say::Bold) + 10 : 0;
    const bool many = b.orange && std::count(std::begin(item.change), std::end(item.change), 0) < kEquipStats - 3;  // smaller, or the names would be
    const float room = right - big_changes(b, item.change, right, cy, w * (many ? 0.36f : 0.5f), chosen) - 10 - x - 56 - times;
    const float used = b.say(x + 56, cy, css, ink, item.name, room, 0, b.orange ? Say::Plain : Say::Bold);
    if (*text) b.say(x + 66 + used, cy, css, chosen || b.orange ? ink : b.look.soft, text, times, 0, Say::Bold);
}

}  // namespace

int themed_equipment_page(Config& config, SDL_Renderer* renderer, const EquipView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(L("Equipment"), "boot");
    const bool moved = big_mouse_moved(), orange = b.orange;
    if (!v.ready) return b.end(v.dark);
    if (!v.count) {
        b.action("b", L("Leave"), kEquipBack);
        return b.end(v.dark);
    }
    const bool free = v.mode == EquipMode::Slots || v.mode == EquipMode::List;
    big_team(b, renderer, v.players, v.count, v.player, v.alone, free, kEquipPlayer, 90);

    // Who, then what they wear.
    constexpr float x = 44, y = 170, w = 556, h = 390, head = 92;
    const TeamPlayer& who = v.players[v.player];
    big_card(b, x, y, w, h);
    big_who(b, renderer, who, x, y, w, head);
    const int kinds[kEquipSlots] = {22, 24, 25, 23};
    char text[160];
    for (int i = 0; i < (v.keeper ? kEquipSlots : kEquipSlots - 1); i++) {
        const float ry = y + head + 8 + 48 * float(i), rh = 44, rw = w - 24;
        const bool on = i == v.slot, active = v.mode != EquipMode::List, hover = free && b.zone(x + 12, ry, rw, rh, kEquipSlot + i), lit = on && active;
        big_place(b, x + 12, ry, rw, rh, on, active, hover);
        if (on && v.fresh > 0) b.box(x + 12, ry, rw, rh, faded(b.look.more, 0.5f * v.fresh), 6);
        const EquipItem& worn = v.worn[i];
        const float cy = ry + rh / 2 - (orange ? 2 : 0);
        const ImU32 ink = orange || lit ? IM_COL32_WHITE : b.look.title, quiet = orange ? on ? IM_COL32_WHITE : rgba(255, 224, 190) : lit ? IM_COL32_WHITE : b.look.soft;
        b.mark(page_item_icon(worn.item ? worn.kind : kinds[i]), x + 40, cy, 26, worn.item ? orange || lit ? ink : b.look.accent : quiet, orange ? b.look.row : b.look.tile);
        b.say(x + 66, cy, orange ? 24 : 19, quiet, equip_slot(i), 148);
        b.say(x + 222, cy, orange ? 24 : 23, worn.item ? ink : quiet, worn.item ? worn.name : std::string(L("Nothing")), rw - 222, 0, orange ? Say::Plain : Say::Bold);
    }

    // The stats, and what the chosen thing would do to them.
    const float sy = y + head + 204, sh = h - head - 214, sw = (w - 20) / kEquipStats;
    int named = -1;
    for (int i = 0; i < kEquipStats; i++) {
        const float sx = x + 12 + sw * float(i), cw = sw - 5;
        b.box(sx, sy, cw, sh, orange ? kEmberDeep : b.look.tile, orange ? 0 : 6);
        big_stat(b, i, sx + cw / 2, sy + 16, 22, orange ? kEmberSoft : b.look.accent, orange ? kEmberDeep : b.look.tile);
        std::snprintf(text, sizeof text, "%d", v.stats[i]);
        b.say(sx, sy + 42, orange ? 24 : 23, orange ? IM_COL32_WHITE : b.look.title, text, cw, 0.5f, Say::Bold);
        if (v.change[i]) std::snprintf(text, sizeof text, "%+d", v.change[i]), b.say(sx, sy + 67, orange ? 24 : 20, v.change[i] > 0 ? b.look.more : b.look.less, text, cw, 0.5f, Say::Bold);
        if (i < 7 && b.over(sx, sy, cw, sh)) named = i;  // its name, in the place of the words
    }
    big_words(b, x, 578, w, orange ? 48 : 56, named >= 0 ? kit_stat(named) : v.about, 2);

    // What the bag has for this place, under what is worn there.
    constexpr float lx = 628, lw = 608, step = 52;
    b.say(lx, y + 14, orange ? 24 : 25, orange ? b.look.title : b.look.title, v.slot == kEquipSlots - 1 ? L("Gloves (the whole team's)") : equip_slot(v.slot), lw, 0, Say::Bold);
    const EquipItem& worn = v.worn[v.slot];
    const float first = y + 40;
    big_box(b, lx, first, lw, step * float(kEquipLines + 1) - 6);
    float ry = first;
    if (worn.item) {
        const float cy = ry + 22, says = b.wide(orange ? 24 : 20, L("Worn"), Say::Bold);
        orange ? b.box(lx, ry, lw - 16, step - 8, kEmber) : b.box(lx, ry, lw - 16, step - 8, faded(b.look.border, 0.65f), 6);
        b.mark(page_item_icon(worn.kind), lx + 30, cy, 26, orange ? IM_COL32_WHITE : b.look.accent, orange ? kEmber : b.look.border);
        b.say(lx + lw - 34 - says, cy, orange ? 24 : 20, orange ? b.look.title : b.look.accent, L("Worn"), says + 2, 0, Say::Bold);
        b.say(lx + 56, cy, orange ? 24 : 22, b.look.ink, worn.name, lw - 110 - says, 0, orange ? Say::Plain : Say::Bold);
        ry += step;
    }
    for (int i = 0; i < kEquipLines; i++)
        if (v.shown[i].item) themed_equip_line(b, v.shown[i], lx, ry + step * float(i), lw - 16, step - 6, v.mode == EquipMode::List && v.scroll + i == v.line, v.scroll + i, free, moved);
    if (!v.lines) b.say(lx, ry + 40, 24, orange ? IM_COL32_WHITE : b.look.soft, L("Nothing in the bag for this place."), lw, 0.5f);
    big_scroll(b, lx + lw - 8, ry, step * kEquipLines - 8, v.scroll, kEquipLines, v.lines, free);

    const int before = g_kit.clicked;
    if (v.mode == EquipMode::Slots) {
        b.action("b", L("Leave"), kEquipBack);
        b.action("y", L("Options"), kEquipOptionsOpen);
        b.action("a", L("Change"), kEquipOk, v.lines > 0);
    } else if (v.mode == EquipMode::List) {
        b.action("b", L("Back"), kEquipBack);
        b.action("y", L("Options"), kEquipOptionsOpen);
        b.action("a", L("Put on"), kEquipOk);
    } else {
        b.action("b", L("Back"), kEquipBack);
    }
    if (v.mode == EquipMode::Options) {
        const char* const options[kEquipOptions] = {L("Take off"), L("Items"), L("Techniques"), L("Formation")};
        const bool can[kEquipOptions] = {v.can_take_off, !v.alone && v.bag_open, !v.alone, !v.alone};
        b.veil();
        b.menu(who.name.c_str(), options, kEquipOptions, v.option, kEquipOption, can, x + w / 2, 366);
        big_elsewhere(before, kEquipBack);
    }
    return b.end(v.dark);
}
