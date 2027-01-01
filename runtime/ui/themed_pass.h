// Passing a technique on in the looks of themes.h, over the same view and with the same areas as pass_page.h: the team on a
// line, who gives on the left with what they learned, who receives on the right with their two places.

namespace {

// Those who have nothing to give, or give already, are dimmed.
void themed_pass_team(const Big& b, SDL_Renderer* renderer, const PassView& v, float y) {
    constexpr float x = 44, w = 1192, keys = 48, each = (w - 2 * keys) / kPassPlayers, side = kBigTeamHigh;
    const bool choosing = v.mode <= PassMode::Receiver, free = v.mode != PassMode::Sure;
    if (choosing) b.key("l", x, y + side / 2, big_strong(b)), b.key("r", x + keys + each * float(v.count) + 8, y + side / 2, big_strong(b));
    for (int i = 0; i < v.count; i++) {
        const float at = x + keys + each * float(i) + (each - side) / 2;
        const bool can = v.mode == PassMode::Giver ? v.gives[i] : i != v.giver, on = choosing && i == v.player;
        const bool taken = v.mode != PassMode::Giver && (i == v.giver || (!choosing && i == v.receiver));
        const bool hover = free && can && b.zone(at - 4, y, each, side, kPassPlayer + i);
        big_face(b, renderer, v.players[i], at, y, side, on || hover || taken ? 1.0f : can ? 0.72f : 0.3f);
        if (on || taken) b.frame(at - 4, y - 4, side + 8, side + 8, 4, on ? b.look.chosen_edge : big_heading(b), 9);
    }
}

// One of the two of either side.
void themed_pass_slot(const Big& b, const PassView& v, bool gives, int i, float x, float y, float w, float h) {
    const PassSlot& s = gives ? v.give[i] : v.place[i];
    const PassMode mine = gives ? PassMode::Technique : PassMode::Place;
    const bool orange = b.orange, open = v.mode == mine || (gives && v.mode == PassMode::Place), off = gives && (!s.known || v.why[i] != PassWhy::Fine);
    const bool chosen = v.mode >= mine && i == (gives ? v.technique : v.to), hover = open && (!gives || s.known) && b.zone(x, y, w, h, (gives ? kPassGive : kPassPlace) + i);
    b.row(x, y, w, h, chosen, !off, hover);
    const ImU32 ink = b.row_ink(chosen, !off), soft = orange || chosen ? ink : b.look.soft;
    const ImU32 warn = orange ? rgba(255, 240, 90) : chosen ? rgba(255, 214, 208) : b.look.less;
    const float right = x + w - 20, up = y + h * 0.32f, low = y + h * 0.7f, css = orange ? 24 : 19;
    if (!s.known) return void(b.say(x + 30, y + h / 2 - (orange ? 2 : 0), orange ? 24 : 21, soft, gives ? L("Nothing learned") : L("Free place"), w - 50));
    const float name = big_technique(b, s.what, x + 16, y + 2, h * 0.6f, chosen, off), cost = big_cost(b, s.what, right, up, ink, soft);
    b.say(name, up, 24, ink, s.what.name, cost - name - 8, 0, orange ? Say::Plain : Say::Bold);
    if (gives) {
        char price[64];
        std::snprintf(price, sizeof price, "%d %s", v.price[i], v.money_word.c_str());
        const float used = b.say(name, low, css, soft, price, (right - name) * 0.52f);
        b.say(name + used + 14, low, css, warn, pass_why(v.why[i]), right - name - used - 14, 1, orange ? Say::Plain : Say::Bold);
    } else if (chosen && !v.done) {
        b.say(name, low, css, warn, L("Will be forgotten"), right - name, 0, orange ? Say::Plain : Say::Bold);
    }
}

void themed_pass_side(const Big& b, SDL_Renderer* renderer, const PassView& v, bool gives, float x, float y, float w, float h) {
    const int player = gives ? v.giver : v.receiver;
    const bool orange = b.orange;
    const float in = x + 20, room = w - 40;
    big_card(b, x, y, w, h);
    b.say(in, y + 26, 24, big_heading(b), gives ? L("Gives") : L("Receives"), room, 0, Say::Bold);
    if (player < 0 || player >= v.count) {
        b.say(in, y + h / 2, 24, big_quiet(b), v.mode == PassMode::Giver ? L("First, who gives the technique") : L("Choose who receives it"), room, 0.5f);
        return;
    }
    const float head = y + 48, slots = head + 102, step = 88;
    if (orange) b.box(x + 4, head, w - 8, 92, kEmberBand);
    else card_ground(b, in, head, room, 92, v.players[player].element, 6);
    TeamPlayer who = v.players[player];
    const float side = 84;
    big_face(b, renderer, who, in + 4, head + 4, side);
    char text[96];
    const float left = in + side + 20, second = head + 64;
    b.say(left, head + 30, orange ? 36 : 30, IM_COL32_WHITE, who.name, x + w - 30 - left, 0, orange ? Say::Plain : Say::Bold);
    float at = left;
    if (who.element >= 1 && who.element <= 4) {
        if (orange) b.box(at, second - 13, 26, 26, kCard[who.element][1]), b.frame(at, second - 13, 26, 26, 2, IM_COL32_WHITE);
        b.mark(kBigElements[who.element], at + 13, second, orange ? 18 : 24, IM_COL32_WHITE, kCard[who.element][1]);
        at += 36;
    }
    std::snprintf(text, sizeof text, "%s   %s %d", kit_position(who.position, false), L("Lv."), who.level);
    b.say(at, second, orange ? 24 : 21, IM_COL32_WHITE, text, x + w - 30 - at, 0, Say::Bold);

    for (int i = 0; i < kPassSlots; i++) themed_pass_slot(b, v, gives, i, in, slots + step * float(i), room, step - 8);
    // What the technique does on the left, what the game thinks of the receiver on the right.
    const bool weak = !gives && v.weak && v.mode >= PassMode::Technique && v.why[v.technique] == PassWhy::Fine;
    const std::string says = gives ? on_one_line(v.about) : weak ? L("Seems too weak to use it") : "";
    const float below = slots + step * kPassSlots + 2, free = y + h - 8 - below;
    const int most = std::max(1, int(free / 26)), used = b.lines(in, below, orange ? 24 : 21, 26, 0, says, room, most);
    b.lines(in, below + free / 2 - 13 * float(used - 1), orange ? 24 : 21, 26, weak ? b.look.less : big_ink(b), says, room, most);
}

}  // namespace

