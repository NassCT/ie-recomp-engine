// The player's own controls in the words and the pictures of the game: see ntr/control_words.h.
#include <ntr/control_words.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
#include <mutex>
#include <utility>

#ifndef NTR_CONTROL_WORDS_ALONE
#include <ntr/guest.h>
#include <ntr/ie_mod_api.h>

#include "game.h"
#include "mod_hooks.h"
#include "runtime.h"
#endif

namespace ntr {

namespace {

constexpr int kW = 256, kH = 192;

struct Letter {
    uint64_t print;
    ControlPicture what;
};
// An L or R with its arrow: the part of the picture that is compared.
struct Tab {
    uint64_t print;
    ControlPicture what;
    uint8_t w, h;
    uint8_t probe_x, probe_y;  // a pixel of the letter in it (kLight)
};
// A message: a part of its picture that is opaque (the field moves behind some), and what our own covers.
struct Note {
    uint64_t print;
    uint8_t w, h, probe_x, probe_y;  // the part; one of its light pixels
    uint16_t row;                    // up to 16 pixels from there, in the part: bit n set, light
    ControlPicture what;
    int16_t x, y;                    // where the part always is, -1: anywhere
    int16_t left, top, bw, bh;       // the box we cover, from the part's corner
};
struct Card {
    uint64_t print;
    ControlPicture what;
    uint8_t page, pages;
    uint8_t luma;  // the average light of the original (0-255)
};
struct Sentence {
    uint64_t print;
    const char* language;
    const char* text;
};

using enum ControlPicture;
#include "control_words_data.h"

// Classes of colours, for a scan that looks closely at very few pixels.
constexpr uint8_t kOrange = 1, kLight = 2;
const std::array<uint8_t, 32768>& classes() {
    static const std::array<uint8_t, 32768> table = [] {
        std::array<uint8_t, 32768> t{};
        for (int c = 0; c < 32768; c++) {
            const int r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
            uint8_t v = 0;
            if (r >= 12 && b <= 5 && r * 10 > g * 16 && g * 4 > r) v |= kOrange;
            if (r >= 20 && std::abs(r - g) <= 1 && std::abs(g - b) <= 1) v |= kLight;
            t[size_t(c)] = v;
        }
        return t;
    }();
    return table;
}

int luma(uint16_t c) { return ((c & 31) * 77 + (c >> 5 & 31) * 150 + (c >> 10 & 31) * 29) * 255 / (31 * 256); }

// A round button of `n` pixels whose square starts at p (kW wide): its two sides, on two lines.
bool ring(const uint16_t* p, int n) {
    const uint16_t* a = p + (n / 2 - 1) * kW;
    const uint16_t c = a[0];
    return a[1] == c && a[n - 1] == c && a[n - 2] == c && a[kW] == c && a[kW + n - 1] == c && a[-1] != c && a[n] != c && p[0] != c &&
           p[n - 1] != c;
}

struct Screen {
    uint16_t now[kW * kH] = {}, before[kW * kH] = {};  // the picture, before the master brightness
    uint16_t plain[kW * kH] = {};                      // the same without the mixes between layers
    uint8_t weight[kW * kH] = {}, weight_before[kW * kH] = {};
    bool mixed = false;                                // one of them at least in this frame
    uint8_t dimmed[kH] = {}, dimmed_before[kH] = {};   // of 16, by line: a fade made by the engine's effects
    uint16_t bright = 0;
    bool missing = false;                              // a line at least of this frame was not given
    std::vector<ControlMark> found;
};
Screen g_screens[2];  // engine A, engine B
std::vector<ControlMark> g_marks[2];  // top, bottom

}  // namespace

bool (*g_control_words_on)() = nullptr;
std::string (*g_control_word)(const char* button, const char* language) = nullptr;

uint64_t control_fingerprint(const uint16_t* pixels, int stride, int w, int h) {
    // `seen` says for which call a colour has its number: nothing to clear between two calls.
    static std::mutex one;  // the textures' threads ask too (control_picture_in)
    std::lock_guard<std::mutex> lock(one);
    static uint32_t seen[32768], call;
    static uint16_t number[32768];
    if (++call == 0) std::memset(seen, 0, sizeof seen), call = 1;
    uint64_t hash = 0xCBF29CE484222325ull;
    uint32_t next = 0;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const uint32_t c = pixels[y * stride + x] & 0x7FFF;
            if (seen[c] != call) seen[c] = call, number[c] = uint16_t(next++);
            hash = (hash ^ number[c]) * 0x100000001B3ull;
        }
    }
    return hash;
}

