// Security and runtime core unit tests: compiled and run by tools/tests/test_cpp_units.py.
// Exercises the real runtime sources (io.cpp, nitro.cpp, package.cpp, json.cpp, hash.cpp,
// files.cpp, lang.cpp, discord.cpp, rom.cpp) with minimal host stubs.
// Prints one line per failed check and exits with 1 if any failed.
#include <clocale>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <ntr/common.h>
#include <ntr/json.h>
#include <ntr/nitro.h>
#include <ntr/package.h>

#include "pxi.h"
#include "runtime.h"

namespace ntr {

// Forward declaration of the testable UTF-8 clipper defined in discord.cpp.
std::string discord_clip_utf8(std::string text, size_t max_bytes);

// Minimal runtime stubs needed by io.cpp, files.cpp, discord.cpp, and rom.cpp.
uint8_t* g_read_pages[1u << 20];
uint8_t* g_write_pages[1u << 20];
uint32_t slow_read32(uint32_t) { return 0; }
uint16_t slow_read16(uint32_t) { return 0; }
uint8_t slow_read8(uint32_t) { return 0; }
void slow_write32(uint32_t, uint32_t) {}
void slow_write16(uint32_t, uint16_t) {}
void slow_write8(uint32_t, uint8_t) {}

void log_printf(const char*, ...) {}

Memory& memory() {
    static Memory m;
    return m;
}

uint32_t gpu3d_read(uint32_t, uint32_t stored) { return stored; }
void gpu3d_write(uint32_t, uint32_t) {}
void gpu3d_write_gxstat(uint32_t) {}
void gpu_io_written(uint32_t) {}
void vram_remap() {}
uint16_t timer_read_counter(int) { return 0; }
void timer_write(int, uint16_t, uint16_t) {}
void advance_time(uint64_t) {}
uint32_t current_vcount() { return 0; }
bool in_hblank() { return false; }
void raise_irq(uint32_t) {}
uint16_t host_keyinput() { return 0x3FF; }
uint32_t pxi_recv_word() { return 0; }
void pxi_send_word(uint32_t) {}
uint32_t pxi_sync_from_arm7() { return 0; }
void pxi_sync_from_arm9(uint32_t, bool) {}
uint32_t pxi_fifo_status() { return 0; }
void pxi_clear_send_fifo() {}
void text_tags_copy(uint32_t, uint32_t, uint32_t) {}
void text_tags_clear(uint32_t, uint32_t) {}
int overlay_at(uint32_t) { return -1; }
void achievements_presence(const std::string&) {}

static const GameVersion kStubVersion{"TEST", "test", "Test", "Test", "", "", "en"};
const GameVersion& game_version() { return kStubVersion; }
bool select_game_version(const std::string& code) { return code == "TEST"; }
const GameVersion* game_versions(size_t& count) {
    count = 1;
    return &kStubVersion;
}

}  // namespace ntr

namespace {

using namespace ntr;
namespace fs = std::filesystem;

int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_failures++;
    }
}

void write_bytes(const fs::path& path, const std::vector<uint8_t>& bytes) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
}

void put16(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(uint8_t(v));
    buf.push_back(uint8_t(v >> 8));
}

void put32(std::vector<uint8_t>& buf, uint32_t v) {
    for (int i = 0; i < 4; i++) buf.push_back(uint8_t(v >> (8 * i)));
}

void put64(std::vector<uint8_t>& buf, uint64_t v) {
    for (int i = 0; i < 8; i++) buf.push_back(uint8_t(v >> (8 * i)));
}

// --- DS-C06: REG_SQRT 64-bit corner cases ---------------------------------------------------

uint32_t run_sqrt64(uint64_t x) {
    constexpr uint32_t REG_SQRTCNT = 0x040002B0;
    constexpr uint32_t REG_SQRT_RESULT = 0x040002B4;
    constexpr uint32_t REG_SQRT_PARAM = 0x040002B8;
    io_write32(REG_SQRTCNT, 1, 0xFFFF);  // 64-bit mode
    io_write32(REG_SQRT_PARAM, uint32_t(x), 0xFFFFFFFF);
    io_write32(REG_SQRT_PARAM + 4, uint32_t(x >> 32), 0xFFFFFFFF);
    return io_read32(REG_SQRT_RESULT);
}

