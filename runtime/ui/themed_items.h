// The "Items" page in the two looks of themes.h, over the same view and with the same areas as items_page.h: the bag by
// kinds on the left, the team on the right, the most tired first, with what the chosen item gives each of them.

namespace {

// The box of a list or of a group of cards. The white look has none: its cards are on the ground.
void big_box(const Big& b, float x, float y, float w, float h) {
    if (!b.orange) return;
    b.box(x - 8, y - 8, w + 16, h + 16, rgba(24, 24, 24)), b.box(x - 4, y - 4, w + 8, h + 8, rgba(16, 56, 64));
}

// The words on what is chosen, on `lines` lines.
void big_words(const Big& b, float x, float y, float w, float h, const std::string& words, int lines) {
    if (b.orange) b.box(x - 8, y - 8, w + 16, h + 16, kDsNavy), b.box(x - 4, y - 4, w + 8, h + 8, kDsBlueLine), b.box(x, y, w, h, kDsBlue);
    else b.box(x, y + 3, w, h, rgba(142, 165, 191), 10), b.box(x, y, w, h, IM_COL32_WHITE, 10);
    const float step = std::min(28.0f, h / float(lines));
    std::string flat = words;
    std::replace(flat.begin(), flat.end(), '\n', ' ');  // the cartridge breaks its lines for a DS screen
    const float css = b.orange ? 24 : 21;
    const int used = b.lines(x + 16, y, css, step, 0, flat, w - 32, lines);  // counted, not drawn
    b.lines(x + 16, y + h / 2 - step * float(used - 1) / 2, css, step, b.orange ? IM_COL32_WHITE : b.look.ink, flat, w - 32, lines);
}

// The tabs of a page, side by side.
void big_tab(const Big& b, float x, float y, float w, float h, const char* label, bool on, bool free, int area) {
    const bool hover = free && b.zone(x, y, w, h, area);
    if (b.orange) {
        b.box(x, y, w, h, rgba(24, 24, 24)), b.box(x + 4, y + 4, w - 8, h - 8, on ? b.look.chosen : hover ? b.look.row : kDsBlue);
        if (on) b.frame(x + 2, y + 2, w - 4, h - 4, 3, IM_COL32_WHITE);
    } else {
        b.box(x, y, w, h, on ? rgba(10, 95, 226) : hover ? IM_COL32_WHITE : rgba(255, 255, 255, 0.65f), 8);
    }
    b.say(x + 10, y + h / 2, b.orange ? 24 : 22, on || b.orange ? IM_COL32_WHITE : b.look.soft, label, w - 20, 0.5f, Say::Bold);
}

// A line of the bag: its picture, its name, what it does, how many there are.
void big_item(const Big& b, const char* sign, const std::string& name, const std::string& does, const std::string& count, float x, float y, float w, float h, bool here,
              bool cursor, bool hover) {
    b.row(x, y, w, h, here && cursor, true, here || hover);
    if (here && !cursor && !b.orange) b.frame(x, y, w, h, 3, rgba(10, 95, 226), 4);
    const ImU32 ink = b.row_ink(here && cursor, true), quiet = b.orange || (here && cursor) ? ink : b.look.soft;
    const float cy = y + h / 2 - (b.orange ? 2 : 0), css = b.orange ? 24 : 22;
    b.mark(sign, x + 28, cy, h * 0.6f, b.orange || (here && cursor) ? ink : rgba(10, 95, 226), b.orange ? b.look.row : IM_COL32_WHITE);
    const float cw = count.empty() ? 0 : b.wide(css, count.c_str(), Say::Bold), dw = does.empty() ? 0 : b.wide(css, does.c_str());
    float right = x + w - 16;
    if (cw > 0) b.say(right - cw, cy, css, ink, count, cw + 2, 0, Say::Bold), right -= std::max(cw, 34.0f) + 16;
    if (dw > 0) b.say(right - dw, cy, css, quiet, does, dw + 2), right -= dw + 12;
    b.say(x + 54, cy, css, ink, name, right - x - 54, 0, b.orange ? Say::Plain : Say::Bold);
}

// A card for a player on a page that is not about who they are: the face, the name, and room on the right of it.
// The left of that room.
float big_player(const Big& b, SDL_Renderer* renderer, const TeamPlayer& p, float x, float y, float w, float h, bool chosen, bool hover) {
    if (b.orange) {
        b.box(x, y, w, h, b.look.line);
        b.box(x, y, h + 8, h - 4, chosen ? rgba(247, 122, 16) : b.look.cell), b.box(x + h + 12, y, w - h - 12, h - 4, chosen || hover ? b.look.chosen : b.look.row);
        b.picture(renderer, p, x + 4, y, h, h - 4, 1, 1.05f);
        if (chosen) b.frame(x, y - 4, w, h + 4, 4, IM_COL32_WHITE);
        return x + h + 22;
    }
    b.box(x, y + 3, w, h, rgba(142, 165, 191), 8), b.box(x, y, w, h, hover ? rgba(226, 238, 252) : IM_COL32_WHITE, 8);
    card_ground(b, x, y, h + 6, h, p.element, 8, ImDrawFlags_RoundCornersLeft);
    b.picture(renderer, p, x + 3, y + 1, h, h - 1);
    if (chosen) b.frame(x - 4, y - 4, w + 8, h + 8, 4, b.look.chosen_edge, 11);
    return x + h + 18;
}

void themed_items_player(const Big& b, SDL_Renderer* renderer, const ItemsView& v, int i, float x, float y, float w, float h, bool free) {
    const ItemsPlayer& p = v.players[i];
    if (!p.who.uid) return;
    const bool off = v.usable && !p.can && v.mode != ItemsMode::Heal, hover = free && v.usable && b.zone(x, y, w, h, kItemsGive + i);
    const float left = big_player(b, renderer, p.who, x, y, w, h, v.mode == ItemsMode::Who && v.player == i, hover && !off), right = x + w - 12, room = right - left;
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title;
    const float name_y = y + h * (b.orange ? 0.21f : 0.27f);
    b.say(left, name_y, b.orange ? 24 : 22, ink, p.who.name, room * 0.62f, 0, Say::Bold);
    if (off) b.say(left, name_y, b.orange ? 24 : 19, b.orange ? rgba(255, 224, 140) : b.look.soft, L("Full"), room, 1);
    char text[24];
    for (int k = 0; k < 2; k++) {
        const float half = (room - 14) / 2, gx = left + float(k) * (half + 14), cy = y + h * 0.6f, by = y + h * 0.79f;
        const int now = k ? p.tp : p.fp, most = std::max(1, k ? p.tp_max : p.fp_max), gain = v.usable ? k ? p.gain_tp : p.gain_fp : 0;
        const ImU32 colour = b.orange ? k ? rgba(170, 255, 140) : rgba(255, 224, 120) : k ? b.look.tp : b.look.fp, more = b.orange ? rgba(190, 255, 170) : b.look.more;
        const float used = b.say(gx, cy, b.orange ? 16 : 17, colour, k ? L("TP") : L("FP"), 32, 0, b.orange ? Say::Small : Say::Bold) + 4;
        std::snprintf(text, sizeof text, "%d", now);
        const float shown = b.say(gx + used, cy, b.orange ? 24 : 19, now * 3 < most ? b.orange ? rgba(255, 240, 90) : b.look.less : ink, text, 40, 0, Say::Bold);
        if (gain > 0) std::snprintf(text, sizeof text, "+%d", gain), b.say(gx + used + shown + 4, cy, b.orange ? 24 : 19, more, text, half - used - shown, 0, b.orange ? Say::Plain : Say::Bold);
        const float bar = b.orange ? 8 : 6, part = std::clamp(float(now) / float(most), 0.0f, 1.0f), then = std::clamp(float(now + gain) / float(most), part, 1.0f);
        b.box(gx, by, half, bar, b.orange ? rgba(82, 32, 4) : rgba(214, 223, 233), b.orange ? 0 : 3);
        if (gain > 0) b.box(gx, by, half * then, bar, more, b.orange ? 0 : 3);
        b.box(gx, by, half * part, bar, colour, b.orange ? 0 : 3);
    }
    if (off) b.box(x, y, w, b.orange ? h - 4 : h, b.orange ? rgba(16, 24, 32, 0.5f) : rgba(226, 234, 242, 0.6f), b.orange ? 0 : 8);
    if (v.fresh > 0 && (v.given_to == p.who.uid || v.given_to == kItemsAll)) b.box(x, y, w, h, rgba(255, 255, 255, 0.75f * std::max(0.0f, v.fresh * 2 - 1)), b.orange ? 0 : 8);
}

}  // namespace

