// The pure part of the station (ntr/station.h), on scripts and saves made here: nothing of the games.
#include <ntr/station.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <random>

#include <ntr/ie1_sprite_sheet.h>

using namespace ntr::station;

static int bad = 0;
static void expect(bool ok, const char* what) {
    if (!ok) std::printf("FAIL: %s\n", what), bad++;
}

static uint16_t u16(const Bytes& d, size_t at) { return uint16_t(d[at] | d[at + 1] << 8); }
static uint32_t u32(const Bytes& d, size_t at) { return uint32_t(u16(d, at)) | uint32_t(u16(d, at + 2)) << 16; }
static void put16(Bytes& d, uint32_t v) { d.push_back(uint8_t(v)), d.push_back(uint8_t(v >> 8)); }
static void put32(Bytes& d, uint32_t v) { put16(d, v), put16(d, v >> 16); }
static void set32(Bytes& d, size_t at, uint32_t v) {
    for (int i = 0; i < 4; i++) d[at + size_t(i)] = uint8_t(v >> 8 * i);
}

// A script whose functions are (number, event).
static Bytes script_of(const std::vector<std::pair<uint32_t, uint32_t>>& functions) {
    Bytes d = {'S', 'S', 'D', 0, 1, 0, 3, 0};
    d.resize(0x20);
    uint32_t step = 0;
    for (const auto& [number, event] : functions) {
        put16(d, ++step), put16(d, 20), put16(d, 0x3001), d.push_back(2), d.push_back(1);
        put32(d, 0x11), put32(d, number), put32(d, event);
    }
    set32(d, 8, uint32_t(d.size())), set32(d, 12, step), set32(d, 16, uint32_t(d.size() - 0x20));
    return d;
}

struct Command {
    uint16_t op;
    bool wait;
    std::vector<uint32_t> args;
};
static std::vector<Command> commands(const Bytes& d) {
    std::vector<Command> out;
    for (size_t at = 0x20; at + 8 <= d.size(); at += u16(d, at + 2)) {
        Command c{u16(d, at + 4), d[at + 7] != 0, {}};
        const size_t n = d[at + 6], first = at + 8 + (n + 7) / 8 * 4;
        for (size_t i = 0; i < n; i++) c.args.push_back(u32(d, first + 4 * i));
        expect(u16(d, at) == out.size() + 1, "the commands are numbered in order");
        expect(first + 4 * n == at + u16(d, at + 2), "a command's size is that of its arguments");
        out.push_back(c);
    }
    return out;
}

static void test_agent() {
    const Bytes no_text(4), chapter = script_of({{1, 0x2000}, {7, 0x1017}, {9, 0x1014}});
    Bytes script = chapter, text = no_text;
    const Talk talk = agent_talk("fr", true, true);
    expect(add_agent(script, text, talk), "a chapter takes the agent");
    expect(std::equal(chapter.begin() + 0x20, chapter.end(), script.begin() + 0x20), "what the chapter had is untouched");
    const std::vector<Command> all = commands(script);
    expect(all.size() == u16(script, 12), "the header counts the commands");
    expect(script.size() == 0x20 + u32(script, 16), "the header has the size of the commands");
    expect(all[3].op == 0x3001 && all[3].args == std::vector<uint32_t>{10, 0x1017}, "the first new function: the map is set up");
    int functions = 0, depth = 0, marks = 0;
    for (size_t i = 0; i < all.size(); i++) {
        const Command& c = all[i];
        functions += c.op == 0x3001;
        if (c.op == 0x6001) {  // a block ends where it says, and its end says where it starts
            depth++;
            const Command& end = all[c.args[1] - 1];
            expect(end.op == 0x6002 && end.args == std::vector<uint32_t>{c.args[0], uint32_t(i + 1)}, "a block and its end know each other");
        }
        if (c.op == 0x6002) depth--;
        if (c.op == 0x3057) expect(all[i - 1].op == 0x301D && !all[i - 1].wait, "the question's text does not wait for a button");
        if (c.op == kEventLog) marks++, expect(c.args.size() == 2 && c.args[1] == kGoMark, "yes ends with our mark");
    }
    expect(functions == 5 && depth == 0 && marks == 1, "two functions more, closed blocks, one mark");
    // The strings: each names its command, and the header counts them.
    size_t strings = 0, at = 4;
    for (; at + 8 <= text.size(); at += u16(text, at + 4), strings++) {
        expect(u16(text, at) >= 1 && u16(text, at) <= all.size() && u16(text, at + 4) % 4 == 0, "a string belongs to a command");
        const char* s = reinterpret_cast<const char*>(&text[at + 8]);
        for (; *s; s++) expect(uint8_t(*s) < 0xE0 && *s != '\n', "the texts are in the game's letters");
    }
    expect(at == text.size() && u32(text, 0) == text.size() - 4 && strings == u16(script, 14), "the strings add up");

    // A function with many arguments has two words of kinds before its number; and a number is under 256.
    const auto with_long = [&](uint32_t number) {
        Bytes d = chapter;
        const std::vector<uint32_t> args = {number, 0x1017, 1, 2, 3, 4, 5, 6, 7, 8};
        put16(d, 4), put16(d, uint32_t(8 + 8 + 4 * args.size())), put16(d, 0x3001), d.push_back(uint8_t(args.size())), d.push_back(1);
        put32(d, 0x11111111), put32(d, 0x11);
        for (const uint32_t a : args) put32(d, a);
        set32(d, 8, uint32_t(d.size())), set32(d, 12, 4), set32(d, 16, uint32_t(d.size() - 0x20));
        return d;
    };
    script = with_long(20), text = no_text;
    expect(add_agent(script, text, talk) && commands(script)[4].args[0] == 21, "the number after the highest, whatever its record");
    script = with_long(254), text = no_text;
    expect(!add_agent(script, text, talk), "no number left: untouched");

    script = chapter, text = no_text;
    expect(add_agent(script, text, agent_talk("es", false, false)), "a closed station has an agent too");
    for (const Command& c : commands(script)) expect(c.op != kEventLog && c.op != 0x3057, "but he asks nothing");

    // Not a chapter, cut, or with its strings elsewhere: untouched.
    for (Bytes other : {script_of({{1, 0x1017}}), Bytes(chapter.begin(), chapter.end() - 4), Bytes{}, Bytes(64)}) {
        const Bytes was = other;
        Bytes t = no_text;
        expect(!add_agent(other, t, talk) && other == was && t == no_text, "another script is left alone");
    }
}

