// The pages where the search for new players is set (native_search.h): the clubs and the teams the game lets one ask for,
// its search called with what was chosen, and what the pages show. Their rules are search_rules.h, what they share with
// the other pages native_game.h.
//
// What the screens do was read in overlays 36 and 20 of IE1, 41 and 20 of IE2, then checked on them.
// docs/features/NATIVE-SCREENS.md.
#include <ntr/native_search.h>

#include <algorithm>
#include <iterator>
#include <span>

#include "game_text.h"
#include "native_game.h"
#include "search_rules.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

namespace code {
using namespace native::code;
constexpr uint32_t kClubs = per_game(0x02117278u, 0x02118B48u);           // (tables): a bit for each club that has someone to find
constexpr uint32_t kRecruitsAsk = per_game(0x02116E1Cu, 0x021186E0u);     // (tables, name, position, club, quality, element, 1, 0)
constexpr uint32_t kRecruitsFind = per_game(0x02115314u, 0x02116C1Cu);    // (tables, list written, the most): how many
constexpr uint32_t kRecruitsKeep = per_game(0x021170E4u, 0x021189B4u);    // (tables, uids, how many)
constexpr uint32_t kRecruitsDrop = per_game(0x02117138u, 0x02118A08u);    // (tables)
constexpr uint32_t kTransfersAsk = per_game(0x02116E98u, 0x0211875Cu);    // (tables, team)
constexpr uint32_t kTransfersFind = moved(0x021183A0u);                   // IE2: (tables, list written, the most, team): how many
constexpr uint32_t kTransfersDrop = per_game(0x02117268u, 0x02118B38u);   // (tables)
constexpr uint32_t kSchoolMembers = moved(0x0207AAF4u);                   // IE1: (tables, side, team): how many of them are with us
constexpr uint32_t kTeamLevel = per_game(0x0206B4B8u, 0x0206C2A8u);       // (tables, side)
constexpr uint32_t kSearchDone = per_game(0x020526ECu, 0x020528B0u);      // (the field, which one, 1)
constexpr uint32_t kFadeIn = per_game(0x02132ADCu, 0x02133978u);          // (frames): the two screens, from black
constexpr uint32_t kSceneBefore = per_game(0x0203E1ECu, 0x0203E2F0u);     // (the scene manager)
}  // namespace code

constexpr uint32_t kRecruits = 0x85, kTransfers = 0x88;                   // the two scenes
constexpr uint32_t mark_of(uint32_t scene) { return kept_mark(scene, 1); }  // the version goes up when search::Page changes
constexpr uint32_t kRelationsScene = 0x87, kNameScene = 0x5F;
constexpr uint32_t kFlags = per_game(0x020D4280u, 0x020D3B60u), kSaid = kFlags + 0x5C20;
constexpr uint32_t kField = per_game(0x020D9ED8u, 0x020D97B8u);
constexpr uint32_t kComing = per_game(0x020C4BA2u, 0x020C4574u);          // who was recruited, for the story
constexpr uint32_t kRecruitsOpen = kIe1 ? 0x5E0 : 0x5E8;                  // from the save's data: those found were shown
constexpr uint32_t kTeamsMet = kIe1 ? 0x4E0 : 0x4E4, kChapter = 0x4F6;    // ... a bit for each team; the chapter

// How a name is asked for, from `asked()`: what for, its length, its letters, a second name (empty here: what is chosen
// besides the name waits behind it), then the name entry's own settings and which screen of the search it was asked from.
constexpr uint32_t kUse = 4, kLength = 8, kSize = 0x0C, kLetters = 0x14, kSecond = 0x2D, kWaiting = 0x30, kEntry = 0x5F, kFrom = 0x62;
constexpr uint32_t kNameSize = 0x19, kByName = 1, kWaits = 0x53;

