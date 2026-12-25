// The pure part of the station (ntr/station.h): the save's list of open places, and the agent written into the
// chapters' scripts. The formats are those of docs/modding/WORLD.md; tools/event_script.py does the same for modders.
#include <ntr/station.h>

#include <algorithm>
#include <cstring>
#include <iterator>
#include <optional>

#include <ntr/ie1_sprite_sheet.h>

#include "../game/letters.h"

namespace ntr::station {

namespace {

uint16_t load16(const Bytes& d, size_t at) { return uint16_t(d[at] | d[at + 1] << 8); }
uint32_t load32(const Bytes& d, size_t at) { return uint32_t(load16(d, at)) | uint32_t(load16(d, at + 2)) << 16; }
void store16(Bytes& d, size_t at, uint32_t v) { d[at] = uint8_t(v), d[at + 1] = uint8_t(v >> 8); }
void store32(Bytes& d, size_t at, uint32_t v) { store16(d, at, v), store16(d, at + 2, v >> 16); }
void add16(Bytes& d, uint32_t v) { d.push_back(uint8_t(v)), d.push_back(uint8_t(v >> 8)); }
void add32(Bytes& d, uint32_t v) { add16(d, v), add16(d, v >> 16); }

// --- The save ----------------------------------------------------------------------------------

constexpr size_t kImageSize = 0x10000;
constexpr int kEntries = 12;      // places of a region of the travel map
constexpr uint8_t kStation = 6;   // in both games, of the town: region 0 of IE1, 1 of IE2

// The maps with a way out to the travel map (area 10): the train takes the player from there only, as the travel map
// itself would. Anywhere else (a room, a dungeon, a scene) the game opens where it was saved.
constexpr std::string_view kOutsideIe1[] = {
    "mr01b01", "mr01b07", "mr01b51", "mr01b52", "mr01b91", "mr01i17", "mr02b02", "mr02b03", "mr02b04",
    "mr02b05", "mr02b07", "mr02b08", "mr02b09", "mr02b10", "mr02b11", "mr02b12", "mr02b91", "mr03b01"};
constexpr std::string_view kOutsideIe2[] = {
    "mr01b07", "mr01b52", "mr02b02", "mr02b03", "mr02b04", "mr02b05", "mr02b07", "mr02b08", "mr02b09", "mr02b10", "mr02b11", "mr02b12",
    "mr02b91", "mr03b01", "mr07b01", "mr07b03", "mr07b04", "mr07b05", "mr08b01", "mr08b03", "mr09b02", "mr09b03", "mr09b04", "mr09b05",
    "mr10b01", "mr10b02", "mr10b03", "mr10b05", "mr11b01", "mr11b03", "mr12b02", "mr12b03", "mr12b04", "mr12b06", "mr13b01", "mr13b04",
    "mr13b05", "mr14b01", "mr14b02", "mr14b03", "mr15b01", "mr15b03", "mr16b01", "mr16i07", "mr99i03"};

// --- The scripts -------------------------------------------------------------------------------

constexpr size_t kHeader = 0x20;
constexpr size_t kBiggestScript = 0x20000;
constexpr uint32_t kOnMap = 0x1017, kOnTalk = 0x1014;
enum Op : uint16_t {
    Function = 0x3001, When = 0x6012, Open = 0x6001, Close = 0x6002, Else = 0x600C, If = 0x6008,
    SameText = 0x7011, ThisMap = 0x4027, Equal = 0x7003, SpokenTo = 0x4015, SpokenVariant = 0x405F,
    Look = 0x3058, Put = 0x305A, Turn = 0x305C,
    Speaker = 0x301A, Say = 0x301D, Ask = 0x3057, Answer = 0x4020, EndTalk = 0x301E,
};

// The agent: the record 1754 of the players' table, a policeman of both games in the cap of the stations' staff, whom
// nothing else puts on this map; the variant is ours (the games' passers-by have less than 26).
constexpr uint32_t kAgent = 1754, kVariant = 40;
constexpr double kAt[] = {-2, 0.14, -18}, kFacing = 0;

struct Arg {
    enum Kind : uint8_t { Int = 1, Fixed = 2, Text = 3, Result = 4 };
    Kind kind = Int;
    uint32_t value = 0;
    std::string text;
    Arg(uint32_t v) : value(v) {}
    Arg(double v) : kind(Fixed), value(uint32_t(int32_t(v < 0 ? v * 4096 - 0.5 : v * 4096 + 0.5))) {}
    Arg(std::string s) : kind(Text), text(std::move(s)) {}
    static Arg result(uint32_t step) {
        Arg a(step);
        a.kind = Result;
        return a;
    }
};

class Writer {
public:
    Writer(const Bytes& script, const Bytes& text) : code_(script), text_(text) {
        steps_ = load16(script, 12), strings_ = load16(script, 14);
    }

