// The rules of the team's page (runtime/src/team_rules.h): places, swaps, the reserve sorted and filtered, buttons and
// mouse, on a made-up team.
#include <cstdio>
#include <cstring>
#include <string>

#include "team_rules.h"

using namespace ntr;
using namespace ntr::team;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

Info info(uint32_t uid) {  // 17 "Zoé", 18 "amy", 19 "Bob"...; the positions and the elements go round
    static const char* const kNames[] = {"Zo\xC3\xA9", "amy", "Bob", "J. Doe"};
    const std::string name = uid >= 17 && uid < 21 ? kNames[uid - 17] : "x" + std::to_string(uid);
    return {uint8_t(1 + uid % 4), uint8_t(1 + uid / 4 % 4), int(uid), int(200 - uid), plain(name), plain("Full " + name)};
}

Page team_of(int players, int reserve) {
    uint16_t uids[kPlaces] = {};
    for (int i = 0; i < players + reserve; i++) uids[i] = uint16_t(i + 1);
    const uint16_t walkers[4] = {1, 3, 0, 0};
    Page p;
    lay_out(p, uids, players, players + reserve, walkers, 2);
    for (int i = 0; i < kTeamSize; i++) p.at[i].spot = p.at[i].uid && i < 11 ? uint8_t(i + 1) : uint8_t(0);
    p.at[0].walking = p.at[1].walking = 1, p.at[0].walk = 1, p.at[1].walk = 2;
    for (Player& who : p.at) who.stats[0] = int16_t(who.uid % 3), who.stats[1] = int16_t(who.uid);
    arrange(p, info);
    return p;
}

int first(const Page& p, int i = 0) { return p.at[p.order[i]].uid; }

