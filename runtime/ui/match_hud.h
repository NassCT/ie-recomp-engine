// The match shown by the port's own display (native_match.h), drawn over the field at the window's resolution, in the
// colours of theme.h. Included by ui.cpp only, after native_kit.h and team_page.h. In play: the score with what is left
// of each team's burning phase, a small map, ours who are tired and, in the lower corners, our player and the one he
// faces. In a duel or a shot: a band at the bottom, the two players at its ends, the advantage the game gives them as a
// bar they pull, and every command of the choice between them.

namespace {

constexpr int kHudFlames = 7;

int hud_element(int element) { return element >= 1 && element <= 4 ? element : 0; }

// Four corners, clockwise from the top left, shaded from one end to the other.
void hud_quad(ImDrawList* dl, const ImVec2 (&at)[4], ImU32 from, ImU32 to, bool down) {
    const int first = dl->VtxBuffer.Size;
    dl->AddConvexPolyFilled(at, 4, from);
    if (from == to) return;
    const ImVec2 end = down ? ImVec2(at[0].x, at[2].y) : ImVec2(at[1].x, at[0].y);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, at[0], end, from, to);
}

void hud_ball(ImDrawList* dl, ImVec2 c, float r, float alpha) {
    dl->AddCircleFilled(c, r, faded(IM_COL32_WHITE, alpha));
    dl->AddNgonFilled(c, r * 0.46f, faded(kKitDark, alpha), 5);
    dl->AddCircle(c, r, faded(kKitDark, alpha), 0, U(1));
}

void hud_score(ImDrawList* dl, const MatchView& v, float cx, float y) {
    const float h = U(62), clock = U(46), score = U(46), wide = U(198), cut = U(14);
    glow(dl, ImVec2(cx - clock - score - wide, y), ImVec2(cx + clock + score + wide, y + h - U(6)), 0, kTheme.shadow, U(14), U(4), U(4));
    for (int side = 0; side < 2; side++) {
        const float dir = side ? 1.0f : -1.0f, in = cx + dir * (clock + score), out = in + dir * wide;
        const bool on = v.burning[side];
        const ImVec2 plate[4] = {ImVec2(side ? in : out, y), ImVec2(side ? out : in, y),
                                 ImVec2(side ? out - cut : in, y + h), ImVec2(side ? in : out + cut, y + h)};
        hud_quad(dl, plate, on ? kHudBurn[0] : kHudTeam[side][0], on ? kHudBurn[1] : kHudTeam[side][1], true);
        const float x0 = side ? in + U(13) : out + U(24), x1 = side ? out - U(24) : in - U(13);
        const bool any = v.flames[side] > 0 || on;  // none left, or none yet: the name alone
        kit_text(dl, g_fonts.heavy, 22, x0, any ? y + U(22) : y + h / 2, kTheme.title, v.team[side].c_str(), x1 - x0, side ? 1.0f : 0.0f);
        const float gap = U(4), w = (x1 - x0 - gap * (kHudFlames - 1)) / kHudFlames;
        for (int i = 0; any && i < kHudFlames; i++) {
            const float at = x0 + float(i) * (w + gap);
            const bool lit = side ? i >= kHudFlames - v.flames[side] : i < v.flames[side];
            dl->AddRectFilled(ImVec2(at, y + U(42)), ImVec2(at + w, y + U(49)), lit ? (on ? kTheme.accent : kHudFlame) : kTheme.gauge, U(2));
        }
        const ImVec2 lo(side ? cx + clock : cx - clock - score, y);
        dl->AddRectFilled(lo, ImVec2(lo.x + score, y + h), kTheme.ground);
        char text[8];
        std::snprintf(text, sizeof text, "%d", v.score[side]);
        kit_text(dl, g_fonts.heavy, 38, lo.x + U(3), y + h / 2, IM_COL32_WHITE, text, score - U(6), 0.5f);
        if (on) {  // under the name of the team that burns
            const char* what = L("Burning phase");
            const float tag = std::min(wide - U(20), text_size(g_fonts.label, 14, what).x + U(22));
            kit_tag(dl, side ? out - cut - tag - U(4) : out + cut + U(4), y + h + U(14), tag, 14, kHudFlame, what);
        }
    }
    dl->AddRectFilled(ImVec2(cx - clock, y), ImVec2(cx + clock, y + h), kTheme.plate_bottom);
    char text[16];
    std::snprintf(text, sizeof text, "%02d:%02d", v.seconds / 60, v.seconds % 60);
    const char* half = v.countdown ? L("Time left") : v.half == 1 ? L("1st half") : v.half == 2 ? L("2nd half") : v.half == 3 ? L("Extra time") : "";
    kit_text(dl, g_fonts.heavy, 23, cx - clock + U(3), y + (half[0] ? U(40) : h / 2), v.countdown ? kTheme.accent : IM_COL32_WHITE, text, clock * 2 - U(6), 0.5f);
    if (half[0]) kit_text(dl, g_fonts.text, 14, cx - clock + U(4), y + U(17), kTheme.soft, half, clock * 2 - U(8), 0.5f);
}

// The line under the score: what a kick waits for, or how a match of four is won.
const char* hud_line(const MatchView& v) { return v.kick ? L("Choose where to send the ball") : v.asks.c_str(); }

// Where the score ends: under it, the tag of a team that burns, then that line.
float hud_score_foot(const MatchView& v) { return U((v.burning[0] || v.burning[1] ? 88 : 68) + (hud_line(v)[0] ? 36 : 0)); }

void hud_asks(ImDrawList* dl, const MatchView& v, float cx, float y) {
    const char* const line = hud_line(v);
    if (!line[0]) return;
    const float text = std::min(text_size(g_fonts.label, 17, line).x, U(460)), w = text + U(32), h = U(30), y1 = y + hud_score_foot(v) - U(2);
    theme_box(dl, ImVec2(cx - w / 2, y1 - h), ImVec2(cx + w / 2, y1), kTheme.round_button, kTheme.plate_top, kTheme.plate_bottom, kTheme.edge, 1);
    kit_text(dl, g_fonts.label, 17, cx - text / 2, y1 - h / 2, kTheme.accent, line, text + U(1));
}

// Something of ours in the way of the ball lets it show.
float hud_clear(const MatchView& v, ImVec2 lo, ImVec2 hi) {
    const float near = U(26);
    return v.ball_seen && v.ball_x > lo.x - near && v.ball_x < hi.x + near && v.ball_y > lo.y - near && v.ball_y < hi.y + near ? 0.25f : 1.0f;
}

// Everyone on the field, and what the screen shows of it. Returns where it ends.
ImVec2 hud_map(ImDrawList* dl, const MatchView& v, ImVec2 lo) {
    const float pad = U(9), h = U(168), w = h * std::clamp(v.field_w / v.field_h, 0.5f, 0.8f);
    const ImVec2 hi(lo.x + w + 2 * pad, lo.y + h + 2 * pad), a(lo.x + pad, lo.y + pad), b(a.x + w, a.y + h);
    const float alpha = hud_clear(v, lo, hi) * 0.94f;
    theme_box(dl, lo, hi, kTheme.round_line, faded(kTheme.panel_top, alpha), kTheme.panel_bottom, faded(kTheme.edge, alpha), 1);
    dl->AddRectFilled(a, b, faded(kHudGrass, alpha), U(2));
    const ImU32 line = faded(IM_COL32_WHITE, 0.7f * alpha);
    const float thin = std::max(1.0f, U(1.3f)), cx = (a.x + b.x) / 2, cy = (a.y + b.y) / 2;
    dl->AddRect(a, b, line, U(2), 0, thin);
    dl->AddLine(ImVec2(a.x, cy), ImVec2(b.x, cy), line, thin);
    dl->AddCircle(ImVec2(cx, cy), w * 0.15f, line, 0, thin);
    dl->AddRect(ImVec2(cx - w * 0.23f, a.y), ImVec2(cx + w * 0.23f, a.y + h * 0.13f), line, 0, 0, thin);
    dl->AddRect(ImVec2(cx - w * 0.23f, b.y - h * 0.13f), ImVec2(cx + w * 0.23f, b.y), line, 0, 0, thin);
    dl->PushClipRect(lo, hi, true);
    const auto on = [&](float x, float y) { return ImVec2(a.x + x * w, a.y + y * h); };
    const ImVec2 s0 = on(std::max(v.seen[0], 0.0f), std::max(v.seen[1], 0.0f)), s1 = on(std::min(v.seen[2], 1.0f), std::min(v.seen[3], 1.0f));
    if (s1.x > s0.x && s1.y > s0.y) {
        dl->AddRectFilled(s0, s1, faded(IM_COL32_WHITE, 0.16f * alpha), U(3));
        dl->AddRect(s0, s1, faded(IM_COL32_WHITE, alpha), U(3), 0, U(2));
    }
    for (const bool ball : {false, true}) {  // the one with the ball over the others
        for (const MatchDot& d : v.map) {
            if (d.ball != ball) continue;
            const ImVec2 at = on(d.x, d.y);
            if (d.side > 1) {
                hud_ball(dl, at, U(5), alpha);
                continue;
            }
            if (ball) dl->AddCircleFilled(at, U(8), faded(IM_COL32_WHITE, alpha));
            dl->AddCircleFilled(at, U(ball ? 5.5f : 4.6f), faded(kKitDark, alpha));
            dl->AddCircleFilled(at, U(ball ? 5.0f : 3.6f), faded(kHudDot[d.side], alpha));
        }
    }
    dl->PopClipRect();
    return hi;
}

