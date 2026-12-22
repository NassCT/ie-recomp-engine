// arm9.bin.bps (mod_program.h) and the main program it patches (nitro_main_program): compiled and
// run by tools/tests/test_mod_program.py, with a synthetic cartridge and hostile patches.
// Prints one line per failed check and exits with 1 if any failed.
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include <ntr/common.h>
#include <ntr/nitro.h>
#include <ntr/package.h>

#include "mod_program.h"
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
using Bytes = std::vector<uint8_t>;

int g_failures = 0;

void expect(bool ok, const char* what) {
    if (ok) return;
    std::printf("FAIL: %s\n", what);
    g_failures++;
}

void expect_error(const std::string& error, const char* part, const char* what) {
    if (error.find(part) != std::string::npos) return;
    std::printf("FAIL: %s: \"%s\"\n", what, error.c_str());
    g_failures++;
}

void number(Bytes& out, uint64_t n) {
    while (n > 0x7F) {
        out.push_back(uint8_t(n & 0x7F));
        n = (n >> 7) - 1;
    }
    out.push_back(uint8_t(0x80 | n));
}

void put32(Bytes& out, uint32_t v) {
    for (int k = 0; k < 4; k++) out.push_back(uint8_t(v >> (8 * k)));
}

// A patch with these sizes and actions, and right checksums unless told otherwise.
Bytes patch_of(uint64_t source_size, uint64_t target_size, const Bytes& actions, uint32_t source_crc, uint32_t target_crc) {
    Bytes p = {'B', 'P', 'S', '1'};
    number(p, source_size);
    number(p, target_size);
    number(p, 0);
    p.insert(p.end(), actions.begin(), actions.end());
    put32(p, source_crc);
    put32(p, target_crc);
    put32(p, crc32(p.data(), p.size()));
    return p;
}

// The target spelled out byte for byte.
Bytes patch_to(const Bytes& source, const Bytes& target) {
    Bytes actions;
    number(actions, uint64_t(target.size() - 1) << 2 | 1);
    actions.insert(actions.end(), target.begin(), target.end());
    return patch_of(source.size(), target.size(), actions, crc32(source.data(), source.size()),
                    crc32(target.data(), target.size()));
}

constexpr uint32_t kRam = 0x02000000, kSize = 0x3000, kDataEnd = 0x2C00, kParams = 0xB88;
constexpr uint32_t kFunction = kRam + 0x1100, kItcm = 0x01FF8000;

void nothing(Cpu&) {}
const FuncEntry kMainFuncs[] = {{kFunction, 0, nothing}, {kFunction + 0x40, 1, nothing}};
const uint32_t kMainCode[] = {kRam + 0x1100, kRam + 0x1200, kRam + 0x1300, kRam + 0x1310};
const FuncEntry kItcmFuncs[] = {{kItcm, 0, nothing}};
const uint32_t kItcmCode[] = {kItcm, kItcm + 0x100};
const FuncEntry kOverlayFuncs[] = {{0x02110000, 0, nothing}};
const ModuleEntry kModules[] = {{"itcm", kItcm, 0x100, kItcmFuncs, 1, kItcmCode, 1},
                                {"main", kRam, kDataEnd, kMainFuncs, 2, kMainCode, 2},
                                {"ov004", 0x02110000, 0x100, kOverlayFuncs, 1, nullptr, 0}};

// The main program: parameters, code, texts, a table of functions, then the ITCM's block and the
// autoload list.
Bytes program() {
    Bytes image(kSize);
    for (uint32_t i = 0; i < kSize; i++) image[i] = uint8_t(i * 7 + i / 256);
    const uint32_t params[7] = {kRam + kSize - 24, kRam + kSize, kRam + kDataEnd, kRam + kDataEnd, kRam + kSize, 0, 0x05057534};
    for (int k = 0; k < 7; k++) store32(&image[kParams + 4 * k], params[k]);
    const uint8_t marker[8] = {0x21, 0x06, 0xC0, 0xDE, 0xDE, 0xC0, 0x06, 0x21};
    std::memcpy(&image[kParams + 28], marker, 8);
    std::memcpy(&image[0x2000], "Items\0\0\0", 8);
    store32(&image[0x2100], kFunction);
    store32(&image[0x2104], (kFunction + 0x40) | 1);
    store32(&image[0x2108], 0x02110000);
    return image;
}

Bytes cartridge(const Bytes& arm9) {
    Bytes rom(0x4000);
    store32(&rom[0x20], 0x4000);
    store32(&rom[0x28], kRam);
    store32(&rom[0x2C], uint32_t(arm9.size()));
    rom.insert(rom.end(), arm9.begin(), arm9.end());
    return rom;
}

