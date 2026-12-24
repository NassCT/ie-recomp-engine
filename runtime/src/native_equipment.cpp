// The "Equipment" page: what the players wear and what the bag has read from the game, its library called to put a thing
// on or take it off, and what the page shows (native_equipment.h). Its rules are equipment_rules.h, what it shares with
// the other pages native_game.h.
//
// What the screen does was read in IE1's overlay 41 and IE2's 46, then checked on the DS screen. docs/features/NATIVE-SCREENS.md.
#include <ntr/native_equipment.h>

#include <algorithm>
#include <iterator>
#include <optional>

#include "equipment_rules.h"
#include "native_game.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kScene = 0x5D;
constexpr uint32_t kMark = kept_mark(kScene, 2);  // the version goes up when equipment::Page changes
constexpr uint32_t kTeamGloves = 0x17C + 0x34;    // from the tables: our team's own

bool wanted() { return field_menu_asks(); }
void forget() {}

equipment::Thing thing(uint32_t item, int count) {
    if (!item) return {};
    const Item it = item_at(item);
    equipment::Thing t{uint16_t(item), it.kind, uint8_t(count), {}};
    const ItemBonus bonus = item_bonus(it);
    std::copy(std::begin(bonus.stats), std::end(bonus.stats), t.gives);
    t.gives[7] = bonus.fp, t.gives[8] = bonus.tp;
    return t;
}

bool in_team(uint32_t uid) {
    for (uint32_t i = 0; i < uint32_t(kEquipPlayers); i++)
        if (const uint32_t e = state().roster_place(i); e && rd16(e + 0x42u) == uid) return true;
    return false;
}

equipment::Facts look(const equipment::Page& p) {
    equipment::Facts f;
    f.alone = p.alone != 0;
    if (f.alone) f.players[f.count++] = p.uid;
    for (uint32_t i = 0; i < uint32_t(kEquipPlayers) && !f.alone; i++)
        if (const uint32_t e = state().roster_place(i)) f.players[f.count++] = rd16(e + 0x42u);
    const uint32_t e = p.uid ? state().roster_entry(p.uid) : 0;
    if (!e) return f;
    f.keeper = rd16(e + 0xF0u) & 0x80u;
    for (uint32_t i = 0; i < 3; i++) f.worn[i] = thing(rd16(e + 0x70u + 2 * i), 1);
    if (f.keeper) f.worn[equipment::kGloves] = thing(rd16(tables() + kTeamGloves), 1);
    if (const std::optional<game::Person> who = state().person(e)) f.position = uint8_t(who->position);
    const int slot = std::min<int>(p.slot, kEquipSlots - 1);
    for (const uint16_t id : items_sorted()) {
        const int count = state().item_count(id);
        if (!count) continue;
        const uint8_t kind = item_at(id).kind;
        if (kind < equipment::kBootsKind || kind > equipment::kPendant) continue;
        equipment::offer(f, thing(id, count));
        if (slot == equipment::kGloves && !f.keeper) continue;
        if (f.lines_count < equipment::kMostLines && equipment::fits(slot, id, kind, f.worn)) f.lines[f.lines_count++] = thing(id, count);
    }
    return f;
}

void close_page(const Game& game, equipment::Page& p) {
    uint32_t scene = 0;
    switch (equipment::Leave(p.leave)) {
        case equipment::Leave::Items: scene = 0x5B; break;
        case equipment::Leave::Techniques: scene = 0x5C; break;
        case equipment::Leave::Formation: scene = 0x5A; break;
        default: scene = opened_from();
    }
    wr16(asked() + 0x6Cu, p.uid);  // the next screen opens on the same player
    p.mark = 0;
    store_kept(p);
    leave_page(game, kScene, scene);
}

// As the cartridge's screen does it: what is worn goes back to the bag first.
void change(const Game& game, const equipment::Page& p, uint32_t slot, uint32_t item) {
    if (slot == equipment::kGloves) {
        game(code::kWearGloves, {tables(), rd8(asked() + 0x68u), item ? item : equipment::kPlainGloves});
        return;
    }
    const bool put_on = item != 0;  // the stats are worked out once, by the last of the two calls
    if (!item && slot == equipment::kBoots) item = equipment::kPlainBoots;
    game(code::kTakeOff, {tables(), p.uid, slot, !put_on});
    if (item) game(code::kWear, {tables(), p.uid, item, slot, 1});
}