void test_io_sqrt() {
    constexpr uint32_t REG_SQRTCNT = 0x040002B0;
    constexpr uint32_t REG_SQRT_RESULT = 0x040002B4;
    constexpr uint32_t REG_SQRT_PARAM = 0x040002B8;

    // 32-bit mode
    io_write32(REG_SQRTCNT, 0, 0xFFFF);
    io_write32(REG_SQRT_PARAM, 100, 0xFFFFFFFF);
    expect(io_read32(REG_SQRT_RESULT) == 10, "io sqrt32(100) == 10");

    // 64-bit mode: previously hung for ~2^31 iterations on x >= UINT32_MAX^2.
    expect(run_sqrt64(0) == 0, "io sqrt64(0) == 0");
    expect(run_sqrt64(1ULL << 62) == (1u << 31), "io sqrt64(2^62) == 2^31");
    expect(run_sqrt64(0xFFFFFFFFFFFFFFFFULL) == 0xFFFFFFFFu, "io sqrt64(UINT64_MAX) == UINT32_MAX");
    expect(run_sqrt64(0xFFFFFFFE00000001ULL) == 0xFFFFFFFFu, "io sqrt64(UINT32_MAX^2) == UINT32_MAX");
    expect(run_sqrt64(0xFFFFFFFE00000000ULL) == 0xFFFFFFFEu, "io sqrt64(UINT32_MAX^2 - 1) == UINT32_MAX - 1");
}

// --- DS-C04 / DS-C07 / DS-I07: nitro.cpp .pak overflows, overlap, BLZ growth ----------------

struct PakRange {
    uint64_t rom_offset, size, file_offset;
};

std::vector<uint8_t> make_pak(uint64_t rom_size, const std::vector<PakRange>& ranges,
                              const std::vector<uint8_t>& body) {
    std::vector<uint8_t> buf;
    const char magic[8] = {'N', 'T', 'R', 'P', 'A', 'K', '\0', '\0'};
    buf.insert(buf.end(), magic, magic + 8);
    put32(buf, 1);  // version (0x08)
    put32(buf, 0);  // reserved / game code (0x0C)
    buf.insert(buf.end(), 20, 0);  // sha1 (0x10..0x23)
    put32(buf, 0);  // pad to 0x28
    put64(buf, rom_size);  // 0x28
    put32(buf, uint32_t(ranges.size()));  // 0x30
    put32(buf, 0);  // pad to 0x38
    for (const PakRange& r : ranges) {
        put64(buf, r.rom_offset);
        put64(buf, r.size);
        put64(buf, r.file_offset);
    }
    buf.insert(buf.end(), body.begin(), body.end());
    return buf;
}

void test_nitro_pak_and_blz(const fs::path& tmp) {
    // 1. file_offset + size wraps around 64-bit UINT64_MAX.
    {
        const fs::path p = tmp / "wrap_file.pak";
        write_bytes(p, make_pak(0x1000, {{0, 0x20, 0xFFFFFFFFFFFFFFF0ULL}}, std::vector<uint8_t>(0x40, 0xAA)));
        RomImage rom;
        expect(!rom.open(p.string()), "nitro: .pak with file_offset + size overflow rejected");
    }
    // 2. rom_offset + size wraps around 64-bit UINT64_MAX.
    {
        const fs::path p = tmp / "wrap_rom.pak";
        write_bytes(p, make_pak(0x1000, {{0xFFFFFFFFFFFFFFF0ULL, 0x20, 0x38 + 24}}, std::vector<uint8_t>(0x40, 0xAA)));
        RomImage rom;
        expect(!rom.open(p.string()), "nitro: .pak with rom_offset + size overflow rejected");
    }
    // 3. Overlapping ROM ranges rejected.
    {
        const fs::path p = tmp / "overlap.pak";
        const uint64_t data_off = 0x38 + 2 * 24;
        write_bytes(p, make_pak(0x1000, {{0x100, 0x20, data_off}, {0x110, 0x20, data_off}},
                                std::vector<uint8_t>(0x40, 0x55)));
        RomImage rom;
        expect(!rom.open(p.string()), "nitro: .pak with overlapping ranges rejected");
    }
    // 4. Valid disjoint ranges succeed and preserve 0xFF gap.
    {
        const fs::path p = tmp / "valid.pak";
        const uint64_t data_off = 0x38 + 2 * 24;
        std::vector<uint8_t> body(0x20);
        for (size_t i = 0; i < 0x10; i++) body[i] = uint8_t(0x10 + i);
        for (size_t i = 0; i < 0x10; i++) body[0x10 + i] = uint8_t(0x40 + i);
        write_bytes(p, make_pak(0x100, {{0x20, 0x10, data_off + 0x10}, {0x00, 0x10, data_off}}, body));
        RomImage rom;
        expect(rom.open(p.string()), "nitro: valid disjoint .pak opens");
        const std::vector<uint8_t> got = rom.bytes(0, 0x30);
        expect(got[0] == 0x10 && got[0x10] == 0xFF && got[0x20] == 0x40, "nitro: disjoint .pak reads exact data + 0xFF gap");
        // Empty reads (including nullptr dst) must return early without passing nullptr to memset/memcpy (UBSan nonnull-attribute).
        rom.read(0, nullptr, 0);
        rom.read(0x20, nullptr, 0);
        expect(rom.bytes(0, 0).empty(), "nitro: RomImage::bytes(0, 0) returns empty safely");
    }
    // 5. BLZ growth > 16 MiB rejected without allocating.
    {
        std::vector<uint8_t> blz(16, 0);
        // span_len = 8, footer_len = 8 -> valid header, absurd growth = 0x40000000 (1 GiB).
        store32(blz.data() + 8, (8u << 24) | 8u);
        store32(blz.data() + 12, 0x40000000u);
        expect(!blz_decompress(blz), "nitro: BLZ with absurd growth rejected");
    }
}

