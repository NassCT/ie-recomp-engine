// data.json (mod_data.h): compiled and run by tools/tests/test_mod_data.py on made-up tables and packs.
// Prints one line per failed check and exits with 1 if any failed.
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include <ntr/common.h>
#include <ntr/package.h>

#include "game_text.h"
#include "mod_data.h"
#include "runtime.h"

namespace ntr {
void log_printf(const char*, ...) {}
const GameVersion& game_version() {
    static const GameVersion version{"TEST", "test", "Test", "Test", "", "", "en"};
    return version;
}
}  // namespace ntr

namespace {

using namespace ntr;

int g_failures = 0;

void expect(bool ok, const std::string& what) {
    if (ok) return;
    std::printf("FAIL: %s\n", what.c_str());
    g_failures++;
}

void put32(ModBytes& b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i)));
}

ModBytes bytes(const std::string& s) { return ModBytes(s.begin(), s.end()); }

// The game of the test: a table of 4 rows of 4 bytes, texts, a numbered pack (compressed) and a hashed one.
std::map<std::string, ModBytes> make_game() {
    std::map<std::string, ModBytes> game;
    game["t/fr/table.dat"] = {1, 1, 1, 1, 2, 2, 2, 2, 0, 0, 0, 0, 4, 4, 4, 4};
    ModBytes texts(5 * 32, 0);
    std::memcpy(&texts[0], "One", 3);
    std::memcpy(&texts[32], "This one is long and runs over its own line.", 44);  // lines 1 and 2
    std::memcpy(&texts[4 * 32], "Last", 4);
    game["t/fr/texts.str"] = texts;
    ModBytes index = bytes("PackNum 20080626"), body;
    index.resize(0x30, 0);
    const std::vector<std::pair<uint32_t, std::string>> entries = {{10, "the first entry, entry, entry"}, {30, "the other"}};
    for (const auto& [key, text] : entries) {
        const ModBytes packed = lz10_compress(bytes(text));
        put32(index, key), put32(index, uint32_t(body.size())), put32(index, uint32_t(packed.size()));
        body.insert(body.end(), packed.begin(), packed.end());
        body.resize((body.size() + 15) / 16 * 16, 0);
    }
    index.resize(0x30 + 32, 0xFF);
    index[0x10] = uint8_t(index.size()), index[0x16] = 2, index[0x18] = 16, index[0x1C] = 48;
    game["p/pack.pkh"] = index, game["p/pack.pkb"] = body;
    ModBytes hashed, plain = bytes("plain entry.....");
    const std::string name = "one.pac_";
    put32(hashed, crc32(reinterpret_cast<const uint8_t*>(name.data()), name.size())), put32(hashed, 0), put32(hashed, 16);
    hashed.insert(hashed.end(), plain.begin(), plain.begin() + 4);
    game["p/names.pkh"] = hashed, game["p/names.pkb"] = plain;
    return game;
}

struct World {
    std::map<std::string, ModBytes> game = make_game(), now = game;
    std::map<std::string, ModBytes> files = {{"data/new.bin", bytes("a new entry")}};
    ModDataOwners owners;
    std::vector<std::string> warnings;
    std::string error;

    ModDataSource source() {
        const auto from = [](std::map<std::string, ModBytes>& set) {
            return [&set](const std::string& path) -> std::optional<ModBytes> {
                const auto found = set.find(path);
                return found == set.end() ? std::nullopt : std::optional(found->second);
            };
        };
        ModDataSource s;
        s.language = "fr";
        s.original = from(game), s.current = from(now), s.encode = game_text_encode;
        s.mod_file = [this](const std::string& path, ModBytes& out, std::string& why) {
            if (!files.count(path)) return why = path + " is not in the mod", false;
            out = files[path];
            return true;
        };
        return s;
    }
    bool apply(const std::string& text, const std::string& name = "mod") {
        Json json;
        if (!json_parse(text, json, error)) return false;
        std::map<std::string, ModBytes> out;
        warnings.clear(), error.clear();
        const ModDataSource s = source();
        const bool ok = mod_data_apply(json, name, s, owners, out, warnings, error);
        expect(ok || out.empty(), "nothing is written when a change is refused: " + text);
        for (auto& [path, content] : out) now[path] = content;
        return ok;
    }
    void refused(const std::string& text, const char* part) {
        const auto before = now;
        expect(!apply(text) && error.find(part) != std::string::npos, "refused (" + std::string(part) + "): " + text + " -> " + error);
        expect(now == before, "unchanged: " + text);
    }
};

