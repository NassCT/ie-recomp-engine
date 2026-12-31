#include "pak.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

#include <unistd.h>

#include <ntr/common.h>

namespace fs = std::filesystem;

namespace phone {
namespace {

constexpr uint64_t kPage = 0x1000, kJoin = 0x1000;
constexpr uint64_t kPreamble = 0x38, kEntry = 24;
constexpr size_t kDigestAt = 0x10;

struct Range {
    uint64_t start, end, at;  // in the image, then its place in the package
};

uint64_t round_up(uint64_t n) { return (n + kPage - 1) / kPage * kPage; }

uint32_t get32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }

void put(std::vector<uint8_t>& out, uint64_t v, int bytes) {
    for (int i = 0; i < bytes; i++) out.push_back(uint8_t(v >> (8 * i)));
}

// The parts of the image the game may read (pak.py rom_ranges); none when the file table is damaged.
std::vector<Range> ranges_of(xlat::RomFile& rom, const uint8_t* header) {
    std::vector<std::pair<uint64_t, uint64_t>> spans{{0, 0x4000}};
    // ARM9, ARM7, file names, file table, the overlay tables: their place and size in the header.
    for (auto [at, size] : {std::pair{0x20, 0x2C}, {0x30, 0x3C}, {0x40, 0x44}, {0x48, 0x4C}, {0x50, 0x54}, {0x58, 0x5C}}) {
        const uint64_t start = get32(header + at), length = get32(header + size);
        if (length) spans.push_back({start, start + length});
    }
    if (const uint64_t banner = get32(header + 0x68)) spans.push_back({banner, banner + 0x1240});
    const uint32_t fat = get32(header + 0x48), fat_size = get32(header + 0x4C) / 8 * 8;
    if (fat > rom.size() || fat_size > rom.size() - fat) return {};
    std::vector<uint8_t> files(fat_size);
    rom.read(fat, files.data(), files.size());
    for (size_t at = 0; at + 8 <= files.size(); at += 8) {
        const uint64_t start = get32(&files[at]), end = get32(&files[at + 4]);
        if (end > start) spans.push_back({start, end});
    }
    std::sort(spans.begin(), spans.end());
    std::vector<Range> out;
    for (auto [start, end] : spans) {
        end = std::min(end, rom.size());
        if (end <= start) continue;
        // Overlapping parts sorted by their start: `start` may be before the last end.
        if (!out.empty() && start <= out.back().end + kJoin)
            out.back().end = std::max(out.back().end, end);
        else
            out.push_back({start, end, 0});
    }
    uint64_t cursor = round_up(kPreamble + kEntry * out.size());
    for (Range& r : out) {
        r.at = cursor;
        cursor = round_up(cursor + r.end - r.start);
    }
    return out;
}

class Output {
public:
    explicit Output(const fs::path& path) : path_(path), part_(path) {
        part_ += ".part";
        file_.reset(std::fopen(part_.c_str(), "wb"));
        if (!file_) fail();
    }
    ~Output() {
        file_.reset();
        std::error_code ignored;
        if (!done_) fs::remove(part_, ignored);
    }
    void write(const uint8_t* data, size_t size) {
        if (std::fwrite(data, 1, size, file_.get()) != size) fail();
        at_ += size;
    }
    void pad_to(uint64_t at) {
        static const uint8_t zeros[kPage] = {};
        while (at_ < at) write(zeros, size_t(std::min<uint64_t>(at - at_, kPage)));
    }
    void finish(const std::vector<uint8_t>& digest) {
        if (std::fseek(file_.get(), long(kDigestAt), SEEK_SET) != 0 ||
            std::fwrite(digest.data(), 1, digest.size(), file_.get()) != digest.size())
            fail();
        if (std::fflush(file_.get()) != 0 || fsync(fileno(file_.get())) != 0) fail();
        std::FILE* f = file_.release();
        if (std::fclose(f) != 0) fail();
        fs::rename(part_, path_);
        done_ = true;
    }

private:
    [[noreturn]] void fail() { throw std::runtime_error(path_.string() + ": " + std::strerror(errno)); }
    struct Close {
        void operator()(std::FILE* f) const { std::fclose(f); }
    };
    fs::path path_, part_;
    std::unique_ptr<std::FILE, Close> file_;
    uint64_t at_ = 0;
    bool done_ = false;
};

}  // namespace

std::string read_cartridge(xlat::RomFile& rom, const fs::path& out, const std::function<bool(uint64_t)>& progress,
                           std::string* sha256_out) {
    if (sha256_out) sha256_out->clear();
    uint8_t header[0x200];
    if (rom.size() < sizeof header) throw std::runtime_error(rom.name() + " is too small for a DS cartridge");
    rom.read(0, header, sizeof header);

    std::unique_ptr<Output> pak;
    std::vector<Range> ranges;
    if (!out.empty()) ranges = ranges_of(rom, header);
    if (!ranges.empty()) {
        std::vector<uint8_t> top;
        for (char c : {'N', 'T', 'R', 'P', 'A', 'K', '\0', '\0'}) top.push_back(uint8_t(c));
        put(top, 1, 4);
        top.insert(top.end(), header + 0x0C, header + 0x10);
        top.resize(top.size() + 20);  // the SHA-1, once known
        put(top, 0, 4);
        put(top, rom.size(), 8);
        put(top, ranges.size(), 4);
        put(top, 0, 4);
        for (const Range& r : ranges) {
            put(top, r.start, 8);
            put(top, r.end - r.start, 8);
            put(top, r.at, 8);
        }
        pak = std::make_unique<Output>(out);
        pak->write(top.data(), top.size());
    }

    ntr::Sha1 sha1;
    ntr::Sha256 sha256;
    std::vector<uint8_t> block(1 << 20);
    size_t next = 0;  // the first range not written to its end
    for (uint64_t at = 0; at < rom.size();) {
        const size_t n = size_t(std::min<uint64_t>(block.size(), rom.size() - at));
        rom.read(at, block.data(), n);
        sha1.update(block.data(), n);
        if (sha256_out) sha256.update(block.data(), n);
        for (; pak && next < ranges.size(); next++) {
            const Range& r = ranges[next];
            const uint64_t from = std::max(r.start, at), to = std::min(r.end, at + n);
            if (from < to) {
                if (from == r.start) pak->pad_to(r.at);
                pak->write(&block[size_t(from - at)], size_t(to - from));
            }
            if (r.end > at + n) break;
        }
        at += n;
        if (progress && !progress(at)) return "";
    }
    const std::string digest = sha1.hex();
    if (pak) {
        const Range& last = ranges.back();
        pak->pad_to(round_up(last.at + last.end - last.start));
        std::vector<uint8_t> bytes;
        for (size_t i = 0; i + 2 <= digest.size(); i += 2) bytes.push_back(uint8_t(std::stoi(digest.substr(i, 2), nullptr, 16)));
        pak->finish(bytes);
    }
    if (sha256_out) *sha256_out = sha256.hex();
    return digest;
}

std::string sha1_of_pak(const fs::path& path) {
    std::error_code absent;
    if (fs::file_size(path, absent) < kPreamble || absent) return "";
    xlat::RomFile file(path);
    uint8_t head[kDigestAt + 20];
    file.read(0, head, sizeof head);
    if (std::memcmp(head, "NTRPAK", 7) != 0) return "";
    std::string text;
    for (size_t i = kDigestAt; i < sizeof head; i++) {
        text += "0123456789abcdef"[head[i] >> 4];
        text += "0123456789abcdef"[head[i] & 15];
    }
    return text;
}

}  // namespace phone
