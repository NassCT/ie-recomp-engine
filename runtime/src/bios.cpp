// The ARM9 BIOS calls (SWI) games use, done on the host instead of running BIOS code.
#include <cstdint>

#include "runtime.h"

namespace ntr {

namespace {

// LZ77 (type 0x10): a header word with the output size, then groups of eight items led by
// a flag byte, most significant bit first: 0 copies a byte, 1 copies 3-18 bytes from up
// to 4096 bytes back in the output.
void lz77_decompress(uint32_t src, uint32_t dst) {
    const uint32_t size = rd32(src) >> 8;
    src += 4;
    uint32_t done = 0;
    while (done < size) {
        uint32_t flags = rd8(src++);
        for (int k = 0; k < 8 && done < size; k++, flags <<= 1) {
            if (!(flags & 0x80)) {
                wr8(dst + done++, rd8(src++));
                continue;
            }
            const uint32_t hi = rd8(src++), lo = rd8(src++);
            const uint32_t length = (hi >> 4) + 3;
            const uint32_t back = ((hi & 0x0F) << 8 | lo) + 1;
            for (uint32_t n = 0; n < length && done < size; n++, done++) wr8(dst + done, rd8(dst + done - back));
        }
    }
}

// Run length (type 0x30): a flag byte with bit 7 set repeats the next byte 3-130 times,
// clear copies the next 1-128 bytes.
void rl_decompress(uint32_t src, uint32_t dst) {
    const uint32_t size = rd32(src) >> 8;
    src += 4;
    uint32_t done = 0;
    while (done < size) {
        const uint32_t flag = rd8(src++);
        if (flag & 0x80) {
            const uint8_t value = rd8(src++);
            for (uint32_t n = (flag & 0x7F) + 3; n && done < size; n--) wr8(dst + done++, value);
        } else {
            for (uint32_t n = (flag & 0x7F) + 1; n && done < size; n--) wr8(dst + done++, rd8(src++));
        }
    }
}

// CRC-16, reflected polynomial 0xA001.
uint16_t crc16(uint16_t crc, uint32_t addr, uint32_t size) {
    for (uint32_t i = 0; i < size; i++) {
        crc = uint16_t(crc ^ rd8(addr + i));
        for (int b = 0; b < 8; b++) crc = uint16_t((crc >> 1) ^ (crc & 1 ? 0xA001 : 0));
    }
    return crc;
}

// Largest r with r * r <= v.
uint32_t isqrt(uint32_t v) {
    uint32_t r = 0;
    for (uint32_t bit = 1u << 15; bit; bit >>= 1) {
        const uint32_t t = r | bit;
        if (uint64_t(t) * t <= v) r = t;
    }
    return r;
}

void divide(Cpu& c) {
    const int32_t num = int32_t(c.r[0]), den = int32_t(c.r[1]);
    if (den == 0) unhandled(c, 0, "SWI Div by zero");
    int32_t quot = num, rem = 0;
    if (!(num == INT32_MIN && den == -1)) {  // the one overflowing case keeps num, 0
        quot = num / den;
        rem = num % den;
    }
    c.r[0] = uint32_t(quot);
    c.r[1] = uint32_t(rem);
    c.r[3] = quot < 0 ? uint32_t(0) - uint32_t(quot) : uint32_t(quot);
}

// CpuSet: r2 bits 0-20 count, bit 24 fill from one unit, bit 26 words instead of halfwords.
void cpu_set(uint32_t src, uint32_t dst, uint32_t control) {
    const uint32_t count = control & 0x1FFFFF;
    const bool fill = control & (1u << 24);
    const uint32_t unit = control & (1u << 26) ? 4 : 2;
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t from = fill ? src : src + i * unit;
        if (unit == 4) wr32(dst + i * 4, rd32(from));
        else wr16(dst + i * 2, rd16(from));
    }
}

// CpuFastSet: words, in whole blocks of eight.
void cpu_fast_set(uint32_t src, uint32_t dst, uint32_t control) {
    const uint32_t count = ((control & 0x1FFFFF) + 7) & ~7u;
    const bool fill = control & (1u << 24);
    for (uint32_t i = 0; i < count; i++) wr32(dst + i * 4, rd32(fill ? src : src + i * 4));
}

}  // namespace

void swi(Cpu& c, uint32_t number) {
    switch (number) {
        case 0x03: break;  // WaitByLoop: time is not counted in loops
        case 0x09: divide(c); break;
        case 0x0B: cpu_set(c.r[0], c.r[1], c.r[2]); break;
        case 0x0C: cpu_fast_set(c.r[0], c.r[1], c.r[2]); break;
        case 0x0D: c.r[0] = isqrt(c.r[0]); break;
        case 0x0E: c.r[0] = crc16(uint16_t(c.r[0]), c.r[1], c.r[2]); break;
        case 0x0F: c.r[0] = 0; break;  // IsDebugger
        case 0x11:  // LZ77UnCompWram
        case 0x12: lz77_decompress(c.r[0], c.r[1]); break;  // LZ77UnCompVram
        case 0x14:  // RLUnCompWram
        case 0x15: rl_decompress(c.r[0], c.r[1]); break;  // RLUnCompVram
        default:
            NTR_LOG("[bios] swi %02X not implemented\n", number);
            unhandled(c, 0, "unimplemented SWI");
    }
}

}  // namespace ntr
