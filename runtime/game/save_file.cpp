#include "../game/save_file.h"

#include <algorithm>
#include <bitset>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>

#include <ntr/common.h>
#include <ntr/json.h>

#include "../game/letters.h"

namespace ntr::game {

namespace {

// Where the game keeps its checksums (docs/modding/IE1-SAVE.md, the same in both games).
constexpr uint32_t kHeaderCrc = 0x00, kHeaderEnd = 0x40;
constexpr uint32_t kSummaryCrc = 0x40, kSummaryEnd = 0xC0;
constexpr uint32_t kDataCrc = 0x44;
constexpr uint32_t kDataSize = 0x4C;
constexpr uint32_t kReplayCrc = 0x8C;
constexpr uint32_t kUsed = 0x24;

constexpr size_t kLineWidth = 110;   // of the file's text
constexpr size_t kUnreadChunk = 48;  // bytes a line of "unread" holds at most
constexpr size_t kZeroGap = 8;       // that many 0 in a row are left out of "unread"
constexpr size_t kFillRun = 32;      // that many equal bytes in a row are written as a fill

using Covered = std::bitset<kImageSize>;

std::string hex_number(uint32_t v, int digits) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%0*X", digits, unsigned(v));
    return text;
}

std::string hex_bytes(const uint8_t* p, size_t n) {
    static const char* const kDigits = "0123456789abcdef";
    std::string out;
    out.reserve(n * 2);
    for (size_t k = 0; k < n; k++) {
        out.push_back(kDigits[p[k] >> 4]);
        out.push_back(kDigits[p[k] & 15]);
    }
    return out;
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool parse_hex_bytes(const std::string& text, std::vector<uint8_t>& out) {
    if (text.size() % 2) return false;
    for (size_t k = 0; k < text.size(); k += 2) {
        const int hi = hex_digit(text[k]), lo = hex_digit(text[k + 1]);
        if (hi < 0 || lo < 0) return false;
        out.push_back(uint8_t(hi << 4 | lo));
    }
    return true;
}

bool parse_hex_number(const Json& value, uint32_t& out) {
    const std::string& text = value.as_string();
    if (text.size() < 3 || text.size() > 10 || text[0] != '0' || text[1] != 'x') return false;
    out = 0;
    for (size_t k = 2; k < text.size(); k++) {
        const int d = hex_digit(text[k]);
        if (d < 0) return false;
        out = out << 4 | uint32_t(d);
    }
    return true;
}

// A whole number in [lo, hi].
bool whole(const Json& value, double lo, double hi, int64_t& out) {
    if (value.type() != Json::Type::Number) return false;
    const double n = value.as_number();
    if (!(n >= lo && n <= hi)) return false;
    out = int64_t(n);
    return double(out) == n;
}

// An index written as an object's key: "12".
bool parse_index(const std::string& text, uint32_t count, uint32_t& out) {
    if (text.empty() || text.size() > 6 || (text.size() > 1 && text[0] == '0')) return false;
    out = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
        out = out * 10 + uint32_t(c - '0');
    }
    return out < count;
}

// --- text -----------------------------------------------------------------------------

// The letters up to the first 0, false when a byte is not one of them.
bool read_letters(const uint8_t* p, size_t n, std::string& out, size_t& length) {
    bool all = true;
    for (length = 0; length < n && p[length]; length++) {
        const uint8_t c = p[length];
        const char* letter = c >= 0xA1 && c <= 0xDF ? kLetters[c - 0xA1] : nullptr;
        if (c >= 0x20 && c < 0x7F) out.push_back(char(c));
        else if (letter) out += letter;
        else {
            out.push_back('?');
            all = false;
        }
    }
    return all;
}

// "Raimon", or {"text", "bytes"} when a letter is not one of the game's. What an older, longer text
// left after the 0 is not part of it (it goes under "unread"): `length` is the letters'.
Json text_value(const uint8_t* p, size_t n, size_t& length) {
    std::string letters;
    if (read_letters(p, n, letters, length)) return Json(letters);
    Json both = Json::object();
    both.set("text", letters);
    both.set("bytes", hex_bytes(p, length));
    return both;
}

bool write_text(const Json& value, uint8_t* p, size_t n) {
    std::vector<uint8_t> bytes;
    if (value.is_object()) {
        if (!value.get("bytes").is_string() || !parse_hex_bytes(value.get("bytes").as_string(), bytes)) return false;
    } else {
        if (!value.is_string()) return false;
        const std::string& text = value.as_string();
        for (size_t k = 0; k < text.size();) {
            const uint8_t c = uint8_t(text[k]);
            if (c >= 0x20 && c < 0x7F) {
                bytes.push_back(c);
                k++;
                continue;
            }
            size_t length = 0;
            for (size_t l = 0; l < std::size(kLetters) && !length; l++) {
                const size_t size = kLetters[l] ? std::strlen(kLetters[l]) : 0;
                if (size && text.compare(k, size, kLetters[l]) == 0) {
                    bytes.push_back(uint8_t(0xA1 + l));
                    length = size;
                }
            }
            if (!length) return false;
            k += length;
        }
    }
    if (bytes.size() > n) return false;
    std::copy(bytes.begin(), bytes.end(), p);
    if (bytes.size() < n) p[bytes.size()] = 0;
    return true;
}

// --- one field ------------------------------------------------------------------------

uint32_t load(const uint8_t* p, size_t size) {
    uint32_t v = 0;
    for (size_t k = 0; k < size; k++) v |= uint32_t(p[k]) << (8 * k);
    return v;
}

void store(uint8_t* p, size_t size, uint32_t v) {
    for (size_t k = 0; k < size; k++) p[k] = uint8_t(v >> (8 * k));
}

double scalar(const uint8_t* p, Type type) {
    const uint32_t v = load(p, element_size(type));
    switch (type) {
        case Type::I8: return int8_t(v);
        case Type::I16: return int16_t(v);
        case Type::I32: return int32_t(v);
        default: return v;
    }
}

bool write_scalar(const Json& value, Type type, uint8_t* p) {
    const size_t size = element_size(type);
    const double span = double(uint64_t(1) << (8 * size));
    const bool is_signed = type == Type::I8 || type == Type::I16 || type == Type::I32;
    int64_t n = 0;
    if (!whole(value, is_signed ? -span / 2 : 0, is_signed ? span / 2 - 1 : span - 1, n)) return false;
    store(p, size, uint32_t(n));
    return true;
}

bool is_list(Type type) { return type == Type::Counts || type == Type::Words; }

bool any_covered(const Covered& covered, size_t at, size_t size) {
    for (size_t k = at; k < at + size; k++) {
        if (covered[k]) return true;
    }
    return false;
}

void cover(Covered& covered, size_t at, size_t size) {
    for (size_t k = at; k < at + size; k++) covered.set(k);
}

Json read_record(const Image& image, const Record& record, size_t at, Covered& covered, bool& any);

// The value of a field at `at` in the image; its bytes are marked as covered.
Json read_field(const Image& image, const Field& f, size_t at, Covered& covered) {
    const uint8_t* p = image.data() + at;
    const size_t size = field_size(f);
    switch (f.type) {
        case Type::Text: {
            size_t length = 0;
            Json text = text_value(p, size, length);
            cover(covered, at, std::min(size, length + 1));
            return text;
        }
        case Type::Flags: {
            cover(covered, at, size);
            Json bits = Json::array();
            for (uint32_t k = 0; k < f.count; k++) {
                if (p[k / 8] >> (k & 7) & 1) bits.push(int(k));
            }
            return bits;
        }
        case Type::Counts:
        case Type::Words: {
            const size_t each = element_size(f.type);
            Json list = Json::object();
            for (uint32_t k = 0; k < f.count; k++) {
                if (any_covered(covered, at + k * each, each)) continue;
                cover(covered, at + k * each, each);
                const uint32_t v = load(p + k * each, each);
                if (v) list.set(std::to_string(k), double(v));
            }
            return list;
        }
        case Type::Record: {
            bool any = false;
            if (f.count == 1) return read_record(image, *f.record, at, covered, any);
            Json list = Json::array();
            for (uint32_t k = 0; k < f.count; k++) {
                any = false;
                Json one = read_record(image, *f.record, at + k * f.record->size, covered, any);
                if (!any) continue;
                Json entry = Json::object();
                entry.set("slot", int(k));
                for (const auto& [name, value] : one.members()) entry.set(name, value);
                list.push(std::move(entry));
            }
            return list;
        }
        default: {
            cover(covered, at, size);
            const size_t each = element_size(f.type);
            if (f.count == 1) return Json(scalar(p, f.type));
            Json list = Json::array();
            for (uint32_t k = 0; k < f.count; k++) list.push(scalar(p + k * each, f.type));
            return list;
        }
    }
}

Json read_record(const Image& image, const Record& record, size_t at, Covered& covered, bool& any) {
    Json out = Json::object();
    for (size_t k = 0; k < record.field_count; k++) {
        const Field& f = record.fields[k];
        out.set(f.path, read_field(image, f, at + f.at, covered));
        const uint8_t* p = image.data() + at + f.at;
        any = any || std::any_of(p, p + field_size(f), [](uint8_t b) { return b != 0; });
    }
    return out;
}

bool write_record(const Json& value, const Record& record, Image& image, size_t at, bool slotted, std::string& error);

bool write_field(const Json& value, const Field& f, Image& image, size_t at, std::string& error) {
    uint8_t* p = image.data() + at;
    const auto bad = [&] {
        if (error.empty()) error = std::string("wrong value for ") + f.path;
        return false;
    };
    switch (f.type) {
        case Type::Text: return write_text(value, p, f.count) || bad();
        case Type::Flags: {
            if (!value.is_array()) return bad();
            std::fill(p, p + f.count / 8, uint8_t(0));
            for (const Json& bit : value.items()) {
                int64_t k = 0;
                if (!whole(bit, 0, double(f.count) - 1, k)) return bad();
                p[k / 8] |= uint8_t(1 << (k & 7));
            }
            return true;
        }
        case Type::Counts:
        case Type::Words: {
            if (!value.is_object()) return bad();
            const size_t each = element_size(f.type);
            for (const auto& [key, v] : value.members()) {
                uint32_t k = 0;
                if (!parse_index(key, f.count, k)) return bad();
                if (!write_scalar(v, f.type == Type::Counts ? Type::U8 : Type::U32, p + k * each)) return bad();
            }
            return true;
        }
        case Type::Record: {
            if (f.count == 1) return write_record(value, *f.record, image, at, false, error) || bad();
            if (!value.is_array()) return bad();
            std::set<int64_t> seen;
            for (const Json& entry : value.items()) {
                int64_t slot = 0;
                if (!whole(entry.get("slot"), 0, double(f.count) - 1, slot) || !seen.insert(slot).second) return bad();
                if (!write_record(entry, *f.record, image, at + size_t(slot) * f.record->size, true, error)) return bad();
            }
            return true;
        }
        default: {
            const size_t each = element_size(f.type);
            if (f.count == 1) return write_scalar(value, f.type, p) || bad();
            if (!value.is_array() || value.items().size() != f.count) return bad();
            for (uint32_t k = 0; k < f.count; k++) {
                if (!write_scalar(value.items()[k], f.type, p + k * each)) return bad();
            }
            return true;
        }
    }
}

bool write_record(const Json& value, const Record& record, Image& image, size_t at, bool slotted, std::string& error) {
    if (!value.is_object()) return false;
    for (const auto& [name, member] : value.members()) {
        if (slotted && name == "slot") continue;
        const Field* f = find_field(record, name);
        if (!f) {
            error = std::string("unknown field ") + record.name + "." + name;
            return false;
        }
        if (!write_field(member, *f, image, at + f->at, error)) return false;
    }
    return true;
}

// --- the state: fields in nested objects, "profile.money" -> state.profile.money ----------

void set_path(Json& root, const std::string& path, Json value) {
    const size_t dot = path.find('.');
    if (dot == std::string::npos) {
        root.set(path, std::move(value));
        return;
    }
    const std::string head = path.substr(0, dot);
    Json group = root.get(head).is_object() ? root.get(head) : Json::object();
    set_path(group, path.substr(dot + 1), std::move(value));
    root.set(head, std::move(group));
}

bool write_state(const Json& node, const std::string& prefix, const SaveLayout& layout, Image& image,
                 std::string& error) {
    for (const auto& [name, value] : node.members()) {
        const std::string path = prefix + name;
        // The lists that skip what a field covers come after those fields in the layout, and only
        // hold the other elements: the order here does not matter.
        if (const Field* f = find_field(layout, path)) {
            if (!write_field(value, *f, image, f->at, error)) return false;
            continue;
        }
        const std::string inside = path + ".";
        bool group = false;
        for (size_t k = 0; k < layout.field_count && !group; k++) {
            group = std::strncmp(layout.fields[k].path, inside.c_str(), inside.size()) == 0;
        }
        if (!group || !value.is_object()) {
            error = "unknown field " + path;
            return false;
        }
        if (!write_state(value, inside, layout, image, error)) return false;
    }
    return true;
}

// --- what no field covers ---------------------------------------------------------------

const char* block_name(const SaveLayout* layout, size_t at) {
    for (size_t k = 0; layout && k < layout->block_count; k++) {
        const Block& b = layout->blocks[k];
        if (at >= b.at && at < b.at + b.size) return b.name;
    }
    return "";
}

Json unread_list(const Image& image, const Covered& covered, const SaveLayout* layout) {
    Json list = Json::array();
    const auto entry = [&](size_t at) {
        Json e = Json::object();
        e.set("at", hex_number(uint32_t(at), 4));
        if (const char* in = block_name(layout, at); *in) e.set("in", in);
        return e;
    };
    size_t k = 0;
    while (k < image.size()) {
        if (covered[k] || image[k] == 0) {
            k++;
            continue;
        }
        size_t same = k;
        while (same < image.size() && !covered[same] && image[same] == image[k]) same++;
        if (same - k >= kFillRun) {
            Json e = entry(k);
            e.set("fill", int(image[k]));
            e.set("count", int(same - k));
            list.push(std::move(e));
            k = same;
            continue;
        }
        size_t end = k, zeros = 0;  // [k, end): up to the last byte that is not 0
        for (size_t j = k; j < image.size() && !covered[j] && j - k < kUnreadChunk && zeros < kZeroGap; j++) {
            if (image[j]) {
                end = j + 1;
                zeros = 0;
            } else {
                zeros++;
            }
        }
        Json e = entry(k);
        e.set("bytes", hex_bytes(image.data() + k, end - k));
        list.push(std::move(e));
        k = end;
    }
    return list;
}

bool write_unread(const Json& list, Image& image, std::string& error) {
    if (!list.is_array()) {
        error = "no list of unread bytes";
        return false;
    }
    for (const Json& e : list.items()) {
        uint32_t at = 0;
        std::vector<uint8_t> bytes;
        int64_t fill = 0, count = 0;
        bool ok = parse_hex_number(e.get("at"), at);
        if (e.get("bytes").is_string()) ok = ok && parse_hex_bytes(e.get("bytes").as_string(), bytes);
        else if (whole(e.get("fill"), 0, 255, fill) && whole(e.get("count"), 1, double(kImageSize), count)) {
            bytes.assign(size_t(count), uint8_t(fill));
        } else {
            ok = false;
        }
        if (!ok || at > image.size() || bytes.size() > image.size() - at) {
            error = "wrong unread bytes at " + e.get("at").as_string();
            return false;
        }
        std::copy(bytes.begin(), bytes.end(), image.begin() + at);
    }
    return true;
}

// --- the game's checksums ---------------------------------------------------------------

struct Checksum {
    const char* name;
    uint32_t at, start, end;
};

// In the order they are computed: a later one covers the ones before.
std::vector<Checksum> checksums(const SaveLayout& layout, bool replay) {
    std::vector<Checksum> list = {{"data", kDataCrc, kSummaryEnd, layout.data_end},
                                  {"summary", kSummaryCrc, kSummaryCrc + 4, kSummaryEnd},
                                  {"header", kHeaderCrc, kHeaderCrc + 4, kHeaderEnd}};
    if (replay) list.insert(list.begin(), {"replay", kReplayCrc, layout.data_end, layout.data_end + layout.replay_size});
    return list;
}

uint32_t compute(const Image& image, const Checksum& c) { return crc32_bytes(image.data() + c.start, c.end - c.start); }

// --- the file's text --------------------------------------------------------------------

std::string one_line(const Json& value) {
    const std::string compact = json_write_compact(value);
    std::string out;
    bool quoted = false;
    for (size_t k = 0; k < compact.size(); k++) {
        const char c = compact[k];
        out.push_back(c);
        if (c == '\\' && quoted && k + 1 < compact.size()) out.push_back(compact[++k]);
        else if (c == '"') quoted = !quoted;
        else if (!quoted && (c == ',' || c == ':')) out.push_back(' ');
    }
    return out;
}

// Indented JSON where what fits on a line stays on one, and long lists of numbers are packed.
void write_pretty(const Json& value, size_t indent, std::string& out) {
    const std::string line = one_line(value);
    const bool open = value.is_object() && indent == 0;
    if (!open && indent + line.size() <= kLineWidth) {
        out += line;
        return;
    }
    const std::string pad(indent + 2, ' '), end_pad(indent, ' ');
    if (value.is_array()) {
        const bool plain = std::none_of(value.items().begin(), value.items().end(),
                                        [](const Json& v) { return v.is_object() || v.is_array(); });
        out += "[\n" + pad;
        size_t column = pad.size();
        for (size_t k = 0; k < value.items().size(); k++) {
            std::string item;
            write_pretty(value.items()[k], indent + 2, item);
            if (k) {
                out.push_back(',');
                if (!plain || column + item.size() + 2 > kLineWidth) {
                    out += "\n" + pad;
                    column = pad.size();
                } else {
                    out.push_back(' ');
                    column += 2;
                }
            }
            out += item;
            column += item.size();
        }
        out += "\n" + end_pad + "]";
        return;
    }
    if (value.is_object()) {
        out += "{\n";
        for (size_t k = 0; k < value.members().size(); k++) {
            const auto& [name, member] = value.members()[k];
            out += pad + json_write_compact(Json(name)) + ": ";
            write_pretty(member, indent + 2, out);
            out += k + 1 < value.members().size() ? ",\n" : "\n";
        }
        out += end_pad + "}";
        return;
    }
    out += line;
}

// Brings the document of an older version to this one. There is none before 1.
bool upgrade(Json& document, int version, std::string& error) {
    (void)document;
    if (version >= 1) return true;
    error = "unknown version";
    return false;
}

}  // namespace

