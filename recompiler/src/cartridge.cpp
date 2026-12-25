// Code extraction from a DS cartridge image (see cartridge.h).
//
// Layout used (DS cartridge header and NitroSDK conventions):
//   header 0x20/0x28/0x2C   ARM9 offset in the image, load address, size
//   header 0x48/0x4C        file allocation table (start, end per file id)
//   header 0x50/0x54        ARM9 overlay table, 32 bytes per overlay
//   module params           7 words just before the 21 06 C0 DE DE C0 06 21 marker in the
//                           ARM9: autoload list, list end, autoload data start, bss start,
//                           bss end, end of the compressed part, SDK version
// The ARM9 and the overlays may be BLZ-compressed (decompressed from the end backwards).
// The output matches ds-decomp's "rom extract": the ARM9 stops where its autoload
// blocks start and its "compressed end" field reads 0.
//
// Another version of the game (another game code, same code otherwise) can be made to give
// the canonical version's modules with a code_variants.tsv: its BIOS call stubs are copied to
// the canonical addresses and the calls to them retargeted (see load_variants).
#include "cartridge.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace xlat {
namespace {

using Bytes = std::vector<uint8_t>;

[[noreturn]] void fail(const std::string& what) { throw std::runtime_error(what); }

std::string hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof b, "0x%08X", v);
    return b;
}

std::string path_utf8(const fs::path& p) {
    auto u8 = p.u8string();
    return std::string(u8.begin(), u8.end());
}

uint32_t parse_u32(const std::string& text, const std::string& ctx) {
    if (text.empty() || text[0] == '-' || text[0] == '+') fail(ctx);
    try {
        size_t pos = 0;
        unsigned long long v = std::stoull(text, &pos, 0);
        if (pos != text.size() || v > 0xFFFFFFFFull) fail(ctx);
        return static_cast<uint32_t>(v);
    } catch (const std::exception&) {
        fail(ctx);
    }
}

// A cartridge image, read piece by piece: the code is a few MB of an image of 64 to 256 MB,
// which must not all be in memory on a phone.
class Rom {
public:
    explicit Rom(const fs::path& path) : name_(path_utf8(path)), in_(path, std::ios::binary | std::ios::ate) {
        const std::streamoff end = in_ ? static_cast<std::streamoff>(in_.tellg()) : -1;
        if (end < 0) fail("cannot read " + name_);
        size_ = static_cast<uint64_t>(end);
    }
    uint64_t size() const { return size_; }
    Bytes read(uint32_t at, uint32_t size) {
        if (at > size_ || size > size_ - at) fail("region " + hex(at) + " is outside the image");
        Bytes data(size);
        in_.seekg(static_cast<std::streamoff>(at));
        in_.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(size));
        if (!in_) fail("cannot read " + name_);
        return data;
    }

private:
    std::string name_;
    std::ifstream in_;
    uint64_t size_ = 0;
};

void write_file(const fs::path& p, const uint8_t* data, size_t size) {
    if (!p.parent_path().empty()) fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    if (!out) fail("cannot write " + path_utf8(p));
    out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    out.flush();
    out.close();
    if (!out) fail("cannot write " + path_utf8(p));
}

uint32_t get32(const Bytes& b, size_t at) {
    if (at > b.size() || b.size() - at < 4) fail("read past the end at " + hex(static_cast<uint32_t>(at)));
    return b[at] | b[at + 1] << 8 | b[at + 2] << 16 | static_cast<uint32_t>(b[at + 3]) << 24;
}

void put32(Bytes& b, size_t at, uint32_t v) {
    if (at > b.size() || b.size() - at < 4) fail("write past the end at " + hex(static_cast<uint32_t>(at)));
    for (int i = 0; i < 4; i++) b[at + i] = static_cast<uint8_t>(v >> (8 * i));
}

Bytes slice(const Bytes& b, size_t at, size_t size) {
    if (at > b.size() || size > b.size() - at) fail("region " + hex(static_cast<uint32_t>(at)) + " is outside the image");
    return Bytes(b.begin() + static_cast<std::ptrdiff_t>(at), b.begin() + static_cast<std::ptrdiff_t>(at + size));
}

