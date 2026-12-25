#include "mod_data.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <set>

#include <ntr/common.h>
#include <ntr/package.h>

#include "runtime.h"

namespace ntr {

namespace {

constexpr size_t kTextStep = 32;      // a string of a .STR starts every 32 bytes
constexpr size_t kTextMax = 0x7F;     // the game reads 0x80 bytes of one, its 0 included
constexpr size_t kMaxNewRows = 4096;  // rows or lines added past the end of a file
constexpr size_t kMaxRowSize = 0x1000;
constexpr uint64_t kMaxPackSize = 0x10000000;  // 256 MiB, as a replaced file
constexpr size_t kMaxEntrySize = 0xFFFFFF;     // what an LZ10 header can say
constexpr size_t kPackHeader = 0x30, kPackEntry = 12, kHashedEntry = 16, kPackAlign = 16;
constexpr uint32_t kNoKey = 0xFFFFFFFF;

struct Problem {
    std::string text;
};

[[noreturn]] void fail(std::string text) { throw Problem{std::move(text)}; }

void store(uint8_t* p, uint64_t value, size_t bytes) {
    for (size_t i = 0; i < bytes; ++i) p[i] = uint8_t(value >> (8 * i));
}

// A whole number written in decimal or 0x hexadecimal; nothing else around it.
std::optional<uint32_t> number(const std::string& text) {
    if (text.empty() || text.size() > 10 || !std::isdigit(uint8_t(text[0]))) return std::nullopt;
    const bool hex = text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
    uint64_t value = 0;
    for (size_t i = hex ? 2 : 0; i < text.size(); ++i) {
        const char c = char(std::tolower(uint8_t(text[i])));
        const int digit = c >= '0' && c <= '9' ? c - '0' : hex && c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (digit < 0) return std::nullopt;
        value = value * (hex ? 16 : 10) + uint64_t(digit);
    }
    if (value > 0xFFFFFFFF) return std::nullopt;
    return uint32_t(value);
}

std::optional<int64_t> whole(const Json& value) {
    if (value.type() != Json::Type::Number) return std::nullopt;
    const double n = value.as_number();
    if (std::floor(n) != n || std::fabs(n) > 1e15) return std::nullopt;
    return int64_t(n);
}

std::optional<ModBytes> hex_bytes(const std::string& text) {
    std::string digits;
    for (const char c : text) {
        if (c == ' ') continue;
        if (!std::isxdigit(uint8_t(c))) return std::nullopt;
        digits += c;
    }
    if (digits.empty() || digits.size() % 2) return std::nullopt;
    ModBytes out;
    for (size_t i = 0; i < digits.size(); i += 2) out.push_back(uint8_t(std::strtoul(digits.substr(i, 2).c_str(), nullptr, 16)));
    return out;
}

// The changes of one mod, over the files as the mods before left them.
class Changes {
public:
    Changes(const std::string& name, const ModDataSource& source, ModDataOwners& owners)
        : name_(name), source_(source), owners_(owners) {}

    std::map<std::string, ModBytes> files;
    std::map<std::string, std::string> clashes;  // file -> the mod it was changed by before
    std::map<std::string, std::string> owned;    // to add to the owners once all went well

    void table(const std::string& name, const Json& spec);
    void texts(const std::string& name, const Json& lines);
    void pack(const std::string& name, const Json& entries);

private:
    const std::string& name_;
    const ModDataSource& source_;
    ModDataOwners& owners_;
    std::map<std::string, ModBytes> originals_;

