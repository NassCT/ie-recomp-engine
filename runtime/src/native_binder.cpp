// The "Index Tech." page of IE2: the cartridge's index of techniques, who knows each one and the manuals in the bag
// (native_binder.h). Its rules are binder_rules.h, what it shares with the other pages native_game.h.
//
// What the screen does was read in its overlays, 23 and 79: as it opens, the techniques of the club's players, in their
// two forms, and those of the manuals in the bag become known. docs/features/NATIVE-SCREENS.md.
#include <ntr/native_binder.h>

#include <algorithm>
#include <iterator>
#include <optional>

#include "binder_rules.h"
#include "game_text.h"
#include "native_game.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kScene = 0x79;
constexpr uint32_t kMark = kept_mark(kScene, 1);  // the version goes up when binder::Page changes
constexpr uint32_t kKnown = 0x1240;               // from save_data: one bit a technique
constexpr int kMostKnown = 0x1E0;
constexpr uint32_t kEntryTechniques = 0x98, kEntryLevel = 0xAA;

constexpr const char* kIndexFile = "/data_iz/logic/" NTR_LANGUAGE "/sp_binder.dat";
constexpr const char* kIndexWords = "/data_iz/logic/" NTR_LANGUAGE "/sp_binder.STR";
constexpr const char* kNames = "/data_iz/logic/" NTR_LANGUAGE "/command.STR";
constexpr int kKinds[kBinderTabs] = {3, 1, 2, 4, 5};  // of game::Technique, in the cartridge's order

const binder::Book& book() {  // a count, then twelve bytes a technique
    static const binder::Book made = [] {
        binder::Book out;
        const std::vector<uint8_t>& f = native_file(kIndexFile);
        for (size_t at = 2; at + 12 <= f.size(); at += 12) {
            const Line l{f.data() + at};
            const std::optional<game::Technique> of = state().technique(uint32_t(l.u16(0)));
            const auto* const tab = of ? std::find(std::begin(kKinds), std::end(kKinds), of->kind) : std::end(kKinds);
            if (tab == std::end(kKinds)) continue;
            binder::Entry e;
            e.technique = uint16_t(l.u16(0)), e.manual = uint16_t(l.u16(2)), e.about = uint16_t(l.u16(10));
            for (int i = 0; i < kBinderSorts; i++) e.order[i] = int16_t(l.u16(size_t(4 + 2 * i)));
            e.tab = uint8_t(tab - std::begin(kKinds));
            out.push_back(e);
        }
        return out;
    }();
    return made;
}

bool known(int technique) { return technique > 0 && technique < kMostKnown && rd8(save_data() + kKnown + uint32_t(technique) / 8) >> (technique % 8) & 1; }

binder::Form read_form(uint32_t entry) {
    binder::Form out;
    out.uid = rd16(entry + 0x42u);
    out.level = rd8(entry + kEntryLevel);
    for (uint32_t i = 0; i < binder::kTechniques; i++) out.techniques[i] = rd16(entry + kEntryTechniques + 2 * i);
    return out;
}

// Everyone in the club, the team first, each with their other form after them.
std::vector<binder::Form> everyone(const binder::Page& p) {
    std::vector<binder::Form> out;
    for (uint32_t place = 0; place < game::State::kRosterEntries; place++) {
        const uint32_t entry = state().roster_place(place);
        if (!entry) continue;
        out.push_back(read_form(entry));
        std::copy_if(p.form, p.form + std::min<int>(p.forms, binder::kMostForms), std::back_inserter(out), [uid = out.back().uid](const binder::Form& f) { return f.of == uid; });
    }
    return out;
}

bool knows(const binder::Form& who, int technique) { return std::find(std::begin(who.techniques), std::end(who.techniques), technique) != std::end(who.techniques); }

std::vector<binder::Form> who_knows(const std::vector<binder::Form>& all, int technique) {
    std::vector<binder::Form> out;
    std::copy_if(all.begin(), all.end(), std::back_inserter(out), [&](const binder::Form& who) { return knows(who, technique); });
    return out;
}

// The technique under the cursor, none when nothing is known of it.
const binder::Entry* chosen(const binder::Page& p) {
    const std::vector<int> list = binder::list_of(book(), p.tab, p.sort);
    if (size_t(p.at.line) >= list.size()) return nullptr;
    const binder::Entry& e = book()[size_t(list[size_t(p.at.line)])];
    return known(e.technique) ? &e : nullptr;
}

int first_known(const binder::Page& p) {  // where a list opens
    const std::vector<int> list = binder::list_of(book(), p.tab, p.sort);
    const auto at = std::find_if(list.begin(), list.end(), [](int i) { return known(book()[size_t(i)].technique); });
    return at == list.end() ? 0 : int(at - list.begin());
}

int pages_of(const binder::Page& p) {
    const binder::Entry* const e = chosen(p);
    return e ? (int(who_knows(everyone(p), e->technique).size()) + kBinderPeople - 1) / kBinderPeople : 0;
}