// What is said to the story: the recruiting's numbers, then the transfers'.
enum Says : uint32_t {
    kSaysOpen = 0x32, kSaysLeave = 0x34, kSaysClosed = 0x35, kSaysConditions = 0x3C, kSaysOther = 0x3D,
    kSaysFound = 0x3A, kSaysNobody = 0x3E, kSaysNobody1 = 0x3F, kSaysNobody2 = 0x40,
    kSaysTeams = 0x96, kSaysList = 0x97, kSaysTeamsLeave = 0x98, kSaysTeamsClosed = 0x99, kSaysAsk = 0x9A, kSaysSearch = 0x9B, kSaysFull = 0x9C,
};

// The teams of the transfers in the DS screens' order: that of the story.
constexpr uint8_t kTeamsIe1[] = {3, 4, 5, 6, 2, 7, 8, 9, 11, 12, 13, 14, 10};
constexpr uint8_t kTeamsIe2[] = {36, 37, 38, 42, 39, 40, 35, 31, 32, 33, 3, 4, 5, 6, 2, 7, 8, 9, 10, 12, 11, 13};
static_assert(std::size(kTeamsIe1) <= search::kTeams && std::size(kTeamsIe2) <= search::kTeams);
constexpr int kLateTeams = 10, kLateChapter = 11;                         // IE1: the teams from 10 to 14 wait for the last chapters

bool wanted() { return true; }
void forget() {}

void tell(const Game& game, uint32_t what, uint32_t number = 0) { game(code::kTellStory, {kFlags, what, number}); }

std::optional<Line> club_line(int club) { return cartridge_line("/data_iz/logic/" NTR_LANGUAGE "/clubinfo.dat", 0x20, size_t(club)); }

void open_page(const Game& game, uint32_t scene, search::Page& p) {
    p = {};
    p.mark = mark_of(scene);
    p.transfer = scene == kTransfers;
    p.level = uint8_t(std::min<uint32_t>(game(code::kTeamLevel, {tables(), game(code::kSide, {})}), 99));
    if (p.transfer) {
        for (const int team : kIe1 ? std::span<const uint8_t>(kTeamsIe1) : std::span<const uint8_t>(kTeamsIe2)) {
            const bool early = kIe1 && team >= kLateTeams && rd8(save_data() + kChapter) < kLateChapter;
            p.open[p.count] = !early && rd8(save_data() + kTeamsMet + uint32_t(team) / 8) >> (team % 8) & 1;
            p.places[p.count++] = uint8_t(team);
        }
        while (p.cell < p.count - 1 && !p.open[p.cell]) p.cell++;
        if (!p.open[p.cell]) p.cell = 0;
    } else {
        p.relations = kIe1;
        p.cell = search::kKinds;
        const uint32_t clubs = game(code::kClubs, {tables()});
        for (int club = 0; club < kSearchPlaces; club++) {
            const std::optional<Line> line = clubs >> club & 1 ? club_line(club) : std::nullopt;
            if (line && line->u8(0x1F)) p.places[p.count++] = uint8_t(club);
        }
        const uint32_t a = asked();
        if (rd8(a + kFrom) == kByName && game(code::kSceneBefore, {state().scenes()}) == kNameScene) {  // the name was typed
            for (uint32_t i = 0; i + 1 < kNameSize; i++) p.name[i] = rd8(a + kLetters + i);
            if (rd8(a + kWaiting) == kWaits) {
                for (int k = 0; k < kSearchKinds; k++) p.chosen[k] = rd8(a + kWaiting + 1 + uint32_t(k));
                const uint8_t club = rd8(a + kWaiting + 1 + kSearchKinds);
                if (std::find(p.places, p.places + p.count, club) != p.places + p.count) p.place = club;
            }
            p.cell = search::kName;
        }
        wr8(a + kWaiting, 0);
        wr8(a + kFrom, 0);
    }
    game(code::kFadeIn, {kFadeFrames});  // under the page: what is said over it is of the game's screen, and so as dark
    tell(game, p.transfer ? kSaysTeams : kSaysOpen);
}

