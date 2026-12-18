// Host-side reading of the game's own save (a 64 KB EEPROM): the summary shown on a save
// slot, and the team. Used by the launcher (the save list of the Play screen) and by the game
// (achievements, evaluated after each save).
//
// IE3. The save holds two copies of the game, one in each 32 KB half; the game loads the
// more recent (loader at 0x020617d8). Every half has "INAZUMA_ELEVEN3" at +4 and is
// encrypted apart from bytes 4..0x13 (cipher at 0x0205ffb0; the key is stored inside the
// block). Once decrypted it is a bit stream laid out by the type table in
// /data_iz/bfmt/cnvdat.bin: SRecordInfo (0x2E bytes), then st_data, which opens with
// SRecordHeader, the summary the slot displays. Every field read from that header is
// byte-aligned, so its offset is fixed for schema version 0x24. Deeper into st_data fields
// are packed bit by bit (least significant bit first, widths from the table); the team
// (TeamData.team_member[0], unit numbers) and every unit's number and shirt number
// (UnitData.unit_save[]) are read at bit offsets derived from cnvdat.bin.
//
// IE2 (Inazuma Eleven 2, "INAZUMA2_12_EU" at +4) and European IE1 ("INAZUMA_11_EU" at +4)
// hold a single unencrypted copy. A 0x40-byte header starts with the CRC32 of its bytes
// 4..0x3F; when version 0x19150A04 at 0x18 and summary offset 0x40 at 0x1C are present,
// header[0x24] marks whether slot 0 is occupied (0 = empty or deleted in-game). At 0x40
// follows a 0x80-byte block whose first word is the CRC32 of bytes 0x44..0xBF. From
// block + 0x10 it carries the same summary fields as IE3's SRecordHeader (play time, chapter,
// level, members, the player's name), and the 16-byte team name sits at block + 0x34. The
// chapter byte is shown as-is up to 10; above 10 the game shows chapter 10 with a lightning
// bolt, meaning the story is complete (measured on 2026-12-06, roadmap 2.3.d).
//
// Japanese IE1 (2008, YEEJ, "INAZUMA_ELEVEN\0" at +4) stores three unencrypted 0x5540-byte
// slots at 0x0040, 0x5580, and 0xAAC0 (0x40 + 3 * 0x5540 = 0x10000), with per-slot active
// flags at header[0x24..0x27], a 32-byte Shift-JIS area/team name at block + 0x34, and a
// save counter at block + 0x54. The reader picks the most recent valid occupied slot by
// (save_count, play_frames).
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

namespace ntr {

constexpr size_t kSaveDataSize = 0x10000;

struct SaveSummary {
    bool valid = false;    // the data is a save of this game
    bool empty = true;     // valid, but no game has been saved in it yet
    bool blank = false;    // every byte 0xFF, as on a fresh cartridge
    bool unknown = false;  // valid, but with a schema version we do not know
    uint32_t play_frames = 0;
    int chapter = 0, level = 0, members = 0;
    bool finished = false;               // IE2: story complete (chapter byte above 10)
    char team[33] = {};                  // IE1/IE2: 16-byte EU team name or 32-byte YEEJ Shift-JIS area name; empty for IE3
    uint8_t user[24] = {};               // player name, Shift-JIS
    std::vector<uint16_t> team_units;    // the team's unit numbers (team_member[0]) in save order
    std::vector<uint16_t> units;         // unit numbers from UnitData.unit_save[], zeros skipped
    std::map<uint16_t, uint32_t> shirt;  // unit number -> shirt number
};

// Summarizes `size` bytes of a .sav; anything smaller than kSaveDataSize is not a save.
SaveSummary read_save_data(const uint8_t* data, size_t size);

}  // namespace ntr
