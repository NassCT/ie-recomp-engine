// The "Shop" page, to buy and to sell: what the shop has, the bag, the points and the team read from the game, its library
// called for a deal or to put a thing on a player, and what the page shows (native_shop.h). Its rules are shop_rules.h,
// what it shares with the other pages native_game.h.
//
// What the screens do was read in IE1's overlays 47 and 80 and IE2's 52 and 87, then checked on them. docs/features/NATIVE-SCREENS.md.
#include <ntr/field_menu.h>
#include <ntr/native_shop.h>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>

#include "native_game.h"
#include "native_worn.h"
#include "items_rules.h"
#include "shop_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kScene = 0x66;
constexpr uint32_t kMark = kept_mark(kScene, 1);                     // the version goes up when shop::Page changes
constexpr uint32_t kAsked = per_game(0x020D4280u, 0x020D3B60u) + 0x5C24;  // the argument of a scene: here the number of the shop's name, negative to sell
constexpr uint32_t kSellingRate = kIe1 ? 0xB92 : 0xBF4;              // from the tables: a hundredth of the price
constexpr uint32_t kKnown = 0x1240;                                  // from the save's data, IE2: a bit for each technique
constexpr uint32_t kTeamShirt = 0x17C + 0x30;                        // from the tables
constexpr uint8_t kManual = 15;

bool wanted() { return true; }
void forget() {}

bool is_worn(int kind) { return kind >= equipment::kBootsKind && kind <= equipment::kPendant; }
bool plain(uint32_t item) { return item == equipment::kPlainBoots || item == equipment::kPlainGloves; }
uint32_t entry_at(int place) { return state().roster_place(uint32_t(place)); }

// The place a thing would take on one of the team, -1: they cannot wear it; `now`: what is there.
int place_on(uint32_t entry, const equipment::Thing& t, equipment::Thing& now) {
    equipment::Thing worn[kEquipSlots];
    const bool keeper = read_worn(entry, worn);
    const int slot = is_worn(t.kind) ? equipment::place_for(t.kind, worn, keeper) : -1;
    if (slot >= 0) now = worn[slot];
    return slot;
}

shop::Facts look(const shop::Page& p) {
    shop::Facts f;
    f.selling = p.selling != 0;
    f.money = int(state().money());
    auto add = [&](uint16_t id, int owned) {
        const Item it = item_at(id);
        const int count = state().item_count(id);
        if (!it.kind || !it.price || (f.selling && !count)) return;
        const int price = f.selling ? int(it.price) * int(rd16(tables() + kSellingRate)) / 100 : it.price;
        f.lines.push_back({id, it.kind, uint8_t(count), uint8_t(owned), price});
    };
    if (!f.selling) {
        for (int i = 0; i < std::min<int>(p.goods_count, shop::kGoods); i++) add(p.goods[i], p.owned[i]);
    } else {
        const uint16_t shirt = rd16(tables() + kTeamShirt);
        const auto offer = [&](uint16_t id) {
            if (id && id < 0x400 && id != shirt) add(id, 0);
        };
        if (kIe1) {
            for (uint16_t id = 1; id < 0x400; id++) offer(id);  // IE1's screen lists them by number
        } else {
            for (const uint16_t id : items_sorted()) offer(id);
        }
    }
    const shop::Line* const l = shop::chosen(p, f);
    const equipment::Thing thing = l && is_worn(l->kind) && !plain(l->item) ? worn_thing(l->item, l->count) : equipment::Thing{};
    for (int i = 0; i < kShopPlayers; i++) {
        const uint32_t e = entry_at(i);
        if (!e) continue;
        f.players[i] = rd16(e + 0x42u);
        equipment::Thing now;
        f.can_wear[i] = (!kIe1 || theme_on() == PageTheme::None) && thing.item && thing.count &&  // IE1's screen puts nothing on, nor do the themes there
                        place_on(e, thing, now) >= 0 && now.item != thing.item;
    }
    return f;
}