uint64_t control_text_fingerprint(const uint8_t* text, size_t size) {
    uint64_t hash = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < size; i++) hash = (hash ^ text[i]) * 0x100000001B3ull;
    return hash;
}

void control_marks_in(const uint16_t* px, std::vector<ControlMark>& out) {
    out.clear();
    // The cards have a border of one colour around the screen: nothing else is hashed whole.
    const uint16_t edge = px[kW * 90];
    if (px[kW * 100] == edge && px[kW * 90 + 255] == edge && px[128] == edge && px[60] == edge && px[kW * 191 + 128] == edge) {
        const uint64_t print = control_fingerprint(px, kW, kW, kH);
        for (const Card& card : kCards) {
            if (card.print != print) continue;
            int64_t sum = 0;
            for (int i = 0; i < kW * kH; i += 7) sum += luma(px[i]);
            const float light = float(sum) / float((kW * kH + 6) / 7) / float(std::max<int>(1, card.luma));
            out.push_back({card.what, card.page, card.pages, 0, 0, kW, kH, 0, std::clamp(light, 0.0f, 1.0f)});
            return;
        }
    }
    const auto& classed = classes();
    const auto add_note = [&](const Note& note, int left, int top) {
        const uint16_t* p = px + top * kW + left;
        if (control_fingerprint(p, kW, note.w, note.h) != note.print) return false;
        const int x0 = std::max(0, left + note.left), y0 = std::max(0, top + note.top);
        const int x1 = std::min(kW, left + note.left + note.bw), y1 = std::min(kH, top + note.top + note.bh);
        out.push_back({note.what, 0, 0, int16_t(x0), int16_t(y0), int16_t(x1 - x0), int16_t(y1 - y0), uint16_t(p[0] & 0x7FFF), 1.0f});
        return true;
    };
    for (const Note& note : kNotes) {
        if (note.x >= 0) add_note(note, note.x, note.y);
    }
    constexpr int kFull = 0x1F * 77 + 0x0E * 150;  // the light of a button that answers
    for (int y = 0; y + 9 <= kH; y++) {
        const uint16_t* line = px + y * kW;
        for (int x = 1; x < kW - 1; x++) {
            const uint8_t cls = classed[line[x] & 0x7FFF];
            if (!cls) continue;
            if (cls & kOrange) {
                // (x, y) is the left end of the button's middle line.
                for (const int n : {13, 11}) {
                    const int top = y - (n / 2 - 1);
                    if (top < 0 || top + n > kH || x + n >= kW) continue;
                    const uint16_t* p = px + top * kW + x;
                    if (!ring(p, n)) continue;
                    const uint64_t print = control_fingerprint(p + 2 * kW + 2, kW, n - 4, n - 4);
                    for (const Letter& letter : kLetters) {
                        if (letter.print != print) continue;
                        const uint16_t c = line[x];
                        const float light = float((c & 31) * 77 + (c >> 5 & 31) * 150) / float(kFull);
                        out.push_back({letter.what, 0, 0, int16_t(x), int16_t(top), int16_t(n), int16_t(n), 0,
                                       light > 0.9f ? 1.0f : light});
                        break;
                    }
                }
            } else {
                if (x + 16 <= kW) {
                    uint32_t row = 0;
                    for (int i = 0; i < 16; i++) row |= uint32_t((classed[line[x + i] & 0x7FFF] & kLight) != 0) << i;
                    for (const Note& note : kNotes) {
                        const int left = x - note.probe_x, top = y - note.probe_y;
                        if (note.x >= 0 || (note.row ^ row) << std::max(0, 16 - (note.w - note.probe_x)) & 0xFFFF || left < 0 || top < 0 || left + note.w > kW || top + note.h > kH) continue;
                        if (add_note(note, left, top)) break;
                    }
                }
                for (const Tab& tab : kTabs) {
                    const int left = x - tab.probe_x, top = y - tab.probe_y;
                    if (left < 0 || top < 0 || left + tab.w > kW || top + tab.h > kH) continue;
                    const uint16_t* p = px + top * kW + left;
                    // Its corners are the tab's plain ground.
                    if (p[0] != p[tab.w - 1] || p[0] != p[(tab.h - 1) * kW] || p[0] == line[x]) continue;
                    if (control_fingerprint(p, kW, tab.w, tab.h) != tab.print) continue;
                    out.push_back({tab.what, 0, 0, int16_t(left), int16_t(top), int16_t(tab.w), int16_t(tab.h), p[0], 1.0f});
                    break;
                }
            }
        }
    }
}

