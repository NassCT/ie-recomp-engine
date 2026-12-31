// The "Index" page: the players of the cartridge's index and what the game knows of them, the "new" marks it takes
// away, and what the page shows (native_index.h). Its rules are index_rules.h, what it shares with the other pages
// native_game.h.
//
// What the screen does was read in its overlays, 37 (the lists) and 78 (the sheet) of IE1, 42 and 85 of IE2, and in the
// field's routines that fill them, then checked on the DS screens. docs/features/NATIVE-SCREENS.md.
#include <ntr/native_index.h>

#include <algorithm>
#include <iterator>
#include <optional>

#include "game_text.h"
#include "index_rules.h"
#include "native_game.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kScene = 0x67;
constexpr uint32_t kMark = kept_mark(kScene, 1);  // the version goes up when index::Page changes

// From save_data: one bit a line of unitbase.dat for who was met, who joined and who is new; one a team for those met
// and those the index shows.
constexpr uint32_t kMet = per_game(0x5E8, 0x5F0), kJoined = kMet + 0x12C, kNew = kJoined + 0x12C;
constexpr uint32_t kTeamsShown = per_game(0x4E8, 0x4EC), kFullSaid = per_game(0x530, 0x534), kFullNow = per_game(0x94, 0x98);
constexpr uint32_t kTeamsMet = 0x4E0, kChapter = 0x4F6;  // IE1's screen alone looks at them

namespace code {
using namespace native::code;
constexpr uint32_t kOpenPlayers = per_game(0x0207EFD8u, 0x02080894u);   // (tables): usearch.dat in memory, 0: it was not possible
constexpr uint32_t kClosePlayers = per_game(0x0207F07Cu, 0x0208093Cu);  // (tables)
constexpr uint32_t kIsListed = per_game(0x0206E1FCu, 0x0206F1ECu);      // (tables, uid): one of those listed only once met or won
constexpr uint32_t kNotNew = per_game(0x020819ACu, 0x020835C8u);        // (the bits, uid)
}  // namespace code

bool wanted() { return true; }

// The lines of the cartridge's files.
constexpr size_t kPlayerLine = 0x38, kSchoolLine = 0x30;

struct Team {
    std::string name;
    int id = 0, shirt = 0;
};
constexpr const char* kLetters[] = {"A", "D", "G", "J", "M", "P", "T", "W"};  // where the cartridge's tabs start

struct Cartridge {
    index::Book book;
    std::vector<Team> teams;
    std::vector<std::string> places;
};

int letter_of(const std::string& name) {  // as the cartridge does: one letter alone, or another sign, is listed nowhere
    const char c = name.size() < 2 ? 0 : char(name[0] | 0x20);
    if (c < 'a' || c > 'z') return -1;
    static constexpr char kLast[] = {'c', 'f', 'i', 'l', 'o', 's', 'v', 'z'};
    return int(std::lower_bound(std::begin(kLast), std::end(kLast), c) - std::begin(kLast));
}

const Cartridge& cartridge() {
    static const Cartridge made = [] {
        Cartridge c;
        // The tabs of the cartridge's screen: 1 the letters, then the teams, in the three adventures on IE2.
        const char* const binder = kIe1 ? "/data_iz/logic/BinderData.dat" : "/data_iz/logic/" NTR_LANGUAGE "/BinderData_F.dat";
        const char* const other = kIe1 ? nullptr : "/data_iz/logic/" NTR_LANGUAGE "/BinderData_B.dat";  // the teams of the other version
        for (const char* const path : {binder, other}) {
            for (size_t i = 0; path; i++) {
                const std::optional<Line> l = cartridge_line(path, kIe1 ? 28 : 48, i);
                if (!l) break;
                const int id = l->u16(2);
                if (l->u16(0) < 2 || !id || std::any_of(c.teams.begin(), c.teams.end(), [&](const Team& t) { return t.id == id; })) continue;
                const std::vector<uint8_t> team = native_packed("/data_iz/logic/" NTR_LANGUAGE "/team", uint32_t(id));
                if (team.size() < 0x28) continue;
                const Line of{team.data()};
                c.teams.push_back({of.text(0, 32), id, of.u16(0x26)});
            }
        }
        for (size_t i = 0; !kIe1; i += 2) {
            const std::optional<Line> l = cartridge_line("/data_iz/logic/" NTR_LANGUAGE "/BinderData_AREA.dat", 24, i);
            if (!l || l->u16(2) != int(c.places.size()) + 1) break;
            c.places.push_back(l->text(4, 20));
        }
        const std::vector<uint8_t>& units = native_file("/data_iz/logic/" NTR_LANGUAGE "/unitbase.dat");
        std::vector<uint16_t> number(0x10000);
        for (size_t i = units.size() / kUnitLine; i-- > 0;) number[size_t(cartridge_unit(int(i))->u16(0x42))] = uint16_t(i);
        for (size_t i = 0; const std::optional<Line> l = cartridge_line("/data_iz/logic/" NTR_LANGUAGE "/usearch.dat", kPlayerLine, i); i++) {
            const int uid = l->u16(0x2A), team = l->u8(0x30), flags = l->u8(0x31);
            index::Entry who;
            who.uid = uint16_t(uid), who.unit = number[size_t(uid)];
            const std::optional<Line> of = cartridge_unit(who.unit);
            if (!uid || !who.unit || !of) continue;
            if (!(flags & 2)) continue;  // in no list
            if (team == 1) {
                who.group[kIndexClub] = int16_t(letter_of(l->text(0, 32)));
                if (const int place = l->u8(0x2E); place >= 1 && place <= int(c.places.size())) who.group[kIndexPlaces] = int16_t(place - 1);
                if (flags & (kIe1 ? 0xC : 8)) who.hidden = int16_t(c.book.hidden);
            } else if (uid != 0x449) {
                const auto at = std::find_if(c.teams.begin(), c.teams.end(), [&](const Team& t) { return t.id == team; });
                if (at != c.teams.end()) who.group[kIndexRivals] = int16_t(at - c.teams.begin());
            }
            if (*std::max_element(std::begin(who.group), std::end(who.group)) < 0) continue;
            if (who.hidden >= 0) c.book.hidden++;
            who.name = team::plain(of->text(0x20, 16)), who.whole = team::plain(of->text(0, 32));
            c.book.players.push_back(std::move(who));
        }
        if (c.book.players.size() > size_t(index::kMostPlayers) || c.book.hidden > index::kMostHidden) c.book = {};
        c.book.groups[kIndexClub] = int(std::size(kLetters));
        c.book.groups[kIndexRivals] = int(c.teams.size());
        c.book.groups[kIndexPlaces] = int(c.places.size());
        return c;
    }();
    return made;
}