// The shop's things as the game gives them, and how many of each there are.
void read_goods(const Game& game, shop::Page& p) {
    if (p.selling) return;
    constexpr uint32_t goods = kKept + offsetof(shop::Page, goods);
    p.goods_count = uint8_t(std::min<uint32_t>(game(code::kShopGoods, {tables(), goods, shop::kGoods, 0}), shop::kGoods));
    for (uint32_t i = 0; i < p.goods_count; i++) {
        p.goods[i] = rd16(goods + 2 * i);
        p.owned[i] = uint8_t(std::min<uint32_t>(game(code::kOwned, {tables(), p.goods[i]}), 0xFF));
    }
    if (kIe1) return;
    // IE2's screen lists them in the cartridge's order, and takes note of the manuals of the bag.
    std::pair<uint16_t, uint8_t> sorted[shop::kGoods];
    int count = 0;
    for (const uint16_t id : items_sorted()) {
        const auto at = std::find(p.goods, p.goods + p.goods_count, id);
        if (id && at != p.goods + p.goods_count && count < shop::kGoods) sorted[count++] = {id, p.owned[at - p.goods]};
    }
    p.goods_count = uint8_t(count);
    for (int i = 0; i < count; i++) p.goods[i] = sorted[i].first, p.owned[i] = sorted[i].second;
}
void know_manuals(const Game& game) {
    if (kIe1) return;
    for (uint32_t id = 1; id < 0x400; id++) {
        if (!state().item_count(id)) continue;
        if (const Item it = item_at(id); it.kind == kManual && !(it.effect >> 14) && it.number() > 0) game(code::kKnownTechnique, {tables(), uint32_t(it.number())});
    }
}

int taught(uint32_t item) {  // by a manual, 0: nothing
    const Item it = item_at(item);
    return it.kind == kManual && !(it.effect >> 14) ? std::max(it.number(), 0) : 0;
}
bool knows(uint32_t entry, int technique) {
    for (uint32_t i = 0; i < 6; i++)
        if (rd16(entry + 0x98u + 2 * i) == technique) return true;
    return false;
}

// Who could learn from the chosen manual: asked once, it costs a search.
void ask(const Game& game, shop::Page& p, const shop::Facts& f) {
    const shop::Line* const l = shop::chosen(p, f);
    const uint16_t item = l ? l->item : uint16_t(0);
    if (p.asked == item) return;
    p.asked = item, p.can = p.has = 0;
    const int technique = taught(item);
    if (technique <= 0 || technique >= 0x200) return;
    const uint32_t record = rd32(tables() + NTR_MATCH_COMMANDS) + uint32_t(technique) * 28u;
    for (int i = 0; i < kShopPlayers; i++) {
        const uint32_t e = entry_at(i);
        if (!e) continue;
        if (knows(e, technique)) p.has |= uint16_t(1u << i);
        else if (game(code::kCanLearn, {tables(), e, record, 1})) p.can |= uint16_t(1u << i);
    }
}

void close_page(const Game& game, shop::Page& p) {
    p.mark = 0;
    store_kept(p);
    game(code::kDropLearning, {tables()});
    leave_page(game, kScene, 0);
}

void act(const Game& game, shop::Page& p, const shop::Facts& f, shop::Result r) {
    const shop::Line* const l = shop::chosen(p, f);
    if (r.deal && l) {
        if (r.deal > shop::most(*l, f) || game(f.selling ? code::kSell : code::kBuy, {tables(), l->item, uint32_t(r.deal)})) {
            sound(game, uint32_t(shop::kSoundNo));
            return;
        }
        p.done = l->item, p.done_count = uint16_t(r.deal), p.fresh = shop::kFreshFrames;
        p.amount = 1;
        know_manuals(game);
        read_goods(game, p);
    }
    if (r.wear && l) {
        const uint32_t e = state().roster_entry(r.wear);
        equipment::Thing now;
        const int slot = e ? place_on(e, worn_thing(l->item, 1), now) : -1;
        if (slot < 0) return;
        p.done = l->item, p.done_count = 0, p.fresh = shop::kFreshFrames;
        put_on(game, r.wear, uint32_t(slot), l->item);
        read_goods(game, p);
    }
    sound(game, uint32_t(r.sound));
}

void frame(const Game& game, const PageInput& in) {
    shop::Page p = load_kept<shop::Page>();
    if (p.mark != kMark) {
        p = {};
        p.mark = kMark;
        const uint32_t asked_for = rd32(kAsked);
        p.shop = uint8_t(asked_for), p.selling = asked_for >> 31;
        game(code::kLoadLearning, {tables()});
        know_manuals(game);
        read_goods(game, p);
    }
    shop::Facts f = look(p);
    const uint16_t item = p.item;
    shop::keep_in_range(p, f);
    if (p.item != item) f = look(p);  // who can wear it
    ask(game, p, f);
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
        const shop::Result r = in.area >= 0 ? shop::click(p, f, in.area) : shop::press(p, f, in.pressed, in.repeated);
        act(game, p, f, r);
        if (r.leave) {
            p.leaving = kFadeFrames;
            fade_out(game);
        }
        f = look(p);
        shop::keep_in_range(p, f);
        ask(game, p, f);
    }
    store_kept(p);
}

void off(const Game& game) { game(code::kDropLearning, {tables()}); }  // the rest was done with the game's own library

