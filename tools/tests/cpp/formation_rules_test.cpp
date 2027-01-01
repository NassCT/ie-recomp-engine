// The rules of the formation's page (runtime/src/formation_rules.h): who may change place with whom, where the arrows go
// on the pitch, the buttons and the mouse, on a made-up team.
#include <cstdio>

#include "formation_rules.h"

using namespace ntr;
using namespace ntr::form;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

void stand(Facts& f, const int (&at)[kFormEleven][2]) {
    for (int i = 0; i < kFormEleven; i++) f.now[i] = spot_of(at[i][0], at[i][1]);
}

// A goalkeeper, two lines of four and two in front, as the cartridge writes places; 13 players.
Facts eleven() {
    Facts f;
    stand(f, {{80, 160}, {32, 120}, {64, 136}, {96, 136}, {128, 120}, {32, 80}, {64, 96}, {128, 80}, {96, 96}, {96, 64}, {64, 64}});
    for (int i = 0; i < 13; i++) f.players[i].uid = uint16_t(100 + i);
    f.count = 12;
    for (int i = 0; i < f.count; i++) f.shapes[i] = uint16_t(i + 1);
    f.current = 1;
    return f;
}

// Every place can be reached from every other one with the arrows.
bool all_reached(const Facts& f) {
    for (int start = 0; start < kFormPlaces; start++) {
        if (!has_place(f, start)) continue;
        bool seen[kFormPlaces] = {};
        seen[start] = true;
        for (int round = 0; round < kFormPlaces; round++)
            for (int i = 0; i < kFormPlaces; i++) {
                if (!seen[i]) continue;
                seen[beside(f, i, 1, 0)] = seen[beside(f, i, -1, 0)] = seen[beside(f, i, 0, 1)] = seen[beside(f, i, 0, -1)] = true;
            }
        for (int i = 0; i < kFormPlaces; i++)
            if (has_place(f, i) && !seen[i]) return false;
    }
    return true;
}