struct Entry {
    uint32_t offset = 0, size = 0;
};
std::optional<Entry> entry_of(const ModBytes& index, uint32_t key, size_t from, size_t step) {
    for (size_t p = from; p + step <= index.size(); p += step) {
        if (load32(&index[p]) == key) return Entry{load32(&index[p + 4]), load32(&index[p + 8])};
    }
    return std::nullopt;
}

void tables() {
    World w;
    expect(w.apply(R"({"format": 2, "tables": {"t/@/table.dat": {"size": 4, "rows": {
        "2": {"copy": 0, "set": {"0x01:u8": 9, "2:u16": 258}}, "5": {"set": {"0:hex": "aa bb"}}}}}})"), "a table: " + w.error);
    expect(w.now["t/fr/table.dat"] == ModBytes{1, 1, 1, 1, 2, 2, 2, 2, 1, 9, 2, 1, 4, 4, 4, 4, 0, 0, 0, 0, 0xAA, 0xBB, 0, 0}, "the rows");
    expect(w.warnings.empty(), "no warning for one mod");
    expect(w.apply(R"({"tables": {"t/@/table.dat": {"size": 4, "rows": {"2": {"set": {"0:s8": -1}}}}}})", "second"), "another field of the same row");
    expect(w.warnings.empty(), "another field is no clash");
    expect(w.now["t/fr/table.dat"][8] == 0xFF && w.now["t/fr/table.dat"][9] == 9, "both mods' fields are there");
    expect(w.apply(R"({"tables": {"t/@/table.dat": {"size": 4, "rows": {"2": {"set": {"1": 7}}}}}})", "third") && w.warnings.size() == 1 &&
               w.warnings[0].find("mod") != std::string::npos, "the same field is a clash");
    expect(w.now["t/fr/table.dat"][9] == 7, "the later mod wins");
    // a copy is the cartridge's row, whatever the other mods did to it
    expect(w.apply(R"({"tables": {"t/@/table.dat": {"size": 4, "rows": {"0": {"set": {"0": 77}}, "3": {"copy": 0}}}}})") &&
               w.now["t/fr/table.dat"][12] == 1, "a copy reads the cartridge");
    w.refused(R"({"tables": {"t/@/none.dat": {"size": 4, "rows": {"0": {}}}}})", "not in the game");
    w.refused(R"({"tables": {"t/@/table.dat": {"size": 0, "rows": {"0": {}}}}})", "size");
    w.refused(R"({"tables": {"t/@/table.dat": {"rows": {"0": {}}}}})", "size");
    w.refused(R"({"tables": {"t/@/table.dat": {"size": 4, "rows": {"x": {}}}}})", "number of a row");
    w.refused(R"({"tables": {"t/@/table.dat": {"size": 4, "rows": {"4294967295": {}}}}})", "too far");
    // rows cannot follow each other further and further: the end is the cartridge's
    std::string far = R"({"tables": {"t/@/table.dat": {"size": 4096, "rows": {)";
    for (int i = 1; i <= 8; ++i) far += (i > 1 ? ", \"" : "\"") + std::to_string(i * 4096) + "\": {}";
    w.refused(far + "}}}}", "too far");
    // any case is the same file
    World any;
    expect(any.apply(R"({"tables": {"t/@/table.dat": {"size": 4, "rows": {"0": {"set": {"0": 8}}}},
                                    "T/@/Table.dat": {"size": 4, "rows": {"1": {"set": {"0": 9}}}}}})") &&
               any.now["t/fr/table.dat"][0] == 8 && any.now["t/fr/table.dat"][4] == 9, "both spellings of a path");
    w.refused(R"({"tables": {"t/@/table.dat": {"size": 4, "rows": {"0": {"copy": 4}}}}})", "copy");
    w.refused(R"({"tables": {"t/@/table.dat": {"size": 4, "rows": {"0": {"copy": -1}}}}})", "copy");
    w.refused(R"({"tables": {"t/@/table.dat": {"size": 4, "rows": {"0": {"set": {"3:u16": 1}}}}}})", "past the end");
    w.refused(R"({"tables": {"t/@/table.dat": {"size": 4, "rows": {"0": {"set": {"4294967295:u16": 1}}}}}})", "past the end");
    w.refused(R"({"tables": {"t/@/table.dat": {"size": 4, "rows": {"0": {"set": {"0:u8": 256}}}}}})", "does not fit");
    w.refused(R"({"tables": {"t/@/table.dat": {"size": 4, "rows": {"0": {"set": {"0:u8": 1.5}}}}}})", "does not fit");
    w.refused(R"({"tables": {"t/@/table.dat": {"size": 4, "rows": {"0": {"set": {"0:float": 1}}}}}})", "type");
    w.refused(R"({"tables": {"t/@/table.dat": {"size": 4, "rows": {"0": {"set": {"0:hex": "abc"}}}}}})", "hexadecimal");
    // the good first row is not kept when the second is wrong
    w.refused(R"({"tables": {"t/@/table.dat": {"size": 4, "rows": {"1": {"set": {"0": 50}}, "0": {"copy": 9}}}}})", "copy");
    w.refused("[]", "object");
    w.refused(R"({"tables": {"t/@/table.dat": 3}})", "object");
    expect(w.apply(R"({"colours": {}})") && w.warnings.size() == 1, "an unknown part is told and ignored");
}