void frame(const Game& game, const PageInput& in) {
    equipment::Page p = load_kept<equipment::Page>();
    if (p.mark != kMark) {
        refresh_team(game);
        p = {};
        p.mark = kMark;
        p.uid = rd16(asked() + 0x6Cu);
        wr16(asked() + 0x6Cu, 0);
        p.alone = !kIe1 && p.uid && state().roster_entry(p.uid) && !in_team(p.uid);  // IE2: one of the reserve, from "Players"
    }
    auto read = [&] {
        equipment::Facts f = look(p);
        for (int i = 0; i < 2 && !equipment::keep_in_range(p, f); i++) f = look(p);
        return f;
    };
    const equipment::Facts f = read();
    p.frames = int16_t(std::clamp(p.frames + 1, 0, 100));
    if (p.fresh) --p.fresh;
    if (p.leaving) {
        if (p.leaving < 0 || p.leaving > kFadeFrames) p.leaving = kFadeFrames;
        if (--p.leaving == 0) {
            close_page(game, p);
            return;
        }
    } else if (p.frames >= kFadeFrames) {
        equipment::Result r;
        if (in.area >= 0) r = equipment::click(p, f, in.area);
        if (in.area < 0 || (in.pressed && equipment::only_over(in.area))) r = equipment::press(p, f, in.pressed, in.repeated);
        if (r.leave != equipment::Leave::No && r.leave != equipment::Leave::Back && rd8(asked() + 0x69u)) r = {equipment::kSoundNo};
        sound(game, uint32_t(r.sound));
        if (r.wear || r.take_off) {
            change(game, p, p.slot, r.wear);
            p.fresh = equipment::kFreshFrames;
        }
        if (r.best) {
            for (uint32_t i = 0; i < uint32_t(kEquipSlots); i++)
                if (f.best[i].item) change(game, p, i, f.best[i].item);
            p.fresh = equipment::kFreshFrames;
        }
        if (r.leave != equipment::Leave::No) {
            p.leave = uint8_t(r.leave);
            p.leaving = kFadeFrames;
            fade_out(game);
        }
        read();
    }
    if (const uint32_t e = p.uid ? state().roster_entry(p.uid) : 0) {
        int16_t stats[8];
        read_stats(game, e, stats);
        std::copy(stats + 1, stats + 8, p.stats);
        if (const std::optional<game::Person> who = state().person(e)) p.stats[7] = int16_t(who->fp_max), p.stats[8] = int16_t(who->tp_max);
    }
    store_kept(p);
}

void off(const Game&) {}  // everything was done with the game's own library

EquipItem show(const equipment::Thing& t, const equipment::Thing& worn) {
    EquipItem out{t.item, t.item ? item_name(t.item) : std::string(), t.kind, t.count, {}};
    for (int i = 0; i < kEquipStats; i++) out.change[i] = t.gives[i] - worn.gives[i];
    return out;
}

}  // namespace

const Page native::kEquipmentPage = {kScene, wanted, frame, forget, off};

bool native_equipment_view(EquipView& v) {
    if (!page_shown(kScene)) return false;
    v = {};
    v.dark = 1;
    equipment::Page p = load_kept<equipment::Page>();
    if (p.mark != kMark) return true;
    const equipment::Facts f = look(p);
    equipment::keep_in_range(p, f);
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.mode = EquipMode(p.mode);
    v.count = f.count, v.player = equipment::player_line(p, f);
    v.alone = f.alone;
    v.keeper = f.keeper;
    v.slot = p.slot, v.lines = f.lines_count, v.scroll = p.scroll, v.line = p.line;
    v.option = p.option, v.can_take_off = equipment::can_take_off(p, f);
    v.fresh = float(p.fresh) / equipment::kFreshFrames;
    std::copy(std::begin(p.stats), std::end(p.stats), v.stats);
    const equipment::Thing& worn = f.worn[p.slot];
    for (int i = 0; i < kEquipSlots; i++) v.worn[i] = show(f.worn[i], f.worn[i]);
    for (int i = 0; i < kEquipLines && p.scroll + i < f.lines_count; i++) v.shown[i] = show(f.lines[p.scroll + i], worn);
    v.can_best = equipment::better(f), v.yes = p.yes != 0;
    for (int i = 0; i < kEquipSlots; i++) {
        if (!f.best[i].item) continue;
        v.best[i] = show(f.best[i], f.worn[i]);
        for (int k = 0; k < kEquipStats && v.mode == EquipMode::Best; k++) v.change[k] += v.best[i].change[k];
    }
    const equipment::Thing* const over = v.mode == EquipMode::List ? equipment::chosen(p, f) : nullptr;
    if (over) std::copy_n(show(*over, worn).change, kEquipStats, v.change);
    if (const uint32_t item = over ? over->item : worn.item) v.about = item_words(item);
    int unpacked = 0;
    for (int i = 0; i < f.count; i++) {
        const std::optional<game::Person> who = state().person(state().roster_entry(f.players[i]));
        if (!who) continue;
        TeamPlayer& out = v.players[i];
        out.uid = who->uid;
        out.name = letters_at(who->nickname_at, 16);
        out.position = who->position, out.element = who->element;
        out.level = rd8(who->entry + 0xAAu);
        unpacked += native_portrait(who->entry, PageTeam::Ours, out, unpacked < 3);
    }
    return true;
}

#else

bool native_equipment_view(EquipView&) { return false; }

#endif

}  // namespace ntr
