// The statistics of a match (native_stats.h) at half time and at its end, in the look of theme.h: the score between the
// crests, the figures of both teams as bars that share a line, the goals, and before another half ours who are tired.
// Included by ui.cpp only, after prematch_page.h.

namespace {

constexpr ImU32 kStatsTeam[2] = {rgba(30, 72, 190), rgba(150, 32, 40)}, kStatsBar[2] = {rgba(54, 118, 255), rgba(230, 66, 50)};

void stats_score(ImDrawList* dl, SDL_Renderer* renderer, const MatchScore& v, ImVec2 lo, ImVec2 hi) {
    const float cx = (lo.x + hi.x) / 2, cy = (lo.y + hi.y) / 2, h = hi.y - lo.y, mid = std::min(U(200), (hi.x - lo.x) * 0.16f), lean = U(16);
    const float side_w = (hi.x - lo.x) / 2 - mid, crest = std::min(h * 0.82f, side_w * 0.28f), pad = std::min(U(24), side_w * 0.05f);
    theme_panel(dl, lo, hi);
    for (int side = 0; side < 2; side++) {
        const float in = side ? cx + mid : cx - mid, round = U(kTheme.round_panel);
        const ImU32 deep = team_shade(kStatsTeam[side], kTheme.ground, 0.45f);
        const int first = dl->VtxBuffer.Size;
        if (side) {
            dl->PathLineTo(ImVec2(in + lean, lo.y));
            dl->PathArcTo(ImVec2(hi.x - round, lo.y + round), round, -IM_PI / 2, 0);
            dl->PathArcTo(ImVec2(hi.x - round, hi.y - round), round, 0, IM_PI / 2);
            dl->PathLineTo(ImVec2(in, hi.y));
        } else {
            dl->PathArcTo(ImVec2(lo.x + round, lo.y + round), round, IM_PI, IM_PI * 1.5f);
            dl->PathLineTo(ImVec2(in, lo.y));
            dl->PathLineTo(ImVec2(in - lean, hi.y));
            dl->PathArcTo(ImVec2(lo.x + round, hi.y - round), round, IM_PI / 2, IM_PI);
        }
        dl->PathFillConvex(IM_COL32_WHITE);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(lo.x, hi.y), kStatsTeam[side], deep);
        const float edge = side ? hi.x - pad - crest : lo.x + pad;
        if (SDL_Texture* t = kit_picture(renderer, v.crest[side]))
            dl->AddImage(as_texture_ref(t), ImVec2(std::floor(edge), std::floor(cy - crest / 2)), ImVec2(std::floor(edge) + crest, std::floor(cy - crest / 2) + crest));
        const float from = side ? in + lean + pad / 2 : edge + crest + pad * 0.7f, to = side ? edge - pad * 0.7f : in - lean - pad / 2;
        kit_text(dl, g_fonts.heavy, 34, from, cy, IM_COL32_WHITE, v.team[side].c_str(), to - from, side ? 1.0f : 0.0f);
        char text[12];
        std::snprintf(text, sizeof text, "%d", v.score[side]);
        const bool kicks = v.kicks[0] >= 0;
        const float x = side ? cx + U(18) : cx - mid + U(4), w = mid - U(26);
        kit_text(dl, g_fonts.heavy, 72, x, cy - (kicks ? U(12) : 0), IM_COL32_WHITE, text, w, 0.5f);
        if (kicks) {
            std::snprintf(text, sizeof text, "(%d)", v.kicks[side]);
            kit_text(dl, g_fonts.heavy, 22, x, hi.y - U(18), kTheme.accent, text, w, 0.5f);
        }
    }
    dl->AddRectFilled(ImVec2(cx - U(10), cy - U(3)), ImVec2(cx + U(10), cy + U(3)), kTheme.soft, U(1));
}

