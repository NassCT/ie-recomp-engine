// The match shown by the port's own display (native_match.h), drawn over the field at the window's resolution.
// Included by ui.cpp only, after native_kit.h, whose texts, tags, portraits and mouse it uses. In play: the score, the
// clock and, in the lower corners, our player and the one he faces. In a duel or a shot: the same two, larger, with the
// advantage the game gives them, and every command of the choice between them.

namespace {

constexpr ImU32 kHudElement[5] = {rgba(120, 140, 180), rgba(143, 211, 255), rgba(126, 220, 126), rgba(255, 130, 80), rgba(232, 178, 92)};
constexpr ImU32 kHudTp = rgba(110, 224, 130);

const char* hud_element(int element) {
    const char* const names[5] = {"", L("Wind"), L("Wood"), L("Fire"), L("Earth")};
    return names[element >= 1 && element <= 4 ? element : 0];
}

ImU32 hud_ink(int side) { return side == 0 ? kHomeInk : kAwayInk; }

// The dark plate everything stands on, with the side's colour on its outer edge (side < 0: both ends, 2: none).
void hud_plate(ImDrawList* dl, ImVec2 lo, ImVec2 hi, int side, float alpha) {
    const float solid = g_high_contrast ? 1.0f : 0.88f;
    fill(dl, lo, hi, kSkew, rgba(10, 24, 62, solid * alpha), rgba(6, 14, 40, solid * alpha), -1, U(4));
    outline(dl, lo, hi, kSkew, rgba(120, 190, 255, (g_high_contrast ? 0.9f : 0.22f) * alpha), U(1), -1, U(4));
    const float edge = U(5);
    if (side <= 0) fill(dl, lo, ImVec2(lo.x + edge, hi.y), kSkew, faded(kHomeInk, alpha), faded(kHomeInk, alpha), (lo.y + hi.y) / 2, 0);
    if (side == 1 || side < 0) fill(dl, ImVec2(hi.x - edge, lo.y), hi, kSkew, faded(kAwayInk, alpha), faded(kAwayInk, alpha), (lo.y + hi.y) / 2, 0);
}

void hud_ball(ImDrawList* dl, ImVec2 c, float r, float alpha) {
    dl->AddCircleFilled(c, r, faded(IM_COL32_WHITE, alpha));
    dl->AddNgonFilled(c, r * 0.46f, faded(kKitDark, alpha), 5);
    dl->AddCircle(c, r, faded(kKitDark, alpha), 0, U(1));
}

void hud_score(ImDrawList* dl, const MatchView& v, const HudPlan& p) {
    const float cx = (p.x0 + p.x1) / 2, h = U(42), cy = p.y0 + h / 2;
    const float clock_w = U(92), score_w = U(44);
    float name_w = U(70);
    for (const std::string& t : v.team) name_w = std::max(name_w, text_size(g_fonts.label, 17, t.c_str()).x);
    name_w = std::min(name_w, U(200));
    const float half = clock_w / 2 + score_w + name_w + U(30);
    hud_plate(dl, ImVec2(cx - half, p.y0), ImVec2(cx + half, p.y0 + h), -1, 1);
    for (int side = 0; side < 2; side++) {
        const float dir = side ? 1.0f : -1.0f;
        const float sx = cx + dir * (clock_w / 2 + score_w / 2);
        const ImVec2 lo(sx - score_w / 2, p.y0 + U(4)), hi(sx + score_w / 2, p.y0 + h - U(4));
        fill(dl, lo, hi, kSkew, faded(hud_ink(side), 0.30f), faded(hud_ink(side), 0.30f), cy, U(2));
        char score[8];
        std::snprintf(score, sizeof score, "%d", v.score[side]);
        kit_text(dl, g_fonts.heavy, 26, lo.x, cy, IM_COL32_WHITE, score, score_w, 0.5f);
        const float nx = side ? cx + clock_w / 2 + score_w + U(12) : cx - clock_w / 2 - score_w - U(12) - name_w;
        kit_text(dl, g_fonts.label, 17, nx, cy, IM_COL32_WHITE, v.team[side].c_str(), name_w, side ? 0.0f : 1.0f);
    }
    for (int side = 0; side < 2; side++) {  // under the name of the team that burns
        if (!v.burning[side]) continue;
        const char* what = L("Burning phase");
        const float w = std::min(name_w + U(20), text_size(g_fonts.label, 13, what).x + U(20));
        const float x = side ? cx + half - w - U(8) : cx - half + U(8);
        kit_tag(dl, x, p.y0 + h + U(13), w, 13, kOrange, what);
    }
    char clock[16];
    std::snprintf(clock, sizeof clock, "%02d:%02d", v.seconds / 60, v.seconds % 60);
    const char* half_name = v.countdown ? L("TIME LEFT") : v.half == 1 ? L("1ST HALF") : v.half == 2 ? L("2ND HALF") : "";
    const bool two = half_name[0] != 0;
    kit_text(dl, g_fonts.heavy, 21, cx - clock_w / 2 + U(4), two ? cy + U(6) : cy, v.countdown ? kYellow : IM_COL32_WHITE, clock,
              clock_w - U(8), 0.5f);
    if (two) kit_text(dl, g_fonts.label, 10.5f, cx - clock_w / 2 + U(6), cy - U(13), kIconBlue, half_name, clock_w - U(12), 0.5f);
}

// FP or TP: its letters, the bar, the number.
void hud_gauge(ImDrawList* dl, float x, float cy, float w, float css, const char* label, int now, int most, ImU32 col, float alpha) {
    char text[16];
    std::snprintf(text, sizeof text, "%d", now);
    const float label_w = U(css * 1.75f), number_w = U(css * 2.5f);
    kit_text(dl, g_fonts.label, css * 0.86f, x, cy, faded(col, alpha), label, label_w);
    const ImVec2 lo(x + label_w, cy - U(css * 0.22f)), hi(x + w - number_w, cy + U(css * 0.22f));
    if (hi.x > lo.x + U(8)) {
        fill(dl, lo, hi, kSkew, rgba(255, 255, 255, 0.14f * alpha), rgba(255, 255, 255, 0.14f * alpha));
        if (now > 0 && most > 0)
            fill(dl, lo, ImVec2(lo.x + (hi.x - lo.x) * std::clamp(float(now) / float(most), 0.03f, 1.0f), hi.y), kSkew, faded(col, alpha), faded(col, alpha));
    }
    kit_text(dl, g_fonts.heavy, css, x + w - number_w, cy, faded(IM_COL32_WHITE, alpha), text, number_w, 1);
}

// A player on his plate: the face at the outer end, then the name, the element, FP and TP.
void hud_card(ImDrawList* dl, SDL_Renderer* renderer, const MatchFighter& f, int side, ImVec2 lo, ImVec2 hi, bool large, float alpha) {
    hud_plate(dl, lo, hi, side, alpha);
    const float h = hi.y - lo.y, w = hi.x - lo.x, face = h + U(large ? 14 : 6);
    const float fx = side ? hi.x - face - U(8) : lo.x + U(8);
    if (SDL_Texture* t = kit_picture(renderer, f.face)) {
        // Both look towards the middle.
        const ImVec2 u0(side ? 1.0f : 0.0f, 0), u1(side ? 0.0f : 1.0f, 1);
        dl->AddImage(as_texture_ref(t), ImVec2(fx, hi.y - face - U(2)), ImVec2(fx + face, hi.y - U(2)), u0, u1, faded(IM_COL32_WHITE, alpha));
    }
    const float x = side ? lo.x + U(18) : lo.x + face + U(14), room = w - face - U(large ? 34 : 30);
    const float css = large ? 21 : 16, y0 = lo.y + h * (large ? 0.20f : 0.24f);
    const float mark = f.ball ? U(css * 1.1f) : 0;
    const float used = kit_text(dl, g_fonts.heavy, css, x, y0, faded(IM_COL32_WHITE, alpha), f.name.c_str(), room - mark);
    if (f.ball) hud_ball(dl, ImVec2(x + std::min(used, room - mark) + U(css * 0.62f), y0), U(css * 0.36f), alpha);
    const int element = f.element >= 1 && f.element <= 4 ? f.element : 0;
    if (large) {
        const float y = lo.y + h * 0.445f;
        float at = x;
        if (element) {
            const float tag = std::min(room * 0.5f, text_size(g_fonts.label, 12.5f, hud_element(element)).x + U(16));
            kit_tag(dl, at, y, tag, 12.5f, faded(kHudElement[element], alpha), hud_element(element));
            at += tag + U(8);
        }
        if (f.strong) kit_text(dl, g_fonts.label, 12.5f, at, y, faded(kYellow, alpha), L("Stronger element"), x + room - at);
        hud_gauge(dl, x, lo.y + h * 0.67f, room, 15, L("FP"), f.fp, f.fp_max, kYellow, alpha);
        hud_gauge(dl, x, lo.y + h * 0.86f, room, 15, L("TP"), f.tp, f.tp_max, kHudTp, alpha);
    } else {
        if (element) dl->AddCircleFilled(ImVec2(x + room - U(5), y0), U(5), faded(kHudElement[element], alpha));
        const float half = (room - U(10)) / 2, y = lo.y + h * 0.70f;
        hud_gauge(dl, x, y, half, 13.5f, L("FP"), f.fp, f.fp_max, kYellow, alpha);
        hud_gauge(dl, x + half + U(10), y, half, 13.5f, L("TP"), f.tp, f.tp_max, kHudTp, alpha);
    }
}

const char* hud_bar(MatchBar bar) {
    switch (bar) {
        case MatchBar::Energy: return L("Not enough TP");
        case MatchBar::Partners: return L("Partners not available");
        case MatchBar::Keeper: return L("Keeper in the box");
        case MatchBar::NotNow: return L("Not possible now");
        default: return "";
    }
}

const char* hud_title(MatchScene scene) {
    switch (scene) {
        case MatchScene::Take: return L("Take the ball!");
        case MatchScene::Keep: return L("Get past the rival!");
        case MatchScene::Shoot: return L("Shoot!");
        case MatchScene::Block: return L("Block the shot!");
        case MatchScene::Save: return L("Save the shot!");
        default: return "";
    }
}

void hud_command(ImDrawList* dl, const MatchCommand& c, ImVec2 lo, ImVec2 hi, bool focus, const std::function<float(float, float)>& key) {
    const float cy = (lo.y + hi.y) / 2;
    const bool barred = c.bar != MatchBar::None;
    const bool hover = kit_zone(lo, hi, c.area);
    const ImU32 kind = kKitKind[std::clamp(c.kind, 0, 5)];
    if (focus) fill(dl, lo, hi, kSkew, barred ? rgba(60, 74, 110) : kOnLeft, barred ? rgba(70, 84, 122) : kOnRight, -1, U(3));
    else fill(dl, lo, hi, kSkew, rgba(10, 24, 62, g_high_contrast ? 1.0f : 0.90f), rgba(8, 18, 50, g_high_contrast ? 1.0f : 0.90f), -1, U(3));
    if (hover && !focus) fill(dl, lo, hi, kSkew, rgba(120, 190, 255, 0.18f), rgba(120, 190, 255, 0.18f), -1, U(3));
    outline(dl, lo, hi, kSkew, focus ? kYellow : rgba(120, 190, 255, hover ? 0.6f : 0.25f), U(focus ? 2 : 1), -1, U(3));
    const float ink = barred ? 0.5f : 1.0f;
    fill(dl, ImVec2(lo.x + U(8), lo.y + U(7)), ImVec2(lo.x + U(13), hi.y - U(7)), kSkew, faded(kind, ink), faded(kind, ink), cy);
    float x = lo.x + U(24), right = hi.x - U(14);
    if (focus) right -= key(right, cy);
    if (c.cost > 0) {
        char cost[24];
        std::snprintf(cost, sizeof cost, "%d", c.cost);
        const float w = text_size(g_fonts.heavy, 17, cost).x, l = text_size(g_fonts.label, 12, L("TP")).x;
        kit_text(dl, g_fonts.heavy, 17, right - w, cy, faded(IM_COL32_WHITE, ink), cost, w);
        kit_text(dl, g_fonts.label, 12, right - w - l - U(5), cy + U(1), faded(kHudTp, ink), L("TP"), l);
        right -= w + l + U(15);
    }
    if (c.element >= 1 && c.element <= 4) {
        dl->AddCircleFilled(ImVec2(x + U(5), cy), U(5), faded(kHudElement[c.element], ink));
        x += U(18);
    }
    const float line = barred ? cy - U(8) : cy;  // why it cannot be taken goes under its name
    if (barred) kit_text(dl, g_fonts.label, 12.5f, x, cy + U(11), kOrange, hud_bar(c.bar), right - x);
    char grown[24] = "";
    if (c.level > 0) std::snprintf(grown, sizeof grown, "%s%d", L("Lv."), c.level);
    const float gw = grown[0] ? text_size(g_fonts.label, 12.5f, grown).x + U(8) : 0;
    const float used = kit_text(dl, g_fonts.bold, barred ? 16 : 18, x, line, faded(IM_COL32_WHITE, ink), c.name.c_str(), right - x - gw);
    if (gw > 0) kit_text(dl, g_fonts.label, 12.5f, x + std::min(used, right - x - gw) + U(7), line + U(1), faded(kYellow, ink), grown, gw);
}

}  // namespace