    std::string path(const std::string& name) const {
        std::string out;
        for (const char c : name) {
            if (c == '@') out += source_.language;
            else out += c == '\\' ? '/' : char(std::tolower(uint8_t(c)));  // any case names the same file
        }
        return out;
    }
    ModBytes& file(const std::string& at) {
        const auto [it, added] = files.try_emplace(at);
        if (added) {
            auto bytes = source_.current(at);
            if (!bytes) fail(at + " is not in the game");
            it->second = std::move(*bytes);
        }
        return it->second;
    }
    const ModBytes& original(const std::string& at) {
        const auto [it, added] = originals_.try_emplace(at);
        if (added) {
            auto bytes = source_.original(at);
            if (!bytes) fail(at + " is not in the game");
            it->second = std::move(*bytes);
        }
        return it->second;
    }
    void own(const std::string& at, const std::string& what) {
        const std::string key = at + " " + what;
        const auto before = owners_.find(key);
        if (before != owners_.end() && before->second != name_) clashes.emplace(at + " (" + what + ")", before->second);
        owned[key] = name_;
    }
    ModBytes entry(const Json& spec, const std::string& what, bool packed, const std::function<std::optional<ModBytes>(const Json&)>& find);
};

// --- tables --------------------------------------------------------------------------------------

void Changes::table(const std::string& name, const Json& spec) {
    const std::string at = path(name);
    const auto size = whole(spec.get("size"));
    if (!size || *size < 1 || size_t(*size) > kMaxRowSize) fail(at + ": \"size\" has to be the size of a row");
    const auto start = spec.get("start").is_null() ? std::optional<int64_t>(0) : whole(spec.get("start"));
    if (!start || *start < 0 || *start > 0x10000) fail(at + ": \"start\" is where the first row is");
    const size_t row_size = size_t(*size), first = size_t(*start);
    ModBytes& bytes = file(at);
    const size_t most = std::max(bytes.size(), original(at).size() + kMaxNewRows * row_size);
    for (const auto& [row_name, change] : spec.get("rows").members()) {
        const auto row = number(row_name);
        if (!row) fail(at + ": \"" + row_name + "\" is not the number of a row");
        const uint64_t pos = first + uint64_t(*row) * row_size;
        if (pos + row_size > bytes.size()) {
            if (pos + row_size > most) fail(at + ": \"" + row_name + "\" is too far past the end");
            bytes.resize(size_t(pos) + row_size, 0);
        }
        if (const Json& copy = change.get("copy"); !copy.is_null()) {
            const auto from = whole(copy);
            const ModBytes& game = original(at);
            if (!from || *from < 0 || first + uint64_t(*from) * row_size + row_size > game.size() || *from > 0xFFFFFF) {
                fail(at + " " + row_name + ": the row to copy is not in the game");
            }
            std::copy_n(game.begin() + std::ptrdiff_t(first + size_t(*from) * row_size), row_size, bytes.begin() + std::ptrdiff_t(pos));
            own(at, "row " + std::to_string(*row));
        }
        for (const auto& [field, value] : change.get("set").members()) {
            const size_t colon = field.find(':');
            const auto offset = number(field.substr(0, colon));
            const std::string type = colon == std::string::npos ? "u8" : field.substr(colon + 1);
            const std::string where = at + " " + row_name + " \"" + field + "\"";
            if (!offset) fail(where + " is not a place in the row");
            ModBytes written;
            if (type == "hex") {
                const auto raw = hex_bytes(value.as_string());
                if (!raw) fail(where + ": the value is not made of bytes in hexadecimal");
                written = *raw;
            } else {
                const size_t width = type == "u8" || type == "s8" ? 1 : type == "u16" || type == "s16" ? 2 : type == "u32" || type == "s32" ? 4 : 0;
                const auto n = whole(value);
                if (!width) fail(where + ": the type is u8, s8, u16, s16, u32, s32 or hex");
                const int64_t span = int64_t(1) << (8 * width);
                const int64_t low = type[0] == 's' ? -span / 2 : 0;
                if (!n || *n < low || *n >= low + span) fail(where + ": the value does not fit");
                written.resize(width);
                store(written.data(), uint64_t(*n), width);
            }
            if (uint64_t(*offset) + written.size() > row_size) fail(where + " is past the end of the row");
            std::copy(written.begin(), written.end(), bytes.begin() + std::ptrdiff_t(pos + *offset));
            char place[24];
            std::snprintf(place, sizeof place, " 0x%02X", unsigned(*offset));
            own(at, "row " + std::to_string(*row) + place);
        }
    }
}

// --- texts ---------------------------------------------------------------------------------------

void Changes::texts(const std::string& name, const Json& lines) {
    const std::string at = path(name);
    ModBytes& bytes = file(at);
    // The room of a line goes up to the next text of the game: the lines a long text runs over start with its
    // own letters, so a line is a text's when the 32 bytes before it end with a 0.
    const ModBytes before = bytes;
    const auto starts_text = [&](size_t line) {
        const size_t p = line * kTextStep;
        return p < before.size() && before[p] != 0 && (p == 0 || before[p - 1] == 0);
    };
    std::set<size_t> mine;
    for (const auto& [line_name, value] : lines.members()) {
        const auto line = number(line_name);
        const std::string where = at + " " + line_name;
        if (!line) fail(where + " is not the number of a line");
        if (!value.is_string()) fail(where + ": the text has to be between quotes");
        const auto text = source_.encode(value.as_string());
        if (!text) fail(where + ": the game has no letter for a character of this text");
        if (text->size() > kTextMax) fail(where + ": the text is too long");
        const size_t needed = text->size() / kTextStep + 1, pos = size_t(*line) * kTextStep;
        if (*line > before.size() / kTextStep + kMaxNewRows) fail(where + " is too far past the end");
        // The lines the text there took are free again, up to the next one.
        size_t room = 1;
        while (room < needed && !starts_text(*line + room) && !mine.count(*line + room)) ++room;
        if (room < needed || mine.count(*line)) fail(where + ": the text is too long, the next one is in the way");
        const size_t end = pos + needed * kTextStep;
        if (bytes.size() < end) bytes.resize(end, 0);
        std::fill_n(bytes.begin() + std::ptrdiff_t(pos), needed * kTextStep, uint8_t(0));
        std::copy(text->begin(), text->end(), bytes.begin() + std::ptrdiff_t(pos));
        for (size_t k = 0; k < needed; ++k) mine.insert(*line + k);
        own(at, "line " + std::to_string(*line));
    }
}

// --- packs ---------------------------------------------------------------------------------------

// The entries of a .pkh/.pkb pair, of both kinds (docs/modding/IE2-TEXT.md, tools/ntr/text.py, image.py).
struct Pack {
    bool hashed = false;  // 16-byte records with the CRC-32 of the entry's name, else "PackNum"
    ModBytes header;
    std::map<uint32_t, std::pair<uint32_t, uint32_t>> entries;  // key -> offset, size