void hud_face(ImDrawList* dl, SDL_Renderer* renderer, const MatchFighter& f, ImVec2 at, float size, bool mirrored, float alpha) {
    if (SDL_Texture* t = kit_picture(renderer, f.face))
        dl->AddImage(as_texture_ref(t), at, ImVec2(at.x + size, at.y + size), ImVec2(mirrored ? 1.0f : 0.0f, 0), ImVec2(mirrored ? 0.0f : 1.0f, 1), faded(IM_COL32_WHITE, alpha));
}

void hud_bar(ImDrawList* dl, ImVec2 lo, ImVec2 hi, int now, int most, ImU32 col, float alpha) {
    const float round = (hi.y - lo.y) / 2;
    dl->AddRectFilled(lo, hi, faded(IM_COL32_WHITE, 0.2f * alpha), round);
    if (now > 0 && most > 0)
        dl->AddRectFilled(lo, ImVec2(lo.x + std::max((hi.x - lo.x) * std::min(float(now) / float(most), 1.0f), 2 * round), hi.y), faded(col, alpha), round);
}

// Ours who are tired, side by side from `lo`.
void hud_tired(ImDrawList* dl, SDL_Renderer* renderer, const MatchView& v, ImVec2 lo) {
    const float w = U(58), h = U(66), gap = U(7), title = U(26);
    const float alpha = hud_clear(v, lo, ImVec2(lo.x + float(v.tired.size()) * (w + gap), lo.y + title + h));
    const char* what = L("Tired");
    const float tw = text_size(g_fonts.label, 14, what).x + U(18);
    dl->AddRectFilled(lo, ImVec2(lo.x + tw, lo.y + U(23)), faded(kTheme.plate_bottom, alpha), U(5));
    kit_text(dl, g_fonts.label, 14, lo.x + U(9), lo.y + U(11.5f), faded(kTheme.ink, alpha), what, tw - U(18));
    for (size_t i = 0; i < v.tired.size(); i++) {
        const MatchFighter& f = v.tired[i];
        const ImVec2 a(lo.x + float(i) * (w + gap), lo.y + title), b(a.x + w, a.y + h);
        const ImU32* const ground = kHudSide[hud_element(f.element)];
        theme_box(dl, a, b, kTheme.round_button, faded(ground[0], alpha), ground[1], faded(kTheme.edge, alpha), 1);
        dl->PushClipRect(a, b, true);
        hud_face(dl, renderer, f, ImVec2(a.x, a.y + U(2)), w, false, alpha);
        dl->PopClipRect();
        dl->AddRectFilled(ImVec2(a.x + U(4), b.y - U(13)), ImVec2(b.x - U(4), b.y - U(4)), faded(kHudUnder, alpha), U(4));
        hud_bar(dl, ImVec2(a.x + U(5), b.y - U(12)), ImVec2(b.x - U(5), b.y - U(5)), f.fp, f.fp_max, kHudLow, alpha);
    }
}

// FP and TP: their letters, the bar, the number.
void hud_gauges(ImDrawList* dl, const MatchFighter& f, float x, float y, float w, float step, float alpha) {
    const float label = std::max(text_size(g_fonts.label, 14, L("FP")).x, text_size(g_fonts.label, 14, L("TP")).x) + U(8);
    const float number = std::max(text_size(g_fonts.label, 15, "888").x, U(26));
    for (int i = 0; i < 2; i++) {
        const int now = i ? f.tp : f.fp, most = i ? f.tp_max : f.fp_max;
        const float cy = y + float(i) * step;
        char text[16];
        std::snprintf(text, sizeof text, "%d", now);
        kit_text(dl, g_fonts.label, 14, x, cy, faded(IM_COL32_WHITE, alpha), i ? L("TP") : L("FP"), label);
        const ImU32 col = i ? kHudTp : now * 2 < most ? kHudLow : kHudFp;
        if (w - label - number > U(20)) hud_bar(dl, ImVec2(x + label, cy - U(4.5f)), ImVec2(x + w - number - U(6), cy + U(4.5f)), now, most, col, alpha);
        kit_text(dl, g_fonts.label, 15, x + w - number, cy, faded(IM_COL32_WHITE, alpha), text, number);
    }
}

// A player in play: his face at the outer end, his element and his name, FP and TP.
void hud_card(ImDrawList* dl, SDL_Renderer* renderer, const MatchFighter& f, int side, ImVec2 lo, ImVec2 hi, float alpha) {
    theme_box(dl, lo, hi, kTheme.round_line, faded(kTheme.panel_top, alpha), kTheme.panel_bottom, faded(kTheme.edge, alpha), 1);
    const float h = hi.y - lo.y, face = h * 1.14f;
    hud_face(dl, renderer, f, ImVec2(side ? hi.x - face - U(2) : lo.x + U(2), hi.y - face - U(1)), face, side, alpha);
    float x = side ? lo.x + U(16) : lo.x + face + U(10);
    const float room = hi.x - lo.x - face - U(26), y = lo.y + h * 0.27f;
    float at = x;
    if (const int element = hud_element(f.element)) {
        team_element_icon(dl, element, ImVec2(at + U(11), y), U(22), faded(kHudElement[element], alpha), faded(kKitDark, alpha));
        at += U(30);
    }
    const float mark = f.ball ? U(24) : 0;
    const float used = kit_text(dl, g_fonts.heavy, 23, at, y, faded(IM_COL32_WHITE, alpha), f.name.c_str(), x + room - at - mark);
    if (f.ball) hud_ball(dl, ImVec2(at + std::min(used, x + room - at - mark) + U(15), y), U(8), alpha);
    hud_gauges(dl, f, x, lo.y + h * 0.60f, room, h * 0.23f, alpha);
}

// One more player of a side, over the band: his face, that he is near, his element and his name. `x` is the end of the
// side; the frame is as wide as what it says, `most` at most.
void hud_more(ImDrawList* dl, SDL_Renderer* renderer, const MatchFighter& f, bool right, float x_end, float y, float h, float most) {
    const char* what = L("Close by");
    const float mark = hud_element(f.element) ? U(26) : 0;
    const float text = std::max(text_size(g_fonts.text, 14, what).x, mark + text_size(g_fonts.heavy, 18, f.name.c_str()).x);
    const float w = std::min(h + U(12) + text + U(14), most);
    const ImVec2 lo(right ? x_end - w : x_end, y), hi(lo.x + w, y + h);
    theme_box(dl, lo, hi, kTheme.round_line, kTheme.panel_top, kTheme.panel_bottom, kTheme.edge, 1);
    const float cy = lo.y + h * 0.68f;
    hud_face(dl, renderer, f, ImVec2(lo.x + U(4), lo.y), h, false, 1);
    float x = lo.x + h + U(12);
    kit_text(dl, g_fonts.text, 14, x, lo.y + h * 0.28f, kTheme.soft, what, hi.x - U(10) - x);
    if (const int element = hud_element(f.element)) {
        team_element_icon(dl, element, ImVec2(x + U(9), cy), U(19), kHudElement[element], kKitDark);
        x += U(26);
    }
    kit_text(dl, g_fonts.heavy, 18, x, cy, IM_COL32_WHITE, f.name.c_str(), hi.x - U(10) - x);
}

using HudKey = std::function<float(const char*, float, float)>;  // the player's own key for a button, its width and the space before it

