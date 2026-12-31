// The "Techniques" page: what the players know, the manuals of the bag and the partners read from the game, its library
// called to teach a technique or to choose partners, and what the page shows (native_techniques.h). Its rules are
// techniques_rules.h, what it shares with the other pages native_game.h.
//
// What the screen does was read in IE1's overlay 48 and IE2's 53, then checked on the DS screen. docs/features/NATIVE-SCREENS.md.
#include <ntr/native_techniques.h>

#include <algorithm>
#include <iterator>
#include <optional>

#include "native_game.h"
#include "techniques_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kScene = 0x5C;
constexpr uint32_t kMark = kept_mark(kScene, 1);  // the version goes up when techniques::Page changes
constexpr uint8_t kManual = 15;                   // the kind of an item
constexpr uint8_t kSomeone = 0x51;                // what a technique asks of its partners: to be some players, always there
constexpr uint16_t kNoForm = 0x10;                // a player's flags (+0xBA): the story keeps them in this form

bool wanted() { return field_menu_asks(); }
void forget() {}

uint32_t entry_of(uint32_t uid) { return uid ? state().roster_entry(uid) : 0; }

bool in_team(uint32_t uid) {
    for (uint32_t i = 0; i < uint32_t(kTechPlayers); i++)
        if (const uint32_t e = state().roster_place(i); e && rd16(e + 0x42u) == uid) return true;
    return false;
}

techniques::Facts look(const techniques::Page& p) {
    techniques::Facts f;
    f.alone = p.alone != 0, f.bag_open = !in_match();
    for (uint32_t i = 0; i < uint32_t(kTechPlayers); i++)
        if (const uint32_t e = state().roster_place(i)) f.players[f.count++] = rd16(e + 0x42u);
    if (f.alone) f.players[f.count] = p.uid;
    const uint32_t e = entry_of(p.uid);
    if (!e) return f;
    f.other_form = other_form(p.uid) && !(rd16(e + 0xBAu) & kNoForm);
    for (uint32_t i = 0; i < uint32_t(kTechSlots); i++) {
        const uint16_t id = rd16(e + 0x98u + 2 * i);
        const Partners partners = technique_partners(id);
        f.known[i] = {id, partners.count, partners.needs != 0, partners.needs == kSomeone};
    }
    for (const uint16_t item : items_sorted()) {
        if (f.lines_count == kTechManuals) break;
        const int count = state().item_count(item);
        if (!count) continue;
        const Item it = item_at(item);
        if (it.kind != kManual || it.effect >> 14 || !it.number()) continue;  // five are "reserved", with no name: no game gives them
        f.lines[f.lines_count++] = {item, uint16_t(it.number()), uint8_t(count)};
    }
    return f;
}

