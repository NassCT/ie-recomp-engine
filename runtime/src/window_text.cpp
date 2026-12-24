#include "window_text.h"

#include "traced_letter.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <unordered_map>

namespace ntr::window_text {

namespace {

// Letters that follow each other in the same colours: a word keeps the font's own spacing, and takes the place and the
// width of the game's.
struct Word {
    std::u32string text;
    std::vector<WindowGlyph> letters;
    float x0 = 0, x1 = 0;    // the ink, in DS pixels
    float cap = 0, base = 0;  // a capital's height, and where the letters stand
    bool cut = false;         // something covers a part of it
};

std::vector<Word> g_words[2];

struct Picture {
    SDL_Texture *fill = nullptr, *edge = nullptr;
    float x = 0, y = 0, w = 0, h = 0;
    uint64_t used = 0;
};
std::unordered_map<std::string, Picture> g_pictures;

void destroy(Picture& p) {
    if (p.fill) SDL_DestroyTexture(p.fill);
    if (p.edge) SDL_DestroyTexture(p.edge);
    p = {};
}

SDL_Texture* texture_of(SDL_Renderer* renderer, const std::vector<uint8_t>& cover, int w, int h) {
    if (cover.empty()) return nullptr;
    std::vector<uint8_t> rgba(cover.size() * 4, 255);
    for (size_t i = 0; i < cover.size(); i++) rgba[i * 4 + 3] = cover[i];
    SDL_Texture* t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!t) return nullptr;
    SDL_UpdateTexture(t, nullptr, rgba.data(), w * 4);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
    return t;
}

// The outline of the letters: every pixel `reach` away from them at most.
std::vector<uint8_t> grown(const std::vector<uint8_t>& from, int w, int h, float reach) {
    std::vector<uint8_t> out = from;
    const int most = int(std::ceil(reach));
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const uint8_t cover = from[size_t(y) * size_t(w) + size_t(x)];
            if (!cover) continue;
            for (int dy = -most; dy <= most; dy++) {
                for (int dx = -most; dx <= most; dx++) {
                    if (x + dx < 0 || y + dy < 0 || x + dx >= w || y + dy >= h) continue;
                    uint8_t& to = out[size_t(y + dy) * size_t(w) + size_t(x + dx)];
                    if (to < cover) to = std::max(to, uint8_t(float(cover) * std::clamp(reach + 0.5f - std::hypot(float(dx), float(dy)), 0.0f, 1.0f)));
                }
            }
        }
    }
    return out;
}

// Forgets the pictures not drawn for a while when there are many.
void make_room() {
    if (g_pictures.size() <= 1500) return;
    for (const uint64_t age : {10000, 1000}) {  // never those of the picture being made: they are in its list
        if (g_pictures.size() <= 1500) return;
        std::erase_if(g_pictures, [&](auto& kept) {
            const bool old = kept.second.used + age < SDL_GetTicks();
            if (old) destroy(kept.second);
            return old;
        });
    }
}

// Letters of the game, each at its place (in DS pixels from the first): the picture's corner is x, y before it.
const Picture& traced_picture(SDL_Renderer* renderer, const std::vector<std::pair<const TracedLetter*, float>>& letters, float unit, float bold, bool edged) {
    std::string key(sizeof(int32_t) * 2 + letters.size() * (sizeof(void*) + sizeof(int32_t)), '\0');
    char* to = key.data();
    const auto write = [&](const auto& v) { std::memcpy(to, &v, sizeof v), to += sizeof v; };
    write(int32_t(std::lround(unit * 64)));
    write(int32_t(std::lround(bold * 64)) * 2 + edged);
    float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;
    for (const auto& [letter, x] : letters) {
        write(letter), write(int32_t(std::lround(x * 64)));
        left = std::min(left, x + float(letter->left)), right = std::max(right, x + float(letter->right + 1));
        top = std::min(top, float(letter->top)), bottom = std::max(bottom, float(letter->bottom + 1));
    }
    make_room();
    const auto [it, added] = g_pictures.try_emplace(std::move(key));
    Picture& p = it->second;
    p.used = SDL_GetTicks();
    if (!added || right <= left) return p;
    const float room = 1.5f + bold + (edged ? 1 : 0);  // around, in DS pixels
    p.x = std::ceil((room - left) * unit), p.y = std::ceil((room - top) * unit);
    const int w = int(std::ceil((right + room) * unit + p.x)), h = int(std::ceil((bottom + room) * unit + p.y));
    if (w <= 0 || h <= 0 || w > 4096 || h > 1024) return p;
    std::vector<uint8_t> cover(size_t(w) * size_t(h), 0);
    for (const auto& [letter, x] : letters) draw_letter(cover, w, h, *letter, p.x + x * unit, p.y, unit, letter->radius + bold);
    p.fill = texture_of(renderer, cover, w, h);
    if (edged) p.edge = texture_of(renderer, grown(cover, w, h, unit), w, h);
    p.w = float(w), p.h = float(h);
    return p;
}

