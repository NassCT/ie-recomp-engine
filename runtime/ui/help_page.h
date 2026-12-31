// The game's help as one page (native_help.h), in the look of theme.h: the subjects on the left, the one chosen beside
// them. A page that speaks of the DS's controls is our card, what each element beats is drawn, the others are the
// cartridge's pictures. Included by ui.cpp only, after page_parts.h.

namespace {

// The names of the subjects, which the cartridge has in pictures only: by its own numbers.
const char* help_subject(bool ie1, int tab, int number) {
    const char* const first[kHelpSubjects] = {L("First steps"), L("Duels"), L("Elements"), L("Burning phase"), L("Time-out"), L("Techniques"),
                                              L("Formation"), L("Items"), L("Learning"), L("Nice play bonus"), L("Tips 1"), L("Tips 2")};
    const char* const second[kHelpSubjects] = {L("First steps"), L("Passes"), L("Attack"), L("Match 1"), L("Match 2"), L("Match 3"),
                                               L("Two faces"), L("Blocks"), L("The T sign"), L("Elements"), L("Techniques"), L("Tips")};
    const char* const system[kHelpSubjects] = {L("Recovery"), L("Multiplayer"), L("Downloads"), L("Recruiting"), L("Transfers"), L("Connections"),
                                               L("Friendly matches"), L("Passing on"), L("Training"), ie1 ? L("Inabikari centre") : L("Osaka centre"), L("Glossary 1"), L("Glossary 2")};
    // Through a pointer: GCC 13 reads the first name every time when the array itself is chosen, then indexed.
    const char* const* const names = tab ? system : ie1 ? first : second;
    return names[std::clamp(number, 0, kHelpSubjects - 1)];
}

// What each element beats: the next one, clockwise.
void help_wheel(ImDrawList* dl, ImVec2 lo, ImVec2 hi, float fit) {
    const float pad = 30 * fit, wide = hi.x - lo.x - 2 * pad;
    kit_text(dl, g_fonts.heavy, 28, lo.x + pad, lo.y + 42 * fit, kTheme.title, L("The elements"), wide * 0.8f);
    const char* const said = L("Every player and every technique has an element. Each one beats the next:");
    text_at(dl, g_fonts.text, 21, ImVec2(lo.x + pad, lo.y + 70 * fit), kTheme.ink, said, wide);
    const float top = lo.y + 80 * fit + text_size(g_fonts.text, 21, said, wide).y, side = 96 * fit;
    const ImVec2 mid((lo.x + hi.x) / 2, (top + hi.y - 20 * fit) / 2), away(std::min(wide * 0.3f, 200 * fit), std::min((hi.y - top) * 0.28f, 130 * fit));
    constexpr int kOrder[4] = {3, 2, 1, 4};  // fire, wood, wind, earth
    const ImVec2 at[4] = {{mid.x - away.x, mid.y - away.y}, {mid.x + away.x, mid.y - away.y}, {mid.x + away.x, mid.y + away.y}, {mid.x - away.x, mid.y + away.y}};
    for (int i = 0; i < 4; i++) {
        const ImVec2 a = at[i], b = at[(i + 1) % 4], c(a.x - side / 2, a.y - side / 2), d(a.x + side / 2, a.y + side / 2);
        const ImU32 col = kTheme.element[kOrder[i]];
        dl->AddRectFilled(c, d, col, 16 * fit);
        team_element_icon(dl, kOrder[i], a, side * 0.58f, IM_COL32_WHITE, col);
        const char* const name = team_element(kOrder[i]);
        const float room = side * 1.1f;
        kit_text(dl, g_fonts.heavy, 22, i == 0 || i == 3 ? c.x - 14 * fit - room : d.x + 14 * fit, a.y, kTheme.title, name, room, i == 0 || i == 3 ? 1.0f : 0.0f);
        // The arrow, between the two squares.
        const float far = std::max(std::fabs(b.x - a.x), std::fabs(b.y - a.y)), clear = side / 2 + 14 * fit, tip = 16 * fit;
        const ImVec2 way((b.x - a.x) / far, (b.y - a.y) / far), from(a.x + way.x * clear, a.y + way.y * clear), to(b.x - way.x * clear, b.y - way.y * clear);
        dl->AddLine(from, ImVec2(to.x - way.x * tip, to.y - way.y * tip), kTheme.on, 6 * fit);
        dl->AddTriangleFilled(to, ImVec2(to.x - way.x * tip * 1.3f - way.y * tip, to.y - way.y * tip * 1.3f + way.x * tip),
                              ImVec2(to.x - way.x * tip * 1.3f + way.y * tip, to.y - way.y * tip * 1.3f - way.x * tip), kTheme.on);
    }
}

// The page before is large, and made again when it comes back.
void help_picture_changed(uint32_t id) {
    static uint32_t last = 0;
    if (last == id) return;
    if (const auto old = g_kit.pictures.find(last); old != g_kit.pictures.end()) SDL_DestroyTexture(old->second), g_kit.pictures.erase(old);
    last = id;
}

// A page of the cartridge, or one of our cards in its place.
void help_picture(Config& config, SDL_Renderer* renderer, const HelpView& v, ImVec2 a, ImVec2 b, float round) {
    const float s = (b.x - a.x) / 256;
    const bool card = !v.marks.empty() && v.marks[0].what >= ControlPicture::Announce;
    if (SDL_Texture* const t = card ? nullptr : kit_texture(renderer, v.picture_id, v.picture, kHelpWidth, kHelpHeight))
        ImGui::GetBackgroundDrawList()->AddImageRounded(as_texture_ref(t), a, b, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, round);
    for (const ControlMark& mark : v.marks) {
        const float k = g_overlay_scale;
        const SDL_FRect at{(a.x + float(mark.x) * s) / k, (a.y + float(mark.y) * s) / k, float(mark.w) * s / k, float(mark.h) * s / k};
        control_picture(config, mark, at, at);
    }
}

}  // namespace

