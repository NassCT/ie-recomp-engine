// "Relations" in the looks of themes.h, over the same view and with the same areas as relations_page.h, whose tree it draws:
// the tree, and the chosen one beside it with what it takes for them to join.

namespace {

RelationsInks themed_relations_inks(const Big& b) {
    if (b.orange) return {kEmberList, kEmberFace, kEmberLine, rgba(140, 247, 107), kDsChosen, rgba(255, 214, 90), rgba(255, 255, 255), kEmberSoft, rgba(168, 124, 100), rgba(96, 44, 22), rgba(255, 255, 255, 0.2f)};
    const Look& l = b.look;
    return {l.border, l.tile, l.line, l.more, l.accent, l.fp, l.chosen_edge, l.soft, l.off, l.line, rgba(255, 255, 255, 0.2f)};
}

void themed_joining(const Big& b, SDL_Renderer* renderer, const RelationsView& v, float x, float y, float w, float h) {
    using enum RelationsNode::State;
    const RelationsNode& here = v.nodes[size_t(v.node)];
    const bool orange = b.orange;
    const float in = x + 16, room = w - 32, css = orange ? 24 : 21, bottom = y + h - (v.can ? 122 : 12);
    const ImU32 colour = here.state == Free ? b.look.more : here.state == Waiting ? b.look.fp : big_quiet(b);
    const std::string said = on_one_line(here.state == Far ? L("Recruit the players that lead here first.") : here.state == Member ? L("In your club") : here.back ? L("Has left the club, and can come back.") : v.can ? L("Is ready to join the club.") : v.says);
    char text[160];
    big_card(b, x, y, w, h);
    float at;
    if (v.known) {
        const int need = b.lines(in, y, css, 25, 0, said, room, 4, 0, Say::Bold);  // counted, not drawn
        at = big_column(b, renderer, v.sheet, x, y, w, bottom - 10 - 25 * float(need)) + 16;
    } else {
        const char* const title = !here.gate ? L("Unknown player") : here.state == Free ? L("The way is open") : L("The way is closed");
        at = y + 34 + 34 * float(b.lines(in, y + 34, orange ? 24 : 27, 34, big_strong(b), title, room, 2, 0, Say::Bold)) + 6;
    }
    b.lines(in, at, css, 25, colour, said, room, std::max(1, int((bottom - at) / 25)), 0, Say::Bold);
    if (here.gate || !v.can) return;

    const bool enough = v.friendship >= v.cost;
    constexpr float high = 50;
    const float button = y + h - high - 16;
    if (v.note != RelationsView::Note::None) b.say(in, button - 45, css, b.look.less, v.note == RelationsView::Note::Coming ? L("Is already on the way.") : L("Not enough friendship points."), room, 0.5f, Say::Bold);
    std::snprintf(text, sizeof text, L("%d friendship points"), v.cost);
    b.say(in, button - 19, css, enough ? big_ink(b) : b.look.less, text, room, 0.5f, Say::Bold);
    const bool hover = !v.asking && b.zone(in, button, room, high, kRelationsAsk);
    b.row(in, button, room, high, enough, enough, hover);
    b.say(in + 14, button + (orange ? 23 : 25), orange ? 24 : 26, b.row_ink(enough, enough), L("Recruit"), room - 28, 0.5f, Say::Bold);
}

}  // namespace

int themed_relations_page(Config& config, SDL_Renderer* renderer, const RelationsView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(L("Relations"), "heart");
    if (!v.ready) return b.end(v.dark);

    // On the title's bar: who can join, one after the other with L and R, and what there is to spend.
    const float bar = b.orange ? 29 : 38;
    char text[256];
    std::snprintf(text, sizeof text, "%s: %d", L("Friendship"), v.friendship);
    const float spend = std::min(b.wide(24, text, Say::Bold) + 1, 300.0f);
    b.say(1236 - spend, bar, 24, IM_COL32_WHITE, text, spend, 0, Say::Bold);
    std::snprintf(text, sizeof text, L("Can join now: %d"), v.free);
    const float free = std::min(b.wide(24, text, Say::Bold) + 1, 340.0f), from = 1236 - spend - 60 - 36 - free, middle = from + free / 2;
    if (!v.asking && v.free) {
        const bool before = b.zone(from - 40, bar - 22, middle - from + 40, 44, kRelationsBefore), after = b.zone(middle, bar - 22, from + free + 40 - middle, 44, kRelationsAfter);
        if (before || after) b.box(before ? from - 40 : middle, bar - 20, before ? middle - from + 40 : from + free + 40 - middle, 40, rgba(255, 255, 255, 0.16f), b.orange ? 0 : 6);
        b.key("l", from - 34, bar, IM_COL32_WHITE), b.key("r", from + free + 8, bar, IM_COL32_WHITE);
    }
    b.say(from, bar, 24, v.free ? b.orange ? b.look.title : b.glass ? b.look.gold : IM_COL32_WHITE : faded(IM_COL32_WHITE, 0.6f), text, free, 0, Say::Bold);

    constexpr float x = 44, y = 94, w = 812, h = 528;
    big_card(b, x, y, w, h);
    const float edge = b.orange ? 4 : 0;
    relations_tree(b.dl, renderer, v, b.at(x + edge, y + edge), b.at(x + w - edge, y + h - edge), themed_relations_inks(b));
    themed_joining(b, renderer, v, x + w + 20, y, 1236 - x - w - 20, h);
    if (v.asking) {
        const int before = g_kit.clicked;
        std::snprintf(text, sizeof text, L("Recruit %s for %d friendship points?"), v.nodes[size_t(v.node)].who.name.c_str(), v.cost);
        b.question(text, v.yes, {.yes = kRelationsYes, .no = kRelationsNo});
        b.action("b", L("Cancel"), kRelationsNo);
        b.action("a", L("Confirm"), v.yes ? kRelationsYes : kRelationsNo);
        if (mouse.menu && before < 0 && g_kit.clicked < 0) g_kit.clicked = kRelationsNo;
        return b.end(v.dark);
    }
    b.action("b", L("Back"), kRelationsBack);
    if (v.can) b.action("a", L("Recruit"), kRelationsAsk);
    b.action("x", v.whole ? L("Closer") : L("The whole tree"), kRelationsZoom);
    return b.end(v.dark);
}