int main() {
    const Facts f = eleven();
    {  // an empty place takes nobody; the story's bans hold for both players, unless the game lifts them
        CHECK(can_swap(f, 0, 12) && !can_swap(f, 0, 13) && !can_swap(f, 13, 0) && !can_swap(f, 4, 4));
        Facts g = f;
        g.players[3].flags = kNoBench, g.players[12].flags = kNoEleven, g.players[5].flags = kNoSpot;
        CHECK(can_swap(g, 3, 4) && !can_swap(g, 3, 11) && !can_swap(g, 11, 3));
        CHECK(can_swap(g, 12, 11) && !can_swap(g, 12, 2));
        CHECK(!can_carry(g, 5) && !can_swap(g, 5, 6) && locked(g, 5) && !locked(g, 3) && !locked(g, 13));
        g.players[11].flags = kNoSpot;
        CHECK(can_carry(g, 12) && locked(g, 12));  // nobody left to change with
        g.free = true;
        CHECK(can_swap(g, 5, 12) && !locked(g, 12) && !can_swap(g, 5, 14));
    }
    {  // a challenge: four on the pitch, no bench
        Facts g = f;
        g.pitch = 4;
        CHECK(can_swap(g, 0, 3) && !can_swap(g, 0, 4) && !can_swap(g, 0, 12) && !has_place(g, 11));
        for (int i = 0; i < 4; i++)
            for (const int to : {beside(g, i, 1, 0), beside(g, i, -1, 0), beside(g, i, 0, 1), beside(g, i, 0, -1)}) CHECK(to < 4);
        // The cartridges' formations of four, as the page draws them.
        constexpr uint8_t kFours[][3][2] = {{{56, 136}, {104, 136}, {80, 112}}, {{80, 112}, {32, 72}, {128, 72}}, {{80, 112}, {24, 112}, {136, 112}}, {{80, 72}, {32, 96}, {128, 96}},
                                            {{80, 72}, {32, 72}, {128, 72}}, {{80, 96}, {32, 72}, {128, 72}}, {{80, 96}, {32, 72}, {128, 120}}, {{128, 136}, {56, 104}, {128, 72}},
                                            {{80, 128}, {80, 96}, {80, 72}}, {{80, 72}, {40, 128}, {120, 128}}};
        for (const auto& four : kFours) {
            team::Formation shape;
            shape.role[0] = 1, shape.x[0] = 80, shape.y[0] = 160;
            for (size_t i = 0; i < 3; i++) shape.role[i + 1] = four[i][1] >= 112 ? 2 : four[i][1] >= 80 ? 3 : 4, shape.x[i + 1] = four[i][0], shape.y[i + 1] = four[i][1];
            lay(g, shape);
            CHECK(all_reached(g) && g.now[0].x == 0);
        }
        Page p;
        p.place = 12;
        keep_in_range(p, g);
        CHECK(p.place == 0 && !click(p, g, kFormPick + 6).sound);
        g.screens_open = false;  // nor the inventory's screens, for the wireless team
        set(p, FormMode::Options), p.option = 3;
        CHECK(confirm(p, g).leave == Leave::No);
    }
    {  // the arrows: to the attack on the right, then the bench; nothing is out of reach
        CHECK(beside(f, 0, 1, 0) == 2 || beside(f, 0, 1, 0) == 3);
        CHECK(beside(f, 9, 1, 0) >= kFormEleven && beside(f, 13, -1, 0) < kFormEleven && beside(f, 0, -1, 0) == 0);
        CHECK(beside(f, 11, 0, 1) == 12 && beside(f, 15, 0, 1) == 15);
        CHECK(all_reached(f));
        Facts g = f;  // three on one line, and two places very near
        stand(g, {{80, 160}, {64, 88}, {40, 128}, {120, 128}, {80, 128}, {32, 88}, {96, 88}, {128, 88}, {80, 64}, {120, 64}, {40, 64}});
        CHECK(all_reached(g));
        team::Formation shape;  // the pitch as it is drawn: 3-4-3
        const int at[kFormEleven][3] = {{1, 80, 160}, {2, 48, 128}, {2, 80, 132}, {2, 112, 128}, {3, 32, 96}, {3, 64, 104}, {3, 96, 104}, {3, 128, 96}, {4, 48, 64}, {4, 80, 64}, {4, 112, 64}};
        for (size_t i = 0; i < kFormEleven; i++) shape.role[i] = uint8_t(at[i][0]), shape.x[i] = uint8_t(at[i][1]), shape.y[i] = uint8_t(at[i][2]);
        lay(g, shape);
        CHECK(all_reached(g) && g.role[0] == 1 && g.role[10] == 4 && beside(g, 9, 1, 0) >= kFormEleven);
    }
    {  // what a change is worth: how good each one is, by role
        Facts g = f;
        for (int i = 0; i < kFormEleven; i++) g.role[i] = uint8_t(!i ? 1 : i < 5 ? 2 : i < 9 ? 3 : 4);
        Page p;
        for (int i = 0; i < 13; i++) {
            p.rated[i] = g.players[i].uid;
            for (int role = 0; role < 4; role++) p.good[i][role] = int16_t(kGoodUnit * (10 + i * (role == 3)));
        }
        int now[3], then[3];
        strengths(p, g, g.role, -1, -1, now);
        CHECK(now[0] == 10 && now[1] == 10 && now[2] == 20);  // 19 and 20 in front
        strengths(p, g, g.role, 9, 12, then);
        CHECK(then[2] == 21 && then[0] == 10);
        CHECK(gain(p, g, 9, 12) == 3 && gain(p, g, 12, 9) == 3 && gain(p, g, 9, 1) == -8 && !gain(p, g, 11, 12) && !gain(p, g, 9, 9));
        g.players[12].uid = 999;  // someone new there, not looked at yet
        CHECK(gain(p, g, 9, 12) == -19);
    }
    {  // carry, put; the same place lets go
        Page p;
        keep_in_range(p, f);
        CHECK(press(p, f, kA, 0).sound == kSoundOk && mode_of(p) == FormMode::Carry);
        CHECK(press(p, f, kA, 0).sound == kSoundBack && mode_of(p) == FormMode::Team);
        press(p, f, kA, 0);
        press(p, f, kRight, 0);
        const int to = p.place;
        const Result r = press(p, f, kA, 0);
        CHECK(r.swap && p.swapped[0] == 0 && p.swapped[1] == to && to != 0 && mode_of(p) == FormMode::Team && p.moved);
        p.place = 14;
        CHECK(press(p, f, kA, 0).sound == kSoundNo && mode_of(p) == FormMode::Team);
        p.place = 3;
        press(p, f, kA, 0), press(p, f, 0, kRight);
        CHECK(press(p, f, kB, 0).leave == Leave::No && p.place == 3 && press(p, f, kB, 0).leave == Leave::Back);
    }
    {  // the formations: opened on the team's, taken with A, left by the top
        Page p;
        keep_in_range(p, f);
        CHECK(press(p, f, kX, 0).sound == kSoundOk && p.line == 1);
        press(p, f, kRight, 0);
        const Result r = press(p, f, kA, 0);
        CHECK(r.shape == 3 && mode_of(p) == FormMode::Team);
        press(p, f, kX, 0);
        CHECK(!press(p, f, kA, 0).shape);  // the team has it already
        press(p, f, kX, 0), press(p, f, kDown, 0), press(p, f, kDown, 0);
        CHECK(p.line == 11);
        keep_in_range(p, f);
        CHECK(p.scroll == kFormColumns);
        CHECK(!press(p, f, 0, kDown).sound && press(p, f, 0, kUp).sound && press(p, f, 0, kUp).sound && !press(p, f, 0, kUp).sound);
        CHECK(press(p, f, kUp, 0).sound == kSoundMove && mode_of(p) == FormMode::Team);
        Facts none = f;
        none.count = 0, none.current = -1;
        CHECK(press(p, none, kX, 0).sound == kSoundNo);
    }
    {  // an empty place
        Facts g = f;
        int empty = kFormEleven;
        while (empty < kFormPlaces && g.players[empty].uid) empty++;
        CHECK(empty < kFormPlaces && !can_swap(g, 0, empty));
        g.players[0].flags = 0, g.gaps = true;
        CHECK(can_swap(g, 0, empty) && can_swap(g, empty, 0));
        g.players[0].flags = kNoBench;
        CHECK(!can_swap(g, 0, empty));
        g.players[0].flags = 0, g.players[0].stays = true;
        CHECK(!can_swap(g, 0, empty));
        g.players[empty - 1] = {};
        CHECK(!can_swap(g, empty - 1, empty));
    }
    {  // the menu
        Page p;
        keep_in_range(p, f);
        press(p, f, kY, 0), press(p, f, kDown, 0);
        CHECK(press(p, f, kA, 0).key && mode_of(p) == FormMode::Team);
        press(p, f, kY, 0), press(p, f, kUp, 0);
        CHECK(press(p, f, kA, 0).leave == Leave::Players);
        Facts g = f;
        g.players_open = false;
        press(p, g, kB, 0), press(p, g, kY, 0), press(p, g, kUp, 0);
        CHECK(press(p, g, kA, 0).sound == kSoundNo && press(p, g, kB, 0).leave == Leave::No);
        g.options = kFormOptions - 1;  // IE1's has no "Players"
        press(p, g, kY, 0), press(p, g, kUp, 0);
        CHECK(press(p, g, kA, 0).leave == Leave::Items);
        g.bag_open = false;  // during a match
        press(p, g, kB, 0), press(p, g, kY, 0), press(p, g, kUp, 0);
        const Result shut = press(p, g, kA, 0);
        CHECK(shut.sound == kSoundNo && shut.leave == Leave::No);
        press(p, g, kUp, 0);
        CHECK(press(p, g, kA, 0).leave == Leave::Techniques);  // the others stay open
    }
    {  // the other form: only for who has one, and not while the story forbids it
        Page p;
        keep_in_range(p, f);
        CHECK(!press(p, f, kR, 0).sound);
        Facts g = f;
        g.players[p.place].other = 77;
        CHECK(press(p, g, kL, 0).form && click(p, g, kFormChange).form);
        g.players[p.place].flags = kNoForm;
        CHECK(!press(p, g, kR, 0).form && press(p, g, kR, 0).sound == kSoundNo);
        g.players[p.place].flags = 0;
        press(p, g, kA, 0);
        CHECK(!press(p, g, kR, 0).form);
    }
    {  // the mouse: click then click, drag then drop, a card of the list, the wheel
        Page p;
        keep_in_range(p, f);
        CHECK(click(p, f, kFormPick + 4).sound == kSoundMove && p.place == 4);
        CHECK(click(p, f, kFormPick + 4).sound == kSoundOk && mode_of(p) == FormMode::Carry && !p.dragged);
        CHECK(click(p, f, kFormPick + 11).swap && p.swapped[0] == 4 && p.swapped[1] == 11);
        CHECK(click(p, f, kFormDrag + 2).sound == kSoundOk && p.dragged);
        click(p, f, kFormOver + 7);
        CHECK(p.place == 7 && click(p, f, kFormDrop + 7).swap && !p.dragged && mode_of(p) == FormMode::Team);
        click(p, f, kFormDrag + 2);
        CHECK(click(p, f, kFormDrop + 14).sound == kSoundNo && mode_of(p) == FormMode::Team && !p.dragged);
        click(p, f, kFormDrag + 2), click(p, f, kFormOver + 9);
        CHECK(click(p, f, kFormLetGo).sound == kSoundBack && p.place == 2 && mode_of(p) == FormMode::Team);
        CHECK(!click(p, f, kFormDrag + 14).sound && !click(p, f, kFormDrop + 3).swap);
        CHECK(!click(p, f, kFormLook + 4).sound && p.line == 4 && mode_of(p) == FormMode::Shapes);
        CHECK(click(p, f, kFormSet + 5).shape == 6 && !click(p, f, kFormSet + 12).shape);
        CHECK(click(p, f, kFormNext).sound && p.line == 6);  // from the team's formation
        CHECK(click(p, f, kFormMenu + 3).sound == kSoundOk && mode_of(p) == FormMode::Options && p.place == 3);
        CHECK(!click(p, f, kFormSet).shape && !click(p, f, kFormPick + 1).sound && click(p, f, kFormOption + 2).leave == Leave::Equipment);
        CHECK(!click(p, f, -1).sound && !click(p, f, 0x7FFFFFFF).sound && !click(p, f, kFormPick + 20).sound);
    }
    {  // a page read back from anything
        Page p;
        p.mode = 200, p.place = 99, p.carried = 77, p.line = -5, p.scroll = 300, p.option = 9, p.swapped[1] = 44;
        keep_in_range(p, f);
        CHECK(p.mode <= int(FormMode::Options) && p.place < kFormPlaces && p.carried < kFormPlaces && p.line == 0 && p.scroll == 0 && p.swapped[1] < kFormPlaces);
    }
    {  // "Leave" takes the place of "Back": a double click there does not close the page
        const Facts f = eleven();
        Page p;
        keep_in_range(p, f);
        set(p, FormMode::Shapes);
        CHECK(click(p, f, kFormBack).leave == Leave::No && mode_of(p) == FormMode::Team && click(p, f, kFormBack).leave == Leave::No);
        p.quiet = 0;
        CHECK(click(p, f, kFormBack).leave == Leave::Back);
    }
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
