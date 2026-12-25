// The rules of the team's page (runtime/src/team_rules.h): places, swaps, the reserve sorted and filtered, buttons and
// mouse, on a made-up team.
#include <cstdio>
#include <cstring>
#include <string>

#include "formations.h"
#include "team_rules.h"

#include <vector>

using namespace ntr;
using namespace ntr::team;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

Info info(uint32_t uid) {  // 17 "Zoé", 18 "amy", 19 "Bob"...; the positions and the elements go round
    static const char* const kNames[] = {"Zo\xC3\xA9", "amy", "Bob", "J. Doe"};
    const std::string name = uid >= 17 && uid < 21 ? kNames[uid - 17] : "x" + std::to_string(uid);
    return {uint8_t(1 + uid % 4), uint8_t(1 + uid / 4 % 4), int(uid), int(200 - uid), plain(name), plain("Full " + name)};
}

Formation four_four_two() {
    return {"4-4-2", {1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4}, {80, 32, 64, 96, 128, 32, 64, 128, 96, 96, 64}, {160, 120, 136, 136, 120, 80, 96, 80, 96, 64, 64}};
}

Page team_of(int players, int reserve) {
    uint16_t uids[kPlaces] = {};
    for (int i = 0; i < players + reserve; i++) uids[i] = uint16_t(i + 1);
    const uint16_t walkers[4] = {1, 3, 0, 0};
    Page p;
    lay_out(p, uids, players, players + reserve, walkers, 2);
    for (int i = 0; i < kTeamSize; i++) p.at[i].spot = p.at[i].uid && i < 11 ? uint8_t(i + 1) : uint8_t(0);
    p.at[0].walking = p.at[1].walking = 1, p.at[0].walk = 1, p.at[1].walk = 2;
    const auto spots = lay_pitch(four_four_two(), kArrowBox);
    for (size_t i = 0; i < spots.size(); i++) p.role[i] = spots[i].role;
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
    {  // the list's order, as on the DS screen: the spot of the match goes with the player, the walk stays with the rank
        Page p = team_of(16, 4);
        p.at[5].flags = kNoMoveTeam;
        p.place = 2, confirm(p, info), p.place = 3;
        CHECK(confirm(p, info).swapped && p.at[2].uid == 4 && p.at[2].spot == 4 && p.at[3].uid == 2 && p.at[3].spot == 3 && p.place == 3);
        confirm(p, info), p.place = 5;
        CHECK(confirm(p, info).sound == Sound::No && mode_of(p) == TeamMode::CannotMove && p.at[5].uid == 6);
        confirm(p, info);
        CHECK(!can_carry(p, 5) && confirm(p, info).sound == Sound::No && mode_of(p) == TeamMode::CannotMove);
        confirm(p, info);
        p.place = 7, confirm(p, info), p.place = 1;  // comes to walk with the hero
        CHECK(confirm(p, info).swapped && p.at[1].uid == 8 && p.at[1].walking && p.at[1].walk == 2 && p.at[1].spot == 8 && p.at[7].uid == 3 && p.at[7].spot == 2);
        // a line-up changes the spots and leaves the ranks; one of the bench had no spot yet: the first free one, as in the game
        CHECK(can_trade(p, 5, 9) && !can_trade(p, 0, 0) && slot_of(p, 11) == 11 && slot_of(p, 15) == 15);
        trade(p, 5, 12);
        CHECK(p.at[5].uid == 6 && p.at[5].spot == 13 && p.at[12].spot == 6 && p.at[11].spot == 12 && slot_of(p, 5) == 12);
        Page few = team_of(12, 2);
        CHECK(slot_of(few, 11) == 11 && slot_of(few, 12) == 12 && slot_of(few, 15) == 15 && !can_trade(few, 3, 12) && !can_swap(few, 3, 12) && can_swap(few, 16, 12));
    }
    {  // before a match of the story: the places can change, nothing else opens
        Page p = team_of(16, 4);
        p.shut = 1, p.place = 7;
        press(p, kY, 0, info);
        CHECK(mode_of(p) == TeamMode::Options && p.option == 0);
        for (const int option : {kTeamEquipment, kTeamTechniques, kTeamItems, kTeamExclude}) {
            const Result r = click(p, kTeamOption + option, info);
            CHECK(r.sound == Sound::No && r.leave == Leave::No && mode_of(p) == TeamMode::Options);
        }
    }
    {  // what is refused
        Page p = team_of(16, 4);
        p.at[2].flags = kNoMoveTeam, p.at[3].flags = kNoTeam, p.at[17].flags = kNoMoveReserve, p.at[4].flags = kStory;
        p.place = 2;
        CHECK(!can_leave(p, 2) && !can_carry(p, 2) && can_carry(p, 3) && !can_carry(p, 17) && !can_carry(p, 60));
        CHECK(!can_swap(p, 3, 3));    // their own place
        CHECK(!can_swap(p, 3, 16));   // cannot leave the team
        CHECK(!can_swap(p, 16, 3) && !can_swap(p, 16, 2) && !can_swap(p, 5, 17));
        CHECK(!can_swap(p, 5, 60));   // a free place of the reserve
        CHECK(can_swap(p, 5, 16) && can_swap(p, 16, 5) && can_swap(p, 16, 18));
        Page r = team_of(12, 3);
        CHECK(!can_swap(r, 2, 13) && slots(r)[13] == 13 && can_swap(r, 17, 13));  // a free place of the team: only from the reserve
        r.place = 17;
        confirm(r, info);
        r.place = 13;
        CHECK(confirm(r, info).swapped && r.at[13].uid == 14 && !r.at[17].uid && r.shown == 2);
        p.place = 4;
        CHECK(!can_exclude(p));
        p.place = 5;
        CHECK(can_exclude(p));
        Page few = team_of(11, 0);
        few.mode = uint8_t(TeamMode::Options), few.option = kTeamExclude;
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
        CHECK(p.place == 35 && p.scroll == 1);  // still the chosen one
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
        click(p, kTeamDrag + 22, info);
        CHECK(!click(p, kTeamDrop + 7, info).swapped && mode_of(p) == TeamMode::CannotMove && !click(p, kTeamDrop + 8, info).swapped);
        click(p, kTeamOk, info);
        const Page same = p;
        for (const int area : {kTeamPick + 100, kTeamPick + 200, kTeamDrop + 3, kTeamOver + 3, int(kTeamYes), int(kTeamOption), int(kTeamLetGo), 0, 5})
            CHECK(click(p, area, info).leave == Leave::No && std::memcmp(&p, &same, sizeof p) == 0);
        click(p, kTeamMenu + 9, info);
        CHECK(mode_of(p) == TeamMode::Options && p.place == 9 && click(p, kTeamOption + int(kTeamTechniques), info).leave == Leave::Techniques);
        click(p, kTeamOption + int(kTeamExclude), info);
        CHECK(mode_of(p) == TeamMode::Confirm && click(p, kTeamNo, info).sound == Sound::Back);
        click(p, kTeamMenu + 9, info), click(p, kTeamOption + int(kTeamExclude), info);
        CHECK(click(p, kTeamYes, info).leave == Leave::Excluded);
    }
    {  // the buttons: the team's rows, then the reserve beside them, which scrolls
        Page p = team_of(16, 100);
        CHECK(p.place == 0);
        press(p, kLeft, 0, info), press(p, kUp, 0, info);
        CHECK(p.place == 0);
        for (int i = 0; i < 3; i++) press(p, kRight, 0, info);
        CHECK(p.place == 3);
        press(p, 0, kDown, info);
        CHECK(p.place == 7);
        press(p, kRight, 0, info);
        CHECK(p.place == 16 + 4);  // the reserve at the same height
        press(p, kRight, 0, info), press(p, kRight, 0, info);
        CHECK(p.place == 16 + 5);
        for (int i = 0; i < 7; i++) press(p, kDown, 0, info);
        CHECK(p.place == 16 + 19 && p.scroll == 1);
        press(p, kLeft, 0, info), press(p, kLeft, 0, info);
        CHECK(p.place == 15);
        press(p, kDown, 0, info);
        CHECK(p.place == 15);
        p.place = 16 + 99, show_place(p), press(p, kDown, 0, info);
        CHECK(p.place == 16 + 99 && p.scroll == 41);  // no further
        go_to(p, 0), p.scroll = 0;
        press(p, kR, 0, info), press(p, kR, 0, info);
        CHECK(p.place == 16 + 18 && p.scroll == 9);
        press(p, kL, 0, info), press(p, kL, 0, info);
        CHECK(p.place == 0 && p.scroll == 0);
        // Everybody can be reached from the goalkeeper with the arrows alone.
        bool seen[kPlaces] = {true};
        int found = 1;
        for (bool more = true; more;) {
            more = false;
            for (int from = 0; from < kPlaces; from++) {
                if (!seen[from]) continue;
                for (const uint16_t key : {kUp, kDown, kLeft, kRight}) {
                    p.place = uint8_t(from), p.scroll = 0;
                    show_place(p);
                    press(p, key, 0, info);
                    if (!seen[p.place]) seen[p.place] = more = true, found++;
                }
            }
        }
        CHECK(found == 116);
        p.place = 16 + 99, show_place(p);
        click(p, kTeamNext, info), click(p, kTeamPrevious, info), click(p, kTeamPrevious, info);
        CHECK(p.scroll == 39 && p.place == 16 + 99);  // the wheel leaves the chosen one alone
        click(p, kTeamScroll + 99, info);
        CHECK(p.scroll == 41);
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
    {  // IE1: in the list, the team's players among themselves, never the first one; the spot goes with the player
        Page p = team_of(16, 4);
        p.fixed = 1;
        CHECK(!can_leave(p, 0) && can_leave(p, 1) && can_leave(p, 15) && !can_leave(p, 16) && !can_carry(p, 16));
        CHECK(can_swap(p, 1, 9) && !can_swap(p, 1, 0) && !can_swap(p, 0, 9) && !can_swap(p, 1, 16) && can_trade(p, 0, 9));
        p.place = 1;
        press(p, kA, 0, info);
        CHECK(mode_of(p) == TeamMode::Carry && p.carried == 1);
        p.place = 17;
        press(p, kA, 0, info);
        CHECK(mode_of(p) == TeamMode::Carry && p.at[1].uid == 3 && p.at[17].uid == 18);
        p.at[9].spot = 0;
        click(p, kTeamPick + 9, info);
        CHECK(p.at[1].uid == 10 && !p.at[1].spot && p.at[1].walking && p.at[1].walk == 2);
        CHECK(p.at[9].uid == 3 && p.at[9].spot == 2 && !p.at[9].walking);
        Page few = team_of(5, 0);
        few.fixed = 1;
        CHECK(!can_swap(few, 1, 7) && can_trade(few, 1, 7) && !can_trade(few, 1, 15));  // a free spot of the pitch, not of the bench
    }
    {  // a spot of the pitch that nobody has, after an exclusion: from the reserve
        Page p = team_of(16, 4);
        for (int i = kEleven; i < kTeamSize; i++) p.at[i].spot = uint8_t(i + 1);
        p.at[4] = {};
        {
            Page q = p;
            const int empty = slots(q)[4];
            CHECK(empty == 4 && !q.at[empty].uid);
            q.place = 18;
            CHECK(confirm(q, info).sound == Sound::Ok);
            const uint16_t uid = q.at[q.carried].uid;
            q.place = uint8_t(empty);
            CHECK(confirm(q, info).swapped && lineup_of(q)[4] == uid && team_size(q) == 16);
            Page r = p;  // the best team fills it, and "as it was" frees it again
            const Lineup hole = lineup_of(p);
            Lineup none[3] = {};
            use_lineup(r, kTeamBalanced, none, info);
            CHECK(lineup_of(r)[4] && !lineup_of(p)[4]);
            use_lineup(r, kTeamUndo, none, info);
            CHECK(!lineup_of(r)[4] && std::equal(hole.begin(), hole.begin() + kEleven, lineup_of(r).begin()));
            q.place = q.carried = 0;
            press(q, kA, 0, info);
            CHECK(press(q, kA, 0, info).sound == Sound::Back && mode_of(q) == TeamMode::List);  // put back where it was
        }
    }
    {  // the line-ups
        Page p = team_of(16, 20);
        for (int i = 0; i < kPlaces; i++)
            if (p.at[i].uid)
                for (int k = 1; k < 8; k++) p.at[i].stats[k] = int16_t(20 + (i * 7 + k * 5) % 40);
        p.at[3].captain = 1, p.at[6].flags = kNoMoveTeam;
        const Lineup before = lineup_of(p);
        const auto strength = [&](const Page& q, int kind) {
            float sum = 0;
            for (int i = 0; i < kEleven; i++) sum += fitness(q.at[slots(q)[size_t(i)]], info(q.at[slots(q)[size_t(i)]].uid).position, q.role[i], kind);
            return sum;
        };
        Lineup kept[3] = {};
        CHECK(press(p, kSelect, 0, info).sound == Sound::Ok && mode_of(p) == TeamMode::Lineups && p.line == 0);
        for (int kind = 0; kind < 3; kind++) {
            Page q = p;
            const Result r = click(q, kTeamLineup + kind, info);
            CHECK(r.use == kind && use_lineup(q, r.use, kept, info).all && mode_of(q) == TeamMode::List);
            CHECK(strength(q, kind) > strength(p, kind));
            const Lineup now = lineup_of(q);
            CHECK(std::find(now.begin(), now.begin() + kEleven, p.at[3].uid) != now.begin() + kEleven);  // the captain
            CHECK(std::find(now.begin(), now.end(), p.at[6].uid) != now.end());  // the story keeps this one in the team
            std::vector<uint16_t> a, b;
            for (const Player& who : p.at) a.push_back(who.uid);
            for (const Player& who : q.at) b.push_back(who.uid);
            std::sort(a.begin(), a.end()), std::sort(b.begin(), b.end());
            CHECK(a == b);  // nobody lost, nobody twice
            Page again = q;
            CHECK(!use_lineup(again, kind, kept, info).all);  // nothing left to win
            CHECK(use_lineup(q, kTeamUndo, kept, info).all && lineup_of(q) == before);
        }
        Page fixed = p;
        fixed.fixed = 1;
        use_lineup(fixed, kTeamBalanced, kept, info);
        for (int i = kTeamSize; i < kPlaces; i++) CHECK(fixed.at[i].uid == p.at[i].uid);  // IE1: the team only
        press(p, 0, kRight, info), press(p, 0, kDown, info);
        CHECK(p.line == kTeamKept + 1 && press(p, kX, 0, info).keep == 1);
        kept[1] = before, kept[2] = before, kept[2][5] = 999;
        press(p, 0, kLeft, info), press(p, 0, kDown, info), press(p, 0, kDown, info);
        CHECK(p.line == kTeamUndo && click(p, kTeamLineupOver + 5, info).sound == Sound::None && p.line == 5);
        Page q = p;
        best_team(q, kTeamAttacking, info);
        Page r = q;
        CHECK(try_lineup(q, kTeamKept + 1, kept, info) == 0 && lineup_of(q) == before);
        CHECK(try_lineup(r, kTeamKept + 2, kept, info) == 1);
        CHECK(press(p, kB, 0, info).sound == Sound::Back && mode_of(p) == TeamMode::List);
    }
    {  // the formations: read from a record made up here, laid out without a plate over another
        uint8_t record[kFormationRecord] = {}, drawing[kFormationDrawing] = {};
        const uint8_t name[] = {0x82, 0x54, 0x81, 0x7C, 0x82, 0x53, 0x81, 0x7C, 0x82, 0x50};
        std::memcpy(record + 5, name, sizeof name);
        const uint8_t roles[kEleven] = {1, 2, 2, 6, 5, 2, 8, 3, 8, 3, 4};
        for (int i = 0; i < kEleven; i++) record[0x40 + 136 * i] = roles[i], drawing[2 * i] = uint8_t(32 + 9 * i), drawing[2 * i + 1] = uint8_t(160 - 8 * i);
        const auto f = read_formation(record, sizeof record, drawing, sizeof drawing);
        CHECK(f && f->name == "5-4-1" && f->role[3] == 2 && f->role[4] == 2 && f->role[6] == 3 && f->x[2] == 50 && f->y[1] == 152);
        record[0x40 + 136 * 4] = 0;
        CHECK(!read_formation(record, sizeof record, drawing, sizeof drawing) && !read_formation(record, 100, drawing, sizeof drawing));
        for (const Formation& shape : {*f, four_four_two()}) {
            const auto spots = lay_pitch(shape, kArrowBox);
            for (int a = 0; a < kEleven; a++) {
                const PitchSpot& s = spots[size_t(a)];
                CHECK(s.x >= kArrowBox.left && s.x <= kArrowBox.right && s.y >= kArrowBox.top && s.y <= kArrowBox.bottom);
                for (int b = 0; b < a; b++)
                    CHECK(std::fabs(s.x - spots[size_t(b)].x) > kArrowBox.wide - 2 || std::fabs(s.y - spots[size_t(b)].y) > kArrowBox.high - 2);
            }
        }
        const int16_t kicker[7] = {90, 10, 10, 10, 10, 10, 10}, guard[7] = {10, 10, 10, 90, 10, 10, 10};
        CHECK(rating(kicker, 4) > rating(guard, 4) && rating(guard, 2) > rating(kicker, 2) && rating(guard, 0) == 0);
    }
    {  // who is in the team: solo, then multiplayer
        Page p = team_of(13, 4);
        p.kind = uint8_t(TeamKind::Solo);
        p.at[2].flags = kNoTeam, p.at[16].flags = kNoMoveReserve;
        CHECK(!can_swap(p, 17, 2) && !can_swap(p, 16, 5) && can_swap(p, 17, 5) && can_swap(p, 17, 14));
        p.place = 5;
        CHECK(press(p, kY, 0, info).sound == Sound::None && mode_of(p) == TeamMode::List && !click(p, kTeamCopy, info).copy);
        p.place = 17, confirm(p, info), p.place = 5;
        CHECK(confirm(p, info).swapped && p.at[5].uid == 15 && p.at[17].uid == 6 && p.at[5].spot == 6);
        Page spots = team_of(13, 4);  // the multiplayer list is its spots, after a swap and after a line-up
        spots.kind = uint8_t(TeamKind::Multi);
        const uint16_t second = spots.at[1].uid, fifth = spots.at[4].uid;
        spots.place = 1, confirm(spots, info), spots.place = 4;
        CHECK(confirm(spots, info).swapped && spots.at[4].uid == second && spots.at[4].spot == 5 && spots.at[1].uid == fifth && spots.at[1].spot == 2);
        Lineup wanted[3] = {lineup_of(spots)};
        std::reverse(wanted[0].begin(), wanted[0].begin() + kEleven);
        use_lineup(spots, kTeamKept, wanted, info);
        for (int i = 0; i < 13; i++) CHECK(spots.at[i].uid == wanted[0][size_t(i)] && spots.at[i].spot == i + 1);
        Page m = team_of(13, 4);
        m.kind = uint8_t(TeamKind::Multi);
        m.at[2].flags = kNoTeam | kStory, m.at[16].flags = kNoMoveReserve;
        CHECK(can_swap(m, 16, 2) && can_swap(m, 17, 14));
        CHECK(press(m, kY, 0, info).copy && click(m, kTeamCopy, info).copy);
        CHECK(!click(m, kTeamMenu + 3, info).copy && m.place == 3 && mode_of(m) == TeamMode::List);  // the right button
        confirm(m, info);
        CHECK(!press(m, kY, 0, info).copy);  // not with a player carried
        Page q = team_of(16, 0);
        CHECK(!press(q, kY, 0, info).copy && mode_of(q) == TeamMode::Options);
    }
    {  // a page out of a spoilt savestate
        Page p = team_of(16, 20);
        for (uint8_t* n = &p.mode; n <= &p.fixed; n++) *n = 0xFF;
        std::memset(p.order, 0xFF, sizeof p.order);
        keep_in_range(p);
        CHECK(p.place < kPlaces && p.carried < kPlaces && p.shown <= kReserve && p.line < kTeamArranges && p.order[0] < kPlaces);
        for (int i = 0; i < 200; i++) press(p, uint16_t(1 << i % 12), 0, info);
    }
    {  // the two other themes: the team down two columns and the reserve one by one, then the team four by four
        Page p = team_of(16, 20);
        p.theme = 1;
        const auto go = [&p](uint16_t key) { return press(p, key, 0, info), position_of(p, p.place); };
        CHECK(go(kDown) == 1 && go(kRight) == 9 && go(kDown) == 10 && go(kLeft) == 2 && go(kUp) == 1);
        CHECK(go(kRight) == 9 && go(kRight) == kTeamSize + 1 && go(kDown) == kTeamSize + 2 && go(kLeft) == 10);
        CHECK(rows(p) == 20 && last_scroll(p) == 12);
        p.theme = 2, p.place = 0;
        CHECK(go(kRight) == 1 && go(kDown) == 5 && go(kRight) == 6 && go(kRight) == 7 && go(kRight) == kTeamSize + 1 && go(kLeft) == 7);
        CHECK(rows(p) == 20 && last_scroll(p) == 16);
        for (const uint8_t theme : {0, 1, 2}) {  // the arrows reach every place, and the chosen one is always shown
            std::vector<Page> todo{team_of(16, 20)};
            todo[0].theme = theme;
            bool seen[kPlaces] = {true};
            for (size_t i = 0; i < todo.size(); i++)
                for (const uint16_t key : {kUp, kDown, kLeft, kRight}) {
                    Page q = todo[i];
                    press(q, key, 0, info);
                    const int at = position_of(q, q.place) - kTeamSize;
                    CHECK(at < 0 || (at / layout(q).columns >= q.scroll && at / layout(q).columns < q.scroll + layout(q).rows));
                    if (!seen[q.place]) seen[q.place] = true, todo.push_back(q);
                }
            CHECK(todo.size() == 36);
        }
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
        CHECK(q.place == 0);
    }
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