int themed_items_page(Config& config, SDL_Renderer* renderer, const ItemsView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(L("Items"), "bottle");
    if (!v.ready) return b.end(v.dark);
    const bool orange = b.orange, free = v.mode == ItemsMode::List || v.mode == ItemsMode::Who, who = v.mode == ItemsMode::Who;

    // The bag.
    constexpr float x = 44, w = 508, top = 142;
    const float step = 42, title = 26;
    big_box(b, x, top, w, 418);
    big_tab(b, x - (orange ? 8 : 0), 90, 254, 38, L("To use"), v.tab == kItemsToUse, free, kItemsTab + kItemsToUse);
    big_tab(b, x + (orange ? 262 : 254), 90, 254, 38, L("Important"), v.tab == kItemsKept, free, kItemsTab + kItemsKept);
    float y = top + 2;
    for (int i = 0; i < kItemsLines; i++) {
        const ItemsLine& item = v.shown[i];
        if (!item.item) continue;
        const char* const group = v.tab == kItemsToUse && (!i || item.kind != v.shown[i - 1].kind) ? items_group(item.kind) : nullptr;
        if (group) b.say(x + 6, y + title / 2 - (orange ? 3.0f : 0.0f), orange ? 24 : 20, orange ? b.look.title : rgba(10, 95, 226), group, w - 12, 0, Say::Bold), y += title;
        const int line = v.scroll + i;
        const bool hover = free && b.zone(x, y, w - 14, step - 4, kItemsPick + line);
        if (hover && mouse.menu) g_kit.clicked = kItemsMenu + line;
        char count[16];
        std::snprintf(count, sizeof count, "x%d", item.count);
        big_item(b, page_item_icon(item.kind), item.name, items_effect(item), count, x, y, w - 14, step - 5, line == v.line, !who, hover);
        y += step;
    }
    if (!v.count) b.say(x, top + 60, 24, orange ? IM_COL32_WHITE : b.look.soft, L("Nothing here."), w, 0.5f);
    if (v.count > kItemsLines) {
        const float high = 412, part = high * float(kItemsLines) / float(v.count), from = (high - part) * float(v.scroll) / float(v.count - kItemsLines);
        b.box(x + w - 8, top + 2, 8, high, orange ? rgba(24, 24, 24) : rgba(195, 207, 220), orange ? 0 : 4);
        b.box(x + w - 8, top + 2 + from, 8, part, orange ? rgba(231, 231, 231) : rgba(10, 95, 226), orange ? 0 : 4);
    }
    big_words(b, x, 578, w, orange ? 48 : 56, v.chosen.item ? v.about : std::string(), 2);

    // The team, two by two.
    constexpr float tx = 592, tw = 644, cw = 316, first = 130;
    int members = 0;
    for (const ItemsPlayer& p : v.players) members += p.who.uid != 0;
    const float tstep = std::min(500.0f / float(std::max(1, (members + 1) / kItemsColumns)), 82.0f), th = tstep - (orange ? 6 : 10);  // more room for each when they are fewer
    b.say(tx, 106, orange ? 24 : 25, orange ? IM_COL32_WHITE : b.look.title, v.usable ? L("Give it to whom?") : L("Team"), 280, 0, Say::Bold);
    if (v.fresh > 0) {
        char text[160], got[64];
        if (v.given_fp && v.given_tp) std::snprintf(got, sizeof got, "+%d %s, +%d %s", v.given_fp, L("FP"), v.given_tp, L("TP"));
        else std::snprintf(got, sizeof got, "+%d %s", v.given_fp ? v.given_fp : v.given_tp, v.given_fp ? L("FP") : L("TP"));
        std::snprintf(text, sizeof text, "%s  %s", v.given_to == kItemsAll ? L("The whole team") : v.given_name.c_str(), got);
        const float gw = std::min(b.wide(24, text, Say::Bold) + 28, 350.0f), light = std::min(1.0f, v.fresh * 4);
        b.box(tx + tw - gw, 90, gw, 32, faded(rgba(24, 132, 58), light), orange ? 0 : 8);
        b.say(tx + tw - gw, 106, 24, faded(IM_COL32_WHITE, light), text, gw, 0.5f, Say::Bold);
    }
    for (int i = 0; i < kItemsPlayers; i++) themed_items_player(b, renderer, v, i, tx + float(i % kItemsColumns) * (tw - cw), first + tstep * float(i / kItemsColumns), cw, th, free);

    if (free) {
        b.action("b", who ? L("Back") : L("Leave"), kItemsBack);
        b.action("y", L("Options"), kItemsOptionsOpen);
        if (v.tab == kItemsToUse) b.action("x", L("Heal the whole team"), kItemsHeal, v.can_heal);
        if (v.tab == kItemsToUse) b.action("a", who ? L("Give") : L("Choose a player"), kItemsOk, who ? v.players[v.player].can : v.usable);
    } else {
        b.action("b", L("Back"), kItemsBack);
    }

    const int before = g_kit.clicked;
    if (v.mode == ItemsMode::Options) {
        const char* const options[kItemsOptions] = {L("Throw away"), L("Equipment"), L("Techniques"), L("Formation")};
        const bool can[kItemsOptions] = {v.can_discard, true, true, true};
        orange ? b.box(x - 8, top - 8, w + 16, 434, b.look.veil) : b.box(x - 12, top - 6, w + 24, 430, b.look.veil, 12);
        b.menu(v.chosen.item ? v.chosen.name.c_str() : L("Items"), options, kItemsOptions, v.option, kItemsOption, can, x + w / 2, 350);
    } else if (v.mode == ItemsMode::Discard) {
        char text[256];
        std::snprintf(text, sizeof text, L("Throw away one %s?"), v.chosen.name.c_str());
        b.veil();
        b.question(text, v.yes, {.yes = kItemsYes, .no = kItemsNo});
    } else if (v.mode == ItemsMode::Heal) {  // beside the team, which shows what each gets
        const int n = std::min(int(v.spent.size()), 16);  // every kind the team can need: nothing goes unsaid
        const float line = std::min(34.0f, 390.0f / float(std::max(n, 1))), h = 150 + line * float(n), qx = x - 4, qw = w + 8, qy = 350 - h / 2;
        orange ? b.box(x - 8, 82, w + 16, 552, b.look.veil) : b.box(x - 12, 82, w + 24, 560, b.look.veil, 12);
        b.panel(qx, qy, qw, h);
        b.say(qx + 20, qy + 32, 24, b.look.title, L("Heal the whole team with this?"), qw - 40, 0, Say::Bold);
        for (int i = 0; i < n; i++) {
            const ItemsLine& item = v.spent[size_t(i)];
            const float cy = qy + 72 + line * float(i);
            b.mark(page_item_icon(item.kind), qx + 36, cy, 22, b.look.ink, b.look.panel);
            const std::string count = "x" + std::to_string(item.count);
            b.say(qx + 58, cy, 24, b.look.ink, item.name, qw - 150), b.say(qx + qw - 90, cy, 24, b.look.ink, count, 70, 1, Say::Bold);
        }
        const auto button = [&](float bx, const char* label, bool on, int area) {
            const float by = qy + h - 66;
            b.row(bx, by, 170, 50, on, true, b.zone(bx, by, 170, 50, area));
            b.say(bx, by + 23, orange ? 36 : 26, b.row_ink(on, true), label, 170, 0.5f, orange ? Say::Plain : Say::Bold);
        };
        button(qx + qw / 2 - 190, L("Yes"), v.yes, kItemsYes), button(qx + qw / 2 + 20, L("No"), !v.yes, kItemsNo);
    }
    if (!free && (mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kItemsBack;
    return b.end(v.dark);
}