// BLZ: footer u32[-8] = compressed length (bits 0-23) and footer length (bits 24-31),
// u32[-4] = how much the data grows. Tokens are read from the end towards the start;
// each flag byte describes 8 tokens, high bit first: 0 = one literal byte, 1 = a
// 16-bit pair (out[src] | out[src + 1] << 8) = ((length - 3) << 12) | (distance - 3)
// copying already written bytes.
Bytes blz_decompress(const Bytes& in) {
    constexpr size_t kMaxBlzOut = 32u * 1024u * 1024u;
    size_t n = in.size();
    if (n < 8) fail("BLZ data too short");
    uint32_t info = get32(in, n - 8), extra = get32(in, n - 4);
    size_t footer = info >> 24, enc = info & 0xFFFFFF;
    if (footer < 8 || enc > n || footer > enc) fail("bad BLZ footer");
    if (extra > kMaxBlzOut || n > kMaxBlzOut - extra) fail("BLZ output size exceeds limit");
    Bytes out(in);
    out.resize(n + extra);
    size_t src = n - footer, dst = out.size(), limit = n - enc;
    while (src > limit) {
        uint8_t flags = out[--src];
        for (int bit = 0; bit < 8 && src > limit; bit++, flags = static_cast<uint8_t>(flags << 1)) {
            if (flags & 0x80) {
                if (src < limit + 2) fail("truncated BLZ pair");
                src -= 2;
                uint32_t pair = out[src] | (static_cast<uint32_t>(out[src + 1]) << 8);
                size_t len = (pair >> 12) + 3, dist = (pair & 0xFFF) + 3;
                if (dst < len || dst - len < src || dst - 1 + dist >= out.size()) fail("bad BLZ pair");
                for (size_t i = 0; i < len; i++, dst--) out[dst - 1] = out[dst - 1 + dist];
            } else {
                if (dst < src || dst == 0) fail("BLZ output overran its input");
                out[--dst] = out[--src];
            }
        }
    }
    if (dst < limit) fail("BLZ output underflowed compressed region");
    return out;
}

// ---- DS Protect 2.03 / 2.05 / 1.28 --------------------------------------------------------
// The game decrypts these functions in RAM before calling them. Two schemes:
//  unkeyed: each word is XORed with a running value, updated from the plain word.
//  keyed:   a variant of RC4 (key schedule walks S backwards, i and j also add a byte x
//           that follows the cipher text) decrypts the low 3 bytes; the top byte is
//           chained to the previous cipher word; B/BLX targets are only shifted.
// 1.26-1.28 (Inazuma Eleven 1) differ: B targets are only shifted, BL keep their own top
// byte, the running XOR keeps 24 bits and RC4's x follows other bytes (ds-rom's DsProtAlgoV4).
// Credits: taxicat1's DS Protect research (github.com/taxicat1/dsprot).

struct DsProtVersion {
    const char* name;
    uint32_t reference_offset;
    uint32_t unkeyed_xor;
    bool subtract;  // top byte chained by subtraction (2.05) instead of XOR (2.03)
    bool v1_26 = false;  // 1.26-1.28 scheme (ds-rom's DsProtAlgoV4): Inazuma Eleven 1 has 1.28
};

constexpr DsProtVersion kDsProtVersions[] = {
    {"2.03", 0x3200, 0x0976AFCC, false},
    {"2.05", 0x2200, 0x0A471ABB, true},
    {"1.28", 0x1000, 0xF0B9A2EA, false, true},
};

struct ProtectedFunction {
    std::string overlay;
    uint32_t address, size;
    bool keyed;
    uint32_t key;
};

class Rc4 {
public:
    Rc4(const std::array<uint8_t, 16>& key, uint8_t x) : x_(x) {
        for (int i = 0; i < 256; i++) s_[i] = static_cast<uint8_t>(i);
        unsigned j = 0;
        for (int i = 0; i < 256; i++) {
            j = (j + s_[255 - i] + key[i % 16]) & 0xFF;
            std::swap(s_[j], s_[255 - i]);
        }
    }
    uint8_t decrypt(uint8_t b) {
        i_ = static_cast<uint8_t>(i_ + 1 + x_);
        j_ = static_cast<uint8_t>(j_ + s_[i_] + x_);
        std::swap(s_[i_], s_[j_]);
        uint8_t k = s_[static_cast<uint8_t>(s_[i_] + s_[j_])];
        x_ = b;
        return k ^ b;
    }
    void sub_x(uint8_t v) { x_ = static_cast<uint8_t>(x_ - v); }
    void add_x(uint8_t v) { x_ = static_cast<uint8_t>(x_ + v); }
    void mul_sub_x(uint8_t m, uint8_t v) { x_ = static_cast<uint8_t>(m * x_ - v); }

private:
    std::array<uint8_t, 256> s_{};
    uint8_t i_ = 0, j_ = 0, x_;
};