int match_hud(Config& config, SDL_Renderer* renderer, const MatchView& v, const MatchPlace& at, const PageMouse& mouse) {
    if (!g_session.config) g_session.config = &config;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const float saved_u = g_u;
    g_kit.mouse = mouse;
    g_kit.clicked = -1;
    if (g_kit.pictures.size() > 160) native_kit_forget();  // before drawing, never between that and the frame
    const HudPlan p = hud_plan(at.x, at.y, at.w, at.h);
    g_u = p.unit * std::clamp(g_ui_scale, 0.85f, 1.15f);
    hud_score(dl, v, p);
    if (v.scene == MatchScene::Play) {
        // Two small plates in the lower corners, faint while the ball goes behind them.
        const float w = std::min(p.card_w, U(300)), h = U(58);
        for (int side = 0; side < 2; side++) {
            if (v.side[side].empty()) continue;
            const ImVec2 lo(side ? p.x1 - w : p.x0, p.y1 - h), hi(lo.x + w, p.y1);
            const float near = U(26);
            const bool behind = v.ball_seen && v.ball_x > lo.x - near && v.ball_x < hi.x + near && v.ball_y > lo.y - near;
            hud_card(dl, renderer, v.side[side][0], side, lo, hi, false, behind ? 0.25f : 1.0f);
        }
        g_u = saved_u;
        return g_kit.clicked;
    }
    const float card_h = U(116), bottom = v.boxes ? p.above : p.y1;
    for (int side = 0; side < 2; side++) {
        const float x = side ? p.x1 - p.card_w : p.x0;
        float y = bottom - card_h;
        for (size_t i = 0; i < v.side[side].size(); i++) {
            const bool first = i == 0;
            const float h = first ? card_h : U(54);
            if (!first) y -= h + U(8);
            hud_card(dl, renderer, v.side[side][i], side, ImVec2(x, y), ImVec2(x + p.card_w, y + h), first, 1);
            if (first && v.advantage) {  // the game's own total, on a tab above the player it is for
                y -= U(44);
                const float w = p.card_w * 0.62f, tx = side ? x + U(34) : x + p.card_w - w - U(6);  // clear of the commands
                const ImVec2 lo(tx, y + U(4)), hi(tx + w, y + U(40));
                hud_plate(dl, lo, hi, side, 1);
                char total[16];
                std::snprintf(total, sizeof total, "%d", v.total[side]);
                const float tw = text_size(g_fonts.heavy, 29, total).x;
                const float cy = (lo.y + hi.y) / 2, nx = side ? lo.x + U(16) : hi.x - U(16) - tw;
                kit_text(dl, g_fonts.heavy, 29, nx, cy, hud_ink(side), total, tw);
                const float lx = side ? nx + tw + U(10) : lo.x + U(14), room = side ? hi.x - U(14) - lx : nx - U(10) - lx;
                kit_text(dl, g_fonts.label, 13.5f, lx, cy, kSkInk, L("Advantage"), room, side ? 0.0f : 1.0f);
            }
        }
    }
    if (v.choosing) {
        const int n = int(v.commands.size()), rows = (n + 1) / 2;
        const float gap = U(8), h = U(42), title = U(30);
        const float w = p.middle_x1 - p.middle_x0, col = (w - gap) / 2;
        const float top = p.y1 - float(rows) * (h + gap) + gap;
        const bool gamepad = gamepad_used_last();
        const Family family = family_of(connected_pad());
        auto key = [&](float right, float cy) {  // the player's own key for A, its width and the space before it
            const std::vector<std::string> bound = list_items(get(binding_section(gamepad), "a"));
            if (bound.empty()) return 0.0f;
            const InputView view = input_view(bound.front(), gamepad, family);
            const float kw = view_width(view);
            draw_view(dl, right - kw, cy, view, family, kSkInk);
            return kw + U(10);
        };
        const char* what = hud_title(v.scene);
        const float tw = std::min(w, text_size(g_fonts.heavy, 21, what).x + U(44)), cx = (p.middle_x0 + p.middle_x1) / 2;
        const float ty = top - U(12) - title / 2;
        hud_plate(dl, ImVec2(cx - tw / 2, ty - title / 2), ImVec2(cx + tw / 2, ty + title / 2), 2, 1);
        kit_text(dl, g_fonts.heavy, 21, cx - tw / 2 + U(14), ty, IM_COL32_WHITE, what, tw - U(28), 0.5f);
        for (int i = 0; i < n; i++) {
            const float y = top + float(i / 2) * (h + gap);
            // The lines follow the slant of the two players' plates, so the space on both sides stays the same.
            const float lean = kSkew * (p.y1 - card_h / 2 - (y + h / 2));
            const float x = p.middle_x0 + lean + float(i % 2) * (col + gap);
            hud_command(dl, v.commands[size_t(i)], ImVec2(x, y), ImVec2(x + col, y + h), v.commands[size_t(i)].area == v.focus, key);
        }
    }
    g_u = saved_u;
    return g_kit.clicked;
}