    // One command after the others; returns its number. `wait`: the script goes on once it is over (a question does
    // not wait: its answers show with it).
    uint32_t add(uint16_t op, std::vector<Arg> args = {}, bool wait = true) {
        steps_++;
        Bytes kinds((args.size() + 7) / 8 * 4), values;
        for (size_t i = 0; i < args.size(); i++) {
            const Arg& a = args[i];
            kinds[i / 2] = uint8_t(kinds[i / 2] | a.kind << (i % 2 ? 4 : 0));
            if (a.kind != Arg::Text) {
                add32(values, a.value);
                continue;
            }
            add32(values, strings_++);
            const size_t size = (8 + a.text.size() + 2 + 3) / 4 * 4;
            add16(text_, steps_), add16(text_, uint32_t(i + 1)), add16(text_, uint32_t(size)), add16(text_, 0);
            text_.insert(text_.end(), a.text.begin(), a.text.end());
            text_.resize(text_.size() + size - 8 - a.text.size());
        }
        add16(code_, steps_), add16(code_, uint32_t(8 + kinds.size() + values.size())), add16(code_, op);
        code_.push_back(uint8_t(args.size())), code_.push_back(wait);
        code_.insert(code_.end(), kinds.begin(), kinds.end());
        code_.insert(code_.end(), values.begin(), values.end());
        return steps_;
    }
    uint32_t next() const { return steps_ + 1; }

    struct Block {
        uint32_t depth, step;
        size_t end_at;
    };
    Block open(uint32_t depth) {
        const uint32_t step = add(Open, {depth, 0u});
        return {depth, step, code_.size() - 4};
    }
    void close(const Block& b) {
        const uint32_t step = add(Close, {b.depth, b.step});
        store32(code_, b.end_at, step);
    }

