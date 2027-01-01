// The map to travel by (native_travel.h), in the look of theme.h: the cartridge's picture on the whole height of the
// window, a plate on each open place, those of the map of Japan and of the caravan below. Included by ui.cpp only, after
// page_parts.h.

namespace {

// The names of the places, that IE2 has in its pictures only.
const char* travel_region(int region) {
    switch (region) {
        case 1: return L("Tokyo");
        case 2: return L("Nara");
        case 3: return L("Hokkaido");
        case 4: return L("Kyoto");
        case 5: return L("Ehime");
        case 6: return L("Osaka");
        case 7: return L("Fukuoka");
        case 8: return L("Okinawa");
        case 9: return L("Mount Fuji");
        default: return "";
    }
}

const char* travel_place(const TravelView& v, int place) {
    if (place == kTravelJapan) return L("Map of Japan");
    if (place == kTravelCaravan) return L("Inazuma Caravan");
    if (!v.town && !v.region) return travel_region(place);
    if (v.town || v.region == 1) {
        constexpr int kSecondGame[] = {0, 1, 4, 2, 3, 5, 6, 7};  // the first game has another order
        switch (v.town && place < 8 ? kSecondGame[place] : place) {
            case 1: return "Raimon";
            case 2: return L("Tower");
            case 3: return L("Riverbank");
            case 4: return L("Shopping street");
            case 5: return L("Residential area");
            case 6: return L("Station");
            case 7: return "Royal Academy";
            case 8: return "Umbrella";
            case 9: return L("Hospital");
            default: return "";
        }
    }
    switch (v.region * 10 + place) {
        case 21: return L("Deerfield Park");
        case 23: return "Deer TV";
        case 31: return L("Alpine");
        case 32: return L("Northern Peak");
        case 41: return L("Holy cloister");
        case 51: return L("Docks");
        case 61: return "Osaka Land";
        case 71: return "Fauxshore";
        case 81: return "Mary Times";
        case 91: return L("Research complex");
        case 92: return L("Fuji Forest");
        default: return place < 4 ? L("Town") : "";
    }
}

// A place's plate, `at` its middle; an icon first when there is one. Its right side.
float travel_plate(ImDrawList* dl, ImVec2 lo, float h, const char* name, const char* symbol, bool on, int area) {
    const float in = U(14), side = symbol ? U(20) : 0, gap = symbol ? U(8) : 0;
    const float w = text_size(g_fonts.heavy, 20, name).x + 2 * in + side + gap;
    const ImVec2 hi(lo.x + w, lo.y + h);
    const bool hover = kit_zone(lo, hi, area) && !on;
    glow(dl, lo, hi, kTheme.lean, kTheme.shadow, U(8), U(2), U(kTheme.round_button));
    theme_plate(dl, lo, hi, on ? Plate::Chosen : hover ? Plate::Hover : Plate::Normal, kTheme.round_button);
    const float cy = (lo.y + hi.y) / 2;
    if (symbol) icon(dl, symbol, ImVec2(lo.x + in + side / 2, cy), side, on ? kTheme.on_ink : kTheme.accent, on ? kTheme.on : kTheme.plate_bottom, 0);
    kit_text(dl, g_fonts.heavy, 20, lo.x + in + side + gap, cy, on ? kTheme.on_ink : kTheme.title, name, w);
    return hi.x;
}

float travel_width(const char* name, bool symbol) { return text_size(g_fonts.heavy, 20, name).x + U(28) + (symbol ? U(28) : 0); }

}  // namespace

int themed_travel_page(Config& config, SDL_Renderer* renderer, const TravelView& v, const PageMouse& mouse);  // themed_travel.h

