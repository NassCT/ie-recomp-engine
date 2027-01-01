// The two screens of a training spot in the looks of themes.h, over the same view and with the same areas as train_page.h: the
// team with what the training costs each and how far they can still go, then what it gave. The training centres of
// osaka_page.h are below.

namespace {

void themed_trainee(const Big& b, SDL_Renderer* renderer, const TrainView& v, int i, float x, float y, float w, float h, bool free) {
    const TrainPlayer& p = v.players[i];
    const bool orange = b.orange, on = v.player == i, off = p.why == TrainWhy::Full, hover = free && !off && b.zone(x, y, w, h, kTrainPick + i);
    const float cy = y + h / 2 - (orange ? 2 : 0), face = h - 8, name = x + 16 + face + 12, stat = x + w * 0.5f, right = x + w - 22;
    b.row(x, y, w, h, on, !off, hover);
    big_face(b, renderer, p.who, x + 16, cy - face / 2, face, off ? 0.5f : 1);
    const ImU32 ink = b.row_ink(on, !off), more = on || orange ? IM_COL32_WHITE : b.look.more, less = orange ? rgba(84, 14, 0) : on ? rgba(255, 214, 208) : b.look.less;
    const float css = orange ? 24 : 23, small = orange ? 24 : 19;
    char text[96];
    b.say(name, cy, css, ink, p.who.name, stat - name - 84, 0, orange ? Say::Plain : Say::Bold);
    std::snprintf(text, sizeof text, "%s %d", L("Lv."), p.who.level);
    b.say(stat - 78, cy, small, ink, text, 70, 1);
    const float after = stat + 14 + b.say(stat + 14, cy, orange ? 24 : 27, ink, std::to_string(p.stat), 56, 0, Say::Bold) + 12;
    if (off) std::snprintf(text, sizeof text, "%s", L("At their best"));
    else std::snprintf(text, sizeof text, L("up to +%d"), p.room);
    b.say(after, cy, small, off ? ink : more, text, right - (off ? 0 : 74) - after, 0, orange ? Say::Plain : Say::Bold);
    if (!off) b.say(right - 66, cy, css, p.why == TrainWhy::Money ? less : ink, std::to_string(p.price), 66, 1, Say::Bold);
}

// What the training gave: the player, the trained stat in large, then all of them.
void themed_trained(const Big& b, SDL_Renderer* renderer, const TrainView& v) {
    constexpr float y = 96, h = 526, left = 400, x = 468, w = 768, foot = 92;
    const bool orange = b.orange;
    const ImU32 title = big_strong(b), quiet = big_quiet(b), head = big_heading(b);
    char text[64];
    big_card(b, 44, y, left, h);
    if (orange) b.box(48, y + 4, left - 8, h - foot, kEmberFace);
    else card_ground(b, 44, y, left, h - foot, v.who.element, 10, ImDrawFlags_RoundCornersTop);
    b.picture(renderer, v.who, 52, y + 30, left - 16, h - foot - 30);
    b.say(66, y + h - 58, 36, title, v.who.name, left - 44, 0, orange ? Say::Plain : Say::Bold);
    std::snprintf(text, sizeof text, L("Level %d"), v.who.level);
    b.say(66, y + h - 24, orange ? 24 : 22, quiet, text, left - 44);

    big_card(b, x, y, w, h);
    const int before = v.before[v.stat], after = v.after[v.stat];
    const float in = x + 28, right = x + w - 28, big = y + 92;
    b.say(in, y + 34, orange ? 24 : 27, head, kit_stat(v.stat), 380, 0, Say::Bold);
    if (v.full) b.say(right - 300, y + 34, orange ? 24 : 21, quiet, L("At their best"), 300, 1, orange ? Say::Plain : Say::Bold);
    float at = in + b.say(in, big, 60, quiet, std::to_string(before), 170, 0, Say::Bold) + 24;
    const ImVec2 arrow[] = {b.at(at, big - 11), b.at(at + 11, big), b.at(at, big + 11)};
    b.dl->AddPolyline(arrow, 3, head, 0, 5 * b.s);
    at += 36;
    at += b.say(at, big, 60, title, std::to_string(after), 170, 0, Say::Bold) + 22;
    std::snprintf(text, sizeof text, "%+d", after - before);
    b.say(at, big + 6, 36, after > before ? b.look.more : quiet, text, right - at, 0, Say::Bold);

    constexpr float first = y + 140, step = (h - 152) / kTrainStats;
    for (int i = 0; i < kTrainStats; i++) {
        const float cy = first + step * (float(i) + 0.5f), css = orange ? 24 : 22;
        const int more = v.after[i] - v.before[i];
        const bool here = i == v.stat;
        if (here) big_band(b, in - 12, cy - step / 2 + 2, right - in + 24, step - 4), b.frame(in - 12, cy - step / 2 + 2, right - in + 24, step - 4, 2, head, orange ? 0 : 6);
        b.say(in, cy, css, here ? title : quiet, kit_stat(i), 190, 0, orange ? Say::Plain : Say::Bold);
        const float gx = in + 204, room = right - 130 - gx;
        big_part(b, gx, cy - 5, room, 10, float(std::min(v.before[i], v.after[i])) / 99, float(std::max(more, 0)) / 99);
        b.say(right - 118, cy, css, title, std::to_string(v.after[i]), 58, 1, Say::Bold);
        if (!more) continue;
        std::snprintf(text, sizeof text, "%+d", more);
        b.say(right - 54, cy, css, more > 0 ? b.look.more : b.look.less, text, 54, 1, Say::Bold);
    }
}

}  // namespace