// What the page keeps of the game's answers: they cost a search of the whole club.
void ask(const Game& game, techniques::Page& p, const techniques::Facts& f) {
    const uint32_t e = entry_of(p.uid);
    if (!e) return;
    if (!p.asked) {
        p.asked = 1, p.mates_asked = 0;
        for (int i = 0; i < f.lines_count; i++) {
            const uint16_t id = f.lines[i].id;
            const uint32_t record = id && id < 0x200 ? rd32(tables() + NTR_MATCH_COMMANDS) + id * 28u : 0;
            const bool known = id && std::any_of(std::begin(f.known), std::end(f.known), [&](const techniques::Known& k) { return k.id == id; });
            p.can[i] = uint8_t(known ? TechCan::Known : record && game(code::kCanLearn, {tables(), e, record, 1}) ? TechCan::Yes : TechCan::No);
        }
        for (uint32_t i = 0; i < uint32_t(kTechSlots); i++) {
            p.mates[i][0] = p.mates[i][1] = 0;
            if (!f.known[i].id || !f.known[i].needs) continue;
            wr32(kScratch, 0);
            game(code::kPartners, {tables(), e, i, kScratch, 0});
            for (uint32_t k = 0; k < uint32_t(kTechMates); k++) p.mates[i][k] = rd16(kScratch + 2 * k);
        }
    }
    if (p.mates_asked) return;
    p.mates_asked = 1;
    const auto fits = [&](uint32_t slot, uint32_t uid) {
        const uint32_t mate = entry_of(uid);
        return mate && game(code::kCanPartner, {tables(), e, slot, mate, uint32_t(in_match())}) == 0;
    };
    for (uint32_t i = 0; i < uint32_t(kTechSlots); i++)
        for (int k = 0; k < kTechMates; k++) p.fits[i][k] = p.mates[i][k] && fits(i, p.mates[i][k]);
    std::fill(std::begin(p.can_mate), std::end(p.can_mate), uint8_t(0));
    if (!techniques::can_set(p, f)) return;
    // Two forms of one player are the same one to IE1 only.
    const auto same = [](uint32_t a, uint32_t b) { return kIe1 ? (a & 0xFFF) == (b & 0xFFF) : a == b; };
    const uint16_t other = p.mates[p.slot][!p.place];
    p.can_mate[0] = !f.known[p.slot].someone;
    for (int i = 0; i < f.count; i++) {
        const uint16_t uid = f.players[i];
        p.can_mate[i + 1] = uid != p.uid && !(other && same(uid, other)) && fits(p.slot, uid);
    }
}

void close_page(const Game& game, techniques::Page& p) {
    uint32_t scene = 0;
    switch (techniques::Leave(p.leave)) {
        case techniques::Leave::Items: scene = 0x5B; break;
        case techniques::Leave::Equipment: scene = 0x5D; break;
        case techniques::Leave::Formation: scene = 0x5A; break;
        default: scene = opened_from();
    }
    wr16(asked() + 0x6Cu, p.uid);  // the next screen opens on the same player
    p.mark = 0;
    store_kept(p);
    game(code::kDropLearning, {tables()});
    leave_page(game, kScene, scene);
}

void act(const Game& game, techniques::Page& p, const techniques::Facts& f, techniques::Result r) {
    if (r.learn) {
        const techniques::Manual* const manual = techniques::chosen(p, f);
        if (!manual || !game(code::kLearn, {tables(), p.uid, manual->id, p.slot})) {
            sound(game, uint32_t(techniques::kSoundNo));
            return;
        }
        game(code::kItemDiscard, {tables(), manual->item, 1, 1});
        if (!kIe1) game(code::kKnownTechnique, {tables(), manual->id});  // the club's own list
        p.fresh = techniques::kFreshFrames;
    }
    if (r.mates) {
        const uint16_t(&mates)[kTechMates] = p.mates[p.slot];
        const uint32_t kept = game(code::kSetPartners, {tables(), entry_of(p.uid), p.slot, entry_of(mates[0]), entry_of(mates[1])});
        if (kept) p.fresh = techniques::kFreshFrames;
        else r.sound = techniques::kSoundMove;  // the other one no longer fits: kept once it is changed too
    }
    if (r.form) {
        const uint16_t other = other_form(p.uid);
        game(code::kChangeForm, {tables(), p.uid, 0});
        if (entry_of(other)) p.uid = other;
    }
    sound(game, uint32_t(r.sound));
}

