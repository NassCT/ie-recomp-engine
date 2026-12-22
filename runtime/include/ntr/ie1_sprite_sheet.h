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
#include <string>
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

// An online avatar (docs/online/IE1-AVATAR.md): a field character built part by part instead of
// one of the game's characters. The parts are the same keys the game computes (see the top of
// this file), checked against the local cartridge when drawn; the colours are BGR555 values
// that replace a ramp of the decoded palettes (hair, skin, the outfit's two main colours).
struct Ie1Avatar {
    static constexpr int32_t kNoColor = -1;
    uint16_t head = 0;          // head sprite (pch key head * 100 + variant); 0: no avatar
    uint16_t head_palette = 0;  // pph key
    uint8_t body_type = 0;      // 0 or 1 (unitbase +0x54, 2 counting as 0)
    uint16_t outfit = 0;        // wearset.dat entry (body sprite and its palette)
    uint16_t body_palette = 0;  // ppb key; 0: the outfit's own
    int32_t hair = kNoColor, skin = kNoColor, kit1 = kNoColor, kit2 = kNoColor;  // BGR555, or kNoColor

    bool present() const noexcept { return head != 0; }
    // A stable 64-bit ID of the avatar (picture cache keys); never 0.
    uint64_t hash() const noexcept {
        uint64_t h = 1469598103934665603ull;
        const int64_t parts[] = {head, head_palette, body_type, outfit, body_palette, hair, skin, kit1, kit2};
        for (int64_t p : parts) h = (h ^ uint64_t(p)) * 1099511628211ull;
        return h | 1;
    }
    bool operator==(const Ie1Avatar&) const = default;
};

// The ranges the server enforces (ie_protocol::Ie1Avatar): head 1..4095, head palette 1..9999,
// body type 0..1, outfit 1..1023, body palette 0..9999, colours -1 or 0..0x7FFF.
// (Inline: the protocol code checks it without the sprite code.)
inline bool ie1_avatar_in_range(const Ie1Avatar& a) noexcept {
    auto colour = [](int32_t c) { return c == Ie1Avatar::kNoColor || (c >= 0 && c <= 0x7FFF); };
    return a.head >= 1 && a.head <= 4095 && a.head_palette >= 1 && a.head_palette <= 9999 && a.body_type <= 1 &&
           a.outfit >= 1 && a.outfit <= 1023 && a.body_palette <= 9999 && colour(a.hair) && colour(a.skin) &&
           colour(a.kit1) && colour(a.kit2);
}
// "head,head_palette,body_type,outfit,body_palette[,hair,skin,kit1,kit2]", colours as hex BGR555
// or "-" (test flags). False when malformed or out of range.
bool parse_ie1_avatar(std::string_view text, Ie1Avatar& out);
std::string format_ie1_avatar(const Ie1Avatar& a);
// The keys of an avatar's sprites and palettes; false when the outfit is not in wearset.dat.
bool ie1_avatar_keys(const std::vector<uint8_t>& wearset, const Ie1Avatar& a, Ie1LookKeys& out,
                     uint32_t variant = 50);

// Palette ramps the colours replace: hair 10..12 and skin 13..15 of a head palette (the same in
// every head read), skin 13..15 of a body palette. The outfit's ramps are found per body: runs of
// used indices 4..12 that get lighter with a close hue, sorted by the pixels they cover in the
// field animations (most first). 0 is transparent, 1 the outline, 2..3 the shoes.
inline constexpr uint8_t kIe1HairRamp[3] = {10, 11, 12};
inline constexpr uint8_t kIe1SkinRamp[3] = {13, 14, 15};
std::vector<std::vector<uint8_t>> ie1_kit_ramps(const std::array<uint16_t, 16>& palette,
                                                const std::array<uint32_t, 16>& usage);
// Gives a ramp the colour `bgr555` as its lightest shade, the others darkened as they were.
void ie1_recolor_ramp(std::array<uint16_t, 16>& palette, const uint8_t* idx, size_t n, uint16_t bgr555);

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
    // An avatar's parts and colours (Ie1Avatar). False when a part is not on this cartridge.
    bool load_avatar_from(const std::vector<uint8_t>& wearset, const Ie1SpritePack& heads,
                          const Ie1SpritePack& head_palettes, const Ie1SpritePack& bodies,
                          const Ie1SpritePack& body_palettes, const Ie1Avatar& avatar);
    bool loaded() const noexcept { return !body_.anims.empty(); }
    // How many pixels use each colour of the sheet in the field animations (0..15).
    static std::array<uint32_t, 16> colour_usage(const Ie1SpriteSheet& sheet);

    // The frame of animation `anim` (ie1_sprite_anim_index) at `t60` (60 Hz frames since any
    // origin): an ID unique for the picture (cell and orientation), -1 when none.
    int frame_id(int anim, uint64_t t60) const noexcept;
    // Draws that picture, body then head, into kSize x kSize texels (r, g, b, a in 0..31; a is 0
    // or 31). False when the animation does not exist.
    bool render(int anim, uint64_t t60, std::vector<uint8_t>& rgba5) const;

private:
    bool take(Ie1SpriteSheet head, Ie1SpriteSheet body, const std::array<uint16_t, 16>& hp,
              const std::array<uint16_t, 16>& bp);
    Ie1SpriteSheet head_, body_;
    std::array<uint16_t, 16> head_palette_{}, body_palette_{};
};

}  // namespace ntr::online
