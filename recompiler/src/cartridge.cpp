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

Bytes read_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) fail("cannot read " + p.string());
    return Bytes(std::istreambuf_iterator<char>(in), {});
}

void write_file(const fs::path& p, const uint8_t* data, size_t size) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    if (!out) fail("cannot write " + p.string());
}

uint32_t get32(const Bytes& b, size_t at) {
    if (at + 4 > b.size()) fail("read past the end at " + hex(static_cast<uint32_t>(at)));
    return b[at] | b[at + 1] << 8 | b[at + 2] << 16 | static_cast<uint32_t>(b[at + 3]) << 24;
}

void put32(Bytes& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; i++) b[at + i] = static_cast<uint8_t>(v >> (8 * i));
}

Bytes slice(const Bytes& b, size_t at, size_t size) {
    if (at > b.size() || size > b.size() - at) fail("region " + hex(static_cast<uint32_t>(at)) + " is outside the image");
    return Bytes(b.begin() + static_cast<std::ptrdiff_t>(at), b.begin() + static_cast<std::ptrdiff_t>(at + size));
}

// BLZ: footer u32[-8] = compressed length (bits 0-23) and footer length (bits 24-31),
// u32[-4] = how much the data grows. Tokens are read from the end towards the start;
// each flag byte describes 8 tokens, high bit first: 0 = one literal byte, 1 = a
// big-endian pair (length - 3) << 12 | (distance - 3) copying already written bytes.
Bytes blz_decompress(const Bytes& in) {
    size_t n = in.size();
    if (n < 8) fail("BLZ data too short");
    uint32_t info = get32(in, n - 8), extra = get32(in, n - 4);
    size_t footer = info >> 24, enc = info & 0xFFFFFF;
    if (enc > n || footer > enc) fail("bad BLZ footer");
    Bytes out(in);
    out.resize(n + extra);
    size_t src = n - footer, dst = out.size(), limit = n - enc;
    while (src > limit) {
        uint8_t flags = out[--src];
        for (int bit = 0; bit < 8 && src > limit; bit++, flags = static_cast<uint8_t>(flags << 1)) {
            if (flags & 0x80) {
                if (src < limit + 2) fail("truncated BLZ pair");
                src -= 2;
                uint32_t pair = out[src] | out[src + 1] << 8;
                size_t len = (pair >> 12) + 3, dist = (pair & 0xFFF) + 3;
                if (dst < len || dst - len < src || dst - 1 + dist >= out.size()) fail("bad BLZ pair");
                for (size_t i = 0; i < len; i++, dst--) out[dst - 1] = out[dst - 1 + dist];
            } else {
                if (dst < src || dst == 0) fail("BLZ output overran its input");
                out[--dst] = out[--src];
            }
        }
    }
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
    if (!in) fail("cannot read " + path.string());
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::istringstream f(line);
        std::string a, b, c, kind, key;
        f >> a >> b;
        if (a == "version") {
            for (const auto& v : kDsProtVersions)
                if (b == v.name) d.version = &v;
            if (!d.version) fail("unsupported DS Protect version " + b);
            continue;
        }
        f >> c >> kind >> key;
        ProtectedFunction p{a, static_cast<uint32_t>(std::stoul(b, nullptr, 0)),
                            static_cast<uint32_t>(std::stoul(c, nullptr, 0)), kind == "keyed", 0};
        if (kind != "keyed" && kind != "unkeyed") fail("bad line in " + path.string() + ": " + line);
        if (p.keyed) p.key = static_cast<uint32_t>(std::stoul(key, nullptr, 0));
        if (p.size % 4 || p.address % 4) fail("misaligned function in " + path.string() + ": " + line);
        d.functions.push_back(p);
    }
    if (!d.functions.empty() && !d.version) fail(path.string() + " has no version line");
    return d;
}

void apply_dsprot(const DsProt& d, const std::string& module, uint32_t base, Bytes& code) {
    for (const auto& p : d.functions) {
        if (p.overlay != module) continue;
        if (p.address < base || p.address - base + p.size > code.size())
            fail("DS Protect function " + hex(p.address) + " is outside " + module);
        std::vector<uint32_t> w(p.size / 4);
        size_t at = p.address - base;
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
    if (!in) fail("cannot read " + path.string());
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::istringstream f(line);
        std::string code, kind, a, b, c;
        f >> code >> kind >> a >> b >> c;
        auto number = [&](const std::string& text) {
            try {
                return static_cast<uint32_t>(std::stoul(text, nullptr, 0));
            } catch (const std::exception&) {
                fail("bad line in " + path.string() + ": " + line);
            }
        };
        if (kind == "stub") {
            if (code == game_code) v.stubs.push_back({number(a), number(b), number(c)});
        } else if (kind == "call") {
            if (code == game_code) v.calls.push_back({a, number(b)});
        } else {
            fail("bad line in " + path.string() + ": " + line);
        }
    }
    return v;
}