// One figure: ours on the left, theirs on the right, and between them who has the most of it.
void stats_line(ImDrawList* dl, float x, float y, float w, const char* label, const int (&value)[2], bool percent) {
    const int all = value[0] + value[1];
    for (int side = 0; side < 2; side++) {
        char text[16];
        std::snprintf(text, sizeof text, percent && all ? "%d %%" : "%d", value[side]);
        kit_text(dl, g_fonts.heavy, 26, side ? x + w - w * 0.25f : x, y, IM_COL32_WHITE, text, w * 0.25f, float(side));
    }
    kit_text(dl, g_fonts.text, 20, x + w * 0.27f, y, kTheme.ink, label, w * 0.46f, 0.5f);
    const ImVec2 lo(x, std::floor(y + U(19))), hi(x + w, lo.y + U(10));
    dl->AddRectFilled(lo, hi, kTheme.gauge, U(5));
    if (!all) return;
    const float cut = std::clamp(std::floor(x + w * float(value[0]) / float(all)), lo.x, hi.x), gap = U(1.5f);
    if (value[0]) dl->AddRectFilled(lo, ImVec2(value[1] ? cut - gap : hi.x, hi.y), kStatsBar[0], U(5), value[1] ? ImDrawFlags_RoundCornersLeft : ImDrawFlags_RoundCornersAll);
    if (value[1]) dl->AddRectFilled(ImVec2(value[0] ? cut + gap : lo.x, lo.y), hi, kStatsBar[1], U(5), value[0] ? ImDrawFlags_RoundCornersRight : ImDrawFlags_RoundCornersAll);
}

void stats_goal(ImDrawList* dl, SDL_Renderer* renderer, const StatsGoal& g, ImVec2 lo, ImVec2 hi) {
    const float h = hi.y - lo.y, cy = (lo.y + hi.y) / 2, face = std::min(h, (hi.x - lo.x) * 0.26f);
    dl->AddRectFilled(lo, hi, team_shade(kStatsTeam[g.side], kTheme.ground, 0.5f), U(kTheme.round_button));
    team_face(dl, renderer, g.who, lo, ImVec2(lo.x + face, hi.y), 0, U(kTheme.round_button), ImDrawFlags_RoundCornersLeft, false, 1);
    char when[16];
    const char* const half[5] = {"", L("1st half"), L("2nd half"), L("Extra time"), L("Extra time")};
    std::snprintf(when, sizeof when, "%02d:%02d", g.seconds / 60, g.seconds % 60);
    const float room = hi.x - lo.x - face - U(20), time = U(54), part = room > U(330) ? U(130) : 0, x = lo.x + face + U(10);
    const float css = std::min(22.0f, h / g_u * 0.5f), below = g.own ? h * 0.2f : 0;
    kit_text(dl, g_fonts.heavy, css, x, cy - below * 0.8f, IM_COL32_WHITE, g.who.name.c_str(), room - time - part - U(6));
    if (g.own) kit_text(dl, g_fonts.text, std::min(15.0f, css), x, cy + below * 1.2f, kTheme.accent, L("own goal"), room - time - part - U(6));
    if (part > 0) kit_text(dl, g_fonts.text, 17, hi.x - U(12) - time - part, cy, kTheme.soft, half[std::clamp(g.half, 0, 4)], part - U(8), 1);
    kit_text(dl, g_fonts.heavy, 18, hi.x - U(12) - time, cy, IM_COL32_WHITE, when, time, 1);
}

}  // namespace

