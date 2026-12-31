#include "../game/state.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "../game/letters.h"

namespace ntr::game {

namespace {

// Places counted from the objects of symbols.tsv that the save does not copy as they are (the save
// routine gathers them: SaveFile_Write and what it calls). `ie1` then `ie2`.
struct PerGame {
    uint32_t ie1, ie2;
    uint32_t operator()(bool first) const { return first ? ie1 : ie2; }
};
constexpr PerGame kEventVariables = {0x8C + 0x2674, 0x90 + 0x2674};  // from event_manager (EventScripts_Save)
constexpr PerGame kStoryStep = {4, 5};                               // which variable
constexpr PerGame kGoals = {0x86, 0x88};                             // from save_data
constexpr PerGame kGoalsShown = {0x1188C, 0x11958};                  // from match
constexpr PerGame kMap = {0x588, 0x958};                             // from field_place: the one kept up to date
constexpr PerGame kEntities = {0x30, 0x40};                          // from the CharacterManager
constexpr PerGame kHandles = {0x18, 0x28};
constexpr uint32_t kEntityCount = 24, kEntitySize = 0xD4, kEntityHandle = 0x5C, kEntityPosition = 0x84;
constexpr uint32_t kTeam = 0x17C, kTeamSize = 0x40, kLineup = 0x34C;  // from match (Team_Save)
constexpr uint32_t kRosterCount = State::kRosterEntries, kRosterSize = 0xFC;  // the live roster (Team_Save)
constexpr uint32_t kRosterPlaces = 0x81F0;                            // from roster: a pointer to an entry per place
constexpr PerGame kTechniques = {0xBB8, 0xC1C}, kItemTable = {0xBBC, 0xC20};  // from match: pointers
constexpr uint32_t kRosterRecord = 0x60, kRosterFlags = 0xF0, kRosterOurs = 1;  // the entry is taken
// The dialogue window, from event_manager. In it, +0x10: bit 0 while it is on the screen, 0x100 while an
// answer is chosen.
constexpr PerGame kWindow = {0x2B58, 0x2B5C};
constexpr uint32_t kWindowFlags = 0x10, kWindowShown = 1, kWindowChoosing = 0x100;
constexpr PerGame kWindowPlace = {0x48, 0x44};    // x, y (20.12): 0, 119 at the bottom; 26, 55 in the middle
constexpr PerGame kAnswers = {0x1E98, 0x1E94};    // u8 count, u8 chosen, u16 width, u16 height of one
constexpr int kWindowRise = 7, kWindowHeight = 73;  // the name's tab over its place; the rows from its place
constexpr int kAnswersRight = 0xF8, kAnswersBottom = 0x80;
constexpr PerGame kEventRunning = {0x6A64, 0x6A88}, kEventState = {0x6A78, 0x6A9C};  // EventScriptManager::IsRunning
constexpr uint32_t kAppScenes = 0x30, kSceneField = 0x30, kFieldMenu = 0x8D;  // the scene over the field
constexpr uint32_t kSceneDepth = 0x18, kSceneBelow = 0x24, kField = 0x83;     // the other screen's: screens open, the first

bool in_ram(uint32_t at, uint32_t size) { return at >= 0x02000000 && at < 0x02400000 - size; }

}  // namespace

std::string game_text(const uint8_t* bytes, size_t size) {
    std::string out;
    for (size_t k = 0; k < size && bytes[k]; k++) {
        const uint8_t c = bytes[k];
        if (c >= 0x20 && c < 0x7F) out.push_back(char(c));
        else if (c >= 0xA1 && c <= 0xDF && kLetters[c - 0xA1]) out += kLetters[c - 0xA1];
        else return "";
    }
    return out;
}

State::State(const Cartridge& cartridge, Memory& memory)
    : cartridge_(&cartridge), memory_(&memory), ie1_(std::strcmp(cartridge.layout->id, "ie1") == 0) {}

std::optional<State> State::attach(std::string_view code, Memory& memory, std::string& problem) {
    const Cartridge* cartridge = find_cartridge(code);
    if (!cartridge) {
        problem = "no table for " + std::string(code);
        return std::nullopt;
    }
    const Symbol wrong = cartridge->check([&](uint32_t at) { return memory.read(at, 4); });
    if (wrong != Symbol::none) {
        char text[120];
        const Address& a = cartridge->address[size_t(wrong)];
        std::snprintf(text, sizeof text, "%s: %s is not at %08X in this game's code (%08X, %08X there)", cartridge->code,
                      symbol_name(wrong), unsigned(a.at), unsigned(memory.read(a.witness[0], 4)),
                      unsigned(memory.read(a.witness[1], 4)));
        problem = text;
        return std::nullopt;
    }
    return State(*cartridge, memory);
}

uint32_t State::field_address(std::string_view path) const {
    const Field* f = find_field(*cartridge_->layout, path);
    return f ? memory_address(*cartridge_, f->at) : 0;
}

uint32_t State::number(std::string_view path) const {
    const Field* f = find_field(*cartridge_->layout, path);
    const uint32_t at = f ? memory_address(*cartridge_, f->at) : 0;
    const size_t size = f ? element_size(f->type) : 0;
    return at && size ? memory_->read(at, int(size)) : 0;
}

std::string State::read_text(uint32_t at, uint32_t size) const {
    std::vector<uint8_t> bytes(size);
    for (uint32_t k = 0; k < size; k++) bytes[k] = uint8_t(memory_->read(at + k, 1));
    return game_text(bytes.data(), bytes.size());
}

std::string State::text(std::string_view path) const {
    const Field* f = find_field(*cartridge_->layout, path);
    const uint32_t at = f && f->type == Type::Text ? memory_address(*cartridge_, f->at) : 0;
    return at ? read_text(at, f->count) : "";
}

bool State::flag(std::string_view path, uint32_t bit) const {
    const Field* f = find_field(*cartridge_->layout, path);
    const uint32_t at = f && f->type == Type::Flags && bit < f->count ? memory_address(*cartridge_, f->at) : 0;
    return at && (memory_->read(at + bit / 8, 1) >> (bit & 7) & 1);
}

void State::set_money(uint32_t value) {
    memory_->write(field_address("profile.money"), 4, std::min(value, kMaxPoints));
}

void State::set_friendship(uint32_t value) {
    memory_->write(field_address("profile.friendship"), 4, std::min(value, kMaxPoints));
}

uint32_t State::event_variable(uint32_t n) const {
    return n < 256 ? memory_->read((*cartridge_)[Symbol::event_manager] + kEventVariables(ie1_) + 4 * n, 4) : 0;
}

uint32_t State::story_step() const { return event_variable(kStoryStep(ie1_)); }

int State::item_count(uint32_t item) const {
    return item < kItemCount ? int(memory_->read(field_address("items") + item, 1)) : 0;
}

bool State::set_item_count(uint32_t item, int count) {
    if (item >= kItemCount || count < 0 || count > int(kMaxItems)) return false;
    memory_->write(field_address("items") + item, 1, uint32_t(count));
    return true;
}

std::string State::team_name(int team) const { return read_text(match() + kTeam + (team ? kTeamSize : 0), 32); }

std::vector<uint16_t> State::lineup() const {
    std::vector<uint16_t> uids;
    for (uint32_t k = 0; k < 16; k++) {
        if (const uint32_t uid = memory_->read(match() + kLineup + 2 * k, 2)) uids.push_back(uint16_t(uid));
    }
    return uids;
}

std::vector<Player> State::players() const {
    std::vector<Player> list;
    for (uint32_t k = 0; k < kRosterCount; k++) {
        const uint32_t entry = (*cartridge_)[Symbol::roster] + k * kRosterSize;
        if (!(memory_->read(entry + kRosterFlags, 2) & kRosterOurs)) continue;
        const uint32_t r = entry + kRosterRecord;  // the save's record "player", field for field
        Player p;
        p.entry = entry;
        p.uid = uint16_t(memory_->read(r + 0x04, 2));
        p.xp = memory_->read(r, 4);
        p.level = uint8_t(memory_->read(r + 0x4A, 1));
        p.fp = uint16_t(memory_->read(r + 0x34, 2));
        p.tp = uint16_t(memory_->read(r + 0x36, 2));
        for (uint32_t t = 0; t < 6; t++) {
            if (const uint32_t id = memory_->read(r + 0x38 + 2 * t, 2)) p.techniques.push_back(uint16_t(id));
        }
        if (p.uid) list.push_back(std::move(p));
    }
    return list;
}

uint32_t State::roster_entry(uint32_t uid) const {
    for (uint32_t k = 0; k < kRosterCount; k++) {
        const uint32_t e = (*cartridge_)[Symbol::roster] + k * kRosterSize;
        if ((memory_->read(e + kRosterFlags, 2) & kRosterOurs) && memory_->read(e + 0x42, 2) == uid) return e;
    }
    return 0;
}

uint32_t State::roster_place(uint32_t place) const {
    const uint32_t e = place < kRosterCount ? memory_->read((*cartridge_)[Symbol::roster] + kRosterPlaces + 4 * place, 4) : 0;
    return in_ram(e, kRosterSize) && (memory_->read(e + kRosterFlags, 2) & kRosterOurs) ? e : 0;
}

std::optional<Person> State::person(uint32_t entry) const {
    if (!in_ram(entry, kRosterSize)) return std::nullopt;
    const auto u8 = [&](uint32_t at) { return uint8_t(memory_->read(entry + at, 1)); };
    const auto u16 = [&](uint32_t at) { return uint16_t(memory_->read(entry + at, 2)); };
    const uint16_t flags = u16(kRosterFlags);
    if (!(flags & kRosterOurs)) return std::nullopt;
    Person p;
    p.entry = p.name_at = entry;
    p.nickname_at = entry + 0x20;
    p.uid = u16(0x42);
    p.head = u16(0x44);
    p.build = u8(0x46);
    p.girl = u8(0x52) == 2;
    p.neck = u8(0x54);
    p.position = u8(0x55) >> 5;
    p.element = u8(0x5A);
    p.profile = u16(0x5E);
    p.xp = memory_->read(entry + 0x60, 4);
    p.outfit = u16(0x6E);
    p.boots = u16(0x70);
    p.accessories[0] = u16(0x72), p.accessories[1] = u16(0x74);
    p.fp = u16(0x94), p.tp = u16(0x96);
    for (uint32_t t = 0; t < 6; t++) p.techniques[t] = u16(0x98 + 2 * t);
    p.spot = u8(0xB7);
    p.number = u8(0xB8);
    p.fp_max = u16(0xD0), p.tp_max = u16(0xD2);
    p.ours = flags & 0x20;
    p.other_shirt = flags & 0x80;
    p.captain = flags & 0x400;
    return p;
}

std::optional<Technique> State::technique(uint32_t id) const {
    const uint32_t table = memory_->read(match() + kTechniques(ie1_), 4);
    if (!id || id >= 0x200 || !in_ram(table, 0x200 * 28)) return std::nullopt;
    const uint32_t at = table + id * 28;
    const uint32_t nature = memory_->read(at, 1), effect = memory_->read(at + 0xF, 1);
    Technique t;
    t.kind = uint8_t(nature >= 5 && nature <= 9 ? nature - 4 : 0);
    t.cost = uint16_t(memory_->read(at + 4, 2));
    t.element = uint8_t(memory_->read(at + 8, 1));
    t.sign = technique_sign(t.kind, uint8_t(effect));
    t.blocks = t.sign == 'B';
    t.growth = uint8_t(memory_->read(at + 0x10, 1));
    t.line = uint16_t(memory_->read(at + 0x14, 2));
    return t;
}

uint32_t State::item_name_at(uint32_t item) const {
    const uint32_t table = memory_->read(match() + kItemTable(ie1_), 4);
    return item && item < kItemCount && in_ram(table, kItemCount * 0x30) ? table + item * 0x30 : 0;
}

Shirt State::shirt(int team) const {
    const uint32_t at = match() + kTeam + (team ? kTeamSize : 0);
    const uint32_t chosen = memory_->read(at + 0x28, 2);  // for this match; else the team's own
    return {uint16_t(chosen ? chosen : memory_->read(at + 0x26, 2)), memory_->read(at + 0x2C, 1) != 0};
}

std::string State::map() const { return read_text((*cartridge_)[Symbol::field_place] + kMap(ie1_), 8); }

std::optional<Position> State::position() const {
    const uint32_t manager = memory_->read((*cartridge_)[Symbol::character_manager], 4);
    if (!in_ram(manager, 0x40 + kEntityCount * kEntitySize)) return std::nullopt;
    const uint32_t leader = memory_->read(manager + kHandles(ie1_), 4);
    const uint32_t entities = manager + kEntities(ie1_);
    if (!leader) return std::nullopt;
    for (uint32_t k = 0; k < kEntityCount; k++) {
        const uint32_t e = entities + k * kEntitySize;
        if (memory_->read(e + kEntityHandle, 4) != leader) continue;
        const auto axis = [&](uint32_t n) { return float(int32_t(memory_->read(e + kEntityPosition + 4 * n, 4))) / 4096.0f; };
        return Position{map(), axis(0), axis(1), axis(2)};
    }
    return std::nullopt;
}

State::Score State::score() const {
    const uint32_t at = (*cartridge_)[Symbol::save_data] + kGoals(ie1_);
    return {memory_->read(at, 1), memory_->read(at + 1, 1)};
}

State::Score State::score_shown() const {
    const uint32_t at = match() + kGoalsShown(ie1_);
    return {memory_->read(at, 1), memory_->read(at + 1, 1)};
}

State::Dialogue State::dialogue() const {
    return dialogue_at(*memory_, (*cartridge_)[Symbol::event_manager] + kWindow(ie1_), kWindowPlace(ie1_), kAnswers(ie1_));
}

State::Dialogue State::dialogue_at(const Memory& memory, uint32_t window, uint32_t place, uint32_t answers) {
    Dialogue out;
    const uint32_t flags = memory.read(window + kWindowFlags, 4);
    out.open = flags & kWindowShown;
    if (!out.open) return out;
    const int x = int32_t(memory.read(window + place, 4)) >> 12;
    const int y = int32_t(memory.read(window + place + 4, 4)) >> 12;
    out.text = {std::clamp(x, 0, 256), std::clamp(y - kWindowRise, 0, 192), std::clamp(256 - x, 0, 256),
                std::clamp(y + kWindowHeight, 0, 192)};
    answers += window;
    const int count = int(memory.read(answers, 1));
    out.choosing = (flags & kWindowChoosing) && count > 0;
    if (out.choosing) {
        const int w = int(memory.read(answers + 2, 2)), h = int(memory.read(answers + 4, 2)) * count;
        out.answers = {std::clamp(kAnswersRight - w, 0, 256), std::clamp(kAnswersBottom - h, 0, 192), kAnswersRight,
                       kAnswersBottom};
    }
    return out;
}

bool State::event_running() const {
    const uint32_t events = (*cartridge_)[Symbol::event_manager];
    return memory_->read(events + kEventRunning(ie1_), 4) && memory_->read(events + kEventState(ie1_), 4);
}

uint32_t State::scenes() const {
    const uint32_t at = memory_->read((*cartridge_)[Symbol::app] + kAppScenes, 4);
    return in_ram(at, 0x100) && !(at & 3) ? at : 0;
}

bool State::field_menu_open() const {
    const uint32_t at = scenes();
    return at && memory_->read(at + kSceneField, 4) == kFieldMenu;
}

bool State::on_field() const {
    const uint32_t at = scenes();
    return at && memory_->read(at + kSceneDepth, 4) == 0 && memory_->read(at + kSceneBelow, 4) == kField;
}

}  // namespace ntr::game