// The names under the players: ours on blue, theirs on red, with their element.
void hud_tags(ImDrawList* dl, const MatchView& v, float x0, float x1, float y1) {
    for (const bool held : {false, true}) {  // the one being moved over the others
        for (const MatchTag& t : v.tags) {
            if (t.held != held) continue;
            const float h = U(held ? 24 : 20), css = held ? 16 : 14, mark = hud_element(t.element) ? h : U(8);
            const float text = std::min(text_size(g_fonts.label, css, t.name.c_str()).x, U(120)), w = mark + text + U(9);
            const ImVec2 lo(std::clamp(t.x - w / 2, x0, std::max(x0, x1 - w)), t.y + U(9)), hi(lo.x + w, lo.y + h);
            if (hi.y > y1) continue;
            dl->AddRectFilled(lo, hi, held ? kTheme.accent : faded(kHudTeam[t.side == 1][0], 0.92f), U(5));
            if (const int element = hud_element(t.element))
                team_element_icon(dl, element, ImVec2(lo.x + h / 2 + U(1), (lo.y + hi.y) / 2), h * 0.72f, held ? kTheme.on_ink : kHudElement[element], held ? kTheme.accent : kHudTeam[t.side == 1][0]);
            kit_text(dl, g_fonts.label, css, lo.x + mark + U(3), (lo.y + hi.y) / 2, held ? kTheme.on_ink : IM_COL32_WHITE, t.name.c_str(), text);
        }
    }
}

// What a player says, over his head: a light box that points at him, with the colour of his team under it. It stays
// under the score (`cx` its middle, `below` its foot).
void hud_says(ImDrawList* dl, const MatchTag& t, float x0, float x1, float y0, float cx, float below) {
    const float text = text_size(g_fonts.heavy, 17, t.name.c_str()).x, w = text + U(26), h = U(28), tip = U(8);
    const float x = std::clamp(t.x, x0 + tip * 2, std::max(x0 + tip * 2, x1 - tip * 2));
    const ImVec2 lo(std::clamp(x - w / 2, x0, std::max(x0, x1 - w)), std::max(t.y - h - tip, std::abs(x - cx) < U(294) + w / 2 ? below : y0)), hi(lo.x + w, lo.y + h);
    const ImU32 team = kHudTeam[t.side == 1][0];
    dl->AddRectFilled(ImVec2(lo.x - U(2), lo.y - U(2)), ImVec2(hi.x + U(2), hi.y + U(2)), team, U(9));
    dl->AddTriangleFilled(ImVec2(x - tip - U(2), hi.y), ImVec2(x + tip + U(2), hi.y), ImVec2(x, hi.y + tip + U(3)), team);
    dl->AddRectFilled(lo, hi, IM_COL32_WHITE, U(7));
    dl->AddTriangleFilled(ImVec2(x - tip + U(1), hi.y - U(1)), ImVec2(x + tip - U(1), hi.y - U(1)), ImVec2(x, hi.y + tip - U(1)), IM_COL32_WHITE);
    kit_text(dl, g_fonts.heavy, 17, lo.x + U(13), (lo.y + hi.y) / 2, team, t.name.c_str(), text + U(1));
}

// What the DS writes over the players after what they did, in a small box that points at each, under the score as above.
void hud_shouts(ImDrawList* dl, const MatchView& v, float x0, float x1, float y0, float cx, float below) {
    struct Look {
        const char* text;
        ImU32 fill, ink;
    };
    const Look looks[] = {{"!", kHudShout[MatchShout::Look], kTheme.title},
                          {L("Missed!"), kHudShout[MatchShout::Missed], kTheme.title},
                          {L("Direct!"), kHudShout[MatchShout::Direct], kTheme.title},
                          {L("In force!"), kHudShout[MatchShout::Force], kTheme.title},
                          {L("Nice!"), kHudShout[MatchShout::Nice], kTheme.on_ink},
                          {L("Level up!"), kHudShout[MatchShout::Grown], kTheme.title}};
    for (const MatchShout& t : v.shouts) {
        const Look& look = looks[t.what];
        const float text = text_size(g_fonts.heavy, 18, look.text).x, w = text + U(22), h = U(28), tip = U(8), edge = U(2);
        const float x = std::clamp(t.x, x0 + w / 2, std::max(x0 + w / 2, x1 - w / 2)), y = std::max(t.y - h - tip, std::abs(x - cx) < U(294) + w / 2 ? below : y0);
        const ImVec2 lo(x - w / 2, y), hi(x + w / 2, y + h);
        dl->AddRectFilled(ImVec2(lo.x - edge, lo.y - edge), ImVec2(hi.x + edge, hi.y + edge), kTheme.on_ink, U(9));
        dl->AddTriangleFilled(ImVec2(x - tip - edge, hi.y), ImVec2(x + tip + edge, hi.y), ImVec2(x, hi.y + tip + edge * 1.5f), kTheme.on_ink);
        dl->AddRectFilled(lo, hi, look.fill, U(7));
        dl->AddTriangleFilled(ImVec2(x - tip + edge / 2, hi.y - edge / 2), ImVec2(x + tip - edge / 2, hi.y - edge / 2), ImVec2(x, hi.y + tip - edge / 2), look.fill);
        kit_text(dl, g_fonts.heavy, 18, lo.x + U(11), (lo.y + hi.y) / 2, look.ink, look.text, text + U(1));
    }
}

// In a 3D scene, the TP of the one who uses a technique: what is left, and what goes away in red.
void hud_spent(ImDrawList* dl, const MatchView& v, ImVec2 lo) {
    const char* const what = L("TP");
    const float text = text_size(g_fonts.heavy, 20, what).x, bar = U(210), h = U(42), x = lo.x + U(16) + text + U(12);
    const ImVec2 hi(x + bar + U(18), lo.y + h);
    theme_box(dl, lo, hi, kTheme.round_button, kTheme.panel_top, kTheme.panel_bottom, kTheme.edge, 1);
    kit_text(dl, g_fonts.heavy, 20, lo.x + U(16), lo.y + h / 2, IM_COL32_WHITE, what, text + U(1));
    const ImVec2 a(x, lo.y + h / 2 - U(7)), b(x + bar, lo.y + h / 2 + U(7));
    hud_bar(dl, a, b, v.spent[1], 100, kHudLow, 1);
    if (v.spent[0] > 0) hud_bar(dl, a, ImVec2(a.x + std::max(bar * float(v.spent[0]) / 100, U(14)), b.y), 1, 1, kHudTp, 1);
}

// What the placement and the time-out say, under the score; at the placement, why the match cannot start yet.
void hud_told(ImDrawList* dl, const MatchView& v, float cx, float y, float most) {
    const bool stop = v.scene == MatchScene::Timeout;
    const char* title = stop ? L("Time-out") : L("Placement");
    const char* what = stop ? L("Give your players instructions") : L("Move your players on the field");
    if (v.shown) what = L("This is how both teams stand");
    if (v.placing == MatchPlacing::NobodyNear) what = L("Place a player near the ball");
    if (v.placing == MatchPlacing::TooNear) what = L("One of your players is too close to the ball");
    if (v.placing == MatchPlacing::InTheArea) what = L("Take your players out of the penalty area");
    const bool wrong = v.placing != MatchPlacing::Fine;
    const float tw = std::min(text_size(g_fonts.heavy, 24, title).x, most), ww = std::min(text_size(g_fonts.text, 17, what).x, most);
    const float w = std::max(tw, ww) + U(44), h = U(66), x = cx - w / 2;
    theme_box(dl, ImVec2(x, y), ImVec2(x + w, y + h), kTheme.round_button, wrong ? kHudWrong[0] : kTheme.panel_top, wrong ? kHudWrong[1] : kTheme.panel_bottom, kTheme.edge, 1);
    kit_text(dl, g_fonts.heavy, 24, x + U(20), y + U(23), wrong ? IM_COL32_WHITE : kTheme.accent, title, w - U(40), 0.5f);
    kit_text(dl, g_fonts.text, 17, x + U(20), y + U(47), IM_COL32_WHITE, what, w - U(40), 0.5f);
}

// What the other buttons do, in the lower right corner, one under the other.
void hud_keys(ImDrawList* dl, const MatchView& v, float x1, float y1, float most, const std::function<bool(const char*, InputView&)>& bound) {
    struct Line {
        InputView view;
        const char* text;
    };
    std::vector<Line> lines;
    float keys = 0, texts = 0;
    for (const auto& [button, text] : v.keys) {
        InputView view;
        if (!bound(button, view)) continue;
        lines.push_back({view, L(text)});
        keys = std::max(keys, view_width(view)), texts = std::max(texts, text_size(g_fonts.label, 15, L(text)).x);
    }
    if (lines.empty()) return;
    const float pad = U(14), step = U(28), h = float(lines.size()) * step + U(12), w = std::min(keys + U(10) + texts + 2 * pad, most);
    for (const MatchButton& b : v.buttons)  // over the DS's own three of a small match
        if (b.x1 > x1 - w && b.y1 > y1 - h) y1 = std::min(y1, (b.y0 + b.y1) / 2 - U(40));
    const ImVec2 lo(x1 - w, y1 - h), hi(x1, y1);
    const float alpha = hud_clear(v, lo, hi) * 0.94f;
    theme_box(dl, lo, hi, kTheme.round_line, faded(kTheme.panel_top, alpha), kTheme.panel_bottom, faded(kTheme.edge, alpha), 1);
    for (size_t i = 0; i < lines.size(); i++) {
        const float cy = lo.y + U(6) + (float(i) + 0.5f) * step;
        draw_view(dl, lo.x + pad + (keys - view_width(lines[i].view)) / 2, cy, lines[i].view, family_of(connected_pad()), kSkInk);
        kit_text(dl, g_fonts.label, 15, lo.x + pad + keys + U(10), cy, IM_COL32_WHITE, lines[i].text, w - keys - U(10) - 2 * pad);
    }
}