uint32_t rotl(uint32_t v, int n) { return v << n | v >> (32 - n); }

// 1.26-1.28: branches are only shifted; the running XOR keeps 24 bits.
uint32_t branch_back(const DsProtVersion& v, uint32_t ins) {
    return ((ins & 0xFF000000) ^ 0x01000000) | (((ins & 0xFFFFFF) - ((v.reference_offset + 8) >> 2)) & 0xFFFFFF);
}

void decrypt_unkeyed_v1(const DsProtVersion& v, uint32_t* w, size_t count) {
    uint32_t x = v.unkeyed_xor;
    for (size_t k = 0; k < count; k++) {
        uint32_t ins = w[k], top = ins >> 24, plain;
        bool branch = (top & 0x0E) == 0x0A, blx = branch && (top & 0xF0) == 0xF0, link = branch && !blx && (top & 1);
        if (branch && !link) {
            plain = branch_back(v, ins);
            x = (x ^ (plain >> 24)) & 0xFFFFFF;
        } else {
            plain = ins ^ x ^ (link ? 0x01000000u : 0u);
            x = (x ^ plain ^ (plain >> 8)) & 0xFFFFFF;
        }
        w[k] = plain;
    }
}

void decrypt_unkeyed(const DsProtVersion& v, uint32_t* w, size_t count) {
    if (v.v1_26) return decrypt_unkeyed_v1(v, w, count);
    uint32_t x = v.unkeyed_xor;
    for (size_t k = 0; k < count; k++) {
        uint32_t plain = w[k] ^ x;
        x ^= plain - (plain >> 8);
        w[k] = plain;
    }
}

void decrypt_keyed(const DsProtVersion& v, uint32_t* w, size_t count, uint32_t seed, uint32_t size) {
    std::array<uint8_t, 16> key{};
    const uint32_t parts[4] = {seed ^ size, rotl(seed, 8) ^ size, rotl(seed, 16) ^ size, rotl(seed, 24) ^ size};
    for (int p = 0; p < 4; p++)
        for (int b = 0; b < 4; b++) key[p * 4 + b] = static_cast<uint8_t>(parts[p] >> (8 * b));
    Rc4 rc4(key, 0xAA);
    if (v.v1_26) {
        for (size_t k = 0; k < count; k++) {
            uint32_t ins = w[k], top = ins >> 24;
            bool branch = (top & 0x0E) == 0x0A, blx = branch && (top & 0xF0) == 0xF0, link = branch && !blx && (top & 1);
            if (branch && !link) {
                rc4.add_x(static_cast<uint8_t>(top));
                w[k] = branch_back(v, ins);
                continue;
            }
            uint8_t b2 = static_cast<uint8_t>(ins >> 16), b3 = static_cast<uint8_t>(top);
            uint32_t b0 = rc4.decrypt(static_cast<uint8_t>(ins));
            uint32_t b1 = rc4.decrypt(static_cast<uint8_t>(ins >> 8));
            w[k] = static_cast<uint32_t>(link ? b3 ^ 1 : b3) << 24 | static_cast<uint32_t>(b2 ^ 0xFF) << 16 | b1 << 8 | b0;
            rc4.mul_sub_x(b2, b3);
        }
        return;
    }
    uint32_t prev = 0;
    for (size_t k = 0; k < count; k++) {
        uint32_t cipher = w[k];
        uint8_t op = static_cast<uint8_t>(cipher >> 24), prev_op = static_cast<uint8_t>(prev >> 24);
        uint8_t top = v.subtract ? static_cast<uint8_t>(op - prev_op) : static_cast<uint8_t>(op ^ prev_op);
        uint32_t ins = (cipher & 0xFFFFFF) | static_cast<uint32_t>(top) << 24;
        bool branch = (top & 0x0E) == 0x0A;
        bool blx = branch && (top & 0xF0) == 0xF0;
        bool link = branch && !blx && (top & 1);
        uint32_t plain;
        if (branch && !link) {  // B and BLX: link bit flipped, target shifted back
            uint32_t shift = (v.reference_offset + 8) >> 2;
            plain = ((ins & 0xFF000000) ^ 0x01000000) | (((ins & 0xFFFFFF) - shift) & 0xFFFFFF);
        } else {  // BL and everything else: the low 3 bytes go through RC4
            uint32_t b0 = rc4.decrypt(static_cast<uint8_t>(ins));
            uint32_t b1 = rc4.decrypt(static_cast<uint8_t>(ins >> 8));
            uint32_t b2 = rc4.decrypt(static_cast<uint8_t>(ins >> 16));
            plain = (ins & 0xFF000000) | b2 << 16 | b1 << 8 | b0;
        }
        rc4.sub_x(op);
        if (link || blx) plain ^= 0x01000000;
        w[k] = plain;
        prev = cipher;
    }
}

