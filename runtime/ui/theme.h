// The look of the game's screens drawn by us (« fusion », docs/design/interfaces of the project's repository): the only
// place for their colours, corners and slant, and for how a chosen line is drawn, so that a change of style is a change of
// this file. Sizes are in units of a 720 lines high window. Included by ui.cpp only.

namespace {

struct Theme {
    ImU32 ground = rgba(5, 11, 30);
    float veil_below = 0.6f;
    float veil[3] = {0.93f, 0.70f, 0.80f};  // the ground over the game's picture: on the left, at 60 %, on the right
    ImU32 panel_top = rgba(12, 28, 72, 0.95f), panel_bottom = rgba(6, 14, 40, 0.97f);
    ImU32 plate_top = rgba(21, 44, 105), plate_bottom = rgba(10, 24, 62), edge = rgba(120, 190, 255, 0.3f);
    ImU32 on = rgba(255, 211, 77), on_edge = IM_COL32_WHITE, on_ink = rgba(10, 26, 66), on_soft = rgba(77, 58, 0);
    ImU32 off = rgba(10, 18, 48), off_ink = rgba(116, 134, 179);
    ImU32 title = IM_COL32_WHITE, ink = rgba(234, 241, 255), soft = rgba(159, 180, 220), accent = rgba(255, 211, 77);
    ImU32 action_top = rgba(255, 174, 46), action_bottom = rgba(255, 122, 20), action_side = rgba(184, 74, 0);
    ImU32 face_top = rgba(236, 153, 30), face_bottom = rgba(168, 92, 12);  // behind the face of who speaks
    ImU32 band = rgba(120, 190, 255, 0.1f), on_band = rgba(10, 26, 66), hover = rgba(120, 190, 255, 0.18f);
    ImU32 shadow = rgba(0, 0, 0, 0.4f);
    ImU32 set = rgba(32, 92, 232), unset = rgba(120, 190, 255, 0.14f), level = rgba(58, 208, 255);  // of a setting: its choice, the others, a bar
    ImU32 leave = rgba(104, 24, 36);  // what ends the game
    ImU32 light = rgba(20, 52, 140, 0.55f);  // far back on the ground, where nothing of the game shows
    ImU32 element[5] = {rgba(60, 76, 120), rgba(30, 167, 236), rgba(47, 174, 75), rgba(241, 81, 44), rgba(217, 148, 42)};  // none, wind, wood, fire, earth
    ImU32 fp = rgba(255, 210, 30), tp = rgba(61, 220, 106), gauge = rgba(255, 255, 255, 0.2f);
    ImU32 more = rgba(109, 255, 140), less = rgba(255, 156, 146), more_ground = rgba(17, 129, 60), less_ground = rgba(192, 42, 36);
    ImU32 same = rgba(70, 86, 128);
    ImU32 grass[2] = {rgba(10, 98, 50), rgba(8, 86, 44)}, chalk = rgba(255, 255, 255, 0.55f), rule = rgba(58, 208, 255, 0.55f);
    float round_player = 5;
    float round_dialogue = 14, round_panel = 12, round_line = 10, round_button = 8;
    float lean = 0;       // of plates and lines
    float tab_lean = 12;  // of the right side of a name's tab
};
constexpr Theme kTheme;

// The display of a match (match_hud.h) has more colours than a page: the elements over the grass, the two teams, the gauges.
constexpr ImU32 kHudElement[5] = {rgba(116, 132, 180), rgba(36, 166, 232), rgba(47, 174, 75), rgba(240, 72, 38), rgba(214, 148, 46)};
constexpr ImU32 kHudSide[5][2] = {{rgba(96, 112, 164), rgba(38, 50, 92)}, {rgba(20, 150, 240), rgba(8, 70, 190)},  // at the end, near the commands
                                  {rgba(36, 170, 70), rgba(8, 96, 44)}, {rgba(255, 96, 40), rgba(205, 34, 20)}, {rgba(236, 156, 34), rgba(160, 88, 10)}};
constexpr ImU32 kHudTeam[2][2] = {{rgba(18, 49, 127), rgba(10, 26, 74)}, {rgba(118, 26, 30), rgba(56, 12, 18)}};  // from the top down
constexpr ImU32 kHudPull[2] = {rgba(21, 87, 224), rgba(216, 52, 31)};
constexpr ImU32 kHudDot[2] = {rgba(255, 210, 30), rgba(255, 74, 58)};
constexpr ImU32 kHudFp = rgba(255, 210, 30), kHudTp = rgba(110, 236, 130), kHudLow = rgba(255, 74, 46), kHudFlame = rgba(255, 138, 30);
constexpr ImU32 kHudWhy = rgba(255, 156, 146);
constexpr ImU32 kHudBurn[2] = {rgba(214, 92, 14), rgba(120, 34, 8)};  // the plate of a team that burns
constexpr ImU32 kHudGrass = rgba(38, 132, 62), kHudUnder = rgba(0, 0, 0, 0.6f), kHudBand = rgba(14, 30, 78);
constexpr ImU32 kHudWrong[2] = {rgba(190, 40, 28), rgba(120, 18, 20)}, kHudBarred = rgba(163, 32, 13);
constexpr ImU32 kHudShout[6] = {rgba(200, 36, 30), rgba(200, 36, 30), rgba(240, 122, 20), rgba(28, 120, 224), rgba(255, 211, 77), rgba(30, 150, 74)};  // MatchShout::What
constexpr ImU32 kHudKick[2] = {rgba(150, 26, 40), rgba(30, 150, 78)}, kHudNoKick = rgba(6, 14, 38);  // missed, scored; still to come
constexpr ImU32 kHudGoal = rgba(8, 20, 56, 0.93f), kHudNet = rgba(255, 255, 255, 0.10f);                    // where to shoot
constexpr ImU32 kHudZone = rgba(70, 120, 230, 0.34f), kHudZoneEdge = rgba(255, 255, 255, 0.45f);

void theme_box(ImDrawList* dl, ImVec2 lo, ImVec2 hi, float round, ImU32 top, ImU32 bottom, ImU32 edge, float width) {
    const int first = dl->VtxBuffer.Size;
    slanted_path(dl, lo, hi, kTheme.lean, -1, U(round), ImDrawFlags_RoundCornersAll);
    dl->PathFillConvex(top);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(lo.x, hi.y), top | IM_COL32_A_MASK, bottom | IM_COL32_A_MASK);
    outline(dl, lo, hi, kTheme.lean, edge, U(width), -1, U(round));
}