const Picture& picture_of(SDL_Renderer* renderer, const Word& word, float unit) {
    if (word.letters[0].traced) {
        std::vector<std::pair<const TracedLetter*, float>> letters;
        const WindowGlyph& first = word.letters[0];
        for (const WindowGlyph& g : word.letters) letters.emplace_back(g.traced, (g.x - first.x) / first.zoom);
        return traced_picture(renderer, letters, unit * first.zoom, 0, first.edged);
    }
    const float cap = word.cap * unit, width = (word.x1 - word.x0) * unit, reach = word.letters[0].edged ? word.letters[0].zoom * unit : 0;
    const int32_t numbers[] = {int32_t(std::lround(cap * 16)), int32_t(std::lround(width * 4)), int32_t(std::lround(reach * 16)), int32_t(word.letters[0].bold)};
    std::string key(sizeof numbers + word.text.size() * sizeof(char32_t), '\0');
    std::memcpy(key.data(), numbers, sizeof numbers);
    std::memcpy(key.data() + sizeof numbers, word.text.data(), word.text.size() * sizeof(char32_t));
    make_room();
    const auto [it, added] = g_pictures.try_emplace(std::move(key));
    Picture& p = it->second;
    if (added) {
        const WordPicture made = text_word_picture(word.text, word.letters[0].bold, cap, width, reach);
        if (made.w > 0) {
            p.fill = texture_of(renderer, made.fill, made.w, made.h);
            p.edge = texture_of(renderer, made.edge, made.w, made.h);
            p.x = made.x, p.y = made.y, p.w = float(made.w), p.h = float(made.h);
        }
    }
    p.used = SDL_GetTicks();
    return p;
}

bool covered(const Word& word, float x, float y) {
    for (const WindowGlyph& g : word.letters) {
        const int column = int(std::floor((x - g.x) / g.zoom)), row = int(std::floor((y - g.y) / g.zoom));
        if (column >= 0 && row >= 0 && column < WindowGlyph::kCell && row < WindowGlyph::kCell && (g.hidden[row] >> column & 1)) return true;
    }
    return false;
}

}  // namespace

Letter letter(SDL_Renderer* renderer, const TracedLetter& of, float unit, float bold) {
    const Picture& p = traced_picture(renderer, {{&of, 0.0f}}, unit, bold, false);
    return {p.fill, p.x, p.y, p.w, p.h};
}

void take(int screen, const std::vector<WindowGlyph>& letters) {
    std::vector<Word>& words = g_words[screen];
    words.clear();
    std::vector<WindowGlyph> sorted = letters;
    std::stable_sort(sorted.begin(), sorted.end(), [](const WindowGlyph& a, const WindowGlyph& b) { return a.y != b.y ? a.y < b.y : a.x < b.x; });
    for (const WindowGlyph& g : sorted) {
        const float ink0 = g.x + float(g.left) * g.zoom, ink1 = g.x + float(g.right + 1) * g.zoom;
        bool follows = false;
        if (!words.empty()) {
            const WindowGlyph& last = words.back().letters.back();
            const float gap = (g.x - last.x) / last.zoom - float(last.columns);
            follows = last.y == g.y && std::fabs(last.zoom - g.zoom) < 0.01f && last.cap == g.cap && last.rgb == g.rgb && last.edge == g.edge &&
                      last.edged == g.edged && last.alpha == g.alpha && last.bold == g.bold && !last.traced == !g.traced && gap > -1.5f && gap < 2;
        }
        if (!follows) {
            Word& word = words.emplace_back();
            word.x0 = ink0, word.x1 = ink1;
            word.cap = float(g.cap) * g.zoom, word.base = g.y + float(g.base) * g.zoom;
        }
        Word& word = words.back();
        word.text += g.c;
        word.x1 = std::max(word.x1, ink1);
        word.letters.push_back(g);
        for (int row = g.top; row <= g.bottom; row++)
            word.cut |= (g.hidden[row] & ((2u << g.right) - (1u << g.left))) != 0;
    }
}