void frame(const Game& game, const PageInput& in) {
    techniques::Page p = load_kept<techniques::Page>();
    if (p.mark != kMark) {
        p = {};
        p.mark = kMark;
        p.uid = rd16(asked() + 0x6Cu);
        wr16(asked() + 0x6Cu, 0);
        p.alone = !kIe1 && p.uid && entry_of(p.uid) && !in_team(p.uid);  // IE2: one of the reserve, from "Players"
        game(code::kLoadLearning, {tables()});
    }
    auto read = [&] {
        techniques::Facts f = look(p);
        if (!techniques::keep_in_range(p, f)) f = look(p), techniques::keep_in_range(p, f);
        ask(game, p, f);
        return f;
    };
    const techniques::Facts f = read();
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
        techniques::Result r;
        if (in.area >= 0) r = techniques::click(p, f, in.area);
        if (in.area < 0 || (in.pressed && techniques::only_over(in.area))) r = techniques::press(p, f, in.pressed, in.repeated);
        if (r.leave != techniques::Leave::No && r.leave != techniques::Leave::Back && rd8(asked() + 0x69u)) r = {techniques::kSoundNo};
        act(game, p, f, r);
        if (r.leave != techniques::Leave::No) {
            p.leave = uint8_t(r.leave);
            p.leaving = kFadeFrames;
            fade_out(game);
        }
        read();
    }
    if (const uint32_t e = entry_of(p.uid)) ask_levels(game, e);
    store_kept(p);
}

void off(const Game& game) { game(code::kDropLearning, {tables()}); }  // the rest was done with the game's own library

}  // namespace

const Page native::kTechniquesPage = {kScene, wanted, frame, forget, off};

bool native_techniques_view(TechView& v) {
    if (!page_shown(kScene)) return false;
    v = {};
    v.dark = 1;
    v.theme = theme_on();
    techniques::Page p = load_kept<techniques::Page>();
    if (p.mark != kMark) return true;
    const techniques::Facts f = look(p);
    techniques::keep_in_range(p, f);
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.mode = TechMode(p.mode);
    v.count = f.count, v.player = techniques::player_line(p, f);
    v.bag_open = f.bag_open, v.alone = f.alone, v.other_form = f.other_form;
    v.slot = p.slot, v.lines = f.lines_count, v.scroll = p.scroll, v.line = p.line;
    v.option = p.option, v.place = p.place, v.mate = p.mate, v.yes = p.yes != 0;
    v.fresh = float(p.fresh) / techniques::kFreshFrames;
    const uint32_t e = entry_of(p.uid);
    if (const std::optional<game::Person> who = e ? state().person(e) : std::nullopt) v.tp = who->tp, v.tp_max = who->tp_max;
    for (int i = 0; i < kTechSlots; i++) {
        TechSlot& out = v.slots[i];
        out.known = read_technique(f.known[i].id, e, out.what);
        if (!out.known) continue;
        out.needs = std::min<int>(f.known[i].needs, kTechMates), out.can_set = f.known[i].can_set;
        for (int k = 0; k < out.needs; k++) {
            const int at = int(std::find(f.players, f.players + f.count, p.mates[i][k]) - f.players);
            out.mate[k] = p.mates[i][k] && at < f.count ? at : -1;
            out.fits[k] = p.fits[i][k] != 0;
        }
    }
    for (int i = 0; i < kTechLines && p.scroll + i < f.lines_count; i++) {
        const techniques::Manual& manual = f.lines[p.scroll + i];
        TechManual& out = v.shown[i];
        out.there = true;
        if (!read_technique(manual.id, 0, out.what)) out.what.name = item_name(manual.item);
        out.count = manual.count, out.needs = technique_partners(manual.id).count;
        out.can = TechCan(p.can[p.scroll + i]);
    }
    std::copy(std::begin(p.can_mate), std::end(p.can_mate), v.can_mate);
    const techniques::Manual* const manual = techniques::chosen(p, f);
    const bool learning = v.mode == TechMode::Manuals || v.mode == TechMode::Forget || v.mode == TechMode::Sure;
    v.about = technique_words(learning && manual && v.mode != TechMode::Forget ? manual->id : f.known[p.slot].id);
    if (learning && manual) {
        TeamTechnique t;
        if (read_technique(manual->id, 0, t)) v.learning = t.name;
        if (v.slots[p.slot].known) v.forgetting = v.slots[p.slot].what.name;
    }
    int unpacked = 0;
    for (int i = 0; i < f.count + int(f.alone); i++) {
        const std::optional<game::Person> who = state().person(entry_of(f.players[i]));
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

bool native_techniques_view(TechView&) { return false; }

#endif

}  // namespace ntr
