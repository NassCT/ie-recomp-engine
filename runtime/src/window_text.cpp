#include "window_text.h"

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
uint64_t g_draws = 0;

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

const Picture& picture_of(SDL_Renderer* renderer, const Word& word, float unit) {
    const float cap = word.cap * unit, width = (word.x1 - word.x0) * unit, reach = word.letters[0].edged ? word.letters[0].zoom * unit : 0;
    const int32_t numbers[] = {int32_t(std::lround(cap * 16)), int32_t(std::lround(width * 4)), int32_t(std::lround(reach * 16)), int32_t(word.letters[0].bold)};
    std::string key(sizeof numbers + word.text.size() * sizeof(char32_t), '\0');
    std::memcpy(key.data(), numbers, sizeof numbers);
    std::memcpy(key.data() + sizeof numbers, word.text.data(), word.text.size() * sizeof(char32_t));
    if (g_pictures.size() > 1500) {
        std::erase_if(g_pictures, [](auto& kept) {
            const bool old = kept.second.used + 600 < g_draws;
            if (old) destroy(kept.second);
            return old;
        });
        if (g_pictures.size() > 1500) forget();
    }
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
    p.used = g_draws;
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
                      last.edged == g.edged && last.alpha == g.alpha && last.bold == g.bold && gap > -1.5f && gap < 2;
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
    g_draws++;
    const float unit = r.h / float(kScreenHeight), left = r.x + float(margin) * (r.w / float(kScreenWidth + 2 * margin));
    // The renderer's units may be larger than the window's pixels.
    float dense_x = 1, dense_y = 1;
    if (!SDL_GetRenderTarget(renderer)) SDL_GetRenderScale(renderer, &dense_x, &dense_y);
    dense_x *= dense, dense_y *= dense;
    for (const Word& word : g_words[screen]) {
        const Picture& p = picture_of(renderer, word, unit * dense_y);
        if (!p.fill) continue;
        const WindowGlyph& like = word.letters[0];
        const SDL_FRect whole = {std::round((left + word.x0 * unit) * dense_x - p.x) / dense_x, std::round((r.y + word.base * unit) * dense_y - p.y) / dense_y,
                                 p.w / dense_x, p.h / dense_y};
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
                const SDL_FRect from = {(x0 - whole.x) * dense_x, (y0 - whole.y) * dense_y, (x1 - x0) * dense_x, (y1 - y0) * dense_y};
                const SDL_FRect to = {x0, y0, x1 - x0, y1 - y0};
                SDL_RenderTexture(renderer, t, &from, &to);
            };
            if (!word.cut) return piece(whole.x, whole.y, whole.x + whole.w, whole.y + whole.h);
            const int x0 = int(std::floor((whole.x - left) / unit)), x1 = int(std::ceil((whole.x + whole.w - left) / unit));
            const int y0 = int(std::floor((whole.y - r.y) / unit)), y1 = int(std::ceil((whole.y + whole.h - r.y) / unit));
            for (int y = y0; y < y1; y++) {
                for (int x = x0; x < x1;) {
                    if (covered(word, float(x) + 0.5f, float(y) + 0.5f)) {
                        x++;
                        continue;
                    }
                    int end = x + 1;
                    while (end < x1 && !covered(word, float(end) + 0.5f, float(y) + 0.5f)) end++;
                    piece(left + float(x) * unit, r.y + float(y) * unit, left + float(end) * unit, r.y + float(y + 1) * unit);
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