bool any() { return !g_words[0].empty() || !g_words[1].empty(); }

void draw(SDL_Renderer* renderer, int screen, const SDL_FRect& r, int margin, float dense) {
    if (g_words[screen].empty() || r.h <= 0) return;
    // The two screens beside a column are narrower than the DS's: a letter is made as high as it is shown, then squeezed.
    const float unit = r.h / float(kScreenHeight), across = r.w / float(kScreenWidth + 2 * margin), left = r.x + float(margin) * across;
    const float unit_x = std::fabs(across / unit - 1) < 0.01f ? unit : across;
    // The renderer's units may be larger than the window's pixels.
    float dense_x = 1, dense_y = 1;
    if (!SDL_GetRenderTarget(renderer)) SDL_GetRenderScale(renderer, &dense_x, &dense_y);
    dense_x *= dense, dense_y *= dense;
    const float shown_x = dense_x * (unit / unit_x);  // the letter's own pixels in one unit of the renderer
    for (const Word& word : g_words[screen]) {
        const Picture& p = picture_of(renderer, word, unit * dense_y);
        if (!p.fill) continue;
        const WindowGlyph& like = word.letters[0];
        const float at_x = like.traced ? like.x : word.x0, at_y = like.traced ? like.y : word.base;
        const SDL_FRect whole = {std::round((left + at_x * unit_x) * dense_x - p.x * dense_x / shown_x) / dense_x, std::round((r.y + at_y * unit) * dense_y - p.y) / dense_y,
                                 p.w / shown_x, p.h / dense_y};
        const auto pass = [&](SDL_Texture* t, uint32_t rgb) {
            if (!t) return;
            SDL_SetTextureColorMod(t, uint8_t(rgb >> 16), uint8_t(rgb >> 8), uint8_t(rgb));
            SDL_SetTextureAlphaModFloat(t, like.alpha);
            const bool inside = whole.x >= r.x && whole.y >= r.y && whole.x + whole.w <= r.x + r.w && whole.y + whole.h <= r.y + r.h;
            if (!word.cut && inside) {
                SDL_RenderTexture(renderer, t, nullptr, &whole);
                return;
            }
            // Pixel of the DS by pixel, those that nothing covers, a run at a time.
            const auto piece = [&](float x0, float y0, float x1, float y1) {
                x0 = std::max({x0, whole.x, r.x}), y0 = std::max({y0, whole.y, r.y});
                x1 = std::min({x1, whole.x + whole.w, r.x + r.w}), y1 = std::min({y1, whole.y + whole.h, r.y + r.h});
                if (x1 <= x0 || y1 <= y0) return;
                const SDL_FRect from = {(x0 - whole.x) * shown_x, (y0 - whole.y) * dense_y, (x1 - x0) * shown_x, (y1 - y0) * dense_y};
                const SDL_FRect to = {x0, y0, x1 - x0, y1 - y0};
                SDL_RenderTexture(renderer, t, &from, &to);
            };
            if (!word.cut) return piece(whole.x, whole.y, whole.x + whole.w, whole.y + whole.h);
            const int x0 = int(std::floor((whole.x - left) / unit_x)), x1 = int(std::ceil((whole.x + whole.w - left) / unit_x));
            const int y0 = int(std::floor((whole.y - r.y) / unit)), y1 = int(std::ceil((whole.y + whole.h - r.y) / unit));
            for (int y = y0; y < y1; y++) {
                for (int x = x0; x < x1;) {
                    if (covered(word, float(x) + 0.5f, float(y) + 0.5f)) {
                        x++;
                        continue;
                    }
                    int end = x + 1;
                    while (end < x1 && !covered(word, float(end) + 0.5f, float(y) + 0.5f)) end++;
                    piece(left + float(x) * unit_x, r.y + float(y) * unit, left + float(end) * unit_x, r.y + float(y + 1) * unit);
                    x = end;
                }
            }
        };
        if (like.edged) pass(p.edge, like.edge);
        pass(p.fill, like.rgb);
    }
}

void forget() {
    for (auto& [key, picture] : g_pictures) destroy(picture);
    g_pictures.clear();
}

}  // namespace ntr::window_text
