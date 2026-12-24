// The rules of the relations' page (runtime/src/relations_rules.h), without the game.
#include <cstdio>

#include "relations_rules.h"

using namespace ntr;
using namespace ntr::relations;
using enum ntr::team::Key;
using State = RelationsNode::State;

namespace {

int g_failed = 0;
void check(bool ok, const char* what, int line) {
    if (ok) return;
    std::printf("line %d: %s\n", line, what);
    g_failed++;
}
#define CHECK(x) check((x), #x, __LINE__)

struct File {
    std::vector<uint8_t> bytes;
    File& u8(int v) { bytes.push_back(uint8_t(v)); return *this; }
    File& u16(int v) { return u8(v & 0xFF).u8(v >> 8); }
    File& text(const std::string& t) {
        for (const char c : t) u8(uint8_t(c));
        return *this;
    }
    File& player(int kind, int cost, int x, int y, int uid, int value) { return u8(0).u8(kind).u8(5).u8(0).u16(cost).u16(x).u16(y).u16(uid).u16(value); }
    File& gate(int kind, int x, int y, int value, const std::string& says) {
        u8(0).u8(kind).u8(1).u8(0).u16(1).u16(x).u16(y).u16(0).u16(14).u16(2).u16(value);
        return kind >= kPlayer ? u16(int(says.size()) + 1).text(says).u8(0) : *this;
    }
};

// 0 Mark - 1 - 2(gate) - 3(gate) - 4
//          |
//          5                           6: alone
std::vector<uint8_t> tree_file() {
    File f;
    f.u16(7).player(kNothing, 1, 20, 20, 1, 1).player(kNothing, 10, 60, 20, 300, 1).gate(0x65, 100, 20, 101, "Open!").gate(kFire, 140, 20, 3, "");
    f.player(kTeamLevel, 25, 180, 22, 400, 6).player(kNothing, 500, 60, 60, 0x1234, 1).player(kNothing, 5, 300, 300, 77, 1);
    f.u16(5).u8(0).u8(1).u8(1).u8(2).u8(2).u8(3).u8(3).u8(4).u8(1).u8(5);
    f.u8(1).u8(kTeamLevel).u8(9).text("Level %s").u8(0);
    return f.bytes;
}

void read() {
    const Tree t = read_tree(tree_file());
    CHECK(t.nodes.size() == 7 && t.links.size() == 5 && t.asks.size() == 1);
    if (t.nodes.size() != 7) return;
    CHECK(t.nodes[2].passed == "Open!" && t.nodes[3].passed.empty() && t.nodes[4].uid == 400 && t.nodes[4].value == 6 && t.nodes[4].level == 5);
    CHECK(t.asks[0].first == kTeamLevel && t.asks[0].second == "Level %s");
    std::vector<uint8_t> cut = tree_file();
    while (!cut.empty()) {  // never past its end
        cut.pop_back();
        CHECK(read_tree(cut).nodes.empty());
    }
    File wrong;
    wrong.u16(1).player(kNothing, 1, 0, 0, 1, 1).u16(1).u8(0).u8(3).u8(0);  // a link to nobody
    CHECK(read_tree(wrong.bytes).nodes.empty());
}

Page start() {
    Page p;
    p.friendship = 100;
    set_bit(p.joined, 0), set_bit(p.member, 0);
    for (const int i : {0, 1, 5, 6}) set_bit(p.met, i);
    return p;
}

void links() {
    const Tree t = read_tree(tree_file());
    Page p = start();
    open_links(t, p);
    CHECK(bit(p.open, 0) && !bit(p.open, 1) && !bit(p.open, 4));
    CHECK(state_of(t, p, 0) == State::Member && state_of(t, p, 1) == State::Free && state_of(t, p, 2) == State::Far && state_of(t, p, 6) == State::Far);
    CHECK(free_players(t, p) == 1);

    set_bit(p.joined, 1), set_bit(p.member, 1), open_links(t, p);
    CHECK(bit(p.open, 1) && !bit(p.open, 2) && bit(p.open, 4));
    CHECK(state_of(t, p, 2) == State::Waiting && state_of(t, p, 3) == State::Far && state_of(t, p, 5) == State::Free);

    Page far = start();  // the gates alone lead nowhere
    set_bit(far.joined, 2), set_bit(far.joined, 3), open_links(t, far);
    CHECK(!bit(far.open, 2) && !bit(far.open, 3) && state_of(t, far, 4) == State::Far && state_of(t, far, 3) == State::Free);

    set_bit(p.joined, 2), open_links(t, p);
    CHECK(bit(p.open, 2) && !bit(p.open, 3) && state_of(t, p, 2) == State::Free && state_of(t, p, 3) == State::Waiting);
    set_bit(p.joined, 3), open_links(t, p);
    CHECK(bit(p.open, 3) && state_of(t, p, 4) == State::Waiting && !can_join(t, p, 4));
    set_bit(p.met, 4);
    CHECK(can_join(t, p, 4) && free_players(t, p) == 2);
    set_bit(p.member, 1, false);  // left: can be asked again, and is not counted
    CHECK(state_of(t, p, 1) == State::Free && free_players(t, p) == 2 && !can_join(t, p, 2));
}

void buttons() {
    const Tree t = read_tree(tree_file());
    Page p = start();
    set_bit(p.joined, 1), set_bit(p.member, 1), open_links(t, p);
    CHECK(press(t, p, 0, 0).sound == 0 && press(t, p, 0, kLeft).sound == 0 && p.node == 0);
    press(t, p, 0, kRight);
    CHECK(p.node == 1);
    press(t, p, 0, kDown);
    CHECK(p.node == 5);
    CHECK(press(t, p, kA, 0).sound == list::kSoundNo && p.note == uint8_t(RelationsView::Note::Friendship) && !p.asking);
    p.friendship = 500, p.coming = 0x234;
    CHECK(press(t, p, kA, 0).sound == list::kSoundNo && p.note == uint8_t(RelationsView::Note::Coming));
    p.coming = 0;
    CHECK(press(t, p, kA, 0).sound == list::kSoundOk && p.asking && p.yes && !p.note);
    CHECK(!press(t, p, 0, kUp).sound && p.node == 5);
    press(t, p, 0, kRight);
    CHECK(!p.yes);
    const Result no = press(t, p, kA, 0);
    CHECK(!no.recruit && !no.leave && !p.asking && !p.recruited);
    press(t, p, kA, 0);
    const Result yes = press(t, p, kA, 0);
    CHECK(yes.recruit && yes.leave && p.recruited);

    p = start(), open_links(t, p);
    CHECK(press(t, p, kA, 0).sound == list::kSoundNo && !p.asking);  // in the club already
    CHECK(press(t, p, 0, kR).sound == list::kSoundMove && p.node == 1);
    CHECK(!press(t, p, 0, kL).sound && p.node == 1);  // the only one
    CHECK(press(t, p, kX, 0).sound && p.whole && click(t, p, kPagePrevious).sound && !p.whole && !click(t, p, kPagePrevious).sound);
    CHECK(click(t, p, kRelationsNode + 6).sound == list::kSoundMove && p.node == 6);
    CHECK(state_of(t, p, 6) == RelationsNode::State::Far && p.last == 1);  // an unknown node is never saved
    CHECK(!click(t, p, kRelationsNode + 7).sound && p.node == 6 && click(t, p, kRelationsAsk).sound == list::kSoundNo);
    click(t, p, kRelationsNode + 1), click(t, p, kRelationsAsk);
    CHECK(p.asking && !click(t, p, kRelationsNode + 3).sound && p.node == 1);
    CHECK(!click(t, p, kRelationsNo).recruit && !p.asking);
    click(t, p, kRelationsAsk);
    CHECK(click(t, p, kRelationsYes).recruit);
    Node corner, middle, edge;
    middle.x = 384, middle.y = 288, edge.x = 400, edge.y = 300;
    CHECK(near_view(corner, corner) && near_view(corner, edge) && near_view(middle, edge) && !near_view(middle, corner));
    CHECK(press(t, p, kB, 0).leave && click(t, p, kRelationsBack).leave);
}

}  // namespace

int main() {
    read();
    links();
    buttons();
    if (!g_failed) std::puts("ok");
    return g_failed != 0;
}
