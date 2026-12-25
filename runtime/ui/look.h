// What [video] theme changes beyond the game's own pages: the colours the two themes share, the letters of the game, and
// the shapes of the pause menu in them. Included by ui.cpp only, inside
// its own part, after the slanted shapes; themes.h draws the pages.

// --- Orange: the DS screens' colours. White: a light page with cards. ---
constexpr ImU32 kSea = rgba(49, 156, 181), kSeaLine = rgba(132, 224, 248);
constexpr ImU32 kDsBlue = rgba(41, 74, 140), kDsBlueLine = rgba(90, 148, 214), kDsBand = rgba(28, 47, 99), kDsNavy = rgba(24, 33, 90);
constexpr ImU32 kDsRow = rgba(222, 82, 0), kDsChosen = rgba(255, 140, 28), kDsRowLine = rgba(107, 49, 8), kDsTitle = rgba(247, 165, 16);
constexpr ImU32 kDsBlack = rgba(24, 24, 24), kDsEdge = rgba(231, 231, 231);
constexpr ImU32 kNight = rgba(23, 35, 58), kBar[2] = {rgba(13, 139, 255), rgba(10, 73, 207)}, kSun = rgba(255, 180, 0);
constexpr ImU32 kPaleEdge = rgba(195, 207, 220), kPaleShade = rgba(142, 165, 191);

// The page's ground and its bar of `bar` pixels on top; `sx`, `sy`: where a sheet of 1280 x 720 scaled by `s` starts in it.
void theme_page(ImDrawList* dl, ImVec2 size, bool orange, float s, float sx, float sy) {
    const auto down = [&](float y) { return std::floor(sy + y * s + 0.5f); };
    if (orange) {
        dl->AddRectFilled(ImVec2(0, 0), size, kSea);
        dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(size.x, down(60)), rgba(41, 41, 90), rgba(49, 88, 165), rgba(49, 88, 165), rgba(41, 41, 90));
        dl->AddRectFilled(ImVec2(0, down(56)), ImVec2(size.x, down(60)), rgba(74, 132, 214));
        dl->AddRectFilled(ImVec2(0, down(60)), ImVec2(size.x, down(64)), kDsNavy);
        const float m = 14 * s, t = std::max(1.0f, std::floor(4 * s + 0.5f));
        const ImVec2 a(std::floor(m), down(74)), b(std::floor(size.x - m), std::floor(size.y - 12 * s));
        dl->AddRectFilled(a, ImVec2(b.x, a.y + t), kSeaLine), dl->AddRectFilled(ImVec2(a.x, b.y - t), b, kSeaLine);
        dl->AddRectFilled(a, ImVec2(a.x + t, b.y), kSeaLine), dl->AddRectFilled(ImVec2(b.x - t, a.y), b, kSeaLine);
        return;
    }
    const auto at = [&](float x, float y) { return ImVec2(std::floor(sx + x * s + 0.5f), down(y)); };
    dl->AddRectFilledMultiColor(ImVec2(0, 0), size, rgba(226, 234, 242), rgba(214, 225, 235), rgba(188, 205, 221), rgba(204, 217, 229));
    dl->AddCircleFilled(at(1000, -120), 560 * s, rgba(255, 255, 255, 0.6f), 96);
    const float y1 = down(76);
    dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(size.x, y1), kBar[0], kBar[1], kBar[1], kBar[0]);
    dl->AddRectFilled(ImVec2(0, y1), ImVec2(size.x, y1 + std::ceil(3 * s)), rgba(8, 58, 159, 0.4f));
    const float top = -sy / std::max(s, 0.01f), h = 76 - top, lean = 28 * h / 76;
    const ImVec2 sun[4] = {ImVec2(0, 0), at(90 + lean, top), at(90, 76), ImVec2(0, y1)};
    dl->AddConvexPolyFilled(sun, 4, kSun);
    for (int i = 0; i < 3; i++) {
        const float x = 100 + 13 * float(i);
        const ImVec2 stripe[4] = {at(x + lean, top), at(x + lean + 5, top), at(x + 5, 76), at(x, 76)};
        dl->AddConvexPolyFilled(stripe, 4, rgba(255, 255, 255, 0.8f));
    }
}

