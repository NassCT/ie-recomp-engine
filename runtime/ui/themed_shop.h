// A shop in the looks of themes.h, over the same view and with the same areas as shop_page.h: what is sold with its price on
// the left, on the right the team with what the chosen thing would do for each.

namespace {

// How many of the chosen line, between its two buttons; `right` is their right side.
constexpr float kAmountWide = 104;
void big_amount(const Big& b, const ShopView& v, float right, float cy, bool free) {
    constexpr float side = 32;
    char text[16];
    std::snprintf(text, sizeof text, "%d", v.amount);
    for (const bool more : {true, false}) {
        const float x = more ? right - side : right - kAmountWide;
        const bool hover = free && b.zone(x, cy - side / 2, side, side, more ? kShopMore : kShopLess);
        b.box(x, cy - side / 2, side, side, rgba(255, 255, 255, hover ? 0.45f : 0.24f), 5);
        const float r = more ? 6.0f : -6.0f, mid = x + side / 2;
        b.dl->AddTriangleFilled(b.at(mid - r * 0.7f, cy - 8), b.at(mid + r, cy), b.at(mid - r * 0.7f, cy + 8), IM_COL32_WHITE);
    }
    b.say(right - kAmountWide + side, cy, 24, IM_COL32_WHITE, text, kAmountWide - 2 * side, 0.5f, Say::Bold);
}

void themed_shop_line(const Big& b, const ShopView& v, int i, float x, float y, float w, float h, bool free) {
    const ShopItem& item = v.shown[i];
    const bool chosen = v.scroll + i == v.line && v.mode != ShopMode::Who, counts = chosen && v.most > 0, teaches = !item.teaches.name.empty();
    const bool hover = free && b.zone(x, y, w, h, kShopPick + v.scroll + i);
    b.row(x, y, w, h, chosen, true, hover);
    const float cy = y + h / 2 - (b.orange ? 2 : 0), css = b.orange ? 24 : 22;
    const ImU32 ink = b.row_ink(chosen, true), soft = chosen || b.orange ? faded(ink, 0.9f) : b.look.soft;
    float left = x + 56;
    if (teaches) left = big_technique(b, item.teaches, x + 18, cy - h / 2, h, chosen);
    else b.mark(page_item_icon(item.kind), x + 32, cy, h * 0.58f, b.orange || chosen ? ink : b.look.accent, b.orange ? b.look.row : b.look.border);
    char text[96];
    std::snprintf(text, sizeof text, "%d", chosen ? v.total : item.price);
    b.say(x + w - 96, cy, 24, chosen && !v.most ? faded(ink, 0.55f) : ink, text, 78, 1, Say::Bold);
    if (counts) big_amount(b, v, x + w - 104, cy, free);
    const float room = x + w - 104 - (counts ? kAmountWide : 0) - 10 - left;
    if (item.count) std::snprintf(text, sizeof text, L("%d in the bag"), item.count);
    else std::snprintf(text, sizeof text, "%s", item.fresh ? L("Never had") : "");
    b.say(left, *text ? cy - (b.orange ? 8 : 10) : cy, css, ink, item.name, room, 0, b.orange ? Say::Plain : Say::Bold);
    // The dots of the game's letters are whole pixels: where they are rounded up, the two lines would touch.
    const int dot = b.dot_of(16, Say::Small);
    const float small = b.orange && float(b.dot_of(css, Say::Plain) * 12 + dot * 8) > h * b.s ? float(8 * (dot - 1)) / b.s : 16;
    if (*text) b.say(left, cy + (b.orange ? 11 : 10), std::max(small, 8.0f), soft, text, room, 0, b.orange ? Say::Small : Say::Plain);
}

// One of the team: what the thing would change, or whether they can learn from it.
void themed_shop_player(const Big& b, SDL_Renderer* renderer, const ShopView& v, int i, float x, float y, float w, float h, bool free) {
    const ShopPlayer& p = v.players[i];
    const bool says = v.kind == ShopKind::Worn || v.kind == ShopKind::Manual, off = says && !p.can && !p.has;
    const bool hover = free && v.kind == ShopKind::Worn && v.can_wear && p.can && !p.has && b.zone(x, y, w, h, kShopPlayer + i), chosen = v.mode == ShopMode::Who && v.player == i;
    const float left = big_player(b, renderer, p.who, x, y, w, h, chosen, hover), right = x + w - 12, room = right - left, cy = y + h / 2 - (b.orange ? 2 : 0);
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title;
    const float css = b.orange ? 24 : 18;
    bool under = false;  // something is said under the name
    if (v.kind == ShopKind::Worn && p.can) {
        under = true;
        if (p.has) b.say(left, y + h * 0.7f, css, b.orange ? rgba(255, 224, 140) : b.look.accent, L("Worn"), room, 0, Say::Bold);
        else if (big_changes(b, p.change, right, y + h * 0.7f, room, false) <= 0) under = false;
    } else if (v.kind == ShopKind::Manual && (p.has || p.can)) {
        under = true;
        b.say(left, y + h * 0.7f, css, b.orange ? p.has ? rgba(255, 224, 140) : rgba(190, 255, 170) : p.has ? b.look.accent : b.look.more, p.has ? L("Knows it") : L("Can learn it"), room, 0, b.orange ? Say::Plain : Say::Bold);
    }
    b.say(left, under ? y + h * 0.27f : cy, b.orange ? 24 : 22, ink, p.who.name, room, 0, Say::Bold);
    if (off) b.box(x, y, w, b.orange ? h - 4 : h, b.orange ? rgba(16, 24, 32, 0.5f) : b.look.fog, b.orange ? 0 : 8);
}

}  // namespace

