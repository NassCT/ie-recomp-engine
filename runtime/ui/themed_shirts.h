// The shirts of the friendly matches in the looks of themes.h, over the same view and with the same areas as shirts_page.h: the
// list on the left, the player who tries them on, drawn in 3D by the game, on the right. Included by ui.cpp only, after themed_parts.h.

int themed_shirts_page(Config& config, const ShirtsView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(L("Shirts"), "shirt");
    if (!v.ready) return b.end(v.dark);
    const bool orange = b.orange;
    const Say name_face = orange ? Say::Plain : Say::Bold;
    const ImU32 soft = orange ? kEmberSoft : b.look.ink;
    b.say(640, orange ? 29 : 38, 22, orange ? kEmberSoft : IM_COL32_WHITE, L("For friendly matches and multiplayer"), 596, 1);

    // The list, scrolled only when the line would leave it.
    constexpr float x = 44, y = 96, w = 520, step = 53;
    constexpr int kShown = 10;
    static int first = 0;
    const int count = int(v.lines.size());
    first = std::clamp(std::clamp(first, v.line - kShown + 1, v.line), 0, std::max(count - kShown, 0));
    const float rw = count > kShown ? w - 16 : w;
    if (count) big_box(b, x, y, w, step * float(std::min(count, kShown)) - 7);
    for (int i = first; i < std::min(count, first + kShown); i++) {
        const ShirtsLine& line = v.lines[size_t(i)];
        const float ry = y + step * float(i - first), h = step - 7, cy = ry + h / 2 - (orange ? 2 : 0);
        const bool on = i == v.line, hover = !on && b.zone(x, ry, rw, h, kShirtsLine + i);
        b.row(x, ry, rw, h, on, true, hover);
        const ImU32 ink = b.row_ink(on, true);
        b.mark("shirt", x + 34, cy, 26, ink, b.row_ground(on));
        float room = rw - 62 - 20;
        if (line.worn) {
            const float css = orange ? 24 : 20, said = std::min(b.wide(css, L("Worn"), Say::Bold), 130.0f);
            b.say(x + rw - 20 - said, cy, css, on || orange ? ink : b.look.more, L("Worn"), said + 1, 0, Say::Bold);
            room -= said + 12;
        }
        b.say(x + 62, cy, orange ? 24 : 22, ink, line.name, room, 0, name_face);
    }
    big_scroll(b, x + w - 8, y, step * kShown - 7, first, kShown, count, true);

    // The player: the left half of the DS screen, where its 3D is.
    constexpr float px = 596, pw = 640, ph = 526;
    constexpr float kTop = 8, kHigh = 180, kWide = 132;  // in pixels of the DS
    constexpr float tall = ph - 20, broad = tall * kWide / kHigh;
    big_card(b, px, y, pw, ph);
    float tw = 0, th = 0;
    if (v.scene && SDL_GetTextureSize(v.scene, &tw, &th) && tw > 0 && th > 0) {
        const float dot = th / 192, margin = (tw / dot - 256) / 2;  // a wide picture has more on both sides
        b.dl->AddImage(as_texture_ref(v.scene), b.at(px + 10, y + 10), b.at(px + 10 + broad, y + 10 + tall), ImVec2(margin * dot / tw, kTop / 192),
                       ImVec2((margin + kWide) * dot / tw, (kTop + kHigh) / 192));
    }
    constexpr float words = px + 20 + broad, wide = pw - 20 - broad - 20;
    if (v.line < count) {
        const int used = b.lines(words, y + 40, orange ? 24 : 26, 32, b.look.title, v.lines[size_t(v.line)].name, wide, 3, 0, Say::Bold);
        std::string about = v.about;
        std::replace(about.begin(), about.end(), '\n', ' ');  // the cartridge breaks its lines for a DS screen
        b.lines(words, y + 40 + 32 * float(used) + 8, orange ? 24 : 21, 28, soft, about, wide, 8);
    }

    // Who tries it on.
    constexpr float who = y + ph - 118, side = 44;
    for (int i = 0; i < 2; i++) {
        const float ax = i ? words + wide - side : words, cx = ax + side / 2, cy = who + side / 2, r = i ? 9.0f : -9.0f;
        const bool hover = b.zone(ax, who, side, side, i ? kShirtsPlayerNext : kShirtsPlayerBefore);
        big_place(b, ax, who, side, side, false, true, hover);
        b.dl->AddTriangleFilled(b.at(cx + r, cy), b.at(cx - r, cy - 11), b.at(cx - r, cy + 11), orange ? IM_COL32_WHITE : b.look.title);
    }
    b.say(words + side + 4, who + side / 2, orange ? 24 : 23, orange ? IM_COL32_WHITE : b.look.title, v.player, wide - 2 * side - 8, 0.5f, name_face);
    const char* const kinds[2] = {L("Player"), L("Goalkeeper")};
    for (int i = 0; i < 2; i++) {
        constexpr float half = (wide - 8) / 2;
        const float kx = words + (half + 8) * float(i), ky = who + side + 12;
        const bool on = v.keeper == (i == 1), hover = !on && b.zone(kx, ky, half, side, kShirtsKeeper);
        big_place(b, kx, ky, half, side, on, true, hover);
        b.say(kx + 6, ky + side / 2 - (orange ? 2 : 0), orange ? 24 : 20, orange ? IM_COL32_WHITE : b.row_ink(on, true), kinds[i], half - 12, 0.5f, Say::Bold);
    }
    b.action("b", L("Leave"), kShirtsBack);
    b.action("x", L("Player or goalkeeper"), kShirtsKeeper);
    b.action("a", L("Wear"), kShirtsWear);
    return b.end(v.dark);
}
