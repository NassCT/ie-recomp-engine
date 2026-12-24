#include "word_picture.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>

#include "traced_letter.h"

namespace ntr::word_picture {
namespace {

constexpr uint64_t kKnown[] = {
#include "word_pictures.inc"
};

struct Part {
    int x0, y0, x1, y1, count;
    std::vector<int> pixels;
};

bool together(const Part& a, const Part& b) {
    constexpr int kGap = 3;
    if (b.x0 > a.x1 + kGap + 1) return false;
    if (std::min(a.y1, b.y1) >= std::max(a.y0, b.y0)) return true;
    // An accent or a dot, over its letter.
    return std::min(a.x1, b.x1) >= std::max(a.x0, b.x0) && std::max(a.y0, b.y0) - std::min(a.y1, b.y1) <= 3;
}

int light(uint32_t c) { return int(c & 31) * 3 + int(c >> 5 & 31) * 6 + int(c >> 10 & 31); }

}  // namespace

std::vector<Word> find(const uint32_t* pixels, int w, int h) {
    std::map<uint32_t, std::vector<Part>> parts;
    std::map<uint32_t, int> counts;
    std::vector<uint8_t> seen(size_t(w) * h, 0);
    std::vector<int> todo;
    for (int start = 0; start < w * h; start++) {
        const uint32_t colour = pixels[start];
        if (colour == kClear) continue;
        counts[colour]++;
        if (seen[size_t(start)]) continue;
        Part part{w, h, -1, -1, 0, {}};
        todo.assign(1, start);
        seen[size_t(start)] = 1;
        for (size_t i = 0; i < todo.size(); i++) {
            const int x = todo[i] % w, y = todo[i] / w;
            part.x0 = std::min(part.x0, x), part.x1 = std::max(part.x1, x);
            part.y0 = std::min(part.y0, y), part.y1 = std::max(part.y1, y);
            for (int v = std::max(y - 1, 0); v <= std::min(y + 1, h - 1); v++)
                for (int u = std::max(x - 1, 0); u <= std::min(x + 1, w - 1); u++)
                    if (const int at = v * w + u; !seen[size_t(at)] && pixels[at] == colour) seen[size_t(at)] = 1, todo.push_back(at);
        }
        if (part.x1 - part.x0 >= 40 || part.y1 - part.y0 >= 20) continue;
        part.count = int(todo.size());
        part.pixels = todo;
        parts[colour].push_back(std::move(part));
    }
    std::vector<Word> out;
    for (auto& [colour, list] : parts) {
        if (counts[colour] < 20 || counts[colour] * 5 > w * h * 2 || list.size() > 600) continue;
        std::sort(list.begin(), list.end(), [](const Part& a, const Part& b) { return a.x0 != b.x0 ? a.x0 < b.x0 : a.y0 < b.y0; });
        std::vector<size_t> of(list.size());
        for (size_t i = 0; i < of.size(); i++) of[i] = i;
        const auto root = [&](size_t i) {
            while (of[i] != i) i = of[i];
            return i;
        };
        for (size_t i = 0; i < list.size(); i++)
            for (size_t j = i + 1; j < list.size() && list[j].x0 <= list[i].x1 + 4; j++)
                if (together(list[i], list[j])) of[root(j)] = root(i);
        // Capitals wide apart (« O K »): lone ones on the same rows.
        std::map<size_t, int> alone;
        for (size_t i = 0; i < list.size(); i++) alone[root(i)]++;
        std::vector<size_t> capitals;
        for (size_t i = 0; i < list.size(); i++)
            if (alone[root(i)] == 1 && list[i].y1 - list[i].y0 >= 7) capitals.push_back(i);
        for (const size_t i : capitals)
            for (const size_t j : capitals)
                if (j > i && list[i].y0 == list[j].y0 && list[i].y1 == list[j].y1 && list[j].x0 > list[i].x1 && list[j].x0 <= list[i].x1 + 8)
                    of[root(j)] = root(i);
        std::map<size_t, std::vector<const Part*>> groups;
        for (size_t i = 0; i < list.size(); i++) groups[root(i)].push_back(&list[i]);
        for (const auto& [first, group] : groups) {
            int x0 = w, y0 = h, x1 = -1, y1 = -1, count = 0;
            for (const Part* p : group) {
                x0 = std::min(x0, p->x0), x1 = std::max(x1, p->x1), y0 = std::min(y0, p->y0), y1 = std::max(y1, p->y1);
                count += p->count;
            }
            Word word{x0, y0, x1 - x0 + 1, y1 - y0 + 1, colour, 0, {}};
            const int area = word.w * word.h;
            if ((group.size() < 2 && word.w * 2 < word.h * 3) || word.h < 6 || word.h > 20 || word.w < 9 || word.w > 200 || word.w * 5 <= word.h * 4 ||
                count * 100 <= area * 15 || count * 100 >= area * 72)
                continue;
            word.ink.assign(size_t(area), 0);
            for (const Part* p : group)
                for (const int at : p->pixels) word.ink[size_t(at / w - y0) * word.w + size_t(at % w - x0)] = 1;
            uint64_t key = 0xCBF29CE484222325ull;
            const auto mix = [&key](uint8_t v) { key = (key ^ v) * 0x100000001B3ull; };
            mix(uint8_t(word.w)), mix(uint8_t(word.h));
            for (const uint8_t v : word.ink) mix(v);
            word.key = key;
            out.push_back(std::move(word));
        }
    }
    return out;
}

bool known(uint64_t key) { return std::binary_search(std::begin(kKnown), std::end(kKnown), key); }

std::vector<Word> find_known(const uint32_t* pixels, int w, int h) {
    std::vector<Word> all = find(pixels, w, h);
    const auto area = [](const Word& a) { return a.w * a.h; };
    std::stable_sort(all.begin(), all.end(), [&](const Word& a, const Word& b) { return area(a) > area(b); });
    const auto shared = [](const Word& a, const Word& b) {
        const int x = std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x), y = std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y);
        return std::max(x, 0) * std::max(y, 0);
    };
    std::vector<std::vector<Word*>> places;
    for (Word& word : all) {
        const auto same = std::find_if(places.begin(), places.end(), [&](const auto& place) {
            return shared(word, *place[0]) * 2 > std::min(area(word), area(*place[0]));
        });
        if (same == places.end()) places.push_back({&word});
        else same->push_back(&word);
    }
    std::vector<Word> out;
    for (const std::vector<Word*>& place : places) {
        int largest = 0;
        for (const Word* word : place)
            if (known(word->key)) largest = std::max(largest, area(*word));
        if (!largest) continue;
        Word* lightest = nullptr;  // the letters: the others are around them
        for (Word* word : place)
            if (area(*word) <= largest && area(*word) * 100 > largest * 45 && (!lightest || light(word->colour) > light(lightest->colour))) lightest = word;
        out.push_back(std::move(*lightest));
    }
    return out;
}