void copy_stubs(const Variants& v, uint32_t base, Bytes& code) {
    const Bytes before = code;
    for (const Stub& s : v.stubs) {
        if (s.from < base || s.to < base || s.from - base + s.size > code.size() || s.to - base + s.size > code.size())
            fail("stub " + hex(s.from) + " is outside the ARM9");
        std::copy_n(before.begin() + (s.from - base), s.size, code.begin() + (s.to - base));
    }
}

// ARM BL (cond != 0xF) and BLX (0xF, H in bit 24) with a 24-bit word offset from pc + 8.
void retarget_calls(const Variants& v, const std::string& module, uint32_t base, Bytes& code) {
    for (const CallSite& c : v.calls) {
        if (c.module != module) continue;
        if (c.address < base || c.address % 4 || c.address - base + 4 > code.size())
            fail("call " + hex(c.address) + " is outside " + module);
        const size_t at = c.address - base;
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
        const uint32_t distance = stub->to - (c.address + 8);
        if (!blx && distance % 4) fail("BL at " + hex(c.address) + " cannot reach " + hex(stub->to));
        uint32_t moved = (word & (blx ? 0xFE000000 : 0xFF000000)) | (distance >> 2 & 0xFFFFFF);
        if (blx) moved |= (distance >> 1 & 1) << 24;
        put32(code, at, moved);
    }
}

}  // namespace

void extract_cartridge(const fs::path& rom_path, const fs::path& out, const fs::path& dsprot_path,
                       const fs::path& variants_path) {
    const Bytes rom = read_file(rom_path);
    if (rom.size() < 0x200) fail(rom_path.string() + " is too small for a DS cartridge");
    DsProt dsprot = load_dsprot(dsprot_path);
    const Variants variants = load_variants(variants_path, std::string(rom.begin() + 0x0C, rom.begin() + 0x10));

    // ARM9
    const uint32_t arm9_ram = get32(rom, 0x28);
    Bytes arm9 = slice(rom, get32(rom, 0x20), get32(rom, 0x2C));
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
        size_t split = compressed_end - arm9_ram;
        if (split > arm9.size()) fail("bad compressed end in the ARM9");
        Bytes head = blz_decompress(Bytes(arm9.begin(), arm9.begin() + static_cast<std::ptrdiff_t>(split)));
        head.insert(head.end(), arm9.begin() + static_cast<std::ptrdiff_t>(split), arm9.end());
        arm9 = std::move(head);
        put32(arm9, params + 0x14, 0);
    }
    if (autoload < arm9_ram || autoload - arm9_ram > arm9.size()) fail("bad autoload start in the ARM9");
    size_t pos = autoload - arm9_ram;
    int other = 0;
    for (uint32_t e = list; e + 12 <= list_end; e += 12) {
        uint32_t ram = get32(arm9, e - arm9_ram), size = get32(arm9, e - arm9_ram + 4);
        Bytes block = slice(arm9, pos, size);
        pos += size;
        std::string name = ram < 0x02000000 ? "itcm" : ram >= 0x02700000 && ram < 0x02800000 ? "dtcm"
                                                                                           : "autoload" + std::to_string(other++);
        write_file(out / "arm9" / (name + ".bin"), block.data(), block.size());
    }
    copy_stubs(variants, arm9_ram, arm9);
    retarget_calls(variants, "main", arm9_ram, arm9);
    write_file(out / "arm9" / "arm9.bin", arm9.data(), autoload - arm9_ram);

    // Overlays
    const uint32_t fat = get32(rom, 0x48), fat_size = get32(rom, 0x4C);
    const uint32_t ovt = get32(rom, 0x50), ovt_size = get32(rom, 0x54);
    for (uint32_t e = 0; e + 32 <= ovt_size; e += 32) {
        uint32_t id = get32(rom, ovt + e), ram = get32(rom, ovt + e + 4), file = get32(rom, ovt + e + 0x18);
        uint32_t packed = get32(rom, ovt + e + 0x1C);
        if ((file + 1) * 8 > fat_size) fail("overlay " + std::to_string(id) + " has no file");
        uint32_t start = get32(rom, fat + file * 8), end = get32(rom, fat + file * 8 + 4);
        if (end < start) fail("overlay " + std::to_string(id) + " has a bad file entry");
        Bytes code = slice(rom, start, end - start);
        if (packed >> 24 & 1) {
            uint32_t csize = packed & 0xFFFFFF;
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