bool marked(uint32_t bits, int number) { return rd8(save_data() + bits + uint32_t(number) / 8) >> (number % 8) & 1; }

index::Facts look() {
    const Cartridge& c = cartridge();
    index::Facts f;
    f.known.reserve(c.book.players.size()), f.fresh.reserve(c.book.players.size());
    for (const index::Entry& who : c.book.players) {
        const bool joined = marked(kJoined, who.unit), met = joined || marked(kMet, who.unit);
        f.known.push_back(uint8_t(joined || (met && who.group[kIndexRivals] >= 0) ? 2 : met));
        f.fresh.push_back(met && marked(kNew, who.unit));
    }
    f.open[kIndexClub].assign(std::size(kLetters), 1);
    for (const Team& team : c.teams) f.open[kIndexRivals].push_back(uint8_t(team.id < 64 && marked(kTeamsShown, team.id)));
    f.open[kIndexPlaces].assign(c.places.size(), 0);  // where someone is known
    for (size_t i = 0; i < f.known.size(); i++)
        if (const int place = c.book.players[i].group[kIndexPlaces]; place >= 0 && f.known[i]) f.open[kIndexPlaces][size_t(place)] = 1;
    return f;
}

void forget() {}

// What IE1's screen does as it opens: the teams met are shown from now on, and the Royal Academy from chapter 7.
void open_page(const Game& game, index::Page& p) {
    p = {};
    p.mark = kMark;
    for (uint32_t i = 0; kIe1 && i < 8; i++) wr8(save_data() + kTeamsShown + i, uint8_t(rd8(save_data() + kTeamsShown + i) | rd8(save_data() + kTeamsMet + i)));
    if (kIe1 && rd8(save_data() + kChapter) >= 7) wr8(save_data() + kTeamsShown, uint8_t(rd8(save_data() + kTeamsShown) | 4));
    if (!game(code::kOpenPlayers, {tables()})) return;  // once for all of them: each question would read the file again
    for (const index::Entry& who : cartridge().book.players)
        if (who.hidden >= 0 && game(code::kIsListed, {tables(), who.uid})) p.hidden[who.hidden / 32] |= 1u << (who.hidden % 32);
    game(code::kClosePlayers, {tables()});
}

void close_page(const Game& game, index::Page& p, const index::Facts& f) {
    index::Page club = p;
    club.tab = kIndexClub;
    int seen = 0, all = 0;
    index::count(club, cartridge().book, f, seen, all);
    if (all && seen == all && !rd8(save_data() + kFullSaid)) {  // everyone: the story has something to say, once
        wr8(save_data() + kFullSaid, 1);
        wr32(save_data() + kFullNow, 1);
        game(code::kLeftField, {});
        wr32(asked() + 0xC4u, 0x83u);
    }
    p.mark = 0;
    store_kept(p);
    leave_page(game, kScene, 0);
}

