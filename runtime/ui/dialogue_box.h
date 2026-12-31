// The story's dialogue box drawn by the port (ntr/dialogue_box.h): the cartridge's own drawn again (Original HD), and ours
// in the colours of theme.h. Included by ui.cpp only, after native_kit.h.

namespace {

std::unordered_map<uint64_t, SDL_Texture*> g_dialogue_textures;  // by picture

SDL_Texture* dialogue_texture(SDL_Renderer* renderer, const DialoguePicture& p) {
    SDL_Texture*& t = g_dialogue_textures[p.id];
    if (t || p.w <= 0 || p.h <= 0) return t;
    t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, p.w, p.h);
    if (!t) return nullptr;
    SDL_UpdateTexture(t, nullptr, p.rgba.data(), p.w * 4);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(t, p.smooth ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
    return t;
}

ImU32 dialogue_ink(uint32_t rgb, float alpha = 1) { return rgba(rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255, alpha); }

// --- The cartridge's box, in its place, drawn again at the window's resolution (Original HD) --------------------------

// The colour of a texel of a piece's picture, 0 when nothing is drawn there.
ImU32 dialogue_texel(const DialoguePicture& p, int u, int v) {
    const int x = u * p.zoom + p.zoom / 2, y = v * p.zoom + p.zoom / 2;
    if (x < 0 || y < 0 || x >= p.w || y >= p.h) return 0;
    const uint8_t* c = &p.rgba[(size_t(y) * size_t(p.w) + size_t(x)) * 4];
    return c[3] ? IM_COL32(c[0], c[1], c[2], 255) : 0;
}

struct DialogueSharp {
    ImDrawList* dl;
    ImVec2 at;  // the window's place of the DS's (0, 0)
    float k;    // window pixels in a DS pixel
    ImVec2 to(float x, float y) const { return ImVec2(at.x + x * k, at.y + y * k); }
};

// A flat border of the DS, one pixel of dark, one of gold, then the ground, from its outer edges.
void dialogue_border(const DialogueSharp& s, float x0, float y0, float x1, float y1, float round, ImU32 dark, ImU32 gold, ImU32 ground,
                     ImDrawFlags corners) {
    s.dl->AddRectFilled(s.to(x0, y0), s.to(x1, y1), dark, round * s.k, corners);
    s.dl->AddRectFilled(s.to(x0 + 1, y0 + 1), s.to(x1 - 1, y1 - 1), gold, (round - 0.6f) * s.k, corners);
    s.dl->AddRectFilled(s.to(x0 + 2, y0 + 2), s.to(x1 - 2, y1 - 2), ground, std::max(0.0f, round - 1.2f) * s.k, corners);
}

// The frame: four mirrored quarters, whose edge is 7 lines from the top of the picture and a pixel from its side. The
// little point that leads to who speaks stands over it.
void dialogue_frame(const DialogueSharp& s, const DialogueView& view) {
    // Where a texel's edge is on the screen: the pieces are cut at the edges of the screen, their pictures are not.
    const auto x_of = [](const DialoguePiece& p, float u) {
        const float w = float(p.picture->w / p.picture->zoom);
        return p.x0 + (u / w - p.u0) / (p.u1 - p.u0) * (p.x1 - p.x0);
    };
    const auto y_of = [](const DialoguePiece& p, float v) {
        const float h = float(p.picture->h / p.picture->zoom);
        return p.y0 + (v / h - p.v0) / (p.v1 - p.v0) * (p.y1 - p.y0);
    };
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    const DialoguePiece* any = nullptr;
    for (const DialoguePiece& p : view.pieces) {
        if (p.kind != DialoguePiece::Frame || !p.picture || p.u0 == p.u1 || p.v0 == p.v1) continue;
        const float x = x_of(p, 1), y = y_of(p, 7);
        x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
        any = &p;
    }
    if (!any || x1 <= x0 || y1 <= y0) return;
    const ImU32 gold = dialogue_texel(*any->picture, 64, 8), ground = dialogue_texel(*any->picture, 64, 20);
    const float top = y0;
    dialogue_border(s, x0, y0, x1, y1, 3, ground, gold, ground, 0);
    for (const DialoguePiece& p : view.pieces) {
        if (p.kind != DialoguePiece::Frame || !p.picture || p.u0 == p.u1 || p.v0 >= p.v1) continue;
        int left = 1000, right = -1;
        for (int u = 0; u < p.picture->w / p.picture->zoom; u++)
            if (dialogue_texel(*p.picture, u, 4)) left = std::min(left, u), right = std::max(right, u);
        if (right < 0) continue;
        const bool mirrored = p.u0 > p.u1;
        const auto x = [&](float u) { return x_of(p, u); };
        const ImVec2 dark[] = {s.to(x(31.2f), top + 1.6f), s.to(x(36.2f), top - 5.6f), s.to(x(39.8f), top - 5.6f), s.to(x(36.6f), top + 1.6f)};
        const ImVec2 light[] = {s.to(x(32.9f), top + 1.6f), s.to(x(36.9f), top - 4.6f), s.to(x(38.4f), top - 4.6f), s.to(x(35.2f), top + 1.6f)};
        s.dl->AddConvexPolyFilled(dark, 4, ground);
        s.dl->AddConvexPolyFilled(light, 4, gold);
        s.dl->AddRectFilled(s.to(x(mirrored ? 40.0f : 30.0f), top + 2), s.to(x(mirrored ? 30.0f : 40.0f), top + 3), ground);
    }
}

void dialogue_tab(const DialogueSharp& s, const DialoguePiece& p) {
    const DialoguePicture& tab = *p.picture;
    const int w = tab.w / tab.zoom, h = tab.h / tab.zoom;
    int left = w, right = -1, top = h;
    for (int v = 0; v < h; v++) {
        for (int u = 0; u < w; u++) {
            if (!dialogue_texel(tab, u, v)) continue;
            left = std::min(left, u), right = std::max(right, u), top = std::min(top, v);
        }
    }
    if (right < left) return;
    const float x0 = p.x0 + float(left), x1 = p.x0 + float(right + 1), y0 = p.y0 + float(top), y1 = p.y1;
    const ImU32 dark = dialogue_texel(tab, left, top + 4), gold = dialogue_texel(tab, left + 1, top + 4), ground = dialogue_texel(tab, right - 5, top + 5);
    s.dl->AddRectFilled(s.to(x0, y0), s.to(x1, y1), dark);
    s.dl->AddRectFilled(s.to(x0 + 1, y0 + 1), s.to(x1 - 1, y1), gold);
    s.dl->AddRectFilled(s.to(x0 + 2, y0 + 2), s.to(x1 - 2, y1), dark);
    s.dl->AddRectFilled(s.to(x0 + 3, y0 + 3), s.to(x1 - 3, y1), ground);
}

// The little ball that a button goes on: a gold ring and a gold bolt over a blue ground, tinted as it blinks. False when
// the picture has not those two colours.
bool dialogue_ball(const DialogueSharp& s, const DialoguePiece& p) {
    constexpr float kBolt[][2] = {{1.3f, -6.4f}, {4.3f, -5.5f}, {1.6f, -1.1f}, {5.2f, -1.1f}, {-1.9f, 6.4f}, {-0.6f, 0.7f}, {-4.6f, 0.7f}};
    const DialoguePicture& ball = *p.picture;
    const float w = float(ball.w / ball.zoom), h = float(ball.h / ball.zoom);
    ImU32 gold = 0, blue = 0;
    int left = 1000, right = -1, top = 1000, bottom = -1;
    for (int v = int(p.v0 * h); v < int(p.v1 * h); v++) {
        for (int u = int(p.u0 * w); u < int(p.u1 * w); u++) {
            const ImU32 c = dialogue_texel(ball, u, v);
            if (!c) continue;
            left = std::min(left, u), right = std::max(right, u), top = std::min(top, v), bottom = std::max(bottom, v);
            const int r = int(c & 255), b = int(c >> 16 & 255);
            if (r > b + 60) gold = c;
            if (b > r + 60) blue = c;
        }
    }
    const int size = right - left + 1;
    if (!gold || !blue || size < 10 || std::abs(bottom - top + 1 - size) > 2) return false;
    const auto lit = [&](ImU32 c) {
        const auto part = [&](int shift) { return (c >> shift & 255) * (p.rgb >> (16 - shift) & 255) / 255; };
        return IM_COL32(part(0), part(8), part(16), int(p.alpha * 255));
    };
    const float r = float(size) / 2, k = r / 7 * s.k;
    const ImVec2 c = s.to(p.x0 + float(left) - p.u0 * w + r, p.y0 + float(top) - p.v0 * h + float(bottom - top + 1) / 2);
    s.dl->AddCircleFilled(c, r * s.k, lit(gold));
    s.dl->AddCircleFilled(c, 5.7f * k, lit(blue));
    ImVec2 bolt[IM_ARRAYSIZE(kBolt)];
    for (int i = 0; i < IM_ARRAYSIZE(kBolt); i++) bolt[i] = ImVec2(c.x + kBolt[i][0] * k, c.y + kBolt[i][1] * k);
    s.dl->AddConcavePolyFilled(bolt, IM_ARRAYSIZE(kBolt), lit(gold));
    return true;
}

void dialogue_game_letter(const DialogueSharp& s, SDL_Renderer* renderer, const TracedLetter& of, float x, float y, float size, float bold, ImU32 c) {
    const window_text::Letter l = window_text::letter(renderer, of, size * s.k, bold);
    if (!l.picture) return;
    const ImVec2 at = s.to(x, y), lo(std::round(at.x - l.x), std::round(at.y - l.y));
    s.dl->AddImage(ImTextureRef(l.picture), lo, ImVec2(lo.x + l.w, lo.y + l.h), ImVec2(0, 0), ImVec2(1, 1), c);
}

// Text in the game's own font (text_game_letter), its first letter's bitmap at x, y, in DS pixels `size` times larger.
// False when a letter is not known. The width goes to `wide`; without a colour nothing is drawn.
bool dialogue_game_text(const DialogueSharp& s, SDL_Renderer* renderer, const std::string& text, float x, float y, float size, float bold, ImU32 c, float* wide = nullptr, bool always = false) {
    float pen = 0;
    for (const char *at = text.c_str(), *end = at + text.size(); at < end;) {
        unsigned int code = 0;
        at += std::max(1, ImTextCharFromUtf8(&code, at, end));
        if (code == ' ') {
            pen += 4 * size;
            continue;
        }
        const TracedLetter* letter = text_game_letter(code, always);
        if (!letter) return false;
        if (c) dialogue_game_letter(s, renderer, *letter, x + pen - float(letter->left) * size, y, size, bold, c);
        pen += (float(letter->right - letter->left + 2) + bold) * size;
    }
    if (wide) *wide = pen - size;
    return true;
}

// The orange buttons of « Oui » and « Non », the chosen one in its white edge: the game's picture is redrawn when its
// words are known (80 x 24 pixels a button).
void dialogue_buttons(const DialogueSharp& s, SDL_Renderer* renderer, const DialogueView& view, const DialoguePiece& p) {
    const ImU32 maroon = rgba(132, 41, 16), brown = rgba(181, 74, 8), orange = rgba(239, 115, 0), bright = rgba(239, 148, 0);
    const float row = (p.y1 - p.y0) / float(view.answers.size());
    const auto box = [&](float x0, float y0, float x1, float y1, float round, ImU32 c) { s.dl->AddRectFilled(s.to(x0, y0), s.to(x1, y1), c, round * s.k); };
    for (const bool chosen : {false, true}) {  // the chosen one goes over the others
        for (size_t i = 0; i < view.answers.size(); i++) {
            if ((int(i) == view.chosen) != chosen) continue;
            const float x0 = p.x0, y0 = p.y0 + row * float(i), x1 = p.x1, y1 = y0 + row;
            const float middle = (y0 + y1) / 2, side = x0 + 4.6f, large = 16;
            if (chosen) {
                box(x0, y0, x1, y1, 2, IM_COL32_WHITE);
                box(x0 + 2, y0 + 2, x1 - 2, y1 - 2, 1.4f, brown);
                box(x0 + 3, y0 + 3, x1 - 3, y1 - 3, 0.8f, bright);
            } else {
                box(x0 + 1, y0, x1 - 1, y1 - 1, 1.6f, rgba(16, 16, 16));
                box(x0 + 2, y0, x1 - 2, y1 - 2, 1.4f, maroon);
                box(x0 + 3, y0 + 3, x1 - 3, y1 - 3, 1.2f, orange);
            }
            const float top = middle - large / 2;
            if (chosen) {
                box(side - 0.8f, top - 0.8f, side + large + 0.8f, top + large + 0.8f, 1.6f, brown);
                box(side, top, side + large, top + large, 1.2f, IM_COL32_WHITE);
                box(side + 2, top + 2, side + large - 2, top + large - 2, 0.2f, bright);
                const float cx = side + large / 2;
                s.dl->AddLine(s.to(cx - 4.8f, middle), s.to(cx + 3, middle), IM_COL32_WHITE, 2 * s.k);
                const ImVec2 head[] = {s.to(cx - 0.6f, middle - 4.2f), s.to(cx + 4.2f, middle), s.to(cx - 0.6f, middle + 4.2f)};
                s.dl->AddPolyline(head, 3, IM_COL32_WHITE, 0, 2 * s.k);
            } else {
                box(side, top, side + large, top + large, 1.2f, brown);
                box(side + 2, top + 2, side + large - 2, top + large - 2, 0.2f, orange);
            }
            float wide = 0;
            if (dialogue_game_text(s, renderer, view.answers[i], 0, 0, 1, 0.3f, 0, &wide)) {
                const float size = std::min(1.0f, (x1 - 6 - side - large) / wide), left = side + large + (x1 - 6 - side - large - wide * size) / 2;
                dialogue_game_text(s, renderer, view.answers[i], left - 0.7f, middle - 6.2f * size - 0.4f, size, 0.3f, chosen ? brown : maroon);
                dialogue_game_text(s, renderer, view.answers[i], left, middle - 6.2f * size, size, 0.3f, IM_COL32_WHITE);
                continue;
            }
            const char* text = view.answers[i].c_str();
            const float x = s.to(side + large, 0).x, room = s.to(x1 - 6, 0).x - x, y = s.to(0, middle).y, css = 13 * s.k / g_u;
            kit_text(s.dl, g_fonts.bold, css, x - 0.7f * s.k, y - 0.5f * s.k, chosen ? brown : maroon, text, room, 0.5f);
            kit_text(s.dl, g_fonts.bold, css, x, y, IM_COL32_WHITE, text, room, 0.5f);
        }
    }
}

// The words of a page where the game puts them: each word begins at its own place. Its letters keep their own width, so
// that no word looks thinner or bolder than its neighbours: they are set wider apart up to the width the game gives the
// word, and squeezed only when they would reach the next one.
void dialogue_words(const DialogueSharp& s, SDL_Renderer* renderer, const DialogueView& view) {
    int shown = 0;
    bool known = true;
    for (const auto& row : view.rows)
        for (const DialogueLetter& l : row) known = known && (l.c == ' ' || text_game_letter(l.c));
    if (known) {
        for (const auto& row : view.rows)
            for (const DialogueLetter& l : row)
                if (shown++ < view.shown && l.c != ' ')
                    dialogue_game_letter(s, renderer, *text_game_letter(l.c), view.text_x + l.x, view.text_y + l.y, 1, 0, dialogue_ink(l.rgb));
        return;
    }
    ImFont* font = g_fonts.text;
    const float px = 13.6f * s.k;  // capital letters as tall as the game's, 8 pixels
    int before = 0;
    for (const auto& row : view.rows) {
        for (size_t i = 0; i < row.size();) {
            size_t end = i;
            float natural = 0;
            char text[5] = {};
            const auto width = [&](char32_t c) {
                if (const TracedLetter* own = text_mod_letter(c)) return float(own->right - own->left + 2) * s.k;
                return ImTextCharToUtf8(text, c), font->CalcTextSizeA(px, FLT_MAX, 0, text).x;
            };
            while (end < row.size() && row[end].c != ' ') natural += width(row[end++].c);
            if (end > i) {
                size_t next = end;
                while (next < row.size() && row[next].c == ' ') next++;
                const float room = (row[end - 1].x + row[end - 1].w - row[i].x + 0.4f) * s.k;
                const float most = next < row.size() ? std::max(room, (row[next].x - row[i].x - 3.5f) * s.k) : room * 1.25f;
                const float fit = std::clamp(most / std::max(natural, 1.0f), 0.8f, 1.0f);
                const float apart = end - i < 2 ? 0 : std::clamp((room - natural) / float(end - i - 1), 0.0f, 0.9f * s.k);
                const ImVec2 at = s.to(view.text_x + row[i].x, view.text_y + row[i].y - 0.9f);
                float x = at.x;
                for (; i < end; i++) {
                    const float w = width(row[i].c);
                    if (const TracedLetter* own = before + int(i) < view.shown ? text_mod_letter(row[i].c) : nullptr) {
                        dialogue_game_letter(s, renderer, *own, (x - s.at.x) / s.k - float(own->left) + 0.5f, view.text_y + row[i].y + 1, 1, 0, dialogue_ink(row[i].rgb));
                    } else if (before + int(i) < view.shown) {
                        const int from = s.dl->VtxBuffer.Size;
                        s.dl->AddText(font, px, ImVec2(x, at.y), dialogue_ink(row[i].rgb), text);
                        for (int v = from; v < s.dl->VtxBuffer.Size; v++) s.dl->VtxBuffer[v].pos.x = x + (s.dl->VtxBuffer[v].pos.x - x) * fit;
                    }
                    x += w * fit + apart;
                }
            }
            while (i < row.size() && row[i].c == ' ') i++;
        }
        before += int(row.size());
    }
}

}  // namespace