bool control_picture_in(const uint32_t* pixels, int w, int h) {
    std::vector<uint16_t> screen(size_t(kW) * kH, 0);
    for (int y = 0; y < std::min(h, kH); y++)
        for (int x = 0; x < std::min(w, kW); x++) screen[size_t(y) * kW + size_t(x)] = uint16_t(pixels[size_t(y) * size_t(w) + size_t(x)] & 0x7FFF);
    std::vector<ControlMark> marks;
    control_marks_in(screen.data(), marks);
    return std::any_of(marks.begin(), marks.end(), [](const ControlMark& m) { return m.what >= ControlPicture::Kick && m.what != ControlPicture::Hand; });
}

void control_words_line(bool engine_a, uint32_t line, const uint16_t* pixels, const uint16_t* plain, const uint8_t* weight,
                        uint16_t master_bright, uint8_t dimmed) {
    Screen& s = g_screens[engine_a ? 0 : 1];
    if (line == 0) s.mixed = false;
    uint16_t* now = s.now + line * kW;
    for (int x = 0; x < kW; x++) now[x] = pixels[x] & 0x7FFF;
    if (plain) {
        s.mixed = true;
        for (int x = 0; x < kW; x++) s.plain[line * kW + uint32_t(x)] = plain[x] & 0x7FFF;
        std::memcpy(s.weight + line * kW, weight, kW);
    } else {
        std::memcpy(s.plain + line * kW, now, kW * sizeof *now);
        std::memset(s.weight + line * kW, 16, kW);
    }
    s.dimmed[line] = dimmed;
    s.bright = master_bright;
}

void control_words_same_line(bool engine_a, uint32_t line, bool plain, uint16_t master_bright) {
    Screen& s = g_screens[engine_a ? 0 : 1];
    if (line == 0) s.mixed = false;
    s.mixed |= plain;
    s.bright = master_bright;
}

bool control_words_wanted() { return g_control_words_on && g_control_words_on(); }

void control_words_no_line(bool engine_a) { g_screens[engine_a ? 0 : 1].missing = true; }

void control_words_vblank(bool a_on_top) {
    const bool on = control_words_wanted();
    for (int i = 0; i < 2; i++) {
        Screen& s = g_screens[i];
        std::vector<ControlMark>& out = g_marks[(i == 0) == a_on_top ? 0 : 1];
        out.clear();
        const bool missing = std::exchange(s.missing, false);
        if (!on || missing) continue;
        if (std::memcmp(s.now, s.before, sizeof s.now) != 0 || std::memcmp(s.weight, s.weight_before, sizeof s.weight) != 0 ||
            std::memcmp(s.dimmed, s.dimmed_before, sizeof s.dimmed) != 0) {
            std::memcpy(s.before, s.now, sizeof s.now);
            std::memcpy(s.weight_before, s.weight, sizeof s.weight);
            std::memcpy(s.dimmed_before, s.dimmed, sizeof s.dimmed);
            // A card in a fade is looked for as it was before it: dark, several of its colours are one.
            s.found.clear();
            const bool fades = std::find(std::begin(s.dimmed), std::end(s.dimmed), 0) == std::end(s.dimmed);
            if (fades) control_marks_in(s.plain, s.found);
            if (s.found.size() == 1 && s.found[0].w == kW && s.found[0].h == kH) {
                s.found[0].light *= float(16 - s.dimmed[kH / 2]) / 16;
            } else {  // the rest as the screen shows it, darker or not
                // A message that appears or goes is mixed with the picture under it: it is looked for as it was drawn.
                // Not in s.plain: the lines that stay the same are not given again (control_words_same_line).
                static uint16_t whole[kW * kH];
                std::memcpy(whole, s.plain, sizeof whole);
                for (int y = 0; y < kH; y++)
                    if (s.dimmed[y]) std::memcpy(whole + y * kW, s.now + y * kW, kW * sizeof *s.now);
                control_marks_in(s.mixed ? whole : s.now, s.found);
                if (s.mixed) {
                    for (ControlMark& m : s.found) m.shown = float(s.weight[(m.y + m.h / 2) * kW + m.x + m.w / 2]) / 16;
                }
            }
        }
        out = s.found;
        // A fade of the whole screen: darker (mode 2), or whiter, where our picture goes with the original's.
        const int mode = s.bright >> 14, k = std::min(s.bright & 31, 16);
        if (mode == 2) for (ControlMark& m : out) m.light *= float(16 - k) / 16;
        if (mode == 1 && k > 8) out.clear();
    }
}

