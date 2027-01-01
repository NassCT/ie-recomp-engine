// Passing a technique on as one page (native_pass.h), in the look of theme.h: the team on a line, who gives on the left
// with what they learned, who receives on the right with their two places. Included by ui.cpp only, after
// techniques_page.h.

namespace {

// The team on a line: those who have nothing to give, or give already, are dimmed. Its height.
float pass_team(const KitFrame& f, SDL_Renderer* renderer, const PassView& v, float top) {
    const bool choosing = v.mode <= PassMode::Receiver, free = v.mode != PassMode::Sure;
    const float keys = U(30), each = (f.x1 - f.x0 - 2 * keys) / kPassPlayers, side = std::min(each - 8 * f.fit, 62 * f.fit);
    if (choosing) f.key("l", f.x0, top + side / 2);
    if (choosing) f.key("r", f.x0 + keys + each * float(v.count) + U(4), top + side / 2);
    for (int i = 0; i < v.count; i++) {
        const ImVec2 lo(f.x0 + keys + each * float(i) + (each - side) / 2, top), hi(lo.x + side, lo.y + side);
        const bool can = v.mode == PassMode::Giver ? v.gives[i] : i != v.giver, on = choosing && i == v.player;
        const bool taken = v.mode != PassMode::Giver && (i == v.giver || (!choosing && i == v.receiver));
        const bool hover = free && can && kit_zone(lo, hi, kPassPlayer + i);
        page_face(f.dl, renderer, v.players[i], lo, hi, U(kTheme.round_button), on || hover || taken ? 1.0f : can ? 0.7f : 0.25f, ImDrawFlags_RoundCornersAll);
        if (on || taken) outline(f.dl, ImVec2(lo.x - 2, lo.y - 2), ImVec2(hi.x + 2, hi.y + 2), kTheme.lean, on ? kTheme.on : kTheme.level, U(3), -1, U(kTheme.round_button));
    }
    return side;
}

const char* pass_why(PassWhy why) {
    switch (why) {
        case PassWhy::Known: return L("Already known");
        case PassWhy::Money: return L("Not enough points");
        case PassWhy::Never: return L("Cannot be passed on");
        default: return "";
    }
}

// One of the two of either side; `i` of the giver's when `gives`.
void pass_slot(ImDrawList* dl, const PassView& v, bool gives, int i, ImVec2 lo, ImVec2 hi) {
    const PassSlot& s = gives ? v.give[i] : v.place[i];
    const PassMode mine = gives ? PassMode::Technique : PassMode::Place;
    const bool open = v.mode == mine || (gives && v.mode == PassMode::Place);
    const bool off = gives && (!s.known || v.why[i] != PassWhy::Fine);
    const bool chosen = v.mode >= mine && i == (gives ? v.technique : v.to);
    const bool hover = open && (!gives || s.known) && kit_zone(lo, hi, (gives ? kPassGive : kPassPlace) + i);
    theme_plate(dl, lo, hi, chosen ? Plate::Chosen : off ? Plate::Off : hover ? Plate::Hover : Plate::Normal);
    const ImU32 ink = chosen ? kTheme.on_ink : off ? kTheme.off_ink : kTheme.title, soft = chosen ? kTheme.on_soft : off ? kTheme.off_ink : kTheme.soft;
    const float h = hi.y - lo.y, x = lo.x + U(14), right = hi.x - U(16), up = lo.y + h * 0.34f, low = lo.y + h * 0.72f;
    if (!s.known) {
        kit_text(dl, g_fonts.text, 17, x + U(60), (lo.y + hi.y) / 2, soft, gives ? L("Nothing learned") : L("Free place"), right - x - U(60));
        return;
    }
    const float name = tech_marks(dl, s.what, x, up, chosen, off), cost = tech_cost(dl, s.what, right, up, ink, soft);
    kit_text(dl, g_fonts.heavy, 20, name, up, ink, s.what.name.c_str(), cost - name - U(8));
    if (gives) {
        char price[64];
        std::snprintf(price, sizeof price, "%d %s", v.price[i], v.money_word.c_str());
        const float w = kit_text(dl, g_fonts.label, 16, name, low, soft, price, (right - name) * 0.5f);
        const bool short_of = v.why[i] == PassWhy::Money;
        kit_text(dl, g_fonts.label, 15, name + w + U(14), low, chosen ? kTheme.less_ground : short_of ? kTheme.less : soft, pass_why(v.why[i]), right - name - w - U(14), 1);
    } else if (chosen && !v.done) {
        kit_text(dl, g_fonts.label, 15, name, low, kTheme.less_ground, L("Will be forgotten"), right - name);
    }
}

// One side: who, then their two; `player` -1: nobody yet, `hint` says so.
void pass_side(const KitFrame& f, SDL_Renderer* renderer, const PassView& v, bool gives, ImVec2 lo, ImVec2 hi) {
    ImDrawList* const dl = f.dl;
    const float fit = f.fit, pad = 16 * fit, title = 44 * fit, w = hi.x - lo.x, h = hi.y - lo.y;
    const int player = gives ? v.giver : v.receiver;
    theme_panel(dl, lo, hi);
    kit_text(dl, g_fonts.heavy, 20, lo.x + pad, lo.y + title / 2 + 2 * fit, kTheme.accent, gives ? L("Gives") : L("Receives"), w - 2 * pad);
    if (player < 0 || player >= v.count) {
        const char* const hint = v.mode == PassMode::Giver ? L("First, who gives the technique") : L("Choose who receives it");
        kit_text(dl, g_fonts.text, 18, lo.x + pad, (lo.y + hi.y) / 2, kTheme.soft, hint, w - 2 * pad, 0.5f);
        return;
    }
    const TeamPlayer& who = v.players[player];
    const float head = h * 0.34f, top = lo.y + title, face = std::min(head * 1.25f, w * 0.4f);
    page_portrait(dl, renderer, who, ImVec2(lo.x + pad, top), ImVec2(lo.x + pad + face, top + head), 18 * fit, U(kTheme.round_line));
    const float x = lo.x + pad + face + 14 * fit, right = hi.x - pad;
    kit_text(dl, g_fonts.heavy, 26, x, top + head * 0.36f, kTheme.title, who.name.c_str(), right - x);
    float at = x;
    if (who.element >= 1 && who.element <= 4) {
        team_element_icon(dl, who.element, ImVec2(at + U(11), top + head * 0.68f), U(22), kTheme.element[who.element], kTheme.panel_top);
        at += U(32);
    }
    char text[96];
    std::snprintf(text, sizeof text, "%s  %s %d", kit_position(who.position, false), L("Lv."), who.level);
    kit_text(dl, g_fonts.label, 17, at, top + head * 0.68f, kTheme.soft, text, right - at);

    const float first = top + head + 14 * fit, row = std::min((hi.y - first - 62 * fit) / kPassSlots, 96 * fit);
    for (int i = 0; i < kPassSlots; i++) {
        const ImVec2 a(lo.x + pad, first + row * float(i));
        pass_slot(dl, v, gives, i, a, ImVec2(right, a.y + row - 10 * fit));
    }
    // What the technique does on the left, what the game thinks of the receiver on the right.
    const bool weak = !gives && v.weak && v.mode >= PassMode::Technique && v.why[v.technique] == PassWhy::Fine;
    const std::string says = gives ? v.about : weak ? L("Seems too weak to use it") : "";
    const float below = first + row * kPassSlots, wrap = right - lo.x - pad;
    const ImVec2 size = text_size(g_fonts.text, 16, says.c_str(), wrap);
    text_at(dl, g_fonts.text, 16, ImVec2(lo.x + pad, below + (hi.y - below - size.y) / 2 - 2 * fit), weak ? kTheme.less : kTheme.ink, says.c_str(), wrap);
}

}  // namespace