int themed_shop_page(Config& config, SDL_Renderer* renderer, const ShopView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(v.ready && !v.name.empty() ? v.name.c_str() : L("Shop"), "bottle");
    if (!v.ready) return b.end(v.dark);
    const bool orange = b.orange, free = v.mode != ShopMode::Sure;
    char text[256];

    // The points of the club, on the title's bar.
    const float bar = orange ? 29 : 38;
    std::snprintf(text, sizeof text, "%d", v.money);
    const float number = b.wide(30, text, Say::Bold);
    b.say(1246 - number, bar, orange ? 24 : 30, IM_COL32_WHITE, text, number + 2, 0, Say::Bold);
    b.say(900, bar, orange ? 24 : 22, orange ? kEmberSoft : rgba(255, 255, 255, 0.85f), v.money_word, 1234 - number - 900, 1);

    // What is sold.
    constexpr float x = 44, w = 580, top = 126, step = 49;
    b.say(x, 104, orange ? 24 : 25, orange ? b.look.title : b.look.title, v.selling ? L("Sell") : L("Buy"), w, 0, Say::Bold);
    big_box(b, x, top, w, step * kShopLines - 5);
    for (int i = 0; i < kShopLines; i++)
        if (v.shown[i].item) themed_shop_line(b, v, i, x, top + step * float(i), w - 16, step - 5, free);
    if (!v.count) b.say(x, top + 60, 24, orange ? IM_COL32_WHITE : b.look.soft, v.selling ? L("Nothing to sell.") : L("Nothing here."), w, 0.5f);
    big_scroll(b, x + w - 8, top, step * kShopLines - 7, v.scroll, kShopLines, v.count, v.mode == ShopMode::List);
    big_words(b, x, 584, w, orange ? 44 : 52, v.chosen.item ? v.about : std::string(), 2);

    // The team.
    constexpr float tx = 652, tw = 584, cw = 286, first = 126;
    const char* const title = v.kind == ShopKind::Gauge ? L("What it would give them") : v.kind == ShopKind::Worn ? L("If they wear it") : v.kind == ShopKind::Manual ? L("Who can learn it") : L("Team");
    const float after = tx + b.say(tx, 104, orange ? 24 : 25, orange ? IM_COL32_WHITE : b.look.title, title, tw * 0.5f, 0, Say::Bold) + 18;
    if (v.kind == ShopKind::Manual && !v.chosen.teaches.name.empty()) {
        const float cost = big_cost(b, v.chosen.teaches, tx + tw, 104, orange ? IM_COL32_WHITE : b.look.title, b.look.soft), at = big_technique(b, v.chosen.teaches, after, 84, 40, false);
        b.say(at, 104, orange ? 24 : 21, orange ? IM_COL32_WHITE : b.look.title, v.chosen.teaches.name, cost - 8 - at, 0, orange ? Say::Plain : Say::Bold);
    } else if (v.kind == ShopKind::Gauge) {
        ItemsLine item;
        item.kind = v.chosen.kind, item.points = v.points;
        b.say(after, 104, orange ? 24 : 21, b.look.soft, items_effect(item), tx + tw - after, 1, orange ? Say::Plain : Say::Bold);
    }
    int members = 0;
    for (const ShopPlayer& p : v.players) members += p.who.uid != 0;
    const float tstep = std::min(504.0f / float(std::max(1, (members + 1) / kShopColumns)), 82.0f), th = tstep - (orange ? 6 : 9);
    ItemsView gauges;  // the Items page's own cards, for what is drunk or eaten
    gauges.usable = true, gauges.chosen.kind = v.chosen.kind;
    for (int i = 0; i < kShopPlayers; i++) {
        const ShopPlayer& p = v.players[i];
        if (!p.who.uid) continue;
        const float px = tx + float(i % kShopColumns) * (tw - cw), py = first + tstep * float(i / kShopColumns);
        if (v.kind != ShopKind::Gauge) {
            themed_shop_player(b, renderer, v, i, px, py, cw, th, free);
            continue;
        }
        gauges.players[i] = {p.who, p.fp, p.fp_max, p.tp, p.tp_max, p.gain_fp, p.gain_tp, p.can};
        themed_items_player(b, renderer, gauges, i, px, py, cw, th, false);
    }

    const int before = g_kit.clicked;
    b.action("b", v.mode == ShopMode::List ? L("Leave") : L("Back"), kShopBack);
    if (v.mode == ShopMode::Who) {
        b.action("a", L("Put on"), kShopOk, v.players[v.player].can && !v.players[v.player].has);
    } else if (free) {
        b.action("a", v.selling ? L("Sell") : L("Buy"), kShopOk, v.most > 0);
        if (v.most > 1) b.action("right", L("Quantity"), kShopMore);
        if (v.can_wear) b.action("y", L("Put on"), kShopWear);  // IE2's screen asks it after a purchase
    }

    // What the deal leaves, or why there is none; the last one for a moment.
    const float cy = orange ? 661 : 675, room = b.right - 60, css = orange ? 24 : 22;
    if (v.fresh > 0) {
        if (v.done_count) std::snprintf(text, sizeof text, v.selling ? L("Sold: %d x %s") : L("Bought: %d x %s"), v.done_count, v.done.c_str());
        else std::snprintf(text, sizeof text, L("Put on: %s"), v.done.c_str());
        b.say(x, cy, css, faded(b.look.more, std::min(1.0f, v.fresh * 4)), text, room, 0, Say::Bold);
    } else if (v.chosen.item && v.why != ShopWhy::Fine) {
        b.say(x, cy, css, b.look.less, v.why == ShopWhy::Full ? L("99 already: no more of it") : L("Not enough points"), room, 0, Say::Bold);
    } else if (v.chosen.item) {
        std::snprintf(text, sizeof text, "%d", v.selling ? std::min(v.money + v.total, 999999) : v.money - v.total);
        const float used = b.say(x, cy, css, b.look.soft, v.selling ? L("You will have") : L("You will have left"), room - 100) + 10;
        b.say(x + used, cy, 24, orange ? IM_COL32_WHITE : b.look.title, text, 100, 0, Say::Bold);
    }
    if (!free) {
        std::snprintf(text, sizeof text, v.selling ? L("Sell %d x %s for %d?") : L("Buy %d x %s for %d?"), v.amount, v.chosen.name.c_str(), v.total);
        b.veil();
        b.question(text, v.yes, {.yes = kShopYes, .no = kShopNo}, tx + tw / 2);  // off the lines: a double click on one is no answer
        big_elsewhere(before, kShopBack);
    }
    return b.end(v.dark);
}