void dialogue_sharp(Config& config, SDL_Renderer* renderer, const DialogueView& view, const SDL_FRect& screen) {
    if (!g_session.config) g_session.config = &config;
    if (g_dialogue_textures.size() > 64) dialogue_box_forget();
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const DialogueSharp s{dl, ImVec2(screen.x * g_overlay_scale, screen.y * g_overlay_scale), screen.h * g_overlay_scale / 192};
    const int from = dl->VtxBuffer.Size;
    // The hybrid layout narrows the picture: the box is drawn in the DS's shape, then narrowed with it.
    const float narrow = screen.w * g_overlay_scale / (256 * s.k);
    dl->PushClipRect(s.at, ImVec2(s.at.x + 256 * s.k * narrow, s.to(0, 192).y));
    bool words = false, buttons = false;
    bool mod_name = false;  // a letter of a mod's own in the name: all of it in the game's font
    for (const char *at = view.name.c_str(), *end = at + view.name.size(); at < end;) {
        unsigned int code = 0;
        at += std::max(1, ImTextCharFromUtf8(&code, at, end));
        mod_name = mod_name || text_mod_letter(code);
    }
    for (const DialoguePiece::Kind kind : {DialoguePiece::Face, DialoguePiece::Frame, DialoguePiece::Tab, DialoguePiece::Name,
                                           DialoguePiece::Letters, DialoguePiece::Arrow, DialoguePiece::Answers}) {
        if (kind == DialoguePiece::Frame) {
            dialogue_frame(s, view);
            continue;
        }
        for (const DialoguePiece& p : view.pieces) {
            if (p.kind != kind) continue;
            if (kind == DialoguePiece::Letters) {
                if (!std::exchange(words, true)) dialogue_words(s, renderer, view);
            } else if (kind == DialoguePiece::Name && !view.name.empty() &&
                       dialogue_game_text(s, renderer, view.name, 0, 0, 0.82f, 0.18f, 0, nullptr, mod_name) &&  // every letter known
                       dialogue_game_text(s, renderer, view.name, p.x0 + 0.4f, p.y0 + 4.6f - 6 * 0.82f, 0.82f, 0.18f, IM_COL32_WHITE, nullptr, mod_name)) {
                continue;
            } else if (kind == DialoguePiece::Name && !view.name.empty()) {
                kit_text(dl, g_fonts.bold, 7.6f * s.k / g_u, s.to(p.x0, 0).x, s.to(0, p.y0 + 4.6f).y, IM_COL32_WHITE, view.name.c_str(), 48 * s.k);
            } else if (!p.picture) {
                continue;
            } else if (kind == DialoguePiece::Tab) {
                dialogue_tab(s, p);
            } else if (kind == DialoguePiece::Answers && !view.answers.empty()) {
                if (!std::exchange(buttons, true)) dialogue_buttons(s, renderer, view, p);
            } else if (kind == DialoguePiece::Arrow && dialogue_ball(s, p)) {
                continue;
            } else if (SDL_Texture* t = dialogue_texture(renderer, *p.picture)) {
                dl->AddImage(ImTextureRef(t), s.to(p.x0, p.y0), s.to(p.x1, p.y1), ImVec2(p.u0, p.v0), ImVec2(p.u1, p.v1), dialogue_ink(p.rgb, p.alpha));
            }
        }
    }
    dl->PopClipRect();
    for (int i = from; i < dl->VtxBuffer.Size; i++) dl->VtxBuffer[i].pos.x = s.at.x + (dl->VtxBuffer[i].pos.x - s.at.x) * narrow;
    kit_fade(dl, from, view.light);
}