void frame(const Game& game, const PageInput& in) {
    index::Page p = load_kept<index::Page>();
    const bool opening = p.mark != kMark;
    if (opening) open_page(game, p);
    const index::Book& book = cartridge().book;
    const index::Facts f = look();
    if (opening) index::to_first_known(p, book, f);
    index::keep_in_range(p, book, f);
    p.frames = int16_t(std::clamp(p.frames + 1, 0, 100));
    if (p.leaving) {
        if (p.leaving < 0 || p.leaving > kFadeFrames) p.leaving = kFadeFrames;
        if (--p.leaving == 0) {
            close_page(game, p, f);
            return;
        }
    } else if (p.frames >= kFadeFrames) {
        const index::Result r = in.area >= 0 ? index::click(p, book, f, in.area) : index::press(p, book, f, in.pressed, in.repeated);
        sound(game, uint32_t(r.sound));
        if (r.leave != index::Leave::No) {
            p.leave = uint8_t(r.leave);
            p.leaving = kFadeFrames;
            fade_out(game);
        }
        index::keep_in_range(p, book, f);
        // Not while a name is typed: whoever comes first for one letter was not looked at.
        if (const int who = index::chosen(p, index::list(p, book, f)); who >= 0 && f.fresh[size_t(who)] && index::mode_of(p) != IndexMode::Typing)
            game(code::kNotNew, {save_data() + kNew, book.players[size_t(who)].uid});
    }
    store_kept(p);
}

void off(const Game&) {}  // nothing waits

}  // namespace

const Page native::kIndexPage = {kScene, wanted, frame, forget, off};

bool native_index_view(IndexView& v) {
    if (!page_shown(kScene)) return false;
    v = {};
    v.dark = 1;
    v.theme = theme_on();
    index::Page p = load_kept<index::Page>();
    if (p.mark != kMark) return true;
    const Cartridge& c = cartridge();
    const index::Facts f = look();
    index::keep_in_range(p, c.book, f);
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.mode = index::mode_of(p);
    v.tab = p.tab;
    for (int i = 0; i < kIndexTabs; i++) v.tabs[i] = i == kIndexClub || index::tab_open(f, i);
    v.only_new = p.only_new != 0;
    v.search = index::search_text(p);
    index::count(p, c.book, f, v.seen, v.all);
    v.group = p.group, v.group_scroll = p.group_scroll;
    for (int i = 0; i < c.book.groups[p.tab]; i++) v.groups.push_back({p.tab == kIndexClub ? kLetters[i] : p.tab == kIndexPlaces ? c.places[size_t(i)] : c.teams[size_t(i)].name, f.open[p.tab][size_t(i)] != 0, false});
    for (size_t i = 0; i < c.book.players.size(); i++)
        if (f.fresh[i] && index::listed(p, f, c.book.players[i], p.tab)) v.groups[size_t(c.book.players[i].group[p.tab])].fresh = true;
    const std::vector<int16_t> list = index::list(p, c.book, f);
    v.count = int(list.size()), v.line = p.line, v.scroll = p.scroll;

    int unpacked = 0;  // faces drawn for the first time: a few in each picture, so that scrolling never waits
    const int ours = int(state().shirt(0).line);
    auto show = [&](int number, IndexCell& out) {
        const index::Entry& who = c.book.players[size_t(number)];
        const std::optional<Line> of = cartridge_unit(who.unit);
        out.known = IndexCell::Known(f.known[size_t(number)]);
        if (!f.known[size_t(number)] || !of) return;
        out.fresh = f.fresh[size_t(number)] || (p.only_new && index::bit(p.was_new, number));
        const int team = who.group[kIndexRivals];
        unpacked += unit_player(*of, uint32_t(team >= 0 ? c.teams[size_t(team)].shirt : ours), out.who, unpacked < 3);
    };
    const int columns = index_columns(p.tab);
    if (const int who = index::chosen(p, list); who >= 0) {
        show(who, v.chosen);
        const std::optional<Line> of = cartridge_unit(c.book.players[size_t(who)].unit);
        if (v.chosen.known >= (kIe1 ? IndexCell::Known::Whole : IndexCell::Known::Met) && of) {
            v.full_name = of->text(0, 32);
            if (const std::optional<Line> school = cartridge_line("/data_iz/logic/" NTR_LANGUAGE "/schinfo.dat", kSchoolLine, size_t(of->u8(0x41)))) v.school = school->text(0, 32);
            if (const int age = of->u8(0x53); age >= 13 && age <= 15) v.year = age - 12;
            if (v.chosen.known == IndexCell::Known::Whole) v.about = native_text("/data_iz/logic/" NTR_LANGUAGE "/unitbase.STR", size_t(of->u16(0x5E)) * 128, 160);
        }
    }
    for (int i = 0; i < columns * kIndexRows; i++)
        if (const size_t at = size_t(p.scroll * columns + i); at < list.size()) show(list[at], v.shown[i]);
    return true;
}

#else

bool native_index_view(IndexView&) { return false; }

#endif

}  // namespace ntr