const std::vector<ControlMark>& control_marks(int screen) { return g_marks[screen == 0 ? 0 : 1]; }

const char* control_text_for(uint64_t fingerprint, const char** language) {
    for (const Sentence& s : kSentences) {
        if (s.print != fingerprint) continue;
        if (language) *language = s.language;
        return s.text;
    }
    return nullptr;
}

std::string control_game_bytes(const std::string& utf8) {
    // The single bytes of the European fonts, then the shapes of a PlayStation pad and the arrows (Shift-JIS).
    static constexpr struct {
        const char* utf8;
        const char* game;
    } kMap[] = {{"à", "\xB1"}, {"â", "\xB3"}, {"ç", "\xB8"}, {"è", "\xB9"}, {"é", "\xBA"}, {"ê", "\xBB"}, {"ë", "\xBC"},
                {"î", "\xBF"}, {"ï", "\xC0"}, {"ô", "\xC5"}, {"ö", "\xC7"}, {"ù", "\xC9"}, {"û", "\xCB"}, {"ü", "\xCC"},
                {"ä", "\xB5"}, {"ñ", "\xC2"}, {"ì", "\xBD"}, {"ò", "\xC3"}, {"á", "\xB2"}, {"í", "\xBE"}, {"ó", "\xC4"},
                {"ú", "\xCA"}, {"œ", "\xB6"}, {"É", "\xD9"}, {"È", "\xD8"}, {"À", "\xD0"}, {"Ç", "\xD7"},
                {"Ä", "\xD4"}, {"Ö", "\xAE"}, {"Ü", "\xA4"}, {"Ñ", "\xA9"}, {"¡", "\xDF"}, {"¿", "\xA5"},
                {"Á", "\xD1"}, {"Í", "\xA6"}, {"Ó", "\xAB"}, {"Ú", "\xA2"}, {"○", "\x81\x9B"}, {"×", "\x81\x7E"},
                {"□", "\x81\xA0"}, {"△", "\x81\xA2"}, {"↑", "\x81\xAA"}, {"↓", "\x81\xAB"}, {"←", "\x81\xA9"}, {"→", "\x81\xA8"}};
    std::string out;
    for (size_t i = 0; i < utf8.size();) {
        if (uint8_t(utf8[i]) < 0x80) {
            out += utf8[i++];
            continue;
        }
        const auto* found = std::find_if(std::begin(kMap), std::end(kMap),
                                         [&](const auto& m) { return utf8.compare(i, std::strlen(m.utf8), m.utf8) == 0; });
        if (found == std::end(kMap)) return {};
        out += found->game;
        i += std::strlen(found->utf8);
    }
    return out;
}

