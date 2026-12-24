// The place and the objective beside the map of the field (ntr/field_map.h), in the colours of theme.h. Included by ui.cpp
// only, after native_kit.h.

float map_words_height() { return kMapWordsHeight * std::clamp(g_ui_scale, 0.85f, 1.25f); }

// `map`: where the map is, in the window's `size`; `shown`: 0 to 1.
void field_map(Config& config, const FieldMapView& v, const SDL_FRect& map, SDL_FPoint size, float shown) {
    if (!g_session.config) g_session.config = &config;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const float saved_u = g_u, k = g_overlay_scale;
    g_u = std::min(size.y / 720, size.x / 960) * k * std::clamp(g_ui_scale, 0.85f, 1.25f);
    const ImVec2 a(map.x * k, map.y * k), b((map.x + map.w) * k, (map.y + map.h) * k);
    const float W = size.x * k, H = size.y * k, pad = U(12), edge = U(2);

    // As wide as the map, or more when it is small; over it when it is in the lower half of the window, below it else.
    // An objective is two lines at most, wider when it is long.
    const float most = W - U(16), line = text_size(g_fonts.text, 16, "A").y;
    float wide = std::min(std::max(b.x - a.x + 2 * edge, U(236)), most);
    while (wide < std::min(U(440), most) && text_size(g_fonts.text, 16, v.objective.c_str(), wide - 2 * pad).y > 2.5f * line) wide = std::min(wide + U(24), most);
    const float words = wide - 2 * pad;
    const float place = v.place.empty() ? 0 : U(20), gap = v.place.empty() || v.objective.empty() ? 0 : U(4);
    const ImVec2 told = v.objective.empty() ? ImVec2() : text_size(g_fonts.text, 16, v.objective.c_str(), words);
    const float high = place + gap + told.y + U(16);
    const bool over = (a.y + b.y) / 2 > H / 2, right = (a.x + b.x) / 2 > W / 2;
    const float x = right ? b.x + edge - wide : a.x - edge, y = over ? a.y - U(6) - high : b.y + U(6);
    const ImVec2 lo(std::clamp(x, U(8), std::max(U(8), W - wide - U(2))), std::clamp(y, U(4), std::max(U(4), H - high - U(4)))), hi(lo.x + wide, lo.y + high);

    const int first = dl->VtxBuffer.Size;
    outline(dl, ImVec2(a.x - edge, a.y - edge), ImVec2(b.x + edge, b.y + edge), kTheme.lean, kTheme.plate_top, U(4), -1, U(3));
    theme_plate(dl, lo, hi, Plate::Normal, kTheme.round_button);
    float top = lo.y + U(8);
    if (place > 0) kit_text(dl, g_fonts.heavy, 18, lo.x + pad, top + place / 2, kTheme.title, v.place.c_str(), words);
    top += place + gap;
    if (told.y > 0) text_at(dl, g_fonts.text, 16, ImVec2(lo.x + pad, top), kTheme.accent, v.objective.c_str(), words);
    const float light = std::clamp(v.light * shown, 0.0f, 1.0f);
    for (int i = first; i < dl->VtxBuffer.Size; i++) dl->VtxBuffer[i].col = faded(dl->VtxBuffer[i].col, light);
    g_u = saved_u;
}