int themed_help_page(Config& config, SDL_Renderer* renderer, const HelpView& v, const PageMouse& mouse);  // themed_help.h

int help_page(Config& config, SDL_Renderer* renderer, const HelpView& v, const PageMouse& mouse) {
    if (v.theme != PageTheme::None) return themed_help_page(config, renderer, v, mouse);
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1, top = 92 * fit, bottom = f.H - 62 * fit;
    float x = page_title(f, L("Help"));
    if (!v.ready) return f.end(v.dark);
    help_picture_changed(v.picture_id);

    x += f.key("l", x, 50 * fit) + U(10);
    x = page_tab(dl, x, 50 * fit, L("Controls"), v.tab == 0, true, kHelpTab);
    x = page_tab(dl, x, 50 * fit, L("System"), v.tab == 1, true, kHelpTab + 1);
    f.key("r", x + U(2), 50 * fit);

    const float side = f.cw * 0.28f, gap = 7 * fit, h = (bottom - top + gap) / kHelpSubjects;
    for (int i = 0; i < v.count; i++) {
        const ImVec2 lo(x0, top + h * float(i)), hi(x0 + side, lo.y + h - gap);
        const bool on = i == v.subject, hover = !on && kit_zone(lo, hi, kHelpSubject + i);
        theme_plate(dl, lo, hi, on ? Plate::Chosen : hover ? Plate::Hover : v.known[i] ? Plate::Normal : Plate::Off);
        kit_text(dl, g_fonts.heavy, 19, lo.x + 18 * fit, (lo.y + hi.y) / 2, on ? kTheme.on_ink : v.known[i] ? kTheme.title : kTheme.off_ink,
                 v.known[i] ? help_subject(v.ie1, v.tab, v.number[i]) : "?", side - 36 * fit);
    }

    // The page keeps the shape of a DS screen, in the middle of its frame.
    const ImVec2 lo(x0 + side + 24 * fit, top), hi(x1, bottom);
    theme_panel(dl, lo, hi);
    const bool more = v.pages > 1;
    if (v.count && !v.known[v.subject]) {
        const char* const said = L("The story has not explained this yet.");
        kit_text(dl, g_fonts.text, 21, lo.x + 20 * fit, (lo.y + hi.y) / 2, kTheme.soft, said, hi.x - lo.x - 40 * fit, 0.5f);
    } else {
        const ImVec2 in(lo.x + 14 * fit, lo.y + 14 * fit), out(hi.x - 14 * fit, hi.y - (more ? 40 : 14) * fit);
        if (v.wheel) {
            help_wheel(dl, lo, ImVec2(hi.x, out.y), fit);
        } else {
            const float s = std::min((out.x - in.x) / 256, (out.y - in.y) / 192), w = 256 * s, tall = 192 * s;
            const ImVec2 a(std::floor((in.x + out.x - w) / 2), std::floor((in.y + out.y - tall) / 2)), b(a.x + w, a.y + tall);
            help_picture(config, renderer, v, a, b, U(kTheme.round_line));
        }
        if (more) kit_zone(in, out, kHelpNext);
        if (more) {  // where we are in the subject: a dot a page
            const float cy = hi.y - 20 * fit, step = 22 * fit;
            for (int i = 0; i < v.pages; i++)
                dl->AddCircleFilled(ImVec2((lo.x + hi.x) / 2 + step * (float(i) - float(v.pages - 1) / 2), cy), (i == v.page ? 7 : 5) * fit, i == v.page ? kTheme.on : kTheme.gauge);
        }
    }

    f.action("b", L("Leave"), kHelpBack, true);
    if (more) f.action("a", L("Next page"), kHelpNext, true);
    return f.end(v.dark);
}