// --- The pause menu in a theme ---
struct PauseLook {
    PageTheme theme;
    ImU32 ink, mute, line, title;              // words, quieter ones, the line under a setting, a group's name
    ImU32 field, field_edge, field_lit;        // a closed list, a switch that is off, the bar of a value
    ImU32 on, on_edge, focus;                  // what is chosen or on, the cursor of the arrows
    ImU32 popup, popup_edge, hover, card;      // an open list, the line under the mouse, a card inside a panel
};
constexpr PauseLook kPauseLooks[2] = {
    {PageTheme::Orange, IM_COL32_WHITE, rgba(190, 217, 250), rgba(90, 148, 214, 0.6f), rgba(255, 181, 49), kDsNavy, rgba(132, 180, 236), IM_COL32_WHITE,
     rgba(240, 112, 8), IM_COL32_WHITE, rgba(255, 240, 90), kDsNavy, kDsEdge, rgba(255, 255, 255, 0.16f), kDsBand},
    {PageTheme::White, rgba(38, 55, 77), rgba(88, 104, 126), rgba(214, 223, 232), rgba(10, 95, 226), rgba(236, 241, 247), rgba(172, 188, 207), rgba(10, 95, 226),
     rgba(10, 95, 226), rgba(10, 73, 207), rgba(255, 150, 0), IM_COL32_WHITE, rgba(172, 188, 207), rgba(10, 95, 226, 0.12f), rgba(236, 241, 247)}};

// A frame of `t` pixels just inside lo, hi, with square corners.
void square_frame(ImDrawList* dl, ImVec2 lo, ImVec2 hi, float t, ImU32 col) {
    dl->AddRectFilled(lo, ImVec2(hi.x, lo.y + t), col), dl->AddRectFilled(ImVec2(lo.x, hi.y - t), hi, col);
    dl->AddRectFilled(ImVec2(lo.x, lo.y + t), ImVec2(lo.x + t, hi.y - t), col), dl->AddRectFilled(ImVec2(hi.x - t, lo.y + t), ImVec2(hi.x, hi.y - t), col);
}
float dot_px(float css) { return std::max(1.0f, std::floor(U(css) + 0.5f)); }
bool orange_look() { return g_look && g_look->theme == PageTheme::Orange; }

// A panel over the ground: the DS's blue sheet, or a white card.
void look_panel(ImDrawList* dl, ImVec2 lo, ImVec2 hi) {
    if (orange_look()) {
        const float a = dot_px(3), b = a + dot_px(3);
        dl->AddRectFilled(ImVec2(lo.x - a, lo.y - a), ImVec2(hi.x + a, hi.y + a), rgba(16, 56, 64));
        dl->AddRectFilled(lo, hi, kDsBlueLine);
        dl->AddRectFilled(ImVec2(lo.x + b - a, lo.y + b - a), ImVec2(hi.x - b + a, hi.y - b + a), kDsBlue);
        return;
    }
    dl->AddRectFilled(ImVec2(lo.x, lo.y + U(4)), ImVec2(hi.x, hi.y + U(4)), kPaleShade, U(12));
    dl->AddRectFilled(lo, hi, rgba(250, 252, 254), U(12));
    dl->AddRect(lo, hi, kPaleEdge, U(12), 0, dot_px(1));
}

// The box of the DS's menus, behind its orange lines.
void look_list(ImDrawList* dl, ImVec2 lo, ImVec2 hi) {
    if (!orange_look()) return;
    const float t = dot_px(3);
    dl->AddRectFilled(ImVec2(lo.x - 2 * t, lo.y - 2 * t), ImVec2(hi.x + 2 * t, hi.y + 2 * t), kDsBlack);
    dl->AddRectFilled(ImVec2(lo.x - t, lo.y - t), ImVec2(hi.x + t, hi.y + t), kDsEdge);
    dl->AddRectFilled(lo, hi, kDsBlack);
}

