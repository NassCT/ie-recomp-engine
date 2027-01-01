// Unit tests for DS-C01 (2 KiB palette/OAM slow-path mirroring), DS-C05 (Android bundle
// Zip Slip rejection), DS-I07 (overlay unload identity), and DS-I09 (atomic .ini writes,
// strict integer parsing, and boolean default fallback).
// Compiled and run by tools/tests/test_mem_bundle_config.py (including under ASan/UBSan).
// Prints one line per failed check and exits with 1 if any failed.
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include <ntr/bundle.h>
#include <ntr/common.h>
#include <ntr/package.h>
#include <ntr/registry.h>

#include "cpu_state.h"
#include "runtime.h"

namespace ntr {

// Forward declaration of the bundle path validator defined in runtime/src/bundle.cpp.
bool is_safe_bundle_relative(const std::string& rel);

namespace {

std::vector<std::string> g_logs;
uint32_t g_last_dispatched = 0;

struct UnhandledTrap {
    uint32_t target;
};

void fn_main(Cpu&) { g_last_dispatched = 0x1001; }
void fn_ov10_low(Cpu&) { g_last_dispatched = 0x2010; }
void fn_ov10_high(Cpu&) { g_last_dispatched = 0x2011; }
void fn_ov11_shared(Cpu&) { g_last_dispatched = 0x2020; }
void fn_ov11_high(Cpu&) { g_last_dispatched = 0x2021; }
void fn_ov12_full(Cpu&) { g_last_dispatched = 0x2030; }
void fn_static_ov_prefix(Cpu&) { g_last_dispatched = 0x1099; }

const FuncEntry kMainFuncs[] = {{0x02000100u, 0, fn_main}};
const FuncEntry kOv10Funcs[] = {{0x02100000u, 0, fn_ov10_low}, {0x02100100u, 0, fn_ov10_high}};
const FuncEntry kOv11Funcs[] = {{0x02100100u, 0, fn_ov11_shared}, {0x02100200u, 0, fn_ov11_high}};
const FuncEntry kOv12Funcs[] = {{0x02100000u, 0, fn_ov12_full}};
const FuncEntry kStaticOvPrefixFuncs[] = {{0x02050000u, 0, fn_static_ov_prefix}};

}  // namespace

CpuShadow g_cpu_shadow{};
Cpu& cpu() { return g_cpu_shadow.cpu; }

const ModuleEntry kRecompModules[] = {
    {"main", 0x02000000u, 0x1000u, kMainFuncs, 1, nullptr, 0},
    {"ov10", 0x02100000u, 0x200u, kOv10Funcs, 2, nullptr, 0},
    {"ov11", 0x02100100u, 0x200u, kOv11Funcs, 2, nullptr, 0},
    {"ov12", 0x02100000u, 0x200u, kOv12Funcs, 1, nullptr, 0},
    {"ov13", 0x02110010u, 0x0u, nullptr, 0, nullptr, 0},
    {"ov14_static", 0x02050000u, 0x100u, kStaticOvPrefixFuncs, 1, nullptr, 0},
};
const uint32_t kRecompModuleCount = sizeof(kRecompModules) / sizeof(kRecompModules[0]);

void log_printf(const char* fmt, ...) {
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, args);
    va_end(args);
    g_logs.emplace_back(buf);
}

void vram_remap() {}
uint32_t io_read32(uint32_t) { return 0; }
void io_write32(uint32_t, uint32_t, uint32_t) {}
uint32_t trace_last() { return 0; }
void trace_dump_ring() {}
void session_event(const char*, ...) {}
void discord_overlay_loaded() {}
[[noreturn]] void unhandled(Cpu&, uint32_t target, const char*) { throw UnhandledTrap{target}; }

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
        ++g_failures;
    }
}