// Going on or the menu, in the place of the DS's own two buttons, which still take the stylus.
void hud_go(ImDrawList* dl, const MatchButton& b, const HudKey& key) {
    const char* const what = b.what == MatchButton::Menu    ? L("Formation")
                             : b.what == MatchButton::Start ? L("Begin")
                             : b.what == MatchButton::Again ? L("Replay")
                             : b.what == MatchButton::Leave ? L("Back to the match")
                             : b.what == MatchButton::Flee  ? L("Run away")
                                                            : L("Continue");
    const float cy = (b.y0 + b.y1) / 2, h = std::min(U(60), b.y1 - b.y0), w = b.x1 - b.x0, side = U(34);
    const ImVec2 lo(b.x0, cy - h / 2), hi(b.x1, cy + h / 2);
    theme_plate(dl, lo, hi, b.chosen ? Plate::Chosen : kit_zone(lo, hi, -1) ? Plate::Hover : Plate::Normal);
    const float room = w - side - (b.chosen ? key("a", hi.x - U(12), cy) : 0);
    kit_text(dl, g_fonts.heavy, 22, lo.x + side / 2, cy, b.chosen ? kTheme.on_ink : IM_COL32_WHITE, what, room, b.chosen ? 0.0f : 0.5f);
}

// The time-out and the shot, over the DS's own buttons, which still take the stylus. Returns the middle of its lower side.
ImVec2 hud_button(ImDrawList* dl, const MatchButton& b) {
    const ImVec2 c((b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2);
    const float half = std::max(b.x1 - b.x0, b.y1 - b.y0) * 0.37f;  // the area is wider than its picture
    const ImVec2 lo(c.x - half, c.y - half), hi(c.x + half, c.y + half);
    theme_plate(dl, lo, hi, kit_zone(lo, hi, -1) ? Plate::Hover : Plate::Normal);
    if (b.what == MatchButton::Shot) {
        hud_ball(dl, c, half * 0.46f, 1);
    } else {
        const float w = half * 0.24f, h = half * 0.44f, d = half * 0.28f;
        for (const float x : {c.x - d, c.x + d}) dl->AddRectFilled(ImVec2(x - w / 2, c.y - h), ImVec2(x + w / 2, c.y + h), IM_COL32_WHITE, U(2));
    }
    return ImVec2(c.x, hi.y);
}

const char* hud_why(MatchBar bar) {
    switch (bar) {
        case MatchBar::Energy: return L("Not enough TP");
        case MatchBar::Partners: return L("Partners not available");
        case MatchBar::Keeper: return L("Keeper in the box");
        case MatchBar::NotNow: return L("Not possible now");
        default: return "";
    }
}

// The icon of a command that is not a technique: the first and the second of each choice.
void hud_plain(ImDrawList* dl, MatchScene scene, int i, ImVec2 c, float size, ImU32 cut) {
    if (scene == MatchScene::Shoot) {
        if (i % 2 == 0) return hud_ball(dl, c, size * 0.42f, 1);
        const float r = size * 0.42f;  // over the keeper
        dl->PathArcTo(ImVec2(c.x, c.y + r * 0.7f), r, IM_PI, 2 * IM_PI, 16);
        dl->PathStroke(IM_COL32_WHITE, 0, U(3));
        return hud_ball(dl, ImVec2(c.x + r, c.y + r * 0.7f), size * 0.2f, 1);
    }
    const char* name = "technique";
    if (scene == MatchScene::Take) name = i % 2 ? "fist" : "boot";
    if (scene == MatchScene::Keep) name = i % 2 ? "boot" : "speed";
    if (scene == MatchScene::Block) name = i % 2 ? "fist" : "shield";
    if (scene == MatchScene::Save) name = i % 2 ? "fist" : "glove";
    icon(dl, name, c, size, IM_COL32_WHITE, cut, 0);
}

struct HudChoice {
    MatchScene scene;
    int focus = 0, tp = 0;
    HudKey key;
};

void hud_command(ImDrawList* dl, const MatchCommand& c, int index, ImVec2 lo, ImVec2 hi, const HudChoice& choice) {
    const bool barred = c.bar != MatchBar::None, chosen = c.area == choice.focus, hover = choice.focus && kit_zone(lo, hi, c.area);
    theme_plate(dl, lo, hi, barred && !chosen ? Plate::Off : chosen ? Plate::Chosen : hover ? Plate::Hover : Plate::Normal);
    // Its element, or what it is, on the left end.
    const int element = hud_element(c.element);
    const float band = U(43), h = hi.y - lo.y, cy = (lo.y + hi.y) / 2, in = std::max(1.0f, U(1)), size = std::min(U(26), h * 0.6f);
    const ImU32 ground = barred ? mix(kHudElement[element], kTheme.off, 0.5f) : kHudElement[element];
    dl->AddRectFilled(ImVec2(lo.x + in, lo.y + in), ImVec2(lo.x + band, hi.y - in), ground, U(kTheme.round_line) - in, ImDrawFlags_RoundCornersLeft);
    const ImVec2 center(lo.x + band / 2, cy);
    if (element) team_element_icon(dl, element, center, size, IM_COL32_WHITE, ground);
    else hud_plain(dl, choice.scene, index, center, size, ground);

    const float x = lo.x + band + U(10), right = hi.x - U(10), room = right - x - (chosen ? choice.key("a", right, lo.y + h * 0.32f) : 0);
    char grown[24] = "";
    if (c.level > 0) std::snprintf(grown, sizeof grown, "%s%d", L("Lv."), c.level);
    const bool small = h < U(50);
    const float gw = grown[0] ? text_size(g_fonts.label, 14, grown).x + U(8) : 0, y = lo.y + h * (small ? 0.31f : 0.33f);
    const ImU32 ink = chosen ? kTheme.on_ink : barred ? kTheme.off_ink : IM_COL32_WHITE;
    const float badge = c.sign ? U(22) : 0, name_room = std::max(U(16), room - gw - badge);
    const float used = kit_text(dl, g_fonts.heavy, small ? 16.5f : 18.5f, x, y, ink, c.name.c_str(), name_room);
    const float after = x + std::min(used, name_room);
    const ImU32 detail = chosen ? kTheme.on_soft : barred ? kTheme.off_ink : kTheme.accent;
    if (c.sign) kit_text(dl, g_fonts.heavy, 14, after + U(4), y, detail, technique_badge(c.sign), U(16));
    if (gw > 0) kit_text(dl, g_fonts.label, 14, after + badge + U(7), y, detail, grown, gw);
    char under[96];
    if (c.bar == MatchBar::Energy && c.cost > choice.tp) std::snprintf(under, sizeof under, L("%d TP short"), c.cost - choice.tp);
    else if (barred) std::snprintf(under, sizeof under, "%s", hud_why(c.bar));
    else if (c.cost > 0) std::snprintf(under, sizeof under, "%d %s", c.cost, L("TP"));
    else std::snprintf(under, sizeof under, "%s", L("Free"));
    kit_text(dl, barred ? g_fonts.bold : g_fonts.text, small ? 14 : 15.5f, x, lo.y + h * 0.73f, chosen ? (barred ? kHudBarred : kTheme.on_soft) : barred ? kHudWhy : kTheme.soft, under, right - x);
}

// A block left alone: the shot goes on to the keeper.
void hud_leave(ImDrawList* dl, ImVec2 lo, ImVec2 hi, const HudChoice& choice) {
    const bool chosen = choice.focus == kMatchBack, hover = choice.focus && kit_zone(lo, hi, kMatchBack);
    theme_plate(dl, lo, hi, chosen ? Plate::Chosen : hover ? Plate::Hover : Plate::Normal);
    const float cy = (lo.y + hi.y) / 2, room = hi.x - U(12) - lo.x - U(18) - choice.key(chosen ? "a" : "b", hi.x - U(12), cy);
    kit_text(dl, g_fonts.heavy, 18.5f, lo.x + U(18), cy, chosen ? kTheme.on_ink : IM_COL32_WHITE, L("Let it through"), room);
}

// What follows a command: the power of a shot, back and OK.
void hud_confirm(ImDrawList* dl, const MatchView& v, ImVec2 at, float col, float cell, float gap, const HudChoice& choice) {
    const float x1 = at.x + col + gap, y1 = at.y + cell + gap, end = x1 + col;
    if (!v.commands.empty()) hud_command(dl, v.commands[0], v.commands[0].area - kMatchFirst, at, ImVec2(v.power ? at.x + col : end, at.y + cell), choice);
    if (v.power) {
        const ImVec2 lo(x1, at.y), hi(end, at.y + cell);
        theme_plate(dl, lo, hi, Plate::Normal);
        const float bars = (hi.x - lo.x) * 0.46f, left = hi.x - U(24) - bars, step = bars / 4, base = hi.y - U(10), high = cell - U(20);
        kit_text(dl, g_fonts.heavy, 18, lo.x + U(14), lo.y + cell * 0.33f, IM_COL32_WHITE, L("Power"), left - U(26) - lo.x - U(14));
        char text[16];
        std::snprintf(text, sizeof text, "%d / 4", v.power);
        kit_text(dl, g_fonts.label, 15, lo.x + U(14), lo.y + cell * 0.73f, kTheme.accent, text, left - U(26) - lo.x - U(14));
        for (int i = 0; i < 4; i++) {
            const float x = left + float(i) * step, tall = high * (0.40f + 0.20f * float(i));
            const bool hover = kit_zone(ImVec2(x, lo.y), ImVec2(x + step, hi.y), kMatchPower + i), lit = i < v.power;
            const ImU32 col_on = mix(kHudFp, kHudLow, float(i) / 3), off = faded(kTheme.edge, hover ? 1.5f : 0.67f);
            fill(dl, ImVec2(x + U(2), base - tall), ImVec2(x + step - U(2), base), 0.16f, lit ? col_on : off, lit ? col_on : off, -1, U(3));
        }
        for (int side = 0; side < 2; side++) {  // left and right change it
            const float r = U(5), d = side ? 1.0f : -1.0f, x = side ? hi.x - U(11) : left - U(9), cy = (lo.y + hi.y) / 2;
            const ImVec2 tip[3] = {ImVec2(x - d * r * 0.5f, cy - r), ImVec2(x + d * r * 0.5f, cy), ImVec2(x - d * r * 0.5f, cy + r)};
            dl->AddPolyline(tip, 3, (side ? v.power < 4 : v.power > 1) ? IM_COL32_WHITE : kTheme.off_ink, 0, U(2.6f));
        }
    }
    const char* const words[2] = {L("Back"), L("OK")};
    const char* const buttons[2] = {"b", "a"};
    for (int i = v.back ? 0 : 1; i < 2; i++) {
        const ImVec2 lo(i && v.back ? x1 : at.x, y1), hi(i ? end : at.x + col, y1 + cell);
        const bool hover = kit_zone(lo, hi, i ? kMatchOk : kMatchBack);
        theme_plate(dl, lo, hi, i ? Plate::Chosen : hover ? Plate::Hover : Plate::Normal);
        const float cy = (lo.y + hi.y) / 2, room = hi.x - U(14) - lo.x - U(18) - choice.key(buttons[i], hi.x - U(12), cy);
        kit_text(dl, g_fonts.heavy, 20, lo.x + U(18), cy, i ? kTheme.on_ink : IM_COL32_WHITE, words[i], room);
    }
}

// The advantage the game gives each of the two: a bar they pull (between `from` and `to`), and who beats whom over it.
void hud_pull(ImDrawList* dl, const MatchView& v, float x0, float x1, float y, float h, float text_x0, float text_x1, float from, float to) {
    const bool two = !v.side[0].empty() && !v.side[1].empty();
    if (!v.advantage) {
        dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + h), kHudBand);
    } else {
        const float cut = std::floor(from + (to - from) * std::clamp(float(v.total[0]) / float(v.total[0] + v.total[1]), 0.24f, 0.76f)), lean = h * 0.13f;
        dl->AddRectFilled(ImVec2(x0, y), ImVec2(cut, y + h), kHudPull[0]);
        dl->AddRectFilled(ImVec2(cut, y), ImVec2(x1, y + h), kHudPull[1]);
        const ImVec2 edge[4] = {ImVec2(cut - U(3) + lean, y), ImVec2(cut + U(3) + lean, y), ImVec2(cut + U(3) - lean, y + h), ImVec2(cut - U(3) - lean, y + h)};
        dl->AddConvexPolyFilled(edge, 4, IM_COL32_WHITE);
        for (int side = 0; side < 2; side++) {
            char total[16];
            std::snprintf(total, sizeof total, "%d", v.total[side]);
            const float w = text_size(g_fonts.heavy, 26, total).x, x = side ? text_x1 - w : text_x0;
            kit_text(dl, g_fonts.heavy, 26, x, y + h / 2, IM_COL32_WHITE, total, w);
            if (v.total[side] <= v.total[1 - side]) continue;
            const float lw = std::min(text_size(g_fonts.label, 15, L("Advantage")).x, U(130));
            kit_text(dl, g_fonts.label, 15, side ? x - U(9) - lw : x + w + U(9), y + h / 2, IM_COL32_WHITE, L("Advantage"), lw);
        }
    }
    if (!two) return;
    const MatchFighter &a = v.side[0][0], &b = v.side[1][0];
    const bool same = hud_element(a.element) && a.element == b.element;
    if (!same && !a.strong && !b.strong) return;
    const MatchFighter &best = b.strong ? b : a, &other = b.strong ? a : b;
    char what[128];
    if (same) std::snprintf(what, sizeof what, "%s", L("Same element"));
    else std::snprintf(what, sizeof what, L("Stronger element: %s"), best.name.c_str());
    const float mark = U(20), arrow = same ? 0 : U(20), tw = std::min(text_size(g_fonts.label, 15, what).x, U(300));
    const float w = tw + 2 * mark + arrow + U(same ? 42 : 40), cx = (x0 + x1) / 2, cy = y - U(1), half = U(14);
    const ImVec2 lo(cx - w / 2, cy - half), hi(cx + w / 2, cy + half);
    dl->AddRectFilled(lo, hi, kTheme.plate_bottom, half);
    dl->AddRect(lo, hi, kTheme.edge, half, 0, U(1));
    float x = lo.x + U(12);
    const auto put = [&](int element) {
        team_element_icon(dl, element, ImVec2(x + mark / 2, cy), mark, kHudElement[element], kTheme.plate_bottom);
        x += mark;
    };
    put(best.element);
    if (!same) {
        const float r = U(5), ax = x + arrow / 2;
        const ImVec2 tip[3] = {ImVec2(ax - r * 0.6f, cy - r), ImVec2(ax + r * 0.6f, cy), ImVec2(ax - r * 0.6f, cy + r)};
        dl->AddPolyline(tip, 3, kTheme.soft, 0, U(2.4f));
        x += arrow;
        put(other.element);
    }
    x += U(9);
    kit_text(dl, g_fonts.label, 15, x, cy, IM_COL32_WHITE, what, tw);
    x += tw + U(9);
    if (same) put(other.element);
}