uint32_t image_checksum(const Image& image) { return crc32_bytes(image.data(), image.size()); }

const SaveLayout* image_layout(const Image& image) {
    if (image.size() != kImageSize || image[kUsed] == 0) return nullptr;
    const std::string_view magic(reinterpret_cast<const char*>(image.data()) + 4, 14);
    const Cartridge* cartridge = find_cartridge({reinterpret_cast<const char*>(image.data()) + 0x14, 4});
    if (!cartridge) return nullptr;
    const std::string_view expected = std::string_view(cartridge->layout->id) == "ie1" ? "INAZUMA_11_EU" : "INAZUMA2_12_EU";
    if (magic.substr(0, expected.size()) != expected) return nullptr;
    if (load32(&image[kDataSize]) != cartridge->layout->data_end - kSummaryCrc) return nullptr;
    return cartridge->layout;
}

void fix_checksums(Image& image, const SaveLayout& layout) {
    for (const Checksum& c : checksums(layout, load32(&image[kReplayCrc]) != 0)) store32(&image[c.at], compute(image, c));
}

Health image_health(const Image& image) {
    if (image.size() != kImageSize) return Health::Broken;
    if (std::all_of(image.begin(), image.end(), [](uint8_t b) { return b == 0xFF; })) return Health::Good;
    const Cartridge* cartridge = find_cartridge({reinterpret_cast<const char*>(image.data()) + 0x14, 4});
    if (!cartridge) return Health::Unknown;
    const std::vector<Checksum> all = checksums(*cartridge->layout, false);
    if (load32(&image[kHeaderCrc]) != compute(image, all.back())) return Health::Broken;
    if (image[kUsed] == 0) return Health::Good;  // nothing saved yet
    const SaveLayout* layout = image_layout(image);
    if (!layout) return Health::Broken;
    for (const Checksum& c : checksums(*layout, load32(&image[kReplayCrc]) != 0)) {
        if (load32(&image[c.at]) != compute(image, c)) return Health::Broken;
    }
    return Health::Good;
}