int main() {
    {  // the walkers first, the reserve after the 16 places
        const Page p = team_of(5, 3);
        CHECK(p.at[0].uid == 1 && p.at[1].uid == 3 && p.at[2].uid == 2 && p.at[4].uid == 5 && !p.at[5].uid);
        CHECK(p.at[16].uid == 6 && p.at[18].uid == 8 && !p.at[19].uid && p.gaps == 11 && p.count == 8 && p.shown == 3);
        const Page full = team_of(16, 4);
        CHECK(full.at[15].uid == 16 && full.at[16].uid == 17 && full.gaps == 0);
    }
    {  // the swap: what goes with the player, what stays with the place
        Page p = team_of(16, 4);
        swap(p.at[2], p.at[3]);  // two of the match's team
        CHECK(p.at[2].uid == 4 && p.at[2].spot == 4 && p.at[3].uid == 2 && p.at[3].spot == 3);
        swap(p.at[4], p.at[16]);  // one from the reserve takes the spot
        CHECK(p.at[4].uid == 17 && p.at[4].spot == 5 && p.at[16].uid == 5 && !p.at[16].spot);
        swap(p.at[0], p.at[5]);  // one who walks and one who does not
        CHECK(p.at[0].uid == 6 && p.at[0].walking && p.at[0].walk == 1 && p.at[0].spot == 6);
        CHECK(p.at[5].uid == 1 && !p.at[5].walking && !p.at[5].walk && p.at[5].spot == 1);
        swap(p.at[1], p.at[17]);
        CHECK(p.at[1].uid == 18 && p.at[1].walking && p.at[1].spot == 2 && !p.at[17].spot && !p.at[17].walking);
        swap(p.at[0], p.at[1]);  // two who walk
        CHECK(p.at[0].uid == 18 && p.at[0].walk == 2 && p.at[0].spot == 2);
    }
    {  // what is refused
        Page p = team_of(16, 4);
        p.at[2].flags = kNoMoveTeam, p.at[3].flags = kNoTeam, p.at[17].flags = kNoMoveReserve, p.at[4].flags = kStory;
        p.place = 2;
        CHECK(confirm(p, info).sound == Sound::No && mode_of(p) == TeamMode::CannotMove);
        CHECK(confirm(p, info).sound == Sound::Ok && mode_of(p) == TeamMode::List);
        CHECK(can_carry(p, 3) && !can_carry(p, 17) && !can_carry(p, 60));
        CHECK(!can_swap(p, 3, 3));    // their own place
        CHECK(!can_swap(p, 3, 16));   // cannot leave the team
        CHECK(!can_swap(p, 16, 3) && !can_swap(p, 16, 2) && !can_swap(p, 5, 17));
        CHECK(!can_swap(p, 5, 60));   // a free place of the reserve
        CHECK(can_swap(p, 5, 16) && can_swap(p, 16, 5) && can_swap(p, 16, 18));
        Page r = team_of(12, 3);
        CHECK(!can_swap(r, 2, 13) && can_swap(r, 17, 13));  // a free place of the team: only from the reserve
        r.place = 17;
        confirm(r, info);
        r.place = 13;
        CHECK(confirm(r, info).swapped && r.at[13].uid == 14 && !r.at[17].uid && r.shown == 2);
        p.place = 4;
        CHECK(!can_exclude(p));
        p.place = 5;
        CHECK(can_exclude(p));
        Page few = team_of(11, 0);
        few.mode = uint8_t(TeamMode::Options), few.option = 3;
        confirm(few, info);
        CHECK(mode_of(few) == TeamMode::TooFew && back(few).leave == Leave::No && mode_of(few) == TeamMode::Options);
    }
    {  // the reserve sorted, filtered and searched: the places do not change
        Page p = team_of(16, 20);
        const Page before = p;
        choose_arrange(p, kTeamByName, info);
        CHECK(first(p) == 18 && first(p, 1) == 19 && first(p, 2) == 20 && first(p, 19) == 17 && p.shown == 20);
        choose_arrange(p, kTeamByName, info);  // again: the other way
        CHECK(p.reversed && first(p) == 17);
        choose_arrange(p, kTeamByLevel, info);  // equal ones keep the usual order, both ways
        CHECK(!p.reversed && first(p) == 17 && first(p, 1) == 20 && first(p, 19) == 36);
        choose_arrange(p, kTeamByLevel, info);
        CHECK(first(p) == 18 && first(p, 1) == 21);
        choose_arrange(p, kTeamByStat, info);
        CHECK(first(p) == 36);
        choose_arrange(p, kTeamByTp, info);
        CHECK(first(p) == 17);
        choose_arrange(p, kTeamArrangePosition + 1, info);
        CHECK(p.position == 2 && p.shown == 5 && first(p) == 17);
        choose_arrange(p, kTeamArrangeElement, info);
        CHECK(p.element == 1 && p.shown == 2);
        choose_arrange(p, kTeamArrangeElement, info);  // the same filter again: off
        CHECK(!p.element && p.shown == 5);
        choose_arrange(p, kTeamArrangeAll, info);
        CHECK(std::memcmp(p.order, before.order, sizeof p.order) == 0 && std::memcmp(p.at, before.at, sizeof p.at) == 0);
        CHECK(plain("\xC3\x89l\xC3\xA9onore d'Arc") == "eleonoredarc" && plain("O'Neil-X") == "oneilx" && plain("C\xC5\x93ur") == "coeur" && plain("\xE3\x82\xA2") == "\xE3\x82\xA2");
    }
    {  // the search: letters only while it is open, and a player carried stays carried
        Page p = team_of(16, 20);
        click(p, kTeamType + 'z', info);
        CHECK(!p.search[0]);
        confirm(p, info);
        CHECK(mode_of(p) == TeamMode::Carry);
        click(p, kTeamSearch, info);
        click(p, kTeamType + 'Z', info), click(p, kTeamType + 'o', info), click(p, kTeamType + 0xE9, info);
        CHECK(p.shown == 1 && first(p) == 17 && search_text(p) == "Zo\xC3\xA9" && carrying(p));
        click(p, kTeamErase, info), click(p, kTeamErase, info), click(p, kTeamErase, info), click(p, kTeamErase, info);
        CHECK(p.shown == 20 && !p.search[0]);
        for (int i = 0; i < 40; i++) click(p, kTeamType + 'x', info);
        CHECK(p.search[kTeamSearchMost - 1] == 'x' && !p.shown);
        click(p, kTeamSearchClear, info);
        click(p, kTeamType + 'b', info);
        press(p, kB, 0, info);
        CHECK(mode_of(p) == TeamMode::Carry && p.carried == 0 && p.place == 0);
        click(p, kTeamSearch, info);
        click(p, kTeamSearchEnd, info);  // to the first one found
        CHECK(p.place == 18 && confirm(p, info).swapped && p.at[0].uid == 19 && p.at[18].uid == 1 && p.at[0].spot == 1);
        CHECK(!p.shown);  // the one who left is not called so
        click(p, kTeamSearch, info);
        CHECK(click(p, kTeamPick + 3, info).sound == Sound::Move && mode_of(p) == TeamMode::List && p.place == 3);  // the mouse elsewhere
    }
    {  // sorted, a swap: who comes takes their place in the sort
        Page p = team_of(16, 20);
        choose_arrange(p, kTeamByStat, info);
        p.place = 2, confirm(p, info), p.place = p.order[0];
        CHECK(confirm(p, info).swapped && p.at[2].uid == 36 && first(p) == 35 && first(p, 19) == 2);
        CHECK(p.place == 35 && p.scroll == 0);  // still the chosen one, on the last row shown
    }
    {  // the mouse: a click chooses, a drag moves
        Page p = team_of(16, 20);
        CHECK(click(p, kTeamPick + 20, info).sound == Sound::Move && p.place == 20 && mode_of(p) == TeamMode::List);
        CHECK(click(p, kTeamDrag + 20, info).sound == Sound::Ok && p.dragged && p.carried == 20);
        click(p, kTeamOver + 4, info);
        CHECK(p.place == 4 && !p.swapped[1]);
        CHECK(click(p, kTeamDrop + 5, info).swapped && p.at[5].uid == 21 && p.at[20].uid == 6 && p.place == 5);
        p.at[6].flags = kNoTeam;
        click(p, kTeamDrag + 21, info);
        CHECK(!click(p, kTeamDrop + 6, info).swapped && mode_of(p) == TeamMode::List && p.place == 21 && p.at[6].uid == 7);
        click(p, kTeamDrag + 21, info);
        CHECK(click(p, kTeamLetGo, info).sound == Sound::Back && p.place == 21);
        p.at[7].flags = kNoMoveTeam;
        click(p, kTeamDrag + 7, info);
        CHECK(mode_of(p) == TeamMode::CannotMove && !click(p, kTeamDrop + 8, info).swapped);
        click(p, kTeamOk, info);
        const Page same = p;
        for (const int area : {kTeamPick + 100, kTeamPick + 200, kTeamDrop + 3, kTeamOver + 3, int(kTeamYes), int(kTeamOption), int(kTeamLetGo), 0, 5})
            CHECK(click(p, area, info).leave == Leave::No && std::memcmp(&p, &same, sizeof p) == 0);
        click(p, kTeamMenu + 9, info);
        CHECK(mode_of(p) == TeamMode::Options && p.place == 9 && click(p, kTeamOption + 1, info).leave == Leave::Techniques);
        click(p, kTeamOption + 3, info);
        CHECK(mode_of(p) == TeamMode::Confirm && click(p, kTeamNo, info).sound == Sound::Back);
        click(p, kTeamMenu + 9, info), click(p, kTeamOption + 3, info);
        CHECK(click(p, kTeamYes, info).leave == Leave::Excluded);
    }
    {  // the buttons: a grid of eight, the team then the reserve, which scrolls
        Page p = team_of(16, 50);
        press(p, kRight, 0, info), press(p, kDown, 0, info), press(p, kDown, 0, info);
        CHECK(p.place == 17);
        press(p, 0, kDown, info), press(p, 0, kDown, info), press(p, 0, kDown, info);
        CHECK(p.place == 41 && p.scroll == 1);
        press(p, kUp, 0, info), press(p, kUp, 0, info);
        CHECK(p.place == 25 && p.scroll == 1);
        press(p, kUp, 0, info), press(p, kUp, 0, info);
        CHECK(p.place == 9 && p.scroll == 0);
        press(p, kUp, 0, info), press(p, kUp, 0, info);
        CHECK(p.place == 65 && p.scroll == 4);  // round to the last row
        press(p, kRight, 0, info);
        CHECK(p.place == 0);
        press(p, kLeft, 0, info);
        CHECK(p.place == 65);
        press(p, kL, 0, info);
        CHECK(p.place == 41 && p.scroll == 1);
        press(p, kL, 0, info);
        CHECK(p.place == 17 && p.scroll == 0);
        press(p, kL, 0, info);
        CHECK(p.place == 1);
        press(p, kR, 0, info), press(p, kR, 0, info), press(p, kR, 0, info), press(p, kR, 0, info);
        CHECK(p.place == 65);
        click(p, kTeamNext, info), click(p, kTeamPrevious, info), click(p, kTeamPrevious, info);
        CHECK(p.scroll == 2 && p.place == 65);  // the wheel leaves the chosen one alone
        click(p, kTeamScroll + 99, info);
        CHECK(p.scroll == 4);
        press(p, kX, 0, info);
        CHECK(mode_of(p) == TeamMode::Arrange && p.line == 0);
        for (int i = 0; i < 3; i++) press(p, kRight, 0, info);
        for (int i = 0; i < 3; i++) press(p, kDown, 0, info);
        CHECK(p.line == 13);  // the last line of the sorts is shorter
        press(p, kDown, 0, info);
        CHECK(p.line == kTeamArrangePosition + 1);
        press(p, kA, 0, info);
        CHECK(p.position == 2 && mode_of(p) == TeamMode::Arrange && p.scroll == 0);
        press(p, kUp | kB, 0, info);
        CHECK(mode_of(p) == TeamMode::List);
        CHECK(back(p).leave == Leave::Menu);
    }
    {  // a page out of a spoilt savestate
        Page p = team_of(16, 20);
        for (uint8_t* n = &p.mode; n != &p.unused; n++) *n = 0xFF;
        std::memset(p.order, 0xFF, sizeof p.order);
        keep_in_range(p);
        CHECK(p.place < kPlaces && p.carried < kPlaces && p.shown <= kReserve && p.line < kTeamArranges && p.order[0] < kPlaces);
        for (int i = 0; i < 200; i++) press(p, uint16_t(1 << i % 12), 0, info);
    }
    {  // nothing in the reserve, nothing found
        Page p = team_of(5, 0);
        for (const uint16_t key : {kDown, kDown, kUp, kLeft, kRight, kR, kL, kY, kB, kX, kDown, kA, kB}) press(p, uint16_t(key), 0, info);
        CHECK(p.place < kTeamSize);
        p.place = 9;
        CHECK(confirm(p, info).sound == Sound::No && options(p).sound == Sound::No && mode_of(p) == TeamMode::List);
        Page q = team_of(16, 3);
        q.place = 17;
        choose_arrange(q, kTeamArrangeElement, info), choose_arrange(q, kTeamArrangePosition, info);
        CHECK(!q.shown && position_of(q, 17) < 0);
        press(q, kDown, 0, info);
        CHECK(q.place == 15);
    }
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