int themed_train_page(Config& config, SDL_Renderer* renderer, const TrainView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    char text[256];
    std::snprintf(text, sizeof text, "%s : %s", L("Training"), kit_stat(v.stat));
    b.ground(v.ready ? text : "", "star");
    if (!v.ready) return b.end(v.dark);
    if (v.mode == TrainMode::Done) {
        themed_trained(b, renderer, v);
        b.action("a", L("OK"), kTrainOk);
        return b.end(v.dark);
    }
    std::snprintf(text, sizeof text, "%s  %d", v.money_word.c_str(), v.money);
    big_aside(b, text, 500);

    const bool sure = v.mode == TrainMode::Sure, orange = b.orange;
    constexpr float x = 44, y = 98, gap = 24, w = (1192 - gap) / kTrainColumns, step = 65;
    for (int c = 0; c < kTrainColumns; c++) big_box(b, x + (w + gap) * float(c), y, w, step * float(kTrainPlayers / kTrainColumns) - 5);
    for (int i = 0; i < kTrainPlayers; i++)
        if (v.players[i].who.uid) themed_trainee(b, renderer, v, i, x + (w + gap) * float(i % kTrainColumns), y + step * float(i / kTrainColumns), w, step - 5, !sure);

    const TrainPlayer& p = v.players[v.player];
    const bool fine = p.why == TrainWhy::Fine;
    b.action("b", sure ? L("Back") : L("Leave"), kTrainBack);
    if (!sure) b.action("a", L("Train"), kTrainOk, fine);
    const char* const why = p.why == TrainWhy::Full ? L("This stat cannot go any higher.") : !fine ? L("Not enough points") : v.hard ? L("Hard training: dearer, it gives more.") : "";
    b.say(56, orange ? 661 : 675, 24, !fine ? b.look.less : big_ink(b), why, b.right - 80);
    if (sure) {
        std::snprintf(text, sizeof text, L("Train %s's %s for %d?"), p.who.name.c_str(), kit_stat(v.stat), p.price);
        const int before = g_kit.clicked;
        b.question(text, v.yes, {.yes = kTrainYes, .no = kTrainNo});
        big_elsewhere(before, kTrainBack);
    }
    return b.end(v.dark);
}