int themed_pass_page(Config& config, SDL_Renderer* renderer, const PassView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(L("Passing on"), "technique");
    if (!v.ready) return b.end(v.dark);
    char text[320];
    std::snprintf(text, sizeof text, "%s  %d", v.money_word.c_str(), v.money);
    big_aside(b, text, 500);
    themed_pass_team(b, renderer, v, 92);

    constexpr float y = 176, h = 446, w = 564, cy = y + h / 2;
    themed_pass_side(b, renderer, v, true, 44, y, w, h);
    themed_pass_side(b, renderer, v, false, 1236 - w, y, w, h);
    b.dl->AddTriangleFilled(b.at(626, cy - 22), b.at(626, cy + 22), b.at(654, cy), big_heading(b));

    const bool sure = v.mode == PassMode::Sure, none = v.mode == PassMode::Giver && v.count && !v.gives[v.player];
    b.action("b", v.mode == PassMode::Giver ? L("Leave") : L("Back"), kPassBack);
    if (!sure) {
        const bool can = v.mode == PassMode::Giver ? v.count && v.gives[v.player] : v.mode == PassMode::Receiver ? v.receiver >= 0 : v.mode == PassMode::Technique ? v.why[v.technique] == PassWhy::Fine : true;
        b.action("a", L("Choose"), kPassOk, can);
    }
    if (v.other_form) b.action("x", L("Change form"), kPassForm);
    if (none) b.say(56, b.orange ? 661 : 675, 24, b.look.less, L("This player has no technique to pass on."), b.right - 80);
    if (sure && v.receiver >= 0) {
        const char* const what = v.give[v.technique].what.name.c_str();
        const PassSlot& place = v.place[v.to];
        const char* const to = v.players[v.receiver].name.c_str();
        if (place.known) std::snprintf(text, sizeof text, L("Teach %s to %s for %d points? They will forget %s."), what, to, v.price[v.technique], place.what.name.c_str());
        else std::snprintf(text, sizeof text, L("Teach %s to %s for %d points?"), what, to, v.price[v.technique]);
        const int before = g_kit.clicked;
        b.question(text, v.yes, {.yes = kPassYes, .no = kPassNo});
        big_elsewhere(before, kPassBack);
    }
    return b.end(v.dark);
}
