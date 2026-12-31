// The running game's state by name (runtime/game/state.cpp), on a memory made here: the table is
// checked before anything is read, the same call reads both games, writes keep the game's limits.
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include <ntr/common.h>

#include "../../../runtime/game/save_file.h"
#include "../../../runtime/game/state.h"

using namespace ntr::game;

namespace {

int g_failed = 0;
#define CHECK(x)                                        \
    do {                                                \
        if (!(x)) {                                     \
            std::printf("line %d: %s\n", __LINE__, #x); \
            g_failed++;                                 \
        }                                               \
    } while (0)

class Ram final : public Memory {
public:
    std::vector<uint8_t> bytes = std::vector<uint8_t>(0x400000);
    uint32_t read(uint32_t at, int size) const override {
        uint32_t v = 0;
        for (int k = 0; k < size; k++) v |= uint32_t(bytes[at + k - 0x02000000]) << (8 * k);
        return v;
    }
    void write(uint32_t at, int size, uint32_t value) override {
        for (int k = 0; k < size; k++) bytes[at + k - 0x02000000] = uint8_t(value >> (8 * k));
    }
    void text(uint32_t at, const char* s) { std::memcpy(&bytes[at - 0x02000000], s, std::strlen(s) + 1); }
    void code_of(const Cartridge& c) {
        for (const Address& a : c.address) {
            for (uint32_t w : a.witness) write(w, 4, a.at);
        }
    }
};

void one_game(const char* code) {
    const Cartridge& c = *find_cartridge(code);
    const bool ie1 = std::strcmp(c.layout->id, "ie1") == 0;
    Ram ram;
    std::string problem;
    CHECK(!State::attach(code, ram, problem));  // the code is not there: no table is trusted
    CHECK(problem.find(code) != std::string::npos);
    ram.code_of(c);
    std::optional<State> found = State::attach(code, ram, problem);
    CHECK(found.has_value());
    if (!found) return;
    State& s = *found;

    s.set_money(1234);
    CHECK(s.money() == 1234 && ram.read(c[Symbol::save_data] + (ie1 ? 0x4C0 : 0x4C4), 4) == 1234);
    s.set_money(5000000);
    CHECK(s.money() == 999999);
    s.set_friendship(77);
    CHECK(s.friendship() == 77 && s.money() == 999999);
    CHECK(s.set_item_count(1023, 99) && s.item_count(1023) == 99);
    CHECK(!s.set_item_count(1024, 1) && !s.set_item_count(1, 100) && !s.set_item_count(1, -1));
    CHECK(s.item_count(5000) == 0 && s.item_count(1) == 0);

    ram.write(c[Symbol::event_manager] + (ie1 ? 0x2710 : 0x2718), 4, 4060);
    CHECK(s.story_step() == 4060 && s.event_variable(256) == 0);
    ram.text(c[Symbol::field_place] + (ie1 ? 0x588 : 0x958), "mr01b04");
    ram.text(c[Symbol::field_place] + 0x468, "mr01b04_mn");
    ram.text(c[Symbol::field_place] + 0x4A8, "Th\xBA\xB3tre");
    CHECK(s.map() == "mr01b04" && s.place_label() == "mr01b04_mn" && s.place_name() == "Théâtre");
    ram.text(c[Symbol::match] + 0x17C, "Raimon");
    ram.text(c[Symbol::match] + 0x1BC, "Royal");
    CHECK(s.team_name() == "Raimon" && s.team_name(1) == "Royal");

    // The roster: ours have the flag, a rival and an empty entry are left out.
    const uint32_t roster = c[Symbol::roster];
    for (uint32_t k : {0u, 3u, 5u}) {
        ram.write(roster + k * 0xFC + 0x64, 2, 10 + k);
        ram.write(roster + k * 0xFC + 0x60 + 0x4A, 1, 20 + k);
        ram.write(roster + k * 0xFC + 0xF0, 2, k == 5 ? 0x10 : 1);
    }
    const std::vector<Player> team = s.players();
    CHECK(team.size() == 2 && team[1].uid == 13 && team[1].level == 23 && team[1].entry == roster + 3 * 0xFC);
    ram.write(c[Symbol::match] + 0x34C, 2, 10);
    ram.write(c[Symbol::match] + 0x350, 2, 13);
    CHECK((s.lineup() == std::vector<uint16_t>{10, 13}));

    CHECK(!s.position());  // no character manager yet
    const uint32_t manager = 0x02200000, entity = manager + (ie1 ? 0x30 : 0x40) + 2 * 0xD4;
    ram.write(c[Symbol::character_manager], 4, manager);
    CHECK(!s.position());
    ram.write(manager + (ie1 ? 0x18 : 0x28), 4, 0x100);
    ram.write(entity + 0x5C, 4, 0x100);
    ram.write(entity + 0x84, 4, uint32_t(-3 * 4096));
    ram.write(entity + 0x8C, 4, 6144);
    const std::optional<Position> p = s.position();
    CHECK(p && p->x == -3 && p->y == 0 && p->z == 1.5f && p->map == "mr01b04");

    ram.write(c[Symbol::save_data] + (ie1 ? 0x86 : 0x88), 1, 2);
    ram.write(c[Symbol::save_data] + (ie1 ? 0x87 : 0x89), 1, 1);
    CHECK(s.score().ours == 2 && s.score().theirs == 1 && s.score_shown().ours == 0);
    CHECK(s.number("no.such.field") == 0 && s.field_address("players") == 0 && s.text("profile.money").empty());

    // The dialogue window: closed, a line at the bottom, two answers over it, in the middle.
    const uint32_t events = c[Symbol::event_manager], window = events + (ie1 ? 0x2B58 : 0x2B5C);
    const uint32_t place = window + (ie1 ? 0x48 : 0x44), answers = window + (ie1 ? 0x1E98 : 0x1E94);
    CHECK(!s.dialogue().open && !s.event_running());
    ram.write(place + 4, 4, 119 << 12);
    ram.write(window + 0x10, 4, 0xA0);
    CHECK(!s.dialogue().open);
    ram.write(window + 0x10, 4, 7);
    State::Dialogue d = s.dialogue();
    CHECK(d.open && !d.choosing && d.text.x0 == 0 && d.text.x1 == 256 && d.text.y0 == 112 && d.text.y1 == 192);
    ram.write(answers, 1, 2);
    ram.write(answers + 2, 2, 80);
    ram.write(answers + 4, 2, 24);
    CHECK(!s.dialogue().choosing);
    ram.write(window + 0x10, 4, 0x107);
    d = s.dialogue();
    CHECK(d.choosing && d.answers.x0 == 168 && d.answers.x1 == 248 && d.answers.y0 == 80 && d.answers.y1 == 128);
    ram.write(place, 4, 26 << 12);
    ram.write(place + 4, 4, 55 << 12);
    d = s.dialogue();
    CHECK(d.text.x0 == 26 && d.text.x1 == 230 && d.text.y0 == 48 && d.text.y1 == 128);
    ram.write(events + (ie1 ? 0x6A64 : 0x6A88), 4, 1);
    CHECK(!s.event_running());
    ram.write(events + (ie1 ? 0x6A78 : 0x6A9C), 4, 2);
    CHECK(s.event_running());
    CHECK(!s.field_menu_open());  // no SceneManager yet
    const uint32_t scenes = 0x02201000;
    ram.write(c[Symbol::app] + 0x30, 4, scenes);
    ram.write(scenes + 0x30, 4, 0x83);
    CHECK(!s.field_menu_open());
    ram.write(scenes + 0x30, 4, 0x8D);
    CHECK(s.field_menu_open());
    CHECK(s.scenes() == scenes);
    CHECK(!s.on_field());
    ram.write(scenes + 0x24, 4, 0x83);
    CHECK(s.on_field());
    ram.write(scenes + 0x18, 4, 1);  // a screen opened from the menu
    CHECK(!s.on_field() && s.field_menu_open());

    // An entry of the live roster, by its number and by its place, and the sheet.
    const uint32_t entry = c[Symbol::roster] + 5 * 0xFC;
    ram.write(c[Symbol::roster] + 0x81F0 + 4 * 0x21, 4, entry);
    CHECK(!s.roster_place(0x21) && !s.roster_entry(0x1A2) && !s.person(entry));  // not taken yet
    ram.write(entry + 0xF0, 2, 0x421);
    ram.write(entry + 0x42, 2, 0x1A2);
    ram.write(entry + 0x52, 1, 2);
    ram.write(entry + 0x55, 1, 3 << 5);
    ram.write(entry + 0x9A, 2, 77);
    CHECK(s.roster_entry(0x1A2) == entry && s.roster_place(0x21) == entry && !s.roster_place(0x84));
    const std::optional<ntr::game::Person> who = s.person(entry);
    CHECK(who.has_value());
    if (who) CHECK(who->uid == 0x1A2 && who->position == 3 && who->girl && who->ours && who->captain && !who->other_shirt);
    if (who) CHECK(who->techniques[1] == 77 && who->nickname_at == entry + 0x20);
    const uint32_t techniques = 0x02210000;
    ram.write(c[Symbol::match] + (ie1 ? 0xBB8 : 0xC1C), 4, techniques);
    ram.write(techniques + 77 * 28, 1, 7);
    ram.write(techniques + 77 * 28 + 4, 2, 30);
    ram.write(techniques + 77 * 28 + 0xF, 1, 4);
    const std::optional<ntr::game::Technique> shot = s.technique(77);
    CHECK(shot.has_value() && !s.technique(0) && !s.technique(0x200));
    if (shot) CHECK(shot->kind == 3 && shot->cost == 30 && shot->sign == 'C' && !shot->blocks);
    ram.write(techniques + 77 * 28 + 0xF, 1, 1);
    CHECK(s.technique(77)->sign == 'L' && !s.technique(77)->blocks);
    ram.write(techniques + 77 * 28 + 0xF, 1, 2);
    CHECK(!s.technique(77)->sign && !s.technique(77)->blocks);  // not a block technique
    ram.write(techniques + 77 * 28, 1, 6);
    CHECK(s.technique(77)->kind == 2 && s.technique(77)->sign == 'B' && s.technique(77)->blocks);
    ram.write(techniques + 77 * 28 + 0xF, 1, 4);
    CHECK(!s.technique(77)->sign && !s.technique(77)->blocks);  // not a shot
    ram.write(techniques + 77 * 28, 1, 9);
    CHECK(!s.technique(77)->sign && !s.technique(77)->blocks);  // never infer from a skill
    CHECK(!s.item_name_at(0));

    ram.write(c.address[0].witness[1], 4, 0);  // another build
    CHECK(!State::attach(code, ram, problem) && problem.find("save_data") != std::string::npos);
}

}  // namespace

int main() {
    for (const char* code : {"YEEF", "YEEP", "YEEI", "YEES", "BEEF", "BEBF", "BEEP", "BEBI", "BEES"}) one_game(code);
    Ram ram;
    std::string problem;
    CHECK(!State::attach("YEEJ", ram, problem));
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