void texts() {
    World w;
    const auto line = [&](int n) { return std::string(reinterpret_cast<const char*>(&w.now["t/fr/texts.str"][size_t(n) * 32])); };
    expect(w.apply(R"({"texts": {"t/@/texts.str": {"1": "Short", "3": "new", "6": "After the end"}}})"), "texts: " + w.error);
    expect(line(0) == "One" && line(1) == "Short" && line(3) == "new" && line(4) == "Last" && line(6) == "After the end", "the lines");
    World x;
    expect(x.apply(R"({"texts": {"t/@/texts.str": {"1": "As long as the text that was here before, no more."}}})"), "a text keeps the room it had: " + x.error);
    x.refused(R"({"texts": {"t/@/texts.str": {"3": "This text is too long for the only line that it has."}}})", "in the way");
    x.refused(R"({"texts": {"t/@/texts.str": {"0": "This text is too long for the only line that it has."}}})", "in the way");
    x.refused(R"({"texts": {"t/@/texts.str": {"8": "This text is long and goes over two lines.", "9": "x"}}})", "in the way");
    x.refused(R"({"texts": {"t/@/texts.str": {"8": "漢"}}})", "no letter");
    x.refused(R"({"texts": {"t/@/texts.str": {"8": 3}}})", "quotes");
    x.refused(R"({"texts": {"t/@/texts.str": {"9999999": "x"}}})", "too far");
    x.refused(R"({"texts": {"t/@/texts.str": {"8": ")" + std::string(128, 'x') + R"("}}})", "too long");
#ifdef NTR_CHARSET_HIGH
    const auto e = game_text_encode("é’\nA");
    expect(e && e->size() == 4 && uint8_t((*e)[0]) >= 0xA1 && (*e)[1] == '\'' && (*e)[2] == '\n', "the game's letters");
#endif
    expect(!game_text_encode("\xC3") && !game_text_encode("\xFF"), "bad UTF-8 is refused");
}

