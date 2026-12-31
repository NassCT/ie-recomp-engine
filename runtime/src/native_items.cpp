// The "Items" page: the bag and the team read from the game, its library called to give an item or throw one away, and
// what the page shows (native_items.h). Its rules are items_rules.h, what it shares with the other pages native_game.h.
//
// What the screen does was read in IE1's overlay 44 and IE2's 49, then checked on the DS screen. docs/features/NATIVE-SCREENS.md.
#include <ntr/native_items.h>

#include <algorithm>
#include <iterator>
#include <optional>

#include "items_rules.h"
#include "native_game.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kScene = 0x5B;
constexpr uint32_t kMark = kept_mark(kScene, 1);  // the version goes up when items::Page changes

bool wanted() { return field_menu_asks() && !in_match(); }

items::Facts look(int tab) {
    items::Facts f;
    const uint32_t bag = state().field_address("items");
    auto add = [&](uint16_t id) {
        const int count = id && id < 0x400 ? rd8(bag + id) : 0;
        if (!count || f.count == items::kMostLines) return;
        const Item it = item_at(id);
        if (items::tab_of(it.kind) != tab) return;
        f.lines[f.count++] = {id, it.kind, uint8_t(count), int16_t(it.worn() ? 0 : it.number()), uint8_t(it.price != 0)};
    };
    if (kIe1) {
        for (uint16_t id = 1; id < 0x400; id++) add(id);  // IE1's screen lists them by number
    } else {
        for (const uint16_t id : items_sorted()) add(id);
    }
    for (uint32_t i = 0; i < uint32_t(kItemsPlayers); i++) {
        const std::optional<game::Person> who = state().person(state().roster_place(i));
        if (!who) continue;
        f.team[i] = {who->uid, int16_t(who->fp), int16_t(who->fp_max), int16_t(who->tp), int16_t(who->tp_max)};
    }
    return f;
}

// Where the list was when another of the menu's screens was opened from it.
struct {
    uint8_t tab = 0;
    int16_t line = 0, scroll = 0;
} g_shown;
void forget() { g_shown = {}; }

void close_page(const Game& game, items::Page& p) {
    const items::Leave to = items::Leave(p.leave);
    uint32_t scene = 0;
    switch (to) {
        case items::Leave::Equipment: scene = 0x5D; break;
        case items::Leave::Techniques: scene = 0x5C; break;
        case items::Leave::Formation: scene = 0x5A; break;
        default: scene = opened_from();
    }
    if (to == items::Leave::Back) g_shown = {};
    else g_shown = {p.tab, p.line, p.scroll};
    p.mark = 0;
    store_kept(p);
    leave_page(game, kScene, scene);
}

void give(const Game& game, items::Page& p, const items::Result& r) {
    const uint32_t entry = entry_by_uid(game, r.to);
    if (!entry) return;
    const int fp = int16_t(rd16(entry + 0x94u)), tp = int16_t(rd16(entry + 0x96u));
    if (game(code::kItemUse, {tables(), r.to, r.give, 0})) {
        sound(game, items::kSoundNo);
        return;
    }
    game(code::kItemUsed, {tables()});
    sound(game, items::kSoundUse);
    p.given_to = r.to;
    p.given_fp = int16_t(int16_t(rd16(entry + 0x94u)) - fp);
    p.given_tp = int16_t(int16_t(rd16(entry + 0x96u)) - tp);
    p.fresh = items::kGiftFrames;
}

// One thing after the other, as if each had been given by hand.
void heal(const Game& game, items::Page& p, const items::Facts& f) {
    int fp = 0, tp = 0;
    for (const items::Step& step : items::heal_plan(f)) {
        const uint32_t uid = f.team[step.place].uid, entry = entry_by_uid(game, uid);
        if (!entry) continue;
        const int fp_before = int16_t(rd16(entry + 0x94u)), tp_before = int16_t(rd16(entry + 0x96u));
        if (game(code::kItemUse, {tables(), uid, step.item, 0})) continue;
        game(code::kItemUsed, {tables()});
        fp += int16_t(rd16(entry + 0x94u)) - fp_before, tp += int16_t(rd16(entry + 0x96u)) - tp_before;
    }
    if (!fp && !tp) return;
    p.given_to = kItemsAll, p.given_fp = int16_t(fp), p.given_tp = int16_t(tp);
    p.fresh = items::kGiftFrames;
}