// What comes out of a duel or a shot: the two sides at the bottom, their last figures where they meet, the better one
// larger and in the accent colour once the game has marked it.
void hud_result(ImDrawList* dl, SDL_Renderer* renderer, const MatchView& v, const MatchPlace& at, const HudPlan& p) {
    const float h = U(104), y1 = at.y + at.h, y = y1 - h, cx = at.x + at.w / 2, slant = U(16), cy = y + h / 2;
    glow(dl, ImVec2(at.x, y), ImVec2(at.x + at.w, y1), 0, kTheme.shadow, U(16), U(-4), U(4));
    hud_quad(dl, {ImVec2(at.x, y), ImVec2(cx + slant, y), ImVec2(cx - slant, y1), ImVec2(at.x, y1)}, kHudPull[0], kHudTeam[0][0], false);
    hud_quad(dl, {ImVec2(cx + slant, y), ImVec2(at.x + at.w, y), ImVec2(at.x + at.w, y1), ImVec2(cx - slant, y1)}, kHudTeam[1][0], kHudTeam[1][1], false);
    const bool told = v.result.better[0] != v.result.better[1];
    const ImU32 cut = told ? kTheme.accent : IM_COL32_WHITE;
    dl->AddQuadFilled(ImVec2(cx + slant - U(3), y), ImVec2(cx + slant + U(3), y), ImVec2(cx - slant + U(3), y1), ImVec2(cx - slant - U(3), y1), cut);
    for (int side = 0; side < 2; side++) {
        const float out = side ? p.x1 : p.x0, number = U(150);
        const bool best = told && v.result.better[side], worse = told && !best;
        char text[8];
        std::snprintf(text, sizeof text, "%d", v.result.total[side]);
        kit_text(dl, g_fonts.heavy, best ? 66 : 50, side ? cx + U(34) : cx - U(34) - number, cy, best ? kTheme.accent : faded(IM_COL32_WHITE, worse ? 0.6f : 1.0f), text, number, side ? 0.0f : 1.0f);
        if (v.side[side].empty()) continue;
        const MatchFighter& f = v.side[side][0];
        const float face = h, x0 = side ? out - face : out, x = side ? cx + U(34) + number + U(12) : out + face + U(14), room = side ? x0 - U(14) - x : cx - U(34) - number - U(12) - x;
        const ImU32* const ground = kHudSide[hud_element(f.element)];
        dl->AddRectFilled(ImVec2(side ? x0 : at.x, y), ImVec2(side ? at.x + at.w : x0 + face, y1), ground[0]);
        hud_face(dl, renderer, f, ImVec2(x0, y), face, side, 1);
        dl->AddRectFilled(ImVec2(side ? x0 - U(2) : x0 + face, y), ImVec2(side ? x0 : x0 + face + U(2), y1), faded(IM_COL32_WHITE, 0.25f));
        std::string others;
        for (size_t i = 1; i < v.side[side].size(); i++) others += (i > 1 ? ", " : "+ ") + v.side[side][i].name;
        const float up = others.empty() ? 0 : U(15);
        if (room < U(40)) continue;
        kit_text(dl, g_fonts.heavy, 27, x, cy - up, IM_COL32_WHITE, f.name.c_str(), room, side ? 1.0f : 0.0f);
        if (!others.empty()) kit_text(dl, g_fonts.label, 17, x, cy + up, kTheme.ink, others.c_str(), room, side ? 1.0f : 0.0f);
    }
}