std::vector<uint8_t> draw(const uint32_t* pixels, const uint8_t* alpha, int w, int h, int shift, const std::vector<Word>& words) {
    std::vector<uint32_t> bare(pixels, pixels + size_t(w) * h);
    std::vector<uint8_t> bare_alpha(alpha, alpha + size_t(w) * h);
    struct Drawing {
        TracedLetter lines;
        bool bold = false, outlined = false;
        uint32_t outline = 0;
        uint8_t alpha = 31;
    };
    std::vector<Drawing> drawings;
    for (const Word& word : words) {
        const auto ink = [&](int x, int y) {
            return x >= 0 && y >= 0 && x < word.w && y < word.h && word.ink[size_t(y) * word.w + x];
        };
        Drawing& d = drawings.emplace_back();
        // A bold word is a thin one drawn twice, the second a pixel to the right.
        int twice = 0, all = 0;
        const auto first = [&](int x, int y) { return ink(x, y) && ink(x + 1, y); };
        for (int y = 0; y < word.h; y++)
            for (int x = 0; x < word.w; x++)
                if (ink(x, y)) all++, twice += first(x, y) || first(x - 1, y);
        d.bold = twice * 100 >= all * 92;
        d.lines = trace_letter(word.w, word.h, [&](int x, int y) { return d.bold ? first(x, y) : ink(x, y); }, true);

        // The colours that are only around the letters: the dots that soften them, or an outline.
        constexpr int kRing = 2;
        std::map<uint32_t, std::pair<int, int>> around;  // colour: beside the ink, in all
        const auto beside = [&](int x, int y) {
            for (int v = -1; v <= 1; v++)
                for (int u = -1; u <= 1; u++)
                    if (ink(x + u, y + v)) return true;
            return false;
        };
        const auto each = [&](const auto& then) {
            for (int y = std::max(-kRing, -word.y); y < std::min(word.h + kRing, h - word.y); y++)
                for (int x = std::max(-kRing, -word.x); x < std::min(word.w + kRing, w - word.x); x++)
                    if (!ink(x, y)) then(x, y, size_t(word.y + y) * w + size_t(word.x + x));
        };
        each([&](int x, int y, size_t at) {
            auto& [near, total] = around[pixels[at]];
            near += beside(x, y), total++;
        });
        uint32_t plain = kClear;  // the colour under the word, or most of it
        for (int most = 0; const auto& [c, n] : around)
            if (n.second - n.first > most) most = n.second - n.first, plain = c;
        const auto side = [&](int y, int from, int step) -> uint32_t {  // what the row has beyond the word
            const int x = word.x + from + step * kRing;
            return x >= 0 && x < w ? pixels[size_t(word.y + y) * w + x] : kClear;
        };
        std::vector<uint8_t> gone(size_t(w) * h, 0);
        std::map<uint32_t, int> soft;
        each([&](int x, int y, size_t at) {
            const uint32_t c = pixels[at];
            const auto [near, total] = around[c];
            if (c == kClear || c == plain || !beside(x, y) || near * 2 < total) return;
            // A few dots alone are of the ground (a pattern), unless they are nearly as light as the letters.
            const int far = light(word.colour) - light(plain), here = light(c) - light(plain);
            if (near * 5 < all && !(far * here > 0 && std::abs(here) * 3 > std::abs(far))) return;
            if (c == side(y, 0, -1) && c == side(y, word.w - 1, 1)) return;
            gone[at] = 1, soft[c]++;
        });
        for (int y = 0; y < word.h; y++)
            for (int x = 0; x < word.w; x++)
                if (ink(x, y)) gone[size_t(word.y + y) * w + size_t(word.x + x)] = 1;
        d.alpha = alpha[size_t(word.y) * w + size_t(word.x + int(std::find(word.ink.begin(), word.ink.begin() + word.w, 1) - word.ink.begin()))];

        // Without the word: the closest of its row.
        std::map<uint32_t, int> under;
        for (int y = std::max(word.y - 1, 0); y <= std::min(word.y + word.h, h - 1); y++) {
            for (int x = std::max(word.x - 1, 0); x <= std::min(word.x + word.w, w - 1); x++) {
                const size_t at = size_t(y) * w + x;
                if (!gone[at]) continue;
                // Not the edge of a button beside it, of the same colours as the letters.
                const auto ground = [&](int from) {
                    if (from < 0 || from >= w) return false;
                    const size_t there = size_t(y) * w + size_t(from);
                    return !gone[there] && pixels[there] != word.colour && !soft.count(pixels[there]) && (pixels[there] != kClear || plain == kClear);
                };
                const auto free = [&](int from) {
                    return from >= 0 && from < w && !gone[size_t(y) * w + size_t(from)] && pixels[size_t(y) * w + size_t(from)] != word.colour;
                };
                constexpr int kClose = 6;
                for (int step = 1; step < kClose + w; step++) {
                    const int away = step <= kClose ? step : step - kClose;
                    const auto fits = [&](int at) { return step <= kClose ? ground(at) : free(at); };
                    const int from = fits(x - away) ? x - away : fits(x + away) ? x + away : -1;
                    if (from < 0) continue;
                    bare[at] = pixels[size_t(y) * w + from], bare_alpha[at] = alpha[size_t(y) * w + from];
                    under[bare[at]]++;
                    break;
                }
            }
        }
        const auto most = [](const std::map<uint32_t, int>& of) {
            return std::max_element(of.begin(), of.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;
        };
        if (!soft.empty() && !under.empty()) {
            const uint32_t edge = most(soft), ground = most(under);
            // Between the letters and what is under them, it softens; anything else is an outline.
            const int to_edge = light(edge) - light(ground), to_ink = light(word.colour) - light(ground);
            d.outlined = ground == kClear || to_edge * to_ink <= 0 || std::abs(to_edge) > std::abs(to_ink);
            d.outline = edge;
        }
    }

    const int zoom = 1 << shift, W = w * zoom, H = h * zoom;
    std::vector<uint8_t> out(size_t(W) * H * 4);
    const auto put = [&](size_t at, uint32_t c, uint8_t a) {
        uint8_t* to = &out[at * 4];
        if (c == kClear) c = 0, a = 0;
        to[0] = c & 31, to[1] = c >> 5 & 31, to[2] = c >> 10 & 31, to[3] = a;
    };
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const size_t from = size_t(y >> shift) * w + size_t(x >> shift);
            put(size_t(y) * W + x, bare[from], bare_alpha[from]);
        }
    for (size_t i = 0; i < words.size(); i++) {
        const Word& word = words[i];
        const Drawing& d = drawings[i];
        const auto pass = [&](float radius, uint32_t colour) {
            constexpr int kRoom = 2;  // around the word, for the pen
            const int cw = (word.w + 2 * kRoom) * zoom, ch = (word.h + 2 * kRoom) * zoom;
            std::vector<uint8_t> cover(size_t(cw) * ch, 0);
            for (int k = 0; k <= (d.bold ? 4 : 0); k++)
                draw_letter(cover, cw, ch, d.lines, float(kRoom * zoom) + float(k * zoom) / 4, float(kRoom * zoom), float(zoom), radius);
            const int in[3] = {int(colour & 31), int(colour >> 5 & 31), int(colour >> 10 & 31)};
            for (int i = 0; i < cw * ch; i++) {
                const int part = cover[size_t(i)], x = i % cw + (word.x - kRoom) * zoom, y = i / cw + (word.y - kRoom) * zoom;
                if (!part || x < 0 || y < 0 || x >= W || y >= H) continue;
                const size_t at = size_t(y) * W + size_t(x);
                uint8_t* to = &out[at * 4];
                if (!to[3]) {
                    if (part >= 128) put(at, colour, d.alpha);
                    continue;
                }
                for (int c = 0; c < 3; c++) to[c] = uint8_t((to[c] * (255 - part) + in[c] * part + 127) / 255);
                to[3] = uint8_t((to[3] * (255 - part) + d.alpha * part + 127) / 255);
            }
        };
        if (d.outlined) pass(d.lines.radius + 1.0f, d.outline);
        pass(d.lines.radius, word.colour);
    }
    return out;
}

}  // namespace ntr::word_picture
