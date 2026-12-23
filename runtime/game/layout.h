// The game layer: named state of Inazuma Eleven 1 and 2, instead of addresses typed by hand.
//
// layout/<game>.tsv says what each game keeps in its save and where the same bytes live in
// memory; symbols.tsv gives the objects they are counted from. tools/game_layout.py turns them
// into layout_tables.h and address_tables.h (one table per cartridge). This header holds the
// types of those tables; state.h reads and writes the running game with them; save_file.h turns
// a save into the project's own format and back.
//
// Nothing here depends on the rest of the runtime.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string_view>

namespace ntr::game {

// The objects of symbols.tsv, in its order.
enum class Symbol : uint8_t {
    save_data,
    save_manager,
    field_place,
    event_manager,
    match,
    character_manager,
    map_objects,
    sound_manager,
    roster,
    app,
    screen_asked,
    none,
};
inline constexpr size_t kSymbolCount = size_t(Symbol::none);

enum class Type : uint8_t {
    U8, U16, U32, I8, I16, I32,
    Flags,   // a bit field, `count` bits
    Text,    // `count` bytes, NUL-terminated, the game's letters
    Counts,  // a u8 per index
    Words,   // a u32 per index
    Record,  // `count` structures of the same record
};

struct Record;

struct Field {
    const char* path;  // "profile.money"; inside a record, its own name
    uint32_t at;       // offset in the save (in the record for a record's field)
    Type type;
    uint32_t count;
    const Record* record;  // for Type::Record
    bool confirmed;        // false: a reading that fits, not proved
};

struct Record {
    const char* name;
    uint32_t size;
    const Field* fields;
    size_t field_count;
};

// A part of the save, as the game's save routine writes it.
struct Block {
    const char* name;
    uint32_t at;
    uint32_t size;
    Symbol symbol;     // where the same bytes are in memory, Symbol::none when it has no single place
    uint32_t offset;   // from the symbol
    bool copied;       // byte for byte (else gathered from several objects)
};

struct SaveLayout {
    const char* id;        // "ie1", "ie2"
    uint32_t data_end;     // header, summary and data: [0, data_end)
    uint32_t replay_size;  // the optional block after them
    const Field* fields;
    size_t field_count;
    const Block* blocks;
    size_t block_count;
};

// An address and two places of the cartridge's own code that hold it.
struct Address {
    uint32_t at;
    std::array<uint32_t, 2> witness;
};

struct Cartridge {
    const char* code;    // "YEEF"
    const char* config;  // config/<config>
    const SaveLayout* layout;
    std::array<Address, kSymbolCount> address;

    uint32_t operator[](Symbol s) const { return address[size_t(s)].at; }

    // Whether the code in memory holds these addresses: `read32` reads a word of the running
    // game. Returns the first symbol that does not match, Symbol::none when all do. A table made
    // for another build of the game must never be written through.
    template <typename Read32>
    Symbol check(Read32&& read32) const {
        for (size_t s = 0; s < kSymbolCount; s++) {
            for (uint32_t place : address[s].witness) {
                if (read32(place) != address[s].at) return Symbol(s);
            }
        }
        return Symbol::none;
    }
};

const char* symbol_name(Symbol s);
// The tables of a cartridge by its game code, null when there are none (YEEJ, other games).
const Cartridge* find_cartridge(std::string_view code);
const SaveLayout* find_layout(std::string_view id);
// A field of a layout by its path, null when it has none of that name.
const Field* find_field(const SaveLayout& layout, std::string_view path);
const Field* find_field(const Record& record, std::string_view name);

size_t element_size(Type type);  // of a scalar, a count or a word; 0 for a record
size_t field_size(const Field& field);

// The address in memory of a place of the save, 0 when the game gathers it from live objects.
uint32_t memory_address(const Cartridge& cartridge, uint32_t save_offset);

}  // namespace ntr::game