int themed_osaka_page(Config& config, SDL_Renderer* renderer, const OsakaView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    b.ground(v.ie1 ? L("Inabikari centre") : L("Osaka centre"), "star");
    if (!v.ready) return b.end(v.dark);
    const bool orange = b.orange;
    constexpr float x = 44, y = 96, w = 1192, h = 526;
    const auto sign = [&](int stat, float cx, float cy, float side, ImU32 col, ImU32 cut) { b.mark(stat < kOsakaFp ? kTeamStatIcons[stat] : stat == kOsakaFp ? "heart" : "star", cx, cy, side, col, cut); };

    if (v.done) {
        const float cy = y + 34;
        big_card(b, x, y, w, 68);
        float at = x + 24 + b.say(x + 24, cy, orange ? 36 : 32, big_strong(b), osaka_section(v.section), 420, 0, orange ? Say::Plain : Say::Bold) + 40;
        for (int k = 0; k < osaka_stats(v.section); k++) {
            const int stat = osaka_raises(v.section, k);
            sign(stat, at + 14, cy, 28, big_heading(b), orange ? kEmber : b.look.border);
            at += 36 + b.say(at + 36, cy, 24, big_ink(b), osaka_stat(stat), 250, 0, orange ? Say::Plain : Say::Bold) + 32;
        }
        const int all = int(v.players.size()), columns = all > 6 ? 4 : 2, rows = std::max(1, (all + columns - 1) / columns);
        constexpr float first = y + 88, gap = 14;
        const float tall = std::min((y + h - first + gap) / float(rows), 124.0f), cw = (w - gap * float(columns - 1)) / float(columns);
        for (int i = 0; i < all; i++) {
            const OsakaView::Player& p = v.players[size_t(i)];
            const float px = x + (cw + gap) * float(i % columns), py = first + tall * float(i / columns), ph = tall - gap;
            const float left = big_player(b, renderer, p.who, px, py, cw, ph, false, false), room = px + cw - 14 - left;
            const int stats = osaka_stats(v.section);
            b.say(left, py + ph * (stats > 1 ? 0.19f : 0.28f), orange ? 24 : 22, big_strong(b), p.who.name, room, 0, orange ? Say::Plain : Say::Bold);
            for (int k = 0; k < stats; k++) {
                const float ly = py + ph * (stats > 1 ? 0.49f + 0.27f * float(k) : 0.66f), css = orange ? 24 : 21;
                sign(osaka_raises(v.section, k), left + 10, ly, 20, orange ? IM_COL32_WHITE : b.look.accent, orange ? b.look.row : b.look.border);
                b.say(left + 28, ly, css, big_ink(b), std::to_string(p.before[k] + p.gain[k]), room * 0.5f - 28, 1, Say::Bold);
                b.say(left + room * 0.5f, ly, css, p.gain[k] > 0 ? orange ? rgba(190, 255, 170) : b.look.more : big_quiet(b), "+" + std::to_string(p.gain[k]), room * 0.5f, 1, Say::Bold);
            }
        }
        b.action("a", L("Continue"), kOsakaGo);
        return b.end(v.dark);
    }

    const int all = int(v.sections.size());
    constexpr int kAcross = 3;
    constexpr float gap = 20;
    const int rows = std::max(1, (all + kAcross - 1) / kAcross);
    const float cw = (w - gap * (kAcross - 1)) / kAcross, ch = std::min((h + gap) / float(rows), 290.0f) - gap;
    for (int i = 0; i < all; i++) {
        const OsakaView::Section& s = v.sections[size_t(i)];
        const float cx = x + (cw + gap) * float(i % kAcross), cy = y + (ch + gap) * float(i / kAcross);
        const bool on = i == v.chosen, hover = !on && b.zone(cx, cy, cw, ch, kOsakaSection + i);
        big_card(b, cx, cy, cw, ch);
        const float edge = orange ? 4 : 0;
        if (hover) b.box(cx + edge, cy + edge, cw - 2 * edge, ch - 2 * edge, orange ? kEmberBand : b.look.card_lit, 10);
        b.say(cx + 22, cy + 36, orange ? 36 : 30, s.open ? big_strong(b) : b.look.off, osaka_section(s.id), cw - 84, 0, orange ? Say::Plain : Say::Bold);
        const ImU32 ground = orange ? kEmber : b.look.border;
        if (!s.open) b.mark("lock", cx + cw - 36, cy + 36, 24, b.look.off, ground);
        const int stats = osaka_stats(s.id);
        const float each = (cw - 40) / float(stats), middle = cy + ch * 0.55f;
        for (int k = 0; k < stats; k++) {
            const int stat = osaka_raises(s.id, k);
            const float sx = cx + 20 + each * float(k);
            sign(stat, sx + each / 2, middle, 66, s.open ? big_heading(b) : b.look.off, ground);
            b.say(sx, middle + 62, orange ? 24 : 22, s.open ? big_ink(b) : b.look.off, osaka_stat(stat), each - 4, 0.5f, orange ? Say::Plain : Say::Bold);
        }
        if (on) b.frame(cx - 4, cy - 4, cw + 8, ch + 8, 4, b.look.chosen_edge, orange ? 0 : 12);
    }
    b.action("b", L("Leave"), kOsakaBack);
    b.action("a", L("Train"), kOsakaGo, all && v.sections[size_t(v.chosen)].open);
    return b.end(v.dark);
}