static void test_texts() {
    for (const char* lang : {"en", "fr", "it", "es", "xx"}) {
        for (int k = 0; k < 4; k++) {
            Talk t = agent_talk(lang, k & 1, k & 2);
            t.lines.push_back(t.question), t.lines.push_back(t.yes), t.lines.push_back(t.no);
            for (const std::string& line : t.lines) {
                int row = 0, rows = 1;
                expect(line.find('%') == std::string::npos, "the game's name is filled in");
                for (const char c : line) {
                    if (c == '\n' || c == '\f') rows = c == '\n' ? rows + 1 : 1, row = 0;
                    else row += (c & 0xC0) != 0x80;
                    expect(row <= 34 && rows <= 3, "a line fits the game's window");
                }
            }
        }
    }
}

static void test_packs() {
    std::mt19937 any(7);
    for (const size_t size : {0, 1, 2, 3, 17, 5000, 70000}) {
        Bytes d(size), back;
        for (size_t i = 0; i < size; i++) d[i] = uint8_t(i % 100 < 60 ? i % 7 : any());
        const Bytes packed = lz10_pack(d);
        expect(ntr::online::ie1_lz10_decompress(packed.data(), packed.size(), back) && back == d, "LZ10 there and back");
        if (size > 1000) expect(packed.size() < size, "LZ10 is smaller");
    }
    const auto pack_of = [](const std::vector<std::pair<uint32_t, Bytes>>& entries) {
        Pack p;
        p.index = Bytes(0x30);
        std::memcpy(p.index.data(), "PackNum 20080626", 16);
        for (const auto& [key, data] : entries) {
            put32(p.index, key), put32(p.index, uint32_t(p.body.size())), put32(p.index, uint32_t(data.size()));
            p.body.insert(p.body.end(), data.begin(), data.end());
            p.body.resize((p.body.size() + 15) / 16 * 16);
        }
        return p;
    };
    const Bytes chapter = lz10_pack(script_of({{1, 0x1017}, {2, 0x1014}})), text = lz10_pack(Bytes(4)), other(33, 5);
    Pack scripts = pack_of({{5, other}, {91010000, chapter}, {91020000, {}}, {92010000, chapter}});
    Pack texts = pack_of({{5, other}, {91010000, text}, {92010000, text}});
    scripts.index.insert(scripts.index.end(), 12, 0xFF);  // the free line of IE2's packs
    expect(add_agent(scripts, texts, true, agent_talk("en", false, true)) == 0, "IE2's chapters have other numbers");
    const Pack was = texts;
    expect(add_agent(scripts, texts, false, agent_talk("en", true, true)) == 1, "one chapter in this pack");
    expect(Bytes(scripts.body.begin(), scripts.body.begin() + 33) == other, "the other entries are the same");
    Bytes script, back;
    const size_t at = 0x30 + 12;
    expect(u32(scripts.index, at) == 91010000 &&
               ntr::online::ie1_lz10_decompress(&scripts.body[u32(scripts.index, at + 4)], u32(scripts.index, at + 8), script) &&
               commands(script).size() > 20, "the chapter is longer");
    expect(std::count(scripts.index.end() - 12, scripts.index.end(), 0xFF) == 12, "a free line stays free");
    expect(u32(scripts.index, 0x1C) >= u32(scripts.index, at + 8), "the game makes room for the biggest entry");
    expect(texts.index.size() == was.index.size() && texts.body != was.body, "its texts too");
    Pack cut = pack_of({{91010000, chapter}});
    cut.body.clear();
    expect(add_agent(cut, texts, false, agent_talk("en", true, true)) == 0, "a cut pack is left alone");
}

static void test_saves() {
    for (const bool ie2 : {false, true}) {
        Bytes image(0x10000);
        const size_t entry = (ie2 ? 0x4CC8 + 96 : 0x4ABC) + 0xA4 + 5 * 8, map = ie2 ? 0x5250 : 0x5044;
        expect(!read_stop(image, ie2).open, "an empty list: closed");
        image[entry] = image[entry + 1] = 6;
        set32(image, entry + 4, 123);
        std::memcpy(&image[map], "mr02b05", 8);
        Stop s = read_stop(image, ie2);
        expect(s.open && s.outside && s.place == (ie2 ? 18 : 6) && s.script == 123 && s.map == "mr02b05", "open, and the train may take the player");
        std::memcpy(&image[map], "mr16b40", 8);
        s = read_stop(image, ie2);
        expect(s.open && !s.outside, "not from a dungeon");
    }
    expect(!read_stop(Bytes(100), true).open, "not a save");
}

int main() {
    test_agent();
    test_texts();
    test_packs();
    test_saves();
    if (!bad) std::printf("ok\n");
    return bad != 0;
}