bool image_usable(const Image& image) {
    const Health health = image_health(image);
    if (health != Health::Broken) return true;
    if (image.size() != kImageSize) return false;
    const uint32_t end = kSummaryCrc + load32(&image[kDataSize]);
    return end > kSummaryEnd && end <= kImageSize &&
           load32(&image[kHeaderCrc]) == crc32_bytes(&image[kHeaderCrc + 4], kHeaderEnd - kHeaderCrc - 4) &&
           load32(&image[kSummaryCrc]) == crc32_bytes(&image[kSummaryCrc + 4], kSummaryEnd - kSummaryCrc - 4) &&
           load32(&image[kDataCrc]) == crc32_bytes(&image[kSummaryEnd], end - kSummaryEnd);
}

bool image_blank(const Image& image) {
    if (image.size() != kImageSize) return false;
    const auto all = [&](size_t from, uint8_t value) {
        return std::all_of(image.begin() + std::ptrdiff_t(from), image.end(), [value](uint8_t b) { return b == value; });
    };
    if (all(0, 0xFF)) return true;
    return image_health(image) == Health::Good && image[kUsed] == 0 && (all(kHeaderEnd, 0xFF) || all(kHeaderEnd, 0));
}

std::string encode(const Image& image, const SaveInfo& info) {
    Json root = Json::object();
    root.set("format", "ie-recomp-save");
    root.set("version", kFormatVersion);
    const SaveLayout* layout = image_layout(image);
    root.set("layout", layout ? layout->id : "none");
    if (const Cartridge* c = image.size() >= 0x18 ? find_cartridge({reinterpret_cast<const char*>(image.data()) + 0x14, 4})
                                                 : nullptr) {
        root.set("cartridge", c->code);
    }
    if (!info.saved_at.empty()) root.set("saved_at", info.saved_at);
    if (!info.saved_by.empty()) root.set("saved_by", info.saved_by);
    if (!info.engine.empty()) root.set("engine", info.engine);
    root.set("checksum", hex_number(image_checksum(image), 8));

    Covered covered;
    if (layout) {
        const bool replay = load32(&image[kReplayCrc]) != 0;
        Json wrong = Json::object();
        cover(covered, kReplayCrc, 4);
        for (const Checksum& c : checksums(*layout, replay)) {
            const uint32_t stored = load32(&image[c.at]);
            if (stored != compute(image, c)) wrong.set(c.name, hex_number(stored, 8));
            cover(covered, c.at, 4);
        }
        root.set("replay", replay);
        if (!wrong.members().empty()) root.set("wrong_checksums", wrong);
        Json state = Json::object();
        for (size_t k = 0; k < layout->field_count; k++) {
            const Field& f = layout->fields[k];
            Json value = read_field(image, f, f.at, covered);
            if (is_list(f.type) && value.members().empty()) continue;
            set_path(state, f.path, std::move(value));
        }
        root.set("state", state);
    }
    root.set("unread", unread_list(image, covered, layout));
    std::string out;
    write_pretty(root, 0, out);
    out.push_back('\n');
    return out;
}

