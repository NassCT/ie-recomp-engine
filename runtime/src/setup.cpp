// First-run setup done by the runtime itself: recognises the player's .nds dump from its
// SHA-1 and builds the game data package from it. The package is identical, byte for
// byte, to the one tools/extract.py writes (layout documented in tools/ntr/pak.py).
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iterator>
#include <system_error>
#include <vector>

#include <ntr/common.h>

#include "known_dumps.h"

namespace ntr {

namespace {

// Generated from config/<game>/dumps.json; the supported retail dump comes first.
constexpr KnownDump kKnownDumps[] = {
    NTR_KNOWN_DUMPS
};

// The game's versions, the canonical one first; the one being played.
constexpr GameVersion kVersions[] = {
    NTR_GAME_VERSIONS
};
const GameVersion* g_version = &kVersions[0];

constexpr uint64_t kPageSize = 0x1000;     // every section of the package starts on a page
constexpr uint64_t kJoinDistance = 0x1000; // ROM regions closer than this are stored as one
constexpr size_t kChunkBytes = size_t(8) << 20;  // read/write granularity, for progress

uint64_t page_align(uint64_t n) { return (n + kPageSize - 1) / kPageSize * kPageSize; }

struct Span {
    uint64_t begin, end;  // ROM offsets, end excluded
};

// The parts of the ROM the game may read, sorted and merged as pak.py rom_ranges does:
// header and secure area, both binaries, the file system tables, the overlay tables,
// the banner and every FAT entry.
std::vector<Span> readable_spans(const uint8_t* rom, uint64_t rom_size) {
    if (rom_size < 0x200) return {};
    std::vector<std::pair<uint64_t, uint64_t>> found;
    found.emplace_back(0, 0x4000);
    // ARM9 and ARM7 store (offset, ..., size) at +0 / +0x0C; FNT, FAT, OVT9 and OVT7 at +0 / +4.
    struct Field { uint32_t offset_at, size_at; };
    static constexpr Field kTables[] = {
        {0x20, 0x2C}, {0x30, 0x3C}, {0x40, 0x44}, {0x48, 0x4C}, {0x50, 0x54}, {0x58, 0x5C}};
    for (const Field& f : kTables) {
        const uint32_t offset = load32(rom + f.offset_at), size = load32(rom + f.size_at);
        if (size != 0) found.emplace_back(offset, uint64_t(offset) + size);
    }
    const uint32_t banner = load32(rom + 0x68);
    if (banner != 0) found.emplace_back(banner, uint64_t(banner) + 0x1240);
    const uint32_t fat = load32(rom + 0x48), fat_bytes = load32(rom + 0x4C);
    for (uint64_t entry = 0; entry + 8 <= fat_bytes && fat + entry + 8 <= rom_size; entry += 8) {
        const uint32_t first = load32(rom + fat + entry), last = load32(rom + fat + entry + 4);
        if (last > first) found.emplace_back(first, last);
    }
    std::sort(found.begin(), found.end());

    std::vector<Span> spans;
    for (const auto& [begin, raw_end] : found) {
        const uint64_t end = std::min(raw_end, rom_size);
        if (begin >= end) continue;
        if (!spans.empty() && begin <= spans.back().end + kJoinDistance) {
            spans.back().end = std::max(spans.back().end, end);
        } else {
            spans.push_back({begin, end});
        }
    }
    return spans;
}

void put_u64(uint8_t* at, uint64_t v) {
    store32(at, uint32_t(v));
    store32(at + 4, uint32_t(v >> 32));
}

// The package header:
//   0x00 "NTRPAK\0\0", 0x08 u32 version 1, 0x0C game code, 0x10 SHA-1 (20 bytes),
//   0x28 u64 ROM size, 0x30 u32 span count, 0x38 per span: u64 ROM offset, u64 size,
//   u64 package offset. Padded with zeros to a page. `data_bytes` gets the sum of the spans.
std::vector<uint8_t> build_header(const uint8_t* rom, uint64_t rom_size, const std::string& sha1,
                                  const std::vector<Span>& spans, uint64_t& data_bytes) {
    std::vector<uint8_t> head(size_t(page_align(0x38 + 24 * spans.size())), 0);
    std::memcpy(head.data(), "NTRPAK\0\0", 8);
    store32(head.data() + 0x08, 1);
    std::memcpy(head.data() + 0x0C, rom + 0x0C, 4);
    for (size_t i = 0; i < 20; i++) {
        head[0x10 + i] = uint8_t(std::stoul(sha1.substr(2 * i, 2), nullptr, 16));
    }
    put_u64(head.data() + 0x28, rom_size);
    store32(head.data() + 0x30, uint32_t(spans.size()));
    uint64_t place = head.size();
    data_bytes = 0;
    for (size_t i = 0; i < spans.size(); i++) {
        const uint64_t length = spans[i].end - spans[i].begin;
        uint8_t* entry = head.data() + 0x38 + 24 * i;
        put_u64(entry, spans[i].begin);
        put_u64(entry + 8, length);
        put_u64(entry + 16, place);
        place = page_align(place + length);
        data_bytes += length;
    }
    return head;
}

// Header, then each span followed by zeros up to the next page. Progress goes from
// `start` to 1 with the bytes written.
bool write_pak(const uint8_t* rom, uint64_t rom_size, const std::string& sha1, const std::string& path,
               const std::function<void(double)>& progress, double start, std::string& error) {
    const std::vector<Span> spans = readable_spans(rom, rom_size);
    uint64_t data_bytes = 0;
    const std::vector<uint8_t> head = build_header(rom, rom_size, sha1, spans, data_bytes);

    // Written next to the target, then renamed: no half-written package survives a failure.
    const std::filesystem::path target = fs_path(path);
    std::filesystem::path partial = target;
    partial += ".tmp";
    FILE* out = open_file(partial, "wb");
    if (out == nullptr) {
        error = L("Could not create ") + utf8_string(partial) +
                L(". Put the game in a folder you can write to.");
        return false;
    }
    static const uint8_t kZeroPage[kPageSize] = {};
    bool ok = std::fwrite(head.data(), 1, head.size(), out) == head.size();
    uint64_t done = 0;
    for (const Span& span : spans) {
        uint64_t at = span.begin;
        while (ok && at < span.end) {
            const size_t n = size_t(std::min<uint64_t>(span.end - at, kChunkBytes));
            ok = std::fwrite(rom + at, 1, n, out) == n;
            at += n;
            done += n;
            if (progress && data_bytes != 0) progress(start + (1 - start) * double(done) / double(data_bytes));
        }
        const uint64_t length = span.end - span.begin;
        const size_t pad = size_t(page_align(length) - length);
        if (ok && pad != 0) ok = std::fwrite(kZeroPage, 1, pad, out) == pad;
    }
    const bool closed = std::fclose(out) == 0;
    ok = closed && ok;
    std::error_code ec;
    if (ok) std::filesystem::rename(partial, target, ec);
    if (ok && !ec) return true;
    std::filesystem::remove(partial, ec);
    error = L("Could not write ") + path + L(" (is the disk full?).");
    return false;
}

std::string sha1_buffer(const uint8_t* data, uint64_t size, const std::function<void(double)>& progress) {
    Sha1 hash;
    uint64_t at = 0;
    while (at < size) {
        const size_t n = size_t(std::min<uint64_t>(size - at, kChunkBytes));
        hash.update(data + at, n);
        at += n;
        if (progress && size != 0) progress(double(at) / double(size));
    }
    return hash.hex();
}

}  // namespace

const KnownDump* find_dump(const std::string& sha1) {
    const auto match = std::find_if(std::begin(kKnownDumps), std::end(kKnownDumps),
                                    [&](const KnownDump& d) { return sha1 == d.sha1; });
    return match == std::end(kKnownDumps) ? nullptr : &*match;
}

const KnownDump& supported_dump() { return kKnownDumps[0]; }

const GameVersion& game_version() { return *g_version; }

const GameVersion* find_game_version(const std::string& game_code) {
    for (const GameVersion& v : kVersions) {
        if (game_code == v.game_code) return &v;
    }
    return nullptr;
}

const GameVersion* game_versions(size_t& count) {
    count = std::size(kVersions);
    return kVersions;
}

bool select_game_version(const std::string& game_code) {
    const GameVersion* v = find_game_version(game_code);
    if (v == nullptr) return false;
    if (v != g_version) NTR_LOG("[setup] version: %s (%s)\n", v->title, v->game_code);
    g_version = v;
    return true;
}

std::string peek_game_code(const std::string& path) {
    FILE* file = open_file(fs_path(path), "rb");
    if (file == nullptr) return "";
    char code[4];
    const bool ok = std::fseek(file, 0x0C, SEEK_SET) == 0 && std::fread(code, 1, 4, file) == 4;
    std::fclose(file);
    return ok ? std::string(code, 4) : std::string();
}

std::string sha1_file(const std::string& path, const std::function<void(double)>& progress) {
    uint64_t size = 0;
    const uint8_t* data = map_file(path, size);
    if (data == nullptr) return "";
    const std::string digest = sha1_buffer(data, size, progress);
    unmap_file(data, size);
    return digest;
}

std::string dump_problem(const std::string& sha1) {
    const KnownDump* dump = find_dump(sha1);
    if (dump == nullptr) {
        std::string text = L("This file is not a known dump of ");
        std::string expected;
        for (const GameVersion& v : kVersions) {
            if (&v != kVersions) text += L(" or ");
            text += v.title + std::string(" (") + v.game_code + ")";
        }
        for (const KnownDump& d : kKnownDumps) {
            if (d.supported) expected += (expected.empty() ? "" : ", ") + std::string(d.sha1);
        }
        text += ".\n\nSHA-1: ";
        text += sha1;
        text += L("\nExpected: ");
        text += expected;
        text += L("\n\nDump your cartridge without modifications.");
        return text;
    }
    if (dump->supported) return "";
    std::string text = L("This dump is a modified version (");
    text += dump->variant;
    text += L(") that is not supported yet.\n\nUse the dump of the original cartridge, without modifications.");
    return text;
}

bool pak_create(const std::string& nds_path, const std::string& dir, std::string& pak_path, std::string& error,
                const std::function<void(double)>& progress) {
    uint64_t size = 0;
    const uint8_t* rom = map_file(nds_path, size);
    if (rom == nullptr) {
        error = L("Could not read ") + nds_path + ".";
        return false;
    }
    NTR_LOG("[setup] checking %s (%llu bytes)\n", nds_path.c_str(), (unsigned long long)size);
    // Hashing reads the whole dump and the package copies most of it: each is counted
    // as half of the progress bar.
    constexpr double kHashPart = 0.5;
    const std::string sha1 = sha1_buffer(rom, size, [&](double p) {
        if (progress) progress(kHashPart * p);
    });
    const KnownDump* dump = find_dump(sha1);
    NTR_LOG("[setup] SHA-1 %s: %s\n", sha1.c_str(), dump ? dump->variant : "unknown dump");
    error = dump_problem(sha1);
    // Each version has its own package (ie2firestorm.pak, ie2blizzard.pak).
    const GameVersion* version = dump ? find_game_version(dump->game_code) : nullptr;
    if (error.empty() && version == nullptr) error = "internal error: no version for game code " + std::string(dump->game_code);
    if (version != nullptr) pak_path = dir + version->stem + ".pak";
    const bool ok = error.empty() && write_pak(rom, size, sha1, pak_path, progress, kHashPart, error);
    if (ok) NTR_LOG("[setup] wrote %s\n", pak_path.c_str());
    unmap_file(rom, size);
    return ok;
}

}  // namespace ntr
