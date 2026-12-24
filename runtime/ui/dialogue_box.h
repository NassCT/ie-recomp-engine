// The story's dialogue box drawn by the port (ntr/dialogue_box.h), in Solo's blue. Included by ui.cpp only, after
// native_kit.h.

namespace {

std::unordered_map<uint64_t, SDL_Texture*> g_dialogue_textures;  // by picture

SDL_Texture* dialogue_texture(SDL_Renderer* renderer, const DialoguePicture& p) {
    SDL_Texture*& t = g_dialogue_textures[p.id];
    if (t || p.w <= 0 || p.h <= 0) return t;
    t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, p.w, p.h);
    if (!t) return nullptr;
    SDL_UpdateTexture(t, nullptr, p.rgba.data(), p.w * 4);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
    return t;
}

ImU32 dialogue_ink(uint32_t rgb, float alpha = 1) { return rgba(rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255, alpha); }

// The screen's own fade takes the box with the rest: what was drawn since `from` lets the game's picture through.
void dialogue_fade(ImDrawList* dl, int from, float light) {
    if (light >= 1) return;
    for (int i = from; i < dl->VtxBuffer.Size; i++) {
        ImU32& c = dl->VtxBuffer[i].col;
        c = (c & ~IM_COL32_A_MASK) | ImU32(float(c >> IM_COL32_A_SHIFT) * light) << IM_COL32_A_SHIFT;
    }
}

// The width of a row, and its letters up to `shown` when there is a list to draw them in.
float dialogue_row(ImDrawList* dl, const std::vector<DialogueLetter>& row, float px, ImVec2 at, int shown) {
    ImFont* font = g_fonts.bold;
    float x = at.x;
    int k = 0;
    for (const DialogueLetter& l : row) {
        char text[5] = {};
        ImTextCharToUtf8(text, l.c);
        if (dl && k++ < shown && l.c != ' ') dl->AddText(font, px, ImVec2(x, at.y), dialogue_ink(l.rgb), text);
        x += font->CalcTextSizeA(px, FLT_MAX, 0, text).x;
    }
    return x - at.x;
}

// The badge on the corner of the box: a ball with a bolt, as the cartridge's. Dim while the letters come, it lights up
// and blinks in the game's own time once a button goes on.
void dialogue_badge(ImDrawList* dl, ImVec2 c, float r, bool lit, float beat) {
    constexpr float kBolt[][2] = {{10.4f, 1.5f}, {17.4f, 1.5f}, {13.6f, 9.4f}, {19.6f, 9.4f}, {7.6f, 22.5f}, {10.6f, 13.4f}, {5, 13.4f}};
    const int round = 40;
    const float light = lit ? 0.3f + 0.7f * beat : 0;
    if (lit) {
        for (const float reach : {0.7f, 0.45f, 0.2f}) dl->AddCircleFilled(c, r * (1 + reach * light), rgba(255, 196, 60, 0.13f * light), round);
    }
    dl->AddCircleFilled(ImVec2(c.x, c.y + U(2)), r + U(1.5f), rgba(0, 0, 0, 0.45f), round);
    dl->PathClear();
    dl->PathArcTo(c, r, 0, 2 * IM_PI, round);
    const ImU32 night_top = rgba(24, 48, 104), night_bottom = rgba(10, 22, 58);
    fill_path(dl, lit ? mix(rgba(122, 92, 44), rgba(255, 228, 130), light) : night_top, lit ? mix(rgba(86, 58, 24), rgba(255, 172, 38), light) : night_bottom,
              c.y - r, c.y + r);
    dl->AddCircle(c, r - U(1), lit ? mix(rgba(150, 120, 70), rgba(255, 248, 214), light) : rgba(120, 190, 255, 0.45f), round, U(2));
    ImVec2 bolt[IM_ARRAYSIZE(kBolt)];
    const float k = r * 1.42f / 24;
    for (int i = 0; i < IM_ARRAYSIZE(kBolt); i++) bolt[i] = ImVec2(c.x + (kBolt[i][0] - 12) * k, c.y + (kBolt[i][1] - 12) * k);
    dl->AddConcavePolyFilled(bolt, IM_ARRAYSIZE(kBolt), lit ? kKitDark : rgba(120, 190, 255, 0.6f));
}

}  // namespace