namespace {

// The image a document describes, its own checksum not looked at.
bool compose(const Json& root, bool keep_wrong, Image& image, std::string& error) {
    image.assign(kImageSize, 0);
    if (!write_unread(root.get("unread"), image, error)) return false;
    const std::string& id = root.get("layout").as_string();
    if (id == "none") return true;
    const SaveLayout* layout = find_layout(id);
    if (!layout) {
        error = "unknown layout " + id;
        return false;
    }
    if (!root.get("state").is_object()) {
        error = "no state";
        return false;
    }
    if (!write_state(root.get("state"), "", *layout, image, error)) return false;
    const Json& wrong = root.get("wrong_checksums");
    for (const Checksum& c : checksums(*layout, root.get("replay").as_bool())) {
        uint32_t value = compute(image, c);
        if (keep_wrong && !wrong.get(c.name).is_null() && !parse_hex_number(wrong.get(c.name), value)) {
            error = std::string("wrong checksum of ") + c.name;
            return false;
        }
        store32(&image[c.at], value);
    }
    return true;
}

// The document of a file, brought to this version's structure.
DecodeStatus open_document(const std::string& text, Json& root, std::string& error) {
    if (!json_parse(text, root, error)) return DecodeStatus::Damaged;
    if (root.get("format").as_string() != "ie-recomp-save") {
        error = "not a save of IE Recomp";
        return DecodeStatus::Damaged;
    }
    int64_t version = 0;
    if (!whole(root.get("version"), 0, 1e6, version)) {
        error = "no version";
        return DecodeStatus::Damaged;
    }
    if (version > kFormatVersion) {
        error = "version " + std::to_string(version) + " is newer than this engine's (" + std::to_string(kFormatVersion) + ")";
        return DecodeStatus::Newer;
    }
    return upgrade(root, int(version), error) ? DecodeStatus::Ok : DecodeStatus::Damaged;
}

SaveInfo document_info(const Json& root) {
    return {root.get("saved_at").as_string(), root.get("saved_by").as_string(), root.get("engine").as_string()};
}

}  // namespace

Decoded decode(const std::string& text) {
    Decoded out;
    Json root;
    out.status = open_document(text, root, out.error);
    if (out.status != DecodeStatus::Ok) return out;
    out.status = DecodeStatus::Damaged;
    if (!compose(root, true, out.image, out.error)) {
        out.image.clear();
        return out;
    }
    out.info = document_info(root);
    uint32_t stated = 0;
    out.checksum_ok = parse_hex_number(root.get("checksum"), stated) && stated == image_checksum(out.image);
    if (!out.checksum_ok) {
        out.error = "the content does not match its checksum: changed outside the game";
        return out;
    }
    out.status = DecodeStatus::Ok;
    return out;
}

std::string seal(const std::string& text, std::string& error) {
    Json root;
    if (open_document(text, root, error) != DecodeStatus::Ok) return {};
    Image image;
    if (!compose(root, false, image, error)) return {};
    return encode(image, document_info(root));
}

}  // namespace ntr::game
