#include "../game/layout.h"

#include <cstring>

#include "../game/address_tables.h"

namespace ntr::game {

const char* symbol_name(Symbol s) {
    switch (s) {
        case Symbol::save_data: return "save_data";
        case Symbol::save_manager: return "save_manager";
        case Symbol::field_place: return "field_place";
        case Symbol::event_manager: return "event_manager";
        case Symbol::match: return "match";
        case Symbol::character_manager: return "character_manager";
        case Symbol::map_objects: return "map_objects";
        case Symbol::sound_manager: return "sound_manager";
        case Symbol::roster: return "roster";
        case Symbol::app: return "app";
        case Symbol::screen_asked: return "screen_asked";
        case Symbol::none: break;
    }
    return "none";
}

const Cartridge* find_cartridge(std::string_view code) {
    for (const Cartridge& c : kCartridges) {
        if (code == c.code) return &c;
    }
    return nullptr;
}

const SaveLayout* find_layout(std::string_view id) {
    for (const SaveLayout* l : {&kIe1Layout, &kIe2Layout}) {
        if (id == l->id) return l;
    }
    return nullptr;
}

const Field* find_field(const SaveLayout& layout, std::string_view path) {
    for (size_t k = 0; k < layout.field_count; k++) {
        if (path == layout.fields[k].path) return &layout.fields[k];
    }
    return nullptr;
}

const Field* find_field(const Record& record, std::string_view name) {
    for (size_t k = 0; k < record.field_count; k++) {
        if (name == record.fields[k].path) return &record.fields[k];
    }
    return nullptr;
}

size_t element_size(Type type) {
    switch (type) {
        case Type::U8:
        case Type::I8:
        case Type::Text:
        case Type::Counts: return 1;
        case Type::U16:
        case Type::I16: return 2;
        case Type::U32:
        case Type::I32:
        case Type::Words: return 4;
        case Type::Flags:
        case Type::Record: break;
    }
    return 0;
}

size_t field_size(const Field& field) {
    if (field.type == Type::Record) return size_t(field.count) * field.record->size;
    if (field.type == Type::Flags) return field.count / 8;
    return field.count * element_size(field.type);
}

uint32_t memory_address(const Cartridge& cartridge, uint32_t save_offset) {
    const SaveLayout& layout = *cartridge.layout;
    for (size_t k = 0; k < layout.block_count; k++) {
        const Block& b = layout.blocks[k];
        if (save_offset < b.at || save_offset >= b.at + b.size) continue;
        return b.copied && b.symbol != Symbol::none ? cartridge[b.symbol] + b.offset + (save_offset - b.at) : 0;
    }
    return 0;
}

}  // namespace ntr::game