struct DsProt {
    const DsProtVersion* version = nullptr;
    std::vector<ProtectedFunction> functions;
};

DsProt load_dsprot(const fs::path& path) {
    DsProt d;
    if (path.empty()) return d;
    std::ifstream in(path);
    const std::string p_utf8 = path_utf8(path);
    if (!in) fail("cannot read " + p_utf8);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::istringstream f(line);
        std::string a, b, c, kind, key;
        if (!(f >> a >> b)) fail("bad line in " + p_utf8 + ": " + line);
        if (a == "version") {
            d.version = nullptr;
            for (const auto& v : kDsProtVersions)
                if (b == v.name) d.version = &v;
            if (!d.version) fail("unsupported DS Protect version " + b);
            continue;
        }
        if (!(f >> c >> kind)) fail("bad line in " + p_utf8 + ": " + line);
        const std::string bad = "bad line in " + p_utf8 + ": " + line;
        ProtectedFunction p{a, parse_u32(b, bad), parse_u32(c, bad), kind == "keyed", 0};
        if (kind != "keyed" && kind != "unkeyed") fail(bad);
        if (p.keyed) {
            if (!(f >> key)) fail(bad);
            p.key = parse_u32(key, bad);
        }
        if (p.size == 0 || p.size % 4 || p.address % 4) fail("misaligned function in " + p_utf8 + ": " + line);
        d.functions.push_back(p);
    }
    if (in.bad()) fail("cannot read " + p_utf8);
    if (!d.functions.empty() && !d.version) fail(p_utf8 + " has no version line");
    return d;
}

void apply_dsprot(const DsProt& d, const std::string& module, uint32_t base, Bytes& code) {
    for (const auto& p : d.functions) {
        if (p.overlay != module) continue;
        if (!d.version) fail("DS Protect version not set");
        if (p.address < base) fail("DS Protect function " + hex(p.address) + " is outside " + module);
        const size_t at = static_cast<size_t>(p.address - base);
        if (at > code.size() || static_cast<size_t>(p.size) > code.size() - at)
            fail("DS Protect function " + hex(p.address) + " is outside " + module);
        std::vector<uint32_t> w(p.size / 4);
        for (size_t k = 0; k < w.size(); k++) w[k] = get32(code, at + 4 * k);
        if (p.keyed)
            decrypt_keyed(*d.version, w.data(), w.size(), p.key, p.size);
        else
            decrypt_unkeyed(*d.version, w.data(), w.size());
        for (size_t k = 0; k < w.size(); k++) put32(code, at + 4 * k, w[k]);
    }
}


// ---- other versions of the game ------------------------------------------------------------
// code_variants.tsv, one row per difference, for the cartridges whose game code is in the
// first column (the canonical version has no rows):
//   <code>  stub  <address>  <canonical address>  <size>   a stub of the main program (ARM9)
//   <code>  call  <module>   <address>                     an ARM BL/BLX to one of those stubs
// Each stub is copied to its canonical address (the bytes there before are not code the
// manifest lists), then each call is checked to reach a listed stub and made to reach its copy.

struct Stub {
    uint32_t from, to, size;
};

struct CallSite {
    std::string module;
    uint32_t address;
};

struct Variants {
    std::vector<Stub> stubs;
    std::vector<CallSite> calls;
};