void dialogue_box(Config& config, SDL_Renderer* renderer, const DialogueView& view, const SDL_FRect& area,
                  std::vector<SDL_FRect>& answers) {
    if (!g_session.config) g_session.config = &config;
    if (g_dialogue_textures.size() > 64) dialogue_box_forget();
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const float X = area.x * g_overlay_scale, Y = area.y * g_overlay_scale, W = area.w * g_overlay_scale, H = area.h * g_overlay_scale;
    const float saved_u = g_u;
    const int from = dl->VtxBuffer.Size;
    dl->PushClipRect(ImVec2(X, Y), ImVec2(X + W, Y + H));
    g_u = std::min(H / 720, W / 960) * std::clamp(g_ui_scale, 0.85f, 1.25f);

    // The same proportions from 4:3 to 21:9: never wider than what is easily read.
    const float width = std::min(W - U(48), U(1040)), height = U(190);
    const ImVec2 lo(std::floor(X + (W - width) / 2), std::floor(Y + H - height - U(26))), hi(lo.x + width, lo.y + height);
    glow(dl, lo, hi, 0, rgba(0, 0, 0, 0.5f), U(22), U(5));
    panel_back(dl, lo, hi);

    float left = lo.x + U(34);
    if (view.face && view.face->w > 0) {
        if (SDL_Texture* face = dialogue_texture(renderer, *view.face)) {  // taller than the box, standing on its edge
            const float fh = U(212), fw = fh * float(view.face->w) / float(view.face->h);
            const ImVec2 a(lo.x + U(14), hi.y - fh - U(3));
            dl->AddImage(ImTextureRef(face), a, ImVec2(a.x + fw, a.y + fh));
            left = a.x + fw + U(20);
        }
    }
    if (!view.name.empty() || view.name_picture) {
        // The part of the picture that has letters.
        ImVec2 cut0(0, 0), cut1(1, 1);
        float w = 0;
        if (view.name.empty()) {
            int right = 0;
            const DialoguePicture& p = *view.name_picture;
            for (int y = 0; y < p.h; y++)
                for (int x = 0; x < p.w; x++)
                    if (p.rgba[(size_t(y) * size_t(p.w) + size_t(x)) * 4 + 3]) right = std::max(right, x + 1);
            cut1.x = float(right) / float(p.w), cut1.y = 0.5f;
            w = U(24) * float(right) / (float(p.h) * cut1.y);
        } else {
            w = text_size(g_fonts.heavy, 21, view.name.c_str()).x;
        }
        if (w > 0) {
            w = std::min(w + U(40), width * 0.5f);
            const ImVec2 a(left - U(6), lo.y - U(19)), b(a.x + w, lo.y + U(17));
            fill(dl, a, b, kSkew, kYellow, rgba(255, 176, 46), -1, U(3));
            if (!view.name.empty()) {
                kit_text(dl, g_fonts.heavy, 21, a.x + U(18), (a.y + b.y) / 2, kKitDark, view.name.c_str(), w - U(36), 0.5f);
            } else if (SDL_Texture* name = dialogue_texture(renderer, *view.name_picture)) {
                dl->AddImage(ImTextureRef(name), ImVec2(a.x + U(20), a.y + U(7)), ImVec2(b.x - U(20), a.y + U(31)), cut0, cut1, IM_COL32_BLACK);
            }
        }
    }

    // The rows of the game, as large as they fit beside the badge and its button: the size does not depend on the letters
    // shown so far.
    const float room = hi.x - U(96) - left, rows_h = height - U(48);
    float px = text_px(g_fonts.bold, 38);
    for (const auto& row : view.rows) {
        if (const float w = dialogue_row(nullptr, row, px, {}, 0); w > room) px *= room / w;
    }
    const float n = float(std::max<size_t>(view.rows.size(), 1)), step = std::min(px * 1.12f, rows_h / n);
    float y = lo.y + U(28) + std::max(0.0f, (rows_h - step * std::max(n, 3.0f)) / 2);
    int before = 0;
    for (const auto& row : view.rows) {
        dialogue_row(dl, row, px, ImVec2(left, std::floor(y)), view.shown - before);
        before += int(row.size());
        y += step;
    }

    // The badge, and beside it the button that goes on once everything is read.
    const bool lit = view.waiting && !view.answer_count;
    const ImVec2 badge(hi.x - U(36), hi.y - U(5));
    dialogue_badge(dl, badge, U(21), lit, view.beat);
    const bool gamepad = gamepad_used_last();
    const std::vector<std::string> bound = list_items(get(binding_section(gamepad), "A"));
    if (lit && !bound.empty()) {
        const Family family = family_of(connected_pad());
        const InputView key = input_view(bound.front(), gamepad, family);
        draw_view(dl, badge.x - U(31) - view_width(key), hi.y - U(20), key, family, kSkInk);
    }

    const bool words = !view.answers.empty();
    if (view.answer_count > 0 && (words || view.answers_picture)) {
        const float item = U(46), count = float(view.answer_count);
        float w = U(170);
        if (words) {
            for (const std::string& a : view.answers) w = std::max(w, text_size(g_fonts.label, 22, a.c_str()).x + U(72));
        } else {  // the game's own buttons, a row for each answer
            const DialoguePicture& p = *view.answers_picture;
            const float pw = float(p.w) * (view.answers_u1 - view.answers_u0), ph = float(p.h) * (view.answers_v1 - view.answers_v0);
            if (ph > 0) w = std::max(w, item * count * pw / ph + U(24));
        }
        w = std::min(w, width);
        const float h = item * count + U(20);
        const ImVec2 a(hi.x - w - U(10), lo.y - h - U(14)), b(a.x + w, a.y + h);
        glow(dl, a, b, 0, rgba(0, 0, 0, 0.5f), U(18), U(4));
        panel_back(dl, a, b);
        const auto row = [&](int i) { return view.answers_v0 + (view.answers_v1 - view.answers_v0) * float(i) / count; };
        for (int i = 0; i < view.answer_count; i++) {
            const ImVec2 p(a.x + U(12), a.y + U(11) + item * float(i)), q(b.x - U(12), p.y + item - U(4));
            const bool chosen = i == view.chosen;
            if (words) {
                kit_ground(dl, p, q, kSkew, chosen, false);
                if (chosen) outline(dl, p, q, kSkew, kYellow, U(2), -1, U(3));
                kit_text(dl, g_fonts.label, 22, p.x + U(24), (p.y + q.y) / 2, IM_COL32_WHITE, view.answers[size_t(i)].c_str(), w - U(60));
            } else if (SDL_Texture* rows_of = dialogue_texture(renderer, *view.answers_picture)) {
                dl->AddImage(ImTextureRef(rows_of), p, q, ImVec2(view.answers_u0, row(i)), ImVec2(view.answers_u1, row(i + 1)));
            }
            answers.push_back({p.x / g_overlay_scale, p.y / g_overlay_scale, (q.x - p.x) / g_overlay_scale, (q.y - p.y) / g_overlay_scale});
        }
    }
    dl->PopClipRect();
    if (view.open < 1) {
        const float slide = (view.open - 1) * (hi.x - X);
        for (int i = from; i < dl->VtxBuffer.Size; i++) dl->VtxBuffer[i].pos.x += slide;
    }
    dialogue_fade(dl, from, view.light);
    g_u = saved_u;
}

void dialogue_box_forget() {
    for (const auto& [id, texture] : g_dialogue_textures) SDL_DestroyTexture(texture);
    g_dialogue_textures.clear();
}
