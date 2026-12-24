// The project's own save file (.iesave): what the game saved, in named fields one can read,
// instead of the image of a DS save chip.
//
// The file is JSON text (docs/modding/SAVE-FILES.md). "state" holds every field of the game's
// layout (layout/<game>.tsv); "unread" holds, byte for byte, what no field covers yet, so nothing
// is ever lost; "checksum" is the CRC32 of the 64 KiB chip image the file stands for, the proof
// that the two are the same thing. The .sav remains as import and export:
//
//   decode(encode(image)) == image    for every image, whatever is in it
//
// A game without a layout (YEEJ, IE3) is kept too, all of it under "unread".
//
// Versions. "version" is the version of the file's structure. A field added to a layout needs no
// new version: a file written before still has those bytes under "unread", and reads the same. A
// field renamed or removed does: raise kFormatVersion and add a step to upgrade() (save_file.cpp),
// which brings the state of an older file to today's names. A file from a newer version is
// refused, never rewritten.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "layout.h"

namespace ntr::game {

inline constexpr int kFormatVersion = 1;
inline constexpr size_t kImageSize = 0x10000;  // the cartridge's save chip

using Image = std::vector<uint8_t>;  // kImageSize bytes

// What a file says beside the game's state.
struct SaveInfo {
    std::string saved_at;  // "2026-12-22T14:30:05Z", empty when not known
    std::string saved_by;  // "game", "update", "import"...
    std::string engine;    // the engine's version
};

enum class DecodeStatus {
    Ok,
    Damaged,  // not JSON, cut, a value out of its range, an unknown field, a wrong checksum
    Newer,    // written by a newer version of the engine
};

struct Decoded {
    DecodeStatus status = DecodeStatus::Damaged;
    std::string error;  // what is wrong, for the log
    Image image;
    SaveInfo info;
    // The checksum the file states is the one its content has. When only that is wrong, the file
    // was changed by hand: `image` is what it now says (seal() accepts it), status is Damaged.
    bool checksum_ok = false;
};

// The layout of an image's game: null for YEEJ, IE3, a blank chip, or a size that is not the
// game's (the whole image then goes under "unread").
const SaveLayout* image_layout(const Image& image);

std::string encode(const Image& image, const SaveInfo& info);
Decoded decode(const std::string& text);
// A file changed on purpose (tools, tests): the same content with the right checksums, of the file
// and of the game. Empty when the content itself is wrong; `error` says what.
std::string seal(const std::string& text, std::string& error);

enum class Health {
    Good,     // the game would load it, or an empty chip
    Broken,   // a wrong checksum: the game would refuse it
    Unknown,  // another game: not judged
};
Health image_health(const Image& image);

// True when the .sav can be what the player chose: the sums the launcher checks before it writes or
// takes a save (header, summary, and the game's data over the length the save gives) are right. It
// asks less than image_health(), so that a save the launcher accepted is never set aside: the
// received teams' sum (the "replay" block) may be wrong. True as well for a blank chip and for a game without a layout.
bool image_usable(const Image& image);

// Nothing was ever saved: a blank chip, or the header alone. A save marked as unused while its data
// is there is not blank (the game itself marks a save it finds damaged that way).
bool image_blank(const Image& image);

// The checksums of the game inside an image, computed again (after a change of its fields).
void fix_checksums(Image& image, const SaveLayout& layout);

uint32_t image_checksum(const Image& image);

}  // namespace ntr::game