// The ground of a frame, and that of a line, a card or an answer in its state.
void theme_panel(ImDrawList* dl, ImVec2 lo, ImVec2 hi, float round = kTheme.round_panel) {
    glow(dl, lo, hi, kTheme.lean, kTheme.shadow, U(14), U(4), U(round));
    theme_box(dl, lo, hi, round, kTheme.panel_top, kTheme.panel_bottom, kTheme.edge, 1);
}
enum class Plate { Normal, Hover, Off, Chosen };
void theme_plate(ImDrawList* dl, ImVec2 lo, ImVec2 hi, Plate state, float round = kTheme.round_line) {
    if (state == Plate::Chosen) {
        const float out = U(1.5f);
        theme_box(dl, ImVec2(lo.x - out, lo.y - out), ImVec2(hi.x + out, hi.y + out), round + 1.5f, kTheme.on, kTheme.on, kTheme.on_edge, 3);
    } else if (state == Plate::Off) {
        theme_box(dl, lo, hi, round, kTheme.off, kTheme.off, kTheme.edge, 1);
    } else {
        theme_box(dl, lo, hi, round, kTheme.plate_top, kTheme.plate_bottom, kTheme.edge, 1);
        if (state == Plate::Hover) fill(dl, lo, hi, kTheme.lean, kTheme.hover, kTheme.hover, -1, U(round));
    }
}

// Behind a page with nothing of the game under it.
void theme_ground(ImDrawList* dl, ImVec2 size) {
    dl->AddRectFilled(ImVec2(0, 0), size, kTheme.ground);
    dl->AddRectFilledMultiColor(ImVec2(size.x * 0.3f, 0), ImVec2(size.x, size.y * 0.7f), faded(kTheme.light, 0.1f), kTheme.light, faded(kTheme.light, 0), faded(kTheme.light, 0));
}

// Over the game's picture, behind a page that lets it show.
void theme_veil(ImDrawList* dl, ImVec2 size) {
    const float middle = std::floor(size.x * 0.6f);
    const ImU32 a = faded(kTheme.ground, kTheme.veil[0]), b = faded(kTheme.ground, kTheme.veil[1]), c = faded(kTheme.ground, kTheme.veil[2]);
    dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(middle, size.y), a, b, b, a);
    dl->AddRectFilledMultiColor(ImVec2(middle, 0), size, b, c, c, b);
    // Darker below, where a dialogue of the game would still be read.
    const ImU32 none = faded(kTheme.ground, 0), more = faded(kTheme.ground, kTheme.veil_below);
    dl->AddRectFilledMultiColor(ImVec2(0, std::floor(size.y * 0.45f)), size, none, none, more, more);
}

}  // namespace