int travel_page(Config& config, SDL_Renderer* renderer, const TravelView& v, const PageMouse& mouse) {
    if (v.theme != PageTheme::None) return themed_travel_page(config, renderer, v, mouse);
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit;
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(f.W, f.H), kTheme.ground);
    if (!v.ready) return f.end(v.dark);

    // The whole picture on the window's height; behind it the same one, larger and dark, for the sides.
    const float w = std::min(f.W, f.H * 4 / 3), h = w * 3 / 4, left = std::floor((f.W - w) / 2), top = std::floor((f.H - h) / 2);
    if (SDL_Texture* const t = kit_texture(renderer, v.ground_id, v.ground, kTravelWidth, kTravelHeight)) {
        const float scale = std::max(f.W / kTravelWidth, f.H / kTravelHeight), bw = kTravelWidth * scale, bh = kTravelHeight * scale;
        dl->AddImage(as_texture_ref(t), ImVec2((f.W - bw) / 2, (f.H - bh) / 2), ImVec2((f.W + bw) / 2, (f.H + bh) / 2));
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(f.W, f.H), faded(kTheme.ground, 0.92f));
        dl->AddImage(as_texture_ref(t), ImVec2(left, top), ImVec2(left + w, top + h));
        const ImU32 none = faded(kTheme.ground, 0), more = faded(kTheme.ground, 0.75f);
        if (f.W > w + 2) {  // no edge between the two
            const ImU32 side = faded(kTheme.ground, 0.92f);
            const float soft = 150 * fit;
            dl->AddRectFilledMultiColor(ImVec2(left, 0), ImVec2(left + soft, f.H), side, none, none, side);
            dl->AddRectFilledMultiColor(ImVec2(left + w - soft, 0), ImVec2(left + w, f.H), none, side, side, none);
        }
        dl->AddRectFilledMultiColor(ImVec2(0, f.H - 120 * fit), ImVec2(f.W, f.H), none, none, more, more);
    }

    const bool japan = !v.town && !v.region;
    const char* const title = v.town ? L("Map of the town") : japan ? L("Map of Japan") : travel_region(v.region);
    const ImVec2 tab(f.x0, 24 * fit), end(f.x0 + text_size(g_fonts.heavy, 30, title).x + U(76), tab.y + U(56));
    theme_panel(dl, tab, end, kTheme.round_line);
    icon(dl, "map", ImVec2(tab.x + U(32), (tab.y + end.y) / 2), U(28), kTheme.accent, kTheme.panel_bottom, 0);
    kit_text(dl, g_fonts.heavy, 30, tab.x + U(58), (tab.y + end.y) / 2, kTheme.title, title, f.W);

    if (v.back == kTravelJapan) f.action("b", L("Map of Japan"), kTravelBack, true);
    else if (v.back && v.back != v.cursor) f.action("b", L("Stay here"), kTravelBack, true);
    f.action("a", v.cursor && v.cursor == v.stay ? L("Stay here") : L("Go there"), kTravelEntry + v.cursor, true);

    // On the line of the actions, over it when both do not fit.
    const float tall = U(38);
    float wide_below = 0;
    for (const int i : {kTravelJapan, kTravelCaravan})
        if (v.places[i].open) wide_below += travel_width(travel_place(v, i), true) + 12 * fit;
    if (v.here == kTravelCaravan) wide_below += U(24);
    const float below = f.x0 + wide_below > f.right ? f.action_y - tall - 8 * fit : f.action_y, low = below - 30 * fit - tall;
    float x = f.x0;
    for (const int i : {kTravelJapan, kTravelCaravan}) {
        if (!v.places[i].open) continue;
        x = travel_plate(dl, ImVec2(x, below - tall / 2), tall, travel_place(v, i), i == kTravelJapan ? "map" : "bus", i == v.cursor, kTravelEntry + i) + 12 * fit;
        if (i == v.here) icon(dl, "place", ImVec2(x + U(6), below), U(20), kTheme.accent, kTheme.ground, 0);
    }

    for (int pass = 0; pass < 2; pass++) {  // the chosen one over the others
        for (int i = 1; i <= kTravelPlaces; i++) {
            if (!v.places[i].open || (i == v.cursor) != (pass == 1)) continue;
            const char* const name = travel_place(v, i);
            const float wide = travel_width(name, i == v.here), room = 10 * fit;
            const float at = std::clamp(left + v.places[i].x * w - wide / 2, left + room, std::max(left + room, left + w - room - wide));
            const float y = std::clamp(top + v.places[i].y * h - tall / 2, top + room, low);
            travel_plate(dl, ImVec2(std::floor(at), std::floor(y)), tall, name, i == v.here ? "place" : nullptr, i == v.cursor, kTravelEntry + i);
        }
    }

    return f.end(v.dark);
}