int themed_pass_page(Config& config, SDL_Renderer* renderer, const PassView& v, const PageMouse& mouse);  // themed_pass.h

int pass_page(Config& config, SDL_Renderer* renderer, const PassView& v, const PageMouse& mouse) {
    if (v.theme != PageTheme::None) return themed_pass_page(config, renderer, v, mouse);
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1;
    page_title(f, L("Passing on"));
    if (!v.ready) return f.end(v.dark);
    char text[320];
    const float money = f.cw * 0.4f;
    std::snprintf(text, sizeof text, "%d", v.money);
    const float number = std::min(text_size(g_fonts.heavy, 28, text).x + U(2), money * 0.6f);
    kit_text(dl, g_fonts.heavy, 28, x1 - number, 46 * fit, kTheme.title, text, number, 1);
    kit_text(dl, g_fonts.label, 18, x1 - money, 48 * fit, kTheme.soft, v.money_word.c_str(), money - number - U(12), 1);

    const float strip = 84 * fit, top = strip + pass_team(f, renderer, v, strip) + 18 * fit, bottom = f.H - 62 * fit;
    const float middle = (x0 + x1) / 2, half = 24 * fit, cy = (top + bottom) / 2, r = U(12);
    pass_side(f, renderer, v, true, ImVec2(x0, top), ImVec2(middle - half, bottom));
    pass_side(f, renderer, v, false, ImVec2(middle + half, top), ImVec2(x1, bottom));
    dl->AddLine(ImVec2(middle - r / 2, cy - r), ImVec2(middle + r / 2, cy), kTheme.on, U(4));
    dl->AddLine(ImVec2(middle + r / 2, cy), ImVec2(middle - r / 2, cy + r), kTheme.on, U(4));

    const bool sure = v.mode == PassMode::Sure, none = v.mode == PassMode::Giver && v.count && !v.gives[v.player];
    f.action("b", v.mode == PassMode::Giver ? L("Leave") : L("Back"), kPassBack, true);
    if (v.other_form) f.action("x", L("Change form"), kPassForm, true);
    if (!sure) {
        const bool can = v.mode == PassMode::Giver ? v.count && v.gives[v.player] : v.mode == PassMode::Receiver ? v.receiver >= 0 : v.mode == PassMode::Technique ? v.why[v.technique] == PassWhy::Fine : true;
        f.action("a", L("Choose"), kPassOk, can);
        if (none) kit_text(dl, g_fonts.label, 17, x0, f.action_y, kTheme.less, L("This player has no technique to pass on."), std::max(0.0f, f.right - x0));
    } else if (v.receiver >= 0) {
        const char* const what = v.give[v.technique].what.name.c_str();
        const PassSlot& place = v.place[v.to];
        const char* const to = v.players[v.receiver].name.c_str();
        if (place.known) std::snprintf(text, sizeof text, L("Teach %s to %s for %d points? They will forget %s."), what, to, v.price[v.technique], place.what.name.c_str());
        else std::snprintf(text, sizeof text, L("Teach %s to %s for %d points?"), what, to, v.price[v.technique]);
        const int before = g_kit.clicked;
        kit_question(dl, text, v.yes, {.yes = kPassYes, .no = kPassNo}, ImVec2(f.W / 2, cy), f.cw * 0.7f);
        if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kPassBack;
    }
    return f.end(v.dark);
}