// 0: this team can be chosen (SearchView::refused).
int refused(const Game& game, int team) {
    if (kIe1) {
        const int ours = int(game(code::kSchoolMembers, {tables(), 0, uint32_t(team)}));
        return ours >= 5 || (team == 2 && ours >= 4);
    }
    return game(code::kTransfersFind, {tables(), kScratch, 10, uint32_t(team)}) & 0xFF ? 0 : 2;
}

// The game looks for them now, and keeps who it found for the page that shows them.
void recruits(const Game& game, const search::Page& p) {
    constexpr uint32_t kList = kScratch, kUids = kScratch + 0x40, kMost = 5;
    for (uint32_t i = 0; i < kNameSize; i++) wr8(kScratch + i, p.name[i]);
    const auto of = [&](SearchKind kind) { return uint32_t(p.chosen[int(kind)]); };
    const uint32_t position = of(SearchKind::Position), element = of(SearchKind::Element), quality = of(SearchKind::Quality);
    game(code::kRecruitsAsk, {tables(), kScratch, position ? kSearchChoices + 1 - position : 0, p.place, quality, element, 1, 0});
    if (kIe1) game(code::kSearchDone, {kField, 10, 1});
    game(code::kRecruitsDrop, {tables()});
    wr16(kComing, 0);
    const int found = int(game(code::kRecruitsFind, {tables(), kList, kMost}));
    if (found > 0) {
        for (uint32_t i = 0; i < std::min(uint32_t(found), kMost); i++) wr16(kUids + 2 * i, rd16(kList + 12 * i + 4));
        game(code::kRecruitsKeep, {tables(), kUids, uint32_t(found) & 0xFF});
    }
    tell(game, found > 0 ? kSaysFound : found == -1 ? kSaysNobody1 : found == -2 ? kSaysNobody2 : kSaysNobody);
    wr8(save_data() + kRecruitsOpen, 0);
}
void transfers(const Game& game, const search::Page& p) {
    tell(game, kSaysSearch);
    game(code::kTransfersAsk, {tables(), p.places[p.cell]});
    game(code::kSearchDone, {kField, 9, 1});
    game(code::kTransfersDrop, {tables()});
}

// The game's name entry, given what the DS screen gives it.
void to_name(const Game& game, const search::Page& p) {
    const uint32_t a = asked();
    for (uint32_t i = 0; i < 2; i++) {
        wr32(a + kSize + 4 * i, 0);
        wr8(a + kSecond + kNameSize * i, 0);
    }
    uint32_t length = 0;
    while (length + 1 < kNameSize && p.name[length]) length++;
    for (uint32_t i = 0; i < kNameSize; i++) wr8(a + kLetters + i, i < length ? p.name[i] : uint8_t(0));
    wr32(a + kUse, 1), wr32(a + kLength, length);
    wr8(a + kEntry, 0), wr8(a + kEntry + 1, 1), wr8(a + kEntry + 2, 0), wr8(a + kFrom, kByName), wr8(a + kFrom + 1, 0);
    wr8(a + kWaiting, kWaits);
    for (int k = 0; k < kSearchKinds; k++) wr8(a + kWaiting + 1 + uint32_t(k), p.chosen[k]);
    wr8(a + kWaiting + 1 + kSearchKinds, p.place);
    push_page(game, 0, kNameScene);
}

void finish(const Game& game, uint32_t scene, search::Page& p) {
    const search::End end = search::End(p.end);
    tell(game, p.transfer ? kSaysTeamsClosed : kSaysClosed);
    p.mark = 0;
    store_kept(p);
    if (end == search::End::Name) {
        to_name(game, p);
    } else if (end == search::End::Relations) {  // on the two screens
        leave_page(game, scene, kRelationsScene);
        push_page(game, 1, kRelationsScene);
    } else {
        leave_page(game, scene, 0);
    }
}