    bool finish(Bytes& script, Bytes& text) {
        const size_t records = code_.size() - kHeader, strings = text_.size() - 4;
        if (steps_ > 0xFFFF || strings_ > 0xFFFF || code_.size() > kBiggestScript || strings > kBiggestScript) return false;
        store32(code_, 8, uint32_t(kHeader + records + strings));
        store16(code_, 12, steps_), store16(code_, 14, strings_);
        store32(code_, 16, uint32_t(records)), store32(code_, 20, uint32_t(strings));
        store32(text_, 0, uint32_t(strings));
        script = std::move(code_), text = std::move(text_);
        return true;
    }

private:
    Bytes code_, text_;
    uint32_t steps_ = 0, strings_ = 0;
};

constexpr uint32_t kFunctions = 256;  // a script being run keeps a byte for each number

// The highest function number of a chapter's script, which has functions for both events; nothing for another script.
std::optional<uint32_t> last_function(const Bytes& script, const Bytes& text) {
    if (script.size() < kHeader || std::memcmp(script.data(), "SSD", 4) != 0 || text.size() < 4) return std::nullopt;
    if (script.size() != kHeader + load32(script, 16) || text.size() != 4 + size_t(load32(text, 0))) return std::nullopt;
    uint32_t last = 0, steps = 0;
    bool on_map = false, on_talk = false;
    for (size_t at = kHeader; at < script.size();) {
        if (at + 8 > script.size()) return std::nullopt;
        const size_t size = load16(script, at + 2);
        if (size < 8 || at + size > script.size()) return std::nullopt;
        steps++;
        const size_t values = 8 + (size_t(script[at + 6]) + 7) / 8 * 4;  // after a word of kinds for every eight of them
        if (load16(script, at + 4) == Function && script[at + 6] >= 2 && size >= values + 8) {
            last = std::max(last, load32(script, at + values));
            on_map |= load32(script, at + values + 4) == kOnMap, on_talk |= load32(script, at + values + 4) == kOnTalk;
        }
        at += size;
    }
    if (steps != load16(script, 12) || !on_map || !on_talk || last + 2 >= kFunctions) return std::nullopt;
    return last;
}

// The game's letters: ASCII, and one byte for those of the European fonts; a letter it has not is left out.
std::string letters(std::string_view utf8) {
    std::string out;
    for (size_t k = 0; k < utf8.size();) {
        const uint8_t c = uint8_t(utf8[k]);
        const size_t n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        const std::string_view one = utf8.substr(k, n);
        k += n;
        if (n == 1 && c == '\n') out += "\\n";  // as the scripts write them
        else if (n == 1 && c == '\f') out += "\\f";
        else if (n == 1) out += char(c);
        else
            for (size_t i = 0; i < std::size(game::kLetters); i++)
                if (game::kLetters[i] && one == game::kLetters[i]) out += char(0xA1 + i);
    }
    return out;
}

// --- The packs ---------------------------------------------------------------------------------

constexpr size_t kPackHeader = 0x30, kPackEntry = 12, kPackLargest = 0x1C;

struct Entry {
    uint32_t key = 0;
    Bytes stored;
    bool filled = true;  // false: a free line at the end of the index (IE2), all ones
};

bool read_pack(const Pack& p, std::vector<Entry>& out) {
    if (p.index.size() < kPackHeader || std::memcmp(p.index.data(), "PackNum", 7) != 0) return false;
    for (size_t at = kPackHeader; at + kPackEntry <= p.index.size(); at += kPackEntry) {
        const size_t start = load32(p.index, at + 4), size = load32(p.index, at + 8);
        if (start == 0xFFFFFFFF && size == 0xFFFFFFFF) {
            out.push_back({load32(p.index, at), {}, false});
            continue;
        }
        if (start > p.body.size() || size > p.body.size() - start) return false;
        out.push_back({load32(p.index, at), Bytes(p.body.begin() + ptrdiff_t(start), p.body.begin() + ptrdiff_t(start + size))});
    }
    return true;
}

void write_pack(Pack& p, const std::vector<Entry>& entries) {
    uint32_t largest = load32(p.index, kPackLargest);
    p.body.clear();
    for (size_t i = 0; i < entries.size(); i++) {
        const Bytes& d = entries[i].stored;
        if (!entries[i].filled) continue;
        store32(p.index, kPackHeader + kPackEntry * i + 4, uint32_t(p.body.size()));
        store32(p.index, kPackHeader + kPackEntry * i + 8, uint32_t(d.size()));
        p.body.insert(p.body.end(), d.begin(), d.end());
        p.body.resize((p.body.size() + 15) / 16 * 16);
        largest = std::max(largest, uint32_t((d.size() + 15) / 16 * 16));  // the room the game takes to read one
    }
    store32(p.index, kPackLargest, largest);
}

}  // namespace

Stop read_stop(const Bytes& image, bool ie2) {
    Stop out;
    if (image.size() != kImageSize) return out;
    const size_t places = (ie2 ? 0x4CC8 : 0x4ABC) + 0xA4, region = ie2 ? 1 : 0;
    for (int slot = 0; slot < kEntries; slot++) {
        const size_t at = places + region * kEntries * 8 + size_t(slot) * 8;
        if (image[at + 1] != kStation) continue;
        out.open = true;
        out.place = uint8_t(region * kEntries + kStation);
        out.script = load32(image, at + 4);
    }
    const char* map = reinterpret_cast<const char*>(&image[ie2 ? 0x5250 : 0x5044]);
    out.map.assign(map, strnlen(map, 16));
    const auto in = [&](const auto& maps) { return std::find(std::begin(maps), std::end(maps), out.map) != std::end(maps); };
    out.outside = ie2 ? in(kOutsideIe2) : in(kOutsideIe1);
    return out;
}

Talk agent_talk(std::string_view lang, bool to_ie2, bool open) {
    struct Texts {
        std::string_view lang;
        const char *closed, *hello, *question, *yes, *no;
    };
    // Rows of 34 letters at most, three to a page. %s: the other game.
    static constexpr Texts kTexts[] = {
        {"en", "One day, trains will leave here\nfor %s.\fBut the station is still closed\nover there. Come back later!",
         "This train goes to\n%s!", "I save your game before we leave.\nAll aboard?", "Off we go!", "Another time, then."},
        {"fr", "Un jour, un train partira d'ici\npour %s.\fMais là-bas, la gare est encore\nfermée. Reviens plus tard!",
         "Ce train va jusqu'à\n%s!", "Ta partie est sauvegardée avant\nle départ. Tu montes?", "En voiture!", "Une autre fois, alors."},
        {"it", "Un giorno, da qui partirà un treno\nper %s.\fMa laggiù la stazione è ancora\nchiusa. Torna più tardi!",
         "Questo treno va fino a\n%s!", "La partita viene salvata prima\ndi partire. Sali?", "Si parte!", "Sarà per un'altra volta."},
        {"es", "Algún día saldrá de aquí un tren\nhacia %s.\fPero allí la estación aún está\ncerrada. ¡Vuelve más tarde!",
         "¡Este tren va hasta\n%s!", "La partida se guarda antes\nde salir. ¿Subes?", "¡Nos vamos!", "Otra vez será."},
    };
    const Texts* t = &kTexts[0];
    for (const Texts& one : kTexts)
        if (one.lang == lang) t = &one;
    const auto fill = [&](std::string s) {
        if (const size_t at = s.find("%s"); at != std::string::npos) s.replace(at, 2, to_ie2 ? "Inazuma Eleven 2" : "Inazuma Eleven");
        return s;
    };
    if (!open) return {{fill(t->closed)}, {}, {}, {}};
    return {{fill(t->hello)}, t->question, t->yes, t->no};
}

bool add_agent(Bytes& script, Bytes& text, const Talk& talk) {
    const std::optional<uint32_t> last = last_function(script, text);
    if (!last) return false;
    Writer w(script, text);
    const auto result = Arg::result;
    const std::string square = kSquare;

    w.add(Function, {*last + 1, kOnMap});
    uint32_t at = w.next();
    w.add(When, {result(at + 1)});
    w.add(SameText, {result(at + 2), square});
    w.add(ThisMap);
    Writer::Block all = w.open(0);
    w.add(Look, {kAgent, kVariant});
    w.add(Put, {kAgent, kVariant, kAt[0], kAt[1], kAt[2]});
    w.add(Turn, {kAgent, kVariant, kFacing});
    w.close(all);

    w.add(Function, {*last + 2, kOnTalk});
    at = w.next();
    w.add(When, {result(at + 1), result(at + 3), result(at + 5)});
    w.add(SameText, {result(at + 2), square});
    w.add(ThisMap);
    w.add(Equal, {result(at + 4), kAgent});
    w.add(SpokenTo);
    w.add(Equal, {result(at + 6), kVariant});
    w.add(SpokenVariant);
    all = w.open(0);
    const auto say = [&](const std::string& line, bool wait = true) {
        w.add(Speaker, {1u, kAgent, kVariant, 1u});
        w.add(Say, {letters(line)}, wait);
    };
    for (const std::string& line : talk.lines) say(line);
    if (!talk.question.empty()) {
        say(talk.question, false);
        w.add(Ask);
        w.add(If, {result(w.next() + 1)});
        w.add(Answer);
        Writer::Block part = w.open(1);
        say(talk.yes);
        w.add(kEventLog, {std::string("STATION"), kGoMark});
        w.close(part);
        w.add(Else, {1u});
        part = w.open(1);
        say(talk.no);
        w.close(part);
    }
    w.add(EndTalk);
    w.close(all);
    return w.finish(script, text);
}

int add_agent(Pack& scripts, Pack& texts, bool ie2, const Talk& talk) {
    std::vector<Entry> code, lines;
    if (!read_pack(scripts, code) || !read_pack(texts, lines)) return 0;
    const uint32_t first = ie2 ? 21000000 : 91000000;
    int done = 0;
    for (Entry& e : code) {
        if (e.key < first || e.key >= first + 990000 || e.stored.empty()) continue;
        const auto said = std::find_if(lines.begin(), lines.end(), [&](const Entry& l) { return l.key == e.key; });
        Bytes script, text;
        if (said == lines.end() || !online::ie1_lz10_decompress(e.stored.data(), e.stored.size(), script) ||
            !online::ie1_lz10_decompress(said->stored.data(), said->stored.size(), text) || !add_agent(script, text, talk)) {
            continue;
        }
        e.stored = lz10_pack(script), said->stored = lz10_pack(text);
        done++;
    }
    if (done) write_pack(scripts, code), write_pack(texts, lines);
    return done;
}

Bytes lz10_pack(const Bytes& data) {
    constexpr size_t kLongest = 18, kShortest = 3, kFarthest = 0x1000;
    constexpr int kTries = 32;
    Bytes out;
    add32(out, 0x10 | uint32_t(data.size()) << 8);
    std::vector<int32_t> last(0x1000, -1), before(data.size(), -1);  // the places of the same three letters, newest first
    const auto key = [&](size_t i) { return (data[i] ^ data[i + 1] << 4 ^ data[i + 2] << 7) & 0xFFF; };
    size_t flags_at = 0;
    int count = 0;
    for (size_t i = 0; i < data.size();) {
        size_t best = 0, from = 0;
        if (i + kShortest <= data.size()) {
            int tries = kTries;
            for (int32_t k = last[size_t(key(i))]; k >= 0 && i - size_t(k) <= kFarthest && tries--; k = before[size_t(k)]) {
                if (i - size_t(k) < 2) continue;  // some decoders write two bytes at a time
                size_t n = 0;
                while (n < kLongest && i + n < data.size() && data[size_t(k) + n] == data[i + n]) n++;
                if (n > best) best = n, from = size_t(k);
            }
        }
        if (count++ % 8 == 0) flags_at = out.size(), out.push_back(0);
        size_t taken = 1;
        if (best >= kShortest) {
            out[flags_at] = uint8_t(out[flags_at] | 0x80 >> (count - 1) % 8);
            const size_t distance = i - from - 1;
            out.push_back(uint8_t((best - kShortest) << 4 | distance >> 8)), out.push_back(uint8_t(distance));
            taken = best;
        } else {
            out.push_back(data[i]);
        }
        for (size_t k = i; k < i + taken; k++)
            if (k + kShortest <= data.size()) before[k] = last[size_t(key(k))], last[size_t(key(k))] = int32_t(k);
        i += taken;
    }
    out.resize((out.size() + 3) / 4 * 4);
    return out;
}

}  // namespace ntr::station