int stats_page(Config& config, SDL_Renderer* renderer, const StatsView& v, const PageMouse& mouse) {
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1, gap = 14 * fit;
    if (!g_high_contrast) theme_ground(dl, ImVec2(f.W, f.H));
    const char* const title = v.over ? L("Full time") : v.extra ? L("Extra time") : L("Half time");
    kit_text(dl, g_fonts.heavy, 42, x0, 46 * fit, kTheme.title, title, f.cw);
    stats_score(dl, renderer, v, ImVec2(x0, 88 * fit), ImVec2(x1, 218 * fit));

    const bool tired = !v.tired.empty();
    const float a = 218 * fit + gap, b = f.H - (tired ? 200 : 62) * fit, half = (f.cw - gap) / 2;
    theme_panel(dl, ImVec2(x0, a), ImVec2(x0 + half, b));
    theme_panel(dl, ImVec2(x1 - half, a), ImVec2(x1, b));
    const float pad = U(20), in = a + 44 * fit;
    kit_text(dl, g_fonts.heavy, 20, x0 + pad, a + 24 * fit, kTheme.accent, L("The match"), half - 2 * pad);
    kit_text(dl, g_fonts.heavy, 20, x1 - half + pad, a + 24 * fit, kTheme.accent, L("Goals"), half - 2 * pad);
    const float step = std::min((b - in - 8 * fit) / 3, 96 * fit);
    const char* const names[3] = {L("Shots"), L("Techniques"), L("Possession")};
    const int(*values[3])[2] = {&v.shots, &v.techniques, &v.possession};
    for (int i = 0; i < 3; i++) stats_line(dl, x0 + pad, in + step * (float(i) + 0.5f) - 8 * fit, half - 2 * pad, names[i], *values[i], i == 2);

    // The goals in their order: one column, two when they are many. The last ones when even that is not enough.
    const int all = int(v.goals.size()), most = int((b - in - 6 * fit) / (34 * fit)), columns = all > std::min(most, 5) ? 2 : 1;
    const int rows = std::max(1, std::min(most, (all + columns - 1) / columns)), shown = std::min(all, rows * columns);
    const float left = x1 - half + pad, wide = (half - 2 * pad - gap * float(columns - 1)) / float(columns);
    const float line = std::min((b - in - 10 * fit) / float(rows), 62 * fit);
    if (!all) kit_text(dl, g_fonts.text, 20, left, (in + b) / 2 - 10 * fit, kTheme.soft, L("No goal yet"), half - 2 * pad, 0.5f);
    for (int i = 0; i < shown; i++) {
        const float x = left + (wide + gap) * float(i / rows), y = std::floor(in + line * float(i % rows));
        stats_goal(dl, renderer, v.goals[size_t(all - shown + i)], ImVec2(x, y), ImVec2(x + wide, std::floor(y + line - 6 * fit)));
    }

    if (tired) {
        const float up = b + 38 * fit, low = f.H - 62 * fit, w = (f.cw - 3 * gap) / 4;
        kit_text(dl, g_fonts.heavy, 20, x0, b + 21 * fit, kTheme.accent, L("The most tired"), f.cw);
        for (size_t i = 0; i < v.tired.size() && i < 4; i++) {
            const StatsTired& t = v.tired[i];
            const ImVec2 lo(std::floor(x0 + (w + gap) * float(i)), up), hi(lo.x + w, low);
            const float tall = hi.y - lo.y, face = std::min(tall, w * 0.36f), x = lo.x + face + U(12), room = hi.x - x - U(12), share = std::clamp(float(t.fp) / float(std::max(1, t.most)), 0.0f, 1.0f);
            theme_plate(dl, lo, hi, Plate::Normal);
            team_face(dl, renderer, t.who, lo, ImVec2(lo.x + face, hi.y), U(6), U(kTheme.round_line), ImDrawFlags_RoundCornersLeft, false, 1);
            char fp[24];
            std::snprintf(fp, sizeof fp, "%d %s", t.fp, L("FP"));
            const float y = lo.y + tall * 0.36f, bar = std::floor(lo.y + tall * 0.68f);
            kit_text(dl, g_fonts.heavy, 20, x, y, IM_COL32_WHITE, t.who.name.c_str(), room * 0.54f);
            kit_text(dl, g_fonts.heavy, 18, x + room * 0.56f, y, share < 0.5f ? kTheme.less : kTheme.ink, fp, room * 0.44f, 1);
            dl->AddRectFilled(ImVec2(x, bar), ImVec2(x + room, bar + U(9)), kTheme.gauge, U(5));
            if (share > 0) dl->AddRectFilled(ImVec2(x, bar), ImVec2(x + std::max(U(9), room * share), bar + U(9)), kTheme.fp, U(5));
        }
    }
    f.action("a", L("Continue"), kStatsGoOn, true);
    return f.end(v.dark);
}
