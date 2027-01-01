// The name entry as one page (native_name.h), in the look of theme.h: the letters of the name, and a keyboard for a gamepad
// and the mouse. Included by ui.cpp only, after page_parts.h.

int themed_name_page(Config& config, const NameView& v, const PageMouse& mouse);  // themed_name.h

int name_page(Config& config, SDL_Renderer*, const NameView& v, const PageMouse& mouse) {
    if (v.theme != PageTheme::None) return themed_name_page(config, v, mouse);
    KitFrame f(config, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, middle = (f.x0 + f.x1) / 2;
    const bool player = v.use == NameUse::Player, text = v.use == NameUse::Text;
    const float x = page_title(f, player ? L("Your name") : text ? L("Search a name") : L("Team name"));
    if (!v.ready) return f.end(v.dark);
    if (!text) kit_text(dl, g_fonts.text, 20, x, 50 * fit, kTheme.soft, player ? L("On your save and in multiplayer") : L("In multiplayer"), f.x1 - x);

    // The name: a box a letter.
    const float box = 60 * fit, gap = 6 * fit, tall = 74 * fit, top = 112 * fit;
    const float from = middle - (box * float(v.most) + gap * float(v.most - 1)) / 2;
    const int length = int(v.letters.size());
    for (int i = 0; i < v.most; i++) {
        const ImVec2 lo(std::floor(from + (box + gap) * float(i)), top), hi(lo.x + box, top + tall);
        theme_box(dl, lo, hi, kTheme.round_line, kTheme.off, kTheme.off, v.refused ? kTheme.less : i == length ? kTheme.on : kTheme.edge, i == length ? 3.0f : 1.0f);
        if (i < length) kit_text(dl, g_fonts.heavy, 36, lo.x, (lo.y + hi.y) / 2, kTheme.title, v.letters[size_t(i)].c_str(), box, 0.5f);
    }
    const char* const said = v.refused ? L("The game does not accept this name.") : f.gamepad ? "" : L("Type it on your keyboard.");
    if (*said) kit_text(dl, g_fonts.text, 21, f.x0, top + tall + 32 * fit, v.refused ? kTheme.less : kTheme.ink, said, f.x1 - f.x0, 0.5f);

    // The keyboard.
    const float wide = 780 * fit, each = wide / v.columns, h = 60 * fit, keys = 258 * fit, left = middle - wide / 2, space = 6 * fit;
    for (int i = 0; i < int(v.keys.size()); i++) {
        const NameKey& k = v.keys[size_t(i)];
        const ImVec2 lo(std::floor(left + each * k.x), std::floor(keys + h * float(k.row))), hi(std::floor(left + each * (k.x + k.width) - space), lo.y + h - space);
        // Someone who types needs no cursor.
        const bool on = f.gamepad && i == v.cursor, hover = !on && kit_zone(lo, hi, kNameKey + i);
        theme_plate(dl, lo, hi, on ? Plate::Chosen : hover ? Plate::Hover : Plate::Normal, kTheme.round_button);
        const bool set = k.kind == NameKeyKind::Capitals && (v.capitals || v.one_capital);
        if (!on && (set || k.kind == NameKeyKind::Ok)) outline(dl, lo, hi, kTheme.lean, kTheme.on, U(2), -1, U(kTheme.round_button));
        const char* label = k.letter.c_str();
        switch (k.kind) {
            case NameKeyKind::Letter: break;
            case NameKeyKind::Capitals: label = v.capitals ? "A B C" : "A b c"; break;
            case NameKeyKind::Accents: label = v.accents ? "a b c" : "é à ç"; break;
            case NameKeyKind::Space: label = L("Space"); break;
            case NameKeyKind::Erase: label = L("Erase"); break;
            case NameKeyKind::Ok: label = L("Confirm"); break;
        }
        const bool letter = k.kind == NameKeyKind::Letter;
        kit_text(dl, letter ? g_fonts.label : g_fonts.heavy, letter ? 23 : 18, lo.x + U(4), (lo.y + hi.y) / 2, on ? kTheme.on_ink : kTheme.title, label, hi.x - lo.x - U(8), 0.5f);
    }

    if (!f.gamepad) {  // the keyboard writes: not the player's keys for the DS's buttons
        if (v.can_leave) f.action_of("Escape", L("Leave"), kNameBack);
        f.action_of("Return", L("Confirm"), kNameOk);
        f.action_of("Backspace", L("Erase"), kNameErase);
        return f.end(v.dark);
    }
    if (v.can_leave) f.action("b", L("Leave"), kNameBack, true);
    f.action("start", L("Confirm"), kNameOk, true);
    if (!v.accents) f.action("y", L("Capitals"), kNameCapitals, true);
    f.action("x", L("Erase"), kNameErase, true);
    f.action("a", L("Type"), kNameKey + std::max(v.cursor, 0), true);
    return f.end(v.dark);
}