std::string control_japanese_bytes(const std::string& utf8) {
    // The game's font has no half-width letters, nor the shapes of a PlayStation pad but the cross. The kanji are
    // those of our sentences and of the names of the keys (tools/tests/test_control_words.py checks both).
    static constexpr struct {
        const char* utf8;
        const char* game;
    } kMap[] = {{"、", "\x81\x41"}, {"。", "\x81\x42"}, {"・", "\x81\x45"}, {"？", "\x81\x48"}, {"！", "\x81\x49"}, {"ー", "\x81\x5B"},
                {"～", "\x81\x60"}, {"…", "\x81\x63"}, {"「", "\x81\x75"}, {"」", "\x81\x76"}, {"【", "\x81\x79"}, {"】", "\x81\x7A"},
                {"　", "\x81\x40"}, {"→", "\x81\xA8"}, {"←", "\x81\xA9"}, {"↑", "\x81\xAA"}, {"↓", "\x81\xAB"},
                {"×", "\x83\x6F\x83\x63"}, {"○", "\x82\xDC\x82\xE9"}, {"□", "\x82\xB5\x82\xA9\x82\xAD"},  // バツ, まる, しかく,
                {"△", "\x82\xB3\x82\xF1\x82\xA9\x82\xAD"},                                              // さんかく
                {"押", "\x89\x9F"}, {"下", "\x89\xBA"}, {"確", "\x8A\x6D"}, {"記", "\x8B\x4C"}, {"見", "\x8C\xA9"}, {"左", "\x8D\xB6"},
                {"字", "\x8E\x9A"}, {"時", "\x8E\x9E"}, {"十", "\x8F\x5C"}, {"上", "\x8F\xE3"}, {"説", "\x90\xE0"}, {"走", "\x91\x96"},
                {"動", "\x93\xAE"}, {"認", "\x94\x46"}, {"明", "\x96\xBE"}, {"右", "\x89\x45"}, {"録", "\x98\x5E"}};
    std::string out;
    const auto put = [&](int code) { out += char(code >> 8), out += char(code & 0xFF); };
    for (size_t i = 0; i < utf8.size();) {
        const uint8_t c = uint8_t(utf8[i]);
        if (c < 0x80) {
            i++;
            if (c >= '0' && c <= '9') put(0x824F + c - '0');
            else if (c >= 'A' && c <= 'Z') put(0x8260 + c - 'A');
            else if (c >= 'a' && c <= 'z') put(0x8281 + c - 'a');
            else if (c == '+') put(0x817B);
            else if (c == '-') put(0x817C);
            else if (c == '/') put(0x815E);
            else if (c == '.') put(0x8144);
            else if (c < 0x21 || c == '[' || c == '|' || c == ']') out += char(c);  // the marks of our sentences
            else return {};
            continue;
        }
        if ((c & 0xF0) == 0xE0 && i + 2 < utf8.size()) {
            const int code = (c & 0xF) << 12 | (uint8_t(utf8[i + 1]) & 0x3F) << 6 | (uint8_t(utf8[i + 2]) & 0x3F);
            if (code >= 0x3041 && code <= 0x3093) {
                put(0x829F + code - 0x3041), i += 3;
                continue;
            }
            if (code >= 0x30A1 && code <= 0x30F6) {
                const int k = code - 0x30A1;
                put(0x8340 + k + (k >= 0x3F)), i += 3;  // 0x837F is not a letter
                continue;
            }
        }
        const auto* found = std::find_if(std::begin(kMap), std::end(kMap),
                                         [&](const auto& m) { return utf8.compare(i, std::strlen(m.utf8), m.utf8) == 0; });
        if (found == std::end(kMap)) return {};
        out += found->game;
        i += std::strlen(found->utf8);
    }
    return out;
}

ControlLine control_line(const std::string& marked) {
    ControlLine line;
    int count = 0;  // the letters so far, without the ends of rows and of pages
    for (size_t i = 0; i < marked.size();) {
        const uint8_t c = uint8_t(marked[i]);
        if (c == '[') {
            line.rubies.push_back({count, 0, {}}), i++;
        } else if (c == '|') {
            const size_t end = marked.find(']', i);
            if (end == std::string::npos || line.rubies.empty()) return {};
            line.rubies.back().letters = count - line.rubies.back().at;
            line.rubies.back().text = marked.substr(i + 1, end - i - 1);
            i = end + 1;
        } else {
            const size_t n = c >= 0x80 && i + 1 < marked.size() ? 2 : 1;
            line.text.append(marked, i, n), i += n;
            if (c != '\n' && c != '\f') count++;
        }
    }
    line.letters = count;
    return line;
}