std::string shop_name(int number) {  // a line each, of any length
    const char* const path = "/data_iz/logic/" NTR_LANGUAGE "/ShopName.dat";
    const std::vector<uint8_t>& f = native_file(path);
    auto at = f.begin();
    for (int i = 0; i < number && at != f.end(); i++) {
        at = std::find(at, f.end(), uint8_t('\n'));
        if (at != f.end()) ++at;
    }
    const auto end = std::find_if(at, f.end(), [](uint8_t c) { return c == '\r' || c == '\n' || !c; });
    return at == end ? std::string() : native_text(path, size_t(at - f.begin()), size_t(end - at));
}

ShopItem show(const shop::Line& l) {
    ShopItem out{l.item, item_name(l.item), l.kind, l.count, l.price, false, {}};
    const uint32_t technique = uint32_t(taught(l.item));
    if (technique) read_technique(technique, 0, out.teaches);
    out.fresh = !kIe1 && technique && !(rd8(save_data() + kKnown + technique / 8) >> technique % 8 & 1);
    return out;
}

ShopKind side_of(int kind) {
    if (items::tab_of(kind) == kItemsToUse) return ShopKind::Gauge;
    return is_worn(kind) ? ShopKind::Worn : kind == kManual ? ShopKind::Manual : ShopKind::Other;
}

}  // namespace

const Page native::kShopPage = {kScene, wanted, frame, forget, off};

bool native_shop_view(ShopView& v) {
    if (!page_shown(kScene)) return false;
    v = {};
    v.dark = 1;
    v.theme = theme_on();
    shop::Page p = load_kept<shop::Page>();
    if (p.mark != kMark) return true;
    const shop::Facts f = look(p);
    shop::keep_in_range(p, f);
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.name = shop_name(p.shop);
    v.selling = f.selling;
    v.mode = shop::mode_of(p);
    v.count = int(f.lines.size()), v.scroll = p.scroll, v.line = p.line;
    v.money_word = points_word(0);
    v.money = f.money, v.amount = p.amount;
    v.player = p.player, v.yes = p.yes != 0;
    v.can_wear = shop::can_wear(f);
    for (int i = 0; i < kShopLines && p.scroll + i < v.count; i++) v.shown[i] = show(f.lines[size_t(p.scroll + i)]);
    v.fresh = float(p.fresh) / shop::kFreshFrames;
    if (p.fresh) v.done = item_name(p.done), v.done_count = p.done_count;
    const shop::Line* const l = shop::chosen(p, f);
    equipment::Thing thing;
    items::Line eaten;
    if (l) {
        v.chosen = show(*l);
        v.about = item_words(l->item);
        v.kind = side_of(l->kind);
        v.most = shop::most(*l, f), v.why = shop::why(*l, f);
        v.total = p.amount * l->price;
        if (v.kind == ShopKind::Worn) thing = worn_thing(l->item, 1);
        if (v.kind == ShopKind::Gauge) v.points = item_at(l->item).number(), eaten = {l->item, l->kind, 1, int16_t(v.points), 1};
    }
    int unpacked = 0;
    for (int i = 0; i < kShopPlayers; i++) {
        const uint32_t e = entry_at(i);
        const std::optional<game::Person> who = e ? state().person(e) : std::nullopt;
        if (!who) continue;
        ShopPlayer& out = v.players[i];
        out.who.uid = who->uid;
        out.who.name = letters_at(who->nickname_at, 16);
        out.who.position = who->position, out.who.element = who->element;
        unpacked += native_portrait(e, PageTeam::Ours, out.who, unpacked < 3);
        out.fp_max = int(who->fp_max), out.tp_max = int(who->tp_max);
        out.fp = std::min<int>(who->fp, out.fp_max), out.tp = std::min<int>(who->tp, out.tp_max);
        if (v.kind == ShopKind::Gauge) {
            const items::Player tired{who->uid, int16_t(out.fp), int16_t(out.fp_max), int16_t(out.tp), int16_t(out.tp_max)};
            out.gain_fp = items::gain_fp(eaten, tired), out.gain_tp = items::gain_tp(eaten, tired);
            out.can = out.gain_fp || out.gain_tp;
        } else if (v.kind == ShopKind::Worn) {
            equipment::Thing now;
            out.can = place_on(e, thing, now) >= 0;
            out.has = out.can && now.item == thing.item;
            for (int k = 0; k < kShopStats && out.can; k++) out.change[k] = thing.gives[k] - now.gives[k];
        } else if (v.kind == ShopKind::Manual && p.asked == l->item) {
            out.can = p.can >> i & 1, out.has = p.has >> i & 1;
        }
    }
    return true;
}

#else

bool native_shop_view(ShopView&) { return false; }

#endif

}  // namespace ntr
