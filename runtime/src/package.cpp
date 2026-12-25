// Mod packages (folders and .zip files), the raw DEFLATE decoder used for zipped entries,
// CRC-32 and BPS patches. See ntr/package.h.
#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <system_error>

#include <ntr/common.h>
#include <ntr/package.h>

namespace ntr {

namespace fs = std::filesystem;

namespace {

uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }

std::string to_lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](char ch) { return char(std::tolower(uint8_t(ch))); });
    return text;
}

// ---------------------------------------------------------------------------------------
// DEFLATE (RFC 1951). Prefix codes are decoded one bit at a time from canonical code
// counts; malformed input throws BadStream. Bytes are appended to the output as they are
// produced, so a failed stream leaves what was decoded before the error.

struct BadStream {};

// Canonical prefix code: how many codes have each bit length, and the symbols sorted by
// (length, symbol value).
struct PrefixCode {
    uint16_t per_length[16];
    uint16_t sorted[288];

    // Builds the code from one length per symbol (0 = unused). Returns the number of unused
    // code slots at length 15 (0: complete code, > 0: incomplete), or a negative number when
    // the lengths over-subscribe the code space (then `sorted` is left unfilled).
    int assign(const uint16_t* lengths, int symbols) {
        std::fill(std::begin(per_length), std::end(per_length), uint16_t(0));
        for (int s = 0; s < symbols; s++) per_length[lengths[s]]++;
        if (per_length[0] == symbols) return 0;  // no codes at all

        int free_slots = 1;
        for (int bits = 1; bits <= 15; bits++) {
            free_slots = free_slots * 2 - per_length[bits];
            if (free_slots < 0) return free_slots;
        }

        uint16_t next_slot[16];
        next_slot[1] = 0;
        for (int bits = 2; bits <= 15; bits++) next_slot[bits] = uint16_t(next_slot[bits - 1] + per_length[bits - 1]);
        for (int s = 0; s < symbols; s++) {
            if (lengths[s] != 0) sorted[next_slot[lengths[s]]++] = uint16_t(s);
        }
        return free_slots;
    }
};

