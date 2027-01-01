// The name entry in the looks of themes.h, over the same view and with the same areas as name_page.h: a box a letter, then the
// letters for a gamepad, the mouse or a finger.

int themed_name_page(Config& config, const NameView& v, const PageMouse& mouse) {
    Big b(config, mouse, v.theme);
    const bool player = v.use == NameUse::Player, text = v.use == NameUse::Text, orange = b.orange;
    const bool writes = !b.gamepad && !b.finger;  // who types needs no cursor
    b.ground(player ? L("Your name") : text ? L("Search a name") : L("Team name"), "shirt");
    if (!v.ready) return b.end(v.dark);
    if (!text) b.say(700, orange ? 29 : 38, 24, orange ? kEmberSoft : IM_COL32_WHITE, player ? L("On your save and in multiplayer") : L("In multiplayer"), 530, 1);

    constexpr float cx = 640, x = 160, w = 960, top = 90, tall = 70, step = 72, gap = 8;
    const float from = cx - (step * float(v.most) - gap) / 2, round = orange ? 0 : 8;
    const int length = int(v.letters.size());
    for (int i = 0; i < v.most; i++) {
        const float bx = from + step * float(i), bw = step - gap;
        const bool here = i == length;
        b.box(bx, top, bw, tall, orange ? kEmberDeep : b.look.border, round);
        b.frame(bx, top, bw, tall, here ? 4 : 2, v.refused ? b.look.less : here ? b.look.chosen_edge : orange ? kEmberLine : b.look.line, round);
        if (i < length) b.say(bx + 4, top + tall / 2, 42, orange ? IM_COL32_WHITE : b.look.title, v.letters[size_t(i)], bw - 8, 0.5f, Say::Bold);
    }
    const char* const said = v.refused ? L("The game does not accept this name.") : writes ? L("Type it on your keyboard.") : nullptr;
    if (said) b.say(x, 184, 24, v.refused ? b.look.less : orange ? IM_COL32_WHITE : b.look.ink, said, w, 0.5f, v.refused ? Say::Bold : Say::Plain);

    constexpr float under = 210, high = 78, pad = 16, h = high * float(kNameRows) - gap + 2 * pad;
    const float each = (w - 2 * pad + gap) / v.columns;
    big_card(b, x, under, w, h);
    for (size_t i = 0; i < v.keys.size(); i++) {
        const NameKey& k = v.keys[i];
        const float kx = x + pad + each * k.x, ky = under + pad + high * float(k.row), kw = each * k.width - gap, kh = high - gap;
        const bool chosen = b.gamepad && !b.finger && int(i) == v.cursor, hover = !chosen && b.zone(kx, ky, kw, kh, kNameKey + int(i));
        const bool set = k.kind == NameKeyKind::Capitals && (v.capitals || v.one_capital);
        b.box(kx, ky, kw, kh, chosen ? b.look.chosen : hover ? orange ? b.look.chosen : b.look.card_lit : orange ? kDsRow : b.look.cell, round);
        if (chosen || set) b.frame(kx, ky, kw, kh, chosen ? 4 : 3, chosen || orange ? b.look.chosen_edge : b.look.accent, round);
        const char* label = k.letter.c_str();
        switch (k.kind) {
            case NameKeyKind::Letter: break;
            case NameKeyKind::Capitals: label = v.capitals ? "A B C" : "A b c"; break;
            case NameKeyKind::Accents: label = v.accents ? "a b c" : "é à ç"; break;
            case NameKeyKind::Space: label = L("Space"); break;
            case NameKeyKind::Erase: label = L("Erase"); break;
            case NameKeyKind::Ok: label = L("Confirm"); break;
        }
        b.say(kx + 6, ky + kh / 2, k.kind == NameKeyKind::Letter ? 32.0f : 24.0f, chosen ? b.look.on_ink : orange ? IM_COL32_WHITE : b.look.ink, label, kw - 12, 0.5f, Say::Bold);
    }

    if (writes) {  // the keyboard writes: not the player's keys for the DS's buttons
        if (v.can_leave) b.action("b", L("Leave"), kNameBack, true, "Escape");
        b.action("start", L("Confirm"), kNameOk, true, "Return");
        b.action("x", L("Erase"), kNameErase, length > 0, "Backspace");
        return b.end(v.dark);
    }
    if (v.can_leave) b.action("b", L("Leave"), kNameBack);
    b.action("start", L("Confirm"), kNameOk);
    b.action("x", L("Erase"), kNameErase, length > 0);
    if (!v.accents) b.action("y", L("Capitals"), kNameCapitals);
    if (!b.finger) b.action("a", L("Type"), kNameKey + std::max(v.cursor, 0));
    return b.end(v.dark);
}