Variants load_variants(const fs::path& path, const std::string& game_code) {
    Variants v;
    if (path.empty()) return v;
    std::ifstream in(path);
    const std::string p_utf8 = path_utf8(path);
    if (!in) fail("cannot read " + p_utf8);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::istringstream f(line);
        std::string code, kind, a, b, c;
        const std::string bad = "bad line in " + p_utf8 + ": " + line;
        if (!(f >> code >> kind >> a >> b)) fail(bad);
        if (kind == "stub") {
            if (!(f >> c)) fail(bad);
            if (code == game_code) v.stubs.push_back({parse_u32(a, bad), parse_u32(b, bad), parse_u32(c, bad)});
        } else if (kind == "call") {
            if (code == game_code) v.calls.push_back({a, parse_u32(b, bad)});
        } else {
            fail(bad);
        }
    }
    if (in.bad()) fail("cannot read " + p_utf8);
    return v;
}

void copy_stubs(const Variants& v, uint32_t base, Bytes& code) {
    const Bytes before = code;
    for (const Stub& s : v.stubs) {
        if (s.from < base || s.to < base) fail("stub " + hex(s.from) + " is outside the ARM9");
        const size_t from_off = static_cast<size_t>(s.from - base);
        const size_t to_off = static_cast<size_t>(s.to - base);
        if (from_off > code.size() || static_cast<size_t>(s.size) > code.size() - from_off ||
            to_off > code.size() || static_cast<size_t>(s.size) > code.size() - to_off) {
            fail("stub " + hex(s.from) + " is outside the ARM9");
        }
        std::copy_n(before.begin() + static_cast<std::ptrdiff_t>(from_off), s.size,
                    code.begin() + static_cast<std::ptrdiff_t>(to_off));
    }
}

// ARM BL (cond != 0xF) and BLX (0xF, H in bit 24) with a 24-bit word offset from pc + 8.
void retarget_calls(const Variants& v, const std::string& module, uint32_t base, Bytes& code) {
    for (const CallSite& c : v.calls) {
        if (c.module != module) continue;
        if (c.address < base || c.address % 4) fail("call " + hex(c.address) + " is outside " + module);
        const size_t at = static_cast<size_t>(c.address - base);
        if (at > code.size() || code.size() - at < 4) fail("call " + hex(c.address) + " is outside " + module);
        const uint32_t word = get32(code, at);
        if ((word >> 25 & 7) != 5 || ((word >> 28) != 0xF && !(word >> 24 & 1)))
            fail("no BL or BLX at " + hex(c.address) + " in " + module);
        const bool blx = word >> 28 == 0xF;
        const int32_t offset = static_cast<int32_t>(word << 8) >> 6;  // sign-extended, times 4
        const uint32_t target = c.address + 8 + static_cast<uint32_t>(offset) + (blx ? (word >> 23 & 2) : 0);
        const Stub* stub = nullptr;
        for (const Stub& s : v.stubs)
            if (s.from == target) stub = &s;
        if (!stub) fail("the call at " + hex(c.address) + " in " + module + " reaches no listed stub");
        const int64_t delta = static_cast<int64_t>(stub->to) - static_cast<int64_t>(static_cast<uint64_t>(c.address) + 8u);
        if (!blx && (delta & 3) != 0) fail("BL at " + hex(c.address) + " cannot reach " + hex(stub->to));
        if (blx && (delta & 1) != 0) fail("BLX at " + hex(c.address) + " cannot reach " + hex(stub->to));
        const int64_t max_delta = (1LL << 25) - (blx ? 2 : 4);
        if (delta < -(1LL << 25) || delta > max_delta)
            fail("BL/BLX at " + hex(c.address) + " out of range for " + hex(stub->to));
        const uint32_t distance = static_cast<uint32_t>(delta);
        uint32_t moved = (word & (blx ? 0xFE000000u : 0xFF000000u)) | ((distance >> 2) & 0xFFFFFFu);
        if (blx) moved |= ((distance >> 1) & 1u) << 24;
        put32(code, at, moved);
    }
}

}  // namespace