// --- Ours ------------------------------------------------------------------------------------------------------------

namespace {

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

// The key of the box, with a bolt as the cartridge's ball: dim while the letters come, it lights up and blinks in the
// game's own time once a button goes on.
void dialogue_badge(ImDrawList* dl, ImVec2 c, float side, bool lit, float beat) {
    constexpr float kBolt[][2] = {{10.4f, 1.5f}, {17.4f, 1.5f}, {13.6f, 9.4f}, {19.6f, 9.4f}, {7.6f, 22.5f}, {10.6f, 13.4f}, {5, 13.4f}};
    const float light = lit ? 0.25f + 0.75f * beat : 0, half = side / 2;
    const ImVec2 lo(c.x - half, c.y - half), hi(c.x + half, c.y + half);
    if (lit) {
        const float reach = U(5) * light;
        dl->AddRect(ImVec2(lo.x - reach, lo.y - reach), ImVec2(hi.x + reach, hi.y + reach), faded(kTheme.action_top, 0.5f * light), U(kTheme.round_button) + reach, 0, U(2.5f));
    }
    const auto shade = [&](ImU32 on) { return lit ? mix(mix(kTheme.plate_bottom, on, 0.55f), on, light) : kTheme.plate_top; };
    dl->AddRectFilled(ImVec2(lo.x, lo.y + U(3)), ImVec2(hi.x, hi.y + U(3)), lit ? shade(kTheme.action_side) : kTheme.off, U(kTheme.round_button));
    theme_box(dl, lo, hi, kTheme.round_button, shade(kTheme.action_top), lit ? shade(kTheme.action_bottom) : kTheme.plate_bottom, lit ? 0 : kTheme.edge, 1);
    ImVec2 bolt[IM_ARRAYSIZE(kBolt)];
    const float k = side * 0.66f / 24;
    for (int i = 0; i < IM_ARRAYSIZE(kBolt); i++) bolt[i] = ImVec2(c.x + (kBolt[i][0] - 12) * k, c.y + (kBolt[i][1] - 12) * k);
    dl->AddConcavePolyFilled(bolt, IM_ARRAYSIZE(kBolt), lit ? kTheme.on_ink : kTheme.off_ink);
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
    theme_panel(dl, lo, hi, kTheme.round_dialogue);

    float left = lo.x + U(34);
    if (view.face && view.face->w > 0) {
        if (SDL_Texture* face = dialogue_texture(renderer, *view.face)) {  // taller than the box, standing on its edge
            const float fh = U(212), fw = fh * float(view.face->w) / float(view.face->h);
            const ImVec2 a(lo.x + U(20), hi.y - fh - U(1));
            // Behind the face, a block of the action's colour cut at a slant.
            const float end = a.x + fw + U(24), in = U(1);
            const int first = dl->VtxBuffer.Size;
            dl->PathArcTo(ImVec2(lo.x + U(kTheme.round_dialogue), lo.y + U(kTheme.round_dialogue)), U(kTheme.round_dialogue) - in, IM_PI, 1.5f * IM_PI, 8);
            dl->PathLineTo(ImVec2(end, lo.y + in));
            dl->PathLineTo(ImVec2(end - U(34), hi.y - in));
            dl->PathArcTo(ImVec2(lo.x + U(kTheme.round_dialogue), hi.y - U(kTheme.round_dialogue)), U(kTheme.round_dialogue) - in, 0.5f * IM_PI, IM_PI, 8);
            dl->PathFillConvex(kTheme.face_top);
            ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(lo.x, hi.y), kTheme.face_top, kTheme.face_bottom);
            dl->AddImage(ImTextureRef(face), a, ImVec2(a.x + fw, a.y + fh));
            left = a.x + fw + U(34);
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
            const ImVec2 tab[4] = {a, ImVec2(b.x + U(kTheme.tab_lean), a.y), ImVec2(b.x, b.y), ImVec2(a.x, b.y)};
            dl->AddConvexPolyFilled(tab, 4, kTheme.accent);
            if (!view.name.empty()) {
                kit_text(dl, g_fonts.heavy, 21, a.x + U(18), (a.y + b.y) / 2, kTheme.on_ink, view.name.c_str(), w - U(36), 0.5f);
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
    const ImVec2 badge(hi.x - U(45), hi.y - U(43));
    dialogue_badge(dl, badge, U(50), lit, view.beat);
    const bool gamepad = gamepad_used_last();
    const std::vector<std::string> bound = list_items(get(binding_section(gamepad), "A"));
    if (lit && !bound.empty()) {
        const Family family = family_of(connected_pad());
        const InputView key = input_view(bound.front(), gamepad, family);
        draw_view(dl, badge.x - view_width(key) / 2, lo.y + U(89), key, family, kTheme.ink);
    }

    const bool words = !view.answers.empty();
    if (view.answer_count > 0 && (words || view.answers_picture)) {
        // A plate for each answer, the chosen one a little wider; the game's own buttons keep their shape on one panel.
        const float item = U(words ? 58 : 46), gap = U(words ? 8 : 0), count = float(view.answer_count);
        float w = U(words ? 300 : 170);
        if (words) {
            for (const std::string& a : view.answers) w = std::max(w, text_size(g_fonts.heavy, 22, a.c_str()).x + U(96));
        } else {
            const DialoguePicture& p = *view.answers_picture;
            const float pw = float(p.w) * (view.answers_u1 - view.answers_u0), ph = float(p.h) * (view.answers_v1 - view.answers_v0);
            if (ph > 0) w = std::max(w, item * count * pw / ph + U(24));
        }
        w = std::min(w, width);
        const float h = (item + gap) * count - gap;
        const ImVec2 a(hi.x - w, lo.y - h - U(26)), b(hi.x, a.y + h);
        if (!words) theme_panel(dl, ImVec2(a.x - U(10), a.y - U(10)), ImVec2(b.x + U(10), b.y + U(10)));
        const auto row = [&](int i) { return view.answers_v0 + (view.answers_v1 - view.answers_v0) * float(i) / count; };
        for (int i = 0; i < view.answer_count; i++) {
            const bool chosen = i == view.chosen;
            const ImVec2 p(a.x - (words && chosen ? U(26) : 0), a.y + (item + gap) * float(i)), q(b.x, p.y + item);
            if (words) {
                theme_plate(dl, p, q, chosen ? Plate::Chosen : Plate::Normal);
                float x = p.x + U(20);
                if (chosen && !bound.empty()) {
                    const InputView key = input_view(bound.front(), gamepad, family_of(connected_pad()));
                    draw_view(dl, x, (p.y + q.y) / 2, key, family_of(connected_pad()), kTheme.on_ink);
                    x += view_width(key) + U(14);
                }
                kit_text(dl, g_fonts.heavy, 22, x, (p.y + q.y) / 2, chosen ? kTheme.on_ink : kTheme.title, view.answers[size_t(i)].c_str(), q.x - x - U(14));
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
    kit_fade(dl, from, view.light);
    g_u = saved_u;
}

void dialogue_box_forget() {
    for (const auto& [id, texture] : g_dialogue_textures) SDL_DestroyTexture(texture);
    g_dialogue_textures.clear();
}
