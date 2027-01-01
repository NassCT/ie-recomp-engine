// The map to travel by in the looks of themes.h, over the same view and with the same areas as travel_page.h: the cartridge's
// picture with a plate on each open place, and beside it the chosen one, the story's objective and the two other ways.

namespace {

// Where the team is. `chosen`: on a chosen line, where the darker yellow of the light cards and the DS's are lost.
void themed_pin(const Big& b, float cx, float cy, float side, bool chosen = false) {
    const bool white = chosen && !b.glass && b.theme != PageTheme::VictoryDark;
    b.mark("place", cx, cy, side, white ? IM_COL32_WHITE : b.orange ? kSun : b.look.gold, white ? b.look.chosen : kNight);
}

// The plates over the picture, none over another when there is room, and the clicks: on a plate first, else on the place.
void themed_places(const Big& b, const TravelView& v, float x, float y, float w, float h) {
    struct Plate {
        int place;
        float x, y, w;
        const char* name;
    };
    constexpr float css = 20, tall = 32, pad = 10, most = 250;
    std::vector<Plate> plates;
    for (int i = 1; i <= kTravelPlaces; i++) {
        const TravelView::Place& p = v.places[i];
        if (!p.open) continue;
        Plate one{i, 0, 0, 0, travel_place(v, i)};
        one.w = std::min(most, b.wide(css, one.name, Say::Bold) + 2 * pad + 2 + (i == v.here ? 22.0f : 0.0f));
        one.x = std::clamp(x + p.x * w - one.w / 2, x + 6, x + w - 6 - one.w);
        one.y = std::clamp(y + p.y * h - tall / 2, y + 6, y + h - 6 - tall);
        plates.push_back(one);
    }
    for (int pass = 0; pass < 40; pass++)  // those that touch are moved apart, by the shorter way
        for (size_t i = 0; i < plates.size(); i++)
            for (size_t j = 0; j < i; j++) {
                Plate &a = plates[i], &c = plates[j];
                const float dx = (a.x + a.w / 2) - (c.x + c.w / 2), dy = a.y - c.y;
                const float across = (a.w + c.w) / 2 + 6 - std::abs(dx), down = tall + 6 - std::abs(dy);
                if (across <= 0 || down <= 0) continue;
                const float mx = across < down ? (dx < 0 ? -across : across) / 2 : 0, my = across < down ? 0 : (dy < 0 ? -down : down) / 2;
                a.x = std::clamp(a.x + mx, x + 6, x + w - 6 - a.w), a.y = std::clamp(a.y + my, y + 6, y + h - 6 - tall);
                c.x = std::clamp(c.x - mx, x + 6, x + w - 6 - c.w), c.y = std::clamp(c.y - my, y + 6, y + h - 6 - tall);
            }

    int under = 0;
    for (const Plate& one : plates)
        if (b.over(one.x, one.y, one.w, tall)) under = one.place;
    float least = 2;
    for (int i = 1; i <= kTravelPlaces; i++) {  // the smallest: some may be on a part of a larger one
        const TravelView::Place& p = v.places[i];
        if (std::any_of(plates.begin(), plates.end(), [&](const Plate& one) { return b.over(one.x, one.y, one.w, tall); })) break;
        if (p.open && p.w * p.h < least && b.over(x + (p.x - p.w / 2) * w, y + (p.y - p.h / 2) * h, p.w * w, p.h * h)) least = p.w * p.h, under = i;
    }
    if (under) b.zone(x, y, w, h, kTravelEntry + under);

    for (const bool last : {false, true})  // the chosen one over the others
        for (const Plate& one : plates) {
            const bool chosen = one.place == v.cursor, here = one.place == v.here;
            if (chosen != last) continue;
            const float round = b.orange ? 0 : 6, left = one.x + pad + (here ? 22 : 0);
            b.box(one.x - 2, one.y - 2, one.w + 4, tall + 4, b.orange ? kDsBlack : rgba(4, 10, 28, 0.55f), round + 1);
            b.box(one.x, one.y, one.w, tall, chosen ? b.look.chosen : one.place == under ? b.orange ? b.look.chosen : b.look.card_lit : b.orange ? b.look.row : b.look.border, round);
            if (chosen) b.frame(one.x - 2, one.y - 2, one.w + 4, tall + 4, 3, b.look.chosen_edge, round + 1);
            if (here) themed_pin(b, one.x + pad + 7, one.y + tall / 2, 22, chosen);
            b.say(left, one.y + tall / 2, css, b.row_ink(chosen, true), one.name, one.x + one.w - pad + 2 - left, 0.5f, Say::Bold);
        }
}

}  // namespace