bool wanted() { return !kIe1 && !rd8(save_data() + 0x1Au); }
void forget() {}

void open_page(const Game& game, binder::Page& p) {
    p = {};
    p.mark = kMark;
    for (uint32_t place = 0; place < game::State::kRosterEntries && p.forms < binder::kMostForms; place++) {
        const uint32_t entry = state().roster_place(place), uid = entry ? rd16(entry + 0x42u) : 0;
        if (!uid) continue;
        const uint32_t usual = game(code::kUsualForm, {tables(), uid}), other = usual ? usual : game(code::kOtherForm, {tables(), uid});
        if (!other || other == uid) continue;
        game(code::kChangeForm, {tables(), uid, 0});  // read, then as it was
        if (const uint32_t now = entry_by_uid(game, other)) {
            p.form[p.forms] = read_form(now);
            p.form[p.forms++].of = uint16_t(uid);
            game(code::kChangeForm, {tables(), other, 0});
        }
    }
    for (const binder::Form& who : everyone(p))
        for (const uint16_t technique : who.techniques) game(code::kKnownTechnique, {tables(), technique});
    for (const binder::Entry& e : book())
        if (state().item_count(e.manual)) game(code::kKnownTechnique, {tables(), e.technique});
    p.at.line = int16_t(first_known(p));
}

void frame(const Game& game, const PageInput& in) {
    binder::Page p = load_kept<binder::Page>();
    if (p.mark != kMark) open_page(game, p);
    binder::keep_in_range(p, book(), 0xFF);
    p.frames = int16_t(std::clamp(p.frames + 1, 0, 100));
    if (p.leaving) {
        if (p.leaving < 0 || p.leaving > kFadeFrames) p.leaving = kFadeFrames;
        if (--p.leaving == 0) {
            p.mark = 0;
            store_kept(p);
            leave_page(game, kScene, 0);
            return;
        }
    } else if (p.frames >= kFadeFrames && (in.area >= 0 || in.pressed || in.repeated)) {
        const int pages = pages_of(p), tab = p.tab;
        const list::Result r = in.area >= 0 ? binder::click(p, book(), pages, in.area) : binder::press(p, book(), pages, in.pressed, in.repeated);
        sound(game, uint32_t(r.sound));
        if (p.tab != tab) p.at.line = int16_t(first_known(p));
        if (r.leave) {
            p.leaving = kFadeFrames;
            fade_out(game);
        }
        binder::keep_in_range(p, book(), pages_of(p));
    }
    store_kept(p);
}

void off(const Game&) {}  // nothing waits

}  // namespace

const Page native::kBinderPage = {kScene, wanted, frame, forget, off};

bool native_binder_view(BinderView& v) {
    if (kIe1 || !page_shown(kScene)) return false;
    v = {};
    v.dark = 1;
    v.theme = theme_on();
    binder::Page p = load_kept<binder::Page>();
    if (p.mark != kMark) return true;
    v.pages = pages_of(p);
    binder::keep_in_range(p, book(), v.pages);
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.tab = p.tab, v.sort = p.sort, v.line = p.at.line, v.scroll = p.at.scroll, v.page = p.people;
    const std::vector<int> list = binder::list_of(book(), p.tab, p.sort);
    const std::vector<binder::Form> all = everyone(p);
    v.count = int(list.size());
    v.known = int(std::count_if(list.begin(), list.end(), [](int i) { return known(book()[size_t(i)].technique); }));

    auto show = [&](const binder::Entry& e, BinderLine& out) {
        const std::optional<game::Technique> of = state().technique(e.technique);
        if (!of || !known(e.technique)) return;
        out.known = true;
        out.name = native_text(kNames, size_t(of->line) * 32, 32);
        out.element = of->element, out.cost = of->kind == 5 ? 0 : of->cost, out.sign = of->sign;
        out.players = int(who_knows(all, e.technique).size());
        out.manuals = state().item_count(e.manual);
    };
    for (int i = 0; i < kBinderLines && v.scroll + i < v.count; i++) show(book()[size_t(list[size_t(v.scroll + i)])], v.shown[i]);
    const binder::Entry* const e = chosen(p);
    if (!e) return true;
    show(*e, v.chosen);
    v.about = native_text(kIndexWords, e->about, 160);
    std::replace(v.about.begin(), v.about.end(), '\n', ' ');
    const std::vector<binder::Form> people = who_knows(all, e->technique);
    int unpacked = 0;  // faces drawn for the first time: a few in each picture
    const uint32_t shirt = state().shirt(0).line;
    for (size_t i = size_t(p.people * kBinderPeople); i < people.size() && v.people.size() < size_t(kBinderPeople); i++) {
        TeamPlayer& who = v.people.emplace_back();
        const std::optional<Line> unit = cartridge_unit(unit_of(people[i].uid));
        if (unit) unpacked += unit_player(*unit, shirt, who, unpacked < 3);
        who.level = people[i].level;
    }
    return true;
}

#else

bool native_binder_view(BinderView&) { return false; }

#endif

}  // namespace ntr