void extract_cartridge(const fs::path& rom_path, const fs::path& out, const fs::path& dsprot_path,
                       const fs::path& variants_path) {
    Rom rom(rom_path);
    if (rom.size() < 0x200) fail(path_utf8(rom_path) + " is too small for a DS cartridge");
    const Bytes header = rom.read(0, 0x200);
    DsProt dsprot = load_dsprot(dsprot_path);
    const Variants variants = load_variants(variants_path, std::string(header.begin() + 0x0C, header.begin() + 0x10));

    // ARM9
    const uint32_t arm9_ram = get32(header, 0x28);
    Bytes arm9 = rom.read(get32(header, 0x20), get32(header, 0x2C));
    size_t marker = 0;
    for (size_t at = 0x1C; at + 8 <= arm9.size(); at += 4) {
        if (get32(arm9, at) == 0xDEC00621 && get32(arm9, at + 4) == 0x2106C0DE) {
            marker = at;
            break;
        }
    }
    if (!marker) fail("NitroSDK module parameters not found in the ARM9");
    const size_t params = marker - 0x1C;
    const uint32_t list = get32(arm9, params), list_end = get32(arm9, params + 4);
    const uint32_t autoload = get32(arm9, params + 8), compressed_end = get32(arm9, params + 0x14);
    if (compressed_end) {
        if (compressed_end < arm9_ram) fail("bad compressed end in the ARM9");
        size_t split = static_cast<size_t>(compressed_end - arm9_ram);
        if (split > arm9.size()) fail("bad compressed end in the ARM9");
        Bytes head = blz_decompress(Bytes(arm9.begin(), arm9.begin() + static_cast<std::ptrdiff_t>(split)));
        head.insert(head.end(), arm9.begin() + static_cast<std::ptrdiff_t>(split), arm9.end());
        arm9 = std::move(head);
        put32(arm9, params + 0x14, 0);
    }
    if (autoload < arm9_ram || static_cast<size_t>(autoload - arm9_ram) > arm9.size())
        fail("bad autoload start in the ARM9");
    if (list < arm9_ram || list_end < list || static_cast<size_t>(list_end - arm9_ram) > arm9.size())
        fail("bad autoload list in the ARM9");
    size_t pos = static_cast<size_t>(autoload - arm9_ram);
    int other = 0;
    const size_t list_off = static_cast<size_t>(list - arm9_ram);
    const size_t list_end_off = static_cast<size_t>(list_end - arm9_ram);
    for (size_t off = list_off; off + 12 <= list_end_off; off += 12) {
        uint32_t ram = get32(arm9, off), size = get32(arm9, off + 4);
        Bytes block = slice(arm9, pos, size);
        pos += size;
        std::string name = ram < 0x02000000 ? "itcm" : ram >= 0x02700000 && ram < 0x02800000 ? "dtcm"
                                                                                           : "autoload" + std::to_string(other++);
        write_file(out / "arm9" / (name + ".bin"), block.data(), block.size());
    }
    copy_stubs(variants, arm9_ram, arm9);
    retarget_calls(variants, "main", arm9_ram, arm9);
    write_file(out / "arm9" / "arm9.bin", arm9.data(), static_cast<size_t>(autoload - arm9_ram));

    // Overlays
    const uint32_t fat = get32(header, 0x48), fat_size = get32(header, 0x4C);
    const uint32_t ovt = get32(header, 0x50), ovt_size = get32(header, 0x54);
    Bytes overlays, files;
    if (ovt_size > 0) {
        if (ovt > rom.size() || ovt_size > rom.size() - ovt) fail("overlay table is outside the image");
        if (fat > rom.size() || fat_size > rom.size() - fat) fail("file allocation table is outside the image");
        overlays = rom.read(ovt, ovt_size);
        files = rom.read(fat, fat_size);
    }
    for (size_t e = 0; e + 32 <= static_cast<size_t>(ovt_size); e += 32) {
        uint32_t id = get32(overlays, e), ram = get32(overlays, e + 4), file = get32(overlays, e + 0x18);
        uint32_t packed = get32(overlays, e + 0x1C);
        if (static_cast<uint64_t>(file) * 8u + 8u > static_cast<uint64_t>(fat_size))
            fail("overlay " + std::to_string(id) + " has no file");
        const size_t fat_entry = static_cast<size_t>(file) * 8u;
        uint32_t start = get32(files, fat_entry), end = get32(files, fat_entry + 4);
        if (end < start) fail("overlay " + std::to_string(id) + " has a bad file entry");
        Bytes code = rom.read(start, end - start);
        if (packed >> 24 & 1) {
            uint32_t csize = packed & 0xFFFFFF;
            if (csize > code.size()) fail("overlay " + std::to_string(id) + " compressed size exceeds file");
            if (csize && csize < code.size()) code.resize(csize);
            code = blz_decompress(code);
        }
        char name[16];
        std::snprintf(name, sizeof name, "ov%03u", id);
        apply_dsprot(dsprot, name, ram, code);
        retarget_calls(variants, name, ram, code);
        write_file(out / "arm9_overlays" / (std::string(name) + ".bin"), code.data(), code.size());
    }
}

}  // namespace xlat