// --- DS-C03 / DS-C07 / DS-M03: package.cpp ZIP & DEFLATE ------------------------------------

std::vector<uint8_t> make_single_zip(const std::string& name, const std::vector<uint8_t>& payload, uint16_t method,
                                     uint32_t declared_packed, uint32_t declared_size,
                                     const std::vector<uint8_t>& comment = {}) {
    std::vector<uint8_t> z;
    const uint32_t crc = crc32(payload.data(), payload.size());
    // Local file header
    put32(z, 0x04034B50);
    put16(z, 20);
    put16(z, 0);
    put16(z, method);
    put16(z, 0);
    put16(z, 0);
    put32(z, crc);
    put32(z, declared_packed);
    put32(z, declared_size);
    put16(z, uint16_t(name.size()));
    put16(z, 0);
    z.insert(z.end(), name.begin(), name.end());
    z.insert(z.end(), payload.begin(), payload.end());
    const uint32_t cd_off = uint32_t(z.size());
    // Central directory header
    put32(z, 0x02014B50);
    put16(z, 20);
    put16(z, 20);
    put16(z, 0);
    put16(z, method);
    put16(z, 0);
    put16(z, 0);
    put32(z, crc);
    put32(z, declared_packed);
    put32(z, declared_size);
    put16(z, uint16_t(name.size()));
    put16(z, 0);
    put16(z, 0);
    put16(z, 0);
    put16(z, 0);
    put32(z, 0);
    put32(z, 0);  // local header offset
    z.insert(z.end(), name.begin(), name.end());
    const uint32_t cd_size = uint32_t(z.size()) - cd_off;
    // EOCD
    put32(z, 0x06054B50);
    put16(z, 0);
    put16(z, 0);
    put16(z, 1);
    put16(z, 1);
    put32(z, cd_size);
    put32(z, cd_off);
    put16(z, uint16_t(comment.size()));
    z.insert(z.end(), comment.begin(), comment.end());
    return z;
}