// A line of the menu on the left.
void look_row(ImDrawList* dl, ImVec2 lo, ImVec2 hi, bool chosen, bool lit) {
    if (orange_look()) {
        dl->AddRectFilled(lo, hi, chosen || lit ? kDsChosen : kDsRow);
        dl->AddRectFilled(ImVec2(lo.x, hi.y - dot_px(3)), hi, kDsRowLine);
        if (chosen) square_frame(dl, lo, hi, dot_px(3), IM_COL32_WHITE);
        return;
    }
    const float lean = U(7);
    const ImVec2 quad[4] = {ImVec2(lo.x + lean, lo.y), ImVec2(hi.x, lo.y), ImVec2(hi.x - lean, hi.y), ImVec2(lo.x, hi.y)};
    const ImU32 from = chosen ? rgba(10, 108, 240) : IM_COL32_WHITE, to = chosen ? rgba(10, 79, 214) : lit ? rgba(210, 226, 246) : rgba(241, 244, 248);
    const int first = dl->VtxBuffer.Size;
    dl->AddConvexPolyFilled(quad, 4, from);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(hi.x, lo.y), from, to);
}

// A button: the DS's dark key with its white edge, or a small card.
enum class Pill { Rest, On, Red, Main };
void look_pill(ImDrawList* dl, ImVec2 lo, ImVec2 hi, Pill kind, bool lit, float alpha) {
    if (orange_look()) {
        const float t = dot_px(2.2f), r = std::min(U(9), (hi.y - lo.y) / 3);
        const ImU32 in = kind == Pill::On || kind == Pill::Main ? lit ? rgba(255, 164, 70) : kDsChosen : kind == Pill::Red ? lit ? rgba(214, 60, 44) : rgba(176, 36, 28)
                         : lit ? rgba(92, 92, 92) : rgba(57, 57, 57);
        dl->AddRectFilled(ImVec2(lo.x - t, lo.y - t), ImVec2(hi.x + t, hi.y + t), faded(kDsBlack, alpha), r + t);
        dl->AddRectFilled(lo, hi, faded(kDsEdge, alpha), r);
        dl->AddRectFilled(ImVec2(lo.x + t, lo.y + t), ImVec2(hi.x - t, hi.y - t), in, std::max(0.0f, r - t));
        return;
    }
    const float r = U(6);
    if (kind == Pill::Main) {
        const float lean = U(10);
        const ImVec2 quad[4] = {ImVec2(lo.x + lean, lo.y), ImVec2(hi.x, lo.y), ImVec2(hi.x - lean, hi.y), ImVec2(lo.x, hi.y)};
        dl->AddConvexPolyFilled(quad, 4, lit ? rgba(255, 200, 60) : kSun);
        return;
    }
    if (kind == Pill::On) {
        const int first = dl->VtxBuffer.Size;
        dl->AddRectFilled(lo, hi, faded(rgba(10, 108, 240), alpha), r);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(lo.x, hi.y), rgba(13, 122, 250), rgba(10, 79, 214));
        return;
    }
    dl->AddRectFilled(lo, hi, faded(kind == Pill::Red ? lit ? rgba(255, 226, 222) : rgba(253, 240, 238) : lit ? rgba(222, 235, 252) : IM_COL32_WHITE, alpha), r);
    dl->AddRect(lo, hi, faded(kind == Pill::Red ? rgba(222, 120, 112) : lit ? rgba(10, 95, 226) : rgba(172, 188, 207), alpha), r, 0, dot_px(1));
}

// A field: a closed list, a switch, the bar of a value.
void look_field(ImDrawList* dl, ImVec2 lo, ImVec2 hi, bool on, bool lit, float alpha, float round) {
    const ImU32 in = faded(on ? g_look->on : g_look->field, alpha), edge = faded(on ? g_look->on_edge : lit ? g_look->field_lit : g_look->field_edge, alpha);
    if (orange_look()) {
        dl->AddRectFilled(lo, hi, in);
        square_frame(dl, lo, hi, dot_px(1.6f), edge);
    } else {
        dl->AddRectFilled(lo, hi, in, round);
        dl->AddRect(lo, hi, edge, round, 0, dot_px(1));
    }
}
