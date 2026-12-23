// The rules of the team's page (runtime/src/team_rules.h): places, swaps, sorts and buttons, on a made-up team.
#include <cstdio>
#include <string>

#include "team_rules.h"

using namespace ntr;
using namespace ntr::team;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

std::array<uint8_t, 16> name_of(uint32_t uid, int) {  // 1 "Zed", 2 "amy", 3 "Bob"...
    static const char* const kNames[] = {"", "Zed", "amy", "Bob", "cal", "Dan"};
    std::array<uint8_t, 16> out{};
    const std::string name = uid < 6 ? kNames[uid] : "x" + std::to_string(uid);
    std::copy(name.begin(), name.end(), out.begin());
    return out;
}

Page team_of(int players, int reserve) {
    uint16_t uids[kPlaces] = {};
    for (int i = 0; i < players + reserve; i++) uids[i] = uint16_t(i + 1);
    const uint16_t walkers[4] = {1, 3, 0, 0};
    Page p;
    lay_out(p, uids, players, players + reserve, walkers, 2);
    for (int i = 0; i < kCells; i++) p.at[i].spot = p.at[i].uid && i < 11 ? uint8_t(i + 1) : uint8_t(0);
    p.at[0].walking = p.at[1].walking = 1, p.at[0].walk = 1, p.at[1].walk = 2;
    for (Player& who : p.at) who.stats[0] = int16_t(who.uid % 3);
    return p;
}

int main() {
    {  // the walkers first, the reserve on its own page
        const Page p = team_of(5, 3);
        CHECK(p.at[0].uid == 1 && p.at[1].uid == 3 && p.at[2].uid == 2 && p.at[4].uid == 5 && !p.at[5].uid);
        CHECK(p.at[16].uid == 6 && p.at[18].uid == 8 && !p.at[19].uid && p.gaps == 11 && p.count == 8);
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
        p.cell = 2;
        CHECK(confirm(p, name_of).sound == Sound::No && TeamMode(p.mode) == TeamMode::CannotMove);
        CHECK(confirm(p, name_of).sound == Sound::Ok && TeamMode(p.mode) == TeamMode::List);
        p.cell = 3;
        CHECK(confirm(p, name_of).sound == Sound::Ok && TeamMode(p.mode) == TeamMode::Carry);
        CHECK(!can_put(p));  // their own place
        p.page = 1, p.cell = 0;
        CHECK(!can_put(p));  // cannot leave the team
        p.cell = 9;
        CHECK(!can_put(p));  // a free place
        back(p);
        Page r = team_of(12, 3);  // from the reserve: a free place of the team, not of the reserve
        r.page = 1, r.cell = 1;
        CHECK(confirm(r, name_of).sound == Sound::Ok && TeamMode(r.mode) == TeamMode::Carry);
        r.cell = 9;
        CHECK(!can_put(r));
        r.page = 0, r.cell = 13;
        CHECK(can_put(r) && confirm(r, name_of).swapped && r.at[13].uid == 14 && !r.at[17].uid);
        p.page = 1, p.cell = 1;
        CHECK(!can_carry(p));
        p.page = 0, p.cell = 4;
        CHECK(!can_exclude(p));
        p.cell = 5;
        CHECK(can_exclude(p) && can_carry(p));
        Page few = team_of(11, 0);
        few.mode = uint8_t(TeamMode::Options), few.option = 1;
        confirm(few, name_of);
        CHECK(TeamMode(few.mode) == TeamMode::TooFew);
    }
    {  // the sorts are views: the places do not change, B gives the usual order back
        Page p = team_of(5, 0);
        sort_by(p, 2, name_of);
        CHECK(chosen(p).uid == 2 && p.at[p.order[1]].uid == 3 && p.at[p.order[4]].uid == 1);
        sort_by(p, 3, name_of);  // from the last view: equal levels keep its order
        CHECK(p.at[p.order[0]].uid == 2 && p.at[p.order[1]].uid == 5 && p.at[p.order[2]].uid == 4);
        CHECK(!can_carry(p) && p.at[0].uid == 1);
        CHECK(back(p).leave == Leave::No && !p.sorted && chosen(p).uid == 1);
        CHECK(back(p).leave == Leave::Menu);
        CHECK(upper('a') == 'A' && upper(0xB1) == 0xD0 && upper(0xCD) == 0xDE && upper(0xCE) == 0xCE);
    }
    {  // the buttons and the clicks do the same
        Page p = team_of(16, 20), q = p;
        press(p, kUp, 0, name_of);
        CHECK(p.page == 6 && p.cell == 15);
        press(p, kDown, 0, name_of);
        press(p, kRight, 0, name_of);
        CHECK(p.page == 0 && p.cell == 8);
        press(p, kRight, 0, name_of);
        CHECK(p.page == 1 && p.cell == 0);
        press(p, 0, kDown, name_of);
        CHECK(p.cell == 1);
        press(p, kY | kB, 0, name_of);
        CHECK(TeamMode(p.mode) == TeamMode::Options);
        q.page = 1, q.cell = 1;
        click(q, kTeamOptions, name_of);
        CHECK(std::memcmp(&p, &q, sizeof p) == 0);
        press(p, kA, 0, name_of);
        CHECK(TeamMode(p.mode) == TeamMode::Sort);
        click(p, kTeamSort + 3, name_of);
        click(p, kTeamStat + 2, name_of);
        CHECK(p.sorted == 6 && TeamMode(p.mode) == TeamMode::List);
        click(p, kTeamOptions, name_of);
        CHECK(click(p, kTeamOption + 1, name_of).leave == Leave::No && TeamMode(p.mode) == TeamMode::Confirm);
        CHECK(click(p, kTeamNo, name_of).sound == Sound::Back);
        click(p, kTeamOptions, name_of), click(p, kTeamOption + 1, name_of);
        CHECK(click(p, kTeamYes, name_of).leave == Leave::Excluded);
    }
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