std::string lower_ascii(std::string s) {
    for (char& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

void check_no_forbidden_words(const std::vector<std::string>& lines, const char* context) {
    static constexpr const char* kForbidden[] = {"missing", "not found", "error", "failed"};
    for (const std::string& line : lines) {
        const std::string folded = lower_ascii(line);
        for (const char* word : kForbidden) {
            if (folded.find(word) != std::string::npos) {
                std::printf("FAIL: %s emitted forbidden word \"%s\": %s", context, word, line.c_str());
                ++g_failures;
            }
        }
    }
}

void put16(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(uint8_t(v));
    buf.push_back(uint8_t(v >> 8));
}

void put32(std::vector<uint8_t>& buf, uint32_t v) {
    for (int i = 0; i < 4; ++i) buf.push_back(uint8_t(v >> (8 * i)));
}

void write_bytes(const fs::path& path, const std::vector<uint8_t>& bytes) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
}

std::string read_string(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::vector<uint8_t> make_zip(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& entries) {
    std::vector<uint8_t> z;
    std::vector<uint32_t> offsets;
    std::vector<uint32_t> crcs;
    offsets.reserve(entries.size());
    crcs.reserve(entries.size());

    for (const auto& [name, payload] : entries) {
        offsets.push_back(uint32_t(z.size()));
        const uint32_t crc = crc32(payload.data(), payload.size());
        crcs.push_back(crc);
        put32(z, 0x04034B50u);
        put16(z, 20);
        put16(z, 0);
        put16(z, 0);  // stored
        put16(z, 0);
        put16(z, 0);
        put32(z, crc);
        put32(z, uint32_t(payload.size()));
        put32(z, uint32_t(payload.size()));
        put16(z, uint16_t(name.size()));
        put16(z, 0);
        z.insert(z.end(), name.begin(), name.end());
        z.insert(z.end(), payload.begin(), payload.end());
    }

    const uint32_t cd_off = uint32_t(z.size());
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto& [name, payload] = entries[i];
        put32(z, 0x02014B50u);
        put16(z, 20);
        put16(z, 20);
        put16(z, 0);
        put16(z, 0);
        put16(z, 0);
        put16(z, 0);
        put32(z, crcs[i]);
        put32(z, uint32_t(payload.size()));
        put32(z, uint32_t(payload.size()));
        put16(z, uint16_t(name.size()));
        put16(z, 0);
        put16(z, 0);
        put16(z, 0);
        put16(z, 0);
        put32(z, 0);
        put32(z, offsets[i]);
        z.insert(z.end(), name.begin(), name.end());
    }

    const uint32_t cd_size = uint32_t(z.size()) - cd_off;
    put32(z, 0x06054B50u);
    put16(z, 0);
    put16(z, 0);
    put16(z, uint16_t(entries.size()));
    put16(z, uint16_t(entries.size()));
    put32(z, cd_size);
    put32(z, cd_off);
    put16(z, 0);
    return z;
}

// --- DS-C01: 2 KiB palette/OAM slow-path mirroring (ASan/UBSan verified) --------------------

void test_palette_oam_slow_path() {
    g_logs.clear();
    memory_init();

    expect(memory().palette.size() == 0x800u, "DS-C01: palette buffer stays 2 KiB");
    expect(memory().oam.size() == 0x800u, "DS-C01: OAM buffer stays 2 KiB");

    // Palette and OAM pages must stay unmapped in the 4 KiB page tables.
    bool pal_unmapped = true;
    bool oam_unmapped = true;
    for (uint32_t page = 0x05000u; page < 0x06000u; ++page) {
        if (g_read_pages[page] != nullptr || g_write_pages[page] != nullptr) pal_unmapped = false;
    }
    for (uint32_t page = 0x07000u; page < 0x08000u; ++page) {
        if (g_read_pages[page] != nullptr || g_write_pages[page] != nullptr) oam_unmapped = false;
    }
    expect(pal_unmapped, "DS-C01: 0x05xxxxxx palette pages are null");
    expect(oam_unmapped, "DS-C01: 0x07xxxxxx OAM pages are null");
    expect(g_read_pages[0x02000u] != nullptr && g_write_pages[0x02000u] != nullptr,
           "DS-C01: main RAM pages remain mapped");

    // Sweep 0x05000800..0x05000FFF and 0x07000800..0x07000FFF (the old heap OOB half of page 0)
    // across 8/16/32-bit widths; under ASan+UBSan any overrun aborts immediately.
    for (uint32_t off = 0x800u; off < 0x1000u; ++off) {
        const uint8_t pv = uint8_t((off * 37u) ^ 0xA5u);
        const uint8_t ov = uint8_t((off * 53u) ^ 0x5Au);
        wr8(0x05000000u + off, pv);
        wr8(0x07000000u + off, ov);
    }
    bool byte_mirror_ok = true;
    for (uint32_t off = 0; off < 0x800u; ++off) {
        const uint8_t want_p = uint8_t(((off + 0x800u) * 37u) ^ 0xA5u);
        const uint8_t want_o = uint8_t(((off + 0x800u) * 53u) ^ 0x5Au);
        if (memory().palette[off] != want_p || rd8(0x05000000u + off) != want_p ||
            rd8(0x05000800u + off) != want_p || rd8(0x05FFF800u + off) != want_p) {
            byte_mirror_ok = false;
        }
        if (memory().oam[off] != want_o || rd8(0x07000000u + off) != want_o || rd8(0x07000800u + off) != want_o ||
            rd8(0x07FFF800u + off) != want_o) {
            byte_mirror_ok = false;
        }
    }
    expect(byte_mirror_ok, "DS-C01: 8-bit palette/OAM mirror across 0x800..0xFFF and high mirrors");

    // 16-bit sweep across 0x800..0xFFF including boundary 0xFFE / 0xFFF.
    for (uint32_t off = 0x800u; off < 0x1000u; off += 2) {
        wr16(0x05000000u + off, uint16_t(0x1000u + off));
        wr16(0x07000000u + off, uint16_t(0x2000u + off));
    }
    expect(rd16(0x050007FEu) == uint16_t(0x1FFEu) && rd16(0x05000FFEu) == uint16_t(0x1FFEu) &&
               slow_read16(0x05000FFFu) == uint16_t(0x1FFEu),
           "DS-C01: 16-bit palette boundary and unaligned direct slow_read16");
    expect(rd16(0x070007FEu) == uint16_t(0x2FFEu) && rd16(0x07000FFEu) == uint16_t(0x2FFEu) &&
               slow_read16(0x07000FFFu) == uint16_t(0x2FFEu),
           "DS-C01: 16-bit OAM boundary and unaligned direct slow_read16");

    // 32-bit sweep across 0x800..0xFFF including boundary 0xFFC / 0xFFF.
    for (uint32_t off = 0x800u; off < 0x1000u; off += 4) {
        wr32(0x05000000u + off, 0xCAFE0000u | off);
        wr32(0x07000000u + off, 0xBEEF0000u | off);
    }
    expect(rd32(0x050007FCu) == 0xCAFE0FFCu && rd32(0x05000FFCu) == 0xCAFE0FFCu &&
               slow_read32(0x05000FFFu) == 0xCAFE0FFCu,
           "DS-C01: 32-bit palette boundary and unaligned direct slow_read32");
    expect(rd32(0x070007FCu) == 0xBEEF0FFCu && rd32(0x07000FFCu) == 0xBEEF0FFCu &&
               slow_read32(0x07000FFFu) == 0xBEEF0FFCu,
           "DS-C01: 32-bit OAM boundary and unaligned direct slow_read32");

    // Direct unaligned slow_write16/32 at 0x7FF/0xFFF must stay within 2 KiB.
    slow_write32(0x05000FFFu, 0x11223344u);
    expect(rd32(0x050007FCu) == 0x11223344u, "DS-C01: unaligned direct slow_write32 wraps safely");
    slow_write16(0x07000FFFu, 0x7788u);
    expect(rd16(0x070007FEu) == 0x7788u, "DS-C01: unaligned direct slow_write16 wraps safely");

    // guest_copy_in / guest_copy_out across the 2 KiB mirror wrap boundary.
    const uint8_t pattern[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    uint8_t readback[16] = {};
    guest_copy_in(0x050007F8u, pattern, sizeof pattern);
    guest_copy_out(readback, 0x050007F8u, sizeof readback);
    expect(std::memcmp(pattern, readback, sizeof pattern) == 0, "DS-C01: guest_copy across 2 KiB boundary round-trips");
    expect(memory().palette[0x7FFu] == 8 && memory().palette[0] == 9, "DS-C01: guest_copy wraps cleanly to offset 0");

    expect(g_logs.empty(), "DS-C01: palette/OAM accesses emit no unmapped-memory logs");
}

// --- DS-C05: Android bundle Zip Slip rejection ----------------------------------------------

void test_bundle_zip_slip(const fs::path& tmp) {
    // 1. Direct unit checks on is_safe_bundle_relative.
    expect(!is_safe_bundle_relative(""), "DS-C05: reject empty relative path");
    expect(!is_safe_bundle_relative("/"), "DS-C05: reject root slash");
    expect(!is_safe_bundle_relative("/etc/passwd"), "DS-C05: reject leading '/' absolute path");
    expect(!is_safe_bundle_relative("//etc/passwd"), "DS-C05: reject double leading '/'");
    expect(!is_safe_bundle_relative("\\etc\\passwd"), "DS-C05: reject leading backslash");
    expect(!is_safe_bundle_relative("a\\b"), "DS-C05: reject backslash separator");
    expect(!is_safe_bundle_relative("C:\\evil"), "DS-C05: reject Windows drive + backslash");
    expect(!is_safe_bundle_relative("C:/evil"), "DS-C05: reject Windows drive + slash");
    expect(!is_safe_bundle_relative("C:evil"), "DS-C05: reject Windows drive-relative path");
    expect(!is_safe_bundle_relative("file:stream"), "DS-C05: reject colon in path");
    expect(!is_safe_bundle_relative(".."), "DS-C05: reject bare '..'");
    expect(!is_safe_bundle_relative("."), "DS-C05: reject bare '.'");
    expect(!is_safe_bundle_relative("../evil"), "DS-C05: reject leading '..'");
    expect(!is_safe_bundle_relative("a/../../b"), "DS-C05: reject nested '..' traversal");
    expect(!is_safe_bundle_relative("a/./b"), "DS-C05: reject '.' component");
    expect(!is_safe_bundle_relative("a//b"), "DS-C05: reject empty component");
    expect(!is_safe_bundle_relative("a/b/"), "DS-C05: reject trailing slash");
    expect(!is_safe_bundle_relative(std::string("ok\0evil", 7)), "DS-C05: reject embedded NUL byte");
    expect(!is_safe_bundle_relative(std::string("sub/\0x", 6)), "DS-C05: reject embedded NUL in subdir");

    expect(is_safe_bundle_relative("ie2firestorm.pak"), "DS-C05: accept simple file");
    expect(is_safe_bundle_relative("achievements/ie2fr.json"), "DS-C05: accept nested file");
    expect(is_safe_bundle_relative("a..b/c..d.pak"), "DS-C05: accept double-dot inside filename");

    const std::vector<uint8_t> manifest = {'A', 'P', 'K'};
    const std::vector<uint8_t> payload = {'e', 'v', 'i', 'l'};
    const std::vector<uint8_t> good_data = {'g', 'o', 'o', 'd', '!'};

    // 2. Absolute path Zip Slip pointing to a writable path inside tmp.
    {
        const fs::path escaped = tmp / "bundle_escaped_abs.txt";
        const fs::path out_dir = tmp / "bundle_out_abs";
        const fs::path apk = tmp / "slip_abs.apk";
        const std::string malicious = std::string("assets/game/") + escaped.generic_string();
        write_bytes(apk, make_zip({{"AndroidManifest.xml", manifest}, {malicious, payload}}));
        std::string err;
        const BundleResult r = unpack_bundle(apk.string(), out_dir.string(), {}, err);
        expect(r == BundleResult::Failed, "DS-C05: leading '/' absolute path fails unpack_bundle");
        expect(!fs::exists(escaped), "DS-C05: escaped absolute target was never created");
        expect(!fs::exists(out_dir / ".bundle"), "DS-C05: no .bundle stamp on rejected archive");
    }

    // 3. Classic /etc/passwd, Windows C:\evil, traversal a/../../b, and NUL byte in ZIP entries.
    const std::vector<std::pair<std::string, std::string>> bad_cases = {
        {"assets/game//etc/passwd", "DS-C05: /etc/passwd rejected"},
        {"assets/game/C:\\evil", "DS-C05: C:\\evil rejected"},
        {"assets/game/C:/evil", "DS-C05: C:/evil rejected"},
        {"assets/game/a/../../bundle_escape_rel.txt", "DS-C05: a/../../b rejected"},
        {std::string("assets/game/ok\0evil.txt", 23), "DS-C05: NUL byte in ZIP entry rejected"},
    };
    for (size_t i = 0; i < bad_cases.size(); ++i) {
        const fs::path out_dir = tmp / ("bundle_bad_" + std::to_string(i));
        const fs::path apk = tmp / ("bundle_bad_" + std::to_string(i) + ".apk");
        // Include a valid file too to confirm fail-closed validation rejects before unpacking anything.
        write_bytes(apk, make_zip({{"AndroidManifest.xml", manifest},
                                   {"assets/game/good.pak", good_data},
                                   {bad_cases[i].first, payload}}));
        std::string err;
        const BundleResult r = unpack_bundle(apk.string(), out_dir.string(), {}, err);
        expect(r == BundleResult::Failed && !err.empty(), bad_cases[i].second.c_str());
        expect(!fs::exists(out_dir / "good.pak"), "DS-C05: fail-closed leaves no partial unpacked files");
        expect(!fs::exists(tmp / "bundle_escape_rel.txt"), "DS-C05: traversal target outside root not created");
    }

    // 4. Valid bundle unpacks cleanly (both without and with trailing '/'), reports UpToDate on re-run,
    // and emits clean non-trigger logs.
    {
        g_logs.clear();
        const fs::path out_dir = tmp / "bundle_valid";
        const fs::path apk = tmp / "bundle_valid.apk";
        write_bytes(apk, make_zip({{"AndroidManifest.xml", manifest},
                                   {"assets/game/ie2.pak", good_data},
                                   {"assets/game/achievements/ie2.json", {'{', '}'}}}));
        double last_progress = 0.0;
        std::string err;
        const std::string dir_with_slash = out_dir.string() + "/";
        const BundleResult r1 = unpack_bundle(apk.string(), dir_with_slash,
                                              [&](double p) { last_progress = p; }, err);
        expect(r1 == BundleResult::Unpacked && err.empty(), "DS-C05: valid bundle with trailing '/' unpacks");
        expect(last_progress == 1.0, "DS-C05: valid bundle reports full progress");
        expect(read_string(out_dir / "ie2.pak") == "good!", "DS-C05: unpacked top-level asset matches");
        expect(read_string(out_dir / "achievements" / "ie2.json") == "{}", "DS-C05: unpacked nested asset matches");
        expect(fs::exists(out_dir / ".bundle"), "DS-C05: .bundle stamp written on success");

        const BundleResult r2 = unpack_bundle(apk.string(), dir_with_slash, {}, err);
        expect(r2 == BundleResult::UpToDate, "DS-C05: repeated unpack returns UpToDate");
        check_no_forbidden_words(g_logs, "DS-C05 bundle unpack");
    }
}

// --- DS-I07: Overlay unload identity check --------------------------------------------------

void test_dispatch_overlay_identity() {
    g_logs.clear();
    g_cpu_shadow = CpuShadow{};
    Cpu& c = g_cpu_shadow.cpu;

    // 1. Identical RAM range: load ov10, overwrite completely with ov12, unload ov10 -> ov12 stays intact.
    overlay_set_active(10, true);
    expect(overlay_at(0x02100000u) == 10 && overlay_active_at(10, 0x02100000u), "DS-I07: ov10 active");
    call_address(c, 0x02100000u);
    expect(g_last_dispatched == 0x2010u, "DS-I07: dispatch calls ov10");

    overlay_set_active(12, true);
    expect(overlay_at(0x02100000u) == 12 && overlay_active_at(12, 0x02100000u), "DS-I07: ov12 overwrote ov10");
    call_address(c, 0x02100000u);
    expect(g_last_dispatched == 0x2030u, "DS-I07: dispatch calls ov12");

    overlay_set_active(10, false);
    expect(overlay_at(0x02100000u) == 12 && overlay_at(0x021001E0u) == 12 && overlay_active_at(12, 0x02100000u),
           "DS-I07: unloading ov10 does not clobber ov12 sharing identical RAM range");
    g_last_dispatched = 0;
    call_address(c, 0x02100000u);
    expect(g_last_dispatched == 0x2030u, "DS-I07: ov12 still dispatches after ov10 unload");

    overlay_set_active(12, false);
    expect(overlay_at(0x02100000u) == -1 && overlay_at(0x021001E0u) == -1, "DS-I07: unloading ov12 clears own slots");

    // 2. Partial overlap: load ov10 [0x02100000..0x02100200), load ov11 [0x02100100..0x02100300),
    // unload ov10 -> only [0x02100000..0x02100100) clears; ov11 remains intact across [0x02100100..0x02100300).
    overlay_set_active(10, true);
    overlay_set_active(11, true);
    overlay_set_active(10, false);
    expect(overlay_at(0x02100000u) == -1, "DS-I07: ov10 exclusive block cleared");
    expect(overlay_at(0x02100100u) == 11 && overlay_at(0x02100200u) == 11,
           "DS-I07: ov11 shared and upper blocks preserved");
    call_address(c, 0x02100100u);
    expect(g_last_dispatched == 0x2020u, "DS-I07: ov11 shared entry still callable");
    call_address(c, 0x02100200u);
    expect(g_last_dispatched == 0x2021u, "DS-I07: ov11 high entry still callable");

    bool cleared_trapped = false;
    try {
        call_address(c, 0x02100000u);
    } catch (const UnhandledTrap&) {
        cleared_trapped = true;
    }
    expect(cleared_trapped, "DS-I07: unloaded ov10 exclusive entry traps");

    // 3. Edge cases: zero-size unaligned overlay, id >= 0xFFFF, and non-digit "ov14_static".
    overlay_set_active(13, true);
    expect(overlay_at(0x02110000u) == -1, "DS-I07: zero-size unaligned overlay marks no block");
    overlay_set_active(0xFFFFu, true);
    expect(!overlay_active_at(0xFFFFu, 0x02100000u), "DS-I07: id 0xFFFF never matches");
    call_address(c, 0x02050000u);
    expect(g_last_dispatched == 0x1099u, "DS-I07: ov14_static treated as static module");

    check_no_forbidden_words(g_logs, "DS-I07 dispatch");
}

// --- DS-I09: Atomic .ini writes, strict int parsing, bool default fallback ------------------

void test_config_atomic_and_parsing(const fs::path& tmp) {
    // 1. Atomic config_write_default and config_save, with no leftover .tmp files.
    {
        g_logs.clear();
        const fs::path ini = tmp / "settings.ini";
        const fs::path ini_tmp = tmp / "settings.ini.tmp";
        expect(config_write_default(ini.string()), "DS-I09: config_write_default succeeds");
        expect(fs::exists(ini) && !fs::exists(ini_tmp), "DS-I09: default .ini written atomically without .tmp");

        Config cfg;
        expect(config_load(ini.string(), cfg), "DS-I09: config_load reads written default .ini");
        expect(cfg.get_int("audio", "volume", 0, 100) == 35, "DS-I09: default volume is 35");
        expect(cfg.get_bool("video", "fullscreen"), "DS-I09: default fullscreen is true");

        cfg.set("audio", "volume", "80");
        cfg.set("video", "fullscreen", "false");
        expect(config_save(ini.string(), cfg), "DS-I09: config_save succeeds");
        expect(!fs::exists(ini_tmp), "DS-I09: config_save leaves no .tmp behind");

        Config reloaded;
        expect(config_load(ini.string(), reloaded), "DS-I09: reloaded saved config");
        expect(reloaded.get_int("audio", "volume", 0, 100) == 80, "DS-I09: saved volume persisted");
        expect(!reloaded.get_bool("video", "fullscreen"), "DS-I09: saved fullscreen persisted");

        // A folder deleted while the game runs is made again; one that cannot be (a file has its name) fails cleanly.
        const fs::path again = tmp / "deleted_dir" / "settings.ini";
        expect(config_save(again.string(), cfg) && fs::exists(again), "DS-I09: config_save makes a deleted folder again");
        expect(!config_save((ini / "settings.ini").string(), cfg), "DS-I09: config_save under a file returns false");
        expect(fs::is_regular_file(ini), "DS-I09: the file in the way untouched");

        // Failure case B: target path is a directory -> temp file is created then rename fails;
        // .tmp must be removed and directory stays intact.
        const fs::path dir_target = tmp / "target_is_dir";
        const fs::path dir_tmp = tmp / "target_is_dir.tmp";
        fs::create_directories(dir_target);
        expect(!config_save(dir_target.string(), cfg), "DS-I09: config_save onto directory returns false");
        expect(!fs::exists(dir_tmp), "DS-I09: failed atomic rename removes .tmp");
        expect(fs::is_directory(dir_target), "DS-I09: existing directory target untouched");
        expect(!config_write_default(dir_target.string()), "DS-I09: config_write_default onto directory returns false");
        expect(!fs::exists(dir_tmp), "DS-I09: failed config_write_default removes .tmp");

        check_no_forbidden_words(g_logs, "DS-I09 atomic save");
    }

    // 2. Invalid bool falls back to built-in default (both default=true and default=false).
    {
        g_logs.clear();
        const fs::path ini = tmp / "bad_bools.ini";
        const std::string content =
            "[video]\n"
            "fullscreen = maybe\n"
            "swap_screens = invalid\n"
            "[game]\n"
            "rewind = banana\n"
            "[ui]\n"
            "achievement_popups = 2\n"
            "[audio]\n"
            "mute = nope\n";
        write_bytes(ini, std::vector<uint8_t>(content.begin(), content.end()));

        Config cfg;
        expect(config_load(ini.string(), cfg), "DS-I09: load bad_bools.ini");
        expect(cfg.get_bool("video", "fullscreen") == true,
               "DS-I09: invalid bool for default=true (fullscreen) falls back to true");
        expect(cfg.get_bool("game", "rewind") == true,
               "DS-I09: invalid bool for default=true (rewind) falls back to true");
        expect(cfg.get_bool("ui", "achievement_popups") == true,
               "DS-I09: invalid bool for default=true (achievement_popups) falls back to true");
        expect(cfg.get_bool("video", "swap_screens") == false,
               "DS-I09: invalid bool for default=false (swap_screens) falls back to false");
        expect(cfg.get_bool("audio", "mute") == false,
               "DS-I09: invalid bool for default=false (mute) falls back to false");

        // Valid boolean spellings still parse properly.
        cfg.set("video", "fullscreen", "0");
        expect(cfg.get_bool("video", "fullscreen") == false, "DS-I09: '0' parses as false");
        cfg.set("video", "fullscreen", "OUI");
        expect(cfg.get_bool("video", "fullscreen") == true, "DS-I09: 'OUI' parses as true");
        cfg.set("video", "fullscreen", "Non");
        expect(cfg.get_bool("video", "fullscreen") == false, "DS-I09: 'Non' parses as false");

        // Unknown custom key via ini_parse with invalid bool falls back to false without recursion.
        Config custom;
        ini_parse("[custom]\nflag = garbage\n", "custom.ini", custom);
        expect(custom.get_bool("custom", "flag") == false, "DS-I09: unknown invalid bool falls back to false");

        check_no_forbidden_words(g_logs, "DS-I09 invalid bool warnings");
    }

    // 3. Strict integer parsing rejects trailing garbage ("35abc", "77abc", spaces, floats, overflow).
    {
        g_logs.clear();
        const fs::path ini = tmp / "bad_ints.ini";
        const std::string content =
            "[audio]\n"
            "volume = 77abc\n"
            "[video]\n"
            "window_scale = 5 6\n"
            "pip_size = 35abc\n"
            "[game]\n"
            "fast_forward_speed = 8.5\n"
            "rewind_seconds = 99999999999999999999\n"
            "[touch]\n"
            "opacity = 0x20\n"
            "size = +-100\n"
            "autohide = +12\n";
        write_bytes(ini, std::vector<uint8_t>(content.begin(), content.end()));

        Config cfg;
        expect(config_load(ini.string(), cfg), "DS-I09: load bad_ints.ini");
        // Default volume is 35: "77abc" must NOT parse as 77; must fall back to 35!
        expect(cfg.get_int("audio", "volume", 0, 100) == 35, "DS-I09: '77abc' rejected and falls back to default 35");
        expect(cfg.get_int("video", "window_scale", 1, 16) == 2,
               "DS-I09: '5 6' rejected and falls back to default 2");
        expect(cfg.get_int("video", "pip_size", 10, 60) == 30,
               "DS-I09: '35abc' rejected and falls back to default 30");
        expect(cfg.get_int("game", "fast_forward_speed", 2, 10) == 3,
               "DS-I09: '8.5' rejected and falls back to default 3");
        expect(cfg.get_int("game", "rewind_seconds", 5, 120) == 30,
               "DS-I09: overflowing integer rejected without UB and falls back to default 30");
        expect(cfg.get_int("touch", "opacity", 10, 100) == 60,
               "DS-I09: '0x20' rejected and falls back to default 60");
        expect(cfg.get_int("touch", "size", 50, 200) == 100,
               "DS-I09: '+-100' rejected and falls back to default 100");
        expect(cfg.get_int("touch", "autohide", 0, 60) == 12, "DS-I09: '+12' accepted as 12");

        // Embedded NUL byte inside value string must be rejected.
        cfg.set("audio", "volume", std::string("50\0abc", 6));
        expect(cfg.get_int("audio", "volume", 0, 100) == 35, "DS-I09: embedded NUL rejected");

        // Valid boundaries and whitespace-padded integers work.
        cfg.set("audio", "volume", " 0 ");
        expect(cfg.get_int("audio", "volume", 0, 100) == 0, "DS-I09: ' 0 ' accepted");
        cfg.set("audio", "volume", "100");
        expect(cfg.get_int("audio", "volume", 0, 100) == 100, "DS-I09: '100' accepted");
        cfg.set("audio", "volume", "101");
        expect(cfg.get_int("audio", "volume", 0, 100) == 35, "DS-I09: out-of-range '101' falls back to default");

        // Check warnings were emitted and contain no RecompLauncher trigger words.
        expect(g_logs.size() >= 8, "DS-I09: invalid integer entries logged clean warnings");
        check_no_forbidden_words(g_logs, "DS-I09 invalid int warnings");
    }

    // video.resolution_3d (roadmap 1.8.b): "auto" in any case is 0 (the automatic resolution),
    // x4 and the other menu steps read as they are, anything else falls back to the default x2.
    {
        g_logs.clear();
        const fs::path ini = tmp / "resolution_3d.ini";
        const std::string content = "[video]\nresolution_3d = 4\n";
        write_bytes(ini, std::vector<uint8_t>(content.begin(), content.end()));
        Config cfg;
        expect(config_load(ini.string(), cfg), "RES3D: load resolution_3d.ini");
        expect(config_3d_scale(cfg, 10) == 4, "RES3D: '4' is x4");
        for (const char* v : {"auto", "AUTO", "Auto", " auto "}) {
            cfg.set("video", "resolution_3d", v);
            expect(config_3d_scale(cfg, 10) == 0, "RES3D: auto in any case is 0");
        }
        const std::pair<const char*, int> cases[] = {
            {"1", 1}, {"2", 2}, {"3", 3}, {"4", 4}, {" 4 ", 4}, {"6", 6}, {"8", 8}, {"10", 10},
            {"0", 2}, {"11", 2}, {"-4", 2}, {"x4", 2}, {"4x", 2}, {"×4", 2}, {"auto4", 2}, {"", 2},
        };
        for (const auto& [value, want] : cases) {
            cfg.set("video", "resolution_3d", value);
            expect(config_3d_scale(cfg, 10) == want, "RES3D: scale or the default, x2");
        }
        cfg.set("video", "resolution_3d", "8");
        expect(config_3d_scale(cfg, 4) == 2, "RES3D: above the maximum given falls back to x2");
        Config defaults_only;
        expect(!config_load((tmp / "no-such-file.ini").string(), defaults_only), "RES3D: no file, only the defaults");
        expect(config_3d_scale(defaults_only, 10) == 2, "RES3D: the default is x2");
        expect(config_default("video", "resolution_3d") == "2", "RES3D: built-in default text is x2");
        expect(!g_logs.empty(), "RES3D: invalid values are logged");
        check_no_forbidden_words(g_logs, "RES3D invalid value warnings");
    }
}

}  // namespace

int main(int argc, char** argv) {
    const fs::path tmp = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path();
    test_palette_oam_slow_path();
    test_bundle_zip_slip(tmp);
    test_dispatch_overlay_identity();
    test_config_atomic_and_parsing(tmp);
    if (g_failures) {
        std::printf("%d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("ok\n");
    return 0;
}