std::string control_sentence(const char* text, const char* language, std::string (*word)(const char*, const char*)) {
    std::string out;
    for (const char* p = text; *p;) {
        const char* end = *p == '{' ? std::strchr(p, '}') : nullptr;
        if (!end) {
            out += *p++;
            continue;
        }
        const std::string name = word ? word(std::string(p + 1, end).c_str(), language) : std::string();
        if (name.empty()) return {};
        out += name;
        p = end + 1;
    }
    return out;
}
#ifndef NTR_CONTROL_WORDS_ALONE

#ifdef NTR_BP_GAME

namespace {

// The French cartridges; the functions of main have the same address on the other European ones, its data
// moves by NTR_BP_SHIFT (button_play.cpp).
#if NTR_BP_GAME == 3
constexpr const char* kShowText = "0x02040360";
constexpr uint32_t kGlyphWidth = 0x0204DBE0u;
constexpr uint32_t kFont = 0x020C8314u;
constexpr uint32_t kRowWidth = 0x131Eu;
constexpr bool kJapanese = true;
#elif NTR_BP_GAME == 1
constexpr const char* kShowText = "0x020569e4";  // (window, text, ...): copies the whole line, cut in rows and pages
constexpr uint32_t kGlyphWidth = 0x02034168u;    // (font, a character) -> pixels
constexpr uint32_t kFont = 0x020C4C08u;          // the dialogue's font
constexpr uint32_t kRowWidth = 0x1E8Eu;          // in the window: pixels of a row
#else
constexpr const char* kShowText = "0x02056ec0";
constexpr uint32_t kGlyphWidth = 0x020342DCu;
constexpr uint32_t kFont = 0x020C45ECu;
constexpr uint32_t kRowWidth = 0x1E8Au;
#endif
#if NTR_BP_GAME != 3
constexpr bool kJapanese = false;
#endif
constexpr uint32_t kTextRoom = 0x200;  // the caller's buffer

const int kOwner = 0;

uint32_t guest_call(IeHookCall* call, uint32_t address, uint32_t r0, uint32_t r1) {
    Cpu& c = *reinterpret_cast<Cpu*>(call->cpu);
    const Cpu saved = c;
    c.r[13] -= 16;
    c.r[0] = r0, c.r[1] = r1, c.r[14] = 0;
    // No savestate can be taken before it returns (poll): cut_rows has strings on this stack, and what they hold is
    // not in a savestate.
    c.budget = std::numeric_limits<int32_t>::max();
    call_address(c, address);
    const uint32_t result = c.r[0];
    c = saved;
    return result;
}

// Each word of the sentence measured with the game's font, and the rows cut between words. In Japanese, a word is
// what stands between two spaces, wide (shown) or not (only a place to cut), and [kanji|furigana] is as wide as its kanji.
std::string cut_rows(IeHookCall* call, const std::string& text, int row) {
    const uint32_t font = rd32(kFont - uint32_t(NTR_BP_SHIFT)), scratch = call->args[1];
    std::string out, word;
    int pen = 0, word_w = 0;
    const auto flush = [&] {
        if (pen && pen + word_w >= row && !word.empty()) {
            while (!out.empty() && out.back() == ' ') out.pop_back();
            while (kJapanese && out.ends_with("\x81\x40")) out.resize(out.size() - 2);
            out += '\n', pen = 0;
        }
        out += word, pen += word_w;
        word.clear(), word_w = 0;
    };
    for (size_t i = 0; i < text.size(); i++) {
        const uint8_t c = uint8_t(text[i]);
        if (c == '\n' || c == '\f') {
            flush();
            out += char(c), pen = 0;
            continue;
        }
        if (kJapanese && (c == '[' || c == '|')) {
            const size_t end = c == '|' ? std::min(text.find(']', i), text.size() - 1) : i;
            word.append(text, i, end - i + 1), i = end;
            continue;
        }
        const size_t n = ((c >= 0x81 && c <= 0x9F) || (c >= 0xE0 && c <= 0xFC)) && i + 1 < text.size() ? 2 : 1;
        if (kJapanese && c == ' ') {
            flush();
            continue;
        }
        for (size_t k = 0; k < 3; k++) wr8(scratch + uint32_t(k), k < n ? uint8_t(text[i + k]) : 0);
        const int w = int(int8_t(guest_call(call, kGlyphWidth, font, scratch))) + 1;
        if (c == ' ' || (kJapanese && n == 2 && c == 0x81 && text[i + 1] == 0x40)) {
            flush();
            if (!kJapanese || pen) out.append(text, i, n), pen += w;
            i += n - 1;
            continue;
        }
        word.append(text, i, n), word_w += w;
        i += n - 1;
    }
    flush();
    return out;
}

// Beside a Japanese message: its colours (r2, from a letter: u16, colour u16, then the end of the message) and its
// furigana (r3, 16 of 0x2A bytes: the first letter u16, how many u8, +0xA the kana; 0xFF after the last).
void write_beside(IeHookCall* call, const ControlLine& line) {
    if (const uint32_t at = call->args[2]; at >= 0x02000000u && at < 0x02800000u - 8) {
        wr16(at + 4, uint16_t(line.letters));
        wr16(at + 6, 0x7FFF);
    }
    constexpr uint32_t kRubies = 16, kRubySize = 0x2A;
    const uint32_t at = call->args[3];
    if (at < 0x02000000u || at + kRubies * kRubySize > 0x02800000u) return;
    for (uint32_t i = 0; i < kRubies * kRubySize; i++) wr8(at + i, 0xFF);
    for (uint32_t i = 0; i < std::min<size_t>(kRubies, line.rubies.size()); i++) {
        const ControlLine::Ruby& ruby = line.rubies[i];
        const uint32_t one = at + i * kRubySize;
        wr16(one, uint16_t(ruby.at));
        wr8(one + 2, uint8_t(ruby.letters));
        for (uint32_t k = 0; k <= ruby.text.size() && k < 0x20; k++) wr8(one + 0xA + k, k < ruby.text.size() && k < 0x1F ? uint8_t(ruby.text[k]) : 0);
    }
}

int text_before(IeHookCall* call, void*) {
    const uint32_t at = call->args[1];
    if (!g_control_words_on || !g_control_words_on() || at < 0x02000000u || at + kTextRoom > 0x02800000u) return IE_HOOK_CONTINUE;
    uint8_t text[kTextRoom];
    size_t size = 0;
    while (size < kTextRoom && (text[size] = rd8(at + uint32_t(size))) != 0) size++;
    if (size == 0 || size == kTextRoom) return IE_HOOK_CONTINUE;
    const char* language = "";
    const char* ours = control_text_for(control_text_fingerprint(text, size), &language);
    if (!ours) return IE_HOOK_CONTINUE;
    const std::string words = control_sentence(ours, language, g_control_word);
    const std::string bytes = kJapanese ? control_japanese_bytes(words) : control_game_bytes(words);
    if (bytes.empty()) return IE_HOOK_CONTINUE;  // a button without a key, a letter the font has not
    ControlLine line;
    line.text = cut_rows(call, bytes, int(rd16(call->args[0] + kRowWidth)));
    if (kJapanese) line = control_line(line.text);
    const std::string& shown = line.text;
    const bool fits = shown.size() < kTextRoom;
    for (size_t i = 0; i <= (fits ? shown.size() : size); i++) {
        wr8(at + uint32_t(i), fits ? (i < shown.size() ? uint8_t(shown[i]) : 0) : (i < size ? text[i] : 0));
    }
    if (fits && kJapanese) write_beside(call, line);
    if (fits) NTR_LOG("[controls] a line of dialogue in the player's controls (%016llX)\n", static_cast<unsigned long long>(control_text_fingerprint(text, size)));
    return IE_HOOK_CONTINUE;
}

}  // namespace

void control_words_install_hooks() {
    static bool done = false;
    if (done || modhooks::locked()) return;
    done = true;
    modhooks::Target target;
    std::string error;
    if (!modhooks::resolve(kShowText, target, error) || modhooks::add(&kOwner, target, IE_HOOK_PRE, text_before, nullptr) < 0) {
        NTR_LOG("[controls] the dialogues keep the DS's words: %s\n", error.c_str());
    }
}

#else
void control_words_install_hooks() {}
#endif

#endif  // NTR_CONTROL_WORDS_ALONE

}  // namespace ntr