void packs() {
    World w;
    expect(w.apply(R"({"packs": {"p/pack": {"20": {"file": "data/new.bin"}, "40": {"copy": 10}, "30": {"file": "data/new.bin"}}}})"), "a pack: " + w.error);
    const ModBytes &index = w.now["p/pack.pkh"], &body = w.now["p/pack.pkb"];
    expect(index.size() == 0x30 + 48 && index[0x10] == index.size() && index[0x16] == 4, "the pack's header");
    std::vector<uint32_t> keys;
    for (size_t p = 0x30; p + 12 <= index.size(); p += 12) keys.push_back(load32(&index[p]));
    expect(keys == std::vector<uint32_t>{10, 20, 30, 40}, "the entries are in order, the game searches them");
    const auto read = [&](uint32_t key) {
        ModBytes out;
        const auto e = entry_of(index, key, 0x30, 12);
        if (e) lz10_decompress(body, e->offset, e->size, out);
        return std::string(out.begin(), out.end());
    };
    expect(read(20) == "a new entry" && read(40) == "the first entry, entry, entry" && read(30) == "a new entry" && read(10) == read(40), "the entries");
    expect(w.apply(R"({"packs": {"p/pack": {"50": {"copy": 30}}}})", "second") && w.warnings.empty(), "two mods add entries");
    expect(entry_of(w.now["p/pack.pkh"], 20, 0x30, 12) && entry_of(w.now["p/pack.pkh"], 50, 0x30, 12), "and both are there");
    expect(w.apply(R"({"packs": {"p/names": {"TWO.pac_": {"copy": "one.pac_"}, "one.pac_": {"file": "data/new.bin"}}}})"), "a hashed pack: " + w.error);
    const ModBytes& names = w.now["p/names.pkh"];
    expect(names.size() == 32 && load32(&names[0]) < load32(&names[16]), "sorted by hash");
    const auto two = entry_of(names, crc32(reinterpret_cast<const uint8_t*>("two.pac_"), 8), 0, 16);
    expect(two && two->size == 16, "a name in lower case");
    w.refused(R"({"packs": {"p/none": {"1": {"copy": 10}}}})", "not in the game");
    w.refused(R"({"packs": {"p/pack": {"1": {"copy": 11}}}})", "to copy");
    w.refused(R"({"packs": {"p/pack": {"1": {}}}})", "either");
    w.refused(R"({"packs": {"p/pack": {"1": {"copy": 10, "file": "data/new.bin"}}}})", "either");
    w.refused(R"({"packs": {"p/pack": {"1": {"file": "../secret"}}}})", "not in the mod");
    w.refused(R"({"packs": {"p/pack": {"1": {"copy": 10, "patch": "data/new.bin"}}}})", "BPS");
    w.refused(R"({"packs": {"p/pack": {"4294967295": {"copy": 10}}}})", "number");
    w.game["p/pack.pkh"][0x34] = 0xFF, w.game["p/pack.pkh"][0x36] = 0xFF;
    w.refused(R"({"packs": {"p/pack": {"1": {"copy": 10}}}})", "not a pack");
}

void compression() {
    std::mt19937 random(7);
    for (int round = 0; round < 200; ++round) {
        ModBytes in(random() % 6000), out;
        const uint32_t letters = 1 + random() % 40;
        for (uint8_t& b : in) b = uint8_t(random() % letters);
        const ModBytes packed = lz10_compress(in);
        expect(lz10_decompress(packed, 0, packed.size(), out) && out == in, "LZ10 there and back");
        for (size_t cut = 0; cut < 3 && !packed.empty(); ++cut) lz10_decompress(packed, 0, random() % packed.size(), out);
    }
}

}  // namespace

int main() {
    tables();
    texts();
    packs();
    compression();
    if (!g_failures) std::puts("ok");
    return g_failures ? 1 : 0;
}