    bool open(const ModBytes& index, size_t body_size) {
        hashed = index.size() < 7 || std::memcmp(index.data(), "PackNum", 7) != 0;
        if (hashed ? index.empty() || index.size() % kHashedEntry : index.size() < kPackHeader) return false;
        const size_t step = hashed ? kHashedEntry : kPackEntry, from = hashed ? 0 : kPackHeader;
        if (!hashed) header.assign(index.begin(), index.begin() + kPackHeader);
        for (size_t p = from; p + step <= index.size(); p += step) {
            const uint32_t key = load32(&index[p]), start = load32(&index[p + 4]), size = load32(&index[p + 8]);
            if (!hashed && key == kNoKey) continue;
            if (uint64_t(start) + size > body_size) return false;
            entries[key] = {start, size};
        }
        return !entries.empty();
    }
    ModBytes index(const ModBytes& body) const {
        ModBytes out = header;
        uint32_t largest = hashed ? 0 : load32(&header[0x1C]);
        for (const auto& [key, place] : entries) {
            const size_t p = out.size();
            out.resize(p + (hashed ? kHashedEntry : kPackEntry), 0);
            store(&out[p], key, 4);
            store(&out[p + 4], place.first, 4);
            store(&out[p + 8], place.second, 4);
            if (hashed) std::copy_n(body.begin() + place.first, std::min<size_t>(4, place.second), out.begin() + std::ptrdiff_t(p + 12));
            largest = std::max(largest, uint32_t((place.second + kPackAlign - 1) / kPackAlign * kPackAlign));
        }
        if (!hashed) {
            out.resize((out.size() + kPackAlign - 1) / kPackAlign * kPackAlign, 0xFF);
            store(&out[0x10], out.size(), 4);
            store(&out[0x16], entries.size(), 2);
            store(&out[0x1C], largest, 4);
        }
        return out;
    }
};

ModBytes Changes::entry(const Json& spec, const std::string& what, bool packed,
                        const std::function<std::optional<ModBytes>(const Json&)>& find) {
    ModBytes bytes;
    std::string error;
    const Json &file = spec.get("file"), &copy = spec.get("copy"), &patch = spec.get("patch");
    if (file.is_string() == !copy.is_null()) fail(what + ": it takes either \"file\" or \"copy\"");
    if (file.is_string()) {
        if (!patch.is_null()) fail(what + ": \"patch\" goes with \"copy\"");
        if (!source_.mod_file(file.as_string(), bytes, error)) fail(what + ": " + error);
    } else {
        auto found = find(copy);
        if (!found) fail(what + ": the entry to copy is not in the game");
        bytes = std::move(*found);
        if (packed) {
            ModBytes unpacked;
            if (!lz10_decompress(bytes, 0, bytes.size(), unpacked)) fail(what + ": the entry to copy could not be read");
            bytes = std::move(unpacked);
        }
        if (patch.is_string()) {
            ModBytes diff, result;
            uint64_t from = 0, to = 0;
            if (!source_.mod_file(patch.as_string(), diff, error)) fail(what + ": " + error);
            if (!bps_sizes(diff, from, to) || to > kMaxEntrySize) fail(patch.as_string() + " is not a valid BPS patch");
            if (!bps_apply(diff, bytes.data(), bytes.size(), result, error)) fail(patch.as_string() + ": " + error);
            bytes = std::move(result);
        } else if (!patch.is_null()) {
            fail(what + ": \"patch\" is the name of a file of the mod");
        }
    }
    if (bytes.empty() || bytes.size() > kMaxEntrySize) fail(what + " is empty or too large");
    return packed ? lz10_compress(bytes) : bytes;
}

void Changes::pack(const std::string& name, const Json& entries) {
    const std::string at = path(name);
    ModBytes &index = file(at + ".pkh"), &body = file(at + ".pkb");
    Pack pack, game;
    if (!pack.open(index, body.size()) || !game.open(original(at + ".pkh"), original(at + ".pkb").size())) {
        fail(at + " is not a pack of the game");
    }
    const ModBytes& game_body = original(at + ".pkb");
    // The entries of a pack are all compressed or none is: as the first one of the game.
    const auto stored = [&](const std::pair<uint32_t, uint32_t>& place) {
        return ModBytes(game_body.begin() + place.first, game_body.begin() + place.first + place.second);
    };
    ModBytes probe = stored(game.entries.begin()->second), unpacked;
    const bool packed = lz10_decompress(probe, 0, probe.size(), unpacked);
    const auto key_of = [&](const std::string& text) -> std::optional<uint32_t> {
        if (!pack.hashed) return number(text);
        std::string file_name;
        for (const char c : text) file_name += char(std::tolower(uint8_t(c)));
        return crc32(reinterpret_cast<const uint8_t*>(file_name.data()), file_name.size());
    };
    for (const auto& [entry_name, spec] : entries.members()) {
        const std::string what = at + " " + entry_name;
        const auto key = key_of(entry_name);
        if (!key || (!pack.hashed && *key == kNoKey)) fail(what + " is not the number of an entry");
        const ModBytes bytes = entry(spec, what, packed, [&](const Json& copy) -> std::optional<ModBytes> {
            const auto n = whole(copy);
            const auto from = copy.is_string() ? key_of(copy.as_string()) : n && *n >= 0 && *n < kNoKey ? std::optional(uint32_t(*n)) : std::nullopt;
            const auto found = from ? game.entries.find(*from) : game.entries.end();
            if (found == game.entries.end()) return std::nullopt;
            return stored(found->second);
        });
        // At the end: the entries of the game keep their places. An old version of a replaced entry stays, unread.
        body.resize((body.size() + kPackAlign - 1) / kPackAlign * kPackAlign, 0);
        if (body.size() + bytes.size() > kMaxPackSize) fail(at + " would be larger than 256 MiB");
        pack.entries[*key] = {uint32_t(body.size()), uint32_t(bytes.size())};
        body.insert(body.end(), bytes.begin(), bytes.end());
        own(at, "entry " + entry_name);
    }
    if (!pack.hashed && pack.entries.size() > 0xFFFF) fail(at + ": too many entries");
    body.resize((body.size() + kPackAlign - 1) / kPackAlign * kPackAlign, 0);
    index = pack.index(body);
}

}  // namespace

bool mod_data_apply(const Json& data, const std::string& name, const ModDataSource& source, ModDataOwners& owners,
                    std::map<std::string, ModBytes>& out, std::vector<std::string>& warnings, std::string& error) {
    out.clear();
    try {
        if (!data.is_object()) fail("it has to be a JSON object");
        Changes changes(name, source, owners);
        for (const auto& [kind, files] : data.members()) {
            for (const auto& [path, spec] : files.members()) {
                if (!spec.is_object()) fail(path + " has to be a JSON object");
                if (kind == "tables") changes.table(path, spec);
                else if (kind == "texts") changes.texts(path, spec);
                else if (kind == "packs") changes.pack(path, spec);
            }
            if (kind != "tables" && kind != "texts" && kind != "packs" && kind != "format") {
                warnings.push_back("\"" + kind + "\" is not known (ignored)");
            }
        }
        size_t told = 0;
        for (const auto& [what, other] : changes.clashes) {
            if (told++ == 8) {
                warnings.push_back("... +" + std::to_string(changes.clashes.size() - 8));
                break;
            }
            warnings.push_back(what + L(" is also in ") + other + L("; this mod's wins"));
        }
        for (const auto& [what, owner] : changes.owned) owners[what] = owner;
        out = std::move(changes.files);
        return true;
    } catch (const Problem& problem) {
        error = problem.text;
        return false;
    } catch (const std::bad_alloc&) {
        error = "it takes too much memory";
        return false;
    }
}

bool lz10_decompress(const std::vector<uint8_t>& in, size_t offset, size_t size, std::vector<uint8_t>& out) {
    out.clear();
    if (size < 4 || offset + size > in.size() || in[offset] != 0x10) return false;
    const uint8_t* src = in.data() + offset;
    const size_t total = load32(src) >> 8;
    size_t pos = 4;
    out.reserve(total);
    while (out.size() < total) {
        if (pos >= size) return false;
        uint8_t flags = src[pos++];
        for (int bit = 0; bit < 8 && out.size() < total; ++bit, flags <<= 1) {
            if ((flags & 0x80) == 0) {
                if (pos >= size) return false;
                out.push_back(src[pos++]);
                continue;
            }
            if (pos + 2 > size) return false;
            const size_t length = (src[pos] >> 4) + 3;
            const size_t distance = ((src[pos] & 0xF) << 8 | src[pos + 1]) + 1;
            pos += 2;
            if (distance > out.size()) return false;
            for (size_t k = 0; k < length && out.size() < total; ++k) out.push_back(out[out.size() - distance]);
        }
    }
    return true;
}

ModBytes lz10_compress(const ModBytes& in) {
    constexpr size_t kMin = 3, kMax = 18, kWindow = 0x1000, kNearest = 2, kTries = 64;
    ModBytes out(4);
    store(out.data(), uint64_t(in.size()) << 8 | 0x10, 4);
    std::vector<int32_t> head(1 << 15, -1), previous(in.size(), -1);
    const auto slot = [&](size_t p) { return (in[p] << 7 ^ in[p + 1] << 4 ^ in[p + 2]) & 0x7FFF; };
    size_t pos = 0;
    const auto seen = [&](size_t p) {
        if (p + kMin > in.size()) return;
        previous[p] = head[size_t(slot(p))];
        head[size_t(slot(p))] = int32_t(p);
    };
    while (pos < in.size()) {
        const size_t flags = out.size();
        out.push_back(0);
        for (int bit = 7; bit >= 0 && pos < in.size(); --bit) {
            size_t best = 0, back = 0;
            const size_t most = std::min(kMax, in.size() - pos);
            if (most >= kMin) {
                int32_t from = head[size_t(slot(pos))];
                for (size_t tries = 0; from >= 0 && pos - size_t(from) <= kWindow && tries < kTries; ++tries, from = previous[size_t(from)]) {
                    if (pos - size_t(from) < kNearest) continue;  // the console's decoder writes to video memory by pairs
                    size_t n = 0;
                    while (n < most && in[size_t(from) + n] == in[pos + n]) ++n;
                    if (n > best) best = n, back = pos - size_t(from);
                    if (n == most) break;
                }
            }
            if (best < kMin) {
                seen(pos);
                out.push_back(in[pos++]);
                continue;
            }
            out[flags] |= uint8_t(1 << bit);
            out.push_back(uint8_t((best - kMin) << 4 | (back - 1) >> 8));
            out.push_back(uint8_t(back - 1));
            for (size_t k = 0; k < best; ++k) seen(pos++);
        }
    }
    return out;
}

}  // namespace ntr