constexpr uint16_t kLengthBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                      31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr uint8_t kLengthBits[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                     2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr uint16_t kDistanceBase[30] = {1,    2,    3,    4,    5,    7,    9,    13,    17,    25,
                                        33,   49,   65,   97,   129,  193,  257,  385,   513,   769,
                                        1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr uint8_t kDistanceBits[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                       6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
// Order in which a dynamic block lists the lengths of the code-length alphabet.
constexpr uint8_t kCodeLengthOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

class DeflateDecoder {
public:
    DeflateDecoder(const uint8_t* data, size_t size, std::vector<uint8_t>& sink, size_t max_size)
        : src_(data), src_size_(size), sink_(sink), start_size_(sink.size()), max_size_(max_size) {}

    void decode_all() {
        for (;;) {
            const bool final_block = take(1) != 0;
            const uint32_t kind = take(2);
            if (kind == 0) copy_stored_block();
            else if (kind == 1) decode_fixed_block();
            else if (kind == 2) decode_dynamic_block();
            else throw BadStream{};
            if (final_block) return;
        }
    }

private:
    // The next `count` bits (0..13), least significant first.
    uint32_t take(int count) {
        uint32_t acc = bit_acc_;
        while (bit_count_ < count) {
            if (src_pos_ >= src_size_) throw BadStream{};
            acc |= uint32_t(src_[src_pos_++]) << bit_count_;
            bit_count_ += 8;
        }
        bit_acc_ = acc >> count;
        bit_count_ -= count;
        return acc & ((1u << count) - 1);
    }

    uint32_t read_symbol(const PrefixCode& code) {
        int value = 0;     // bits read so far, first bit most significant
        int first = 0;     // first code of the current length
        int position = 0;  // index in `sorted` of that first code
        for (int bits = 1; bits <= 15; bits++) {
            value |= int(take(1));
            const int n = code.per_length[bits];
            if (value < first + n) return code.sorted[position + (value - first)];
            position += n;
            first = (first + n) * 2;
            value *= 2;
        }
        throw BadStream{};
    }

    void copy_stored_block() {
        bit_acc_ = 0;  // the rest of the current byte is padding
        bit_count_ = 0;
        if (src_size_ - src_pos_ < 4) throw BadStream{};
        const uint32_t length = le16(src_ + src_pos_);
        const uint32_t complement = le16(src_ + src_pos_ + 2);
        src_pos_ += 4;
        if ((length ^ complement) != 0xFFFF || length > src_size_ - src_pos_) throw BadStream{};
        if (length > max_size_ - (sink_.size() - start_size_)) throw BadStream{};
        sink_.insert(sink_.end(), src_ + src_pos_, src_ + src_pos_ + length);
        src_pos_ += length;
    }

    void inflate_block(const PrefixCode& literals, const PrefixCode& distances) {
        for (;;) {
            uint32_t symbol = read_symbol(literals);
            if (symbol < 256) {
                if (sink_.size() - start_size_ >= max_size_) throw BadStream{};
                sink_.push_back(uint8_t(symbol));
                continue;
            }
            if (symbol == 256) return;  // end of block
            symbol -= 257;
            if (symbol >= 29) throw BadStream{};
            const size_t length = kLengthBase[symbol] + take(kLengthBits[symbol]);
            const uint32_t dsym = read_symbol(distances);
            if (dsym >= 30) throw BadStream{};
            const size_t distance = kDistanceBase[dsym] + take(kDistanceBits[dsym]);
            const size_t produced = sink_.size() - start_size_;
            if (distance > produced || length > max_size_ - produced) throw BadStream{};
            // The match may overlap the bytes it produces: copy one byte at a time.
            size_t from = sink_.size() - distance;
            for (size_t k = 0; k < length; k++) sink_.push_back(sink_[from++]);
        }
    }

    void decode_fixed_block() {
        struct FixedCodes {
            PrefixCode literals, distances;
            FixedCodes() {
                uint16_t lengths[288];
                std::fill(lengths, lengths + 144, uint16_t(8));
                std::fill(lengths + 144, lengths + 256, uint16_t(9));
                std::fill(lengths + 256, lengths + 280, uint16_t(7));
                std::fill(lengths + 280, lengths + 288, uint16_t(8));
                literals.assign(lengths, 288);
                std::fill(lengths, lengths + 30, uint16_t(5));
                distances.assign(lengths, 30);
            }
        };
        static const FixedCodes fixed;
        inflate_block(fixed.literals, fixed.distances);
    }

    void decode_dynamic_block() {
        const int literal_count = int(take(5)) + 257;
        const int distance_count = int(take(5)) + 1;
        const int header_count = int(take(4)) + 4;
        if (literal_count > 286 || distance_count > 30) throw BadStream{};

        uint16_t header_lengths[19] = {};
        for (int k = 0; k < header_count; k++) header_lengths[kCodeLengthOrder[k]] = uint16_t(take(3));
        PrefixCode header_code;
        if (header_code.assign(header_lengths, 19) != 0) throw BadStream{};  // must be complete

        // Code lengths of both alphabets, as one run-length coded sequence.
        const int total = literal_count + distance_count;
        uint16_t lengths[286 + 30] = {};
        int filled = 0;
        while (filled < total) {
            const uint32_t symbol = read_symbol(header_code);
            if (symbol < 16) {
                lengths[filled++] = uint16_t(symbol);
                continue;
            }
            uint16_t value = 0;
            int run;
            if (symbol == 16) {  // repeat the previous length
                if (filled == 0) throw BadStream{};
                value = lengths[filled - 1];
                run = 3 + int(take(2));
            } else if (symbol == 17) {
                run = 3 + int(take(3));
            } else {
                run = 11 + int(take(7));
            }
            if (filled + run > total) throw BadStream{};
            for (int k = 0; k < run; k++) lengths[filled++] = value;
        }
        if (lengths[256] == 0) throw BadStream{};  // no end-of-block code

        // An incomplete code is only accepted when it has a single symbol.
        PrefixCode literals, distances;
        int unused = literals.assign(lengths, literal_count);
        if (unused < 0 || (unused > 0 && literal_count - literals.per_length[0] != 1)) throw BadStream{};
        unused = distances.assign(lengths + literal_count, distance_count);
        if (unused < 0 || (unused > 0 && distance_count - distances.per_length[0] != 1)) throw BadStream{};
        inflate_block(literals, distances);
    }

    const uint8_t* src_;
    size_t src_size_;
    size_t src_pos_ = 0;
    uint32_t bit_acc_ = 0;
    int bit_count_ = 0;
    std::vector<uint8_t>& sink_;
    size_t start_size_;
    size_t max_size_;
};

}  // namespace

bool inflate(const uint8_t* data, size_t size, std::vector<uint8_t>& out, size_t max_size) {
    DeflateDecoder decoder(data, size, out, max_size);
    try {
        decoder.decode_all();
    } catch (const BadStream&) {
        return false;
    }
    return true;
}

uint32_t crc32(const uint8_t* data, size_t size) { return crc32_bytes(data, size); }

// ---------------------------------------------------------------------------------------
// BPS: "BPS1", varint source size, target size, metadata size, metadata, actions, then
// three CRC-32s (source, target, and the patch up to that last CRC).

namespace {

constexpr size_t kBpsFooter = 12;

// Reads BPS numbers from patch[pos, limit).
struct BpsReader {
    const std::vector<uint8_t>& patch;
    size_t pos;
    size_t limit;

    // BPS varint: 7 bits per byte, the last byte has bit 7 set, and each continuation adds
    // one to the next digit. At most 8 bytes. `value` holds the partial sum on failure.
    bool number(uint64_t& value) {
        value = 0;
        uint64_t scale = 1;
        for (int digits = 0; digits < 8 && pos < limit; digits++, scale <<= 7) {
            const uint8_t byte = patch[pos++];
            value += uint64_t(byte & 0x7F) * scale;
            if (byte & 0x80) return true;
            value += scale << 7;
        }
        return false;
    }
};

// Checks the magic and reads the sizes, leaving the reader at the first action.
bool bps_read_header(BpsReader& reader, uint64_t& source_size, uint64_t& target_size) {
    const std::vector<uint8_t>& p = reader.patch;
    if (p.size() < 4 + 3 + kBpsFooter || std::memcmp(p.data(), "BPS1", 4) != 0) return false;
    reader.pos = 4;
    reader.limit = p.size() - kBpsFooter;
    uint64_t metadata = 0;
    if (!reader.number(source_size)) return false;
    if (!reader.number(target_size)) return false;
    if (!reader.number(metadata)) return false;
    if (metadata > reader.limit - reader.pos) return false;
    reader.pos += size_t(metadata);
    return true;
}

}  // namespace

bool bps_sizes(const std::vector<uint8_t>& patch, uint64_t& source_size, uint64_t& target_size) {
    BpsReader reader{patch, 0, 0};
    return bps_read_header(reader, source_size, target_size);
}

bool bps_apply(const std::vector<uint8_t>& p, const uint8_t* source, size_t source_size, std::vector<uint8_t>& out,
               std::string& error) {
    out.clear();
    BpsReader reader{p, 0, 0};
    uint64_t expected_source = 0, target_size = 0;
    if (!bps_read_header(reader, expected_source, target_size) || target_size > 0x10000000) {
        error = L("not a valid BPS patch");
        return false;
    }
    const size_t actions_end = reader.limit;
    const uint32_t crc_source = load32(&p[actions_end]);
    const uint32_t crc_target = load32(&p[actions_end + 4]);
    const uint32_t crc_patch = load32(&p[actions_end + 8]);
    if (crc32(p.data(), actions_end + 8) != crc_patch) {
        error = L("the patch is damaged (CRC)");
        return false;
    }
    if (expected_source != source_size || crc32(source, source_size) != crc_source) {
        error = L("the patch is for another version of that file (the original does not match)");
        return false;
    }

    out.reserve(size_t(target_size));
    uint64_t source_cursor = 0, target_cursor = 0;  // positions for SourceCopy / TargetCopy
    bool valid = true;
    while (valid && reader.pos < actions_end) {
        uint64_t command = 0;
        if (!reader.number(command)) break;
        const uint64_t length = (command >> 2) + 1;
        const size_t written = out.size();
        if (length > target_size - written) break;
        switch (command & 3) {
            case 0:  // SourceRead: the source bytes at the same offset
                if (written + length > source_size) {
                    valid = false;
                    break;
                }
                out.insert(out.end(), source + written, source + written + length);
                break;
            case 1:  // TargetRead: bytes from the patch
                if (length > actions_end - reader.pos) {
                    valid = false;
                    break;
                }
                out.insert(out.end(), p.begin() + std::ptrdiff_t(reader.pos),
                           p.begin() + std::ptrdiff_t(reader.pos + length));
                reader.pos += size_t(length);
                break;
            default: {  // SourceCopy / TargetCopy, from a signed relative offset
                uint64_t delta = 0;
                if (!reader.number(delta)) {
                    valid = false;
                    break;
                }
                const bool from_source = (command & 3) == 2;
                uint64_t& cursor = from_source ? source_cursor : target_cursor;
                if (delta & 1) cursor -= delta >> 1;
                else cursor += delta >> 1;
                if (from_source) {
                    if (cursor > source_size || length > source_size - cursor) {
                        valid = false;
                        break;
                    }
                    out.insert(out.end(), source + cursor, source + cursor + length);
                } else {
                    if (cursor >= out.size()) {
                        valid = false;
                        break;
                    }
                    // May read bytes this same action writes.
                    for (uint64_t k = 0; k < length; k++) out.push_back(out[size_t(cursor + k)]);
                }
                cursor += length;
                break;
            }
        }
    }
    if (reader.pos != actions_end || out.size() != target_size || crc32(out.data(), out.size()) != crc_target) {
        error = L("the patch is damaged");
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------
// ModPackage

namespace {

constexpr uint32_t kZipEndRecord = 0x06054B50;
constexpr uint32_t kZipCentralHeader = 0x02014B50;
constexpr uint32_t kZipLocalHeader = 0x04034B50;
constexpr uint64_t kZipEndSize = 22, kZipCentralSize = 46, kZipLocalSize = 30;

// The one folder at the top of the zip with a mod.ini or a module.json ("name/"), or "": what sits
// beside it (a readme, the __MACOSX folder a Mac adds) is not the mod's. The launcher does the same.
std::string mod_top_folder(const std::vector<ModPackage::Entry>& entries) {
    std::string found;
    for (const ModPackage::Entry& e : entries) {
        const size_t slash = e.path.find('/');
        if (slash == std::string::npos) continue;
        const std::string name = to_lower(e.path.substr(slash + 1));
        const std::string folder = e.path.substr(0, slash + 1);
        if ((name != "mod.ini" && name != "module.json") || folder == "__MACOSX/" || folder == found) continue;
        if (!found.empty()) return "";  // several mods
        found = folder;
    }
    return found;
}

// The folder every file of the zip sits in ("name/"), or "" when there is no such folder.
std::string common_top_folder(const std::vector<ModPackage::Entry>& entries) {
    std::string shared;
    for (size_t k = 0; k < entries.size(); k++) {
        const std::string& path = entries[k].path;
        const size_t slash = path.find('/');
        if (slash == std::string::npos) return "";
        if (k == 0) shared = path.substr(0, slash + 1);
        else if (path.compare(0, slash + 1, shared) != 0) return "";
    }
    return shared;
}

}  // namespace

ModPackage::~ModPackage() {
    if (zip_) unmap_file(zip_, zip_size_);
    for (const auto& region : mapped_) unmap_file(region.first, region.second);
}

const ModPackage::Entry* ModPackage::find(const std::string& path) const {
    const std::string key = to_lower(path);
    auto hit = std::find_if(entries_.begin(), entries_.end(),
                            [&](const Entry& e) { return to_lower(e.path) == key; });
    return hit == entries_.end() ? nullptr : &*hit;
}

bool ModPackage::open(const std::string& path, std::string& error) {
    std::error_code ec;
    const fs::path root = fs_path(path);
    if (!fs::is_directory(root, ec)) return open_zip(path, error);

    fs::recursive_directory_iterator walk(root, ec);
    const fs::recursive_directory_iterator done;
    while (!ec && walk != done) {
        const fs::directory_entry& item = *walk;
        const bool sym = item.is_symlink(ec);
        if (sym || item.is_regular_file(ec)) {
            const std::u8string relative = item.path().lexically_relative(root).generic_u8string();
            Entry e;
            e.path = std::string(relative.begin(), relative.end());
            e.size = sym ? 0 : item.file_size(ec);
            e.stamp = sym ? 0 : uint64_t(item.last_write_time(ec).time_since_epoch().count());
            e.file = utf8_string(item.path());
            e.is_symlink = sym;
            entries_.push_back(std::move(e));
        }
        walk.increment(ec);
    }
    if (ec) {
        error = L("could not read the folder (") + ec.message() + ")";
        return false;
    }
    return true;
}

bool ModPackage::open_zip(const std::string& path, std::string& error) {
    zip_ = map_file(path, zip_size_);
    if (!zip_) {
        error = L("could not open the file");
        return false;
    }

    // The end-of-central-directory record: the last 22 bytes, unless a comment of up to
    // 64 KiB follows it. Searched backwards from the end.
    const uint8_t* end_record = nullptr;
    const uint64_t farthest = std::min<uint64_t>(zip_size_, kZipEndSize + 0xFFFF);
    for (uint64_t from_end = kZipEndSize; from_end <= farthest; from_end++) {
        const uint8_t* candidate = zip_ + zip_size_ - from_end;
        if (load32(candidate) == kZipEndRecord && kZipEndSize + le16(candidate + 20) == from_end) {
            end_record = candidate;
            break;
        }
    }
    if (!end_record) {
        error = L("not a valid .zip");
        return false;
    }
    const uint32_t entry_count = le16(end_record + 10);
    const uint32_t directory_size = load32(end_record + 12);
    const uint32_t directory_offset = load32(end_record + 16);
    if (entry_count == 0xFFFF || directory_offset == 0xFFFFFFFF ||
        uint64_t(directory_offset) + directory_size > zip_size_) {
        error = L("unsupported .zip format (zip64) or damaged file");
        return false;
    }

    const auto damaged = [&](const std::string& name) {
        error = L("the .zip is damaged (") + name + ")";
        return false;
    };
    std::vector<Entry> files;
    uint64_t at = directory_offset;  // offset of the next central directory header
    const uint64_t directory_end = uint64_t(directory_offset) + directory_size;
    for (uint32_t index = 0; index < entry_count; index++) {
        if (kZipCentralSize > directory_end - at || load32(zip_ + at) != kZipCentralHeader) {
            error = L("the .zip is damaged");
            return false;
        }
        const uint8_t* header = zip_ + at;
        const uint16_t flags = le16(header + 8);
        const uint16_t name_size = le16(header + 28);
        const uint16_t extra_size = le16(header + 30);
        const uint16_t comment_size = le16(header + 32);
        const uint64_t record_size = kZipCentralSize + uint64_t(name_size) + extra_size + comment_size;
        if (record_size > directory_end - at) {
            error = L("the .zip is damaged");
            return false;
        }
        Entry e;
        e.path.assign(reinterpret_cast<const char*>(header + kZipCentralSize), name_size);
        e.method = le16(header + 10);
        e.crc = load32(header + 16);
        e.stamp = e.crc;
        e.packed = load32(header + 20);
        e.size = load32(header + 24);
        const uint32_t ext_attr = load32(header + 38);
        e.is_symlink = (((ext_attr >> 16) & 0xF000u) == 0xA000u);
        const uint64_t local = load32(header + 42);
        at += record_size;

        std::replace(e.path.begin(), e.path.end(), '\\', '/');
        if (e.path.empty() || e.path.back() == '/') continue;  // folder entry
        if (flags & 1) {
            error = L("the .zip has a password (") + e.path + ")";
            return false;
        }
        if (local > zip_size_ || kZipLocalSize > zip_size_ - local || load32(zip_ + local) != kZipLocalHeader)
            return damaged(e.path);
        const uint64_t local_header_len = kZipLocalSize + uint64_t(le16(zip_ + local + 26)) + le16(zip_ + local + 28);
        if (local_header_len > zip_size_ - local) return damaged(e.path);
        e.offset = local + local_header_len;
        if (e.offset > zip_size_ || e.packed > zip_size_ - e.offset) return damaged(e.path);
        if (e.method == 0 && e.packed != e.size) return damaged(e.path);
        files.push_back(std::move(e));
    }

    // What it holds once unpacked, before anything is unpacked (the launcher has the same limit).
    uint64_t unpacked = 0;
    for (const Entry& e : files) unpacked += e.size;
    if (unpacked > kMaxZipContents) {
        error = L("the .zip holds too much (over 2 GB unpacked)");
        return false;
    }

    // The mod's root: the top of the zip when mod.ini or module.json is there, otherwise the
    // one folder that has it, or that all files are in (if there is one).
    const bool ini_at_top = std::any_of(files.begin(), files.end(), [](const Entry& e) {
        const std::string lower = to_lower(e.path);
        return lower == "mod.ini" || lower == "module.json";
    });
    std::string root = ini_at_top ? std::string() : mod_top_folder(files);
    if (!ini_at_top && root.empty()) root = common_top_folder(files);
    for (Entry& e : files) {
        if (e.path.compare(0, root.size(), root) != 0) continue;
        e.path.erase(0, root.size());
        entries_.push_back(std::move(e));
    }
    return true;
}

const uint8_t* ModPackage::direct(const Entry& e) const {
    if (zip_) {
        if (e.method != 0 || e.packed != e.size || e.offset > zip_size_ || e.packed > zip_size_ - e.offset)
            return nullptr;
        return zip_ + e.offset;
    }
    uint64_t mapped_size = 0;
    const uint8_t* bytes = map_file(e.file, mapped_size);
    if (!bytes) return nullptr;
    mapped_.emplace_back(bytes, mapped_size);  // unmapped with the package
    return mapped_size == e.size ? bytes : nullptr;
}

bool ModPackage::read(const Entry& e, std::vector<uint8_t>& out, std::string& error) const {
    out.clear();
    if (!zip_) {
        FILE* file = open_file(fs_path(e.file), "rb");
        bool ok = file != nullptr;
        if (ok) {
            out.resize(e.size);
            ok = std::fread(out.data(), 1, out.size(), file) == out.size();
            std::fclose(file);
        }
        if (!ok) error = L("could not read ") + e.path;
        return ok;
    }

    if (e.offset > zip_size_ || e.packed > zip_size_ - e.offset) {
        error = e.path + L(" is damaged in the .zip");
        return false;
    }
    const uint8_t* stored = zip_ + e.offset;
    constexpr uint64_t kMaxInflateSize = uint64_t(512) << 20;
    switch (e.method) {
        case 0:
            if (e.packed != e.size) {
                error = e.path + L(" is damaged in the .zip");
                return false;
            }
            out.assign(stored, stored + e.packed);
            break;
        case 8:
            if (e.size > kMaxInflateSize) {
                error = e.path + L(" is damaged in the .zip");
                return false;
            }
            out.reserve(size_t(std::min<uint64_t>(e.size, uint64_t(16) << 20)));
            if (!inflate(stored, size_t(e.packed), out, size_t(e.size))) {
                error = e.path + L(" is damaged in the .zip");
                return false;
            }
            break;
        default:
            error = e.path + L(": unsupported .zip compression (use \"Deflate\" or none)");
            return false;
    }
    if (out.size() != e.size || crc32(out.data(), out.size()) != e.crc) {
        error = e.path + L(" is damaged in the .zip (CRC)");
        return false;
    }
    return true;
}

}  // namespace ntr