void test_package_zip_and_inflate(const fs::path& tmp) {
    // 1. method == 0 with packed != size rejected in open_zip().
    {
        const fs::path p = tmp / "bad_stored.zip";
        const std::vector<uint8_t> data = {'h', 'e', 'l', 'l', 'o'};
        write_bytes(p, make_single_zip("mod.ini", data, 0, 5, 9999));
        ModPackage pkg;
        std::string err;
        expect(!pkg.open(p.string(), err), "package: ZIP method=0 with packed != size rejected");
    }
    // 2. Valid stored ZIP with fake EOCD signature inside its comment opens cleanly, and direct()
    // rejects a forged Entry whose packed != size or offset is out of bounds.
    {
        const fs::path p = tmp / "comment_eocd.zip";
        const std::vector<uint8_t> data = {'[', 'm', 'o', 'd', ']', '\n'};
        std::vector<uint8_t> comment(32, 'x');
        // Embed a bogus EOCD signature (0x06054B50) with wrong comment length in the comment.
        store32(comment.data() + 4, 0x06054B50u);
        comment[24] = 0xFF;
        comment[25] = 0x00;
        write_bytes(p, make_single_zip("mod.ini", data, 0, uint32_t(data.size()), uint32_t(data.size()), comment));
        ModPackage pkg;
        std::string err;
        expect(pkg.open(p.string(), err), "package: ZIP with fake EOCD in comment opens via real EOCD");
        const ModPackage::Entry* e = pkg.find("mod.ini");
        expect(e != nullptr && pkg.direct(*e) != nullptr, "package: valid stored entry accessible via direct()");
        if (e) {
            ModPackage::Entry forged = *e;
            forged.size = forged.packed + 100;
            expect(pkg.direct(forged) == nullptr, "package: direct() rejects mismatched packed != size");
            ModPackage::Entry oob = *e;
            oob.offset = 0xFFFFFFFFFFFFFFFFULL;
            expect(pkg.direct(oob) == nullptr, "package: direct() rejects overflow offset");
        }
    }
    // 2b. A bomb: a small file that says it holds 3 GB once unpacked is refused before anything is
    // unpacked; the same file with an honest size opens.
    {
        const fs::path p = tmp / "bomb.zip";
        const std::vector<uint8_t> data = {0x03, 0x00};
        write_bytes(p, make_single_zip("mod.ini", data, 8, uint32_t(data.size()), 3u << 30));
        ModPackage pkg;
        std::string err;
        expect(!pkg.open(p.string(), err) && err.find("2 GB") != std::string::npos, "package: ZIP bomb refused");
        // Another file: Windows does not let anyone write over the one that is still open.
        const fs::path small = tmp / "small.zip";
        write_bytes(small, make_single_zip("mod.ini", data, 8, uint32_t(data.size()), 0));
        ModPackage honest;
        expect(honest.open(small.string(), err), "package: small ZIP still opens");
    }
    // 3. inflate() enforces max_size cap and start_size back-reference boundary.
    {
        // Stored DEFLATE block of 10 'A' bytes: final=1 type=00 (0x01), len=10, ~len=0xFFF5, 10*'A'.
        std::vector<uint8_t> stored = {0x01, 10, 0, 0xF5, 0xFF};
        stored.insert(stored.end(), 10, 'A');
        std::vector<uint8_t> out;
        expect(!inflate(stored.data(), stored.size(), out, 5), "inflate: stored block exceeding max_size rejected");
        out.clear();
        expect(inflate(stored.data(), stored.size(), out, 10) && out.size() == 10,
               "inflate: stored block within max_size succeeds");
    }
    {
        // Fixed-Huffman block: final=1, type=01 (bits: 1, 1, 0 = 0b011)
        // Symbol 257 (length 3): 7-bit code 0000001 (MSB first -> bits 0,0,0,0,0,0,1)
        // Distance 0 (dist 1): 5-bit code 00000
        // Symbol 256 (EOB): 7-bit code 0000000
        // Total 22 bits: LSB-first bit packing:
        // bits 0..2:   1, 1, 0
        // bits 3..9:   0, 0, 0, 0, 0, 0, 1  (sym 257 = len 3)
        // bits 10..14: 0, 0, 0, 0, 0        (dist 1)
        // bits 15..21: 0, 0, 0, 0, 0, 0, 0  (EOB)
        // byte0 = 0b00000011 = 0x03, byte1 = 0b00000010 = 0x02, byte2 = 0x00.
        const uint8_t backref_from_empty[] = {0x03, 0x02, 0x00};
        std::vector<uint8_t> out = {'X', 'Y', 'Z'};  // pre-existing bytes before start_size
        expect(!inflate(backref_from_empty, sizeof backref_from_empty, out, 64),
               "inflate: back-reference before start_size rejected");
    }
}

// --- DS-I10: json.cpp UTF-16 surrogates & locale-independent floats -------------------------

void test_json_surrogates_and_floats() {
    Json val;
    std::string err;
    expect(json_parse("\"\\uD83D\\uDE00\"", val, err) && val.as_string() == "\xF0\x9F\x98\x80",
           "json: valid UTF-16 surrogate pair decodes to U+1F600");
    expect(!json_parse("\"\\uD800\\u0041\"", val, err), "json: high surrogate + non-low surrogate rejected");
    expect(!json_parse("\"\\uD800\"", val, err), "json: unpaired high surrogate rejected");
    expect(!json_parse("\"\\uDC00\"", val, err), "json: unpaired low surrogate rejected");

    // Float parsing/formatting must use '.' regardless of LC_NUMERIC.
    const char* prev = std::setlocale(LC_NUMERIC, nullptr);
    const std::string saved_locale = prev ? prev : "C";
    for (const char* loc : {"C", "fr_FR.UTF-8", "de_DE.UTF-8"}) {
        if (!std::setlocale(LC_NUMERIC, loc)) continue;
        Json parsed;
        expect(json_parse("{\"a\": 3.25, \"b\": -0.5, \"c\": 42}", parsed, err),
               "json: parses decimal numbers under active locale");
        expect(std::fabs(parsed.get("a").as_number() - 3.25) < 1e-12 &&
                   std::fabs(parsed.get("b").as_number() + 0.5) < 1e-12 && parsed.get("c").as_number() == 42.0,
               "json: parsed float values exact");
        const std::string written = json_write(parsed);
        expect(written.find("3.25") != std::string::npos && written.find("-0.5") != std::string::npos &&
                   written.find("3,25") == std::string::npos,
               "json: emits '.' decimal point regardless of locale");
    }
    std::setlocale(LC_NUMERIC, saved_locale.c_str());
}