bool read_program(const std::filesystem::path& folder, const Bytes& arm9, NitroProgram& out) {
    const std::filesystem::path path = folder / "cartridge.nds";
    const Bytes rom = cartridge(arm9);
    {
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(rom.data()), std::streamsize(rom.size()));
    }
    bool ok = false;
    {
        RomImage image;
        ok = image.open(path.string()) && nitro_main_program(image, out);
    }
    std::filesystem::remove(path);
    return ok;
}

// The part after `cut` packed as BLZ with literals only, with what follows the compressed part.
Bytes compressed(const Bytes& image, uint32_t cut) {
    Bytes packed(image.begin(), image.begin() + cut);
    // Read back to front: a control byte (0: eight literals), then its literals.
    Bytes back;
    for (size_t at = image.size(); at > cut;) {
        back.push_back(0);
        for (int k = 0; k < 8 && at > cut; k++) back.push_back(image[--at]);
    }
    packed.insert(packed.end(), back.rbegin(), back.rend());
    const uint32_t stream = uint32_t(back.size());
    // Literals take more room than what they give: only the footer's sum can be negative, so the
    // program is made longer by zeros the caller expects.
    put32(packed, (stream + 8) | 8u << 24);
    put32(packed, 0);
    return packed;
}

void test_main_program(const std::filesystem::path& tmp) {
    const Bytes image = program();
    NitroProgram p;
    expect(read_program(tmp, image, p), "a program that is not compressed is read");
    expect(p.image == image && p.ram_address == kRam && p.packed_end_at == kParams + 20 && p.data_end == kDataEnd,
           "its image and its places");

    // Compressed: the stream is decoded over itself, then the bytes behind it are put back.
    Bytes packed = compressed(image, 0x2800);
    const uint32_t packed_end = uint32_t(packed.size());
    store32(&packed[kParams + 20], kRam + packed_end);
    packed.insert(packed.end(), {1, 2, 3, 4});
    expect(read_program(tmp, packed, p), "a compressed program is read");
    expect(p.image.size() == packed.size() && p.image[packed_end] == 1 && p.image[0x2000] == 'I', "with what follows it");

    Bytes bad = image;
    bad[kParams + 28] ^= 1;
    expect(!read_program(tmp, bad, p) && p.image.empty(), "no module parameters");
    bad = image;
    store32(&bad[kParams + 20], kRam + kSize + 4);
    expect(!read_program(tmp, bad, p), "a compressed part past the end");
    bad = image;
    store32(&bad[kParams + 20], 0x100);
    expect(!read_program(tmp, bad, p), "a compressed part before the program");
    bad = image;
    store32(&bad[kParams + 8], kRam + kSize + 1);
    expect(!read_program(tmp, bad, p), "autoload blocks past the end");
    expect(!read_program(tmp, Bytes(16), p), "a tiny program");
}

struct Result {
    bool ok;
    Bytes image;
    std::string error;
};

NitroProgram original() {
    NitroProgram p;
    p.image = program();
    p.ram_address = kRam;
    p.packed_end_at = kParams + 20;
    p.data_end = kDataEnd;
    return p;
}

Result patched(const NitroProgram& p, const Bytes& patch) {
    Result r;
    r.image = {1};
    r.ok = mod_program_patch(p, patch, kModules, 3, r.image, r.error);
    return r;
}

Result change(const NitroProgram& p, uint32_t at, uint8_t flip = 0xFF) {
    Bytes target = p.image;
    target[at] ^= flip;
    return patched(p, patch_to(p.image, target));
}

void test_data_only() {
    NitroProgram p = original();
    store32(&p.image[kParams + 20], 0x02001234);
    Bytes target = p.image;
    std::memcpy(&target[0x2000], "Itens!!", 8);
    Result r = patched(p, patch_to(p.image, target));
    store32(&target[kParams + 20], 0);
    expect(r.ok && r.error.empty(), "a text can change");
    expect(r.image == target, "only the text changed, and the start code has nothing to decompress");
    expect(change(p, 0x1200).ok, "the byte behind a function is data");
    expect(change(p, kDataEnd - 1).ok, "the last byte of the program");

    const auto refused = [&](uint32_t at, const char* what) {
        const Result bad = change(p, at);
        expect(!bad.ok && bad.image.empty(), what);
        char address[16];
        std::snprintf(address, sizeof address, "0x%08X", unsigned(kRam + at));
        expect_error(bad.error, address, what);
    };
    refused(0, "the secure area");
    refused(0xFFF, "the end of the start area");
    refused(kParams, "the module parameters");
    refused(kParams + 20, "the end of the compressed part");
    refused(0x1100, "a function");
    refused(0x11FF, "the last byte of a function");
    refused(0x1300, "the second range of code");
    refused(kDataEnd, "the ITCM's code behind the program");
    refused(kSize - 24, "the autoload list");
    refused(kSize - 1, "the last byte");
    refused(0x2100, "a pointer to a function");
    refused(0x2104, "a pointer to a Thumb function");
    refused(0x2108, "a pointer to an overlay's function");

    // The first of several changes is the one named.
    target = p.image;
    target[0x1301] ^= 1;
    target[0x1150] ^= 1;
    target[0x2000] ^= 1;
    r = patched(p, patch_to(p.image, target));
    expect_error(r.error, "0x02001150", "the first change is named");
}

