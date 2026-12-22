// IE1 field character sprites read from the cartridge's own files, for the looks of online
// players (docs/online/IE1-REMOTE-PLAYERS.md, section 7). Nothing of the game is in this code:
// the files are read at run time from the player's cartridge, through a reader callback.
//
// How the game builds a field character (CharacterManager::Spawn, 0x020859C0, then 0x020878AC on
// YEEF): the character's record in data_iz/logic/<language>/unitbase.dat (0x60 bytes, the ID at
// +0x42) gives the head sprite (+0x48, key id * 100 + variant), the head palette (+0x4A), the
// body type (+0x54) and the default outfit (+0x50); the outfit's 12-byte entry in
// data_iz/logic/wearset.dat gives the body sprite (+4, key type * 10000 + body * 100 + variant)
// and the body palette (+6). Sprites live in data_iz/spr/char/pch (heads) and pcb (bodies),
// palettes in pph and ppb. The field uses variant 50.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

namespace ntr::online {

// Reads a file of the cartridge by its NitroFS path ("data_iz/spr/char/pch.pkb"); false when absent.
using Ie1FileReader = std::function<bool(std::string_view path, std::vector<uint8_t>& out)>;

// Finds a file whose path ends with `suffix` (the language folders of logic/ differ per cartridge).
using Ie1FileFinder = std::function<bool(std::string_view suffix, std::vector<uint8_t>& out)>;

// LZ77 type 0x10 (the DS BIOS format). False on a bad header or truncated data.
bool ie1_lz10_decompress(const uint8_t* src, size_t size, std::vector<uint8_t>& out);

// One sprite file (a head or a body): animations, cells (pieces of 4-bit pixels) and the pixels.
struct Ie1SpriteSheet {
    struct Frame {
        uint16_t cell = 0;
        uint16_t length = 0;  // in 60 Hz frames
    };
    struct Anim {
        bool mirrored = false;
        std::vector<Frame> frames;
    };
    struct Piece {
        int16_t x = 0, y = 0;  // top-left in the 32x32 frame
        uint16_t width = 0, height = 0;
        uint32_t offset = 0;  // into pixels (4 bits per pixel, rows of width / 2 bytes)
    };
    std::vector<Anim> anims;
    std::vector<std::vector<Piece>> cells;
    std::vector<uint8_t> pixels;

    // Parses a decompressed sprite file. False when it does not have the expected shape.
    bool parse(const std::vector<uint8_t>& data);
};

// A pack of sprites or palettes (.pkh index + .pkb data).
class Ie1SpritePack {
public:
    // `palettes`: pph/ppb (keys only, 32-byte palettes in order); else pch/pcb (key, offset, size).
    bool parse(const std::vector<uint8_t>& pkh, std::vector<uint8_t> pkb, bool palettes);
    bool sprite(uint32_t key, Ie1SpriteSheet& out) const;
    bool palette(uint32_t key, std::array<uint16_t, 16>& out) const;

private:
    struct Entry {
        uint32_t key = 0, offset = 0, size = 0;
    };
    std::vector<Entry> entries_;
    std::vector<uint8_t> data_;
    bool palettes_ = false;
};

// The keys the game computes for a character (see the top of this file).
struct Ie1LookKeys {
    uint32_t head = 0, head_palette = 0, body = 0, body_palette = 0;
};
// From the unitbase.dat and wearset.dat contents; false when the character is not in the table.
bool ie1_look_keys(const std::vector<uint8_t>& unitbase, const std::vector<uint8_t>& wearset, uint16_t character_id,
                   Ie1LookKeys& out, uint32_t variant = 50);

// The sprite animation the game plays for a facing (0 north .. 7, clockwise) and the protocol's
// animation (0 idle, 1 walk, 2 run: the field runs with the walk cycle, played faster).
int ie1_sprite_anim_index(uint8_t facing, uint8_t anim) noexcept;

// One character's field sprite, head and body, ready to draw.
class Ie1CharacterSprite {
public:
    static constexpr int kSize = 32;  // the game's field sprites are 32x32

    // Loads the character's sprites through the cartridge's files. False when anything is absent
    // (the caller then draws the local leader's look).
    bool load(const Ie1FileFinder& files, uint16_t character_id);
    // The same, from files already read (tests).
    bool load_from(const std::vector<uint8_t>& unitbase, const std::vector<uint8_t>& wearset,
                   const Ie1SpritePack& heads, const Ie1SpritePack& head_palettes, const Ie1SpritePack& bodies,
                   const Ie1SpritePack& body_palettes, uint16_t character_id);
    bool loaded() const noexcept { return !body_.anims.empty(); }

    // The frame of animation `anim` (ie1_sprite_anim_index) at `t60` (60 Hz frames since any
    // origin): an ID unique for the picture (cell and orientation), -1 when none.
    int frame_id(int anim, uint64_t t60) const noexcept;
    // Draws that picture, body then head, into kSize x kSize texels (r, g, b, a in 0..31; a is 0
    // or 31). False when the animation does not exist.
    bool render(int anim, uint64_t t60, std::vector<uint8_t>& rgba5) const;

private:
    Ie1SpriteSheet head_, body_;
    std::array<uint16_t, 16> head_palette_{}, body_palette_{};
};

}  // namespace ntr::online