int themed_travel_page(Config& config, SDL_Renderer* renderer, const TravelView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    const bool orange = b.orange, japan = !v.town && !v.region;
    b.ground(v.town ? L("Map of the town") : japan ? L("Map of Japan") : travel_region(v.region), "map");
    if (!v.ready) return b.end(v.dark);

    constexpr float x = 48, y = 92, w = 690, h = w * 3 / 4, side = x + w + 30, wide = 1232 - side, pad = 20, gap = 20;
    const ImU32 ink = orange ? IM_COL32_WHITE : b.look.ink, head = orange ? b.look.title : b.look.accent;
    big_card(b, x - 4, y - 4, w + 8, h + 8);
    if (SDL_Texture* const t = kit_texture(renderer, v.ground_id, v.ground, kTravelWidth, kTravelHeight)) {
        constexpr float from = float(kTravelSide) / (256 + 2 * kTravelSide);  // the map alone
        b.dl->AddImage(as_texture_ref(t), b.at(x, y), b.at(x + w, y + h), ImVec2(from, 0), ImVec2(1 - from, 1));
    }
    themed_places(b, v, x, y, w, h);

    // The chosen place.
    constexpr float where = 150;
    const bool ways = v.places[kTravelJapan].open || v.places[kTravelCaravan].open;
    big_card(b, side, y - 4, wide, where);
    b.say(side + pad, y + 24, orange ? 24 : 20, head, L("Destination"), wide - 2 * pad, 0, Say::Bold);
    if (v.cursor) b.say(side + pad, y + 68, orange ? 36 : 32, orange ? IM_COL32_WHITE : b.look.title, travel_place(v, v.cursor), wide - 2 * pad, 0, orange ? Say::Plain : Say::Bold);
    if (v.cursor && v.cursor == v.here) {
        themed_pin(b, side + pad + 10, y + 114, 24);
        b.say(side + pad + 30, y + 114, orange ? 24 : 20, orange ? kEmberSoft : b.look.soft, L("You are here"), wide - 2 * pad - 30, 0, Say::Bold);
    }
    // What the story asks for.
    float at = y - 4 + where + gap;
    const float task = ways ? 168 : y + h + 4 - at;
    big_card(b, side, at, wide, task);
    b.say(side + pad, at + 28, orange ? 24 : 20, head, L("Objective"), wide - 2 * pad, 0, Say::Bold);
    b.lines(side + pad, at + 64, 24, 30, ink, v.objective, wide - 2 * pad, ways ? 3 : 8);
    // The map of Japan, and the caravan.
    if (ways) {
        at += task + gap;
        const float tall = y + h + 4 - at, high = (tall - 3 * 12) / 2;
        big_card(b, side, at, wide, tall);
        for (const int i : {kTravelJapan, kTravelCaravan}) {
            const float ry = at + 12 + (high + 12) * float(i == kTravelCaravan && v.places[kTravelJapan].open), cy = ry + high / 2 - (orange ? 2 : 0);
            if (!v.places[i].open) continue;
            const bool chosen = i == v.cursor, hover = b.zone(side + 12, ry, wide - 24, high, kTravelEntry + i);
            b.row(side + 12, ry, wide - 24, high, chosen, true, hover);
            b.mark(i == kTravelJapan ? "map" : "bus", side + 54, cy, 32, chosen ? b.look.on_ink : orange ? IM_COL32_WHITE : b.look.accent, b.row_ground(chosen));
            b.say(side + 86, cy, orange ? 24 : 26, b.row_ink(chosen, true), travel_place(v, i), wide - 24 - 74 - 54, 0, Say::Bold);
            if (i == v.here) themed_pin(b, side + wide - 46, cy, 28, chosen);
        }
    }

    if (v.back == kTravelJapan) b.action("b", L("Map of Japan"), kTravelBack);
    else if (v.back && v.back != v.cursor) b.action("b", L("Stay here"), kTravelBack);
    b.action("a", v.cursor && v.cursor == v.stay ? L("Stay here") : L("Go there"), kTravelEntry + v.cursor, v.cursor > 0);
    return b.end(v.dark);
}