void test_hostile_patches() {
    const NitroProgram p = original();
    const Bytes& source = p.image;
    const uint32_t source_crc = crc32(source.data(), source.size());
    const auto refused = [&](const Bytes& patch, const char* part, const char* what) {
        const Result r = patched(p, patch);
        expect(!r.ok && r.image.empty(), what);
        expect_error(r.error, part, what);
    };

    Bytes other = source;
    other[0x10] ^= 1;
    refused(patch_to(other, source), "another version", "a patch for another version");
    refused(patch_to(Bytes(100, 1), source), "another version", "a patch for another file");
    Bytes longer = source;
    longer.push_back(0);
    refused(patch_to(source, longer), "keep its size", "a longer program");
    refused(patch_to(source, Bytes(source.begin(), source.end() - 1)), "keep its size", "a shorter program");
    // Sizes that would take all the memory: refused before anything is reserved.
    refused(patch_of(source.size(), 0x10000000, {}, source_crc, 0), "keep its size", "a 256 MiB target");
    refused(patch_of(source.size(), 0x00FFFFFFFFFFFF, {}, source_crc, 0), "keep its size", "a huge target");
    refused(patch_of(0xFFFFFFFF, source.size(), {}, source_crc, 0), "another version", "a huge source");

    refused({}, "valid BPS", "an empty file");
    refused(source, "valid BPS", "a whole program under the name of a patch");
    refused(Bytes(kProgramPatchMaxSize + 1), "valid BPS", "a patch larger than any real one");
    Bytes good = patch_to(source, source);
    Bytes cut(good.begin(), good.end() - 5);
    refused(cut, "damaged", "a cut patch");
    good[200] ^= 1;
    refused(good, "damaged", "a changed byte");

    // Actions that point outside, under right checksums.
    const auto actions = [&](std::initializer_list<uint64_t> numbers) {
        Bytes a;
        for (const uint64_t n : numbers) number(a, n);
        return patch_of(source.size(), source.size(), a, source_crc, crc32(source.data(), source.size()));
    };
    const uint64_t all = uint64_t(source.size() - 1) << 2;
    refused(actions({all | 1}), "damaged", "inline bytes that are not there");
    refused(actions({all | 2, 2}), "damaged", "a source copy past the end");
    refused(actions({all | 2, 3}), "damaged", "a source copy before the start");
    refused(actions({all | 3, 0}), "damaged", "a target copy from nothing");
    refused(actions({(uint64_t(source.size()) << 2)}), "damaged", "more than the target");
    refused(actions({0xFFFFFFFFFFFFFFull}), "damaged", "a huge length");
    refused(actions({all | 2, 0xFFFFFFFFFFFFFFull}), "damaged", "a huge offset");
    refused(actions({}), "damaged", "no actions");
    Bytes endless(20, 0x7F);
    refused(patch_of(source.size(), source.size(), endless, source_crc, source_crc), "damaged", "a number without end");

    // Random bytes with a right checksum of the patch itself: refused or unchanged, never a crash.
    std::mt19937 random(1);
    for (int round = 0; round < 3000; round++) {
        Bytes a(random() % 40);
        for (uint8_t& b : a) b = uint8_t(random());
        Result r = patched(p, patch_of(source.size(), source.size(), a, source_crc, uint32_t(random())));
        if (r.ok) expect(false, "random actions accepted");
    }
}

void test_no_program() {
    const NitroProgram none;
    Result r = patched(none, patch_to(Bytes(8), Bytes(8)));
    expect(!r.ok && !r.error.empty(), "the cartridge's program could not be read");
    const NitroProgram p = original();
    Bytes image;
    std::string error;
    expect(!mod_program_patch(p, patch_to(p.image, p.image), kModules, 1, image, error), "no recompiled main program");
}

}  // namespace

int main(int argc, char** argv) {
    test_main_program(argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::temp_directory_path());
    test_data_only();
    test_hostile_patches();
    test_no_program();
    if (g_failures) return 1;
    std::printf("ok\n");
    return 0;
}
