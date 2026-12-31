// Host-side hooks for guest functions named in the game's hle.tsv. A hook receives the
// translated original as `orig`: it can call it around its own work or skip it entirely.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <ntr/nitro.h>

#include "game.h"
#include "game_files.h"
#include "runtime.h"

namespace ntr {

namespace {

// 64-bit values travel in register pairs, low word first (r0:r1, r2:r3).
uint64_t join64(uint32_t low, uint32_t high) { return (uint64_t(high) << 32) | low; }
uint64_t arg_a(const Cpu& c) { return join64(c.r[0], c.r[1]); }
uint64_t arg_b(const Cpu& c) { return join64(c.r[2], c.r[3]); }

void return64(Cpu& c, uint64_t value) {
    c.r[0] = uint32_t(value);
    c.r[1] = uint32_t(value >> 32);
}

#ifdef NTR_IE3_JP_TEXT_HOOKS
// Copies a guest structure of `size` bytes.
std::vector<uint8_t> load_bytes(uint32_t address, uint32_t size) {
    std::vector<uint8_t> bytes(size);
    for (uint32_t k = 0; k < size; k++) bytes[k] = rd8(address + k);
    return bytes;
}

void store_bytes(uint32_t address, const std::vector<uint8_t>& bytes) {
    for (uint32_t k = 0; k < bytes.size(); k++) wr8(address + k, bytes[k]);
}

// True when `ret` is the return address of the instruction `call` in overlay `overlay`,
// that is, when the hooked function was called from that particular place.
bool called_from(const Cpu& c, uint32_t overlay, uint32_t ret, uint32_t call) {
    return c.r[14] == ret && overlay_active_at(overlay, ret) && rd32(ret - 4) == call;
}
#endif

}  // namespace

void hle_nop(Cpu&, GuestFn) {}

// ---------------------------------------------------------------------------------------
// Compiler runtime helpers (64-bit and 32-bit integer arithmetic). A zero divisor leaves
// the registers as they were, like the guest routines do.

void hle_ll_mul(Cpu& c, GuestFn) { return64(c, arg_a(c) * arg_b(c)); }

void hle_ll_sdiv(Cpu& c, GuestFn) {
    const int64_t dividend = int64_t(arg_a(c)), divisor = int64_t(arg_b(c));
    if (divisor == 0) return;
    if (divisor == -1 && dividend == INT64_MIN) return64(c, uint64_t(dividend));  // overflows: wraps to itself
    else return64(c, uint64_t(dividend / divisor));
}

void hle_ll_mod(Cpu& c, GuestFn) {
    const int64_t dividend = int64_t(arg_a(c)), divisor = int64_t(arg_b(c));
    if (divisor == 0) return;
    if (divisor == -1 && dividend == INT64_MIN) return64(c, 0);
    else return64(c, uint64_t(dividend % divisor));
}

void hle_ull_div(Cpu& c, GuestFn) {
    const uint64_t divisor = arg_b(c);
    if (divisor != 0) return64(c, arg_a(c) / divisor);
}

void hle_ull_mod(Cpu& c, GuestFn) {
    const uint64_t divisor = arg_b(c);
    if (divisor != 0) return64(c, arg_a(c) % divisor);
}

// r0 = quotient, r1 = remainder.
void hle_s32_div(Cpu& c, GuestFn) {
    const int32_t dividend = int32_t(c.r[0]), divisor = int32_t(c.r[1]);
    if (divisor == 0) return;
    const int32_t quotient = (divisor == -1 && dividend == INT32_MIN) ? dividend : dividend / divisor;
    c.r[1] = uint32_t(dividend) - uint32_t(quotient) * uint32_t(divisor);
    c.r[0] = uint32_t(quotient);
}

void hle_u32_div(Cpu& c, GuestFn) {
    const uint32_t dividend = c.r[0], divisor = c.r[1];
    if (divisor == 0) return;
    c.r[0] = dividend / divisor;
    c.r[1] = dividend % divisor;
}

// ---------------------------------------------------------------------------------------
// OS and card

void hle_os_halt(Cpu& c, GuestFn) { wait_for_interrupt(c); }

#ifdef NTR_CARDI_COMMON
// NitroSDK 4.2 CARDi_ReadRomWithCPU(CARDRomStat* p): src, dst and len live in cardi_common
// (+0x1C, +0x20, +0x24) instead of registers.
void hle_card_read_cpu(Cpu&, GuestFn) {
    static const bool trace = std::getenv("NTR_LOG_CARD") != nullptr;
    const uint32_t common = NTR_CARDI_COMMON;
    const uint32_t src = rd32(common + 0x1C), dst = rd32(common + 0x20), len = rd32(common + 0x24);
    if (trace) NTR_LOG("[card] rom read %08X -> %08X, %u bytes\n", src, dst, len);
    if (len > 0) {
        std::vector<uint8_t> data(len);
        rom_read(src, data.data(), len);
        guest_copy_in(dst, data.data(), len);
        text_hd_names_read(src, dst, len);
        wr32(common + 0x1C, src + len);
        wr32(common + 0x20, dst + len);
        wr32(common + 0x24, 0);
    }
}
#else
// CPU read of the cartridge ROM: (unused, dst, src, len), returns len.
void hle_card_read_cpu(Cpu& c, GuestFn) {
    static const bool trace = std::getenv("NTR_LOG_CARD") != nullptr;
    const uint32_t dst = c.r[1], src = c.r[2], len = c.r[3];
    if (trace) NTR_LOG("[card] rom read %08X -> %08X, %u bytes\n", src, dst, len);
    std::vector<uint8_t> data(len);
    rom_read(src, data.data(), len);
    guest_copy_in(dst, data.data(), len);
    text_hd_names_read(src, dst, len);
    c.r[0] = len;
}
#endif

// No DMA channel: the game falls back to CPU reads.
void hle_card_no_dma(Cpu& c, GuestFn) { c.r[0] = 0; }

// ---------------------------------------------------------------------------------------
// File system and overlays

// A .SAD file (a sound stream) is passed on to the sound driver, with its loop flag (byte
// 0x31 of its "sadl" header, read from the cartridge), for the music mods.
static void stream_opened(const char* path) {
    std::string file = path;
    const size_t dot = file.rfind('.');
    if (dot == std::string::npos || file.size() - dot != 4) return;
    std::string ext = file.substr(dot + 1);
    for (char& ch : ext) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    if (ext != "sad") return;
    if (file.rfind("rom:", 0) == 0) file = file.substr(4);
    while (!file.empty() && file[0] == '/') file = file.substr(1);
    // The file as the game reads it (a mod may replace it): its header says whether it loops.
    bool loops = true;
    if (const NitroFile* f = game_file_find(file); f && f->end - f->start > 0x40) {
        const uint32_t entry = rom_read32(0x48) + uint32_t(f->id) * 8;
        const uint32_t start = rom_read32(entry), end = rom_read32(entry + 4);
        uint8_t header[0x40];
        if (end > start && end - start >= sizeof header) {
            rom_read(start, header, sizeof header);
            if (std::memcmp(header, "sadl", 4) == 0) loops = header[0x31] != 0;
        }
    }
    const size_t slash = file.rfind('/');
    const size_t start = slash == std::string::npos ? 0 : slash + 1;
    sound_stream_opened(file.substr(start, file.rfind('.') - start), loops);
}

// Opened files are logged to the log file only, as a trail of what the game was doing.
void hle_fs_open_file(Cpu& c, GuestFn orig) {
    char name[128] = {};
    const uint32_t src = c.r[1];
    for (uint32_t k = 0; k + 1 < sizeof name; k++) {
        name[k] = char(rd8(src + k));
        if (name[k] == '\0') break;
    }
    orig(c);
    const NitroFile* file = c.r[0] ? game_file_find(name) : nullptr;
    const std::string origin = file ? game_file_origin(file->id) : std::string();
    log_detail("[fs] open %s%s%s%s\n", name, c.r[0] ? "" : " (absent)", origin.empty() ? "" : " from ", origin.c_str());
    if (c.r[0]) stream_opened(name);
}

void hle_fs_open_file_fast(Cpu& c, GuestFn orig) {
    const uint32_t file_id = c.r[2];
    orig(c);
    const std::string origin = c.r[0] ? game_file_origin(uint16_t(file_id)) : std::string();
    log_detail("[fs] open file id %u%s%s%s\n", file_id, c.r[0] ? "" : " (absent)", origin.empty() ? "" : " from ",
               origin.c_str());
}

// The translated code of every overlay is always present; this tells the dispatcher which
// overlay now owns its address range (r0 points to the overlay info, id first). Ending an
// overlay changes nothing: its code stays callable until another one is loaded there.
void hle_fs_start_overlay(Cpu& c, GuestFn orig) {
    overlay_set_active(rd32(c.r[0]), true);
    orig(c);
}

#ifdef NTR_IE3_JP_TEXT_HOOKS
// ---------------------------------------------------------------------------------------
// Text drawing (Font_DrawString) — IE3-JP specific addresses (unused on IE1/IE2)

namespace {

// Name entry field (overlay 55): one letter per 12 px box, boxes 13 px apart. The original
// font advances 11 px per letter (+2 spacing = 13); a translated font is narrower, so each
// letter is drawn on its own at its box.
constexpr uint32_t kNameOverlay = 55;
constexpr uint32_t kNameRet = 0x0211B140;   // return address of its "blx r5"
constexpr uint32_t kNameCall = 0xE12FFF35;  // blx r5
constexpr int kBoxPitch = 13;
constexpr int kBoxWidth = 12;
constexpr int kOriginalAdvance = 11;
constexpr uint32_t kGetGlyphIndex = 0x020182AC;
constexpr uint32_t kGetGlyphWidths = 0x020182F4;
constexpr uint32_t kMissingGlyph = 0xFFFF;

// Objective text (overlay 0): drawn into a 64 px canvas shown by sprites 16 rows apart.
// With the font's line spacing of 5 the lines are 17 rows apart and drift; 4 keeps them
// aligned with the sprites.
constexpr uint32_t kObjectiveOverlay = 0;
constexpr uint32_t kObjectiveRet = 0x020C739C;   // return address of its "blx r4"
constexpr uint32_t kObjectiveCall = 0xE12FFF34;  // blx r4
constexpr uint32_t kObjectiveLineSpacing = 4;
constexpr uint32_t kFontLineSpacingField = 0x18;

// Texts kept in the save (place, label, objective) are copies of the block at
// kSavedTextBlock. Before such a text is drawn, saved_text_fix swaps in the text of the
// script version in use, so a save from another language still reads correctly.
struct SavedTextSite {
    uint32_t ret;     // return address of the draw call
    uint32_t call;    // the "blx" instruction there
    uint32_t offset;  // field in the saved block
    uint32_t size;
};
constexpr uint32_t kSavedTextBlock = 0x020AA044;
constexpr SavedTextSite kSavedTextSites[] = {
    {0x020C7558, 0xE12FFF3C, 0x44, 0x20},          // place
    {0x020C747C, 0xE12FFF36, 0x76, 0x10},          // label
    {kObjectiveRet, kObjectiveCall, 0x86, 0x40},   // objective
};

void refresh_saved_text(const Cpu& c) {
    for (const SavedTextSite& site : kSavedTextSites) {
        if (called_from(c, kObjectiveOverlay, site.ret, site.call)) {
            saved_text_fix(c.r[3], kSavedTextBlock + site.offset, site.size);
            return;
        }
    }
}

// Horizontal offset of a letter inside its box, from the font's width entry (left bearing,
// glyph width, advance) looked up through the game's own functions.
int box_offset(Cpu& c, uint32_t font, uint32_t code) {
    c.r[0] = font + 4;
    c.r[1] = code;
    call_address(c, kGetGlyphIndex);
    uint32_t glyph = c.r[0];
    if (glyph == kMissingGlyph) glyph = rd16(rd32(font + 4) + 2);  // the font's fallback glyph

    c.r[0] = font + 4;
    c.r[1] = glyph;
    call_address(c, kGetGlyphWidths);
    const uint32_t widths = c.r[0];
    if (int8_t(rd8(widths + 2)) == kOriginalAdvance) return 0;  // placed as the game does
    return (kBoxWidth - rd8(widths + 1)) / 2 - int8_t(rd8(widths));  // centred by its ink
}

// Shift-JIS: printable ASCII and half-width katakana are one byte, the rest two.
bool single_byte_char(uint8_t lead) { return (lead >= 0x20 && lead <= 0x7E) || (lead >= 0xA1 && lead <= 0xDF); }

}  // namespace

void hle_font_draw_string(Cpu& c, GuestFn orig) {
    refresh_saved_text(c);

    if (called_from(c, kObjectiveOverlay, kObjectiveRet, kObjectiveCall)) {
        const uint32_t lr = c.r[14];
        const uint32_t spacing_field = c.r[0] + kFontLineSpacingField;
        const uint32_t saved_spacing = rd32(spacing_field);
        wr32(spacing_field, kObjectiveLineSpacing);
        orig(c);
        wr32(spacing_field, saved_spacing);
        c.r[14] = lr;
        return;
    }

    if (!called_from(c, kNameOverlay, kNameRet, kNameCall) || c.r[3] == 0) {
        orig(c);
        return;
    }

    // Draw letter by letter, cutting the string after each one for the call.
    const uint32_t font = c.r[0], x = c.r[1], y = c.r[2], lr = c.r[14];
    uint32_t text = c.r[3];
    int box = 0;
    for (uint8_t lead = rd8(text); lead != 0; lead = rd8(text), box++) {
        const uint32_t length = single_byte_char(lead) ? 1 : 2;
        const uint32_t code = length == 1 ? lead : (uint32_t(lead) << 8) | rd8(text + 1);
        const int offset = box_offset(c, font, code);
        const uint8_t following = rd8(text + length);
        wr8(text + length, 0);
        c.r[0] = font;
        c.r[1] = x + box * kBoxPitch + offset;
        c.r[2] = y;
        c.r[3] = text;
        c.r[14] = lr;
        orig(c);
        wr8(text + length, following);
        text += length;
    }
    c.r[0] = 1;
    c.r[14] = lr;
}

// ---------------------------------------------------------------------------------------
// Text windows with furigana (overlay 16)
//
// These windows reserve an 8 px band above each line for readings (the text is drawn 8
// rows below the given y). A text without any reading, as every translated one is, is
// moved 5 rows up and 4 px left (not past x = 0); line spacing is untouched.

namespace {

constexpr uint32_t kNoReadingRaise = 5;
constexpr uint32_t kNoReadingLeft = 4;

// Mirrors the furigana parser's scan: a byte >= 0x80 starts a two-byte character, and a
// lone ']' closes a reading.
bool has_reading(uint32_t text) {
    uint32_t at = text;
    for (;;) {
        const uint8_t b = rd8(at);
        if (b == 0) return false;
        if (b == ']') return true;
        if (b >= 0x80) {
            at++;
            if (rd8(at) == 0) return false;
        }
        at++;
    }
}

// x and y are stack arguments at sp + x_slot and sp + y_slot.
void draw_ruby_window(Cpu& c, GuestFn orig, uint32_t x_slot, uint32_t y_slot) {
    if (c.r[0] == 0 || has_reading(c.r[0])) {
        orig(c);
        return;
    }
    const uint32_t x_addr = c.r[13] + x_slot, y_addr = c.r[13] + y_slot;
    const uint32_t x = rd32(x_addr), y = rd32(y_addr);
    const uint32_t room_left = uint32_t(std::max(int32_t(x), 0));
    wr32(x_addr, x - std::min(kNoReadingLeft, room_left));
    wr32(y_addr, y - kNoReadingRaise);
    orig(c);
    wr32(x_addr, x);
    wr32(y_addr, y);
}

}  // namespace

void hle_ruby_window_a(Cpu& c, GuestFn orig) { draw_ruby_window(c, orig, 16, 20); }  // 9th and 10th arguments
void hle_ruby_window_b(Cpu& c, GuestFn orig) { draw_ruby_window(c, orig, 8, 12); }   // 7th and 8th arguments

// The furigana parser: r0 = source text, r1 = plain text out, r2 = readings out (0x20 bytes
// each: first letter index, letter count, reading); returns the number of readings.
// Syntax: "[" letters "/" reading "]". Two-byte characters and "\n" are kept. Unlike the
// game's parser, a single printable ASCII byte outside a reading is kept as a letter (the
// game dropped it, losing names typed in Latin letters); Japanese text has none.
void hle_ruby_parse(Cpu& c, GuestFn) {
    enum Section { kText, kBase, kReading };
    const uint32_t plain = c.r[1], readings = c.r[2];
    uint32_t src = c.r[0];
    uint32_t written = 0;       // bytes of plain text
    uint32_t reading_count = 0;
    uint32_t reading_pos = 0;   // bytes of the current reading
    uint8_t letter_count = 0;   // letters of plain text
    int section = kText;

    for (uint8_t b = rd8(src); b != 0; b = rd8(++src)) {
        const uint32_t record = readings + reading_count * 0x20;
        switch (b) {
            case '\n':
                wr8(plain + written++, b);
                continue;
            case '[':
                wr8(record, letter_count);
                section++;
                continue;
            case '/':
                wr8(record + 1, uint8_t(letter_count - rd8(record)));
                reading_pos = 0;
                section++;
                continue;
            case ']':
                section = kText;
                wr8(record + 2 + reading_pos, 0);
                reading_count++;
                continue;
            default:
                break;
        }
        if (b < 0x20 || b >= 0x7F) {  // first byte of a two-byte character
            if (section == kReading) {
                wr8(record + 2 + reading_pos, b);
                wr8(record + 3 + reading_pos, rd8(++src));
                reading_pos += 2;
            } else {
                wr8(plain + written, b);
                wr8(plain + written + 1, rd8(++src));
                written += 2;
                letter_count++;
            }
        } else if (section != kReading) {
            wr8(plain + written++, b);
            letter_count++;
        }
    }
    wr8(plain + written, 0);
    c.r[0] = reading_count;
}

// ---------------------------------------------------------------------------------------
// Player search by name (overlay 131)
//
// The binder files each player under the kana its name starts with (1 = あ ... 46 = ん,
// 0 = none) and, to fill the list, tries kana after kana until one is not empty, without
// a limit. Names written in Latin letters would leave every kana empty and hang the game.
// A Latin initial is therefore mapped to a kana of the search's ten rows: A-B, C-E, F-G,
// H-I, J-K, L-M, N-O, P-R, S-X (X shares W's kana) and Y-Z.

namespace {

constexpr uint8_t kKanaForLetter[26] = {
    1,  2,                   // A B          a row
    6,  7,  8,               // C D E        ka row
    11, 12,                  // F G          sa row
    16, 17,                  // H I          ta row
    21, 22,                  // J K          na row
    26, 27,                  // L M          ha row
    31, 32,                  // N O          ma row
    36, 37, 38,              // P Q R        ya row
    39, 40, 41, 42, 43, 43,  // S T U V W X  ra row
    44, 44,                  // Y Z          wa row
};

bool is_latin_letter(uint8_t ch) {
    const uint8_t folded = uint8_t(ch | 0x20);
    return folded >= 'a' && folded <= 'z';
}

}  // namespace

void hle_name_initial(Cpu& c, GuestFn orig) {
    const uint32_t name = c.r[1];
    const uint8_t first = name != 0 ? rd8(name) : 0;
    // The game expects at least two bytes.
    if (is_latin_letter(first) && rd8(name + 1) != 0) {
        c.r[0] = kKanaForLetter[uint8_t(first | 0x20) - 'a'];
        return;
    }
    orig(c);
}

// The list for one kana keeps the order of usearch.dat (Japanese order); the file itself
// is not reordered since the game also counts players by record position. When every
// name in the filled list starts with a Latin letter, the list is sorted alphabetically.
// The list is a deque of 0x18-byte entries (player id, then the name at +8), 0x2A per
// block, with header {start, size, block map, first block, blocks, map capacity}.
namespace {

constexpr uint32_t kListEntrySize = 0x18;
constexpr uint32_t kListNameOffset = 8;
constexpr uint32_t kListNameLength = 16;
constexpr uint32_t kListBlockEntries = 0x2A;

uint32_t list_entry_address(uint32_t list, uint32_t index) {
    const uint32_t position = rd32(list) + index;
    const uint32_t block_map = rd32(list + 8);
    const uint32_t first_block = rd32(list + 12);
    const uint32_t map_capacity = rd32(list + 20);
    const uint32_t block_slot = (first_block + position / kListBlockEntries) % map_capacity;
    return rd32(block_map + block_slot * 4) + (position % kListBlockEntries) * kListEntrySize;
}

uint8_t fold_upper(uint8_t ch) { return (ch >= 'A' && ch <= 'Z') ? uint8_t(ch | 0x20) : ch; }

// Case-insensitive (ASCII) comparison of the names of two entries.
bool name_before(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    for (uint32_t k = 0; k < kListNameLength; k++) {
        const uint8_t x = fold_upper(a[kListNameOffset + k]);
        const uint8_t y = fold_upper(b[kListNameOffset + k]);
        if (x != y) return x < y;
        if (x == 0) return false;
    }
    return false;
}

}  // namespace

void hle_name_list(Cpu& c, GuestFn orig) {
    const uint32_t list = c.r[2];
    orig(c);
    const uint32_t count = rd32(list + 4);
    if (rd32(list + 16) == 0 || count < 2) return;

    std::vector<std::vector<uint8_t>> entries;
    entries.reserve(count);
    for (uint32_t k = 0; k < count; k++) {
        entries.push_back(load_bytes(list_entry_address(list, k), kListEntrySize));
        if (!is_latin_letter(entries.back()[kListNameOffset])) return;  // keep the game's order
    }
    std::stable_sort(entries.begin(), entries.end(), name_before);
    for (uint32_t k = 0; k < count; k++) store_bytes(list_entry_address(list, k), entries[k]);
}
#endif  // NTR_IE3_JP_TEXT_HOOKS

// ---------------------------------------------------------------------------------------
// Video

// The Mobiclip decoder is hand-written ARM with computed jumps and lr-preset calls (r0 = decoder
// state in, bytes consumed by the frame out). It runs in the interpreter; with NTR_NATIVE_VIDEO=1 it
// runs translated ahead of time like the rest of the game ("whole blobs" in recompiler/src/translate.cpp).
void hle_mobiclip_decode(Cpu& c, GuestFn orig) {
    static const bool native = [] {
        const char* env = std::getenv("NTR_NATIVE_VIDEO");
        return env && std::strcmp(env, "1") == 0;
    }();
    if (native) orig(c);
    else interpret_arm(c, NTR_MOBICLIP_BLOB);
}

}  // namespace ntr
