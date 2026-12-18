// Host-side reader for the game's EEPROM save (see ntr/savedata.h for the format).
#include <algorithm>
#include <cstring>

#include <ntr/common.h>
#include <ntr/savedata.h>

namespace ntr {

namespace {

// IE3 layout.
constexpr size_t kCopySize = 0x8000;           // one save copy per 32 KiB half
constexpr uint32_t kCipherLength = 0x7F80;     // bytes passed to the game's decryption
constexpr uint32_t kSupportedSchema = 0x24;
constexpr size_t kRecordHeaderOffset = 0x2E;   // SRecordHeader follows SRecordInfo
// Bit positions inside st_data (counted from kRecordHeaderOffset), schema 0x24.
constexpr uint32_t kTeamMembersBit = 89483;    // TeamData.team_member[0].unitno_, 16 entries of 12 bits
constexpr uint32_t kTeamMemberCount = 16;
constexpr uint32_t kUnitSavesBit = 32683;      // UnitData.unit_save[0]
constexpr uint32_t kUnitSaveBits = 562;        // size of one unit_save
constexpr uint32_t kUnitSaveCount = 100;
constexpr uint32_t kUnitNumberBit = 20;        // unit number, 12 bits wide
constexpr uint32_t kShirtNumberBit = 507;      // shirt number, 5 bits wide

// IE1 / IE2 layout.
constexpr uint32_t kIeSaveVersion = 0x19150A04u;
constexpr size_t kIe2SummaryBlock = 0x40;
constexpr size_t kIe2SummaryBlockSize = 0x80;
constexpr size_t kIeSummaryTeamOffset = 0x34;  // offset inside the 0x80-byte summary block (0x40 + 0x34 = 0x74)
constexpr size_t kEuTeamNameSize = 16;
// Japanese IE1 (2008, YEEJ, "INAZUMA_ELEVEN\0") stores three 0x5540-byte slots at 0x0040,
// 0x5580, and 0xAAC0 with active flags at header[0x24..0x27], a 32-byte Shift-JIS area/team
// name at block + 0x34, and a monotonic save counter at block + 0x54.
constexpr size_t kYeejSlots = 3;
constexpr size_t kYeejSlotStride = 0x5540;
constexpr size_t kYeejSaveCountOffset = 0x54;
constexpr size_t kYeejTeamNameSize = 32;

static_assert(kIe2SummaryBlock + kYeejSlots * kYeejSlotStride == kSaveDataSize);
static_assert(kIeSummaryTeamOffset + kYeejTeamNameSize <= kIe2SummaryBlockSize);
static_assert(kYeejSaveCountOffset + 4 <= kIe2SummaryBlockSize);
static_assert(sizeof(SaveSummary::team) > kYeejTeamNameSize && sizeof(SaveSummary::team) > kEuTeamNameSize);

// Bytes 4..0x13 hold the magic and are left alone by the cipher.
bool is_plain_byte(uint32_t i) { return i >= 4 && i <= 0x13; }

uint32_t next_random(uint32_t state) { return state * 0x5D588B65u + 0x269EC3u; }

// Scales a 16-bit random value into [0, range) the way the game does; range 0 keeps it.
uint32_t scale_random(uint32_t value16, uint32_t range) { return range ? (value16 * range) >> 16 : value16; }

uint8_t rotate_right8(uint8_t value, uint32_t amount) {
    const uint32_t doubled = uint32_t(value) << 8 | value;
    return uint8_t(doubled >> amount);
}

// The game's in-place decryption (routine at 0x0205ffb0, mode 0) of `length` bytes.
// The 12 key bytes are scattered in the data; the last 12 bytes fill the holes they leave.
// Fails if a key position falls outside the data.
bool decrypt_copy(uint8_t* buf, uint32_t length) {
    const uint32_t body = length - 12;
    const uint32_t range = (body & 0xFFFF) >> 4;

    uint32_t rng = 0xB5BDCF5Au;
    uint32_t pos = 0x20 + scale_random(rng >> 16, range);
    uint8_t key[12];
    for (uint32_t k = 0; k < 12; k++) {
        rng = next_random(rng);
        pos += scale_random(rng >> 16, range) + 2;
        if (pos >= body) return false;
        key[k] = buf[pos];
        buf[pos] = buf[body + k];
    }
    uint32_t shuffle_state = load32(key);
    uint32_t xor_state = load32(key + 4);
    uint32_t rotate_state = load32(key + 8);

    uint16_t offsets[256];
    for (uint16_t& entry : offsets) {
        shuffle_state = next_random(shuffle_state);
        entry = uint16_t(shuffle_state >> 16);
    }

    // Undo the byte shuffle.
    for (uint32_t i = 0; i < body; i++) {
        const uint32_t j = (i + ((body * offsets[i & 0xFF]) >> 16)) % body;
        if (is_plain_byte(i) || is_plain_byte(j)) continue;
        std::swap(buf[i], buf[j]);
    }
    // Undo the XOR stream.
    for (uint32_t i = 0; i < body; i++) {
        xor_state = next_random(xor_state);
        if (!is_plain_byte(i)) buf[i] ^= uint8_t(xor_state >> 24);
    }
    // Undo the per-byte rotation.
    for (uint32_t i = 0; i < body; i++) {
        rotate_state = next_random(rotate_state);
        if (!is_plain_byte(i)) buf[i] = rotate_right8(buf[i], rotate_state >> 29);
    }
    return true;
}

bool all_bytes_are(const uint8_t* begin, const uint8_t* end, uint8_t value) {
    return std::all_of(begin, end, [value](uint8_t b) { return b == value; });
}

void populate_ie2_summary(SaveSummary& summary, const uint8_t* block, size_t team_len) {
    const uint8_t* fields = block + 0x10;
    summary.empty = false;
    summary.unknown = false;
    summary.play_frames = load32(fields);
    summary.chapter = std::min<int>(fields[4], 10);
    summary.finished = fields[4] > 10;
    summary.level = fields[5];
    summary.members = fields[7];
    std::memcpy(summary.user, fields + 0x0C, sizeof summary.user);
    std::memset(summary.team, 0, sizeof summary.team);
    std::memcpy(summary.team, block + kIeSummaryTeamOffset, std::min(team_len, sizeof summary.team - 1));
}

// Inazuma Eleven 2 and 1: unencrypted save with a CRC-checked 0x80-byte summary block per slot.
// EU IE1 and IE2 hold a single slot at 0x40; Japanese IE1 (YEEJ) holds three 0x5540-byte slots
// at 0x0040, 0x5580, and 0xAAC0 with active flags at header[0x24..0x27] and selects the newest
// valid occupied slot by (save_count, play_frames).
SaveSummary read_ie2_save(const uint8_t* data, bool is_yeej) {
    SaveSummary summary;
    summary.valid = true;
    const bool has_real_header =
        load32(data + 0x18) == kIeSaveVersion && load32(data + 0x1C) == uint32_t(kIe2SummaryBlock);

    if (is_yeej) {
        const bool any_flag = data[0x24] != 0 || data[0x25] != 0 || data[0x26] != 0;
        if (has_real_header && !any_flag) return summary;  // formatted header with all three slots empty or deleted

        const uint8_t* best = nullptr;
        uint32_t best_count = 0;
        uint32_t best_frames = 0;
        bool saw_bad = false;
        for (size_t slot = 0; slot < kYeejSlots; ++slot) {
            if ((has_real_header || any_flag) && data[0x24 + slot] == 0) continue;
            const uint8_t* block = data + kIe2SummaryBlock + slot * kYeejSlotStride;
            if (all_bytes_are(block, block + kIe2SummaryBlockSize, 0xFF)) continue;
            if (load32(block) != crc32_bytes(block + 4, kIe2SummaryBlockSize - 4)) {
                saw_bad = true;
                continue;
            }
            const uint32_t save_count = load32(block + kYeejSaveCountOffset);
            const uint32_t play_frames = load32(block + 0x10);
            if (!best || save_count > best_count || (save_count == best_count && play_frames > best_frames)) {
                best = block;
                best_count = save_count;
                best_frames = play_frames;
            }
        }
        if (best) populate_ie2_summary(summary, best, kYeejTeamNameSize);
        else if (saw_bad) summary.unknown = true;
        return summary;
    }

    if (has_real_header && data[0x24] == 0) return summary;  // never saved or deleted in-game
    const uint8_t* block = data + kIe2SummaryBlock;
    if (all_bytes_are(block, block + kIe2SummaryBlockSize, 0xFF)) return summary;  // nothing saved yet
    if (load32(block) != crc32_bytes(block + 4, kIe2SummaryBlockSize - 4)) {
        summary.unknown = true;
        return summary;
    }
    populate_ie2_summary(summary, block, kEuTeamNameSize);
    return summary;
}

// Reads LSB-first bit fields from a decrypted record, ignoring bits past `limit`.
class BitReader {
public:
    BitReader(const uint8_t* bytes, uint32_t limit) : bytes_(bytes), limit_(limit) {}
    uint32_t read(uint32_t first_bit, int width) const {
        uint32_t result = 0;
        for (int k = 0; k < width; k++) {
            const uint32_t bit = first_bit + uint32_t(k);
            if (bit >= limit_) break;
            const uint32_t value = (bytes_[bit >> 3] >> (bit & 7)) & 1u;
            result |= value << k;
        }
        return result;
    }

private:
    const uint8_t* bytes_;
    uint32_t limit_;
};

}  // namespace

SaveSummary read_save_data(const uint8_t* data, size_t size) {
    SaveSummary summary;
    if (!data || size < kSaveDataSize) return summary;
    if (all_bytes_are(data, data + kSaveDataSize, 0xFF)) {
        summary.valid = true;
        summary.blank = true;
        return summary;
    }

    // Inazuma Eleven 1 ("INAZUMA_11_EU" and Japanese "INAZUMA_ELEVEN\0") shares IE2's summary
    // block format (play time, chapter, level, members, player name, area/team name); Japanese
    // YEEJ stores three 0x5540-byte slots at 0x0040, 0x5580, and 0xAAC0. The Japanese magic is
    // compared with its terminating zero so "INAZUMA_ELEVEN3" still falls through to IE3.
    static const char kIe2Magic[] = "INAZUMA2_";
    static const char kIe1Magic[] = "INAZUMA_11";
    static const char kIe1JpMagic[] = "INAZUMA_ELEVEN";
    const bool is_yeej = std::memcmp(data + 4, kIe1JpMagic, sizeof kIe1JpMagic) == 0;
    const bool is_ie1_eu = std::memcmp(data + 4, kIe1Magic, sizeof kIe1Magic - 1) == 0;
    const bool is_ie2 = std::memcmp(data + 4, kIe2Magic, sizeof kIe2Magic - 1) == 0;
    if (is_ie2 || is_ie1_eu || is_yeej)
        return read_ie2_save(data, is_yeej);

    // Inazuma Eleven 3: two encrypted copies; keep the newest one that decrypts.
    static const char kIe3Magic[] = "INAZUMA_ELEVEN3";  // compared with its terminating zero
    std::vector<uint8_t> copies[2];
    const uint8_t* newest = nullptr;
    for (int which = 0; which < 2; which++) {
        std::vector<uint8_t>& copy = copies[which];
        const uint8_t* src = data + which * kCopySize;
        copy.assign(src, src + kCopySize);
        if (std::memcmp(copy.data() + 4, kIe3Magic, sizeof kIe3Magic) != 0) continue;
        summary.valid = true;
        // Created but never written: everything past the first 0x80 bytes is still zero.
        if (all_bytes_are(copy.data() + 0x80, copy.data() + 0x100, 0)) continue;
        if (!decrypt_copy(copy.data(), kCipherLength)) continue;
        if (load32(copy.data() + 0x18) != kSupportedSchema) {
            summary.unknown = true;
            continue;
        }
        // Save counters are compared as the game does: 8-bit difference, wrapping.
        if (newest != nullptr) {
            const uint8_t delta = uint8_t(load32(copy.data() + 0x14) - load32(newest + 0x14));
            if (delta & 0x80) continue;
        }
        newest = copy.data();
    }
    if (newest == nullptr) return summary;

    const uint8_t* record = newest + kRecordHeaderOffset;
    summary.empty = false;
    summary.unknown = false;
    summary.play_frames = load32(record + 0x10);
    summary.chapter = int8_t(record[0x14]);
    summary.level = record[0x15];
    summary.members = record[0x17];
    std::memcpy(summary.user, record + 0x1C, sizeof summary.user);

    // Only the decrypted part of the copy is read.
    const BitReader bits(record, uint32_t(kCopySize - 0x80 - kRecordHeaderOffset) * 8);
    for (uint32_t u = 0; u < kUnitSaveCount; u++) {
        const uint32_t base = kUnitSavesBit + u * kUnitSaveBits;
        const uint16_t unit = uint16_t(bits.read(base + kUnitNumberBit, 12));
        summary.shirt[unit] = bits.read(base + kShirtNumberBit, 5);  // unit 0 gets an entry too
        if (unit != 0) summary.units.push_back(unit);
    }
    for (uint32_t m = 0; m < kTeamMemberCount; m++) {
        const uint16_t unit = uint16_t(bits.read(kTeamMembersBit + m * 12, 12));
        if (unit != 0) summary.team_units.push_back(unit);
    }
    return summary;
}

}  // namespace ntr