// How much of a band is there: it runs across the picture when it comes. `what` tells one from the next.
float hud_enter(int what) {
    static int shown = 0, last = -10;
    static double since = 0;
    const int now = ImGui::GetFrameCount();
    if (what != shown || last < now - 2) since = ImGui::GetTime(), shown = what;
    last = now;
    const float left = 1 - std::clamp(float(ImGui::GetTime() - since) / 0.28f, 0.0f, 1.0f);
    return 1 - left * left * left;
}

// A band across the picture that says one thing in large letters, with the crests and the score at its end. Under it, who
// scored and when, or the two teams. `side_of`: whose colour.
void hud_banner(ImDrawList* dl, SDL_Renderer* renderer, const char* title, ImU32 ink, int side_of, const MatchScore& score, const StatsGoal* by, const MatchPlace& at, const HudPlan& p) {
    const float rise = at.w * 0.034f, h = U(184), y = at.y + at.h * 0.60f, x0 = at.x, x1 = at.x + at.w;
    const auto top = [&](float x) { return y - rise * (x - x0) / at.w; };
    glow(dl, ImVec2(x0, y - rise), ImVec2(x1, y + h), 0, kTheme.shadow, U(20), U(6), U(4));
    hud_quad(dl, {ImVec2(x0, top(x0)), ImVec2(x1, top(x1)), ImVec2(x1, top(x1) + h), ImVec2(x0, top(x0) + h)}, kHudTeam[side_of][0], kTheme.ground, false);
    for (const float edge : {0.0f, h - U(4)})
        dl->AddQuadFilled(ImVec2(x0, top(x0) + edge), ImVec2(x1, top(x1) + edge), ImVec2(x1, top(x1) + edge + U(4)), ImVec2(x0, top(x0) + edge + U(4)), kTheme.accent);
    float x = p.x0 + U(20);
    if (by) {
        const float side = h - U(44), cy = top(x + side / 2) + h / 2;
        const ImVec2 lo(std::floor(x), std::floor(cy - side / 2)), hi(lo.x + std::floor(side), lo.y + std::floor(side));
        team_face(dl, renderer, by->who, lo, hi, 0, U(kTheme.round_button), ImDrawFlags_RoundCornersAll, false, 1);
        x = hi.x + U(26);
    }
    // The score first, from the end: the title has what is left.
    const float crest = U(84), number = U(56), end = p.x1 - U(20), cy = top(end - U(150)) + h / 2;
    for (int side = 1; side >= 0; side--) {
        const float size = std::floor(crest);
        if (SDL_Texture* t = kit_picture(renderer, score.crest[side])) {
            const float left = side ? end - crest : end - 2 * crest - 2 * number - U(62);
            dl->AddImage(as_texture_ref(t), ImVec2(std::floor(left), std::floor(cy - crest / 2)), ImVec2(std::floor(left) + size, std::floor(cy - crest / 2) + size));
        }
        char text[8];
        std::snprintf(text, sizeof text, "%d", score.score[side]);
        kit_text(dl, g_fonts.heavy, 58, side ? end - crest - U(12) - number : end - crest - 2 * number - U(50), cy, IM_COL32_WHITE, text, number, 0.5f);
    }
    const float dash = end - crest - number - U(31);
    dl->AddRectFilled(ImVec2(dash - U(9), cy - U(3)), ImVec2(dash + U(9), cy + U(3)), kTheme.soft, U(1));
    const float room = std::max(U(60), end - 2 * crest - 2 * number - U(92) - x), line = top(x + room / 2) + h / 2;
    kit_text(dl, g_fonts.heavy, 70, x, line - U(20), ink, title, room);
    if (!by) {
        kit_text(dl, g_fonts.text, 24, x + U(3), line + U(42), kTheme.ink, (score.team[0] + " - " + score.team[1]).c_str(), room - U(3));
        return;
    }
    char when[16] = "";  // a kick of the shoot-out has no minute
    if (by->half) std::snprintf(when, sizeof when, "%02d:%02d", by->seconds / 60, by->seconds % 60);
    const std::string who = by->own ? by->who.name + " (" + L("own goal") + ")" : by->who.name;
    const float used = kit_text(dl, g_fonts.heavy, 26, x, line + U(42), IM_COL32_WHITE, who.c_str(), room - U(90));
    kit_text(dl, g_fonts.text, 22, x + used + U(16), line + U(42), kTheme.ink, when, U(70));
}

void hud_goal(ImDrawList* dl, SDL_Renderer* renderer, const MatchView& v, const MatchPlace& at, const HudPlan& p) {
    const StatsGoal* const by = v.goal.known ? &v.goal.by : nullptr;
    hud_banner(dl, renderer, L("GOAL!"), kTheme.accent, by ? by->side : 0, v.tally, by, at, p);
}

void hud_whistle(ImDrawList* dl, SDL_Renderer* renderer, const MatchView& v, const MatchPlace& at, const HudPlan& p) {
    const char* const titles[] = {"", L("Half-time"), L("End of normal time"), L("Half-time of extra time"), L("Penalty shoot-out"), L("Full time"), L("Victory!"), L("Defeat"), L("Draw"), L("Challenge won!"), L("Challenge lost")};
    const bool lost = v.banner == MatchBanner::Lost || v.banner == MatchBanner::ChallengeLost;
    hud_banner(dl, renderer, titles[int(v.banner)], lost ? kTheme.soft : kTheme.accent, lost ? 1 : 0, v.tally, nullptr, at, p);
}