// --- DS-I17: hash.cpp empty file & zero-length update ---------------------------------------

void test_hash_empty_and_zero(const fs::path& tmp) {
    constexpr const char* kEmptySha256 = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
    constexpr const char* kEmptySha1 = "da39a3ee5e6b4b0d3255bfef95601890afd80709";
    constexpr const char* kAbcSha256 = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";

    Sha256 s256;
    s256.update(nullptr, 0);
    expect(s256.hex() == kEmptySha256, "hash: Sha256::update(nullptr, 0) gives empty digest");

    Sha1 s1;
    s1.update(nullptr, 0);
    expect(s1.hex() == kEmptySha1, "hash: Sha1::update(nullptr, 0) gives empty digest");

    const fs::path empty_file = tmp / "empty.bin";
    write_bytes(empty_file, {});
    expect(sha256_file(empty_file.string()) == kEmptySha256, "hash: sha256_file on 0-byte file gives empty digest");

    const fs::path abc_file = tmp / "abc.bin";
    write_bytes(abc_file, {'a', 'b', 'c'});
    expect(sha256_file(abc_file.string()) == kAbcSha256, "hash: sha256_file on non-empty file matches");

    expect(sha256_file((tmp / "does_not_exist.bin").string()).empty(), "hash: sha256_file on missing file is empty");
}

// --- DS-I15: discord.cpp UTF-8 clipping -----------------------------------------------------

void test_discord_utf8_clip() {
    expect(discord_clip_utf8("abcdef", 4) == "abcd", "discord: ASCII clip");
    expect(discord_clip_utf8("abc", 10) == "abc", "discord: short string unchanged");
    // 2-byte UTF-8: "é" = C3 A9
    expect(discord_clip_utf8("\xC3\xA9\xC3\xA9\xC3\xA9", 5) == "\xC3\xA9\xC3\xA9",
           "discord: 2-byte UTF-8 clipped on codepoint boundary");
    // 3-byte UTF-8: "日" = E6 97 A5
    expect(discord_clip_utf8("\xE6\x97\xA5\xE6\x97\xA5\xE6\x97\xA5", 7) == "\xE6\x97\xA5\xE6\x97\xA5",
           "discord: 3-byte UTF-8 clipped on codepoint boundary");
    // 4-byte UTF-8: U+1F600 = F0 9F 98 80
    expect(discord_clip_utf8("\xF0\x9F\x98\x80\xF0\x9F\x98\x80", 6) == "\xF0\x9F\x98\x80",
           "discord: 4-byte UTF-8 clipped on codepoint boundary");
    expect(discord_clip_utf8("\xF0\x9F\x98\x80", 3).empty(), "discord: 4-byte char clipped to 3 bytes becomes empty");
}

// --- DS-I07: rom.cpp null lazy patch guard --------------------------------------------------

void test_rom_null_lazy_patch() {
    rom_override_lazy(0x100, 16, []() -> const uint8_t* { return nullptr; });
    uint8_t buf[16] = {};
    rom_read(0x100, buf, sizeof buf);
    bool all_ff = true;
    for (uint8_t b : buf) all_ff &= (b == 0xFF);
    expect(all_ff, "rom: lazy patch returning nullptr falls back safely without crash");
}

}  // namespace

int main(int argc, char** argv) {
    const fs::path tmp = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path();
    test_io_sqrt();
    test_nitro_pak_and_blz(tmp);
    test_package_zip_and_inflate(tmp);
    test_json_surrogates_and_floats();
    test_hash_empty_and_zero(tmp);
    test_discord_utf8_clip();
    test_rom_null_lazy_patch();
    if (g_failures == 0) std::printf("ok\n");
    return g_failures == 0 ? 0 : 1;
}