void frame(const Game& game, const PageInput& in) {
    items::Page p = load_kept<items::Page>();
    if (p.mark != kMark) {
        refresh_team(game);
        p = {};
        p.mark = kMark;
        p.tab = g_shown.tab, p.line = g_shown.line, p.scroll = g_shown.scroll;
        g_shown = {};
    }
    p.tab = uint8_t(std::min<int>(p.tab, kItemsTabs - 1));
    items::Facts f = look(p.tab);
    items::keep_in_range(p, f);
    p.frames = int16_t(std::clamp(p.frames + 1, 0, 100));
    if (p.fresh) --p.fresh;
    if (p.quiet) --p.quiet;
    if (p.leaving) {
        if (p.leaving < 0 || p.leaving > kFadeFrames) p.leaving = kFadeFrames;
        if (--p.leaving == 0) {
            close_page(game, p);
            return;
        }
    } else if (p.frames >= kFadeFrames) {
        items::Result r = in.area >= 0 ? items::click(p, f, in.area) : items::press(p, f, in.pressed, in.repeated);
        const bool away = r.leave != items::Leave::No;
        if (away && r.leave != items::Leave::Back && rd8(asked() + 0x69u)) r = {items::kSoundNo};  // a lesson of the story
        if (r.give) give(game, p, r);
        else sound(game, uint32_t(r.sound));
        if (r.heal) heal(game, p, f);
        if (r.discard) game(code::kItemDiscard, {tables(), r.discard, 1, 0});
        if (r.leave != items::Leave::No) {
            p.leave = uint8_t(r.leave);
            p.leaving = kFadeFrames;
            fade_out(game);
        }
        f = look(p.tab);
        items::keep_in_range(p, f);
    }
    store_kept(p);
}

void off(const Game&) {}  // everything was done with the game's own library

ItemsLine show(const items::Line& line) {
    return {line.item, item_name(line.item), line.kind, line.count, line.points};
}

}  // namespace

const Page native::kItemsPage = {kScene, wanted, frame, forget, off};

bool native_items_view(ItemsView& v) {
    if (!page_shown(kScene)) return false;
    v = {};
    v.dark = 1;
    v.theme = theme_on();
    items::Page p = load_kept<items::Page>();
    if (p.mark != kMark) return true;
    p.tab = uint8_t(std::min<int>(p.tab, kItemsTabs - 1));
    const items::Facts f = look(p.tab);
    items::keep_in_range(p, f);
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.mode = p.mode <= int(ItemsMode::Heal) ? ItemsMode(p.mode) : ItemsMode::List;
    v.tab = p.tab;
    v.count = f.count, v.scroll = p.scroll, v.line = p.line;
    v.option = p.option, v.yes = p.yes != 0, v.player = p.player;
    for (int i = 0; i < kItemsLines && p.scroll + i < f.count; i++) v.shown[i] = show(f.lines[p.scroll + i]);
    const items::Line* const item = items::chosen(p, f);
    if (item) {
        v.chosen = show(*item);
        v.about = item_words(item->item);
        v.usable = items::tab_of(item->kind) == kItemsToUse;
        v.can_discard = items::can_discard(*item);
    }
    const std::vector<items::Step> plan = p.tab == kItemsToUse ? items::heal_plan(f) : std::vector<items::Step>();
    const bool healing = v.mode == ItemsMode::Heal;
    items::Player healed[kItemsPlayers];
    std::copy(std::begin(f.team), std::end(f.team), healed);
    v.can_heal = !plan.empty();
    if (healing) {
        for (int i = 0; i < f.count; i++) {
            const int used = int(std::count_if(plan.begin(), plan.end(), [&](const items::Step& s) { return s.item == f.lines[i].item; }));
            if (!used) continue;
            v.spent.push_back(show(f.lines[i]));
            v.spent.back().count = used;
        }
        for (const items::Step& s : plan) {
            const auto line = std::find_if(f.lines, f.lines + f.count, [&](const items::Line& l) { return l.item == s.item; });
            items::Player& who = healed[s.place];
            const int fp = items::gain_fp(*line, who), tp = items::gain_tp(*line, who);
            who.fp = int16_t(who.fp + fp), who.tp = int16_t(who.tp + tp);
        }
    }
    int unpacked = 0;
    for (int i = 0; i < kItemsPlayers; i++) {
        const items::Player& who = f.team[p.order[i]];
        const std::optional<game::Person> person = who.uid ? state().person(state().roster_entry(who.uid)) : std::nullopt;
        if (!person) continue;
        ItemsPlayer& out = v.players[i];
        out.who.uid = who.uid;
        out.who.name = letters_at(person->nickname_at, 16);
        out.who.position = person->position, out.who.element = person->element;
        out.fp_max = who.fp_max, out.tp_max = who.tp_max;
        out.fp = std::min(who.fp, who.fp_max), out.tp = std::min(who.tp, who.tp_max);
        if (item) {
            out.gain_fp = items::gain_fp(*item, who), out.gain_tp = items::gain_tp(*item, who);
            out.can = items::can_give(*item, who);
        }
        if (healing) out.gain_fp = healed[p.order[i]].fp - who.fp, out.gain_tp = healed[p.order[i]].tp - who.tp, out.can = true;
        unpacked += native_portrait(person->entry, PageTeam::Ours, out.who, unpacked < 3);
        if (p.fresh && p.given_to == who.uid) v.given_name = out.who.name;
    }
    if (p.fresh) v.fresh = float(p.fresh) / items::kGiftFrames, v.given_to = p.given_to, v.given_fp = p.given_fp, v.given_tp = p.given_tp;
    return true;
}

#else

bool native_items_view(ItemsView&) { return false; }

#endif

}  // namespace ntr