// The kicks of the shoot-out: a row for each team, the one being taken in the accent colour. `most`: the room it has.
void hud_kicks(ImDrawList* dl, SDL_Renderer* renderer, const MatchView& v, ImVec2 lo, float most) {
    const float k = std::min(1.0f, most / U(320)), crest = U(42) * k, cell = U(34) * k, gap = U(6) * k, pad = U(11) * k, title = U(30) * k, row = U(48) * k;
    const float x0 = lo.x + pad + crest + U(10) * k, number = U(40) * k;
    const ImVec2 hi(x0 + 5 * cell + 4 * gap + U(8) * k + number + pad, lo.y + title + 2 * row + U(3) * k);
    glow(dl, lo, hi, 0, kTheme.shadow, U(12), U(4), U(6));
    theme_box(dl, lo, hi, kTheme.round_line, kTheme.panel_top, kTheme.panel_bottom, kTheme.edge, 1);
    kit_text(dl, g_fonts.label, 17 * k, lo.x + pad, lo.y + title / 2 + U(1), kTheme.accent, L("Penalty shoot-out"), hi.x - lo.x - 2 * pad);
    for (int side = 0; side < 2; side++) {
        const float y = lo.y + title + float(side) * row, cy = y + row / 2;
        hud_quad(dl, {ImVec2(lo.x + 1, y), ImVec2(hi.x - 1, y), ImVec2(hi.x - 1, y + row - U(2)), ImVec2(lo.x + 1, y + row - U(2))}, kHudTeam[side][0], kHudTeam[side][1], false);
        if (SDL_Texture* t = kit_picture(renderer, v.tally.crest[side]))
            dl->AddImage(as_texture_ref(t), ImVec2(lo.x + pad, cy - crest / 2 - U(1)), ImVec2(lo.x + pad + crest, cy + crest / 2 - U(1)));
        const int next = int(std::find(v.pens.kicks[side], v.pens.kicks[side] + 5, 0) - v.pens.kicks[side]);
        for (int i = 0; i < 5; i++) {
            const ImVec2 a(std::floor(x0 + float(i) * (cell + gap)), std::floor(cy - cell / 2 - U(1))), b(a.x + std::floor(cell), a.y + std::floor(cell)), c((a.x + b.x) / 2, (a.y + b.y) / 2);
            const int kick = v.pens.kicks[side][i];
            const bool now = v.pens.turn == side && i == next;
            const ImU32 ground = kick ? kHudKick[kick == 1] : faded(kHudNoKick, now ? 0.9f : 0.55f);
            dl->AddRectFilled(a, b, ground, U(6) * k);
            dl->AddRect(a, b, now ? kTheme.accent : faded(IM_COL32_WHITE, kick ? 0.5f : 0.22f), U(6) * k, 0, U(now ? 3.0f : 1.2f));
            const float r = cell * 0.22f, thick = std::max(2.0f, U(3.6f) * k);
            if (kick == 1) {
                const ImVec2 tick[3] = {ImVec2(c.x - r * 1.1f, c.y), ImVec2(c.x - r * 0.25f, c.y + r * 0.85f), ImVec2(c.x + r * 1.2f, c.y - r * 0.9f)};
                dl->AddPolyline(tick, 3, IM_COL32_WHITE, 0, thick);
            } else if (kick) {
                dl->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), IM_COL32_WHITE, thick);
                dl->AddLine(ImVec2(c.x - r, c.y + r), ImVec2(c.x + r, c.y - r), IM_COL32_WHITE, thick);
            } else if (now) {
                hud_ball(dl, c, r * 1.25f, 1);
            }
        }
        char text[8];
        std::snprintf(text, sizeof text, "%d", v.pens.scored[side]);
        kit_text(dl, g_fonts.heavy, 34 * k, hi.x - pad - number, cy - U(1), IM_COL32_WHITE, text, number, 1.0f);
    }
}

// The goal of a penalty, where the DS has its own, and what to do with it. The zone under the cursor or the stylus is lit.
void hud_aim(ImDrawList* dl, const MatchView& v, const MatchPlace& at, const HudKey& key) {
    const MatchZone& g = v.pens.goal;
    const float post = U(9), cx = (g.x0 + g.x1) / 2;
    const bool top = g.y0 < at.y + at.h / 2;
    glow(dl, ImVec2(g.x0, g.y0), ImVec2(g.x1, g.y1), 0, kTheme.shadow, U(16), U(4), U(8));
    dl->AddRectFilled(ImVec2(g.x0, g.y0), ImVec2(g.x1, g.y1), kHudGoal, U(8));
    dl->PushClipRect(ImVec2(g.x0 + post, g.y0 + post), ImVec2(g.x1 - post, g.y1 - post), true);
    const float tall = g.y1 - g.y0;  // the net
    for (float x = g.x0 - tall; x < g.x1 + tall; x += U(15)) {
        dl->AddLine(ImVec2(x, g.y0), ImVec2(x + tall, g.y1), kHudNet, U(1.2f));
        dl->AddLine(ImVec2(x + tall, g.y0), ImVec2(x, g.y1), kHudNet, U(1.2f));
    }
    dl->PopClipRect();
    for (const MatchZone& z : v.pens.zones) {
        const ImVec2 a(std::floor(z.x0 + U(3)), std::floor(z.y0 + U(3))), b(std::floor(z.x1 - U(3)), std::floor(z.y1 - U(3))), c((a.x + b.x) / 2, (a.y + b.y) / 2);
        dl->AddRectFilled(a, b, z.lit ? kTheme.accent : kHudZone, U(6));
        dl->AddRect(a, b, z.lit ? IM_COL32_WHITE : kHudZoneEdge, U(6), 0, U(z.lit ? 2.5f : 1.4f));
        const float r = U(z.lit ? 15 : 8);
        if (!z.lit) {
            dl->AddCircle(c, r, kTheme.chalk, 0, U(1.8f));
        } else if (v.pens.protect) {
            const ImVec2 shield[6] = {ImVec2(c.x - r, c.y - r * 0.8f), ImVec2(c.x, c.y - r * 1.15f), ImVec2(c.x + r, c.y - r * 0.8f), ImVec2(c.x + r * 0.9f, c.y + r * 0.35f), ImVec2(c.x, c.y + r * 1.2f), ImVec2(c.x - r * 0.9f, c.y + r * 0.35f)};
            dl->AddConvexPolyFilled(shield, 6, kKitDark);
        } else {
            hud_ball(dl, c, r, 1);
        }
    }
    dl->AddRect(ImVec2(g.x0 + post / 2, g.y0 + post / 2), ImVec2(g.x1 - post / 2, g.y1 - post / 2), IM_COL32_WHITE, U(5), 0, post);
    const char* const what = v.pens.protect ? L("Choose where to dive") : L("Choose where to shoot");
    const float h = U(46), size = 24, tw = text_size(g_fonts.heavy, size, what).x, y = top ? g.y1 + U(10) : g.y0 - U(10) - h, button = U(58);
    const float w = std::min(tw + button + U(38), at.w - U(40));
    const ImVec2 lo(cx - w / 2, y), hi(cx + w / 2, y + h);
    theme_box(dl, lo, hi, kTheme.round_line, kTheme.panel_top, kTheme.panel_bottom, kTheme.edge, 1);
    const float used = key("a", hi.x - U(12), y + h / 2);
    kit_text(dl, g_fonts.heavy, size, lo.x + U(18), y + h / 2, IM_COL32_WHITE, what, hi.x - lo.x - U(36) - used);
}

