// SHA-1 identifies cartridge dumps; SHA-256 checks downloads against sha256sums.txt and
// the pinned tool archives. Both follow FIPS 180-4.
#include <algorithm>
#include <cstring>

#include <ntr/common.h>

namespace ntr {

namespace {

constexpr size_t kBlockBytes = 64;

inline uint32_t rotl32(uint32_t x, unsigned s) { return (x << s) | (x >> (32 - s)); }
inline uint32_t rotr32(uint32_t x, unsigned s) { return (x >> s) | (x << (32 - s)); }

inline uint32_t read_be32(const uint8_t* src) {
    return (uint32_t(src[0]) << 24) | (uint32_t(src[1]) << 16) | (uint32_t(src[2]) << 8) | uint32_t(src[3]);
}

// Splits input into 64-byte blocks for `process`, keeping a partial block in `pending`
// between calls. `count` tracks the total number of bytes seen.
template <typename Process>
void absorb(uint8_t* pending, size_t& filled, uint64_t& count, const uint8_t* data, size_t len, Process process) {
    if (len == 0) return;
    count += len;
    if (filled != 0) {
        const size_t room = kBlockBytes - filled;
        const size_t chunk = len < room ? len : room;
        std::memcpy(pending + filled, data, chunk);
        filled += chunk;
        data += chunk;
        len -= chunk;
        if (filled != kBlockBytes) return;
        process(pending);
        filled = 0;
    }
    while (len >= kBlockBytes) {
        process(data);
        data += kBlockBytes;
        len -= kBlockBytes;
    }
    if (len != 0) std::memcpy(pending, data, len);
    filled = len;
}

// Builds the final padding (0x80, zero bytes, 64-bit big-endian message length in bits)
// into `tail`; returns how many bytes of it to feed.
size_t make_tail(size_t filled, uint64_t count, uint8_t (&tail)[kBlockBytes + 8]) {
    std::memset(tail, 0, sizeof tail);
    tail[0] = 0x80;
    const size_t zeros_end = (filled < 56 ? 56 : 56 + kBlockBytes) - filled;
    const uint64_t bit_length = count * 8;
    for (size_t i = 0; i < 8; i++) tail[zeros_end + i] = uint8_t(bit_length >> (8 * (7 - i)));
    return zeros_end + 8;
}

std::string digest_hex(const uint32_t* state, size_t words) {
    static const char kDigits[] = "0123456789abcdef";
    std::string text;
    text.reserve(words * 8);
    for (size_t w = 0; w < words; w++) {
        for (int shift = 28; shift >= 0; shift -= 4) text += kDigits[(state[w] >> shift) & 0xF];
    }
    return text;
}

constexpr uint32_t kRound256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

}  // namespace

// --- SHA-1 ----------------------------------------------------------------------------

void Sha1::update(const uint8_t* p, size_t n) {
    absorb(block_, used_, total_, p, n, [this](const uint8_t* blk) { compress(blk); });
}

std::string Sha1::hex() {
    uint8_t tail[kBlockBytes + 8];
    const size_t tail_len = make_tail(used_, total_, tail);
    update(tail, tail_len);
    return digest_hex(h_, 5);
}

void Sha1::compress(const uint8_t* p) {
    uint32_t sched[80];
    for (int t = 0; t < 16; t++) sched[t] = read_be32(p + 4 * t);
    for (int t = 16; t < 80; t++) sched[t] = rotl32(sched[t - 3] ^ sched[t - 8] ^ sched[t - 14] ^ sched[t - 16], 1);

    // v[0..4] = a..e
    uint32_t v[5];
    std::copy(h_, h_ + 5, v);
    for (int t = 0; t < 80; t++) {
        uint32_t mix, constant;
        switch (t / 20) {
            case 0: mix = (v[1] & v[2]) | (~v[1] & v[3]); constant = 0x5A827999; break;
            case 1: mix = v[1] ^ v[2] ^ v[3]; constant = 0x6ED9EBA1; break;
            case 2: mix = (v[1] & v[2]) | (v[1] & v[3]) | (v[2] & v[3]); constant = 0x8F1BBCDC; break;
            default: mix = v[1] ^ v[2] ^ v[3]; constant = 0xCA62C1D6; break;
        }
        const uint32_t next = rotl32(v[0], 5) + mix + v[4] + constant + sched[t];
        v[4] = v[3];
        v[3] = v[2];
        v[2] = rotl32(v[1], 30);
        v[1] = v[0];
        v[0] = next;
    }
    for (int i = 0; i < 5; i++) h_[i] += v[i];
}

// --- SHA-256 --------------------------------------------------------------------------

void Sha256::update(const uint8_t* p, size_t n) {
    absorb(block_, used_, total_, p, n, [this](const uint8_t* blk) { compress(blk); });
}

std::string Sha256::hex() {
    uint8_t tail[kBlockBytes + 8];
    const size_t tail_len = make_tail(used_, total_, tail);
    update(tail, tail_len);
    return digest_hex(h_, 8);
}

void Sha256::compress(const uint8_t* p) {
    uint32_t sched[64];
    for (int t = 0; t < 16; t++) sched[t] = read_be32(p + 4 * t);
    for (int t = 16; t < 64; t++) {
        const uint32_t x = sched[t - 15], y = sched[t - 2];
        const uint32_t sigma0 = rotr32(x, 7) ^ rotr32(x, 18) ^ (x >> 3);
        const uint32_t sigma1 = rotr32(y, 17) ^ rotr32(y, 19) ^ (y >> 10);
        sched[t] = sched[t - 16] + sigma0 + sched[t - 7] + sigma1;
    }

    // v[0..7] = a..h
    uint32_t v[8];
    std::copy(h_, h_ + 8, v);
    for (int t = 0; t < 64; t++) {
        const uint32_t e = v[4], a = v[0];
        const uint32_t big_sigma1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        const uint32_t choose = (e & v[5]) ^ (~e & v[6]);
        const uint32_t temp1 = v[7] + big_sigma1 + choose + kRound256[t] + sched[t];
        const uint32_t big_sigma0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        const uint32_t majority = (a & v[1]) ^ (a & v[2]) ^ (v[1] & v[2]);
        const uint32_t temp2 = big_sigma0 + majority;
        for (int i = 7; i > 0; i--) v[i] = v[i - 1];  // h=g ... b=a
        v[4] += temp1;                                // e = d + temp1
        v[0] = temp1 + temp2;
    }
    for (int i = 0; i < 8; i++) h_[i] += v[i];
}

std::string sha256_file(const std::string& path) {
    uint64_t size = 0;
    const uint8_t* mapped = map_file(path, size);
    if (mapped == nullptr) {
        std::error_code ec;
        const std::filesystem::path p = fs_path(path);
        if (std::filesystem::is_regular_file(p, ec) && !ec && std::filesystem::file_size(p, ec) == 0 && !ec) {
            if (FILE* f = open_file(p, "rb")) {
                std::fclose(f);
                Sha256 hasher;
                return hasher.hex();
            }
        }
        return "";
    }
    Sha256 hasher;
    hasher.update(mapped, size_t(size));
    unmap_file(mapped, size);
    return hasher.hex();
}

}  // namespace ntr
