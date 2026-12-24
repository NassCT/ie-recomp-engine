// The rules of the relations' page (native_relations.cpp): the cartridge's tree, which links are open, where the cursor
// goes, what the buttons and the mouse do. No memory of the game here, so that they are tested alone
// (tools/tests/cpp/relations_rules_test.cpp).
//
// What opens a link and who can join is what the cartridge's screen does (overlay 31 of IE1, 36 of IE2).
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <ntr/native_relations.h>

#include "list_rules.h"

namespace ntr::relations {

using enum ntr::team::Key;

constexpr int kMostNodes = 256, kMostLinks = 256, kWords = 8;

// What a node waits for.
enum : uint8_t { kFriendship = 1, kTeamLevel, kFire, kMoney, kWind, kWood, kEarth, kNothing, kWireless, kPlayer = 0x32, kStory = 0x65 };

struct Node {
    uint8_t kind = 0, level = 0;  // `level`: the one the player joins at
    uint16_t cost = 0, x = 0, y = 0;
    uint16_t uid = 0;             // 0: a gate
    uint16_t value = 0;           // of `kind`
    std::string passed;           // what a gate says once gone through, in the game's letters
};

struct Tree {
    std::vector<Node> nodes;
    std::vector<std::pair<int, int>> links;
    std::vector<std::pair<uint8_t, std::string>> asks;  // by kind: what is asked, "%s" for the number
};

// jinmyakudata.dat; empty when it is not one.
inline Tree read_tree(const std::vector<uint8_t>& file) {
    size_t at = 0;
    bool good = true;
    auto u8 = [&]() -> uint8_t {
        if (at < file.size()) return file[at++];
        good = false;
        return 0;
    };
    auto u16 = [&]() {
        const int low = u8();
        return uint16_t(low | u8() << 8);
    };
    auto text = [&](size_t size) {
        std::string out;
        bool ended = false;
        for (size_t i = 0; i < size && good; i++) {
            const uint8_t c = u8();
            ended = ended || !c;
            if (!ended) out += char(c);
        }
        return out;
    };
    Tree tree;
    for (int left = u16(); left > 0 && good; left--) {
        Node n;
        u8();  // the screen it is on
        n.kind = u8(), n.level = u8(), u8();
        n.cost = u16(), n.x = u16(), n.y = u16(), n.uid = u16();
        if (!n.uid) u16(), u16();  // its picture on the DS
        n.value = u16();
        if (!n.uid && n.kind >= kPlayer) n.passed = text(u16());
        tree.nodes.push_back(std::move(n));
    }
    const int nodes = int(tree.nodes.size());
    for (int left = u16(); left > 0 && good; left--) {
        const int a = u8(), b = u8();
        good = good && a < nodes && b < nodes;
        tree.links.push_back({a, b});
    }
    for (int left = u8(); left > 0 && good; left--) {
        const uint8_t kind = u8();
        tree.asks.push_back({kind, text(u8())});
    }
    if (!good || !nodes || nodes > kMostNodes || tree.links.size() > size_t(kMostLinks)) return {};
    return tree;
}

// The page, kept in the game's memory while it is open: plain numbers, no pointer.
struct Page {
    uint32_t mark = 0;
    int32_t friendship = 0;
    // By node: joined once (a gate: gone through), in the club, what it waits for is there; by link: open.
    uint32_t joined[kWords] = {}, member[kWords] = {}, met[kWords] = {}, open[kWords] = {};
    uint16_t coming = 0;  // the player already asked to join, 0: none
    int16_t node = 0, frames = 0, leaving = 0;
    uint8_t whole = 0, asking = 0, yes = 0, note = 0;
    uint8_t recruited = 0, last = 0;  // `last`: the last known node chosen, the one the save keeps
    uint8_t unused[2] = {};
};
static_assert(std::has_unique_object_representations_v<Page>);

inline bool bit(const uint32_t* bits, int i) { return bits[i / 32] >> (i % 32) & 1; }
inline void set_bit(uint32_t* bits, int i, bool on = true) {
    const uint32_t mask = 1u << (i % 32);
    bits[i / 32] = on ? bits[i / 32] | mask : bits[i / 32] & ~mask;
}

// From a gate gone through, whether the links lead to a player who joined, by such gates alone.
inline bool leads_to_player(const Tree& t, const Page& p, int gate) {
    std::vector<uint8_t> seen(t.nodes.size());
    std::vector<int> next = {gate};
    seen[size_t(gate)] = 1;
    while (!next.empty()) {
        const int here = next.back();
        next.pop_back();
        for (const auto& [a, b] : t.links) {
            if (a != here && b != here) continue;
            const int there = a == here ? b : a;
            if (seen[size_t(there)] || !bit(p.joined, there)) continue;
            if (t.nodes[size_t(there)].uid) return true;
            seen[size_t(there)] = 1, next.push_back(there);
        }
    }
    return false;
}

// Opens the links that lead on from who joined; those open stay so.
inline void open_links(const Tree& t, Page& p) {
    for (int i = 0; i < int(t.links.size()); i++) {
        const auto [a, b] = t.links[size_t(i)];
        for (const int end : {a, b})
            if (bit(p.joined, end) && (t.nodes[size_t(end)].uid || leads_to_player(t, p, end))) set_bit(p.open, i);
    }
}

inline bool reached(const Tree& t, const Page& p, int node) {
    if (node == 0) return true;  // where it all starts
    for (int i = 0; i < int(t.links.size()); i++)
        if ((t.links[size_t(i)].first == node || t.links[size_t(i)].second == node) && bit(p.open, i)) return true;
    return false;
}

inline RelationsNode::State state_of(const Tree& t, const Page& p, int node) {
    using enum RelationsNode::State;
    const bool player = t.nodes[size_t(node)].uid != 0, joined = bit(p.joined, node);
    if (player && bit(p.member, node)) return Member;
    if (player && joined) return Free;  // whoever left can come back
    if (!reached(t, p, node)) return !player && joined ? Free : Far;
    return bit(p.met, node) || (!player && joined) ? Free : Waiting;
}

inline bool can_join(const Tree& t, const Page& p, int node) { return t.nodes[size_t(node)].uid && state_of(t, p, node) == RelationsNode::State::Free; }

// How many who never joined can now.
inline int free_players(const Tree& t, const Page& p) {
    int count = 0;
    for (int i = 0; i < int(t.nodes.size()); i++) count += !bit(p.joined, i) && can_join(t, p, i);
    return count;
}

struct Result {
    int sound = 0;  // the game's number
    bool leave = false, recruit = false;
};

// The cartridge's cursor never stops on an unknown node, and its screen, opened on one, would let them be recruited: such
// a node is never the one saved.
inline Result choose(const Tree& t, Page& p, int node) {
    p.note = 0;
    if (node < 0 || node == p.node) return {};
    p.node = int16_t(node);
    if (state_of(t, p, node) != RelationsNode::State::Far) p.last = uint8_t(node);
    return {list::kSoundMove};
}

// Whether the near view around `chosen` can show a node, from 4:3 to 21:9: at most half of what it shows is 214 x 183 of
// the tree, and it stops at the tree's sides. The faces asked for stay under what the game keeps of them (128).
inline bool near_view(const Node& chosen, const Node& n) {
    const int x = std::clamp<int>(chosen.x, 214, kRelationsWide - 214), y = std::clamp<int>(chosen.y, 183, kRelationsHigh - 183);
    return std::abs(n.x - x) < 230 && std::abs(n.y - y) < 200;
}

// The nearest node that way: straight ahead first.
inline int toward(const Tree& t, int from, int dx, int dy) {
    int best = -1, least = 0;
    for (int i = 0; i < int(t.nodes.size()); i++) {
        const int x = t.nodes[size_t(i)].x - t.nodes[size_t(from)].x, y = t.nodes[size_t(i)].y - t.nodes[size_t(from)].y;
        const int ahead = x * dx + y * dy, aside = std::abs(dx ? y : x);
        if (ahead <= 0 || aside > 2 * ahead) continue;
        const int far = ahead + 2 * aside;
        if (best < 0 || far < least) best = i, least = far;
    }
    return best;
}

// The next one who can join, in the tree's order and around; those who never did come first.
inline int next_free(const Tree& t, const Page& p, int way) {
    const int count = int(t.nodes.size());
    const bool fresh = free_players(t, p) > 0;
    for (int i = 1; i <= count; i++) {
        const int node = ((p.node + way * i) % count + count) % count;
        if (can_join(t, p, node) && !(fresh && bit(p.joined, node))) return node;
    }
    return -1;
}

inline Result jump(const Tree& t, Page& p, int way) {
    const int to = next_free(t, p, way);
    return to < 0 ? Result{list::kSoundNo} : choose(t, p, to);
}

inline Result ask(const Tree& t, Page& p) {
    const Node& n = t.nodes[size_t(p.node)];
    p.note = 0;
    if (!can_join(t, p, p.node)) return {list::kSoundNo};
    if (p.coming && p.coming == (n.uid & 0xFFF)) p.note = uint8_t(RelationsView::Note::Coming);
    else if (p.friendship < n.cost) p.note = uint8_t(RelationsView::Note::Friendship);
    if (p.note) return {list::kSoundNo};
    p.asking = p.yes = 1;
    return {list::kSoundOk};
}

inline Result answer(Page& p, bool yes) {
    p.asking = 0;
    if (!yes) return {list::kSoundBack};
    p.recruited = 1;
    return {6, true, true};  // the sound the cartridge has for it
}

inline Result zoom(Page& p, bool whole) {
    if (bool(p.whole) == whole) return {};
    p.whole = whole;
    return {list::kSoundMove};
}

inline Result press(const Tree& t, Page& p, uint16_t pressed, uint16_t repeated) {
    if (p.asking) {
        if (pressed & kB) return answer(p, false);
        if (pressed & kA) return answer(p, p.yes);
        if (!(repeated & (kLeft | kRight))) return {};
        const uint8_t yes = repeated & kLeft ? 1 : 0;
        return {std::exchange(p.yes, yes) == yes ? 0 : int(list::kSoundMove)};
    }
    if (pressed & kB) return {list::kSoundBack, true};
    if (pressed & kA) return ask(t, p);
    if (pressed & kX) return zoom(p, !p.whole);
    if (repeated & (kL | kR)) return jump(t, p, repeated & kR ? 1 : -1);
    if (repeated & (kLeft | kRight)) return choose(t, p, toward(t, p.node, repeated & kRight ? 1 : -1, 0));
    if (repeated & (kUp | kDown)) return choose(t, p, toward(t, p.node, 0, repeated & kDown ? 1 : -1));
    return {};
}

inline Result click(const Tree& t, Page& p, int area) {
    if (p.asking) {
        if (area == kRelationsYes) return answer(p, true);
        return area == kRelationsNo || area == kRelationsBack ? answer(p, false) : Result{};
    }
    switch (area) {
        case kRelationsBack: return {list::kSoundBack, true};
        case kRelationsAsk: return ask(t, p);
        case kRelationsZoom: return zoom(p, !p.whole);
        case kRelationsBefore: return jump(t, p, -1);
        case kRelationsAfter: return jump(t, p, 1);
        case kPagePrevious: return zoom(p, false);
        case kPageNext: return zoom(p, true);
        default: break;
    }
    const int node = area - kRelationsNode;
    return node >= 0 && node < int(t.nodes.size()) ? choose(t, p, node) : Result{};
}

}  // namespace ntr::relations