void act(const Game& game, search::Page& p, search::Result r) {
    if (r.check) {
        r = search::checked(p, refused(game, p.places[p.cell]));
        tell(game, p.asking ? kSaysAsk : kSaysFull, p.places[p.cell]);
    }
    sound(game, uint32_t(r.sound));
    if (r.end == search::End::No) return;
    p.end = uint8_t(r.end);
    p.asking = 0;
    p.frames = kFadeFrames;  // counted again from here, for story_over
    if (r.end == search::End::Leave) tell(game, p.transfer ? kSaysTeamsLeave : kSaysLeave);
    if (r.end == search::End::Search) p.transfer ? transfers(game, p) : recruits(game, p);
    if (r.end == search::End::Name || r.end == search::End::Relations) {
        tell(game, kSaysOther);
        fade_out(game);
        p.leaving = kFadeFrames;
    }
}

void frame_of(uint32_t scene, const Game& game, const PageInput& in) {
    search::Page p = load_kept<search::Page>();
    if (p.mark != mark_of(scene)) open_page(game, scene, p);
    search::keep_in_range(p);
    p.frames = int16_t(std::clamp(p.frames + 1, 0, 100));
    if (p.quiet) --p.quiet;
    if (p.leaving) {
        p.leaving = int16_t(std::clamp<int>(p.leaving, 1, kFadeFrames) - 1);
        if (!p.leaving) {
            finish(game, scene, p);
            return;
        }
    } else if (p.end) {
        if (story_over(game, p.frames)) p.leaving = kFadeFrames;
    } else if (p.frames == kFadeFrames) {
        tell(game, p.transfer ? kSaysList : kSaysConditions);
    } else if (p.frames > kFadeFrames) {
        const bool asking = p.asking;
        act(game, p, in.area >= 0 ? search::click(p, in.area) : search::press(p, in.pressed, in.repeated));
        if (asking && !p.asking && !p.end) tell(game, kSaysList);
    }
    store_kept(p);
}
void frame_recruits(const Game& game, const PageInput& in) { frame_of(kRecruits, game, in); }
void frame_transfers(const Game& game, const PageInput& in) { frame_of(kTransfers, game, in); }

// The DS screens start over. A search already made is made again there.
void off(const Game&) {
    if (load_kept<search::Page>().end) wr32(kSaid, 0);
}

}  // namespace

const Page native::kSearchPage = {kRecruits, wanted, frame_recruits, forget, off, true};
const Page native::kTeamsPage = {kTransfers, wanted, frame_transfers, forget, off, true};

bool native_search_view(SearchView& v) {
    const bool transfer = page_shown(kTransfers);
    if (!transfer && !page_shown(kRecruits)) return false;
    v = {};
    v.theme = theme_on();
    v.dark = 1;
    v.transfer = transfer;
    search::Page p = load_kept<search::Page>();
    if (p.mark != mark_of(transfer ? kTransfers : kRecruits)) return true;
    search::keep_in_range(p);
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.ending = p.end != 0;
    v.cell = p.cell, v.level = p.level;
    v.asking = p.asking != 0, v.yes = p.yes != 0;
    v.refused = p.refused;
    if (transfer) {
        v.across = search::teams_across(p.count);
        for (int i = 0; i < p.count; i++) {
            SearchTeam& team = v.teams.emplace_back();
            team.open = p.open[i] != 0;
            if (!team.open) continue;
            if (const std::optional<Line> line = cartridge_line("/data_iz/logic/" NTR_LANGUAGE "/schinfo.dat", 0x30, p.places[i])) team.name = line->text(0, 32);
            if (i <= p.frames * 3) crest(p.places[i], team.crest);  // a few in each picture
        }
        return true;
    }
    v.name = game_text(p.name, sizeof p.name);
    v.relations = p.relations != 0;
    std::copy(std::begin(p.chosen), std::end(p.chosen), v.chosen);
    v.by_club = kIe1;
    v.any = search::any(p);
    for (int i = 0; i < p.count; i++) {
        const std::optional<Line> line = club_line(p.places[i]);
        v.places.push_back(line ? line->text(0, 0x1F) : std::string());
        if (p.place == p.places[i]) v.place = i;
    }
    return true;
}

#else

bool native_search_view(SearchView&) { return false; }

#endif

}  // namespace ntr
