// The project's own save file (runtime/game/save_file.cpp): a chip image goes in, a readable file
// comes out, and the same image comes back, whatever was in it.
//
//   save_file_test                 the unit suite, on images made here (no game data)
//   save_file_test roundtrip FILE  one real .sav, there and back; prints what is known of it
//   save_file_test encode FILE     the .iesave of a .sav, on standard output
//   save_file_test decode FILE     the .sav of a .iesave, on standard output
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <sstream>
#include <string>

#include <ntr/common.h>
#include <ntr/json.h>

#include "../../../runtime/game/save_file.h"

namespace ntr {
void log_printf(const char*, ...) {}
}  // namespace ntr

using namespace ntr;
using namespace ntr::game;

namespace {

int g_failed = 0;
#define CHECK(x)                                                  \
    do {                                                          \
        if (!(x)) {                                               \
            std::printf("line %d: %s\n", __LINE__, #x);           \
            g_failed++;                                           \
        }                                                         \
    } while (0)

// A save as the game writes it, with made-up content: right header, sizes and checksums.
Image synthetic(const char* code, uint32_t seed, bool dense) {
    const Cartridge* c = find_cartridge(code);
    Image image(kImageSize, 0xFF);
    std::mt19937 random(seed);
    for (uint32_t k = 0; k < c->layout->data_end; k++) image[k] = dense || random() % 6 == 0 ? uint8_t(random()) : 0;
    std::memset(&image[4], 0, 16);
    std::strcpy(reinterpret_cast<char*>(&image[4]), std::strcmp(c->layout->id, "ie1") ? "INAZUMA2_12_EU" : "INAZUMA_11_EU");
    std::memcpy(&image[0x14], code, 4);
    store32(&image[0x18], 0x19150A04);
    store32(&image[0x1C], 0x40);
    image[0x24] = 1;
    store32(&image[0x4C], c->layout->data_end - 0x40);
    store32(&image[0x8C], 0);
    fix_checksums(image, *c->layout);
    return image;
}

bool round_trip(const Image& image) {
    const Decoded d = decode(encode(image, {"2026-12-22T00:00:00Z", "game", "test"}));
    if (d.status != DecodeStatus::Ok) std::printf("  %s\n", d.error.c_str());
    return d.status == DecodeStatus::Ok && d.image == image && d.info.saved_by == "game";
}

void every_image_comes_back() {
    for (const char* code : {"YEEF", "YEEP", "YEEI", "YEES", "BEEF", "BEBF", "BEEP", "BEBP", "BEEI", "BEBI", "BEES", "BEBS"}) {
        for (uint32_t seed = 1; seed <= 4; seed++) {
            const Image image = synthetic(code, seed, seed % 2 == 0);
            CHECK(image_layout(image) == find_cartridge(code)->layout);
            CHECK(image_health(image) == Health::Good);
            CHECK(round_trip(image));
        }
    }
    CHECK(round_trip(Image(kImageSize, 0xFF)));  // a new chip
    CHECK(round_trip(Image(kImageSize, 0)));
    Image noise(kImageSize);  // another game
    std::mt19937 random(5);
    for (uint8_t& b : noise) b = uint8_t(random());
    CHECK(image_layout(noise) == nullptr);
    CHECK(image_health(noise) == Health::Unknown);
    CHECK(round_trip(noise));
}

// The rare shapes of a real save: a wrong checksum, the optional block, a save never made.
void odd_images_come_back() {
    Image image = synthetic("YEEF", 9, false);
    image[0x4D4] ^= 1;  // the data's checksum no longer matches
    CHECK(image_health(image) == Health::Broken);
    CHECK(round_trip(image));
    CHECK(encode(image, {}).find("\"wrong_checksums\"") != std::string::npos);
    image = synthetic("BEEF", 10, false);
    for (uint32_t k = 0; k < 0x53A0; k++) image[0x7F4C + k] = uint8_t(k * 7);
    store32(&image[0x8C], 1);
    fix_checksums(image, *find_cartridge("BEEF")->layout);
    CHECK(image_health(image) == Health::Good);
    CHECK(round_trip(image));
    image[0x9000] ^= 1;
    CHECK(image_health(image) == Health::Broken);
    CHECK(round_trip(image));
    Image blank(kImageSize, 0xFF);  // the header alone, nothing saved
    const Image source = synthetic("YEEF", 1, false);
    std::copy_n(source.begin(), 0x40, blank.begin());
    blank[0x24] = 0;
    store32(&blank[0], crc32_bytes(&blank[4], 0x3C));
    CHECK(image_layout(blank) == nullptr);
    CHECK(image_health(blank) == Health::Good);
    CHECK(round_trip(blank));
}

std::string replaced(std::string text, const std::string& from, const std::string& to) {
    const size_t at = text.find(from);
    CHECK(at != std::string::npos);
    return at == std::string::npos ? text : text.replace(at, from.size(), to);
}

void fields_are_named() {
    Image image = synthetic("YEEF", 3, false);
    std::memset(&image[0x4C0], 0, 20);
    std::memcpy(&image[0x4C0], "Ax\xBAl", 4);  // the game's own letter for é
    store32(&image[0x4D4], 1234);
    std::memset(&image[0xC0], 0, 1024);
    image[0xC0 + 7] = 3;
    store32(&image[0x5688], 4060);
    std::memset(&image[0x124C], 0, 0x2BC0);
    image[0x124C + 0x70 * 2 + 4] = 9;
    image[0x124C + 0x70 * 2 + 0x4A] = 12;
    image[0x124C + 0x70 * 5 + 0x20] = 1;  // a byte no field covers, in an otherwise empty record
    fix_checksums(image, *image_layout(image));
    const std::string text = encode(image, {});
    Json root;
    std::string error;
    CHECK(json_parse(text, root, error));
    const Json& state = root.get("state");
    CHECK(state.get("profile").get("money").as_number() == 1234);
    CHECK(state.get("profile").get("name").as_string() == "Axél");
    CHECK(state.get("items").members().size() == 1 && state.get("items").get("7").as_number() == 3);
    CHECK(state.get("story").get("step").as_number() == 4060);
    CHECK(state.get("variables").get("4").is_null());  // the story step has its own name
    CHECK(state.get("players").items().size() == 1);
    CHECK(state.get("players").items()[0].get("slot").as_number() == 2);
    CHECK(state.get("players").items()[0].get("level").as_number() == 12);
    CHECK(decode(text).image == image);
}

// A file changed by hand is not taken for a good one, and can be made one on purpose.
void changed_files() {
    Image image = synthetic("BEEF", 4, false);
    store32(&image[0x4D4], 500);
    fix_checksums(image, *image_layout(image));
    const std::string text = encode(image, {"", "game", ""});
    const std::string edited = replaced(text, "\"money\": 500,", "\"money\": 900,");
    Decoded d = decode(edited);
    CHECK(d.status == DecodeStatus::Damaged && !d.checksum_ok);
    CHECK(d.image.size() == kImageSize && load32(&d.image[0x4D4]) == 900);
    std::string error;
    const std::string sealed = seal(edited, error);
    d = decode(sealed);
    CHECK(d.status == DecodeStatus::Ok && load32(&d.image[0x4D4]) == 900);
    CHECK(image_health(d.image) == Health::Good);

    for (const char* wrong : {"70000000000", "-1", "1.5", "\"900\"", "null", "[1]"}) {
        d = decode(replaced(text, "\"money\": 500,", std::string("\"money\": ") + wrong + ","));
        CHECK(d.status == DecodeStatus::Damaged && d.image.empty());
    }
    CHECK(decode(replaced(text, "\"friendship\"", "\"freindship\"")).status == DecodeStatus::Damaged);
    CHECK(decode(replaced(text, "\"version\": 1", "\"version\": 2")).status == DecodeStatus::Newer);
    CHECK(decode(replaced(text, "\"version\": 1", "\"version\": 0")).status == DecodeStatus::Damaged);
    CHECK(decode(replaced(text, "ie-recomp-save", "something-else")).status == DecodeStatus::Damaged);
    CHECK(seal(text.substr(0, 500), error).empty() && !error.empty());
    // Cut anywhere, or one byte changed anywhere: never taken for a good file with other content.
    for (size_t n = 0; n < text.size(); n += 1 + text.size() / 199) CHECK(decode(text.substr(0, n)).status != DecodeStatus::Ok);
    std::mt19937 random(1);
    for (int k = 0; k < 400; k++) {
        std::string hit = text;
        hit[random() % hit.size()] ^= char(1 << random() % 7);
        const Decoded after = decode(hit);
        CHECK(after.status != DecodeStatus::Ok || after.image == image);
    }
}

// A field named later: the files written before still hold those bytes under "unread".
void older_layout_still_reads() {
    const Image image = synthetic("YEEF", 6, false);
    Json root;
    std::string error;
    CHECK(json_parse(encode(image, {}), root, error));
    Json state = root.get("state"), unread = root.get("unread");
    Json options = Json::object();  // as if nobody had known the b_button byte
    options.set("sound", state.get("options").get("sound"));
    state.set("options", options);
    char byte[3];
    std::snprintf(byte, sizeof byte, "%02x", image[0x9CB]);
    Json run = Json::object();
    run.set("at", "0x09CB");
    run.set("bytes", byte);
    unread.push(run);
    root.set("state", state);
    root.set("unread", unread);
    const Decoded d = decode(json_write(root));
    CHECK(d.status == DecodeStatus::Ok && d.image == image);
}

void addresses_are_checked() {
    const Cartridge& c = *find_cartridge("YEEF");
    CHECK(c[Symbol::save_data] == 0x020CAC40);
    CHECK(memory_address(c, 0x4D4) == 0x020CAC40 + 0x4C0);  // money
    CHECK(memory_address(c, 0x4F24) == 0x020D46E8);         // the place's label
    CHECK(memory_address(c, 0x124C) == 0);                  // the players are gathered
    const auto right = [&](uint32_t at) {
        for (const Address& a : c.address) {
            if (a.witness[0] == at || a.witness[1] == at) return a.at;
        }
        return 0u;
    };
    CHECK(c.check(right) == Symbol::none);
    CHECK(c.check([&](uint32_t at) { return at == c.address[2].witness[1] ? 0u : right(at); }) == Symbol::field_place);
    CHECK(find_cartridge("YEEJ") == nullptr);
}

Image read_image(const char* path) {
    std::ifstream in(path, std::ios::binary);
    Image image((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    image.resize(kImageSize, 0xFF);
    return image;
}

int real_file(const std::string& command, const char* path) {
    if (command == "decode") {
        std::ifstream in(path, std::ios::binary);
        std::stringstream text;
        text << in.rdbuf();
        const Decoded d = decode(text.str());
        if (d.status != DecodeStatus::Ok) {
            std::fprintf(stderr, "%s\n", d.error.c_str());
            return 1;
        }
        std::cout.write(reinterpret_cast<const char*>(d.image.data()), std::streamsize(d.image.size()));
        return 0;
    }
    const Image image = read_image(path);
    const std::string text = encode(image, {});
    if (command == "encode") {
        std::cout << text;
        return 0;
    }
    const SaveLayout* layout = image_layout(image);
    size_t unread = 0, used = 0;
    if (layout) {
        Json root;
        std::string error;
        json_parse(text, root, error);
        for (const Json& e : root.get("unread").items()) {
            const size_t at = std::strtoul(e.get("at").as_string().c_str(), nullptr, 16);
            const std::string& bytes = e.get("bytes").as_string();
            for (size_t k = 0; k + 1 < bytes.size(); k += 2) unread += at < layout->data_end && bytes.compare(k, 2, "00") != 0;
            if (e.get("fill").type() == Json::Type::Number && at < layout->data_end) unread += size_t(e.get("count").as_number());
        }
        for (size_t k = 0; k < layout->data_end; k++) used += image[k] != 0;
    }
    std::printf("%s %s %zu %zu %zu\n", decode(text).image == image ? "same" : "DIFFERENT", layout ? layout->id : "none",
                used, unread, text.size());
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 3) return real_file(argv[1], argv[2]);
    every_image_comes_back();
    odd_images_come_back();
    fields_are_named();
    changed_files();
    older_layout_still_reads();
    addresses_are_checked();
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