// A penalty, or the shoot-out.
void hud_pens(ImDrawList* dl, SDL_Renderer* renderer, const MatchView& v, const MatchPlace& at, const HudPlan& p, const HudKey& key) {
    const float goal = at.x + at.w / 2 - at.h * 0.375f;  // the left of the DS's goal
    if (v.pens.on) hud_kicks(dl, renderer, v, ImVec2(p.x0, p.y0), goal - U(12) - p.x0);
    else if (!v.team[0].empty() && (!v.pens.choosing || !v.pens.protect)) hud_score(dl, v, at.x + at.w / 2, at.y);  // the goal to protect is there
    const float w = std::min(U(320), goal - U(14) - p.x0), h = U(88);
    for (int side = 0; side < 2; side++)
        if (!v.side[side].empty()) hud_card(dl, renderer, v.side[side][0], side, ImVec2(side ? p.x1 - w : p.x0, p.y1 - h), ImVec2(side ? p.x1 : p.x0 + w, p.y1), 1);
    if (v.pens.choosing) hud_aim(dl, v, at, key);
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
    const float cx = at.x + at.w / 2;
    dl->PushClipRect(ImVec2(at.x, at.y), ImVec2(at.x + at.w, at.y + at.h));
    const bool gamepad = gamepad_used_last();
    const Family family = family_of(connected_pad());
    const auto bound = [&](const char* button) { return list_items(get(binding_section(gamepad), button)); };
    const HudKey key = [&](const char* button, float right, float cy) {
        const std::vector<std::string> keys = bound(button);
        if (keys.empty()) return 0.0f;
        const InputView view = input_view(keys.front(), gamepad, family);
        const float kw = view_width(view);
        draw_view(dl, right - kw, cy, view, family, kSkInk);
        return kw + U(10);
    };
    if (v.scene == MatchScene::Scene || v.scene == MatchScene::Pens || v.banner != MatchBanner::None) {
        const int first = dl->VtxBuffer.Size;
        if (v.scene == MatchScene::Pens) hud_pens(dl, renderer, v, at, p, key);
        else if (v.pens.on) hud_kicks(dl, renderer, v, ImVec2(p.x0, p.y0), at.x + at.w / 2 - at.h * 0.375f - U(12) - p.x0);
        if (v.replay) {
            const char* const text = L("REPLAY");
            const float w = text_size(g_fonts.heavy, 20, text).x + U(32);
            theme_plate(dl, ImVec2(p.x0, p.y0), ImVec2(p.x0 + w, p.y0 + U(42)), Plate::Normal);
            kit_text(dl, g_fonts.heavy, 20, p.x0 + U(16), p.y0 + U(21), kTheme.accent, text, w);
        }
        if (v.spent[0] >= 0) hud_spent(dl, v, ImVec2(p.x0, p.y0 + (v.replay ? U(52) : v.pens.on ? U(142) : 0)));
        hud_shouts(dl, v, at.x, at.x + at.w, at.y, cx, at.y);
        for (const MatchButton& b : v.buttons) hud_go(dl, b, key);
        if (v.result.shown) hud_result(dl, renderer, v, at, p);
        if (v.goal.shown || v.banner != MatchBanner::None) {
            const float there = hud_enter(v.goal.shown ? -1 : int(v.banner));
            dl->PushClipRect(ImVec2(at.x, at.y), ImVec2(at.x + at.w * there, at.y + at.h), true);
            if (v.goal.shown) hud_goal(dl, renderer, v, at, p);
            else hud_whistle(dl, renderer, v, at, p);
            dl->PopClipRect();
        }
        for (int i = first; v.dark > 0 && i < dl->VtxBuffer.Size; i++)  // it goes with the scene's own fade
            dl->VtxBuffer[i].col = faded(dl->VtxBuffer[i].col, 1 - v.dark);
        dl->PopClipRect();
        g_u = saved_u;
        return -1;
    }
    const bool around = v.scene == MatchScene::Place || v.scene == MatchScene::Timeout;
    if (around) hud_tags(dl, v, p.x0, p.x1, p.y1);
    if (v.scene == MatchScene::Play || around) {
        for (const MatchButton& b : v.buttons) {
            if (around) {
                if (v.side[0].empty()) hud_go(dl, b, key);  // not while a player is moved: his card is there
                continue;
            }
            const ImVec2 under = hud_button(dl, b);
            const std::vector<std::string> keys = bound(b.what == MatchButton::Shot ? "b" : "select");
            if (keys.empty()) continue;
            const InputView view = input_view(keys.front(), gamepad, family);
            const float kw = view_width(view), right = std::min(under.x + kw / 2, p.x1);
            draw_view(dl, right - kw, under.y + U(18), view, family, kSkInk);
        }
        ImVec2 next(p.x0, p.y0);
        if (!v.map.empty()) {
            const ImVec2 end = hud_map(dl, v, next);
            next = ImVec2(end.x + U(8), p.y0);
            if (next.x + U(3 * 65 - 7) > cx - U(292)) next = ImVec2(p.x0, end.y + U(10));  // no room before the score
        }
        if (!v.tired.empty()) hud_tired(dl, renderer, v, next);
        const float w = std::min(U(320), (p.x1 - p.x0) * 0.36f), h = U(88);
        for (int side = 0; side < 2; side++) {
            if (v.side[side].empty()) continue;
            const ImVec2 lo(side ? p.x1 - w : p.x0, p.y1 - h), hi(lo.x + w, p.y1);
            hud_card(dl, renderer, v.side[side][0], side, lo, hi, hud_clear(v, lo, hi));
        }
    } else {
        const int listed = v.choosing ? int(v.commands.size()) : 0, n = listed + (v.choosing && v.back ? 1 : 0), rows = std::max(2, (n + 1) / 2);  // the band is never lower than for two
        const float gap = U(7), pull = U(36), cell = U(rows > 2 ? 46 : 57), h = U(48) + float(rows) * (cell + gap) - gap + U(10);
        // Over the DS's own boxes (OK, the power of a shot) only the two players and the bar stay, higher up.
        const float bottom = v.boxes ? p.above : at.y + at.h, top = bottom - h, slant = U(44);
        const ImVec2 middle[4] = {ImVec2(at.x, top), ImVec2(at.x + at.w, top), ImVec2(at.x + at.w, bottom), ImVec2(at.x, bottom)};
        if (!v.boxes) hud_quad(dl, middle, kTheme.plate_bottom, kTheme.ground, true);
        float text_x[2] = {};
        for (int side = 0; side < 2; side++) {
            const float in = side ? p.middle_x1 + U(4) : p.middle_x0 - U(4), dir = side ? 1.0f : -1.0f;
            const int element = v.side[side].empty() ? 0 : hud_element(v.side[side][0].element);
            const ImU32 light = kHudSide[element][0], dark = kHudSide[element][1];
            const float edge = in + dir * p.side_w, out = side ? at.x + at.w : at.x;
            if (side) {
                hud_quad(dl, {ImVec2(in, top), ImVec2(edge, top), ImVec2(edge, bottom), ImVec2(in + slant, bottom)}, dark, light, false);
                dl->AddRectFilled(ImVec2(edge - 1, top), ImVec2(out, bottom), light);
            } else {
                hud_quad(dl, {ImVec2(edge, top), ImVec2(in, top), ImVec2(in - slant, bottom), ImVec2(edge, bottom)}, light, dark, false);
                dl->AddRectFilled(ImVec2(out, top), ImVec2(edge + 1, bottom), light);
            }
            const float face = std::min(U(196), p.side_w * 0.58f);
            text_x[side] = edge - dir * (face - U(5));
        }
        hud_pull(dl, v, at.x, at.x + at.w, top, pull, text_x[0], text_x[1], p.middle_x0 - p.side_w, p.middle_x1 + p.side_w);
        for (int side = 0; side < 2; side++) {
            const float dir = side ? 1.0f : -1.0f, edge = (side ? p.middle_x1 + U(4) : p.middle_x0 - U(4)) + dir * p.side_w;
            const float face = std::min(U(196), p.side_w * 0.58f), info = p.side_w - face - U(26);
            for (size_t i = 0; i < v.side[side].size(); i++) {
                const MatchFighter& f = v.side[side][i];
                if (i > 0) {
                    const float my = top - U(28) - U(62) * float(i);
                    hud_more(dl, renderer, f, side, side ? std::min(edge, p.x1) : std::max(edge, p.x0), my, U(56), p.side_w * 0.8f);
                    continue;
                }
                hud_face(dl, renderer, f, ImVec2(side ? edge - face + U(4) : edge - U(4), bottom - face), face, side, 1);
                const float x = side ? text_x[side] - info : text_x[side], y = top + pull;
                kit_text(dl, g_fonts.heavy, 25, x, y + U(27), IM_COL32_WHITE, f.name.c_str(), info, side ? 1.0f : 0.0f);
                hud_gauges(dl, f, x, y + U(60), std::min(info, U(160)), U(24), 1);
            }
        }
        if (n > 0 || v.confirm) {
            HudChoice choice;
            choice.scene = v.scene, choice.focus = v.choosing ? v.focus : 0, choice.tp = v.side[0].empty() ? 0 : v.side[0][0].tp;
            choice.key = key;
            const float w = p.middle_x1 - p.middle_x0, col = (w - gap) / 2;
            if (v.confirm) hud_confirm(dl, v, ImVec2(p.middle_x0, top + U(48)), col, cell, gap, choice);
            const float down = n > 2 ? 0 : (cell + gap) / 2;  // one line of commands stays in the middle
            for (int i = 0; i < n; i++) {
                const ImVec2 lo(p.middle_x0 + float(i % 2) * (col + gap), top + U(48) + down + float(i / 2) * (cell + gap));
                const ImVec2 hi(lo.x + col, lo.y + cell);
                if (i < listed) hud_command(dl, v.commands[size_t(i)], i, lo, hi, choice);
                else hud_leave(dl, lo, hi, choice);
            }
        }
    }
    hud_shouts(dl, v, at.x, at.x + at.w, at.y, cx, at.y + hud_score_foot(v));
    if (!v.says.name.empty()) hud_says(dl, v.says, p.x0, p.x1, p.y0, cx, at.y + hud_score_foot(v));
    hud_score(dl, v, cx, at.y);
    hud_asks(dl, v, cx, at.y);
    if (around)
        hud_keys(dl, v, p.x1, p.y1, U(290), [&](const char* button, InputView& view) {
            std::string name(button);
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            const std::vector<std::string> keys = bound(name.c_str());
            if (!keys.empty()) view = input_view(keys.front(), gamepad, family);
            return !keys.empty();
        });
    if (around && v.told) hud_told(dl, v, cx, at.y + hud_score_foot(v) + U(4), p.x1 - p.x0 - U(330));
    dl->PopClipRect();
    g_u = saved_u;
    return g_kit.clicked;
}
